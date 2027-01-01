// SPDX-License-Identifier: AGPL-3.0-or-later
// What the message thread asks of the engine's transport (one thread: the message thread, or a render's), as the state
// last asked, which the audio thread takes as each of its parts with a plan starts, however much was asked meanwhile, and
// which can't overflow (a queue that did froze the playhead and lost a stop: known bug 79 until 2026-11-14). Lock-free.
#pragma once

#include <atomic>
#include <cstdint>
#include <optional>

namespace phazite::engine
{
class TransportRequests
{
public:
    // The message thread's. A play, from a count-in or not; a stop (counted, so that a stop and a start between two parts
    // still start the song afresh); whether the song plays, as last asked.
    void play (bool countIn) noexcept;
    void stop() noexcept;
    bool isPlaying() const noexcept { return playing; }

    // The message thread's: a jump to a beat, and what it is: a locate's; a return's, after a stop, where what plays keeps
    // the place it stopped at; or a start's anew, where the song starts as from a stop, from a count-in if play() asked for
    // one, before it.
    enum class Jump
    {
        locates,
        returns,
        startsAgain
    };

    void askJump (double beat, Jump kind) noexcept;

    // Any thread: how many locates were asked for, and how many the audio thread has taken; whether one asked waits to be
    // taken; the beat asked last, which the playhead shows until it is taken.
    std::uint32_t getLocatesAsked() const noexcept { return (locateCount.load() + 1) / 2; }
    const std::atomic<std::uint32_t>& getLocatesTaken() const noexcept { return locatesTaken; }
    bool isLocateWaiting() const noexcept { return getLocatesAsked() != locatesTaken.load(); }
    double getAskedBeat() const noexcept { return requestedBeat.load(); }

    // The audio thread's, as each part with a plan starts: what was asked. Whether a stop was asked since the last take
    // (or the song was asked to be stopped), and now taken; whether the song is asked to play, from a count-in; and the
    // last locate asked for, if it isn't taken yet, read whole (its beat and what it is), or none if it was being written
    // all the while.
    struct Locate
    {
        double beat = 0.0;
        std::uint32_t count = 0; // of locates asked, when it is taken
        Jump kind = Jump::locates;
    };

    struct Asked
    {
        bool stops = false, plays = false, countIn = false;
        std::optional<Locate> locate;
    };

    Asked take() noexcept;

    // The audio thread's, or the message thread's while no block plays: whether a stop was asked since the last take, taken
    // if it was.
    bool takeStop() noexcept;

    // The audio thread's: a locate taken, by its count.
    void tookLocate (std::uint32_t count) noexcept { locatesTaken.store (count); }

private:
    // Whether the song plays, and from a count-in: playBit and countInBit; and above them how many stops were asked for.
    static constexpr std::uint32_t playBit = 1, countInBit = 2;
    static constexpr int stopsShift = 2;
    std::atomic<std::uint32_t> asked { 0 };
    bool playing = false;         // the message thread's: as last asked
    std::uint32_t stopsAsked = 0; // the message thread's
    std::uint32_t stopsTaken = 0; // the audio thread's
    bool isStopAsked (std::uint32_t state) const noexcept;

    // The last locate asked for and what it was. Written by one thread at a time as a sequence lock: its count
    // goes up once before the two are written and once after, odd meanwhile; a locate is asked for each two, and the audio
    // thread takes them only when the count was the same, and even, on both sides of them.
    std::atomic<double> requestedBeat { 0.0 };
    std::atomic<Jump> requestedKind { Jump::locates };
    std::atomic<std::uint32_t> locateCount { 0 }, locatesTaken { 0 };
    static_assert (std::atomic<double>::is_always_lock_free && std::atomic<Jump>::is_always_lock_free);
};
} // namespace phazite::engine
