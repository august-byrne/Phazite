// SPDX-License-Identifier: AGPL-3.0-or-later
// The Reverb's Impulse space (src/devices/reverb/Reverb.h, ImpulseResponse.h, ImpulseSpace.h): its shapes, Reverse and Gate;
// a sound taken in (at the engine's rate, its silence at the start trimmed, its level made even, cut at ten seconds, one side
// or two); what Size and Decay make of it; that it plays from the first sample, at no latency, exactly the response; that a
// Decay or a Size moved while it plays glides without a click, live and in a render, and what it let go of is freed off the
// audio thread; and its tail and reset. In a project: a sound file put on it as an undo step, copied into the project, saved
// and opened with it, carried by its preset, and a missing one silent.
#include "DspProbe.h"
#include "SongCheck.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UndoCheck.h"
#include "devices/delay/Delay.h"
#include "devices/dsp/Filters.h"
#include "devices/dsp/Random.h"
#include "devices/reverb/ImpulseResponse.h"
#include "devices/reverb/ImpulseSpace.h"
#include "devices/reverb/Reverb.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"
#include "song/arrangement/internal/AudioWork.h"
#include "song/base/internal/Schema.h"
#include "song/commands/internal/Undo.h"
#include "song/devices/DeviceHandle.h"
#include "song/devices/internal/DeviceFiles.h"
#include "song/devices/internal/DeviceHandle.h"
#include "song/devices/internal/Parameters.h"
#include "song/devices/internal/ReverbSound.h"
#include "song/presets/internal/Presets.h"
#include "song/project/internal/ProjectContext.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace
{
namespace devices = phazite::devices;
namespace probe = phazite::test::probe;
namespace impulse = devices::impulse;
using devices::ImpulseSpace;
using devices::Reverb;
constexpr double rate = 48000.0;

std::vector<float> getDefaults()
{
    std::vector<float> values;

    for (const auto& parameter : Reverb::info.parameters)
        values.push_back (parameter.defaultValue);

    return values;
}

// The Impulse space, all of it wet, with nothing cut and no pre-delay: what comes out is the response's.
std::vector<float> inImpulse (impulse::Source source, float decay, float size = 0.5f)
{
    auto values = getDefaults();
    values[Reverb::mode] = (float) Reverb::impulse;
    values[Reverb::source] = (float) source;
    values[Reverb::decay] = decay;
    values[Reverb::size] = size;
    values[Reverb::predelay] = 0.0f;
    values[Reverb::lowCut] = 20.0f;
    values[Reverb::highCut] = 20000.0f;
    values[Reverb::width] = 1.0f;
    values[Reverb::mix] = 1.0f;
    return values;
}

// A recorded room as made here: noise that fades by 60 dB over its seconds, from a seed, on one side or two, after so much
// silence.
std::shared_ptr<impulse::Sound> makeRoom (double seconds, double soundRate, int numChannels, std::uint32_t seed, float gain = 0.5f,
                                          double silence = 0.0)
{
    auto sound = std::make_shared<impulse::Sound>();
    sound->sampleRate = soundRate;
    const auto lead = (int) (silence * soundRate), length = (int) (seconds * soundRate);
    sound->audio.setSize (numChannels, lead + length);
    sound->audio.clear();

    for (int channel = 0; channel < numChannels; ++channel)
    {
        devices::dsp::Random random (seed + (std::uint32_t) channel);

        for (int i = 0; i < length; ++i)
            sound->audio.setSample (channel, lead + i,
                                    gain * random.nextBipolar() * (float) std::pow (10.0, -3.0 * (double) i / (double) length));
    }

    return sound;
}

double energyOf (const std::vector<float>& taps, size_t from, size_t to)
{
    auto energy = 0.0;

    for (auto i = from; i < to && i < taps.size(); ++i)
        energy += (double) taps[i] * taps[i];

    return energy;
}

double correlationOf (const std::vector<float>& a, const std::vector<float>& b)
{
    auto both = 0.0, left = 0.0, right = 0.0;

    for (size_t i = 0; i < std::min (a.size(), b.size()); ++i)
    {
        both += (double) a[i] * b[i];
        left += (double) a[i] * a[i];
        right += (double) b[i] * b[i];
    }

    return both / std::sqrt (left * right);
}

float peakOf (const std::vector<float>& sound, size_t from, size_t to)
{
    auto peak = 0.0f;

    for (auto i = from; i < to && i < sound.size(); ++i)
        peak = std::max (peak, std::abs (sound[i]));

    return peak;
}

struct Stereo
{
    std::vector<float> left, right;
};

// Plays a reverb in blocks, the values of each from valuesAt (its first sample), live or as a render; after each block,
// between (the samples played so far).
template <typename Values, typename Input, typename Between>
Stereo playReverb (Reverb& reverb, Values&& valuesAt, int numSamples, Input&& input, bool rendering, int blockSize, Between&& between,
                   int numChannels = 2)
{
    juce::AudioBuffer<float> buffer (numChannels, blockSize);
    Stereo played;

    for (int done = 0; done < numSamples; done += blockSize)
    {
        const auto length = std::min (blockSize, numSamples - done);

        for (int channel = 0; channel < numChannels; ++channel)
            for (int i = 0; i < length; ++i)
                buffer.setSample (channel, i, input (done + i));

        const std::vector<float>& values = valuesAt (done);
        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (numChannels - 1) };
        devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = numChannels;
        block.numSamples = length;
        block.parameters = values;
        block.isRendering = rendering;
        reverb.process (block);

        for (int i = 0; i < length; ++i)
        {
            played.left.push_back (buffer.getSample (0, i));
            played.right.push_back (buffer.getSample (numChannels - 1, i));
        }

        between (done + length);
    }

    return played;
}

template <typename Input>
Stereo playReverb (Reverb& reverb, const std::vector<float>& values, int numSamples, Input&& input, bool rendering = true,
                   int blockSize = 128)
{
    return playReverb (
        reverb, [&values] (int) -> const std::vector<float>& { return values; }, numSamples, input, rendering, blockSize, [] (int) {});
}

float impulseAt0 (int t)
{
    return t == 0 ? 1.0f : 0.0f;
}

