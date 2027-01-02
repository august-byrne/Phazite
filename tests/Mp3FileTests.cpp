// SPDX-License-Identifier: AGPL-3.0-or-later
// MP3 files: written with LAME (src/player/project/internal/Mp3Writer.h), and read in place, from the sound's first sample to
// its last and the same however a place in them is reached, whole or damaged (src/song/engine/Mp3File.h). An export of a
// song as one, and its import, are in ExportTests.cpp.
#include "TestHelpers.h"
#include "player/project/Export.h"
#include "player/project/internal/Mp3Writer.h"
#include "song/engine/AudioFiles.h"
#include "song/engine/Mp3File.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

namespace
{
// Notes of an eighth of a second, each with a sharp start and with a pitch and a level of its own, others on the right than on
// the left: no two places in it sound alike.
juce::AudioBuffer<float> makeNotes (int numSamples, double sampleRate, int seed = 1)
{
    juce::AudioBuffer<float> sound (2, numSamples);
    juce::Random random (seed);
    const auto noteLength = juce::roundToInt (sampleRate / 8.0);

    for (int channel = 0; channel < 2; ++channel)
        for (int start = 0; start < numSamples; start += noteLength)
        {
            const auto turn = juce::MathConstants<double>::twoPi * (300.0 + 3000.0 * random.nextDouble()) / sampleRate;
            const auto level = 0.1 + 0.3 * random.nextDouble();

            for (int i = 0; i < std::min (noteLength, numSamples - start); ++i)
                sound.setSample (channel, start + i, (float) (level * std::exp (-3.0 * i / noteLength) * std::sin (turn * i)));
        }

    return sound;
}

// Writes a sound as an MP3 file. False if it couldn't be.
bool writeMp3 (const juce::File& file, const juce::AudioBuffer<float>& sound, double sampleRate, int bitRate)
{
    file.deleteFile();
    const auto writer = phazite::Mp3Writer::create (file, sampleRate, bitRate);
    return writer != nullptr && writer->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()) && writer->finish();
}

juce::MemoryBlock readBytes (const juce::File& file)
{
    juce::MemoryBlock bytes;
    REQUIRE (file.loadFileAsData (bytes));
    return bytes;
}

juce::AudioBuffer<float> readAll (juce::AudioFormatReader& reader)
{
    juce::AudioBuffer<float> sound (2, (int) reader.lengthInSamples);
    REQUIRE (reader.read (&sound, 0, sound.getNumSamples(), 0, true, true));
    return sound;
}

// How far a stretch of a sound is from one of another, in dB of its own level.
double getDifference (const juce::AudioBuffer<float>& sound, int start, const juce::AudioBuffer<float>& other, int otherStart,
                      int numSamples)
{
    double difference = 0.0, level = 0.0;

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < numSamples; ++i)
        {
            const double a = sound.getSample (channel, start + i), b = other.getSample (channel, otherStart + i);
            difference += (a - b) * (a - b);
            level += a * a;
        }

    return 10.0 * std::log10 (difference / level);
}

// Whether a stretch of a sound is one of another, to the last bit.
bool isSame (const juce::AudioBuffer<float>& sound, int start, const juce::AudioBuffer<float>& other, int otherStart, int numSamples)
{
    REQUIRE (start + numSamples <= sound.getNumSamples());
    REQUIRE (otherStart + numSamples <= other.getNumSamples());

    for (int channel = 0; channel < 2; ++channel)
        if (std::memcmp (sound.getReadPointer (channel, start), other.getReadPointer (channel, otherStart),
                         (size_t) numSamples * sizeof (float))
            != 0)
            return false;

    return true;
}

