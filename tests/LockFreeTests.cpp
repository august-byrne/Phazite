// SPDX-License-Identifier: AGPL-3.0-or-later
// The engine's lock-free parts raced on real threads: the queue that live notes come through from any thread
// (EventQueue.h), the handover of what the audio thread plays (Handover.h) and what frees what it replaces once no block
// can hold it (devices/core/Retiring.h), an audio file's chunks let go of (AudioFile.h), the playhead's stamps (PlayheadClock.h),
// the transport the message thread asks for (Engine.h), a device's sample tap made as a display listens (SampleTap.h) and a
// dynamics device's trail (LevelTrail.h), and the sounds the synth, the sampler and the drum sampler let go of once the
// audio thread can't be reading them, and the models of the Amp's captures (devices/amp/CaptureStage.h); a song's state
// (song/base/internal/SongState.h) written on another thread while the
// song changes; and the song's values (song/base/internal/Immer.h) built and dropped on several threads at once.
// Each race runs a fixed count of operations, never for a time, and waits only for what the other threads do, so that it
// says the same on one core as on many; ThreadSanitizer (linux-tsan) sees each access the threads share. What a thread
// finds wrong it counts, and the test thread checks the counts once the threads have ended (doctest's checks are the test
// thread's).
#include "RandomEdits.h"
#include "ReferenceDiff.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestInstruments.h"
#include "TestSong.h"
#include "TreeForm.h"
#include "UiTestHelpers.h"
#include "devices/amp/Capture.h"
#include "devices/amp/CaptureStage.h"
#include "devices/core/LevelTrail.h"
#include "devices/core/Retiring.h"
#include "devices/core/SampleTap.h"
#include "devices/drums/DrumSampler.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "engine/audio/AudioFile.h"
#include "engine/audio/FileReader.h"
#include "engine/audio/RecordingFile.h"
#include "engine/core/Engine.h"
#include "engine/core/EventQueue.h"
#include "engine/core/Handover.h"
#include "engine/core/PlayheadClock.h"
#include "engine/core/RenderAhead.h"
#include "engine/nodes/AheadSound.h"
#include "engine/nodes/DeviceNode.h"
#include "engine/nodes/LevelMeter.h"
#include "player/devices/internal/SamplerInstruments.h"
#include "player/engine/internal/MidiTap.h"
#include "song/base/internal/Devices.h"
#include "song/base/internal/Immer.h"
#include "song/base/internal/Schema.h"
#include "song/base/internal/SongState.h"
#include "song/base/internal/SongText.h"
#include "song/base/internal/WholeState.h"
#include "song/commands/internal/Undo.h"
#include "song/project/ProjectContext.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"
#include "song/versions/internal/SongDiff.h"
#include "song/versions/internal/SongPieces.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace
{
namespace engine = phazite::engine;

// What a producer pushes: which producer, its how-manyth push, and a sum of both, so that a value torn between two
// pushes shows.
struct Pushed
{
    std::uint32_t producer = 0, index = 0;
    std::uint64_t sum = 0;

    static std::uint64_t sumOf (std::uint32_t producer, std::uint32_t index) noexcept
    {
        return (((std::uint64_t) producer << 32) | index) ^ 0x9e3779b97f4a7c15ull;
    }
};
} // namespace

TEST_CASE ("The event queue holds as many as its size, drops what comes when it is full, and gives them back in order round and round")
{
    engine::EventQueue<Pushed, 8> queue;
    Pushed taken;
    CHECK_FALSE (queue.pop (taken));

    std::uint32_t pushed = 0, popped = 0;

    // Filled, emptied by a few, filled again: each cell taken round many times.
    for (int round = 0; round < 100; ++round)
    {
        while (queue.push ({ 0, pushed, Pushed::sumOf (0, pushed) }))
            ++pushed;

        CHECK (pushed - popped == 8u);

        for (int i = 0; i < 3 + round % 5; ++i)
        {
            REQUIRE (queue.pop (taken));
            CHECK (taken.index == popped);
            CHECK (taken.sum == Pushed::sumOf (0, popped));
            ++popped;
        }
    }

    while (queue.pop (taken))
    {
        CHECK (taken.index == popped);
        ++popped;
    }

    CHECK (popped == pushed);
}

TEST_CASE (
    "The event queue raced by four producers and a taker loses nothing, doubles nothing, tears nothing, and keeps each producer's order")
{
    static constexpr std::uint32_t producers = 4, pushesEach = 50000;
    engine::EventQueue<Pushed, 1024> queue;
    std::atomic<int> started { 0 };
    std::vector<std::thread> threads;

    for (std::uint32_t p = 0; p < producers; ++p)
    {
        threads.emplace_back (
            [&queue, &started, p]
            {
                ++started;

                while (started.load() < (int) producers + 1)
                    std::this_thread::yield();

                // A full queue drops what comes: pushed again until it is taken.
                for (std::uint32_t i = 0; i < pushesEach; ++i)
                    while (! queue.push ({ p, i, Pushed::sumOf (p, i) }))
                        std::this_thread::yield();
            });
    }

    // The taker, as the audio thread takes: each producer's next, and nothing more once all are taken.
    std::array<std::uint32_t, producers> next {};
    int wrongOrder = 0, torn = 0, unknown = 0;
    std::uint32_t takenCount = 0;
    ++started;

    while (takenCount < producers * pushesEach)
    {
        Pushed taken;

        if (! queue.pop (taken))
        {
            std::this_thread::yield();
            continue;
        }

        ++takenCount;

        if (taken.producer >= producers)
        {
            ++unknown;
            continue;
        }

        if (taken.sum != Pushed::sumOf (taken.producer, taken.index))
            ++torn;

        if (taken.index != next[taken.producer])
            ++wrongOrder;

        next[taken.producer] = taken.index + 1;
    }

    for (auto& thread : threads)
        thread.join();

    Pushed extra;
    CHECK_FALSE (queue.pop (extra)); // nothing doubled after the last
    CHECK (unknown == 0);
    CHECK (torn == 0);
    CHECK (wrongOrder == 0); // so none lost or doubled either: each producer's came 0, 1, 2... to the last

    for (const auto n : next)
        CHECK (n == pushesEach);
}

namespace
{
// What the handover hands: its number, and, apart from it, whether each number is alive, so that the audio thread can
// see that what it holds wasn't freed under it.
struct Given
{
    [[maybe_unused]] static constexpr std::uint8_t notMade = 0, alive = 1, freed = 2, freedTwice = 3;

    explicit Given (std::uint64_t n, std::vector<std::atomic<std::uint8_t>>& s)
        : number (n),
          states (s)
    {
        states[(size_t) number].store (alive);
    }

    ~Given()
    {
        auto& state = states[(size_t) number];
        state.store (state.load() == alive ? freed : freedTwice);
    }

    const std::uint64_t number;
    std::vector<std::atomic<std::uint8_t>>& states;

    Given (const Given&) = delete;
    Given& operator= (const Given&) = delete;
};
} // namespace

TEST_CASE ("What a load makes, written once on its thread, is read whole by another once it is there, never in part")
{
    // As an instrument's load publishes what it made (SamplerInstruments.h: WrittenOnce): a value of several parts, one of
    // them on the heap, each written once by one thread while another reads each as soon as it says it is there.
    struct Made
    {
        std::int64_t number = 0, twice = 0;
        std::shared_ptr<const std::string> text {};
    };

    static constexpr int count = 20000;
    std::vector<phazite::WrittenOnce<Made>> made ((size_t) count);
    std::atomic<int> started { 0 };

    std::thread writer (
        [&]
        {
            ++started;

            while (started.load() < 2)
                std::this_thread::yield();

            for (int i = 0; i < count; ++i)
                made[(size_t) i].write ({ i, 2 * i, std::make_shared<const std::string> (std::to_string (i)) });
        });

    ++started;
    int torn = 0;

    for (int i = 0; i < count; ++i)
    {
        const Made* read = nullptr;

        while ((read = made[(size_t) i].read()) == nullptr)
            std::this_thread::yield();

        if (read->number != i || read->twice != 2 * i || read->text == nullptr || *read->text != std::to_string (i))
            ++torn;
    }

    writer.join();
    CHECK (torn == 0);
}

TEST_CASE ("The handover raced: the audio thread's blocks never hold what was freed, and take what was given in order, the last at the end")
{
    static constexpr std::uint64_t gives = 20000;
    std::vector<std::atomic<std::uint8_t>> states (gives + 1);
    engine::Handover<Given> handover;
    std::atomic<bool> allGiven { false };
    std::atomic<int> started { 0 };

    // The message thread's part: gives each number in turn, and after some of them frees what the audio thread has finished
    // with.
    std::thread giver (
        [&]
        {
            ++started;

            while (started.load() < 2)
                std::this_thread::yield();

            for (std::uint64_t n = 1; n <= gives; ++n)
            {
                handover.give (std::make_unique<Given> (n, states));

                if (n % 3 == 0)
                    handover.freePassed();
            }

            allGiven = true;
        });

    // The audio thread's: a block after another until the last is given and taken, each looking at what it holds as it
    // starts and as it ends.
    int freedWhileHeld = 0, wentBack = 0;
    std::uint64_t latest = 0, blocks = 0;
    ++started;

    for (;;)
    {
        const auto lastGiven = allGiven.load();

        {
            const engine::Handover<Given>::Block block { handover };
            ++blocks;

            if (const auto* held = block.get())
            {
                const auto number = held->number;

                if (number < latest)
                    ++wentBack;

                latest = number;

                if (states[(size_t) number].load() != Given::alive)
                    ++freedWhileHeld;

                // A while in the block, as a block takes, during which the giver goes on.
                for (int i = 0; i < 50; ++i)
                    if (held->number != number)
                        ++freedWhileHeld;

                if (states[(size_t) number].load() != Given::alive)
                    ++freedWhileHeld;
            }
        }

        if (lastGiven && latest == gives)
            break;
    }

    giver.join();
    CHECK (freedWhileHeld == 0);
    CHECK (wentBack == 0);
    CHECK (latest == gives);
    CHECK (blocks > 0);

    // The last stays given; the others were freed once each (some may wait for a next give), and nothing twice.
    handover.give (nullptr);
    handover.freeReplaced();

    int notFreed = 0, twice = 0;

    for (std::uint64_t n = 1; n <= gives; ++n)
    {
        const auto state = states[(size_t) n].load();
        notFreed += state != Given::freed ? 1 : 0;
        twice += state == Given::freedTwice ? 1 : 0;
    }

    CHECK (notFreed == 0);
    CHECK (twice == 0);
}

