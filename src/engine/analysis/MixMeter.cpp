// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MixMeter.h"

#include <algorithm>
#include <cmath>
#include <juce_audio_basics/juce_audio_basics.h>
#include <utility>

namespace phazite::engine
{
MixWindows makeMixWindows (const std::vector<std::int64_t>& barStarts, double sampleRate)
{
    MixWindows windows;
    windows.sampleRate = sampleRate;
    windows.lowStep = std::max (1, (int) std::lround (sampleRate / 1000.0));

    if (barStarts.empty())
        return windows;

    const auto longest = std::max (1.0, sampleRate * MixWindows::longest);
    auto numLows = 0;

    for (std::size_t bar = 0; bar + 1 < barStarts.size(); ++bar)
    {
        windows.firstOfBar.push_back ((int) windows.starts.size());
        const auto start = barStarts[bar];
        const auto length = barStarts[bar + 1] - start;

        if (length <= 0)
            continue;

        const auto count = (std::int64_t) std::ceil ((double) length / longest);

        for (std::int64_t i = 0; i < count; ++i)
        {
            const auto from = start + length * i / count;
            const auto to = start + length * (i + 1) / count;
            windows.starts.push_back (from);
            windows.firstLow.push_back (numLows);
            numLows += (int) ((to - from + windows.lowStep - 1) / windows.lowStep);
        }
    }

    windows.firstOfBar.push_back ((int) windows.starts.size());
    windows.starts.push_back (barStarts.back());
    windows.firstLow.push_back (numLows);
    return windows;
}

std::optional<float> getLoudnessRange (const std::vector<float>& shortTerm)
{
    // Tech 3342's gates and percentiles, named as it names them.
    constexpr auto absoluteGate = -70.0;
    constexpr auto relativeGate = -20.0;
    constexpr auto lowest = 0.10;
    constexpr auto highest = 0.95;

    std::vector<float> kept;
    auto power = 0.0;

    for (const auto value : shortTerm)
    {
        if (value >= absoluteGate)
        {
            kept.push_back (value);
            power += std::pow (10.0, value / 10.0);
        }
    }

    if (kept.empty())
        return std::nullopt;

    const auto gate = 10.0 * std::log10 (power / (double) kept.size()) + relativeGate;
    kept.erase (std::remove_if (kept.begin(), kept.end(), [gate] (float value) { return value < gate; }), kept.end());

    if (kept.empty())
        return std::nullopt;

    std::sort (kept.begin(), kept.end());

    const auto at = [&kept] (double share) { return kept[(std::size_t) std::lround ((double) (kept.size() - 1) * share)]; };
    return at (highest) - at (lowest);
}

MixMeter::MixMeter (std::shared_ptr<const MixWindows> toMeasure, Wants wanted)
    : windows (std::move (toMeasure)),
      wants (wanted)
{
    const auto numWindows = (std::size_t) windows->getNumWindows();
    measure.windows.resize (numWindows);
    shortTerm.reserve (numWindows);

    if (wants.lows)
        windowLows.reserve ((std::size_t) std::ceil (windows->sampleRate * MixWindows::longest / windows->lowStep) + 1);

    // Its true peak, where it is wanted, is each window's own (takePoints()).
    loudness.prepare (windows->sampleRate, (int) std::ceil (windows->sampleRate * MixWindows::longest), false);
    bands.prepare (MixMeasure::splits, windows->sampleRate);

    for (auto& detector : truePeaks)
        detector.reset();
}

void MixMeter::process (const float* const* channels, int numChannels, int numSamples)
{
    if (numChannels <= 0)
        return;

    const juce::ScopedNoDenormals noDenormals;
    const auto* left = channels[0];
    const auto* right = channels[numChannels > 1 ? 1 : 0];

    for (auto done = 0; done < numSamples && window < windows->getNumWindows();)
    {
        const auto end = windows->starts[(std::size_t) window + 1];
        const auto length = (int) std::min<std::int64_t> (numSamples - done, end - position);
        const float* const part[] { left + done, right + done };
        takeBands (part[0], part[1], length);
        loudness.process (part, 2, length);

        if (wants.truePeak)
            for (int i = 0; i < length; ++i)
                takePoints (part[0][i], part[1][i], position + i);

        done += length;
        position += length;

        if (position == end)
            finishWindow();
    }
}

void MixMeter::takeBands (const float* left, const float* right, int numSamples)
{
    auto& into = measure.windows[(std::size_t) window];

    // A value of the low trace at a time.
    while (numSamples > 0)
    {
        const auto length = std::min (numSamples, windows->lowStep - lowCount);
        const auto heard = bands.process (left, right, length);
        into.peak = std::max (into.peak, heard.peak);

        for (std::size_t band = 0; band < sums.size(); ++band)
        {
            sums[band].left += heard.bands[band].left;
            sums[band].right += heard.bands[band].right;
            sums[band].product += heard.bands[band].product;
        }

        lowSum += heard.lows;
        lowCount += length;

        if (lowCount == windows->lowStep)
            finishLow();

        left += length;
        right += length;
        numSamples -= length;
    }
}

void MixMeter::takePoints (float left, float right, std::int64_t sample) noexcept
{
    // The points a sample brings follow the one pointAge before it, so they are that one's window's.
    const auto points = std::max (truePeaks[0].push (left), truePeaks[1].push (right));
    const auto follows = sample - devices::TruePeak::pointAge;

    if (follows < 0)
        return;

    while (pointWindow + 1 < windows->getNumWindows() && follows >= windows->starts[(std::size_t) pointWindow + 1])
        ++pointWindow;

    auto& into = measure.windows[(std::size_t) pointWindow];
    into.truePeak = std::max (into.truePeak, points);
}

void MixMeter::finishWindow()
{
    auto& into = measure.windows[(std::size_t) window];
    const auto length = (double) windows->getLength (window);

    for (std::size_t band = 0; band < sums.size(); ++band)
    {
        into.bands[band] = { (float) (sums[band].left / length), (float) (sums[band].right / length),
                             (float) (sums[band].product / length) };
        sums[band] = {};
    }

    const auto readings = loudness.getReadings();
    into.loudness = readings.momentary.value_or (MixMeasure::silent);

    if (readings.shortTerm.has_value())
        shortTerm.push_back (*readings.shortTerm); // within the room reserved: one a window

    // The points lie beside the samples, which a peak may be at too.
    if (wants.truePeak)
        into.truePeak = std::max (into.truePeak, into.peak);

    if (lowCount > 0)
        finishLow();

    if (wants.lows)
        finishWindowLows();

    ++window;
}

void MixMeter::finishLow()
{
    if (wants.lows)
        windowLows.push_back ((float) (lowSum / lowCount));

    lowSum = 0.0;
    lowCount = 0;
}

void MixMeter::finishWindowLows()
{
    const auto& ofWindow = measure.windows[(std::size_t) window].bands;

    if (measure.lows.empty() && ofWindow[0].getPower() + ofWindow[1].getPower() >= MixMeasure::noLows)
        measure.lows.resize ((std::size_t) windows->firstLow.back()); // silent up to here

    if (! measure.lows.empty())
        std::copy (windowLows.begin(), windowLows.end(), measure.lows.begin() + windows->firstLow[(std::size_t) window]);

    windowLows.clear();
}

MixMeasure MixMeter::finish()
{
    // The last points come after the last sample: silence brings them.
    if (wants.truePeak && window > 0)
        for (int i = 0; i < devices::TruePeak::pointAge; ++i)
            takePoints (0.0f, 0.0f, position + i);

    const auto readings = loudness.getReadings();
    measure.integrated = readings.integrated;
    measure.loudnessRange = getLoudnessRange (shortTerm);
    return std::move (measure);
}
} // namespace phazite::engine
