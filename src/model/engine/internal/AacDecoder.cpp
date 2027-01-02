// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AacDecoder.h"

#include "AacTables.h"
#include "BitReader.h"
#include "devices/dsp/Fft.h"
#include "devices/dsp/Random.h"

#include <PhaziteText/model-engine.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::engine::m4a;

namespace
{
    constexpr int numLines = 1024;     // of a packet's spectrum, for a channel
    constexpr int numShortWindows = 8; // in place of a long one, each with a share of the lines
    constexpr int numShortLines = numLines / numShortWindows;
    constexpr int mostBands = 120; // of a channel: in eight groups of short windows 15 each, in a long window 51
    constexpr int mostShapers = 8; // one for each short window, or three for a long one
    constexpr int highestShaperOrder = 12;

    // The windows that a packet's sound goes in and out by: a long one, or one that is steep at its end or its start, where it
    // lies beside eight short ones, or those.
    enum class Windowing : std::uint8_t
    {
        whole,
        steepEnd,
        eight,
        steepStart
    };

    // What a band's numbers are, where they aren't lines written in one of the codebooks from 1 to 11.
    enum Coding : std::uint8_t
    {
        nothing = 0,
        reserved = 12,
        noise = 13,
        leftTurnedOver = 14, // the left channel's lines, at a level of their own
        left = 15
    };

    bool isLines (std::uint8_t coding) noexcept
    {
        return coding > nothing && coding < reserved;
    }
    bool isLeft (std::uint8_t coding) noexcept
    {
        return coding >= leftTurnedOver;
    }

    // How a channel's lines lie: those of a long window in one group, those of short ones in groups of neighbours, whose bands are
    // written together.
    struct Layout
    {
        Windowing windowing = Windowing::whole;
        bool isSteepSided = false; // the windows' shape: Kaiser and Bessel's, or a sine
        int numBands = 0;          // those written, from the lowest
        int numGroups = 1;
        std::array<std::uint8_t, numShortWindows> groupLengths {}; // in windows
        const aac::Bands* bands = nullptr;

        bool isShort() const noexcept { return windowing == Windowing::eight; }
        int countBands() const noexcept { return numGroups * numBands; }

        // Calls a function with each band of each group in each of its windows, in the order that their lines are written in: the
        // band's place among all, and its lines, from one to before another. Stops where it says false.
        template <typename Function>
        bool forEachBand (Function&& function) const
        {
            for (int group = 0, firstWindow = 0; group < numGroups; firstWindow += groupLengths[(std::size_t) group++])
            {
                for (int band = 0; band < numBands; ++band)
                {
                    const int from = bands->edges[(std::size_t) band], to = bands->edges[(std::size_t) band + 1];

                    for (int window = firstWindow; window < firstWindow + groupLengths[(std::size_t) group]; ++window)
                        if (! function ((std::size_t) (group * numBands + band), window * numShortLines + from,
                                        window * numShortLines + to))
                            return false;
                }
            }

            return true;
        }
    };

    // Temporal noise shaping: a filter that runs over some of a window's lines, up or down.
    struct Shaper
    {
        int from = 0, to = 0;
        bool isDownwards = false;
        int order = 0;
        std::array<float, highestShaperOrder> factors {};
    };

    struct Channel
    {
        Layout layout;
        std::array<std::uint8_t, mostBands> codings {};
        std::array<int, mostBands> levels {}; // of a band's lines or noise, or against the left channel's, in quarters of an octave
        std::array<Shaper, mostShapers> shapers {};
        int numShapers = 0;
        std::array<float, numLines> lines {};

        // What sounds on from the packet before, and the shape of the window it goes out by.
        std::array<float, numLines> tail {};
        bool isTailSteepSided = false;
    };

    using BandFlags = std::array<bool, mostBands>;

    //==============================================================================
    // What is worked out once: how the windows rise, by a sine and by Kaiser and Bessel's, and how high the line is that a number
    // in a packet stands for.
    struct Tables
    {
        static constexpr int highestNumber = 8191, highestPulses = 4 * 15; // and what pulses can add to it

