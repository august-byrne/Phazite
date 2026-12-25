// SPDX-License-Identifier: AGPL-3.0-or-later
// An audio file as Phazite's engine plays it: its samples read in chunks by a reading thread (FileReader.h), each
// handed to the audio thread through an atomic pointer once read, so that the audio thread never waits for the disk; a
// chunk not read yet plays as silence, and a render waits for it. A short file is read whole and kept; a longer one is
// read ahead of everywhere it plays (two clips can play it at once, in two places) and of where the engine says it will
// play next (where playback will start, a loop's start), with the start of each clip that plays it kept, and what it
// played long ago let go of. What reads the file (its format) is the player's, behind SampleReader. A recording an
// instrument plays is read the same way, in a shape of its own (Shape: RecordingFile.h).
#pragma once

#include "devices/core/Retiring.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

namespace phazite::engine
{
// Reads a file's samples, on the reading thread or a render's (never the audio thread).
class SampleReader
{
public:
    virtual ~SampleReader() = default;
    virtual int getNumChannels() const = 0;
    virtual double getSampleRate() const = 0;
    virtual std::int64_t getLength() const = 0;

    // Reads samples as floats, from a sample of the file, into a buffer of the file's channels; false if it can't.
    virtual bool read (juce::AudioBuffer<float>&, std::int64_t start, int numSamples) = 0;

    // Whether a place read again gives the same samples, to the last bit, wherever the reads before it were (a format
    // that seeks to the sample: WAV, AIFF, FLAC, Ogg Vorbis; not one whose decoder starts again from a frame before, as
    // MP3's): what a render may let go of and read again (AudioFile::letGoOfUnread()). Not unless a reader says so.
    virtual bool readsAgainTheSame() const { return false; }
};

// How a file is read: in chunks of so many samples; live, a file no longer than shortSeconds read whole and kept; read so
// far ahead of where it plays. A clip's file as the defaults say. A recording an instrument's voices read
// (RecordingFile.h) is readByVoices: it plays only where voices say they read it (beginReading(), endReading()), so that
// while none does, nothing is read ahead and all but what is kept is let go of; it is never read whole; the blocks it
// counts are given once it plays live (playLive()); and a part of it that can't be read isn't silence but the end of what
// is read of it (isFailed()). Outside AudioFile, so that its defaults are known where AudioFile's constructor takes it.
struct AudioFileShape
{
    int chunkSamples = 1 << 15; // about 0.7 s at 48 kHz
    double shortSeconds = 30.0; // a file no longer is read whole and kept
    double aheadSeconds = 10.0;
    bool readByVoices = false;
};

class AudioFile
{
public:
    using Shape = AudioFileShape;
    static constexpr int chunkSamples = Shape {}.chunkSamples;
    static constexpr double shortSeconds = Shape {}.shortSeconds;

    // Plays the file a reader reads. Blocks counts the blocks of the engine that plays it, after which a chunk let go of is
    // freed (nullptr for a render's, which lets go of what it holds only when told: letGoOfUnread()).
    AudioFile (std::unique_ptr<SampleReader>, const std::atomic<std::uint64_t>* blocks, Shape = {});
    ~AudioFile();

    int getChunkSamples() const noexcept { return chunkSize; }

    // Message thread, once, before the reading thread or the audio thread is given it: a file made readByVoices without a
    // count of blocks (as a load makes an instrument's) plays live from now on, the engine's blocks counted.
    void playLive (const std::atomic<std::uint64_t>& blocks);

    int getNumChannels() const noexcept { return numChannels; }
    double getSampleRate() const noexcept { return sampleRate; }
    std::int64_t getLength() const noexcept { return length; }

    // A number no other file made in this run has had, nor will: what it is, where its address could be another's later
    // (a clip's render made again, at the same address as the one let go of).
    std::uint64_t getSerial() const noexcept { return serial; }

    // What it was opened as, as whoever opened it names it (the song's player: the file's path and what was known of it
    // then), for the tests' comparisons of plans (tests/PlanCheck.h). Message thread, before a plan plays it.
    void setOrigin (juce::String text) { origin = std::move (text); }
    const juce::String& getOrigin() const noexcept { return origin; }

    // Audio thread: the samples of a channel from a sample on, as far as their chunk goes (at most numSamples, which it
    // sets to how many there are), or nullptr if the chunk isn't read yet. Says where it plays, for what is read ahead.
    const float* getSamples (int channel, std::int64_t start, int& numSamples) noexcept;

    // Any thread: whether the chunk a sample is in is read now, without saying that the file plays there.
    bool isRead (std::int64_t sample) const noexcept
    {
        return sample >= 0 && sample < length && chunks[(size_t) (sample / chunkSize)].load (std::memory_order_acquire) != nullptr;
    }

    // Audio thread: a sample it will play from next though it doesn't play there now (where playback will start, the
    // start of a loop that plays further on): read ahead of as where it plays is, for as long as it is said in each block.
    void expect (std::int64_t sample) noexcept;

    // Audio thread, for a file readByVoices: a voice begins to read it from a sample on (where it plays from now), and one
    // that did has ended; counted across every thread. And a sample it wants read before the rest of what it reads ahead,
    // unless another is wanted first already (where a voice that began will read once past what is kept): the reading
    // thread's to read when it next looks, woken by no one.
    void beginReading (std::int64_t sample) noexcept;
    void endReading() noexcept;
    void ask (std::int64_t sample) noexcept;

    // Any thread: whether a read of the file failed (a file readByVoices: what failed isn't read again, and plays nothing).
    bool isFailed() const noexcept { return failed.load (std::memory_order_acquire); }

    // Any thread, for a file readByVoices: how many voices read it now.
    int countReaders() const noexcept { return readers.load (std::memory_order_acquire); }

