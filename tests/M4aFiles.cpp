// SPDX-License-Identifier: AGPL-3.0-or-later
#include "M4aFiles.h"
#include "model/engine/internal/AacTables.h"
#include "model/engine/internal/BitReader.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <map>
#include <numbers>
#include <string_view>
#include <utility>

namespace phazite::test::m4a
{
void BitWriter::write (std::uint32_t value, int numBits)
{
    for (int bit = numBits - 1; bit >= 0; --bit)
    {
        if (numFree == 0)
        {
            bytes.push_back (0);
            numFree = 8;
        }

        --numFree;
        bytes.back() = (std::uint8_t) (bytes.back() | (((value >> bit) & 1u) << numFree));
    }
}

void BitWriter::write (const Bytes& more)
{
    for (const auto byte : more)
        write (byte, 8);
}

void BitWriter::fillByte()
{
    numFree = 0;
}

//==============================================================================
namespace
{
    Bytes join (std::initializer_list<Bytes> parts)
    {
        Bytes joined;

        for (const auto& part : parts)
            joined.insert (joined.end(), part.begin(), part.end());

        return joined;
    }

    // Numbers of so many bits each.
    Bytes numbers (std::initializer_list<juce::int64> values, int numBits = 32)
    {
        BitWriter bits;

        for (const auto value : values)
        {
            if (numBits > 32)
                bits.write ((std::uint32_t) ((std::uint64_t) value >> 32), numBits - 32);

            bits.write ((std::uint32_t) value, std::min (numBits, 32));
        }

        return bits.getBytes();
    }

    Bytes letters (const char* text)
    {
        return { text, text + std::strlen (text) };
    }

    Bytes zeros (int numBytes)
    {
        return Bytes ((std::size_t) numBytes);
    }

    // A box with a version and flags.
    Bytes makeFullBox (const char* name, const Bytes& inside, int version = 0, int flags = 0)
    {
        return makeBox (name, join ({ numbers ({ ((juce::int64) version << 24) | flags }), inside }));
    }

    // The times of a box of that version: two of when it was made, and another after what comes between.
    int getTimeBits (int version)
    {
        return version == 1 ? 64 : 32;
    }

    constexpr int filesTimeScale = 600; // parts of a second, as QuickTime's files have it

    int getTimeScale (const Track& track)
    {
        return track.timeScale > 0 ? track.timeScale : track.sampleRate;
    }

    // How long the file says a packet lasts, most of them, and all of them together.
    int getTimeOf (const Track& track, std::size_t packet)
    {
        if (! track.lasting.empty())
            return track.lasting[packet];

        return packet + 1 == track.packets.size() && track.samplesInLast > 0 ? track.samplesInLast : track.samplesPerPacket;
    }

    int getTimeOfMost (const Track& track)
    {
        return track.lasting.empty() ? track.samplesPerPacket : track.lasting.front();
    }

    int countTime (const Track& track)
    {
        auto time = 0;

        for (std::size_t packet = 0; packet < track.packets.size(); ++packet)
            time += getTimeOf (track, packet);

        return time;
    }

    // How many packets each of a track's chunks has.
    std::vector<int> getChunks (const Track& track, const Form& form)
    {
        std::vector<int> chunks;

        for (int left = (int) track.packets.size(); left > 0; left -= chunks.back())
            chunks.push_back (std::min (left, form.packetsInChunks[std::min (chunks.size(), form.packetsInChunks.size() - 1)]));

        return chunks;
    }

    bool isOtherFrom (const Track& track, std::size_t packet)
    {
        return ! track.otherDescription.empty() && packet >= (std::size_t) track.otherFrom;
    }

    // The tables of a track whose sound begins at a place in the file.
    Bytes makeTables (const Track& track, const Form& form, juce::int64 place)
    {
        const auto inTables = form.pieces == Form::Pieces::none;
        const auto numPackets = inTables ? track.packets.size() : 0;
        const auto chunks = inTables ? getChunks (track, form) : std::vector<int>();
        const auto isShort = form.sizes == Form::Sizes::inShort;
        Bytes times, sizes, rows, places;
        int numTimes = 0, numRows = 0;

        for (std::size_t first = 0, next = 0; first < numPackets; first = next)
        {
            while (next < numPackets && getTimeOf (track, next) == getTimeOf (track, first))
                ++next;

            times = join ({ times, numbers ({ (juce::int64) (next - first), getTimeOf (track, first) }) });
            ++numTimes;
        }

        std::size_t packet = 0;
        auto descriptionBefore = 1;

        for (std::size_t chunk = 0; chunk < chunks.size(); ++chunk)
        {
            const auto description = isOtherFrom (track, packet) ? 2 : 1;

            if (chunk == 0 || chunks[chunk] != chunks[chunk - 1] || description != descriptionBefore)
            {
                rows = join ({ rows, numbers ({ (juce::int64) chunk + 1, chunks[chunk], description }) });
                descriptionBefore = description;
                ++numRows;
            }

            places = join ({ places, numbers ({ place }, form.hasFarPlaces ? 64 : 32) });

            for (int i = 0; i < chunks[chunk]; ++i)
            {
                const auto size = (juce::int64) track.packets[packet++].size();
                sizes = join ({ sizes, numbers ({ size }, isShort ? 16 : 32) });
                place += size;
            }
        }

        const auto count = (juce::int64) numPackets;
        const auto isOnce = form.sizes == Form::Sizes::once && count > 0;
        const auto sizesBox = isOnce ? makeFullBox ("stsz", numbers ({ (juce::int64) track.packets[0].size(), count }))
                                     : makeFullBox (isShort ? "stz2" : "stsz", join ({ numbers ({ isShort ? 16 : 0, count }), sizes }));
        return makeBox (
            "stbl",
            join ({ makeFullBox (
                        "stsd", join ({ numbers ({ track.otherDescription.empty() ? 1 : 2 }), track.description, track.otherDescription })),
                    makeFullBox ("stts", join ({ numbers ({ numTimes }), times })),
                    makeFullBox ("stsc", join ({ numbers ({ numRows }), rows })), sizesBox,
                    makeFullBox (form.hasFarPlaces ? "co64" : "stco", join ({ numbers ({ (juce::int64) chunks.size() }), places })) }));
    }