TEST_CASE ("The handover raced with keeps: what the audio thread keeps playing past what was given since is never freed under it")
{
    // As the engine keeps a plan while what goes out fades out across a plan whose delay compensation changed: every so
    // many blocks, the audio thread keeps what it took for the next few blocks, saying so in each, while the giver goes on.
    static constexpr std::uint64_t gives = 20000;
    std::vector<std::atomic<std::uint8_t>> states (gives + 1);
    engine::Handover<Given> handover;
    std::atomic<bool> allGiven { false };
    std::atomic<int> started { 0 };

    std::thread giver (
        [&]
        {
            ++started;

            while (started.load() < 2)
                std::this_thread::yield();

            for (std::uint64_t n = 1; n <= gives; ++n)
                handover.give (std::make_unique<Given> (n, states));

            allGiven = true;
        });

    int freedWhileKept = 0, keeps = 0;
    std::uint64_t latest = 0, blocks = 0, keptNumber = 0;
    const Given* kept = nullptr;
    int keeping = 0; // blocks left to keep it for
    ++started;

    for (;;)
    {
        const auto lastGiven = allGiven.load();

        {
            const engine::Handover<Given>::Block block { handover };
            ++blocks;

            // As the engine does, what it kept before is looked at before this block says what it keeps (choosePlan()
            // reads the plan it played, then keep()): it must be there still.
            if (keeping > 0 && states[(size_t) keptNumber].load() != Given::alive)
                ++freedWhileKept;

            const auto* playing = keeping > 0 ? kept : block.get();
            block.keep (playing);

            if (playing != nullptr)
            {
                const auto number = keeping > 0 ? keptNumber : playing->number;
                latest = std::max (latest, block.get() != nullptr ? block.get()->number : 0);

                for (int i = 0; i < 50; ++i)
                    if (states[(size_t) number].load() != Given::alive)
                        ++freedWhileKept;

                if (keeping > 0)
                {
                    --keeping;
                }
                else if (blocks % 7 == 0)
                {
                    kept = playing;
                    keptNumber = number;
                    keeping = 5;
                    ++keeps;
                }
            }
        }

        if (lastGiven && latest == gives && keeping == 0)
            break;
    }

    giver.join();
    CHECK (freedWhileKept == 0);
    CHECK (keeps > 0);

    // Nothing kept any more: the others were freed once each, and nothing twice.
    handover.give (nullptr);
    handover.freeReplaced();
    int notFreed = 0, twice = 0;

    for (std::uint64_t n = 1; n <= gives; ++n)
    {
        const auto state = states[(size_t) n].load();
        notFreed += state != Given::freed ? 1 : 0;
        twice += state == Given::freedTwice ? 1 : 0;
    }

    CHECK (notFreed == 0);
    CHECK (twice == 0);
}

TEST_CASE ("What is retired goes once the count has moved on by its margin, but what is spared, and all of it when asked")
{
    std::vector<std::atomic<std::uint8_t>> states (5);
    phazite::devices::Retiring<std::unique_ptr<Given>> retiring;
    retiring.retire (std::make_unique<Given> (1, states), 10, 2);
    retiring.retire (std::make_unique<Given> (2, states), 11, 2);
    retiring.retire (std::make_unique<Given> (3, states), 11, 1);
    retiring.retire (std::make_unique<Given> (4, states), 50, 2);

    const auto stateOf = [&states] (int n) { return states[(size_t) n].load(); };
    retiring.freePassed (11);
    CHECK (retiring.size() == 4u);

    // At 12, the first and the third are due, but the first is spared.
    retiring.freePassed (12, [] (const std::unique_ptr<Given>& old) { return old->number == 1; });
    CHECK (stateOf (1) == Given::alive);
    CHECK (stateOf (2) == Given::alive);
    CHECK (stateOf (3) == Given::freed);

    retiring.freePassed (13);
    CHECK (stateOf (1) == Given::freed);
    CHECK (stateOf (2) == Given::freed);
    CHECK (stateOf (4) == Given::alive);
    CHECK (retiring.size() == 1u);

    retiring.freeAll();
    CHECK (stateOf (4) == Given::freed);
    CHECK (retiring.size() == 0u);
}

namespace
{
// What the race below retires: a number in an array the test holds until it ends, whose deleter only marks it freed, so
// that whatever the margin, every read of it is of memory that is there, and the race rests on the states alone.
struct MarkFreed
{
    std::vector<std::atomic<std::uint8_t>>* states = nullptr;

    void operator() (const std::uint64_t* number) const noexcept
    {
        auto& state = (*states)[(size_t) *number];
        state.store (state.load() == Given::alive ? Given::freed : Given::freedTwice);
    }
};

using MarkedNumber = std::unique_ptr<const std::uint64_t, MarkFreed>;
} // namespace

TEST_CASE ("What is retired raced: the audio thread's blocks never hold what was freed, and each is freed once")
{
    // The owner swaps the pointer the audio thread reads as the helper says (devices/core/Retiring.h): what the count has
    // passed freed, the pointer changed, then the count read for what it replaced; the audio thread takes the pointer as
    // each block starts, looks at what it took a while, and counts the block as it ends. Everything is sequentially
    // consistent, as in engine::Handover. What it shows: a margin of 0, or the count read before the pointer's change,
    // frees what a block holds. What it can't: that 2 is needed rather than 1, which this order makes exact.
    static constexpr std::uint64_t swaps = 20000;
    std::vector<std::atomic<std::uint8_t>> states (swaps + 1);
    std::vector<std::uint64_t> numbers (swaps + 1);

    for (std::uint64_t n = 0; n <= swaps; ++n)
        numbers[(size_t) n] = n;

    phazite::devices::Retiring<MarkedNumber> retiring;
    MarkedNumber current;
    std::atomic<const std::uint64_t*> playing { nullptr };
    std::atomic<std::uint64_t> blocksFinished { 0 };
    std::atomic<bool> allSwapped { false };
    std::atomic<int> started { 0 };

    std::thread owner (
        [&]
        {
            ++started;

            while (started.load() < 2)
                std::this_thread::yield();

            for (std::uint64_t n = 1; n <= swaps; ++n)
            {
                retiring.freePassed (blocksFinished.load());
                states[(size_t) n].store (Given::alive);
                MarkedNumber next (&numbers[(size_t) n], MarkFreed { &states });
                playing.store (next.get());

                if (current != nullptr)
                    retiring.retire (std::move (current), blocksFinished.load(), 2);

                current = std::move (next);
            }

            allSwapped = true;
        });

    int freedWhileHeld = 0;
    std::uint64_t latest = 0;
    ++started;

    for (;;)
    {
        const auto lastSwapped = allSwapped.load();

        if (const auto* held = playing.load())
        {
            latest = *held;

            for (int i = 0; i < 50; ++i)
                if (states[(size_t) latest].load() != Given::alive)
                    ++freedWhileHeld;
        }

        blocksFinished.fetch_add (1);

        if (lastSwapped && latest == swaps)
            break;
    }

    owner.join();
    CHECK (freedWhileHeld == 0);
    CHECK (latest == swaps);

    // Stopped: the rest go at once, the last one given with them; each once.
    playing.store (nullptr);
    retiring.freeAll();
    current = nullptr;
    int notFreed = 0, twice = 0;

    for (std::uint64_t n = 1; n <= swaps; ++n)
    {
        const auto state = states[(size_t) n].load();
        notFreed += state != Given::freed ? 1 : 0;
        twice += state == Given::freedTwice ? 1 : 0;
    }

    CHECK (notFreed == 0);
    CHECK (twice == 0);
}

namespace
{
// A long file whose every sample tells its place in the file (no two chunks hold the same value at the same place in them),
// so that a sample read from a chunk freed, its memory made again for another place, shows.
class PlacesReader final : public engine::SampleReader
{
public:
    int getNumChannels() const override { return 1; }
    double getSampleRate() const override { return 1000.0; }
    std::int64_t getLength() const override { return 40 * (std::int64_t) engine::AudioFile::chunkSamples; }

    static float at (std::int64_t sample) noexcept { return (float) (sample % 32749 + 1) / 65536.0f; }

    bool read (juce::AudioBuffer<float>& buffer, std::int64_t start, int numSamples) override
    {
        for (int i = 0; i < numSamples; ++i)
            buffer.setSample (0, i, at (start + i));

        return true;
    }
};
} // namespace

TEST_CASE ("An audio file's chunks let go of raced: the audio thread's blocks never read a chunk once it is freed")
{
    // The reading thread reads ahead of where the file plays and lets go of what is far from it (AudioFile::readNext());
    // the audio thread plays a place in it a block at a time, every tenth block somewhere else (where a chunk may be let go
    // of just then), and every fiftieth moves on, waiting until where it moves to is read; it counts each block as it ends,
    // as the engine does. A block reads what it took over and over before it counts itself: a chunk freed under it, its
    // memory made again for another place, shows another place's samples (and AddressSanitizer sees the read).
    static constexpr int blocks = 20000;
    static constexpr int blockLength = 64;
    constexpr auto chunkSamples = engine::AudioFile::chunkSamples;
    std::atomic<std::uint64_t> played { 0 };
    engine::AudioFile file (std::make_unique<PlacesReader>(), &played);
    const auto numChunks = (std::uint32_t) (file.getLength() / chunkSamples);
    std::atomic<bool> done { false };
    int lettingsGo = 0; // the reading thread's, read once it has ended

    std::thread reading (
        [&]
        {
            while (! done.load())
            {
                const auto held = file.countChunksHeld();

                if (! file.readNext())
                {
                    lettingsGo += file.countChunksHeld() < held ? 1 : 0;
                    std::this_thread::yield();
                }
            }
        });

    std::uint32_t seed = 12345;
    const auto next = [&seed]
    {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 8;
    };

    int wrong = 0;
    std::uint32_t at = 0;

    for (int block = 0; block < blocks; ++block)
    {
        if (block % 50 == 0)
        {
            at = next() % numChunks;

            for (auto count = 1; file.getSamples (0, (std::int64_t) at * chunkSamples, count) == nullptr; count = 1)
                std::this_thread::yield();
        }

        const auto chunk = block % 10 == 9 ? next() % numChunks : at;
        const auto start = (std::int64_t) chunk * chunkSamples + (std::int64_t) (next() % (std::uint32_t) (chunkSamples - blockLength));
        auto count = blockLength;

        if (const auto* samples = file.getSamples (0, start, count))
            for (int pass = 0; pass < 20; ++pass)
                for (int i = 0; i < count; ++i)
                    wrong += juce::exactlyEqual (samples[i], PlacesReader::at (start + i)) ? 0 : 1;

        played.fetch_add (1);
    }

    done = true;
    reading.join();
    CHECK (wrong == 0);
    CHECK (lettingsGo > 0);
}

TEST_CASE ("An instrument's recording read from disk raced: voices on two audio threads begin, read and end while the reading "
           "thread reads ahead of them and lets go, and none reads a chunk once it is freed")
{
    // The recording's reading thread (engine/audio/FileReader.h) reads ahead of where voices read it and lets go of what
    // none reads (engine/audio/RecordingFile.h); two threads play blocks together, as the engine's audio thread and a worker
    // do, each with voices of its own that begin at random places (its heads, or anywhere), read on, and end; the blocks
    // counted once both are done with each, as the engine counts them; every hundredth block the reading thread catches up.
    // A block reads what it took over and over: a chunk freed under it, its memory made again for another place, shows
    // another place's samples (and AddressSanitizer sees the read). What isn't read yet gives nothing, and is counted late.
    static constexpr int blocks = 6000;
    static constexpr int blockLength = 64;
    static constexpr int voicesEach = 3;
    constexpr auto chunkSamples = (std::int64_t) engine::RecordingFile::chunkSamples;
    std::atomic<std::uint64_t> played { 0 };
    const auto counts = std::make_shared<engine::RecordingFile::Counts>();
    const auto open = []() -> std::unique_ptr<engine::SampleReader> { return std::make_unique<PlacesReader>(); };
    const std::vector<engine::RecordingFile::Head> heads { { 0, chunkSamples }, { 17 * chunkSamples + 5, chunkSamples } };
    const auto file = engine::RecordingFile::make (open(), open, std::make_shared<engine::OpenFiles> (4), counts, heads, nullptr);
    REQUIRE (file != nullptr);
    const auto length = file->getLength();
    std::atomic<int> wrong { 0 };

    {
        engine::FileReader reader;
        file->playLive (reader, played);
        std::barrier together (2,
                               [&]() noexcept
                               {
                                   if (played.fetch_add (1) % 100 == 99)
                                       reader.waitUntilCaughtUp();
                               });

        const auto play = [&] (std::uint32_t seed)
        {
            const auto next = [&seed]
            {
                seed = seed * 1664525u + 1013904223u;
                return seed >> 8;
            };

            std::array<std::int64_t, voicesEach> at {};
            std::array<bool, voicesEach> reading {};

            for (int block = 0; block < blocks; ++block)
            {
                for (int v = 0; v < voicesEach; ++v)
                {
                    auto& place = at[(size_t) v];

                    // Ended, at its end or at random; one that isn't reading begins, at a head or anywhere.
                    if (reading[(size_t) v] && (place + blockLength >= length || next() % 300 == 0))
                    {
                        file->endReading();
                        reading[(size_t) v] = false;
                    }

                    if (! reading[(size_t) v])
                    {
                        const auto choice = next() % 3;
                        place = choice == 0   ? 0
                                : choice == 1 ? 17 * chunkSamples + 5
                                              : (std::int64_t) (next() % (std::uint32_t) (length - blockLength));
                        file->beginReading (place);
                        reading[(size_t) v] = true;
                    }

                    for (auto done = 0; done < blockLength;)
                    {
                        auto count = blockLength - done;
                        const auto* samples = file->getSamples (0, place + done, count);

                        if (samples == nullptr)
                            break;

                        for (int pass = 0; pass < 8; ++pass)
                            for (int i = 0; i < count; ++i)
                                if (! juce::exactlyEqual (samples[i], PlacesReader::at (place + done + i)))
                                    wrong.fetch_add (1);

                        done += count;
                    }

                    place += blockLength;
                }

                together.arrive_and_wait();
            }

            for (int v = 0; v < voicesEach; ++v)
                if (reading[(size_t) v])
                    file->endReading();
        };

        std::thread worker (play, 777u);
        play (12345u);
        worker.join();

        // None reads it: once the reading thread has looked again, it holds its heads alone.
        played.fetch_add (1);
        reader.waitUntilCaughtUp();
        CHECK (file->countBytesHeld() == file->getBytesKept());
    }

    CHECK (wrong.load() == 0);
    CHECK (engine::RecordingFile::countReading() == 0);
    CHECK (counts->failed.load() == 0);
}