    // Message thread: a sample it plays from at once, though nothing has read it there yet (where a jump lands): read
    // before anything else of this file or another (known bug 36), its reading thread woken for it. The audio thread asks
    // for a chunk so itself as it finds it not read, without waking anyone (which it mustn't).
    void want (std::int64_t sample);

    // Message thread: what wakes its reading thread (FileReader.h), which want() signals.
    void setWake (std::shared_ptr<juce::WaitableEvent> event) { wake = std::move (event); }

    // Message thread (or a load's, before anything plays it): a sample to keep read whatever plays, as a clip's start in the
    // file is, and an instrument's start of each recording.
    void keep (std::int64_t sample);

    // The reading thread: reads the chunk wanted first, if it isn't read yet; whether it read it.
    bool readWanted();

    // The reading thread: reads the next chunk wanted (the one asked for first), and lets go of those long played; whether
    // there was one to read.
    bool readNext();

    // A render's thread: reads every chunk of a range now, if not read yet.
    void readNow (std::int64_t start, std::int64_t numSamples);

    // A render's thread, for a render's file (made without a count of blocks), between two of its parts, while nothing plays
    // it: lets go of the chunks not read since it last did, at once (no audio thread can be reading them), and keeps those
    // that were. One read again later comes from the disk again. Only a longer file's (a short one is kept whole, as live)
    // whose reader gives the same samples for a place read again (SampleReader::readsAgainTheSame()), so that what a render
    // plays is what it played while it kept everything; nothing for another, nor for a file the engine's blocks count,
    // which its reading thread lets go of (readNext()).
    void letGoOfUnread();

    // Any thread: how many of its chunks are read and held now, and their samples' bytes (as floats), each looked at (for the
    // tests).
    int countChunksHeld() const noexcept;
    std::int64_t countBytesHeld() const noexcept;

    // Any thread, for a file readByVoices: the bytes of the chunks it holds now past those kept, counted as each is read and
    // let go of (no chunk looked at). Before anything reads it: a total of those bytes across files (an instrument's) that it
    // adds to as well, or nullptr.
    std::int64_t getBytesUnkept() const noexcept { return bytesUnkept.load (std::memory_order_relaxed); }
    void countUnkeptInto (std::atomic<std::int64_t>* total) noexcept { unkeptTotal = total; }

    // How many chunks let go of wait to be freed until no block of the engine can be reading them (for the tests).
    std::size_t countRetiring();

    // Any thread: the bytes of a chunk, by its place, whether held or not.
    std::int64_t getChunkBytes (int index) const noexcept;

private:
    juce::String origin; // setOrigin()'s
    struct Chunk
    {
        juce::AudioBuffer<float> samples;
    };

    std::unique_ptr<SampleReader> reader;
    std::atomic<const std::atomic<std::uint64_t>*> blocks; // set once (the constructor, or playLive())
    const std::uint64_t serial;
    static inline std::atomic<std::uint64_t> filesMade { 0 };
    const Shape shape;
    const int chunkSize;
    int numChannels = 0;
    double sampleRate = 44100.0;
    std::int64_t length = 0;
    int numChunks = 0;
    bool whole = true;
    bool rendersLetGo = false; // a render's file that letGoOfUnread() lets go of

    // A file readByVoices': how many voices read it now; whether a read failed; and the chunks read and held past those kept
    // (under the mutex), so that while no voice reads and none is held the reading thread looks no further, with their bytes
    // (written under the mutex, read anywhere) and the total they are added to.
    std::atomic<int> readers { 0 };
    std::atomic<bool> failed { false };
    int heldUnkept = 0;
    std::atomic<std::int64_t> bytesUnkept { 0 };
    std::atomic<std::int64_t>* unkeptTotal = nullptr;
    void heldUnkeptChanged (int index, int by); // under the mutex
    static_assert (std::atomic<std::int64_t>::is_always_lock_free);

    std::uint64_t countBlocks() const noexcept
    {
        const auto* counted = blocks.load (std::memory_order_acquire);
        return counted != nullptr ? counted->load (std::memory_order_relaxed) : 0;
    }

    std::unique_ptr<std::atomic<const Chunk*>[]> chunks; // what the audio thread reads
    std::vector<std::unique_ptr<Chunk>> read;            // each chunk read, owned here

    // When the audio thread read each chunk last: the engine's block count then, plus one (0 for never). Those it read in
    // its last few blocks are where the file plays now, one place for each clip that plays it.
    std::unique_ptr<std::atomic<std::uint64_t>[]> playedIn;

    // The chunk asked for first (want()), or -1; and what wakes the reading thread for it.
    std::atomic<int> wanted { -1 };
    std::shared_ptr<juce::WaitableEvent> wake;

    // What reads the file and what it has read (read, the chunks, letGo, playingAt): the reading thread's and a render's,
    // one at a time, held across a read from the disk. The message thread never takes it, so that a new plan never waits
    // for the disk (known bug 85: keep() took it, and waited for the read under way, 25 ms at a cold read of 20 ms and as
    // long as 1.2 s while one read followed another). What the message thread keeps (kept) has a lock of its own, held for
    // as long as it takes to add to it or to look at it; never the audio thread either.
    std::mutex mutex;
    std::mutex keptMutex;
    std::set<int> kept;
    devices::Retiring<std::unique_ptr<Chunk>> letGo; // each until no block of the engine can still be reading it
    std::vector<int> playingAt;                      // the reading thread's: where it plays now

    bool readChunk (int index); // under the mutex
    bool readWantedChunk();     // under the mutex
    void findWherePlaying();    // into playingAt, under the mutex
    bool isKept (int index);    // under the mutex: takes keptMutex
};
} // namespace phazite::engine
