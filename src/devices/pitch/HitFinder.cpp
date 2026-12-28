// SPDX-License-Identifier: AGPL-3.0-or-later
#include "HitFinder.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace phazite::devices
{
namespace
{
    // Tuned on drums, plucked chords, basses and mixes, moved by up to an octave. Steps are milliseconds; levels are powers.
    constexpr float quiet = 1.0e-9f;           // -90 dB: under it nothing begins
    constexpr float louder = 3.981072f;        // 6 dB: a hit's rise,
    constexpr float louderAgain = 31.622777f;  // and 15 dB, for one soon after another: a bass's next cycle isn't one
    constexpr float sharp = 15.848932f;        // 12 dB: the rise of a hit that stands out in the lows
    constexpr float fallPerStep = 0.96605088f; // 150 dB a second: how fast the loudest before is let fall
    constexpr int soon = 40, tooSoon = 12;     // after a hit in the band
    constexpr int apart = 40;                  // between two sharp ones in a band, at the least
    constexpr int justBefore = 4;
    constexpr double sameHit = 0.012; // seconds within which hits in two bands are one

    // How long after a hit its rise is heard over: longer in the lows, whose cycles are.
    constexpr int getAfter (int band) noexcept
    {
        return 7 - 2 * band;
    }
} // namespace

void HitFinder::prepare (double newSampleRate) noexcept
{
    sampleRate = newSampleRate;
    stepSamples = std::max (1, (int) std::lround (sampleRate * 0.001));

    for (size_t i = 0; i < edges.size(); ++i)
        smoothing[i] = (float) (1.0 - std::exp (-2.0 * std::numbers::pi * edges[i] / sampleRate));

    reset();
}

void HitFinder::reset() noexcept
{
    sides = {};
    bands = {};

    for (auto& band : bands)
        band.lastHit = band.lastSharp = -1000;

    inStep = 0;
    steps = 0;
    count = 0;
}

void HitFinder::listen (const float* left, const float* right, int numSamples) noexcept
{
    for (int done = 0; done < numSamples;)
    {
        const auto length = std::min (numSamples - done, stepSamples - inStep);

        for (size_t i = 0; i < sides.size(); ++i)
        {
            const auto* samples = (i == 0 ? left : right) + done;
            auto lowPasses = sides[i].lowPasses;
            std::array<float, numBands> power {};

            for (int k = 0; k < length; ++k)
            {
                for (size_t edge = 0; edge < edges.size(); ++edge)
                {
                    auto& [first, second] = lowPasses[edge];
                    first += smoothing[edge] * (samples[k] - first);
                    second += smoothing[edge] * (first - second);
                }

                const auto low = lowPasses[0][1], middle = lowPasses[1][1] - low, high = samples[k] - lowPasses[1][1];
                power[0] += low * low;
                power[1] += middle * middle;
                power[2] += high * high;
            }

            sides[i].lowPasses = lowPasses;

            for (size_t band = 0; band < bands.size(); ++band)
                bands[band].power += power[band];
        }

        done += length;
        inStep += length;

        if (inStep == stepSamples)
        {
            inStep = 0;
            endStep();
        }
    }
}

// How loud a band was over some steps, as a mean power; silent before the first.
float HitFinder::getLevel (const Band& band, std::int64_t firstStep, int numSteps) const noexcept
{
    auto sum = 0.0f;

    for (auto step = firstStep; step < firstStep + numSteps; ++step)
        sum += step < 0 ? 0.0f : band.levels[(size_t) (step % numLevels)];

    return sum / (float) numSteps;
}

void HitFinder::endStep() noexcept
{
    for (int number = 0; number < numBands; ++number)
    {
        auto& band = bands[(size_t) number];
        band.levels[(size_t) (steps % numLevels)] = std::exchange (band.power, 0.0f) / (float) stepSamples;

        // Whether a hit is here: far enough back that what follows it is known, and that its rise is the steepest.
        const auto after = getAfter (number);
        const auto here = steps - after - 2;

        if (here < 0)
            continue;

        auto fallen = band.loudest * fallPerStep;
        auto recent = getLevel (band, here - after, after);

        for (int i = 0; i < after; ++i)
            recent *= fallPerStep;

        band.loudest = std::max (fallen, recent);

        const auto getRise = [&] (std::int64_t step)
        {
            const auto before = std::max (band.loudest, getLevel (band, step - justBefore, justBefore));
            return (getLevel (band, step, after) + quiet) / (before + quiet);
        };

        const auto rise = getRise (here);
        const auto sinceLast = here - band.lastHit;

        if (sinceLast <= tooSoon || rise <= (sinceLast <= soon ? louderAgain : louder) || rise < getRise (here + 1)
            || rise < getRise (here + 2))
            continue;

        band.lastHit = here;
        const auto time = here * stepSamples;

        // The same hit heard in another band already is this one.
        if (count == 0 || (double) (time - get (count - 1).time) > sameHit * sampleRate)
            hits[(size_t) (count++ % (std::int64_t) hits.size())] = { .time = time };

        auto& hit = hits[(size_t) ((count - 1) % (std::int64_t) hits.size())];
        hit.time = std::min (hit.time, time);
        hit.bands |= 1 << number;

        // A window cut at every hit would be too short to tell a low note's partials apart: in the lows only a loud one cuts it.
        if ((number > 0 || rise > sharp) && here - band.lastSharp >= apart)
        {
            hit.sharpBands |= 1 << number;
            band.lastSharp = here;
        }
    }

    ++steps;
}
} // namespace phazite::devices