// The sound through a high-pass twice, at 6 kHz: where a low tone's reverb holds next to nothing, and a click much.
std::vector<float> above6k (const std::vector<float>& sound)
{
    const auto coefficients = devices::dsp::makeFilter (devices::dsp::FilterShape::highPass, 6000.0, rate, 0.70710678);
    devices::dsp::Filter first, second;
    std::vector<float> out;

    for (const auto sample : sound)
        out.push_back (second.process (first.process (sample, coefficients), coefficients));

    return out;
}

// The response a recipe makes, as the space makes it: its Decay and Size in the steps it takes them in.
impulse::Taps makeAsPlayed (const ImpulseSpace::Recipe& recipe, const impulse::Taps* takenIn)
{
    const auto stepped = ImpulseSpace::fromKey (ImpulseSpace::getKey (recipe));
    return recipe.source == impulse::Source::sound ? impulse::shapeSound (*takenIn, stepped.decay, stepped.size)
                                                   : impulse::makeShape (recipe.source, stepped.decay, rate);
}
} // namespace

TEST_CASE ("The Reverb has an Impulse space, with a Source of a sound, Reverse or Gate; the other spaces where they were")
{
    REQUIRE (devices::isValid (Reverb::info));
    const auto& mode = Reverb::info.parameters[Reverb::mode];
    CHECK (mode.choices.size() == 4);
    CHECK (devices::getChoiceName (mode, Reverb::room) == "Room");
    CHECK (devices::getChoiceName (mode, Reverb::plate) == "Plate");
    CHECK (devices::getChoiceName (mode, Reverb::hall) == "Hall");
    CHECK (devices::getChoiceName (mode, Reverb::impulse) == "Impulse");
    CHECK (devices::findParameter (Reverb::info, "source") == Reverb::source);
    const auto& source = Reverb::info.parameters[Reverb::source];
    CHECK (devices::getChoiceName (source, (int) impulse::Source::sound) == "Sound");
    CHECK (devices::getChoiceName (source, (int) impulse::Source::reverse) == "Reverse");
    CHECK (devices::getChoiceName (source, (int) impulse::Source::gate) == "Gate");
    CHECK (source.defaultValue == 0.0f);

    // A reverb that never plays the Impulse space makes no convolution.
    Reverb reverb;
    reverb.takeValuesBeforePrepare (getDefaults());
    reverb.prepare (rate, 128);
    playReverb (reverb, getDefaults(), 4096, impulseAt0);
    CHECK (! reverb.getImpulseSpace().hasConvolution());
}

TEST_CASE (
    "Reverse swells by 60 dB over its Decay and stops; Gate holds its level and stops in 5 ms; each the same every time, its sides apart")
{
    const auto reverse = impulse::makeShape (impulse::Source::reverse, 2.0, rate);
    REQUIRE (reverse.numSides == 2);
    REQUIRE (reverse.getLength() == 96000);

    for (const auto& side : reverse.sides)
    {
        // Its last tenth 50 dB and more louder than its first; its end faded to nothing.
        const auto first = energyOf (side, 0, 9600), last = energyOf (side, 86400, 96000);
        CHECK (10.0 * std::log10 (last / first) > 50.0);
        CHECK (std::abs (side.back()) < 1.0e-4f);
        CHECK (energyOf (side, 0, side.size()) == doctest::Approx (impulse::targetEnergy).epsilon (0.05));
    }

    CHECK (impulse::getEnergy (reverse) == doctest::Approx (impulse::targetEnergy).epsilon (1.0e-6));
    CHECK (std::abs (correlationOf (reverse.sides[0], reverse.sides[1])) < 0.05);
    const auto again = impulse::makeShape (impulse::Source::reverse, 2.0, rate);
    CHECK (again.sides == reverse.sides);

    const auto gate = impulse::makeShape (impulse::Source::gate, 0.5, rate);
    REQUIRE (gate.getLength() == 24000);

    for (const auto& side : gate.sides)
    {
        // Even: its halves as loud, to a decibel; at full level until its last 5 ms, then nothing.
        CHECK (std::abs (10.0 * std::log10 (energyOf (side, 0, 12000) / energyOf (side, 12000, 23760))) < 1.0);
        CHECK (peakOf (side, 23400, 23760) > 0.5f * peakOf (side, 0, 24000));
        CHECK (std::abs (side.back()) < 1.0e-4f);
    }

    CHECK (std::abs (correlationOf (gate.sides[0], gate.sides[1])) < 0.05);

    // As long as the Decay, but no longer than the longest response.
    CHECK (impulse::makeShape (impulse::Source::gate, 20.0, rate).getLength() == (int) (impulse::longestSeconds * rate));
    CHECK (impulse::makeShape (impulse::Source::sound, 2.0, rate).getLength() == 0);
}

TEST_CASE (
    "A sound taken in: at the engine's rate, its silence at the start trimmed, its level made even, cut at ten seconds; a mono one one side")
{
    // At 44.1 kHz, a tenth of a second of silence before it: at 48 kHz, as long as the sound is, from its first sound.
    const auto loud = makeRoom (1.0, 44100.0, 2, 3, 0.5f, 0.1);
    const auto taken = impulse::takeIn (*loud, rate);
    REQUIRE (taken.numSides == 2);
    CHECK (std::abs (taken.getLength() - 48000) <= 2);
    CHECK (std::abs (taken.sides[0][0]) > 0.0f);
    CHECK (impulse::getEnergy (taken) == doctest::Approx (impulse::targetEnergy).epsilon (1.0e-4));

    // A quiet recording of it takes as much energy: the same taps.
    const auto quiet = impulse::takeIn (*makeRoom (1.0, 44100.0, 2, 3, 0.02f, 0.1), rate);
    REQUIRE (quiet.getLength() == taken.getLength());

    for (int side = 0; side < 2; ++side)
        for (size_t i = 0; i < taken.sides[0].size(); i += 97)
            CHECK (quiet.sides[(size_t) side][i] == doctest::Approx (taken.sides[(size_t) side][i]).epsilon (1.0e-3).scale (1.0e-6));

    // All but silence is made louder by 40 dB at the most.
    const auto almostSilent = impulse::takeIn (*makeRoom (1.0, rate, 2, 3, 1.0e-6f), rate);
    CHECK (impulse::getEnergy (almostSilent) < 0.01 * impulse::targetEnergy);

    // Silence is nothing.
    impulse::Sound silence;
    silence.audio.setSize (2, 4800);
    silence.audio.clear();
    CHECK (impulse::takeIn (silence, rate).getLength() == 0);

    // Fifteen seconds: its first ten, the last half second faded out.
    const auto long15 = impulse::takeIn (*makeRoom (15.0, rate, 2, 5, 0.5f), rate);
    REQUIRE (long15.getLength() == (int) (impulse::longestSeconds * rate));
    CHECK (std::abs (long15.sides[0].back()) < 1.0e-6f);
    const auto beforeFade = (size_t) (9.0 * rate);
    CHECK (peakOf (long15.sides[0], beforeFade, beforeFade + 4800) > 0.0f);

    // Mono: one side, which plays on both.
    const auto mono = impulse::takeIn (*makeRoom (1.0, rate, 1, 7), rate);
    CHECK (mono.numSides == 1);
    CHECK (mono.getLength() == 48000);
    CHECK (impulse::getEnergy (mono) == doctest::Approx (impulse::targetEnergy).epsilon (1.0e-4));
}

