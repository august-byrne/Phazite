// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Time.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"

#include <PhaziteText/devices-dsp.h>
#include <PhaziteText/devices-time.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::time;
    namespace noteNames = ::phazite::text::devices::dsp::noteValues;

    constexpr std::string_view modes[] = { words::modes::halfSpeed, words::modes::stutter, words::modes::tapeStop };
    constexpr std::string_view modeIDs[] = { "Half Speed", "Stutter", "Tape Stop" }; // the names saved in projects
    constexpr std::string_view speeds[] = { "1/4", "1/2", "2/3", "3/4" };
    constexpr std::string_view everyChoices[] = { words::everyChoices::off, "1/4", "1/2", noteNames::bar1, noteNames::bars2 };
    constexpr std::string_view everyChoiceIDs[] = { "Off", "1/4", "1/2", "1 bar", "2 bars" }; // the names saved in projects
    constexpr std::span<const std::string_view> noteValues { dsp::noteValueNames, (size_t) Time::numNoteValues };
    constexpr std::span<const std::string_view> noteValuesSaved { dsp::noteValueIDs, (size_t) Time::numNoteValues };
    constexpr std::span<const std::string_view> sliceValues { dsp::noteValueNames, (size_t) Time::numSliceValues };
    constexpr std::span<const std::string_view> sliceValuesSaved { dsp::noteValueIDs, (size_t) Time::numSliceValues };
    static_assert (dsp::noteValueLengths[Time::numNoteValues - 1].bars > 0.0);  // the last, four bars
    static_assert (dsp::noteValueLengths[Time::numSliceValues - 1].bars > 0.0); // the last slice, a bar

    // The IDs are saved in projects.
    constexpr auto parameters = makeParameterTable<Time::numParameters> ({
        { Time::mode,
          { .id = "mode",
            .name = words::parameters::mode,
            .maximum = 2.0f,
            .defaultValue = 0.0f,
            .unit = Unit::choice,
            .choices = modes,
            .choiceIDs = modeIDs,
            .help = words::help::mode } },
        { Time::engage,
          { .id = "engage",
            .name = words::parameters::engage,
            .maximum = 1.0f,
            .defaultValue = 1.0f,
            .unit = Unit::toggle,
            .help = words::help::engage } },
        { Time::loop,
          { .id = "loop",
            .name = words::parameters::loop,
            .maximum = (float) Time::numNoteValues - 1.0f,
            .defaultValue = 11.0f, // a half note: half a bar of 4/4
            .unit = Unit::choice,
            .choices = noteValues,
            .choiceIDs = noteValuesSaved,
            .choicesAreAScale = true,
            .help = words::help::loop } },
        { Time::speed,
          { .id = "speed",
            .name = words::parameters::speed,
            .maximum = 3.0f,
            .defaultValue = 1.0f, // 1/2
            .unit = Unit::choice,
            .choices = speeds,
            .choiceIDs = speeds,
            .choicesAreAScale = true,
            .help = words::help::speed } },
        { Time::smooth,
          { .id = "smooth", .name = words::parameters::smooth, .defaultValue = 0.2f, .unit = Unit::percent, .help = words::help::smooth } },
        { Time::slice,
          { .id = "slice",
            .name = words::parameters::slice,
            .maximum = (float) Time::numSliceValues - 1.0f,
            .defaultValue = 5.0f, // an eighth note
            .unit = Unit::choice,
            .choices = sliceValues,
            .choiceIDs = sliceValuesSaved,
            .choicesAreAScale = true,
            .help = words::help::slice } },
        { Time::every,
          { .id = "every",
            .name = words::parameters::every,
            .maximum = 4.0f,
            .defaultValue = 0.0f,
            .unit = Unit::choice,
            .choices = everyChoices,
            .choiceIDs = everyChoiceIDs,
            .choicesAreAScale = true,
            .help = words::help::every } },
        { Time::gate,
          { .id = "gate",
            .name = words::parameters::gate,
            .minimum = 0.05f,
            .maximum = 1.0f,
            .defaultValue = 1.0f,
            .unit = Unit::percent,
            .help = words::help::gate } },
        { Time::pitch,
          { .id = "pitch",
            .name = words::parameters::pitch,
            .minimum = -12.0f,
            .maximum = 12.0f,
            .defaultValue = 0.0f,
            .unit = Unit::semitones,
            .help = words::help::pitch } },
        { Time::stopSync,
          { .id = "stopSync",
            .name = words::parameters::stopSync,
            .maximum = 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::toggle,
            .help = words::help::stopSync } },
        { Time::stopNote,
          { .id = "stopNote",
            .name = words::parameters::stopNote,
            .maximum = (float) Time::numNoteValues - 1.0f,
            .defaultValue = 8.0f, // a quarter note
            .unit = Unit::choice,
            .choices = noteValues,
            .choiceIDs = noteValuesSaved,
            .choicesAreAScale = true,
            .help = words::help::stopNote } },
        { Time::stop,
          { .id = "stop",
            .name = words::parameters::stop,
            .minimum = 10.0f,
            .maximum = 4000.0f,
            .defaultValue = 400.0f,
            .unit = Unit::milliseconds,
            .midpoint = 400.0f,
            .help = words::help::stop } },
        { Time::start,
          { .id = "start",
            .name = words::parameters::start,
            .maximum = 4000.0f,
            .defaultValue = 150.0f,
            .unit = Unit::milliseconds,
            .midpoint = 300.0f,
            .help = words::help::start } },
        { Time::curve,
          { .id = "curve",
            .name = words::parameters::curve,
            .minimum = -1.0f,
            .maximum = 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::percent,
            .help = words::help::curve } },
        { Time::mix, { .id = mixParameterID, .name = words::parameters::mix, .defaultValue = 1.0f, .unit = Unit::percent } },
    });

    constexpr double gridTolerance = 1.0e-6; // a grid line this near, in its own lengths, is reached: so that cut blocks agree
    constexpr float silentPeak = 1.0e-6f;    // -120 dB: a slice no louder holds no sound
    constexpr int modesFade = -1;            // a fade in as long as the mode's own fade

    double getCurvePower (double curve) noexcept
    {
        return 1.0 + 3.0 * std::abs (curve);
    }

    // The effect's share after so many samples of following Engage, a step a sample.
    double rampGain (double gain, bool on, std::int64_t samples, double step) noexcept
    {
        return on ? std::min (1.0, gain + (double) samples * step) : std::max (0.0, gain - (double) samples * step);
    }

    // Whether a block's first two channels are silent as its runner counts silence: every sample a number, none louder.
    bool isQuiet (const ProcessContext& block) noexcept
    {
        for (int channel = 0; channel < std::min (2, block.numChannels); ++channel)
            for (int i = 0; i < block.numSamples; ++i)
                if (! (std::abs (block.channels[channel][i]) <= Played::silence))
                    return false;

        return true;
    }
} // namespace

