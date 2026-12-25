// SPDX-License-Identifier: AGPL-3.0-or-later
// The Tuner (src/devices/tuner/): its pitch, read by PitchDetector from tones made here, to a cent for a steady tone
// anywhere from 25 Hz to 5 kHz, and to two for a plucked string's decaying, slightly inharmonic tone; never an octave up on a
// tone whose fundamental is weak; nothing for silence or a tone under -60 dBFS, nor in any frame the editor analyzes over
// three seconds of noise or of a chord; a new note within 0.17 s of its onset, after a silence or another note, and no
// wrong note before it; the two sides mixed to one;
// the note named against the Reference; and the device itself, which passes the sound to the bit, or nothing while Mute is
// on, without a click either way; and its editor, which names the note and how far off it is, its marker gliding, for the eye
// and for a screen reader, and repaints only when what it shows moved; its dial the whole editor under its header, the note as
// large as its height allows, and the Reference typed in the header as one undo step, beside Mute.
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "devices/core/DeviceScope.h"
#include "devices/core/Processor.h"
#include "devices/dsp/Random.h"
#include "devices/tuner/PitchDetector.h"
#include "devices/tuner/Tuner.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/TunerEditor.h"
#include "ui/theme/DesignTokens.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace
{
using phazite::devices::PitchDetector;
using phazite::devices::Tuner;

constexpr double twoPi = juce::MathConstants<double>::twoPi;

// A sound, sample by sample, at a time in seconds.
using Signal = std::function<double (double)>;

// What the detector reads of a signal after so many seconds of it, at a rate, in blocks of 512, the signal on both sides
// (or on the left alone).
PitchDetector::Reading read (const Signal& signal, double rate, double seconds, bool leftAlone = false)
{
    PitchDetector detector;
    detector.setSampleRate (rate);
    const auto total = (int) std::lround (seconds * rate);
    std::vector<float> left (512), right (512);

    for (int start = 0; start < total; start += 512)
    {
        const auto length = std::min (512, total - start);

        for (int i = 0; i < length; ++i)
        {
            left[(size_t) i] = (float) signal ((double) (start + i) / rate);
            right[(size_t) i] = leftAlone ? 0.0f : left[(size_t) i];
        }

        detector.add (left.data(), right.data(), length);
    }

    return detector.analyze();
}

// How many frames of a signal show a pitch, analyzed as the editor analyzes them, a refresh's worth of samples at a time, 30
// a second, over so many seconds from its start.
int countFramesWithPitch (const Signal& signal, double rate, double seconds)
{
    PitchDetector detector;
    detector.setSampleRate (rate);
    const auto refresh = (int) std::lround (rate / 30.0);
    const auto total = (int) std::lround (seconds * rate);
    std::vector<float> samples ((size_t) refresh);
    auto count = 0;

    for (int start = 0; start < total; start += refresh)
    {
        const auto length = std::min (refresh, total - start);

        for (int i = 0; i < length; ++i)
            samples[(size_t) i] = (float) signal ((double) (start + i) / rate);

        detector.add (samples.data(), samples.data(), length);

        if (detector.analyze().hasPitch)
            ++count;
    }

    return count;
}

// What each of those refreshes reads, from the signal's start.
std::vector<PitchDetector::Reading> readEachRefresh (const Signal& signal, double rate, double seconds)
{
    PitchDetector detector;
    detector.setSampleRate (rate);
    const auto refresh = (int) std::lround (rate / 30.0);
    const auto total = (int) std::lround (seconds * rate);
    std::vector<float> samples ((size_t) refresh);
    std::vector<PitchDetector::Reading> readings;

    for (int start = 0; start < total; start += refresh)
    {
        const auto length = std::min (refresh, total - start);

        for (int i = 0; i < length; ++i)
            samples[(size_t) i] = (float) signal ((double) (start + i) / rate);

        detector.add (samples.data(), samples.data(), length);
        readings.push_back (detector.analyze());
    }

    return readings;
}

// How far a reading is from a frequency, in cents.
double getCentsOff (const PitchDetector::Reading& reading, double hertz)
{
    return 1200.0 * std::log2 (reading.frequency / hertz);
}

Signal sine (double hertz, double amplitude = 0.5)
{
    return [=] (double t) { return amplitude * std::sin (twoPi * hertz * t + 0.3); };
}

// A sawtooth of its partials up to the highest given (under half of every rate tested), each as loud as one over its number.
Signal sawtooth (double hertz, double amplitude = 0.4, double highestPartial = 18000.0)
{
    return [=] (double t)
    {
        auto sum = 0.0;

        for (int k = 1; k <= 24 && k * hertz < highestPartial; ++k)
            sum += std::sin (twoPi * k * hertz * t) / k;

        return amplitude * 0.6 * sum;
    };
}

// A plucked string: its partials stretched as a stiff string's are (each at k f sqrt (1 + B k^2)), as loud as a string
// plucked a fifth along it leaves them (sin (k pi / 5) / k^2), the higher dying away the faster, after an attack of 2 ms.
Signal pluck (double hertz, double inharmonicity = 1.0e-4)
{
    return [=] (double t)
    {
        auto sum = 0.0;

        for (int k = 1; k <= 30 && k * hertz < 9000.0; ++k)
        {
            const auto partial = k * hertz * std::sqrt (1.0 + inharmonicity * k * k);
            const auto decay = 1.2 / (1.0 + 0.15 * (k - 1));
            sum += std::sin (k * juce::MathConstants<double>::pi / 5.0) / (k * k) * std::exp (-t / decay) * std::sin (twoPi * partial * t);
        }

        return 0.9 * std::min (1.0, t / 0.002) * sum;
    };
}

// Frequencies from 25 Hz to 5 kHz, each a third of an octave and some cents from the last, so that none is on a note.
std::vector<double> getFrequencies()
{
    std::vector<double> frequencies;

    for (auto hertz = 25.0; hertz < 5000.0; hertz *= std::pow (2.0, 0.37))
        frequencies.push_back (hertz);

    frequencies.push_back (5000.0);
    return frequencies;
}
} // namespace