    Bytes makeTrack (const Track& track, const Form& form, int number, juce::int64 place)
    {
        const auto timeBits = getTimeBits (form.version);
        const auto seconds = (double) countTime (track) / getTimeScale (track);
        const auto length = form.pieces == Form::Pieces::none ? (juce::int64) std::llround (seconds * filesTimeScale) : 0;
        Bytes edits;

        for (const auto& edit : track.edits)
            edits = join ({ edits, numbers ({ (juce::int64) std::llround (edit.seconds * filesTimeScale), edit.start }, timeBits),
                            numbers ({ 0x10000 }) });

        const auto header = join ({ numbers ({ 0, 0 }, timeBits), numbers ({ number, 0 }), numbers ({ length }, timeBits), zeros (60) });
        const auto mediaHeader = join ({ numbers ({ 0, 0 }, timeBits), numbers ({ getTimeScale (track) }),
                                         numbers ({ form.pieces == Form::Pieces::none ? countTime (track) : 0 }, timeBits), zeros (4) });
        return makeBox (
            "trak",
            join ({ makeFullBox ("tkhd", header, form.version, track.isOn ? 7 : 6),
                    edits.empty() ? Bytes()
                                  : makeBox ("edts", makeFullBox ("elst", join ({ numbers ({ (juce::int64) track.edits.size() }), edits }),
                                                                  form.version)),
                    makeBox ("mdia",
                             join ({ makeFullBox ("mdhd", mediaHeader, form.version),
                                     makeFullBox ("hdlr", join ({ zeros (4), letters (track.kind), zeros (13) })),
                                     makeBox ("minf", join ({ makeFullBox ("smhd", zeros (4)), makeTables (track, form, place) })) })) }));
    }

    // Apple's programs' note of the silence around a sound.
    Bytes makeGapNote (const juce::String& text)
    {
        const auto note =
            makeBox ("----", join ({ makeFullBox ("mean", letters ("com.apple.iTunes")), makeFullBox ("name", letters ("iTunSMPB")),
                                     makeBox ("data", join ({ numbers ({ 1, 0 }), letters (text.toRawUTF8()) })) }));
        const auto other =
            makeBox ("----", join ({ makeFullBox ("mean", letters ("com.apple.iTunes")), makeFullBox ("name", letters ("iTunNORM")),
                                     makeBox ("data", join ({ numbers ({ 1, 0 }), letters (" 1 2 3 4") })) }));
        return makeBox ("udta", makeFullBox ("meta", join ({ makeFullBox ("hdlr", join ({ zeros (4), letters ("mdirappl"), zeros (9) })),
                                                             makeBox ("ilst", join ({ other, note, other })) })));
    }

    Bytes makeOutline (const std::vector<Track>& tracks, const Form& form, juce::int64 place)
    {
        const auto timeBits = getTimeBits (form.version);
        auto inside = makeFullBox (
            "mvhd", join ({ numbers ({ 0, 0 }, timeBits), numbers ({ filesTimeScale }), numbers ({ 0 }, timeBits), zeros (80) }),
            form.version);
        auto number = 0;

        for (const auto& track : tracks)
        {
            inside = join ({ inside, makeTrack (track, form, ++number, place) });

            for (const auto& packet : track.packets)
                place += (juce::int64) packet.size();
        }

        if (form.pieces != Form::Pieces::none)
        {
            Bytes defaults;
            number = 0;

            for (const auto& track : tracks)
            {
                const auto isOnce = form.sizes == Form::Sizes::once && ! track.packets.empty();
                const auto isPerPiece = form.sizes == Form::Sizes::oncePerPiece; // where each piece says otherwise
                defaults =
                    join ({ defaults, makeFullBox ("trex", numbers ({ ++number, isPerPiece ? 2 : 1, isPerPiece ? 7 : getTimeOfMost (track),
                                                                      isOnce ? (juce::int64) track.packets[0].size() : 0, 0 })) });
            }

            inside = join ({ inside, makeBox ("mvex", defaults) });
        }

        return makeBox ("moov", form.gapNote.isEmpty() ? inside : join ({ inside, makeGapNote (form.gapNote) }));
    }

    // The box around the sound.
    Bytes makeSoundBox (const Bytes& sound, const Form& form)
    {
        const auto size = (juce::int64) sound.size();

        switch (form.length)
        {
            case Form::Length::inLong:
                return join ({ numbers ({ 1 }), letters ("mdat"), numbers ({ size + 16 }, 64), sound });

            case Form::Length::toEnd:
                return join ({ numbers ({ 0 }), letters ("mdat"), sound });

            case Form::Length::inShort:
            default:
                return makeBox ("mdat", sound);
        }
    }

    juce::int64 getSoundStart (const Form& form)
    {
        return (juce::int64) makeSoundBox ({}, form).size();
    }

