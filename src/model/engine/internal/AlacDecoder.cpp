// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AlacDecoder.h"

#include "BitReader.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <vector>

namespace phazite
{
namespace
{
    // What a file says of its packets, in Apple's own order.
    struct Setup
    {
        std::uint32_t samplesPerPacket = 0;
        int bitsPerSample = 0;
        std::uint32_t growth = 0;    // how fast the numbers' mean follows them
        std::uint32_t firstMean = 0; // which each packet's numbers begin at
        int mostLowBits = 0;         // of a number, besides those that are counted
        int numChannels = 0;
        double sampleRate = 0.0;
    };

    constexpr std::uint32_t mostSamples = 16384; // in a packet; coders write 4096

    // The sums here are of numbers without a sign, as they may go over in a damaged packet, which those with one may not.
    std::uint32_t asBits (std::int32_t value) noexcept
    {
        return (std::uint32_t) value;
    }

    class AlacDecoder final : public PacketDecoder
    {
    public:
        explicit AlacDecoder (const Setup& ofFile)
            : setup (ofFile)
        {
            for (auto& samples : together)
                samples.resize (setup.samplesPerPacket);
        }

        Sound getSound() const noexcept override
        {
            return { .sampleRate = setup.sampleRate,
                     .numChannels = setup.numChannels,
                     .samplesPerPacket = (int) setup.samplesPerPacket,
                     .bitsPerSample = setup.bitsPerSample == 20 ? 24 : setup.bitsPerSample,
                     .isFloat = false,
                     .packetsBefore = 0 };
        }

        void begin() noexcept override {}

        bool decode (std::int64_t, std::span<const std::uint8_t> packet, std::int32_t* const* destination) noexcept override
        {
            BitReader bits (packet);

            if (readPacket (bits, destination))
                return true;

            for (int channel = 0; channel < setup.numChannels; ++channel)
                std::fill_n (destination[channel], setup.samplesPerPacket, 0);

            return false;
        }

        int countSamples (std::span<const std::uint8_t> packet) const noexcept override
        {
            BitReader bits (packet);
            const auto part = (Part) bits.read (3);
            const auto isSound = part == Part::channel || part == Part::lowFrequency || part == Part::pair;
            const auto numSamples = readBeginning (bits).numSamples;
            return (int) (isSound && ! bits.hasRunOut() ? std::min (numSamples, setup.samplesPerPacket) : setup.samplesPerPacket);
        }

    private:
        static constexpr std::size_t highestOrder = 31;

        // How a channel's samples are worked out from those before them.
        struct Predictor
        {
            bool isOfDifferences = false; // of which those of the samples are the sums
            int shift = 0;                // of the factors, which are whole numbers
            std::uint32_t growth = 0;
            std::size_t order = 0;
            std::array<std::int16_t, highestOrder> factors {};
        };

        const Setup setup;
        std::array<std::vector<std::int32_t>, 2> together; // the channels of a pair, or one

        bool readPacket (BitReader& bits, std::int32_t* const* destination) noexcept
        {
            for (int channel = 0; ! bits.hasRunOut();)
            {
                switch (const auto next = (Part) bits.read (3))
                {
                    case Part::channel:
                    case Part::lowFrequency:
                    case Part::pair:
                    {
                        const auto numTogether = next == Part::pair ? 2 : 1;

                        if (channel + numTogether > setup.numChannels || ! readSamples (bits, (std::size_t) numTogether))
                            return false;

                        for (int i = 0; i < numTogether; ++i)
                            std::ranges::transform (together[(std::size_t) i], destination[getChannelPlace (channel++, setup.numChannels)],
                                                    [this] (std::int32_t sample)
                                                    { return (std::int32_t) (asBits (sample) << (32 - setup.bitsPerSample)); });

                        break;
                    }

                    case Part::data:
                        skipData (bits);
                        break;

                    case Part::filling:
                        bits.skip (readFillingSize (bits) * 8);
                        break;

                    case Part::end:
                        return channel == setup.numChannels && ! bits.hasRunOut();

                    case Part::coupling: // Apple Lossless has neither
                    case Part::layout:
                    default:
                        return false;
                }
            }

            return false;
        }

        // What the samples of one channel or of a pair's two begin with.
        struct Beginning
        {
            std::uint32_t numSamples = 0;
            int numLowBits = 0; // of each sample, which are written as they are
            bool isPlain = false;
        };