namespace
{
// A plan at 48 kHz of a track and the master, its delay compensation numbered, for the engine raced below.
std::unique_ptr<engine::Plan> makeRacedPlan (std::uint64_t alignment, const std::shared_ptr<engine::StripState>& track,
                                             const std::shared_ptr<engine::StripState>& master)
{
    auto plan = std::make_unique<engine::Plan>();
    plan->tempo = engine::TempoMap ({ { 0.0, 120.0 } }, { { 0.0, 4, 4 } }, 48000.0);
    plan->maximumBlockSize = 64;
    plan->alignment = alignment;
    engine::Plan::Strip first, last;
    first.id = 1;
    first.state = track;
    last.state = master;
    last.inputs.push_back ({ 0, std::make_shared<engine::Delay> ((int) alignment % 300) });
    plan->strips.push_back (std::move (first));
    plan->strips.push_back (std::move (last));
    return plan;
}
} // namespace

TEST_CASE ("The engine raced: plans that realign given and dropped while blocks play, as the playback host lets go of them")
{
    // The message thread gives plan after plan, each lining its paths up otherwise (which the engine fades across, keeping
    // the plan before meanwhile), and now and then lets go of them all as the playback host does (no plan, two blocks, then
    // dropPlans()); the audio thread plays meanwhile. dropPlans() wrote what the audio thread reads and writes (the plan it
    // played, the fade): ThreadSanitizer saw the race (the review of known bug 167); now it only counts the drop.
    static constexpr int gives = 3000;
    engine::Engine player;
    player.prepare (48000.0, 64);
    auto track = std::make_shared<engine::StripState>(), master = std::make_shared<engine::StripState>();
    track->prepare (48000.0, 64);
    master->prepare (48000.0, 64);
    player.setPlan (makeRacedPlan (0, track, master));
    player.play();
    std::atomic<bool> done { false };

    std::thread audio (
        [&]
        {
            juce::AudioBuffer<float> block (2, 64);

            while (! done.load())
                player.process (block.getArrayOfWritePointers(), 2, 64);
        });

    for (int n = 1; n <= gives; ++n)
    {
        if (n % 100 == 0)
        {
            player.setPlan (nullptr);
            const auto from = player.getBlocksPlayed().load();

            while (player.getBlocksPlayed().load() < from + 2)
                std::this_thread::yield();

            player.dropPlans();
        }

        player.setPlan (makeRacedPlan ((std::uint64_t) n, track, master));

        // A few blocks now and then, so that some fades run out and some plans come during them.
        if (n % 7 == 0)
            for (const auto from = player.getBlocksPlayed().load(); player.getBlocksPlayed().load() < from + 3;)
                std::this_thread::yield();
    }

    done = true;
    audio.join();
    player.dropPlans();
    CHECK (player.getBlocksPlayed().load() > 0);
}

namespace
{
// What the audio thread plays below: a delay, as long as it is.
struct RacedDelay
{
    std::shared_ptr<engine::Delay> delay;
    int length = 0;
};
} // namespace

TEST_CASE (
    "A delay's ring raced: one made in place of a shorter one reads the past from that one until it holds its own, and is let go of meanwhile")
{
    // The message thread makes delay after delay, each on a ring of its own that takes the place of the one before (as a
    // delay compensation that grows makes one), half of them fading in, and lets go of the old rings once they are done
    // with; the audio thread plays a count through whichever it was given last, reading what predates each ring from the
    // rings before it, and now and then starts it from silence (a reset, as a jump makes, of a ring not yet done with the
    // one before). Each sample that comes out is the count so many samples before, or nothing (while a ring doesn't hold
    // that much of the past, or after a reset), or the count faded in: never a sample of another, or one torn; and a
    // block's work is no more than the block, whatever the rings hold. Each delay holds the one it takes the place of until
    // it has played, and the message thread lets go of it then: before a delay plays, how much further back it reads than
    // the one played last (the engine's hold across a leave) is exactly that, however many were given meanwhile.
    static constexpr int gives = 5000;
    engine::Handover<RacedDelay> handover;
    std::atomic<bool> allGiven { false };
    int wrong = 0, exact = 0, overworked = 0, wrongGrowth = 0;

    std::thread giver (
        [&]
        {
            std::shared_ptr<engine::DelayLine> line;
            std::shared_ptr<engine::Delay> delay;

            for (int n = 1; n <= gives; ++n)
            {
                if (line != nullptr)
                    line->letGoOfTheOld(); // the one before, once done with, as each plan compiled does

                if (delay != nullptr)
                    delay->letGoOfThePrevious();

                const auto length = 64 + (n % 9) * 40;
                line = std::make_shared<engine::DelayLine> (length + 16, std::move (line));
                auto next = std::make_shared<engine::Delay> (line, length, n % 2 == 0 ? 50 : 0);
                next->takePlaceOf (std::move (delay));
                next->markReadsLeaving(); // (every one: what it plays again is what it grew by)
                delay = next;
                handover.give (std::make_unique<RacedDelay> (RacedDelay { std::move (next), length }));
                line->letGoOfTheOld();
            }

            allGiven = true;
        });

    juce::AudioBuffer<float> in (2, 32), out (2, 32);
    std::int64_t count = 0, blocks = 0;
    const engine::Delay* last = nullptr;
    auto lastLength = -1;

    while (! allGiven.load() || count < 100000)
    {
        const engine::Handover<RacedDelay>::Block block { handover };
        const auto* played = block.get();

        if (played == nullptr)
            continue;

        if (played->delay.get() != last)
        {
            wrongGrowth += played->delay->getGrowth() != (lastLength < 0 ? 0 : std::max (0, played->length - lastLength)) ? 1 : 0;
            last = played->delay.get();
            lastLength = played->length;
        }

        for (int i = 0; i < 32; ++i)
            for (int channel = 0; channel < 2; ++channel)
                in.setSample (channel, i, (float) (count + i + 1));

        if (++blocks % 37 == 0)
            played->delay->reset();

        out.clear();
        played->delay->addDelayed (in.getArrayOfReadPointers(), out.getArrayOfWritePointers(), 32);
        overworked += played->delay->getSamplesTouched() > 2 * 32 ? 1 : 0;
        wrongGrowth += played->delay->getGrowth() != 0 ? 1 : 0; // (it played: none)

        for (int i = 0; i < 32; ++i)
        {
            const auto got = out.getSample (0, i), expected = (float) (count + i + 1 - played->length);
            exact += juce::exactlyEqual (got, expected) ? 1 : 0;
            wrong += got < 0.0f || got > std::max (expected, 0.0f) ? 1 : 0; // nothing before the count began
            wrong += juce::exactlyEqual (out.getSample (1, i), got) ? 0 : 1;
        }

        count += 32;
    }

    giver.join();
    CHECK (wrong == 0);
    CHECK (exact > 0);
    CHECK (overworked == 0);
    CHECK (wrongGrowth == 0);
}

TEST_CASE (
    "The playhead's stamps raced: a reader gets each stamp whole, never one older than it got before, and the beat at a moment from its own block")
{
    // Stamp n: at beat n, n * 8 ms, an eighth of a beat each millisecond, 8 ms long, its run moved on each thousand, its round
    // each seventh, going round in each third; so
    // that 4 ms into it, the playhead is at n + 0.5, exactly.
    static constexpr std::uint64_t stamps = 200000;
    const auto makeStamp = [] (std::uint64_t n)
    {
        return engine::PlayheadStamps::Stamp { (double) n, 8.0 * (double) n,           0.125,
                                               8.0,        (std::uint32_t) (n / 1000), (std::uint32_t) (n / 7),
                                               n % 3 == 0 };
    };

    engine::PlayheadStamps playhead;
    std::atomic<bool> allPublished { false };
    std::atomic<int> started { 0 };

    std::thread writer (
        [&]
        {
            ++started;

            while (started.load() < 2)
                std::this_thread::yield();

            for (std::uint64_t n = 0; n < stamps; ++n)
                playhead.publish (makeStamp (n));

            allPublished = true;
        });

    int torn = 0, wentBack = 0, wrongBeat = 0, reads = 0;
    double latest = -1.0;
    ++started;

    for (bool last = false; ! last;)
    {
        last = allPublished.load();
        const auto stamp = playhead.getLatest();

        if (! stamp.has_value())
            continue; // none yet, or the writer went round the slots meanwhile

        ++reads;
        const auto n = (std::uint64_t) stamp->beat;
        const auto expected = makeStamp (n);

        if (! juce::exactlyEqual (stamp->beat, expected.beat) || ! juce::exactlyEqual (stamp->milliseconds, expected.milliseconds)
            || ! juce::exactlyEqual (stamp->beatsPerMillisecond, expected.beatsPerMillisecond)
            || ! juce::exactlyEqual (stamp->length, expected.length) || stamp->run != expected.run || stamp->round != expected.round
            || stamp->wentRound != expected.wentRound)
            ++torn;

        if (stamp->beat < latest)
            ++wentBack;

        latest = stamp->beat;

        // 4 ms into stamp n: n + 0.5 from that stamp; or, if the writer has gone round its slot since (or a run starts
        // after it), the beat of the oldest later stamp it could read whole; or nothing, if it could read none.
        if (const auto beat = playhead.getBeatAt (expected.milliseconds + 4.0))
        {
            const auto fromItsStamp = juce::exactlyEqual (*beat, stamp->beat + 0.5);
            const auto fromALaterOne = juce::exactlyEqual (*beat, std::floor (*beat)) && *beat > stamp->beat;

            if (! fromItsStamp && ! fromALaterOne)
                ++wrongBeat;
        }
    }

    writer.join();
    CHECK (torn == 0);
    CHECK (wentBack == 0);
    CHECK (wrongBeat == 0);
    CHECK (reads > 0);
    CHECK (juce::exactlyEqual (latest, (double) (stamps - 1))); // the last read after the last was published
}