TEST_CASE ("The tuner reads a steady tone to a cent from 25 Hz to 5 kHz, at every rate")
{
    for (const auto rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        for (const auto hertz : getFrequencies())
        {
            CAPTURE (rate);
            CAPTURE (hertz);

            const auto ofSine = read (sine (hertz), rate, 0.4);
            REQUIRE (ofSine.hasPitch);
            CHECK (std::abs (getCentsOff (ofSine, hertz)) <= 1.0);

            if (rate < 100000.0) // a sawtooth of many partials, at the rates most songs play at
            {
                const auto ofSawtooth = read (sawtooth (hertz, 0.4, rate * 0.45), rate, 0.4);
                CAPTURE (ofSawtooth.clarity);
                CAPTURE (ofSawtooth.frequency);
                CAPTURE (ofSawtooth.levelDecibels);
                REQUIRE (ofSawtooth.hasPitch);
                CHECK (std::abs (getCentsOff (ofSawtooth, hertz)) <= 1.0);
            }
        }
    }
}

TEST_CASE ("The tuner reads a plucked string's decaying, slightly inharmonic tone to two cents")
{
    // A five-string bass's low B and E, and a guitar's six strings.
    for (const auto hertz : { 30.87, 41.20, 82.41, 110.0, 146.83, 196.0, 246.94, 329.63 })
    {
        for (const auto seconds : { 0.3, 0.8, 1.6 })
        {
            CAPTURE (hertz);
            CAPTURE (seconds);
            const auto reading = read (pluck (hertz), 48000.0, seconds);
            REQUIRE (reading.hasPitch);
            CHECK (std::abs (getCentsOff (reading, hertz)) <= 2.0);
        }
    }
}

