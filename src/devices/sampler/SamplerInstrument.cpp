// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SamplerInstrument.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::devices
{
namespace
{
    constexpr int numKeys = 128;
    constexpr std::int64_t shortestLoop = 32;
    constexpr float longestTime = 100.0f;

    // A number within its range: the nearest end for one outside it, and the default for what isn't a number.
    float within (float value, float lowest, float highest, float otherwise) noexcept
    {
        return std::isnan (value) ? otherwise : std::clamp (value, lowest, highest);
    }

    // A region with every field in its range, for a recording of so many samples.
    SamplerInstrument::Region makeConsistent (SamplerInstrument::Region region, std::int64_t length)
    {
        using Region = SamplerInstrument::Region;
        const Region defaults;

        region.lowKey = std::clamp (region.lowKey, 0, numKeys - 1);
        region.highKey = std::clamp (region.highKey, 0, numKeys - 1);
        region.lowVelocity = std::clamp (region.lowVelocity, 1, 127);
        region.highVelocity = std::clamp (region.highVelocity, 1, 127);

        if (region.lowKey > region.highKey)
            std::swap (region.lowKey, region.highKey);

        if (region.lowVelocity > region.highVelocity)
            std::swap (region.lowVelocity, region.highVelocity);

        region.rootKey = std::clamp (region.rootKey, 0, numKeys - 1);
        region.keyTracking = within (region.keyTracking, -1200.0f, 1200.0f, defaults.keyTracking);
        region.tune = within (region.tune, -9600.0f, 9600.0f, defaults.tune);
        region.volume = within (region.volume, -144.0f, 24.0f, defaults.volume);
        region.pan = within (region.pan, -1.0f, 1.0f, defaults.pan);

        region.start = std::clamp<std::int64_t> (region.start, 0, length);
        region.end = std::clamp<std::int64_t> (region.end, region.start, length);

        if (region.oneShot)
            region.loop = SamplerInstrument::Loop::none;

        if (region.loop != SamplerInstrument::Loop::none)
        {
            region.loopStart = std::clamp<std::int64_t> (region.loopStart, region.start, region.end);
            region.loopEnd = std::clamp<std::int64_t> (region.loopEnd, region.start, region.end);

            if (region.loopStart > region.loopEnd)
                std::swap (region.loopStart, region.loopEnd);

            if (region.loopEnd - region.loopStart < shortestLoop)
                region.loop = SamplerInstrument::Loop::none;
        }

        if (region.loop == SamplerInstrument::Loop::none)
            region.loopStart = region.loopEnd = 0;

        region.delay = within (region.delay, 0.0f, longestTime, defaults.delay);
        region.attack = within (region.attack, 0.0f, longestTime, defaults.attack);
        region.hold = within (region.hold, 0.0f, longestTime, defaults.hold);
        region.decay = within (region.decay, 0.0f, longestTime, defaults.decay);
        region.sustain = within (region.sustain, 0.0f, 1.0f, defaults.sustain);
        region.release = within (region.release, 0.0f, longestTime, defaults.release);
        region.velocityAmount = within (region.velocityAmount, 0.0f, 1.0f, defaults.velocityAmount);
        region.decayPerSecond = within (region.decayPerSecond, 0.0f, 200.0f, defaults.decayPerSecond);
        region.sequenceLength = std::clamp (region.sequenceLength, 1, 100);
        region.sequencePosition = std::clamp (region.sequencePosition, 1, region.sequenceLength);
        region.lowChance = within (region.lowChance, 0.0f, 1.0f, defaults.lowChance);
        region.highChance = within (region.highChance, 0.0f, 1.0f, defaults.highChance);

        if (region.lowChance > region.highChance)
            std::swap (region.lowChance, region.highChance);

        return region;
    }

    // Whether a source is one a region can play: one or two channels, a rate, and some samples.
    bool canPlay (const SampleSource* source) noexcept
    {
        return source != nullptr && source->getNumChannels() >= 1 && source->getNumChannels() <= 2 && source->getSampleRate() > 0.0
               && source->getLength() > 0;
    }
} // namespace

std::shared_ptr<const SamplerInstrument> SamplerInstrument::make (std::vector<std::shared_ptr<SampleSource>> givenSources,
                                                                  std::vector<Region> givenRegions)
{
    if ((int) givenSources.size() > maxSources || (int) givenRegions.size() > maxRegions)
        return nullptr;

    std::shared_ptr<SamplerInstrument> made (new SamplerInstrument());
    made->sources = std::move (givenSources);
    made->regions.reserve (givenRegions.size());

    for (const auto& region : givenRegions)
    {
        if (! juce::isPositiveAndBelow (region.source, (int) made->sources.size()))
            continue;

        const auto* source = made->sources[(size_t) region.source].get();

        if (! canPlay (source))
            continue;

        auto kept = makeConsistent (region, source->getLength());

        if (kept.end > kept.start)
        {
            made->longestRelease = std::max (made->longestRelease, kept.release);
            made->regions.push_back (kept);
        }
    }

    // Each key's regions, for each trigger, in their order: counted, then placed.
    made->starts.assign (2 * numKeys + 1, 0);
    const auto listOf = [] (const Region& region, int key) { return (region.trigger == Trigger::keyUp ? numKeys : 0) + key; };

    for (const auto& region : made->regions)
        for (int key = region.lowKey; key <= region.highKey; ++key)
            ++made->starts[(size_t) listOf (region, key) + 1];

    for (size_t i = 1; i < made->starts.size(); ++i)
        made->starts[i] += made->starts[i - 1];

    made->onKeys.resize (made->starts.back());
    auto next = made->starts;

    for (size_t i = 0; i < made->regions.size(); ++i)
        for (int key = made->regions[i].lowKey; key <= made->regions[i].highKey; ++key)
            made->onKeys[next[(size_t) listOf (made->regions[i], key)]++] = (std::uint16_t) i;

    return made;
}

std::span<const std::uint16_t> SamplerInstrument::getRegionsOn (int key, Trigger trigger) const noexcept
{
    if (! juce::isPositiveAndBelow (key, numKeys))
        return {};

    const auto list = (size_t) ((trigger == Trigger::keyUp ? numKeys : 0) + key);
    return std::span<const std::uint16_t> (onKeys).subspan (starts[list], starts[list + 1] - starts[list]);
}
} // namespace phazite::devices
