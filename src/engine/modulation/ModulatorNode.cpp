// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ModulatorNode.h"
#include "engine/automation/Curve.h"
#include "engine/nodes/AheadSound.h"

#include <algorithm>
#include <cmath>

namespace phazite::engine
{
ModulatorNode::ModulatorNode (devices::ModulatorKind kind)
    : modulator (std::in_place, kind)
{
    const auto infos = devices::getModulatorParameters (kind);
    parameters = std::make_unique<std::atomic<float>[]> (infos.size());

    for (size_t i = 0; i < infos.size(); ++i)
        parameters[i].store (infos[i].defaultValue, std::memory_order_relaxed);

    for (auto& step : steps)
        step.store (0.0f, std::memory_order_relaxed);
}

ModulatorNode::ModulatorNode()
{
    for (auto& step : steps)
        step.store (0.0f, std::memory_order_relaxed);
}

std::optional<devices::ModulatorKind> ModulatorNode::getKind() const noexcept
{
    return modulator.has_value() ? std::optional (modulator->getKind()) : std::nullopt;
}

void ModulatorNode::setParameter (int index, float value) noexcept
{
    if (modulator.has_value() && juce::isPositiveAndBelow (index, (int) devices::getModulatorParameters (modulator->getKind()).size()))
        parameters[(size_t) index].store (value, std::memory_order_relaxed);
}

void ModulatorNode::setStep (int index, float value) noexcept
{
    if (juce::isPositiveAndBelow (index, (int) steps.size()))
        steps[(size_t) index].store (value, std::memory_order_relaxed);
}

void ModulatorNode::setOn (bool isOn) noexcept
{
    on.store (isOn, std::memory_order_relaxed);
}

void ModulatorNode::setMacroValue (float value) noexcept
{
    macroValue.store (juce::jlimit (0.0f, 1.0f, value), std::memory_order_relaxed);
}

void ModulatorNode::setWriting (bool isWriting) noexcept
{
    writing.store (isWriting, std::memory_order_relaxed);
}

void ModulatorNode::prepare (double rate, int maximumBlockSize, std::uint32_t seed)
{
    sampleRate = rate;
    values.assign ((size_t) (maximumBlockSize / controlPointSpacing + 3), 0.0f);
    numValues = 0;
    pastRoom = (std::int64_t) (AheadSound::getRoom (rate, maximumBlockSize) / controlPointSpacing) + 2 * (std::int64_t) values.size();
    past.assign ((size_t) (2 * pastRoom), 0.0f);
    pastFrom = pastTo = 0;
    lastIndex = noPoint;
    macroStarted = false;
    sinceHistory = 0.0;

    if (modulator.has_value())
    {
        modulator->prepare (rate, seed);
        blockParameters.assign (devices::getModulatorParameters (modulator->getKind()).size(), 0.0f);
        blockSteps.assign (steps.size(), 0.0f);
    }

    if (history == nullptr)
    {
        history = std::make_unique<std::atomic<float>[]> ((size_t) historySize);

        for (int i = 0; i < historySize; ++i)
            history[(size_t) i].store (0.0f, std::memory_order_relaxed);
    }
}

void ModulatorNode::noteOn (int pitch, int velocity) noexcept
{
    if (modulator.has_value())
        modulator->noteOn (pitch, velocity);
}

void ModulatorNode::listen (const float* const* channels, int numChannels, int numSamples) noexcept
{
    if (modulator.has_value() && modulator->getKind() == devices::ModulatorKind::envelopeFollower)
    {
        for (size_t i = 0; i < blockParameters.size(); ++i)
            blockParameters[i] = parameters[i].load (std::memory_order_relaxed);

        modulator->listen (channels, numChannels, numSamples, blockParameters);
    }
}

void ModulatorNode::play (std::span<const Point> points, std::span<const NoteStart> notes, double secondsPerPoint,
                          const Curve* automation) noexcept
{
    numValues = (int) std::min (points.size(), values.size());
    playedAutomation = false;

    if (numValues == 0)
        return;

    firstIndex = points.front().index;

    if (modulator.has_value())
    {
        for (size_t i = 0; i < blockParameters.size(); ++i)
            blockParameters[i] = parameters[i].load (std::memory_order_relaxed);

        for (size_t i = 0; i < blockSteps.size(); ++i)
            blockSteps[i] = steps[i].load (std::memory_order_relaxed);

        // Each point, after the notes started before it; one given in the last block, as it was.
        size_t nextNote = 0;

        for (int i = 0; i < numValues; ++i)
        {
            const auto& point = points[(size_t) i];

            while (nextNote < notes.size() && notes[nextNote].sample < point.sample)
            {
                modulator->noteOn (notes[nextNote].pitch, notes[nextNote].velocity);
                ++nextNote;
            }

            if (point.index == lastIndex || point.index == lastIndex - 1)
            {
                values[(size_t) i] = lastValues[point.index == lastIndex ? 1 : 0];
                continue;
            }

            values[(size_t) i] = modulator->next (blockParameters, blockSteps, point.place, secondsPerPoint);
            lastValues = { point.index == lastIndex + 1 ? lastValues[1] : values[(size_t) i], values[(size_t) i] };
            lastIndex = point.index;
        }

        for (; nextNote < notes.size(); ++nextNote)
            modulator->noteOn (notes[nextNote].pitch, notes[nextNote].velocity);
    }
    else if (automation != nullptr && ! automation->isEmpty() && ! writing.load (std::memory_order_relaxed))
    {
        // A macro follows its automation on each point, where the song is there; what it glides from when that ends.
        for (int i = 0; i < numValues; ++i)
            values[(size_t) i] = juce::jlimit (0.0f, 1.0f, automation->getValueAt (points[(size_t) i].place.beats));

        lastMacro = values[(size_t) numValues - 1];
        macroStarted = true;
        playedAutomation = true;
    }
    else
    {
        // A macro glides from its value as the last block ended to its value now, over the block's points.
        const auto target = macroValue.load (std::memory_order_relaxed);

        if (! macroStarted)
            lastMacro = target;

        macroStarted = true;

        for (int i = 0; i < numValues; ++i)
            values[(size_t) i] = numValues > 1 ? lastMacro + (target - lastMacro) * (float) i / (float) (numValues - 1) : target;

        lastMacro = target;
    }

    // What it played: its value now, and a hundred a second for its editor.
    now.store (values[(size_t) numValues - 1], std::memory_order_relaxed);
    sinceHistory += secondsPerPoint * (numValues - 1);

    while (sinceHistory >= 1.0 / historyRate && history != nullptr)
    {
        sinceHistory -= 1.0 / historyRate;
        const auto end = historyEnd.load (std::memory_order_relaxed);
        history[(size_t) end].store (values[(size_t) numValues - 1], std::memory_order_relaxed);
        historyEnd.store ((end + 1) % historySize, std::memory_order_release);
    }
}

float ModulatorNode::getValueLate (const Curve* automation, std::span<const Point> points, const Reading& reading,
                                   size_t point) const noexcept
{
    // The reader's point, and its value among those played (getValues()).
    const auto played = getValues (points);

    if (played.empty())
        return values.empty() ? 0.0f : values.front();

    const auto index = std::min (point, played.size() - 1);

    if (automation == nullptr || ! playedAutomation || reading.beatsPerSample <= 0.0 || index >= points.size())
        return played[index];

    // The point's samples from the block's start (while the song plays, the grid's point numbers its samples; the first
    // can be before the block), by the same sum as the target's own curve.
    const auto fromStart = (int) (points[index].index * controlPointSpacing - reading.sample);
    return juce::jlimit (0.0f, 1.0f, automation->getValueAt (reading.beat + fromStart * reading.beatsPerSample));
}

std::span<const float> ModulatorNode::getValuesLate (const Curve* automation, std::span<const Point> points, const Reading& reading,
                                                     std::span<float> room) const noexcept
{
    const auto played = getValues (points);

    if (automation == nullptr || ! playedAutomation || reading.beatsPerSample <= 0.0 || room.size() < played.size())
        return played;

    for (size_t i = 0; i < played.size(); ++i)
        room[i] = getValueLate (automation, points, reading, i);

    return room.first (played.size());
}

size_t ModulatorNode::getOffset (std::span<const Point> points) const noexcept
{
    if (points.empty() || numValues == 0)
        return 0;

    return (size_t) std::clamp<std::int64_t> (points.front().index - firstIndex, 0, numValues - 1);
}

void ModulatorNode::keepPlayed() noexcept
{
    if (pastRoom <= 0 || numValues == 0)
        return;

    // Going on from those kept where its points start among them or right after them; else starting them anew (a jump,
    // the song started or stopped).
    if (firstIndex < pastFrom || firstIndex > pastTo)
        pastFrom = firstIndex;

    for (int i = 0; i < numValues; ++i)
    {
        const auto slot = getPastSlot (firstIndex + i);
        past[slot] = past[slot + (size_t) pastRoom] = values[(size_t) i];
    }

    pastTo = firstIndex + numValues;
    pastFrom = std::max (pastFrom, pastTo - pastRoom);
}

bool ModulatorNode::holds (std::span<const Point> points) const noexcept
{
    // Kept as it last played, and the points one after another among those kept.
    return ! points.empty() && pastRoom > 0 && numValues > 0 && pastTo == firstIndex + numValues && points.front().index >= pastFrom
           && points.back().index < pastTo && points.back().index - points.front().index + 1 == (std::int64_t) points.size();
}

std::vector<float> ModulatorNode::getHistory (double seconds) const
{
    std::vector<float> out;

    if (history == nullptr)
        return out;

    const auto count = juce::jlimit (0, historySize, (int) std::lround (seconds * historyRate));
    const auto end = historyEnd.load (std::memory_order_acquire);

    for (int i = count; i > 0; --i)
        out.push_back (history[(size_t) ((end - i + historySize) % historySize)].load (std::memory_order_relaxed));

    return out;
}
} // namespace phazite::engine
