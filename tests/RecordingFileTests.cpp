// SPDX-License-Identifier: AGPL-3.0-or-later
// A recording an instrument plays, read from its file as it plays (src/engine/audio/RecordingFile.h): every sample it holds
// read through in blocks of any size, from each place its regions start; two places at once; a loop, and on past its end as
// the key lets go; the sampler playing it the same to the bit as the recording held in memory, across the seams of its
// chunks, live and in a render; a reading thread held back (a slow disk), which cuts a note short with a fade and counts it,
// and the next note plays once it is let go; what it holds in memory before notes, under 64 voices and after them; the
// files it holds open, never more than their bound; and its file failing under it. Then: a sampler destroyed while its voices
// read; a chunk let go of freed only once no block can read it; a chunk wanted read next however many files read ahead; the
// bytes held past the heads counted as they come and go; and the reading thread's files found without a look at each.
//
// The engine's reading thread is real (engine/audio/FileReader.h): a test lets it catch up before each block it plays
// (FileReader::waitUntilCaughtUp()), as the app's engine, which plays in real time, gives it time.
#include "TestHelpers.h"
#include "devices/sampler/Sampler.h"
#include "engine/audio/AudioFile.h"
#include "engine/audio/FileReader.h"
#include "engine/audio/RecordingFile.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace
{
namespace devices = phazite::devices;
namespace engine = phazite::engine;
using devices::NoteEvent;
using devices::Sampler;
using Instrument = devices::SamplerInstrument;
using engine::RecordingFile;
constexpr double rate = 48000.0;
constexpr int blockSize = 256;
constexpr std::int64_t chunk = RecordingFile::chunkSamples;

// What a recording's sample is, by its channel and place: a tone, so that what the sampler reads between samples is music
// and a click shows.
float valueAt (int channel, std::int64_t sample) noexcept
{
    return 0.5f * (float) std::sin (0.0123 * (double) sample + 0.7 * channel);
}

// The disk a recording's file is on: held back while shut (a slow disk), its file gone or cut short when told; and how many
// times it was opened, how many reads it took, and how many are open now.
struct Disk
{
    Disk() { gate.signal(); }

    juce::WaitableEvent gate { true }; // open: reads go through
    std::atomic<bool> gone { false };
    std::atomic<std::int64_t> cutTo { -1 };
    std::atomic<int> opened { 0 }, reads { 0 }, open { 0 }, waiting { 0 };
};

class DiskReader final : public engine::SampleReader
{
public:
    DiskReader (std::shared_ptr<Disk> d, int channels, std::int64_t samples)
        : disk (std::move (d)),
          numChannels (channels),
          length (samples)
    {
        ++disk->open;
    }

    ~DiskReader() override { --disk->open; }

    int getNumChannels() const override { return numChannels; }
    double getSampleRate() const override { return rate; }
    std::int64_t getLength() const override { return length; }
    bool readsAgainTheSame() const override { return true; }

    bool read (juce::AudioBuffer<float>& buffer, std::int64_t start, int numSamples) override
    {
        ++disk->waiting;
        disk->gate.wait (phazite::test::hangTimeout);
        --disk->waiting;
        ++disk->reads;

        if (disk->gone.load() || start < 0 || start + numSamples > length)
            return false;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < numSamples; ++i)
                buffer.setSample (channel, i, valueAt (channel, start + i));

        return true;
    }

private:
    std::shared_ptr<Disk> disk;
    int numChannels;
    std::int64_t length;
};

RecordingFile::Open makeOpener (std::shared_ptr<Disk> disk, int channels, std::int64_t length)
{
    return [disk, channels, length]() -> std::unique_ptr<engine::SampleReader>
    {
        ++disk->opened;

        if (disk->gone.load())
            return nullptr;

        const auto cut = disk->cutTo.load();
        return std::make_unique<DiskReader> (disk, channels, cut >= 0 ? cut : length);
    };
}

// A recording on a disk, its heads read now.
struct Made
{
    std::shared_ptr<Disk> disk = std::make_shared<Disk>();
    std::shared_ptr<RecordingFile::Counts> counts = std::make_shared<RecordingFile::Counts>();
    std::shared_ptr<RecordingFile> file;
};