TEST_CASE (
    "The transport raced: asked to play, stop, jump and return on one thread while the audio thread plays, it ends as last asked, the playhead never shows a beat that wasn't asked for, and a return's place is never taken with another jump's")
{
    // Jumps to whole thousands of beats, from which the blocks played in the race can't take the playhead 60 beats on: locates
    // to even thousands, as starts again (startAgain()) are, returns (returnTo()) to odd ones. What plays holds the place where
    // the song stopped only after a return taken while it was stopped, and so only while the playhead is exactly at a return's
    // beat.
    static constexpr double rate = 48000.0, spacing = 1000.0, reach = 60.0;
    static constexpr int blockSize = 64, blocks = 20000, asks = 20000, reads = 20000, asksPerBlock = 4;
    static_assert (blocks * blockSize / rate * 2.0 < reach); // 120 BPM: two beats a second
    static_assert (asks / asksPerBlock < blocks);            // the asks are over before the blocks are

    engine::Engine player;
    player.prepare (rate, blockSize);
    auto plan = std::make_unique<engine::Plan>();
    plan->tempo = engine::TempoMap ({ { 0.0, 120.0 } }, { { 0.0, 4, 4 } }, rate);
    player.setPlan (std::move (plan));

    const auto isAsked = [] (double beat)
    { return beat >= 0.0 && beat <= 1002.0 * spacing && beat - spacing * std::floor (beat / spacing) <= reach; };

    std::atomic<int> started { 0 }, blocksPlayed { 0 }, groupsAsked { 0 };
    std::atomic<bool> audioDone { false }, askerDone { false };
    const auto startTogether = [&started]
    {
        ++started;

        while (started.load() < 3)
            std::this_thread::yield();
    };

    // The message thread's part: play, stop, jump, return and start again, one in eight of those from a count-in, drawn from a
    // seed, and last a start again without one, which ends any there is. A few asks to each of the audio thread's blocks,
    // landing wherever in it they land, so that it takes the transport in every state the asks leave: asked all at once, as
    // on a machine whose blocks are slow beside its asks, they were over before a handful of blocks had played, and no place
    // was held among those (CI's Linux Debug jobs, 2026-11-20).
    std::thread asker (
        [&]
        {
            startTogether();
            juce::Random random (154);

            for (int i = 0; i < asks; ++i)
            {
                if (i % asksPerBlock == asksPerBlock - 1)
                {
                    // The blocks played are read before the group is counted: read after, the audio thread could have
                    // played every block the new group allows already, and both threads waited for each other for
                    // ever (CI's Linux Clang job, 2026-11-23: the case ran until ctest's time limit).
                    const auto seen = blocksPlayed.load();
                    groupsAsked.fetch_add (1);

                    while (blocksPlayed.load() == seen && ! audioDone.load())
                        std::this_thread::yield();
                }

                switch (random.nextInt (5))
                {
                    case 0:
                        player.locate (spacing * 2.0 * (1 + random.nextInt (500)));
                        break;
                    case 1:
                        player.play();
                        break;
                    case 2:
                        player.returnTo (spacing * (1.0 + 2.0 * random.nextInt (500)));
                        break;
                    case 3:
                        player.startAgain (spacing * 2.0 * (1 + random.nextInt (500)), random.nextInt (8) == 0);
                        break;
                    default:
                        player.stop();
                        break;
                }
            }

            player.startAgain (1000.0 * spacing);
            askerDone = true;
        });

    // The audio thread's: its blocks, and after each whether what plays holds a place, and where the playhead is then. While
    // the asks last it plays no further ahead of them than a few blocks for each group of asks (and a few to begin with):
    // on a machine that gave the asking thread no turn, it had played every block before the first ask, and the race held
    // no place (CI's Windows release build, twice). The asks still land wherever in a block they land.
    static constexpr int blocksPerGroup = 3, blocksAhead = 16;
    static_assert (blocksPerGroup * (asks / asksPerBlock) + blocksAhead < blocks); // every ask is over before the blocks are
    const auto isReturnBeat = [] (double beat)
    { return juce::exactlyEqual (beat - 2.0 * spacing * std::floor (beat / (2.0 * spacing)), spacing); };
    int heldBlocks = 0, heldElsewhere = 0;

    std::thread audio (
        [&]
        {
            startTogether();
            juce::AudioBuffer<float> buffer (2, blockSize);

            for (int i = 0; i < blocks; ++i)
            {
                while (i >= blocksPerGroup * groupsAsked.load() + blocksAhead && ! askerDone.load())
                    std::this_thread::yield();

                player.process (buffer.getArrayOfWritePointers(), 2, blockSize);
                blocksPlayed.fetch_add (1);

                if (const auto place = player.getHeldPlace(); place.held.has_value())
                {
                    ++heldBlocks;

                    if (! isReturnBeat (place.playhead))
                        ++heldElsewhere;
                }
            }

            audioDone = true;
        });

    // The window's: where the playhead is, now and at a moment.
    int notAsked = 0, readsDone = 0;
    double firstNotAsked = 0.0;
    startTogether();

    while (readsDone < reads || ! audioDone.load())
    {
        ++readsDone;

        for (const auto beat : { player.getPlayheadBeat(), player.getPlayheadBeatAt (phazite::devices::Clock::getMilliseconds()) })
        {
            if (! isAsked (beat))
            {
                if (notAsked++ == 0)
                    firstNotAsked = beat;
            }
        }
    }

    asker.join();
    audio.join();
    CAPTURE (firstNotAsked);
    CHECK (notAsked == 0);
    CHECK (heldBlocks > 0); // the race held places
    CHECK (heldElsewhere == 0);

    // As last asked: a start again while it played fades out what sounds and is taken then (in the race, or in the blocks that
    // follow), and it plays from there, holding nothing.
    REQUIRE (player.isPlaying());
    juce::AudioBuffer<float> buffer (2, blockSize);

    for (int i = 0; i < 8; ++i)
        player.process (buffer.getArrayOfWritePointers(), 2, blockSize);

    CHECK_FALSE (player.getHeldPlace().held.has_value());

    // Where the latest block started, a block and a half on (as far as the stamps reach after it).
    const auto latest = [&player] { return player.getPlayheadBeatAt (1.0e12); };
    const auto landed = latest();
    CHECK (landed >= 1000.0 * spacing);
    CHECK (landed <= 1000.0 * spacing + reach);

    for (int i = 0; i < 8; ++i)
        player.process (buffer.getArrayOfWritePointers(), 2, blockSize);

    CHECK (latest() - landed == doctest::Approx (8.0 * blockSize / rate * 2.0));
    const auto stoppedAt = player.getHeldPlace().playhead;

    // Stopped and sent back, it holds where it stopped; then put elsewhere, it stays there, holding nothing.
    player.stop();
    player.returnTo (9.0);
    player.process (buffer.getArrayOfWritePointers(), 2, blockSize);
    CHECK (juce::exactlyEqual (player.getPlayheadBeat(), 9.0));
    REQUIRE (player.getHeldPlace().held.has_value());
    CHECK (juce::exactlyEqual (*player.getHeldPlace().held, stoppedAt));
    player.locate (7.0);
    player.process (buffer.getArrayOfWritePointers(), 2, blockSize);
    player.process (buffer.getArrayOfWritePointers(), 2, blockSize);
    CHECK_FALSE (player.isPlaying());
    CHECK (juce::exactlyEqual (player.getPlayheadBeat(), 7.0));
    CHECK_FALSE (player.getHeldPlace().held.has_value());
}

TEST_CASE ("A take raced: given just before the song is started again, it starts on the sample the song lands on, wherever in a block")
{
    // As Record Again gives it. The audio thread looks for the take only once it has taken the transport, so that a block that
    // takes the jump has the take that waits for it: looked for first, one given in between started a block late. The blocks
    // are longer than the fade before a jump, which so lands in the block that takes it.
    static constexpr double rate = 48000.0, samplesPerBeat = 24000.0; // at 120 BPM
    static constexpr int blockSize = 512, rounds = 40000;
    engine::Engine player;
    player.prepare (rate, blockSize);
    auto plan = std::make_unique<engine::Plan>();
    plan->tempo = engine::TempoMap ({ { 0.0, 120.0 } }, { { 0.0, 4, 4 } }, rate);
    player.setPlan (std::move (plan));
    player.play();
    std::atomic<bool> done { false };

    std::thread audio (
        [&]
        {
            juce::AudioBuffer<float> buffer (2, blockSize);

            while (! done.load())
            {
                player.process (buffer.getArrayOfWritePointers(), 2, blockSize);
                std::this_thread::yield(); // where the two share a core
            }
        });

    // Each asked for as soon as the one before has started, after a while drawn from a seed, wherever in a block that is.
    juce::Random random (102);
    std::atomic<int> waited { 0 };
    int notStarted = 0, elsewhere = 0;

    for (int i = 0; i < rounds; ++i)
    {
        auto recording = std::make_unique<engine::Recording> (std::vector<std::unique_ptr<engine::Recording::Input>>());
        const auto* take = recording.get();
        const auto beat = 4.0 * (1 + random.nextInt (1000));
        recording->startAfterLocate (player.getLocatesTaken(), player.getLocatesAsked() + 1);

        for (auto spins = random.nextInt (500); spins > 0; --spins)
            waited.fetch_add (1);

        player.setRecording (std::move (recording));
        player.startAgain (beat);

        // It starts within a block or two: many more than that, and it never does.
        for (const auto asked = player.getBlocksPlayed().load(); ! take->hasStarted() && player.getBlocksPlayed().load() - asked < 100000;)
            std::this_thread::yield();

        if (! take->hasStarted())
            ++notStarted;
        else if (take->getStartSample() != (std::int64_t) (beat * samplesPerBeat))
            ++elsewhere;
    }

    done = true;
    audio.join();
    CHECK (notStarted == 0);
    CHECK (elsewhere == 0);
}

TEST_CASE ("A device's sample tap raced: made as a display first listens while the audio thread pushes, each pair whole and in order")
{
    // The audio thread pushes pairs, a count up the left and its negative on the right, in blocks, a fixed count of them; the
    // message thread starts listening once it has pushed some (the tap made then, and published to the audio thread through its
    // atomic pointer) and pulls until the audio thread has ended and nothing is left. What the audio thread pushed while
    // nobody listened, and what didn't fit, are dropped; whatever is pulled is whole and in order. The audio thread pushes on
    // past its count until something was pulled, however late a busy machine let the message thread run (a hang's time at
    // most): it once pushed them all before the message thread listened.
    constexpr int blocks = 20000, blockSize = 64;
    phazite::devices::SampleTap tap (4096);
    std::atomic<int> pushedBlocks { 0 };
    std::atomic<bool> audioDone { false }, pulledSome { false };
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds (phazite::test::hangTimeout);

    std::thread audio (
        [&]
        {
            std::array<float, blockSize> lefts {}, rights {};
            auto next = 0;

            // Past its count, a block at a time, giving the core away between them, and no further than a float counts each
            // sample exactly.
            constexpr int mostBlocks = (1 << 24) / blockSize;

            for (int block = 0;
                 block < blocks
                 || (block < mostBlocks && ! pulledSome.load (std::memory_order_acquire) && std::chrono::steady_clock::now() < until);
                 ++block)
            {
                if (block >= blocks)
                    std::this_thread::yield();

                for (int i = 0; i < blockSize; ++i, ++next)
                {
                    lefts[(size_t) i] = (float) next;
                    rights[(size_t) i] = (float) -next;
                }

                tap.push (lefts.data(), rights.data(), blockSize);
                pushedBlocks.store (block + 1, std::memory_order_release);
            }

            audioDone.store (true, std::memory_order_release);
        });

    // Listening only once the audio thread is pushing, as a display opens while the song plays.
    while (pushedBlocks.load (std::memory_order_acquire) < 100 && ! audioDone.load (std::memory_order_acquire))
        std::this_thread::yield();

    tap.setListening (true);
    std::vector<float> lefts (1024), rights (1024);
    auto pulled = 0, torn = 0, outOfOrder = 0;
    auto last = -1.0f;

    for (;;)
    {
        const auto done = audioDone.load (std::memory_order_acquire);
        const auto n = tap.pull (lefts.data(), rights.data(), (int) lefts.size());

        for (int i = 0; i < n; ++i)
        {
            if (! juce::exactlyEqual (rights[(size_t) i], -lefts[(size_t) i]))
                ++torn;

            if (lefts[(size_t) i] <= last)
                ++outOfOrder;

            last = lefts[(size_t) i];
        }

        pulled += n;

        if (n > 0)
            pulledSome.store (true, std::memory_order_release);

        if (done && n == 0)
            break;

        if (n == 0)
            std::this_thread::yield();
    }

    audio.join();
    CHECK (pulled > 0);
    CHECK (torn == 0);
    CHECK (outOfOrder == 0);
    CHECK (last <= (float) (pushedBlocks.load() * blockSize - 1));
}