    // A piece of the file with its own outline, which begins at a place: some of each track's packets.
    Bytes makePiece (const std::vector<Track>& tracks, const Form& form, std::size_t from, juce::int64 start)
    {
        using Pieces = Form::Pieces;
        using Sizes = Form::Sizes;
        const auto isSecond = from / (std::size_t) form.packetsInPiece % 2 != 0; // by turns
        Bytes piece, sound;

        // Twice, as the places are known once it is known how long the piece's outline is.
        for (int round = 0; round < 2; ++round)
        {
            const auto begins = (juce::int64) piece.size() + getSoundStart (form); // the sound, from the piece's start
            Bytes inside = makeFullBox ("mfhd", numbers ({ 1 }));
            sound.clear();

            for (std::size_t i = 0; i < tracks.size(); ++i)
            {
                const auto& track = tracks[i];
                const auto to = std::min (track.packets.size(), from + (std::size_t) form.packetsInPiece);

                if (from >= to)
                    continue;

                // What is said of all its packets in this piece.
                constexpr int hasBase = 1, hasDescription = 2, hasTime = 8, hasSize = 16, isFromHere = 0x20000;
                const auto place = begins + (juce::int64) sound.size();
                const auto isOther = isOtherFrom (track, from), isOnce = form.sizes == Sizes::oncePerPiece;
                auto flags = form.pieces == Pieces::fromFile ? hasBase : form.pieces == Pieces::fromPiece ? isFromHere : 0;
                auto header = numbers ({ (juce::int64) i + 1 });

                if (flags == hasBase)
                    header = join ({ header, numbers ({ start + place }, 64) });

                if (isOther || isOnce)
                {
                    flags |= hasDescription;
                    header = join ({ header, numbers ({ isOther ? 2 : 1 }) });
                }

                if (isOnce)
                {
                    flags |= hasTime | hasSize;
                    header = join ({ header, numbers ({ getTimeOfMost (track), (juce::int64) track.packets[from].size() }) });
                }

                // And of each.
                constexpr int hasPlace = 1, hasFirstKind = 4, hasTimes = 0x100, hasSizes = 0x200, hasKinds = 0x400, hasDelays = 0x800;
                auto haveTimes = false;

                for (auto packet = from; packet < to; ++packet)
                    haveTimes = haveTimes || getTimeOf (track, packet) != getTimeOfMost (track);

                const auto isFirst = form.pieces == Pieces::fromPiece || (form.pieces == Pieces::fromLast && sound.empty());
                const auto has = (isFirst ? hasPlace : 0) | (haveTimes ? hasTimes : 0) | (form.sizes == Sizes::ofEach ? hasSizes : 0)
                                 | (form.saysMore ? (isSecond ? hasFirstKind : hasKinds) | hasDelays : 0);
                auto run = numbers ({ (juce::int64) (to - from) });

                for (const auto& [flag, value] : { std::pair (hasPlace, place), { hasFirstKind, 0x2000000 } })
                    if ((has & flag) != 0)
                        run = join ({ run, numbers ({ value }) });

                for (auto packet = from; packet < to; ++packet)
                {
                    const std::pair<int, juce::int64> ofPacket[] { { hasTimes, getTimeOf (track, packet) },
                                                                   { hasSizes, (juce::int64) track.packets[packet].size() },
                                                                   { hasKinds, 0x2000000 },
                                                                   { hasDelays, 0 } };

                    for (const auto& [flag, value] : ofPacket)
                        if ((has & flag) != 0)
                            run = join ({ run, numbers ({ value }) });

                    sound = join ({ sound, track.packets[packet] });
                }

                inside = join (
                    { inside, makeBox ("traf", join ({ makeFullBox ("tfhd", header, 0, flags), makeFullBox ("trun", run, 0, has) })) });
            }

            piece = makeBox ("moof", inside);
        }

        return join ({ piece, makeSoundBox (sound, form) });
    }
} // namespace

Bytes makeBox (const char* name, const Bytes& inside)
{
    return join ({ numbers ({ (juce::int64) inside.size() + 8 }), letters (name), inside });
}

juce::MemoryBlock makeFile (const std::vector<Track>& tracks, const Form& form)
{
    auto file = makeBox ("ftyp", join ({ letters ("M4A "), numbers ({ 0 }), letters ("M4A mp42isom") }));
    const auto toBlock = [&file] { return juce::MemoryBlock (file.data(), file.size()); };

    if (form.pieces != Form::Pieces::none)
    {
        file = join ({ file, makeOutline (tracks, form, 0) });
        std::size_t most = 0;

        for (const auto& track : tracks)
            most = std::max (most, track.packets.size());

        for (std::size_t from = 0; from < most; from += (std::size_t) form.packetsInPiece)
            file = join ({ file, makePiece (tracks, form, from, (juce::int64) file.size()) });

        return toBlock();
    }

    Bytes sound;

    for (const auto& track : tracks)
        for (const auto& packet : track.packets)
            sound = join ({ sound, packet });

    const auto start = (juce::int64) file.size() + getSoundStart (form);
    const auto outline = makeOutline (tracks, form, start + (form.isOutlineLast ? 0 : (juce::int64) makeOutline (tracks, form, 0).size()));
    const auto soundBox = makeSoundBox (sound, form);
    file = form.isOutlineLast ? join ({ file, soundBox, outline }) : join ({ file, outline, soundBox });
    return toBlock();
}

void makeEvenlyLong (Track& track)
{
    std::size_t longest = 0;

    for (const auto& packet : track.packets)
        longest = std::max (longest, packet.size());

    for (auto& packet : track.packets)
        packet.resize (longest);
}

Bytes describe (const char* coding, const Bytes& inside, int version)
{
    const auto base = join ({ zeros (6), numbers ({ 1, version, 0 }, 16), zeros (4), numbers ({ version == 2 ? 3 : 2, 16, 0, 0 }, 16),
                              numbers ({ version == 2 ? 0x10000 : 44100LL << 16 }) });

    if (version == 0)
        return makeBox (coding, join ({ base, inside }));

    // More numbers, and a box of QuickTime's own around what the decoder begins with, after an empty one of the coding's name where
    // that is MPEG-4's.
    const auto more = version == 1 ? numbers ({ 1024, 0, 0, 2 }) : numbers ({ 72, 0x40e58880, 0, 2, 0x7f000000, 0, 0, 0, 1024 });
    const auto before = std::string_view (coding) == "mp4a" ? makeBox (coding, zeros (4)) : Bytes();
    return makeBox (
        coding, join ({ base, more, makeBox ("wave", join ({ makeBox ("frma", letters (coding)), before, inside, numbers ({ 8, 0 }) })) }));
}

Bytes makeMpeg4Setup (const Bytes& setup, int coding, bool hasLongSizes)
{
    // Each says how long it is in seven bits to a byte, in as many as it takes, or in all four.
    const auto part = [hasLongSizes] (int kind, const Bytes& inside)
    {
        const auto size = (juce::int64) inside.size();
        auto written = numbers ({ size & 0x7f }, 8);

        for (int shift = 7; shift < 28; shift += 7)
            if (hasLongSizes || size >> shift != 0)
                written = join ({ numbers ({ 0x80 | ((size >> shift) & 0x7f) }, 8), written });

        return join ({ numbers ({ kind }, 8), written, inside });
    };

    const auto decoder = part (4, join ({ numbers ({ coding, 0x15, 0, 0, 0 }, 8), zeros (8), part (5, setup) }));
    return makeFullBox ("esds", part (3, join ({ numbers ({ 1 }, 16), numbers ({ 0 }, 8), decoder, part (6, numbers ({ 2 }, 8)) })));
}

Bytes makeAacSetup (int rateIndex, int numChannels, int form)
{
    BitWriter bits;
    bits.write ((std::uint32_t) form, 5);
    bits.write ((std::uint32_t) rateIndex, 4);
    bits.write ((std::uint32_t) numChannels, 4);
    bits.write (0, 3);
    return bits.getBytes();
}

//==============================================================================
namespace
{
    // The code of each thing that a codebook can say, found by reading every code of it in turn.
    struct Code
    {
        std::uint32_t code = 0;
        int length = 0;
    };

    using Codes = std::map<aac::Codebook::Values, Code>;

    Codes findCodes (const aac::Codebook& codebook)
    {
        Codes codes;

        for (std::uint64_t next = 0; next < (std::uint64_t) 1 << 32;)
        {
            const auto bytes = join ({ numbers ({ (juce::int64) next }), zeros (4) });
            BitReader bits (bytes);
            const auto values = codebook.read (bits);
            const auto length = (int) bits.getPlace();
            codes[values] = { (std::uint32_t) (next >> (32 - length)), length };
            next += (std::uint64_t) 1 << (32 - length);
        }

        return codes;
    }

    const Codes& getCodes (int codebook)
    {
        static const auto all = []
        {
            std::vector<Codes> codes { findCodes (aac::getScaleCodebook()) };

            for (int number = 1; number <= 11; ++number)
                codes.push_back (findCodes (aac::getCodebook (number)));

            return codes;
        }();
        return all[(std::size_t) codebook];
    }

    void writeCode (BitWriter& bits, int codebook, const aac::Codebook::Values& values)
    {
        const auto& code = getCodes (codebook).at (values);
        bits.write (code.code, code.length);
    }

