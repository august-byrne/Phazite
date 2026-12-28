// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SpectrumOutline.h"
#include "devices/dsp/FastMath.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>

namespace phazite::devices
{
namespace
{
    constexpr double finestSeconds = 0.002; // the finest detail it keeps: ripples 500 Hz apart; a voice's formants are further
    constexpr int rounds = 6;               // of raising it onto the tops
    constexpr float quietest = 1.0e-9f;     // 90 dB under the loudest, below which the spectrum counts as flat

    // Which of its peaks are the partials that the outline goes from one to the next of (findPartials()).
    constexpr float quietestPartial = 1.0e-6f;                  // 60 dB under the loudest
    constexpr double widestApart = 2000.0, closestApart = 40.0; // Hz
    constexpr double apartStep = 1.26;                          // a third of an octave
    constexpr float partialsShare = 0.75f;                      // of the peaks' amplitudes
    constexpr float underPartials = 0.5f;                       // 3 dB, as a logarithm of the level: how far under them it may go
} // namespace

void SpectrumOutline::prepare (int numBins, double sampleRate)
{
    numGroups = (numBins - 1) >> groupOrder;
    fft.prepare (std::bit_width ((unsigned) (2 * numGroups)) - 1);
    tops.assign ((size_t) numGroups + 1, 0.0f);
    outline = smoothing = tops;
    spectrum.assign ((size_t) (2 * numGroups), {});
    cepstrum = spectrum;
    binsPerHertz = (numBins - 1) / (0.5 * sampleRate);
    peaks.assign ((size_t) numBins / 2, {});
    louder.assign (peaks.size(), 0);
    numPeaks = 0;

    // Whole up to half the finest detail, then falling to nothing over another.
    const auto quefrency = 1.0 / sampleRate; // seconds to each point of the cepstrum

    for (int i = 0; i <= numGroups; ++i)
        smoothing[(size_t) i] =
            (float) (0.5 + 0.5 * std::cos (std::numbers::pi * std::clamp (i * quefrency / finestSeconds - 0.5, 0.0, 1.0)));
}

void SpectrumOutline::make (std::span<const float> power) noexcept
{
    const auto loudest = std::max (*std::max_element (power.begin(), power.end()), 1.0e-20f);

    for (int group = 0; group <= numGroups; ++group)
    {
        const auto first = std::max (0, group * binsPerGroup - binsPerGroup / 2);
        const auto last = std::min ((int) power.size(), group * binsPerGroup + binsPerGroup / 2);
        const auto top = *std::max_element (power.begin() + first, power.begin() + last);
        tops[(size_t) group] = 0.5f * dsp::fastLog2 (top + loudest * quietest);
    }

    findPeaks (power, loudest);
    fillGaps (findPartials());
    smooth();
}

// The peaks, and how far each reaches: the nearest louder one before it is the last of those that no later one is louder than,
// which `louder` holds, and each that goes from there has the peak that is louder as its nearest after it.
void SpectrumOutline::findPeaks (std::span<const float> power, float loudest) noexcept
{
    const auto numBins = (int) power.size();
    int numLouder = 0;
    numPeaks = 0;

    for (int bin = 1; bin + 1 < numBins; ++bin)
    {
        const auto here = power[(size_t) bin];

        if (here <= loudest * quietestPartial || here <= power[(size_t) bin - 1] || here < power[(size_t) bin + 1])
            continue;

        auto& peak = peaks[(size_t) numPeaks];
        peak = { .bin = bin, .reach = numBins, .amplitude = std::sqrt (here) };

        for (; numLouder > 0; --numLouder)
        {
            auto& before = peaks[(size_t) louder[(size_t) numLouder - 1]];

            if (before.amplitude >= peak.amplitude)
            {
                peak.reach = bin - before.bin;
                break;
            }

            before.reach = std::min (before.reach, bin - before.bin);
        }

        louder[(size_t) numLouder++] = numPeaks++;
    }
}

// The peaks that reach further than this, in bins, are the partials. A sound's partials are its peaks that stand out from
// those around them, and how far around tells them from the noise between them best where it is as far as the partials
// themselves are apart: as far as it can be without losing much of what the peaks are together.
int SpectrumOutline::findPartials() const noexcept
{
    const auto add = [this] (int reach)
    {
        auto sum = 0.0f;

        for (int i = 0; i < numPeaks; ++i)
            sum += peaks[(size_t) i].reach > reach ? peaks[(size_t) i].amplitude : 0.0f;

        return sum;
    };

    const auto toBins = [this] (double hertz) { return (int) std::lround (hertz * binsPerHertz); };
    const auto closest = toBins (closestApart);
    const auto enough = partialsShare * add (closest);

    for (auto apart = widestApart; apart > closestApart; apart /= apartStep)
        if (add (toBins (apart)) >= enough)
            return toBins (apart);

    return closest;
}

// Raises the tops to just under the lines from partial to partial, and to the first one's level before it and the last one's
// after it.
void SpectrumOutline::fillGaps (int reach) noexcept
{
    const auto findNext = [this, reach] (int i)
    {
        while (i < numPeaks && peaks[(size_t) i].reach <= reach)
            ++i;

        return i;
    };

    auto next = findNext (0);

    if (next == numPeaks)
        return;

    const auto levelOf = [this] (int i) { return dsp::fastLog2 (peaks[(size_t) i].amplitude) - underPartials; };
    auto fromBin = 0, toBin = peaks[(size_t) next].bin;
    auto fromLevel = levelOf (next), toLevel = fromLevel;

    for (int group = 0; group <= numGroups; ++group)
    {
        const auto bin = group * binsPerGroup;

        while (bin >= toBin)
        {
            fromBin = toBin;
            fromLevel = toLevel;
            next = findNext (next + 1);
            toBin = next < numPeaks ? peaks[(size_t) next].bin : std::numeric_limits<int>::max();
            toLevel = next < numPeaks ? levelOf (next) : fromLevel;
        }

        const auto part = (float) (bin - fromBin) / (float) (toBin - fromBin);
        tops[(size_t) group] = std::max (tops[(size_t) group], fromLevel + part * (toLevel - fromLevel));
    }
}

void SpectrumOutline::smooth() noexcept
{
    const auto size = 2 * numGroups;
    outline = tops;

    for (int round = 0; round < rounds; ++round)
    {
        // Even on both sides of 0 Hz, so that its cepstrum is real and even too.
        for (int group = 0; group <= numGroups; ++group)
        {
            const auto level = std::max (outline[(size_t) group], tops[(size_t) group]);
            spectrum[(size_t) group] = level;
            spectrum[(size_t) ((size - group) % size)] = level;
        }

        fft.perform (spectrum.data(), cepstrum.data(), true);

        for (int i = 0; i < size; ++i)
            cepstrum[(size_t) i] *= smoothing[(size_t) std::min (i, size - i)];

        fft.perform (cepstrum.data(), spectrum.data(), false);

        for (int group = 0; group <= numGroups; ++group)
            outline[(size_t) group] = spectrum[(size_t) group].real();
    }
}

float SpectrumOutline::getLevel (double bin) const noexcept
{
    const auto place = std::clamp (bin / binsPerGroup, 0.0, (double) numGroups - 1.0e-6);
    const auto group = (size_t) place;
    return outline[group] + (float) (place - (double) group) * (outline[group + 1] - outline[group]);
}
} // namespace phazite::devices
