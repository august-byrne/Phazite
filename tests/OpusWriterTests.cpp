// SPDX-License-Identifier: AGPL-3.0-or-later
// The file a share link has of a song (src/player/project/internal/OpusWriter.h): Opus in an MP4 file, whose index says where
// in the file each packet of sound is, and where in the packets the song begins and ends. The packets are those of JUCE's own
// file of the same sound, which JUCE's reader plays. An export of a song as one is in ExportTests.cpp.
#include "TestHelpers.h"
#include "player/project/Export.h"
#include "player/project/internal/OpusWriter.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr double sampleRate = phazite::opusSampleRate;
constexpr int packetSamples = 960, chunkPackets = 50;

// A tone that rises evenly on the left, and one that falls on the right: no two places in it sound alike, and at so high a
// pitch a place a sample off is another sound.
juce::AudioBuffer<float> makeTones (int numSamples)
{
    juce::AudioBuffer<float> sound (2, numSamples);

    for (int i = 0; i < numSamples; ++i)
    {
        const auto t = i / sampleRate;
        constexpr auto turn = juce::MathConstants<double>::twoPi;
        sound.setSample (0, i, (float) (0.4 * std::sin (turn * (3000.0 * t + 200.0 * t * t))));
        sound.setSample (1, i, (float) (0.3 * std::sin (turn * (7000.0 * t - 200.0 * t * t))));
    }

    return sound;
}

// The sound as the writer's file, or nothing if it couldn't be written.
std::string writeFile (const juce::AudioBuffer<float>& sound)
{
    const phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Song.mp4");
    const auto writer = phazite::OpusWriter::create (file);
    REQUIRE (writer != nullptr);

    // A few samples at a time, as an export does.
    for (int start = 0; start < sound.getNumSamples(); start += 8192)
        REQUIRE (writer->writeFromAudioSampleBuffer (sound, start, std::min (8192, sound.getNumSamples() - start)));

    REQUIRE (writer->finish());
    juce::MemoryBlock bytes;
    REQUIRE (file.loadFileAsData (bytes));
    return { bytes.begin(), bytes.end() };
}

// The sound as JUCE's own Opus file, an Ogg one, at the same bit rate.
juce::MemoryBlock writeOgg (const juce::AudioBuffer<float>& sound)
{
    juce::MemoryBlock ogg;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (ogg, false);
    const auto options = juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate).withNumChannels (2).withBitsPerSample (32);
    const auto writer = juce::OpusAudioFormat().createWriterFor (stream, options.withQualityOptionIndex (9)); // 256 kbps
    REQUIRE (writer != nullptr);
    REQUIRE (writer->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()));
    return ogg; // whole once the writer has gone, before this is given back
}

// The packets of an Ogg file: its head, its tags, and then the sound.
std::vector<std::string> readOggPackets (const juce::MemoryBlock& ogg)
{
    const std::string bytes (ogg.begin(), ogg.end());
    std::vector<std::string> packets { {} };

    for (size_t page = 0; page < bytes.size();)
    {
        REQUIRE (bytes.compare (page, 4, "OggS") == 0);
        const auto numPieces = (size_t) (unsigned char) bytes[page + 26];
        auto at = page + 27 + numPieces;

        for (size_t i = 0; i < numPieces; ++i)
        {
            const auto size = (size_t) (unsigned char) bytes[page + 27 + i];
            packets.back() += bytes.substr (at, size);
            at += size;

            if (size < 255)
                packets.emplace_back();
        }

        page = at;
    }

    REQUIRE (packets.back().empty());
    packets.pop_back();
    REQUIRE (packets.size() > 2);
    return packets;
}

int read16 (const std::string& bytes, size_t at)
{
    REQUIRE (at + 2 <= bytes.size());
    return ((unsigned char) bytes[at] << 8) + (unsigned char) bytes[at + 1];
}

juce::int64 read32 (const std::string& bytes, size_t at)
{
    return (juce::int64) read16 (bytes, at) * 65536 + read16 (bytes, at + 2);
}