TEST_CASE ("The tuner never reads an octave up on a tone whose fundamental is 20 dB under its second partial")
{
    for (const auto hertz : { 30.87, 55.0, 98.0, 220.0, 440.0, 1000.0, 2000.0 })
    {
        CAPTURE (hertz);
        const auto weak = [hertz] (double t)
        {
            return 0.05 * std::sin (twoPi * hertz * t) + 0.5 * std::sin (twoPi * 2.0 * hertz * t + 1.0)
                   + 0.2 * std::sin (twoPi * 3.0 * hertz * t);
        };
        const auto reading = read (weak, 48000.0, 0.4);
        REQUIRE (reading.hasPitch);
        CHECK (std::abs (getCentsOff (reading, hertz)) <= 1.0);
    }
}

TEST_CASE ("The tuner shows no pitch for noise, a chord, silence or a tone under -60 dBFS")
{
    constexpr double rate = 48000.0;

    // Every frame the editor analyzes, 30 a second, over three seconds: none shows a note.
    constexpr double seconds = 3.0;

    SUBCASE ("Noise, white and darker, of several seeds")
    {
        for (const auto seed : { 7, 11, 13, 17, 19 })
        {
            CAPTURE (seed);
            phazite::devices::dsp::Random random ((std::uint32_t) seed);
            std::vector<float> noise ((size_t) (seconds * rate) + 1);

            for (auto& sample : noise)
                sample = 0.5f * random.nextBipolar();

            auto low = 0.0;
            std::vector<float> dark (noise.size());

            for (size_t i = 0; i < noise.size(); ++i)
                dark[i] = (float) (low += 0.05 * ((double) noise[i] - low)) * 4.0f;

            for (const auto* sound : { &noise, &dark })
            {
                CAPTURE (sound == &dark);
                CHECK (countFramesWithPitch ([sound] (double t) { return (double) (*sound)[(size_t) (t * rate)]; }, rate, seconds) == 0);
            }
        }
    }

    SUBCASE ("Chords of three notes")
    {
        const auto note = [] (int number) { return 440.0 * std::pow (2.0, (number - 69) / 12.0); };

        for (const auto& chord : { std::vector<int> { 60, 64, 67 }, std::vector<int> { 57, 60, 64 }, std::vector<int> { 43, 47, 50 },
                                   std::vector<int> { 64, 67, 71 } })
        {
            for (const auto sawtooths : { false, true })
            {
                CAPTURE (chord[0]);
                CAPTURE (sawtooths);
                const auto played = [&] (double t)
                {
                    auto sum = 0.0;

                    for (const auto number : chord)
                        sum += sawtooths ? sawtooth (note (number), 0.25) (t) : sine (note (number), 0.25) (t);

                    return sum;
                };

                CHECK (countFramesWithPitch (played, rate, seconds) == 0);
            }
        }
    }

    SUBCASE ("Silence")
    {
        const auto reading = read ([] (double) { return 0.0; }, rate, 0.4);
        CHECK_FALSE (reading.hasPitch);
        CHECK (reading.levelDecibels <= PitchDetector::silentDecibels);
    }

    SUBCASE ("A tone under the level, and one over it")
    {
        const auto quiet = read (sine (440.0, juce::Decibels::decibelsToGain (-66.0)), rate, 0.4);
        CHECK_FALSE (quiet.hasPitch);
        CHECK (quiet.levelDecibels == doctest::Approx (-66.0).epsilon (0.01));

        const auto heard = read (sine (440.0, juce::Decibels::decibelsToGain (-54.0)), rate, 0.4);
        REQUIRE (heard.hasPitch);
        CHECK (std::abs (getCentsOff (heard, 440.0)) <= 1.0);
    }
}