    void writeDifference (BitWriter& bits, int difference)
    {
        writeCode (bits, 0, { (std::int8_t) (difference + aac::scaleDifferenceOffset) });
    }

    constexpr int noise = 13, leftTurnedOver = 14, asLeft = 15, escapes = 11, escape = 16;

    bool isLines (const AacBand& band)
    {
        return band.coding > 0 && band.coding <= escapes;
    }

    // The lines of a band in a window, among the packet's 1024.
    struct Lines
    {
        int from = 0, to = 0;
    };

    // Calls a function with each band of a layout's groups in each window, its place among all, and which window of its group's it
    // is.
    template <typename Function>
    void forEachBand (const AacLayout& layout, int rateIndex, Function&& function)
    {
        const auto& bands = aac::getBands (rateIndex, layout.isShort());
        auto window = 0;

        for (std::size_t group = 0; group < layout.groups.size(); window += layout.groups[group++])
            for (int band = 0; band < layout.numBands; ++band)
                for (int i = 0; i < layout.groups[group]; ++i)
                    function (group * (std::size_t) layout.numBands + (std::size_t) band, i,
                              Lines { (window + i) * 128 + bands.edges[(std::size_t) band],
                                      (window + i) * 128 + bands.edges[(std::size_t) band + 1] });
    }

    void writeLayout (BitWriter& bits, const AacLayout& layout)
    {
        bits.write (0, 1);
        bits.write ((std::uint32_t) layout.windows, 2);
        bits.writeFlag (layout.isSteepSided);
        bits.write ((std::uint32_t) layout.numBands, layout.isShort() ? 4 : 6);

        if (! layout.isShort())
        {
            bits.writeFlag (false);
            return;
        }

        for (std::size_t group = 0; group < layout.groups.size(); ++group)
            for (int i = group == 0 ? 1 : 0; i < layout.groups[group]; ++i)
                bits.writeFlag (i > 0);
    }

    void writeNumbers (BitWriter& bits, const AacBand& band, int from, int count)
    {
        const auto& codebook = aac::getCodebook (band.coding);
        const auto numTogether = codebook.getNumValues();

        for (int start = from; start < from + count; start += numTogether)
        {
            aac::Codebook::Values values {};

            for (int i = 0; i < numTogether; ++i)
            {
                const auto number = band.numbers[(std::size_t) (start + i)];
                values[(std::size_t) i] =
                    (std::int8_t) (codebook.hasSigns() ? number : std::min (std::abs (number), band.coding == escapes ? escape : 127));
            }

            writeCode (bits, band.coding, values);

            if (! codebook.hasSigns())
                for (int i = 0; i < numTogether; ++i)
                    if (const auto number = band.numbers[(std::size_t) (start + i)]; number != 0)
                        bits.writeFlag (number < 0);

            for (int i = 0; i < numTogether && band.coding == escapes; ++i)
            {
                const auto height = std::abs (band.numbers[(std::size_t) (start + i)]);

                if (height < escape)
                    continue;

                auto numBits = 4;

                for (; height >> (numBits + 1) != 0; ++numBits)
                    bits.writeFlag (true);

                bits.writeFlag (false);
                bits.write ((std::uint32_t) height, numBits); // without its highest bit
            }
        }
    }

    void writeChannel (BitWriter& bits, const AacChannel& channel, int rateIndex, bool hasLayout)
    {
        const auto& layout = channel.layout;
        const auto isShort = layout.isShort();
        const auto firstLines = std::find_if (channel.bands.begin(), channel.bands.end(), isLines);
        const auto firstLevel = firstLines != channel.bands.end() ? firstLines->level : 100;
        bits.write ((std::uint32_t) firstLevel, 8);

        if (! hasLayout)
            writeLayout (bits, layout);

        // How the bands are coded, as many together as are alike.
        const auto lengthBits = isShort ? 3 : 5;
        const auto longest = (1 << lengthBits) - 1;

        for (std::size_t group = 0; group < layout.groups.size(); ++group)
        {
            const auto* const bands = channel.bands.data() + group * (std::size_t) layout.numBands;

            for (int band = 0; band < layout.numBands;)
            {
                auto count = 1;

                while (band + count < layout.numBands && bands[band + count].coding == bands[band].coding)
                    ++count;

                bits.write ((std::uint32_t) bands[band].coding, 4);

                for (auto rest = count;; rest -= longest)
                {
                    bits.write ((std::uint32_t) std::min (rest, longest), lengthBits);

                    if (rest < longest)
                        break;
                }

                band += count;
            }
        }

        auto lineLevel = firstLevel, leftLevel = 0;
        std::optional<int> noiseLevel;

        for (const auto& band : channel.bands)
        {
            if (band.coding == 0)
                continue;

            if (band.coding == noise && ! noiseLevel.has_value())
                bits.write ((std::uint32_t) (band.level - (firstLevel - 90) + 256), 9);
            else
                writeDifference (bits, band.level - (band.coding == noise ? *noiseLevel : isLines (band) ? lineLevel : leftLevel));

            if (band.coding == noise)
                noiseLevel = band.level;
            else
                (isLines (band) ? lineLevel : leftLevel) = band.level;
        }

        bits.writeFlag (! channel.pulses.empty());

        if (! channel.pulses.empty())
        {
            bits.write ((std::uint32_t) channel.pulses.size() - 1, 2);
            bits.write ((std::uint32_t) channel.pulseBand, 6);

            for (const auto& pulse : channel.pulses)
            {
                bits.write ((std::uint32_t) pulse.distance, 5);
                bits.write ((std::uint32_t) pulse.height, 4);
            }
        }

        bits.writeFlag (! channel.shapers.empty());

        for (const auto& window : channel.shapers)
        {
            bits.write ((std::uint32_t) window.filters.size(), isShort ? 1 : 2);

            if (window.filters.empty())
                continue;

            bits.writeFlag (window.isFine);

            for (const auto& filter : window.filters)
            {
                bits.write ((std::uint32_t) filter.numBands, isShort ? 4 : 6);
                bits.write ((std::uint32_t) filter.reflections.size(), isShort ? 3 : 5);

                if (filter.reflections.empty())
                    continue;

                bits.writeFlag (filter.isDownwards);
                bits.writeFlag (filter.isCoarse);

                for (const auto reflection : filter.reflections)
                    bits.write ((std::uint32_t) reflection, (window.isFine ? 4 : 3) - (filter.isCoarse ? 1 : 0));
            }
        }

        bits.writeFlag (channel.isSteered);
        forEachBand (layout, rateIndex,
                     [&] (std::size_t band, int window, Lines lines)
                     {
                         if (isLines (channel.bands[band]))
                             writeNumbers (bits, channel.bands[band], window * (lines.to - lines.from), lines.to - lines.from);
                     });
    }
} // namespace

Bytes writeAac (const AacPacket& packet, int rateIndex)
{
    BitWriter bits;
    std::array<int, 4> numbersUsed {};

    for (const auto& part : packet)
    {
        const auto isPair = part.channels.size() == 2;
        const auto kind = (std::size_t) (isPair ? 1 : part.isLowFrequency ? 3 : 0);
        bits.write ((std::uint32_t) kind, 3);
        bits.write ((std::uint32_t) numbersUsed[kind]++, 4);

        if (isPair)
        {
            bits.writeFlag (part.haveOneLayout);

            if (part.haveOneLayout)
            {
                writeLayout (bits, part.channels[0].layout);
                const auto numTogether = std::count (part.together.begin(), part.together.end(), true);
                const auto areAll = numTogether == (std::ptrdiff_t) part.together.size();
                bits.write (numTogether == 0 ? 0u : areAll ? 2u : 1u, 2);

                if (numTogether > 0 && ! areAll)
                    for (const auto isTogether : part.together)
                        bits.writeFlag (isTogether);
            }
        }

        for (const auto& channel : part.channels)
            writeChannel (bits, channel, rateIndex, isPair && part.haveOneLayout);
    }

    bits.write (7, 3);
    return bits.getBytes();
}

//==============================================================================
namespace
{
    using Spectrum = std::vector<double>;