TEST_CASE ("The Size reads a sound slower or faster, its energy kept; the Decay fades it out over its last quarter")
{
    const auto taken = impulse::takeIn (*makeRoom (1.0, rate, 2, 9), rate);
    REQUIRE (taken.getLength() == 48000);

    // Read half as fast (its Size at its largest, a space twice as large): twice as long, as much energy, to a few percent;
    // at its smallest, twice as fast.
    const auto slow = impulse::shapeSound (taken, 10.0, 1.0);
    CHECK (std::abs (slow.getLength() - 96000) <= 1);
    CHECK (impulse::getEnergy (slow) == doctest::Approx (impulse::targetEnergy).epsilon (0.05));
    const auto fast = impulse::shapeSound (taken, 10.0, 0.0);
    CHECK (std::abs (fast.getLength() - 24000) <= 1);
    CHECK (impulse::getEnergy (fast) == doctest::Approx (impulse::targetEnergy).epsilon (0.05));

    // At its middle, the sound as it is.
    const auto same = impulse::shapeSound (taken, 10.0, 0.5);
    CHECK (same.sides == taken.sides);

    // A Decay shorter than it: as long as the Decay, whole until its last quarter, then fading to nothing.
    const auto short04 = impulse::shapeSound (taken, 0.4, 0.5);
    REQUIRE (short04.getLength() == 19200);
    CHECK (short04.sides[0][14000] == taken.sides[0][14000]);
    CHECK (std::abs (short04.sides[0][19199]) < 1.0e-3f * peakOf (taken.sides[0], 0, 48000));
    CHECK (impulse::getDecayFade (0.29, 0.4) == 1.0);
    CHECK (impulse::getDecayFade (0.35, 0.4) == doctest::Approx (0.5));
    CHECK (impulse::getDecayFade (0.4, 0.4) == 0.0);
}

TEST_CASE ("The Impulse space plays its response from the sample that comes in: no latency, the response exactly, one side or two")
{
    for (const auto numChannels : { 2, 1 })
    {
        CAPTURE (numChannels);
        ImpulseSpace space;
        space.prepare (rate, true);
        const ImpulseSpace::Recipe recipe { .source = impulse::Source::gate, .decay = 0.5f, .size = 0.5f };
        const auto expected = makeAsPlayed (recipe, nullptr);
        const auto length = expected.getLength() + 4096;
        std::vector<float> left ((size_t) length), right ((size_t) length);
        left[0] = right[0] = 1.0f;

        for (int done = 0; done < length; done += 128)
        {
            float* channels[] = { left.data() + done, right.data() + done };
            space.process (channels, channels, numChannels, std::min (128, length - done), recipe, true);
        }

        for (int side = 0; side < numChannels; ++side)
        {
            const auto& out = side == 0 ? left : right;
            auto worst = 0.0f;

            for (size_t i = 0; i < out.size(); ++i)
                worst = std::max (worst,
                                  std::abs (out[i] - (i < expected.sides[(size_t) side].size() ? expected.sides[(size_t) side][i] : 0.0f)));

            CHECK (worst < 1.0e-5f);
            CHECK (out[0] == doctest::Approx (expected.sides[(size_t) side][0]).epsilon (1.0e-5));
        }
    }

    // Through the reverb: its first sound on the hit's sample, or as late as its pre-delay.
    for (const auto predelay : { 0.0f, 50.0f })
    {
        Reverb reverb;
        auto values = inImpulse (impulse::Source::gate, 0.5f);
        values[Reverb::predelay] = predelay;
        reverb.takeValuesBeforePrepare (values);
        reverb.prepare (rate, 128);
        const auto played = playReverb (reverb, values, 9600, impulseAt0);
        const auto first = std::find_if (played.left.begin(), played.left.end(), [] (float sample) { return std::abs (sample) > 1.0e-7f; });
        const auto late = std::distance (played.left.begin(), first),
                   predelaySamples = (std::ptrdiff_t) std::lround (predelay * 0.001 * rate);
        CHECK (late >= predelaySamples);
        CHECK (late <= predelaySamples + 2); // its first tap, unless that is all but nothing
    }
}

