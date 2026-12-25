// SPDX-License-Identifier: AGPL-3.0-or-later
// A recording an instrument plays (devices/core/SampleSource.h), read from its file as it plays: the start of what each of
// its regions plays (its head) read as the instrument loads and kept for as long as it lives, so that a note sounds at
// once; the rest read by the engine's reading thread (FileReader.h) in chunks ahead of each voice that plays it, handed to
// the audio thread through atomic pointers and let go of by the engine's count of blocks, as an audio clip's file is: an
// AudioFile (AudioFile.h) of the readByVoices shape. Its file is open only while it reads (OpenFiles, below).
//
// What it gives the audio thread. Where the chunk a voice asks for is at hand, its samples to the chunk's end; where it
// isn't (the disk was late), nothing: the voice fades out and ends, and the instrument's count of late reads goes up
// (Counts). A voice that begins says where (beginReading()), and the chunk past the head it began in is wanted before
// anything else the reading thread reads ahead; every read says where the voice plays now, and the reading thread reads
// aheadSeconds of the recording ahead of each such place, nearest first; a voice that loops says so each block (expect()),
// and the loop's start and the stretch before its end are read ahead of too, on past its end, as SampleSource.h asks. Once no
// voice reads it (endReading()), all but its heads is let go of, freed once no block can be reading it.
//
// The head's length. A voice must not reach the end of its head before the reading thread has the chunk after it. The
// time that takes, at worst, on a slow disk:
//     the reading thread's wake-up: it looks every 20 ms while it has nothing to read; or, while it reads, the
//     one read under way, after which it reads what is wanted first (FileReader.cpp): at most               20 ms
//   + the chunks the voices that start in one block want, read one after the other ahead of everything else:
//     a chord of 10 keys of two layers each, 20 recordings, each a seek on a spinning disk (about 10 ms),
//     opening the file again if it was closed (about 2 ms), the FLAC decoder's seek to the sample through its
//     seek table and its decoding of 8,192 samples of 24-bit stereo (about 1 ms each): 15 ms x 20             300 ms
//   = 320 ms, against a head of 400 ms (headSeconds) at the fastest pitch its region plays the recording at:
// the head is headSeconds of the recording at its own rate, times how much faster than its own pitch its region plays it at
// most (getSpeedOf(): the highest key of its range above its root, with its key tracking and tune, and 3.5 semitones of the
// sampler's own: Fine at its end, the bend range as a sampler is made, and the LFO's semitone; at most 4 times), rounded up to
// whole chunks. A Transpose up, or a wider bend range, takes from the room that is left; on a solid-state disk (well under a
// millisecond a chunk) the same sum is about 80 ms, five times inside the head. At 48 kHz, a region played at most 3
// semitones above its root keeps 4 chunks (32,768 samples, 256 KB in stereo) from where it starts.
//
// Who owns what. The instrument (devices/sampler/SamplerInstrument.h) owns its recordings, and is held by the loads that
// made it (player/devices/internal/SamplerInstruments.h), by the samplers that play it, which let go of it once no block can
// be reading it, and by a render's player. A recording owns its AudioFile, which owns its reader (OpenFiles::Reader), which
// holds the open files' bound (OpenFiles) and how to open its file. The engine's reading thread (the playback host's
// FileReader) holds a recording's AudioFile only weakly: it reads it while the recording lives, and what it holds while it
// reads it lets go of on its own thread; it never holds an instrument. A recording is given the reading thread and the
// engine's count of blocks by a live player of the song, once (playLive()); the engine context outlives every project, so a
// recording outlives neither while anything plays it, and once they have gone nothing reads it. A render plays copies of
// its recordings of its own (makeForRender()), which read what they lack on the render's threads as they play, and let go of
// what they no longer read between two of its parts (letGoOfUnread()): a render waits for every read and plays no late one.
#pragma once

#include "AudioFile.h"
#include "devices/core/SampleSource.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <vector>

namespace phazite::engine
{
class FileReader;
class OpenFiles;

class RecordingFile final : public devices::SampleSource
{
public:
    static constexpr int chunkSamples = 8192;   // about 0.17 s at 48 kHz
    static constexpr double aheadSeconds = 2.0; // of the recording, read ahead of each place a voice plays it
    static constexpr double headSeconds = 0.4;  // of the recording at its own pitch, kept from each region's start (above)
    static constexpr double ownSemitones = 3.5; // of the sampler's own pitch, which a head allows for (above)
    static constexpr double fastestHeadSpeed = 4.0;

    // How much faster than its recording's own pitch a region may play it, at most (the head's length above): from its root
    // to the end of its keys (lowest to highest) furthest up as its key tracking (cents a key) takes it, with its tune
    // (cents) and ownSemitones; from a quarter to fastestHeadSpeed.
    static double getSpeedOf (int rootKey, int lowestKey, int highestKey, double keyTracking, double tune) noexcept;

    // How many samples of a recording at a rate a head from one place keeps, for a region that plays it at most so fast.
    static std::int64_t getHeadLength (double sampleRate, double speed) noexcept;

    // What every recording of an instrument counts together, on any thread: the voices that ended because what they read next
    // wasn't read yet, the recordings whose files failed as they were read (moved, deleted, cut short, a drive gone), and the
    // bytes they hold now past their heads (getBytesReading(), its copies for a render not counted).
    struct Counts
    {
        std::atomic<std::uint64_t> late { 0 };
        std::atomic<int> failed { 0 };
        std::atomic<std::int64_t> bytesReading { 0 };
    };

