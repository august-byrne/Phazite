// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/OpusWriter.h"
#include "Export.h"

#include <cstring>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    constexpr int bitRate = 256;             // kbit/s: with room to spare over what sounds the same as the song itself
    constexpr int packetSamples = 960;       // 20 ms, as JUCE's writer codes them
    constexpr juce::int64 chunkPackets = 50; // a second: what the index gives one place, and a browser asks for at once
    constexpr juce::int64 boxHead = 8;       // bytes: an MP4 file's box's length and name

    // The song as the coder made it: its packets one right after the other, how many bytes each has, and how many samples come
    // before the song's first.
    struct Packets
    {
        const char* bytes = nullptr;
        std::vector<juce::uint32> sizes {};
        int skipped = 0;
    };

    // Takes the packets out of an Ogg file in memory (RFC 3533, RFC 7845), moving them to its front. Nothing, if it isn't one
    // with a song in it.
    // not user text in the block below: the words an Ogg file of Opus begins with
    std::optional<Packets> takePackets (juce::MemoryBlock& ogg)
    {
        auto* const bytes = static_cast<char*> (ogg.getData());
        const auto end = ogg.getSize();
        constexpr size_t pageHead = 27, headBytes = 19;
        std::vector<juce::uint32> sizes;
        size_t taken = 0;
        auto goesOn = false; // the last packet, on the next page

        // Each page has a head, a table of its pieces' sizes, and the pieces. A packet is made of pieces of 255 bytes and one
        // shorter, which ends it, and may go on over the page's end.
        for (size_t page = 0; page < end;)
        {
            if (page + pageHead > end || std::memcmp (bytes + page, "OggS", 4) != 0)
                return std::nullopt;

            const auto* const pieces = reinterpret_cast<const unsigned char*> (bytes + page + pageHead);
            const auto numPieces = (size_t) (unsigned char) bytes[page + pageHead - 1];
            const auto start = page + pageHead + numPieces;
            size_t length = 0;

            if (start > end)
                return std::nullopt;

            for (size_t i = 0; i < numPieces; ++i)
            {
                if (! std::exchange (goesOn, pieces[i] == 255))
                    sizes.push_back (0);

                sizes.back() += pieces[i];
                length += pieces[i];
            }

            if (start + length > end)
                return std::nullopt;

            std::memmove (bytes + taken, bytes + start, length);
            taken += length;
            page = start + length;
        }

        // The first two aren't sound: what is said of it, and the tags.
        if (goesOn || sizes.size() < 3 || sizes[0] < headBytes || std::memcmp (bytes, "OpusHead", 8) != 0)
            return std::nullopt;

        Packets packets;
        packets.bytes = bytes + sizes[0] + sizes[1];
        packets.skipped = juce::ByteOrder::littleEndianShort (bytes + 10);
        packets.sizes.assign (sizes.begin() + 2, sizes.end());
        return packets;
    }

    //==============================================================================
    // An MP4 file (ISO/IEC 14496-12, and "Encapsulation of Opus in ISO Base Media File Format") is made of boxes: each its
    // length, a name of four letters, and what is in it, often boxes again. Its numbers have their highest byte first.
    std::string writeNumbers (int bytesEach, std::initializer_list<juce::int64> numbers)
    {
        std::string bytes;
        bytes.reserve ((size_t) bytesEach * numbers.size());

        for (const auto number : numbers)
            for (int shift = 8 * (bytesEach - 1); shift >= 0; shift -= 8)
                bytes += (char) (number >> shift);

        return bytes;
    }

    std::string write16 (std::initializer_list<juce::int64> numbers)
    {
        return writeNumbers (2, numbers);
    }
    std::string write32 (std::initializer_list<juce::int64> numbers)
    {
        return writeNumbers (4, numbers);
    }

    std::string makeBox (const char* name, const std::string& inside)
    {
        return write32 ({ boxHead + (juce::int64) inside.size() }) + name + inside;
    }

    // What comes before the packets, the first of which is at `soundStart` in the file.
    // not user text in the block below: the names of an MP4 file's boxes and kinds
    std::string makeIndex (const Packets& packets, juce::int64 songSamples, juce::int64 soundStart)
    {
        const auto numPackets = (juce::int64) packets.sizes.size(), numChunks = (numPackets + chunkPackets - 1) / chunkPackets;
        const auto lastChunk = numPackets - (numChunks - 1) * chunkPackets; // its packets
        const auto numSamples = packets.skipped + songSamples;
        const auto lastPacket = numSamples - (numPackets - 1) * packetSamples; // its samples, as far as the song goes
        const auto rate = (juce::int64) opusSampleRate;
        const auto matrix = write32 ({ 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000 }); // how a picture would lie: as it is

        std::string sizes, chunks; // each packet's bytes, and where in the file each chunk begins
        auto at = soundStart;

        for (size_t i = 0; i < packets.sizes.size(); ++i)
        {
            if (i % (size_t) chunkPackets == 0)
                chunks += write32 ({ at });

            sizes += write32 ({ packets.sizes[i] });
            at += packets.sizes[i];
        }

        // How the sound is coded: two channels at 48 kHz, so many samples left out before the song, and no gain.
        const auto head = makeBox ("dOps", write16 ({ 2, packets.skipped }) + write32 ({ rate }) + write16 ({ 0 }) + '\0');
        const auto coding = makeBox ("Opus", write16 ({ 0, 0, 0, 1, 0, 0, 0, 0, 2, 16, 0, 0, rate, 0 }) + head);

        // How many samples each packet has, and how many packets each chunk: in both the last has what is left.
        const auto lengths =
            numPackets == 1 ? write32 ({ 0, 1, 1, lastPacket }) : write32 ({ 0, 2, numPackets - 1, packetSamples, 1, lastPacket });
        const auto perChunk =
            numChunks == 1 ? write32 ({ 0, 1, 1, lastChunk, 1 }) : write32 ({ 0, 2, 1, chunkPackets, 1, numChunks, lastChunk, 1 });

        // After a jump a decoder begins four packets earlier, unheard: what comes out of it is right after 80 ms.
        const auto rollBack = makeBox ("sgpd", write32 ({ 0x1000000 }) + "roll" + write32 ({ 2, 1 }) + write16 ({ -4 }))
                              + makeBox ("sbgp", write32 ({ 0 }) + "roll" + write32 ({ 1, numPackets, 1 }));

        const auto tables = makeBox ("stsd", write32 ({ 0, 1 }) + coding) + makeBox ("stts", lengths) + makeBox ("stsc", perChunk)
                            + makeBox ("stsz", write32 ({ 0, 0, numPackets }) + sizes)
                            + makeBox ("stco", write32 ({ 0, numChunks }) + chunks) + rollBack;
        const auto inThisFile = makeBox ("url ", write32 ({ 1 }));
        const auto sound = makeBox ("smhd", write32 ({ 0, 0 })) + makeBox ("dinf", makeBox ("dref", write32 ({ 0, 1 }) + inThisFile))
                           + makeBox ("stbl", tables);
        const auto media = makeBox ("mdhd", write32 ({ 0, 0, 0, rate, numSamples }) + write16 ({ 0x55c4, 0 })) // in no language
                           + makeBox ("hdlr", write32 ({ 0, 0 }) + "soun" + write32 ({ 0, 0, 0 }) + "Sound" + '\0')
                           + makeBox ("minf", sound);

        // The song in what the packets have: how long it is, where it begins, and how fast it goes.
        const auto song = makeBox ("elst", write32 ({ 0, 1, songSamples, packets.skipped, 0x10000 }));
        const auto track =
            makeBox ("tkhd", write32 ({ 3, 0, 0, 1, 0, songSamples, 0, 0 }) + write16 ({ 0, 0, 0x100, 0 }) + matrix + write32 ({ 0, 0 }))
            + makeBox ("edts", song) + makeBox ("mdia", media);
        const auto file = makeBox ("mvhd", write32 ({ 0, 0, 0, rate, songSamples, 0x10000 }) + write16 ({ 0x100, 0, 0, 0, 0, 0 }) + matrix
                                               + write32 ({ 0, 0, 0, 0, 0, 0, 2 }))
                          + makeBox ("trak", track);

        return makeBox ("ftyp", "isom" + write32 ({ 512 }) + "isom" + "iso2" + "mp41") + makeBox ("moov", file);
    }
} // namespace

