// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VoiceShifter.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <utility>

namespace phazite::devices
{
namespace
{
    constexpr auto pi = std::numbers::pi;

    // Tuned on sung, spoken and synthetic voices moved by up to an octave, against the same voices made at the new pitch.
    constexpr double latencySeconds = 0.034;
    constexpr double noiseSeconds = 0.005;
    constexpr double searchShare = 0.12;  // how far from where the next period should end its mark is looked for, in periods
    constexpr double sameVoice = 0.2;     // a pitch this near the last mark's is that voice's, moving
    constexpr double beyondDue = 1.5;     // how far past what is due, in periods, marks are made before the track has heard the place
    constexpr double beyondTrack = 1.2;   // how far beyond the pitches that the track follows a voice may go, as a ratio
    constexpr double leanSmoothing = 0.2; // of a mark's way to its own lean from the marks' before it
    constexpr double longestReach = 1.5;  // of a grain either side of its mark, in periods
    constexpr double overlap = 2.0;       // of its reach as it comes out, in periods of what comes out
    constexpr double slowestGrain = 9.0;  // how much longer than it came in the slowest grain is: three octaves down, and a little
    constexpr double notMoved = 1.0e-6;   // of a ratio from 1
    constexpr int fadePoints = 1024;

    bool isMoved (double ratio) noexcept
    {
        return std::abs (ratio - 1.0) > notMoved;
    }

    // Of the stretches that start so many places in a row, the one most like another, over both sides.
    struct Alike
    {
        double place = 0.0;    // from the first, between two of them where it lies there
        double likeness = 0.0; // from -1 to 1
    };

