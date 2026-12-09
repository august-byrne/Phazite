// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's compressor (src/devices/dynamics/Compressor.h): compressing, its drawn curve as it plays, down and up, its attack
// and release times, input and makeup gains, stereo link, cuts, meters and characters, keyed by a sidechain, its look-ahead,
// automatic makeup and hold; ducking, under its key or its own sound, its threshold and depth, its attack in a straight line,
// its hold from the hit and while the key stays loud, its release and its curve, a new hit during the release, its key's cuts
// and Listen, and its meters; and shaping transients, each hit's attack and what follows it, whatever the level.
#include "DspProbe.h"
#include "TestHelpers.h"
#include "devices/dsp/Math.h"
#include "devices/dynamics/Compressor.h"
#include "engine/nodes/DeviceRunner.h"
#include "model/devices/internal/Parameters.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <functional>
#include <map>
#include <type_traits>
#include <vector>

namespace
{
namespace devices = phazite::devices;
using devices::Compressor;
namespace curves = devices::curves;
constexpr double testRate = 48000.0;
constexpr int testBlockSize = 256;

std::vector<float> getDefaults()
{
    std::vector<float> values;

    for (const auto& parameter : Compressor::info.parameters)
        values.push_back (parameter.defaultValue);

    return values;
}

// A curve's points into the parameters' values, the last one repeated in the places they leave.
void setCurve (std::vector<float>& values, const std::vector<curves::Point>& points)
{
    values[Compressor::points] = (float) points.size();

    for (int point = 0; point < curves::maxPoints; ++point)
        for (int field = 0; field < curves::pointFields; ++field)
            values[(size_t) (Compressor::points + curves::getPointParameter (point, (curves::PointField) field))] =
                points[(size_t) std::min (point, (int) points.size() - 1)][(size_t) field];
}

// How many decibels louder its curve puts out a level (below 0, quieter), once settled.
float getCurveGain (const std::vector<float>& values, float decibels)
{
    const auto out = curves::fromAxis (curves::getAt (Compressor::getCurve (values), curves::axisForDecibels (decibels)));
    return 20.0f * std::log10 (out) - decibels;
}

// Settings that make its timing easy to read: level in, level out, up to -26 dB, then a hard corner to a point at -6 dB in,
// which comes out 15 dB down; a quick attack and makeup at 0 dB.
std::vector<float> getTestValues()
{
    auto values = getDefaults();
    setCurve (values,
              { curves::makePoint (0.0f, 0.0f), curves::makePoint (curves::axisForDecibels (-26.0f), curves::axisForDecibels (-26.0f)),
                curves::makePoint (curves::axisForDecibels (-6.0f), curves::axisForDecibels (-21.0f)),
                curves::makePoint (1.0f, curves::axisForDecibels (-16.5f)) });
    values[Compressor::attack] = 1.0f;
    values[Compressor::release] = 50.0f;
    return values;
}

float toGain (float decibels)
{
    return std::pow (10.0f, decibels / 20.0f);
}

// A steady level for the detector: the highest frequency there is, which its low cut lets through whole.
float steady (int time, float decibels)
{
    return time % 2 == 0 ? toGain (decibels) : -toGain (decibels);
}

// Plays the compressor in blocks and returns what comes out of each channel: input (time in samples, channel) gives
// the sound and, when given, sidechain gives the sidechain's. What comes out is lined up with what went in: the compressor
// plays as many samples more as its latency (an even number of them, so that steady()'s wave goes on unbroken into the next
// call), and as many as the latency are left out at the start, so that a sample out is the one that went in at its time (and
// the next call's start with its own).
template <typename Input, typename Sidechain = std::nullptr_t>
std::array<std::vector<float>, 2> play (Compressor& compressor, const std::vector<float>& values, int numSamples, Input input,
                                        [[maybe_unused]] Sidechain sidechain = nullptr)
{
    juce::AudioBuffer<float> buffer (2, testBlockSize), side (2, testBlockSize);
    std::array<std::vector<float>, 2> played;
    const auto latency = compressor.getLatencySamples(), wanted = numSamples;
    numSamples += latency + latency % 2;

    for (int done = 0; done < numSamples; done += testBlockSize)
    {
        const auto length = std::min (testBlockSize, numSamples - done);

        for (int channel = 0; channel < 2; ++channel)
        {
            for (int i = 0; i < length; ++i)
            {
                buffer.setSample (channel, i, input (done + i, channel));

                if constexpr (! std::is_null_pointer_v<Sidechain>)
                    side.setSample (channel, i, sidechain (done + i, channel));
            }
        }

        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        [[maybe_unused]] const float* sides[] = { side.getReadPointer (0), side.getReadPointer (1) };
        devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = 2;
        block.numSamples = length;
        block.parameters = values;

        if constexpr (! std::is_null_pointer_v<Sidechain>)
        {
            block.sidechain = sides;
            block.numSidechainChannels = 2;
        }

        compressor.process (block);

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < length; ++i)
                played[(size_t) channel].push_back (buffer.getSample (channel, i));
    }

    for (auto& channel : played)
    {
        channel.erase (channel.begin(), channel.begin() + latency);
        channel.resize ((size_t) wanted);
    }

    return played;
}

// A tone's level in a stretch of a sound, as an amplitude: the sine at its frequency that fits the stretch best.
double getToneLevel (const std::vector<float>& sound, size_t from, size_t to, double hertz, double rate)
{
    auto re = 0.0, im = 0.0;

    for (auto i = from; i < to; ++i)
    {
        const auto angle = juce::MathConstants<double>::twoPi * hertz * (double) i / rate;
        re += sound[i] * std::cos (angle);
        im += sound[i] * std::sin (angle);
    }

    return 2.0 * std::sqrt (re * re + im * im) / (double) (to - from);
}

// The gain at a time, in decibels, for a steady input at a level.
float gainAt (const std::vector<float>& played, int time, float inputDecibels)
{
    return 20.0f * std::log10 (std::abs (played[(size_t) time]) / toGain (inputDecibels));
}

// Ducking, set so that its timing is easy to read: from -30 dB, 15 dB down, gripping in 2 ms (96 samples), held no longer
// than the key, and back in a straight line over 40 ms (1920 samples).
std::vector<float> getDuckValues()
{
    auto values = getDefaults();
    values[Compressor::mode] = (float) Compressor::Mode::duck;
    values[Compressor::threshold] = -30.0f;
    values[Compressor::depth] = 15.0f;
    values[Compressor::attack] = 2.0f;
    values[Compressor::hold] = 0.0f;
    values[Compressor::release] = 40.0f;
    values[Compressor::releaseCurve] = 0.0f;
    return values;
}

constexpr int duckAttackSamples = 96, duckReleaseSamples = 1920;
constexpr float duckSound = -20.0f; // the sound it ducks, steady

// How far it turned the sound down at each time, in decibels (0 or more), for the steady sound at duckSound.
std::vector<float> getDucked (const std::vector<float>& played)
{
    std::vector<float> ducked;

    for (size_t time = 0; time < played.size(); ++time)
        ducked.push_back (-gainAt (played, (int) time, duckSound));

    return ducked;
}

// Ducks the steady sound under a key, which is loud (-6 dB) where it says so: what it turned the sound down by, sample by
// sample.
template <typename Loud>
std::vector<float> duckUnder (const std::vector<float>& values, int numSamples, Loud loud)
{
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);
    const auto played = play (
        compressor, values, numSamples, [] (int t, int) { return steady (t, duckSound); },
        [loud] (int t, int) { return loud (t) ? steady (t, -6.0f) : 0.0f; });
    return getDucked (played[0]);
}

// The first time from a time on when the reduction is under a level.
int findUnder (const std::vector<float>& ducked, int from, float decibels)
{
    for (auto time = from; time < (int) ducked.size(); ++time)
        if (ducked[(size_t) time] < decibels)
            return time;

    return -1;
}
} // namespace

TEST_CASE ("The compressor's description holds together: its mode first, its curve's points after its knobs, at first 4:1 over -18 dB")
{
    REQUIRE (devices::isValid (Compressor::info));
    CHECK (Compressor::info.parameters.size() == (size_t) Compressor::mix + 1);
    CHECK (devices::findParameter (Compressor::info, "mode") == 0);                          // first: what it does, compress or duck
    CHECK (devices::findParameter (Compressor::info, "character") == 1);                     // then what kind of compressor it is
    CHECK (devices::findParameter (Compressor::info, "inputGain") == Compressor::inputGain); // then as the sound goes
    CHECK (devices::findParameter (Compressor::info, "threshold") == Compressor::threshold); // Duck's, which the curve isn't
    CHECK (devices::findParameter (Compressor::info, "depth") == Compressor::depth);
    CHECK (devices::findParameter (Compressor::info, "hold") == Compressor::hold);
    CHECK (devices::findParameter (Compressor::info, "releaseCurve") == Compressor::releaseCurve);
    CHECK (devices::findParameter (Compressor::info, "drive") == Compressor::drive);
    CHECK (devices::findParameter (Compressor::info, "keyLowCut") == Compressor::keyLowCut);
    CHECK (devices::findParameter (Compressor::info, "keyHighCut") == Compressor::keyHighCut);
    CHECK (devices::findParameter (Compressor::info, "points") == Compressor::points);
    CHECK (devices::findParameter (Compressor::info, "point8Type")
           == Compressor::points + curves::getPointParameter (curves::maxPoints - 1, curves::pointType));
    CHECK (devices::findParameter (Compressor::info, "mix") == Compressor::mix); // which its thin plug-in applies

    // Its modes, saved by their names, Compress at first; and Duck's settings at first: from -24 dB, 12 dB down, held no
    // longer than the key, back in a straight line.
    const auto& mode = Compressor::info.parameters[(size_t) Compressor::mode];
    CHECK (mode.unit == devices::Unit::choice);
    CHECK (devices::getChoiceName (mode, 0) == "Compress");
    CHECK (devices::getChoiceName (mode, 1) == "Duck");
    CHECK (devices::getChoiceName (mode, 2) == "Transient");
    CHECK (Compressor::getMode (mode.defaultValue) == Compressor::Mode::compress);
    CHECK (Compressor::getMode (1.0f) == Compressor::Mode::duck);
    CHECK (Compressor::getMode (2.0f) == Compressor::Mode::transient);
    const auto values = getDefaults();
    CHECK (values[Compressor::threshold] == doctest::Approx (-24.0f));
    CHECK (values[Compressor::depth] == doctest::Approx (12.0f));
    CHECK (values[Compressor::hold] == doctest::Approx (0.0f));
    CHECK (values[Compressor::releaseCurve] == doctest::Approx (0.0f));

    // Compress's Look-Ahead, Hold and Auto Makeup, and Transient's Punch, Sustain and Speed: none of them doing anything at
    // first.
    for (const auto& [id, low, high, start] : { std::tuple ("threshold", -60.0f, 0.0f, -24.0f), std::tuple ("depth", 0.0f, 60.0f, 12.0f),
                                                std::tuple ("hold", 0.0f, 1000.0f, 0.0f), std::tuple ("releaseCurve", -1.0f, 1.0f, 0.0f),
                                                std::tuple ("lookahead", 0.0f, 10.0f, 0.0f), std::tuple ("levelHold", 0.0f, 500.0f, 0.0f),
                                                std::tuple ("autoMakeup", 0.0f, 1.0f, 0.0f), std::tuple ("punch", -1.0f, 1.0f, 0.0f),
                                                std::tuple ("sustain", -1.0f, 1.0f, 0.0f), std::tuple ("speed", 1.0f, 50.0f, 10.0f) })
    {
        CAPTURE (id);
        const auto& parameter = Compressor::info.parameters[(size_t) devices::findParameter (Compressor::info, id)];
        CHECK (parameter.minimum == doctest::Approx (low));
        CHECK (parameter.maximum == doctest::Approx (high));
        CHECK (parameter.defaultValue == doctest::Approx (start));
    }

    CHECK (Compressor::info.parameters[(size_t) Compressor::autoMakeup].unit == devices::Unit::toggle);

    // At first, as a compressor with a threshold at -18 dB and a ratio of 4:1 would be set.
    const auto expected = curves::makeCompression (-18.0f, 4.0f);
    REQUIRE (values[Compressor::points] == doctest::Approx ((float) expected.size()));

    for (int point = 0; point < curves::maxPoints; ++point)
    {
        CAPTURE (point);

        for (int field = 0; field < curves::pointFields; ++field)
            CHECK (values[(size_t) (Compressor::points + curves::getPointParameter (point, (curves::PointField) field))]
                   == doctest::Approx (expected[(size_t) std::min (point, (int) expected.size() - 1)][(size_t) field]).epsilon (1.0e-5));
    }
}

TEST_CASE ("The compressor turns each level as its curve says once settled: down, up, or not at all")
{
    // Downward: 4:1 over -18 dB, 18 dB over coming out 4.5 dB over at 0 dB, and 4:1 all along its straight line.
    auto values = getDefaults();
    CHECK (getCurveGain (values, -30.0f) == doctest::Approx (0.0f).epsilon (1.0e-4));
    CHECK (getCurveGain (values, 0.0f) == doctest::Approx (-13.5f).epsilon (0.001));
    CHECK (getCurveGain (values, -9.0f) == doctest::Approx (-6.75f).epsilon (0.001));

    // Each shape as it plays, once settled, at levels around it: what its curve says, to a twentieth of a decibel (its table
    // of gains is a little off the curve between its entries).
    for (const auto* name : { "compress4To1", "lift30", "expand24", "limitAt0" })
    {
        CAPTURE (name);
        REQUIRE (curves::findShape (name) != nullptr);
        values = getTestValues();
        setCurve (values, curves::findShape (name)->points);

        for (const auto level : { -45.0f, -35.0f, -26.0f, -12.0f, -3.0f, 3.0f })
        {
            CAPTURE (level);
            Compressor compressor;
            compressor.prepare (testRate, testBlockSize);
            const auto played = play (compressor, values, 24000, [level] (int t, int) { return steady (t, level); });

            // (Where the curve is silent, the gain as far down as its table goes.)
            for (const auto& channel : played)
                CHECK (std::isinf (getCurveGain (values, level))
                           ? gainAt (channel, 23999, level) < -100.0f
                           : std::abs (gainAt (channel, 23999, level) - getCurveGain (values, level)) < 0.05f);
        }
    }

    // Upward: a quiet level comes out louder, and the meters say how far up.
    values = getTestValues();
    setCurve (values, curves::findShape ("lift30")->points);
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);
    play (compressor, values, 24000, [] (int t, int) { return steady (t, -45.0f); });
    CHECK (getCurveGain (values, -45.0f) > 3.0f);
    CHECK (compressor.getBoostMeter().take() == doctest::Approx (getCurveGain (values, -45.0f)).epsilon (0.01));
    CHECK (compressor.getReductionMeter().take() == doctest::Approx (0.0f));

    // A gate: under it, silence, or nearly.
    setCurve (values, curves::findShape ("gate30")->points);
    Compressor gate;
    gate.prepare (testRate, testBlockSize);
    const auto played = play (gate, values, 24000, [] (int t, int) { return steady (t, -36.0f); });
    CHECK (gainAt (played[0], 23999, -36.0f) < -60.0f);
}

TEST_CASE ("The compressor's attack and release take their times")
{
    auto values = getTestValues();
    values[Compressor::attack] = 10.0f;
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);

    // From silence to 20 dB over where its curve starts, which settles 15 dB down: after the attack time it has gone 63 % of the
    // way, as an analog compressor's time constant does.
    const auto onset = 4800;
    auto played = play (compressor, values, onset + 9600, [] (int t, int) { return t < onset ? 0.0f : steady (t, -6.0f); });
    const auto attackSamples = (int) (0.010 * testRate);
    CHECK (gainAt (played[0], onset + attackSamples - 1, -6.0f) == doctest::Approx (-15.0f * (1.0f - std::exp (-1.0f))).epsilon (0.01));
    CHECK (gainAt (played[0], onset + 9599, -6.0f) == doctest::Approx (-15.0f).epsilon (0.001));

    // Down to 20 dB under where its curve starts, which isn't turned down: after the release time 37 % of the reduction is left.
    played = play (compressor, values, 4800, [] (int t, int) { return steady (t, -46.0f); });
    const auto releaseSamples = (int) (0.050 * testRate);
    CHECK (gainAt (played[0], releaseSamples - 1, -46.0f) == doctest::Approx (-15.0f * std::exp (-1.0f)).epsilon (0.01));

    // reset() lets go of what it was doing.
    play (compressor, values, 4800, [] (int t, int) { return steady (t, -6.0f); });
    compressor.reset();
    played = play (compressor, values, 1, [] (int t, int) { return steady (t, -46.0f); });
    CHECK (std::abs (gainAt (played[0], 0, -46.0f)) < 0.01f);
}