TEST_CASE ("The Impulse space plays as loud as the Room at its defaults: its responses' energy the Room's, within 0.1 dB")
{
    // Measured 2026-12-07: 0.037 to 0.042 dB under the Room, every shape and Decay (the target, 0.29, is 0.018 dB under the
    // Room's 0.2912; the cuts take the rest). Both sides are the same code on the same noise every time, so only another
    // compiler's rounding moves them, by far less than a hundredth of a dB: the bound is what was measured and as much again
    // plus a little, so that a change to the target, a shape's level or the cuts (a tenth of a dB is 2.3 % of energy) fails it.
    // What each plays of a click, all of it wet, its other values the Reverb's defaults: the energy of its response, which
    // is how much louder or quieter it plays noise.
    const auto energyOfResponse = [] (const std::vector<float>& values)
    {
        Reverb reverb;
        reverb.takeValuesBeforePrepare (values);
        reverb.prepare (rate, 128);
        const auto played = playReverb (reverb, values, (int) (12.0 * rate), impulseAt0);
        return (energyOf (played.left, 0, played.left.size()) + energyOf (played.right, 0, played.right.size())) * 0.5;
    };

    auto room = getDefaults();
    room[Reverb::mix] = 1.0f;
    const auto ofRoom = energyOfResponse (room);
    REQUIRE (ofRoom > 0.0);

    for (const auto source : { impulse::Source::reverse, impulse::Source::gate })
    {
        for (const auto decay : { 0.5f, 2.0f, 6.0f })
        {
            CAPTURE ((int) source);
            CAPTURE (decay);
            auto values = getDefaults();
            values[Reverb::mix] = 1.0f;
            values[Reverb::mode] = (float) Reverb::impulse;
            values[Reverb::source] = (float) source;
            values[Reverb::decay] = decay;
            const auto apart = 10.0 * std::log10 (energyOfResponse (values) / ofRoom);
            MESSAGE ("Source " << (int) source << ", Decay " << decay << " s: " << apart << " dB from the Room's energy (" << ofRoom
                               << ")");
            CHECK (std::abs (apart) < 0.1);
        }
    }
}

TEST_CASE ("Its tail is its response's length and its pre-delay, after which it is silent; a reset forgets what it heard")
{
    Reverb reverb;
    auto values = inImpulse (impulse::Source::gate, 1.0f);
    values[Reverb::predelay] = 100.0f;
    reverb.takeValuesBeforePrepare (values);
    reverb.prepare (rate, 128);
    devices::dsp::Random random (11);
    const auto noise = [&random] (int t) { return t < 24000 ? 0.5f * random.nextBipolar() : 0.0f; };
    const auto played = playReverb (reverb, values, 24000 + 96000, noise);
    const auto stepped = ImpulseSpace::fromKey (ImpulseSpace::getKey ({ .source = impulse::Source::gate, .decay = 1.0f, .size = 0.5f }));
    CHECK (reverb.getTailSeconds() == doctest::Approx (stepped.decay + 0.1).epsilon (0.001));
    const auto after = (size_t) (24000 + std::ceil (reverb.getTailSeconds() * rate));

    // After it, only what the cuts ring on with (the Low Cut at 20 Hz): 60 dB under its tail at once, and nothing 100 ms on.
    const auto loudest = peakOf (played.left, 24000, after);
    CHECK (loudest > 0.01f);
    CHECK (peakOf (played.left, after, played.left.size()) < 1.0e-3f * loudest);
    CHECK (peakOf (played.right, after, played.right.size()) < 1.0e-3f * loudest);
    CHECK (peakOf (played.left, after + 4800, played.left.size()) < 1.0e-6f);
    CHECK (peakOf (played.right, after + 4800, played.right.size()) < 1.0e-6f);

    // Sound, then a reset: nothing after it.
    playReverb (reverb, values, 4800, [] (int) { return 0.5f; });
    reverb.reset();
    const auto afterReset = playReverb (reverb, values, 48000, [] (int) { return 0.0f; });
    CHECK (peakOf (afterReset.left, 0, afterReset.left.size()) == 0.0f);
}

TEST_CASE ("A Decay, a Size or a Source changed while the Impulse space plays glides to the new response, without a click, in a render")
{
    // A low tone, steady: from a second on, once every response played has heard it whole, nothing sharp comes out.
    const auto tone = [] (int t) { return (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 110.0 * t / rate)); };
    const auto total = (int) rate * 3, changeAt = (int) rate * 3 / 2;
    const auto room = makeRoom (0.8, rate, 2, 13);

    // From a second on, once every response played has heard the tone whole: the sharpest of it against its level; then
    // whether it plays the new recipe's response once the change is in, and is heard after it (a glide that never came, or
    // went to silence, can't pass for one without a click).
    struct Glided
    {
        float sharpest = 0.0f, heardAfter = 0.0f;
        bool playsAfter = false;
    };

    const auto sharpest = [&] (const std::vector<float>& before, const std::vector<float>& after)
    {
        Reverb reverb;
        reverb.setSound (room);
        reverb.takeValuesBeforePrepare (before);
        reverb.prepare (rate, 128);
        const auto played = playReverb (
            reverb, [&] (int at) -> const std::vector<float>& { return at < changeAt ? before : after; }, total, tone, true, 128,
            [] (int) {});
        const auto high = above6k (played.left);
        const auto level = peakOf (played.left, (size_t) rate, played.left.size());
        const ImpulseSpace::Recipe recipe { .source = Reverb::getSource (after),
                                            .decay = after[Reverb::decay],
                                            .size = after[Reverb::size] };
        return Glided { .sharpest = peakOf (high, (size_t) rate, high.size()) / std::max (1.0e-9f, level),
                        .heardAfter = peakOf (played.left, (size_t) (changeAt + rate / 2), played.left.size()),
                        .playsAfter = reverb.getImpulseSpace().plays (recipe) };
    };

    constexpr auto quiet = 0.001f;

    for (const auto& [before, after] :
         { std::pair (inImpulse (impulse::Source::sound, 0.9f), inImpulse (impulse::Source::sound, 0.4f)),
           std::pair (inImpulse (impulse::Source::sound, 0.9f, 0.5f), inImpulse (impulse::Source::sound, 0.9f, 0.3f)),
           std::pair (inImpulse (impulse::Source::gate, 0.5f), inImpulse (impulse::Source::gate, 0.9f)),
           std::pair (inImpulse (impulse::Source::gate, 0.5f), inImpulse (impulse::Source::reverse, 0.5f)) })
    {
        CAPTURE (before[Reverb::decay]);
        CAPTURE (after[Reverb::decay]);
        const auto glided = sharpest (before, after);
        CHECK (glided.sharpest < quiet);
        CHECK (glided.playsAfter);
        CHECK (glided.heardAfter > 0.01f);
    }
}

