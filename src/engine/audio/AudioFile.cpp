// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AudioFile.h"
#include "devices/core/Processor.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace phazite::engine
{
namespace
{
    constexpr int behindChunks = 2;           // of a longer file, kept behind where it plays
    constexpr std::uint64_t recentBlocks = 8; // a chunk read in so many of the last blocks it was read in is where it plays
} // namespace

AudioFile::AudioFile (std::unique_ptr<SampleReader> r, const std::atomic<std::uint64_t>* engineBlocks, Shape fileShape)
    : reader (std::move (r)),
      blocks (engineBlocks),
      serial (filesMade.fetch_add (1, std::memory_order_relaxed) + 1),
      shape (fileShape),
      chunkSize (std::max (1, fileShape.chunkSamples))
{
    numChannels = std::max (1, reader->getNumChannels());
    sampleRate = reader->getSampleRate() > 0.0 ? reader->getSampleRate() : 44100.0;
    length = std::max<std::int64_t> (0, reader->getLength());
    numChunks = (int) ((length + chunkSize - 1) / chunkSize);
    const auto isShort = (double) length <= shape.shortSeconds * sampleRate;
    whole = (engineBlocks == nullptr && ! shape.readByVoices) || isShort;
    rendersLetGo = engineBlocks == nullptr && ! isShort && reader->readsAgainTheSame();
    chunks = std::make_unique<std::atomic<const Chunk*>[]> ((size_t) std::max (1, numChunks));
    playedIn = std::make_unique<std::atomic<std::uint64_t>[]> ((size_t) std::max (1, numChunks));

    for (int i = 0; i < numChunks; ++i)
    {
        chunks[(size_t) i].store (nullptr, std::memory_order_relaxed);
        playedIn[(size_t) i].store (0, std::memory_order_relaxed);
    }

    read.resize ((size_t) numChunks);
    playingAt.reserve (16);
}

AudioFile::~AudioFile()
{
    // What it held past what it kept goes with it, from the total too.
    if (unkeptTotal != nullptr)
        unkeptTotal->fetch_sub (bytesUnkept.load (std::memory_order_relaxed), std::memory_order_relaxed);
}

void AudioFile::playLive (const std::atomic<std::uint64_t>& engineBlocks)
{
    jassert (shape.readByVoices && (blocks.load() == nullptr || blocks.load() == &engineBlocks));
    blocks.store (&engineBlocks, std::memory_order_release);
    rendersLetGo = false;
}

const float* AudioFile::getSamples (int channel, std::int64_t start, int& numSamples) noexcept
{
    if (start < 0 || start >= length)
    {
        numSamples = 0;
        return nullptr;
    }

    const auto index = (int) (start / chunkSize);
    const auto offset = (int) (start - (std::int64_t) index * chunkSize);
    playedIn[(size_t) index].store (countBlocks() + 1, std::memory_order_relaxed);

    // Sequentially consistent, as the reading thread's letting go of a chunk is (readNext()).
    const auto* chunk = chunks[(size_t) index].load (std::memory_order_seq_cst);
    const auto inChunk = (int) std::min<std::int64_t> (chunkSize - offset, length - start);
    numSamples = std::min (numSamples, inChunk);

    // Not read yet: read first, when the reading thread next looks, unless another is asked for first already (a jump's
    // landing, which the message thread asked for while this one still played where it wasn't read).
    if (chunk == nullptr)
    {
        auto none = -1;
        wanted.compare_exchange_strong (none, index, std::memory_order_relaxed);
        return nullptr;
    }

    return chunk->samples.getReadPointer (std::min (channel, numChannels - 1), offset);
}

void AudioFile::expect (std::int64_t sample) noexcept
{
    if (sample >= 0 && sample < length)
        playedIn[(size_t) (sample / chunkSize)].store (countBlocks() + 1, std::memory_order_relaxed);
}

void AudioFile::beginReading (std::int64_t sample) noexcept
{
    readers.fetch_add (1, std::memory_order_acq_rel);
    expect (sample);
}

void AudioFile::endReading() noexcept
{
    readers.fetch_sub (1, std::memory_order_acq_rel);
}

void AudioFile::ask (std::int64_t sample) noexcept
{
    if (sample < 0 || sample >= length)
        return;

    auto none = -1;
    wanted.compare_exchange_strong (none, (int) (sample / chunkSize), std::memory_order_relaxed);
}

void AudioFile::want (std::int64_t sample)
{
    if (sample < 0 || sample >= length)
        return;

    // Stamped as where it plays too, so that what follows it is read ahead of next.
    const auto index = (int) (sample / chunkSize);
    playedIn[(size_t) index].store (countBlocks() + 1, std::memory_order_relaxed);
    wanted.store (index, std::memory_order_relaxed);

    if (wake != nullptr)
        wake->signal();
}

bool AudioFile::readWanted()
{
    // Nothing wanted, nothing locked: the reading thread looks at every file after each chunk it reads ahead (an
    // instrument's hundreds of recordings). The index is all that is handed over, so a relaxed load is enough: one asked
    // for just after it is seen at the next look, and readWantedChunk() takes it again under the lock.
    if (wanted.load (std::memory_order_relaxed) < 0)
        return false;

    const std::lock_guard lock (mutex);
    return readWantedChunk();
}

bool AudioFile::readWantedChunk()
{
    const auto index = wanted.exchange (-1, std::memory_order_relaxed);
    return index >= 0 && index < numChunks && read[(size_t) index] == nullptr && ! isFailed() && readChunk (index);
}

void AudioFile::keep (std::int64_t sample)
{
    // Not the reading's lock, which a read from the disk holds.
    const std::lock_guard lock (keptMutex);

    if (sample >= 0 && sample < length)
        kept.insert ((int) (sample / chunkSize));
}

bool AudioFile::isKept (int index)
{
    const std::lock_guard lock (keptMutex);
    return kept.count (index) > 0;
}

bool AudioFile::readChunk (int index)
{
    auto chunk = std::make_unique<Chunk>();
    const auto start = (std::int64_t) index * chunkSize;
    const auto size = (int) std::min<std::int64_t> (chunkSize, length - start);
    chunk->samples.setSize (numChannels, size);

    // A part that can't be read plays as silence rather than stopping what is around it; and so does what isn't sound in a
    // file of floats (NaN, an infinity), sample by sample, which the mix would carry to its master, whose last guard then
    // silences the whole song (devices::soundOf()). A file voices read ends there instead: the voice that reads it fades
    // out (devices/core/SampleSource.h), and nothing of it is read again.
    if (! reader->read (chunk->samples, start, size))
    {
        if (shape.readByVoices)
        {
            failed.store (true, std::memory_order_release);
            return false;
        }

        chunk->samples.clear();
    }

    for (int channel = 0; channel < numChannels; ++channel)
        for (auto& sample : std::span (chunk->samples.getWritePointer (channel), (size_t) size))
            sample = devices::soundOf (sample);

    chunks[(size_t) index].store (chunk.get(), std::memory_order_release);
    read[(size_t) index] = std::move (chunk);

    if (shape.readByVoices && ! isKept (index))
        heldUnkeptChanged (index, 1);

    return true;
}

void AudioFile::heldUnkeptChanged (int index, int by)
{
    heldUnkept += by;
    const auto bytes = by * getChunkBytes (index);
    bytesUnkept.fetch_add (bytes, std::memory_order_relaxed);

    if (unkeptTotal != nullptr)
        unkeptTotal->fetch_add (bytes, std::memory_order_relaxed);
}

bool AudioFile::readNext()
{
    const std::lock_guard lock (mutex);
    const auto* counted = blocks.load (std::memory_order_acquire);

    // What was let go of goes, once the engine has finished a block since.
    if (counted != nullptr)
        letGo.freePassed (counted->load (std::memory_order_seq_cst));

    // A file voices read, while none does and it holds nothing past what is kept, has nothing to do (an instrument's
    // hundreds of recordings, looked at each time the reading thread looks).
    if (shape.readByVoices && readers.load (std::memory_order_acquire) <= 0 && heldUnkept == 0
        && wanted.load (std::memory_order_relaxed) < 0)
        return false;

    // What was asked for first (want()).
    if (readWantedChunk())
        return true;

    // A short file is read whole, from its start.
    if (whole)
    {
        for (int i = 0; i < numChunks; ++i)
            if (read[(size_t) i] == nullptr)
                return readChunk (i);

        return false;
    }

    // A longer one: where each clip that plays it starts, then ahead of everywhere it plays, the nearest first. (The chunk
    // to read found under the kept lock, and read outside it.)
    auto keptUnread = -1;

    {
        const std::lock_guard keptLock (keptMutex);

        for (const auto index : kept)
        {
            if (index < numChunks && read[(size_t) index] == nullptr)
            {
                keptUnread = index;
                break;
            }
        }
    }

    if (keptUnread >= 0 && ! isFailed())
        return readChunk (keptUnread);

    findWherePlaying();
    const auto ahead = (int) std::ceil (shape.aheadSeconds * sampleRate / chunkSize);

    if (! isFailed())
        for (int distance = 0; distance < ahead; ++distance)
            for (const auto at : playingAt)
                if (const auto i = at + distance; i < numChunks && read[(size_t) i] == nullptr)
                    return readChunk (i);

    // What it played long ago, or is far ahead of, everywhere it plays, it lets go of; freed only once the audio thread can't
    // be reading it. The pointer's store and the count's load are sequentially consistent, as the audio thread's load of the
    // pointer (getSamples()) and the engine's count of its blocks are, so that they don't pass each other: either the audio
    // thread sees the pointer cleared, or this sees the count of the block it read the chunk in. A block that begins after
    // the count read here has moved on can't take the chunk, and the margin of 2 is one more than that needs
    // (devices/core/Retiring.h).
    const auto isNear = [this, ahead] (int i)
    {
        return std::any_of (playingAt.begin(), playingAt.end(),
                            [i, ahead] (int at) { return i >= at - behindChunks && i < at + ahead + 1; });
    };

    for (int i = 0; i < numChunks; ++i)
    {
        if (read[(size_t) i] != nullptr && ! isNear (i) && ! isKept (i))
        {
            chunks[(size_t) i].store (nullptr, std::memory_order_seq_cst);
            letGo.retire (std::move (read[(size_t) i]), counted->load (std::memory_order_seq_cst), 2);

            if (shape.readByVoices)
                heldUnkeptChanged (i, -1);
        }
    }

    return false;
}

void AudioFile::findWherePlaying()
{
    // The chunks the audio thread read in its last few blocks of the file (two clips playing it read in two places), each
    // block counted from the latest it read any in: stopped, where it played last stays where it plays. Before it played
    // anywhere, from the file's start. And where the audio thread said it will play next (expect(): where playback will
    // start, and the loop's start). A file voices read plays nowhere while none does.
    playingAt.clear();

    if (shape.readByVoices && readers.load (std::memory_order_acquire) <= 0)
        return;
    std::uint64_t latest = 0;

    for (int i = 0; i < numChunks; ++i)
        latest = std::max (latest, playedIn[(size_t) i].load (std::memory_order_relaxed));

    for (int i = 0; i < numChunks; ++i)
        if (const auto stamp = playedIn[(size_t) i].load (std::memory_order_relaxed); stamp != 0 && stamp + recentBlocks > latest)
            playingAt.push_back (i);

    if (playingAt.empty())
        playingAt.push_back (0);
}

void AudioFile::readNow (std::int64_t start, std::int64_t numSamples)
{
    const std::lock_guard lock (mutex);
    const auto first = (int) std::clamp<std::int64_t> (start / chunkSize, 0, numChunks);
    const auto last = (int) std::clamp<std::int64_t> ((start + numSamples + chunkSize - 1) / chunkSize, 0, numChunks);

    for (int i = first; i < last && ! isFailed(); ++i)
        if (read[(size_t) i] == nullptr)
            readChunk (i);
}

void AudioFile::letGoOfUnread()
{
    if (! rendersLetGo)
        return;

    // A render's file stamps each chunk it reads as read in block 0 (getSamples(), expect()): those stamped since the last
    // look stay, and the stamps start over.
    const std::lock_guard lock (mutex);

    for (int i = 0; i < numChunks; ++i)
    {
        if (playedIn[(size_t) i].exchange (0, std::memory_order_relaxed) == 0 && read[(size_t) i] != nullptr)
        {
            chunks[(size_t) i].store (nullptr, std::memory_order_release);
            read[(size_t) i] = nullptr;

            if (shape.readByVoices && ! isKept (i))
                heldUnkeptChanged (i, -1);
        }
    }
}

int AudioFile::countChunksHeld() const noexcept
{
    auto held = 0;

    for (int i = 0; i < numChunks; ++i)
        if (chunks[(size_t) i].load (std::memory_order_acquire) != nullptr)
            ++held;

    return held;
}

std::int64_t AudioFile::countBytesHeld() const noexcept
{
    std::int64_t bytes = 0;

    for (int i = 0; i < numChunks; ++i)
        if (chunks[(size_t) i].load (std::memory_order_acquire) != nullptr)
            bytes += getChunkBytes (i);

    return bytes;
}

std::size_t AudioFile::countRetiring()
{
    const std::lock_guard lock (mutex);
    return letGo.size();
}

std::int64_t AudioFile::getChunkBytes (int index) const noexcept
{
    if (index < 0 || index >= numChunks)
        return 0;

    const auto samples = std::min<std::int64_t> (chunkSize, length - (std::int64_t) index * chunkSize);
    return samples * numChannels * (std::int64_t) sizeof (float);
}
} // namespace phazite::engine