TEST_CASE ("A dynamics device's trail raced: made as a display first listens while the audio thread adds, each reading whole and in order")
{
    // As the sample tap's race: the audio thread adds samples, a reading's worth at a time each holding the reading's count in
    // every field (half more up), a fixed count of them and on until something was pulled; the message thread listens once it
    // has added some and pulls until it has ended. Whatever is pulled is whole and in order.
    constexpr int readings = 200000;
    phazite::devices::LevelTrail trail;
    trail.prepare (48000.0); // 24 samples a reading
    std::atomic<int> added { 0 };
    std::atomic<bool> audioDone { false }, pulledSome { false };
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds (phazite::test::hangTimeout);

    std::thread audio (
        [&]
        {
            constexpr int mostReadings = 1 << 24;

            for (int reading = 0;
                 reading < readings
                 || (reading < mostReadings && ! pulledSome.load (std::memory_order_acquire) && std::chrono::steady_clock::now() < until);
                 ++reading)
            {
                if (reading >= readings)
                    std::this_thread::yield();

                const auto count = (float) reading;

                if (trail.isListening())
                    for (int i = 0; i < 24; ++i)
                        trail.add (count, count, count, count + 0.5f, count);

                added.store (reading + 1, std::memory_order_release);
            }

            audioDone.store (true, std::memory_order_release);
        });

    while (added.load (std::memory_order_acquire) < 1000 && ! audioDone.load (std::memory_order_acquire))
        std::this_thread::yield();

    trail.setListening (true);
    std::vector<phazite::devices::LevelReading> pulled (512);
    auto total = 0, torn = 0, outOfOrder = 0;
    auto last = -1.0f;

    for (;;)
    {
        const auto done = audioDone.load (std::memory_order_acquire);
        const auto n = trail.pull (pulled.data(), (int) pulled.size());

        for (int i = 0; i < n; ++i)
        {
            const auto& each = pulled[(size_t) i];

            if (! juce::exactlyEqual (each.output, each.input) || ! juce::exactlyEqual (each.down, each.input)
                || ! juce::exactlyEqual (each.heard, each.input) || ! juce::exactlyEqual (each.up, each.input + 0.5f))
                ++torn;

            if (each.input <= last)
                ++outOfOrder;

            last = each.input;
        }

        total += n;

        if (n > 0)
            pulledSome.store (true, std::memory_order_release);

        if (done && n == 0)
            break;

        if (n == 0)
            std::this_thread::yield();
    }

    audio.join();
    CHECK (total > 0);
    CHECK (torn == 0);
    CHECK (outOfOrder == 0);
}

namespace
{
// A device's sounds swapped by another thread as it plays in blocks of one sample, the shortest the runner makes: each
// sound given once, in order, while notes play; and as soon as the device has let go of one, the giver fills it with what
// isn't a number (it still holds it, so the memory is there), so that a read of it after the device let go comes out in what
// it plays. The giver waits for a few blocks to a few hundred between its gives, so that the device takes many of them in the
// middle of a control step, and lets go of some before the next comes. What it finds: how many samples the device played
// that aren't numbers (none), and how many sounds it let go of while it played. A note starts every notesEvery blocks, on
// each of numNotes notes from 48 in turn.
struct Raced
{
    int notNumbers = 0, letGo = 0;
};

template <typename Device, typename SoundPointer, typename Give, typename Poison>
Raced raceSoundSwaps (Device& device, std::vector<SoundPointer>& sounds, std::span<const float> values, Give give, Poison poison,
                      int notesEvery = 64, int numNotes = 24)
{
    std::atomic<std::uint64_t> blocksPlayed { 0 };
    std::atomic<bool> allGiven { false };
    std::atomic<int> letGo { 0 };

    std::thread giver (
        [&]
        {
            std::vector<bool> poisoned (sounds.size(), false);

            for (size_t n = 0; n < sounds.size(); ++n)
            {
                const auto from = blocksPlayed.load();

                while (blocksPlayed.load() < from + 3 + (n * 37) % 200)
                    std::this_thread::yield();

                give (sounds[n]);

                for (size_t each = 0; each < n; ++each)
                {
                    if (! poisoned[each] && sounds[each].use_count() == 1)
                    {
                        poison (*sounds[each]);
                        poisoned[each] = true;
                        ++letGo;
                    }
                }
            }

            allGiven = true;
        });

    juce::AudioBuffer<float> buffer (2, 1);
    Raced raced;

    for (std::uint64_t played = 0; ! allGiven.load() || played == 0; ++played)
    {
        // A note every so often, so that notes start on each sound, and voices are taken for them once all sound; every other
        // one soft, for a sound that has softer hits.
        const auto number = played / (std::uint64_t) notesEvery;
        const phazite::devices::NoteEvent note { phazite::devices::NoteEvent::Type::noteOn, 0, 48 + (int) number % numNotes,
                                                 number % 2 == 0 ? 1.0f : 0.3f };

        buffer.clear();
        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        phazite::devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = 2;
        block.numSamples = 1;
        block.parameters = values;
        block.isPlaying = true;
        block.events = played % (std::uint64_t) notesEvery == 0 ? std::span<const phazite::devices::NoteEvent> (&note, 1)
                                                                : std::span<const phazite::devices::NoteEvent>();
        device.process (block);
        raced.notNumbers += std::isfinite (buffer.getSample (0, 0)) && std::isfinite (buffer.getSample (1, 0)) ? 0 : 1;
        ++blocksPlayed;
    }

    giver.join();
    raced.letGo = letGo.load();
    return raced;
}

std::vector<float> getDefaultValues (const phazite::devices::DeviceInfo& info)
{
    std::vector<float> values;

    for (const auto& parameter : info.parameters)
        values.push_back (parameter.defaultValue);

    return values;
}
} // namespace

TEST_CASE ("The synth's tables swapped as it plays raced: none is let go of while a control step still reads it")
{
    namespace devices = phazite::devices;
    std::vector<std::shared_ptr<const devices::Wavetable>> tables;

    for (int n = 0; n < 200; ++n)
    {
        devices::Wavetable::Harmonics saw;

        for (int h = 1; h <= 64; ++h)
            saw.push_back (std::polar (1.0f / (float) h, (float) n * 0.01f * (float) h));

        tables.push_back (devices::Wavetable::fromHarmonics ("Saw", { saw }));
    }

    devices::Synth synth;
    synth.prepare (48000.0, 1);
    const auto values = getDefaultValues (devices::Synth::info);

    const auto raced = raceSoundSwaps (
        synth, tables, values, [&synth] (const auto& table) { synth.setTable (0, table); },
        [] (const devices::Wavetable& table)
        {
            for (int frame = 0; frame < table.getNumFrames(); ++frame)
            {
                for (int level = 0; level < devices::Wavetable::numLevels; ++level)
                {
                    const auto read = table.getLevel (frame, level);
                    auto* samples = const_cast<float*> (read.samples);

                    for (int i = -1; i < read.length + 2; ++i)
                        samples[i] = std::numeric_limits<float>::quiet_NaN();
                }
            }
        });

    CHECK (raced.notNumbers == 0);
    CHECK (raced.letGo > 100); // most of them, while it played
}

TEST_CASE ("The sampler's sounds swapped as it plays raced: none is let go of while a voice still reads it")
{
    namespace devices = phazite::devices;
    std::vector<std::shared_ptr<const devices::Sampler::Sound>> sounds;

    for (int n = 0; n < 200; ++n)
    {
        auto sound = std::make_shared<devices::Sampler::Sound>();
        sound->sampleRate = 48000.0;
        sound->audio.setSize (1, 48000);

        for (int i = 0; i < sound->audio.getNumSamples(); ++i)
            sound->audio.setSample (0, i, 0.5f * (float) std::sin (0.03 * i + n));

        devices::Sampler::makeOctaves (*sound);
        sounds.push_back (std::move (sound));
    }

    const auto made = std::make_unique<devices::Sampler>(); // on the heap: its 128 voices are large
    auto& sampler = *made;
    sampler.prepare (48000.0, 1);
    const auto values = getDefaultValues (devices::Sampler::info);

    const auto raced = raceSoundSwaps (
        sampler, sounds, values, [&sampler] (const auto& sound) { sampler.setSound (sound); },
        [] (const devices::Sampler::Sound& sound)
        {
            auto& audio = const_cast<juce::AudioBuffer<float>&> (sound.audio);

            for (int i = 0; i < audio.getNumSamples(); ++i)
                audio.setSample (0, i, std::numeric_limits<float>::quiet_NaN());

            for (auto& octave : const_cast<devices::Sampler::Sound&> (sound).octaves)
                for (int i = 0; i < octave.getNumSamples(); ++i)
                    octave.setSample (0, i, std::numeric_limits<float>::quiet_NaN());
        });

    CHECK (raced.notNumbers == 0);
    CHECK (raced.letGo > 100); // most of them, while it played
}

TEST_CASE ("The sampler's first instrument given as it plays raced: the block that takes it takes the memory of the filters past "
           "the 16th voice with it, written whole")
{
    // A sampler in Instrument mode with no instrument, its notes through a comb, plays blocks of 16 samples, each with new
    // notes, while another thread gives it its first instrument after a few blocks to a few dozen; the instrument's filters'
    // memory past the 16th voice is made with it on that thread and handed over by a pointer of its own (Sampler.h), not
    // retired as a sound is. What it finds, in many rounds, each on a new sampler: no block plays the instrument on fewer than
    // the 128 voices and places (the memory taken with it, in the same block), they never go back to the 32 of the other
    // modes, and nothing played isn't a number. Under ThreadSanitizer, a read of the memory before what made it is seen.
    namespace devices = phazite::devices;
    using devices::Sampler;
    auto values = getDefaultValues (Sampler::info);
    values[Sampler::mode] = (float) Sampler::Mode::instrument;
    values[Sampler::filterType] = (float) devices::dsp::FilterMode::combPlus;
    values[Sampler::resonance] = 0.9f;
    const auto instrument = phazite::test::makeTestInstrument();
    int notNumbers = 0, takenAlone = 0, wentBack = 0, rounds = 0;

    for (int round = 0; round < 40; ++round)
    {
        const auto made = std::make_unique<Sampler>(); // on the heap: its 128 voices are large
        auto& sampler = *made;
        sampler.prepare (48000.0, 16);
        std::atomic<std::uint64_t> blocksPlayed { 0 };

        std::thread giver (
            [&]
            {
                while (blocksPlayed.load() < 2 + (std::uint64_t) (round * 7) % 40)
                    std::this_thread::yield();

                sampler.setInstrument (instrument);
            });

        juce::AudioBuffer<float> buffer (2, 16);
        auto heardFrom = std::numeric_limits<std::uint64_t>::max();
        auto all = false;

        // Until 32 blocks after the first heard (the instrument taken), or many more than the giver waits if it never is.
        for (std::uint64_t played = 0;
             played < 20000 && (heardFrom == std::numeric_limits<std::uint64_t>::max() || played < heardFrom + 32); ++played)
        {
            // Eight new notes a block on the instrument's keys, so that every voice is soon taken.
            std::array<devices::NoteEvent, 8> notes;

            for (size_t i = 0; i < notes.size(); ++i)
                notes[i] = { devices::NoteEvent::Type::noteOn, (int) i * 2, 30 + (int) ((played * 8 + i) * 13 % 64), 0.8f };

            buffer.clear();
            float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
            devices::ProcessContext block;
            block.channels = channels;
            block.numChannels = 2;
            block.numSamples = 16;
            block.parameters = values;
            block.isPlaying = true;
            block.events = notes;
            sampler.process (block);

            auto heard = false;

            for (int channel = 0; channel < 2; ++channel)
            {
                for (int i = 0; i < 16; ++i)
                {
                    const auto sample = buffer.getSample (channel, i);
                    notNumbers += std::isfinite (sample) ? 0 : 1;
                    heard = heard || std::abs (sample) > 0.0f;
                }
            }

            const auto slots = sampler.getSlotsInUse();
            takenAlone += heard && slots != 128 ? 1 : 0;
            wentBack += all && slots != 128 ? 1 : 0;
            all = all || slots == 128;

            if (heard && heardFrom == std::numeric_limits<std::uint64_t>::max())
                heardFrom = played;

            ++blocksPlayed;
        }

        giver.join();
        rounds += all ? 1 : 0;
    }

    CHECK (notNumbers == 0);
    CHECK (takenAlone == 0);
    CHECK (wentBack == 0);
    CHECK (rounds == 40);
}

