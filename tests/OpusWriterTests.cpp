// SPDX-License-Identifier: AGPL-3.0-or-later
// The file a share link has of a song (src/player/project/internal/OpusWriter.h): Opus in an MP4 file, whose index says where
// in the file each packet of sound is, and where in the packets the song begins and ends; and one with several tracks, as it
// has the song's stems (OpusFile.h). The packets are those of JUCE's own file of the same sound, which JUCE's reader plays.
// An export of a song as one is in SharedSongTests.cpp.
#include "OpusFiles.h"
#include "TestHelpers.h"
#include "player/project/Export.h"
#include "player/project/internal/OpusFile.h"
#include "player/project/internal/OpusWriter.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using phazite::OpusTrack;
using phazite::test::Boxes;
using phazite::test::read16;
using phazite::test::read32;
using phazite::test::readPackets;
using phazite::test::readTable;

namespace
{
constexpr double testRate = phazite::opusSampleRate;
constexpr int packetSamples = 960, chunkPackets = 50;

// A tone that rises evenly on the left, and one that falls on the right: no two places in it sound alike, and at so high a
// pitch a place a sample off is another sound.
juce::AudioBuffer<float> makeTones (int numSamples)
{
    juce::AudioBuffer<float> sound (2, numSamples);

    for (int i = 0; i < numSamples; ++i)
    {
        const auto t = i / testRate;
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
    return phazite::test::readBytes (file);
}

// The sound as JUCE's own Opus file, an Ogg one, at the same bit rate, or at another of those JUCE has (256 kbit/s).
juce::MemoryBlock writeOgg (const juce::AudioBuffer<float>& sound, int quality = 9)
{
    juce::MemoryBlock ogg;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (ogg, false);
    const auto options = juce::AudioFormatWriterOptions {}.withSampleRate (testRate).withNumChannels (2).withBitsPerSample (32);
    const auto writer = juce::OpusAudioFormat().createWriterFor (stream, options.withQualityOptionIndex (quality));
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
        CHECK (read32 (coding, 24) == (juce::int64) testRate * 65536);
        CHECK (read32 (boxes["moov/trak/mdia/minf/dinf/dref/url "], 0) == 1);

        const auto& head = boxes["moov/trak/mdia/minf/stbl/stsd/Opus/dOps"];
        REQUIRE (head.size() == 11);
        CHECK (read16 (head, 0) == 2); // its version, 0, and two channels
        CHECK (read16 (head, 2) == skipped);
        CHECK (read32 (head, 4) == (juce::int64) testRate);
        CHECK (read16 (head, 8) == 0); // as loud as it is
        CHECK (head[10] == 0);

        // How long everything is: the song, and with what comes before it.
        CHECK (read32 (boxes["moov/mvhd"], 12) == (juce::int64) testRate);
        CHECK (read32 (boxes["moov/mvhd"], 16) == length);
        CHECK (read32 (boxes["moov/trak/tkhd"], 20) == length);
        CHECK (read32 (boxes["moov/trak/mdia/mdhd"], 12) == (juce::int64) testRate);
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
    CHECK (8.0 * (double) bytes.size() / (noise.getNumSamples() / testRate) == doctest::Approx (256000.0).epsilon (0.08));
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

namespace
{
// Tracks as a file of them has them, or nothing if it couldn't be written.
std::string writeTracks (const std::vector<const OpusTrack*>& tracks)
{
    const phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Stems.mp4");
    juce::FileOutputStream stream (file, 0);
    REQUIRE (stream.openedOk());
    return phazite::writeOpusFile (stream, tracks) ? phazite::test::readBytes (file) : std::string();
}

void code (OpusTrack& track, const juce::AudioBuffer<float>& sound)
{
    REQUIRE (track.write (sound, 0, sound.getNumSamples()));
    REQUIRE (track.finish());
}
} // namespace

TEST_CASE ("The stems of a link are tracks of one file, a second of each after the other, each with its own packets")
{
    constexpr int skipped = 312, length = 150000;
    const auto tones = makeTones (length);
    juce::AudioBuffer<float> softer (tones), silence (2, length);
    softer.applyGain (0.1f);
    silence.clear();

    // Each at a bit rate of its own, which JUCE has by its place among them: 160, 96 and 256 kbit/s.
    OpusTrack first (160), second (96), third (256);
    code (first, tones);
    code (second, softer);
    code (third, silence);
    const std::vector<const OpusTrack*> tracks { &first, &second, &third };
    const auto bytes = writeTracks (tracks);
    REQUIRE_FALSE (bytes.empty());
    CHECK (phazite::measureOpusFile (tracks) == (juce::int64) bytes.size());

    const Boxes boxes (bytes);
    REQUIRE (boxes.numTracks == 3);
    CHECK (boxes.order.startsWith ("ftyp moov moov/mvhd moov/trak "));
    CHECK (boxes.order.endsWith ("mdat "));
    const auto& file = boxes["moov/mvhd"];
    CHECK (read32 (file, 16) == length);
    CHECK (read32 (file, file.size() - 4) == 4); // the number that one more track would have

    constexpr int numPackets = (skipped + length + packetSamples - 1) / packetSamples,
                  numChunks = (numPackets + chunkPackets - 1) / chunkPackets;
    std::vector<std::vector<juce::int64>> chunks;

    for (int track = 1; track <= 3; ++track)
    {
        CAPTURE (track);
        CHECK (read32 (boxes.ofTrack (track, "tkhd"), 12) == track);
        CHECK (read32 (boxes.ofTrack (track, "tkhd"), 20) == length);
        CHECK (readTable (boxes.ofTrack (track, "edts/elst"), 3) == std::vector<juce::int64> { length, skipped, 0x10000 });
        chunks.push_back (readTable (boxes.ofTrack (track, "mdia/minf/stbl/stco"), 1));
        REQUIRE ((int) chunks.back().size() == numChunks);

        // What JUCE's writer makes of its sound alone.
        const auto packets = readPackets (bytes, boxes, track);
        const auto made = readOggPackets (writeOgg (track == 1   ? tones
                                                    : track == 2 ? softer
                                                                 : silence,
                                                    track == 1   ? 6
                                                    : track == 2 ? 3
                                                                 : 9));
        REQUIRE ((int) packets.size() == numPackets);
        REQUIRE (made.size() >= packets.size() + 2);
        CHECK (std::equal (packets.begin(), packets.end(), made.begin() + 2));
    }

    // The chunks take turns, one right after the other, from the sound's start to the file's end.
    auto at = (juce::int64) (bytes.size() - boxes["mdat"].size());

    for (size_t chunk = 0; chunk < (size_t) numChunks; ++chunk)
    {
        for (size_t track = 0; track < 3; ++track)
        {
            CHECK (chunks[track][chunk] == at);
            const auto& sizes = tracks[track]->getSizes();

            for (auto i = chunk * chunkPackets; i < std::min (sizes.size(), (chunk + 1) * chunkPackets); ++i)
                at += sizes[i];
        }
    }

    CHECK (at == (juce::int64) bytes.size());

    // And each plays, in its place.
    const auto played = phazite::test::playTrack (bytes, 2);
    REQUIRE (played.getNumSamples() == length);
    auto apart = played;

    for (int channel = 0; channel < 2; ++channel)
        apart.addFrom (channel, 0, softer, channel, 0, length, -1.0f);

    CHECK (apart.getRMSLevel (0, 0, length) < 0.2f * softer.getRMSLevel (0, 0, length));
}

TEST_CASE ("A file of so many stems that a second of each would be more places than a link takes has two seconds in each")
{
    juce::AudioBuffer<float> silence (2, 480000);
    silence.clear();
    OpusTrack track (96);
    code (track, silence);

    // 1100 times 11 chunks, as what comes before the sound reaches into an eleventh second.
    const std::vector<const OpusTrack*> few (1090, &track), many (1100, &track);
    const auto countChunks = [] (const std::vector<const OpusTrack*>& tracks, int packets)
    {
        const auto bytes = writeTracks (tracks);
        const Boxes boxes (bytes);
        CHECK ((int) tracks.size() == boxes.numTracks);
        CHECK (readPackets (bytes, boxes, 2) == readPackets (bytes, boxes, 1));
        CHECK (readTable (boxes.ofTrack (1, "mdia/minf/stbl/stsc"), 3)[1] == packets);
        return tracks.size() * readTable (boxes.ofTrack (1, "mdia/minf/stbl/stco"), 1).size();
    };

    CHECK (countChunks (few, 50) == 1090 * 11);
    CHECK (countChunks (many, 100) == 1100 * 6);
}

TEST_CASE ("Stems that aren't equally long, or have no sound, make no file")
{
    const auto sound = makeTones (4800);
    OpusTrack whole (160), shorter (160), empty (160), going (160);
    code (whole, sound);
    REQUIRE (shorter.write (sound, 0, 4799));
    REQUIRE (shorter.finish());
    CHECK_FALSE (empty.finish());
    CHECK (empty.getSizes().empty());
    REQUIRE (going.write (sound, 0, 4800));

    CHECK_FALSE (writeTracks ({ &whole, &whole }).empty());
    CHECK (writeTracks ({ &whole, &shorter }).empty());
    CHECK (writeTracks ({ &whole, &empty }).empty());
    CHECK (writeTracks ({ &empty }).empty());
    CHECK (writeTracks ({ &whole, &going }).empty()); // which isn't finished
    CHECK (writeTracks ({}).empty());

    // Nothing is written to one after its end.
    CHECK_FALSE (whole.write (sound, 0, 100));
}