TEST_CASE ("The tuner reads a new note within 0.17 s of its onset, after a silence or another note, and no wrong note before it")
{
    // Each refresh the editor analyzes, 30 a second, from a string plucked after a silence (a string damped and plucked
    // again), from one plucked again at another note while it still rang, and from a synth's line going from one note to
    // the next: the first reading within two cents of the new note comes within 0.17 s of the onset (a new sound must reach
    // the frame's oldest eighth, and a refresh come after); before it, no note but the new one (its cents still settling) or
    // the one sounding before, never one that the two notes' periods share, which a frame holding both repeats at.
    constexpr double onset = 0.5;
    const auto note = [] (double hertz) { return (int) std::lround (12.0 * std::log2 (hertz / 440.0)); };

    struct Case
    {
        const char* name;
        double before, hertz; // the note sounding before (none: 0), and the one at the onset
        bool synth;           // a sawtooth that changes note, rather than a plucked string
    };

    const Case cases[] = {
        { "E1 after a silence", 0.0, 41.20, false },
        { "E2 after a silence", 0.0, 82.41, false },
        { "A4 after a silence", 0.0, 440.0, false },
        { "C7 after a silence", 0.0, 2093.0, false },
        { "A2, then D3 on the same string", 110.0, 146.83, false },
        { "E4, then C4 on the same string", 329.63, 261.63, false },
        { "A synth's line from A2 to D3", 110.0, 146.83, true },
        { "A synth's line from E2 to A2", 82.41, 110.0, true },
    };

    auto slowest = 0.0;

    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
        for (const auto& c : cases)
        {
            const std::string name = c.name;
            CAPTURE (name);
            CAPTURE (rate);
            const auto before = c.synth ? sawtooth (c.before) : pluck (c.before > 0.0 ? c.before : 1.0);
            const auto after = c.synth ? sawtooth (c.hertz) : pluck (c.hertz);
            const auto played = [&] (double t)
            { return t < onset ? (c.before > 0.0 ? before (t) : 0.0) : after (c.synth ? t : t - onset); };
            const auto readings = readEachRefresh (played, rate, onset + 1.0);
            const auto refreshSeconds = (double) std::lround (rate / 30.0) / rate;
            std::optional<double> firstRight;

            for (size_t i = 0; i < readings.size() && ! firstRight.has_value(); ++i)
            {
                const auto at = (double) (i + 1) * refreshSeconds; // where the refresh's last sample is
                const auto& reading = readings[i];

                if (! reading.hasPitch)
                    continue;

                if (at > onset && std::abs (getCentsOff (reading, c.hertz)) <= 2.0)
                {
                    firstRight = at - onset;
                    break;
                }

                CAPTURE (at);
                CAPTURE (reading.frequency);
                const auto shown = note (reading.frequency);
                const auto isNew = at > onset && shown == note (c.hertz); // the new note, its cents still settling
                const auto isRinging = c.before > 0.0 && shown == note (c.before);
                CHECK ((isNew || isRinging)); // no other note
            }

            REQUIRE (firstRight.has_value());
            slowest = std::max (slowest, *firstRight);
            CHECK (*firstRight <= 0.17);
        }

    MESSAGE ("The slowest first right reading: " << slowest << " s after the onset");
}

TEST_CASE ("The tuner reads the two sides mixed to one, and a tone on one side alone")
{
    const auto reading = read (sine (196.0), 44100.0, 0.4, true);
    REQUIRE (reading.hasPitch);
    CHECK (std::abs (getCentsOff (reading, 196.0)) <= 1.0);
    CHECK (reading.levelDecibels == doctest::Approx (juce::Decibels::gainToDecibels (0.25)).epsilon (0.02));
}

TEST_CASE ("The tuner forgets what it heard when cleared, and reads a new note once a frame of it has come")
{
    PitchDetector detector;
    detector.setSampleRate (48000.0);
    std::vector<float> samples (512);

    const auto feed = [&] (double hertz, double seconds)
    {
        for (int block = 0; block < (int) (seconds * 48000.0 / 512.0); ++block)
        {
            for (int i = 0; i < 512; ++i)
                samples[(size_t) i] = (float) (0.5 * std::sin (twoPi * hertz * (block * 512 + i) / 48000.0));

            detector.add (samples.data(), samples.data(), 512);
        }
    };

    feed (110.0, 0.3);
    REQUIRE (detector.analyze().hasPitch);
    detector.clear();
    CHECK_FALSE (detector.analyze().hasPitch);

    feed (330.0, 0.2);
    const auto reading = detector.analyze();
    REQUIRE (reading.hasPitch);
    CHECK (std::abs (getCentsOff (reading, 330.0)) <= 1.0);
}