        std::array<std::array<float, numLines>, 2> longRise {};
        std::array<std::array<float, numLines>, 2> steepRise {}; // as a short window, in the middle of a long one's
        std::array<std::array<float, numShortLines>, 2> shortRise {};
        std::array<float, highestNumber + highestPulses + 1> heights {};

        Tables()
        {
            fillSine (longRise[0]);
            fillKaiserBessel (longRise[1], 4.0);
            fillSine (shortRise[0]);
            fillKaiserBessel (shortRise[1], 6.0);

            for (std::size_t shape = 0; shape < 2; ++shape)
            {
                auto* const start = steepRise[shape].data() + (numLines - numShortLines) / 2;
                std::fill (std::copy (shortRise[shape].begin(), shortRise[shape].end(), start), steepRise[shape].data() + numLines, 1.0f);
            }

            for (std::size_t i = 0; i < heights.size(); ++i)
                heights[i] = (float) ((double) i * std::cbrt ((double) i));
        }

        static const Tables& get()
        {
            static const Tables tables;
            return tables;
        }

    private:
        template <std::size_t length>
        static void fillSine (std::array<float, length>& rise)
        {
            for (std::size_t i = 0; i < length; ++i)
                rise[i] = (float) std::sin (std::numbers::pi * ((double) i + 0.5) / (2.0 * (double) length));
        }

        // The square root of how much of Kaiser's window lies before each place.
        template <std::size_t length>
        static void fillKaiserBessel (std::array<float, length>& rise, double alpha)
        {
            std::array<double, length + 1> sums {};
            auto sum = 0.0;

            for (std::size_t i = 0; i <= length; ++i)
            {
                const auto place = 2.0 * (double) i / (double) length - 1.0;
                sum += getBessel (std::numbers::pi * alpha * std::sqrt (1.0 - place * place));
                sums[i] = sum;
            }

            for (std::size_t i = 0; i < length; ++i)
                rise[i] = (float) std::sqrt (sums[i] / sum);
        }

        // The modified Bessel function of order 0, by its series.
        static double getBessel (double x)
        {
            auto sum = 1.0, term = 1.0;

            for (auto i = 1.0; term > sum * 1.0e-17; ++i)
            {
                term *= x * x / (4.0 * i * i);
                sum += term;
            }

            return sum;
        }
    };

    // A level in quarters of an octave as a factor.
    float getFactor (int level) noexcept
    {
        constexpr float quarters[] { 1.0f, 1.18920712f, 1.41421356f, 1.68179283f };
        return std::ldexp (quarters[level & 3], level >> 2);
    }

    //==============================================================================
    // AAC's transform back from lines to sound, the inverse modified discrete cosine transform: from so many lines twice as many
    // samples, of which those in the middle hold all there is, and the others mirror them. By a complex transform of half as many
    // points as there are lines. The sound comes out at a float's height: in a packet, full scale is that of 16 bits.
    class LinesToSound
    {
    public:
        explicit LinesToSound (int ofLines)
            : count (ofLines),
              transform (std::countr_zero ((unsigned) ofLines) - 1),
              turns ((std::size_t) ofLines / 2),
              points (turns.size()),
              middle ((std::size_t) ofLines)
        {
            for (std::size_t i = 0; i < turns.size(); ++i)
            {
                const auto angle = -std::numbers::pi * (8.0 * (double) i + 1.0) / (8.0 * count);
                turns[i] = { (float) std::cos (angle), (float) std::sin (angle) };
            }
        }