Made makeRecording (int channels, std::int64_t length, const std::vector<RecordingFile::Head>& heads,
                    std::shared_ptr<engine::OpenFiles> files = std::make_shared<engine::OpenFiles> (64),
                    std::shared_ptr<RecordingFile::Counts> counts = nullptr)
{
    Made made;

    if (counts != nullptr)
        made.counts = std::move (counts);

    auto open = makeOpener (made.disk, channels, length);
    made.file = RecordingFile::make (open(), open, std::move (files), made.counts, heads, nullptr);
    REQUIRE (made.file != nullptr);
    return made;
}

// The engine that plays it live: its reading thread, and its count of blocks.
struct Live
{
    engine::FileReader reader;
    std::atomic<std::uint64_t> blocks { 0 };

    void play (RecordingFile& file) { file.playLive (reader, blocks); }

    // A block: the reading thread caught up first, then the block, then counted.
    template <typename Block>
    void block (Block&& played, bool catchUp = true)
    {
        if (catchUp)
            reader.waitUntilCaughtUp();

        played();
        blocks.fetch_add (1);
    }
};

// Reads a run of samples of a channel from a source as a voice does, in as many runs as it gives; whether all were given and
// each was the recording's.
bool readsAsRecorded (devices::SampleSource& source, int channel, std::int64_t from, int count)
{
    for (auto at = from; at < from + count;)
    {
        auto asked = (int) (from + count - at);
        const auto* samples = source.getSamples (channel, at, asked);

        if (samples == nullptr || asked < 1)
            return false;

        for (int i = 0; i < asked; ++i)
            if (! juce::exactlyEqual (samples[i], valueAt (channel, at + i)))
                return false;

        at += asked;
    }

    return true;
}

// The same recording whole in memory.
std::shared_ptr<devices::SamplesInMemory> makeInMemory (int channels, std::int64_t length)
{
    juce::AudioBuffer<float> samples (channels, (int) length);

    for (int channel = 0; channel < channels; ++channel)
        for (int i = 0; i < (int) length; ++i)
            samples.setSample (channel, i, valueAt (channel, i));

    return std::make_shared<devices::SamplesInMemory> (std::move (samples), rate);
}

// The sampler's values in Instrument mode: its own Velocity off, its Level at 0 dB.
std::vector<float> getValues()
{
    std::vector<float> values;

    for (const auto& parameter : Sampler::info.parameters)
        values.push_back (parameter.defaultValue);

    values[Sampler::mode] = 3.0f;
    values[Sampler::velocity] = 0.0f;
    values[Sampler::level] = 0.0f;
    return values;
}

// What a sampler plays on its left, in blocks, the events at their samples from where it was; each block through the
// engine given (or none, as a render plays).
std::vector<float> play (Sampler& sampler, int numSamples, const std::vector<NoteEvent>& events, Live* live = nullptr, bool catchUp = true)
{
    const auto values = getValues();
    juce::AudioBuffer<float> buffer (2, blockSize);
    std::vector<float> played;
    std::vector<NoteEvent> inBlock;

    for (int done = 0; done < numSamples; done += blockSize)
    {
        const auto length = std::min (blockSize, numSamples - done);
        buffer.clear();
        inBlock.clear();

        for (auto event : events)
        {
            if (event.sample >= done && event.sample < done + length)
            {
                event.sample -= done;
                inBlock.push_back (event);
            }
        }

        const auto processed = [&]
        {
            float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
            devices::ProcessContext context;
            context.channels = channels;
            context.numChannels = 2;
            context.numSamples = length;
            context.parameters = values;
            context.events = inBlock;
            context.isPlaying = true;
            sampler.process (context);
        };

        if (live != nullptr)
            live->block (processed, catchUp);
        else
            processed();

        played.insert (played.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + length);
    }

    return played;
}

NoteEvent noteOn (int sample, int note)
{
    return { NoteEvent::Type::noteOn, sample, note, 1.0f };
}

NoteEvent noteOff (int sample, int note)
{
    return { NoteEvent::Type::noteOff, sample, note, 0.0f };
}

std::unique_ptr<Sampler> makeSampler (std::shared_ptr<const Instrument> instrument)
{
    auto sampler = std::make_unique<Sampler>();
    sampler->prepare (rate, blockSize);
    sampler->setInstrument (std::move (instrument));
    return sampler;
}

