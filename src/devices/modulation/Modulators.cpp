// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Modulators.h"
#include "Modulation.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"

#include <PhaziteText/devices-dsp.h>
#include <PhaziteText/devices-modulators.h>
#include <algorithm>
#include <cmath>
#include <optional>
#include <span>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::modulators;
    namespace noteValues = ::phazite::text::devices::dsp::noteValues;

    // How a cycle is timed: on from where it was (free), where the song is (with the transport), or from each note.
    enum Sync
    {
        free,
        transport,
        note
    };

    // Its rate, in hertz (0) or in lengths of the song: four bars, two, one (1 to 3), each as long as the time signature
    // makes a bar, then each note value from a half to a sixty-fourth as a triplet, straight and dotted (4 to 21), whatever
    // the time signature.
    constexpr int longestLength = 1, longestNote = 4, shortestLength = 21;

    bool isInBars (int rateType) noexcept
    {
        return rateType >= longestLength && rateType < longestNote;
    }

    bool isNoteValue (int rateType) noexcept
    {
        return rateType >= longestNote && rateType <= shortestLength;
    }

    double getBars (int rateType) noexcept
    {
        return std::ldexp (1.0, 3 - rateType); // four, two, one
    }

    // A note value's length in beats (quarter notes): a whole note is four.
    double getNoteBeats (int rateType) noexcept
    {
        constexpr double feels[] = { 2.0 / 3.0, 1.0, 1.5 };  // a triplet, straight, dotted
        const auto noteValue = (rateType - longestNote) / 3; // a half note, then a quarter, down to a sixty-fourth
        return 4.0 * std::ldexp (1.0, -(noteValue + 1)) * feels[(rateType - longestNote) % 3];
    }

    // What the parameters that pick one of several mean, each from 0 up.
    constexpr std::string_view syncChoices[] = { words::syncChoices::free, words::syncChoices::transport, words::syncChoices::note };
    constexpr std::string_view syncChoiceIDs[] = { "Free", "Transport", "Note" }; // the names saved in projects
    // The rates in bars and note values, shown as the note values are everywhere (NoteValues.h: "1 bar", "1/2T"), and saved
    // by the names they were first saved by.
    constexpr std::string_view rateTypeChoices[] = { words::rateTypeChoices::hertz,
                                                     noteValues::bars4,
                                                     noteValues::bars2,
                                                     noteValues::bar1,
                                                     "1/2T",
                                                     "1/2",
                                                     "1/2D",
                                                     "1/4T",
                                                     "1/4",
                                                     "1/4D",
                                                     "1/8T",
                                                     "1/8",
                                                     "1/8D",
                                                     "1/16T",
                                                     "1/16",
                                                     "1/16D",
                                                     "1/32T",
                                                     "1/32",
                                                     "1/32D",
                                                     "1/64T",
                                                     "1/64",
                                                     "1/64D" };
    constexpr std::string_view rateTypeChoiceIDs[] = {
        "Hertz", "4 Bars", "2 Bars", "1 Bar", "1/2 T",  "1/2",    "1/2 D", "1/4 T",  "1/4",    "1/4 D", "1/8 T",
        "1/8",   "1/8 D",  "1/16 T", "1/16",  "1/16 D", "1/32 T", "1/32",  "1/32 D", "1/64 T", "1/64",  "1/64 D"
    }; // the names saved in projects
    constexpr std::string_view waveChoices[] = {
        words::waveChoices::sine,       words::waveChoices::triangle, words::waveChoices::sawUp,      words::waveChoices::sawDown,
        words::waveChoices::square,     words::waveChoices::stepsUp4, words::waveChoices::stepsDown4, words::waveChoices::stepsUp8,
        words::waveChoices::stepsDown8, words::waveChoices::random,   words::waveChoices::noise
    };
    constexpr std::string_view waveChoiceIDs[] = {
        "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "4 Steps Up", "4 Steps Down", "8 Steps Up", "8 Steps Down", "Random", "Noise"
    }; // the names saved in projects
    constexpr std::string_view polarityChoices[] = { words::polarityChoices::unipolar, words::polarityChoices::bipolar };
    constexpr std::string_view polarityChoiceIDs[] = { "Unipolar", "Bipolar" }; // the names saved in projects
    constexpr std::string_view randomTypeChoices[] = { words::randomTypeChoices::random, words::randomTypeChoices::noise };
    constexpr std::string_view randomTypeChoiceIDs[] = { "Random", "Noise" }; // the names saved in projects
    constexpr std::string_view followsChoices[] = { words::followsChoices::pitch, words::followsChoices::velocity };
    constexpr std::string_view followsChoiceIDs[] = { "Pitch", "Velocity" }; // the names saved in projects
    constexpr std::string_view modeChoices[] = { words::modeChoices::absolute, words::modeChoices::relative };
    constexpr std::string_view modeChoiceIDs[] = { "Absolute", "Relative" }; // the names saved in projects

    // Each kind's parameters, by their places in its table (each enum's count after its last).
    namespace lfo
    {
        enum Parameter
        {
            wave,
            syncType,
            rate,
            rateType,
            depth,
            bipolar,
            phase,
            offset,
            numParameters
        };
    } // namespace lfo

    namespace follower
    {
        enum Parameter
        {
            gainDb,
            attack,
            hold,
            release,
            depth,
            offset,
            lowPassEnabled,
            highPassEnabled,
            lowPassFrequency,
            highPassFrequency,
            numParameters
        };
    } // namespace follower

    namespace steps
    {
        enum Parameter
        {
            syncType,
            numSteps,
            rate,
            rateType,
            depth,
            numParameters
        };
    } // namespace steps

    namespace randomSource
    {
        enum Parameter
        {
            type,
            shape,
            syncType,
            rate,
            rateType,
            depth,
            stepDepth,
            smooth,
            bipolar,
            numParameters
        };
    } // namespace randomSource

    namespace breakpoints
    {
        // The start's level, then each point's level, time and curve, which the envelope reads in turn from the start's on.
        enum Parameter
        {
            numActivePoints,
            syncType,
            rate,
            rateType,
            depth,
            bipolar,
            stageZeroValue,
            stageOneValue,
            stageOneTime,
            stageOneCurve,
            stageTwoValue,
            stageTwoTime,
            stageTwoCurve,
            stageThreeValue,
            stageThreeTime,
            stageThreeCurve,
            stageFourValue,
            stageFourTime,
            stageFourCurve,
            numParameters
        };
    } // namespace breakpoints

    namespace noteFollower
    {
        enum Parameter
        {
            type,
            mode,
            relativeRoot,
            relativeSpread,
            numParameters
        };
    } // namespace noteFollower

    // What several kinds share: how a cycle is timed, and its rate, in hertz or in lengths of the song (getBars(),
    // getNoteBeats()).
    constexpr ParameterInfo syncParameter { .id = "syncType",
                                            .name = words::parameters::syncType,
                                            .minimum = 0.0f,
                                            .maximum = 2.0f,
                                            .defaultValue = 0.0f,
                                            .unit = Unit::choice,
                                            .choices = syncChoices,
                                            .choiceIDs = syncChoiceIDs };
    constexpr ParameterInfo rateParameter { .id = "rate",
                                            .name = words::parameters::rate,
                                            .minimum = 0.01f,
                                            .maximum = 50.0f,
                                            .defaultValue = 1.0f,
                                            .unit = Unit::hertz,
                                            .scale = Scale::logarithmic };
    constexpr ParameterInfo rateTypeParameter { .id = "rateType",
                                                .name = words::parameters::rateType,
                                                .minimum = 0.0f,
                                                .maximum = 21.0f,
                                                .defaultValue = 3.0f,
                                                .unit = Unit::choice,
                                                .choices = rateTypeChoices,
                                                .choiceIDs = rateTypeChoiceIDs };
    constexpr ParameterInfo polarityParameter { .id = "bipolar",
                                                .name = words::parameters::bipolar,
                                                .minimum = 0.0f,
                                                .maximum = 1.0f,
                                                .defaultValue = 0.0f,
                                                .unit = Unit::choice,
                                                .choices = polarityChoices,
                                                .choiceIDs = polarityChoiceIDs };

    // A plain number from 0 to 1 (or from minimum), as the depths, the levels and the times along an envelope are.
    constexpr ParameterInfo makeAmount (std::string_view id, std::string_view name, float defaultValue, float minimum = 0.0f,
                                        float maximum = 1.0f)
    {
        return { .id = id, .name = name, .minimum = minimum, .maximum = maximum, .defaultValue = defaultValue };
    }

    // An envelope follower's time, in milliseconds, with 50 ms halfway along its knob.
    constexpr ParameterInfo makeFollowerTime (std::string_view id, std::string_view name, float minimum, float defaultValue)
    {
        return { .id = id,
                 .name = name,
                 .minimum = minimum,
                 .maximum = 5000.0f,
                 .defaultValue = defaultValue,
                 .unit = Unit::milliseconds,
                 .midpoint = 50.0f };
    }

    constexpr ParameterInfo makeToggle (std::string_view id, std::string_view name)
    {
        return { .id = id, .name = name, .minimum = 0.0f, .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::toggle };
    }

    constexpr ParameterInfo makeChoice (std::string_view id, std::string_view name, std::span<const std::string_view> choices,
                                        std::span<const std::string_view> choiceIDs, float defaultValue)
    {
        return { .id = id,
                 .name = name,
                 .minimum = 0.0f,
                 .maximum = (float) choices.size() - 1.0f,
                 .defaultValue = defaultValue,
                 .unit = Unit::choice,
                 .choices = choices,
                 .choiceIDs = choiceIDs };
    }

    // A whole number from minimum to maximum, with its midpoint (if any) halfway along its knob.
    constexpr ParameterInfo makeCount (std::string_view id, std::string_view name, float minimum, float maximum, float defaultValue,
                                       std::optional<float> midpoint = {})
    {
        return { .id = id,
                 .name = name,
                 .minimum = minimum,
                 .maximum = maximum,
                 .defaultValue = defaultValue,
                 .unit = Unit::none,
                 .midpoint = midpoint,
                 .step = 1.0f };
    }

    constexpr auto lfoParameters = makeParameterTable<lfo::numParameters> ({
        { lfo::wave, makeChoice ("wave", words::lfo::wave, waveChoices, waveChoiceIDs, 0.0f) },
        { lfo::syncType, syncParameter },
        { lfo::rate, rateParameter },
        { lfo::rateType, rateTypeParameter },
        { lfo::depth, makeAmount ("depth", words::lfo::depth, 1.0f) },
        { lfo::bipolar, polarityParameter },
        { lfo::phase, makeAmount ("phase", words::lfo::phase, 0.0f) },
        { lfo::offset, makeAmount ("offset", words::lfo::offset, 0.0f) },
    });

    constexpr auto followerParameters = makeParameterTable<follower::numParameters> ({
        { follower::gainDb,
          { .id = "gainDb",
            .name = words::follower::gainDb,
            .minimum = -20.0f,
            .maximum = 20.0f,
            .defaultValue = 0.0f,
            .unit = Unit::decibels,
            .step = 0.001f } },
        { follower::attack, makeFollowerTime ("attack", words::follower::attack, 1.0f, 100.0f) },
        { follower::hold, makeFollowerTime ("hold", words::follower::hold, 0.0f, 0.0f) },
        { follower::release, makeFollowerTime ("release", words::follower::release, 1.0f, 500.0f) },
        { follower::depth, makeAmount ("depth", words::follower::depth, 1.0f, -1.0f) },
        { follower::offset, makeAmount ("offset", words::follower::offset, 0.0f) },
        { follower::lowPassEnabled, makeToggle ("lowPassEnabled", words::follower::lowPassEnabled) },
        { follower::highPassEnabled, makeToggle ("highPassEnabled", words::follower::highPassEnabled) },
        { follower::lowPassFrequency,
          { .id = "lowPassFrequency",
            .name = words::follower::lowPassFrequency,
            .minimum = 20.0f,
            .maximum = 20000.0f,
            .defaultValue = 2000.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { follower::highPassFrequency,
          { .id = "highPassFrequency",
            .name = words::follower::highPassFrequency,
            .minimum = 20.0f,
            .maximum = 20000.0f,
            .defaultValue = 500.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
    });

    constexpr auto stepsParameters = makeParameterTable<steps::numParameters> ({
        { steps::syncType, syncParameter },
        { steps::numSteps, makeCount ("numSteps", words::steps::numSteps, 2.0f, 64.0f, 16.0f, 31.0f) },
        { steps::rate, rateParameter },
        { steps::rateType, rateTypeParameter },
        { steps::depth, makeAmount ("depth", words::steps::depth, 1.0f, -1.0f) },
    });

    constexpr auto randomParameters = makeParameterTable<randomSource::numParameters> ({
        { randomSource::type, makeChoice ("type", words::random::type, randomTypeChoices, randomTypeChoiceIDs, 0.0f) },
        { randomSource::shape, makeAmount ("shape", words::random::shape, 0.0f) },
        { randomSource::syncType, syncParameter },
        { randomSource::rate, rateParameter },
        { randomSource::rateType, rateTypeParameter },
        { randomSource::depth, makeAmount ("depth", words::random::depth, 1.0f) },
        { randomSource::stepDepth, makeAmount ("stepDepth", words::random::stepDepth, 1.0f) },
        { randomSource::smooth, makeAmount ("smooth", words::random::smooth, 0.0f) },
        { randomSource::bipolar, polarityParameter },
    });

    constexpr auto breakpointParameters = makeParameterTable<breakpoints::numParameters> ({
        { breakpoints::numActivePoints, makeCount ("numActivePoints", words::breakpoint::numActivePoints, 1.0f, 4.0f, 4.0f) },
        { breakpoints::syncType, syncParameter },
        { breakpoints::rate, rateParameter },
        { breakpoints::rateType, rateTypeParameter },
        { breakpoints::depth, makeAmount ("depth", words::breakpoint::depth, 1.0f) },
        { breakpoints::bipolar, polarityParameter },
        { breakpoints::stageZeroValue, makeAmount ("stageZeroValue", words::breakpoint::stageZeroValue, 0.0f) },
        { breakpoints::stageOneValue, makeAmount ("stageOneValue", words::breakpoint::stageOneValue, 1.0f) },
        { breakpoints::stageOneTime, makeAmount ("stageOneTime", words::breakpoint::stageOneTime, 0.25f) },
        { breakpoints::stageOneCurve, makeAmount ("stageOneCurve", words::breakpoint::stageOneCurve, 0.0f, -0.5f, 0.5f) },
        { breakpoints::stageTwoValue, makeAmount ("stageTwoValue", words::breakpoint::stageTwoValue, 0.5f) },
        { breakpoints::stageTwoTime, makeAmount ("stageTwoTime", words::breakpoint::stageTwoTime, 0.5f) },
        { breakpoints::stageTwoCurve, makeAmount ("stageTwoCurve", words::breakpoint::stageTwoCurve, 0.0f, -0.5f, 0.5f) },
        { breakpoints::stageThreeValue, makeAmount ("stageThreeValue", words::breakpoint::stageThreeValue, 0.5f) },
        { breakpoints::stageThreeTime, makeAmount ("stageThreeTime", words::breakpoint::stageThreeTime, 0.75f) },
        { breakpoints::stageThreeCurve, makeAmount ("stageThreeCurve", words::breakpoint::stageThreeCurve, 0.0f, -0.5f, 0.5f) },
        { breakpoints::stageFourValue, makeAmount ("stageFourValue", words::breakpoint::stageFourValue, 0.0f) },
        { breakpoints::stageFourTime, makeAmount ("stageFourTime", words::breakpoint::stageFourTime, 1.0f) },
        { breakpoints::stageFourCurve, makeAmount ("stageFourCurve", words::breakpoint::stageFourCurve, 0.0f, -0.5f, 0.5f) },
    });

    // Each point's level, time and curve in turn after the start's level, as the envelope reads them.
    static_assert (breakpoints::stageFourCurve == breakpoints::stageZeroValue + 3 * 4);

    constexpr auto noteFollowerParameters = makeParameterTable<noteFollower::numParameters> ({
        { noteFollower::type, makeChoice ("type", words::noteFollower::type, followsChoices, followsChoiceIDs, 0.0f) },
        { noteFollower::mode, makeChoice ("mode", words::noteFollower::mode, modeChoices, modeChoiceIDs, 0.0f) },
        { noteFollower::relativeRoot, makeCount ("relativeRoot", words::noteFollower::relativeRoot, 1.0f, 127.0f, 60.0f, 63.5f) },
        { noteFollower::relativeSpread, makeCount ("relativeSpread", words::noteFollower::relativeSpread, 1.0f, 64.0f, 12.0f, 32.0f) },
    });

    // The parameters that time a cycle, by kind.
    struct Timing
    {
        int syncType, rate, rateType;
    };

    Timing getTiming (ModulatorKind kind) noexcept
    {
        switch (kind)
        {
            case ModulatorKind::lfo:
                return { lfo::syncType, lfo::rate, lfo::rateType };
            case ModulatorKind::steps:
                return { steps::syncType, steps::rate, steps::rateType };
            case ModulatorKind::random:
                return { randomSource::syncType, randomSource::rate, randomSource::rateType };
            case ModulatorKind::breakpoints:
                return { breakpoints::syncType, breakpoints::rate, breakpoints::rateType };
            case ModulatorKind::envelopeFollower:
            case ModulatorKind::noteFollower:
                break;
        }

        return { -1, -1, -1 };
    }

    // Where a value is in its cycle, from 0 up to (not including) 1.
    double getFraction (double cycles) noexcept
    {
        return cycles - std::floor (cycles);
    }

    // Eased in and out: slow at both ends, as a smoothstep.
    float easeInOut (float along) noexcept
    {
        return along * along * (3.0f - 2.0f * along);
    }

    // A modulator's value from 0 to 1 as it puts it out: from -1 to 1 if it is bipolar.
    float toOutput (float value, bool bipolar) noexcept
    {
        return bipolar ? 2.0f * value - 1.0f : value;
    }
} // namespace

std::span<const ParameterInfo> getModulatorParameters (ModulatorKind kind)
{
    switch (kind)
    {
        case ModulatorKind::lfo:
            return lfoParameters;
        case ModulatorKind::envelopeFollower:
            return followerParameters;
        case ModulatorKind::steps:
            return stepsParameters;
        case ModulatorKind::random:
            return randomParameters;
        case ModulatorKind::breakpoints:
            return breakpointParameters;
        case ModulatorKind::noteFollower:
            return noteFollowerParameters;
    }

    return {};
}

int findModulatorParameter (ModulatorKind kind, std::string_view id)
{
    const auto parameters = getModulatorParameters (kind);

    for (size_t i = 0; i < parameters.size(); ++i)
        if (parameters[i].id == id)
            return (int) i;

    return -1;
}

Modulator::Modulator (ModulatorKind k)
    : kind (k)
{
}

void Modulator::prepare (double rate, std::uint32_t randomSeed)
{
    sampleRate = rate;
    seed = randomSeed;
    lowPassFrequency = highPassFrequency = 0.0f;
    reset();
}

void Modulator::reset()
{
    random.setSeed ((juce::int64) seed);
    cycle = 0.0;
    lastPoint = 0.0f;
    fromRandom = toRandom = 0.0f;
    noteStarted = false;
    envelope = 0.0f;
    holdLeft = 0;
    lowPass.reset();
    highPass.reset();
    lastNote = -1;
    lastVelocity = 0;
    noteValue = -1.0f; // the lowest note's, until a note is heard
}

void Modulator::noteOn (int pitch, int velocity) noexcept
{
    noteStarted = true;
    lastNote = pitch;
    lastVelocity = velocity;
}

void Modulator::listen (const float* const* channels, int numChannels, int numSamples, std::span<const float> parameters) noexcept
{
    if (kind != ModulatorKind::envelopeFollower || numChannels <= 0)
        return;

    // The sound, its channels mixed, through its filters if they are on (a high-pass to leave out its lows, a low-pass its
    // highs), then its level by its gain. The envelope rises toward it at its attack and falls at its release, each a time
    // constant (as far as 1 - 1/e of the way in that time), and holds a peak for its hold first.
    const auto getStep = [this] (float milliseconds)
    { return 1.0f - std::exp (-1.0f / (std::max (milliseconds, 0.01f) * 0.001f * (float) sampleRate)); };
    const auto attackStep = getStep (parameters[follower::attack]);
    const auto releaseStep = getStep (parameters[follower::release]);
    const auto holdSamples = (int) std::lround (parameters[follower::hold] * 0.001 * sampleRate);
    const auto gain = dsp::decibelsToGain (parameters[follower::gainDb]);
    const auto lowPassOn = isOn (parameters, follower::lowPassEnabled), highPassOn = isOn (parameters, follower::highPassEnabled);

    if (! juce::exactlyEqual (lowPassFrequency, parameters[follower::lowPassFrequency]))
    {
        lowPassFrequency = parameters[follower::lowPassFrequency];
        lowPass.setCoefficients (juce::IIRCoefficients::makeLowPass (sampleRate, lowPassFrequency));
    }

    if (! juce::exactlyEqual (highPassFrequency, parameters[follower::highPassFrequency]))
    {
        highPassFrequency = parameters[follower::highPassFrequency];
        highPass.setCoefficients (juce::IIRCoefficients::makeHighPass (sampleRate, highPassFrequency));
    }

    for (int i = 0; i < numSamples; ++i)
    {
        auto mixed = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            mixed += channels[channel][i];

        mixed /= (float) numChannels;

        if (highPassOn)
            mixed = highPass.processSingleSampleRaw (mixed);

        if (lowPassOn)
            mixed = lowPass.processSingleSampleRaw (mixed);

        const auto level = std::abs (mixed) * gain;

        if (level >= envelope)
        {
            envelope += (level - envelope) * attackStep;
            holdLeft = holdSamples;
        }
        else if (holdLeft > 0)
        {
            --holdLeft;
        }
        else
        {
            envelope += (level - envelope) * releaseStep;
        }

        envelope = std::clamp (envelope, 0.0f, 1.0f);
    }
}

double Modulator::movePhase (std::span<const float> parameters, double units, const SongPlace& place, double seconds) noexcept
{
    const auto timing = getTiming (kind);
    const auto sync = choice<Sync> (parameters, timing.syncType, (int) std::size (syncChoices));
    const auto rateType = choice<int> (parameters, timing.rateType, (int) std::size (rateTypeChoices));
    const auto rate = std::max (0.01, (double) parameters[(size_t) timing.rate]);
    const auto inBars = isInBars (rateType), inNotes = isNoteValue (rateType);

    // With the transport: as many cycles in as the song is, from its start, in bars, in beats or in seconds.
    if (sync == transport)
    {
        const auto cycles = inBars    ? std::max (0.0, place.bars) / getBars (rateType) * rate
                            : inNotes ? std::max (0.0, place.beats) / getNoteBeats (rateType) * rate
                                      : std::max (0.0, place.seconds) * rate;
        return getFraction (cycles / units);
    }

    // Free, or from the last note started: on from where it was, by the time to the next control point.
    if (sync == note && noteStarted)
        cycle = 0.0;

    const auto beatSeconds = 60.0 / place.tempo;
    const auto lengthSeconds = inBars    ? getBars (rateType) * (beatSeconds * place.barLength)
                               : inNotes ? getNoteBeats (rateType) * beatSeconds
                                         : 1.0;
    const auto cycleSeconds = units * (inBars || inNotes ? lengthSeconds / rate : 1.0 / rate);
    const auto at = cycle;
    cycle = getFraction (cycle + seconds / cycleSeconds);
    return at;
}

float Modulator::getLfoValue (std::span<const float> parameters, float point) noexcept
{
    point = (float) getFraction ((double) point + parameters[lfo::phase]);

    // Each cycle that starts picks the random waves' next value: the random wave holds it for the cycle, and noise glides to
    // it over the cycle, eased in and out.
    if (point < lastPoint)
    {
        fromRandom = toRandom;
        toRandom = random.nextFloat();
    }

    lastPoint = point;
    const auto wave = choice<LfoWave> (parameters, lfo::wave, (int) LfoWave::noise + 1);
    const auto value = wave == LfoWave::random  ? toRandom
                       : wave == LfoWave::noise ? fromRandom + (toRandom - fromRandom) * easeInOut (point)
                                                : getWaveValue (wave, point);
    return toOutput (value * parameters[lfo::depth] + parameters[lfo::offset],
                     choice<int> (parameters, lfo::bipolar, (int) std::size (polarityChoices)) == 1);
}

float Modulator::getRandomValue (std::span<const float> parameters, float point) noexcept
{
    // Each cycle that starts picks a target: somewhere within its step depth of the last (a part of the whole range),
    // inside the range, from -1 or 0 to 1.
    const auto bipolar = choice<int> (parameters, randomSource::bipolar, (int) std::size (polarityChoices)) == 1;
    const auto lowest = bipolar ? -1.0f : 0.0f;

    if (point < lastPoint)
    {
        fromRandom = toRandom;
        const auto reach = parameters[randomSource::stepDepth] * (1.0f - lowest);
        toRandom = std::clamp (fromRandom + (2.0f * random.nextFloat() - 1.0f) * reach, lowest, 1.0f);
    }

    lastPoint = point;

    // It holds the last target, then glides to the new one over the end of the cycle that its shape takes, in a line, or
    // eased in and out as far as it is smoothed.
    const auto glide = std::clamp (parameters[randomSource::shape], 0.0f, 1.0f);
    auto value = fromRandom;

    if (glide > 0.0f && point >= 1.0f - glide)
    {
        const auto along = std::clamp ((point - (1.0f - glide)) / glide, 0.0f, 1.0f);
        const auto smooth = std::clamp (parameters[randomSource::smooth], 0.0f, 1.0f);
        value = fromRandom + (toRandom - fromRandom) * ((1.0f - smooth) * along + smooth * easeInOut (along));
    }

    return value * parameters[randomSource::depth];
}

float Modulator::getBreakpointValue (std::span<const float> parameters, float point) const noexcept
{
    // Up to four stages after its start, each to its value by its time (a part of the cycle), its line bent by its curve
    // (from -0.5 to 0.5, half the ease of devices/dsp/Math.h); after the last, it holds that one's value.
    const auto count = juce::jlimit (1, 4, juce::roundToInt (parameters[breakpoints::numActivePoints]));
    auto startTime = 0.0f, value = parameters[breakpoints::stageZeroValue];

    for (int stage = 1; stage <= count; ++stage)
    {
        const auto first = (size_t) breakpoints::stageZeroValue + 1 + (size_t) (stage - 1) * 3;
        const auto endValue = parameters[first], endTime = parameters[first + 1], curve = parameters[first + 2];

        if (point < endTime)
        {
            const auto length = endTime - startTime;
            const auto along = length > 0.0f ? std::clamp ((point - startTime) / length, 0.0f, 1.0f) : 1.0f;
            const auto ease = std::clamp ((double) curve * 2.0, -1.0, 1.0);
            value += (endValue - value) * (float) dsp::getEasedProgress (along, ease);
            break;
        }

        startTime = endTime;
        value = endValue;
    }

    return toOutput (value * parameters[breakpoints::depth],
                     choice<int> (parameters, breakpoints::bipolar, (int) std::size (polarityChoices)) == 1);
}

float Modulator::next (std::span<const float> parameters, std::span<const float> stepValues, const SongPlace& place,
                       double seconds) noexcept
{
    auto value = 0.0f;

    switch (kind)
    {
        case ModulatorKind::lfo:
            value = getLfoValue (parameters, (float) movePhase (parameters, 1.0, place, seconds));
            break;

        case ModulatorKind::random:
            value = getRandomValue (parameters, (float) movePhase (parameters, 1.0, place, seconds));
            break;

        case ModulatorKind::breakpoints:
            value = getBreakpointValue (parameters, (float) movePhase (parameters, 1.0, place, seconds));
            break;

        case ModulatorKind::steps:
        {
            // Its pattern is its cycle, each step one length of its rate.
            const auto numSteps = juce::jlimit (2, maxSteps, juce::roundToInt (parameters[steps::numSteps]));
            const auto at = movePhase (parameters, numSteps, place, seconds);
            const auto step = std::min (numSteps - 1, (int) (at * numSteps));
            const auto stepValue = (size_t) step < stepValues.size() ? std::clamp (stepValues[(size_t) step], -1.0f, 1.0f) : 0.0f;
            value = stepValue * parameters[steps::depth];
            break;
        }

        case ModulatorKind::envelopeFollower:
            value = envelope * parameters[follower::depth] + parameters[follower::offset];
            break;

        case ModulatorKind::noteFollower:
        {
            // The last note's pitch or velocity: from a root, a spread above it reaching 1; or across the whole range, from
            // -1 at 0 to 1 at 127.
            if (const auto heard =
                    choice<int> (parameters, noteFollower::type, (int) std::size (followsChoices)) == 1 ? lastVelocity : lastNote;
                lastNote >= 0)
            {
                const auto relative = choice<int> (parameters, noteFollower::mode, (int) std::size (modeChoices)) == 1;
                noteValue = relative ? ((float) heard - parameters[noteFollower::relativeRoot])
                                           / std::max (1.0f, parameters[noteFollower::relativeSpread])
                                     : (float) heard / 63.5f - 1.0f;
            }

            value = noteValue;
            break;
        }
    }

    noteStarted = false;
    return value;
}
} // namespace phazite::devices
