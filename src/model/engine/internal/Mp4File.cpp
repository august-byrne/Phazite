// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Mp4File.h"

#include "BitReader.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace phazite
{
namespace
{
    using Bytes = std::span<const std::uint8_t>;

    // A box's name as a number, as it stands in the file.
    constexpr std::uint32_t named (const char (&letters)[5]) noexcept
    {
        std::uint32_t name = 0;

        for (int i = 0; i < 4; ++i)
            name = (name << 8) | (std::uint8_t) letters[i];

        return name;
    }

    // not user text in the block below: the names of an MP4 file's boxes
    namespace boxes
    {
        constexpr auto outline = named ("moov"), piece = named ("moof");
        constexpr auto fileHeader = named ("mvhd"), track = named ("trak"), trackHeader = named ("tkhd"), media = named ("mdia");
        constexpr auto mediaHeader = named ("mdhd"), handler = named ("hdlr"), sound = named ("soun"), mediaInside = named ("minf");
        constexpr auto tables = named ("stbl"), descriptions = named ("stsd"), times = named ("stts"), chunks = named ("stsc");
        constexpr auto sizes = named ("stsz"), smallSizes = named ("stz2"), places = named ("stco"), farPlaces = named ("co64");
        constexpr auto edits = named ("edts"), editList = named ("elst");
        constexpr auto inPieces = named ("mvex"), defaults = named ("trex"), trackPiece = named ("traf"), pieceHeader = named ("tfhd");
        constexpr auto run = named ("trun");
        constexpr auto user = named ("udta"), notes = named ("meta"), noteList = named ("ilst"), freeNote = named ("----");
        constexpr auto noteName = named ("name"), noteData = named ("data");
        constexpr auto mpeg4 = named ("mp4a"), appleLossless = named ("alac"), mpeg4Setup = named ("esds"), quickTime = named ("wave");
        constexpr auto protectedByApple = named ("drms"), encrypted = named ("enca");
    } // namespace boxes

    constexpr std::size_t mostPackets = 1 << 23;          // days of sound
    constexpr int mostBoxes = 1 << 20;                    // in a row in the file
    constexpr std::size_t mostTracks = 64;                // that are looked at
    constexpr juce::int64 mostOutline = 64 * 1024 * 1024; // bytes of it, or of all its pieces
    constexpr std::size_t mostShorter = 4096;             // packets, more than a program joins sounds
    constexpr std::uint64_t mostEdits = 1000;             // of a track

    std::uint64_t readLong (BitReader& bits) noexcept
    {
        const std::uint64_t high = bits.read (32);
        return (high << 32) | bits.read (32);
    }

    Bytes getRest (Bytes bytes, const BitReader& bits) noexcept
    {
        return bytes.subspan (std::min (bytes.size(), bits.getPlace() / 8));
    }

    //==============================================================================
    // A box in a file: how long it is with its header, and its name.
    struct Header
    {
        std::uint64_t size = 0;
        std::uint32_t name = 0, length = 8; // the header's own
    };

    // Reads a header, of a box that goes on to the end of what holds it where it doesn't say how long it is. None where it can't
    // be one.
    std::optional<Header> readHeader (Bytes bytes, std::uint64_t toEnd)
    {
        BitReader bits (bytes);
        Header header;
        header.size = bits.read (32);
        header.name = bits.read (32);

        if (header.size == 1)
        {
            header.size = readLong (bits);
            header.length = 16;
        }
        else if (header.size == 0)
        {
            header.size = toEnd;
        }

        return bits.hasRunOut() || header.size < header.length ? std::nullopt : std::optional (header);
    }

    // Calls a function with the name and the insides of each box in a row of them, as far as they can be made out.
    template <typename Function>
    void forEachBox (Bytes bytes, Function&& function)
    {
        while (const auto header = readHeader (bytes, bytes.size()))
        {
            const auto size = (std::size_t) std::min<std::uint64_t> (header->size, bytes.size());
            function (header->name, bytes.subspan (header->length, size - header->length));
            bytes = bytes.subspan (size);
        }
    }

    // The insides of the first box of a name, of the first of the next name in that, and so on; nothing where there is none.
    Bytes findBox (Bytes bytes, std::initializer_list<std::uint32_t> path)
    {
        for (const auto wanted : path)
        {
            std::optional<Bytes> found;
            forEachBox (bytes,
                        [&] (std::uint32_t name, Bytes inside)
                        {
                            if (name == wanted && ! found.has_value())
                                found = inside;
                        });
            bytes = found.value_or (Bytes());
        }

        return bytes;
    }

    // Reads on after a box's version, in whose second the times are twice as long, and its flags.
    struct Version
    {
        explicit Version (BitReader& bits) noexcept
            : isLong (bits.read (8) == 1),
              flags (bits.read (24))
        {
        }

        std::uint64_t readTime (BitReader& bits) const noexcept { return isLong ? readLong (bits) : bits.read (32); }

        const bool isLong;
        const std::uint32_t flags;
    };

    //==============================================================================
    // One of the descriptions in which MPEG-4 says what a stream is: each has its kind, its size in one byte to four, and what it
    // says, others among it.
    struct Description
    {
        std::uint32_t kind = 0;
        Bytes inside;
    };

    Description takeDescription (Bytes bytes)
    {
        BitReader bits (bytes);
        const auto kind = bits.read (8);
        std::size_t size = 0;

        for (int i = 0; i < 4; ++i)
        {
            const auto goesOn = bits.readFlag();
            size = (size << 7) | bits.read (7);

            if (! goesOn)
                break;
        }

        const auto rest = getRest (bytes, bits);
        return { kind, rest.first (std::min (size, rest.size())) };
    }

    // What an MPEG-4 stream is coded in, by the standard's number, and what its decoder begins with.
    struct Mpeg4Stream
    {
        std::uint32_t coding = 0;
        Bytes setup;
    };

    Mpeg4Stream readMpeg4Stream (Bytes box)
    {
        constexpr std::uint32_t aStream = 3, aDecoder = 4, itsSetup = 5;
        const auto stream = takeDescription (box.subspan (std::min<std::size_t> (4, box.size())));

        if (stream.kind != aStream)
            return {};

        BitReader bits (stream.inside);
        bits.skip (16); // its number
        const auto leansOnAnother = bits.readFlag(), hasAddress = bits.readFlag(), hasClock = bits.readFlag();
        bits.skip (5 + (leansOnAnother ? 16 : 0));

        if (hasAddress)
            bits.skip (bits.read (8) * 8);

        bits.skip (hasClock ? 16 : 0);
        const auto decoder = takeDescription (getRest (stream.inside, bits));

        if (decoder.kind != aDecoder)
            return {};

        BitReader ofDecoder (decoder.inside);
        const auto coding = ofDecoder.read (8);
        ofDecoder.skip (8 + 24 + 32 + 32); // what kind of stream it is, and how fast it comes
        const auto setup = takeDescription (getRest (decoder.inside, ofDecoder));
        return { coding, setup.kind == itsSetup ? setup.inside : Bytes() };
    }

    // The box that says what a sound's decoder begins with, among those after the numbers of the sound's description, of which
    // QuickTime has more in its later versions, and may have put it in a box of its own.
    Bytes findSetup (Bytes description, std::uint32_t wanted)
    {
        constexpr std::size_t numbers = 28, more[] { 0, 16, 36 };

        for (const auto further : more)
        {
            if (description.size() < numbers + further)
                break;

            const auto inside = description.subspan (numbers + further);

            for (const auto setup : { findBox (inside, { wanted }), findBox (inside, { boxes::quickTime, wanted }) })
                if (! setup.empty())
                    return setup;
        }

        return {};
    }

    // Four letters, or what stands in their place.
    juce::String toLetters (std::uint32_t name)
    {
        juce::String letters;

        for (int shift = 24; shift >= 0; shift -= 8)
        {
            const auto letter = (juce::juce_wchar) ((name >> shift) & 0xff);
            letters << juce::String::charToString (letter > ' ' && letter < 127 ? letter : (juce::juce_wchar) '?');
        }

        return letters;
    }

    //==============================================================================
    // How a file's sound begins and ends within its packets, as Apple's programs write it into a note of its own: the samples
    // before it, those after it, and its own.
    struct GapNote
    {
        juce::int64 before = 0, after = 0, length = 0;
    };

    // The next number of a text, in hexadecimal digits after any spaces; the text goes on after it. None where it goes on with
    // anything else.
    std::optional<juce::int64> takeHexNumber (Bytes& text)
    {
        while (! text.empty() && text.front() == ' ')
            text = text.subspan (1);

        std::optional<std::uint64_t> number;

        for (; ! text.empty(); text = text.subspan (1))
        {
            const auto digit = juce::CharacterFunctions::getHexDigitValue (text.front());

            if (digit < 0)
                break;

            number = (number.value_or (0) << 4) | (std::uint64_t) digit;
        }

        return number.has_value() ? std::optional ((juce::int64) *number) : std::nullopt;
    }

    std::optional<GapNote> findGapNote (Bytes outline)
    {
        constexpr std::size_t version = 4; // and flags, which a box of notes has in an MP4 file but not in QuickTime's
        auto notes = findBox (outline, { boxes::user, boxes::notes });

        if (notes.size() > version && BitReader (notes.subspan (version)).peek (32) != boxes::handler)
            notes = notes.subspan (version);

        std::optional<GapNote> found;
        forEachBox (findBox (notes, { boxes::noteList }),
                    [&] (std::uint32_t name, Bytes note)
                    {
                        const auto itsName = findBox (note, { boxes::noteName }), data = findBox (note, { boxes::noteData });
                        constexpr std::size_t beforeText = 8;

                        if (name != boxes::freeNote || itsName.size() <= version || data.size() <= beforeText
                            || ! std::ranges::equal (itsName.subspan (version),
                                                     std::string_view ("iTunSMPB"))) // not user text: the note's name
                            return;

                        auto text = data.subspan (beforeText);
                        std::array<juce::int64, 4> numbers {}; // the first of which says nothing
                        auto areThere = true;

                        for (auto& number : numbers)
                        {
                            const auto next = takeHexNumber (text);
                            areThere = areThere && next.has_value();
                            number = next.value_or (0);
                        }

                        if (areThere)
                            found = { numbers[1], numbers[2], numbers[3] };
                    });
        return found;
    }

    //==============================================================================
    // Packets in a row that last as long as each other, in their track's time: from which one on, how many, and when the first
    // begins.
    struct Run
    {
        std::size_t first = 0, numPackets = 0;
        double start = 0.0, lasting = 0.0;
    };

    // Puts a track's packets together, up to the first that isn't whole in the file, none of which has fewer bytes than given.
    class PacketList
    {
    public:
        PacketList (std::vector<Mp4File::Packet>& ofTrack, juce::int64 fileLength, std::uint32_t fewestBytesInEach)
            : packets (ofTrack),
              length ((std::uint64_t) fileLength),
              fewestBytes (fewestBytesInEach)
        {
        }

        bool add (std::uint64_t place, std::uint32_t size, std::uint32_t lasting)
        {
            total += std::max (size, fewestBytes);
            isFull = isFull || place > length || size > length - place || total > length || packets.size() == mostPackets;

            if (! isFull)
            {
                if (runs.empty() || ! juce::exactlyEqual (runs.back().lasting, (double) lasting))
                    runs.push_back ({ .first = packets.size(), .start = (double) time, .lasting = (double) lasting });

                ++runs.back().numPackets;
                packets.push_back ({ (juce::int64) place, size });
                time += lasting;
            }

            return ! isFull;
        }

        bool isAtEnd() const noexcept { return isFull; }
        std::size_t getNumPackets() const noexcept { return packets.size(); }
        double getTime() const noexcept { return (double) time; }
        std::vector<Run> takeRuns() noexcept { return std::move (runs); }

    private:
        std::vector<Mp4File::Packet>& packets;
        std::vector<Run> runs;
        const std::uint64_t length;
        const std::uint32_t fewestBytes;
        std::uint64_t total = 0; // bytes, of which a file has each once
        std::uint64_t time = 0;  // how long the packets last, in the track's time
        bool isFull = false;
    };

    // Where a time in a track is in what its packets hold: their samples one packet after another, as many in each, of which the
    // time of one may cover only the first, as where the last of several sounds joined in a file ends. Of a track with packets.
    class Timeline
    {
    public:
        Timeline (PacketList& packets, std::uint32_t timesPerSecond, double samplesPerSecond, int samplesInEach)
            : runs (packets.takeRuns()),
              numPackets (packets.getNumPackets()),
              end (packets.getTime()),
              timeScale (timesPerSecond > 0 ? timesPerSecond : samplesPerSecond),
              samplesPerTime (samplesPerSecond / timeScale),
              samplesPerPacket (samplesInEach)
        {
            if (timesPerSecond > 0 && end > 0.0)
                return;

            // A file that tells of no time: each lasts as long as its samples do.
            runs.assign (1, Run { .numPackets = numPackets, .lasting = samplesPerPacket / samplesPerTime });
            end = (double) numPackets * runs.front().lasting;
        }

        double getEnd() const noexcept { return end; }
        double getTimeScale() const noexcept { return timeScale; }

        // The first sample heard from a time on, which is before the end.
        juce::int64 findStart (double time) const
        {
            return findPlace (*std::prev (std::ranges::upper_bound (runs, time, {}, &Run::start)), time, false);
        }

        // Behind the last sample heard up to a time, which is after the start: where another packet begins then, in the one before it.
        juce::int64 findEnd (double time) const
        {
            if (time >= end)
                return (juce::int64) (numPackets - 1) * samplesPerPacket + countSamples (runs.back());

            return findPlace (*std::prev (std::ranges::lower_bound (runs, time, {}, &Run::start)), time, true);
        }

        // The packets before the last whose time covers fewer samples than a packet has, those that last the shortest first, as in a
        // file whose times waver many cover a few less; and those that have no time of their own, of which one can't tell.
        std::vector<std::size_t> findShorter() const
        {
            std::vector<std::size_t> shorter, found; // the runs, and their packets

            for (std::size_t i = 0; i < runs.size(); ++i)
                if (runs[i].lasting <= 0.0 || countSamples (runs[i]) < samplesPerPacket)
                    shorter.push_back (i);

            const auto looked = shorter.begin() + (std::ptrdiff_t) std::min (shorter.size(), mostShorter);
            std::ranges::partial_sort (shorter, looked, {}, [this] (std::size_t i) { return std::pair (runs[i].lasting, i); });

            for (auto i = shorter.begin(); i != looked; ++i)
            {
                const auto behind = std::min (runs[*i].first + runs[*i].numPackets, numPackets - 1);

                for (auto packet = runs[*i].first; packet < behind && found.size() < mostShorter; ++packet)
                    found.push_back (packet);
            }

            return found;
        }

    private:
        std::vector<Run> runs;
        const std::size_t numPackets;
        double end;
        const double timeScale, samplesPerTime;
        const int samplesPerPacket;

        // How many of each packet's samples its time covers: all of them where the file tells of none, or of no less than they last,
        // but for what times so coarse round.
        int countSamples (const Run& run) const
        {
            const auto covered = run.lasting * samplesPerTime;
            const auto isWhole = run.lasting <= 0.0 || covered > samplesPerPacket - std::max (1.0, samplesPerTime);
            return isWhole ? samplesPerPacket : (int) std::lround (covered);
        }

        // Never outside the run's own packets and their samples, whatever so large a time as a file can have rounds to.
        juce::int64 findPlace (const Run& run, double time, bool isEnd) const
        {
            const auto packets = (time - run.start) / run.lasting;
            const auto before = std::clamp (isEnd ? std::ceil (packets) - 1.0 : std::floor (packets), 0.0, (double) (run.numPackets - 1));
            const auto into = time - run.start - before * run.lasting;
            const auto most = countSamples (run);
            const auto samples =
                isEnd && into >= run.lasting ? most : std::llround (std::clamp (into * samplesPerTime, 0.0, (double) most));
            return ((juce::int64) run.first + (juce::int64) before) * samplesPerPacket + samples;
        }
    };

    // A table of a file, number by number: so many rows of so many bits, which are no more than there are in it.
    class Table
    {
    public:
        // From a box whose version is followed by how many rows there are.
        Table (Bytes box, int bitsInRow)
            : bits (box)
        {
            bits.skip (32);
            numRows = bits.read (32);
            numRows = (std::uint32_t) std::min<std::uint64_t> (numRows, getRest (box, bits).size() * 8 / (std::uint64_t) bitsInRow);
        }

        bool isAtEnd() const noexcept { return row == numRows; }

        // The next row, to be read whole.
        BitReader& next() noexcept
        {
            ++row;
            return bits;
        }

    private:
        BitReader bits;
        std::uint32_t numRows = 0, row = 0;
    };

    // The sizes of a track's packets: one for all, or a table with each in 32 bits, or in fewer.
    class Sizes
    {
    public:
        explicit Sizes (Bytes tables)
        {
            auto box = findBox (tables, { boxes::sizes });
            const auto isSmall = box.empty();

            if (isSmall)
                box = findBox (tables, { boxes::smallSizes });

            bits = BitReader (box);
            bits.skip (32);
            const auto size = bits.read (32);
            left = bits.read (32);
            sizeOfAll = isSmall ? 0 : size;
            numBits = isSmall ? (int) (size & 0xff) : 32;

            if (sizeOfAll == 0)
                left = numBits == 0
                           ? 0
                           : (std::uint32_t) std::min<std::uint64_t> (left, getRest (box, bits).size() * 8 / (std::uint64_t) numBits);

            if (numBits > 32)
                left = 0;
        }

        bool isAtEnd() const noexcept { return left == 0; }

        std::uint32_t next() noexcept
        {
            --left;
            return sizeOfAll > 0 ? sizeOfAll : bits.read (numBits);
        }

    private:
        BitReader bits { Bytes() };
        std::uint32_t sizeOfAll = 0, left = 0;
        int numBits = 32;
    };

    // How long each packet lasts, in rows of so many that last as long.
    class Times
    {
    public:
        explicit Times (Bytes tables)
            : table (findBox (tables, { boxes::times }), 64)
        {
        }

        std::uint32_t next() noexcept
        {
            while (left == 0 && ! table.isAtEnd())
            {
                auto& bits = table.next();
                left = bits.read (32);
                lasting = bits.read (32);
            }

            return left > 0 ? (--left, lasting) : 0;
        }

    private:
        Table table;
        std::uint32_t left = 0, lasting = 0;
    };

    // The packets that the outline tells of: chunks of them, and how many each has.
    void addPackets (PacketList& packets, Bytes tables)
    {
        Sizes sizes (tables);
        Times times (tables);
        const auto farPlaces = findBox (tables, { boxes::farPlaces });
        const auto isFar = ! farPlaces.empty();
        Table places (isFar ? farPlaces : findBox (tables, { boxes::places }), isFar ? 64 : 32);
        Table chunks (findBox (tables, { boxes::chunks }), 96);

        struct Row
        {
            std::uint32_t first = 0, numPackets = 0, description = 1;
        };

        const auto readRow = [&chunks]
        {
            auto& bits = chunks.next();
            Row row;
            row.first = bits.read (32);
            row.numPackets = bits.read (32);
            row.description = bits.read (32);
            return row;
        };

        Row now;
        auto following = chunks.isAtEnd() ? std::optional<Row>() : readRow();

        for (std::uint32_t chunk = 1; ! places.isAtEnd() && ! sizes.isAtEnd(); ++chunk)
        {
            for (; following.has_value() && following->first <= chunk; following = chunks.isAtEnd() ? std::optional<Row>() : readRow())
                now = *following;

            if (now.description != 1) // from here on it is coded otherwise
                return;

            auto& bits = places.next();
            auto place = isFar ? readLong (bits) : bits.read (32);

            for (std::uint32_t i = 0; i < now.numPackets && ! sizes.isAtEnd(); ++i)
            {
                const auto size = sizes.next();

                if (! packets.add (place, size, times.next()))
                    return;

                place += size;
            }
        }
    }

    // What a track's packets are where a piece of the outline doesn't say otherwise.
    struct Defaults
    {
        std::uint32_t track = 0, description = 1, lasting = 0, size = 0;
    };

    // The packets that a piece of the outline among the sound tells of, which begins where it is given.
    void addPackets (PacketList& packets, Bytes piece, std::uint64_t start, std::uint32_t track, const std::vector<Defaults>& ofTracks)
    {
        auto place = start; // where the last packets before these ended

        forEachBox (piece,
                    [&] (std::uint32_t name, Bytes trackPiece)
                    {
                        if (name != boxes::trackPiece)
                            return;

                        BitReader header (findBox (trackPiece, { boxes::pieceHeader }));
                        const auto flags = Version (header).flags;
                        const auto number = header.read (32);
                        const auto isThisTrack = number == track;
                        const auto known = std::ranges::find (ofTracks, number, &Defaults::track);
                        auto defaults = known != ofTracks.end() ? *known : Defaults();
                        constexpr std::uint32_t fromHere = 0x20000;
                        const auto base = (flags & 1) != 0 ? readLong (header) : ((flags & fromHere) != 0 ? start : place);
                        defaults.description = (flags & 2) != 0 ? header.read (32) : defaults.description;
                        defaults.lasting = (flags & 8) != 0 ? header.read (32) : defaults.lasting;
                        defaults.size = (flags & 16) != 0 ? header.read (32) : defaults.size;
                        place = base;

                        forEachBox (trackPiece,
                                    [&] (std::uint32_t nameInside, Bytes run)
                                    {
                                        if (nameInside != boxes::run || packets.isAtEnd())
                                            return;

                                        BitReader bits (run);
                                        const auto has = Version (bits).flags;
                                        const auto numPackets = bits.read (32);

                                        if ((has & 1) != 0)
                                            place = base + (std::uint64_t) (std::int64_t) bits.readSigned (32);

                                        bits.skip ((has & 4) != 0 ? 32 : 0);

                                        if (! isThisTrack && (has & 0x200) == 0) // all of one size
                                        {
                                            place += (std::uint64_t) numPackets * defaults.size;
                                            return;
                                        }

                                        for (std::uint32_t i = 0; i < numPackets && ! bits.hasRunOut(); ++i)
                                        {
                                            const auto lasting = (has & 0x100) != 0 ? bits.read (32) : defaults.lasting;
                                            const auto size = (has & 0x200) != 0 ? bits.read (32) : defaults.size;
                                            bits.skip (((has & 0x400) != 0 ? 32u : 0u) + ((has & 0x800) != 0 ? 32u : 0u));

                                            if (isThisTrack && (defaults.description != 1 || ! packets.add (place, size, lasting)))
                                                return;

                                            place += size;
                                        }
                                    });
                    });
    }

    //==============================================================================
    // What of a sound is heard, as a list of edits has it: each a time in the track's own parts of a second, and how long it is in
    // the file's, which may be much coarser. Silence between is left out. A list that goes back in the sound isn't followed, nor one
    // of more edits than a program makes: each may take one sample of a packet, all of which is worked out for it.
    std::vector<Mp4File::Span> readEdits (Bytes edits, const Timeline& times, double timeScaleOfFile)
    {
        struct Edit
        {
            double from = 0.0, to = 0.0;
        };

        BitReader bits (edits);
        const auto version = Version (bits);
        const auto numEdits = std::min<std::uint64_t> (bits.read (32), getRest (edits, bits).size() / (version.isLong ? 20 : 12));
        const auto nearly = std::ceil (times.getTimeScale() / timeScaleOfFile);
        std::vector<Edit> heard;

        if (numEdits > mostEdits)
            return {};

        for (std::uint64_t i = 0; i < numEdits; ++i)
        {
            const auto lasting = (double) version.readTime (bits) * times.getTimeScale() / timeScaleOfFile;
            const auto from = (double) (version.isLong ? (juce::int64) readLong (bits) : bits.readSigned (32));
            bits.skip (32); // how fast it plays

            if (from < 0.0 || from >= times.getEnd())
                continue;

            const auto isToEnd = lasting <= 0.0 || from + lasting > times.getEnd() - nearly;
            const auto to = isToEnd ? times.getEnd() : from + std::round (lasting);

            if (! heard.empty() && std::abs (from - heard.back().to) <= nearly) // it goes on from the one before
                heard.back().to = std::max (heard.back().to, to);
            else if (! heard.empty() && from < heard.back().to)
                return {};
            else
                heard.push_back ({ from, to });
        }

        std::vector<Mp4File::Span> spans;

        for (const auto& edit : heard)
            if (const auto start = times.findStart (edit.from), end = edit.to > edit.from ? times.findEnd (edit.to) : start; end > start)
                spans.push_back ({ start, end - start });

        return spans;
    }
} // namespace

//==============================================================================
Mp4File::Mp4File (juce::InputStream& file)
    : stream (file),
      length (file.getTotalLength())
{
    constexpr juce::int64 longestHeader = 16;
    juce::int64 place = 0;
    auto areAllIn = true;

    for (int i = 0; i < mostBoxes && place < length; ++i)
    {
        const auto header = readHeader (read (place, longestHeader), (std::uint64_t) (length - place));

        if (! header.has_value())
            break;

        const auto size = (juce::int64) std::min (header->size, (std::uint64_t) (length - place));

        if (header->name == boxes::outline && outline.empty())
        {
            outline = read (place + header->length, size - header->length);
        }
        else if (header->name == boxes::piece)
        {
            // Each read once, whatever is looked for in them; none after the first that is one too many, as their sound goes on
            // from one to the next.
            areAllIn = areAllIn && size <= mostOutline - (juce::int64) inPieces.size();

            if (areAllIn)
            {
                const auto bytes = read (place, size);
                pieces.push_back ({ place, inPieces.size(), bytes.size() });
                inPieces.insert (inPieces.end(), bytes.begin(), bytes.end());
            }
        }

        place += size;
    }

    BitReader bits (findBox (outline, { boxes::fileHeader }));
    const Version version (bits);
    version.readTime (bits); // when it was made, and changed
    version.readTime (bits);
    timeScale = bits.read (32);

    std::vector<Track> off;
    forEachBox (outline,
                [&] (std::uint32_t name, Bytes inside)
                {
                    if (name == boxes::track)
                        readTrack (inside, off);
                });
    tracks.insert (tracks.end(), std::make_move_iterator (off.begin()), std::make_move_iterator (off.end()));
}

void Mp4File::readTrack (std::span<const std::uint8_t> box, std::vector<Track>& off)
{
    const auto media = findBox (box, { boxes::media });
    BitReader handler (findBox (media, { boxes::handler }));
    handler.skip (64);

    if (handler.read (32) != boxes::sound || tracks.size() + off.size() == mostTracks)
        return;

    Track track;
    BitReader header (findBox (box, { boxes::trackHeader }));
    const Version version (header);
    version.readTime (header);
    version.readTime (header);
    track.number = header.read (32);

    BitReader ofMedia (findBox (media, { boxes::mediaHeader }));
    const Version mediaVersion (ofMedia);
    mediaVersion.readTime (ofMedia);
    mediaVersion.readTime (ofMedia);
    track.timeScale = ofMedia.read (32);

    track.tables = findBox (media, { boxes::mediaInside, boxes::tables });
    track.edits = findBox (box, { boxes::edits, boxes::editList });

    // Of the ways that its packets may be coded in, those of the first are read.
    constexpr std::size_t beforeDescriptions = 8;
    const auto descriptions = findBox (track.tables, { boxes::descriptions });
    auto isFirst = true;
    forEachBox (descriptions.subspan (std::min (beforeDescriptions, descriptions.size())),
                [&] (std::uint32_t name, Bytes description)
                {
                    if (! std::exchange (isFirst, false))
                        return;

                    track.codingName = toLetters (name);

                    if (name == boxes::mpeg4)
                    {
                        constexpr std::uint32_t aac = 0x40, mpeg2Aac = 0x67;
                        const auto inside = readMpeg4Stream (findSetup (description, boxes::mpeg4Setup));
                        track.codingName << "." << juce::String::toHexString ((int) inside.coding);
                        track.coding = inside.coding == aac || inside.coding == mpeg2Aac ? Track::Coding::aac : Track::Coding::other;
                        track.setup = inside.setup;
                    }
                    else if (name == boxes::appleLossless)
                    {
                        const auto inside = findSetup (description, boxes::appleLossless);
                        track.coding = Track::Coding::appleLossless;
                        track.setup = inside.subspan (std::min<std::size_t> (4, inside.size()));
                    }
                    else if (name == boxes::protectedByApple || name == boxes::encrypted)
                    {
                        track.coding = Track::Coding::isProtected;
                    }
                });

    ((version.flags & 1) != 0 ? tracks : off).push_back (std::move (track));
}

Mp4File::Sound Mp4File::findSound (const Track& track, double sampleRate, int samplesPerPacket)
{
    // A packet of silence in one channel takes four bytes of AAC, and more than eight of Apple Lossless.
    const auto isAppleLossless = track.coding == Track::Coding::appleLossless;
    Sound sound;
    PacketList packets (sound.packets, length, isAppleLossless ? 8 : 4);
    addPackets (packets, track.tables);

    std::vector<Defaults> defaults; // of each track, as those of one in a piece may begin where another's end
    forEachBox (findBox (outline, { boxes::inPieces }),
                [&] (std::uint32_t name, Bytes inside)
                {
                    if (name != boxes::defaults || defaults.size() == mostTracks)
                        return;

                    BitReader bits (inside);
                    bits.skip (32);
                    auto& ofOne = defaults.emplace_back();
                    ofOne.track = bits.read (32);
                    ofOne.description = bits.read (32);
                    ofOne.lasting = bits.read (32);
                    ofOne.size = bits.read (32);
                });

    for (const auto& piece : pieces)
    {
        if (packets.isAtEnd())
            break;

        const auto bytes = Bytes (inPieces).subspan (piece.from, piece.size);

        if (const auto header = readHeader (bytes, bytes.size()))
            addPackets (packets, bytes.subspan (std::min<std::size_t> (header->length, bytes.size())), (std::uint64_t) piece.place,
                        track.number, defaults);
    }

    if (sound.packets.empty())
        return sound;

    const Timeline times (packets, track.timeScale, sampleRate, samplesPerPacket);

    if (isAppleLossless)
        sound.shorter = times.findShorter();

    if (track.timeScale > 0 && timeScale > 0)
        sound.heard = readEdits (track.edits, times, timeScale);

    // Apple's note says it to the sample, where its numbers are those of the sound: in place of a list of edits that says the
    // same less exactly, or takes more, and not of one that takes less, which a program that trimmed the sound may have written.
    const auto all = (juce::int64) sound.packets.size() * samplesPerPacket;

    if (const auto gaps = findGapNote (outline); gaps.has_value() && gaps->before >= 0 && gaps->length > 0 && gaps->before < all
                                                 && gaps->length <= all - gaps->before && gaps->after == all - gaps->before - gaps->length)
    {
        const auto nearly = (juce::int64) std::ceil (sampleRate / std::max (timeScale, 1u));
        const auto holdsNoted = [&] (const Span& span)
        { return span.start <= gaps->before + nearly && span.start + span.length >= gaps->before + gaps->length - nearly; };

        if (sound.heard.empty() || (sound.heard.size() == 1 && holdsNoted (sound.heard.front())))
            sound.heard = { { gaps->before, gaps->length } };
    }

    if (const auto whole = times.findEnd (times.getEnd()); sound.heard.empty() && whole > 0)
        sound.heard = { { 0, whole } };

    return sound;
}

std::vector<std::uint8_t> Mp4File::read (juce::int64 place, juce::int64 size)
{
    std::vector<std::uint8_t> bytes ((std::size_t) juce::jlimit<juce::int64> (0, mostOutline, std::min (size, length - place)));

    if (bytes.empty() || ! stream.setPosition (place))
        return {};

    const auto numRead = stream.read (bytes.data(), (int) bytes.size());
    bytes.resize ((std::size_t) std::max (0, numRead));
    return bytes;
}
} // namespace phazite
