// SPDX-License-Identifier: AGPL-3.0-or-later
// Time as DSP (src/devices/time/Time.h), measured: its parameters; its curves; off, the sound passing untouched; Half
// Speed's loops on the song's grid, read at their speed, engaged in the middle of one as the grid has it, counted from
// Engage while the song is stopped, and after a jump; Stutter's slice and its repeats, a new slice at each Every, the Gate
// and the Pitch; Tape Stop's slowing along its curve into silence and its start catching up exactly; Engage's crossfade;
// reset; the tail; and all of it the same in blocks of any size. Through its runner: live after a rest as a render plays
// (a tempo ramping through the rest too), and the song further on without a rest (the latency before it fell) taken as a
// jump, never as silence. And its editor: its modes as tabs, each showing its own
// controls only (Sync swapping the Stop for its Note in one cell), Engage in its header, the picture's dot dragged as one undo
// step, and a repaint only where what it shows moved; each mode whole at the default dock and at 1192 by 398.
#include "DspProbe.h"
#include "EnginePlayback.h"
#include "TestDeviceValues.h"
#include "TestDevices.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/core/DeviceParameter.h"
#include "devices/dsp/NoteValues.h"
#include "devices/time/Time.h"
#include "engine/core/TempoMap.h"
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
#include "ui/components/DisplayTicker.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/ParameterControls.h"
#include "ui/devices/TimeEditor.h"
#include "ui/theme/LookAndFeel.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
namespace devices = phazite::devices;
namespace probe = phazite::test::probe;
using devices::Time;
constexpr double rate = 48000.0;
constexpr double twoPi = juce::MathConstants<double>::twoPi;
constexpr int beat = 24000; // a beat at 120 bpm, in samples

std::vector<float> getDefaults()
{
    std::vector<float> values;

    for (const auto& parameter : Time::info.parameters)
        values.push_back (parameter.defaultValue);

    return values;
}

std::vector<float> with (std::initializer_list<std::pair<std::string_view, float>> changes, std::vector<float> values = getDefaults())
{
    for (const auto& [id, value] : changes)
    {
        const auto index = devices::findParameter (Time::info, id);
        REQUIRE (index >= 0);
        values[(size_t) index] = value;
    }

    return values;
}

float getNoteIndex (std::string_view name)
{
    for (size_t i = 0; i < std::size (devices::dsp::noteValueNames); ++i)
        if (devices::dsp::noteValueNames[i] == name)
            return (float) i;

    FAIL ("no such note value");
    return 0.0f;
}

struct Transport
{
    bool playing = true;
    std::int64_t from = 0;                        // the song's sample as the first block starts
    int jumpAt = std::numeric_limits<int>::max(); // where the playhead jumps, in samples played
    std::int64_t jumpTo = 0;                      // and to which of the song's samples
    double tempo = 120.0;                         // in beats a minute
};

using Signal = std::function<float (int)>;
using Values = std::function<std::vector<float> (int)>;

// Plays a prepared Time in blocks on a sound, the same on both sides, with the values each block starts with (given its
// first sample), the song at 120 bpm in 4/4, playing (or not) from a sample. What comes out, its left side (both sides are
// the same for a sound the same on both).
std::vector<float> play (Time& time, int numSamples, int blockSize, const Signal& input, const Values& values, Transport transport = {})
{
    juce::AudioBuffer<float> buffer (2, blockSize);
    std::vector<float> played;
    played.reserve ((size_t) numSamples);

    for (int done = 0; done < numSamples; done += blockSize)
    {
        const auto length = std::min (blockSize, numSamples - done);

        for (int i = 0; i < length; ++i)
        {
            buffer.setSample (0, i, input (done + i));
            buffer.setSample (1, i, input (done + i));
        }

        const auto now = values (done);
        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        devices::ProcessContext context;
        context.channels = channels;
        context.numChannels = 2;
        context.numSamples = length;
        context.parameters = now;
        context.isPlaying = transport.playing;
        context.tempo = transport.tempo;
        context.songSample = ! transport.playing        ? 0
                             : done >= transport.jumpAt ? transport.jumpTo + (done - transport.jumpAt)
                                                        : transport.from + done;
        context.beat = (double) context.songSample * transport.tempo / 60.0 / rate;
        context.bars = context.beat / 4.0;
        context.barLength = 4.0;
        context.barStart = std::floor (context.bars) * 4.0;
        time.process (context);

        for (int i = 0; i < length; ++i)
        {
            CHECK (buffer.getSample (0, i) == buffer.getSample (1, i));
            played.push_back (buffer.getSample (0, i));
        }
    }

    return played;
}

std::vector<float> play (const std::vector<float>& values, int numSamples, const Signal& input, Transport transport = {},
                         int blockSize = 480)
{
    Time time;
    time.prepare (rate, blockSize);
    return play (time, numSamples, blockSize, input, [&] (int) { return values; }, transport);
}

Signal sine (double frequency, float amplitude = 0.5f)
{
    return [=] (int t) { return amplitude * (float) std::sin (twoPi * frequency * t / rate); };
}

// The sine at a place between samples.
double sineAt (double frequency, double position, double amplitude = 0.5)
{
    return amplitude * std::sin (twoPi * frequency * position / rate);
}

Signal noise (int numSamples, int seed, float amplitude = 0.5f)
{
    auto samples = std::make_shared<std::vector<float>> ((size_t) numSamples);
    juce::Random random (seed);

    for (auto& sample : *samples)
        sample = amplitude * (2.0f * random.nextFloat() - 1.0f);

    return [samples] (int t) { return t >= 0 && t < (int) samples->size() ? (*samples)[(size_t) t] : 0.0f; };
}

double getLargestStep (const std::vector<float>& sound, int from, int to)
{
    auto largest = 0.0;

    for (int i = std::max (1, from); i < std::min (to, (int) sound.size()); ++i)
        largest = std::max (largest, (double) std::abs (sound[(size_t) i] - sound[(size_t) i - 1]));

    return largest;
}

double getRms (const std::vector<float>& sound, int from, int to)
{
    auto sum = 0.0;

    for (int i = from; i < to; ++i)
        sum += (double) sound[(size_t) i] * sound[(size_t) i];

    return std::sqrt (sum / std::max (1, to - from));
}

double getPeak (const std::vector<float>& sound, int from, int to)
{
    auto peak = 0.0;

    for (int i = std::max (0, from); i < std::min (to, (int) sound.size()); ++i)
        peak = std::max (peak, (double) std::abs (sound[(size_t) i]));

    return peak;
}

// Time through its runner, as Phazite's engine plays it: live (the runner lets it rest on silence) or as a render (never),
// with its values, and Engage set by hand to another value from a sample on, if it is.
struct Run
{
    std::vector<float> values;
    std::optional<float> engageThen {};
    int changeAt = 0;
};

probe::Sound runThrough (const probe::Sound& sound, const Run& run, bool rendering, std::uint64_t& blocksWorked,
                         const std::optional<phazite::engine::TempoMap>& tempoMap = std::nullopt)
{
    probe::Device device (Time::info);
    device.setAll (run.values);
    device.isRendering = rendering;
    device.tempoMap = tempoMap;
    device.prepare (rate, 480);
    const auto split = run.engageThen.has_value() ? run.changeAt : sound.getNumSamples();
    auto first = probe::getPart (sound, 0, split);
    device.play (first, 480);
    auto played = first;

    if (split < sound.getNumSamples())
    {
        device.set ("engage", *run.engageThen);
        auto second = probe::getPart (sound, split, sound.getNumSamples() - split);
        device.play (second, 480);
        played = probe::join (first, second);
    }

    blocksWorked = device.getRunner().getBlocksWorked();
    return played;
}
} // namespace