// Reads a file from its start to its end, then stretches of it all over the place, which must be the same to the last bit, and
// some past its end, which must be silent. Every read must succeed. Returns the sound.
juce::AudioBuffer<float> readFromEverywhere (const juce::File& file)
{
    const auto reader = phazite::makeAudioReader (file);
    REQUIRE (reader != nullptr);
    auto sound = readAll (*reader);
    juce::Random random (3);
    int different = 0;

    for (int i = 0; i < 150; ++i)
    {
        const auto start = random.nextInt (sound.getNumSamples());
        const auto length = std::min (1 + random.nextInt (4000), sound.getNumSamples() - start);
        juce::AudioBuffer<float> part (2, length);
        REQUIRE (reader->read (&part, 0, length, start, true, true));
        different += isSame (part, 0, sound, start, length) ? 0 : 1;
    }

    CHECK (different == 0);

    // As far past it as a place can be: where it is further than a whole number of 32 bits counts, nothing is read from a place
    // that one would make of it.
    for (const auto past :
         { -100LL, 0LL, 1LL << 31, (1LL << 31) + 5000, 3LL << 30, (1LL << 32) - 1, 1LL << 32, (1LL << 32) + 1000, 1LL << 40 })
    {
        CAPTURE (past);
        juce::AudioBuffer<float> part (2, 600);

        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::fill (part.getWritePointer (channel), 1.0f, part.getNumSamples());

        REQUIRE (reader->read (&part, 0, part.getNumSamples(), reader->lengthInSamples + past, true, true));
        const auto inFile = past < 0 ? (int) -past : 0;
        CHECK ((inFile == 0 || isSame (part, 0, sound, sound.getNumSamples() - inFile, inFile)));
        CHECK (juce::exactlyEqual (part.getMagnitude (inFile, part.getNumSamples() - inFile), 0.0f));
    }

    return sound;
}

constexpr int frameSamples = 1152;
constexpr int coderSilence = 576 + 529; // what LAME puts before the sound, with what a decoder adds
} // namespace

TEST_CASE ("An MP3 plays the sound it was written from, each sample in its place and at its level, at every bit rate")
{
    phazite::test::TemporaryFolder temp;
    std::vector<std::pair<double, int>> kinds { { 22050.0, 64 } }; // a rate whose frames are half as long, which no export has

    for (const auto sampleRate : { 44100.0, 48000.0 })
        for (const auto bitRate : phazite::exportBitRates)
            kinds.emplace_back (sampleRate, bitRate);

    for (const auto& kind : kinds)
    {
        const auto sampleRate = kind.first;
        const auto bitRate = kind.second;
        INFO (sampleRate, " Hz, ", bitRate, " kbps");
        const auto sound = makeNotes (juce::roundToInt (2.3 * sampleRate), sampleRate);
        const auto length = sound.getNumSamples();
        const auto file = temp.folder.getChildFile ("Notes.mp3");
        REQUIRE (writeMp3 (file, sound, sampleRate, bitRate));

        const auto reader = phazite::makeAudioReader (file);
        REQUIRE (reader != nullptr);
        CHECK (reader->getFormatName() == "MP3 file");
        CHECK (reader->sampleRate == doctest::Approx (sampleRate));
        CHECK (reader->numChannels == 2);
        CHECK (reader->usesFloatingPointData);
        REQUIRE (reader->lengthInSamples == length);

        // A sample early or late, such notes differ by more than a tenth of their level (-20 dB).
        const auto read = readAll (*reader);
        CHECK (getDifference (sound, 0, read, 0, length) < -25.0);
        CHECK (getDifference (sound, 1, sound, 0, length - 1) > -20.0);

        for (int channel = 0; channel < 2; ++channel)
            CHECK (read.getRMSLevel (channel, 0, length)
                   == doctest::Approx (sound.getRMSLevel (channel, 0, length)).epsilon (0.005)); // 0.04 dB

        // As large as its bit rate makes it: the sound with the coder's silence, up to whole frames, one before them, which
        // holds no sound, and one after them at most.
        const auto inFrame = sampleRate < 32000.0 ? frameSamples / 2 : frameSamples;
        const auto frameBytes = inFrame / sampleRate * bitRate * 125.0;
        const auto frames = (double) file.getSize() / frameBytes;
        CHECK (frames > (double) (length + coderSilence) / inFrame + 0.9);
        CHECK (frames < (double) (length + coderSilence) / inFrame + 3.1);
    }
}