        Beginning readBeginning (BitReader& bits) const noexcept
        {
            bits.skip (4 + 12); // its number among those of its kind, and zeros
            const auto isShorter = bits.readFlag();
            Beginning beginning;
            beginning.numLowBits = (int) bits.read (2) * 8;
            beginning.isPlain = bits.readFlag();
            beginning.numSamples = isShorter ? bits.read (32) : setup.samplesPerPacket;
            return beginning;
        }

        // The samples of one channel or of a pair's two, silent after the file's last.
        bool readSamples (BitReader& bits, std::size_t numTogether) noexcept
        {
            const auto [numSamples, numLowBits, isPlain] = readBeginning (bits);

            if (numSamples > setup.samplesPerPacket)
                return false;

            for (auto& samples : together)
                std::fill (samples.begin() + numSamples, samples.end(), 0);

            if (isPlain)
            {
                for (std::size_t i = 0; i < numSamples; ++i)
                    for (std::size_t channel = 0; channel < numTogether; ++channel)
                        together[channel][i] = bits.readSigned (setup.bitsPerSample);

                return ! bits.hasRunOut();
            }

            const auto numBits = setup.bitsPerSample - numLowBits + (int) numTogether - 1; // a pair's are a sum and a difference
            const auto mixShift = (int) bits.read (8);
            const auto mixShare = bits.readSigned (8);

            if (numBits < 1 || numBits > 32 || mixShift > 31)
                return false;

            std::array<Predictor, 2> predictors;

            for (std::size_t channel = 0; channel < numTogether; ++channel)
                readPredictor (bits, predictors[channel]);

            auto lowBits = bits;
            bits.skip ((std::size_t) numSamples * numTogether * (std::size_t) numLowBits);

            for (std::size_t channel = 0; channel < numTogether; ++channel)
            {
                const std::span samples (together[channel].data(), numSamples);

                if (! readDifferences (bits, samples, predictors[channel].growth, numBits))
                    return false;

                predict (samples, predictors[channel], numBits);
            }

            for (std::size_t i = 0; i < numSamples; ++i)
            {
                if (numTogether == 2 && mixShare != 0)
                {
                    const auto difference = asBits (together[1][i]);
                    const auto left =
                        asBits (together[0][i]) + difference - asBits ((std::int32_t) (asBits (mixShare) * difference) >> mixShift);
                    together[0][i] = (std::int32_t) left;
                    together[1][i] = (std::int32_t) (left - difference);
                }

                if (numLowBits > 0)
                    for (std::size_t channel = 0; channel < numTogether; ++channel)
                        together[channel][i] = (std::int32_t) ((asBits (together[channel][i]) << numLowBits) | lowBits.read (numLowBits));
            }

            return true;
        }

        void readPredictor (BitReader& bits, Predictor& predictor) const noexcept
        {
            predictor.isOfDifferences = bits.read (4) != 0;
            predictor.shift = (int) bits.read (4);
            predictor.growth = setup.growth * bits.read (3) / 4;
            predictor.order = bits.read (5);

            for (std::size_t i = 0; i < predictor.order; ++i)
                predictor.factors[i] = (std::int16_t) bits.readSigned (16);
        }

        // What the samples differ by from what is foretold of them, in numbers that take as few bits as those before them were high,
        // and zeros in a row as one number.
        bool readDifferences (BitReader& bits, std::span<std::int32_t> differences, std::uint32_t growth, int numBits) const noexcept
        {
            constexpr std::uint32_t highest = 0xffff; // that the mean follows
            auto mean = setup.firstMean;
            auto isAfterZeros = 0u; // where the next number isn't one, and so is written one lower

            for (std::size_t i = 0; i < differences.size();)
            {
                const auto numLowBits = std::min (setup.mostLowBits, std::bit_width ((mean >> 9) + 3) - 1);
                const auto written = readNumber (bits, numLowBits, (1u << numLowBits) - 1, numBits);
                const auto number = written + isAfterZeros;
                differences[i++] = (std::int32_t) ((number >> 1) ^ (0u - (number & 1))); // by turns up and down
                mean = written > highest ? highest : mean + growth * number - ((growth * mean) >> 9);
                isAfterZeros = 0;

                if (bits.hasRunOut())
                    return false;

                if (mean < 128 && i < differences.size())
                {
                    const auto numRowBits = std::countl_zero (mean) - 24 + (int) ((mean + 16) >> 6);
                    const auto step = ((1u << numRowBits) - 1) & ((1u << setup.mostLowBits) - 1);
                    const auto numZeros = readNumber (bits, numRowBits, step, 16);

                    if (numZeros > differences.size() - i)
                        return false;

                    std::fill_n (differences.begin() + (std::ptrdiff_t) i, numZeros, 0);
                    i += numZeros;
                    isAfterZeros = 1;
                    mean = 0;
                }
            }

            return ! bits.hasRunOut();
        }