TEST_CASE ("The compressor's makeup gain moves smoothly")
{
    auto values = getTestValues();
    values[Compressor::makeup] = 6.0f;
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);

    // A new compressor starts at its makeup gain, and stays there under where its curve starts.
    auto played = play (compressor, values, 4800, [] (int t, int) { return steady (t, -46.0f); });
    CHECK (gainAt (played[0], 0, -46.0f) == doctest::Approx (6.0f).epsilon (0.001));
    CHECK (gainAt (played[0], 4799, -46.0f) == doctest::Approx (6.0f).epsilon (0.001));

    // A change glides rather than jumps.
    values[Compressor::makeup] = 12.0f;
    played = play (compressor, values, 9600, [] (int t, int) { return steady (t, -46.0f); });
    CHECK (gainAt (played[0], 0, -46.0f) < 6.1f);
    CHECK (gainAt (played[0], 9599, -46.0f) == doctest::Approx (12.0f).epsilon (0.001));
}

TEST_CASE ("The compressor's input gain drives the sound into it and into its detector, but not a key it hears")
{
    // 10 dB under where its curve starts: untouched at 0 dB in; 16 dB more goes 6 dB over, which it turns down.
    auto values = getTestValues();
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);
    auto played = play (compressor, values, 12000, [] (int t, int) { return steady (t, -36.0f); });
    CHECK (std::abs (gainAt (played[0], 11999, -36.0f)) < 0.001f);

    values[Compressor::inputGain] = 16.0f;
    played = play (compressor, values, 24000, [] (int t, int) { return steady (t, -36.0f); });
    CHECK (gainAt (played[0], 0, -36.0f) < 1.0f); // it glides there, as the makeup does
    CHECK (getCurveGain (values, -20.0f) < -1.0f);
    CHECK (gainAt (played[0], 23999, -36.0f) == doctest::Approx (16.0f + getCurveGain (values, -20.0f)).epsilon (0.003));

    // Keyed, it hears the key as it comes, whatever the input gain: a sound 10 dB over where its curve starts, with 16 dB of
    // input gain, under a silent key, is turned up by the input gain alone; under a loud key, down by what the curve gives the
    // key's level.
    Compressor keyed;
    keyed.prepare (testRate, testBlockSize);
    const auto sound = [] (int t, int) { return steady (t, -36.0f); };
    played = play (keyed, values, 24000, sound, [] (int, int) { return 0.0f; });
    CHECK (gainAt (played[0], 23999, -36.0f) == doctest::Approx (16.0f).epsilon (0.001));
    played = play (keyed, values, 24000, sound, [] (int t, int) { return steady (t, -6.0f); });
    CHECK (gainAt (played[0], 23999, -36.0f) == doctest::Approx (16.0f + getCurveGain (values, -6.0f)).epsilon (0.003));
}

TEST_CASE ("The compressor turns both channels alike, compressing and ducking; ducking, it hears its key when one feeds it")
{
    SUBCASE ("Ducking: a quiet sound turned down by a loud key, both sides alike")
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        const auto played = play (
            compressor, getDuckValues(), 12000, [] (int t, int) { return steady (t, -46.0f); },
            [] (int t, int) { return steady (t, -6.0f); });

        for (const auto& channel : played)
            CHECK (gainAt (channel, 11999, -46.0f) == doctest::Approx (-15.0f).epsilon (0.001));
    }

    SUBCASE ("Ducking: a loud sound with a silent key isn't turned down")
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        const auto played =
            play (compressor, getDuckValues(), 12000, [] (int t, int) { return steady (t, -6.0f); }, [] (int, int) { return 0.0f; });
        CHECK (std::abs (gainAt (played[0], 11999, -6.0f)) < 0.001f);
    }

    SUBCASE ("Ducking without a key: a loud sound turned down under itself")
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        const auto played = play (compressor, getDuckValues(), 12000, [] (int t, int) { return steady (t, -6.0f); });
        CHECK (gainAt (played[0], 11999, -6.0f) == doctest::Approx (-15.0f).epsilon (0.001));
    }

    SUBCASE ("Compressing, loud on the left only: both sides go down alike")
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        const auto played =
            play (compressor, getTestValues(), 12000, [] (int t, int side) { return steady (t, side == 0 ? -6.0f : -46.0f); });
        CHECK (gainAt (played[0], 11999, -6.0f) == doctest::Approx (-15.0f).epsilon (0.001));
        CHECK (gainAt (played[1], 11999, -46.0f) == doctest::Approx (-15.0f).epsilon (0.001));
    }

    SUBCASE ("Ducking, loud on the left only: both sides go down alike")
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        const auto played = play (
            compressor, getDuckValues(), 12000, [] (int t, int) { return steady (t, duckSound); },
            [] (int t, int side) { return side == 0 ? steady (t, -6.0f) : 0.0f; });
        CHECK (gainAt (played[0], 11999, duckSound) == doctest::Approx (-15.0f).epsilon (0.001));
        CHECK (gainAt (played[1], 11999, duckSound) == doctest::Approx (-15.0f).epsilon (0.001));
    }
}

TEST_CASE ("The compressor's key low cut keeps bass from pushing it, and its meters show what it did")
{
    auto values = getTestValues();
    const auto bass = [] (int t, int) { return (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 30.0 * t / testRate)); };

    // The most it turned a 30 Hz sine down by, over its last half second.
    const auto mostReduction = [&] (float lowCut)
    {
        values[Compressor::keyLowCut] = lowCut;
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        play (compressor, values, 24000, bass);
        compressor.getReductionMeter().take();
        play (compressor, values, 24000, bass);
        return compressor.getReductionMeter().take();
    };

    CHECK (mostReduction (20.0f) > 10.0f);
    CHECK (mostReduction (300.0f) < 0.1f);

    // Compressing, the high cut shapes what it hears too: a bass heard through a 100 Hz high cut is turned down as far, and
    // hats at 8 kHz through it barely.
    values[Compressor::keyHighCut] = 100.0f;
    CHECK (mostReduction (20.0f) > 10.0f);
    const auto hats = [] (int t, int) { return (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 8000.0 * t / testRate)); };
    const auto hatsReduction = [&]
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        play (compressor, values, 24000, hats);
        compressor.getReductionMeter().take();
        play (compressor, values, 24000, hats);
        return compressor.getReductionMeter().take();
    };
    CHECK (hatsReduction() < 0.5f);
    values[Compressor::keyHighCut] = 20000.0f;
    CHECK (hatsReduction() > 10.0f);

    // The meters: how loud the detector heard it and how far it went down, until taken. (Their first readings hold the
    // low cut's overshoot as the sound starts.)
    values = getTestValues();
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);
    play (compressor, values, 12000, [] (int t, int) { return steady (t, -6.0f); });
    CHECK (compressor.getLevelMeter().take() > -6.1f);
    compressor.getReductionMeter().take();
    play (compressor, values, 4800, [] (int t, int) { return steady (t, -6.0f); });
    CHECK (compressor.getLevelMeter().take() == doctest::Approx (-6.0f).epsilon (0.001));
    CHECK (compressor.getReductionMeter().take() == doctest::Approx (15.0f).epsilon (0.001));
    CHECK (compressor.getLevelMeter().take() == doctest::Approx (-120.0f));
    CHECK (compressor.getReductionMeter().take() == doctest::Approx (0.0f));
}

TEST_CASE ("Ducking, the compressor's key high cut lets a kick duck the sound, and not hats on the same track")
{
    // A key of two parts: a 50 Hz kick for the first half second, then 8 kHz hats as loud.
    auto values = getDuckValues();
    const auto key = [] (int t, int)
    {
        const auto hertz = t < 24000 ? 50.0 : 8000.0;
        return (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * hertz * t / testRate));
    };

    const auto reductions = [&] (float highCut)
    {
        values[Compressor::keyHighCut] = highCut;
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        play (compressor, values, 24000, [] (int t, int) { return steady (t, -30.0f); }, key);
        const auto kick = compressor.getReductionMeter().take();
        play (
            compressor, values, 24000, [] (int t, int) { return steady (t, -30.0f); },
            [&key] (int t, int c) { return key (t + 24000, c); });
        compressor.getReductionMeter().take(); // the kick's release
        play (
            compressor, values, 24000, [] (int t, int) { return steady (t, -30.0f); },
            [&key] (int t, int c) { return key (t + 24000, c); });
        return std::pair { kick, compressor.getReductionMeter().take() };
    };

    // Off at first: both duck it. At 150 Hz, the kick does and the hats don't.
    const auto [kickOff, hatsOff] = reductions (20000.0f);
    CHECK (kickOff > 6.0f);
    CHECK (hatsOff > 6.0f);
    const auto [kickCut, hatsCut] = reductions (150.0f);
    CHECK (kickCut > 6.0f);
    CHECK (hatsCut < 1.0f);
}

TEST_CASE ("Ducking, the compressor plays its key while its editor listens, through its cuts, and stops half a second after it last asks")
{
    auto values = getDuckValues();
    values[Compressor::keyLowCut] = 300.0f;
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);
    CHECK_FALSE (compressor.overridesMix());

    // The sound is a tone; the key is a 1 kHz sine with a 30 Hz rumble, which the low cut takes away.
    const auto sound = [] (int t, int) { return steady (t, -30.0f); };
    const auto key = [] (int t, int)
    {
        const auto at = juce::MathConstants<double>::twoPi * t / testRate;
        return (float) (0.25 * std::sin (1000.0 * at) + 0.5 * std::sin (30.0 * at));
    };

    phazite::test::HeldClock clock; // which moves only as the test says, however long the blocks take to play
    compressor.listenToKey();
    CHECK (compressor.isPlayingKey());
    const auto heard = play (compressor, values, 4800, sound, key);
    CHECK (compressor.overridesMix());
    auto loudest = 0.0f;

    for (int i = 2400; i < 4800; ++i)
        loudest = std::max (loudest, std::abs (heard[0][(size_t) i]));

    CHECK (loudest == doctest::Approx (0.25f).epsilon (0.1)); // the 1 kHz sine, and not the rumble

    // Half a second on by the clock, unless asked again, it stops, whether it played meanwhile or not, and not before; and
    // fades back to the sound.
    clock.advance (499.0);
    CHECK (compressor.isPlayingKey());
    clock.advance (2.0);
    CHECK_FALSE (compressor.isPlayingKey());
    play (compressor, values, 4800, sound, key);
    CHECK_FALSE (compressor.overridesMix());
}

TEST_CASE ("The compressor's characters hear differently: VCA the average, Opto letting go slowly, and each settles on the curve")
{
    // How far each turns down: a millisecond's burst 10 dB over where the curve starts every 1000 samples.
    const auto reductionOf = [] (Compressor::Character character, auto input, int numSamples)
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        auto values = getTestValues();
        values[Compressor::character] = (float) character;
        play (compressor, values, numSamples, input);
        return compressor.getReductionMeter().take();
    };

    const auto clicks = [] (int time, int) { return time % 1000 < 48 ? steady (time, -16.0f) : 0.0f; };
    const auto clean = reductionOf (Compressor::Character::clean, clicks, 10000);
    const auto vca = reductionOf (Compressor::Character::vca, clicks, 10000);
    CHECK (clean > 1.0f);
    CHECK (vca < 0.5f * clean); // a burst is short: its average is lower than its peaks

    // Each hears what comes in, so that once settled each follows the curve, whatever its character: a steady sine (whose
    // average an RMS ear hears as loud as its peaks) 20 dB over where the curve starts settles 15 dB down.
    const auto sine = [] (int time, int)
    { return toGain (-6.0f) * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * time / testRate); };

    for (const auto character : { Compressor::Character::clean, Compressor::Character::vca, Compressor::Character::fet,
                                  Compressor::Character::opto, Compressor::Character::tube })
    {
        CAPTURE ((int) character);
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        auto values = getTestValues();
        values[Compressor::character] = (float) character;
        values[Compressor::release] = 500.0f; // so that a peak ear's reduction barely ripples between the sine's peaks
        play (compressor, values, 48000, sine);
        compressor.getReductionMeter().take();
        play (compressor, values, 4800, sine);
        CHECK (compressor.getReductionMeter().take() == doctest::Approx (15.0f).epsilon (0.02));
    }

    // Opto lets go at the release set for the first half of the way, then slower: half a second after a loud part, it is
    // still further down than Clean.
    const auto releaseAfter = [] (Compressor::Character character)
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        auto values = getTestValues();
        values[Compressor::character] = (float) character;
        play (compressor, values, 24000, [] (int time, int) { return steady (time, -6.0f); });
        const auto played = play (compressor, values, 24000, [] (int time, int) { return steady (time, -40.0f); });
        return -gainAt (played[0], 23999, -40.0f);
    };

    CHECK (releaseAfter (Compressor::Character::clean) == doctest::Approx (0.0f).epsilon (0.05)); // 10 release times later
    CHECK (releaseAfter (Compressor::Character::opto) > 0.5f);
}

TEST_CASE ("FET and Tube colour the sound the further they turn it down, FET with odd harmonics and Tube with even ones")
{
    // A 200 Hz sine at a level through each, limited at 0 dB with no drive set: its loudest and quietest samples, once settled.
    const auto peaksOf = [] (Compressor::Character character, float decibels)
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        auto values = getTestValues();
        values[Compressor::character] = (float) character;
        values[Compressor::release] = 500.0f;
        setCurve (values, curves::findShape ("limitAt0")->points);
        const auto sine = [decibels] (int time, int)
        { return toGain (decibels) * (float) std::sin (juce::MathConstants<double>::twoPi * 200.0 * time / testRate); };
        auto played = play (compressor, values, 48000, sine)[0];
        played.erase (played.begin(), played.begin() + 36000);
        const auto [lowest, highest] = std::minmax_element (played.begin(), played.end());
        return std::pair { *lowest, *highest };
    };

    // Turned 12 dB down: Clean's sine as it was, only quieter; FET's flattened alike both ways; Tube's lopsided.
    const auto [cleanLow, cleanHigh] = peaksOf (Compressor::Character::clean, 12.0f);
    CHECK (-cleanLow == doctest::Approx (cleanHigh).epsilon (0.01));
    const auto [fetLow, fetHigh] = peaksOf (Compressor::Character::fet, 12.0f);
    CHECK (fetHigh < 0.97f * cleanHigh);
    CHECK (-fetLow == doctest::Approx (fetHigh).epsilon (0.01));
    const auto [tubeLow, tubeHigh] = peaksOf (Compressor::Character::tube, 12.0f);
    CHECK (std::abs (-tubeLow - tubeHigh) > 0.02f * tubeHigh);

    // Not turned down, none of them colours it.
    const auto [quietLow, quietHigh] = peaksOf (Compressor::Character::fet, -36.0f);
    const auto [quietCleanLow, quietCleanHigh] = peaksOf (Compressor::Character::clean, -36.0f);
    CHECK (quietHigh == doctest::Approx (quietCleanHigh).epsilon (0.001));
}

TEST_CASE ("The compressor's drive saturates what it puts out in its character's colour, and leaves quiet sound be")
{
    // A sine at a level, through a compressor that turns nothing down (a straight curve), driven all the way.
    const auto drive = [] (Compressor::Character character, float decibels)
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        auto values = getDefaults();
        values[Compressor::character] = (float) character;
        setCurve (values, curves::findShape ("noCompression")->points);
        values[Compressor::drive] = 1.0f;
        const auto sine = [decibels] (int time, int)
        { return toGain (decibels) * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 200.0 * time / testRate); };
        auto played = play (compressor, values, 24000, sine)[0];
        played.erase (played.begin(), played.begin() + 12000); // after the DC blocker settles
        const auto [lowest, highest] = std::minmax_element (played.begin(), played.end());
        return std::pair { *lowest, *highest };
    };

    // Quiet, it passes nearly as it came: the curve is straight there and drive takes back its own gain.
    const auto [quietLow, quietHigh] = drive (Compressor::Character::clean, -40.0f);
    CHECK (quietHigh == doctest::Approx (toGain (-40.0f)).epsilon (0.02));

    // Loud, its peaks round off: lower than they came in, the same both ways for FET's odd harmonics...
    const auto [fetLow, fetHigh] = drive (Compressor::Character::fet, -3.0f);
    CHECK (fetHigh < 0.9f * toGain (-3.0f));
    CHECK (-fetLow == doctest::Approx (fetHigh).epsilon (0.02));

    // ...and lopsided for a tube's even ones, driven less hard, where they show most.
    const auto [tubeLow, tubeHigh] = drive (Compressor::Character::tube, -20.0f);
    CHECK (std::abs (-tubeLow - tubeHigh) > 0.1f * tubeHigh);
}

