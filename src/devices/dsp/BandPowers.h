// SPDX-License-Identifier: AGPL-3.0-or-later
// A stereo sound's power in each of eight bands, for what measures a mix (engine/analysis/MixMeter.h): on the left, on the
// right and of the product of the two, from which come what a band keeps in mono and what it holds at the sides. The bands are
// split by crossovers of 24 dB an octave, as Crossover.h's, and made for speed, as every track of a song is measured: the two
// channels, their sum and their difference are filtered side by side, and a crossover takes two filters, not four, as its high
// part is what its low one leaves of the input passed through the all-pass the two add up to. Real-time safe.
#pragma once

#include <juce_dsp/juce_dsp.h>

#include <array>
#include <cstddef>

namespace phazite::devices::dsp
{
class BandPowers
{
public:
    static constexpr std::size_t numSplits = 7, numBands = numSplits + 1;

    // The frequencies its bands are split at, from the lowest up; what it held is forgotten.
    void prepare (const std::array<double, numSplits>& splits, double sampleRate) noexcept;

    // What some samples held, added up over them.
    struct Heard
    {
        struct Band
        {
            float left = 0.0f, right = 0.0f, product = 0.0f; // the squares of each channel's, and the two multiplied
        };

        std::array<Band, numBands> bands {};
        float lows = 0.0f; // the mono sum below the second split, its samples added up
        float peak = 0.0f; // the highest magnitude of either channel
    };

    // The next samples: some hundreds at a time at most, so that the sums, in single precision, lose nothing.
    Heard process (const float* left, const float* right, int numSamples) noexcept;

private:
    // As many signals as the processor works on at once, the first four of them used: the left, the right, their sum and their
    // difference, whose squares give the product of the two.
    using Lanes = juce::dsp::SIMDRegister<float>;

    // A Butterworth low-pass of the second order (Filters.h's filter), and the all-pass of its frequency from the same states.
    struct Section
    {
        Lanes a1, a2, a3, twiceDamping;
        Lanes ic1, ic2;
    };

    struct Crossover
    {
        Section first, second;
    };

    struct Parts
    {
        Lanes low, high;
    };

    std::array<Crossover, numSplits> crossovers;

    static Parts split (Crossover&, Lanes input) noexcept;
};
} // namespace phazite::devices::dsp