const DeviceInfo Time::info { .typeID = typeID,
                              .presetFolder = "Time",
                              .name = words::name,
                              .kind = DeviceKind::effect,
                              .family = DeviceFamily::motion,
                              .parameters = parameters };

double Time::getSpeedRatio (Speed choice) noexcept
{
    switch (choice)
    {
        case Speed::quarter:
            return 0.25;
        case Speed::half:
            return 0.5;
        case Speed::twoThirds:
            return 2.0 / 3.0;
        case Speed::threeQuarters:
            return 0.75;
    }

    return 0.5;
}

dsp::NoteLength Time::getEveryLength (Every choice) noexcept
{
    switch (choice)
    {
        case Every::off:
            return {};
        case Every::quarter:
            return { .beats = 1.0 };
        case Every::half:
            return { .beats = 2.0 };
        case Every::bar:
            return { .bars = 1.0 };
        case Every::twoBars:
            return { .bars = 2.0 };
    }

    return {};
}

double Time::getRepeatSpeed (int repeatIndex, int stretchRepeats, double semitones) noexcept
{
    if (stretchRepeats == 1)
        return 1.0;

    const auto last = stretchRepeats > 1 ? stretchRepeats - 1 : repeatsWithoutEvery;
    const auto share = (double) std::clamp (repeatIndex, 0, last) / (double) last;
    return std::exp2 (semitones * share / 12.0);
}

double Time::getStopSpeed (double u, double curve) noexcept
{
    u = std::clamp (u, 0.0, 1.0);
    const auto power = getCurvePower (curve);
    return curve < 0.0 ? std::pow (1.0 - u, power) : 1.0 - std::pow (u, power);
}

double Time::getStopDistance (double u, double curve) noexcept
{
    u = std::clamp (u, 0.0, 1.0);
    const auto power = getCurvePower (curve);
    return curve < 0.0 ? (1.0 - std::pow (1.0 - u, power + 1.0)) / (power + 1.0) : u - std::pow (u, power + 1.0) / (power + 1.0);
}

// The speed rises from the release's along v0 + (1 - v0) g(u), g = 6u - 9u^2 + 4u^3, which is 0 at the start, 1 at the end
// (and level there, so that it meets the sound's speed without a jolt) and has 1 for its mean: the tape reads the start's
// whole length in its time, catching up exactly, its lag behind the sound (1 - v0) u (1 - u)^3 of the start's length,
// at most a tenth of it, and nothing after the release lost or read twice.
double Time::getStartSpeed (double u, double fromSpeed) noexcept
{
    u = std::clamp (u, 0.0, 1.0);
    return fromSpeed + (1.0 - fromSpeed) * (6.0 * u - 9.0 * u * u + 4.0 * u * u * u);
}

double Time::getStartDistance (double u, double fromSpeed) noexcept
{
    u = std::clamp (u, 0.0, 1.0);
    const auto u2 = u * u;
    return fromSpeed * u + (1.0 - fromSpeed) * (3.0 * u2 - 3.0 * u2 * u + u2 * u2);
}

// A stop reads its length times its distance at the end (from 0.2 at a Curve of -100 % to 0.8 at +100 %): no more than the
// take holds, its last sample but one (the sinc's reach past it is silence).
double Time::getLongestStopSeconds (double curveValue, double rate) noexcept
{
    const auto held = std::max (1.0, std::ceil (takeSeconds * rate) - 1.0);
    return held / getStopDistance (1.0, curveValue) / rate;
}

//==============================================================================
double Time::Reader::getPosition() const noexcept
{
    const auto elapsed = (double) age;

    switch (path)
    {
        case Path::steady:
            return from + elapsed * speed;
        case Path::stopping:
            return from + length * startSpeed * getStopDistance (elapsed / length, curve);
        case Path::starting:
            return elapsed >= length ? from + elapsed : from + length * getStartDistance (elapsed / length, startSpeed);
    }

    return from;
}

double Time::Reader::getSpeed() const noexcept
{
    const auto elapsed = (double) age;

    switch (path)
    {
        case Path::steady:
            return speed;
        case Path::stopping:
            return startSpeed * getStopSpeed (elapsed / length, curve);
        case Path::starting:
            return elapsed >= length ? 1.0 : getStartSpeed (elapsed / length, startSpeed);
    }

    return 1.0;
}

float Time::Reader::getGain() const noexcept
{
    auto gain = 1.0;

    if (age < fadeIn)
        gain = (double) age / (double) fadeIn;

    if (age >= fadeOutAt)
        gain *= std::max (0.0, 1.0 - (double) (age - fadeOutAt) / (double) fadeOut);

    // A tape gives less as it slows.
    if (path != Path::steady)
        gain *= std::min (1.0, getSpeed());

    return (float) gain;
}

bool Time::Reader::isDone() const noexcept
{
    return (age >= fadeOutAt && age - fadeOutAt >= fadeOut) || (path == Path::stopping && (double) age >= length);
}

//==============================================================================
Time::Time() = default;