TEST_CASE ("A curve made as a threshold, a ratio and a knee set it follows them: exactly but in its knee, its lines straight")
{
    struct Setting
    {
        float threshold, ratio, knee;
    };

    // A straight line on the curve's axes is a ratio: exact at its points and along its straight lines, at any threshold, a
    // ratio under 1 (upward) going along the top once it reaches it; its knee's line, bent, within a tenth of a decibel of
    // the knee (0.07 dB at most for these).
    constexpr float kneeWithin = 0.1f;

    for (const auto& setting : { Setting { -18.0f, 4.0f, 0.0f }, Setting { -14.0f, 2.0f, 12.0f }, Setting { -24.0f, 10.0f, 6.0f },
                                 Setting { -20.0f, 3.0f, 10.0f }, Setting { -30.0f, 8.0f, 0.0f }, Setting { -36.0f, 4.0f, 0.0f },
                                 Setting { -54.0f, 20.0f, 0.0f }, Setting { -30.0f, 0.5f, 0.0f } })
    {
        CAPTURE (setting.threshold);
        CAPTURE (setting.ratio);
        CAPTURE (setting.knee);
        auto values = getDefaults();
        const auto points = curves::makeCompression (setting.threshold, setting.ratio, setting.knee);
        setCurve (values, points);
        const auto slope = 1.0f - 1.0f / setting.ratio;

        for (size_t i = 1; i < points.size(); ++i)
            if (setting.knee <= 0.0f || i != 2)
                CHECK (points[i][curves::pointTension] == 0.0f);

        for (auto in = curves::bottomDecibels + 0.25f; in <= curves::topDecibels; in += 0.25f)
        {
            CAPTURE (in);
            const auto over = in - setting.threshold;
            const auto inKnee = 2.0f * over > -setting.knee && 2.0f * over < setting.knee;
            const auto out =
                std::min (curves::topDecibels,
                          2.0f * over <= -setting.knee
                              ? in
                              : (inKnee ? in - slope * (over + 0.5f * setting.knee) * (over + 0.5f * setting.knee) / (2.0f * setting.knee)
                                        : in - slope * over));
            const auto off =
                std::abs (curves::decibelsForAxis (curves::getAt (Compressor::getCurve (values), curves::axisForDecibels (in))) - out);
            CHECK (off < (inKnee ? kneeWithin : 0.001f));
        }
    }
}

//==============================================================================
TEST_CASE ("Ducking, the compressor turns the sound down by its depth once its key is 6 dB over its threshold, less the less it is over")
{
    // Under a steady key at each level, once settled: nothing under the threshold, the whole depth 6 dB over it and more, and
    // a straight share between (to a twentieth of a decibel: the key's low cut passes it a hair louder). Its meters: the key's
    // level, and how far down.
    for (const auto& [key, expected] : { std::pair (-40.0f, 0.0f), std::pair (-31.0f, 0.0f), std::pair (-29.0f, 2.5f),
                                         std::pair (-27.0f, 7.5f), std::pair (-24.0f, 15.0f), std::pair (-6.0f, 15.0f) })
    {
        CAPTURE (key);
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        const auto values = getDuckValues();
        const auto played = play (
            compressor, values, 12000, [] (int t, int) { return steady (t, duckSound); }, [key] (int t, int) { return steady (t, key); });
        CHECK (std::abs (-gainAt (played[0], 11999, duckSound) - expected) < 0.05f);
        compressor.getLevelMeter().take();
        compressor.getReductionMeter().take();
        play (compressor, values, 4800, [] (int t, int) { return steady (t, duckSound); }, [key] (int t, int) { return steady (t, key); });
        CHECK (std::abs (compressor.getLevelMeter().take() - key) < 0.05f);
        CHECK (std::abs (compressor.getReductionMeter().take() - expected) < 0.05f);
    }

    // A deeper depth goes as deep; and none of what only compressing uses (its curve, character, input gain, drive and makeup)
    // changes a sample of it.
    auto deeper = getDuckValues();
    deeper[Compressor::depth] = 36.0f;
    CHECK (duckUnder (deeper, 12000, [] (int) { return true; })[11999] == doctest::Approx (36.0f).epsilon (0.002));

    auto coloured = getDuckValues();
    setCurve (coloured, curves::findShape ("limitAt0")->points);
    coloured[Compressor::character] = (float) Compressor::Character::tube;
    coloured[Compressor::inputGain] = 12.0f;
    coloured[Compressor::drive] = 1.0f;
    coloured[Compressor::makeup] = 9.0f;
    const auto burst = [] (int t) { return t % 9600 < 2400; };
    CHECK (duckUnder (coloured, 24000, burst) == duckUnder (getDuckValues(), 24000, burst));
}

TEST_CASE ("Ducking, the compressor grips in a straight line in decibels, its whole depth over its attack, at once with none")
{
    // The key from silence to 24 dB over the threshold at a time: the reduction rises by the same step each sample, the
    // whole 15 dB over the 96 samples of its 2 ms attack.
    constexpr int onset = 4800;
    const auto ducked = duckUnder (getDuckValues(), onset + 4800, [] (int t) { return t >= onset; });
    CHECK (ducked[onset - 1] == doctest::Approx (0.0f));

    for (const auto steps : { 1, 24, 48, 72, duckAttackSamples })
    {
        CAPTURE (steps);
        CHECK (ducked[(size_t) (onset + steps - 1)] == doctest::Approx (15.0f * (float) steps / duckAttackSamples).epsilon (0.001));
    }

    CHECK (ducked[onset + duckAttackSamples + 100] == doctest::Approx (15.0f).epsilon (0.001));

    // Its shortest attack, a tenth of a millisecond, is all but at once.
    auto quick = getDuckValues();
    quick[Compressor::attack] = 0.1f;
    CHECK (duckUnder (quick, onset + 480, [] (int t) { return t >= onset; })[onset + 4] == doctest::Approx (15.0f).epsilon (0.001));
}

TEST_CASE ("Ducking, the compressor holds for its hold from the hit, and as long as its key stays over its threshold")
{
    constexpr int hit = 4800;
    constexpr int window = Compressor::keyPeakMilliseconds * 48 + 48; // how long the key's level takes to fall, at most

    // A short kick, 5 ms, with a hold of 100 ms: down until 100 ms after the hit, then letting go: a duck of a set length.
    auto values = getDuckValues();
    values[Compressor::hold] = 100.0f;
    auto ducked = duckUnder (values, hit + 9600, [] (int t) { return t >= hit && t < hit + 240; });
    CHECK (ducked[hit + 4799] == doctest::Approx (15.0f).epsilon (0.001));
    CHECK (findUnder (ducked, hit + duckAttackSamples, 14.999f) == hit + 4800);

    // Without one, it lets go as the kick's level falls under the threshold.
    values[Compressor::hold] = 0.0f;
    ducked = duckUnder (values, hit + 9600, [] (int t) { return t >= hit && t < hit + 240; });
    const auto letGo = findUnder (ducked, hit + duckAttackSamples, 14.999f);
    CHECK (letGo > hit + 240);
    CHECK (letGo <= hit + 240 + window);

    // A key held longer than the hold keeps it down for as long as it stays over the threshold: 300 ms here.
    values[Compressor::hold] = 100.0f;
    ducked = duckUnder (values, hit + 24000, [] (int t) { return t >= hit && t < hit + 14400; });
    CHECK (ducked[hit + 14399] == doctest::Approx (15.0f).epsilon (0.001));
    const auto heldUntil = findUnder (ducked, hit + duckAttackSamples, 14.999f);
    CHECK (heldUntil > hit + 14400);
    CHECK (heldUntil <= hit + 14400 + window);
}

TEST_CASE ("Ducking, the compressor lets go over its release, straight in decibels at its curve's middle, slow at first above it")
{
    // A short kick; from the sample it lets go, the release's share of the way back after each sample, eased by the curve.
    const auto releaseWith = [] (float curve)
    {
        auto values = getDuckValues();
        values[Compressor::releaseCurve] = curve;
        return duckUnder (values, 24000, [] (int t) { return t >= 4800 && t < 5040; });
    };

    for (const auto curve : { 0.0f, 0.6f, -0.6f })
    {
        CAPTURE (curve);
        const auto ducked = releaseWith (curve);
        const auto start = findUnder (ducked, 4800 + duckAttackSamples, 14.999f);
        REQUIRE (start > 0);

        for (const auto share : { 0.25, 0.5, 0.75 })
        {
            CAPTURE (share);
            const auto steps = (int) std::lround (share * duckReleaseSamples);
            const auto expected = 15.0f * (1.0f - (float) devices::dsp::getEasedProgress (share, curve));
            CHECK (ducked[(size_t) (start + steps - 1)] == doctest::Approx (expected).epsilon (0.002));
        }

        // Back whole after the release's 40 ms, not before.
        CHECK (ducked[(size_t) (start + duckReleaseSamples - 2)] > 0.0f);
        CHECK (std::abs (ducked[(size_t) (start + duckReleaseSamples - 1)]) < 0.001f);
    }

    // Straight in decibels at 0: half way back half way through. Slow at first above it (staying down, then springing back),
    // quick at first below it.
    const auto halfWay = [&releaseWith] (float curve)
    {
        const auto ducked = releaseWith (curve);
        const auto start = findUnder (ducked, 4800 + duckAttackSamples, 14.999f);
        return ducked[(size_t) (start + duckReleaseSamples / 2 - 1)];
    };

    CHECK (halfWay (0.0f) == doctest::Approx (7.5f).epsilon (0.002));
    CHECK (halfWay (0.6f) > 10.0f);
    CHECK (halfWay (-0.6f) < 5.0f);
}

TEST_CASE ("Ducking, a new hit during the compressor's release grips again from where it is")
{
    // A kick, then another half way through its release: from where the release had got to, up by the attack's step, to the
    // whole depth again, and held.
    auto values = getDuckValues();
    const auto first = duckUnder (values, 24000, [] (int t) { return t >= 4800 && t < 5040; });
    const auto start = findUnder (first, 4800 + duckAttackSamples, 14.999f);
    const auto again = start + duckReleaseSamples / 2;
    const auto ducked = duckUnder (values, 24000, [again] (int t) { return (t >= 4800 && t < 5040) || (t >= again && t < again + 240); });
    const auto from = ducked[(size_t) (again - 1)];
    CHECK (from == doctest::Approx (7.5f).epsilon (0.01));
    CHECK (ducked[(size_t) (again + 23)] == doctest::Approx (from + 24.0f * 15.0f / duckAttackSamples).epsilon (0.002));
    CHECK (ducked[(size_t) (again + duckAttackSamples)] == doctest::Approx (15.0f).epsilon (0.001));

    // Then it lets go again, over its whole release.
    const auto secondStart = findUnder (ducked, again + duckAttackSamples, 14.999f);
    REQUIRE (secondStart > again + 240);
    CHECK (ducked[(size_t) (secondStart + duckReleaseSamples / 2 - 1)] == doctest::Approx (7.5f).epsilon (0.002));
}

TEST_CASE ("Ducking, a kick's low notes don't let the compressor go between their cycles")
{
    // A 40 Hz kick, held 200 ms: its level, the loudest over the last 10 ms, stays over the threshold as its wave crosses 0, so
    // the sound stays down the whole time, without a ripple.
    auto values = getDuckValues();
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);
    const auto played = play (
        compressor, values, 24000, [] (int t, int) { return steady (t, duckSound); },
        [] (int t, int) { return t < 9600 ? 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 40.0 * t / testRate) : 0.0f; });
    const auto ducked = getDucked (played[0]);

    for (int t = 200; t < 9600; t += 7)
    {
        CAPTURE (t);
        CHECK (ducked[(size_t) t] == doctest::Approx (15.0f).epsilon (0.001));
    }
}

TEST_CASE ("Ducking, the compressor looks ahead: a note that starts with the hit is down already, its hold still from the hit")
{
    // The owner heard a click under each kick in Exodus (2026-11-12): notes that start with the kick played their first
    // milliseconds at full level before the attack caught them. Given Duck before it is prepared, it delays its sound by its
    // look-ahead, its attack ending at the hit; compressing, it is only as late as its drive plays, a few samples.
    auto values = getDuckValues();
    values[Compressor::hold] = 100.0f; // 4800 samples
    auto compressing = values;
    compressing[Compressor::mode] = (float) Compressor::Mode::compress;

    Compressor compressor;
    compressor.takeValuesBeforePrepare (values);
    compressor.prepare (testRate, testBlockSize);
    const auto latency = (int) std::lround (Compressor::duckLookaheadSeconds * testRate);
    REQUIRE (latency == 480);
    CHECK (compressor.getLatencySamples() == latency);
    CHECK (compressor.getLatencySamplesFor (values) == latency);
    CHECK (compressor.getLatencySamplesFor (compressing) == Compressor::getDriveLatency());
    CHECK (Compressor::getDriveLatency() > 0);
    CHECK (Compressor::getDriveLatency() < 0.0005 * testRate); // well under what Low Latency leaves out (a millisecond)

    {
        Compressor plain;
        plain.prepare (testRate, testBlockSize);
        CHECK (plain.getLatencySamples() == Compressor::getDriveLatency());
    }

    // A note that starts with the hit, at 4800, and a key loud for 5 ms from then: what comes out is as late as the latency,
    // which play() lines up with what went in again.
    constexpr int hit = 4800;
    const auto played = play (
        compressor, values, 24000, [] (int t, int) { return t >= hit ? steady (t, duckSound) : 0.0f; },
        [] (int t, int) { return t >= hit && t < hit + 240 ? steady (t, -6.0f) : 0.0f; });
    const auto ducked = getDucked (played[0]);

    // Its first sample is down by the whole depth already, and stays down for the hold from the hit.
    CHECK (juce::exactlyEqual (played[0][(size_t) (hit - 1)], 0.0f));
    CHECK (ducked[(size_t) hit] == doctest::Approx (15.0f).epsilon (0.001));
    CHECK (ducked[(size_t) (hit + 4799)] == doctest::Approx (15.0f).epsilon (0.001));

    // Then it lets go over its release, half way 20 ms on.
    CHECK (ducked[(size_t) (hit + 4800 + duckReleaseSamples / 2)] == doctest::Approx (7.5f).epsilon (0.01));
}

TEST_CASE ("A switch between Compress and Duck by automation plays on what is on its way through: nothing lost or played again")
{
    // With nothing compressed, driven or ducked, what comes out in either mode is what went in, as late as the latency it
    // was prepared with (the drive's few samples, or Duck's look-ahead). Automation that changes the mode keeps it so: each
    // mode had delayed the sound in lines of its own, so that a switch played what the other had left in them (silence the
    // first time) and dropped what was on its way.
    auto compressing = getDefaults();
    setCurve (compressing, curves::findShape ("noCompression")->points);
    auto ducking = compressing;
    ducking[Compressor::mode] = (float) Compressor::Mode::duck;
    ducking[Compressor::depth] = 0.0f;
    const auto tone = [] (int time) { return 0.25f * (float) std::sin (juce::MathConstants<double>::twoPi * 997.0 * time / testRate); };

    for (const auto preparedToDuck : { false, true })
    {
        for (const auto startsDucking : { false, true })
        {
            for (const auto blocksPerMode : { 1, 3 }) // shorter than Duck's look-ahead, and longer
            {
                Compressor compressor;

                if (preparedToDuck)
                    compressor.takeValuesBeforePrepare (ducking);

                compressor.prepare (testRate, testBlockSize);
                const auto latency = compressor.getLatencySamples();
                REQUIRE (latency == (preparedToDuck ? 480 : Compressor::getDriveLatency()));
                juce::AudioBuffer<float> buffer (2, testBlockSize);
                std::vector<float> played;

                for (int block = 0; block < 8 * blocksPerMode; ++block)
                {
                    for (int i = 0; i < testBlockSize; ++i)
                        for (int channel = 0; channel < 2; ++channel)
                            buffer.setSample (channel, i, tone (block * testBlockSize + i));

                    const auto ducks = ((block / blocksPerMode) % 2 == 0) == startsDucking;
                    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
                    devices::ProcessContext context;
                    context.channels = channels;
                    context.numChannels = 2;
                    context.numSamples = testBlockSize;
                    context.parameters = ducks ? ducking : compressing;
                    compressor.process (context);
                    played.insert (played.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + testBlockSize);
                }

                auto wrong = 0, firstWrong = -1;

                for (int time = 0; time < (int) played.size(); ++time)
                {
                    const auto expected = time >= latency ? tone (time - latency) : 0.0f;

                    if (std::abs (played[(size_t) time] - expected) > 1.0e-4f)
                    {
                        firstWrong = wrong == 0 ? time : firstWrong;
                        ++wrong;
                    }
                }

                INFO ("prepared to " << std::string (preparedToDuck ? "duck" : "compress") << ", starting "
                                     << std::string (startsDucking ? "ducking" : "compressing") << ", " << blocksPerMode
                                     << " blocks a mode: the first sample wrong is " << firstWrong);
                CHECK (wrong == 0);
            }
        }
    }
}