    constexpr int numLines = 1024;

    double getHeight (int number, int level)
    {
        const auto height = std::pow (std::abs ((double) number), 4.0 / 3.0) * std::pow (2.0, (level - 100) / 4.0);
        return number < 0 ? -height : height;
    }

    // What the numbers of a channel's packet stand for, each by itself.
    Spectrum getLines (const AacChannel& channel, int rateIndex)
    {
        std::vector<int> written ((std::size_t) numLines);
        Spectrum lines ((std::size_t) numLines);
        const auto forLines = [&] (auto&& function)
        {
            forEachBand (channel.layout, rateIndex,
                         [&] (std::size_t band, int window, Lines inWindow)
                         {
                             if (isLines (channel.bands[band]))
                                 for (int line = inWindow.from; line < inWindow.to; ++line)
                                     function (channel.bands[band], (std::size_t) line,
                                               (std::size_t) (window * (inWindow.to - inWindow.from) + line - inWindow.from));
                         });
        };

        forLines ([&] (const AacBand& band, std::size_t line, std::size_t number) { written[line] = band.numbers[number]; });
        int place = aac::getBands (rateIndex, channel.layout.isShort()).edges[(std::size_t) channel.pulseBand];

        for (const auto& pulse : channel.pulses)
        {
            place += pulse.distance;
            auto& number = written[(std::size_t) place];
            number += number > 0 ? pulse.height : -pulse.height;
        }

        forLines ([&] (const AacBand& band, std::size_t line, std::size_t) { lines[line] = getHeight (written[line], band.level); });
        return lines;
    }

    void joinPair (const AacPart& part, std::vector<Spectrum>& lines, int rateIndex)
    {
        const auto& ofRight = part.channels[1];
        forEachBand (ofRight.layout, rateIndex,
                     [&] (std::size_t band, int, Lines inWindow)
                     {
                         const auto isTogether = band < part.together.size() && part.together[band];
                         const auto coding = ofRight.bands[band].coding;

                         for (auto line = (std::size_t) inWindow.from; line < (std::size_t) inWindow.to; ++line)
                         {
                             const auto one = lines[0][line], other = lines[1][line];

                             if (coding >= leftTurnedOver)
                             {
                                 const auto sign = (coding == asLeft ? 1.0 : -1.0) * (isTogether ? -1.0 : 1.0);
                                 lines[1][line] = one * sign * std::pow (0.5, ofRight.bands[band].level / 4.0);
                             }
                             else if (isTogether)
                             {
                                 lines[0][line] = one + other;
                                 lines[1][line] = one - other;
                             }
                         }
                     });
    }

    // Temporal noise shaping, as the standard writes it down.
    void shape (const AacChannel& channel, Spectrum& lines, int rateIndex)
    {
        const auto& bands = aac::getBands (rateIndex, channel.layout.isShort());
        const auto highest = std::min (bands.numShaped, channel.layout.numBands);

        for (std::size_t window = 0; window < channel.shapers.size(); ++window)
        {
            const auto& shapers = channel.shapers[window];

            for (int i = 0, top = bands.getNumBands(); i < (int) shapers.filters.size(); ++i)
            {
                const auto& filter = shapers.filters[(std::size_t) i];
                const auto bottom = std::max (0, top - filter.numBands);
                const auto start = (int) window * 128 + bands.edges[(std::size_t) std::min (bottom, highest)];
                const auto end = (int) window * 128 + bands.edges[(std::size_t) std::min (top, highest)];
                top = bottom;

                std::vector<double> factors { 1.0 };
                const auto steps = (double) (1 << (shapers.isFine ? 3 : 2));

                for (const auto number : filter.reflections)
                {
                    const auto reflection = std::sin (number / ((number >= 0 ? steps - 0.5 : steps + 0.5) / (std::numbers::pi / 2.0)));
                    const auto before = factors;
                    factors.push_back (reflection);

                    for (std::size_t j = 1; j + 1 < factors.size(); ++j)
                        factors[j] = before[j] + reflection * before[before.size() - j];
                }

                const auto step = filter.isDownwards ? -1 : 1;
                auto line = filter.isDownwards ? end - 1 : start;

                for (int done = 0; done < end - start; ++done, line += step)
                    for (int back = 1; back < (int) factors.size() && back <= done; ++back)
                        lines[(std::size_t) line] -= factors[(std::size_t) back] * lines[(std::size_t) (line - back * step)];
            }
        }
    }

    // How a window of so many samples rises over its first half.
    std::vector<double> makeRise (int numSamples, bool isSteepSided)
    {
        const auto half = numSamples / 2;
        std::vector<double> rise ((std::size_t) half);

        if (! isSteepSided)
        {
            for (int i = 0; i < half; ++i)
                rise[(std::size_t) i] = std::sin (std::numbers::pi / numSamples * (i + 0.5));

            return rise;
        }

        const auto alpha = numSamples == 2048 ? 4.0 : 6.0;
        const auto getKaiser = [&] (int i)
        {
            const auto quarter = half / 2.0, place = (i - quarter) / quarter;
            const auto x = std::numbers::pi * alpha * std::sqrt (std::max (0.0, 1.0 - place * place));
            auto sum = 0.0, term = 1.0;

            for (int k = 1; k < 80; ++k)
            {
                sum += term;
                term *= (x / 2.0) * (x / 2.0) / ((double) k * k);
            }

            return sum;
        };

        auto all = 0.0, sum = 0.0;

        for (int i = 0; i <= half; ++i)
            all += getKaiser (i);

        for (int i = 0; i < half; ++i)
        {
            sum += getKaiser (i);
            rise[(std::size_t) i] = std::sqrt (sum / all);
        }

        return rise;
    }