TEST_CASE ("Time's parameters")
{
    CHECK (Time::info.name == "Time");
    CHECK (Time::info.kind == devices::DeviceKind::effect);
    CHECK (Time::info.family == devices::DeviceFamily::motion);
    REQUIRE (Time::info.parameters.size() == (size_t) Time::numParameters);

    for (const auto& parameter : Time::info.parameters)
        CHECK (devices::isValid (parameter));

    const auto check = [] (Time::Parameter which, std::string_view id, float minimum, float maximum, float defaultValue)
    {
        const auto& parameter = Time::info.parameters[(size_t) which];
        CHECK (parameter.id == id);
        CHECK (juce::exactlyEqual (parameter.minimum, minimum));
        CHECK (juce::exactlyEqual (parameter.maximum, maximum));
        CHECK (juce::exactlyEqual (parameter.defaultValue, defaultValue));
    };

    check (Time::mode, "mode", 0.0f, 2.0f, 0.0f);
    check (Time::engage, "engage", 0.0f, 1.0f, 1.0f);
    check (Time::loop, "loop", 0.0f, 15.0f, getNoteIndex ("1/2"));
    check (Time::speed, "speed", 0.0f, 3.0f, 1.0f);
    check (Time::smooth, "smooth", 0.0f, 1.0f, 0.2f);
    check (Time::slice, "slice", 0.0f, 13.0f, getNoteIndex ("1/8"));
    check (Time::every, "every", 0.0f, 4.0f, 0.0f);
    check (Time::gate, "gate", 0.05f, 1.0f, 1.0f);
    check (Time::pitch, "pitch", -12.0f, 12.0f, 0.0f);
    check (Time::stopSync, "stopSync", 0.0f, 1.0f, 0.0f);
    check (Time::stopNote, "stopNote", 0.0f, 15.0f, getNoteIndex ("1/4"));
    check (Time::stop, "stop", 10.0f, 4000.0f, 400.0f);
    check (Time::start, "start", 0.0f, 4000.0f, 150.0f);
    check (Time::curve, "curve", -1.0f, 1.0f, 0.0f);
    check (Time::mix, devices::mixParameterID, 0.0f, 1.0f, 1.0f);

    CHECK (Time::info.parameters[(size_t) Time::mode].choices[0] == "Half Speed");
    CHECK (Time::info.parameters[(size_t) Time::mode].choices[1] == "Stutter");
    CHECK (Time::info.parameters[(size_t) Time::mode].choices[2] == "Tape Stop");
    CHECK (Time::info.parameters[(size_t) Time::speed].choices[1] == "1/2");
    CHECK (Time::info.parameters[(size_t) Time::loop].choices.back() == "4 bars");
    CHECK (Time::info.parameters[(size_t) Time::slice].choices.back() == "1 bar");
    CHECK (Time::info.parameters[(size_t) Time::every].choices.back() == "2 bars");

    Time time;
    time.prepare (rate, 512);
    CHECK (time.getLatencySamples() == 0);
}

TEST_CASE ("Time's curves: the tape's stop and its start, and the repeats' pitch")
{
    for (const auto curve : { -1.0, -0.5, 0.0, 0.5, 1.0 })
    {
        CAPTURE (curve);
        CHECK (Time::getStopSpeed (0.0, curve) == doctest::Approx (1.0));
        CHECK (Time::getStopSpeed (1.0, curve) == doctest::Approx (0.0));

        // The distance is the speed's sum, and the speed only falls.
        auto sum = 0.0, last = 1.0;
        constexpr int steps = 100000;

        for (int i = 0; i < steps; ++i)
        {
            const auto speedThere = Time::getStopSpeed ((i + 0.5) / steps, curve);
            CHECK (speedThere <= last + 1.0e-12);
            last = speedThere;
            sum += speedThere / steps;
        }

        CHECK (Time::getStopDistance (1.0, curve) == doctest::Approx (sum).epsilon (1.0e-6));
    }

    // Below 0 it falls quickly at first; above 0, it holds its speed, then falls.
    CHECK (Time::getStopSpeed (0.25, -1.0) < 0.75);
    CHECK (Time::getStopSpeed (0.25, 1.0) > 0.75);

    for (const auto fromSpeed : { 0.0, 0.3, 1.0 })
    {
        CAPTURE (fromSpeed);
        CHECK (Time::getStartSpeed (0.0, fromSpeed) == doctest::Approx (fromSpeed));
        CHECK (Time::getStartSpeed (1.0, fromSpeed) == doctest::Approx (1.0));

        // It reads the start's whole length in its time, never ahead of the sound, never back, and at most a quarter faster
        // than the sound.
        CHECK (Time::getStartDistance (1.0, fromSpeed) == doctest::Approx (1.0));

        for (int i = 0; i <= 1000; ++i)
        {
            const auto u = i / 1000.0;
            CHECK (Time::getStartDistance (u, fromSpeed) <= u + 1.0e-12);
            CHECK (Time::getStartSpeed (u, fromSpeed) >= 0.0);
            CHECK (Time::getStartSpeed (u, fromSpeed) <= 1.25 + 1.0e-12);
        }
    }

    CHECK (Time::getRepeatSpeed (0, 8, 12.0) == doctest::Approx (1.0));
    CHECK (Time::getRepeatSpeed (7, 8, 12.0) == doctest::Approx (2.0));
    CHECK (Time::getRepeatSpeed (7, 8, -12.0) == doctest::Approx (0.5));
    CHECK (Time::getRepeatSpeed (16, 0, 12.0) == doctest::Approx (2.0));
    CHECK (Time::getRepeatSpeed (40, 0, 12.0) == doctest::Approx (2.0));
    CHECK (Time::getRepeatSpeed (8, 0, 12.0) == doctest::Approx (std::sqrt (2.0)));
    CHECK (Time::getRepeatSpeed (3, 1, 12.0) == doctest::Approx (1.0));
}

TEST_CASE ("Time off passes the sound as it comes, in every mode")
{
    const auto input = noise (beat * 2, 3);

    for (const auto modeValue : { 0.0f, 1.0f, 2.0f })
        for (const auto playing : { true, false })
        {
            CAPTURE (modeValue);
            CAPTURE (playing);
            const auto played = play (with ({ { "mode", modeValue }, { "engage", 0.0f } }), beat * 2, input, { .playing = playing });

            for (int i = 0; i < beat * 2; ++i)
                if (! juce::exactlyEqual (played[(size_t) i], input (i)))
                    FAIL_CHECK ("sample " << i << " changed");
        }
}

TEST_CASE ("Half Speed plays each loop of the song's grid from its start, at its speed")
{
    // A half note at 120 bpm is a second: loops start on every half bar, each playing its first half over all of it.
    constexpr double frequency = 110.0;
    constexpr int loop = 2 * beat;
    const auto fade = (int) (0.05 * rate); // Smooth's 20 % of a second, at most 50 ms
    const auto played = play (getDefaults(), 4 * loop, sine (frequency));

    auto largest = 0.0;

    for (int i = 0; i < 4 * loop; ++i)
    {
        const auto start = (i / loop) * loop;

        if (i - start < fade)
            continue;

        largest = std::max (largest, std::abs (played[(size_t) i] - sineAt (frequency, start + 0.5 * (i - start))));
    }

    CHECK (largest < 1.0e-3);

    // The other speeds, from a loop that doesn't start at the song's start: the second half bar of the first bar.
    for (const auto& [speedValue, ratio] : { std::pair { 0.0f, 0.25 }, std::pair { 2.0f, 2.0 / 3.0 }, std::pair { 3.0f, 0.75 } })
    {
        CAPTURE (ratio);
        const auto other = play (with ({ { "speed", speedValue } }), 2 * loop, sine (frequency), { .from = loop / 2 });
        largest = 0.0;

        for (int i = loop / 2 + fade; i < loop + loop / 2; ++i)
            largest = std::max (largest, std::abs (other[(size_t) i] - sineAt (frequency, loop / 2 + ratio * (i - loop / 2))));

        CHECK (largest < 1.0e-3);
    }
}