void Time::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
    capacity = std::max (1, (int) std::ceil (takeSeconds * sampleRate));

    for (auto& channels : takes)
        for (auto& samples : channels)
            samples.assign ((size_t) capacity, 0.0f);

    reset();
}

void Time::reset()
{
    written = {};
    origin = {};
    take = 0;
    recordingOn = false;
    recordLimit = capacity;
    silenceReaders();
    fresh = true;
    hasLastValues = false;
    quietSamples = 0;
    couldRest = false;
    cycling = stuttering = false;
    tape = Tape::running;
    tapeReader = -1;
    engagedGain = 0.0;
    tailSeconds = 0.0;
    progress.set (0.0f);
    speedNow.set (1.0f);
    engagedShare.set (0.0f);
}

int Time::getSwitchSamples() const noexcept
{
    return std::max (1, (int) std::lround (switchSeconds * sampleRate));
}

int Time::getFadeSamples (double cycle, float smoothValue) const noexcept
{
    const auto seconds = std::clamp ((double) smoothValue * cycle / sampleRate, shortestFade, longestFade);
    return std::max (1, std::min ((int) std::lround (seconds * sampleRate), (int) (cycle / 2.0)));
}

double Time::getSamples (dsp::NoteLength length, const ProcessContext& block) const noexcept
{
    return length.inBeats (block.barLength > 0.0 ? block.barLength : 4.0) * 60.0 / std::max (block.tempo, 1.0) * sampleRate;
}

int Time::startReader (const Reader& reader) noexcept
{
    auto slot = 0;
    auto quietest = 2.0f;

    for (int i = 0; i < maxReaders; ++i)
    {
        if (! readers[(size_t) i].active)
        {
            slot = i;
            break;
        }

        // Every slot taken: the quietest makes way.
        if (const auto gain = readers[(size_t) i].getGain(); gain < quietest)
        {
            quietest = gain;
            slot = i;
        }
    }

    readers[(size_t) slot] = reader;
    readers[(size_t) slot].active = true;
    return slot;
}

void Time::fadeOutReaders (int over) noexcept
{
    fadeOutReadersAt (0, over);
}

// Each reader that hasn't begun to fade out does so, so many samples from now.
void Time::fadeOutReadersAt (std::int64_t offset, int over) noexcept
{
    for (auto& reader : readers)
        if (reader.active && reader.fadeOutAt > reader.age + offset)
        {
            reader.fadeOutAt = reader.age + offset;
            reader.fadeOut = std::max (1, over);
        }
}

void Time::advanceReaders (std::int64_t by) noexcept
{
    for (auto& reader : readers)
        if (reader.active)
        {
            reader.age += by;

            if (reader.isDone())
                reader.active = false;
        }
}

void Time::silenceReaders() noexcept
{
    for (auto& reader : readers)
        reader.active = false;

    tapeReader = -1;
}

// Whether a reader but one still sounds, or is about to (fading in).
bool Time::othersSound (int except) const noexcept
{
    for (int i = 0; i < maxReaders; ++i)
    {
        const auto& reader = readers[(size_t) i];

        if (i != except && reader.active && (reader.getGain() > 0.0f || reader.age < reader.fadeIn))
            return true;
    }

    return false;
}

int Time::startTake() noexcept
{
    take = 1 - take;
    written[(size_t) take] = 0;
    origin[(size_t) take] = 0;
    recordLimit = capacity;
    recordingOn = true;

    // What still read this take reads it no more: it is written anew.
    for (auto& reader : readers)
        if (reader.active && reader.take == take)
            reader.active = false;

    return take;
}

void Time::readTake (int which, double position, double step, float& left, float& right) const noexcept
{
    // What the take holds from its origin on (before it, silence).
    const auto from = origin[(size_t) which];
    const auto length = written[(size_t) which] - from;
    const auto* first = takes[(size_t) which][0].data() + from;
    const auto* second = takes[(size_t) which][1].data() + from;
    position -= (double) from;
    const auto index = (int) std::floor (position);

    // At a whole sample, read no faster than it came in: that sample, as it came in.
    if (step <= 1.0 && ! (position > (double) index))
    {
        const auto inside = index >= 0 && index < length;
        left = inside ? first[index] : 0.0f;
        right = inside ? second[index] : 0.0f;
        return;
    }

    // A take that no longer grows is read whole, silence beyond its end; one still written to, by the sinc where it reaches
    // no further than what is written.
    const auto growing = recordingOn && which == take && written[(size_t) which] < recordLimit;
    const auto reach = (double) dsp::SincReader::zeroCrossings * std::max (1.0, step) + 1.0;

    if (! growing || position + reach < (double) length)
    {
        sinc.read (first, second, length, position, step, left, right);
        return;
    }

    // Too near the newest sample for the sinc's reach ahead: straight between two samples.
    if (index < 0 || index >= length)
    {
        left = right = 0.0f;
        return;
    }

    if (index == length - 1)
    {
        left = first[index];
        right = second[index];
        return;
    }

    const auto share = (float) (position - (double) index);
    left = first[index] + share * (first[index + 1] - first[index]);
    right = second[index] + share * (second[index + 1] - second[index]);
}

void Time::addRead (const Reader& reader, float& left, float& right) const noexcept
{
    const auto gain = reader.getGain();

    if (gain <= 0.0f)
        return;

    const auto step = reader.getSpeed();
    auto readLeft = 0.0f, readRight = 0.0f;

    if (reader.wrap <= 0.0)
    {
        readTake (reader.take, reader.getPosition(), step, readLeft, readRight);
        left += gain * readLeft;
        right += gain * readRight;
        return;
    }

    // A repeat faster than the sound reads its slice in passes, each starting the slice again `seam` samples before the one
    // before it reaches the slice's end, the two crossfaded over those samples.
    const auto period = std::max (1.0, reader.wrap / reader.speed - reader.seam);
    const auto age = (double) reader.age;
    const auto pass = std::floor (age / period);
    const auto into = age - pass * period;
    auto share = 1.0f;

    if (pass > 0.0 && into < reader.seam)
    {
        share = (float) (into / reader.seam);
        readTake (reader.take, reader.from + (into + period) * reader.speed, step, readLeft, readRight);
        left += gain * (1.0f - share) * readLeft;
        right += gain * (1.0f - share) * readRight;
    }

    readTake (reader.take, reader.from + into * reader.speed, step, readLeft, readRight);
    left += gain * share * readLeft;
    right += gain * share * readRight;
}