TEST_CASE ("An MP3 is as long as the sound it was written from, however short")
{
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Short.mp3");

    for (const auto length : { 1, 100, 575, 576, 577, 1151, 1152, 1153, 2304, 5000, 44100, 44101 })
    {
        INFO (length, " samples");
        const auto sound = makeNotes (length, 44100.0);
        REQUIRE (writeMp3 (file, sound, 44100.0, 320));
        const auto reader = phazite::makeAudioReader (file);
        REQUIRE (reader != nullptr);
        CHECK (reader->lengthInSamples == length);
    }
}

TEST_CASE ("A place in an MP3 gives the same samples however it is reached, in a file that is whole, cut or damaged")
{
    // At 48 kHz and 128 kbps, every frame is as long, and the first is the tag that says how much silence is the coder's.
    constexpr double sampleRate = 48000.0;
    constexpr int frameBytes = 384;
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Notes.mp3");
    const auto sound = makeNotes (96000, sampleRate);
    REQUIRE (writeMp3 (file, sound, sampleRate, 128));
    const auto bytes = readBytes (file);
    const auto numFrames = (int) bytes.getSize() / frameBytes - 1; // of sound
    REQUIRE ((numFrames + 1) * frameBytes == (int) bytes.getSize());
    const auto whole = readFromEverywhere (file);
    REQUIRE (whole.getNumSamples() == sound.getNumSamples());
    const auto from = [&bytes] (int place) { return static_cast<const char*> (bytes.getData()) + place; };

    SUBCASE ("Without its tag: every frame counted, and the coder's silence played, as nothing tells of it")
    {
        REQUIRE (file.replaceWithData (from (frameBytes), bytes.getSize() - frameBytes));
        const auto read = readFromEverywhere (file);
        CHECK (read.getNumSamples() == numFrames * frameSamples);
        CHECK (isSame (whole, 0, read, coderSilence, whole.getNumSamples()));
    }

    SUBCASE ("Cut at its start, in the middle of a frame: from the first whole one on")
    {
        // The first frames that are left reach back to data that is gone, and are silent.
        constexpr int gone = 20;
        const auto cut = (1 + gone) * frameBytes - 100;
        REQUIRE (file.replaceWithData (from (cut), bytes.getSize() - (size_t) cut));
        const auto read = readFromEverywhere (file);
        CHECK (read.getNumSamples() == (numFrames - gone) * frameSamples);
        constexpr int after = 5 * frameSamples;
        CHECK (isSame (read, after, whole, gone * frameSamples + after - coderSilence, read.getNumSamples() - after - 2 * frameSamples));
    }

    SUBCASE ("Cut short, in the middle of a frame: the sound as far as it goes, then silence to the length it says")
    {
        constexpr int kept = 50;
        REQUIRE (file.replaceWithData (from (0), (size_t) ((1 + kept) * frameBytes + 100)));
        const auto read = readFromEverywhere (file);
        CHECK (read.getNumSamples() == whole.getNumSamples());
        CHECK (isSame (read, 0, whole, 0, (kept - 1) * frameSamples - coderSilence));
        const auto end = (kept + 3) * frameSamples;
        CHECK (juce::exactlyEqual (read.getMagnitude (end, read.getNumSamples() - end), 0.0f));
    }

    SUBCASE ("With what isn't sound in the middle of a frame: all after it in its place")
    {
        constexpr int damaged = 30;
        constexpr int place = (1 + damaged) * frameBytes + 100;
        juce::MemoryOutputStream more;
        more.write (from (0), place);
        juce::Random random (9);

        for (int i = 0; i < 1000; ++i)
            more.writeByte ((char) random.nextInt (256));

        more.write (from (place), bytes.getSize() - place);
        REQUIRE (file.replaceWithData (more.getData(), more.getDataSize()));
        const auto read = readFromEverywhere (file);
        CHECK (read.getNumSamples() == whole.getNumSamples());
        CHECK (isSame (read, 0, whole, 0, (damaged - 1) * frameSamples - coderSilence));
        constexpr int after = (damaged + 5) * frameSamples;
        CHECK (isSame (read, after, whole, after, read.getNumSamples() - after));
    }

    SUBCASE ("Two joined, of other bit rates and without tags, with a title between them")
    {
        // JUCE guesses such a file's length from its first frame's. Here its frames are counted.
        const auto second = temp.folder.getChildFile ("Second.mp3");
        REQUIRE (writeMp3 (second, makeNotes (48000, sampleRate, 2), sampleRate, 320));
        const auto secondBytes = readBytes (second);
        constexpr int secondFrameBytes = 960;
        const auto secondFrames = (int) secondBytes.getSize() / secondFrameBytes - 1;
        const auto* secondSound = static_cast<const char*> (secondBytes.getData()) + secondFrameBytes;
        const auto secondSize = secondBytes.getSize() - secondFrameBytes;
        REQUIRE (second.replaceWithData (secondSound, secondSize));
        const auto alone = readFromEverywhere (second);

        juce::MemoryOutputStream joined;
        joined.write (from (frameBytes), bytes.getSize() - frameBytes);
        const char title[] { 'I', 'D', '3', 3, 0, 0, 0, 0, 2, 44 }; // 300 bytes of it, seven bits of the number in each
        joined.write (title, sizeof (title));
        joined.writeRepeatedByte (0x41, 300);
        joined.write (secondSound, secondSize);
        REQUIRE (file.replaceWithData (joined.getData(), joined.getDataSize()));

        const auto read = readFromEverywhere (file);
        CHECK (read.getNumSamples() == (numFrames + secondFrames) * frameSamples);
        CHECK (isSame (read, coderSilence, whole, 0, whole.getNumSamples() - 2 * frameSamples));
        CHECK (getDifference (alone, 0, read, numFrames * frameSamples, alone.getNumSamples()) < -100.0);
    }

    SUBCASE ("Two joined with a stretch in mono between them: nothing of the right channel's sound before it comes after it")
    {
        // As many frames as the filter bank comes round in, so that the second begins as the file does, to the last bit.
        constexpr int first = 50, inMono = 6;
        static_assert ((first + inMono) % 4 == 0);
        juce::MemoryOutputStream joined;
        joined.write (from (frameBytes), first * frameBytes);

        for (int i = 0; i < inMono; ++i)
        {
            joined.write (from (0), 3); // a frame's header, then in mono, and all of it silent
            joined.writeByte ((char) (*from (3) | 0xc0));
            joined.writeRepeatedByte (0, frameBytes - 4);
        }

        joined.write (from (frameBytes), bytes.getSize() - frameBytes);
        REQUIRE (file.replaceWithData (joined.getData(), joined.getDataSize()));

        const auto read = readFromEverywhere (file);
        CHECK (read.getNumSamples() == (first + inMono + numFrames) * frameSamples);
        CHECK (isSame (read, coderSilence, whole, 0, (first - 1) * frameSamples - coderSilence));
        CHECK (isSame (read, (first + inMono) * frameSamples + coderSilence, whole, 0, whole.getNumSamples()));
    }
}