TEST_CASE ("The tuner names the note against its Reference")
{
    // A low B, under a five-string bass's lowest string, as B0; middle C; the A above it.
    const auto lowB = Tuner::findNote (30.87, 440.0);
    CHECK (lowB.number == 23);
    CHECK (std::abs (lowB.cents) < 0.5);

    CHECK (Tuner::findNote (261.63, 440.0).number == 60);
    CHECK (Tuner::findNote (440.0, 440.0).number == 69);
    CHECK (Tuner::findNote (440.0, 440.0).cents == doctest::Approx (0.0));

    // 440 Hz against a baroque 415 Hz: the A sharp above, a cent and a third sharp of it.
    const auto baroque = Tuner::findNote (440.0, 415.0);
    CHECK (baroque.number == 70);
    CHECK (baroque.cents == doctest::Approx (1200.0 * std::log2 (440.0 / 415.0) - 100.0).epsilon (1.0e-9));

    // Halfway between two notes, the cents go to +-50 and no further.
    const auto between = Tuner::findNote (440.0 * std::pow (2.0, 0.49 / 12.0), 440.0);
    CHECK (between.number == 69);
    CHECK (between.cents == doctest::Approx (49.0));

    // The Reference's range and default.
    const auto& reference = Tuner::info.parameters[Tuner::reference];
    CHECK (reference.id == "reference");
    CHECK (reference.minimum == doctest::Approx (415.0f));
    CHECK (reference.maximum == doctest::Approx (466.0f));
    CHECK (reference.defaultValue == doctest::Approx (440.0f));
    CHECK (phazite::devices::findParameter (Tuner::info, phazite::devices::mixParameterID) < 0);
    CHECK_FALSE (Tuner::info.hasSidechain);
}

namespace
{
// Plays a sound through a Tuner prepared at 48 kHz, in blocks of 512, Mute switched on at a sample and off at another (-1:
// never).
juce::AudioBuffer<float> playTuner (const juce::AudioBuffer<float>& in, int muteFrom = -1, int muteTo = -1)
{
    Tuner tuner;
    tuner.prepare (48000.0, 512);
    auto out = in;
    std::vector<float> values { 440.0f, 0.0f };

    for (int start = 0; start < out.getNumSamples(); start += 512)
    {
        const auto length = std::min (512, out.getNumSamples() - start);
        values[Tuner::mute] = muteFrom >= 0 && start >= muteFrom && (muteTo < 0 || start < muteTo) ? 1.0f : 0.0f;
        float* channels[] = { out.getWritePointer (0, start), out.getWritePointer (1, start) };
        phazite::devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = 2;
        block.numSamples = length;
        block.parameters = values;
        CHECK (tuner.process (block).rest == phazite::devices::Played::Rest::onceQuiet);
    }

    return out;
}
} // namespace