// Where the block's first sample is along a grid of a note value, in its lengths, and how far a sample takes it: the song's
// beats or bars while it plays, and the samples since it went on while it is stopped.
bool Time::getGridPlace (const ProcessContext& block, dsp::NoteLength length, double& first, double& step) const noexcept
{
    first = step = 0.0;
    const auto barLength = block.barLength > 0.0 ? block.barLength : 4.0;
    const auto beatsPerSample = std::max (block.tempo, 1.0) / 60.0 / sampleRate;

    if (block.isPlaying && length.bars > 0.0)
    {
        first = block.bars / length.bars;
        step = beatsPerSample / barLength / length.bars;
    }
    else if (block.isPlaying && length.beats > 0.0)
    {
        first = block.beat / length.beats;
        step = beatsPerSample / length.beats;
    }
    else if (const auto samples = getSamples (length, block); samples > 0.0)
    {
        first = (double) (clock - anchor) / samples;
        step = 1.0 / samples;
    }

    return step > 0.0 && std::isfinite (first);
}

int Time::findLines (const ProcessContext& block, dsp::NoteLength length, std::array<int, maxLines>& lines) const noexcept
{
    auto first = 0.0, step = 0.0;

    if (! getGridPlace (block, length, first, step))
        return 0;

    // A line falls on a sample where the grid reaches it, so that two blocks cut anywhere find the same lines.
    auto count = 0;
    const auto reached = std::floor (first + gridTolerance);

    if (reached - gridTolerance > first - step)
        lines[(size_t) count++] = 0;

    for (auto line = reached + 1.0; count < maxLines; line += 1.0)
    {
        const auto at = std::ceil ((line - gridTolerance - first) / step);

        if (at >= (double) block.numSamples)
            break;

        lines[(size_t) count++] = std::max (1, (int) at);
    }

    return count;
}

// After a rest, how many samples before the block's first the grid's last line fell (0: on it), by the same rule, and the
// song as it was there (its tempo, which the note values' lengths had there); -1 for no grid. The line is found in the
// song's beats, which the block has exactly; the samples since it, along the tempo as it went from the last block played to
// this one, straight in beats as the song's ramps are (exact for one ramp through both, otherwise as near).
std::int64_t Time::findLastLine (const ProcessContext& block, dsp::NoteLength length, ProcessContext& atLine) const noexcept
{
    atLine = block;
    auto first = 0.0, step = 0.0;

    if (! getGridPlace (block, length, first, step))
        return -1;

    const auto reached = std::floor (first + gridTolerance);
    const auto atTempoNow = (first - (reached - gridTolerance)) / step;
    auto samples = atTempoNow;

    if (block.isPlaying && block.beat > lastBeat)
    {
        const auto tempoNow = std::max (block.tempo, 1.0);
        const auto slope = (tempoNow - std::max (lastTempo, 1.0)) / (block.beat - lastBeat); // a beat's change
        const auto beats = atTempoNow * tempoNow / 60.0 / sampleRate;
        const auto tempoThen = tempoNow - slope * beats;

        if (tempoThen >= 1.0 && std::abs (slope * beats) > 1.0e-9 * tempoNow)
        {
            samples = 60.0 * sampleRate * std::log (tempoNow / tempoThen) / slope;
            atLine.tempo = tempoThen;
        }
    }

    return std::max<std::int64_t> (0, (std::int64_t) std::floor (samples));
}

//==============================================================================
void Time::startLoop (const ProcessContext& block, int fadeIn)
{
    const auto values = block.parameters;
    const auto which = startTake();
    cycling = true;
    cycleStart = clock;
    cycleSamples = std::min ((double) capacity, std::max (1.0, getSamples (dsp::getNoteLength (values[loop]), block)));
    fadeSamples = getFadeSamples (cycleSamples, values[smooth]);
    loopSpeed = getSpeedRatio (choice<Speed> (values, speed, 4));

    if (! engagedNow && engagedGain <= 0.0)
        return;

    fadeOutReaders (fadeSamples);
    startReader ({ .take = which, .speed = loopSpeed, .fadeIn = fadeIn });
}

// Each pass of the slice, the first and the repeats, ends within its own slot (the shortest the slices' rounding gives it),
// faded out by then: nothing it reads lies beyond its slice.
std::int64_t Time::getPassFadeOutAt (const ProcessContext& block) const noexcept
{
    const auto gated = (std::int64_t) std::llround ((double) block.parameters[gate] * sliceSamples);
    const auto latest = (std::int64_t) std::floor (sliceSamples) - fadeSamples;
    return std::max<std::int64_t> (1, std::min (gated, latest));
}

// A new slice from here, with nothing yet reading it: its length, its stretch, its fade, and a take that records it alone.
void Time::takeSlice (const ProcessContext& block)
{
    const auto values = block.parameters;
    startTake();
    stuttering = true;
    sliceStart = stretchStart = clock;
    repeat = 0;
    slicePeak = 0.0f;
    sliceSamples = std::max (1.0, getSamples (dsp::getNoteLength (values[slice]), block));
    const auto everyLength = getEveryLength (choice<Every> (values, every, 5));
    everySamples = everyLength.inBeats (1.0) > 0.0 ? getSamples (everyLength, block) : 0.0;
    repeatsInStretch = everySamples > 0.0 ? std::max (1, (int) std::lround (everySamples / sliceSamples)) : 0;
    fadeSamples = getFadeSamples (sliceSamples, values[smooth]);
    recordLimit = std::min (capacity, (int) std::ceil (sliceSamples));
    nextRepeat = sliceStart + std::llround (sliceSamples);
    repeatSpeed = 1.0;
}