        // Adds the sound to what is there, under a window that rises over its first half and falls over its second, as the one
        // given for that rises.
        void addTo (float* sound, const float* lines, const float* rise, const float* fall) noexcept
        {
            const auto half = count / 2, last = count - 1;
            const auto scale = 1.0f / (32768.0f * (float) count);

            for (int i = 0; i < half; ++i)
                points[(std::size_t) i] = multiply ({ lines[2 * i] * scale, lines[last - 2 * i] * scale }, turns[(std::size_t) i]);

            transform.perform (points.data(), points.data(), false);

            for (int i = 0; i < half; ++i)
            {
                const auto point = multiply (points[(std::size_t) i], turns[(std::size_t) i]);
                middle[(std::size_t) (2 * i)] = point.real();
                middle[(std::size_t) (last - 2 * i)] = -point.imag();
            }

            for (int i = 0; i < half; ++i)
            {
                sound[i] += middle[(std::size_t) (half + i)] * rise[i];
                sound[half + i] -= middle[(std::size_t) (last - i)] * rise[half + i];
                sound[count + i] -= middle[(std::size_t) (half - 1 - i)] * fall[last - i];
                sound[count + half + i] -= middle[(std::size_t) i] * fall[half - 1 - i];
            }
        }

    private:
        using Complex = devices::dsp::Fft::Complex;

        static Complex multiply (Complex a, Complex b) noexcept
        {
            return { a.real() * b.real() - a.imag() * b.imag(), a.real() * b.imag() + a.imag() * b.real() };
        }

        const int count;
        const devices::dsp::Fft transform;
        std::vector<Complex> turns, points;
        std::vector<float> middle;
    };

    //==============================================================================
    class AacDecoder final : public PacketDecoder
    {
    public:
        // The parts that a packet's sound is in, for so many channels; none for more than 5.1.
        static std::span<const Part> getParts (int numChannels) noexcept
        {
            static constexpr Part one[] { Part::channel }, two[] { Part::pair }, three[] { Part::channel, Part::pair },
                four[] { Part::channel, Part::pair, Part::channel }, five[] { Part::channel, Part::pair, Part::pair },
                six[] { Part::channel, Part::pair, Part::pair, Part::lowFrequency };
            static constexpr std::span<const Part> parts[] { {}, one, two, three, four, five, six };
            return numChannels >= 0 && numChannels <= mostChannels ? parts[numChannels] : std::span<const Part>();
        }

        AacDecoder (double rate, int ofRateIndex, int numChannels)
            : sampleRate (rate),
              rateIndex (ofRateIndex),
              parts (getParts (numChannels)),
              channels ((std::size_t) numChannels)
        {
        }

        Sound getSound() const noexcept override
        {
            return { .sampleRate = sampleRate,
                     .numChannels = (int) channels.size(),
                     .samplesPerPacket = numLines,
                     .bitsPerSample = 32,
                     .isFloat = true,
                     .packetsBefore = 1 };
        }

        bool leavesOut() const noexcept override { return hasUpperHalf; }

        void begin() noexcept override
        {
            for (auto& channel : channels)
            {
                channel.tail.fill (0.0f);
                channel.isTailSteepSided = false;
            }
        }

        bool decode (std::int64_t number, std::span<const std::uint8_t> packet, std::int32_t* const* destination) noexcept override
        {
            packetNumber = number;
            saysUpperHalf = false;
            BitReader bits (packet);
            const auto isWhole = readPacket (bits);
            hasUpperHalf = hasUpperHalf || (isWhole && saysUpperHalf); // a damaged packet may seem to say anything

            for (std::size_t i = 0; i < channels.size(); ++i)
            {
                auto& channel = channels[i];
                sound.fill (0.0f);

                if (isWhole)
                    addSound (channel);

                auto* const samples = destination[getChannelPlace ((int) i, (int) channels.size())];

                for (std::size_t sample = 0; sample < channel.tail.size(); ++sample)
                    samples[sample] = std::bit_cast<std::int32_t> (channel.tail[sample] + sound[sample]);

                std::copy_n (sound.begin() + numLines, numLines, channel.tail.begin());
                channel.isTailSteepSided = isWhole && channel.layout.isSteepSided;
            }

            return isWhole;
        }

