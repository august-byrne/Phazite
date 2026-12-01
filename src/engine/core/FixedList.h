// SPDX-License-Identifier: AGPL-3.0-or-later
// A list the audio thread fills afresh in each block, with room for a fixed number of items, made when it is prepared and
// never on the audio thread: adding to a full one drops what is added rather than grow the list, so that nothing written
// beside a call can make the audio thread allocate. What it holds is read as a span.
#pragma once

#include <cstddef>
#include <memory>
#include <span>

namespace phazite::engine
{
template <typename T>
class FixedList
{
public:
    // Not on the audio thread: room for so many, holding none (what it held let go of).
    void allocate (std::size_t capacity)
    {
        items = std::make_unique<T[]> (capacity);
        room = capacity;
        count = 0;
    }

    // Adds one at the end, if there is room: whether it did. Real-time safe.
    bool push_back (const T& item) noexcept
    {
        if (count == room)
            return false;

        items[count++] = item;
        return true;
    }

    void clear() noexcept { count = 0; }

    std::size_t size() const noexcept { return count; }
    std::size_t capacity() const noexcept { return room; }
    bool empty() const noexcept { return count == 0; }

    const T& operator[] (std::size_t index) const noexcept { return items[index]; }
    const T* begin() const noexcept { return items.get(); }
    const T* end() const noexcept { return items.get() + count; }

    operator std::span<const T>() const noexcept { return { items.get(), count }; }

private:
    std::unique_ptr<T[]> items;
    std::size_t room = 0, count = 0;
};
} // namespace phazite::engine
