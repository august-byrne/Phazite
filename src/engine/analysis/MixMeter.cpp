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

namespace
{
    // Where a sound lies: its power in the middle ((left + right) / 2) and at the sides ((left - right) / 2), and how much more
    // of it is on the left than on the right, from -1 to 1.
    struct Field
    {
        explicit Field (const StereoPower& power)
            : middle (std::max (0.0f, power.getMono())),
              sides (std::max (0.0f, power.getSide())),
              balance (power.getPower() > 0.0f ? (power.left - power.right) / (power.left + power.right) : 0.0f)
        {
        }

        double middle, sides, balance;
    };

    // By how much more one part of everything, its middle or its sides, grows than the other before the one is made of the
    // other, or the other is taken away: 20 dB.
    constexpr double farMore = 100.0;

    // What a channel makes of a sound's middle: as much louder or quieter as everything's. But where it makes the middle of the
    // sides, as by turning one of them upside down, the sound has as much of it as of those.
    double hearMiddle (const Field& own, const Field& from, const Field& to)
    {
        if (to.middle > farMore * from.middle && to.middle * from.sides > farMore * from.middle * to.sides)
            return to.middle * own.sides / from.sides;

        return from.middle > 0.0 ? own.middle * to.middle / from.middle : 0.0;
    }

    // And of its sides: where everything's grow by more than its middle does, they are turned as the middle is, and what is new
    // is shared out among all that comes in, each sound by its power, as a pan, a chorus and a reverb make sides of
    // everything. Not where the channel only takes the middle away: its sides have grown by less than a decibel then.
    double hearSides (const Field& own, const Field& from, const Field& to)
    {
        constexpr double decibel = 1.26;
        const auto gain = from.middle > 0.0 ? to.middle / from.middle : 0.0;
        const auto kept = from.sides * gain;
        const auto haveGrown = to.sides > decibel * from.sides;
        const auto isMiddleTaken = to.sides * from.middle >= farMore * to.middle * from.sides;

        if (to.sides > kept && (haveGrown || ! isMiddleTaken))
            return own.sides * gain + (to.sides - kept) * (own.middle + own.sides) / (from.middle + from.sides);

        return from.sides > 0.0 ? own.sides * to.sides / from.sides : 0.0;
    }

    StereoPower hearThrough (const StereoPower& sound, const StereoPower& into, const StereoPower& outOf)
    {
        // Under which nothing comes in (-90 dBFS): what leaves the channel then is its own, a tail. Of a sound that is there all
        // the same, which another cancels on its way in, nothing is known but the sound.
        constexpr float nothing = 1.0e-9f;

        if (into.getPower() < nothing)
            return sound;

        const Field own (sound), from (into), to (outOf);
        const auto middle = hearMiddle (own, from, to);
        const auto sides = hearSides (own, from, to);
        const auto power = middle + sides;

        if (power <= 0.0)
            return {};

        // No further to a side than a sound with as much at the sides can be.
        const auto furthest = 2.0 * std::sqrt (middle * sides) / power;
        const auto balance = std::clamp (own.balance + to.balance - from.balance, -furthest, furthest);
        return { (float) (power * (1.0 + balance)), (float) (power * (1.0 - balance)), (float) (middle - sides) };
    }
} // namespace

void hearThrough (MixMeasure& sound, const MixMeasure& into, const MixMeasure& outOf, const MixWindows& windows)
{
    // The power of a part of the sound before the channel and past it.
    struct Change
    {
        double before = 0.0, after = 0.0;

        void add (double beforeIt, double pastIt)
        {
            before += beforeIt;
            after += pastIt;
        }

        float getGain() const { return before > 0.0 ? (float) std::sqrt (after / before) : 0.0f; }
    };

    std::vector<Change> changes (sound.windows.size()); // every band of each window
    const auto momentary = (std::int64_t) (0.4 * windows.sampleRate);

    for (std::size_t window = 0; window < sound.windows.size(); ++window)
    {
        auto& measured = sound.windows[window];
        Change lows;

        for (std::size_t band = 0; band < measured.bands.size(); ++band)
        {
            auto& own = measured.bands[band];
            const auto heard = hearThrough (own, into.windows[window].bands[band], outOf.windows[window].bands[band]);
            changes[window].add (own.getPower(), heard.getPower());

            if (band < (std::size_t) MixMeasure::numLowBands)
                lows.add (std::max (0.0f, own.getMono()), std::max (0.0f, heard.getMono()));

            own = heard;
        }

        // What isn't measured by bands, as the bands together: the peaks, the loudness, which is of the last 400 ms, and the
        // low trace, which is mono.
        const auto gain = changes[window].getGain();
        measured.peak *= gain;
        measured.truePeak *= gain;

        if (measured.loudness > MixMeasure::silent)
        {
            Change lately;

            for (auto i = window + 1; i-- > 0 && windows.starts[window + 1] - windows.starts[i] <= momentary;)
                lately.add (changes[i].before, changes[i].after);

            measured.loudness =
                std::max (MixMeasure::silent, measured.loudness + juce::Decibels::gainToDecibels (lately.getGain(), MixMeasure::silent));
        }

        if (sound.lows.empty())
            continue;

        const auto lowGain = lows.getGain();

        for (auto i = windows.firstLow[window]; i < windows.firstLow[window + 1]; ++i)
            sound.lows[(std::size_t) i] *= lowGain;
    }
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