    private:
        const double sampleRate;
        const int rateIndex;
        const std::span<const Part> parts;
        const Tables& tables = Tables::get();
        std::vector<Channel> channels; // in the packets' order
        LinesToSound fromLong { numLines }, fromShort { numShortLines };
        std::array<int, numLines> numbers {};     // what is written for a channel's lines
        std::array<float, 2 * numLines> sound {}; // of a channel's packet, the second half of which goes on into the next one
        std::int64_t packetNumber = 0;
        bool saysUpperHalf = false, hasUpperHalf = false; // the packet that is read, and the sound (leavesOut())

        bool readPacket (BitReader& bits) noexcept
        {
            std::size_t part = 0, channel = 0;

            while (! bits.hasRunOut())
            {
                switch (const auto next = (Part) bits.read (3))
                {
                    case Part::channel:
                    case Part::lowFrequency:
                    case Part::pair:
                        if (part == parts.size() || next != parts[part++])
                            return false;

                        bits.skip (4); // its number among those of its kind, which its place says too

                        if (next == Part::pair ? ! readPair (bits, channel) : ! readChannel (bits, channel, false, {}))
                            return false;

                        channel += next == Part::pair ? 2 : 1;
                        break;

                    case Part::data:
                        skipData (bits);
                        break;

                    case Part::filling:
                        readFilling (bits);
                        break;

                    case Part::end:
                        return part == parts.size() && ! bits.hasRunOut();

                    case Part::coupling: // no coder in use writes these in a file
                    case Part::layout:
                    default:
                        return false;
                }
            }

            return false;
        }

        void readFilling (BitReader& bits) noexcept
        {
            constexpr std::uint32_t upperHalf = 13, checkedUpperHalf = 14; // what may fill a packet: HE-AAC's, without a checksum or with
            const auto numBytes = readFillingSize (bits);

            if (const auto kind = bits.peek (4); numBytes > 0 && (kind == upperHalf || kind == checkedUpperHalf))
                saysUpperHalf = true;

            bits.skip (numBytes * 8);
        }

        //==============================================================================
        bool readPair (BitReader& bits, std::size_t first) noexcept
        {
            auto& leftOne = channels[first];
            auto& rightOne = channels[first + 1];
            const auto haveOneLayout = bits.readFlag();
            BandFlags together {}; // the bands written as the sum of both channels and their difference

            if (haveOneLayout)
            {
                if (! readLayout (bits, leftOne.layout))
                    return false;

                rightOne.layout = leftOne.layout;

                switch (bits.read (2))
                {
                    case 0:
                        break;

                    case 1:
                        for (int band = 0; band < leftOne.layout.countBands(); ++band)
                            together[(std::size_t) band] = bits.readFlag();

                        break;

                    case 2:
                        together.fill (true);
                        break;

                    default:
                        return false;
                }
            }

            if (! readChannel (bits, first, haveOneLayout, {}))
                return false;

            BandFlags asLeft {};

            for (std::size_t band = 0; band < together.size(); ++band)
                asLeft[band] = together[band] && leftOne.codings[band] == noise;

            return readChannel (bits, first + 1, haveOneLayout, asLeft) && joinPair (leftOne, rightOne, together);
        }

        // Takes apart the bands written together, and gives the right channel those it has from the left one. False where the two
        // have windows of another length, in which no band could be the other's.
        static bool joinPair (Channel& leftOne, Channel& rightOne, const BandFlags& together) noexcept
        {
            return rightOne.layout.forEachBand (
                [&] (std::size_t band, int from, int to)
                {
                    const auto coding = rightOne.codings[band];
                    auto* const leftLines = leftOne.lines.data();
                    auto* const rightLines = rightOne.lines.data();

                    if (isLeft (coding))
                    {
                        if (leftOne.layout.isShort() != rightOne.layout.isShort())
                            return false;

                        const auto isTurnedOver = (coding == leftTurnedOver) != together[band];
                        const auto factor = isTurnedOver ? -getFactor (rightOne.levels[band]) : getFactor (rightOne.levels[band]);

                        for (int line = from; line < to; ++line)
                            rightLines[line] = leftLines[line] * factor;
                    }
                    else if (together[band] && coding != noise && leftOne.codings[band] != noise)
                    {
                        for (int line = from; line < to; ++line)
                        {
                            const auto sum = leftLines[line], difference = rightLines[line];
                            leftLines[line] = sum + difference;
                            rightLines[line] = sum - difference;
                        }
                    }

                    return true;
                });
        }