// A region on keys, at its root, from a start, looped or not, with a quick release.
Instrument::Region makeRegion (int source, int lowKey, int highKey, int root, std::int64_t start = 0)
{
    Instrument::Region region;
    region.source = source;
    region.lowKey = lowKey;
    region.highKey = highKey;
    region.rootKey = root;
    region.start = start;
    region.release = 0.01f;
    return region;
}

float largestStep (const std::vector<float>& sound, size_t from, size_t to)
{
    auto largest = 0.0f;

    for (auto i = std::max<size_t> (from, 1); i < std::min (to, sound.size()); ++i)
        largest = std::max (largest, std::abs (sound[i] - sound[i - 1]));

    return largest;
}

float peakOf (const std::vector<float>& sound, size_t from, size_t to)
{
    auto peak = 0.0f;

    for (auto i = from; i < std::min (to, sound.size()); ++i)
        peak = std::max (peak, std::abs (sound[i]));

    return peak;
}
} // namespace

TEST_CASE ("A recording read from its file gives every sample it holds, from each place a region starts, in blocks of any size")
{
    constexpr std::int64_t length = 5 * chunk + 1234;

    for (const auto channels : { 1, 2 })
    {
        for (const auto size : { 37, 256, 1000, 8192, 9001 })
        {
            CAPTURE (channels);
            CAPTURE (size);
            auto made = makeRecording (channels, length, { { 0, 1000 }, { 12345, 1000 } });
            Live live;
            live.play (*made.file);
            const auto kept = made.file->getBytesKept();
            CHECK (made.file->countBytesHeld() == kept);

            for (const std::int64_t start : { 0, 12345 })
            {
                auto allRead = true;
                made.file->beginReading (start);

                for (auto at = start; at < length; at += size)
                {
                    const auto count = (int) std::min<std::int64_t> (size, length - at);
                    live.block (
                        [&]
                        {
                            for (int channel = 0; channel < channels; ++channel)
                                allRead = readsAsRecorded (*made.file, channel, at, count) && allRead;
                        });
                }

                made.file->endReading();
                CHECK (allRead);
            }

            // With no voice reading it, what it read past its heads is let go of.
            live.block ([] {});
            CHECK (made.file->countBytesHeld() == kept);
            CHECK (made.counts->late.load() == 0);
            CHECK (RecordingFile::countReading() == 0);
        }
    }
}

TEST_CASE ("Two voices read one recording in two places at once, and each gets its own")
{
    constexpr std::int64_t length = 20 * chunk;
    auto made = makeRecording (2, length, { { 0, chunk }, { 9 * chunk + 100, chunk } });
    Live live;
    live.play (*made.file);
    made.file->beginReading (0);
    made.file->beginReading (9 * chunk + 100);
    auto allRead = true;

    for (std::int64_t at = 0; at + 9 * chunk + 100 + blockSize < length; at += blockSize)
        live.block (
            [&]
            {
                allRead = readsAsRecorded (*made.file, 1, at, blockSize) && allRead;
                allRead = readsAsRecorded (*made.file, 0, 9 * chunk + 100 + at, blockSize) && allRead;
            });

    made.file->endReading();
    made.file->endReading();
    CHECK (allRead);
    CHECK (made.counts->late.load() == 0);
}

TEST_CASE ("A voice that loops keeps its loop's seam read and reads on past the loop's end, and plays on there as its key lets go")
{
    // The loop in the middle of a recording of 30 chunks, 18 chunks long (more than what is read ahead of a place), far past
    // the head: while it goes round, its end and what follows it are read too, nothing announcing the key's release
    // (SampleSource.h).
    constexpr std::int64_t length = 30 * chunk, loopStart = 6 * chunk + 77, loopEnd = 24 * chunk + 300;
    auto made = makeRecording (1, length, { { 0, chunk } });
    Live live;
    live.play (*made.file);
    made.file->beginReading (0);
    auto allRead = true;
    auto at = (std::int64_t) 0;
    const auto readBlock = [&] (bool loops)
    {
        live.block (
            [&]
            {
                if (loops)
                    made.file->expect (loopStart, loopEnd);

                for (int i = 0; i < blockSize;)
                {
                    const auto upTo = loops ? loopEnd : length;
                    const auto count = (int) std::min<std::int64_t> (blockSize - i, upTo - at);
                    allRead = readsAsRecorded (*made.file, 0, at, count) && allRead;
                    i += count;
                    at += count;

                    if (loops && at >= loopEnd)
                        at = loopStart;
                }
            });
    };

    // Into the loop and round it once, to a little way past its start: there what it read last of the loop's end is behind
    // it by more than it reads ahead, and only expect() keeps it.
    auto wrapped = false;

    while (! (wrapped && at >= loopStart + 3000))
    {
        const auto before = at;
        readBlock (true);
        wrapped = wrapped || at < before;
    }

    live.reader.waitUntilCaughtUp();
    CHECK (made.file->isRead (loopStart, loopStart + devices::SampleSource::loopReach));
    CHECK (made.file->isRead (loopEnd - devices::SampleSource::loopReach, loopEnd + 4 * chunk));

    // The key lets go: on from where it is, through the loop's end to the recording's.
    while (at + blockSize < length)
        readBlock (false);

    made.file->endReading();
    CHECK (allRead);
    CHECK (made.counts->late.load() == 0);
}

