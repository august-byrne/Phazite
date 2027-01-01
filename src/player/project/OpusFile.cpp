// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/OpusFile.h"
#include "Export.h"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <string>
#include <utility>

namespace phazite
{
namespace
{
    constexpr int packetSamples = 960;         // 20 ms, as JUCE's writer codes them
    constexpr juce::int64 secondPackets = 50;  // a second: what the index gives one place, and a browser asks for at once
    constexpr juce::int64 mostChunks = 12'000; // the places a link takes: in a longer file each has two seconds, or three
    constexpr juce::int64 boxHead = 8;         // bytes: an MP4 file's box's length and name

    using Tracks = std::vector<const OpusTrack*>;

    // Takes the packets out of an Ogg file in memory (RFC 3533, RFC 7845), moving them to its front: what is said of the
    // sound, the tags, and then the sound. How many bytes each has, or nothing, if it isn't one with sound in it.
    // not user text in the block below: the words an Ogg file of Opus begins with
    std::vector<std::uint32_t> takePackets (juce::MemoryBlock& ogg)
    {
        auto* const bytes = static_cast<char*> (ogg.getData());
        const auto end = ogg.getSize();
        constexpr size_t pageHead = 27, headBytes = 19;
        std::vector<std::uint32_t> sizes;
        size_t taken = 0;
        auto goesOn = false; // the last packet, on the next page

        // Each page has a head, a table of its pieces' sizes, and the pieces. A packet is made of pieces of 255 bytes and one
        // shorter, which ends it, and may go on over the page's end.
        for (size_t page = 0; page < end;)
        {
            if (page + pageHead > end || std::memcmp (bytes + page, "OggS", 4) != 0)
                return {};

            const auto* const pieces = reinterpret_cast<const unsigned char*> (bytes + page + pageHead);
            const auto numPieces = (size_t) (unsigned char) bytes[page + pageHead - 1];
            const auto start = page + pageHead + numPieces;
            size_t length = 0;

            if (start > end)
                return {};

            for (size_t i = 0; i < numPieces; ++i)
            {
                if (! std::exchange (goesOn, pieces[i] == 255))
                    sizes.push_back (0);

                sizes.back() += pieces[i];
                length += pieces[i];
            }

            if (start + length > end)
                return {};

            std::memmove (bytes + taken, bytes + start, length);
            taken += length;
            page = start + length;
        }

        if (goesOn || sizes.size() < 3 || sizes[0] < headBytes || std::memcmp (bytes, "OpusHead", 8) != 0)
            return {};

        return sizes;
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

    // How a picture would lie: as it is.
    std::string makeMatrix()
    {
        return write32 ({ 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000 });
    }

    // The packets that lie together in the file, a second of sound, or more where there would be too many places to index.
    juce::int64 getChunkPackets (const Tracks& tracks)
    {
        const auto numSeconds = ((juce::int64) tracks.front()->getSizes().size() + secondPackets - 1) / secondPackets;
        return secondPackets * (((juce::int64) tracks.size() * numSeconds + mostChunks - 1) / mostChunks);
    }

    // Calls a function for each chunk in the order the file has them, with its track and its first and last packet: the
    // first of each track, then the second of each.
    template <typename Function>
    void forEachChunk (const Tracks& tracks, Function&& function)
    {
        const auto numPackets = tracks.front()->getSizes().size(), each = (size_t) getChunkPackets (tracks);

        for (size_t first = 0; first < numPackets; first += each)
            for (size_t track = 0; track < tracks.size(); ++track)
                function (track, first, std::min (numPackets, first + each));
    }

    // What the index says of a track, the chunks of which begin in the file where `chunks` says.
    // not user text in the block below: the names of an MP4 file's boxes and kinds
    std::string indexTrack (const OpusTrack& track, int number, juce::int64 chunkPackets, const std::string& chunks)
    {
        const auto numPackets = (juce::int64) track.getSizes().size(), numChunks = (numPackets + chunkPackets - 1) / chunkPackets;
        const auto lastChunk = numPackets - (numChunks - 1) * chunkPackets; // its packets
        const auto skipped = (juce::int64) track.getNumSkipped(), sound = track.getNumSamples();
        const auto lastPacket = skipped + sound - (numPackets - 1) * packetSamples; // its samples, as far as the sound goes
        const auto rate = (juce::int64) opusSampleRate;
        std::string sizes;

        for (const auto size : track.getSizes())
            sizes += write32 ({ size });

        // How the sound is coded: two channels at 48 kHz, so many samples left out before it, and no gain.
        const auto head = makeBox ("dOps", write16 ({ 2, skipped }) + write32 ({ rate }) + write16 ({ 0 }) + '\0');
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
        const auto information = makeBox ("smhd", write32 ({ 0, 0 })) + makeBox ("dinf", makeBox ("dref", write32 ({ 0, 1 }) + inThisFile))
                                 + makeBox ("stbl", tables);
        const auto media = makeBox ("mdhd", write32 ({ 0, 0, 0, rate, skipped + sound }) + write16 ({ 0x55c4, 0 })) // in no language
                           + makeBox ("hdlr", write32 ({ 0, 0 }) + "soun" + write32 ({ 0, 0, 0 }) + "Sound" + '\0')
                           + makeBox ("minf", information);

        // The sound in what the packets have: how long it is, where it begins, and how fast it goes.
        const auto edit = makeBox ("elst", write32 ({ 0, 1, sound, skipped, 0x10000 }));

        return makeBox ("trak", makeBox ("tkhd", write32 ({ 3, 0, 0, number, 0, sound, 0, 0 }) + write16 ({ 0, 0, 0x100, 0 }) + makeMatrix()
                                                     + write32 ({ 0, 0 }))
                                    + makeBox ("edts", edit) + makeBox ("mdia", media));
    }

    // What comes before the packets, the first of which is at `soundStart` in the file.
    // not user text in the block below: the names of an MP4 file's boxes and kinds
    std::string makeIndex (const Tracks& tracks, juce::int64 soundStart)
    {
        std::vector<std::string> chunks (tracks.size()); // where in the file each of a track's begins
        auto at = soundStart;

        forEachChunk (tracks,
                      [&] (size_t track, size_t first, size_t end)
                      {
                          chunks[track] += write32 ({ at });

                          for (auto i = first; i < end; ++i)
                              at += tracks[track]->getSizes()[i];
                      });

        auto file = makeBox ("mvhd", write32 ({ 0, 0, 0, (juce::int64) opusSampleRate, tracks.front()->getNumSamples(), 0x10000 })
                                         + write16 ({ 0x100, 0, 0, 0, 0, 0 }) + makeMatrix()
                                         + write32 ({ 0, 0, 0, 0, 0, 0, (juce::int64) tracks.size() + 1 }));

        for (size_t i = 0; i < tracks.size(); ++i)
            file += indexTrack (*tracks[i], (int) i + 1, getChunkPackets (tracks), chunks[i]);

        return makeBox ("ftyp", "isom" + write32 ({ 512 }) + "isom" + "iso2" + "mp41") + makeBox ("moov", file);
    }

    juce::int64 countBytes (const Tracks& tracks)
    {
        juce::int64 bytes = 0;

        for (const auto* track : tracks)
            for (const auto size : track->getSizes())
                bytes += size;

        return bytes;
    }
} // namespace

//==============================================================================
OpusTrack::OpusTrack (int bitRate)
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
    failed = coder == nullptr;
}

OpusTrack::~OpusTrack() = default;

bool OpusTrack::write (const juce::AudioBuffer<float>& sound, int start, int num)
{
    failed = failed || coder == nullptr || ! coder->writeFromAudioSampleBuffer (sound, start, num);
    numSamples += std::max (0, num);
    return ! failed;
}

bool OpusTrack::write (const int** channels, int num)
{
    failed = failed || coder == nullptr || (num > 0 && ! coder->write (channels, num));
    numSamples += std::max (0, num);
    return ! failed;
}

bool OpusTrack::finish()
{
    if (coder == nullptr)
        return ! failed;

    coder = nullptr; // which codes the last of the sound as it goes, and ends the Ogg file
    sizes = takePackets (ogg);

    // As many packets as the sound reaches into: the coder may have gone on after its end.
    if (! failed && numSamples > 0 && ! sizes.empty())
    {
        const auto* const bytes = static_cast<const char*> (ogg.getData());
        packets = bytes + sizes[0] + sizes[1]; // those two aren't sound
        numSkipped = juce::ByteOrder::littleEndianShort (bytes + 10);
        sizes.erase (sizes.begin(), sizes.begin() + 2);

        if (const auto numPackets = (size_t) ((numSkipped + numSamples + packetSamples - 1) / packetSamples); numPackets <= sizes.size())
        {
            sizes.resize (numPackets);
            return true;
        }
    }

    sizes.clear();
    failed = true;
    return false;
}

//==============================================================================
juce::int64 measureOpusFile (const Tracks& tracks)
{
    return (juce::int64) makeIndex (tracks, 0).size() + boxHead + countBytes (tracks);
}

bool writeOpusFile (juce::FileOutputStream& file, const Tracks& tracks)
{
    const auto isAlike = [&tracks] (const OpusTrack* track)
    { return track->getNumSamples() == tracks.front()->getNumSamples() && track->getSizes().size() == tracks.front()->getSizes().size(); };

    if (tracks.empty() || tracks.front()->getSizes().empty() || ! std::all_of (tracks.begin(), tracks.end(), isAlike))
        return false;

    // The index once to know how long it is, and once with where the sound begins then.
    const auto soundBytes = countBytes (tracks), soundStart = (juce::int64) makeIndex (tracks, 0).size() + boxHead;

    if (soundStart + soundBytes > std::numeric_limits<std::uint32_t>::max())
        return false;

    const auto index = makeIndex (tracks, soundStart) + write32 ({ boxHead + soundBytes }) + "mdat"; // not user text: a box's name
    auto written = file.write (index.data(), index.size());
    std::vector<const char*> next;

    for (const auto* track : tracks)
        next.push_back (track->getPackets());

    forEachChunk (tracks,
                  [&] (size_t track, size_t first, size_t end)
                  {
                      const auto& sizes = tracks[track]->getSizes();
                      size_t length = 0;

                      for (auto i = first; i < end; ++i)
                          length += sizes[i];

                      written = written && file.write (std::exchange (next[track], next[track] + length), length);
                  });

    file.flush(); // onto the disk, which may only now say that it is full
    return written && ! file.getStatus().failed();
}
} // namespace phazite