        //==============================================================================
        // A channel's packet, up to its lines. The bands that are noise `asLeft` have the same noise as the channel before it.
        bool readChannel (BitReader& bits, std::size_t index, bool hasLayout, const BandFlags& asLeft) noexcept
        {
            auto& channel = channels[index];
            const auto level = (int) bits.read (8);

            if ((! hasLayout && ! readLayout (bits, channel.layout)) || ! readCodings (bits, channel)
                || ! readLevels (bits, channel, level))
                return false;

            std::array<Pulse, mostPulses> pulses {};

            if (bits.readFlag() && ! readPulses (bits, channel.layout, pulses))
                return false;

            channel.numShapers = 0;

            if (bits.readFlag() && ! readShapers (bits, channel))
                return false;

            if (bits.readFlag()) // a level that changes within the packet, which AAC-LC hasn't
                return false;

            if (! readNumbers (bits, channel))
                return false;

            makeLines (channel, index, pulses, asLeft);
            return true;
        }

        bool readLayout (BitReader& bits, Layout& layout) const noexcept
        {
            bits.skip (1);
            layout.windowing = (Windowing) bits.read (2);
            layout.isSteepSided = bits.readFlag();
            layout.bands = &aac::getBands (rateIndex, layout.isShort());
            layout.numGroups = 1;
            layout.groupLengths = { 1 };

            if (layout.isShort())
            {
                layout.numBands = (int) bits.read (4);

                for (int window = 1; window < numShortWindows; ++window)
                {
                    if (! bits.readFlag()) // not in one group with the window before
                        ++layout.numGroups;

                    ++layout.groupLengths[(std::size_t) layout.numGroups - 1];
                }
            }
            else
            {
                layout.numBands = (int) bits.read (6);

                if (bits.readFlag()) // told from the packets before, which AAC-LC isn't
                    return false;
            }

            return layout.numBands <= layout.bands->getNumBands();
        }

        // What each band's numbers are, in stretches of bands.
        static bool readCodings (BitReader& bits, Channel& channel) noexcept
        {
            const auto& layout = channel.layout;
            const auto lengthBits = layout.isShort() ? 3 : 5;
            const auto longest = (1 << lengthBits) - 1; // after which more of the length follows

            for (int group = 0; group < layout.numGroups; ++group)
            {
                for (int band = 0; band < layout.numBands;)
                {
                    const auto coding = (std::uint8_t) bits.read (4);
                    const auto start = band;

                    for (auto length = longest; length == longest && band <= layout.numBands; band += length)
                        length = (int) bits.read (lengthBits);

                    if (coding == reserved || band > layout.numBands || bits.hasRunOut())
                        return false;

                    std::fill_n (channel.codings.begin() + group * layout.numBands + start, band - start, coding);
                }
            }

            return true;
        }

        // How high each band's lines are, or its noise, or the left channel's lines for the right one: each by how it differs from
        // the last band before it that has the same.
        static bool readLevels (BitReader& bits, Channel& channel, int firstLevel) noexcept
        {
            auto lineLevel = firstLevel, noiseLevel = firstLevel - 90, leftLevel = 0;
            auto isFirstNoise = true;

            for (std::size_t band = 0; band < (std::size_t) channel.layout.countBands(); ++band)
            {
                const auto coding = channel.codings[band];

                if (coding == nothing)
                    continue;

                if (coding == noise && std::exchange (isFirstNoise, false))
                {
                    noiseLevel += (int) bits.read (9) - 256;
                    channel.levels[band] = std::clamp (noiseLevel, -100, 155);
                    continue;
                }

                const auto difference = aac::getScaleCodebook().read (bits)[0] - aac::scaleDifferenceOffset;

                if (coding == noise)
                {
                    noiseLevel += difference;
                    channel.levels[band] = std::clamp (noiseLevel, -100, 155);
                }
                else if (isLeft (coding))
                {
                    leftLevel += difference;
                    channel.levels[band] = std::clamp (-leftLevel, -100, 155);
                }
                else
                {
                    lineLevel += difference;

                    if (lineLevel < 0 || lineLevel > 255)
                        return false;

                    channel.levels[band] = lineLevel - 100;
                }
            }

            return true;
        }