    // The inverse transform as it is defined, a cosine for each line and sample, under a window.
    void addSound (const double* lines, int count, const std::vector<double>& rise, const std::vector<double>& fall, double* sound)
    {
        const auto numSamples = 2 * count, turn = 4 * numSamples;
        std::vector<double> cosines ((std::size_t) turn);

        for (int i = 0; i < turn; ++i)
            cosines[(std::size_t) i] = std::cos (std::numbers::pi * i / (2.0 * numSamples));

        for (int n = 0; n < numSamples; ++n)
        {
            auto sum = 0.0;

            for (int k = 0; k < count; ++k)
                if (! juce::exactlyEqual (lines[k], 0.0))
                    sum += lines[k] * cosines[(std::size_t) ((2 * n + count + 1) * (2 * k + 1) % turn)];

            sound[n] += sum * 2.0 / numSamples * (n < count ? rise[(std::size_t) n] : fall[(std::size_t) (numSamples - 1 - n)]);
        }
    }

    // A long window's side that is steep: a short window's in its middle.
    std::vector<double> makeSteep (bool isSteepSided)
    {
        std::vector<double> rise ((std::size_t) 448);
        const auto middle = makeRise (256, isSteepSided);
        rise.insert (rise.end(), middle.begin(), middle.end());
        rise.resize ((std::size_t) numLines, 1.0);
        return rise;
    }
} // namespace

std::vector<std::vector<double>> playAac (const std::vector<AacPacket>& packets, int rateIndex)
{
    std::vector<std::vector<double>> sound;
    std::vector<bool> wasSteepSided;

    for (std::size_t i = 0; i < packets.size(); ++i)
    {
        std::size_t index = 0;

        for (const auto& part : packets[i])
        {
            std::vector<Spectrum> lines;

            for (const auto& channel : part.channels)
                lines.push_back (getLines (channel, rateIndex));

            if (part.channels.size() == 2)
                joinPair (part, lines, rateIndex);

            for (std::size_t ofPart = 0; ofPart < part.channels.size(); ++ofPart, ++index)
            {
                const auto& channel = part.channels[ofPart];
                const auto& layout = channel.layout;
                shape (channel, lines[ofPart], rateIndex);

                if (index == sound.size())
                {
                    sound.emplace_back ((packets.size() + 1) * (std::size_t) numLines);
                    wasSteepSided.push_back (false);
                }

                auto* const place = sound[index].data() + i * (std::size_t) numLines;
                const auto before = (bool) wasSteepSided[index];

                if (layout.isShort())
                    for (int window = 0; window < 8; ++window)
                        addSound (lines[ofPart].data() + window * 128, 128, makeRise (256, window == 0 ? before : layout.isSteepSided),
                                  makeRise (256, layout.isSteepSided), place + 448 + window * 128);
                else
                    addSound (lines[ofPart].data(), numLines, layout.windows == 3 ? makeSteep (before) : makeRise (2048, before),
                              layout.windows == 1 ? makeSteep (layout.isSteepSided) : makeRise (2048, layout.isSteepSided), place);

                wasSteepSided[index] = layout.isSteepSided;
            }
        }
    }

    for (auto& channel : sound)
    {
        channel.resize (packets.size() * (std::size_t) numLines);

        for (auto& sample : channel)
            sample /= 32768.0;
    }

    return sound;
}

//==============================================================================
namespace
{
    int pick (juce::Random& random, int from, int to)
    {
        return from + random.nextInt (to - from + 1);
    }

    // Windows that can follow those of the packet before, as each of two that overlap is steep where the other one is.
    AacLayout makeRandomLayout (juce::Random& random, int rateIndex, int windowsBefore, bool isPlain)
    {
        const auto wasSteepAtEnd = windowsBefore == 1 || windowsBefore == 2;
        AacLayout layout;
        layout.windows = isPlain ? 0 : (wasSteepAtEnd ? 2 : 0) + random.nextInt (2);
        layout.isSteepSided = ! isPlain && random.nextBool();
        const auto numBands = aac::getBands (rateIndex, layout.isShort()).getNumBands();
        layout.numBands = random.nextInt (4) == 0 ? numBands : random.nextInt (numBands + 1);

        if (layout.isShort())
        {
            layout.groups.clear();

            for (int left = 8; left > 0; left -= layout.groups.back())
                layout.groups.push_back (pick (random, 1, left));
        }

        return layout;
    }

    // A channel's bands in stretches of a coding, with numbers as high as it goes; the left channel's only where it may be.
    std::vector<AacBand> makeRandomBands (juce::Random& random, const AacLayout& layout, int rateIndex, bool canBeLeft)
    {
        std::vector<AacBand> bands ((std::size_t) layout.countBands());
        auto level = pick (random, 90, 130), leftLevel = 0, coding = 0;
        constexpr int highest[] { 0, 1, 1, 2, 2, 4, 4, 7, 7, 12, 12, 8191 };

        for (auto& band : bands)
        {
            if (random.nextInt (3) == 0)
                coding = canBeLeft && random.nextInt (4) == 0 ? pick (random, leftTurnedOver, asLeft) : random.nextInt (12);

            band.coding = coding;

            if (coding >= leftTurnedOver)
                band.level = leftLevel = juce::jlimit (-40, 40, leftLevel + pick (random, -12, 12));
            else if (coding > 0)
                band.level = level = juce::jlimit (40, 180, level + pick (random, -20, 20));
        }

        forEachBand (layout, rateIndex,
                     [&] (std::size_t index, int, Lines lines)
                     {
                         auto& band = bands[index];
                         const auto most = isLines (band) ? highest[band.coding] : 0;

                         for (int line = lines.from; line < lines.to; ++line)
                         {
                             const auto usual = most == 8191 ? random.nextInt (8) == 0 ? 8191 : 20 : most;
                             band.numbers.push_back (random.nextInt (3) == 0 ? 0 : pick (random, -usual, usual));
                         }
                     });
        return bands;
    }

    std::vector<AacShapers> makeRandomShapers (juce::Random& random, const AacLayout& layout, int rateIndex)
    {
        const auto numBands = aac::getBands (rateIndex, layout.isShort()).getNumBands();
        std::vector<AacShapers> shapers ((std::size_t) (layout.isShort() ? 8 : 1));

        for (auto& window : shapers)
        {
            window.isFine = random.nextBool();
            window.filters.resize ((std::size_t) random.nextInt (layout.isShort() ? 2 : 4));

            for (auto& filter : window.filters)
            {
                filter.numBands = random.nextInt (std::min (numBands + 4, layout.isShort() ? 16 : 64));
                filter.isDownwards = random.nextBool();
                filter.isCoarse = random.nextBool();
                filter.reflections.resize ((std::size_t) random.nextInt (layout.isShort() ? 8 : 13));
                const auto highest = window.isFine ? 3 : 1; // up to some six tenths

                for (auto& reflection : filter.reflections)
                    reflection = pick (random, -highest, highest);
            }
        }

        return shapers;
    }