TEST_CASE ("The sampler plays a recording read from its file the same to the bit as the recording in memory, across its chunks' "
           "seams, live and in a render")
{
    // Two regions of one stereo recording, from its start and from the middle of a chunk, a third looped across a seam; notes
    // at their roots, below and above, each crossing several seams, where what a voice reads between samples comes from two
    // chunks.
    constexpr std::int64_t length = 12 * chunk;
    const auto inMemory = makeInMemory (2, length);
    const auto regions = [&]
    {
        auto fromStart = makeRegion (0, 0, 59, 60);
        auto fromMiddle = makeRegion (0, 60, 71, 66, 2 * chunk + 4000);
        auto looped = makeRegion (0, 72, 127, 80, 1000);
        looped.loop = Instrument::Loop::continuous;
        looped.loopStart = chunk - 500;
        looped.loopEnd = 2 * chunk + 700;
        return std::vector<Instrument::Region> { fromStart, fromMiddle, looped };
    }();

    const std::vector<NoteEvent> notes { noteOn (0, 60),      noteOff (30000, 60), noteOn (31000, 53),   noteOff (60000, 53),
                                         noteOn (61000, 66),  noteOff (90000, 66), noteOn (91000, 69),   noteOff (120000, 69),
                                         noteOn (121000, 80), noteOn (121000, 90), noteOff (180000, 80), noteOff (180000, 90) };
    constexpr int numSamples = 190000;

    auto memorySampler = makeSampler (Instrument::make ({ inMemory }, regions));
    const auto expected = play (*memorySampler, numSamples, notes);
    REQUIRE (peakOf (expected, 0, expected.size()) > 0.1f);

    SUBCASE ("Live, the reading thread ahead of it")
    {
        auto made = makeRecording (2, length, { { 0, chunk }, { 2 * chunk + 4000, chunk }, { 1000, chunk } });
        Live live;
        live.play (*made.file);
        auto sampler = makeSampler (Instrument::make ({ made.file }, regions));
        CHECK (play (*sampler, numSamples, notes, &live) == expected);
        CHECK (made.counts->late.load() == 0);
    }

    SUBCASE ("In a render, read as it plays")
    {
        auto made = makeRecording (2, length, { { 0, chunk } });
        auto sampler = makeSampler (Instrument::make ({ made.file->makeForRender() }, regions));
        CHECK (play (*sampler, numSamples, notes) == expected);
        CHECK (made.counts->late.load() == 0);
    }
}

TEST_CASE ("A reading thread held back cuts the note short at its head's end, fading without a click, counts it, and the next "
           "note plays once it is let go")
{
    constexpr std::int64_t length = 10 * chunk;
    auto made = makeRecording (1, length, { { 0, chunk } });
    Live live;
    live.play (*made.file);
    auto sampler = makeSampler (Instrument::make ({ made.file }, { makeRegion (0, 0, 127, 60) }));

    // The disk held: the reading thread waits in its read of what follows the head (the head itself was read as it loaded).
    made.disk->gate.reset();
    const auto cut = play (*sampler, 4 * (int) chunk, { noteOn (0, 60) }, &live, false);
    CHECK (made.counts->late.load() == 1);
    CHECK (sampler->getMissedReads() == 1);
    CHECK (peakOf (cut, 0, (size_t) chunk - 200) > 0.4f);
    CHECK (peakOf (cut, (size_t) chunk + 2000, cut.size()) == 0.0f); // ended
    // The tone's own steps are under 0.0062; a click would be one of up to a whole sample's height.
    CHECK (largestStep (cut, 1, cut.size()) < 0.0075f);

    // Let go: the read it waited in ends, and the next note plays on past its head.
    made.disk->gate.signal();
    live.reader.waitUntilCaughtUp();
    const auto next = play (*sampler, 4 * (int) chunk, { noteOn (0, 60) }, &live);
    CHECK (peakOf (next, 2 * (size_t) chunk, 4 * (size_t) chunk) > 0.4f);
    CHECK (made.counts->late.load() == 1);
}