// The numbers of a table, after how many rows it has.
std::vector<juce::int64> readTable (const std::string& table, int columns)
{
    std::vector<juce::int64> numbers;
    REQUIRE ((juce::int64) table.size() == 8 + 4 * columns * read32 (table, 4));

    for (size_t at = 8; at < table.size(); at += 4)
        numbers.push_back (read32 (table, at));

    return numbers;
}

// What is in each box of an MP4 file, by the names of the boxes on the way to it ("moov/trak/tkhd"), and the names in their
// order.
struct Boxes
{
    explicit Boxes (const std::string& bytes) { read (bytes, 0, {}); }

    void read (const std::string& bytes, size_t at, const std::string& path)
    {
        // Those with others in them, and how much comes before these.
        static const std::map<std::string, size_t> outer { { "moov", 0 }, { "trak", 0 }, { "edts", 0 }, { "mdia", 0 },  { "minf", 0 },
                                                           { "dinf", 0 }, { "stbl", 0 }, { "stsd", 8 }, { "Opus", 28 }, { "dref", 8 } };

        while (at < bytes.size())
        {
            const auto size = (size_t) read32 (bytes, at);
            const auto name = bytes.substr (at + 4, 4);
            REQUIRE (size >= 8);
            REQUIRE (at + size <= bytes.size());
            const auto inside = bytes.substr (at + 8, size - 8);
            CHECK (contents.count (path + name) == 0);
            contents[path + name] = inside;
            order << juce::String (path + name) << " ";

            if (const auto found = outer.find (name); found != outer.end())
                read (inside, found->second, path + name + "/");

            at += size;
        }
    }

    const std::string& operator[] (const std::string& path) const
    {
        const auto found = contents.find (path);
        REQUIRE_MESSAGE (found != contents.end(), path);
        return found->second;
    }

    std::map<std::string, std::string> contents;
    juce::String order;
};

// The packets of an MP4 file's sound, as its index leads to them.
std::vector<std::string> readPackets (const std::string& bytes, const Boxes& boxes)
{
    const std::string tables ("moov/trak/mdia/minf/stbl/");
    const auto perChunk = readTable (boxes[tables + "stsc"], 3), chunks = readTable (boxes[tables + "stco"], 1);
    const auto& sizes = boxes[tables + "stsz"];
    std::vector<std::string> packets;

    for (size_t chunk = 0, row = 0; chunk < chunks.size(); ++chunk)
    {
        // A row holds from its chunk to the next row's.
        if (3 * (row + 1) < perChunk.size() && perChunk[3 * (row + 1)] == (juce::int64) chunk + 1)
            ++row;

        auto at = (size_t) chunks[chunk];

        for (juce::int64 i = 0; i < perChunk[3 * row + 1]; ++i)
        {
            const auto size = (size_t) read32 (sizes, 12 + 4 * packets.size());
            REQUIRE (at + size <= bytes.size());
            packets.push_back (bytes.substr (at, size));
            at += size;
        }
    }

    CHECK ((juce::int64) packets.size() == read32 (sizes, 8));
    return packets;
}
} // namespace

