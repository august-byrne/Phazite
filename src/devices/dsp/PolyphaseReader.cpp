// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PolyphaseReader.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace phazite::devices::dsp
{
namespace
{
    constexpr double kaiserBeta = 8.0; // about 80 dB down past its band
    constexpr int rowSize = PolyphaseReader::taps;
    constexpr int tableSize = (PolyphaseReader::phases + 1) * rowSize;

    // The modified Bessel function of the first kind, order 0, by its series.
    double besselI0 (double x)
    {
        auto sum = 1.0, term = 1.0;

        for (int k = 1; k < 60 && term > 1.0e-14 * sum; ++k)
        {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
        }

        return sum;
    }

    // Each table's band, as a share of the recording's Nyquist frequency: whole, then a semitone less each.
    double getCutoff (int table)
    {
        return std::exp2 (-table / 12.0);
    }

    // Half the band over which a table falls from passing to 80 dB down, as a share of the Nyquist frequency: Kaiser's
    // estimate for its taps and beta, (A - 7.95) / (2.285 (taps - 1) pi) at A of about 81 dB, rounded up.
    constexpr double halfTransition = 0.165;

    // The top of the audible band, under which nothing may fold back.
    constexpr double audibleTop = 20000.0;

    const std::vector<float>& getKernels()
    {
        static const std::vector<float> kernels = []
        {
            constexpr auto z = PolyphaseReader::zeroCrossings;
            std::vector<float> made ((size_t) (PolyphaseReader::numTables * tableSize), 0.0f);
            const auto norm = besselI0 (kaiserBeta);
            const auto pi = juce::MathConstants<double>::pi;

            for (int table = 0; table < PolyphaseReader::numTables; ++table)
            {
                const auto cutoff = getCutoff (table);

                for (int phase = 0; phase <= PolyphaseReader::phases; ++phase)
                {
                    // The weights of the taps for a place phase / phases past the sample at z - 1, each at its distance from
                    // the place; each row adds up to 1, so that what is steady stays as it is at every place.
                    const auto fraction = (double) phase / PolyphaseReader::phases;
                    std::array<double, rowSize> row {};
                    auto sum = 0.0;

                    for (int k = 0; k < rowSize; ++k)
                    {
                        const auto x = (double) (k - (z - 1)) - fraction;
                        const auto along = x / z;
                        const auto window = std::abs (along) < 1.0 ? besselI0 (kaiserBeta * std::sqrt (1.0 - along * along)) / norm : 0.0;
                        // sin (pi c x) / (pi x), whose value where x is 0 is its limit there, c (not 1: that took the
                        // first row's middle tap as the whole band's, at every table but the first).
                        const auto sinc = std::abs (x) < 1.0e-12 ? cutoff : std::sin (pi * cutoff * x) / (pi * x);
                        row[(size_t) k] = sinc * window;
                        sum += row[(size_t) k];
                    }

                    auto* out = made.data() + table * tableSize + phase * rowSize;

                    for (int k = 0; k < rowSize; ++k)
                        out[k] = (float) (row[(size_t) k] / sum);
                }
            }

            return made;
        }();

        return kernels;
    }

    // The weights for a place between two of the table's rows.
    void getWeights (const float* table, float fraction, float* weights) noexcept
    {
        const auto place = std::clamp (fraction, 0.0f, 1.0f) * (float) PolyphaseReader::phases;
        const auto row = std::min ((int) place, PolyphaseReader::phases - 1);
        const auto between = place - (float) row;
        const auto* before = table + row * rowSize;
        const auto* after = before + rowSize;

        for (int k = 0; k < rowSize; ++k)
            weights[k] = before[k] + between * (after[k] - before[k]);
    }

    // The sum of the weights times the samples, in four running sums so that one doesn't wait for the one before.
    float weigh (const float* weights, const float* samples) noexcept
    {
        float sums[4] {};

        for (int k = 0; k < rowSize; k += 4)
        {
            sums[0] += weights[k] * samples[k];
            sums[1] += weights[k + 1] * samples[k + 1];
            sums[2] += weights[k + 2] * samples[k + 2];
            sums[3] += weights[k + 3] * samples[k + 3];
        }

        return (sums[0] + sums[1]) + (sums[2] + sums[3]);
    }

    // The same, the samples so many apart.
    float weighSpaced (const float* weights, const float* samples, int spacing) noexcept
    {
        float sums[4] {};

        for (int k = 0; k < rowSize; k += 4)
        {
            sums[0] += weights[k] * samples[k * spacing];
            sums[1] += weights[k + 1] * samples[(k + 1) * spacing];
            sums[2] += weights[k + 2] * samples[(k + 2) * spacing];
            sums[3] += weights[k + 3] * samples[(k + 3) * spacing];
        }

        return (sums[0] + sums[1]) + (sums[2] + sums[3]);
    }

    static_assert (PolyphaseReader::taps % 4 == 0);
} // namespace

PolyphaseReader::PolyphaseReader()
    : kernels (getKernels().data())
{
}

PolyphaseReader::Choice PolyphaseReader::choose (double step, double sampleRate) noexcept
{
    // What lies at a share f of the recording's Nyquist frequency plays at f x step of the engine's, and what lies past the
    // engine's Nyquist frequency folds back from it: nothing passed lands under 20 kHz while it lies under
    // (rate - 20 kHz) / (rate / 2) of it, 28 / 24 at 48 kHz. Stretched s times, a table's band and its fall are an s-th as wide.
    const auto limit = std::max ((sampleRate - audibleTop) / (0.5 * sampleRate), 0.05) / std::max (step, 1.0e-6);
    const auto narrowest = getCutoff (numTables - 1);
    auto stretch = 1;

    while (stretch < mostStretch && (double) stretch * limit - halfTransition < narrowest)
        stretch *= 2;

    // The widest band whose fall ends where nothing it passes folds back into the audible band.
    const auto widest = (double) stretch * limit - halfTransition;

    if (widest >= 1.0)
        return { 0, stretch };

    if (widest <= narrowest)
        return { numTables - 1, stretch };

    return { std::clamp ((int) std::ceil (-12.0 * std::log2 (widest)), 0, numTables - 1), stretch };
}

void PolyphaseReader::read (const float* first, const float* second, float fraction, Choice choice, float& left,
                            float& right) const noexcept
{
    const auto* table = kernels + std::clamp (choice.table, 0, numTables - 1) * tableSize;
    float weights[taps];

    if (choice.stretch <= 1)
    {
        getWeights (table, fraction, weights);
        left = weigh (weights, first);
        right = second != first ? weigh (weights, second) : left;
        return;
    }

    // Stretched s times: the kernel at a place x samples away is the table's at x / s, a s-th as high. Tap r + s j, for r
    // from 0 to s - 1, lies j - (zeroCrossings - 1) - phase_r table samples from the place, phase_r = 1 - (r + 1 - fraction) / s:
    // the row at phase_r weighs every s-th tap from r.
    const auto stretch = std::min (choice.stretch, mostStretch);
    const auto shareOfEach = 1.0f / (float) stretch;
    auto sumLeft = 0.0f, sumRight = 0.0f;

    for (int r = 0; r < stretch; ++r)
    {
        getWeights (table, 1.0f - ((float) r + 1.0f - fraction) * shareOfEach, weights);
        sumLeft += weighSpaced (weights, first + r, stretch);

        if (second != first)
            sumRight += weighSpaced (weights, second + r, stretch);
    }

    left = sumLeft * shareOfEach;
    right = second != first ? sumRight * shareOfEach : left;
}

float PolyphaseReader::read (const float* samples, float fraction, Choice choice) const noexcept
{
    auto left = 0.0f, right = 0.0f;
    read (samples, samples, fraction, choice, left, right);
    return left;
}
} // namespace phazite::devices::dsp