void Time::startSlice (const ProcessContext& block, int fadeIn)
{
    takeSlice (block);

    // The first pass is the sound as it comes in, read as it is written.
    fadeOutReaders (fadeSamples);
    startReader (
        { .take = take, .fadeIn = fadeIn < 0 ? fadeSamples : fadeIn, .fadeOutAt = getPassFadeOutAt (block), .fadeOut = fadeSamples });
}

Time::Reader Time::makeRepeatReader (const ProcessContext& block) const noexcept
{
    // Each repeat reads the slice from its start, at its own speed; faster than the sound, it reaches the slice's end before
    // its own, and starts the slice again.
    const auto passLength = sliceSamples / repeatSpeed;
    return { .take = take,
             .speed = repeatSpeed,
             .fadeIn = fadeSamples,
             .fadeOutAt = getPassFadeOutAt (block),
             .fadeOut = fadeSamples,
             .wrap = repeatSpeed > 1.0 ? sliceSamples : 0.0,
             .seam = std::max (1.0, std::min ((double) fadeSamples, std::floor (passLength / 2.0))) };
}

void Time::startRepeat (const ProcessContext& block)
{
    ++repeat;
    nextRepeat = sliceStart + std::llround ((double) (repeat + 1) * sliceSamples);
    repeatSpeed = getRepeatSpeed (repeat, repeatsInStretch, (double) block.parameters[pitch]);
    startReader (makeRepeatReader (block));
}

// The repeats begun so many samples after the slice was taken, as they would have begun one by one: the last of them plays
// on from where it is.
void Time::countRepeats (std::int64_t sinceSlice, const ProcessContext& block) noexcept
{
    const auto before = sinceSlice - 1; // the last sample played
    auto count = std::max<std::int64_t> (0, (std::int64_t) std::floor ((double) before / sliceSamples));

    while (std::llround ((double) (count + 1) * sliceSamples) <= before)
        ++count;

    while (count > 0 && std::llround ((double) count * sliceSamples) > before)
        --count;

    if (count <= repeat)
        return;

    repeat = (int) std::min<std::int64_t> (count, std::numeric_limits<int>::max() - 1);
    nextRepeat = sliceStart + std::llround ((double) (repeat + 1) * sliceSamples);
    repeatSpeed = getRepeatSpeed (repeat, repeatsInStretch, (double) block.parameters[pitch]);

    auto reader = makeRepeatReader (block);
    reader.age = clock - (sliceStart + std::llround ((double) repeat * sliceSamples));

    if (! reader.isDone())
        startReader (reader);
}

double Time::getStopSamples (const ProcessContext& block) const noexcept
{
    const auto values = block.parameters;
    const auto wanted =
        isOn (values, stopSync) ? getSamples (dsp::getNoteLength (values[stopNote]), block) : (double) values[stop] * 0.001 * sampleRate;

    // No longer than reads what a take holds.
    const auto longest = std::max (1.0, getLongestStopSeconds ((double) values[curve], sampleRate) * sampleRate);
    return std::clamp (wanted, 1.0, longest);
}

void Time::startStop (const ProcessContext& block, int fadeIn)
{
    const auto curveValue = (double) block.parameters[curve];
    auto length = std::floor (getStopSamples (block));

    // Stopped again as it starts: from where it is, at the speed it is at, on what it reads, no further than the take holds.
    if (tape == Tape::starting && tapeReader >= 0 && readers[(size_t) tapeReader].active)
    {
        const auto& was = readers[(size_t) tapeReader];
        const auto place = was.getPosition();
        const auto speedThen = std::clamp (was.getSpeed(), 0.0, 1.0);

        if (const auto reads = speedThen * getStopDistance (1.0, curveValue); reads > 0.0)
            length = std::max (1.0, std::min (length, std::floor (((double) capacity - 1.0 - place) / reads)));

        const auto reader = Reader { .take = was.take,
                                     .path = Path::stopping,
                                     .from = place,
                                     .startSpeed = speedThen,
                                     .length = length,
                                     .curve = curveValue };
        readers[(size_t) tapeReader].active = false;
        tapeReader = startReader (reader);
        tape = Tape::stopping;
        return;
    }

    // From the sound as it comes in, which it reads as it is written at first: faded in only while another reader still
    // sounds (a jump's, another mode's, Engage's last).
    const auto fade = std::max (fadeIn, tape == Tape::stopping || othersSound (-1) ? getSwitchSamples() : 0);
    fadeOutReaders (getSwitchSamples());
    const auto which = startTake();
    tapeReader = startReader ({ .take = which, .path = Path::stopping, .length = length, .curve = curveValue, .fadeIn = fade });
    tape = Tape::stopping;
}

void Time::startStart (const ProcessContext& block)
{
    const auto length = std::round ((double) block.parameters[start] * 0.001 * sampleRate);
    auto fromSpeed = 0.0;
    auto fade = 0;

    // Released while it slows: what it played goes in a crossfade, and it starts from the speed it had.
    if (tape != Tape::stopped && tapeReader >= 0 && readers[(size_t) tapeReader].active)
    {
        fromSpeed = std::clamp (readers[(size_t) tapeReader].getSpeed(), 0.0, 1.0);
        fade = getSwitchSamples();
    }

    fadeOutReaders (getSwitchSamples());
    tapeReader = -1;

    if (length < 1.0)
    {
        // No start: the sound as it comes back, crossfaded in.
        recordingOn = false;
        tape = Tape::running;
        return;
    }

    const auto which = startTake();
    tapeReader = startReader ({ .take = which, .path = Path::starting, .startSpeed = fromSpeed, .length = length, .fadeIn = fade });
    tape = Tape::starting;
}

void Time::startMode (const ProcessContext& block, int fadeIn)
{
    anchor = clock;

    switch (playing)
    {
        case Mode::halfSpeed:
            startLoop (block, fadeIn);
            break;
        case Mode::stutter:
            startSlice (block, fadeIn);
            break;
        case Mode::tapeStop:
            startStop (block, fadeIn);
            break;
    }
}

