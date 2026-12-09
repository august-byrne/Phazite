// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AheadSound.h"
#include "devices/core/AudioThreads.h"

#include <algorithm>
#include <cmath>

namespace phazite::engine
{
namespace
{
    // At 44.1 and 48 kHz, about 10 and 40 ms. An ahead block is what a worker makes of one track at a time, in pieces as
    // long as the audio device's longest block, before it chooses again the track furthest behind; it stops between pieces
    // for a block's tasks. Measured on the song of 100 tracks played as an audio device asks for its blocks of 128 and 512
    // samples on four and eight threads (2026-12-09): ahead blocks of 256 and 512 samples took the audio device's blocks
    // alike (at 128 samples on four threads 5 % of the block's length on average, the most 46 to 65 %, against 57 % and 103
    // to 128 % without render-ahead), 1024 more (99th percentile 20 to 32 % against 10 to 20 %); leads of 1024, 2048 and
    // 4096 samples alike; measured again with pieces as long as the device's block of 128, 4 % on average and 54 to 62 % at
    // most. The lead keeps twice the 20 ms that measured enough, for a block that runs long.
    constexpr int blockAt48k = 512, leadAt48k = 2048;

    int getScale (double sampleRate) noexcept
    {
        return std::max (1, (int) std::lround (sampleRate / 48000.0));
    }
} // namespace

int AheadSound::getBlockSize (double sampleRate) noexcept
{
    return blockAt48k * getScale (sampleRate);
}

int AheadSound::getLead (double sampleRate) noexcept
{
    return leadAt48k * getScale (sampleRate);
}

void AheadSound::prepare (double sampleRate, int maximumBlockSize)
{
    jassert (getCapacity() == 0); // a ring another thread may read is never made anew: once, or after it was retired
    const auto room = getRoom (sampleRate, maximumBlockSize);
    ring.setSize (2, room);
    ring.clear();
    channels = { ring.getWritePointer (0), ring.getWritePointer (1) };
    retired.store (false, std::memory_order_relaxed);
    capacity.store (room, std::memory_order_release);
}

void AheadSound::retire() noexcept
{
    capacity.store (0, std::memory_order_release);
    retired.store (true, std::memory_order_release);
}

void AheadSound::drop()
{
    jassert (! isPrepared());
    ring = juce::AudioBuffer<float>();
    channels = {};
    retired.store (false, std::memory_order_relaxed);
}

void AheadSound::claimForBlock() noexcept
{
    // Asked for, so that a worker that holds it lets go after its piece and none takes it meanwhile.
    piecesWanted.store (0, std::memory_order_relaxed);
    wanted.store (true, std::memory_order_release);

    if (! tryClaim (Claim::block))
    {
        claimWaits.fetch_add (1, std::memory_order_relaxed);
        devices::spinUntil ([this] { return tryClaim (Claim::block); });
        mostPiecesWaited.store (std::max (mostPiecesWaited.load (std::memory_order_relaxed), piecesWanted.load (std::memory_order_relaxed)),
                                std::memory_order_relaxed);
    }

    wanted.store (false, std::memory_order_relaxed);
}

void AheadSound::write (const float* const* sides, int numSamples) noexcept
{
    const auto room = getCapacity();
    const auto from = madeTo.load (std::memory_order_relaxed);
    jassert (numSamples <= room);

    for (int done = 0; done < numSamples;)
    {
        const auto at = (int) ((from + done) % room);
        const auto part = std::min (numSamples - done, room - at);

        for (size_t channel = 0; channel < channels.size(); ++channel)
            juce::FloatVectorOperations::copy (channels[channel] + at, sides[channel] + done, part);

        done += part;
    }

    madeTo.store (from + numSamples, std::memory_order_release);
}

void AheadSound::setMadeTo (std::int64_t clock, std::uint32_t number) noexcept
{
    madeUnder.store (number, std::memory_order_relaxed);
    madeTo.store (clock, std::memory_order_release);
}

void AheadSound::read (std::int64_t clock, float* const* into, int numSamples) const noexcept
{
    const auto room = getCapacity();
    for (int done = 0; done < numSamples;)
    {
        const auto at = (int) ((clock + done) % room);
        const auto part = std::min (numSamples - done, room - at);

        for (size_t channel = 0; channel < channels.size(); ++channel)
            juce::FloatVectorOperations::copy (into[channel] + done, channels[channel] + at, part);

        done += part;
    }
}
} // namespace phazite::engine