TEST_CASE ("A song for a link is an MP4 file whose index leads to each packet of its sound, and says where the song begins and ends")
{
    // From a sample to a few seconds, and where the last packet, and the last chunk, is just full or one sample over.
    constexpr int skipped = 312; // before the song, by its coder
    const auto tones = makeTones (150000);

    for (const auto length : { 1, 100, packetSamples - skipped, packetSamples - skipped + 1, chunkPackets * packetSamples - skipped,
                               chunkPackets * packetSamples - skipped + 1, 2 * chunkPackets * packetSamples - skipped, 100001, 150000 })
    {
        INFO (length, " samples");
        juce::AudioBuffer<float> sound (2, length);

        for (int channel = 0; channel < 2; ++channel)
            sound.copyFrom (channel, 0, tones, channel, 0, length);

        const auto bytes = writeFile (sound);
        const Boxes boxes (bytes);
        const auto numPackets = (skipped + length + packetSamples - 1) / packetSamples;

        // The index comes before the sound, and nothing after it.
        CHECK (boxes.order.startsWith ("ftyp moov "));
        CHECK (boxes.order.endsWith ("mdat "));
        CHECK (boxes["ftyp"].substr (0, 4) == "isom");

        // What it is of: one track of sound, Opus, stereo.
        CHECK (boxes["moov/trak/mdia/hdlr"].substr (8, 4) == "soun");
        const auto& coding = boxes["moov/trak/mdia/minf/stbl/stsd/Opus"];
        CHECK (read16 (coding, 6) == 1);  // the sound is where the first of its places says, in this file
        CHECK (read16 (coding, 16) == 2); // channels
        CHECK (read32 (coding, 24) == (juce::int64) sampleRate * 65536);
        CHECK (read32 (boxes["moov/trak/mdia/minf/dinf/dref/url "], 0) == 1);

        const auto& head = boxes["moov/trak/mdia/minf/stbl/stsd/Opus/dOps"];
        REQUIRE (head.size() == 11);
        CHECK (read16 (head, 0) == 2); // its version, 0, and two channels
        CHECK (read16 (head, 2) == skipped);
        CHECK (read32 (head, 4) == (juce::int64) sampleRate);
        CHECK (read16 (head, 8) == 0); // as loud as it is
        CHECK (head[10] == 0);

        // How long everything is: the song, and with what comes before it.
        CHECK (read32 (boxes["moov/mvhd"], 12) == (juce::int64) sampleRate);
        CHECK (read32 (boxes["moov/mvhd"], 16) == length);
        CHECK (read32 (boxes["moov/trak/tkhd"], 20) == length);
        CHECK (read32 (boxes["moov/trak/mdia/mdhd"], 12) == (juce::int64) sampleRate);
        CHECK (read32 (boxes["moov/trak/mdia/mdhd"], 16) == skipped + length);
        CHECK (readTable (boxes["moov/trak/edts/elst"], 3) == std::vector<juce::int64> { length, skipped, 0x10000 });

        // Each packet has 20 ms, and the last what is left.
        const auto lengths = readTable (boxes["moov/trak/mdia/minf/stbl/stts"], 2);
        const auto last = skipped + length - (numPackets - 1) * packetSamples;
        CHECK (lengths
               == (numPackets == 1 ? std::vector<juce::int64> { 1, last }
                                   : std::vector<juce::int64> { numPackets - 1, packetSamples, 1, last }));

        // The chunks, of a second each, are one right after the other, from the sound's start to the file's end.
        const auto chunks = readTable (boxes["moov/trak/mdia/minf/stbl/stco"], 1);
        const auto packets = readPackets (bytes, boxes);
        const auto soundStart = bytes.size() - boxes["mdat"].size();
        REQUIRE ((int) packets.size() == numPackets);
        CHECK ((int) chunks.size() == (numPackets + chunkPackets - 1) / chunkPackets);
        auto at = soundStart;

        for (size_t i = 0; i < packets.size(); ++i)
        {
            if (i % chunkPackets == 0)
                CHECK (chunks[i / chunkPackets] == (juce::int64) at);

            at += packets[i].size();
        }

        CHECK (at == bytes.size());

        // A decoder that jumps begins four packets earlier.
        CHECK (read16 (boxes["moov/trak/mdia/minf/stbl/sgpd"], 16) == 65536 - 4);
        CHECK (read32 (boxes["moov/trak/mdia/minf/stbl/sbgp"], 12) == numPackets);

        // They are what JUCE's writer makes of the sound, to the last byte, and leave out as much before it.
        const auto made = readOggPackets (writeOgg (sound));
        CHECK ((unsigned char) made[0][10] + 256 * (unsigned char) made[0][11] == skipped);
        REQUIRE (made.size() >= packets.size() + 2);
        CHECK (std::equal (packets.begin(), packets.end(), made.begin() + 2));
    }
}