namespace
{
// A stream of some bytes that counts how many are read of it.
class CountedStream final : public juce::MemoryInputStream
{
public:
    CountedStream (const juce::MemoryBlock& bytes, juce::int64& numBytesRead)
        : juce::MemoryInputStream (bytes, false),
          count (numBytesRead)
    {
    }

    int read (void* destination, int maxBytes) override
    {
        const auto numRead = juce::MemoryInputStream::read (destination, maxBytes);
        count += numRead;
        return numRead;
    }

private:
    juce::int64& count;
};
} // namespace

TEST_CASE ("A long MP3 without a tag is open after a look at a few of its frames, and is as long as all of them")
{
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Notes.mp3");

    for (const auto sampleRate : { 44100.0, 48000.0 })
    {
        INFO (sampleRate, " Hz");

        // 49 frames of a file over and over: at 44.1 kHz and 128 kbps most are a byte longer than the others, and after so many
        // of them they are so again in the same order. The file's first frame, its tag, is left out.
        constexpr int round = 49, numRounds = 60, numFrames = round * numRounds;
        const auto roundBytes = juce::roundToInt (round * frameSamples * 128.0 * 125.0 / sampleRate);
        REQUIRE (writeMp3 (file, makeNotes (100000, sampleRate), sampleRate, 128));
        const auto bytes = readBytes (file);
        const auto* tag = static_cast<const char*> (bytes.getData());
        const auto* sound = tag + (int) (frameSamples * 128.0 * 125.0 / sampleRate) + ((tag[2] >> 1) & 1);
        REQUIRE (std::memcmp (sound, tag, 2) == 0); // the next frame
        juce::MemoryOutputStream frames;

        for (int i = 0; i < numRounds; ++i)
            frames.write (sound, (size_t) roundBytes);

        const auto check = [] (const juce::MemoryBlock& longFile, int expectedFrames, bool isRead)
        {
            juce::int64 numRead = 0;
            juce::MP3AudioFormat format;
            const auto reader = phazite::makeAudioReader (format, std::make_unique<CountedStream> (longFile, numRead));
            REQUIRE (reader != nullptr);
            CHECK (reader->lengthInSamples == (juce::int64) expectedFrames * frameSamples);
            CHECK ((numRead >= (juce::int64) longFile.getSize()) == isRead);
            CHECK ((numRead < (juce::int64) longFile.getSize() / 5) != isRead);
        };

        check (frames.getMemoryBlock(), numFrames, false);

        juce::MemoryOutputStream titled;
        titled << frames;
        titled.write ("TAG", 3); // titles as they were kept at first, in 128 bytes at a file's end
        titled.writeRepeatedByte (0x20, 125);
        check (titled.getMemoryBlock(), numFrames, false);

        // A frame of another bit rate among them, 320 kbps, or bytes that aren't a frame: only a look at them all tells.
        for (const auto isFrame : { true, false })
        {
            juce::MemoryOutputStream uneven;
            const auto before = (size_t) (roundBytes * (numRounds / 3));
            uneven.write (frames.getData(), before);

            if (isFrame)
            {
                uneven.write (sound, 2);
                uneven.writeByte ((char) ((sound[2] & 0x0d) | 0xe0)); // and no padding
                uneven.writeByte (sound[3]);
            }

            uneven.writeRepeatedByte (0, isFrame ? (size_t) (frameSamples * 320.0 * 125.0 / sampleRate) - 4 : 1000);
            uneven.write (static_cast<const char*> (frames.getData()) + before, frames.getDataSize() - before);
            check (uneven.getMemoryBlock(), numFrames + (isFrame ? 1 : 0), true);
        }
    }
}

