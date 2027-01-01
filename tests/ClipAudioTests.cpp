// SPDX-License-Identifier: AGPL-3.0-or-later
// What an audio clip plays, read whole on another thread (src/model/arrangement/ClipAudio.h): the part of its file it plays, at
// its file's rate or in one channel at another, and the render of a clip that is pitched, made first where it isn't there.
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/ClipAudio.h"
#include "model/arrangement/PlaylistModel.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

namespace
{
using phazite::BeatPosition;
using phazite::ClipAudio;
using phazite::ClipAudioSource;
using phazite::ClipID;

// At 120 BPM (a beat is half a second), a clip from beat 2 of four seconds of a 220 Hz sine at a quarter of full scale.
struct Song
{
    phazite::test::TestSong song;
    ClipID clip;

    Song()
    {
        song.setTempo (120.0);
        clip = song.addAudioClip (song.firstTrack, phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Tone.wav"), 4.0), 2.0);
    }

    ClipAudioSource take() const
    {
        auto source = phazite::takeClipAudio (song.context, clip);
        REQUIRE (source.has_value());
        return *source;
    }
};

// Runs a read as a feature does: on a thread of its own, while the message loop turns.
juce::Result readOnAnotherThread (const std::function<juce::Result()>& read)
{
    auto result = juce::Result::ok();
    std::atomic<bool> done { false };
    std::thread reader (
        [&]
        {
            result = read();
            done = true;
        });
    const auto inTime = phazite::test::dispatchMessagesUntil ([&done] { return done.load(); });
    reader.join();
    CHECK (inTime);
    return result;
}

double getSine (double seconds)
{
    return 0.25 * std::sin (juce::MathConstants<double>::twoPi * 220.0 * seconds);
}

// A WAV file of one channel at 44.1 kHz in 32-bit float, which can hold what isn't sound: what is given, by the time in it.
void writeFloats (const juce::File& file, double seconds, const std::function<float (double)>& getSample)
{
    juce::AudioBuffer<float> sound (1, (int) (seconds * 44100.0));

    for (int i = 0; i < sound.getNumSamples(); ++i)
        sound.setSample (0, i, getSample (i / 44100.0));

    REQUIRE (file.getParentDirectory().createDirectory().wasOk());
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = juce::WavAudioFormat().createWriterFor (
        stream, juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (1).withBitsPerSample (32).withSampleFormat (
                    juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    REQUIRE (writer != nullptr);
    REQUIRE (writer->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()));
}

// How often a sound crosses zero in its middle half, as a frequency.
double getFrequency (const std::vector<float>& samples, double sampleRate)
{
    const auto from = samples.size() / 4, to = samples.size() * 3 / 4;
    auto crossings = 0;

    for (auto i = from + 1; i < to; ++i)
        if ((samples[i - 1] < 0.0f) != (samples[i] < 0.0f))
            ++crossings;

    return crossings / 2.0 / ((double) (to - from) / sampleRate);
}
} // namespace

TEST_CASE ("What a clip plays is read as its file has it: the part it plays, whatever its gain")
{
    Song s;
    phazite::trimClipStart (s.song.context, s.clip, BeatPosition::fromBeats (4.0)); // a second off its start
    phazite::setClipGain (s.song.context, s.clip, -12.0f);

    const auto source = s.take();
    CHECK (source.clip == s.clip);
    CHECK (source.offset == doctest::Approx (1.0));
    CHECK (source.length == doctest::Approx (3.0));
    CHECK (source.render == nullptr);

    ClipAudio audio;
    std::vector<double> told;
    REQUIRE (
        readOnAnotherThread ([&] { return phazite::readClipAudio (source, audio, {}, [&told] (double done) { told.push_back (done); }); })
            .wasOk());
    CHECK (audio.sampleRate == doctest::Approx (44100.0));
    CHECK (audio.samples.getNumChannels() == 1);
    REQUIRE (audio.samples.getNumSamples() == 132300);

    for (const auto i : { 0, 1000, 50000, 132299 })
        CHECK (audio.samples.getSample (0, i) == doctest::Approx (getSine (1.0 + i / 44100.0)).epsilon (0.001));

    REQUIRE_FALSE (told.empty());
    CHECK (told.back() == doctest::Approx (1.0));
}

TEST_CASE ("A clip read in one channel at another rate is as long and in time")
{
    Song s;
    std::vector<float> samples;
    REQUIRE (readOnAnotherThread ([&, source = s.take()] { return phazite::readClipAudioMono (source, 22050.0, samples); }).wasOk());
    REQUIRE (samples.size() == 88200);
    auto furthest = 0.0;

    // Away from its ends, where the filter hears the silence around the sound.
    for (std::size_t i = 2000; i < samples.size() - 2000; ++i)
        furthest = std::max (furthest, std::abs ((double) samples[i] - getSine ((double) i / 22050.0)));

    CHECK (furthest < 0.001);
}

TEST_CASE ("A pitched clip is read as it sounds, its render made or waited for")
{
    Song s;
    phazite::setClipPitch (s.song.context, s.clip, 12.0f);
    std::vector<float> samples;
    REQUIRE (readOnAnotherThread ([&, source = s.take()] { return phazite::readClipAudioMono (source, 22050.0, samples); }).wasOk());
    CHECK (samples.size() == 88200); // it keeps its length
    CHECK (getFrequency (samples, 22050.0) == doctest::Approx (440.0).epsilon (0.01));
}

TEST_CASE ("A clip that plays backwards is read backwards, its render made or waited for")
{
    // A second of silence, then three of the tone: backwards, the silence comes last.
    Song s;
    const auto file = s.song.getSoundsFolder().getChildFile ("Late.wav");
    writeFloats (file, 4.0, [] (double seconds) { return seconds < 1.0 ? 0.0f : (float) getSine (seconds); });
    s.clip = s.song.addAudioClip (s.song.addTrack ("Late"), file, 0.0);
    phazite::setClipReversed (s.song.context, s.clip, true);
    std::vector<float> samples;
    REQUIRE (readOnAnotherThread ([&, source = s.take()] { return phazite::readClipAudioMono (source, 22050.0, samples); }).wasOk());
    REQUIRE (samples.size() == 88200);
    const auto getLoudest = [&samples] (double from, double to)
    {
        auto loudest = 0.0f;

        for (auto i = (std::size_t) (from * 22050.0); i < (std::size_t) (to * 22050.0); ++i)
            loudest = std::max (loudest, std::abs (samples[i]));

        return loudest;
    };
    CHECK (getLoudest (0.1, 2.9) == doctest::Approx (0.25f).epsilon (0.02));
    CHECK (getLoudest (3.1, 4.0) < 0.001f);
}

TEST_CASE ("What a float file holds that isn't sound is read as silence, and the rest as it is")
{
    Song s;
    const auto file = s.song.getSoundsFolder().getChildFile ("Broken.wav");
    writeFloats (file, 1.0,
                 [] (double seconds)
                 {
                     return seconds < 0.5                    ? (float) getSine (seconds)
                            : seconds < 0.5 + 10.0 / 44100.0 ? std::numeric_limits<float>::quiet_NaN()
                            : seconds < 0.5 + 20.0 / 44100.0 ? std::numeric_limits<float>::infinity()
                                                             : (float) getSine (seconds);
                 });
    s.clip = s.song.addAudioClip (s.song.addTrack ("Broken"), file, 0.0);
    std::vector<float> samples;
    REQUIRE (readOnAnotherThread ([&, source = s.take()] { return phazite::readClipAudioMono (source, 22050.0, samples); }).wasOk());
    REQUIRE (samples.size() == 22050);
    CHECK (std::all_of (samples.begin(), samples.end(), [] (float sample) { return std::isfinite (sample) && std::abs (sample) < 0.3f; }));
    auto furthest = 0.0;

    // Away from the ends and from what is silent in the middle, which the filter hears around it.
    for (std::size_t i = 2000; i < samples.size() - 2000; ++i)
        if (i < 10000 || i > 12000)
            furthest = std::max (furthest, std::abs ((double) samples[i] - getSine ((double) i / 22050.0)));

    CHECK (furthest < 0.001);
}

TEST_CASE ("A clip that moved still plays what was read, and one that was trimmed, pitched or deleted doesn't")
{
    Song s;
    auto& context = s.song.context;
    const auto source = s.take();
    CHECK (phazite::stillPlays (context, source));
    phazite::moveClip (context, s.clip, BeatPosition::fromBeats (8.0), s.song.firstTrack);
    CHECK (phazite::stillPlays (context, source));

    SUBCASE ("trimmed")
    {
        phazite::trimClipStart (context, s.clip, BeatPosition::fromBeats (9.0));
    }

    SUBCASE ("pitched")
    {
        phazite::setClipPitch (context, s.clip, 1.0f);
    }

    SUBCASE ("deleted")
    {
        s.song.select (s.clip);
        s.song.run ("edit.delete");
    }

    CHECK_FALSE (phazite::stillPlays (context, source));
}

TEST_CASE ("Nothing is read of a MIDI clip, and a read that is stopped or whose file is gone fails")
{
    Song s;
    const auto notes = s.song.addMidiClip (s.song.addTrack ("Notes"), 0.0, 4.0);
    CHECK_FALSE (phazite::takeClipAudio (s.song.context, notes).has_value());
    CHECK_FALSE (phazite::takeClipAudio (s.song.context, {}).has_value());

    auto source = s.take();
    ClipAudio audio;
    CHECK (readOnAnotherThread ([&] { return phazite::readClipAudio (source, audio, [] { return true; }); }).failed());

    source.file = source.file.getSiblingFile ("Gone.wav");
    const auto gone = readOnAnotherThread ([&] { return phazite::readClipAudio (source, audio); });
    CHECK (gone.failed());
    CHECK (gone.getErrorMessage().contains (source.name));

    // Longer than what is held in memory at once.
    source.length = phazite::longestClipAudio + 1.0;
    CHECK (readOnAnotherThread ([&] { return phazite::readClipAudio (source, audio); }).getErrorMessage().contains ("30"));
}