TEST_CASE ("A render remakes its response at the largest partitions' lines as an automated Decay and Size move, the same at every "
           "block size: the engine hands it its values at the song's control points")
{
    // The engine plays a device's block in stretches that end on the song's control points, each at the values its lanes have
    // there, whatever the blocks (engine/nodes/DeviceRunner.cpp, setStretchValues()): the recipe a line reads is the stretch's
    // it falls in. So the same responses are made at the same samples at any block size, and what plays is the same to the
    // bit: the convolution's sums don't depend on the blocks (tests/ConvolutionTests.cpp), the pre-delay and the cuts go a
    // sample at a time, and the Mix isn't moved.
    const auto room = makeRoom (1.5, rate, 2, 21);
    constexpr int total = 8192 * 12;
    devices::dsp::Random random (5);
    probe::Sound noise (2, total);

    for (int i = 0; i < total; ++i)
    {
        const auto sample = i % 12000 < 2400 ? 0.5f * random.nextBipolar() : 0.0f;
        noise.setSample (0, i, sample);
        noise.setSample (1, i, sample);
    }

    struct Played
    {
        probe::Sound sound;
        int made = 0;
        bool playsFirst = false;
    };

    const auto playIn = [&] (int blockSize)
    {
        probe::Device device (Reverb::info);
        auto& reverb = dynamic_cast<Reverb&> (device.getProcessor());
        reverb.setSound (room);
        device.setAll (inImpulse (impulse::Source::sound, 1.0f, 0.5f));
        device.automate (Reverb::decay, 1.0f, 2.0f, total);
        device.automate (Reverb::size, 0.5f, 0.3f, total);
        device.prepare (rate, blockSize);
        auto played = device.played (noise, blockSize);
        const auto& space = reverb.getImpulseSpace();
        return Played { .sound = std::move (played),
                        .made = space.getResponsesMade(),
                        .playsFirst = space.plays ({ .source = impulse::Source::sound, .decay = 1.0f, .size = 0.5f }) };
    };

    const auto reference = playIn (512);
    REQUIRE (probe::getPeak (reference.sound) > 0.01);

    // Remade at the lines as the lanes move (a line every 8,192 samples, each glide over by the line after the next): 6 of
    // them, the first as it starts; and the response it plays at the end is no longer the first's.
    CHECK (reference.made >= 5);
    CHECK_FALSE (reference.playsFirst);

    for (const auto blockSize : { 64, 333, 1000 })
    {
        CAPTURE (blockSize);
        const auto other = playIn (blockSize);
        CHECK (other.made == reference.made);
        CHECK (probe::getLargestDifference (other.sound, reference.sound) == 0.0);
    }
}

TEST_CASE ("A reset in the middle of a glide plays the new response at once, and lets go of the one before")
{
    ImpulseSpace space;
    space.prepare (rate, true);
    const ImpulseSpace::Recipe first { .source = impulse::Source::gate, .decay = 0.3f, .size = 0.5f };
    const ImpulseSpace::Recipe second { .source = impulse::Source::reverse, .decay = 0.4f, .size = 0.5f };
    std::vector<float> left (128), right (128);

    const auto play = [&] (const ImpulseSpace::Recipe& recipe, bool impulse)
    {
        std::fill (left.begin(), left.end(), 0.0f);
        std::fill (right.begin(), right.end(), 0.0f);
        left[0] = right[0] = impulse ? 1.0f : 0.0f;
        float* channels[] = { left.data(), right.data() };
        space.process (channels, channels, 2, 128, recipe, true);
    };

    // The first, as a render makes it; then the second from the next line of the largest partitions, gliding.
    for (int done = 0; done < 8192; done += 128)
        play (first, false);

    play (second, false);
    REQUIRE (space.isGliding());
    space.releaseUnused();
    REQUIRE (space.getResponsesHeld() == 2);

    // Reset: no glide, the second plays, whole; and the first, let go of, is freed.
    space.reset();
    CHECK_FALSE (space.isGliding());
    CHECK (space.plays (second));
    space.releaseUnused();
    CHECK (space.getResponsesHeld() == 1);

    // What a click makes now is the second's response, exactly.
    const auto expected = makeAsPlayed (second, nullptr);
    std::vector<float> heard;

    for (int done = 0; done < expected.getLength(); done += 128)
    {
        play (second, done == 0);
        heard.insert (heard.end(), left.begin(), left.end());
    }

    auto worst = 0.0f;

    for (size_t i = 0; i < (size_t) expected.getLength(); ++i)
        worst = std::max (worst, std::abs (heard[i] - expected.sides[0][i]));

    CHECK (worst < 1.0e-5f);
}

namespace
{
// A build of the space's thread held after its first part until it should stop, as a test asks for it: whether it got
// there, and the parts it did after it saw that it should (each part is a few thousand samples, or a partition).
struct HeldBuild
{
    std::atomic<bool> inBuild { false }, sawStop { false }, released { false };
    std::atomic<int> partsAfterStop { 0 };

    ImpulseSpace::BuildWatcher makeWatcher()
    {
        return [this] (int, const std::function<bool()>& shouldStop)
        {
            if (sawStop.load())
            {
                ++partsAfterStop;
                return;
            }

            inBuild = true;

            // Until it should stop, or the test lets it go (a build that never hears it should stop, made to fail).
            const auto start = juce::Time::getMillisecondCounterHiRes();

            while (! shouldStop() && ! released.load() && juce::Time::getMillisecondCounterHiRes() - start < phazite::test::hangTimeout)
                juce::Thread::yield();

            sawStop = shouldStop();
        };
    }

    bool waitUntilInBuild() const
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();

        while (! inBuild.load())
        {
            if (juce::Time::getMillisecondCounterHiRes() - start > phazite::test::hangTimeout)
                return false;

            juce::Thread::yield();
        }

        return true;
    }
};

// The longest build: a sound of 20 s at 44.1 kHz read to 192 kHz, cut at 10 s.
std::shared_ptr<impulse::Sound> makeLongestSound()
{
    return makeRoom (20.0, 44100.0, 2, 31);
}
} // namespace