TEST_CASE ("What an instrument holds in memory: its heads before a note, a bounded read-ahead under 64 voices, its heads again "
           "once they end")
{
    // Eight stereo recordings of a minute (184 MB of samples together, were they held whole), each a region of eight keys: 64
    // notes at once.
    constexpr std::int64_t length = (std::int64_t) (60.0 * rate);
    auto files = std::make_shared<engine::OpenFiles> (64);
    auto counts = std::make_shared<RecordingFile::Counts>();
    std::vector<Made> made;
    std::vector<std::shared_ptr<devices::SampleSource>> sources;
    std::vector<Instrument::Region> regions;
    Live live;

    for (int i = 0; i < 8; ++i)
    {
        made.push_back (makeRecording (2, length, { { 0, RecordingFile::getHeadLength (rate, 1.0) } }, files, counts));
        live.play (*made.back().file);
        sources.push_back (made.back().file);
        regions.push_back (makeRegion (i, 30 + 8 * i, 37 + 8 * i, 33 + 8 * i));
    }

    const auto held = [&made]
    {
        std::int64_t bytes = 0;

        for (const auto& each : made)
            bytes += each.file->countBytesHeld();

        return bytes;
    };

    std::int64_t kept = 0;

    for (const auto& each : made)
        kept += each.file->getBytesKept();

    CHECK (held() == kept);

    // A voice's read-ahead: its place's chunk, those ahead of it and the two behind.
    const auto ahead = (std::int64_t) std::ceil (RecordingFile::aheadSeconds * rate / (double) chunk);
    const auto bound = kept + 64 * (ahead + 3) * chunk * 2 * (std::int64_t) sizeof (float);
    auto sampler = makeSampler (Instrument::make (sources, regions));
    std::vector<NoteEvent> chord;

    for (int key = 30; key < 94; ++key)
        chord.push_back (noteOn (0, key));

    std::int64_t most = 0;

    for (int second = 0; second < 2; ++second)
    {
        play (*sampler, (int) rate, second == 0 ? chord : std::vector<NoteEvent>(), &live);
        live.reader.waitUntilCaughtUp();
        most = std::max (most, held());
    }

    INFO ("kept " << kept << " bytes; at most " << most << " under 64 voices, of a bound of " << bound);
    CHECK (sampler->getActiveVoices() == 64);
    CHECK (most > kept);
    CHECK (most <= bound);

    std::vector<NoteEvent> lift;

    for (int key = 30; key < 94; ++key)
        lift.push_back (noteOff (0, key));

    play (*sampler, (int) rate, lift, &live);
    CHECK (sampler->getActiveVoices() == 0);
    live.block ([] {});
    live.reader.waitUntilCaughtUp();
    CHECK (held() == kept);
    CHECK (counts->late.load() == 0);
}