TEST_CASE ("Half Speed engaged in the middle of a loop plays it as the grid has it")
{
    constexpr double frequency = 110.0;
    constexpr int loop = 2 * beat;
    constexpr int engageAt = 28800; // 0.6 s into the first loop
    const auto fade = (int) (0.05 * rate);

    Time time;
    time.prepare (rate, 480);
    const auto played =
        play (time, 2 * loop, 480, sine (frequency), [] (int at) { return with ({ { "engage", at >= engageAt ? 1.0f : 0.0f } }); });

    for (int i = 0; i < engageAt; ++i)
        REQUIRE (juce::exactlyEqual (played[(size_t) i], sine (frequency) (i)));

    auto largest = 0.0;

    for (int i = engageAt + fade; i < loop; ++i)
        largest = std::max (largest, std::abs (played[(size_t) i] - sineAt (frequency, 0.5 * i)));

    CHECK (largest < 1.0e-3);

    // The fade in is smooth: no step larger than the two sines' own, together.
    const auto sineStep = twoPi * frequency / rate * 0.5;
    CHECK (getLargestStep (played, engageAt - 10, engageAt + fade + 10) < 2.5 * sineStep);
}

TEST_CASE ("Half Speed with the song stopped loops from where Engage went on")
{
    constexpr double frequency = 110.0;
    constexpr int loop = 2 * beat;
    const auto fade = (int) (0.05 * rate);
    const auto played = play (getDefaults(), 3 * loop + 1000, sine (frequency), { .playing = false });

    auto largest = 0.0;

    for (int i = 0; i < 3 * loop + 1000; ++i)
    {
        const auto start = (i / loop) * loop;

        if (i - start >= fade)
            largest = std::max (largest, std::abs (played[(size_t) i] - sineAt (frequency, start + 0.5 * (i - start))));
    }

    CHECK (largest < 1.0e-3);
}

TEST_CASE ("Time plays the same in blocks of any size")
{
    const auto input = noise (6 * beat, 7);

    for (const auto& values : { getDefaults(), with ({ { "mode", 1.0f }, { "every", 1.0f }, { "pitch", 7.0f }, { "gate", 0.6f } }),
                                with ({ { "mode", 2.0f } }) })
        for (const auto playing : { true, false })
        {
            CAPTURE (values[0]);
            CAPTURE (playing);
            const auto whole = play (values, 6 * beat, input, { .playing = playing, .from = 1000 }, 480);

            for (const auto blockSize : { 1, 37, 1024 })
            {
                CAPTURE (blockSize);
                const auto cut = play (values, 6 * beat, input, { .playing = playing, .from = 1000 }, blockSize);
                auto largest = 0.0;

                for (size_t i = 0; i < whole.size(); ++i)
                    largest = std::max (largest, (double) std::abs (whole[i] - cut[i]));

                CHECK (largest < 1.0e-6);
            }
        }
}

TEST_CASE ("Half Speed after the loop goes round starts its loop where it landed")
{
    constexpr double frequency = 110.0;
    constexpr int jumpAt = 33600; // 0.7 s in, the song goes back from 4.45 s to 3.3 s, in its loop from 3 s
    constexpr std::int64_t jumpTo = 158400;
    const auto fade = (int) (0.05 * rate);
    const auto input = [] (int t) { return t < jumpAt ? 0.0f : (float) sineAt (frequency, (double) (t - jumpAt)); };

    Time time;
    time.prepare (rate, 480);
    const auto played = play (time, jumpAt + 2 * beat, 480, input, [] (int) { return getDefaults(); },
                              { .from = 180000, .jumpAt = jumpAt, .jumpTo = jumpTo });

    // From the jump to the next half bar (at 4 s of the song): the sound from the jump, at half speed; then a new loop.
    const auto nextLine = jumpAt + (int) (192000 - jumpTo);
    auto largest = 0.0;

    for (int i = jumpAt + fade; i < nextLine; ++i)
        largest = std::max (largest, std::abs (played[(size_t) i] - sineAt (frequency, 0.5 * (i - jumpAt))));

    CHECK (largest < 1.0e-3);

    for (int i = nextLine + fade; i < jumpAt + 2 * beat; ++i)
        largest = std::max (largest, std::abs (played[(size_t) i] - sineAt (frequency, (nextLine - jumpAt) + 0.5 * (i - nextLine))));

    CHECK (largest < 1.0e-3);
}

TEST_CASE ("Stutter repeats the slice that came in as it went on, its first pass live")
{
    constexpr int slice = beat / 2; // an eighth note
    const auto input = noise (8 * slice, 11);
    const auto fade = (int) std::lround (0.2 * slice); // Smooth's 20 % of 250 ms: 50 ms

    const auto played = play (with ({ { "mode", 1.0f } }), 8 * slice, input);

    // The first pass is the sound as it came in, exactly, until it fades out by its end, and each repeat after it is the slice
    // again, read at whole samples, faded in and out within it.
    for (int i = 0; i < slice - fade; ++i)
        REQUIRE (juce::exactlyEqual (played[(size_t) i], input (i)));

    auto largest = 0.0;

    for (int repeat = 1; repeat < 8; ++repeat)
        for (int i = fade; i < slice - fade; ++i)
            largest = std::max (largest, (double) std::abs (played[(size_t) (repeat * slice + i)] - input (i)));

    CHECK (largest < 1.0e-5);
}

TEST_CASE ("Stutter takes a new slice at each Every, and repeats it through the stretch")
{
    constexpr int slice = beat / 2;
    const auto input = noise (12 * slice, 13);
    const auto fade = (int) std::lround (0.2 * slice);

    // Every beat, from 0.25 s into the song: the first slice from there, to the beat at 0.5 s; then a slice from each beat.
    const auto played = play (with ({ { "mode", 1.0f }, { "every", 1.0f } }), 12 * slice, input, { .from = slice / 2 });
    const auto firstLine = beat - slice / 2;
    auto largest = 0.0;

    for (int line = firstLine; line + beat <= 12 * slice; line += beat)
    {
        for (int i = fade; i < slice - fade; ++i)
        {
            largest = std::max (largest, (double) std::abs (played[(size_t) (line + i)] - input (line + i)));
            largest = std::max (largest, (double) std::abs (played[(size_t) (line + slice + i)] - input (line + i)));
        }
    }

    CHECK (largest < 1.0e-5);
}

TEST_CASE ("Stutter's Gate sounds a share of each repeat, with Smooth's fades")
{
    constexpr int slice = beat / 2;
    const auto input = sine (220.0);
    const auto fade = (int) std::lround (0.2 * slice);
    const auto played = play (with ({ { "mode", 1.0f }, { "gate", 0.5f } }), 4 * slice, input);

    for (int repeat = 0; repeat < 4; ++repeat)
    {
        const auto start = repeat * slice;
        CHECK (probe::inDecibels (getRms (played, start + fade, start + slice / 2)) > -12.0);
        CHECK (getRms (played, start + slice / 2 + fade, start + slice) < 1.0e-6);
    }

    CHECK (getLargestStep (played, 0, 4 * slice) < 2.0 * twoPi * 220.0 / rate * 0.5);
}

TEST_CASE ("Stutter's Pitch reaches its amount at the end of the stretch, or after 16 repeats")
{
    constexpr int slice = beat / 2;
    constexpr double frequency = 440.0;
    const auto fade = (int) std::lround (0.2 * slice);

    // Without Every: an octave up after 16 repeats, and half way after 8.
    const auto played = play (with ({ { "mode", 1.0f }, { "pitch", 12.0f } }), 20 * slice, sine (frequency));
    const auto toneOf = [&] (const std::vector<float>& sound, int repeat, double hertz)
    {
        probe::Sound part (1, slice - 2 * fade);

        for (int i = 0; i < part.getNumSamples(); ++i)
            part.setSample (0, i, sound[(size_t) (repeat * slice + fade + i)]);

        return probe::getToneLevel (part, 0, hertz, rate);
    };

    CHECK (toneOf (played, 16, 2.0 * frequency) == doctest::Approx (0.5).epsilon (0.02));
    CHECK (toneOf (played, 18, 2.0 * frequency) == doctest::Approx (0.5).epsilon (0.02));
    CHECK (toneOf (played, 8, std::sqrt (2.0) * frequency) == doctest::Approx (0.5).epsilon (0.02));
    CHECK (toneOf (played, 0, frequency) == doctest::Approx (0.5).epsilon (0.02));

    // With Every a bar: eight repeats of an eighth, the last a fifth down.
    const auto stretch = play (with ({ { "mode", 1.0f }, { "pitch", -7.0f }, { "every", 3.0f } }), 8 * slice, sine (frequency));
    CHECK (toneOf (stretch, 7, frequency * std::exp2 (-7.0 / 12.0)) == doctest::Approx (0.5).epsilon (0.02));
}