TEST_CASE ("What a link plays is the song, each sample in its place, at 256 kbit/s")
{
    // The packets of the file are those of JUCE's own (the case above), which JUCE's reader plays.
    const auto sound = makeTones (480000);
    const auto ogg = writeOgg (sound);
    const std::unique_ptr<juce::AudioFormatReader> reader (
        juce::OpusAudioFormat().createReaderFor (std::make_unique<juce::MemoryInputStream> (ogg, false).release(), true));
    REQUIRE (reader != nullptr);
    REQUIRE (reader->lengthInSamples == sound.getNumSamples());
    juce::AudioBuffer<float> played (2, sound.getNumSamples());
    REQUIRE (reader->read (&played, 0, played.getNumSamples(), 0, true, true));

    for (int channel = 0; channel < 2; ++channel)
    {
        played.addFrom (channel, 0, sound, channel, 0, sound.getNumSamples(), -1.0f);
        CHECK (played.getRMSLevel (channel, 0, played.getNumSamples()) < 0.03f * sound.getRMSLevel (channel, 0, sound.getNumSamples()));
    }

    // Noise, which needs all the bits there are.
    juce::AudioBuffer<float> noise (2, 480000);
    juce::Random random (5);

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < noise.getNumSamples(); ++i)
            noise.setSample (channel, i, 0.5f * random.nextFloat() - 0.25f);

    const auto bytes = writeFile (noise);
    CHECK (8.0 * (double) bytes.size() / (noise.getNumSamples() / sampleRate) == doctest::Approx (256000.0).epsilon (0.08));
}

TEST_CASE ("A song for a link is written of any samples, of one channel for both too, and of silence")
{
    auto wild = makeTones (48000);
    const auto calm = readOggPackets (writeOgg (wild)).size();

    for (int i = 10000; i < 12000; ++i)
        wild.setSample (i % 2, i, i % 3 == 0 ? 1.0e6f : (i % 3 == 1 ? std::numeric_limits<float>::quiet_NaN() : -INFINITY));

    const auto bytes = writeFile (wild);
    CHECK (readPackets (bytes, Boxes (bytes)).size() + 2 <= calm);

    juce::AudioBuffer<float> one (1, 20000), both (2, 20000);
    const auto tones = makeTones (20000);
    one.copyFrom (0, 0, tones, 0, 0, 20000);

    for (int channel = 0; channel < 2; ++channel)
        both.copyFrom (channel, 0, tones, 0, 0, 20000);

    CHECK (writeFile (one) == writeFile (both));

    juce::AudioBuffer<float> silence (2, 480000);
    silence.clear();
    const auto quiet = writeFile (silence);
    CHECK (quiet.size() < 10000); // a few bytes a packet
    CHECK (readPackets (quiet, Boxes (quiet)).size() == 501);
}

TEST_CASE ("A song for a link that couldn't be written isn't said to be")
{
    phazite::test::TemporaryFolder temp;
    CHECK (phazite::OpusWriter::create (temp.folder.getChildFile ("Nowhere").getChildFile ("Song.mp4")) == nullptr);

    const auto empty = phazite::OpusWriter::create (temp.folder.getChildFile ("Empty.mp4"));
    REQUIRE (empty != nullptr);
    CHECK_FALSE (empty->finish());

    const auto sound = makeTones (4800);
    const auto done = phazite::OpusWriter::create (temp.folder.getChildFile ("Done.mp4"));
    REQUIRE (done != nullptr);
    CHECK (done->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()));
    CHECK (done->finish());
    CHECK_FALSE (done->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()));
    CHECK_FALSE (done->finish());

#if JUCE_LINUX
    // Two places that take a file: one says at each write that it is full, the other only at the end that it keeps nothing.
    for (const std::string place : { "/dev/full", "/dev/null" })
    {
        CAPTURE (place);
        const auto lost = phazite::OpusWriter::create (juce::File (place));
        REQUIRE (lost != nullptr);
        CHECK (lost->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples())); // held in memory until the end
        CHECK_FALSE (lost->finish());
    }
#endif
}