TEST_CASE ("The compressor's drive, and FET's and Tube's colour, leave the treble as loud as the rest, to 20 kHz")
{
    // Played by its antiderivative at the sound's own rate, the drive averaged each sample with the one before: 2 dB down at
    // 10 kHz, 5 dB at 15 kHz and 12 dB at 20 kHz, of the whole sound, from the moment it engaged (and FET and Tube engage it as
    // soon as they turn the sound down at all). At twice the rate, with the averaging made up for, it is level.
    constexpr int numSamples = 19200;

    // Driven, with nothing turned down: a quiet tone, which the curve leaves straight, comes out as loud as it went in.
    for (const auto rate : { 44100.0, 48000.0 })
    {
        for (const auto character : { Compressor::Character::clean, Compressor::Character::vca, Compressor::Character::fet,
                                      Compressor::Character::opto, Compressor::Character::tube })
        {
            for (const auto driven : { 0.25f, 1.0f })
            {
                for (const auto hertz : { 1000.0, 10000.0, 15000.0, 20000.0 })
                {
                    Compressor compressor;
                    compressor.prepare (rate, testBlockSize);
                    auto values = getDefaults();
                    values[Compressor::character] = (float) character;
                    setCurve (values, curves::findShape ("noCompression")->points);
                    values[Compressor::drive] = driven;
                    const auto tone = [hertz, rate] (int time, int)
                    { return 0.001f * (float) std::sin (juce::MathConstants<double>::twoPi * hertz * time / rate); };
                    const auto played = play (compressor, values, numSamples, tone)[0];
                    const auto decibels = 20.0 * std::log10 (getToneLevel (played, numSamples / 2, numSamples, hertz, rate) / 0.001);

                    INFO ("character " << (int) character << ", drive " << driven << ", " << hertz << " Hz at " << rate << ": " << decibels
                                       << " dB");
                    CHECK (std::abs (decibels) < 0.5);
                }
            }
        }
    }

    // FET and Tube, turning a loud 200 Hz tone 15 dB down, which brings their colour in: a quiet tone beside it comes out as
    // loud at 10, 15 and 20 kHz as at 1 kHz (what the low tone's wave does to it, it does at any frequency).
    for (const auto character : { Compressor::Character::fet, Compressor::Character::tube })
    {
        const auto levelOf = [character] (double hertz)
        {
            Compressor compressor;
            compressor.prepare (testRate, testBlockSize);
            auto values = getTestValues();
            values[Compressor::character] = (float) character;
            values[Compressor::release] = 500.0f;
            const auto sound = [hertz] (int time, int)
            {
                const auto at = juce::MathConstants<double>::twoPi * time / testRate;
                return toGain (-6.0f) * (float) std::sin (200.0 * at) + toGain (-46.0f) * (float) std::sin (hertz * at);
            };
            const auto played = play (compressor, values, 48000, sound)[0];
            CHECK (compressor.getReductionMeter().take() > 12.0f);
            return 20.0 * std::log10 (getToneLevel (played, 24000, 48000, hertz, testRate));
        };

        const auto reference = levelOf (1130.0);

        for (const auto hertz : { 10130.0, 15130.0, 19930.0 })
        {
            const auto decibels = levelOf (hertz) - reference;
            INFO ("character " << (int) character << ", " << hertz << " Hz: " << decibels << " dB against 1130 Hz");
            CHECK (std::abs (decibels) < 0.5);
        }
    }
}

TEST_CASE ("The compressor's drive fades its curve in from a straight line: its first touch, and FET's colour as it begins, don't jump")
{
    // The curve came in whole at the first touch of Drive (and as soon as FET or Tube turned down at all): tanh at unity gain,
    // which takes a full-scale peak 2.4 dB down. Faded in over the drive's first tenth, a touch changes a hair.
    const auto peakOf = [] (Compressor::Character character, float driven, const std::vector<curves::Point>& curve)
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        auto values = getDefaults();
        values[Compressor::character] = (float) character;
        setCurve (values, curve);
        values[Compressor::drive] = driven;
        const auto sine = [] (int time, int)
        { return toGain (-1.0f) * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 200.0 * time / testRate); };
        auto played = play (compressor, values, 24000, sine)[0];
        played.erase (played.begin(), played.begin() + 12000); // after the drive has glided to where it is set
        const auto [lowest, highest] = std::minmax_element (played.begin(), played.end());
        return 20.0 * std::log10 (std::max (-*lowest, *highest));
    };

    const auto straight = curves::findShape ("noCompression")->points;
    const auto undriven = peakOf (Compressor::Character::clean, 0.0f, straight);

    for (const auto driven : { 0.001f, 0.01f })
    {
        const auto step = peakOf (Compressor::Character::clean, driven, straight) - undriven;
        INFO ("Drive at " << driven * 100.0f << " %: the peak " << step << " dB from where it is undriven");
        CHECK (std::abs (step) < 0.05 * driven / 0.001f);
    }

    // Drive turned from 0 to a hair and back while a tone plays, a few blocks each: the drive comes in from a plain delay,
    // which it plays exactly in step with, and goes again, without a sample out of place.
    {
        Compressor turned, plain;
        turned.prepare (testRate, testBlockSize);
        plain.prepare (testRate, testBlockSize);
        auto values = getDefaults();
        setCurve (values, straight);
        auto touched = values;
        touched[Compressor::drive] = 0.001f;
        const auto tone = [] (int time, int)
        { return toGain (-20.0f) * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 200.0 * time / testRate); };
        auto largest = 0.0f;

        // play() plays as many samples more as the latency each time: the tone goes on from where the last call left it.
        const auto latency = Compressor::getDriveLatency();
        const auto perCall = 3 * testBlockSize + latency + latency % 2;

        for (int part = 0; part < 8; ++part)
        {
            const auto from = [&tone, part, perCall] (int time, int channel) { return tone (part * perCall + time, channel); };
            const auto out = play (turned, part % 2 == 1 ? touched : values, 3 * testBlockSize, from)[0];
            const auto expected = play (plain, values, 3 * testBlockSize, from)[0];

            for (size_t i = 0; i < out.size(); ++i)
                largest = std::max (largest, std::abs (out[i] - expected[i]));
        }

        const auto under = 20.0 * std::log10 (std::max (largest, 1.0e-12f) / toGain (-20.0f));
        INFO ("turning the drive on and off moves the sound by " << under << " dB under it");
        CHECK (under < -60.0);
    }

    // FET turning a peak 1 dB under full scale down by a third of a decibel: its colour, a hair of drive, colours a hair.
    const auto gently = curves::makeCompression (-3.0f, 1.2f);
    const auto colour = peakOf (Compressor::Character::fet, 0.0f, gently) - peakOf (Compressor::Character::clean, 0.0f, gently);
    INFO ("FET against Clean: " << colour << " dB");
    CHECK (std::abs (colour) < 0.15);
}

TEST_CASE ("The compressor's driven sound comes exactly as late as the latency it reports")
{
    // Its drive's filters and curve delay the lows 5.137 samples, and it reported 5: an all-pass makes the
    // rest up to a whole 6, which the plain delay and the copy for the mix take too.
    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
    {
        for (const auto character : { Compressor::Character::clean, Compressor::Character::fet, Compressor::Character::tube })
        {
            namespace probe = phazite::test::probe;
            probe::Device device (Compressor::info);
            setCurve (device.values, curves::findShape ("noCompression")->points);
            device.values[Compressor::character] = (float) character;
            device.values[Compressor::drive] = 0.5f;
            device.prepare (rate, 512);
            const auto latency = device.getLatencySamples();
            CHECK (latency == Compressor::getDriveLatency());
            const auto in = probe::makeNoiseBelow (rate / 16.0, 8192 + latency, rate, 6, 0.01f);
            const auto out = device.played (in, 512);
            const auto found = probe::findDelay (in, out, 0, latency + 64);
            INFO ("character " << (int) character << " at " << rate << " Hz: it says " << latency << " and is " << found.samples
                               << " late");
            CHECK (std::abs (found.samples - latency) < 0.02);
            CHECK (found.likeness > 0.99);
        }
    }
}

TEST_CASE ("A compressor made for Duck that automation switches to Compress, driven, meets the copy for its mix in phase")
{
    // Ducking, it is made with Duck's look-ahead as its latency; automation then has it compress, driven, at a mix below
    // 100 %. Its sound went through the drive's filters and a delay for the rest of the latency, while the copy for the mix
    // was only delayed: half and half, the two cancelled the highs. Now the copy goes the sound's way.
    namespace probe = phazite::test::probe;

    for (const auto rate : { 44100.0, 48000.0 })
    {
        for (const auto mix : { 0.5f, 0.25f })
        {
            for (const auto hertz : { 1000.0, 10000.0, 15000.0, 18000.0, 20000.0 })
            {
                probe::Device device (Compressor::info);
                setCurve (device.values, curves::findShape ("noCompression")->points);
                device.values[Compressor::mode] = (float) Compressor::Mode::duck;
                device.prepare (rate, 480);
                REQUIRE (device.getLatencySamples() > Compressor::getDriveLatency());

                device.values[Compressor::mode] = (float) Compressor::Mode::compress;
                device.values[Compressor::drive] = 0.5f;
                device.values[Compressor::mix] = mix;
                constexpr int numSamples = 19200;
                const auto played = device.played (probe::makeSine (hertz, numSamples, rate, 0.001f), 480);
                const auto decibels = probe::inDecibels (probe::getToneLevel (played, 0, hertz, rate, numSamples / 2) / 0.001);
                INFO ("at " << rate << " Hz, mix " << mix << ", " << hertz << " Hz: " << decibels << " dB");
                CHECK (std::abs (decibels) < 0.5);
            }
        }
    }
}

namespace
{
// Plays a compressor in blocks, on both channels alike, with the values that valuesAt gives for each block's first sample,
// and returns its left channel as it comes out (as late as its latency).
std::vector<float> playInBlocks (Compressor& compressor, int numSamples, int blockSize, const std::function<float (int)>& input,
                                 const std::function<const std::vector<float>&(int)>& valuesAt)
{
    juce::AudioBuffer<float> buffer (2, blockSize);
    std::vector<float> out;
    out.reserve ((size_t) numSamples);

    for (int done = 0; done < numSamples; done += blockSize)
    {
        const auto length = std::min (blockSize, numSamples - done);

        for (int i = 0; i < length; ++i)
            for (int channel = 0; channel < 2; ++channel)
                buffer.setSample (channel, i, input (done + i));

        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = 2;
        block.numSamples = length;
        block.parameters = valuesAt (done);
        compressor.process (block);
        out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + length);
    }

    return out;
}

// A tone's level, as an amplitude, over a stretch of a sound.
double toneLevelIn (const std::vector<float>& sound, int from, double hertz, double rate)
{
    return getToneLevel (sound, (size_t) from, sound.size(), hertz, rate);
}
} // namespace

TEST_CASE ("A compressor switched between Duck and Compress at a Mix below 100 % plays its copy for the mix on: nothing lost or again")
{
    // Duck's copy for the mix came straight from one line, as late as its latency; Compress's from the drive's line and then a
    // second for the rest of Duck's latency, which ducking never filled. Switched to Compress while it played, the copy played
    // what that second line held (silence, or what it held when it last compressed) for 10 ms, and the samples on their way
    // were never played. Neither turning anything down nor driving: what comes out is what came in, as late as the latency.
    namespace probe = phazite::test::probe;

    for (const auto preparedToDuck : { true, false })
    {
        probe::Device device (Compressor::info);
        setCurve (device.values, curves::findShape ("noCompression")->points);
        device.values[Compressor::depth] = 0.0f;
        device.values[Compressor::mix] = 0.5f;
        device.values[Compressor::mode] = (float) (preparedToDuck ? Compressor::Mode::duck : Compressor::Mode::compress);
        device.prepare (testRate, 480);
        const auto latency = device.getLatencySamples();
        const auto in = probe::makeNoise (480 * 30, 17, 0.25f);
        probe::Sound out;

        for (int part = 0; part < 6; ++part)
        {
            const auto ducks = (part % 2 == 0) == preparedToDuck;
            device.values[Compressor::mode] = (float) (ducks ? Compressor::Mode::duck : Compressor::Mode::compress);
            const auto played = device.played (probe::getPart (in, part * 2400, 2400), 480);
            out = part == 0 ? played : probe::join (out, played);
        }

        auto largest = 0.0;

        for (int i = latency; i < out.getNumSamples(); ++i)
            largest = std::max (largest, (double) std::abs (out.getSample (0, i) - in.getSample (0, i - latency)));

        INFO ("prepared to " << std::string (preparedToDuck ? "duck" : "compress") << ": " << probe::inDecibels (largest / 0.25)
                             << " dB under the sound off what came in");
        CHECK (largest < 1.0e-5);
    }
}

TEST_CASE ("FET's and Tube's colour at a working reduction is the whole curve, as they were tuned by ear, faded in from 0 dB")
{
    // Their colour adds up to a tenth of Drive's travel, all of it inside the drive's fade of its curve from a straight line,
    // so at 6 dB of reduction they had half the curve, where they were tuned with all of it. Their colour's curve now comes in
    // over their first 3 dB of reduction: at 6 dB, the harmonics are the whole curve's, which the curve's formula gives for the
    // level going into it, at the drive their colour adds.
    const auto ratioOf = [] (float even, double gain, double amplitude, int harmonic)
    {
        // f (g a sin x) / g, f the curve: tanh, with a share of tanh squared.
        constexpr int points = 8192;
        std::complex<double> fundamental, other;

        for (int k = 0; k < points; ++k)
        {
            const auto x = juce::MathConstants<double>::twoPi * k / points;
            const auto t = std::tanh (gain * amplitude * std::sin (x));
            const auto y = (t + (double) even * t * t) / gain;
            fundamental += y * std::polar (1.0, -x);
            other += y * std::polar (1.0, -harmonic * x);
        }

        return std::abs (other) / std::abs (fundamental);
    };

    struct Colour
    {
        Compressor::Character character;
        float even;
        int harmonic;                     // FET's odd harmonics, Tube's even ones
        Compressor::Character uncoloured; // hearing as it does, with no colour: Clean for FET, VCA for Tube
    };

    for (const auto& colour : { Colour { Compressor::Character::fet, 0.0f, 3, Compressor::Character::clean },
                                Colour { Compressor::Character::tube, 0.3f, 2, Compressor::Character::vca } })
    {
        CAPTURE ((int) colour.character);
        constexpr double hertz = 200.0;
        static constexpr int numSamples = 96000; // static: GCC wants a local one captured in a lambda inside a lambda
        const auto sine = [] (int time) { return 0.9f * (float) std::sin (juce::MathConstants<double>::twoPi * hertz * time / testRate); };

        // Turning down about 6 dB, slowly, so that the gain hardly moves within a cycle.
        auto values = getDefaults();
        setCurve (values, curves::makeCompression (-10.0f, 4.0f));
        values[Compressor::attack] = 200.0f;
        values[Compressor::release] = 2000.0f;
        const auto played = [&] (Compressor::Character character, float& reduction)
        {
            values[Compressor::character] = (float) character;
            Compressor compressor;
            compressor.prepare (testRate, testBlockSize);
            const auto out =
                playInBlocks (compressor, numSamples, testBlockSize, sine, [&values] (int) -> const std::vector<float>& { return values; });
            compressor.getReductionMeter().take();
            playInBlocks (
                compressor, testBlockSize, testBlockSize, [&sine] (int t) { return sine (numSamples + t); },
                [&values] (int) -> const std::vector<float>& { return values; });
            reduction = compressor.getReductionMeter().take();
            return out;
        };

        auto reduction = 0.0f, cleanReduction = 0.0f;
        const auto coloured = played (colour.character, reduction);
        const auto clean = played (colour.uncoloured, cleanReduction);
        INFO ("it turns down " << reduction << " dB");
        REQUIRE (reduction > 4.0f);
        REQUIRE (reduction < 12.0f);
        CHECK (cleanReduction == doctest::Approx (reduction).epsilon (0.01)); // the same ear, the same reduction

        const auto from = numSamples * 3 / 4;
        const auto measured =
            toneLevelIn (coloured, from, hertz * colour.harmonic, testRate) / toneLevelIn (coloured, from, hertz, testRate);
        const auto ripple = toneLevelIn (clean, from, hertz * colour.harmonic, testRate) / toneLevelIn (clean, from, hertz, testRate);
        const auto drive = std::pow (10.0, 0.1 * std::min (1.0, (double) reduction / 12.0) * 18.0 / 20.0);
        const auto expected = ratioOf (colour.even, drive, toneLevelIn (clean, from, hertz, testRate), colour.harmonic);
        const auto off = 20.0 * std::log10 (measured / expected);
        INFO ("at " << reduction << " dB of reduction, harmonic " << colour.harmonic << ": " << 20.0 * std::log10 (measured)
                    << " dB under the fundamental, the whole curve's " << 20.0 * std::log10 (expected) << " (" << off
                    << " dB off), Clean's " << 20.0 * std::log10 (ripple));
        CHECK (ripple < 0.1 * measured); // the gain's own ripple is no part of it
        CHECK (std::abs (off) < 0.5);
    }
}