        // A number as so many steps, counted in ones, and the rest in bits, the last of which is left out where the others are
        // zeros; or, after nine ones, in all its bits.
        static std::uint32_t readNumber (BitReader& bits, int numLowBits, std::uint32_t step, int numBits) noexcept
        {
            constexpr int mostSteps = 9;
            const auto numSteps = std::countl_one (bits.peek (mostSteps) << (32 - mostSteps));

            if (numSteps == mostSteps)
            {
                bits.skip (mostSteps);
                return bits.read (numBits);
            }

            bits.skip ((std::size_t) numSteps + 1);
            const auto rest = bits.peek (numLowBits);
            bits.skip ((std::size_t) (rest > 1 ? numLowBits : numLowBits - 1));
            return (std::uint32_t) numSteps * step + (rest > 1 ? rest - 1 : 0);
        }

        // Makes samples of what they differ by, in place.
        static void predict (std::span<std::int32_t> samples, Predictor& predictor, int numBits) noexcept
        {
            const auto cut = [spare = 32 - numBits] (std::uint32_t sample) { return (std::int32_t) (sample << spare) >> spare; };
            const auto addUp = [&] (std::size_t end)
            {
                for (std::size_t i = 1; i < end; ++i)
                    samples[i] = cut (asBits (samples[i]) + asBits (samples[i - 1]));
            };

            if (predictor.isOfDifferences)
                addUp (samples.size());

            if (predictor.order == highestOrder) // which stands for a sum
                addUp (samples.size());

            if (predictor.order == 0 || predictor.order == highestOrder)
                return;

            const auto order = predictor.order;
            const auto half = predictor.shift > 0 ? 1u << (predictor.shift - 1) : 0u;
            addUp (std::min (order + 1, samples.size()));

            for (auto i = order + 1; i < samples.size(); ++i)
            {
                const auto difference = samples[i];
                const auto oldest = asBits (samples[i - order - 1]);
                auto sum = half;

                for (std::size_t back = 0; back < order; ++back)
                    sum += asBits (predictor.factors[back]) * (asBits (samples[i - 1 - back]) - oldest);

                samples[i] = cut (asBits (difference) + oldest + asBits ((std::int32_t) sum >> predictor.shift));

                // Each factor moves a step towards where it would have foretold this sample better, from the oldest one's on, until
                // that makes up for what it was off by.
                const auto direction = difference > 0 ? 1 : -1;
                auto left = asBits (difference);

                for (auto back = order; back > 0 && (std::int32_t) (left * asBits (direction)) > 0; --back)
                {
                    const auto apart = (std::int32_t) (oldest - asBits (samples[i - back]));
                    const auto step = apart == 0 ? 0 : (apart > 0 ? direction : -direction);
                    auto& factor = predictor.factors[back - 1];
                    factor = (std::int16_t) (factor - step);
                    left -=
                        (std::uint32_t) (order + 1 - back) * asBits ((std::int32_t) (asBits (apart) * asBits (step)) >> predictor.shift);
                }
            }
        }
    };
} // namespace

std::unique_ptr<PacketDecoder> makeAlacDecoder (std::span<const std::uint8_t> bytes, M4aProblem& problem)
{
    BitReader bits (bytes);
    Setup setup;
    setup.samplesPerPacket = bits.read (32);
    bits.skip (8); // the least version of a decoder that can read it
    setup.bitsPerSample = (int) bits.read (8);
    setup.growth = bits.read (8);
    setup.firstMean = bits.read (8);
    setup.mostLowBits = (int) bits.read (8);
    setup.numChannels = (int) bits.read (8);
    bits.skip (16 + 32 + 32); // the longest row of zeros, the largest packet and the bit rate
    setup.sampleRate = bits.read (32);

    const auto depth = setup.bitsPerSample;
    const auto isKnown = (depth == 16 || depth == 20 || depth == 24 || depth == 32) && setup.samplesPerPacket > 0
                         && setup.samplesPerPacket <= mostSamples && setup.mostLowBits > 0 && setup.mostLowBits < 32
                         && setup.numChannels > 0 && setup.sampleRate > 0.0;

    if (bits.hasRunOut() || ! isKnown)
        problem = { M4aProblem::Kind::damaged };
    else if (setup.numChannels > 6)
        problem = { M4aProblem::Kind::channels };
    else
        return std::make_unique<AlacDecoder> (setup);

    return {};
}
} // namespace phazite