TEST_CASE ("Tape Stop slows the sound along its curve into silence")
{
    constexpr double frequency = 55.0;
    const auto length = 0.4 * rate;

    for (const auto curve : { -1.0f, 0.0f, 0.6f })
    {
        CAPTURE (curve);
        const auto played = play (with ({ { "mode", 2.0f }, { "curve", curve } }), (int) length + 4800, sine (frequency));
        auto largest = 0.0;

        for (int i = 0; i < (int) length; ++i)
        {
            const auto u = i / length;
            const auto speed = Time::getStopSpeed (u, curve);
            largest =
                std::max (largest, std::abs (played[(size_t) i]
                                             - std::min (1.0, speed) * sineAt (frequency, length * Time::getStopDistance (u, curve))));
        }

        CHECK (largest < 2.0e-3);

        for (int i = (int) length; i < (int) length + 4800; ++i)
            REQUIRE (juce::exactlyEqual (played[(size_t) i], 0.0f));
    }

    // In time with the song: a quarter note's stop, half a second at 120 bpm.
    const auto synced = play (with ({ { "mode", 2.0f }, { "stopSync", 1.0f } }), beat + 4800, sine (frequency));
    CHECK (getRms (synced, beat - 2400, beat - 1200) > 0.0);
    CHECK (getRms (synced, beat + 10, beat + 4800) < 1.0e-9);
}

TEST_CASE ("Tape Stop released starts up again, catching up with the sound exactly")
{
    constexpr double frequency = 55.0;
    constexpr int releaseAt = 28800; // 0.6 s: long stopped
    const auto startLength = 0.15 * rate;
    const auto input = sine (frequency);

    Time time;
    time.prepare (rate, 480);
    const auto played = play (time, releaseAt + 2 * beat, 480, input,
                              [] (int at) { return with ({ { "mode", 2.0f }, { "engage", at < releaseAt ? 1.0f : 0.0f } }); });

    // Silent while stopped; then the sound from the release on, slowly at first, rising past its speed and back, read
    // along the start's curve; and from the start's end, the sound itself, exactly.
    for (int i = (int) (0.41 * rate); i < releaseAt; ++i)
        REQUIRE (juce::exactlyEqual (played[(size_t) i], 0.0f));

    auto largest = 0.0;

    for (int i = releaseAt; i < releaseAt + (int) startLength; ++i)
    {
        const auto u = (i - releaseAt) / startLength;
        const auto expected =
            std::min (1.0, Time::getStartSpeed (u, 0.0)) * sineAt (frequency, releaseAt + startLength * Time::getStartDistance (u, 0.0));
        largest = std::max (largest, std::abs (played[(size_t) i] - expected));
    }

    CHECK (largest < 2.0e-3);

    for (int i = releaseAt + (int) startLength + 1; i < releaseAt + 2 * beat; ++i)
        REQUIRE (juce::exactlyEqual (played[(size_t) i], input (i)));

    // Released half way through its stop: the stop crossfades into a start from the speed it had, which still ends exactly in
    // time.
    Time early;
    early.prepare (rate, 480);
    constexpr int earlyRelease = 9600; // 0.2 s
    const auto earlyPlayed = play (early, earlyRelease + beat, 480, input,
                                   [] (int at) { return with ({ { "mode", 2.0f }, { "engage", at < earlyRelease ? 1.0f : 0.0f } }); });

    for (int i = earlyRelease + (int) startLength + 1; i < earlyRelease + beat; ++i)
        REQUIRE (juce::exactlyEqual (earlyPlayed[(size_t) i], input (i)));

    CHECK (getLargestStep (earlyPlayed, earlyRelease - 10, earlyRelease + (int) startLength + 10) < 4.0 * twoPi * frequency / rate * 0.5);
}

TEST_CASE ("Time's Engage crossfades on and off without a click")
{
    constexpr double frequency = 220.0;
    const auto sineStep = twoPi * frequency / rate * 0.5;

    for (const auto modeValue : { 0.0f, 1.0f })
    {
        CAPTURE (modeValue);
        Time time;
        time.prepare (rate, 480);
        const auto played = play (time, 6 * beat, 480, sine (frequency), [modeValue] (int at)
                                  { return with ({ { "mode", modeValue }, { "engage", at >= 20160 && at < 60000 ? 1.0f : 0.0f } }); });

        CHECK (getLargestStep (played, 0, 6 * beat) < 2.5 * sineStep);

        // Off again, once faded: the sound as it comes.
        for (int i = 60000 + 2400; i < 6 * beat; ++i)
            REQUIRE (juce::exactlyEqual (played[(size_t) i], sine (frequency) (i)));
    }
}

TEST_CASE ("Time's reset empties what it holds, and its tail is as long as what it still plays")
{
    Time time;
    time.prepare (rate, 480);
    const auto loud = noise (beat, 17);
    play (time, beat, 480, loud, [] (int) { return getDefaults(); });
    CHECK (time.getTailSeconds() == doctest::Approx (1.05));

    time.reset();
    const auto after = play (time, 2 * beat, 480, [] (int) { return 0.0f; }, [] (int) { return getDefaults(); });

    for (const auto sample : after)
        REQUIRE (juce::exactlyEqual (sample, 0.0f));

    // What it plays after the sound stops lasts no longer than its tail, in each mode.
    for (const auto modeValue : { 0.0f, 1.0f, 2.0f })
    {
        CAPTURE (modeValue);
        Time other;
        other.prepare (rate, 480);
        const auto values = with ({ { "mode", modeValue }, { "every", 3.0f } });
        const auto input = noise (beat, 19);
        play (other, beat, 480, input, [&] (int) { return values; });
        const auto tail = other.getTailSeconds();
        CHECK (tail > 0.0);
        const auto rest = play (other, 8 * beat, 480, [] (int) { return 0.0f; }, [&] (int) { return values; }, { .from = beat });
        const auto silentFrom = std::min ((int) std::ceil (tail * rate), 8 * beat);

        for (int i = silentFrom; i < 8 * beat; ++i)
            REQUIRE (juce::exactlyEqual (rest[(size_t) i], 0.0f));
    }
}

TEST_CASE ("Time is never louder than what comes in")
{
    const auto input = noise (16 * beat, 23);
    const auto inputRms = [&]
    {
        auto sum = 0.0;

        for (int i = 0; i < 16 * beat; ++i)
            sum += (double) input (i) * input (i);

        return std::sqrt (sum / (16 * beat));
    }();

    for (const auto& values : { getDefaults(), with ({ { "mode", 1.0f }, { "pitch", 12.0f }, { "every", 3.0f } }),
                                with ({ { "mode", 1.0f }, { "gate", 0.3f } }), with ({ { "mode", 2.0f } }) })
    {
        const auto played = play (values, 16 * beat, input);
        CHECK (getRms (played, 0, 16 * beat) <= inputRms * 1.02);
    }
}