        // What is added to some lines' numbers, which so needn't be in a codebook for higher ones.
        struct Pulse
        {
            int line = 0, height = 0;
        };

        static constexpr int mostPulses = 4;

        static bool readPulses (BitReader& bits, const Layout& layout, std::array<Pulse, mostPulses>& pulses) noexcept
        {
            const auto numPulses = bits.read (2) + 1;
            const auto band = (int) bits.read (6);

            if (layout.isShort() || band >= layout.bands->getNumBands())
                return false;

            int line = layout.bands->edges[(std::size_t) band];

            for (std::size_t i = 0; i < numPulses; ++i)
            {
                line += (int) bits.read (5);
                pulses[i] = { line, (int) bits.read (4) };
            }

            return line < numLines;
        }

        // The filters of temporal noise shaping, in each window from the highest band down.
        static bool readShapers (BitReader& bits, Channel& channel) noexcept
        {
            const auto isShort = channel.layout.isShort();
            const auto& bands = *channel.layout.bands;
            const auto highest = std::min (bands.numShaped, channel.layout.numBands);

            for (int window = 0; window < (isShort ? numShortWindows : 1); ++window)
            {
                const auto numFilters = (int) bits.read (isShort ? 1 : 2);

                if (numFilters == 0)
                    continue;

                const auto resolution = (int) bits.read (1) + 3; // in bits

                for (int filter = 0, top = bands.getNumBands(); filter < numFilters; ++filter)
                {
                    const auto bottom = std::max (0, top - (int) bits.read (isShort ? 4 : 6));
                    Shaper shaper;
                    shaper.order = (int) bits.read (isShort ? 3 : 5);
                    shaper.from = window * numShortLines + bands.edges[(std::size_t) std::min (bottom, highest)];
                    shaper.to = window * numShortLines + bands.edges[(std::size_t) std::min (top, highest)];
                    top = bottom;

                    if (shaper.order > highestShaperOrder)
                        return false;

                    if (shaper.order == 0)
                        continue;

                    shaper.isDownwards = bits.readFlag();
                    readFactors (bits, shaper, resolution);

                    if (shaper.from < shaper.to)
                        channel.shapers[(std::size_t) channel.numShapers++] = shaper;
                }
            }

            return true;
        }

        // A filter's factors, from its reflections, which are written as parts of a quarter circle.
        static void readFactors (BitReader& bits, Shaper& shaper, int resolution) noexcept
        {
            const auto numBits = resolution - (int) bits.read (1);
            std::array<double, highestShaperOrder> factors {};

            for (std::size_t i = 0; i < (std::size_t) shaper.order; ++i)
            {
                const auto number = bits.readSigned (numBits);
                const auto quarter = (double) (1 << (resolution - 1)) + (number < 0 ? 0.5 : -0.5);
                const auto reflection = std::sin (number / quarter * std::numbers::pi / 2.0);
                const auto before = factors;

                for (std::size_t j = 0; j < i; ++j)
                    factors[j] += reflection * before[i - 1 - j];

                factors[i] = reflection;
            }

            std::transform (factors.begin(), factors.end(), shaper.factors.begin(), [] (double factor) { return (float) factor; });
        }