TEST_CASE ("The tuner passes the sound to the bit, and nothing while Mute is on, fading either way without a click")
{
    juce::AudioBuffer<float> noise (2, 48000);
    phazite::devices::dsp::Random random (11);

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < noise.getNumSamples(); ++i)
            noise.setSample (channel, i, random.nextBipolar());

    // To the bit, with no latency.
    const auto passed = playTuner (noise);

    for (int channel = 0; channel < 2; ++channel)
        CHECK (
            std::memcmp (passed.getReadPointer (channel), noise.getReadPointer (channel), sizeof (float) * (size_t) noise.getNumSamples())
            == 0);

    // What isn't sound comes out as silence; the rest as it came.
    auto broken = noise;
    broken.setSample (0, 100, std::numeric_limits<float>::quiet_NaN());
    broken.setSample (1, 200, std::numeric_limits<float>::infinity());
    const auto mended = playTuner (broken);
    CHECK (juce::exactlyEqual (mended.getSample (0, 100), 0.0f));
    CHECK (juce::exactlyEqual (mended.getSample (1, 200), 0.0f));
    CHECK (juce::exactlyEqual (mended.getSample (0, 101), noise.getSample (0, 101)));

    // Muted from 0.25 s to 0.5 s: silent there once its fade is done, and the fade a straight line, no step larger than the
    // sound's own; then as it came again, to the bit.
    juce::AudioBuffer<float> tone (2, 48000);

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < tone.getNumSamples(); ++i)
            tone.setSample (channel, i, (float) (0.8 * std::sin (twoPi * 100.0 * i / 48000.0)));

    const auto muted = playTuner (tone, 12288, 24064);
    const auto fade = (int) std::lround (Tuner::muteSeconds * 48000.0);
    auto largestStep = 0.0f;

    for (int i = 1; i < muted.getNumSamples(); ++i)
        largestStep = std::max (largestStep, std::abs (muted.getSample (0, i) - muted.getSample (0, i - 1)));

    CHECK (largestStep <= (float) (0.8 * twoPi * 100.0 / 48000.0) * 1.05f);
    CHECK (juce::exactlyEqual (muted.getMagnitude (12288 + fade, 24064 - 12288 - fade), 0.0f));
    CHECK (juce::exactlyEqual (muted.getSample (0, 12287), tone.getSample (0, 12287)));

    for (int i = 24064 + fade; i < muted.getNumSamples(); ++i)
        REQUIRE (juce::exactlyEqual (muted.getSample (0, i), tone.getSample (0, i)));
}

//==============================================================================
namespace
{
// A Tuner on a track of its own song, open in a context of its own whose session plays it.
struct TunerSong
{
    TunerSong()
    {
        phazite::setSong (context, song.get());
        device = phazite::test::addOwnDevice (*song, phazite::getTrackIDs (*song)[0], Tuner::typeID);
        REQUIRE (device.isValid());
        phazite::getSession (context)->update();
        song->getHistory().clear();
    }

    ~TunerSong() { phazite::setSong (context, nullptr); }

    phazite::DeviceHandle getDevice() const { return phazite::makeDeviceHandle (*song, device); }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::DeviceID device;
};

// A tone pushed into the device's scope as the audio thread hands it what comes in, a refresh's worth, then a refresh.
void hearTone (phazite::devices::DeviceScope& scope, double hertz, int& sample)
{
    std::vector<float> tone (4096);

    for (auto& each : tone)
        each = (float) (0.5 * std::sin (twoPi * hertz * (double) sample++ / scope.getSampleRate()));

    scope.pushInput (tone.data(), tone.data(), (int) tone.size());
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
}
} // namespace