TEST_CASE ("Engage turned on again within its fade neither steps nor doubles the sound, in every mode")
{
    // A sine at half scale: whatever Time crossfades of it is never louder, and moves no further from one sample to the next
    // than a few of the sine's own steps. Off 0.625 s in (Half Speed in its first loop, Stutter repeating, the tape stopped),
    // and on again 1 ms, 10 ms or half Smooth's fade later.
    constexpr double frequency = 220.0;
    const auto sineStep = twoPi * frequency / rate * 0.5;
    constexpr int offAt = 30000;

    for (const auto modeValue : { 0.0f, 1.0f, 2.0f })
        for (const auto gap : { 48, 480, 1200 })
        {
            CAPTURE (modeValue);
            CAPTURE (gap);
            Time time;
            time.prepare (rate, 48);
            const auto played =
                play (time, 3 * beat, 48, sine (frequency), [&] (int at)
                      { return with ({ { "mode", modeValue }, { "engage", at < offAt || at >= offAt + gap ? 1.0f : 0.0f } }); });
            CHECK (getPeak (played, 0, 3 * beat) <= 0.5 * 1.01);
            CHECK (getLargestStep (played, offAt - 480, 3 * beat) < 4.0 * sineStep);
        }
}

TEST_CASE ("A change of mode while engaged crossfades, never stepping or doubling the sound")
{
    // From each mode to each other, by a lane 0.3 s in: Half Speed in its first loop, Stutter repeating, the tape stopping.
    constexpr double frequency = 220.0;
    const auto sineStep = twoPi * frequency / rate * 0.5;
    constexpr int switchAt = 14400;

    for (const auto from : { 0.0f, 1.0f, 2.0f })
        for (const auto to : { 0.0f, 1.0f, 2.0f })
        {
            if (juce::exactlyEqual (from, to))
                continue;

            CAPTURE (from);
            CAPTURE (to);
            Time time;
            time.prepare (rate, 48);
            const auto played =
                play (time, 2 * beat, 48, sine (frequency), [&] (int at) { return with ({ { "mode", at < switchAt ? from : to } }); });
            CHECK (getPeak (played, 0, 2 * beat) <= 0.5 * 1.01);
            CHECK (getLargestStep (played, switchAt - 480, switchAt + 9600) < 4.0 * sineStep);
        }
}

TEST_CASE ("Stutter's repeats read their slice alone, at every Pitch: a slice of silence repeats as silence, whatever follows it")
{
    constexpr int slice = beat / 2;
    const auto loud = noise (16 * slice, 29);
    const auto input = [&loud] (int t) { return t < slice ? 0.0f : loud (t); };

    for (const auto pitchValue : { -12.0f, 0.0f, 7.0f, 12.0f })
        for (const auto everyValue : { 0.0f, 3.0f })
        {
            CAPTURE (pitchValue);
            CAPTURE (everyValue);
            const auto played = play (with ({ { "mode", 1.0f }, { "pitch", pitchValue }, { "every", everyValue } }), 8 * slice, input);
            CHECK (getPeak (played, 0, 8 * slice) < 1.0e-9);
        }
}

TEST_CASE ("Stutter's repeats climbing faster than the sound comes in never cut off in the middle of a fade")
{
    // An eighth repeated in each beat, an octave up at its second pass: it reads its slice twice as fast as the slice came in.
    // A sine at its peak on each beat, where the repeat would reach what is being written.
    constexpr double frequency = 220.5;
    const auto sineStep = twoPi * frequency / rate * 0.5;
    const auto played = play (with ({ { "mode", 1.0f }, { "slice", getNoteIndex ("1/8") }, { "every", 1.0f }, { "pitch", 12.0f } }),
                              8 * beat, sine (frequency));
    CHECK (getLargestStep (played, 0, 8 * beat) < 4.0 * 2.0 * sineStep);
}

TEST_CASE ("A Tape Stop in time with a slow song stops along its whole curve, within what it holds")
{
    // At 60 bpm four bars last 16 s; at a Curve above 0 the tape would read more of what came in than its 8-second take holds:
    // the stop is as long as fits.
    constexpr double frequency = 55.0;
    const auto capacity = std::ceil (Time::takeSeconds * rate);

    for (const auto curve : { -1.0f, 0.0f, 1.0f })
    {
        CAPTURE (curve);
        const auto length = std::round (std::min (16.0 * rate, (capacity - 1.0) / Time::getStopDistance (1.0, curve)));
        const auto played =
            play (with ({ { "mode", 2.0f }, { "stopSync", 1.0f }, { "stopNote", getNoteIndex ("4 bars") }, { "curve", curve } }),
                  (int) length + 4800, sine (frequency), { .tempo = 60.0 }, 4800);
        auto largest = 0.0;

        for (int i = 0; i < (int) length; ++i)
        {
            const auto u = i / length;
            const auto expected =
                std::min (1.0, Time::getStopSpeed (u, curve)) * sineAt (frequency, length * Time::getStopDistance (u, curve));
            largest = std::max (largest, std::abs (played[(size_t) i] - expected));
        }

        CHECK (largest < 2.0e-3);
        CHECK (getPeak (played, (int) length + 1, (int) length + 4800) < 1.0e-9);
    }
}

TEST_CASE ("A tape released in the middle of its stop with a start of a few milliseconds comes back without a jump")
{
    constexpr double frequency = 55.0;
    constexpr int releaseAt = 9600; // 0.2 s into a stop of 0.4 s
    const auto input = sine (frequency);

    for (const auto startMilliseconds : { 1.0f, 2.0f, 4.0f })
    {
        CAPTURE (startMilliseconds);
        Time time;
        time.prepare (rate, 48);
        const auto played =
            play (time, releaseAt + beat, 48, input, [&] (int at)
                  { return with ({ { "mode", 2.0f }, { "start", startMilliseconds }, { "engage", at < releaseAt ? 1.0f : 0.0f } }); });
        CHECK (getLargestStep (played, releaseAt - 48, releaseAt + 2400) < 4.0 * twoPi * frequency / rate * 0.5);

        for (int i = releaseAt + 960; i < releaseAt + beat; ++i)
            REQUIRE (juce::exactlyEqual (played[(size_t) i], input (i)));
    }
}

TEST_CASE ("Stutter and Tape Stop after the loop goes round take their slice and start their stop anew where it lands")
{
    constexpr int slice = beat / 2;
    const auto fade = (int) std::lround (0.2 * slice);
    constexpr int jumpAt = 2 * beat + 4800; // the song goes back from 4.1 s to 1 s

    SUBCASE ("Stutter")
    {
        const auto input = noise (jumpAt + 4 * slice, 31);
        const auto played =
            play (with ({ { "mode", 1.0f } }), jumpAt + 4 * slice, input, { .from = 2 * beat, .jumpAt = jumpAt, .jumpTo = beat });
        auto largest = 0.0;

        // The first pass, the sound from where it landed, then a repeat of it.
        for (int i = fade; i < slice - fade; ++i)
        {
            largest = std::max (largest, (double) std::abs (played[(size_t) (jumpAt + i)] - input (jumpAt + i)));
            largest = std::max (largest, (double) std::abs (played[(size_t) (jumpAt + slice + i)] - input (jumpAt + i)));
        }

        CHECK (largest < 1.0e-5);

        // Crossfaded: a sine's steps stay a sine's.
        constexpr double frequency = 220.0;
        const auto smooth = play (with ({ { "mode", 1.0f } }), jumpAt + 4 * slice, sine (frequency),
                                  { .from = 2 * beat, .jumpAt = jumpAt, .jumpTo = beat });
        CHECK (getLargestStep (smooth, jumpAt - 480, jumpAt + 4 * slice) < 4.0 * twoPi * frequency / rate * 0.5);
    }

    SUBCASE ("Tape Stop")
    {
        constexpr double frequency = 55.0;
        constexpr int stopJumpAt = 9600; // half way through its stop
        const auto length = 0.4 * rate;
        const auto played = play (with ({ { "mode", 2.0f } }), stopJumpAt + (int) length + 4800, sine (frequency),
                                  { .from = 4 * beat, .jumpAt = stopJumpAt, .jumpTo = beat });
        auto largest = 0.0;

        for (int i = (int) (0.005 * rate); i < (int) length; ++i)
        {
            const auto u = i / length;
            const auto expected =
                std::min (1.0, Time::getStopSpeed (u, 0.0)) * sineAt (frequency, stopJumpAt + length * Time::getStopDistance (u, 0.0));
            largest = std::max (largest, std::abs (played[(size_t) (stopJumpAt + i)] - expected));
        }

        CHECK (largest < 2.0e-3);
        CHECK (getLargestStep (played, stopJumpAt - 480, stopJumpAt + (int) length) < 4.0 * twoPi * frequency / rate * 0.5);
    }
}

