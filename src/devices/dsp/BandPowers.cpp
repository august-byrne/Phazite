// SPDX-License-Identifier: AGPL-3.0-or-later
#include "BandPowers.h"

#include "Filters.h"

#include <algorithm>

namespace phazite::devices::dsp
{
namespace
{
    using Lanes = juce::dsp::SIMDRegister<float>;

    // The signals' places among the lanes; those the processor has beyond them stay silent.
    constexpr std::size_t ofLeft = 0, ofRight = 1, ofSum = 2, ofDifference = 3;
    static_assert (Lanes::size() > ofDifference);

    Lanes makeLanes (float left, float right, float sum, float difference) noexcept
    {
        Lanes lanes;
        lanes.set (ofLeft, left);
        lanes.set (ofRight, right);
        lanes.set (ofSum, sum);
        lanes.set (ofDifference, difference);
        return lanes;
    }
} // namespace

void BandPowers::prepare (const std::array<double, numSplits>& splits, double sampleRate) noexcept
{
    for (std::size_t i = 0; i < numSplits; ++i)
    {
        const auto filter = makeFilter (FilterShape::lowPass, splits[i], sampleRate, getButterworthQ (2, 0));
        Section section;
        section.a1 = filter.a1;
        section.a2 = filter.a2;
        section.a3 = filter.a3;
        section.twiceDamping = 2.0f * filter.k;
        crossovers[i] = { section, section };
    }
}

forcedinline BandPowers::Parts BandPowers::split (Crossover& crossover, Lanes input) noexcept
{
    const auto step = [] (Section& s, Lanes x, Lanes& band) noexcept
    {
        const auto v3 = x - s.ic2;
        const auto v1 = s.a1 * s.ic1 + s.a2 * v3;
        const auto v2 = s.ic2 + s.a2 * s.ic1 + s.a3 * v3;
        s.ic1 = v1 + v1 - s.ic1;
        s.ic2 = v2 + v2 - s.ic2;
        band = v1;
        return v2;
    };

    Lanes band, unused;
    const auto once = step (crossover.first, input, band);
    const auto low = step (crossover.second, once, unused);
    return { low, input - crossover.first.twiceDamping * band - low };
}

BandPowers::Heard BandPowers::process (const float* left, const float* right, int numSamples) noexcept
{
    const auto fromLeft = makeLanes (1.0f, 0.0f, 1.0f, 1.0f);
    const auto fromRight = makeLanes (0.0f, 1.0f, 1.0f, -1.0f);
    std::array<Lanes, numBands> powers;
    Lanes lows, peaks;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto input = fromLeft * left[i] + fromRight * right[i];
        peaks = Lanes::max (peaks, Lanes::abs (input));

        // At the second split first, whose low part is wanted whole too; that one again at the first; and the rest on up.
        const auto whole = split (crossovers[1], input);
        lows += whole.low;

        const auto below = split (crossovers[0], whole.low);
        powers[0] += below.low * below.low;
        powers[1] += below.high * below.high;
        auto rest = whole.high;

        for (std::size_t band = 2; band < numSplits; ++band)
        {
            const auto parts = split (crossovers[band], rest);
            powers[band] += parts.low * parts.low;
            rest = parts.high;
        }

        powers[numSplits] += rest * rest;
    }

    Heard heard;
    heard.lows = lows.get (ofSum) / 2.0f;
    heard.peak = std::max (peaks.get (ofLeft), peaks.get (ofRight));

    for (std::size_t band = 0; band < numBands; ++band)
        heard.bands[band] = { powers[band].get (ofLeft), powers[band].get (ofRight),
                              (powers[band].get (ofSum) - powers[band].get (ofDifference)) / 4.0f };

    return heard;
}
} // namespace phazite::devices::dsp