TEST_CASE ("The tuner's editor names the note and how far off it is, its marker gliding, and a dash without a pitch")
{
    TunerSong song;
    const auto device = song.getDevice();
    CHECK (dynamic_cast<phazite::ui::TunerEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    phazite::ui::TunerEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    phazite::test::checkChildrenApart (editor);

    for (const auto& parameter : Tuner::info.parameters)
    {
        CAPTURE (std::string (parameter.id));
        auto* control = editor.findControlForTests (parameter.id);
        REQUIRE (control != nullptr);
        CHECK (control->getTitle().isNotEmpty());
    }

    // Nothing heard: a dash, and no pitch for a screen reader.
    auto* scope = phazite::findScope (device);
    REQUIRE (scope != nullptr);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow(); // the editor listens
    REQUIRE (scope->isListening());
    CHECK_FALSE (editor.getShown().hasPitch);
    CHECK (editor.getValueText() == "No pitch");
    CHECK (editor.getNoteText().isEmpty());

    // An A at 440 Hz: A4, in tune.
    int sample = 0;

    for (int i = 0; i < 4; ++i)
        hearTone (*scope, 440.0, sample);

    REQUIRE (editor.getShown().hasPitch);
    CHECK (editor.getShown().note == 69);
    CHECK (editor.getShown().frequency == doctest::Approx (440.0).epsilon (0.0006)); // a cent
    CHECK (editor.getShown().inTune);
    CHECK (editor.getNoteText() == "A");
    CHECK (editor.getOctaveText() == "4");
    CHECK (editor.getValueText() == "A4, in tune");

    // 20 cents sharp: the marker glides there over some refreshes, and lands; not in tune, and said so.
    const auto sharp = 440.0 * std::exp2 (20.0 / 1200.0);
    hearTone (*scope, sharp, sample);
    hearTone (*scope, sharp, sample);
    const auto gliding = editor.getShown().markerCents;
    CHECK (gliding > 1.0);
    CHECK (gliding < 19.0);

    for (int i = 0; i < 20; ++i)
        hearTone (*scope, sharp, sample);

    CHECK (editor.getShown().markerCents == doctest::Approx (20.0).epsilon (0.05));
    CHECK_FALSE (editor.getShown().inTune);
    CHECK (editor.getValueText() == "A4, 20 cents sharp");

    // A sharp's name as the piano roll writes it: A# (B flat).
    for (int i = 0; i < 4; ++i)
        hearTone (*scope, 440.0 * std::exp2 (1.0 / 12.0), sample);

    CHECK (editor.getNoteText() == "A#");
    CHECK (editor.getValueText() == "A#4, in tune");

    // Once it has landed on a steady tone (within a quarter of a cent of what it measures: the frames that held the note
    // before it moved the reading a part of a cent, which the marker glides over), a refresh repaints nothing.
    for (int i = 0; i < 20 && std::abs (editor.getShown().markerCents - editor.getShown().cents) > 0.25; ++i)
        hearTone (*scope, 440.0 * std::exp2 (1.0 / 12.0), sample);

    REQUIRE (std::abs (editor.getShown().markerCents - editor.getShown().cents) <= 0.25);
    hearTone (*scope, 440.0 * std::exp2 (1.0 / 12.0), sample);
    window.takeRepaintedArea();
    hearTone (*scope, 440.0 * std::exp2 (1.0 / 12.0), sample);
    CHECK (window.takeRepaintedArea().isEmpty());

    // The sound gone: the dash again after a few refreshes, and in silence refreshes repaint nothing.
    for (int i = 0; i < 4; ++i)
        juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();

    CHECK_FALSE (editor.getShown().hasPitch);
    window.takeRepaintedArea();

    for (int i = 0; i < 4; ++i)
        juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();

    CHECK (window.takeRepaintedArea().isEmpty());
}

TEST_CASE ("The tuner's editor shows its dial and its controls at once in the default dock")
{
    TunerSong song;
    phazite::ui::TunerEditor editor (song.getDevice());
    constexpr int dockWidth = 552, dockHeight = 268; // beside the Devices view's column
    REQUIRE (editor.getMinimumHeightAtWidth (dockWidth) <= dockHeight);
    phazite::test::TestWindow window (editor, dockWidth, dockHeight);
    CHECK_FALSE (editor.getLayout().usesPages());
    CHECK (editor.getDial().isShowing());

    for (const auto& parameter : Tuner::info.parameters)
    {
        auto* control = editor.findControlForTests (parameter.id);
        REQUIRE (control != nullptr);
        CHECK (control->isShowing());
        CHECK (editor.getLocalBounds().contains (editor.getLocalArea (control, control->getLocalBounds())));
    }
}

TEST_CASE ("The tuner's dial is the whole editor under its header, its note as large as its height allows; Reference and Mute are "
           "the header's")
{
    TunerSong song;
    phazite::ui::TunerEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 260);
    REQUIRE (editor.getMinimumHeightAtWidth (552) <= 260);
    auto& dial = editor.getDial();
    auto* header = editor.getHeader();
    REQUIRE (header != nullptr);
    const auto boundsOf = [&editor] (const juce::Component& c) { return editor.getLocalArea (&c, c.getLocalBounds()); };

    // As wide as the editor but for its margins, from under the header to the bottom.
    const auto check = [&]
    {
        CHECK_FALSE (editor.getLayout().usesPages());
        CHECK (dial.isShowing());
        CHECK (boundsOf (dial).getX() <= phazite::ui::Space::s);
        CHECK (boundsOf (dial).getRight() >= editor.getWidth() - phazite::ui::Space::s);
        CHECK (boundsOf (dial).getY() >= boundsOf (*header).getBottom());
        CHECK (boundsOf (dial).getBottom() >= editor.getHeight() - phazite::ui::Space::s);
        CHECK (editor.getNoteSize() >= phazite::ui::TunerTint::noteSize);
        CHECK (phazite::test::findCutControls (editor).isEmpty());
        phazite::test::checkChildrenApart (editor);

        for (const auto* id : { "reference", "mute" })
        {
            CAPTURE (id);
            auto* control = editor.findControlForTests (id);
            REQUIRE (control != nullptr);
            CHECK (control->isShowing());
            CHECK (header->isParentOf (control));
            CHECK (control->getTitle().isNotEmpty());
        }
    };

    check();
    const auto small = editor.getNoteSize();

    // Larger: the note larger with it, in whole steps of the heading's size, the octave a third as large at most.
    editor.setSize (1192, 398);
    check();
    CHECK (editor.getNoteSize() > small);
    CHECK (std::fmod (editor.getNoteSize(), (float) phazite::ui::TextSize::heading) == 0.0f);
    CHECK (editor.getOctaveSize() <= editor.getNoteSize() / 3.0f);

    // At a third of the dock, still whole, at its least size.
    editor.setSize (184, 272);
    check();
    CHECK (editor.getNoteSize() == (float) phazite::ui::TunerTint::noteSize);
}