TEST_CASE ("A damaged frame of an MP3 is silent from where it can't be made out, and nothing after it moves")
{
    struct Kind
    {
        double sampleRate;
        int bitRate, frameBytes, samples;
        std::vector<int> lengths; // where in a frame, in bits after its header, stands how long the data of each of its parts is
        int settled;              // after how many frames the sound is again what it was, as each is laid over the one before it
    };

    const Kind kinds[] { { 48000.0, 128, 384, frameSamples, { 20, 79, 138, 197 }, 2 },
                         { 24000.0, 64, 192, frameSamples / 2, { 10, 73 }, 3 } };
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Notes.mp3");

    for (const auto& kind : kinds)
    {
        INFO (kind.sampleRate, " Hz");
        REQUIRE (writeMp3 (file, makeNotes (48000, kind.sampleRate), kind.sampleRate, kind.bitRate));
        const auto bytes = readBytes (file);
        REQUIRE (bytes.getSize() % (size_t) kind.frameBytes == 0);
        const auto whole = readFromEverywhere (file);
        constexpr int damaged = 30;
        const auto start = damaged * kind.samples - coderSilence;

        // Reads the file with other lengths in that frame, which is to be silent from a sample on.
        const auto check = [&] (const char* what, const std::vector<int>& places, int length, int silentFrom)
        {
            INFO (what);
            auto changed = bytes;
            auto* frame = static_cast<juce::uint8*> (changed.getData()) + (1 + damaged) * kind.frameBytes + 4; // after the tag's

            for (const auto place : places)
                for (int bit = 0; bit < 12; ++bit)
                {
                    const auto mask = 0x80 >> (place + bit) % 8;
                    auto& byte = frame[(place + bit) / 8];
                    byte = (juce::uint8) ((length & (0x800 >> bit)) != 0 ? byte | mask : byte & ~mask);
                }

            REQUIRE (file.replaceWithData (changed.getData(), changed.getSize()));
            const auto read = readFromEverywhere (file);
            REQUIRE (read.getNumSamples() == whole.getNumSamples());
            CHECK (isSame (read, 0, whole, 0, start + silentFrom));
            CHECK (whole.getMagnitude (start + silentFrom, kind.samples - silentFrom) > 0.01f);
            CHECK (juce::exactlyEqual (read.getMagnitude (start + silentFrom, kind.samples - silentFrom), 0.0f));
            const auto after = start + kind.settled * kind.samples;
            CHECK (isSame (read, after, whole, after, read.getNumSamples() - after));
        };

        check ("More data than the frame can have", kind.lengths, 0xfff, 0);
        check ("Less than its first part takes", { kind.lengths.front() }, 1, 0);

        if (kind.samples == frameSamples)
            check ("Less than its second half takes", { kind.lengths[2] }, 1, frameSamples / 2);
    }
}