    // Pulses, where all of them come to be on lines that a codebook has.
    void addRandomPulses (juce::Random& random, AacChannel& channel, int rateIndex)
    {
        const auto& edges = aac::getBands (rateIndex, false).edges;
        channel.pulseBand = random.nextInt (std::max (1, channel.layout.numBands));
        int place = edges[(std::size_t) channel.pulseBand];
        std::vector<AacPulse> pulses ((std::size_t) pick (random, 1, 4));

        for (auto& pulse : pulses)
        {
            pulse = { random.nextInt (32), random.nextInt (16) };
            place += pulse.distance;
            const auto band = std::upper_bound (edges.begin(), edges.end(), place) - edges.begin() - 1;

            if (band >= channel.layout.numBands || ! isLines (channel.bands[(std::size_t) band]))
                return;
        }

        channel.pulses = pulses;
    }

    AacPacket makeAac (juce::Random& random, int rateIndex, int numChannels, const AacPacket& before, bool isPlain)
    {
        // The parts that each number of channels is written in.
        static const std::vector<std::vector<int>> parts { {}, { 1 }, { 2 }, { 1, 2 }, { 1, 2, 1 }, { 1, 2, 2 }, { 1, 2, 2, 1 } };
        AacPacket packet;

        for (const auto numInPart : parts[(std::size_t) numChannels])
        {
            const auto getWindowsBefore = [&, index = packet.size()] (std::size_t channel)
            { return before.empty() ? 0 : before[index].channels[channel].layout.windows; };

            AacPart part;
            part.isLowFrequency = packet.size() == 3;
            part.haveOneLayout = numInPart == 2 && getWindowsBefore (0) == getWindowsBefore (1) && random.nextInt (4) > 0;

            for (int i = 0; i < numInPart; ++i)
            {
                AacChannel channel;
                channel.layout = i > 0 && part.haveOneLayout
                                     ? part.channels[0].layout
                                     : makeRandomLayout (random, rateIndex, getWindowsBefore ((std::size_t) i), isPlain);
                channel.bands = makeRandomBands (random, channel.layout, rateIndex, i > 0 && part.haveOneLayout && ! isPlain);

                if (! isPlain && random.nextBool())
                    channel.shapers = makeRandomShapers (random, channel.layout, rateIndex);

                if (! isPlain && ! channel.layout.isShort() && random.nextBool())
                    addRandomPulses (random, channel, rateIndex);

                part.channels.push_back (std::move (channel));
            }

            if (part.haveOneLayout && ! isPlain)
            {
                const auto how = random.nextInt (3); // none, all or some

                for (int i = 0; i < part.channels[0].layout.countBands(); ++i)
                    part.together.push_back (how == 1 || (how == 2 && random.nextBool()));
            }

            packet.push_back (std::move (part));
        }

        return packet;
    }
} // namespace

std::vector<AacPacket> makeRandomAac (juce::Random& random, int rateIndex, int numChannels, int numPackets, bool isPlain)
{
    std::vector<AacPacket> packets;

    for (int i = 0; i < numPackets; ++i)
        packets.push_back (makeAac (random, rateIndex, numChannels, packets.empty() ? AacPacket() : packets.back(), isPlain));

    return packets;
}

//==============================================================================
Bytes describeLossless (const Lossless& form, int version)
{
    const auto setup = join ({ numbers ({ form.samplesPerPacket }),
                               numbers ({ 0, form.bitsPerSample, form.growth, form.firstMean, form.mostLowBits, form.numChannels }, 8),
                               numbers ({ 255 }, 16), numbers ({ 0, 0, form.sampleRate }) });
    return describe ("alac", makeFullBox ("alac", setup), version);
}

namespace
{
    std::uint32_t asBits (int value)
    {
        return (std::uint32_t) value;
    }

    // A number of so many bits, which those above say nothing of.
    int cut (std::uint32_t value, int numBits)
    {
        return (int) (value << (32 - numBits)) >> (32 - numBits);
    }

    int countLowBits (std::uint32_t value)
    {
        auto count = 0;

        for (; value > 1; value >>= 1)
            ++count;

        return count;
    }

    // Writes numbers that are low more often than high, each in as few bits as the mean of those before asks for, and rows of zeros.
    void writeDifferences (BitWriter& bits, const std::vector<int>& differences, std::uint32_t growth, int numBits, const Lossless& form)
    {
        const auto write = [&bits] (std::uint32_t number, int numLowBits, std::uint32_t step, int numWholeBits)
        {
            const auto steps = number / step, rest = number % step;

            if (steps >= 9)
            {
                bits.write (0x1ff, 9);
                bits.write (number, numWholeBits);
                return;
            }

            for (std::uint32_t i = 0; i < steps; ++i)
                bits.writeFlag (true);

            bits.writeFlag (false);

            if (numLowBits > 1)
                bits.write (rest == 0 ? 0 : rest + 1, rest == 0 ? numLowBits - 1 : numLowBits);
        };

        auto mean = (std::uint32_t) form.firstMean;
        auto isAfterZeros = 0u;

        for (std::size_t i = 0; i < differences.size();)
        {
            const auto numLowBits = std::min (form.mostLowBits, countLowBits ((mean >> 9) + 3));
            const auto difference = differences[i++];
            const auto number = difference >= 0 ? asBits (difference) << 1 : (asBits (-(difference + 1)) << 1) + 1;
            const auto written = number - isAfterZeros;
            write (written, numLowBits, (1u << numLowBits) - 1, numBits);
            mean = written > 0xffff ? 0xffff : mean + growth * number - ((growth * mean) >> 9);
            isAfterZeros = 0;

            if (mean >= 128 || i == differences.size())
                continue;

            std::uint32_t row = 0;

            while (i + row < differences.size() && row < 0xffff && differences[i + row] == 0)
                ++row;

            const auto numRowBits = 7 - (mean > 0 ? countLowBits (mean) : -1) + (int) ((mean + 16) >> 6);
            write (row, numRowBits, ((1u << numRowBits) - 1) & ((1u << form.mostLowBits) - 1), 16);
            i += row;
            isAfterZeros = 1;
            mean = 0;
        }
    }

