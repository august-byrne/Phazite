// SPDX-License-Identifier: AGPL-3.0-or-later
// The last samples of a sound, each kept twice in a ring, so that any stretch of them lies in one piece: for what looks back at
// a sound a window at a time (the Pitch device's shifters). Samples are counted from the first after a reset.
#pragma once

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace phazite::devices
{
class RecentSamples
{
public:
    // Room for the last atLeast samples (a power of two of them). Allocates.
    void prepare (int atLeast)
    {
        size = (int) std::bit_ceil ((unsigned) std::max (1, atLeast));
        samples.assign ((size_t) (2 * size), 0.0f);
        reset();
    }

    // Forgets what came in, and holds so much silence before what comes next. It costs that silence alone: nothing else of the
    // ring is read before it is written.
    void reset (int silenceBefore = 0) noexcept
    {
        count = 0;
        silence = std::min (silenceBefore, size);
        std::fill_n (samples.end() - silence, silence, 0.0f);
        std::fill_n (samples.begin() + size - silence, silence, 0.0f);
    }

    void add (float sample) noexcept
    {
        const auto at = (size_t) (count++ & (size - 1));
        samples[at] = sample;
        samples[at + (size_t) size] = sample;
    }

    std::int64_t getCount() const noexcept { return count; } // how many came in

    // Whether so many samples from one on have come in and are still held (those before the first are negative).
    bool holds (std::int64_t first, std::int64_t number) const noexcept
    {
        return first >= std::max<std::int64_t> (-silence, count - size) && first + number <= count;
    }

    // The samples from one on: only as many as holds() says there are.
    const float* from (std::int64_t first) const noexcept { return samples.data() + (first & (size - 1)); }

private:
    std::vector<float> samples { 0.0f, 0.0f };
    int size = 1, silence = 0;
    std::int64_t count = 0;
};
} // namespace phazite::devices