void Time::stopMode() noexcept
{
    fadeOutReaders (getSwitchSamples());
    cycling = stuttering = false;
    recordingOn = false;
    tape = Tape::running;
    tapeReader = -1;
}

void Time::jump (const ProcessContext& block)
{
    anchor = clock;

    switch (playing)
    {
        case Mode::halfSpeed:
            if (engagedNow || engagedGain > 0.0 || block.isPlaying)
                startLoop (block, fadeSamples);
            else
                cycling = recordingOn = false;
            break;
        case Mode::stutter:
            if (stuttering)
                startSlice (block, modesFade);
            break;
        case Mode::tapeStop:
            if (tape == Tape::stopping)
                startStop (block, 0);
            else if (tape == Tape::starting)
                startStart (block);
            break;
    }
}

void Time::engageChanged (const ProcessContext& block)
{
    switch (playing)
    {
        case Mode::halfSpeed:
            if (engagedNow)
            {
                // Back on before its share has fallen to nothing: the loop's reader still plays, and the share rises again.
                // On while the loops go on: where the grid puts it in the loop that plays, read from its start as it would
                // have been; otherwise a loop from here.
                if (cycling && engagedGain > 0.0)
                    break;

                if (cycling)
                {
                    fadeOutReaders (fadeSamples);
                    startReader ({ .take = take, .from = (double) (clock - cycleStart) * loopSpeed, .speed = loopSpeed });
                }
                else
                {
                    anchor = clock;
                    startLoop (block, 0);
                }
            }
            break;

        case Mode::stutter:
            if (engagedNow)
            {
                // A new slice, faded in over what still plays of the last.
                anchor = clock;
                startSlice (block, engagedGain > 0.0 ? modesFade : 0);
            }
            break;

        case Mode::tapeStop:
            if (engagedNow && tape != Tape::stopping && tape != Tape::stopped)
            {
                // From the sound as it comes, with nothing else sounding, it reads that sound at first: no fade needed.
                const auto quiet = engagedGain <= 0.0 && ! othersSound (-1);
                startStop (block, 0);

                if (quiet)
                    engagedGain = 1.0;
            }
            else if (! engagedNow && (tape == Tape::stopping || tape == Tape::stopped))
            {
                startStart (block);
            }
            break;
    }
}

//==============================================================================
// The silence its runner let it rest through while the song played, as a render played it: so many samples of silence
// in, with the values it had last, Engage as it was.
void Time::passSilence (const ProcessContext& block, std::int64_t gap)
{
    auto then = block;
    then.parameters = lastValues;
    clock += gap;

    switch (playing)
    {
        case Mode::halfSpeed:
            passSilenceInLoops (then, gap);
            break;
        case Mode::stutter:
            passSilenceInSlices (then, gap);
            break;
        case Mode::tapeStop:
            passSilenceOnTape (gap);
            break;
    }
}

// The loops went on along the grid, each recording silence. It rested only once a loop and its fade had been silent, so
// what the loop playing now holds, begun in that silence, is silence: what it reads is silence until what comes in from
// now reaches it.
void Time::passSilenceInLoops (const ProcessContext& then, std::int64_t gap)
{
    if (! cycling)
        return;

    const auto values = then.parameters;
    const auto fadeStep = 1.0 / (double) fadeSamples;
    ProcessContext atLine;
    auto since = findLastLine (then, dsp::getNoteLength (values[loop]), atLine);

    if (since < 0)
        since = clock - cycleStart;

    since %= (std::int64_t) capacity; // a take's length after the line, the next loop began

    if (const auto began = clock - since; began > cycleStart)
    {
        // A loop begun in the silence: what played before fades out there, and its reader starts there, if it played.
        const auto offset = gap - since;
        const auto playsThen = engagedNow || rampGain (engagedGain, engagedNow, offset, fadeStep) > 0.0;
        cycleSamples = std::min ((double) capacity, std::max (1.0, getSamples (dsp::getNoteLength (values[loop]), atLine)));
        fadeSamples = getFadeSamples (cycleSamples, values[smooth]);
        loopSpeed = getSpeedRatio (choice<Speed> (values, speed, 4));
        fadeOutReadersAt (offset, fadeSamples);
        advanceReaders (gap);
        startTake();
        cycleStart = began;

        if (playsThen)
            startReader ({ .take = take, .age = since, .speed = loopSpeed, .fadeIn = fadeSamples });
    }
    else
    {
        advanceReaders (gap);
    }

    written[(size_t) take] = origin[(size_t) take] = (int) since;
    engagedGain = rampGain (engagedGain, engagedNow, gap, fadeStep);

    if (! engagedNow && engagedGain <= 0.0)
        silenceReaders();
}

// The repeats went on, and with Every a new slice was taken at each line, of silence. It rested only once a stretch and its
// fade had been silent (and, without Every, only on a slice of silence), so the slice it repeats now is silence.
void Time::passSilenceInSlices (const ProcessContext& then, std::int64_t gap)
{
    if (! stuttering)
        return;

    const auto values = then.parameters;
    const auto fadeStep = 1.0 / (double) fadeSamples;

    // Off, and its share fell to nothing in the silence: it stopped there.
    if (! engagedNow && rampGain (engagedGain, false, gap, fadeStep) <= 0.0)
    {
        engagedGain = 0.0;
        silenceReaders();
        stuttering = recordingOn = false;
        return;
    }

    const auto everyLength = getEveryLength (choice<Every> (values, every, 5));
    ProcessContext atLine;
    const auto since = everyLength.inBeats (1.0) > 0.0 ? findLastLine (then, everyLength, atLine) : -1;

    if (since >= 0 && clock - since > stretchStart)
    {
        // A slice taken in the silence, at its line: what played before fades out there, and its first pass starts there.
        const auto offset = gap - since;
        fadeOutReadersAt (offset, getFadeSamples (std::max (1.0, getSamples (dsp::getNoteLength (values[slice]), atLine)), values[smooth]));
        advanceReaders (gap);
        takeSlice (atLine);
        sliceStart = stretchStart = clock - since;
        nextRepeat = sliceStart + std::llround (sliceSamples);
        const auto first =
            Reader { .take = take, .age = since, .fadeIn = fadeSamples, .fadeOutAt = getPassFadeOutAt (then), .fadeOut = fadeSamples };

        if (! first.isDone())
            startReader (first);
    }
    else
    {
        advanceReaders (gap);
    }

    written[(size_t) take] = origin[(size_t) take] = (int) std::min<std::int64_t> (recordLimit, clock - sliceStart);
    countRepeats (clock - sliceStart, then);
    engagedGain = rampGain (engagedGain, engagedNow, gap, 1.0 / (double) fadeSamples);
}

