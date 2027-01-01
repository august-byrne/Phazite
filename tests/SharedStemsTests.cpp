// SPDX-License-Identifier: AGPL-3.0-or-later
// The one file that a share link has of a song's stems (src/player/project/internal/SharedStems.h), made from what was played
// of the song and of each stem. What the master's sound in them is, StemMasteringTests.cpp checks; how the file is laid out,
// OpusWriterTests.cpp; and that an export plays them and keeps nothing else, SharedSongTests.cpp.
#include "DspProbe.h"
#include "OpusFiles.h"
#include "TestHelpers.h"
#include "player/project/Export.h"
#include "player/project/internal/OpusFile.h"
#include "player/project/internal/SharedStems.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace probe = phazite::test::probe;
using probe::Sound;

namespace
{
constexpr double testRate = phazite::opusSampleRate;
constexpr int oneSecond = 48000;

const auto goOn = [] { return false; };
const auto tellNobody = [] (double) {};

// What was played of a song and its stems, as an export leaves it.
struct Played
{
    Played (const Sound& songSound, const std::vector<Sound>& stemSounds)
    {
        song = write ("Song.wav", songSound);

        for (size_t i = 0; i < stemSounds.size(); ++i)
            stems.push_back (write ("Stem " + juce::String ((int) i + 1) + ".wav", stemSounds[i]));
    }

    juce::File write (const juce::String& name, const Sound& sound) const
    {
        const auto written = temp.folder.getChildFile (name);
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (written);
        const auto writer = juce::WavAudioFormat().createWriterFor (
            stream,
            juce::AudioFormatWriterOptions {}.withSampleRate (testRate).withNumChannels (2).withBitsPerSample (32).withSampleFormat (
                juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()));
        return written;
    }

    // Their file's bytes, which there must be.
    std::string make (int numThreads = 2, juce::int64 mostBytes = phazite::maxSharedStemsBytes) const
    {
        const auto result = phazite::writeSharedStems (song, stems, file, numThreads, goOn, tellNobody, mostBytes);
        REQUIRE_MESSAGE (result.wasOk(), result.getErrorMessage());
        return phazite::test::readBytes (file);
    }

    phazite::test::TemporaryFolder temp;
    juce::File song;
    std::vector<juce::File> stems;
    const juce::File file = temp.folder.getChildFile ("Song Stems.mp4");
};

// Two sounds added up, as long as the first.
Sound add (const Sound& first, const Sound& other)
{
    auto sum = first;

    for (int channel = 0; channel < 2; ++channel)
        sum.addFrom (channel, 0, other, channel, 0, std::min (first.getNumSamples(), other.getNumSamples()));

    return sum;
}
} // namespace

TEST_CASE ("A link's stems are in one file, each as long as the song, in its place and as loud as the song has it")
{
    // A tone that stops a second before the song does, one as long as it, and one that goes on after it; and the master
    // makes them half as loud.
    constexpr int length = 3 * oneSecond + 77;
    const auto low = probe::makeSine (500.0, 2 * oneSecond, testRate, 0.3f), middle = probe::makeSine (1500.0, length, testRate, 0.2f),
               high = probe::makeSine (4000.0, 4 * oneSecond, testRate, 0.1f);
    auto song = add (add (middle, low), high);
    song.applyGain (0.5f);
    const Played played (song, { low, middle, high });
    std::vector<double> progress;
    REQUIRE (phazite::writeSharedStems (played.song, played.stems, played.file, 2, goOn,
                                        [&progress] (double done) { progress.push_back (done); })
                 .wasOk());

    REQUIRE (progress.size() > 3);
    CHECK (progress.front() > 0.0);
    CHECK (std::is_sorted (progress.begin(), progress.end()));
    CHECK (progress.back() == doctest::Approx (1.0));

    const auto bytes = phazite::test::readBytes (played.file);
    REQUIRE (phazite::test::Boxes (bytes).numTracks == 3);
    Sound together (2, length);
    together.clear();

    for (int track = 1; track <= 3; ++track)
    {
        CAPTURE (track);
        const auto stem = phazite::test::playTrack (bytes, track);
        REQUIRE (stem.getNumSamples() == length);
        together = add (together, stem);

        for (const auto& [hertz, its, level] : { std::tuple (500.0, 1, 0.15), std::tuple (1500.0, 2, 0.1), std::tuple (4000.0, 3, 0.05) })
        {
            const auto heard = probe::getToneLevel (stem, 0, hertz, testRate, oneSecond / 2, oneSecond);
            CHECK (std::abs (heard - (its == track ? level : 0.0)) < 0.002);
        }
    }

    // The first is silent from its end on, and the last ends with the song.
    CHECK (probe::getRms (phazite::test::playTrack (bytes, 1), 0, 2 * oneSecond + oneSecond / 2) < 0.001);
    CHECK (probe::getToneLevel (phazite::test::playTrack (bytes, 3), 0, 4000.0, testRate, 2 * oneSecond + oneSecond / 2)
           == doctest::Approx (0.05).epsilon (0.03));

    // All three are the song, and not a sample beside it.
    const auto delay = probe::findDelay (song, together, 1, 100);
    CHECK (std::abs (delay.samples) < 0.1);
    CHECK (delay.likeness > 0.999);
}