TEST_CASE ("The drum sampler's sounds swapped as it plays raced: none is let go of while a hit still reads it")
{
    // Each sound given to one pad, which a note hits at every block, hard and soft in turn: so that the block under way as a
    // sound is swapped has begun a hit on the one before, which fades out reading it over the blocks after. At a rate whose fades (5 ms)
    // take fewer blocks than the race often waits between sounds, so that some blocks have no hit on an old sound, and what
    // was swapped out goes while it plays.
    namespace devices = phazite::devices;
    std::vector<std::shared_ptr<const devices::DrumSampler::Sound>> sounds;

    for (int n = 0; n < 200; ++n)
    {
        auto sound = std::make_shared<devices::DrumSampler::Sound>();
        sound->sampleRate = 12000.0;
        sound->audio.setSize (1, 12000);

        for (int i = 0; i < sound->audio.getNumSamples(); ++i)
            sound->audio.setSample (0, i, 0.5f * (float) std::sin (0.03 * i + n));

        sound->softer.push_back (sound->audio);
        sounds.push_back (std::move (sound));
    }

    devices::DrumSampler drums;
    drums.prepare (12000.0, 1);
    const auto values = getDefaultValues (devices::DrumSampler::info);

    const auto raced = raceSoundSwaps (
        drums, sounds, values, [&drums] (const auto& sound) { drums.setSound (48, sound); },
        [] (const devices::DrumSampler::Sound& sound)
        {
            for (const auto* hit : { &sound.audio, &sound.softer[0] })
            {
                auto& audio = const_cast<juce::AudioBuffer<float>&> (*hit);

                for (int i = 0; i < audio.getNumSamples(); ++i)
                    audio.setSample (0, i, std::numeric_limits<float>::quiet_NaN());
            }
        },
        1, 1);

    CHECK (raced.notNumbers == 0);
    CHECK (raced.letGo > 100); // most of them, while it played
}

namespace
{
// An Amp's capture whose models say how they fared: how many were made and freed, how many freed while a block played them,
// and how often one played once it was freed (its gain is then no number, for as long as its memory is there to read).
struct ModelCounts
{
    std::atomic<int> made { 0 }, freed { 0 }, freedAsPlayed { 0 }, playedOnceFreed { 0 };
};

class RacedCapture final : public phazite::devices::amp::Capture
{
public:
    RacedCapture (double gainOfModels, double sampleRate, ModelCounts& shared)
        : gain (gainOfModels),
          counts (shared)
    {
        details.sampleRate = sampleRate;
    }

    const phazite::devices::amp::CaptureDetails& getDetails() const noexcept override { return details; }

    std::unique_ptr<phazite::devices::amp::Model> makeModel() const override
    {
        ++counts.made;
        return std::make_unique<Player> (gain, counts);
    }

private:
    class Player final : public phazite::devices::amp::Model
    {
    public:
        Player (double ownGain, ModelCounts& shared)
            : playedGain (ownGain),
              told (shared)
        {
        }

        ~Player() override
        {
            if (isPlayed)
                ++told.freedAsPlayed;

            playedGain = std::numeric_limits<double>::quiet_NaN();
            ++told.freed;
        }

        void process (const double* in, double* out, int numSamples) noexcept override
        {
            isPlayed = true;
            const auto now = playedGain.load();

            if (std::isnan (now))
                ++told.playedOnceFreed;

            for (int i = 0; i < numSamples; ++i)
                out[i] = now * in[i];

            isPlayed = false;
        }

    private:
        std::atomic<double> playedGain;
        std::atomic<bool> isPlayed { false };
        ModelCounts& told;
    };

    const double gain;
    ModelCounts& counts;
    phazite::devices::amp::CaptureDetails details {};
};
} // namespace

TEST_CASE ("The Amp's captures changed as it plays raced: no model is freed while a block still plays it, and all are in the end")
{
    // One capture after another, each given while the model of the one before may still be made, wait for the audio thread,
    // fade in or fade out: most once their model is made, every fourth with the next hard on its heels. The audio thread
    // plays blocks of one sample, and forgets what it heard every so often, as at a jump, which takes the model kept ready
    // for that. At a rate whose fades (10 ms) take fewer blocks than there often are between two captures, so that some play
    // alone before the next comes.
    constexpr double sampleRate = 12000.0;
    constexpr int numCaptures = 200;
    const auto getGain = [] (int capture) { return 0.1 + 0.001 * capture; };
    ModelCounts counts;

    {
        phazite::devices::amp::CaptureStage stage;
        stage.prepare (sampleRate);
        std::atomic<std::uint64_t> blocksPlayed { 0 };
        std::atomic<bool> allGiven { false };

        // The message thread's part: it gives the captures, frees what was let go of, and has what is wanted made.
        std::thread giver (
            [&]
            {
                for (int n = 0; n < numCaptures; ++n)
                {
                    const auto madeBefore = stage.getModelsMade();
                    stage.setCapture (std::make_shared<const RacedCapture> (getGain (n), sampleRate, counts));

                    while (n % 4 != 0 && stage.getModelsMade() == madeBefore)
                    {
                        stage.releaseUnused();
                        std::this_thread::yield();
                    }

                    const auto until = blocksPlayed.load() + (std::uint64_t) (n * 37 % 300);

                    while (blocksPlayed.load() < until)
                    {
                        stage.releaseUnused();
                        std::this_thread::yield();
                    }
                }

                allGiven = true;
            });

        auto loudest = 0.0f, last = 0.0f;
        const auto playBlock = [&]
        {
            auto left = 0.5f, right = 0.5f;
            float* const channels[] = { &left, &right };
            stage.process (channels, 2, 1, false);
            loudest = std::max (loudest, std::abs (left));
            last = right;
            ++blocksPlayed;
        };

        for (std::uint64_t block = 1; ! allGiven.load(); ++block)
        {
            if (block % 97 == 0)
                stage.reset();

            playBlock();
        }

        giver.join();
        CHECK (counts.freed.load() > 100); // most of them, while it played
        CHECK (loudest <= 0.5f);           // the sound as it is, before the first; none makes it louder

        // The last one is what plays, once everything is made and taken and the fade is over.
        REQUIRE (phazite::test::runTimersUntil (
            [&]
            {
                stage.releaseUnused();
                playBlock();
                return stage.isSettled();
            }));

        for (int block = 0; block < 480; ++block)
            playBlock();

        CHECK (last == doctest::Approx (0.5 * getGain (numCaptures - 1)));
    }

    CHECK (counts.freedAsPlayed.load() == 0);
    CHECK (counts.playedOnceFreed.load() == 0);
    CHECK (counts.freed.load() == counts.made.load());
}

TEST_CASE (
    "Songs read from the versions made consistent on another thread raced: none asks the message thread's sessions as they come and go")
{
    // Found in review (known bug 126's round): the loader's checks, run on the history's thread on a song joined from the
    // versions' pieces, asked a plug-in's curve's range of its instance, through the playback sessions the message thread
    // makes and destroys (findSession()). Now a plug-in's curve is kept within 0 to 1 from its element alone. A fixed count
    // of joins on another thread, while the message thread opens and closes songs, each with a session of its own.
    // A whole copy of a new song, given a plug-in and a curve of it outside any song.
    auto state = phazite::test::copyWholeSong (*phazite::createSong());
    auto track = phazite::getTrackElements (state).front();
    track.appendChild (juce::ValueTree (phazite::schema::DEVICE, { { phazite::schema::deviceID, 900 },
                                                                   { phazite::schema::deviceType, phazite::schema::deviceIsPlugin } }),
                       nullptr);
    juce::ValueTree curve (phazite::schema::CURVE, { { phazite::schema::curveDevice, 900 }, { phazite::schema::curveParameter, "p1" } });
    curve.appendChild (
        juce::ValueTree (phazite::schema::POINT, { { phazite::schema::pointBeat, 0.0 }, { phazite::schema::pointValue, 2.0 } }), nullptr);
    juce::ValueTree automation (phazite::schema::AUTOMATION);
    automation.appendChild (curve, nullptr);
    state.appendChild (automation, nullptr);
    const auto pieces = phazite::splitSong (state);

    constexpr int joins = 300;
    std::atomic<int> joined { 0 }, kept { 0 };
    std::thread reader (
        [&]
        {
            for (int i = 0; i < joins; ++i)
            {
                const auto read = phazite::test::toTree (
                    phazite::joinSong (pieces.song,
                                       [&pieces] (const juce::String& name) -> std::optional<juce::MemoryBlock>
                                       {
                                           const auto found = pieces.pieces.find (name);
                                           return found != pieces.pieces.end() ? std::optional (found->second) : std::nullopt;
                                       }));
                const auto point = read.getChildWithName (phazite::schema::AUTOMATION).getChild (0).getChild (0);

                if (juce::exactlyEqual ((double) point[phazite::schema::pointValue], 1.0))
                    ++kept; // within the plug-in's 0 to 1

                ++joined;
            }
        });

    phazite::ProjectContext context (phazite::test::getEngineContext());

    while (joined.load() < joins)
    {
        auto other = phazite::createSong();
        phazite::setSong (context, other.get());
        phazite::setSong (context, nullptr);
    }

    reader.join();
    CHECK (kept.load() == joins);
}

TEST_CASE ("The tests' device types registered while another thread looks for them raced: each found whole once it is there")
{
    // The second review of known bug 126: registerDeviceType() grew the registry while a history's thread, one an earlier
    // test case left, looked a device up in it (the checks of a song read from the versions). Now under a lock that only a
    // look past Phazite's own devices takes, in a deque whose elements stay where they are.
    constexpr int types = 64;
    static std::array<std::string, types> names;
    static std::array<phazite::devices::DeviceInfo, types> infos;

    for (int i = 0; i < types; ++i)
    {
        names[(size_t) i] = "racedDevice" + std::to_string (i);
        infos[(size_t) i] = { .typeID = names[(size_t) i],
                              .name = names[(size_t) i],
                              .family = phazite::devices::DeviceFamily::instrument };
    }

    std::atomic<int> registered { 0 }, wrong { 0 };
    std::thread looker (
        [&]
        {
            for (int round = 0; round < 2000; ++round)
            {
                const auto there = registered.load();

                for (int i = 0; i < there; ++i)
                    if (const auto* info = phazite::findOwnDevice (names[(size_t) i]); info == nullptr || info->typeID != names[(size_t) i])
                        ++wrong;
            }
        });

    for (int i = 0; i < types; ++i)
    {
        phazite::registerDeviceType (infos[(size_t) i], [] { return std::unique_ptr<phazite::devices::Processor>(); });
        ++registered;
    }

    looker.join();
    CHECK (wrong.load() == 0);
}