std::unique_ptr<OpusWriter> OpusWriter::create (const juce::File& target)
{
    // The stream keeps nothing back, so that each write says whether the disk took it.
    auto stream = std::make_unique<juce::FileOutputStream> (target, 0);

    if (! stream->openedOk())
        return nullptr;

    std::unique_ptr<OpusWriter> writer (new OpusWriter (std::move (stream)));
    return writer->coder != nullptr ? std::move (writer) : nullptr;
}

OpusWriter::OpusWriter (std::unique_ptr<juce::FileOutputStream> stream)
    : juce::AudioFormatWriter (stream.get(), "MP4 file", opusSampleRate, 2u, 32u), // not user text: the format's name
      file (*stream.release())
{
    juce::OpusAudioFormat opus;
    std::unique_ptr<juce::OutputStream> memory = std::make_unique<juce::MemoryOutputStream> (ogg, false);
    const auto quality = opus.getQualityOptions().indexOf (juce::String (bitRate) + " kbps"); // not user text: JUCE's name of it
    jassert (quality > 0);
    coder = opus.createWriterFor (memory, juce::AudioFormatWriterOptions {}
                                              .withSampleRate (opusSampleRate)
                                              .withNumChannels (2)
                                              .withBitsPerSample (32)
                                              .withQualityOptionIndex (quality));
}

OpusWriter::~OpusWriter() = default;

bool OpusWriter::write (const int** channels, int numSamples)
{
    if (failed || numSamples <= 0)
        return ! failed;

    const int* both[] { channels[0], channels[1] != nullptr ? channels[1] : channels[0], nullptr };
    failed = coder == nullptr || ! coder->write (both, numSamples);
    numWritten += numSamples;
    return ! failed;
}

bool OpusWriter::finish()
{
    coder = nullptr; // which codes the last of the song as it goes, and ends the Ogg file

    if (failed || numWritten == 0)
        return false;

    failed = true;
    auto packets = takePackets (ogg);

    if (! packets.has_value())
        return false;

    // As many packets as the song reaches into: the coder may have gone on after its end.
    const auto numPackets = (size_t) ((packets->skipped + numWritten + packetSamples - 1) / packetSamples);

    if (packets->sizes.size() < numPackets)
        return false;

    packets->sizes.resize (numPackets);
    juce::int64 soundBytes = 0;

    for (const auto size : packets->sizes)
        soundBytes += size;

    // Once to know how long the index is, and once with where the sound begins then.
    const auto soundStart = (juce::int64) makeIndex (*packets, numWritten, 0).size() + boxHead;

    if (soundStart + soundBytes > std::numeric_limits<juce::uint32>::max())
        return false;

    const auto index =
        makeIndex (*packets, numWritten, soundStart) + write32 ({ boxHead + soundBytes }) + "mdat"; // not user text: a box's name

    if (! file.write (index.data(), index.size()) || ! file.write (packets->bytes, (size_t) soundBytes))
        return false;

    file.flush(); // onto the disk, which may only now say that it is full
    failed = file.getStatus().failed();
    ogg.reset();
    return ! failed;
}
} // namespace phazite