    static_assert (std::atomic<std::uint64_t>::is_always_lock_free);

    // How a recording's file is opened again, on the thread that reads it: nullptr if it can't be.
    using Open = std::function<std::unique_ptr<SampleReader>()>;

    // A stretch kept from a place: its first sample and how many.
    struct Head
    {
        std::int64_t start = 0, length = 0;
    };

    // A recording read from the file a reader has open now, which reads its heads now, in chunks, and is then closed: its file
    // is opened again when it reads afterwards (reopen), within the open files' bound. Its reader must give the same samples
    // for a place read again (SampleReader::readsAgainTheSame()). Nullptr, refused, where stopped (asked between two chunks) or
    // a head couldn't be read. Not on the audio thread.
    static std::shared_ptr<RecordingFile> make (std::unique_ptr<SampleReader> reader, Open reopen, std::shared_ptr<OpenFiles> openFiles,
                                                std::shared_ptr<Counts> instrumentCounts, const std::vector<Head>& heads,
                                                const std::function<bool()>& stopped);

    ~RecordingFile() override;

    // Message thread: it plays live from now on, read by the engine's reading thread, its chunks let go of by the engine's count
    // of blocks; once (a second call with the same does nothing). Before any live block reads it.
    void playLive (FileReader&, const std::atomic<std::uint64_t>& blocks);

    // A copy of it for a render: what it lacks read as it is asked for, on the render's thread, so that it gives every sample
    // and never nothing, but where its file fails; nothing kept. Between two parts of the render, while nothing plays, it lets
    // go of what it read before the part just played and not in it (AudioFile::letGoOfUnread()). Not on the audio thread.
    std::shared_ptr<RecordingFile> makeForRender() const;
    void letGoOfUnread();

    int getNumChannels() const noexcept override { return numChannels; }
    double getSampleRate() const noexcept override { return sampleRate; }
    std::int64_t getLength() const noexcept override { return length; }
    const float* getSamples (int channel, std::int64_t start, int& numSamples) noexcept override;
    void expect (std::int64_t loopStart, std::int64_t loopEnd) noexcept override;
    void beginReading (std::int64_t start) noexcept override;
    void endReading() noexcept override;

    // Any thread: the bytes of its samples it keeps for as long as it lives (its heads); those it holds now past them (what is
    // read ahead of its voices), counted as they come and go; those it holds now, each chunk looked at (for the tests); and
    // whether its file failed as it was read.
    std::int64_t getBytesKept() const noexcept { return bytesKept; }
    std::int64_t getBytesReading() const noexcept { return file->getBytesUnkept(); }
    std::int64_t countBytesHeld() const noexcept { return file->countBytesHeld(); }
    bool isFailed() const noexcept { return file->isFailed(); }

    // Any thread, for tests: how many voices read it now, and how many chunks it let go of wait to be freed.
    int countReaders() const noexcept { return file->countReaders(); }
    std::size_t countRetiring() const { return file->countRetiring(); }

    // Any thread, for tests: whether every sample from one to another (not included) is read and at hand now.
    bool isRead (std::int64_t from, std::int64_t to) const noexcept;

    // Any thread: how many voices read recordings that play live now, all of them together (a test whose engine plays faster
    // than real time lets the reading thread catch up while any does: FileReader::waitUntilCaughtUp()).
    static int countReading() noexcept;

private:
    struct Kept
    {
        std::int64_t start = 0, end = 0; // a head's start, and the end of the chunks kept from it
    };

    RecordingFile (std::shared_ptr<AudioFile>, std::shared_ptr<OpenFiles>, Open, std::shared_ptr<Counts>, bool render);

    const std::shared_ptr<AudioFile> file;
    const std::shared_ptr<OpenFiles> files;
    const Open open;
    const std::shared_ptr<Counts> counts;
    const bool render;
    const int numChannels;
    const double sampleRate;
    const std::int64_t length;
    std::vector<Kept> kept;
    std::int64_t bytesKept = 0;
    bool readsAgain = true; // its reader's (SampleReader::readsAgainTheSame())
    std::atomic<bool> live { false };
    static inline std::atomic<int> reading { 0 };
};

//==============================================================================
// The files recordings hold open as they read, at most so many at once (an instrument's hundreds of recordings must not
// hold as many: Linux allows a program 1,024 in all): each opened by the thread that reads it as it reads (the reading
// thread, a render's), and the one read least lately closed to make room, on that thread, unless it is reading just then
// (then the next; past the bound where every other reads, as many as threads read at once). Never the audio thread.
class OpenFiles
{
public:
    explicit OpenFiles (int most);

    // How many are open now, the most that were ever open at once, and how many samples (each channel's counted once) have
    // been read through them: for tests.
    int countOpen() const;
    int getMostOpen() const noexcept { return mostOpen.load(); }
    std::int64_t countSamplesRead() const noexcept { return samplesRead.load(); }

    class Reader; // RecordingFile.cpp

private:
    friend class Reader;
    const int most;
    mutable std::mutex lock;
    std::list<Reader*> open; // least lately read first
    std::atomic<int> mostOpen { 0 };
    std::atomic<std::int64_t> samplesRead { 0 };

    void makeRoom (Reader&); // with the reader's own lock held
    void opened (Reader&);
    void touched (Reader&);
    void closed (Reader&);
};
} // namespace phazite::engine