TEST_CASE ("A reader that isn't an MP3's comes back as it is, and one of a file whose frames aren't an MP3's")
{
    phazite::test::TemporaryFolder temp;
    CHECK (phazite::readMp3InPlace (nullptr) == nullptr);

    const auto wav = phazite::test::writeSound (temp.folder.getChildFile ("Sine.wav"), 0.5);
    std::unique_ptr<juce::AudioFormatReader> reader (
        juce::WavAudioFormat().createReaderFor (std::make_unique<juce::FileInputStream> (wav).release(), true));
    REQUIRE (reader != nullptr);
    const auto* asItWas = reader.get();
    reader = phazite::readMp3InPlace (std::move (reader));
    CHECK (reader.get() == asItWas);

    // Silence of MPEG-1's layer II, at 128 kbps and 44.1 kHz, which JUCE's decoder reads too. In its last frame are bytes that
    // look like the start of an MP3's.
    constexpr int frameBytes = 417, numFrames = 40;
    constexpr unsigned char head[] { 0xff, 0xfd, 0x80, 0x00 }, misleading[] { 0xff, 0xfb, 0x90, 0x64 };
    std::vector<unsigned char> layerTwo ((size_t) (frameBytes * numFrames));

    for (int frame = 0; frame < numFrames; ++frame)
        std::copy (std::begin (head), std::end (head), layerTwo.begin() + frame * frameBytes);

    std::copy (std::begin (misleading), std::end (misleading), layerTwo.end() - frameBytes); // as long as what is left
    reader.reset (juce::MP3AudioFormat().createReaderFor (
        std::make_unique<juce::MemoryInputStream> (layerTwo.data(), layerTwo.size(), false).release(), true));
    REQUIRE (reader != nullptr);
    asItWas = reader.get();
    reader = phazite::readMp3InPlace (std::move (reader));
    CHECK (reader.get() == asItWas);
    CHECK (reader->input->getPosition() > 0); // where JUCE's reader goes on
}

