// SPDX-License-Identifier: AGPL-3.0-or-later
// A list the audio thread fills (afresh in each block, or over a few), with room for a fixed number of items, made when it is prepared and
// never on the audio thread: adding to a full one drops what is added rather than grow the list, so that nothing written
// beside a call can make the audio thread allocate. What it holds is read as a span.
#pragma once

#include <algorithm>
#include <cstddef>
#include <memory>
#include <span>
#include <utility>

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

    // Takes out those from first to last, which are among those it holds, the rest moving up in their order; or each that
    // the test is true of. Real-time safe.
    void erase (const T* first, const T* last) noexcept
    {
        if (first == last) // nothing (and no move of the rest onto itself)
            return;

        const auto from = (std::size_t) (first - items.get()), to = (std::size_t) (last - items.get());
        std::move (items.get() + to, items.get() + count, items.get() + from);
        count -= to - from;
    }

    template <typename Test>
    void eraseIf (Test&& test) noexcept
    {
        count = (std::size_t) (std::remove_if (items.get(), items.get() + count, std::forward<Test> (test)) - items.get());
    }

    void clear() noexcept { count = 0; }

    std::size_t size() const noexcept { return count; }
    std::size_t capacity() const noexcept { return room; }
    bool empty() const noexcept { return count == 0; }
    bool full() const noexcept { return count == room; }

    T& operator[] (std::size_t index) noexcept { return items[index]; }
    const T& operator[] (std::size_t index) const noexcept { return items[index]; }
    T* begin() noexcept { return items.get(); }
    T* end() noexcept { return items.get() + count; }
    const T* begin() const noexcept { return items.get(); }
    const T* end() const noexcept { return items.get() + count; }

    operator std::span<const T>() const noexcept { return { items.get(), count }; }

private:
    std::unique_ptr<T[]> items;
    std::size_t room = 0, count = 0;
};
} // namespace phazite::engine