    // What a channel's samples are off from what those before them foretell, by factors that learn as they go.
    std::vector<int> findDifferences (const std::vector<int>& samples, std::vector<int> factors, int shift, int numBits)
    {
        const auto order = factors.size();
        std::vector<int> differences (samples.size());

        for (std::size_t i = 0; i < samples.size(); ++i)
        {
            if (order == 0 || i == 0)
            {
                differences[i] = samples[i];
                continue;
            }

            if (order == 31 || i <= order)
            {
                differences[i] = cut (asBits (samples[i]) - asBits (samples[i - 1]), numBits);
                continue;
            }

            const auto oldest = asBits (samples[i - order - 1]);
            std::uint32_t sum = 1u << (shift - 1);

            for (std::size_t back = 1; back <= order; ++back)
                sum += asBits (factors[back - 1]) * (asBits (samples[i - back]) - oldest);

            const auto difference = cut (asBits (samples[i]) - oldest - asBits ((int) sum >> shift), numBits);
            differences[i] = difference;
            auto left = asBits (difference);

            for (auto back = order; back >= 1 && difference != 0; --back)
            {
                const auto apart = (int) (oldest - asBits (samples[i - back]));
                const auto sign = (apart > 0 ? 1 : apart < 0 ? -1 : 0) * (difference > 0 ? 1 : -1);
                factors[back - 1] = cut (asBits (factors[back - 1] - sign), 16);
                left -= asBits ((int) (order + 1 - back)) * asBits ((int) (asBits (sign) * asBits (apart)) >> shift);

                if (difference > 0 ? (int) left <= 0 : (int) left >= 0)
                    break;
            }
        }

        return differences;
    }

    // One channel's or a pair's part of a packet.
    void writePart (BitWriter& bits, std::vector<std::vector<int>> samples, const Lossless& form, juce::Random& random, bool isShorter)
    {
        const auto numTogether = samples.size();
        const auto numSamples = samples[0].size();
        const auto isPlain = random.nextInt (6) == 0;
        auto numLowBits = 0;

        if (! isPlain && form.bitsPerSample > 20)
            numLowBits = form.bitsPerSample == 32 ? pick (random, 1, 2) * 8 : random.nextInt (3) * 8;

        bits.write (0, 4 + 12);
        bits.writeFlag (isShorter);
        bits.write ((std::uint32_t) numLowBits / 8, 2);
        bits.writeFlag (isPlain);

        if (isShorter)
            bits.write ((std::uint32_t) numSamples, 32);

        if (isPlain)
        {
            for (std::size_t i = 0; i < numSamples; ++i)
                for (const auto& channel : samples)
                    bits.write (asBits (channel[i]), form.bitsPerSample);

            return;
        }

        BitWriter lowBits;

        for (std::size_t i = 0; i < numSamples && numLowBits > 0; ++i)
            for (auto& channel : samples)
            {
                lowBits.write (asBits (channel[i]), numLowBits);
                channel[i] >>= numLowBits;
            }

        const auto mixShift = random.nextInt (5), mixShare = random.nextInt (4) == 0 ? 0 : random.nextInt ((1 << mixShift) + 1);

        if (numTogether == 2 && mixShare != 0)
            for (std::size_t i = 0; i < numSamples; ++i)
            {
                const auto one = (juce::int64) samples[0][i], other = (juce::int64) samples[1][i];
                samples[0][i] = (int) ((mixShare * one + ((1 << mixShift) - mixShare) * other) >> mixShift);
                samples[1][i] = (int) (one - other);
            }

        bits.write ((std::uint32_t) mixShift, 8);
        bits.write ((std::uint32_t) mixShare, 8);
        const auto numBits = form.bitsPerSample - numLowBits + (int) numTogether - 1;
        std::vector<std::vector<int>> differences;
        std::vector<std::uint32_t> growths;

        for (const auto& channel : samples)
        {
            constexpr int orders[] { 0, 4, 8, 16, 30, 31 };
            const auto order = orders[random.nextInt (6)], shift = pick (random, 4, 12), share = pick (random, 1, 7);
            const auto isOfDifferences = random.nextInt (4) == 0;
            std::vector<int> factors;

            for (int i = 0; i < order; ++i)
                factors.push_back (i == 0 ? 1 << shift : pick (random, -64, 64)); // it goes on about as it was

            differences.push_back (findDifferences (channel, factors, shift, numBits));
            growths.push_back ((std::uint32_t) (form.growth * share / 4));

            if (isOfDifferences)
                for (auto i = numSamples; i > 1; --i)
                    differences.back()[i - 1] = cut (asBits (differences.back()[i - 1]) - asBits (differences.back()[i - 2]), numBits);

            bits.write (isOfDifferences ? 15 : 0, 4);
            bits.write ((std::uint32_t) shift, 4);
            bits.write ((std::uint32_t) share, 3);
            bits.write ((std::uint32_t) order, 5);

            for (const auto factor : factors)
                bits.write ((std::uint32_t) factor, 16);
        }

        // The low bits begin wherever the numbers before them end.
        for (std::size_t i = 0; i < numSamples * numTogether && numLowBits > 0; ++i)
        {
            const auto& bytes = lowBits.getBytes();
            const auto at = i * (std::size_t) numLowBits / 8;
            bits.write (bytes[at], 8);

            if (numLowBits == 16)
                bits.write (bytes[at + 1], 8);
        }

        for (std::size_t channel = 0; channel < numTogether; ++channel)
            writeDifferences (bits, differences[channel], growths[channel], numBits, form);
    }
} // namespace

std::vector<Bytes> writeLossless (const std::vector<std::vector<int>>& channels, const Lossless& form, juce::Random& random)
{
    static const std::vector<std::vector<int>> parts { {}, { 1 }, { 2 }, { 1, 2 }, { 1, 2, 1 }, { 1, 2, 2 }, { 1, 2, 2, 1 } };
    std::vector<Bytes> packets;
    const auto numSamples = channels[0].size(), perPacket = (std::size_t) form.samplesPerPacket;

    for (std::size_t from = 0; from < numSamples; from += perPacket)
    {
        const auto count = std::min (perPacket, numSamples - from);
        BitWriter bits;
        std::size_t channel = 0;

        for (std::size_t part = 0; part < parts[channels.size()].size(); ++part)
        {
            const auto numTogether = (std::size_t) parts[channels.size()][part];
            bits.write (numTogether == 2 ? 1 : part == 3 ? 3 : 0, 3);
            std::vector<std::vector<int>> samples;

            for (std::size_t i = 0; i < numTogether; ++i, ++channel)
                samples.emplace_back (channels[channel].begin() + (std::ptrdiff_t) from,
                                      channels[channel].begin() + (std::ptrdiff_t) (from + count));

            writePart (bits, samples, form, random, count < perPacket || random.nextInt (8) == 0);
        }

        bits.write (7, 3);
        packets.push_back (bits.getBytes());
    }

    return packets;
}
} // namespace phazite::test::m4a