TEST_CASE ("A reverb destroyed in the middle of its longest build doesn't wait for it: the build stops after the part it is in")
{
    auto reverb = std::make_unique<Reverb>();
    const auto values = inImpulse (impulse::Source::sound, 12.0f);
    reverb->setSound (makeLongestSound());
    reverb->takeValuesBeforePrepare (values);
    reverb->prepare (192000.0, 128);

    HeldBuild held;
    reverb->getImpulseSpace().watchBuilds (held.makeWatcher());
    playReverb (*reverb, values, 128, impulseAt0, false); // says what it wants
    reverb->releaseUnused();                              // its thread wakes and builds
    REQUIRE (held.waitUntilInBuild());

    // Destroyed while its build is held after its first part: its thread told to stop, and waited for. The build saw it at
    // once, and did no part after it.
    CHECK (reverb->getImpulseSpace().getResponsesMade() == 0);
    reverb.reset();
    CHECK (held.sawStop.load());
    CHECK (held.partsAfterStop.load() == 0);
}

TEST_CASE ("A build made stale by a newer prepare gives up, hands nothing over, and the next is made for the new rate")
{
    ImpulseSpace space;
    space.setSound (makeLongestSound());
    space.prepare (192000.0, true);
    const ImpulseSpace::Recipe recipe { .source = impulse::Source::sound, .decay = 12.0f, .size = 0.5f };
    std::vector<float> left (128), right (128);

    const auto play = [&]
    {
        std::fill (left.begin(), left.end(), 0.0f);
        std::fill (right.begin(), right.end(), 0.0f);
        float* channels[] = { left.data(), right.data() };
        space.process (channels, channels, 2, 128, recipe, false);
    };

    HeldBuild held;
    space.watchBuilds (held.makeWatcher());
    play();
    space.releaseUnused();
    REQUIRE (held.waitUntilInBuild());

    // Prepared again for 48 kHz while it builds for 192: it gives up, and nothing waits to be taken.
    space.prepare (rate, true);
    held.released = true;
    REQUIRE (phazite::test::runTimersUntil ([&] { return space.getBuildsGivenUp() == 1; }));
    CHECK (held.sawStop.load());
    CHECK (held.partsAfterStop.load() == 0);
    CHECK_FALSE (space.hasPending());
    CHECK (space.getResponsesMade() == 0);

    // The next build is for 48 kHz: ten seconds of it.
    space.watchBuilds ({});
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            space.releaseUnused();
            play();
            return space.plays (recipe);
        }));
    CHECK (space.getSeconds() == doctest::Approx (impulse::longestSeconds).epsilon (0.01));
    CHECK (space.getResponsesMade() == 1);
}

TEST_CASE ("A sound at 384 kHz taken in at 44.1 kHz keeps nothing that folds back: it is read an octave down first")
{
    // A tone at 1 kHz and one at 26.5 kHz, as loud: the second is above 44.1 kHz's half, and would fold back to 17.6 kHz.
    // A step of 8.7 samples is past what the reader's kernel takes away the aliasing of (8): read so, 26.5 kHz lies in the
    // kernel's band's edge for a step of 8, and comes through.
    constexpr double from = 384000.0, to = 44100.0;
    impulse::Sound sound;
    sound.sampleRate = from;
    sound.audio.setSize (1, (int) from);

    for (int i = 0; i < sound.audio.getNumSamples(); ++i)
    {
        const auto t = (double) i / from;
        sound.audio.setSample (0, i,
                               (float) (0.25 * std::sin (juce::MathConstants<double>::twoPi * 1000.0 * t)
                                        + 0.25 * std::sin (juce::MathConstants<double>::twoPi * 26500.0 * t)));
    }

    const auto taken = impulse::takeIn (sound, to);
    REQUIRE (std::abs (taken.getLength() - (int) to) <= 1);

    // Each tone's level in the taken sound's middle, through a Hann window.
    const auto levelAt = [&taken] (double frequency)
    {
        constexpr int from0 = 4410, count = 35280;
        std::complex<double> sum;

        for (int i = 0; i < count; ++i)
        {
            const auto window = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / (count - 1));
            sum += window * (double) taken.sides[0][(size_t) (from0 + i)]
                   * std::polar (1.0, -juce::MathConstants<double>::twoPi * frequency * (from0 + i) / to);
        }

        return std::abs (sum);
    };

    const auto apart = 20.0 * std::log10 (levelAt (to - 26500.0) / levelAt (1000.0));
    MESSAGE ("What 26.5 kHz folds back to, against 1 kHz: " << apart << " dB");
    CHECK (apart < -60.0);
}

TEST_CASE ("Live, a response is made off the audio thread and handed over whole; the last value wins, and what it let go of is freed")
{
    const auto tone = [] (int t) { return (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 110.0 * t / rate)); };
    Reverb reverb;
    const auto first = inImpulse (impulse::Source::gate, 0.5f);
    reverb.takeValuesBeforePrepare (first);
    reverb.prepare (rate, 128);
    auto& space = reverb.getImpulseSpace();

    // Live, nothing is made on the audio thread: silence until the space's thread has made the response, which the next
    // block takes.
    const auto before = playReverb (reverb, first, 1280, tone, false);
    CHECK (peakOf (before.left, 0, before.left.size()) == 0.0f);
    CHECK (space.getResponsesMade() == 0);
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            reverb.releaseUnused();
            return space.hasPending();
        }));
    playReverb (reverb, first, 128, tone, false);
    CHECK (space.plays ({ .source = impulse::Source::gate, .decay = 0.5f, .size = 0.5f }));

    // The Decay moved, block after block: each made in turn, those not taken freed as the next comes, the last played.
    std::vector<std::vector<float>> decays;

    for (int step = 0; step < 8; ++step)
        decays.push_back (inImpulse (impulse::Source::gate, 0.5f + 0.05f * (float) step));

    int at = 0;
    const auto played = playReverb (
        reverb, [&] (int done) -> const std::vector<float>& { return decays[(size_t) std::min (7, done / 4800)]; }, (int) rate * 2, tone,
        false, 128,
        [&] (int done)
        {
            reverb.releaseUnused();
            at = done;
        });
    REQUIRE (at > 0);
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            reverb.releaseUnused();
            playReverb (reverb, decays.back(), 128, tone, false);
            return space.plays ({ .source = impulse::Source::gate, .decay = 0.85f, .size = 0.5f }) && ! space.isGliding();
        }));
    reverb.releaseUnused();
    CHECK (space.getResponsesHeld() == 1);

    // And it never clicked: from a second on, once every response played has heard the tone whole.
    const auto high = above6k (played.left);
    CHECK (peakOf (high, (size_t) rate, high.size()) < 0.001f * peakOf (played.left, (size_t) rate, played.left.size()));
}