TEST_CASE ("A driven compressor's copy for its mix is ready as the Mix leaves 100 %: no step")
{
    // At 100 % the copy went through the drive's filters not at all; as the Mix left it they started from silence, while the
    // drive was heard whole, and the copy came in near nothing as the runner raised it. A quiet tone, which the curve leaves
    // straight, comes out as the drive plays it at any mix: what comes out with the Mix moving is what comes out at 100 %.
    namespace probe = phazite::test::probe;
    const auto in = probe::makeSine (1000.0, 48000, testRate, 0.01f);

    const auto playedWith = [&in] (bool moves)
    {
        probe::Device device (Compressor::info);
        setCurve (device.values, curves::findShape ("noCompression")->points);
        device.values[Compressor::drive] = 0.5f;
        device.prepare (testRate, 480);
        auto out = device.played (probe::getPart (in, 0, 9600), 480);

        if (moves)
            device.automate (Compressor::mix, 1.0f, 0.5f, 4800);

        return probe::join (out, device.played (probe::getPart (in, 9600, 38400), 480));
    };

    const auto moving = playedWith (true), still = playedWith (false);
    const auto under = probe::inDecibels (probe::getLargestDifference (moving, still) / 0.01);
    INFO ("with the Mix moving, it differs by " << under << " dB under the tone");
    CHECK (under < -60.0);
}

TEST_CASE ("A drive that starts again with its curve already in brings no offset in with it")
{
    // Tube's even harmonics leave an offset, which a 10 Hz filter takes out of what the curve adds. Started again from silence
    // (ducking switched to compressing, or a change of character) with Drive up, that filter had taken out only a part of the
    // offset by the time the drive was faded in: a thump. The mean of what comes out after the change, over each 200 ms (forty
    // cycles of the tone, which leave nothing of it, and long against a fade's few milliseconds).
    const auto offsetAfter = [] (bool fromDuck)
    {
        auto compressing = getDefaults();
        setCurve (compressing, curves::findShape ("noCompression")->points);
        compressing[Compressor::drive] = 1.0f;
        compressing[Compressor::character] = (float) Compressor::Character::tube;
        auto before = compressing;

        if (fromDuck)
        {
            before[Compressor::mode] = (float) Compressor::Mode::duck;
            before[Compressor::depth] = 0.0f;
        }
        else
        {
            before[Compressor::character] = (float) Compressor::Character::fet;
        }

        Compressor compressor;

        if (fromDuck)
            compressor.takeValuesBeforePrepare (before);

        compressor.prepare (testRate, 480);
        constexpr int change = 48000, numSamples = 96000, window = 9600; // forty cycles of 2 kHz, 200 ms
        const auto out = playInBlocks (
            compressor, numSamples, 480,
            [] (int t) { return 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 2000.0 * t / testRate); },
            [&] (int sample) -> const std::vector<float>& { return sample < change ? before : compressing; });

        auto largest = 0.0;

        for (int from = change; from + window <= numSamples; from += window / 4)
        {
            auto sum = 0.0;

            for (int i = from; i < from + window; ++i)
                sum += out[(size_t) i];

            largest = std::max (largest, std::abs (sum / window));
        }

        return 20.0 * std::log10 (std::max (largest, 1.0e-12));
    };

    for (const auto fromDuck : { true, false })
    {
        const auto offset = offsetAfter (fromDuck);
        INFO (std::string (fromDuck ? "from ducking" : "from FET") << ": an offset as large as " << offset << " dB of full scale");
        CHECK (offset < -70.0);
    }
}

TEST_CASE ("The compressor's drive fades in over a time, at any rate, and plays the same in any blocks")
{
    // A quiet tone high in the band, where the drive's filters turn its phase from the plain delay's: from the first to the
    // last sample where what comes out is neither the plain delay's nor the drive's is the fade between them, 1.5 ms (64
    // samples at 44.1 kHz), not 64 samples at any rate (a third of a millisecond at 192 kHz).
    for (const auto rate : { 48000.0, 192000.0 })
    {
        CAPTURE (rate);
        const auto hertz = rate * 0.3;
        const auto tone = [hertz, rate] (int t)
        { return 0.001f * (float) std::sin (juce::MathConstants<double>::twoPi * hertz * t / rate); };
        auto undriven = getDefaults();
        setCurve (undriven, curves::findShape ("noCompression")->points);
        auto driven = undriven;
        driven[Compressor::drive] = 0.5f;
        const auto change = ((int) (0.1 * rate) / 512 + 1) * 512, numSamples = (int) (0.2 * rate); // a block's start

        const auto playedWith = [&] (int blockSize, bool turns, bool startsDriven)
        {
            Compressor compressor;
            compressor.prepare (rate, 512);
            return playInBlocks (compressor, numSamples, blockSize, tone, [&] (int sample) -> const std::vector<float>&
                                 { return startsDriven || (turns && sample >= change) ? driven : undriven; });
        };

        const auto turned = playedWith (512, true, false), plain = playedWith (512, false, false), drive = playedWith (512, false, true);
        auto first = -1, last = -1; // the first and the last sample that is neither

        for (auto i = (size_t) change; i < turned.size(); ++i)
        {
            if (std::abs (turned[i] - plain[i]) > 2.0e-5f && std::abs (turned[i] - drive[i]) > 2.0e-5f)
            {
                first = first < 0 ? (int) i : first;
                last = (int) i;
            }
        }

        const auto fading = last - first + 1;

        INFO ("it fades over " << fading << " samples, " << 1000.0 * fading / rate << " ms");
        CHECK (fading > (int) (0.0012 * rate));
        CHECK (fading < (int) (0.002 * rate));

        // In single samples, the same to the bit.
        CHECK (playedWith (1, true, false) == turned);
    }
}

namespace
{
// A loud tone, 1 kHz at 0.9 of full scale: 48 samples to a cycle at the tests' rate.
float loudTone (int t)
{
    return 0.9f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * t / testRate);
}

// A sound's level over ten of loudTone()'s cycles from a sample, in decibels: its RMS, as a sine's peak.
double levelOver (const std::vector<float>& sound, int from)
{
    auto squares = 0.0;

    for (int i = from; i < from + 480; ++i)
        squares += (double) sound[(size_t) i] * sound[(size_t) i];

    return 10.0 * std::log10 (std::max (2.0 * squares / 480.0, 1.0e-24));
}

// The largest offset in a sound from a sample on, in decibels of full scale: the mean over each 200 ms (two hundred of
// loudTone()'s cycles, which leave nothing of it, and long against a fade's few milliseconds), every 50 ms.
double offsetFrom (const std::vector<float>& sound, int from)
{
    constexpr int window = 9600;
    auto largest = 0.0;

    for (auto start = from; start + window <= (int) sound.size(); start += window / 4)
    {
        auto sum = 0.0;

        for (int i = start; i < start + window; ++i)
            sum += sound[(size_t) i];

        largest = std::max (largest, std::abs (sum / window));
    }

    return 20.0 * std::log10 (std::max (largest, 1.0e-12));
}
} // namespace

TEST_CASE ("Finding 2: a change of character while the drive is heard stays driven through it: no jump in level, no offset")
{
    // A change to a curve with an offset to take out (Opto's or Tube's even harmonics) while the drive was heard faded the
    // drive out to the plain delay, played that for 150 ms while the new curve's offset filter settled, and faded back in: a
    // loud tone at Drive 100 % came up to 17 dB louder meanwhile. Now the new curve warms up beside the one playing, on the
    // same sound, and the sound fades from one to the other.
    using Character = Compressor::Character;
    constexpr int change = 48000, numSamples = 3 * 48000; // a block's start, a second in; then two seconds

    for (const auto driven : { 0.5f, 1.0f })
    {
        for (const auto& [from, to] : { std::pair { Character::clean, Character::tube }, std::pair { Character::tube, Character::clean },
                                        std::pair { Character::clean, Character::opto }, std::pair { Character::fet, Character::tube } })
        {
            auto before = getDefaults();
            setCurve (before, curves::findShape ("noCompression")->points);
            before[Compressor::drive] = driven;
            before[Compressor::character] = (float) from;
            auto after = before;
            after[Compressor::character] = (float) to;
            Compressor compressor;
            compressor.prepare (testRate, 480);
            const auto out = playInBlocks (compressor, numSamples, 480, loudTone,
                                           [&] (int sample) -> const std::vector<float>& { return sample < change ? before : after; });

            const auto steadyBefore = levelOver (out, change - 4800), steadyAfter = levelOver (out, numSamples - 4800);
            auto loudest = -200.0;

            for (auto at = change; at + 480 <= numSamples; at += 48)
                loudest = std::max (loudest, levelOver (out, at));

            const auto offset = offsetFrom (out, change);
            INFO ("Drive " << driven * 100.0f << " %, character " << (int) from << " to " << (int) to << ": " << steadyBefore
                           << " dB before, " << steadyAfter << " dB after, " << loudest << " dB at the loudest; an offset as large as "
                           << offset << " dB of full scale");
            CHECK (loudest < std::max (steadyBefore, steadyAfter) + 0.5);
            CHECK (offset < -78.0);
        }
    }
}

TEST_CASE ("Finding 2: Drive leaving 0 on VCA is heard within its curve's glide, and brings no offset in")
{
    // VCA's curve has a little of the even harmonics' in it, so the drive waited 150 ms for their offset's filter to settle
    // before it was heard, though its curve's share starts at none, and the filter settles as the curve comes in.
    auto undriven = getDefaults();
    setCurve (undriven, curves::findShape ("noCompression")->points);
    undriven[Compressor::character] = (float) Compressor::Character::vca;
    auto driven = undriven;
    driven[Compressor::drive] = 0.5f;
    constexpr int change = 48000, numSamples = 2 * 48000;
    const auto playedWith = [&] (bool turns)
    {
        Compressor compressor;
        compressor.prepare (testRate, 480);
        return playInBlocks (compressor, numSamples, 480, loudTone,
                             [&] (int sample) -> const std::vector<float>& { return turns && sample >= change ? driven : undriven; });
    };

    const auto turned = playedWith (true), plain = playedWith (false);
    auto first = -1;

    for (auto i = change; i < numSamples && first < 0; ++i)
        if (std::abs (turned[(size_t) i] - plain[(size_t) i]) > 1.0e-3f)
            first = i;

    const auto steady = levelOver (turned, numSamples - 4800);
    const auto glided = levelOver (turned, change + (int) (0.06 * testRate)); // three of the curve's glides on
    const auto offset = offsetFrom (turned, change);
    INFO ("heard " << 1000.0 * (first - change) / testRate << " ms after the change; " << glided << " dB 60 ms on, " << steady
                   << " dB at the end; an offset as large as " << offset << " dB of full scale");
    CHECK (first >= change);
    CHECK (first < change + (int) (0.01 * testRate));
    CHECK (std::abs (glided - steady) < 1.0);
    CHECK (offset < -78.0);
}

TEST_CASE ("Finding 4: FET's and Tube's colour plays the same however its blocks are cut, as it pumps")
{
    // Their colour took how far they had turned down in the last block, so that it came a block late, and in blocks of one
    // at each sample's reduction. Now it follows the reduction smoothly, sample by sample: the same to the bit in any blocks.
    const auto pumping = [] (int t)
    {
        const auto loud = (t / 4800) % 2 == 0; // a tenth of a second loud, a tenth quiet
        return (loud ? 0.5f : 0.05f) * (float) std::sin (juce::MathConstants<double>::twoPi * 200.0 * t / testRate);
    };

    for (const auto character : { Compressor::Character::fet, Compressor::Character::tube })
    {
        for (const auto driven : { 0.0f, 0.3f })
        {
            auto values = getDefaults();
            setCurve (values, curves::makeCompression (-14.0f, 4.0f)); // 0.5 is 8 dB over: 6 dB down
            values[Compressor::character] = (float) character;
            values[Compressor::drive] = driven;
            const auto inBlocksOf = [&] (int blockSize)
            {
                Compressor compressor;
                compressor.prepare (testRate, 512);
                return playInBlocks (compressor, 48000, blockSize, pumping,
                                     [&values] (int) -> const std::vector<float>& { return values; });
            };

            const auto ofOne = inBlocksOf (1), of64 = inBlocksOf (64), of512 = inBlocksOf (512);
            CAPTURE ((int) character);
            CAPTURE (driven);
            CHECK (ofOne == of512);
            CHECK (of64 == of512);
        }
    }
}

//==============================================================================
// Compress keyed, its look-ahead, its automatic makeup and its hold (roadmap step S6.3).
namespace
{
// Plays a compressor in blocks of a size, the values valuesAt gives for each block's first sample, input (time, channel) its
// sound and sidechain (time, channel), if given, its key's; returns both channels lined up with what went in, as play() does.
std::array<std::vector<float>, 2> playLinedUp (Compressor& compressor, int numSamples, int blockSize,
                                               const std::function<float (int, int)>& input,
                                               const std::function<const std::vector<float>&(int)>& valuesAt,
                                               const std::function<float (int, int)>& sidechain = {})
{
    juce::AudioBuffer<float> buffer (2, blockSize), side (2, blockSize);
    std::array<std::vector<float>, 2> played;
    const auto latency = compressor.getLatencySamples();
    const auto total = numSamples + latency;

    for (int done = 0; done < total; done += blockSize)
    {
        const auto length = std::min (blockSize, total - done);

        for (int channel = 0; channel < 2; ++channel)
        {
            for (int i = 0; i < length; ++i)
            {
                buffer.setSample (channel, i, input (done + i, channel));
                side.setSample (channel, i, sidechain != nullptr ? sidechain (done + i, channel) : 0.0f);
            }
        }

        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        const float* sides[] = { side.getReadPointer (0), side.getReadPointer (1) };
        devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = 2;
        block.numSamples = length;
        block.parameters = valuesAt (done);

        if (sidechain != nullptr)
        {
            block.sidechain = sides;
            block.numSidechainChannels = 2;
        }

        compressor.process (block);

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < length; ++i)
                played[(size_t) channel].push_back (buffer.getSample (channel, i));
    }

    for (auto& channel : played)
    {
        channel.erase (channel.begin(), channel.begin() + latency);
        channel.resize ((size_t) numSamples);
    }

    return played;
}

// The same values for every block.
std::function<const std::vector<float>&(int)> always (const std::vector<float>& values)
{
    return [&values] (int) -> const std::vector<float>& { return values; };
}

// A compressor made for its values set by hand (its mode and look-ahead), as its engine makes it.
std::unique_ptr<Compressor> makeFor (const std::vector<float>& values)
{
    auto compressor = std::make_unique<Compressor>();
    compressor->takeValuesBeforePrepare (values);
    compressor->prepare (testRate, testBlockSize);
    return compressor;
}

// A tone that steady() can't be, for an ear that hears its peaks: 440 Hz.
float sine (int time, float decibels)
{
    return toGain (decibels) * (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * time / testRate);
}

// How many times a gain, sample by sample, crosses a level, either way.
int countCrossings (const std::vector<float>& gains, float decibels)
{
    auto crossings = 0;

    for (size_t i = 1; i < gains.size(); ++i)
        if ((gains[i - 1] < decibels) != (gains[i] < decibels))
            ++crossings;

    return crossings;
}

// The gain at each time on a channel that carries a steady sound at a level too quiet for the ear: what the compressor
// turns both channels by, read where the other one's wave crosses 0.
std::vector<float> getGains (const std::vector<float>& channel, float carrierDecibels)
{
    std::vector<float> gains;

    for (const auto sample : channel)
        gains.push_back (20.0f * std::log10 (std::max (1.0e-12f, std::abs (sample))) - carrierDecibels);

    return gains;
}

// The mean of a stretch of gains, in decibels.
float meanOf (const std::vector<float>& gains, int from, int to)
{
    auto sum = 0.0;

    for (auto i = from; i < to; ++i)
        sum += gains[(size_t) i];

    return (float) (sum / (to - from));
}
} // namespace

