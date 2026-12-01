// SPDX-License-Identifier: AGPL-3.0-or-later
// What the audio thread may still be reading after it was replaced, kept until it can't be, and freed then on the thread
// that owns it (the message thread, or a thread that reads for the audio thread), never on the audio thread.
//
// The audio thread reads what it plays through an atomic pointer, and moves a count on as it finishes each block (or as
// it begins each step). Only the owner calls this. It changes the pointer, then reads the count and retires what the
// pointer pointed at with it (retire()), which then goes once the count has moved on by the margin given. Later, it reads
// the count again and frees what the count has reached (freePassed()); what the audio thread says it still plays, read
// after the count (so that what a block it counted said is seen), it spares. Once the audio thread can't be playing any
// of it (it has stopped), freeAll() frees everything at once.
//
// The order: the pointer is changed before the count is read, and the count moves on the audio thread after its last read
// of what it took, as a release, read by the owner as an acquire (or stronger), so that those reads come before the free.
// Where the pointer's change, the count's moves and both threads' reads of them are all sequentially consistent (as in
// engine::Handover), a block that begins after the count moved on takes what is new, and the margin is exact: 1, the block
// under way being finished by the next count (or, for a count of steps begun, moved before a step takes what is new, the
// step under way being over once the next begins). Where they are release and acquire (as in engine::AudioFile), nothing
// in the language orders the owner's store before a later block's load, so no margin is a guarantee; 2 is a practical one,
// the store reaching the other core long before a block ends.
#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace phazite::devices
{
template <typename T> // what owns what the audio thread read: a std::unique_ptr or a std::shared_ptr
class Retiring
{
public:
    // What the pointer pointed at before it was changed, with the count read after the change: freed once the count has
    // moved on by the margin.
    void retire (T item, std::uint64_t countNow, std::uint64_t margin) { retired.push_back ({ std::move (item), countNow + margin }); }

    // Frees what the count, read now, has reached; but those spare says the audio thread still plays (spare (item) is
    // true), which wait for a later call.
    template <typename Spare>
    void freePassed (std::uint64_t count, Spare&& spare)
    {
        std::erase_if (retired, [count, &spare] (const Retired& old) { return count >= old.freeAt && ! spare (old.item); });
    }

    void freePassed (std::uint64_t count)
    {
        freePassed (count, [] (const T&) { return false; });
    }

    // While the audio thread can't be reading any of it: frees it all.
    void freeAll() noexcept { retired.clear(); }

    // How many wait to be freed (for the tests).
    std::size_t size() const noexcept { return retired.size(); }

private:
    struct Retired
    {
        T item;
        std::uint64_t freeAt = 0; // the count from which no block can still be reading it
    };

    std::vector<Retired> retired;
};
} // namespace phazite::devices
