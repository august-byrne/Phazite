// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RecordingFile.h"
#include "FileReader.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::engine
{
//==============================================================================
// A recording's reader: its file opened as it reads, within the open files' bound, and closed by another to make room;
// what its file is (its channels, rate and length) known from the reader it was made with. A file opened again that is no
// longer what it was (fewer samples, another rate or channels: written again, cut short), or that can't be opened or read,
// fails: it reads nothing more, so that nothing is read past what the file now holds, and its instrument counts it.
class OpenFiles::Reader final : public SampleReader
{
public:
    Reader (std::shared_ptr<OpenFiles> openFiles, RecordingFile::Open opener, std::unique_ptr<SampleReader> openNow, int channels,
            double rate, std::int64_t samples, bool again, std::shared_ptr<RecordingFile::Counts> instrumentCounts)
        : files (std::move (openFiles)),
          open (std::move (opener)),
          counts (std::move (instrumentCounts)),
          numChannels (channels),
          sampleRate (rate),
          length (samples),
          readsAgain (again),
          reader (std::move (openNow))
    {
    }

    ~Reader() override
    {
        const std::scoped_lock held (lock);

        if (inList)
            files->closed (*this);
    }

    int getNumChannels() const override { return numChannels; }
    double getSampleRate() const override { return sampleRate; }
    std::int64_t getLength() const override { return length; }
    bool readsAgainTheSame() const override { return readsAgain; }

    bool read (juce::AudioBuffer<float>& buffer, std::int64_t start, int numSamples) override
    {
        const std::scoped_lock held (lock);

        if (failed)
            return false;

        if (reader == nullptr)
        {
            files->makeRoom (*this);
            reader = open != nullptr ? open() : nullptr;

            if (reader == nullptr || reader->getNumChannels() != numChannels || ! juce::exactlyEqual (reader->getSampleRate(), sampleRate)
                || reader->getLength() < length)
                return fail();

            files->opened (*this);
        }
        else if (inList)
        {
            files->touched (*this);
        }

        if (! reader->read (buffer, start, numSamples))
            return fail();

        files->samplesRead.fetch_add (numSamples);
        return true;
    }

    // Its heads read (with the reader it was made with, which it closes now): a failure from now on is its instrument's to
    // count, one before it the load's, which leaves the recording out.
    void loaded()
    {
        const std::scoped_lock held (lock);
        reader = nullptr;
        counted = true;

        if (inList)
            files->closed (*this);
    }

private:
    friend class OpenFiles;
    const std::shared_ptr<OpenFiles> files;
    const RecordingFile::Open open;
    const std::shared_ptr<RecordingFile::Counts> counts;
    const int numChannels;
    const double sampleRate;
    const std::int64_t length;
    const bool readsAgain;

    // Its own: what it has open, whether it is among the open files' (both the open files' too, under both locks), whether
    // it failed.
    std::mutex lock;
    std::unique_ptr<SampleReader> reader;
    bool inList = false, failed = false, counted = false;

    bool fail()
    {
        if (! failed && counted)
            counts->failed.fetch_add (1);

        failed = true;
        reader = nullptr;

        if (inList)
            files->closed (*this);

        return false;
    }
};

OpenFiles::OpenFiles (int mostAtOnce)
    : most (std::max (1, mostAtOnce))
{
}

int OpenFiles::countOpen() const
{
    const std::scoped_lock held (lock);
    return (int) open.size();
}

void OpenFiles::makeRoom (Reader& opening)
{
    // The one read least lately that isn't reading now (its own lock free), closed; those that read are passed over.
    const std::scoped_lock held (lock);

    while ((int) open.size() >= most)
    {
        auto closedOne = false;

        for (auto each = open.begin(); each != open.end(); ++each)
        {
            auto* other = *each;

            if (other == &opening || ! other->lock.try_lock())
                continue;

            other->reader = nullptr;
            other->inList = false;
            open.erase (each);
            other->lock.unlock();
            closedOne = true;
            break;
        }

        if (! closedOne)
            break;
    }
}

void OpenFiles::opened (Reader& reader)
{
    const std::scoped_lock held (lock);
    open.push_back (&reader);
    reader.inList = true;
    mostOpen.store (std::max (mostOpen.load(), (int) open.size()));
}

void OpenFiles::touched (Reader& reader)
{
    const std::scoped_lock held (lock);

    if (const auto found = std::find (open.rbegin(), open.rend(), &reader); found != open.rend())
        open.splice (open.end(), open, std::next (found).base());
}

void OpenFiles::closed (Reader& reader)
{
    const std::scoped_lock held (lock);
    open.remove (&reader);
    reader.inList = false;
}

//==============================================================================
namespace
{
    AudioFile::Shape getShape()
    {
        return { .chunkSamples = RecordingFile::chunkSamples,
                 .shortSeconds = 0.0,
                 .aheadSeconds = RecordingFile::aheadSeconds,
                 .readByVoices = true };
    }
} // namespace

double RecordingFile::getSpeedOf (int rootKey, int lowestKey, int highestKey, double keyTracking, double tune) noexcept
{
    const auto keyed = std::max ((double) (lowestKey - rootKey) * keyTracking, (double) (highestKey - rootKey) * keyTracking);
    const auto semitones = (keyed + tune) / 100.0 + ownSemitones;
    return std::clamp (std::exp2 (semitones / 12.0), 0.25, fastestHeadSpeed);
}

std::int64_t RecordingFile::getHeadLength (double rate, double speed) noexcept
{
    return (std::int64_t) std::ceil (headSeconds * std::max (1.0, rate) * std::clamp (speed, 0.25, fastestHeadSpeed));
}

std::shared_ptr<RecordingFile> RecordingFile::make (std::unique_ptr<SampleReader> reader, Open reopen, std::shared_ptr<OpenFiles> openFiles,
                                                    std::shared_ptr<Counts> instrumentCounts, const std::vector<Head>& heads,
                                                    const std::function<bool()>& stopped)
{
    if (reader == nullptr || openFiles == nullptr || instrumentCounts == nullptr)
        return nullptr;

    const auto channels = std::max (1, reader->getNumChannels());
    const auto rate = reader->getSampleRate();
    const auto samples = std::max<std::int64_t> (0, reader->getLength());
    const auto again = reader->readsAgainTheSame();
    auto owned =
        std::make_unique<OpenFiles::Reader> (openFiles, reopen, std::move (reader), channels, rate, samples, again, instrumentCounts);
    auto* opened = owned.get();
    auto audio = std::make_shared<AudioFile> (std::move (owned), nullptr, getShape());

    // What it holds past its heads, counted into its instrument's: the counts outlive the file, its reader holding them.
    audio->countUnkeptInto (&instrumentCounts->bytesReading);
    std::shared_ptr<RecordingFile> made (
        new RecordingFile (audio, std::move (openFiles), std::move (reopen), std::move (instrumentCounts), false));
    made->readsAgain = again;

    // Each head, a chunk at a time, kept; its file closed once they are read (opened again as voices read it).
    const auto chunk = (std::int64_t) chunkSamples;
    std::vector<int> keptChunks;

    for (const auto& head : heads)
    {
        const auto from = std::clamp<std::int64_t> (head.start, 0, samples);
        const auto to = std::clamp<std::int64_t> (head.start + std::max<std::int64_t> (1, head.length), from, samples);

        if (from >= samples)
            continue;

        for (auto at = from / chunk * chunk; at < to; at += chunk)
        {
            if (stopped != nullptr && stopped())
                return nullptr;

            audio->keep (at); // first: a chunk kept isn't counted as held past what is kept (AudioFile::readNext())
            audio->readNow (at, 1);

            if (! audio->isRead (at))
                return nullptr;

            if (const auto index = (int) (at / chunk); std::find (keptChunks.begin(), keptChunks.end(), index) == keptChunks.end())
            {
                keptChunks.push_back (index);
                made->bytesKept += audio->getChunkBytes (index);
            }
        }

        made->kept.push_back ({ from, std::min (samples, (to + chunk - 1) / chunk * chunk) });
    }

    opened->loaded();
    return made;
}

RecordingFile::RecordingFile (std::shared_ptr<AudioFile> audio, std::shared_ptr<OpenFiles> openFiles, Open opener,
                              std::shared_ptr<Counts> instrumentCounts, bool forRender)
    : file (std::move (audio)),
      files (std::move (openFiles)),
      open (std::move (opener)),
      counts (std::move (instrumentCounts)),
      render (forRender),
      numChannels (file->getNumChannels()),
      sampleRate (file->getSampleRate()),
      length (file->getLength())
{
}

RecordingFile::~RecordingFile() = default;

void RecordingFile::playLive (FileReader& reader, const std::atomic<std::uint64_t>& blocks)
{
    if (render || live.load())
        return;

    file->playLive (blocks);
    live.store (true);
    reader.add (file);
}

std::shared_ptr<RecordingFile> RecordingFile::makeForRender() const
{
    auto reader = std::make_unique<OpenFiles::Reader> (files, open, nullptr, numChannels, sampleRate, length, readsAgain, counts);
    reader->loaded();
    auto audio = std::make_shared<AudioFile> (std::move (reader), nullptr, getShape());
    std::shared_ptr<RecordingFile> made (new RecordingFile (std::move (audio), files, open, counts, true));
    made->readsAgain = readsAgain;
    return made;
}

void RecordingFile::letGoOfUnread()
{
    if (render)
        file->letGoOfUnread();
}

const float* RecordingFile::getSamples (int channel, std::int64_t start, int& numSamples) noexcept
{
    auto count = numSamples;

    if (const auto* samples = file->getSamples (channel, start, count))
    {
        numSamples = count;
        return samples;
    }

    // A render's: read here and now, on its thread (what fails gives nothing).
    if (render)
    {
        file->readNow (start, 1);
        count = numSamples;

        if (const auto* samples = file->getSamples (channel, start, count))
        {
            numSamples = count;
            return samples;
        }

        return nullptr;
    }

    // Live: the disk was late, or its file failed (which was counted as it did).
    if (! file->isFailed())
        counts->late.fetch_add (1, std::memory_order_relaxed);

    return nullptr;
}

void RecordingFile::expect (std::int64_t loopStart, std::int64_t loopEnd) noexcept
{
    file->expect (loopStart);
    file->expect (std::max (loopStart, loopEnd - loopReach));
}

void RecordingFile::beginReading (std::int64_t start) noexcept
{
    file->beginReading (start);

    if (live.load (std::memory_order_relaxed))
        reading.fetch_add (1, std::memory_order_relaxed);

    // What follows the head it began in, wanted first.
    for (const auto& head : kept)
    {
        if (start >= head.start && start < head.end)
        {
            file->ask (head.end);
            break;
        }
    }
}

void RecordingFile::endReading() noexcept
{
    file->endReading();

    if (live.load (std::memory_order_relaxed))
        reading.fetch_sub (1, std::memory_order_relaxed);
}

bool RecordingFile::isRead (std::int64_t from, std::int64_t to) const noexcept
{
    const auto chunk = (std::int64_t) chunkSamples;

    for (auto at = std::max<std::int64_t> (0, from) / chunk * chunk; at < std::min (to, length); at += chunk)
        if (! file->isRead (at))
            return false;

    return true;
}

int RecordingFile::countReading() noexcept
{
    return reading.load (std::memory_order_relaxed);
}
} // namespace phazite::engine