//==============================================================================
// The Impulse space in a project (src/song/devices/internal/ReverbSound.h).
namespace
{
// A reverb after a project's first track's devices, without an undo history.
struct ReverbScreen
{
    ReverbScreen()
    {
        reverb = song.addEffect (song.firstTrack, Reverb::typeID);
        REQUIRE (reverb.isValid());
        getSong().getHistory().clear();
    }

    phazite::Song& getSong() const { return *phazite::findSong (song.context); }
    float getValue (const char* id) const { return phazite::getValueSetByHand (getSong(), phazite::ParameterRef { reverb, id }); }

    juce::String getSoundFile() const
    {
        return phazite::test::copyDevice (getSong(), reverb)
            .getChildWithName (phazite::schema::SOUNDS)[phazite::schema::samplerSampleFile]
            .toString();
    }

    // What Phazite's engine plays.
    const Reverb& getPlayed() const
    {
        phazite::getSession (song.context)->update();
        const auto* played = phazite::findProcessor<Reverb> (phazite::makeDeviceHandle (getSong(), reverb));
        REQUIRE (played != nullptr);
        return *played;
    }

    phazite::test::TemporaryFolder temp; // for sound files outside the project
    phazite::test::TestSong song;
    phazite::DeviceID reverb;
};

// A recorded room as a WAV file at 44.1 kHz, on one side or two (makeRoom()).
juce::File writeRoom (const juce::File& file, double seconds, int numChannels)
{
    const auto room = makeRoom (seconds, 44100.0, numChannels, 77);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = juce::WavAudioFormat().createWriterFor (
        stream, juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (numChannels).withBitsPerSample (24));
    REQUIRE (writer != nullptr);
    writer->writeFromAudioSampleBuffer (room->audio, 0, room->audio.getNumSamples());
    return file;
}
} // namespace

TEST_CASE ("A sound file put on the reverb is one undo step, copied into the project, its space Impulse and its Source Sound, "
           "and the engine plays it")
{
    ReverbScreen screen;
    auto& song = screen.getSong();
    const auto room = writeRoom (screen.temp.folder.getChildFile ("Rooms/Stairwell.wav"), 1.5, 2);
    CHECK (phazite::getImpulseName (song, screen.reverb).isEmpty());
    CHECK (phazite::getImpulseSound (song, screen.reverb) == nullptr);

    phazite::test::UndoCheck undo (song);
    undo.check ("Put Stairwell on the Reverb", [&] { REQUIRE (phazite::setImpulseFile (song, screen.reverb, room)); });
    CHECK (phazite::describeUndo (&song) == juce::String ("Undo Put Stairwell on the Reverb"));
    CHECK (phazite::getImpulseName (song, screen.reverb) == juce::String ("Stairwell"));
    CHECK (screen.getValue ("mode") == (float) Reverb::impulse);
    CHECK (screen.getValue ("source") == (float) impulse::Source::sound);
    CHECK (screen.getValue ("decay") == doctest::Approx (2.0f)); // the default, long enough for 1.5 s: its fade over the last quarter
    CHECK (screen.getSoundFile().startsWith ("Audio/"));
    CHECK (phazite::findProjectFile (song, screen.getSoundFile()).existsAsFile());
    phazite::test::checkSong (song);

    // The engine plays the file, read once for every reverb that plays it.
    const auto sound = screen.getPlayed().getSound();
    REQUIRE (sound != nullptr);
    CHECK (sound->sampleRate == 44100.0);
    CHECK (sound->audio.getNumChannels() == 2);
    CHECK (std::abs (sound->audio.getNumSamples() - 66150) <= 8); // but what was trimmed at its start
    CHECK (phazite::getImpulseSound (song, screen.reverb) == sound);

    // A longer sound lengthens the Decay to play it whole: its length and a third.
    const auto hall = writeRoom (screen.temp.folder.getChildFile ("Rooms/Hall.wav"), 6.0, 1);
    undo.check ("Put Hall on the Reverb", [&] { REQUIRE (phazite::setImpulseFile (song, screen.reverb, hall)); });
    CHECK (screen.getValue ("decay") == doctest::Approx (8.0f).epsilon (0.001));
    CHECK (screen.getPlayed().getSound()->audio.getNumChannels() == 1);

    // Undo puts the sound before back, and the room as it was before it.
    undo.walkBackAndForth();
    phazite::undo (song);
    CHECK (phazite::getImpulseName (song, screen.reverb) == juce::String ("Stairwell"));
    phazite::undo (song);
    CHECK (phazite::getImpulseName (song, screen.reverb).isEmpty());
    CHECK (screen.getValue ("mode") == (float) Reverb::room);
    CHECK (screen.getPlayed().getSound() == nullptr);

    // What isn't a sound, or isn't a reverb, changes nothing.
    const auto text = screen.temp.folder.getChildFile ("Notes.txt");
    REQUIRE (text.replaceWithText ("not a sound"));
    CHECK_FALSE (phazite::setImpulseFile (song, screen.reverb, text));
    const auto delay = screen.song.addEffect (screen.song.firstTrack, devices::Delay::typeID);
    CHECK_FALSE (phazite::setImpulseFile (song, delay, room));
}