TEST_CASE ("An MP3 is written of any samples: those over full scale kept, the wildest held, and what isn't a number silent")
{
    // A filter gone wrong plays samples on its way to infinity that LAME can make no frame of, and gives up on the file.
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Wild.mp3");
    constexpr int length = 44100;

    for (const auto bitRate : phazite::exportBitRates)
    {
        INFO (bitRate, " kbps");
        const auto notes = makeNotes (length, 44100.0);
        auto loud = notes;
        loud.applyGain (8.0f); // to 10 dB over full scale
        REQUIRE (writeMp3 (file, loud, 44100.0, bitRate));
        CHECK (getDifference (loud, 0, readAll (*phazite::makeAudioReader (file)), 0, length) < -25.0);

        auto wild = notes;
        juce::Random random (4);

        for (int i = 10000; i < 20000; ++i)
            for (int channel = 0; channel < 2; ++channel)
                wild.setSample (channel, i, 1.0e6f * (random.nextFloat() * 2.0f - 1.0f));

        wild.setSample (0, 25000, std::numeric_limits<float>::quiet_NaN());
        wild.setSample (1, 26000, std::numeric_limits<float>::infinity());
        REQUIRE (writeMp3 (file, wild, 44100.0, bitRate));
        const auto reader = phazite::makeAudioReader (file);
        REQUIRE (reader != nullptr);
        REQUIRE (reader->lengthInSamples == length);
        auto read = readAll (*reader);
        CHECK (phazite::clearWhatIsNotSound (read) == 0);
        CHECK (read.getMagnitude (10000, 10000) > 100.0f);
        CHECK (getDifference (notes, 30000, read, 30000, length - 30000) < -25.0); // the sound after them as it was
    }
}

TEST_CASE ("MP3s written at once on several threads are, to the last byte, what each is written alone")
{
    // LAME keeps tables that all its encoders share (Mp3Writer.cpp).
    phazite::test::TemporaryFolder temp;
    constexpr int numFiles = 6;
    const auto write = [&temp] (int index)
    {
        const auto file = temp.folder.getChildFile (juce::String (index) + ".mp3");
        const auto sampleRate = index % 2 == 0 ? 44100.0 : 48000.0;
        juce::MemoryBlock bytes;
        return writeMp3 (file, makeNotes (60000, sampleRate, index), sampleRate, phazite::exportBitRates[index % 4])
                       && file.loadFileAsData (bytes)
                   ? bytes
                   : juce::MemoryBlock();
    };

    std::vector<juce::MemoryBlock> alone, together (numFiles);

    for (int i = 0; i < numFiles; ++i)
        alone.push_back (write (i));

    std::vector<std::thread> threads;

    for (int i = 0; i < numFiles; ++i)
        threads.emplace_back ([&together, &write, i] { together[(size_t) i] = write (i); });

    for (auto& thread : threads)
        thread.join();

    for (size_t i = 0; i < numFiles; ++i)
    {
        CHECK (alone[i].getSize() > 10000);
        CHECK (alone[i] == together[i]);
    }
}

#if JUCE_LINUX
TEST_CASE ("An MP3 the disk has no room for isn't said to be written")
{
    // A place that takes a file, and says that it is full at each write.
    const juce::File full ("/dev/full");
    REQUIRE (full.exists());
    const auto sound = makeNotes (44100, 44100.0);

    const auto writer = phazite::Mp3Writer::create (full, 44100.0, 320);
    REQUIRE (writer != nullptr);
    CHECK_FALSE (writer->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()));
    CHECK_FALSE (writer->writeFromAudioSampleBuffer (sound, 0, 100));
    CHECK_FALSE (writer->finish());

    const auto silent = phazite::Mp3Writer::create (full, 44100.0, 320); // which hears of it only as it ends
    REQUIRE (silent != nullptr);
    CHECK_FALSE (silent->finish());
}
#endif