// It rested only once its stop or its start had ended, stopped or running: what reads goes on, silent.
void Time::passSilenceOnTape (std::int64_t gap)
{
    advanceReaders (gap);
    const auto* reader = tapeReader >= 0 && readers[(size_t) tapeReader].active ? &readers[(size_t) tapeReader] : nullptr;

    if (tape == Tape::stopping && reader == nullptr)
    {
        tape = Tape::stopped;
        tapeReader = -1;
        recordingOn = false;
    }
    else if (tape == Tape::starting && (reader == nullptr || ((double) reader->age > reader->length && ! othersSound (tapeReader))))
    {
        tape = Tape::running;
        silenceReaders();
        recordingOn = false;
    }

    engagedGain = rampGain (engagedGain, tape != Tape::running, gap, 1.0 / (double) getSwitchSamples());
}

//==============================================================================
void Time::updateTail (const ProcessContext& block)
{
    const auto values = block.parameters;
    auto seconds = 0.0;

    switch (playing)
    {
        case Mode::halfSpeed:
            // While the song plays the loops go on, recording, engaged or not: a loop and its fade of silence before it rests,
            // so that what any loop holds as it wakes is silence.
            if (cycling || engagedNow || engagedGain > 0.0)
                seconds = (cycleSamples + fadeSamples) / sampleRate;
            break;
        case Mode::stutter:
            if (stuttering)
                seconds = ((everySamples > 0.0 ? everySamples : sliceSamples) + fadeSamples) / sampleRate;
            break;
        case Mode::tapeStop:
            if (tape == Tape::stopping)
                seconds = getStopSamples (block) / sampleRate;
            else if (tape == Tape::starting)
                seconds = (double) values[start] * 0.001;

            if (tape == Tape::stopping || tape == Tape::starting || engagedGain > 0.0)
                seconds += switchSeconds;
            break;
    }

    tailSeconds = seconds;
}

void Time::updateLiveValues() noexcept
{
    auto along = 0.0, speedThen = 1.0;

    switch (playing)
    {
        case Mode::halfSpeed:
            if (cycling)
                along = (double) (clock - cycleStart) / cycleSamples;
            if (engagedNow)
                speedThen = loopSpeed;
            break;
        case Mode::stutter:
            if (stuttering)
            {
                along = everySamples > 0.0 ? (double) (clock - stretchStart) / everySamples
                                           : (double) std::min (repeat, repeatsWithoutEvery) / (double) repeatsWithoutEvery;
                speedThen = repeatSpeed;
            }
            break;
        case Mode::tapeStop:
            if (tape == Tape::stopped)
            {
                along = 1.0;
                speedThen = 0.0;
            }
            else if (tapeReader >= 0 && readers[(size_t) tapeReader].active)
            {
                const auto& reader = readers[(size_t) tapeReader];
                along = (double) reader.age / reader.length;
                speedThen = reader.getSpeed();
            }
            break;
    }

    progress.set ((float) std::clamp (along, 0.0, 1.0));
    speedNow.set ((float) speedThen);
    engagedShare.set ((float) engagedGain);
}