TEST_CASE ("An instrument of more recordings than the open files' bound never holds more open, and every key plays")
{
    // Ten recordings, at most four open at once: each opened as a voice reads past its head, the least lately read closed.
    constexpr std::int64_t length = 8 * chunk;
    auto files = std::make_shared<engine::OpenFiles> (4);
    auto counts = std::make_shared<RecordingFile::Counts>();
    std::vector<Made> made;
    std::vector<std::shared_ptr<devices::SampleSource>> sources;
    std::vector<Instrument::Region> regions;
    Live live;

    for (int i = 0; i < 10; ++i)
    {
        made.push_back (makeRecording (1, length, { { 0, chunk } }, files, counts));
        live.play (*made.back().file);
        sources.push_back (made.back().file);
        regions.push_back (makeRegion (i, 60 + i, 60 + i, 60 + i));
    }

    CHECK (files->countOpen() == 0); // each closed once its heads were read

    auto sampler = makeSampler (Instrument::make (sources, regions));
    std::vector<NoteEvent> all;

    for (int key = 60; key < 70; ++key)
        all.push_back (noteOn (0, key));

    const auto played = play (*sampler, 6 * (int) chunk, all, &live);
    CHECK (files->getMostOpen() <= 4);
    CHECK (files->countOpen() <= 4);
    CHECK (sampler->getActiveVoices() == 10);
    CHECK (sampler->getMissedReads() == 0);
    CHECK (counts->late.load() == 0);
    CHECK (peakOf (played, 5 * (size_t) chunk, 6 * (size_t) chunk) > 1.0f); // ten tones on top of each other

    auto opened = 0;

    for (const auto& each : made)
        opened += each.disk->opened.load() > 1 ? 1 : 0;

    CHECK (opened == 10); // every one opened again past its head
}

TEST_CASE ("A recording whose file fails under it (gone, or cut short) plays its head and then fades out, every time, and is "
           "counted once")
{
    constexpr std::int64_t length = 10 * chunk;

    for (const auto gone : { true, false })
    {
        CAPTURE (gone);
        auto made = makeRecording (1, length, { { 0, chunk } });
        Live live;
        live.play (*made.file);
        auto sampler = makeSampler (Instrument::make ({ made.file }, { makeRegion (0, 0, 127, 60) }));

        if (gone)
            made.disk->gone = true;
        else
            made.disk->cutTo = 3 * chunk;

        for (int note = 0; note < 2; ++note)
        {
            const auto played = play (*sampler, 4 * (int) chunk, { noteOn (0, 60), noteOff (4 * (int) chunk - 1, 60) }, &live);
            CHECK (peakOf (played, 0, (size_t) chunk - 200) > 0.4f);
            CHECK (peakOf (played, (size_t) chunk + 2000, played.size()) == 0.0f);
            CHECK (largestStep (played, 1, played.size()) < 0.0075f);
        }

        CHECK (made.file->isFailed());
        CHECK (made.counts->failed.load() == 1);
        CHECK (made.counts->late.load() == 0);
        CHECK (sampler->getMissedReads() == 2);
    }
}

TEST_CASE ("A sampler destroyed while its voices read a recording ends their reading, and what was read ahead of them is let go")
{
    // Its track removed while a note rings: the engine lets go of the device, and it is destroyed on the message thread.
    constexpr std::int64_t length = 20 * chunk;
    auto made = makeRecording (1, length, { { 0, chunk } });
    Live live;
    live.play (*made.file);
    auto sampler = makeSampler (Instrument::make ({ made.file }, { makeRegion (0, 0, 127, 60) }));
    const auto readingBefore = RecordingFile::countReading();
    play (*sampler, 3 * (int) chunk, { noteOn (0, 60), noteOn (0, 64) }, &live);
    REQUIRE (made.file->countReaders() == 2);
    REQUIRE (RecordingFile::countReading() == readingBefore + 2);
    REQUIRE (made.file->getBytesReading() > 0);

    sampler.reset();
    CHECK (made.file->countReaders() == 0);
    CHECK (RecordingFile::countReading() == readingBefore);

    live.block ([] {});
    live.reader.waitUntilCaughtUp();
    CHECK (made.file->getBytesReading() == 0);
    CHECK (made.file->countBytesHeld() == made.file->getBytesKept());
}