TEST_CASE ("Keyed, Compress turns a pad down by what its curve gives the kick's level, and not between kicks once released")
{
    // A steady pad under where the curve starts; a kick, loud for 100 ms every half second, as the key.
    auto values = getTestValues();
    const auto pad = [] (int t, int) { return steady (t, -36.0f); };
    const auto kick = [] (int t, int) { return t % 24000 < 4800 ? steady (t, -6.0f) : 0.0f; };
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);
    const auto played = play (compressor, values, 48000, pad, kick);

    for (const auto hit : { 0, 24000 })
    {
        CAPTURE (hit);
        CHECK (gainAt (played[0], hit + 4799, -36.0f) == doctest::Approx (getCurveGain (values, -6.0f)).epsilon (0.003));
        CHECK (gainAt (played[1], hit + 4799, -36.0f) == doctest::Approx (getCurveGain (values, -6.0f)).epsilon (0.003));
        CHECK (std::abs (gainAt (played[0], hit + 4800 + 14400, -36.0f)) < 0.1f); // 300 ms on: let go, its release 50 ms
    }

    // With no key feeding it, it hears itself as before: the quiet pad untouched.
    Compressor alone;
    alone.prepare (testRate, testBlockSize);
    CHECK (std::abs (gainAt (play (alone, values, 24000, pad)[0], 23999, -36.0f)) < 0.001f);

    // Both cuts shape what it hears: hats at 8 kHz as the key, under a high cut at 150 Hz, and a 30 Hz rumble under a low
    // cut at 300 Hz, barely move it.
    const auto mostWith = [&values, &pad] (float lowCut, float highCut, double hertz)
    {
        auto cut = values;
        cut[Compressor::keyLowCut] = lowCut;
        cut[Compressor::keyHighCut] = highCut;
        Compressor keyed;
        keyed.prepare (testRate, testBlockSize);
        const auto key = [hertz] (int t, int)
        { return (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * hertz * t / testRate)); };
        play (keyed, cut, 24000, pad, key);
        keyed.getReductionMeter().take();
        play (keyed, cut, 24000, pad, [&key] (int t, int c) { return key (t + 24000, c); });
        return keyed.getReductionMeter().take();
    };

    CHECK (mostWith (20.0f, 20000.0f, 8000.0) > 10.0f);
    CHECK (mostWith (20.0f, 150.0f, 8000.0) < 0.5f);
    CHECK (mostWith (20.0f, 20000.0f, 30.0) > 10.0f);
    CHECK (mostWith (300.0f, 20000.0f, 30.0) < 0.5f);
}

TEST_CASE ("Keyed, Compress plays its key while its editor listens, through its cuts")
{
    auto values = getTestValues();
    values[Compressor::keyLowCut] = 300.0f;
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);
    const auto key = [] (int t, int)
    {
        const auto at = juce::MathConstants<double>::twoPi * t / testRate;
        return (float) (0.25 * std::sin (1000.0 * at) + 0.5 * std::sin (30.0 * at));
    };

    phazite::test::HeldClock clock;
    compressor.listenToKey();
    const auto heard = play (compressor, values, 4800, [] (int t, int) { return steady (t, -30.0f); }, key);
    CHECK (compressor.overridesMix());
    auto loudest = 0.0f;

    for (int i = 2400; i < 4800; ++i)
        loudest = std::max (loudest, std::abs (heard[0][(size_t) i]));

    CHECK (loudest == doctest::Approx (0.25f).epsilon (0.1)); // the 1 kHz sine, and not the rumble
}

TEST_CASE ("Compress looks ahead by its Look-Ahead: a burst's first peak is down already, and its latency is what an impulse takes")
{
    // From silence to 20 dB over where its curve starts, which settles 15 dB down, in an attack of a millisecond: without a
    // look-ahead its first millisecond goes through nearly whole; 5 ms ahead, the gain is down as it plays.
    constexpr int onset = 4800;
    const auto burst = [] (int t, int) { return t < onset ? 0.0f : steady (t, -6.0f); };
    const auto overshootWith = [&burst] (float milliseconds)
    {
        auto values = getTestValues();
        values[Compressor::lookahead] = milliseconds;
        const auto compressor = makeFor (values);
        const auto played = play (*compressor, values, onset + 9600, burst);
        auto loudest = -200.0f;

        for (int t = onset; t < onset + 48; ++t)
            loudest = std::max (loudest, gainAt (played[0], t, -6.0f));

        return loudest - gainAt (played[0], onset + 9599, -6.0f);
    };

    CHECK (overshootWith (0.0f) > 6.0f);
    CHECK (overshootWith (5.0f) < 1.0f);

    // Its latency: the drive's and the look-ahead's, what an impulse takes through it; asked for other values set by hand, it
    // says what it would be made with.
    auto values = getDefaults();
    setCurve (values, curves::findShape ("noCompression")->points);
    values[Compressor::lookahead] = 5.0f;
    const auto compressor = makeFor (values);
    const auto latency = compressor->getLatencySamples();
    CHECK (latency == Compressor::getDriveLatency() + 240);
    CHECK (compressor->getLatencySamplesFor (values) == latency);
    auto other = values;
    other[Compressor::lookahead] = 2.0f;
    CHECK (compressor->getLatencySamplesFor (other) == Compressor::getDriveLatency() + 96);
    auto shaping = other;
    shaping[Compressor::mode] = (float) Compressor::Mode::transient;
    CHECK (compressor->getLatencySamplesFor (shaping) == Compressor::getDriveLatency());

    // Automation of the look-ahead while it plays, block by block: the latency stays, and an impulse comes as late.
    const auto impulse = [] (int time) { return time == 1000 ? 0.5f : 0.0f; };
    const auto out = playInBlocks (*compressor, 4096, 64, impulse, [&values, &other] (int done) -> const std::vector<float>&
                                   { return (done / 64) % 2 == 0 ? values : other; });
    CHECK (compressor->getLatencySamples() == latency);
    CHECK (std::distance (out.begin(), std::max_element (out.begin(), out.end())) == 1000 + latency);
    CHECK (out[(size_t) (1000 + latency)] == doctest::Approx (0.5f));
}

TEST_CASE ("Compress's Auto Makeup adds half what its curve takes off 0 dB, follows the curve as it is edited, and never pumps")
{
    // The default curve takes 13.5 dB off 0 dB: 6.75 dB up. A curve that adds level at 0 dB takes as much less.
    curves::Gains gains;
    gains.update (Compressor::getCurve (getDefaults()));
    CHECK (std::abs (Compressor::getAutoMakeupDecibels (gains) - 6.75f) < 0.1f);
    auto lifting = getDefaults();
    setCurve (lifting,
              { curves::makePoint (0.0f, 0.0f), curves::makePoint (curves::axisForDecibels (-40.0f), curves::axisForDecibels (-40.0f)),
                curves::makePoint (curves::axisForDecibels (0.0f), curves::axisForDecibels (6.0f)), curves::makePoint (1.0f, 1.0f) });
    gains.update (Compressor::getCurve (lifting));
    CHECK (std::abs (Compressor::getAutoMakeupDecibels (gains) + 3.0f) < 0.1f);

    // A quiet steady sound, which the curve leaves be, comes out 6.75 dB louder from its first sample, a loud part between
    // changing nothing of it after its release: no pumping.
    auto values = getDefaults();
    values[Compressor::autoMakeup] = 1.0f;
    values[Compressor::release] = 50.0f;
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);
    const auto quietThenLoud = [] (int t, int) { return steady (t, t >= 12000 && t < 24000 ? -6.0f : -46.0f); };
    const auto played = play (compressor, values, 48000, quietThenLoud);
    CHECK (std::abs (gainAt (played[0], 0, -46.0f) - 6.75f) < 0.1f);
    CHECK (std::abs (gainAt (played[0], 11999, -46.0f) - 6.75f) < 0.1f);
    CHECK (std::abs (gainAt (played[0], 47999, -46.0f) - 6.75f) < 0.1f);

    // The curve edited while it plays (to 2:1 over -12 dB, which takes 6 dB off 0 dB): the makeup glides to 3 dB, never a
    // step.
    auto edited = values;
    setCurve (edited, curves::makeCompression (-12.0f, 2.0f));
    Compressor gliding;
    gliding.prepare (testRate, testBlockSize);
    const auto out = playLinedUp (
        gliding, 24000, testBlockSize, [] (int t, int) { return steady (t, -46.0f); },
        [&values, &edited] (int done) -> const std::vector<float>& { return done < 4800 ? values : edited; });
    auto largestStep = 0.0f;

    for (int t = 1; t < 24000; ++t)
        largestStep = std::max (largestStep, std::abs (gainAt (out[0], t, -46.0f) - gainAt (out[0], t - 1, -46.0f)));

    CHECK (largestStep < 0.05f);
    CHECK (std::abs (gainAt (out[0], 23999, -46.0f) - 3.0f) < 0.1f);
}

TEST_CASE ("Compress's Hold keeps its reduction down after a burst, and lets a gate drawn on its curve open and close once on a tom")
{
    // A burst 20 dB over where the curve starts, then a quiet sound: held 100 ms, the reduction stays within half a decibel
    // for 100 ms after the burst ends, and then lets go; without, it lets go at once.
    constexpr int end = 9600;
    const auto burst = [] (int t, int) { return steady (t, t < end ? -6.0f : -46.0f); };
    const auto playWith = [&burst] (float hold)
    {
        auto values = getTestValues();
        values[Compressor::levelHold] = hold;
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        return play (compressor, values, end + 24000, burst)[0];
    };

    const auto held = playWith (100.0f);

    for (const auto after : { 0, 2400, 4799 })
        CHECK (std::abs (gainAt (held, end + after, -46.0f) + 15.0f) < 0.5f);

    CHECK (gainAt (held, end + 4800 + 7200, -46.0f) > -1.0f); // 150 ms after the hold: let go, its release 50 ms
    CHECK (gainAt (playWith (0.0f), end + 480, -46.0f) > -14.0f);

    // A tom decaying from -6 dB, through a gate that closes under -40 dB in a tenth of a millisecond and opens in one: without
    // a hold it closes at each crossing of the tom's wave through 0, and chatters; held 60 ms, it opens once and closes once,
    // 60 ms after the tom fell under -40 dB. The right channel carries a sound too quiet to open it, which shows the gain.
    constexpr float carrier = -100.0f;
    constexpr int hit = 4800;
    const auto tom = [] (int t, int channel)
    {
        if (channel == 1)
            return steady (t, carrier);

        const auto since = (double) (t - hit) / testRate;
        return t < hit ? 0.0f : (float) (0.5 * std::exp (-since / 0.15) * std::sin (juce::MathConstants<double>::twoPi * 100.0 * since));
    };

    REQUIRE (curves::findShape ("gate40") != nullptr);
    const auto gateWith = [&tom] (float hold)
    {
        auto values = getDefaults();
        setCurve (values, curves::findShape ("gate40")->points);
        values[Compressor::attack] = 0.1f;
        values[Compressor::release] = 1.0f;
        values[Compressor::levelHold] = hold;
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        auto gains = getGains (play (compressor, values, 48000, tom)[1], carrier);
        gains.erase (gains.begin(), gains.begin() + 480); // from 10 ms on, once it has shut on the quiet sound before the tom
        return gains;
    };

    const auto chattering = gateWith (0.0f), opened = gateWith (60.0f);
    CHECK (countCrossings (chattering, -10.0f) > 10);
    CHECK (countCrossings (opened, -10.0f) == 2);
    CHECK (opened[(size_t) hit] > -1.0f);        // 10 ms into the tom
    CHECK (opened[(size_t) hit - 481] < -10.0f); // shut: as far as its curve takes silence, 120 dB under full scale
}

TEST_CASE ("The gate shapes: under -40 dB and under -50 dB, after under -30 dB in the curve's menu")
{
    const auto& shapes = curves::getShapes();
    const auto at = [&shapes] (std::string_view name)
    {
        return std::distance (shapes.begin(),
                              std::find_if (shapes.begin(), shapes.end(), [name] (const curves::Shape& s) { return s.id == name; }));
    };

    REQUIRE (at ("gate30") < (std::ptrdiff_t) shapes.size());
    CHECK (at ("gate40") == at ("gate30") + 1);
    CHECK (at ("gate50") == at ("gate30") + 2);

    // The three, and only they, are gates, which the menu puts under their header by that mark, not by their names' words.
    for (const auto& shape : shapes)
    {
        CAPTURE (std::string (shape.id));
        CHECK (shape.isGate == (shape.id == "gate30" || shape.id == "gate40" || shape.id == "gate50"));
        CHECK (curves::findShape (shape.id) == &shape);
    }

    for (const auto& [name, under] : { std::pair ("gate40", -40.0f), std::pair ("gate50", -50.0f) })
    {
        CAPTURE (name);
        auto values = getDefaults();
        setCurve (values, curves::findShape (name)->points);
        CHECK (std::abs (getCurveGain (values, under + 1.0f)) < 0.1f);
        CHECK (getCurveGain (values, under - 2.0f) < -60.0f);
    }
}

//==============================================================================
// Transient, the third mode (roadmap step S6.3).
namespace
{
// Shaping transients at a punch, a sustain and a speed.
std::vector<float> getTransientValues (float punch, float sustain, float speed = 10.0f)
{
    auto values = getDefaults();
    values[Compressor::mode] = (float) Compressor::Mode::transient;
    values[Compressor::punch] = punch;
    values[Compressor::sustain] = sustain;
    values[Compressor::speed] = speed;
    return values;
}

// A drum hit on the left at a time, a 200 Hz tone from a level that dies away by 145 dB a second (to a thousandth in 60 ms
// times 6.9), and on the right a steady sound too quiet for the ear (transientCarrier), which shows the gain.
constexpr float transientCarrier = -100.0f;
constexpr int drumHit = 4800;

float drum (int t, int channel, float decibels)
{
    if (channel == 1)
        return steady (t, transientCarrier);

    const auto since = (double) (t - drumHit) / testRate;
    return t < drumHit
               ? 0.0f
               : toGain (decibels) * (float) (std::exp (-since / 0.06) * std::sin (juce::MathConstants<double>::twoPi * 200.0 * since));
}

// The gain each sample of a drum hit is turned by.
std::vector<float> shapeDrum (const std::vector<float>& values, float decibels)
{
    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);
    return getGains (play (compressor, values, drumHit + 24000, [decibels] (int t, int c) { return drum (t, c, decibels); })[1],
                     transientCarrier);
}
} // namespace

TEST_CASE ("Transient leaves a steady sine as it came at any level, whatever its punch and sustain")
{
    // After its first 100 ms (a sine starting is a hit), a tenth of a decibel at most, at -30 dB and at -6 dB.
    for (const auto decibels : { -30.0f, -6.0f })
    {
        for (const auto& [punch, sustain] :
             { std::pair (1.0f, 1.0f), std::pair (-1.0f, -1.0f), std::pair (1.0f, -1.0f), std::pair (-1.0f, 1.0f) })
        {
            CAPTURE (decibels);
            CAPTURE (punch);
            CAPTURE (sustain);
            Compressor compressor;
            compressor.prepare (testRate, testBlockSize);
            const auto played =
                play (compressor, getTransientValues (punch, sustain), 24000, [decibels] (int t, int) { return sine (t, decibels); });
            const auto out = getToneLevel (played[0], 4800, 24000, 440.0, testRate);
            CHECK (std::abs (20.0 * std::log10 (out) - decibels) < 0.1);
        }
    }
}

TEST_CASE ("Transient turns a drum hit's attack up or down by its punch, and its tail by its sustain, the same at any level")
{
    for (const auto decibels : { -30.0f, -6.0f })
    {
        CAPTURE (decibels);

        // Its first 5 ms (once the gain has glided there, from 2 ms): 14 to 16 dB up at +100 %, as far down at -100 %.
        const auto up = shapeDrum (getTransientValues (1.0f, 0.0f), decibels);
        const auto down = shapeDrum (getTransientValues (-1.0f, 0.0f), decibels);
        const auto from = drumHit + 96, to = drumHit + 240;
        INFO ("punch +100 %: " << meanOf (up, from, to) << " dB; -100 %: " << meanOf (down, from, to) << " dB");
        CHECK (meanOf (up, from, to) > 14.0f);
        CHECK (meanOf (up, from, to) < 16.0f);
        CHECK (meanOf (down, from, to) < -14.0f);
        CHECK (meanOf (down, from, to) > -16.0f);

        // Its tail, from 100 to 300 ms: 12 dB or more up at +100 %, as far down at -100 %; the attack's punch over by then.
        const auto longer = shapeDrum (getTransientValues (0.0f, 1.0f), decibels);
        const auto shorter = shapeDrum (getTransientValues (0.0f, -1.0f), decibels);
        const auto tailFrom = drumHit + 4800, tailTo = drumHit + 14400;
        INFO ("sustain +100 %: " << meanOf (longer, tailFrom, tailTo) << " dB; -100 %: " << meanOf (shorter, tailFrom, tailTo) << " dB");
        CHECK (meanOf (longer, tailFrom, tailTo) >= 12.0f);
        CHECK (meanOf (shorter, tailFrom, tailTo) <= -12.0f);
        CHECK (std::abs (meanOf (longer, drumHit + 96, drumHit + 240)) < 1.0f); // no sustain in the attack
        CHECK (std::abs (meanOf (up, tailFrom + 4800, tailTo)) < 1.0f);         // nor punch in the tail
    }
}