    std::optional<Alike> findMostAlike (const std::array<RecentSamples, numShiftedSides>& sound, std::int64_t here, std::int64_t firstPlace,
                                        int length, int numPlaces) noexcept
    {
        if (! sound[0].holds (here, length) || ! sound[0].holds (firstPlace, length + numPlaces))
            return {};

        std::array<const float*, numShiftedSides> a {}, b {};
        auto energyHere = 1.0e-9, energyThere = 1.0e-9;

        for (size_t side = 0; side < sound.size(); ++side)
        {
            a[side] = sound[side].from (here);
            b[side] = sound[side].from (firstPlace);

            for (int i = 0; i < length; ++i)
            {
                energyHere += (double) a[side][i] * a[side][i];
                energyThere += (double) b[side][i] * b[side][i];
            }
        }

        auto best = -2.0, below = 0.0, above = 0.0, previous = 0.0;
        auto bestPlace = 0;

        for (int place = 0; place < numPlaces; ++place)
        {
            constexpr int lanes = 8; // summed side by side, which the compiler vectorizes
            float sums[lanes] {};
            auto cross = 0.0f;

            for (size_t side = 0; side < sound.size(); ++side)
            {
                const auto *first = a[side], *second = b[side] + place;
                int i = 0;

                for (; i + lanes <= length; i += lanes)
                    for (int k = 0; k < lanes; ++k)
                        sums[k] += first[i + k] * second[i + k];

                for (; i < length; ++i)
                    cross += first[i] * second[i];
            }

            for (const auto sum : sums)
                cross += sum;

            const auto value = cross / std::sqrt (energyHere * energyThere);

            if (place == bestPlace + 1)
                above = value;

            if (value > best)
            {
                best = value;
                bestPlace = place;
                below = previous;
                above = value;
            }

            previous = value;

            // On by a sample.
            for (const auto* samples : b)
                energyThere += (double) samples[place + length] * samples[place + length] - (double) samples[place] * samples[place];

            energyThere = std::max (energyThere, 1.0e-9);
        }

        auto shift = 0.0;

        if (const auto bend = below - 2.0 * best + above; bestPlace > 0 && bestPlace < numPlaces - 1 && bend < 0.0)
            shift = std::clamp (0.5 * (below - above) / bend, -0.5, 0.5);

        return Alike { .place = bestPlace + shift, .likeness = best };
    }
} // namespace

int VoiceShifter::getLatencyFor (double sampleRate, double depth) noexcept
{
    const auto step = getShiftStep (sampleRate);
    return (int) std::lround (latencySeconds * depth * sampleRate / step) * step;
}

void VoiceShifter::prepare (double newSampleRate)
{
    sampleRate = newSampleRate;
    step = getShiftStep (sampleRate);
    latency = getLatencyFor (sampleRate, depth);
    noiseSpacing = noiseSeconds * sampleRate;
    shortestPeriod = depth * sampleRate / (VoiceTrack::highestHertz * beyondTrack);
    longestPeriod = depth * sampleRate / VoiceTrack::lowestHertz * beyondTrack;
    longestGrain = (int) std::ceil (longestReach * slowestGrain * longestPeriod);
    track.prepare (depth * sampleRate); // a deeper voice is a singer's, from a tape played so many times slower
    shiftsSet.prepare (latency / step);

    for (auto& side : sound)
        side.prepare (latency + (int) (5.0 * longestPeriod) + 2 * dsp::PolyphaseReader::mostTaps);

    // As long as the slowest grain that starts now goes on.
    const auto length = (std::int64_t) std::bit_ceil ((unsigned) (2 * longestGrain + 2 * step));
    playedMask = length - 1;

    for (auto& side : played)
        side.assign ((size_t) length, 0.0f);

    playedTo = std::numeric_limits<std::int64_t>::min();
    fade.assign ((size_t) fadePoints + 2, 0.0f);

    for (int i = 0; i <= fadePoints; ++i)
        fade[(size_t) i] = (float) (0.5 + 0.5 * std::cos (pi * i / fadePoints));

    reset();
}

void VoiceShifter::reset() noexcept
{
    // Only what waits to be played: the rest is silent already.
    for (auto& side : played)
        for (auto i = sound[0].getCount() - latency; i <= playedTo; ++i)
            side[(size_t) (i & playedMask)] = 0.0f;

    playedTo = std::numeric_limits<std::int64_t>::min();

    for (auto& side : sound)
        side.reset (dsp::PolyphaseReader::mostTaps); // so that its first samples can be read as any other's

    track.reset();
    shiftsSet.reset();
    untilStep = step;
    tone = {};
    leanX = 1.0;
    leanY = 0.0;

    // Two marks before anything came in, to go on from.
    marksMade = 0;
    addMark ({ .time = -2.0 * latency });
    addMark ({ .time = -2.0 * latency + 1.0 });
    sides.fill ({ .next = -2.0 * latency, .last = -2.0 * latency - 1.0 });
}

void VoiceShifter::process (float* const* samples, int numSamples, const Shifts& shifts) noexcept
{
    for (int i = 0; i < numSamples; ++i)
    {
        const auto at = (size_t) ((sound[0].getCount() - latency) & playedMask);

        for (size_t side = 0; side < sound.size(); ++side)
        {
            sound[side].add (samples[side][i]);
            samples[side][i] = std::exchange (played[side][at], 0.0f);
        }

        if (--untilStep == 0)
        {
            untilStep = step;
            takeStep (shifts);
        }
    }
}

// What the next step of samples to come out needs: the sound followed up to now, marked, and every grain that starts by then.
void VoiceShifter::takeStep (const Shifts& shifts) noexcept
{
    shiftsSet.add (shifts);
    const auto& now = shiftsSet.getBack (latency / step);
    const auto playedUpTo = (double) (sound[0].getCount() - latency + step);

    track.follow (sound[0], sound[1]);
    addMarks (playedUpTo + 2.0 * noiseSpacing + 2.0);

    for (int side = 0; side < numShiftedSides; ++side)
        addGrains (side, now.sides[(size_t) side], playedUpTo);

    const auto* heard = track.getAt (playedUpTo);
    tone = heard != nullptr && heard->period > 0.0f ? HeardTone { .hertz = (float) (sampleRate / heard->period), .level = 1.0f }
                                                    : HeardTone {};
}

//==============================================================================
// Marks as far as the sound is known while a voice goes on, and at least up to what is about to play.
void VoiceShifter::addMarks (double upTo) noexcept
{
    for (;;)
    {
        const auto last = getMark (marksMade - 1);

        if (last.isVoiced())
        {
            if (! addVoicedMark (last, upTo))
                return;

            continue;
        }

        if (last.time >= upTo)
            return;

        // A voice, where the track hears one: from about the newest place it has got to, back to here.
        if (const auto* newest = track.getNewest(); newest != nullptr && newest->period > 0.0f && newest->time + newest->period > last.time)
            if (startVoice (newest->time, newest->period))
                continue;

        addMark ({ .time = last.time + noiseSpacing });
    }
}

// The voice's next mark, a period on; or one without a voice, where it stops. False while it can't be told yet.
bool VoiceShifter::addVoicedMark (const Mark& last, double upTo) noexcept
{
    auto period = last.period;
    const auto* here = track.getAt (last.time + 0.5 * period);

    // The track hears a place a while after it came in: a mark waits for it until it is due, then goes by what was heard last.
    if (here == nullptr && last.time >= upTo + beyondDue * period)
        return false;

    const auto* heard = here != nullptr ? here : track.getNewest();
    const auto isHeard = heard != nullptr && heard->period > 0.0f;
    const auto isAnother = isHeard && std::abs (heard->period / period - 1.0) >= sameVoice;

    if (here != nullptr && isHeard && ! isAnother)
        period += 0.5 * (heard->period - period);

    if (! holdsPeriod (last.time, period))
        return false; // what plays now makes do with the marks there are

    auto likeness = 0.0;
    auto next = findAlike (last.time, last.time + period, period, likeness);

    // Another period, where the track says so and it fits better; or as well, for a shorter one: twice a period always fits too.
    if (isAnother && holdsPeriod (last.time, heard->period))
    {
        auto otherLikeness = 0.0;
        const auto other = findAlike (last.time, last.time + heard->period, heard->period, otherLikeness);

        if (otherLikeness > likeness + (heard->period < period ? -0.02 : 0.05))
        {
            next = other;
            likeness = otherLikeness;
            period = heard->period;
        }
    }

    const auto* there = track.getAt (next);
    const auto isOver = there != nullptr && there->period <= 0.0f;
    const auto found = next - last.time;

    if (likeness < (isOver ? 0.6 : 0.4) || found < shortestPeriod || found > longestPeriod)
    {
        if (there == nullptr && last.time >= upTo)
            return false; // the track may know more by the time it is due

        addMark ({ .time = last.time + std::min (period, noiseSpacing) });
        return true;
    }

    // Its grain is cut around the middle of its energy, which moves smoothly from mark to mark.
    const auto lean = 2.0 * pi * getLean (next, found) / found;
    leanX += leanSmoothing * (std::cos (lean) - leanX);
    leanY += leanSmoothing * (std::sin (lean) - leanY);
    addMark ({ .time = next, .period = found, .lean = std::atan2 (leanY, leanX) / (2.0 * pi) * found });
    return true;
}

// Marks of a voice that the track hears at a place, from its first period that hasn't played yet. False where it needn't begin
// yet, or can't.
bool VoiceShifter::startVoice (double at, double period) noexcept
{
    const auto before = getMark (marksMade - 1);
    const auto earliest = before.time + 0.3 * period;
    std::array<double, 40> times { at + getLean (at, period) }; // the latest first
    size_t count = 1;

    // A period on from there, where the track, which is late with a low voice, has got no further than the marks.
    if (times[0] < earliest && holdsPeriod (times[0], period))
    {
        auto likeness = 0.0;
        const auto later = findAlike (times[0], times[0] + period, period, likeness);

        if (likeness >= 0.5)
            times[0] = later;
    }

    if (times[0] < earliest)
        return false;

    while (count < times.size() && times[count - 1] - 1.3 * period >= before.time)
    {
        auto likeness = 0.0;
        const auto earlier = findAlike (times[count - 1], times[count - 1] - period, period, likeness);

        if (likeness < 0.5)
            break;

        times[count++] = earlier;
    }

    // It begins only as it is about to play: the track may know better by then.
    const auto first = times[count - 1];

    if (first > before.time + std::max (1.6 * noiseSpacing, 1.3 * period))
        return false;

    if (first > before.time + 1.3 * noiseSpacing)
        addMark ({ .time = 0.5 * (before.time + first) });

    while (count > 0)
        addMark ({ .time = times[--count], .period = period });

    leanX = 1.0;
    leanY = 0.0;
    return true;
}

// Whether the sound is known as far as findAlike() compares it for the end of a period that starts at a place.
bool VoiceShifter::holdsPeriod (double from, double period) const noexcept
{
    return from + period * (1.5 + searchShare) + 2.0 < (double) sound[0].getCount();
}

// Where, near a guess, the sound is most like it is at a place, a period of it compared; and how alike the two are, from -1 to 1.
double VoiceShifter::findAlike (double from, double guess, double period, double& likeness) const noexcept
{
    const auto half = std::max (8, (int) std::lround (0.5 * period)), range = std::max (2, (int) std::ceil (searchShare * period));
    const auto here = std::llround (from) - half, lag = std::llround (guess - from);
    auto first = lag - range, last = lag + range; // the lags looked at

    // For a long period in the slow sound first, and then only around what is found there: all of it takes many times as long.
    if (const auto slowness = track.getSlowness(); range > 8 * slowness)
    {
        const auto slowHalf = half / slowness, slowRange = range / slowness;
        const auto slowHere = std::llround (from / slowness) - slowHalf, slowFirst = std::llround ((double) lag / slowness) - slowRange;

        if (const auto near = findMostAlike (track.getSlowSound(), slowHere, slowHere + slowFirst, 2 * slowHalf, 2 * slowRange + 1))
        {
            const auto middle = std::llround (((double) slowFirst + near->place) * slowness);
            first = std::max (first, middle - 2 * slowness);
            last = std::min (last, middle + 2 * slowness);
        }
    }

    const auto found = findMostAlike (sound, here, here + first, 2 * half, (int) (last - first) + 1);
    likeness = found ? found->likeness : 0.0;
    return found ? from + (double) first + found->place : guess;
}

// How far from a place the middle of the energy of the period around it lies, from minus to plus half a period.
double VoiceShifter::getLean (double at, double period) const noexcept
{
    const auto half = std::max (4, (int) std::lround (0.5 * period));
    const auto first = std::llround (at) - half;

    if (! sound[0].holds (first, 2 * half))
        return 0.0;

    // The energy's middle round a circle of a period: its place in a period that has neither start nor end.
    const auto turn = pi / half;
    const auto stepCos = std::cos (turn), stepSin = std::sin (turn);
    auto c = -1.0, s = 0.0; // at -half samples: half way round
    auto x = 0.0, y = 0.0;
    const auto *left = sound[0].from (first), *right = sound[1].from (first);

    for (int i = 0; i < 2 * half; ++i)
    {
        const auto energy = (double) left[i] * left[i] + (double) right[i] * right[i];
        x += energy * c;
        y += energy * s;

        const auto turned = c * stepCos - s * stepSin;
        s = s * stepCos + c * stepSin;
        c = turned;
    }

    return std::atan2 (y, x) / turn;
}

//==============================================================================
// Every grain of a side's that starts before a place, with its shift.
void VoiceShifter::addGrains (int number, const Shift& shift, double upTo) noexcept
{
    auto& side = sides[(size_t) number];
    const auto isStill = ! isMoved (shift.pitch) && ! isMoved (shift.formants);
    const auto newest = marksMade - 2; // the last with a mark after it
    const auto oldest = std::max<std::int64_t> (1, marksMade - (std::int64_t) marks.size() + 2);

    while (newest >= oldest)
    {
        // The mark nearest to where the grain goes.
        auto index = std::clamp (side.lastMark, oldest, newest);

        while (index < newest && std::abs (getMark (index + 1).time - side.next) <= std::abs (getMark (index).time - side.next))
            ++index;

        // Noise is played once, and so is everything while nothing is moved.
        if ((isStill || ! getMark (index).isVoiced()) && index <= side.lastMark)
        {
            if (index >= newest)
                return;

            ++index;
        }

        const auto &mark = getMark (index), &before = getMark (index - 1), &after = getMark (index + 1);
        const auto isVoiced = mark.isVoiced() && ! isStill;
        auto left = mark.getMiddle() - before.getMiddle(), right = after.getMiddle() - mark.getMiddle();
        Grain grain { .at = isVoiced && side.lastWasVoiced ? side.next : std::max (mark.time, side.last + 1.0) };

        if (isVoiced)
        {
            // About as long as it takes for two or so to overlap as they come out, whatever its formants.
            const auto share = std::min (1.0, overlap * shift.formants / shift.pitch) / shift.formants;
            grain.fadeIn = share * std::min (left, longestReach * mark.period);
            grain.fadeOut = share * std::min (right, longestReach * mark.period);
            grain.gain = std::sqrt (shift.formants / shift.pitch);

            if (! side.lastWasVoiced) // the first, out of noise
            {
                grain.fadeIn = std::min (grain.at - side.last, std::max (grain.fadeIn, mark.period / shift.pitch));
                grain.gain = 0.5 + 0.5 * grain.gain;
            }
        }
        else
        {
            grain.fadeIn = side.lastWasVoiced ? grain.at - side.last : left;
            grain.fadeOut = right;
            grain.fadesAsNoise = std::abs (shift.formants - 1.0) * left > 3.0;
        }

        if (grain.at + mark.lean / shift.formants - grain.fadeIn >= upTo)
            return;

        addGrain (number, mark, grain, shift.formants);
        side.lastMark = index;
        side.last = grain.at;
        side.lastWasVoiced = isVoiced;

        if (! isVoiced)
        {
            side.next = after.time;
            continue;
        }

        side.next = grain.at + std::min (after.time - mark.time, longestReach * mark.period) / shift.pitch;

        // At its own pitch, with its formants moved, a voice is drawn back to its own marks, too slowly to hear.
        if (! isMoved (shift.pitch))
            if (const auto off = after.time - side.next; std::abs (off) < 0.6 * mark.period)
                side.next += std::clamp (off, -0.004 * mark.period, 0.004 * mark.period);
    }
}

// Half a cosine from 1 at 0 to 0 at 1.
float VoiceShifter::getFade (double along) const noexcept
{
    const auto place = along * fadePoints;
    const auto index = (size_t) place;
    return fade[index] + (float) (place - (double) index) * (fade[index + 1] - fade[index]);
}

// Adds a grain of the sound around a mark to what comes out, read at a speed.
void VoiceShifter::addGrain (int side, const Mark& mark, const Grain& grain, double speed) noexcept
{
    const auto middle = grain.at + mark.lean / speed;
    const auto first = std::max ((std::int64_t) std::ceil (middle - grain.fadeIn), sound[0].getCount() - latency);
    const auto last = (std::int64_t) std::floor (middle + grain.fadeOut);
    const auto choice =
        isMoved (speed) ? dsp::PolyphaseReader::choose (speed, sampleRate) : dsp::PolyphaseReader::Choice {}; // the whole band
    const auto taps = dsp::PolyphaseReader::getTaps (choice.stretch), tapsBefore = dsp::PolyphaseReader::getTapsBefore (choice.stretch);
    const auto& from = sound[(size_t) side];
    auto& into = played[(size_t) side];
    playedTo = std::max (playedTo, last);

    for (auto i = first; i <= last; ++i)
    {
        const auto off = (double) i - middle;
        const auto fadeTime = off < 0.0 ? grain.fadeIn : grain.fadeOut;

        if (std::abs (off) >= fadeTime)
            continue;

        const auto place = mark.time + ((double) i - grain.at) * speed;
        const auto whole = (std::int64_t) std::floor (place);

        if (! from.holds (whole - tapsBefore, taps))
            continue;

        const auto level = getFade (std::abs (off) / fadeTime);
        into[(size_t) (i & playedMask)] += (float) grain.gain * (grain.fadesAsNoise ? std::sqrt (level) : level)
                                           * reader.read (from.from (whole - tapsBefore), (float) (place - (double) whole), choice);
    }
}
} // namespace phazite::devices