        // What is written for the lines: whole numbers, four or two to a code.
        bool readNumbers (BitReader& bits, const Channel& channel) noexcept
        {
            constexpr int escapes = 11, escape = 16; // the codebook whose highest value says that the number follows
            numbers.fill (0);

            return channel.layout.forEachBand (
                [&] (std::size_t band, int from, int to)
                {
                    const auto coding = channel.codings[band];

                    if (! isLines (coding))
                        return true;

                    const auto& codebook = aac::getCodebook (coding);

                    for (int line = from; line < to; line += codebook.getNumValues())
                    {
                        const auto& values = codebook.read (bits);
                        const std::span group (numbers.data() + line, (std::size_t) codebook.getNumValues());
                        std::copy_n (values.begin(), group.size(), group.begin());

                        if (! codebook.hasSigns())
                            for (auto& number : group)
                                if (number != 0 && bits.readFlag())
                                    number = -number;

                        if (coding == escapes)
                            for (auto& number : group)
                                if (std::abs (number) == escape && ! readEscape (bits, number))
                                    return false;
                    }

                    return ! bits.hasRunOut();
                });
        }

        // A number too high for a codebook, whose sign is there already: its length in ones, and it without its highest bit.
        static bool readEscape (BitReader& bits, int& number) noexcept
        {
            auto numBits = 4;

            while (bits.readFlag())
                if (++numBits > 12)
                    return false;

            const auto height = (1 << numBits) + (int) bits.read (numBits);
            number = number < 0 ? -height : height;
            return true;
        }

        void makeLines (Channel& channel, std::size_t index, const std::array<Pulse, mostPulses>& pulses, const BandFlags& asLeft) noexcept
        {
            for (const auto& pulse : pulses)
            {
                auto& number = numbers[(std::size_t) pulse.line];
                number += number > 0 ? pulse.height : -pulse.height;
            }

            channel.lines.fill (0.0f);

            channel.layout.forEachBand (
                [&] (std::size_t band, int from, int to)
                {
                    const auto coding = channel.codings[band];

                    if (coding == noise)
                    {
                        makeNoise ({ channel.lines.data() + from, channel.lines.data() + to }, channel.levels[band],
                                   getSeed (asLeft[band] ? index - 1 : index, from));
                    }
                    else if (isLines (coding))
                    {
                        const auto factor = getFactor (channel.levels[band]);

                        for (auto line = (std::size_t) from; line < (std::size_t) to; ++line)
                        {
                            const auto height = tables.heights[(std::size_t) std::abs (numbers[line])] * factor;
                            channel.lines[line] = numbers[line] < 0 ? -height : height;
                        }
                    }

                    return true;
                });
        }

        // Noise of so much energy in all its lines together, the same from the same seed.
        static void makeNoise (std::span<float> lines, int level, std::uint32_t seed) noexcept
        {
            devices::dsp::Random random (seed);
            auto energy = 1.0e-30f;

            for (auto& line : lines)
            {
                line = random.nextBipolar();
                energy += line * line;
            }

            const auto factor = getFactor (level) / std::sqrt (energy);

            for (auto& line : lines)
                line *= factor;
        }

        // The seed of a band's noise, by where it is in the file, mixed, as seeds beside one another would begin alike.
        std::uint32_t getSeed (std::size_t channel, int line) const noexcept
        {
            auto seed =
                (((std::uint64_t) packetNumber * mostChannels + channel) * numLines + (std::uint64_t) line + 1) * 0x9e3779b97f4a7c15u;
            seed = (seed ^ (seed >> 30)) * 0xbf58476d1ce4e5b9u;
            seed = (seed ^ (seed >> 27)) * 0x94d049bb133111ebu;
            return (std::uint32_t) (seed >> 32);
        }