TEST_CASE ("A chunk let go of is freed only once the block that read it has ended: not at the count it was let go of at")
{
    // An audio file of the instrument's shape, its count of blocks moved by hand, read by this thread (no reading thread):
    // a voice reads its second chunk in the block counted 5 (as the audio thread does), ends, and the chunk is let go of
    // while that block may still be under way. It stays until the count has moved on: by one at least (the block under way
    // ended, every load of the pointer after it sees it cleared: devices/core/Retiring.h, the margin), two as it is kept.
    constexpr int size = 1024;
    std::atomic<std::uint64_t> blocks { 5 };
    auto disk = std::make_shared<Disk>();
    engine::AudioFile file (std::make_unique<DiskReader> (disk, 1, 20 * size), nullptr,
                            { .chunkSamples = size, .shortSeconds = 0.0, .aheadSeconds = 0.1, .readByVoices = true });
    file.playLive (blocks);
    file.beginReading (0);

    for (int reads = 0; reads < 20 && ! file.isRead (size); ++reads)
        file.readNext();

    REQUIRE (file.isRead (size));
    auto count = size;
    const auto* samples = file.getSamples (0, size + 10, count);
    REQUIRE (samples != nullptr);
    file.endReading();

    file.readNext(); // lets go of what it read, at the count 5
    REQUIRE (! file.isRead (size));
    const auto letGo = file.countRetiring();
    REQUIRE (letGo >= 2);

    file.readNext(); // the count still 5: the block that read it may still be reading
    CHECK (file.countRetiring() == letGo);
    CHECK (juce::exactlyEqual (samples[0], valueAt (0, size + 10)));

    blocks.store (7);
    file.readNext();
    CHECK (file.countRetiring() == 0);
}

namespace
{
// Every read of files that share it, in its order (which file, which chunk), held back while shut.
struct ReadLog
{
    ReadLog() { gate.signal(); }

    juce::WaitableEvent gate { true };
    std::atomic<int> waiting { 0 };
    std::mutex lock;
    std::vector<std::pair<int, std::int64_t>> reads;
};

class LoggedReader final : public engine::SampleReader
{
public:
    LoggedReader (std::shared_ptr<ReadLog> l, int which, std::int64_t samples, int size)
        : readLog (std::move (l)),
          id (which),
          length (samples),
          chunkSize (size)
    {
    }

    int getNumChannels() const override { return 1; }
    double getSampleRate() const override { return rate; }
    std::int64_t getLength() const override { return length; }

    bool read (juce::AudioBuffer<float>& buffer, std::int64_t start, int) override
    {
        ++readLog->waiting;
        readLog->gate.wait (phazite::test::hangTimeout);
        --readLog->waiting;

        {
            const std::scoped_lock held (readLog->lock);
            readLog->reads.emplace_back (id, start / chunkSize);
        }

        buffer.clear();
        return true;
    }

private:
    std::shared_ptr<ReadLog> readLog;
    int id;
    std::int64_t length;
    int chunkSize;
};
} // namespace

TEST_CASE ("A chunk wanted while the reading thread reads ahead of several files is the next it reads")
{
    // Three files of the instrument's shape, a voice reading each from its start: the reading thread reads ahead of each
    // in turn. Held in its first read, of the first file, a voice of the third asks for a chunk far into it: once that read
    // ends, it reads that chunk before it reads ahead of the second and the third.
    constexpr int size = 1024;
    constexpr std::int64_t length = 100 * size;
    auto readLog = std::make_shared<ReadLog>();
    std::atomic<std::uint64_t> blocks { 1 };
    std::vector<std::shared_ptr<engine::AudioFile>> files;

    for (int which = 0; which < 3; ++which)
    {
        files.push_back (std::make_shared<engine::AudioFile> (
            std::make_unique<LoggedReader> (readLog, which, length, size), nullptr,
            engine::AudioFile::Shape { .chunkSamples = size, .shortSeconds = 0.0, .aheadSeconds = 0.5, .readByVoices = true }));
        files.back()->playLive (blocks);
    }

    // All three added before any has anything to read, so that the reading thread's rounds hold them all.
    readLog->gate.reset();
    engine::FileReader reader;

    for (const auto& file : files)
        reader.add (file);

    for (const auto& file : files)
        file->beginReading (0);

    REQUIRE (phazite::test::runTimersUntil ([&readLog] { return readLog->waiting.load() == 1; }));
    files[2]->ask (60 * size);
    readLog->gate.signal();
    reader.waitUntilCaughtUp();

    const std::scoped_lock held (readLog->lock);
    REQUIRE (readLog->reads.size() >= 3);
    CHECK (readLog->reads[0] == std::pair<int, std::int64_t> (0, 0));
    CHECK (readLog->reads[1] == std::pair<int, std::int64_t> (2, 60));

    for (const auto& file : files)
        file->endReading();
}