TEST_CASE ("After its runner let it rest on silence, Time plays live what a render plays, in every mode, Engage changed in the gap or not")
{
    // A second of noise, 5.3 s of silence (longer than any tail here, the sound coming back 0.3 s after a half bar's line), then
    // two seconds of noise, through its runner: live it rests in the silence, where a render plays on. Every sample the same,
    // from the start to the end; Engage set by hand 3.5 s in, in the silence, where a case says.
    const auto sound = probe::join (probe::join (probe::makeNoise ((int) rate, 3), probe::makeSilence ((int) (5.3 * rate))),
                                    probe::makeNoise ((int) rate * 2, 4));
    const auto changeAt = (int) (3.5 * rate);

    struct Case
    {
        const char* name;
        std::vector<float> values;
        std::optional<float> engageThen {};
    };

    const Case cases[] = {
        { "Half Speed", getDefaults(), std::nullopt },
        { "Half Speed, off in the gap", getDefaults(), 0.0f },
        { "Half Speed, on in the gap", with ({ { "engage", 0.0f } }), 1.0f },
        { "Stutter, a new slice each beat", with ({ { "mode", 1.0f }, { "every", 1.0f } }), std::nullopt },
        { "Stutter, a new slice each beat, off in the gap", with ({ { "mode", 1.0f }, { "every", 1.0f } }), 0.0f },
        { "Stutter, on in the gap: a slice of silence", with ({ { "mode", 1.0f }, { "engage", 0.0f } }), 1.0f },
        { "Tape Stop", with ({ { "mode", 2.0f } }), std::nullopt },
        { "Tape Stop, released in the gap", with ({ { "mode", 2.0f } }), 0.0f },
        { "Tape Stop, engaged in the gap", with ({ { "mode", 2.0f }, { "engage", 0.0f } }), 1.0f },
    };

    for (const auto& c : cases)
    {
        const std::string name = c.name;
        CAPTURE (name);
        std::uint64_t liveBlocks = 0, renderBlocks = 0;
        const Run run { c.values, c.engageThen, changeAt };
        const auto live = runThrough (sound, run, false, liveBlocks);
        const auto render = runThrough (sound, run, true, renderBlocks);
        CHECK (liveBlocks < renderBlocks); // it rested
        CHECK (probe::getLargestDifference (live, render) < 1.0e-6);
    }
}

TEST_CASE ("Through a rest with the tempo ramping, Time plays live what a render plays")
{
    // The sound of the test above, the song's tempo ramping straight from 120 to 150 bpm over its first 32 beats, through the
    // whole of it, or held at 120 until beat 10, in the rest, and ramping from there. The line after the rest is found in the
    // song's beats and the samples since it counted along the tempo as it went from before the rest to the wake, straight
    // in beats: exact for a ramp through both, and off where the ramp began in the rest, by half a millisecond at most here
    // (the ramp begun 2.6 beats before the wake, a bar's line 0.6 beats before it). A sine low enough shows a place k samples
    // off as a difference of at most 2 sin (pi f k / rate) of its amplitude.
    constexpr double frequency = 110.0;
    const auto sound = probe::join (probe::join (probe::makeSine (frequency, (int) rate, rate), probe::makeSilence ((int) (5.3 * rate))),
                                    probe::makeSine (frequency, (int) rate * 2, rate));
    const auto offBy = [] (double samples) { return 2.0 * 0.5 * std::sin (juce::MathConstants<double>::pi * frequency * samples / rate); };
    using phazite::engine::TempoMap;

    struct Ramp
    {
        const char* name;
        std::vector<TempoMap::Tempo> tempos;
        double bound;
    };

    const Ramp ramps[] = {
        { "through the rest", { { 0.0, 120.0, 0.0f }, { 32.0, 150.0, 1.0f } }, 1.0e-6 },
        { "begun in the rest", { { 0.0, 120.0, 1.0f }, { 10.0, 120.0, 0.0f }, { 32.0, 150.0, 1.0f } }, offBy (0.0005 * rate) },
    };

    struct Case
    {
        const char* name;
        std::vector<float> values;
    };

    const Case cases[] = {
        { "Half Speed", getDefaults() },
        { "Half Speed, a loop of a beat", with ({ { "loop", getNoteIndex ("1/4") } }) },
        { "Stutter, a new slice each beat", with ({ { "mode", 1.0f }, { "every", 1.0f } }) },
        { "Stutter, a new slice each bar", with ({ { "mode", 1.0f }, { "every", 3.0f } }) },
    };

    for (const auto& ramp : ramps)
        for (const auto& c : cases)
        {
            const std::string rampName = ramp.name, name = c.name;
            CAPTURE (rampName);
            CAPTURE (name);
            const TempoMap map (ramp.tempos, { { 0.0, 4, 4 } }, rate);
            std::uint64_t liveBlocks = 0, renderBlocks = 0;
            const Run run { c.values, std::nullopt, 0 };
            const auto live = runThrough (sound, run, false, liveBlocks, map);
            const auto render = runThrough (sound, run, true, renderBlocks, map);
            CHECK (liveBlocks < renderBlocks); // it rested
            const auto difference = probe::getLargestDifference (live, render);
            CAPTURE (difference);
            CHECK (difference <= ramp.bound);
        }
}

TEST_CASE ("The song further on than it was, with sound coming in, is a jump: a crossfaded restart, never silence")
{
    // Not a rest, which only a long enough silence allows: the latency before it fell as the song played, so it is given a
    // place 240 or 4,800 samples further on. Half Speed in the middle of its loop, Stutter repeating its slice, with Every
    // or without: each starts anew there, crossfaded, the sound going on.
    constexpr double frequency = 220.0;
    const auto sineStep = twoPi * frequency / rate * 0.5;
    constexpr int jumpAt = 30000;

    struct Case
    {
        const char* name;
        std::vector<float> values;
    };

    const Case cases[] = {
        { "Half Speed", getDefaults() },
        { "Stutter, Every off", with ({ { "mode", 1.0f } }) },
        { "Stutter, a new slice each beat", with ({ { "mode", 1.0f }, { "every", 1.0f } }) },
    };

    for (const auto& c : cases)
        for (const auto gap : { 240, 4800 })
        {
            const std::string name = c.name;
            CAPTURE (name);
            CAPTURE (gap);
            const auto played = play (c.values, jumpAt + beat, sine (frequency), { .jumpAt = jumpAt, .jumpTo = jumpAt + gap }, 48);
            CHECK (getLargestStep (played, jumpAt - 480, jumpAt + beat) < 4.0 * sineStep);
            // Each slice's slot after it holds the tone (its repeats dip between them for Smooth's fades: a slot whole).
            auto quietest = 1.0;

            for (int from = jumpAt; from + beat / 2 <= jumpAt + beat; from += beat / 2)
                quietest = std::min (quietest, getRms (played, from, from + beat / 2));

            CAPTURE (quietest);
            CHECK (quietest > 0.1);
        }
}

