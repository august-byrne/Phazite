// SPDX-License-Identifier: AGPL-3.0-or-later
// What the engine's workers need to play tracks ahead of the audio device (render-ahead: Engine.h), and how the audio
// thread hands it to them without waiting for them: the song's future as the audio thread predicts it (Prediction), a
// value one thread writes and others read whole (Published), and who reads what the audio thread hands them (AheadReaders),
// so that a plan, or an audio file's chunk, is let go of only once no ahead block can still be reading it.
#pragma once

#include "PlanSwitch.h"
#include "devices/core/AudioThreads.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace phazite::engine
{
struct Plan;

// The song's future as the audio thread predicts it, from a clock of the engine on: what process() would play if nothing
// were asked meanwhile. Numbered: the audio thread raises the number wherever what it plays leaves the prediction (a jump,
// a start, the loop or the tempo changed over what is made), and sound made under an older number is not heard
// from there; a track whose own paths a plan switch fades or lines up anew starts again alone (AheadSound::startAgain()).
struct Prediction
{
    std::uint32_t number = 0;
    const Plan* plan = nullptr; // the plan the audio thread plays, alive while the workers are let in (AheadReaders)
    bool playing = false;       // the song plays on from here, and tracks may be played ahead
    bool isRendering = false;   // the blocks wait for what they play, as a render's (Engine::setPlayingAsRender())
    double sampleRate = 44100.0;

    // At the engine's clock (clock), the song is at a sample (sample, before the loop's end while it loops); and goes
    // round the loop from its end to its start. Where the song has a loop, the audio clips are cut at its end over so many
    // samples (Engine::playStrips()).
    std::int64_t clock = 0, sample = 0;
    std::int64_t loopStart = 0, loopEnd = 0; // loopEnd above loopStart while it loops
    bool cuts = false;
    std::int64_t cutEnd = 0;
    int cutLength = 0;

    PlanSwitch::Leaving leaving {}; // the paths that leave (PlanSwitch.h), which fade out in what is made meanwhile

    bool loops() const noexcept { return loopEnd > loopStart; }

    // Where the song is at a clock at or after its own, and whether it went round the loop just there.
    std::int64_t getSampleAt (std::int64_t at, bool& wentRound) const noexcept
    {
        const auto unwrapped = sample + (at - clock);
        wentRound = false;

        if (loops() && unwrapped >= loopEnd)
        {
            const auto into = (unwrapped - loopEnd) % (loopEnd - loopStart);
            wentRound = into == 0;
            return loopStart + into;
        }

        return unwrapped;
    }
};

// A value that one thread writes and any thread reads whole, neither waiting for the other: a reader that finds it written
// meanwhile reads it again (a sequence lock, over atomic words). One writer at a time.
template <typename T>
class Published
{
public:
    static_assert (std::is_trivially_copyable_v<T>);

    void write (const T& value) noexcept
    {
        std::array<std::uint64_t, numWords> words {};
        std::memcpy (words.data(), &value, sizeof (T));
        const auto count = sequence.load (std::memory_order_relaxed);
        sequence.store (count + 1, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);

        for (size_t i = 0; i < numWords; ++i)
            stored[i].store (words[i], std::memory_order_relaxed);

        sequence.store (count + 2); // sequentially consistent, as the readers' rounds are (AheadReaders)
    }

    T read() const noexcept
    {
        std::array<std::uint64_t, numWords> words {};

        for (;;)
        {
            const auto before = sequence.load();

            if ((before & 1) == 0)
            {
                for (size_t i = 0; i < numWords; ++i)
                    words[i] = stored[i].load (std::memory_order_relaxed);

                std::atomic_thread_fence (std::memory_order_acquire);

                if (sequence.load (std::memory_order_relaxed) == before)
                    break;
            }

            devices::pauseInSpin();
        }

        // T is trivially copyable (asserted above); GCC's class-memaccess names a type with default member initialisers
        // non-trivial all the same, and the cast to void* says the copy is meant.
        T value;
        std::memcpy (static_cast<void*> (&value), words.data(), sizeof (T));
        return value;
    }

private:
    static constexpr size_t numWords = (sizeof (T) + sizeof (std::uint64_t) - 1) / sizeof (std::uint64_t);
    std::atomic<std::uint32_t> sequence { 0 };
    std::array<std::atomic<std::uint64_t>, numWords> stored {};
};

// Who reads what the audio thread hands the workers for their ahead blocks: each reader enters before it reads anything
// handed (the prediction, the plan it names, an audio file's chunks) and leaves after its ahead block. The audio thread
// moves the count of entries on from one round to the next once everyone who entered the round before has left, without
// waiting (tryMoveOn()); after two moves on, everyone inside before the first has left (drain(), which waits for them: an
// ahead block at most, on the message thread; the audio thread waits for none). So what is let go of at one move, and
// freed two later, no ahead block reads.
class AheadReaders
{
public:
    // A reader: enters (its ticket the round it entered), unless a move on came meanwhile; and leaves.
    bool enter (std::uint32_t& ticket) noexcept
    {
        ticket = round.load();
        inside[ticket & 1].fetch_add (1);

        if (round.load() == ticket)
            return true;

        inside[ticket & 1].fetch_sub (1);
        return false;
    }

    void leave (std::uint32_t ticket) noexcept { inside[ticket & 1].fetch_sub (1, std::memory_order_release); }

    // Any thread: the next round, if everyone who entered the round before this one has left; whether it moved on.
    bool tryMoveOn() noexcept
    {
        auto now = round.load();

        if (inside[(now + 1) & 1].load() != 0)
            return false;

        return round.compare_exchange_strong (now, now + 1);
    }

    // Any thread: until everyone inside now has left (two moves on, whoever makes them).
    void drain() noexcept
    {
        const auto from = round.load();

        while (round.load() - from < 2)
            if (! tryMoveOn())
                devices::pauseInSpin();
    }

    std::uint32_t getRound() const noexcept { return round.load(); }

private:
    std::atomic<std::uint32_t> round { 0 };
    std::array<std::atomic<int>, 2> inside {};
};
} // namespace phazite::engine