TEST_CASE ("A sound file dropped on the reverb is read once, in the background: the engine plays what was read, its project's copy "
           "not read again")
{
    ReverbScreen screen;
    auto& song = screen.getSong();
    const auto room = writeRoom (screen.temp.folder.getChildFile ("Rooms/Cellar.wav"), 1.0, 2);
    const auto handle = phazite::makeDeviceHandle (song, screen.reverb);

    // Only a sound file is taken, by its name.
    CHECK (handle.canTakeImpulseFile (room));
    CHECK_FALSE (handle.canTakeImpulseFile (screen.temp.folder.getChildFile ("Notes.txt")));
    CHECK_FALSE (handle.canTakeImpulseFile (screen.temp.folder.getChildFile ("Song.mid")));

    const auto before = phazite::countImpulseDecodes();
    REQUIRE (handle.setImpulseFile (room));
    phazite::test::waitForAudioWork();
    CHECK (phazite::getImpulseName (song, screen.reverb) == juce::String ("Cellar"));
    CHECK (phazite::describeUndo (&song) == juce::String ("Undo Put Cellar on the Reverb"));
    REQUIRE (screen.getPlayed().getSound() != nullptr);
    CHECK (screen.getPlayed().getSound()->audio.getNumChannels() == 2);

    // Read once, on the copy's thread; the engine took what was read as the project's copy's.
    const auto after = phazite::countImpulseDecodes();
    CHECK (after.all - before.all == 1);
    CHECK (after.onMessageThread - before.onMessageThread == 0);
    CHECK (phazite::getImpulseSound (song, screen.reverb) == screen.getPlayed().getSound());
    CHECK (phazite::countImpulseDecodes().all == after.all);
}

TEST_CASE ("A sound file written again as it is dropped on the reverb plays as its project's copy holds it, and comes in anew the "
           "next time")
{
    // Known bug 271: what was decoded was the file, and it was kept under the name of a copy made at another moment.
    ReverbScreen screen;
    auto& song = screen.getSong();
    const auto room = writeRoom (screen.temp.folder.getChildFile ("Rooms/Vault.wav"), 1.0, 2);
    const auto copy = song.getFile().getSiblingFile ("Audio").getChildFile ("Vault.wav");
    const auto handle = phazite::makeDeviceHandle (song, screen.reverb);

    // Another program's render over it, once the copy is in and before the work goes on.
    auto& work = phazite::getAudioWork (screen.song.context);
    std::atomic<bool> writtenAgain { false };
    work.setOnReadStep (
        [&writtenAgain, room, copy, size = room.getSize()] (int, const phazite::BackgroundJobs::ShouldStop&)
        {
            if (copy.getSize() == size && ! writtenAgain.exchange (true))
            {
                writeRoom (room, 2.0, 1);
                room.setLastModificationTime (room.getLastModificationTime() + juce::RelativeTime::seconds (2.0)); // a later one
            }
        });
    const juce::ScopeGuard noStep { [&work] { work.setOnReadStep (nullptr); } };
    REQUIRE (handle.setImpulseFile (room));
    phazite::test::waitForAudioWork();
    REQUIRE (writtenAgain.load());

    const auto played = screen.getPlayed().getSound();
    REQUIRE (played != nullptr);
    CHECK (phazite::findProjectFile (song, screen.getSoundFile()) == copy);
    CHECK (phazite::decodeImpulseSound (copy)->audio.getNumChannels() == 2);
    CHECK (played->audio.getNumChannels() == 2);

    // Dropped again, it is the file as it is now, in a copy of its own.
    REQUIRE (handle.setImpulseFile (room));
    phazite::test::waitForAudioWork();
    CHECK (phazite::findProjectFile (song, screen.getSoundFile()) != copy);
    REQUIRE (screen.getPlayed().getSound() != nullptr);
    CHECK (screen.getPlayed().getSound()->audio.getNumChannels() == 1);
}

TEST_CASE ("A reverb's sound is saved with its project and opened with it; its preset carries it to another track; a missing "
           "file plays silence")
{
    ReverbScreen screen;
    REQUIRE (phazite::setImpulseFile (screen.getSong(), screen.reverb, writeRoom (screen.temp.folder.getChildFile ("Plate.wav"), 1.0, 2)));

    // Saved and opened again: the same sound, from the project's copy.
    screen.song.reopen();
    CHECK (phazite::getImpulseName (screen.getSong(), screen.reverb) == juce::String ("Plate"));
    CHECK (screen.getValue ("mode") == (float) Reverb::impulse);
    REQUIRE (screen.getPlayed().getSound() != nullptr);
    CHECK (std::abs (screen.getPlayed().getSound()->audio.getNumSamples() - 44100) <= 8);
    phazite::test::checkSong (screen.getSong());

    // Its preset names the file whole, and a reverb made from it on another track plays it.
    auto& song = screen.getSong();
    const auto preset = phazite::makeDevicePreset (song, screen.reverb);
    const auto path =
        preset[phazite::schema::preset::device][phazite::schema::preset::sounds][phazite::schema::samplerSampleFile].toString();
    CHECK (juce::File::isAbsolutePath (path));
    CHECK (juce::File (path).existsAsFile());
    CHECK (phazite::schema::isSoundFileProperty (phazite::schema::samplerSampleFile));
    const auto& properties = phazite::getSoundProperties (Reverb::info);
    CHECK (std::find (properties.begin(), properties.end(), phazite::schema::samplerSampleFile) != properties.end());

    const auto other = screen.song.addTrack ("Other");
    phazite::DeviceID made;
    {
        const phazite::UndoStep step (song, "Add Device");
        made = phazite::addDeviceFromPreset (song, {}, other, preset, nullptr);
    }
    REQUIRE (made.isValid());
    phazite::test::waitForAudioWork();
    CHECK (phazite::getImpulseName (song, made) == juce::String ("Plate"));
    phazite::getSession (screen.song.context)->update();
    const auto* copy = phazite::findProcessor<Reverb> (phazite::makeDeviceHandle (song, made));
    REQUIRE (copy != nullptr);
    CHECK (copy->getSound() != nullptr);
    phazite::test::checkSong (song);

    // The project's copy gone, the project opened again: the reverb plays no sound, and its wet side silence.
    REQUIRE (phazite::findProjectFile (song, screen.getSoundFile()).deleteFile());
    screen.song.reopen();
    CHECK (screen.getPlayed().getSound() == nullptr);
    CHECK (phazite::getImpulseSound (screen.getSong(), screen.reverb) == nullptr);
    phazite::test::checkSong (screen.getSong());
}