TEST_CASE ("The tuner's Reference is typed in its header as one undo step, with its range and its title; Mute switches there")
{
    TunerSong song;
    phazite::ui::TunerEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 260);
    auto* field = dynamic_cast<phazite::ui::ValueSlider*> (&editor.getReferenceField());
    REQUIRE (field != nullptr);
    CHECK (field->getTitle() == juce::String ("Reference"));
    CHECK (field->getTooltip().isNotEmpty());
    const auto& info = Tuner::info.parameters[Tuner::reference];
    CHECK (field->getMinimum() == doctest::Approx (info.minimum));
    CHECK (field->getMaximum() == doctest::Approx (info.maximum));
    CHECK (field->getTextFromValue (field->getValue()) == juce::String ("440.0 Hz"));

    // 432, typed (into its own box, which a number typed opens) and Enter: the Reference 432 Hz, one step named after it.
    const auto valueOf = [&song] (const char* id)
    { return phazite::getValueSetByHand (*song.song, phazite::ParameterRef { song.device, id }); };
    const auto type = [&window, field] (const juce::String& text)
    {
        field->grabKeyboardFocus();

        for (const auto character : text)
            window.pressKey (juce::KeyPress (character, {}, character));

        window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
        phazite::test::dispatchPendingMessages();
    };
    type ("432");
    CHECK (valueOf ("reference") == doctest::Approx (432.0f));
    CHECK (phazite::describeUndo (song.song.get()) == juce::String ("Undo Change Reference"));
    phazite::undo (*song.song);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (valueOf ("reference") == doctest::Approx (440.0f));
    CHECK (field->getValue() == doctest::Approx (440.0));

    // Out of its range, taken to its end.
    type ("1000");
    CHECK (valueOf ("reference") == doctest::Approx (info.maximum));

    // A note, as its menu's field takes one: A4, 440 Hz.
    field->grabKeyboardFocus();
    window.pressKey (juce::KeyPress ('4', {}, '4'));
    auto editors = phazite::test::findAll<juce::TextEditor> (*field);
    REQUIRE (editors.size() == 1);
    editors[0]->setText ("A4", juce::dontSendNotification);
    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (valueOf ("reference") == doctest::Approx (440.0f));

    // Mute, a switch named on its face: a click mutes, as one step.
    auto* mute = dynamic_cast<juce::Button*> (editor.findControlForTests ("mute"));
    REQUIRE (mute != nullptr);
    CHECK (mute->getButtonText() == juce::String ("Mute"));
    phazite::test::Mouse (*mute).click (mute->getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (valueOf ("mute") == doctest::Approx (1.0f));
    CHECK (phazite::describeUndo (song.song.get()) == juce::String ("Undo Change Mute"));
}