        //==============================================================================
        // Makes a channel's lines sound: both halves of the packet, of which the second lies under the next one's first.
        void addSound (Channel& channel) noexcept
        {
            runShapers (channel);
            const auto& layout = channel.layout;
            const auto before = (std::size_t) channel.isTailSteepSided, shape = (std::size_t) layout.isSteepSided;

            if (! layout.isShort())
            {
                const auto& rise = layout.windowing == Windowing::steepStart ? tables.steepRise : tables.longRise;
                const auto& fall = layout.windowing == Windowing::steepEnd ? tables.steepRise : tables.longRise;
                fromLong.addTo (sound.data(), channel.lines.data(), rise[before].data(), fall[shape].data());
                return;
            }

            for (int window = 0; window < numShortWindows; ++window)
                fromShort.addTo (sound.data() + (numLines - numShortLines) / 2 + window * numShortLines,
                                 channel.lines.data() + window * numShortLines, tables.shortRise[window == 0 ? before : shape].data(),
                                 tables.shortRise[shape].data());
        }

        // Takes from each line what a filter makes of those it has gone over before.
        static void runShapers (Channel& channel) noexcept
        {
            for (int i = 0; i < channel.numShapers; ++i)
            {
                const auto& shaper = channel.shapers[(std::size_t) i];
                const auto step = shaper.isDownwards ? -1 : 1;
                auto* line = channel.lines.data() + (shaper.isDownwards ? shaper.to - 1 : shaper.from);

                for (int done = 0; done < shaper.to - shaper.from; ++done, line += step)
                    for (int back = 1; back <= std::min (done, shaper.order); ++back)
                        *line -= line[-back * step] * shaper.factors[(std::size_t) back - 1];
            }
        }
    };
} // namespace

std::unique_ptr<PacketDecoder> makeAacDecoder (std::span<const std::uint8_t> setup, M4aProblem& problem)
{
    // The forms of AAC, by the number that MPEG-4 gives each.
    constexpr int main = 1, lowComplexity = 2, upperHalf = 5, parametricStereo = 29, unified = 42;
    BitReader bits (setup);

    const auto readForm = [&bits]
    {
        const auto form = (int) bits.read (5);
        return form == 31 ? 32 + (int) bits.read (6) : form;
    };

    const auto form = readForm();
    auto rateIndex = (int) bits.read (4);
    auto sampleRate = 0.0;

    if (rateIndex == 15)
    {
        sampleRate = bits.read (24);
        rateIndex = aac::findRateIndex (sampleRate);
    }
    else if (rateIndex < (int) aac::sampleRates.size())
    {
        sampleRate = aac::sampleRates[(std::size_t) rateIndex];
    }

    const auto numChannels = (int) bits.read (4);

    if (bits.hasRunOut() || sampleRate <= 0.0)
    {
        problem = { M4aProblem::Kind::damaged };
        return {};
    }

    const auto isIn = [&problem] (const auto& coding)
    {
        problem = { M4aProblem::Kind::coding, coding };
        return std::unique_ptr<PacketDecoder>();
    };

    if (form == upperHalf || form == parametricStereo)
        return isIn (words::codings::highEfficiency);

    if (form == unified)
        return isIn (words::codings::unified);

    if (form == main)
        return isIn (words::codings::main);

    if (form != lowComplexity || bits.readFlag()) // or packets of 960 samples
        return isIn (words::codings::otherAac);

    if (bits.readFlag()) // it leans on another track's sound, by so many samples
        bits.skip (14);

    bits.skip (1);

    if (AacDecoder::getParts (numChannels).empty())
    {
        problem = { numChannels == 0 ? M4aProblem::Kind::layout : M4aProblem::Kind::channels }; // none: a layout of its own follows
        return {};
    }

    // HE-AAC that a decoder of AAC-LC can play the lower half of says so after all this.
    for (constexpr std::uint32_t mark = 0x2b7; ! bits.hasRunOut(); bits.skip (1))
    {
        if (bits.peek (11) == mark)
        {
            bits.skip (11);

            if (readForm() == upperHalf && bits.readFlag())
                return isIn (words::codings::highEfficiency);

            break;
        }
    }

    return std::make_unique<AacDecoder> (sampleRate, rateIndex, numChannels);
}
} // namespace phazite