TEST_CASE ("The clock a test holds raced: moved on as it is let go, it runs afterwards, never held again, and never goes back")
{
    // Review of known bug 180: an advance just after a release added to the release's mark and left the clock held, near
    // the machine's start, for the rest of the run. An advance now adds only while the clock is held.
    using phazite::devices::Clock;

    for (int round = 0; round < 500; ++round)
    {
        Clock::hold();
        const auto heldAt = Clock::getTicks();
        std::atomic<bool> go { false };

        std::thread mover (
            [&go]
            {
                while (! go.load())
                    std::this_thread::yield();

                for (int i = 0; i < 200; ++i)
                    Clock::advance (0.001);
            });

        go = true;
        Clock::release();
        mover.join();
        REQUIRE_FALSE (Clock::isHeld());
        CHECK (Clock::getTicks() >= heldAt);
    }
}

TEST_CASE ("The clock a test holds reads exactly the whole milliseconds it is moved on by, wherever it was held")
{
    // Until 2026-12-24 it stood wherever the machine's clock was, and its readings were rounded apart: moved on by the 500 ms a
    // knob rests for, it could read a hair less, and a wait of just so long never ended (MidiLinkTests, once on CI).
    using phazite::devices::Clock;

    if (juce::Time::getHighResolutionTicksPerSecond() % 1000 != 0)
    {
        MESSAGE ("Not checked: this machine's clock has no whole number of ticks in a millisecond");
        return;
    }

    for (int held = 0; held < 20; ++held)
    {
        Clock::hold();
        CHECK (juce::exactlyEqual (Clock::getMilliseconds(), std::floor (Clock::getMilliseconds())));

        for (const auto milliseconds : { 1.0, 43.0, 100.0, 333.0, 500.0, 1001.0, 4350.0 })
        {
            CAPTURE (milliseconds);
            const auto before = Clock::getMilliseconds();
            REQUIRE (Clock::advance (milliseconds));
            CHECK (juce::exactlyEqual (Clock::getMilliseconds() - before, milliseconds));
        }

        Clock::release();
    }
}

TEST_CASE ("The clock a test held runs on from where it stood as it is let go, never back to where the machine's clock is")
{
    // Review of known bug 180: let go, it jumped back to JUCE's clock, by as far as a test had moved it on (two minutes, in
    // Auto Save's), under the engine's stamps and the counters that take differences of it.
    using phazite::devices::Clock;
    Clock::hold();
    const auto heldAt = Clock::getMilliseconds();
    REQUIRE (Clock::advance (60000.0));
    Clock::release();

    // To a hundredth of a millisecond: running again, it is read as JUCE's clock and as how far ahead of it a test left it, each
    // rounded.
    CHECK (Clock::getMilliseconds() >= heldAt + 60000.0 - 0.01);
}

TEST_CASE ("The MIDI tap raced by four inputs while the message thread changes what it takes and takes it: nothing torn, nothing lost "
           "that isn't counted")
{
    // Each input sends every controller of its own channel round and round, its value a sum of its channel and number, so that
    // a value torn between two sends shows. The message thread meanwhile diverts every controller, then none, then the even
    // ones, learning between, and takes what comes.
    static constexpr int inputs = 4, sendsEach = 40000;
    phazite::MidiTap tap;
    std::atomic<int> started { 0 }, taken { 0 }, finished { 0 };
    const auto valueOf = [] (int channel, int number) { return (channel * 7 + number) % 128; };
    std::vector<std::thread> threads;

    for (int input = 0; input < inputs; ++input)
    {
        threads.emplace_back (
            [&tap, &started, &taken, &finished, &valueOf, channel = input + 1]
            {
                ++started;

                while (started.load() < inputs + 1)
                    std::this_thread::yield();

                for (int i = 0; i < sendsEach; ++i)
                {
                    const auto number = i % phazite::MidiTap::numLinkable;

                    if (tap.take (juce::MidiMessage::controllerEvent (channel, number, valueOf (channel, number))))
                        ++taken;
                }

                ++finished;
            });
    }

    std::vector<std::pair<int, int>> all, even;

    for (int channel = 1; channel <= inputs; ++channel)
    {
        for (int number = 0; number < phazite::MidiTap::numLinkable; ++number)
        {
            all.emplace_back (channel, number);

            if (number % 2 == 0)
                even.emplace_back (channel, number);
        }
    }

    // Every controller diverted before the inputs start, and no round until one of them has sent: on a machine that gives
    // this thread no turn while they send, they would otherwise send everything while nothing is diverted, and the case
    // would find nothing to take (seen once on CI).
    tap.setDiverted (all);
    const auto dropped = tap.getDropped();
    int popped = 0, torn = 0, round = 0;
    ++started;

    while (taken.load() == 0)
        std::this_thread::yield();

    const auto takeWaiting = [&]
    {
        for (phazite::MidiTap::Value value; tap.pop (value);)
        {
            ++popped;

            if (value.channel < 1 || value.channel > inputs || value.number >= phazite::MidiTap::numLinkable
                || value.value != valueOf (value.channel, value.number))
                ++torn;
        }
    };

    // Until every input has sent all it sends.
    while (finished.load() < inputs)
    {
        ++round;
        tap.setDiverted (round % 3 == 0 ? all : round % 3 == 1 ? std::vector<std::pair<int, int>> {} : even);
        tap.setLearning (round % 7 == 0);
        takeWaiting();
    }

    for (auto& thread : threads)
        thread.join();

    takeWaiting();
    CHECK (torn == 0);
    CHECK (popped + (int) (tap.getDropped() - dropped) == taken.load());
    CHECK (popped > 0);
}

TEST_CASE ("A song's state raced: written on another thread while the message thread edits the song, each as it was taken")
{
    // song/base/internal/SongState.h: a state taken on the message thread (getSongState(), a copy of each area's value that
    // shares what it holds) is read on another (writeSongTree()) while the message thread goes on editing the song, its new
    // values sharing nodes with those the state holds and letting go of others: immer's counts of what shares a node are
    // atomic. Each state's text is written on the message thread as it is taken, and on the other thread from the state alone,
    // a fixed count of states, the other thread waiting only for the next to be handed over. The other thread takes each state
    // for its own and lets it go there once written, while the message thread edits on: so the counts are raised and dropped
    // on both threads at once, and the last holder of a node the song has since let go of is the other thread, which frees it
    // (a save's writer and the versions' thread do exactly that).
    constexpr int rounds = 40;
    phazite::test::TemporaryFolder sounds;
    auto song = phazite::createSong();
    phazite::test::RandomEdits edits (*song, 20261127, sounds.folder);
    edits.edit (20);

    const auto toText = [] (const juce::ValueTree& tree)
    {
        juce::MemoryOutputStream text;
        phazite::writeProjectText (text, tree);
        return text.toString();
    };

    std::vector<phazite::SongState> states ((size_t) rounds);
    std::vector<juce::String> expected ((size_t) rounds), written ((size_t) rounds);
    std::atomic<int> handed { 0 };

    std::thread reader (
        [&]
        {
            for (int i = 0; i < rounds; ++i)
            {
                while (handed.load (std::memory_order_acquire) <= i)
                    std::this_thread::yield();

                // Handed over whole: the message thread wrote this one before it said so, and never touches it again.
                const auto mine = std::move (states[(size_t) i]);
                const auto shared = mine; // a second holder made and let go here: counts raised and dropped on this thread
                written[(size_t) i] = toText (phazite::writeSongTree (shared));
            }
        });

    for (int i = 0; i < rounds; ++i)
    {
        states[(size_t) i] = phazite::getSongState (*song);
        expected[(size_t) i] = toText (phazite::copyWholeSong (*song));
        handed.store (i + 1, std::memory_order_release);
        edits.edit (3);
    }

    reader.join();
    auto differ = 0;

    for (int i = 0; i < rounds; ++i)
        differ += written[(size_t) i] == expected[(size_t) i] ? 0 : 1;

    CHECK (differ == 0);
}

TEST_CASE ("A project's autosaves raced: the song's state written on the writer's thread while the message thread edits on, each "
           "file the song as its autosave began")
{
    // song/project/internal/Project.h: autosaveInBackground() hands the song's state (SongState.h) to its writer, whose thread
    // writes the song's tree and text from it and lets it go there once written, while the message thread edits the song on:
    // the counts of the nodes the state shares with the song's new values raised and dropped on both threads, and the last
    // holder of a node the song let go of meanwhile the writer's thread. A fixed count of autosaves, three edits made while
    // each writes; each file is the song as it was as its autosave began.
    constexpr int rounds = 12;
    phazite::test::TestSong s;
    auto& song = *phazite::findSong (s.context);
    auto& project = s.getProject();

    // Its first version's names, which the autosave doesn't write beside: after the first edit they wait for the next save.
    REQUIRE (phazite::test::dispatchMessagesUntil ([&project] { return project.hasVersionsNamesWritten(); }));

    phazite::test::RandomEdits edits (song, 20261130, s.getSoundsFolder());
    const auto edit = [&song, &edits]
    {
        const phazite::UndoStep step (song, "Random Edit");
        edits.edit();
    };

    for (int i = 0; i < 20; ++i)
        edit();

    const auto toText = [] (const juce::ValueTree& tree)
    {
        juce::MemoryOutputStream text;
        phazite::writeProjectText (text, tree);
        return text.toString();
    };

    auto differ = 0, written = 0;

    for (int i = 0; i < rounds; ++i)
    {
        edit();

        if (! project.hasChangesToAutosave())
            continue;

        project.autosaveInBackground();
        const auto expected = toText (phazite::test::copyWholeSong (song)); // nothing changed the song since it was taken

        for (int j = 0; j < 3; ++j)
            edit();

        REQUIRE (phazite::test::dispatchMessagesUntil ([&project] { return ! project.isAutosaving(); }));
        CHECK_FALSE (project.takeAutosaveFailure());
        juce::MemoryBlock bytes;
        REQUIRE (phazite::Project::getAutosaveFile (project.getFile()).loadFileAsData (bytes));
        differ += bytes.toString() == expected ? 0 : 1;
        ++written;
    }

    CHECK (written > 0);
    CHECK (differ == 0);
}

TEST_CASE ("Values built and dropped on several threads at once: each holds what its thread put in it")
{
    // Any thread may build a value: the message thread builds the song's, the versions' thread a version's as it reads it. A
    // value's nodes come from the heap, one by one, and go back to it as the last value that shares them is dropped. Each
    // thread here builds a list of some 3,000 nodes, reads it back and drops it, round after round, so that nodes are taken
    // and given back on all the threads at once, far more of them than a list of free nodes kept for a thread would hold
    // (immer's own, of 1,024, which the build turns off, as Immer.h says: threads that share it can be handed one node
    // twice). A node handed to two lists shows as a number that isn't the list's own; ThreadSanitizer sees every access to
    // what the threads share.
    static constexpr int threadCount = 3, rounds = 40, numbers = 100000;
    std::atomic<int> started { 0 }, wrong { 0 };
    std::vector<std::thread> threads;

    for (int t = 0; t < threadCount; ++t)
    {
        threads.emplace_back (
            [&started, &wrong, t]
            {
                ++started;

                while (started.load() < threadCount)
                    std::this_thread::yield();

                for (int round = 0; round < rounds; ++round)
                {
                    // The list's own numbers: its thread, its round, and each one's place.
                    const auto first = (std::int64_t) (t * rounds + round) << 32;
                    auto building = immer::flex_vector<std::int64_t>().transient();

                    for (int i = 0; i < numbers; ++i)
                        building.push_back (first + i);

                    const auto built = building.persistent();
                    auto expected = first;
                    auto others = 0;

                    for (const auto number : built)
                        if (number != expected++)
                            ++others;

                    if (others != 0 || built.size() != (std::size_t) numbers)
                        ++wrong;
                }
            });
    }

    for (auto& thread : threads)
        thread.join();

    CHECK (wrong.load() == 0);
}