TEST_CASE ("Transient's Speed sets how much of a hit counts as its attack")
{
    // The punch 20 to 30 ms into the hit: little at a speed of 2 ms, most of it at 50 ms.
    const auto at = [] (float speed)
    {
        const auto gains = shapeDrum (getTransientValues (1.0f, 0.0f, speed), -12.0f);
        return meanOf (gains, drumHit + 960, drumHit + 1440);
    };

    INFO ("2 ms: " << at (2.0f) << " dB; 10 ms: " << at (10.0f) << " dB; 50 ms: " << at (50.0f) << " dB");
    CHECK (at (2.0f) < at (10.0f));
    CHECK (at (10.0f) < at (50.0f));
    CHECK (at (2.0f) < 3.0f);
    CHECK (at (50.0f) > 12.0f);
}

TEST_CASE ("Transient's punch, sustain and mode move without a click")
{
    // Drum hits every 250 ms; its punch and sustain turned from one end to the other, then the mode switched between Compress
    // (turning the hits down) and Transient, a block at a time at random places: the gain never steps more than its
    // glide of a millisecond takes it, at most a decibel from one sample to the next across its whole range of 48 dB.
    const auto hits = [] (int t, int channel) { return drum (drumHit + t % 12000, channel, -6.0f); };
    auto compressing = getTestValues();
    auto pushing = getTransientValues (1.0f, 1.0f), pulling = getTransientValues (-1.0f, -1.0f);

    for (auto* values : { &compressing, &pushing, &pulling })
        (*values)[Compressor::release] = 50.0f;

    const auto valuesAt = [&] (int done) -> const std::vector<float>&
    {
        const auto block = done / testBlockSize;
        return block % 7 == 3 ? compressing : block % 3 == 0 ? pushing : pulling;
    };

    Compressor compressor;
    compressor.prepare (testRate, testBlockSize);
    const auto gains = getGains (playLinedUp (compressor, 96000, testBlockSize, hits, valuesAt)[1], transientCarrier);
    auto largest = 0.0f;
    auto where = 0;

    for (int t = 1; t < (int) gains.size(); ++t)
    {
        if (const auto step = std::abs (gains[(size_t) t] - gains[(size_t) t - 1]); step > largest)
        {
            largest = step;
            where = t;
        }
    }

    INFO ("the largest step: " << largest << " dB at " << where);
    CHECK (largest < 1.0f);
}

TEST_CASE ("Transient hears its own sound, never a key, and its meters show how far it turned up and down")
{
    // A loud key changes nothing: what it plays with one is what it plays without, sample for sample.
    const auto values = getTransientValues (1.0f, -1.0f);
    const auto sound = [] (int t, int c) { return drum (t, c, -12.0f); };
    Compressor keyed, alone;
    keyed.prepare (testRate, testBlockSize);
    alone.prepare (testRate, testBlockSize);
    const auto withKey = playLinedUp (keyed, 24000, testBlockSize, sound, always (values), [] (int t, int) { return steady (t, -6.0f); });
    CHECK (withKey == playLinedUp (alone, 24000, testBlockSize, sound, always (values)));
    CHECK (alone.getBoostMeter().take() > 12.0f);
    CHECK (alone.getReductionMeter().take() > 6.0f);
    CHECK (alone.getLatencySamples() == Compressor::getDriveLatency());
}

TEST_CASE ("The compressor plays the same in blocks of 32 as of 512 samples in each of its modes, its look-ahead and hold on")
{
    const auto hits = [] (int t, int channel) { return drum (drumHit + t % 12000, channel, -6.0f) + 0.1f * sine (t, -20.0f); };
    auto compressing = getTestValues();
    compressing[Compressor::lookahead] = 3.0f;
    compressing[Compressor::levelHold] = 40.0f;
    compressing[Compressor::autoMakeup] = 1.0f;
    auto ducking = getDuckValues();
    ducking[Compressor::hold] = 30.0f;
    auto shaping = getTransientValues (0.7f, -0.6f, 20.0f);

    for (const auto* values : { &compressing, &ducking, &shaping })
    {
        CAPTURE ((int) Compressor::getMode ((*values)[Compressor::mode]));
        const auto inBlocksOf = [values, &hits] (int blockSize)
        {
            const auto compressor = makeFor (*values);
            return playLinedUp (*compressor, 48000, blockSize, hits, always (*values), hits);
        };

        CHECK (inBlocksOf (32) == inBlocksOf (512));
    }
}

//==============================================================================
// The review's round on step S6.3: changes of mode with sound on its way, the gates' presets, the look-ahead's automation,
// the copy for the mix, and Transient's ear.
namespace
{
// The gain of what comes out against what came in over the millisecond up to each sample, in decibels, for a steady sine
// in at an amplitude (its RMS in a whole number of its cycles).
std::vector<float> getMillisecondGains (const std::vector<float>& out, float amplitude)
{
    constexpr int window = 48;
    std::vector<float> gains (out.size(), 0.0f);
    auto squares = 0.0;

    for (size_t i = 0; i < out.size(); ++i)
    {
        squares += (double) out[i] * out[i];

        if (i >= (size_t) window)
            squares -= (double) out[i - window] * out[i - window];

        const auto rms = std::sqrt (std::max (0.0, squares) / window);
        gains[i] = (float) (20.0 * std::log10 (std::max (1.0e-9, rms) / (amplitude / std::sqrt (2.0))));
    }

    return gains;
}

// A Compressor's settings in each of its modes: Compress taking 15 dB off a sine at -6 dB, Duck under its own sound 9 dB
// down, Transient turning a steady sine neither way; and the mode and look-ahead it was made for.
std::vector<float> getModeValues (Compressor::Mode mode, float lookaheadMilliseconds)
{
    auto values = getTestValues();
    values[Compressor::mode] = (float) mode;
    values[Compressor::lookahead] = lookaheadMilliseconds;
    values[Compressor::threshold] = -30.0f;
    values[Compressor::depth] = 9.0f;
    values[Compressor::hold] = 0.0f;
    values[Compressor::releaseCurve] = 0.0f;
    return values;
}
} // namespace

namespace
{
// The gain of what comes out against what came in over a window up to each sample, in decibels, for a steady sine in at an
// amplitude whose cycles fill the window whole.
std::vector<float> getWindowGains (const std::vector<float>& out, float amplitude, int window)
{
    std::vector<float> gains (out.size(), 0.0f);
    auto squares = 0.0;

    for (size_t i = 0; i < out.size(); ++i)
    {
        squares += (double) out[i] * out[i];

        if (i >= (size_t) window)
            squares -= (double) out[i - (size_t) window] * out[i - (size_t) window];

        const auto rms = std::sqrt (std::max (0.0, squares) / window);
        gains[i] = (float) (20.0 * std::log10 (std::max (1.0e-9, rms) / (amplitude / std::sqrt (2.0))));
    }

    return gains;
}

// Every run of modes, each different from the one before, of a length.
std::vector<std::vector<Compressor::Mode>> getRunsOfModes (int length)
{
    using Mode = Compressor::Mode;
    std::vector<std::vector<Mode>> runs { {} };

    for (int step = 0; step < length; ++step)
    {
        std::vector<std::vector<Mode>> longer;

        for (const auto& run : runs)
            for (const auto mode : { Mode::compress, Mode::duck, Mode::transient })
                if (run.empty() || run.back() != mode)
                {
                    longer.push_back (run);
                    longer.back().push_back (mode);
                }

        runs = longer;
    }

    return runs;
}
} // namespace

TEST_CASE ("Changes of mode by automation, one or many in a row however close, keep between the modes' levels and never step")
{
    // A sine at -6 dB, 300 ms in one mode, then two to five modes in a row, a millisecond, 3 ms or 7 ms each, a lane moving the
    // mode between blocks, then 300 ms in the last. Made for Duck (10 ms on its way), or for Compress with a 5 ms look-ahead.
    // Each sample is turned by the mode it came in under, by that mode's gain for it, and the two gains are faded between over
    // 5 ms about each change: so the level, each half millisecond, stays between the lowest and the highest of the modes'
    // settled levels, give or take a decibel (a burst of Duck's whole depth, or a dip of both modes' gains, once came of two
    // changes within its delay), and no sample's gain is further from the one before than the faster of the modes' own moves
    // and the fade's make (a step of 6 dB once came at each change into Duck). The right channel carries a sound too quiet to
    // hear, which shows the gain sample by sample.
    using Mode = Compressor::Mode;
    constexpr float amplitude = 0.5011872f, carrier = -100.0f; // -6 dB
    constexpr int blockSize = 48, settle = 300 * blockSize;
    const auto sound = [] (int t, int channel)
    {
        return channel == 1 ? steady (t, carrier)
                            : amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * 4000.0 * t / testRate);
    };

    // The fastest move of the modes' own here: Compress's 1 ms attack over its 15 dB (from 0 dB, as Transient leaves it), and
    // the fade's share of the 15 dB between the two furthest levels a sample.
    const auto fastest = 15.0f * (1.0f - std::exp (-1.0f / 48.0f)) + 15.0f / (0.005f * (float) testRate) + 0.01f;

    for (const auto& [made, lookahead] : { std::pair (Mode::duck, 0.0f), std::pair (Mode::compress, 5.0f) })
    {
        // Each mode's settled level here, alone.
        std::map<Mode, float> settled;

        for (const auto mode : { Mode::compress, Mode::duck, Mode::transient })
        {
            const auto values = getModeValues (mode, lookahead);
            const auto compressor = makeFor (getModeValues (made, lookahead));
            settled[mode] = getWindowGains (playLinedUp (*compressor, settle, blockSize, sound, always (values))[0], amplitude, 24).back();
        }

        CHECK (settled[Mode::compress] == doctest::Approx (-15.0f).epsilon (0.05));
        CHECK (settled[Mode::duck] == doctest::Approx (-9.0f).epsilon (0.05));
        CHECK (std::abs (settled[Mode::transient]) < 0.2f);

        for (const auto changes : { 1, 3, 4 })
        {
            for (const auto& run : getRunsOfModes (changes + 1))
            {
                for (const auto apart : { 1, 3, 7 }) // in milliseconds: blocks
                {
                    std::vector<std::vector<float>> valuesOf;

                    for (const auto mode : run)
                        valuesOf.push_back (getModeValues (mode, lookahead));

                    const auto valuesAt = [&valuesOf, apart] (int done) -> const std::vector<float>&
                    {
                        const auto block = done / blockSize - settle / blockSize;
                        return valuesOf[(size_t) std::clamp (block < 0 ? 0 : 1 + block / apart, 0, (int) valuesOf.size() - 1)];
                    };

                    const auto numSamples = 2 * settle + (int) run.size() * apart * blockSize;
                    const auto compressor = makeFor (getModeValues (made, lookahead));
                    const auto played = playLinedUp (*compressor, numSamples, blockSize, sound, valuesAt);
                    const auto levels = getWindowGains (played[0], amplitude, 24);
                    const auto gains = getGains (played[1], carrier);
                    auto low = 1000.0f, high = -1000.0f;

                    for (const auto mode : run)
                    {
                        low = std::min (low, settled[mode] - 1.0f);
                        high = std::max (high, settled[mode] + 1.0f);
                    }

                    auto outside = 0.0f, step = 0.0f;
                    auto whereOutside = 0, whereStep = 0;

                    for (int t = settle - 2400; t < numSamples; ++t)
                    {
                        if (const auto off = std::max (low - levels[(size_t) t], levels[(size_t) t] - high); off > outside)
                        {
                            outside = off;
                            whereOutside = t - settle;
                        }

                        if (const auto moved = std::abs (gains[(size_t) t] - gains[(size_t) t - 1]); moved > step)
                        {
                            step = moved;
                            whereStep = t - settle;
                        }
                    }

                    juce::String modes;

                    for (const auto mode : run)
                        modes << (int) mode << " ";

                    INFO ("made for " << (int) made << ", modes " << modes << apart << " ms apart: " << outside << " dB outside at "
                                      << whereOutside << ", a step of " << step << " dB at " << whereStep);
                    CHECK (outside < 1.0e-3f);
                    CHECK (step <= fastest);
                }
            }
        }
    }
}

TEST_CASE ("Into Compress on a device made for Duck, with Auto Makeup on, the make-up glides in: no step")
{
    // Its first Compress block set its make-up where it is set after the hand-over had read it as none: a step of the whole
    // automatic make-up, 6.75 dB for the default curve.
    constexpr float carrier = -100.0f;
    auto ducking = getDefaults();
    ducking[Compressor::mode] = (float) Compressor::Mode::duck;
    ducking[Compressor::threshold] = -12.0f; // a quiet sound doesn't duck
    auto compressing = ducking;
    compressing[Compressor::mode] = (float) Compressor::Mode::compress;
    compressing[Compressor::autoMakeup] = 1.0f;
    const auto quiet = [] (int t, int channel) { return steady (t, channel == 1 ? carrier : -46.0f); };
    const auto compressor = makeFor (ducking);
    const auto gains = getGains (playLinedUp (*compressor, 48000, testBlockSize, quiet, [&] (int done) -> const std::vector<float>&
                                              { return done < 9600 ? ducking : compressing; })[1],
                                 carrier);
    auto largest = 0.0f;

    for (size_t t = 1; t < gains.size(); ++t)
        largest = std::max (largest, std::abs (gains[t] - gains[t - 1]));

    INFO ("the largest step " << largest << " dB");
    CHECK (largest < 0.1f);
    CHECK (gains.back() == doctest::Approx (6.75f).epsilon (0.02));
}

TEST_CASE ("Into Compress on a device made for Duck, its glides start where Compress starts, at the Makeup set then")
{
    // Duck plays none of Compress's glides, and its blocks don't start them: Compress's first block starts them where they are
    // set, before the hand-over reads the makeup. So the hand-over finds the makeup whole, and Compress's gain goes on from
    // Duck's 0 dB by a reduction of all of it, which it lets go of; and what the Makeup was while Duck played changes nothing.
    // Started at Duck's first block, the makeup glide would have been where Duck began, 0 dB, in the second.
    constexpr float carrier = -100.0f;
    auto ducking = getDefaults();
    ducking[Compressor::mode] = (float) Compressor::Mode::duck;
    ducking[Compressor::threshold] = -12.0f; // a quiet sound doesn't duck
    ducking[Compressor::makeup] = 6.0f;
    auto duckingAtNone = ducking;
    duckingAtNone[Compressor::makeup] = 0.0f;
    auto compressing = ducking;
    compressing[Compressor::mode] = (float) Compressor::Mode::compress;
    const auto quiet = [] (int t, int channel) { return steady (t, channel == 1 ? carrier : -46.0f); };

    const auto playFrom = [&] (const std::vector<float>& ducked, float& reduction)
    {
        const auto compressor = makeFor (ducked);
        const auto played = playLinedUp (*compressor, 48000, testBlockSize, quiet,
                                         [&] (int done) -> const std::vector<float>& { return done < 9600 ? ducked : compressing; });
        reduction = compressor->getReductionMeter().take();
        return played;
    };

    auto reduction = 0.0f, reductionFromNone = 0.0f;
    const auto played = playFrom (ducking, reduction);
    const auto playedFromNone = playFrom (duckingAtNone, reductionFromNone);

    CHECK (reduction == doctest::Approx (6.0f).epsilon (0.01));
    CHECK (reductionFromNone == reduction);
    CHECK (played == playedFromNone);
    CHECK (getGains (played[1], carrier).back() == doctest::Approx (6.0f).epsilon (0.01));
}

TEST_CASE ("Duck's Release under a millisecond lets go over a millisecond: no click")
{
    // Its Release's floor is a tenth of a millisecond, for Compress's gates; Duck letting its whole depth go that fast took
    // it back in five samples.
    auto values = getDuckValues();
    values[Compressor::release] = 0.1f;
    const auto ducked = duckUnder (values, 9600, [] (int t) { return t < 4800; });
    auto largest = 0.0f;

    for (size_t t = 4800; t < ducked.size(); ++t)
        largest = std::max (largest, std::abs (ducked[t] - ducked[t - 1]));

    INFO ("the largest step as it lets go: " << largest << " dB");
    CHECK (largest <= 15.0f / 48.0f + 0.01f); // its 15 dB over a millisecond at least
    CHECK (ducked.back() < 0.01f);
}