TEST_CASE ("The bytes an instrument's recordings hold past their heads are counted as chunks come and go: the same as each "
           "chunk looked at, after reads, let-gos and a failure")
{
    // Two recordings of one instrument, two voices on each, a loop on one; then the voices end and their chunks are let go;
    // then one file fails under a new voice.
    constexpr std::int64_t length = 30 * chunk;
    auto counts = std::make_shared<RecordingFile::Counts>();
    auto files = std::make_shared<engine::OpenFiles> (64);
    auto first = makeRecording (2, length, { { 0, chunk }, { 10 * chunk, chunk } }, files, counts);
    auto second = makeRecording (1, length, { { 0, 2 * chunk } }, files, counts);
    Live live;
    live.play (*first.file);
    live.play (*second.file);

    const auto walked = [&]
    { return first.file->countBytesHeld() - first.file->getBytesKept() + second.file->countBytesHeld() - second.file->getBytesKept(); };

    const auto readFor = [&] (int numBlocks, std::int64_t from)
    {
        for (int block = 0; block < numBlocks; ++block)
        {
            live.block (
                [&]
                {
                    const auto at = from + (std::int64_t) block * blockSize;
                    readsAsRecorded (*first.file, 0, at, blockSize);
                    readsAsRecorded (*first.file, 1, 10 * chunk + at, blockSize);
                    readsAsRecorded (*second.file, 0, at, blockSize);
                    first.file->expect (20 * chunk, 25 * chunk);
                });
        }
    };

    CHECK (counts->bytesReading.load() == 0);
    first.file->beginReading (0);
    first.file->beginReading (10 * chunk);
    second.file->beginReading (0);
    second.file->beginReading (3 * chunk);
    readFor (200, 0);
    live.reader.waitUntilCaughtUp();
    CHECK (counts->bytesReading.load() > 0);
    CHECK (counts->bytesReading.load() == walked());
    CHECK (first.file->getBytesReading() + second.file->getBytesReading() == walked());

    // Ended: what was read ahead of them is let go of.
    for (int voice = 0; voice < 2; ++voice)
    {
        first.file->endReading();
        second.file->endReading();
    }

    live.block ([] {});
    live.reader.waitUntilCaughtUp();
    CHECK (counts->bytesReading.load() == 0);
    CHECK (walked() == 0);

    // The second's file gone while a voice reads it: the next read fails, and what it read before is counted as held until
    // the voice ends.
    second.file->beginReading (0);
    readFor (20, 0);
    live.reader.waitUntilCaughtUp();
    REQUIRE (second.file->getBytesReading() > 0);
    second.disk->gone = true;
    readFor (100, 20 * blockSize);
    live.reader.waitUntilCaughtUp();
    CHECK (second.file->isFailed());
    CHECK (counts->bytesReading.load() == walked());
    second.file->endReading();
    live.block ([] {});
    live.reader.waitUntilCaughtUp();
    CHECK (counts->bytesReading.load() == walked());
    CHECK (counts->bytesReading.load() == 0);
}

TEST_CASE ("The reading thread finds a file added again among an instrument's thousands in as many comparisons as their "
           "logarithm, not their number")
{
    // Each of 2,000 recordings added as it plays live, then all of them again: a file is found by its serial (a list looked
    // through would take 2,000 x 2,000 / 2 comparisons for the first, as many again for the second).
    constexpr int numFiles = 2000;
    engine::FileReader reader;
    auto disk = std::make_shared<Disk>();
    std::vector<std::shared_ptr<engine::AudioFile>> files;

    for (int i = 0; i < numFiles; ++i)
        files.push_back (std::make_shared<engine::AudioFile> (
            std::make_unique<DiskReader> (disk, 1, chunk), nullptr,
            engine::AudioFile::Shape { .chunkSamples = (int) chunk, .shortSeconds = 0.0, .aheadSeconds = 1.0, .readByVoices = true }));

    for (int pass = 0; pass < 2; ++pass)
        for (const auto& file : files)
            reader.add (file);

    // About log2 (2,000) = 11 comparisons to find each and one to tell it found, twice as many where a debug build's map
    // checks its order as it compares (measured 2026-12-07: 103,359 for the 4,000 adds in MSVC's debug build): under 50
    // an add, where a list looked through takes 6,000,000 comparisons.
    INFO ("comparisons: " << reader.countComparisons());
    CHECK (reader.countComparisons() < (std::uint64_t) (50 * 2 * numFiles));
}