//==============================================================================
Played Time::process (const ProcessContext& block)
{
    const auto quietIn = isQuiet (block); // as its runner sees it, before what isn't a number is silenced
    silenceWhatIsNotSound (block);

    if (block.numSamples <= 0 || block.numChannels <= 0)
        return { .tailSeconds = tailSeconds };

    const auto values = block.parameters;
    const auto newMode = choice<Mode> (values, mode, 3);

    // Where the song is: a jump is any place other than where the last block ended, and playing starting or stopping; but
    // further on while it plays, after so long a silence that its runner could have let it rest, is the time it rested,
    // which it passes as a render played it.
    const std::int64_t further = ! fresh && wasPlaying && block.isPlaying ? block.songSample - nextSongSample : 0;
    const auto rested = further > 0 && couldRest && hasLastValues ? further : 0;
    const auto jumped =
        ! fresh && rested <= 0 && (block.isPlaying != wasPlaying || (block.isPlaying && block.songSample != nextSongSample));
    nextSongSample = block.songSample + block.numSamples;
    wasPlaying = block.isPlaying;

    if (rested > 0)
        passSilence (block, rested);

    engagedNow = isOn (values, engage);

    if (fresh)
    {
        fresh = false;
        playing = newMode;
        wasEngaged = engagedNow;
        anchor = clock;

        if (engagedNow)
        {
            engagedGain = 1.0;
            startMode (block, 0);
        }
        else if (playing == Mode::halfSpeed && block.isPlaying)
        {
            startLoop (block, 0);
        }
    }
    else if (newMode != playing)
    {
        // Another mode: what played fades out over a switch's length, and the new one starts here, faded in.
        stopMode();
        playing = newMode;
        wasEngaged = engagedNow;

        if (engagedNow)
            startMode (block, getSwitchSamples());
        else if (playing == Mode::halfSpeed && block.isPlaying)
            startLoop (block, getSwitchSamples());
    }
    else
    {
        if (jumped)
            jump (block);

        if (engagedNow != wasEngaged)
        {
            wasEngaged = engagedNow;
            engageChanged (block);
        }
    }

    // The grid's lines in this block: the loops' (Half Speed), or each new slice's (Stutter, with Every).
    std::array<int, maxLines> lines {};
    auto numLines = 0;

    if (playing == Mode::halfSpeed && cycling)
        numLines = findLines (block, dsp::getNoteLength (values[loop]), lines);
    else if (playing == Mode::stutter && stuttering && choice<Every> (values, every, 5) != Every::off)
        numLines = findLines (block, getEveryLength (choice<Every> (values, every, 5)), lines);

    const auto startedAt = clock; // a cycle started at the block's start by a jump, Engage or a rest has its line already
    const auto startedHere = (playing == Mode::halfSpeed && cycling && cycleStart == startedAt)
                             || (playing == Mode::stutter && stuttering && stretchStart == startedAt);

    float* left = block.channels[0];
    float* right = block.numChannels > 1 ? block.channels[1] : nullptr;
    const auto switchStep = 1.0 / (double) getSwitchSamples();
    auto nextLine = 0;

    for (int i = 0; i < block.numSamples; ++i, ++clock)
    {
        const auto inLeft = left[i];
        const auto inRight = right != nullptr ? right[i] : inLeft;

        // What starts at this sample.
        if (nextLine < numLines && lines[(size_t) nextLine] == i)
        {
            ++nextLine;

            if (! (i == 0 && startedHere))
            {
                if (playing == Mode::halfSpeed)
                    startLoop (block, fadeSamples);
                else
                    startSlice (block, modesFade);
            }
        }
        else if (playing == Mode::halfSpeed && cycling && (double) (clock - cycleStart) >= (double) capacity)
        {
            startLoop (block, fadeSamples); // the longest loop a take holds
        }

        if (playing == Mode::stutter && stuttering && clock >= nextRepeat)
            startRepeat (block);

        // What comes in, recorded: all of it for a loop or a tape, the slice alone for Stutter, whose loudest sample says
        // whether its repeats hold sound.
        if (recordingOn && written[(size_t) take] < recordLimit)
        {
            const auto at = (size_t) written[(size_t) take]++;
            takes[(size_t) take][0][at] = inLeft;
            takes[(size_t) take][1][at] = inRight;

            if (playing == Mode::stutter)
                slicePeak = std::max (slicePeak, std::max (std::abs (inLeft), std::abs (inRight)));
        }

        // What it reads.
        auto wetLeft = 0.0f, wetRight = 0.0f;

        for (auto& reader : readers)
        {
            if (! reader.active)
                continue;

            addRead (reader, wetLeft, wetRight);
            ++reader.age;

            if (reader.isDone())
                reader.active = false;
        }

        // The tape's turns: stopped once it has slowed to nothing, and running once it has caught up and alone sounds at
        // full gain, where what it reads is the sound as it comes.
        if (playing == Mode::tapeStop)
        {
            const auto* reader = tapeReader >= 0 && readers[(size_t) tapeReader].active ? &readers[(size_t) tapeReader] : nullptr;

            if (tape == Tape::stopping && reader == nullptr)
            {
                tape = Tape::stopped;
                tapeReader = -1;
                recordingOn = false;
            }
            else if (tape == Tape::starting
                     && (reader == nullptr
                         || ((double) reader->age > reader->length && reader->age >= reader->fadeIn && ! othersSound (tapeReader))))
            {
                tape = Tape::running;
                engagedGain = 0.0;
                silenceReaders();
                recordingOn = false;
            }
        }

        // How much of what it plays is its own: following Engage over the fade (the tape: while it is stopped or starting).
        if (playing == Mode::tapeStop)
        {
            const auto target = tape == Tape::running ? 0.0 : 1.0;
            engagedGain = target > engagedGain ? std::min (target, engagedGain + switchStep) : std::max (target, engagedGain - switchStep);
        }
        else
        {
            const auto step = 1.0 / (double) fadeSamples;
            engagedGain = engagedNow ? std::min (1.0, engagedGain + step) : std::max (0.0, engagedGain - step);

            // Off, and faded: nothing left to read.
            if (! engagedNow && engagedGain <= 0.0 && (cycling || stuttering))
            {
                silenceReaders();
                stuttering = false;

                if (! block.isPlaying)
                    cycling = recordingOn = false;

                if (playing == Mode::stutter)
                    recordingOn = false;
            }
        }

        const auto share = (float) engagedGain;
        left[i] = inLeft + share * (wetLeft - inLeft);

        if (right != nullptr)
            right[i] = inRight + share * (wetRight - inRight);
    }

    updateTail (block);
    updateLiveValues();
    std::copy_n (values.begin(), std::min (values.size(), lastValues.size()), lastValues.begin());
    hasLastValues = true;
    lastBeat = block.beat;
    lastTempo = block.tempo;

    // A slice that holds sound repeats it for as long as Stutter is engaged, with nothing coming in. Any change of its values
    // wakes it from a rest, as it would play them at once: Engage, above all.
    const auto repeatsSound = playing == Mode::stutter && stuttering && slicePeak > silentPeak;
    const Played played { .rest = repeatsSound ? Played::Rest::never : Played::Rest::onceQuiet,
                          .wakesWhenValuesChange = true,
                          .tailSeconds = tailSeconds };
    countQuiet (block, quietIn, played);
    return played;
}

// The runner's rule for a rest (engine/nodes/DeviceRunner.h), from what it sees: silence in and out, block by block, for
// at least restAfterSeconds and the tail it said, where it said it may rest once quiet.
void Time::countQuiet (const ProcessContext& block, bool quietIn, const Played& played) noexcept
{
    quietSamples = quietIn && isQuiet (block) ? quietSamples + block.numSamples : 0;
    couldRest = played.rest == Played::Rest::onceQuiet && quietSamples >= (std::int64_t) (Played::restAfterSeconds * sampleRate)
                && (double) quietSamples >= played.tailSeconds * sampleRate;
}
} // namespace phazite::devices