TEST_CASE ("Drum Gate lets a drum hit's start through whole, and holds bleed 30 dB down or more before it")
{
    // The preset as it ships: a hit at -6 dB over bleed at -45 dBFS (another drum's, a steady tone here). A gate opens at its
    // Release, from as far down as the curve takes the bleed: opening in 5 ms, the hit lost its first milliseconds.
    const auto file = phazite::test::getFactoryPresetsFolder().getChildFile ("Compressor/Gate/Drum Gate.phazitepreset");
    REQUIRE (file.existsAsFile());
    const auto preset = juce::JSON::parse (file);
    const auto* saved = preset["device"]["parameters"].getDynamicObject();
    REQUIRE (saved != nullptr);
    auto values = getDefaults();

    for (size_t i = 0; i < values.size(); ++i)
        if (const auto& id = Compressor::info.parameters[i].id; saved->hasProperty (juce::Identifier (juce::String (id.data(), id.size()))))
            values[i] = phazite::readSavedValue (Compressor::info.parameters[i], saved->getProperty (juce::String (id.data(), id.size())));

    REQUIRE (values[Compressor::release] < 1.0f);
    const auto bleed = [] (int t)
    { return toGain (-45.0f) * (float) std::sin (juce::MathConstants<double>::twoPi * 1300.0 * t / testRate); };
    const auto in = [&bleed] (int t, int) { return drum (t, 0, -6.0f) + bleed (t); };
    const auto compressor = makeFor (values);
    const auto played = playLinedUp (*compressor, drumHit + 4800, testBlockSize, in, always (values));
    const auto levelOf = [] (const std::function<float (int)>& sound, int from, int to)
    {
        auto squares = 0.0;

        for (auto t = from; t < to; ++t)
            squares += (double) sound (t) * sound (t);

        return 10.0 * std::log10 (std::max (1.0e-30, squares / (to - from)));
    };

    const auto out = [&played] (int t) { return played[0][(size_t) t]; };
    const auto came = [&in] (int t) { return in (t, 0); };
    const auto hitIn = levelOf (came, drumHit, drumHit + 96), hitOut = levelOf (out, drumHit, drumHit + 96);
    const auto bleedIn = levelOf (came, drumHit - 2400, drumHit - 480), bleedOut = levelOf (out, drumHit - 2400, drumHit - 480);
    INFO ("the hit's first 2 ms: " << hitOut - hitIn << " dB; the bleed before it: " << bleedOut - bleedIn << " dB");
    CHECK (std::abs (hitOut - hitIn) < 1.0);
    CHECK (bleedOut - bleedIn < -30.0);
}

TEST_CASE ("Automation of the Look-Ahead through a fast attack leaves no step bigger than the attack's own")
{
    // Bursts 20 dB over where the curve starts every 100 ms, a 1 ms attack; the look-ahead jumping between 2 and 8 ms every
    // few blocks. The place the gain is read from glides an eighth of a sample a sample, so that the gain moves at most an
    // eighth faster than it would (and a little more, read between two samples): it was read from another time at each
    // block, a step of several decibels.
    constexpr float carrier = -100.0f;
    const auto bursts = [] (int t, int channel)
    { return channel == 1 ? steady (t, carrier) : ((t % 4800) < 2400 ? steady (t, -6.0f) : 0.0f); };
    auto made = getTestValues();
    made[Compressor::lookahead] = 8.0f;
    auto shorter = made, steadyAhead = made;
    shorter[Compressor::lookahead] = 2.0f;
    steadyAhead[Compressor::lookahead] = 5.0f;

    const auto largestStep = [&] (const std::function<const std::vector<float>&(int)>& valuesAt)
    {
        const auto compressor = makeFor (made);
        const auto gains = getGains (playLinedUp (*compressor, 48000, 64, bursts, valuesAt)[1], carrier);
        auto largest = 0.0f;

        for (size_t t = 4800; t < gains.size(); ++t)
            largest = std::max (largest, std::abs (gains[t] - gains[t - 1]));

        return largest;
    };

    const auto attacks = largestStep (always (steadyAhead));
    const auto automated =
        largestStep ([&made, &shorter] (int done) -> const std::vector<float>& { return (done / (64 * 5)) % 2 == 0 ? made : shorter; });
    INFO ("the attack's largest step " << attacks << " dB, with the look-ahead automated " << automated << " dB");
    CHECK (attacks > 0.1f);
    CHECK (automated <= attacks * 1.2f); // an eighth faster at most, and what reading between two samples adds
}

TEST_CASE ("With a Look-Ahead, the copy for the mix comes as late as the sound: a curve that changes nothing nulls at 50 % mix")
{
    namespace probe = phazite::test::probe;
    probe::Device device (Compressor::info);
    setCurve (device.values, curves::findShape ("noCompression")->points);
    device.values[Compressor::lookahead] = 5.0f;
    device.values[Compressor::mix] = 0.5f;
    device.prepare (testRate, 480);
    const auto latency = device.getLatencySamples();
    REQUIRE (latency == Compressor::getDriveLatency() + 240);
    const auto in = probe::makeNoise (480 * 20, 23, 0.25f);
    const auto out = device.played (in, 480);
    auto largest = 0.0;

    for (int i = latency; i < out.getNumSamples(); ++i)
        largest = std::max (largest, (double) std::abs (out.getSample (0, i) - in.getSample (0, i - latency)));

    CHECK (largest < 1.0e-5);
}

TEST_CASE ("Changing to Transient in the middle of a sound starts its ear at the level it has: no burst of gain, no click")
{
    // Its followers run in Transient alone now; switched to it, they start at the level its ear hears, so that a steady sine
    // doesn't read as a hit (which turned it up or down by its punch for tens of milliseconds) and a drum loop doesn't click.
    constexpr int change = 40 * testBlockSize;
    auto compressing = getDefaults();
    setCurve (compressing, curves::findShape ("noCompression")->points);
    const auto shaping = getTransientValues (1.0f, 1.0f);

    {
        constexpr float amplitude = 0.25f;
        const auto tone = [] (int t) { return amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * t / testRate); };
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        const auto out = playInBlocks (compressor, change + 9600, testBlockSize, tone,
                                       [&] (int done) -> const std::vector<float>& { return done < change ? compressing : shaping; });
        const auto gains = getMillisecondGains (out, amplitude);
        auto furthest = 0.0f;
        auto where = 0;

        for (int t = change - 480; t < (int) gains.size(); ++t)
        {
            if (std::abs (gains[(size_t) t]) > furthest)
            {
                furthest = std::abs (gains[(size_t) t]);
                where = t - change;
            }
        }

        INFO ("the sine moved by " << furthest << " dB, " << where << " samples after the change: " << gains[(size_t) (change + where)]);
        CHECK (furthest < 0.5f);
    }

    {
        constexpr float carrier = -100.0f;
        const auto loop = [] (int t, int channel) { return drum (drumHit + (t + 3000) % 12000, channel, -6.0f); };
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        const auto gains =
            getGains (playLinedUp (compressor, change + 24000, testBlockSize, loop,
                                   [&] (int done) -> const std::vector<float>& { return done < change ? compressing : shaping; })[1],
                      carrier);
        auto largest = 0.0f;

        for (int t = change - 480; t < change + 960; ++t)
            largest = std::max (largest, std::abs (gains[(size_t) t] - gains[(size_t) t - 1]));

        INFO ("the largest step about the change: " << largest << " dB");
        CHECK (largest < 1.0f);
    }
}

TEST_CASE ("Asleep on silence after a phrase, the compressor plays the next as one that never slept does, in each of its modes")
{
    // Its runner lets it sleep once what comes in and what it plays have been silent for as long as the tail it reports
    // (engine/nodes/DeviceRunner.cpp), and doesn't reset it as it wakes; a render never lets it sleep. With no tail, it slept
    // a quarter of a second in, its gain standing where it was: with a Release of 2 s, the next phrase came in turned down by
    // what it held, live only. Its tail now covers its gain's way back.
    using phazite::engine::DeviceRunner;
    constexpr int blockSize = 480, phrase = 24000, silence = 144000; // half a second, three seconds
    const auto sound = [] (int t)
    {
        const auto playing = t < phrase || t >= phrase + silence;
        return playing ? toGain (-6.0f) * (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * t / testRate) : 0.0f;
    };

    auto compressing = getTestValues(), ducking = getDuckValues(), shaping = getTransientValues (1.0f, 1.0f);

    for (auto* values : { &compressing, &ducking, &shaping })
    {
        (*values)[Compressor::release] = 2000.0f;
        CAPTURE ((int) Compressor::getMode ((*values)[Compressor::mode]));

        const auto playThrough = [&] (bool rendering, std::uint64_t& worked)
        {
            DeviceRunner runner (Compressor::info, std::make_unique<Compressor>());
            runner.prepare (testRate, blockSize);
            juce::AudioBuffer<float> buffer (2, blockSize);
            DeviceRunner::Block block;
            block.values = *values;
            block.isPlaying = true;
            block.isRendering = rendering;
            std::vector<float> out;

            for (int done = 0; done < 2 * phrase + silence; done += blockSize)
            {
                for (int i = 0; i < blockSize; ++i)
                    for (int channel = 0; channel < 2; ++channel)
                        buffer.setSample (channel, i, sound (done + i));

                runner.process (buffer, 0, blockSize, block);
                out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + blockSize);
            }

            worked = runner.getBlocksWorked();
            return out;
        };

        std::uint64_t workedLive = 0, workedRendered = 0;
        const auto live = playThrough (false, workedLive), rendered = playThrough (true, workedRendered);
        auto largest = 0.0f;

        for (size_t i = (size_t) (phrase + silence); i < live.size(); ++i)
            largest = std::max (largest, std::abs (live[i] - rendered[i]));

        INFO ("the next phrase differs by " << largest << "; worked " << workedLive << " blocks live, " << workedRendered << " rendered");
        CHECK (largest < 1.0e-5f);
    }

    // Ducking, its tail is its Hold and Release, 2 s: it sleeps through the rest of the silence.
    Compressor duck;
    duck.prepare (testRate, blockSize);
    play (duck, ducking, 4800, [] (int t, int) { return steady (t, -6.0f); });
    CHECK (duck.getTailSeconds() == doctest::Approx (2.0 + 0.002 + 0.01).epsilon (0.01));
}

TEST_CASE ("The compressor's tail covers its gain's way back, and is a gate's, an Opto's and Transient's own, at most 10 s")
{
    const auto tailOf = [] (const std::vector<float>& values)
    {
        Compressor compressor;
        compressor.prepare (testRate, testBlockSize);
        play (compressor, values, testBlockSize, [] (int t, int) { return steady (t, -6.0f); });
        return compressor.getTailSeconds();
    };

    // Compress at its defaults: its Release, 120 ms, across its curve's span (a few tenths of a second).
    const auto atFirst = tailOf (getDefaults());
    CHECK (atFirst > 0.3);
    CHECK (atFirst < 1.5);

    // Held 200 ms: as much longer; a gate, whose curve spans more than 100 dB, longer still; Opto's slow stage, longer again.
    auto held = getDefaults();
    held[Compressor::levelHold] = 200.0f;
    CHECK (tailOf (held) == doctest::Approx (atFirst + 0.2).epsilon (0.01));
    auto gate = getDefaults();
    setCurve (gate, curves::findShape ("gate40")->points);
    CHECK (tailOf (gate) > atFirst);
    auto opto = getDefaults();
    opto[Compressor::character] = (float) Compressor::Character::opto;
    CHECK (tailOf (opto) > 5.0 * atFirst);

    // At most 10 s; Transient's: its long follower's fall, about 4 s.
    auto slow = getDefaults();
    slow[Compressor::release] = 2000.0f;
    CHECK (tailOf (slow) == doctest::Approx (Compressor::maxTailSeconds));
    CHECK (tailOf (getTransientValues (0.5f, 0.5f)) == doctest::Approx (4.09).epsilon (0.01));
}

namespace
{
// Plays a fresh compressor through phases, each so many blocks with its values, and returns what comes out of both channels
// in a row. The sound comes in from a block on, silence before it: noise in bursts over a low tone, louder than the default
// curve's corner, with highs for a high cut to take out and hits for Transient to shape.
std::vector<float> playPhases (const std::vector<std::pair<std::vector<float>, int>>& phases, int soundFromBlock)
{
    Compressor compressor;
    compressor.takeValuesBeforePrepare (phases.front().first);
    compressor.prepare (testRate, testBlockSize);
    juce::Random random (11);
    juce::AudioBuffer<float> buffer (2, testBlockSize);
    std::vector<float> played;
    int block = 0;

    for (const auto& [values, blocks] : phases)
    {
        for (int b = 0; b < blocks; ++b, ++block)
        {
            for (int i = 0; i < testBlockSize; ++i)
            {
                const auto t = block * testBlockSize + i;
                const auto burst = std::exp (-(float) (t % 6000) / 900.0f) * 0.8f;
                const auto noise = random.nextFloat() * 2.0f - 1.0f;
                const auto sound = block >= soundFromBlock ? burst * noise + 0.1f * std::sin (0.03f * (float) t) : 0.0f;
                buffer.setSample (0, i, sound);
                buffer.setSample (1, i, 0.7f * sound);
            }

            float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
            devices::ProcessContext context;
            context.channels = channels;
            context.numChannels = 2;
            context.numSamples = testBlockSize;
            context.parameters = values;
            compressor.process (context);

            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < testBlockSize; ++i)
                    played.push_back (buffer.getSample (channel, i));
        }
    }

    return played;
}

bool areSame (const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::equal (a.begin(), a.end(), b.begin(), [] (float x, float y) { return juce::exactlyEqual (x, y); });
}

std::vector<float> with (std::vector<float> values, int parameter, float value)
{
    values[(size_t) parameter] = value;
    return values;
}
} // namespace

// What the compressor works out once and keeps (its filters' coefficients, its followers' and its reduction's times) is
// worked out again whenever what it comes from changes, even while it isn't used: a compressor that plays as another that
// was set so from the start, to the bit, and unlike one that kept the old value.
TEST_CASE ("The key's high cut set while the compressor hears nothing, or while it is off, plays as one set so from the start")
{
    // Silence while it is set at first and while it is off: nothing differs in what it holds but how it is set.
    const auto defaults = getDefaults();
    const auto at = [&] (float hertz) { return with (defaults, Compressor::keyHighCut, hertz); };
    const auto off = at (20000.0f);
    const auto moved = playPhases ({ { at (200.0f), 20 }, { off, 20 }, { at (8000.0f), 200 } }, 40);
    const auto setSo = playPhases ({ { at (8000.0f), 20 }, { off, 20 }, { at (8000.0f), 200 } }, 40);
    const auto kept = playPhases ({ { at (200.0f), 20 }, { off, 20 }, { at (200.0f), 200 } }, 40);
    CHECK (areSame (moved, setSo));
    CHECK (! areSame (moved, kept));
}

TEST_CASE ("Transient's Speed set while the compressor compresses plays as one set so from the start")
{
    // Speed is Transient's alone: Compress plays alike at any. Transient punches and holds back what follows, for Speed to
    // matter.
    const auto shaping = with (with (getDefaults(), Compressor::punch, 0.6f), Compressor::sustain, -0.4f);
    const auto speedAt = [&] (float milliseconds, Compressor::Mode mode)
    { return with (with (shaping, Compressor::speed, milliseconds), Compressor::mode, (float) mode); };
    const auto compress = Compressor::Mode::compress, transient = Compressor::Mode::transient;
    const auto moved =
        playPhases ({ { speedAt (5.0f, compress), 40 }, { speedAt (40.0f, compress), 40 }, { speedAt (40.0f, transient), 200 } }, 0);
    const auto setSo = playPhases ({ { speedAt (40.0f, compress), 80 }, { speedAt (40.0f, transient), 200 } }, 0);
    const auto kept = playPhases ({ { speedAt (5.0f, compress), 80 }, { speedAt (5.0f, transient), 200 } }, 0);
    CHECK (areSame (moved, setSo));
    CHECK (! areSame (moved, kept));
}

TEST_CASE ("The Opto character after its release was moved under another character plays as one set so from the start")
{
    // Silence under VCA, which turns nothing down then at any release: what it holds is the same, however it was set.
    const auto releaseAt = [] (float milliseconds, Compressor::Character character)
    { return with (with (getDefaults(), Compressor::release, milliseconds), Compressor::character, (float) character); };
    const auto vca = Compressor::Character::vca, opto = Compressor::Character::opto;
    const auto moved =
        playPhases ({ { releaseAt (50.0f, vca), 20 }, { releaseAt (600.0f, vca), 20 }, { releaseAt (600.0f, opto), 200 } }, 40);
    const auto setSo = playPhases ({ { releaseAt (600.0f, vca), 40 }, { releaseAt (600.0f, opto), 200 } }, 40);
    const auto kept = playPhases ({ { releaseAt (50.0f, vca), 40 }, { releaseAt (50.0f, opto), 200 } }, 40);
    CHECK (areSame (moved, setSo));
    CHECK (! areSame (moved, kept));
}