TEST_CASE ("Time behind a device whose latency falls while the song plays plays on, never silent")
{
    // As Phazite's engine plays it: a tone through Test Latency, 4,800 samples late, then Time at its defaults (Half Speed,
    // engaged); the latency set to none 2.5 s in, in the middle of a loop, as a compressor's look-ahead turned off would.
    // The engine then gives Time the song's place 4,800 samples further on without a reset; taken as a rest, its loop read
    // silence until the loop's next line, half a second later.
    phazite::test::TestSong song;
    song.setTempo (120.0);
    auto& state = *phazite::findSong (song.context);
    song.addAudioClip (song.firstTrack, phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Tone.wav"), 6.0, 220.0, 0.25f),
                       0.0);
    const auto latency = phazite::test::addTestDevice (state, song.firstTrack, phazite::test::TestLatency::typeID);
    song.setParameter (latency, "samples", 4800.0f);
    phazite::test::addOwnDevice (state, song.firstTrack, Time::typeID);
    phazite::test::EnginePlayback playback;
    phazite::test::EnginePlayback::waitForFiles();
    song.run ("transport.playStop");
    playback.play (2.5);
    song.setParameter (latency, "samples", 0.0f);
    const auto after = playback.play (1.0);
    song.run ("transport.playStop");

    // From a tenth of a second on (the engine's own dip as its delay compensation changes), every 10 ms holds the tone.
    auto quietest = 1.0f;

    for (int from = 4800; from + 480 <= after.getNumSamples(); from += 480)
        quietest = std::min (quietest, after.getRMSLevel (0, from, 480));

    CAPTURE (quietest);
    CHECK (quietest > 0.03f);
}

TEST_CASE ("A slice of silence with a hit after it rests live as a render plays it: its repeats never reach the hit")
{
    // An eighth of silence repeated, climbing an octave, a short hit 0.4 s in, then silence: live it rests once quiet, so a
    // repeat that read on into the hit would play in the render alone.
    constexpr int slice = beat / 2;
    const auto sound =
        probe::join (probe::join (probe::makeSilence (slice * 8 / 5), probe::makeNoise (480, 5)), probe::makeSilence ((int) rate * 6));
    std::uint64_t liveBlocks = 0, renderBlocks = 0;
    const Run run { with ({ { "mode", 1.0f }, { "pitch", 12.0f } }), std::nullopt, 0 };
    const auto live = runThrough (sound, run, false, liveBlocks);
    const auto render = runThrough (sound, run, true, renderBlocks);
    CHECK (liveBlocks < renderBlocks);
    CHECK (probe::getLargestDifference (live, render) < 1.0e-6);
}

//==============================================================================
namespace
{
// Time on a track of its own song, open in a context of its own whose session plays it.
struct TimeSong
{
    TimeSong()
    {
        phazite::setSong (context, song.get());
        device = phazite::test::addOwnDevice (*song, phazite::getTrackIDs (*song)[0], Time::typeID);
        REQUIRE (device.isValid());
        phazite::getSession (context)->update();
        song->getHistory().clear();
    }

    ~TimeSong() { phazite::setSong (context, nullptr); }

    phazite::DeviceHandle getDevice() const { return phazite::makeDeviceHandle (*song, device); }
    float valueOf (const char* id) const { return phazite::getValueSetByHand (*song, phazite::ParameterRef { device, id }); }
    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::DeviceID device;
};

void tick()
{
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
}
} // namespace

