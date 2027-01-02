// SPDX-License-Identifier: AGPL-3.0-or-later
// How the message thread hands the audio thread something to play, whole, without either waiting for the other: the
// message thread builds it, then gives it; the audio thread takes what was given last as each of its blocks starts.
// What it replaces is freed on the message thread, never on the audio thread, once the audio thread has finished a
// block since it was replaced: the next time something is given, when asked (freePassed()), or with the handover. The audio
// thread can keep playing what it played for longer, past what was given since (the engine's fade across a plan whose delay
// compensation changed): it says so in each block (Block::keep()), and what it keeps isn't freed until it keeps something
// else. So too what it hands on to other threads (keepForReaders()).
#pragma once

#include "devices/core/Retiring.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

namespace phazite::engine
{
template <typename T>
class Handover
{
public:
    Handover() = default;

    // Message thread. The audio thread plays it from its next block on; or nothing, if it is nullptr.
    void give (std::unique_ptr<T> next)
    {
        freePassed();
        playing.store (next.get());

        // A block the audio thread is in now may have taken the one replaced as it started, and ends by the next count: a
        // margin of 1 would do, as everything here is sequentially consistent, and 2 is one block more than it needs
        // (devices/core/Retiring.h: the margin).
        if (given != nullptr)
            replaced.retire (std::move (given), blocksFinished.load(), 2);

        given = std::move (next);
    }

    // Message thread: frees those replaced that the audio thread has finished with, as the next one given would. Whether
    // none is left.
    bool freePassed()
    {
        // Those replaced before the audio thread last started a block that has since ended are no longer played, but the one
        // it keeps. The count first: a keep in a block it counts is seen.
        const auto finished = blocksFinished.load();
        const auto* const keeps = kept.load();
        const auto* const keepsForReaders = keptForReaders.load();
        replaced.freePassed (finished, [keeps, keepsForReaders] (const std::unique_ptr<T>& old)
                             { return old.get() == keeps || old.get() == keepsForReaders; });
        return replaced.size() == 0;
    }

    // Message thread: what was given last, or nullptr.
    T* get() const noexcept { return given.get(); }

    // Message thread, while the audio thread can't be in a block (it has stopped): frees what was replaced at once, what it
    // kept too.
    void freeReplaced()
    {
        kept.store (nullptr);
        keptForReaders.store (nullptr);
        replaced.freeAll();
    }

    // Audio thread: what other threads the audio thread hands it to may still read, past the blocks that play it (the
    // engine's workers, which play tracks ahead: engine/core/RenderAhead.h), kept until it says another, or nothing; said of
    // what a block keeps or kept before (Block::keep()), which is not freed meanwhile. Real-time safe.
    void keepForReaders (const T* read) noexcept { keptForReaders.store (read); }

    // The audio thread's hold on what it plays in a block: what was given last as the block starts, until the block ends
    // (as it goes out of scope, however the block ends). Real-time safe.
    class Block
    {
    public:
        explicit Block (Handover& h) noexcept
            : handover (h),
              taken (h.playing.load())
        {
        }
        ~Block() { handover.blocksFinished.fetch_add (1); }

        T* get() const noexcept { return taken; }

        // What the audio thread plays in this block: what it took, or what it kept from before (it may be replaced since,
        // and is then freed only once a later block keeps something else). Said in each block, before anything of it is
        // used, of what is still there: what this block took, or what was kept in the block before.
        void keep (const T* played) const noexcept { handover.kept.store (played); }

    private:
        Handover& handover;
        T* const taken;

        Block (const Block&) = delete;
        Block& operator= (const Block&) = delete;
    };

private:
    // Sequentially consistent, so that the message thread's count after it gave something new can't be taken before it.
    std::atomic<T*> playing { nullptr };
    std::atomic<const T*> kept { nullptr };           // what the audio thread said it plays, in its latest block
    std::atomic<const T*> keptForReaders { nullptr }; // what it said other threads may still read
    std::atomic<std::uint64_t> blocksFinished { 0 };
    static_assert (std::atomic<std::uint64_t>::is_always_lock_free);

    std::unique_ptr<T> given;
    devices::Retiring<std::unique_ptr<T>> replaced; // each until no block can still hold it

    Handover (const Handover&) = delete;
    Handover& operator= (const Handover&) = delete;
};
} // namespace phazite::engine
