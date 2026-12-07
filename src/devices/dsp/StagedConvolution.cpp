// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StagedConvolution.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::devices::dsp
{
namespace
{
    // The most points a unit of work copies, multiplies or adds: so that no unit is much larger than a small transform's.
    constexpr int unitPoints = 1024;

    // A stage's transforms are done in parts (SplitFft) from this many points up; smaller ones whole, at once. At 4,096, the
    // stage of 1,024-sample partitions did its 2,048-point transforms whole: in blocks of 128 the largest block carried 1.41
    // times the mean's units of work, and the worst block took 3.3 to 3.5 times the mean in windows-profile; at 2,048,
    // 1.15 times the units (tests/ConvolutionTests.cpp; 2026-12-07, docs/performance.md).
    constexpr int splitFrom = 2048;

    int orderOf (int size)
    {
        auto order = 0;

        while ((1 << order) < size)
            ++order;

        return order;
    }

    int partsOf (int points)
    {
        return (points + unitPoints - 1) / unitPoints;
    }

    // Two real signals transformed together, the first as the real part and the second as the imaginary part (2 P points),
    // taken apart into each one's first P + 1 points: A[k] = (Z[k] + conj Z[N - k]) / 2, B[k] = (Z[k] - conj Z[N - k]) / 2i.
    void takeApartPoints (const std::complex<float>* together, int size, int from, int count, std::complex<float>* first,
                          std::complex<float>* second) noexcept
    {
        const auto n = 2 * size;

        for (int k = from; k < from + count; ++k)
        {
            const auto z = together[k];
            const auto mirrored = std::conj (together[(n - k) % n]);
            const auto sum = z + mirrored, difference = z - mirrored;
            first[k] = { 0.5f * sum.real(), 0.5f * sum.imag() };
            second[k] = { 0.5f * difference.imag(), -0.5f * difference.real() };
        }
    }
} // namespace

StagedConvolution::Layout StagedConvolution::makeLayout (int longest)
{
    Layout made;
    made.longest = std::max (1, longest);
    const auto partitionsPast = [&made] (int size) { return (made.longest - 2 * size + size - 1) / size; };
    auto largest = firstPartition;

    while (largest < largestPartition && partitionsPast (largest) > mostLastPartitions)
        largest *= 2;

    for (auto size = firstPartition; size < largest; size *= 2)
    {
        made.sizes.push_back (size);
        made.starts.push_back (2 * size);
        made.partitions.push_back (2);
    }

    made.sizes.push_back (largest);
    made.starts.push_back (2 * largest);
    made.partitions.push_back (std::max (1, partitionsPast (largest)));
    return made;
}

std::unique_ptr<StagedConvolution::Response> StagedConvolution::makeResponse (const Layout& layout, std::span<const float* const> sides,
                                                                              int length, const std::function<bool()>& keepGoing)
{
    auto response = std::make_unique<Response>();
    const auto taken = std::clamp (length, 0, layout.longest);
    response->length = taken;
    response->numSides = sides.size() > 1 ? 2 : 1;

    if (sides.empty())
        response->length = 0;

    const auto tapOf = [&] (int side, int tap) { return tap < response->length ? sides[(size_t) side][tap] : 0.0f; };

    for (int side = 0; side < response->numSides; ++side)
    {
        auto& direct = response->direct[(size_t) side];
        direct.assign ((size_t) directTaps, 0.0f);

        for (int tap = 0; tap < directTaps; ++tap)
            direct[(size_t) (directTaps - 1 - tap)] = tapOf (side, tap);
    }

    auto total = 0;

    for (int stage = 0; stage < layout.getNumStages(); ++stage)
    {
        const auto size = layout.sizes[(size_t) stage];
        const auto count =
            std::clamp ((response->length - layout.starts[(size_t) stage] + size - 1) / size, 0, layout.partitions[(size_t) stage]);
        response->partitions.push_back (std::max (0, count));
        response->offsets.push_back (total);
        total += std::max (0, count) * (size + 1);
    }

    for (int side = 0; side < response->numSides; ++side)
        response->spectra[(size_t) side].assign ((size_t) total, {});

    // Each partition transformed with both sides at once, as the convolution transforms what comes in.
    for (int stage = 0; stage < layout.getNumStages(); ++stage)
    {
        const auto count = response->partitions[(size_t) stage];

        if (count == 0)
            continue;

        const auto size = layout.sizes[(size_t) stage], bins = size + 1;
        const Fft fft (orderOf (2 * size));
        std::vector<Complex> frame ((size_t) (2 * size)), spectrum ((size_t) (2 * size));

        for (int partition = 0; partition < count; ++partition)
        {
            std::fill (frame.begin(), frame.end(), Complex {});
            const auto first = layout.starts[(size_t) stage] + partition * size;

            for (int i = 0; i < size; ++i)
                frame[(size_t) i] = { tapOf (0, first + i), response->numSides > 1 ? tapOf (1, first + i) : 0.0f };

            fft.perform (frame.data(), spectrum.data(), false);
            const auto at = (size_t) (response->offsets[(size_t) stage] + partition * bins);

            if (response->numSides > 1)
                takeApartPoints (spectrum.data(), size, 0, bins, response->spectra[0].data() + at, response->spectra[1].data() + at);
            else
                std::copy (spectrum.begin(), spectrum.begin() + bins, response->spectra[0].begin() + (std::ptrdiff_t) at);

            if (keepGoing != nullptr && ! keepGoing())
                return nullptr;
        }
    }

    return response;
}

void StagedConvolution::prepare (const Layout& newLayout)
{
    layout = newLayout;
    stages.clear();
    stages.resize ((size_t) layout.getNumStages());

    for (int index = 0; index < layout.getNumStages(); ++index)
    {
        auto& stage = stages[(size_t) index];
        stage.size = layout.sizes[(size_t) index];
        stage.start = layout.starts[(size_t) index];
        stage.numSlots = layout.partitions[(size_t) index];
        stage.bins = stage.size + 1;
        const auto points = 2 * stage.size;
        stage.split = points >= splitFrom;

        if (stage.split)
        {
            stage.forwardFft.prepare (orderOf (points), false);
            stage.inverseFft.prepare (orderOf (points), true);
        }
        else
        {
            stage.fft.prepare (orderOf (points));
        }

        for (auto* buffer : { &stage.frame, &stage.work, &stage.spectrum, &stage.assembled })
            buffer->assign ((size_t) points, {});

        for (auto& side : stage.history)
            side.assign ((size_t) (stage.numSlots * stage.bins), {});

        for (auto& side : stage.sums)
            side.assign ((size_t) stage.bins, {});

        for (auto& slot : stage.outputs)
            for (auto& output : slot)
                output.assign ((size_t) points, {});

        const auto transformParts = stage.split ? stage.forwardFft.getNumParts() : 1;
        const auto perResponse = 3 + (stage.numSlots + 1) * partsOf (stage.bins) + transformParts;
        stage.units.reserve ((size_t) (partsOf (points) + transformParts + partsOf (stage.bins) + 2 * perResponse));
    }

    auto historySize = 1;

    while (historySize < 4 * layout.getLargest())
        historySize *= 2;

    for (auto& side : heardIn)
        side.assign ((size_t) historySize, 0.0f);

    heardMask = historySize - 1;
    slots = {};
    playedSlot = 0;
    gliding = false;
    reset();
}

void StagedConvolution::reset() noexcept
{
    now = 0;

    for (auto& stage : stages)
    {
        stage.newest = stage.heard = stage.position = 0;
        stage.periodStart = 0;
        stage.current = {};
        stage.valid = {};
        stage.planned = {};
        stage.units.clear();
        stage.nextUnit = 0;
        stage.totalCost = stage.costDone = 0;
    }

    for (auto& side : directIn)
        side.fill (0.0f);

    // A glide under way: the new one plays, whole.
    if (gliding)
    {
        slots[(size_t) playedSlot] = nullptr;
        playedSlot = 1 - playedSlot;
        gliding = false;
    }
}

void StagedConvolution::setPlayed (const Response* response) noexcept
{
    slots = {};
    slots[(size_t) playedSlot] = response;
    gliding = false;

    for (auto& stage : stages)
        stage.valid = {};
}

void StagedConvolution::glideTo (const Response* response, int fadeSamples) noexcept
{
    const auto other = 1 - playedSlot;
    slots[(size_t) other] = response;
    gliding = true;

    // From the next line of the largest partitions (here, if it is one), each stage works the new one out as it begins a
    // partition: so one partition of the largest later, every stage plays it.
    const auto largest = (std::int64_t) layout.getLargest();
    fadeStart = (now + largest - 1) / largest * largest + largest;
    fadeLength = std::max (1, fadeSamples);

    for (auto& stage : stages)
        stage.valid[(size_t) other] = {};
}

float StagedConvolution::getFade (std::int64_t sample) const noexcept
{
    return std::clamp ((float) (sample - fadeStart + 1) / (float) fadeLength, 0.0f, 1.0f);
}

void StagedConvolution::addUnit (Stage& stage, UnitKind kind, int slot, int a, int b, int count, int cost) noexcept
{
    if (stage.units.size() < stage.units.capacity())
    {
        stage.units.push_back ({ .kind = kind, .slot = (std::uint8_t) slot, .a = a, .b = b, .count = count, .cost = cost });
        stage.totalCost += cost;
    }
}

void StagedConvolution::beginPartition (Stage& stage) noexcept
{
    stage.periodStart = now;
    stage.units.clear();
    stage.nextUnit = 0;
    stage.totalCost = stage.costDone = 0;
    stage.newest = (stage.newest + 1) % stage.numSlots;
    stage.heard = std::min (stage.heard + 1, stage.numSlots);

    const auto points = 2 * stage.size;
    const auto transformCost = points * orderOf (points);

    // What came in: the last 2 P samples, transformed, taken apart into each side's spectrum.
    for (int from = 0; from < points; from += unitPoints)
        addUnit (stage, UnitKind::gather, 0, from, 0, std::min (unitPoints, points - from), std::min (unitPoints, points - from));

    if (stage.split)
        for (int part = 0; part < stage.forwardFft.getNumParts(); ++part)
            addUnit (stage, UnitKind::forward, 0, part, 0, 0, stage.forwardFft.getPartCost (part));
    else
        addUnit (stage, UnitKind::forward, 0, 0, 0, 0, transformCost);

    for (int from = 0; from < stage.bins; from += unitPoints)
        addUnit (stage, UnitKind::takeApart, 0, from, 0, std::min (unitPoints, stage.bins - from),
                 2 * std::min (unitPoints, stage.bins - from));

    // Each response that a partition it plays next will be heard from: the one played, until the crossfade has ended; the
    // one glided to, from where the crossfade starts. The blocks this works out are the next partition's.
    const auto blockStart = stage.periodStart + stage.size, blockEnd = blockStart + stage.size;
    const auto stageIndex = (int) (&stage - stages.data());

    for (int slot = 0; slot < 2; ++slot)
    {
        const auto* response = slots[(size_t) slot];
        const auto isPlayed = slot == playedSlot;
        const auto heard = isPlayed ? (! gliding || blockStart < fadeStart + fadeLength) : (gliding && blockEnd > fadeStart);
        const auto computed = (size_t) (1 - stage.current[(size_t) slot]);

        stage.planned[(size_t) slot] = heard ? response : nullptr;

        if (response == nullptr || ! heard)
        {
            stage.valid[(size_t) slot][computed] = false;
            continue;
        }

        addUnit (stage, UnitKind::clearSums, slot, 0, 0, 0, stage.bins / 4);
        const auto count = std::min (response->partitions[(size_t) stageIndex], stage.heard);

        for (int partition = 0; partition < count; ++partition)
            for (int from = 0; from < stage.bins; from += unitPoints)
                addUnit (stage, UnitKind::multiply, slot, partition, from, std::min (unitPoints, stage.bins - from),
                         3 * std::min (unitPoints, stage.bins - from));

        for (int from = 0; from < stage.bins; from += unitPoints)
            addUnit (stage, UnitKind::assemble, slot, from, 0, std::min (unitPoints, stage.bins - from),
                     2 * std::min (unitPoints, stage.bins - from));

        if (stage.split)
            for (int part = 0; part < stage.inverseFft.getNumParts(); ++part)
                addUnit (stage, UnitKind::inverse, slot, part, 0, 0, stage.inverseFft.getPartCost (part));
        else
            addUnit (stage, UnitKind::inverse, slot, 0, 0, 0, transformCost);

        addUnit (stage, UnitKind::finish, slot, 0, 0, 0, 0);
    }
}

void StagedConvolution::doUnit (Stage& stage, const Unit& unit) noexcept
{
    const auto points = 2 * stage.size;
    const auto stageIndex = (size_t) (&stage - stages.data());
    const auto computed = (size_t) (1 - stage.current[(size_t) unit.slot]);

    switch (unit.kind)
    {
        case UnitKind::gather:
        {
            // Samples from before the reset are silence.
            const auto first = stage.periodStart - points;

            for (int i = unit.a; i < unit.a + unit.count; ++i)
            {
                const auto t = first + i;
                const auto at = (size_t) (t & heardMask);
                stage.frame[(size_t) i] = t >= 0 ? Complex { heardIn[0][at], heardIn[1][at] } : Complex {};
            }

            break;
        }

        case UnitKind::forward:
            if (stage.split)
                stage.forwardFft.perform (unit.a, stage.frame.data(), stage.work.data(), stage.spectrum.data());
            else
                stage.fft.perform (stage.frame.data(), stage.spectrum.data(), false);

            break;

        case UnitKind::takeApart:
        {
            const auto at = (size_t) (stage.newest * stage.bins);
            takeApartPoints (stage.spectrum.data(), stage.size, unit.a, unit.count, stage.history[0].data() + at,
                             stage.history[1].data() + at);
            break;
        }

        case UnitKind::clearSums:
            for (auto& side : stage.sums)
                std::fill (side.begin(), side.end(), Complex {});

            break;

        case UnitKind::multiply:
        {
            // Not for a response let go of, or one given since the work was planned.
            const auto* response = slots[unit.slot];

            if (response == nullptr || response != stage.planned[unit.slot])
                break;

            // Partition a of the response times what came in a partitions before, over the points from b. On one side in,
            // the right's spectra are silence.
            const auto slot = (stage.newest - unit.a + stage.numSlots) % stage.numSlots;
            const auto offset = (size_t) (response->offsets[stageIndex] + unit.a * stage.bins + unit.b);
            const auto heardAt = (size_t) (slot * stage.bins + unit.b);

            for (int side = 0; side < channelsIn; ++side)
            {
                const auto* h =
                    reinterpret_cast<const float*> (response->spectra[(size_t) (response->numSides > 1 ? side : 0)].data() + offset);
                const auto* x = reinterpret_cast<const float*> (stage.history[(size_t) side].data() + heardAt);
                auto* sum = reinterpret_cast<float*> (stage.sums[(size_t) side].data() + unit.b);

                for (int k = 0; k < 2 * unit.count; k += 2)
                {
                    sum[k] += h[k] * x[k] - h[k + 1] * x[k + 1];
                    sum[k + 1] += h[k] * x[k + 1] + h[k + 1] * x[k];
                }
            }

            break;
        }

        case UnitKind::assemble:
        {
            // The left's sums as the real part and the right's as the imaginary part, over the whole spectrum the transform
            // out takes: L + i R, and its mirror, conj L + i conj R.
            const auto& left = stage.sums[0];
            const auto& right = stage.sums[1];

            for (int k = unit.a; k < unit.a + unit.count; ++k)
            {
                const auto l = left[(size_t) k], r = right[(size_t) k];

                if (k == 0 || k == stage.size)
                {
                    stage.assembled[(size_t) k] = { l.real(), r.real() };
                    continue;
                }

                stage.assembled[(size_t) k] = { l.real() - r.imag(), l.imag() + r.real() };
                stage.assembled[(size_t) (points - k)] = { l.real() + r.imag(), r.real() - l.imag() };
            }

            break;
        }

        case UnitKind::inverse:
        {
            auto& output = stage.outputs[unit.slot][computed];

            if (stage.split)
                stage.inverseFft.perform (unit.a, stage.assembled.data(), stage.work.data(), output.data());
            else
                stage.fft.perform (stage.assembled.data(), output.data(), true);

            break;
        }

        case UnitKind::finish:
            stage.valid[unit.slot][computed] = slots[unit.slot] != nullptr && slots[unit.slot] == stage.planned[unit.slot];
            break;
    }
}

void StagedConvolution::advance (Stage& stage, int samples) noexcept
{
    stage.position += samples;

    // As much of the partition's work as the share of its samples played: all of it by its end.
    const auto target = stage.position >= stage.size ? stage.totalCost : stage.totalCost * stage.position / stage.size;

    while (stage.nextUnit < (int) stage.units.size() && (stage.costDone < target || stage.position >= stage.size))
    {
        const auto& unit = stage.units[(size_t) stage.nextUnit++];
        doUnit (stage, unit);
        stage.costDone += unit.cost;
        workDone += unit.cost;
    }

    if (stage.position >= stage.size)
        endPartition (stage);
}

void StagedConvolution::endPartition (Stage& stage) noexcept
{
    // What was worked out plays next.
    for (auto& current : stage.current)
        current = 1 - current;

    stage.position = 0;
}

void StagedConvolution::process (const float* const* in, float* const* out, int numChannels, int length) noexcept
{
    numChannels = std::clamp (numChannels, 1, 2);

    if (stages.empty())
    {
        for (int channel = 0; channel < numChannels; ++channel)
            std::fill (out[channel], out[channel] + length, 0.0f);

        return;
    }

    for (int done = 0; done < length;)
    {
        // Never past a line of the first stage's partitions, where a stage may begin one.
        const auto n = std::min (length - done, firstPartition - (int) (now % firstPartition));
        processChunk (in, out, numChannels, done, n);
        done += n;
    }
}

void StagedConvolution::processChunk (const float* const* in, float* const* out, int numChannels, int from, int length) noexcept
{
    for (auto& stage : stages)
        if (stage.position == 0)
            beginPartition (stage);

    // What comes in first, as what goes out may be where it came from.
    channelsIn = numChannels;

    for (int side = 0; side < 2; ++side)
    {
        auto& direct = directIn[(size_t) side];

        for (int i = 0; i < length; ++i)
        {
            const auto x = side < numChannels ? in[side][from + i] : 0.0f;
            heardIn[(size_t) side][(size_t) ((now + i) & heardMask)] = x;
            direct[(size_t) (directTaps - 1 + i)] = x;
        }
    }

    // How much of each response is heard at each sample: while gliding, along the crossfade.
    std::array<float, firstPartition> nextShare {};

    if (gliding)
        for (int i = 0; i < length; ++i)
            nextShare[(size_t) i] = getFade (now + i);

    for (int side = 0; side < numChannels; ++side)
    {
        auto* y = out[side] + from;
        std::fill (y, y + length, 0.0f);

        for (int slot = 0; slot < 2; ++slot)
        {
            const auto* response = slots[(size_t) slot];
            const auto isPlayed = slot == playedSlot;

            if (! isPlayed && ! gliding)
                continue;

            // The direct part.
            if (response != nullptr && response->length > 0)
            {
                const auto* taps = response->direct[(size_t) (response->numSides > 1 ? side : 0)].data();
                const auto* x = directIn[(size_t) side].data();

                for (int i = 0; i < length; ++i)
                {
                    auto sum = 0.0f;

                    for (int k = 0; k < directTaps; ++k)
                        sum += taps[k] * x[i + k];

                    const auto share = ! gliding ? 1.0f : isPlayed ? 1.0f - nextShare[(size_t) i] : nextShare[(size_t) i];
                    y[i] += sum * share;
                }
            }

            // Each stage's: the left's as the real part of its output, the right's as the imaginary part.
            for (auto& stage : stages)
            {
                const auto current = (size_t) stage.current[(size_t) slot];

                if (! stage.valid[(size_t) slot][current])
                    continue;

                const auto* played =
                    reinterpret_cast<const float*> (stage.outputs[(size_t) slot][current].data() + stage.size + stage.position) + side;

                if (! gliding)
                {
                    for (int i = 0; i < length; ++i)
                        y[i] += played[2 * i];
                }
                else
                {
                    for (int i = 0; i < length; ++i)
                        y[i] += played[2 * i] * (isPlayed ? 1.0f - nextShare[(size_t) i] : nextShare[(size_t) i]);
                }
            }
        }
    }

    for (auto& side : directIn)
        std::copy (side.begin() + length, side.begin() + (length + directTaps - 1), side.begin());

    for (auto& stage : stages)
        advance (stage, length);

    now += length;

    // The crossfade over: the one glided to plays alone, and the other is let go of.
    if (gliding && now >= fadeStart + fadeLength)
    {
        slots[(size_t) playedSlot] = nullptr;
        playedSlot = 1 - playedSlot;
        gliding = false;
    }
}
} // namespace phazite::devices::dsp