TEST_CASE ("Time's editor shows each mode's own controls under its tab, Engage in its header beside them, in no part")
{
    TimeSong song;
    const auto device = song.getDevice();
    CHECK (dynamic_cast<phazite::ui::TimeEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    phazite::ui::TimeEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    phazite::test::checkChildrenApart (editor);
    REQUIRE (editor.getModeTabs() != nullptr);
    CHECK (editor.getNumLayouts() == 3);

    for (const auto& parameter : Time::info.parameters)
    {
        CAPTURE (std::string (parameter.id));
        auto* control = editor.findControlForTests (parameter.id);
        CHECK ((control != nullptr) == (parameter.id != devices::mixParameterID)); // the mode's are its tabs

        if (control != nullptr)
            CHECK (control->getTitle().isNotEmpty());
    }

    // Each mode's page shows its controls, and none of another mode's.
    const std::vector<std::vector<std::string_view>> own { { "loop", "speed", "smooth" },
                                                           { "slice", "every", "gate", "pitch", "smooth" },
                                                           { "stopSync", "stop", "start", "curve" } }; // the Note while synced

    for (int mode = 0; mode < 3; ++mode)
    {
        CAPTURE (mode);
        phazite::test::setValueAsControl (*song.song, phazite::ParameterRef { song.device, "mode" }, (float) mode);
        tick();
        REQUIRE (editor.getShownMode() == mode);
        CHECK (editor.getPicture().isShowing());
        CHECK (editor.getEngageButton().isShowing());
        REQUIRE (editor.getHeader() != nullptr);
        CHECK (editor.getHeader()->isParentOf (&editor.getEngageButton()));
        CHECK (editor.getEngageButton().getButtonText() == juce::String ("Engage"));
        CHECK (editor.getEngageButton().getWidth()
               >= phazite::ui::ParameterControls::getCellWidth (phazite::ui::ParameterControls::Size::large));
        CHECK_FALSE (editor.findControlForTests ("stopNote")->isShowing());

        // No part titled Engage, nor any other: the tabs name the mode, the controls' names what they are.
        auto& layout = editor.getLayout();

        for (int column = 0; column < layout.getNumColumns(); ++column)
            for (int part = 0; part < layout.getNumParts (column); ++part)
                CHECK (layout.getTitle (column, part).isEmpty());

        for (int other = 0; other < 3; ++other)
            for (const auto id : own[(size_t) other])
            {
                if (other != mode && std::find (own[(size_t) mode].begin(), own[(size_t) mode].end(), id) != own[(size_t) mode].end())
                    continue;

                CAPTURE (std::string (id));
                CHECK (editor.findControlForTests (id)->isShowing() == (other == mode));
            }
    }

    // A click on Engage turns it off, as one undo step, and on again.
    CHECK (editor.getEngageButton().getToggleState());
    phazite::test::Mouse mouse (editor.getEngageButton());
    mouse.click (editor.getEngageButton().getLocalBounds().getCentre());
    CHECK (juce::exactlyEqual (song.valueOf ("engage"), 0.0f));
    CHECK_FALSE (editor.getEngageButton().getToggleState());
    CHECK (song.describeUndo().contains ("Engage"));
    phazite::undo (*song.song);
    CHECK (juce::exactlyEqual (song.valueOf ("engage"), 1.0f));
}

TEST_CASE ("Time's picture moves two values with its dot as one undo step, in each mode")
{
    TimeSong song;
    phazite::ui::TimeEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& picture = editor.getPicture();
    const auto drag = [&] (juce::Point<int> by)
    {
        phazite::test::Mouse mouse (picture);
        const auto from = editor.getDotPosition().roundToInt();
        mouse.press (from);
        mouse.dragTo (from + by / 2);
        mouse.dragTo (from + by);
        mouse.release();
        mouse.pause();
    };

    // Half Speed: up for a faster Speed, sideways for Smooth.
    drag ({ picture.getWidth() / 5, -picture.getHeight() / 4 });
    CHECK (song.valueOf ("speed") > 1.5f);
    CHECK (song.valueOf ("smooth") > 0.3f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Smooth"));
    phazite::undo (*song.song);
    CHECK (juce::exactlyEqual (song.valueOf ("speed"), 1.0f));
    CHECK (song.valueOf ("smooth") == doctest::Approx (0.2f));

    // Stutter: left for a shorter Gate, up for the Pitch.
    phazite::test::setValueAsControl (*song.song, phazite::ParameterRef { song.device, "mode" }, 1.0f);
    tick();
    drag ({ -picture.getWidth() / 3, -picture.getHeight() / 4 });
    CHECK (song.valueOf ("gate") < 0.8f);
    CHECK (song.valueOf ("pitch") > 3.0f);

    // Tape Stop: right for a longer Stop, up for a Curve above 0.
    phazite::test::setValueAsControl (*song.song, phazite::ParameterRef { song.device, "mode" }, 2.0f);
    tick();
    drag ({ picture.getWidth() / 6, -picture.getHeight() / 5 });
    CHECK (song.valueOf ("stop") > 400.0f);
    CHECK (song.valueOf ("curve") > 0.1f);
}

TEST_CASE ("Time's picture says each value as its control shows it, with its unit, in each mode")
{
    TimeSong song;
    phazite::ui::TimeEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    // What a control shows of its value: a knob's text, a list's choice, or the lit button's text among a choice's buttons.
    const auto shown = [&editor] (const char* id)
    {
        auto* control = editor.findControlForTests (id);
        REQUIRE (control != nullptr);

        if (auto* knob = dynamic_cast<juce::Slider*> (control))
            return knob->getTextFromValue (knob->getValue());

        if (auto* buttons = dynamic_cast<phazite::ui::ChoiceButtons*> (control))
        {
            for (int i = 0; i < buttons->getNumButtons(); ++i)
                if (buttons->getButton (i).getToggleState())
                    return buttons->getButton (i).getButtonText();

            FAIL ("no button of " << id << " is lit");
        }

        auto* box = dynamic_cast<juce::ComboBox*> (control);
        REQUIRE (box != nullptr);
        return box->getText();
    };
    const auto set = [&song] (const char* id, float value)
    {
        phazite::test::setValueAsControl (*song.song, phazite::ParameterRef { song.device, id }, value);
        tick();
    };

    // Half Speed: Smooth in percent, as its knob says it.
    CHECK (shown ("smooth").endsWith ("%"));
    CHECK (editor.getReadouts().first == "Loop " + shown ("loop") + "  Speed " + shown ("speed"));
    CHECK (editor.getReadouts().second == "Smooth " + shown ("smooth"));

    // Stutter: the Gate in percent and the Pitch in semitones.
    set ("mode", 1.0f);
    set ("pitch", 5.0f);
    CHECK (shown ("gate").endsWith ("%"));
    CHECK (editor.getReadouts().first == "Slice " + shown ("slice") + "  Every " + shown ("every"));
    CHECK (editor.getReadouts().second == "Gate " + shown ("gate") + "  Pitch " + shown ("pitch"));

    // Tape Stop: the Stop in milliseconds, or its note value while Sync is on; the Start in milliseconds too.
    set ("mode", 2.0f);
    set ("stopSync", 0.0f);
    CHECK (shown ("stop").endsWith ("ms"));
    CHECK (editor.getReadouts().first == "Stop " + shown ("stop") + "  Curve " + shown ("curve"));
    CHECK (editor.getReadouts().second == "Start " + shown ("start"));
    set ("stopSync", 1.0f);
    CHECK (editor.getReadouts().first == "Stop " + shown ("stopNote") + "  Curve " + shown ("curve"));
}

TEST_CASE ("Time's picture marks where it is as it plays, and repaints only when that moves")
{
    TimeSong song;
    const auto device = song.getDevice();
    phazite::ui::TimeEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    // Not playing: no mark, and the ticker repaints nothing.
    tick();
    CHECK (editor.getShownProgress() < 0.0f);
    window.takeRepaintedArea();
    tick();
    tick();
    CHECK (window.takeRepaintedArea().isEmpty());

    // Played for a while, engaged: the mark, at its place in the loop; and a value changed elsewhere repaints the picture.
    auto* time = phazite::findProcessor<Time> (device);
    REQUIRE (time != nullptr);
    std::vector<float> values;

    for (const auto& parameter : Time::info.parameters)
        values.push_back (parameter.defaultValue);

    time->prepare (rate, 480);
    play (*time, 30000, 480, sine (110.0), [&] (int) { return values; }, { .playing = false });
    tick();
    CHECK (editor.getShownProgress() == doctest::Approx (30000.0 / 48000.0).epsilon (0.02));
    window.takeRepaintedArea();
    tick();
    CHECK (window.takeRepaintedArea().isEmpty());

    phazite::test::setValueAsControl (*song.song, phazite::ParameterRef { song.device, "speed" }, 3.0f);
    tick();
    CHECK (! window.takeRepaintedArea().isEmpty());
}

TEST_CASE ("Time's Sync swaps the Stop's time for its note value in one cell, and Undo swaps it back")
{
    TimeSong song;
    phazite::ui::TimeEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    phazite::test::setValueAsControl (*song.song, phazite::ParameterRef { song.device, "mode" }, 2.0f);
    tick();
    REQUIRE (editor.getShownMode() == 2);
    auto* stop = editor.findControlForTests ("stop");
    auto* note = editor.findControlForTests ("stopNote");
    auto* sync = dynamic_cast<juce::Button*> (editor.findControlForTests ("stopSync"));
    REQUIRE (stop != nullptr);
    REQUIRE (note != nullptr);
    REQUIRE (sync != nullptr);
    const auto boundsOf = [&editor] (const juce::Component& c) { return editor.getLocalArea (&c, c.getLocalBounds()); };

    // Off: the time. Sync clicked on, as one undo step: the note value in the same place, the time gone.
    CHECK (stop->isShowing());
    CHECK_FALSE (note->isShowing());
    const auto place = boundsOf (*stop);
    phazite::test::Mouse mouse (*sync);
    mouse.click (sync->getLocalBounds().getCentre());
    CHECK (juce::exactlyEqual (song.valueOf ("stopSync"), 1.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Sync"));
    tick();
    CHECK (note->isShowing());
    CHECK_FALSE (stop->isShowing());
    CHECK (boundsOf (*note) == place);
    CHECK (note->getTitle() == juce::String ("Note"));

    // Undo: the time again, in its place.
    phazite::undo (*song.song);
    tick();
    CHECK (juce::exactlyEqual (song.valueOf ("stopSync"), 0.0f));
    CHECK (stop->isShowing());
    CHECK_FALSE (note->isShowing());
    CHECK (boundsOf (*stop) == place);
}

TEST_CASE ("Time's Main shows whole in each mode at 552 by 260 and at 1192 by 398, its picture taking the width")
{
    phazite::ui::LookAndFeel lookAndFeel; // whose fonts set the names' widths
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    TimeSong song;
    phazite::ui::TimeEditor editor (song.getDevice());
    REQUIRE (editor.getMinimumHeightAtWidth (552) <= 260);
    phazite::test::TestWindow window (editor, 552, 260);
    const std::vector<std::vector<std::string_view>> own { { "loop", "speed", "smooth" },
                                                           { "slice", "every", "gate", "pitch", "smooth" },
                                                           { "stopSync", "stop", "start", "curve" } };

    for (int mode = 0; mode < 3; ++mode)
    {
        CAPTURE (mode);
        phazite::test::setValueAsControl (*song.song, phazite::ParameterRef { song.device, "mode" }, (float) mode);
        tick();
        auto pictureWidth = 0;

        for (const auto& [width, height] : { std::pair { 552, 260 }, std::pair { 1192, 398 } })
        {
            CAPTURE (width);
            editor.setSize (width, height);
            auto& layout = editor.getLayout();
            CHECK_FALSE (layout.usesPages());
            CHECK (editor.getMoreButton() == nullptr);

            for (int column = 0; column < layout.getNumColumns(); ++column)
                CHECK_FALSE (layout.usesTabs (column));

            for (auto* shown : { &editor.getPicture(), static_cast<juce::Component*> (&editor.getEngageButton()) })
            {
                CHECK (shown->isShowing());
                CHECK (editor.getLocalBounds().contains (editor.getLocalArea (shown, shown->getLocalBounds())));
            }

            for (const auto id : own[(size_t) mode])
            {
                CAPTURE (std::string (id));
                auto* control = editor.findControlForTests (id);
                REQUIRE (control != nullptr);
                CHECK (control->isShowing());
                CHECK (editor.getLocalBounds().contains (editor.getLocalArea (control, control->getLocalBounds())));
            }

            CHECK (phazite::test::findCutControls (editor).isEmpty());
            phazite::test::checkChildrenApart (editor);

            // Wider, the picture takes what is to spare.
            CHECK (editor.getPicture().getWidth() > pictureWidth);
            pictureWidth = editor.getPicture().getWidth();
        }

        CHECK (pictureWidth > 1192 / 2);
        editor.setSize (552, 260);
    }
}