TEST_CASE ("The file of a link's stems is the same, byte for byte, on any number of threads")
{
    const auto one = probe::makeNoise (oneSecond, 1, 0.1f), other = probe::makeSine (300.0, oneSecond, testRate, 0.2f);
    const Played played (add (one, other), { one, other });
    const auto bytes = played.make (1);
    CHECK (bytes == played.make (3));
    CHECK (bytes == played.make (0)); // as if there were none but this one
}

TEST_CASE ("A link's stems take as many bits as the file has room for, and more when much of them is silent")
{
    using phazite::chooseStemsBitRate;
    CHECK (chooseStemsBitRate (8 * 120.0, 0.0) == 160);
    CHECK (chooseStemsBitRate (4200.0, 0.0) == 160);
    CHECK (chooseStemsBitRate (4300.0, 0.0) == 128);
    CHECK (chooseStemsBitRate (4200.0, 10000.0) == 128);
    CHECK (chooseStemsBitRate (5300.0, 0.0) == 112);
    CHECK (chooseStemsBitRate (6000.0, 0.0) == 96);
    CHECK (chooseStemsBitRate (7800.0, 0.0) == 96); // which may fit: how large they are once made decides
    CHECK (chooseStemsBitRate (8500.0, 0.0) == 0);
    CHECK (chooseStemsBitRate (0.0, phazite::maxSharedStemSeconds) == 160);
    CHECK (chooseStemsBitRate (10.0, 0.0, 226'000) == 160);
    CHECK (chooseStemsBitRate (10.0, 0.0, 224'000) == 128);
}

TEST_CASE ("What is silent of a link's stems leaves its room to the rest")
{
    // Two seconds of sound and two of silence, in room for three seconds of sound.
    const auto one = probe::makeNoise (2 * oneSecond, 1, 0.1f);
    const Played played (one, { one, probe::makeSilence (2 * oneSecond) });
    CHECK (played.make (2, 66'000) == played.make());
}

TEST_CASE ("Stems that come out larger than was thought are made once more at a lower bit rate, until they fit")
{
    // So quiet that they count as silence, which takes next to nothing: and noise takes all it can have.
    const auto one = probe::makeNoise (2 * oneSecond, 1, 0.9e-5f), other = probe::makeNoise (2 * oneSecond, 2, 0.9e-5f);
    const Played played (add (one, other), { one, other });
    const auto whole = played.make().size();
    CHECK (whole > 50'000);

    auto smaller = whole;

    for (int i = 0; i < 3; ++i) // at 128, 112 and 96 kbit/s
    {
        const auto made = played.make (2, (juce::int64) smaller - 1).size();
        CHECK (made < smaller);
        smaller = made;
    }

    const auto result = phazite::writeSharedStems (played.song, played.stems, played.file, 2, goOn, tellNobody, (juce::int64) smaller - 1);
    CHECK (result.getErrorMessage().contains ("too large"));
}

TEST_CASE ("The file of a link's stems isn't made where it was told to stop, or where a stem or its place is missing")
{
    const auto one = probe::makeSine (300.0, 2 * oneSecond, testRate, 0.2f);
    Played played (one, { one, one });

    // Told to at once, and in the middle of it.
    auto done = 0.0;

    for (const auto until : { 0.0, 0.5 })
    {
        CAPTURE (until);
        done = 0.0;
        const auto result = phazite::writeSharedStems (
            played.song, played.stems, played.file, 1, [&] { return done >= until; }, [&done] (double now) { done = now; });
        CHECK (result.getErrorMessage().contains ("ancel"));
        CHECK (done < 1.0);
        CHECK_FALSE (played.file.exists());
    }

    const auto fails = [&played]
    {
        const auto result = phazite::writeSharedStems (played.song, played.stems, played.file, 1, goOn, tellNobody);
        return result.failed() && result.getErrorMessage().contains ("Song Stems.mp4");
    };

    REQUIRE (played.file.getChildFile ("In its place").createDirectory());
    CHECK (fails());
    REQUIRE (played.file.deleteRecursively());
    REQUIRE (played.stems[1].deleteFile());
    CHECK (fails());
    played.stems.clear();
    CHECK (fails());
    CHECK_FALSE (played.file.exists());
}
