// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's sound after its devices, made ahead of the audio device by the engine's workers (render-ahead: Engine.h), kept
// by the engine's clock, the samples played since the engine started: a ring of it, stereo, holding what is made from
// where the audio device's next block plays on; the clock it is made up to and the number of the engine's prediction of
// the song's future it was made under; and a claim, so that one thread at a time plays the track's devices, a worker
// making its sound ahead or the audio device's block. Lock-free: the claim's holder writes the ring and then moves the
// clock on (release), and a reader reads as far as the clock (acquire); a writer makes no further ahead than the ring's
// room past where the audio device reads, so that it never writes over what is still to be read. Kept with the strip's
// state from plan to plan.
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

namespace phazite::engine
{
class AheadSound
{
public:
    // An ahead block, the most a worker makes at once, and the lead, how far ahead of the audio device a track's sound is
    // kept, at a rate: their sizes at 44.1 and 48 kHz are in AheadSound.cpp, with what chose them, scaled with the rate
    // (twice as many at 88.2 and 96 kHz).
    static int getBlockSize (double sampleRate) noexcept;
    static int getLead (double sampleRate) noexcept;

    // Message thread, before a plan in which it plays ahead points at it: room for the lead, two ahead blocks and the
    // longest block the audio device plays at once. Nothing reads or writes the ring before it holds something. Once, or
    // again after it was retired.
    void prepare (double sampleRate, int maximumBlockSize);
    bool isPrepared() const noexcept { return getCapacity() > 0; }
    int getCapacity() const noexcept { return capacity.load (std::memory_order_acquire); }

    // The audio device's block, holding the claim, once render-ahead is off and nothing made is still to be heard: no
    // thread reads or writes the ring from then on (isPrepared(), which a worker looks at again once it holds the claim,
    // is false), and the message thread lets go of it (drop(), as the next plan is given or the engine prepared), so that
    // off costs the same whether it was on before or not; a track that plays ahead again has it prepared anew.
    void retire() noexcept;
    bool isRetired() const noexcept { return retired.load (std::memory_order_acquire); }
    void drop();

    // For tests: the samples its ring holds room for, made or not.
    int getRingSamples() const noexcept { return ring.getNumSamples(); }

    // The room a ring prepared so has, in samples.
    static int getRoom (double sampleRate, int maximumBlockSize) noexcept
    {
        return getLead (sampleRate) + 2 * getBlockSize (sampleRate) + std::max (1, maximumBlockSize);
    }

    // Who plays the track's devices now: nobody, a worker making its sound ahead, or the audio device's block (whichever
    // thread of it plays the strip, holding it across its tasks).
    enum class Claim : int
    {
        none,
        worker,
        block
    };

    // Any thread: takes the claim if nobody holds it; or, the audio device's block, takes it once a worker's piece of an
    // ahead block has ended (spun for, as a strip spins for what it takes in): a worker asked for it (isWanted()) plays no
    // further piece, each as long as the audio device's longest block at most, so that the wait is no longer than the
    // track's devices take to play such a block, and a plug-in in a helper that hangs is waited for no longer than its
    // deadline for one; and lets go of it.
    bool tryClaim (Claim who) noexcept
    {
        auto none = (int) Claim::none;
        return claim.compare_exchange_strong (none, (int) who, std::memory_order_acquire, std::memory_order_relaxed);
    }

    void claimForBlock() noexcept;
    void release() noexcept { claim.store ((int) Claim::none, std::memory_order_release); }
    Claim getClaim() const noexcept { return (Claim) claim.load (std::memory_order_relaxed); }
    bool isWanted() const noexcept { return wanted.load (std::memory_order_acquire); }

    // A worker that held the claim: a piece played while the audio device's block wanted it (one at most, as it plays no
    // further piece then). And for tests, the blocks that found a worker holding it, and the most pieces any waited for.
    void countPieceWanted() noexcept { piecesWanted.fetch_add (1, std::memory_order_relaxed); }
    int getClaimWaits() const noexcept { return claimWaits.load (std::memory_order_relaxed); }
    int getMostPiecesWaited() const noexcept { return mostPiecesWaited.load (std::memory_order_relaxed); }

    // The audio thread: its sound made ahead is played again from where the audio device's next block of it starts (a plan
    // switch that fades its own paths out or lines them up anew: Engine::process()), which no worker plays on meanwhile;
    // and the claim's holder, whether it was asked for, which it then no longer is.
    void startAgain() noexcept { mustStartAgain.store (true, std::memory_order_release); }
    bool isToStartAgain() const noexcept { return mustStartAgain.load (std::memory_order_acquire); }
    bool takeStartAgain() noexcept { return mustStartAgain.exchange (false, std::memory_order_acq_rel); }

    // Any thread: the engine's clock its sound is made up to, and the number of the prediction it was made under.
    std::int64_t getMadeTo() const noexcept { return madeTo.load (std::memory_order_acquire); }
    std::uint32_t getMadeUnder() const noexcept { return madeUnder.load (std::memory_order_acquire); }

    // The claim's holder: its devices played on from where its sound is made up to, so many samples, kept in the ring (two
    // channels); or played (or started again) to a clock under a number without keeping it, as the audio device's block
    // plays them itself.
    void write (const float* const* sides, int numSamples) noexcept;
    void setMadeTo (std::int64_t clock, std::uint32_t number) noexcept;

    // Any thread that read the clock as made past what it reads (after the clock's load: acquire): so many samples from a
    // clock, copied into two channels.
    void read (std::int64_t clock, float* const* into, int numSamples) const noexcept;

    // How it last played its devices, the claim's holder's: whether the song played, whether it was ahead of the audio
    // device, and the song's sample after the last it played (where its sound made ahead ends, after a stop).
    struct Played
    {
        bool playing = false, ahead = false;
        std::int64_t songSample = 0;
    } played;

    // Its audio clips' own fade out after a stop that its sound made ahead played past (the claim's holder's): from where
    // they play next to the sample they are silent from.
    struct StopFade
    {
        std::int64_t sample = 0, end = 0;
    } stopFade;

private:
    juce::AudioBuffer<float> ring;
    std::array<float*, 2> channels {}; // its two, as it was made
    std::atomic<int> capacity { 0 };   // set last as it is prepared (release), by any thread that plays it read first
    std::atomic<std::int64_t> madeTo { 0 };
    std::atomic<std::uint32_t> madeUnder { 0 };
    std::atomic<int> claim { (int) Claim::none };
    std::atomic<bool> wanted { false }, mustStartAgain { false }, retired { false };
    std::atomic<int> piecesWanted { 0 }, claimWaits { 0 }, mostPiecesWaited { 0 };
    static_assert (std::atomic<std::int64_t>::is_always_lock_free);
};
} // namespace phazite::engine