TEST_CASE ("A channel's highest peak forgotten raced: what is measured after it is never lost, and what was before it never comes back")
{
    // The message thread forgets it (a click on a strip's peak) while the audio thread measures blocks: a quiet one again and
    // again, and a loud one each time it is asked for.
    engine::LevelMeter meter;
    constexpr float quiet = 0.25f, loud = 0.5f;
    constexpr int times = 20000;
    std::atomic<int> asked { 0 }, measured { 0 }, quietBlocks { 0 };
    std::atomic<bool> done { false };

    std::thread audio (
        [&]
        {
            std::array<float, 16> samples {};
            const float* channels[] = { samples.data(), samples.data() };

            while (! done.load())
            {
                const auto isLoud = asked.load() > measured.load();
                samples.fill (isLoud ? loud : quiet);
                meter.measure (channels, 2, (int) samples.size());
                (isLoud ? measured : quietBlocks).fetch_add (1);
            }
        });

    auto lost = 0, cameBack = 0;

    for (int i = 1; i <= times; ++i)
    {
        meter.forgetHighestPeak();
        asked = i;

        while (measured.load() < i)
            std::this_thread::yield();

        lost += juce::exactlyEqual (meter.getHighestPeak(), loud) ? 0 : 1;

        // Forgotten with no loud block under way: only quiet ones come after it.
        meter.forgetHighestPeak();

        for (const auto before = quietBlocks.load(); quietBlocks.load() < before + 2;)
            std::this_thread::yield();

        cameBack += juce::exactlyEqual (meter.getHighestPeak(), quiet) ? 0 : 1;
    }

    done = true;
    audio.join();
    CHECK (lost == 0);
    CHECK (cameBack == 0);
}

TEST_CASE ("A device's programs forgotten raced: the audio thread's counts never go back, and see every forgetting once the "
           "message thread is done")
{
    // The message thread forgets what a strip sent a device (its program changed otherwise: engine/nodes/DeviceNode.h) while
    // the audio thread reads the count as each stretch starts, which tells it to forget the programs it sent.
    namespace devices = phazite::devices;
    engine::DeviceNode node (devices::Synth::info, std::make_unique<devices::Synth>());
    constexpr std::uint32_t times = 200000;
    std::atomic<bool> done { false };
    std::atomic<int> wentBack { 0 };
    std::uint32_t lastSeen = 0;

    std::thread audio (
        [&]
        {
            for (auto finished = false; ! finished;)
            {
                finished = done.load();
                const auto seen = node.countProgramsForgotten();

                if (seen < lastSeen)
                    ++wentBack;

                lastSeen = seen;
            }
        });

    for (std::uint32_t i = 0; i < times; ++i)
        node.forgetProgramsSent();

    done = true;
    audio.join();
    CHECK (wentBack.load() == 0);
    CHECK (lastSeen == times);
}

TEST_CASE ("A track's sound made ahead raced: the audio device's blocks read only what workers made, whole, where it plays, "
           "as the prediction parts and the switch flips")
{
    // Two workers make a track's sound ahead into its ring (engine/nodes/AheadSound.h), each holding its claim, as far as the
    // lead past where the audio device reads, while the audio thread's blocks read what is made where the playhead is and
    // play the rest themselves, under the number of the prediction they play by, raised now and then (what was made under
    // the one before is not read); and render-ahead is switched off and on meanwhile. Each sample made is its clock's
    // number, so that one torn, written over before it was read, or read before it was made shows.
    engine::AheadSound ahead;
    constexpr double rate = 48000.0;
    constexpr int block = 128, blocks = 20000;
    ahead.prepare (rate, block);
    const auto lead = engine::AheadSound::getLead (rate), aheadBlock = engine::AheadSound::getBlockSize (rate);
    const auto valueAt = [] (std::int64_t clock) { return (float) (clock % 1000003); }; // whole numbers, exact as floats

    std::atomic<std::int64_t> playhead { 0 };
    std::atomic<std::uint32_t> predicted { 1 };
    std::atomic<bool> playsAhead { true }, done { false };
    std::atomic<int> inside { 0 }, together { 0 }, wrong { 0 };
    std::atomic<std::int64_t> made { 0 };

    const auto work = [&]
    {
        std::vector<float> left ((size_t) aheadBlock), right ((size_t) aheadBlock);

        while (! done.load())
        {
            if (! playsAhead.load() || ! ahead.tryClaim (engine::AheadSound::Claim::worker))
            {
                std::this_thread::yield();
                continue;
            }

            if (inside.fetch_add (1) != 0)
                ++together;

            const auto from = ahead.getMadeTo();
            const auto now = playhead.load();
            auto count = 0;

            if (ahead.getMadeUnder() == predicted.load() && from >= now)
                count = (int) std::clamp<std::int64_t> (std::min (now + ahead.getCapacity() - from, now + lead - from), 0, aheadBlock);

            for (int i = 0; i < count; ++i)
                left[(size_t) i] = right[(size_t) i] = valueAt (from + i);

            if (count > 0)
            {
                const float* sides[] = { left.data(), right.data() };
                ahead.write (sides, count);
                made += count;
            }

            inside.fetch_sub (1);
            ahead.release();

            if (count == 0)
                std::this_thread::yield();
        }
    };

    std::thread first (work), second (work);

    // The audio thread: a block after another, each reading what is made under the prediction it plays by and playing the
    // rest itself (made, as its devices then are, up to the block's end).
    std::array<float, block> left {}, right {};
    std::uint32_t number = 1;
    std::int64_t read = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds (phazite::test::hangTimeout);

    for (int b = 0; b < blocks; ++b)
    {
        const auto from = (std::int64_t) b * block;

        if (b % 1000 == 999)
            predicted.store (++number);

        if (b % 3000 == 1500)
            playsAhead.store (! playsAhead.load());

        // Now and then, the workers given the time to make this block first, as a device's period gives them: unpaced, the
        // audio thread could play every block itself before a worker started (linux-clang, 2026-12-09), reading nothing.
        if (b % 16 == 0)
            while (playsAhead.load() && ahead.getMadeUnder() == number && ahead.getMadeTo() < from + block
                   && std::chrono::steady_clock::now() < until)
                std::this_thread::yield();

        ahead.claimForBlock();

        if (inside.fetch_add (1) != 0)
            ++together;

        const auto count = (int) std::clamp<std::int64_t> (ahead.getMadeTo() - from, 0, block);
        const auto current = ahead.getMadeUnder() == number;

        if (count > 0 && current)
        {
            float* into[] = { left.data(), right.data() };
            ahead.read (from, into, count);
            read += count;

            for (int i = 0; i < count; ++i)
                if (! juce::exactlyEqual (left[(size_t) i], valueAt (from + i))
                    || ! juce::exactlyEqual (right[(size_t) i], valueAt (from + i)))
                    ++wrong;
        }

        if (count < block || ! current)
            ahead.setMadeTo (from + block, number);

        inside.fetch_sub (1);
        ahead.release();
        playhead.store (from + block);
    }

    done = true;
    first.join();
    second.join();
    CHECK (wrong.load() == 0);
    CHECK (together.load() == 0);
    CHECK (read > 0);
    CHECK (made.load() >= read);
}

TEST_CASE ("The prediction published raced: each worker reads one whole, never two written in part")
{
    // The audio thread writes the song's future as it predicts it at the end of each part (engine/core/RenderAhead.h) while
    // workers read it; every field of each is worked out from its number, so that one read in part shows.
    engine::Published<engine::Prediction> published;
    constexpr std::uint32_t writes = 200000;
    std::atomic<bool> done { false };
    std::atomic<int> torn { 0 }, reads { 0 };

    const auto make = [] (std::uint32_t n)
    {
        engine::Prediction prediction;
        prediction.number = n;
        prediction.playing = (n & 1) != 0;
        prediction.sampleRate = 1000.0 + n;
        prediction.clock = (std::int64_t) n * 3;
        prediction.sample = (std::int64_t) n * 5;
        prediction.loopStart = (std::int64_t) n * 7;
        prediction.loopEnd = (std::int64_t) n * 11;
        prediction.cutEnd = (std::int64_t) n * 13;
        prediction.cutLength = (int) (n % 1000);
        return prediction;
    };

    const auto readWhole = [&]
    {
        while (! done.load())
        {
            const auto seen = published.read();
            const auto expected = make (seen.number);

            if (seen.playing != expected.playing || ! juce::exactlyEqual (seen.sampleRate, expected.sampleRate)
                || seen.clock != expected.clock || seen.sample != expected.sample || seen.loopStart != expected.loopStart
                || seen.loopEnd != expected.loopEnd || seen.cutEnd != expected.cutEnd || seen.cutLength != expected.cutLength)
                ++torn;

            ++reads;
        }
    };

    published.write (make (0));
    std::thread first (readWhole), second (readWhole);
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds (phazite::test::hangTimeout);

    for (std::uint32_t n = 1; n <= writes; ++n)
    {
        // Now and then, the readers given the time to read: unpaced, the writer could be done before either started, as
        // the race of the workers' readers below once was (windows-release, 2026-12-09).
        if (n % 1000 == 0)
            for (const auto before = reads.load(); reads.load() == before && std::chrono::steady_clock::now() < until;)
                std::this_thread::yield();

        published.write (make (n));
    }

    done = true;
    first.join();
    second.join();
    CHECK (torn.load() == 0);
    CHECK (reads.load() > 0);
    CHECK (published.read().number == writes);
}

TEST_CASE ("What the workers read for their ahead blocks raced: nothing is let go of while one that read it is still inside")
{
    // The audio thread hands the workers what they read (a plan, an audio file's chunks) and lets go of it once they can't be
    // reading it (engine/core/RenderAhead.h: AheadReaders): after a drain where it hands another (a plan), or after two counts
    // of its blocks (an audio file's chunks, by Engine::getBlocksPlayed()). Each thing handed is marked freed as it would be,
    // and a worker that finds what it read freed while it is inside counts it.
    struct Handed
    {
        std::atomic<bool> freed { false };
    };

    constexpr int gives = 20000;
    std::vector<Handed> handed ((size_t) gives + 1);
    std::atomic<Handed*> current { &handed[0] };
    engine::AheadReaders readers;
    std::atomic<bool> done { false };
    std::atomic<int> freedWhileRead { 0 }, entered { 0 };

    const auto work = [&]
    {
        while (! done.load())
        {
            std::uint32_t ticket = 0;

            if (! readers.enter (ticket))
                continue;

            ++entered;
            const auto* held = current.load();

            for (int i = 0; i < 20; ++i)
                if (held->freed.load())
                    ++freedWhileRead;

            readers.leave (ticket);
        }
    };

    std::thread first (work), second (work), third (work);

    // Half handed at once and freed after a drain, as a plan is; the other half let go of and freed after two counts, as a
    // chunk is.
    std::uint64_t counted = 0;
    std::vector<std::pair<int, std::uint64_t>> waiting;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds (phazite::test::hangTimeout);

    for (int n = 1; n <= gives; ++n)
    {
        // Now and then, the workers given the time to enter, as the audio device's period gives them: unpaced, the audio
        // thread could hand everything before any worker started (windows-release, 2026-12-09), and nothing would be raced.
        if (n % 64 == 0)
            for (const auto before = entered.load(); entered.load() == before && std::chrono::steady_clock::now() < until;)
                std::this_thread::yield();

        auto* const old = current.exchange (&handed[(size_t) n]);

        if (n % 2 == 0)
        {
            readers.drain();
            old->freed = true;
        }
        else
        {
            waiting.push_back ({ n - 1, counted });
        }

        if (readers.tryMoveOn())
            ++counted;

        std::erase_if (waiting,
                       [&] (const std::pair<int, std::uint64_t>& each)
                       {
                           if (counted < each.second + 2)
                               return false;

                           handed[(size_t) each.first].freed = true;
                           return true;
                       });
    }

    done = true;
    first.join();
    second.join();
    third.join();
    CHECK (freedWhileRead.load() == 0);
    CHECK (entered.load() > 0);
}
