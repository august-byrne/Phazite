// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's own playback engine (src/engine/; docs/design.md, section 23), tested on its own, without a project: how the
// audio thread is handed what it plays, Phazite's devices as the engine plays them (their runners and nodes), the tempo
// map, the transport and its metronome, to the sample, and audio files and the clips that play them.
#include "TestDevices.h"
#include "TestHelpers.h"
#include "devices/core/AudioThreads.h"
#include "devices/delay/Delay.h"
#include "devices/modulation/Modulators.h"
#include "devices/motion/Phaser.h"
#include "devices/synth/Synth.h"
#include "engine/audio/AudioRegion.h"
#include "engine/automation/Curve.h"
#include "engine/core/Engine.h"
#include "engine/core/FixedList.h"
#include "engine/core/Handover.h"
#include "engine/core/Recording.h"
#include "engine/core/TempoMap.h"
#include "engine/core/Workers.h"
#include "engine/nodes/Channel.h"
#include "engine/nodes/DeviceNode.h"
#include "engine/nodes/DeviceRunner.h"
#include "engine/nodes/LoudnessMeter.h"
#include "engine/transport/Click.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{
namespace dev = phazite::devices;
namespace engine = phazite::engine;
constexpr double rate = 48000.0;
constexpr int blockSize = 256;

// Counts how many of it exist, to see when the handover frees one.
struct Counted
{
    static inline int alive = 0;
    int value = 0;

    explicit Counted (int v)
        : value (v)
    {
        ++alive;
    }
    ~Counted() { --alive; }
};

std::vector<float> getDefaults (const dev::DeviceInfo& info)
{
    std::vector<float> values;

    for (const auto& parameter : info.parameters)
        values.push_back (parameter.defaultValue);

    return values;
}
} // namespace

TEST_CASE ("The handover frees what it replaced only once the audio thread has finished a block since")
{
    {
        engine::Handover<Counted> handover;
        CHECK (handover.get() == nullptr);

        handover.give (std::make_unique<Counted> (1));
        CHECK (handover.get()->value == 1);

        // A block takes what was given last as it starts, and keeps it to its end whatever is given meanwhile.
        {
            const engine::Handover<Counted>::Block block { handover };
            REQUIRE (block.get() != nullptr);
            CHECK (block.get()->value == 1);

            handover.give (std::make_unique<Counted> (2));
            CHECK (block.get()->value == 1);
            CHECK (Counted::alive == 2);
        }

        // That block has ended, but another may have taken the first as it started: it goes after one more.
        handover.give (std::make_unique<Counted> (3));
        CHECK (Counted::alive >= 2);

        {
            const engine::Handover<Counted>::Block block { handover };
            CHECK (block.get()->value == 3);
        }

        {
            const engine::Handover<Counted>::Block block { handover };
        }

        handover.give (nullptr);
        CHECK (Counted::alive == 1); // only the third, kept until the audio thread has finished a block since

        {
            const engine::Handover<Counted>::Block block { handover };
            CHECK (block.get() == nullptr);
        }

        {
            const engine::Handover<Counted>::Block block { handover };
        }

        handover.give (nullptr);
        CHECK (Counted::alive == 0);
    }

    CHECK (Counted::alive == 0);
}

TEST_CASE ("The handover frees what it replaced when asked too, once the audio thread has finished with it, and not what that keeps")
{
    engine::Handover<Counted> handover;
    CHECK (handover.freePassed()); // nothing to free

    handover.give (std::make_unique<Counted> (1));
    handover.give (std::make_unique<Counted> (2));
    CHECK_FALSE (handover.freePassed()); // no block has ended since
    CHECK (Counted::alive == 2);

    for (int i = 0; i < 2; ++i)
    {
        const engine::Handover<Counted>::Block block { handover };
        CHECK (block.get()->value == 2);
    }

    CHECK (handover.freePassed());
    CHECK (Counted::alive == 1);

    // The second given way to the third, but kept by the audio thread over more blocks; then no longer.
    const auto* const second = handover.get();
    handover.give (std::make_unique<Counted> (3));

    for (int i = 0; i < 3; ++i)
    {
        const engine::Handover<Counted>::Block block { handover };
        block.keep (second);
    }

    CHECK_FALSE (handover.freePassed());
    CHECK (Counted::alive == 2);

    {
        const engine::Handover<Counted>::Block block { handover };
        block.keep (block.get());
    }

    CHECK (handover.freePassed());
    CHECK (Counted::alive == 1);
    CHECK (handover.get()->value == 3);
}

TEST_CASE ("A fixed list holds as many as its room, drops what is added once it is full, and is read as a span")
{
    engine::FixedList<int> list;
    CHECK_FALSE (list.push_back (1)); // no room yet
    CHECK (list.empty());

    list.allocate (3);
    CHECK (list.capacity() == 3u);

    for (int i = 1; i <= 5; ++i)
        CHECK (list.push_back (i) == (i <= 3));

    const std::span<const int> held = list;
    CHECK (std::vector<int> (held.begin(), held.end()) == std::vector<int> { 1, 2, 3 });
    CHECK (list.size() == 3u);
    CHECK (list[2] == 3);

    // Emptied, it fills from the start again, in the same room.
    const auto* room = list.begin();
    list.clear();
    CHECK (list.empty());
    CHECK (list.push_back (7));
    CHECK (list.begin() == room);
    CHECK (std::vector<int> (list.begin(), list.end()) == std::vector<int> { 7 });
}

TEST_CASE ("A fixed list takes out a run or what a test picks, the rest moving up in their order, and says when it is full")
{
    engine::FixedList<int> list;
    list.allocate (6);

    for (int i = 1; i <= 6; ++i)
        list.push_back (i);

    CHECK (list.full());
    const auto* room = list.begin();

    list.erase (list.begin() + 1, list.begin() + 3); // 2 and 3
    CHECK (std::vector<int> (list.begin(), list.end()) == std::vector<int> { 1, 4, 5, 6 });
    CHECK_FALSE (list.full());

    list.erase (list.begin(), list.begin());         // nothing, with items after the place
    list.erase (list.begin() + 2, list.begin() + 2); // the same in the middle
    CHECK (std::vector<int> (list.begin(), list.end()) == std::vector<int> { 1, 4, 5, 6 });
    list.erase (list.end() - 1, list.end()); // the last
    CHECK (std::vector<int> (list.begin(), list.end()) == std::vector<int> { 1, 4, 5 });

    list.eraseIf ([] (int item) { return item % 2 == 1; });
    CHECK (std::vector<int> (list.begin(), list.end()) == std::vector<int> { 4 });

    list[0] = 9;
    CHECK (list.push_back (10));
    CHECK (std::vector<int> (list.begin(), list.end()) == std::vector<int> { 9, 10 });
    CHECK (list.begin() == room); // in the same room throughout

    // Two swap what they hold, room and all, without making any.
    engine::FixedList<int> other;
    other.allocate (1);
    std::swap (list, other);
    CHECK (other.size() == 2u);
    CHECK (other.begin() == room);
    CHECK (list.capacity() == 1u);
    CHECK (list.empty());
}

TEST_CASE ("A device plays through its runner without any engine around it")
{
    engine::DeviceRunner runner (dev::Synth::info, std::make_unique<dev::Synth>());
    runner.prepare (rate, blockSize);
    REQUIRE (runner.isInstrument());

    const auto values = getDefaults (dev::Synth::info);
    juce::AudioBuffer<float> buffer (2, blockSize);
    std::array<dev::NoteEvent, 1> note { dev::NoteEvent { dev::NoteEvent::Type::noteOn, 100, 60, 0.8f } };

    engine::DeviceRunner::Block block;
    block.values = values;
    block.events = note;
    block.isPlaying = true;
    runner.process (buffer, 0, blockSize, block);

    // Silent before its note, sounding after it.
    CHECK (buffer.getMagnitude (0, 0, 100) == 0.0f);
    CHECK (buffer.getMagnitude (0, 100, blockSize - 100) > 0.001f);
    CHECK (buffer.getMagnitude (1, 100, blockSize - 100) > 0.001f);
}

TEST_CASE ("An effect's runner passes what comes in on unchanged at no mix")
{
    engine::DeviceRunner runner (dev::Phaser::info, std::make_unique<dev::Phaser>());
    runner.prepare (rate, blockSize);
    REQUIRE_FALSE (runner.isInstrument());
    REQUIRE (runner.getLatencySamples() == 0);

    auto values = getDefaults (dev::Phaser::info);
    const auto mix = dev::findParameter (dev::Phaser::info, dev::mixParameterID);
    REQUIRE (mix >= 0);
    values[(size_t) mix] = 0.0f;

    juce::AudioBuffer<float> buffer (2, blockSize), input (2, blockSize);
    juce::Random random (7);

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < blockSize; ++i)
            input.setSample (channel, i, random.nextFloat() - 0.5f);

    engine::DeviceRunner::Block block;
    block.values = values;

    // The first block ramps the mix down from where it started; the next play none of the effect.
    for (int round = 0; round < 3; ++round)
    {
        buffer.makeCopyOf (input);
        runner.process (buffer, 0, blockSize, block);
    }

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < blockSize; ++i)
            REQUIRE (buffer.getSample (channel, i) == input.getSample (channel, i));
}

namespace
{
// An instrument that plays a level of 0.5 while a note is held, and counts the blocks it is asked to play.
class HeldLevel final : public dev::Processor
{
public:
    static inline const dev::DeviceInfo info { .typeID = "testHeldLevel",
                                               .name = "Held Level",
                                               .kind = dev::DeviceKind::instrument,
                                               .family = dev::DeviceFamily::instrument };

    int blocksPlayed = 0;

    void prepare (double, int) override {}
    void reset() override { held = 0; }

    dev::Played process (const dev::ProcessContext& context) override
    {
        ++blocksPlayed;
        int done = 0;

        for (const auto& event : context.events)
        {
            fill (context, done, event.sample);
            done = event.sample;
            held += event.type == dev::NoteEvent::Type::noteOn ? 1 : event.type == dev::NoteEvent::Type::noteOff ? -1 : 0;
        }

        fill (context, done, context.numSamples);
        return dev::restsOnceQuiet;
    }

private:
    int held = 0;

    void fill (const dev::ProcessContext& context, int from, int to) const
    {
        for (int channel = 0; channel < context.numChannels; ++channel)
            juce::FloatVectorOperations::fill (context.channels[channel] + from, held > 0 ? 0.5f : 0.0f, to - from);
    }
};
} // namespace

TEST_CASE ("A device's runner sleeps after a quarter of a second of silence, and wakes for its next note at once")
{
    auto device = std::make_unique<HeldLevel>();
    auto& counting = *device;
    engine::DeviceRunner runner (HeldLevel::info, std::move (device));
    runner.prepare (rate, blockSize);

    juce::AudioBuffer<float> buffer (2, blockSize);
    std::array<dev::NoteEvent, 1> event {};
    engine::DeviceRunner::Block block;

    const auto play = [&] (dev::NoteEvent::Type type)
    {
        event[0] = { type, 10, 60, 0.8f };
        block.events = event;
        runner.process (buffer, 0, blockSize, block);
        block.events = {};
    };

    play (dev::NoteEvent::Type::noteOn);
    CHECK (buffer.getSample (0, 9) == 0.0f);
    CHECK (buffer.getSample (0, 10) == 0.5f);
    play (dev::NoteEvent::Type::noteOff);
    CHECK (buffer.getSample (0, 10) == 0.0f);

    // Silent: played for a quarter of a second, then no more.
    const auto quarter = (int) (rate / 4) / blockSize + 1;

    for (int i = 0; i < quarter; ++i)
        runner.process (buffer, 0, blockSize, block);

    const auto played = counting.blocksPlayed;

    for (int i = 0; i < 10; ++i)
        runner.process (buffer, 0, blockSize, block);

    CHECK (counting.blocksPlayed == played);

    // Its next note plays in the block it comes in.
    play (dev::NoteEvent::Type::noteOn);
    CHECK (counting.blocksPlayed == played + 1);
    CHECK (buffer.getSample (0, 10) == 0.5f);

    // A render never sleeps.
    play (dev::NoteEvent::Type::noteOff);
    block.isRendering = true;

    for (int i = 0; i < quarter + 10; ++i)
        runner.process (buffer, 0, blockSize, block);

    CHECK (counting.blocksPlayed == played + 2 + quarter + 10);
}

namespace
{
// An instrument that plays a level of 0.5 while a note is held, says it rings on for two seconds after, and counts the blocks
// it is asked to play.
class Tailed final : public dev::Processor
{
public:
    static inline const dev::DeviceInfo info { .typeID = "testTailed",
                                               .name = "Tailed",
                                               .kind = dev::DeviceKind::instrument,
                                               .family = dev::DeviceFamily::instrument };

    int blocksPlayed = 0;

    void prepare (double, int) override {}
    void reset() override { held = 0; }
    double getTailSeconds() const override { return 2.0; }

    dev::Played process (const dev::ProcessContext& context) override
    {
        ++blocksPlayed;

        for (const auto& event : context.events)
            held += event.type == dev::NoteEvent::Type::noteOn ? 1 : event.type == dev::NoteEvent::Type::noteOff && held > 0 ? -1 : 0;

        for (int channel = 0; channel < context.numChannels; ++channel)
            juce::FloatVectorOperations::fill (context.channels[channel], held > 0 ? 0.5f : 0.0f, context.numSamples);

        return { .tailSeconds = getTailSeconds() };
    }

private:
    int held = 0;
};
} // namespace

TEST_CASE ("Stopped, a runner handed only an all-notes-off, a note's end or a controller rests in a quarter of a second, not its tail")
{
    // Known bug 195: the all-notes-off of a stop asked of the song closed before reached the next song's instruments as its
    // plan came, and each, having heard something, waited for its tail before it rested (the drum sampler's 2.2 s). What
    // ends or bends what sounds leaves a device that has heard nothing with nothing to ring with; a note's start doesn't.
    using Type = dev::NoteEvent::Type;
    auto device = std::make_unique<Tailed>();
    auto& counting = *device;
    engine::DeviceRunner runner (Tailed::info, std::move (device));
    runner.prepare (rate, blockSize);

    juce::AudioBuffer<float> buffer (2, blockSize);
    std::array<dev::NoteEvent, 4> handed { dev::NoteEvent { Type::allNotesOff, 0, 0, 0.0f }, dev::NoteEvent { Type::noteOff, 10, 60, 0.0f },
                                           dev::NoteEvent { Type::controller, 20, 1, 0.5f },
                                           dev::NoteEvent { Type::pitchBend, 30, 0, 0.25f } };
    engine::DeviceRunner::Block block;
    block.events = handed;
    runner.process (buffer, 0, blockSize, block);
    block.events = {};

    // Played for a quarter of a second of silence after, then no more.
    const auto quarter = (int) (rate / 4) / blockSize + 1;
    const auto playFor = [&] (int blocks)
    {
        for (int i = 0; i < blocks; ++i)
            runner.process (buffer, 0, blockSize, block);
    };

    playFor (quarter);
    auto played = counting.blocksPlayed;
    playFor (10);
    CHECK (counting.blocksPlayed == played);

    // A note played and let go of: it waits for its tail, two seconds, before it rests.
    std::array<dev::NoteEvent, 2> note { dev::NoteEvent { Type::noteOn, 0, 60, 0.8f }, dev::NoteEvent { Type::noteOff, 100, 60, 0.0f } };
    block.events = note;
    runner.process (buffer, 0, blockSize, block);
    block.events = {};
    played = counting.blocksPlayed;
    const auto tail = (int) (2.0 * rate) / blockSize + 1;
    playFor (quarter + 10);
    CHECK (counting.blocksPlayed == played + quarter + 10);
    playFor (tail - quarter - 10);
    played = counting.blocksPlayed;
    playFor (10);
    CHECK (counting.blocksPlayed == played);
}

namespace
{
// A device that plays silence and says after each block what the test tells it to (devices::Played), with as much latency
// as it is made with, and counts the blocks it is asked to play: an effect, or an instrument.
class Saying final : public dev::Processor
{
public:
    static inline const dev::DeviceInfo info { .typeID = "testSaying",
                                               .name = "Saying",
                                               .kind = dev::DeviceKind::effect,
                                               .family = dev::DeviceFamily::instrument };
    static inline const dev::DeviceInfo instrumentInfo { .typeID = "testSayingInstrument",
                                                         .name = "Saying Instrument",
                                                         .kind = dev::DeviceKind::instrument,
                                                         .family = dev::DeviceFamily::instrument };

    explicit Saying (dev::Played saying, int latencySamples = 0)
        : says (saying),
          latency (latencySamples)
    {
    }

    dev::Played says;
    int blocksPlayed = 0;

    void prepare (double, int) override {}
    void reset() override {}
    int getLatencySamples() const override { return latency; }

    dev::Played process (const dev::ProcessContext& context) override
    {
        ++blocksPlayed;

        for (int channel = 0; channel < context.numChannels; ++channel)
            juce::FloatVectorOperations::clear (context.channels[channel], context.numSamples);

        return says;
    }

private:
    int latency = 0;
};
} // namespace

TEST_CASE ("A runner lets a device rest only as its last block said, and wakes it for an event, or the song starting if it said so")
{
    using Type = dev::NoteEvent::Type;
    const auto quarter = (int) std::ceil (rate / 4.0 / blockSize); // the blocks of silence before a device that heard nothing rests
    juce::AudioBuffer<float> buffer (2, blockSize);
    engine::DeviceRunner::Block block;

    const auto make = [] (const dev::DeviceInfo& info, dev::Played says, int latency, Saying*& device)
    {
        auto made = std::make_unique<Saying> (says, latency);
        device = made.get();
        auto runner = std::make_unique<engine::DeviceRunner> (info, std::move (made));
        runner->prepare (rate, blockSize);
        return runner;
    };

    const auto play = [&buffer, &block] (engine::DeviceRunner& runner, int blocks, std::span<dev::NoteEvent> events = {})
    {
        for (int b = 0; b < blocks; ++b)
        {
            buffer.clear();
            block.events = b == 0 ? events : std::span<dev::NoteEvent> {};
            runner.process (buffer, 0, blockSize, block);
        }

        block.events = {};
    };

    SUBCASE ("one that says it may never rest works every block of silence, stopped or playing; once it says it may, it rests")
    {
        Saying* device = nullptr;
        const auto runner = make (Saying::info, dev::neverRests, 0, device);
        play (*runner, 3 * quarter);
        block.isPlaying = true;
        play (*runner, 3 * quarter);
        CHECK (device->blocksPlayed == 6 * quarter);

        // Silent long enough already, it rests after the first block that says it may.
        device->says = dev::restsOnceQuiet;
        play (*runner, 3 * quarter);
        CHECK (device->blocksPlayed == 6 * quarter + 1);
    }

    SUBCASE ("one that said the song starting wakes it wakes in the song's first block, without a reset; one that didn't sleeps on")
    {
        for (const auto wakes : { true, false })
        {
            CAPTURE (wakes);
            Saying* device = nullptr;
            const auto runner = make (Saying::info, { .wakesAsTheSongPlays = wakes }, 0, device);
            block.isPlaying = false;
            play (*runner, 2 * quarter);
            CHECK (device->blocksPlayed == quarter);
            block.isPlaying = true;
            play (*runner, 1);
            CHECK (device->blocksPlayed == quarter + (wakes ? 1 : 0));
        }
    }

    SUBCASE ("an event alone wakes a resting device for its block, from which it waits for the silence again")
    {
        Saying* device = nullptr;
        const auto runner = make (Saying::info, dev::restsOnceQuiet, 0, device);
        play (*runner, 2 * quarter);
        REQUIRE (device->blocksPlayed == quarter);
        std::array<dev::NoteEvent, 1> controller { dev::NoteEvent { Type::controller, 10, 1, 0.5f } };
        play (*runner, 3 * quarter, controller);
        CHECK (device->blocksPlayed == 2 * quarter + 1);
    }

    SUBCASE ("an instrument doesn't rest while its sustain pedal is down after its note has ended, and rests once it is up")
    {
        constexpr int sustainPedal = 64;
        Saying* device = nullptr;
        const auto runner = make (Saying::instrumentInfo, dev::restsOnceQuiet, 0, device);
        std::array<dev::NoteEvent, 3> note { dev::NoteEvent { Type::noteOn, 0, 60, 0.8f },
                                             dev::NoteEvent { Type::controller, 1, sustainPedal, 1.0f },
                                             dev::NoteEvent { Type::noteOff, 2, 60, 0.0f } };
        play (*runner, 3 * quarter + 1, note);
        CHECK (device->blocksPlayed == 3 * quarter + 1);

        std::array<dev::NoteEvent, 1> pedalUp { dev::NoteEvent { Type::controller, 0, sustainPedal, 0.0f } };
        play (*runner, 3 * quarter, pedalUp);
        CHECK (device->blocksPlayed == 3 * quarter + 1 + quarter + 1);
    }

    SUBCASE ("one whose latency is longer than an eighth of a second waits for twice its latency before it rests")
    {
        const auto latency = (int) (0.2 * rate); // twice is 19,200 samples, longer than a quarter of a second's 12,000
        Saying* device = nullptr;
        const auto runner = make (Saying::info, dev::restsOnceQuiet, latency, device);
        play (*runner, 4 * quarter);
        CHECK (device->blocksPlayed == (2 * latency + blockSize - 1) / blockSize);
    }
}

//==============================================================================
// Devices through their runners and nodes, with the devices made for tests (TestDevices.h): an effect (a gain), an
// instrument that plays the velocity of the note it holds, and an effect with latency and a mix (a delay).
namespace
{
using phazite::test::TestDelay;
using phazite::test::TestGain;
using phazite::test::TestTone;

constexpr int deviceBlock = 512;

// A buffer of so many samples on so many channels, each at a level.
juce::AudioBuffer<float> makeLevel (int numChannels, int numSamples, float level)
{
    juce::AudioBuffer<float> buffer (numChannels, numSamples);

    for (int channel = 0; channel < numChannels; ++channel)
        juce::FloatVectorOperations::fill (buffer.getWritePointer (channel), level, numSamples);

    return buffer;
}
} // namespace

TEST_CASE ("An effect's runner gets its parameters' values and stereo audio, and reports its latency and tail")
{
    auto device = std::make_unique<TestGain>();
    auto& gain = *device;
    engine::DeviceRunner runner (TestGain::info, std::move (device));
    runner.prepare (rate, deviceBlock);
    CHECK (gain.prepared);
    CHECK_FALSE (runner.isInstrument());
    CHECK (runner.getLatencySamples() == 64);
    CHECK (runner.getTailSeconds() == doctest::Approx (1.5));

    std::vector<float> values { -6.0206f, 0.0f };
    engine::DeviceRunner::Block block;
    block.values = values;
    auto buffer = makeLevel (2, 256, 1.0f);
    runner.process (buffer, 0, 256, block);
    CHECK (buffer.getSample (0, 10) == doctest::Approx (0.5f).epsilon (0.001));
    CHECK (buffer.getSample (1, 255) == doctest::Approx (0.5f).epsilon (0.001));
    REQUIRE (gain.lastValues.size() == 2);
    CHECK (gain.lastValues[0] == doctest::Approx (-6.0206f));

    // A choice reaches the DSP as a whole number, however it was set.
    values[1] = 0.7f;

    // A mono channel is played in stereo, a stretch at a time, and gets the average back.
    auto mono = makeLevel (1, 1300, 1.0f);
    runner.process (mono, 0, 1300, block);
    CHECK (gain.lastValues[1] == doctest::Approx (1.0f));
    CHECK (gain.lastNumChannels == 2);
    CHECK (mono.getSample (0, 0) == doctest::Approx (-0.5f).epsilon (0.001));
    CHECK (mono.getSample (0, 1299) == doctest::Approx (-0.5f).epsilon (0.001));
}

TEST_CASE ("MIDI reaches a device as events at their samples, and an instrument plays them into silence")
{
    using Type = dev::NoteEvent::Type;

    // What devices use of MIDI: notes (a note-on of velocity 0 is an off), all notes off, the pitch wheel and controllers.
    const auto bend = engine::toNoteEvent (juce::MidiMessage::pitchWheel (1, 16383), 96);
    const auto on = engine::toNoteEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 64), 240);
    const auto off = engine::toNoteEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 0), 475);
    const auto controller = engine::toNoteEvent (juce::MidiMessage::controllerEvent (1, 74, 127), 504);
    const auto allOff = engine::toNoteEvent (juce::MidiMessage::allNotesOff (1), 0);
    REQUIRE (bend.has_value());
    REQUIRE (on.has_value());
    REQUIRE (off.has_value());
    REQUIRE (controller.has_value());
    REQUIRE (allOff.has_value());

    CHECK (bend->type == Type::pitchBend);
    CHECK (bend->sample == 96);
    CHECK (bend->value == doctest::Approx (8191.0f / 8192.0f));
    CHECK (on->type == Type::noteOn);
    CHECK (on->sample == 240);
    CHECK (on->number == 60);
    CHECK (on->value == doctest::Approx (64.0f / 127.0f));
    CHECK (off->type == Type::noteOff);
    CHECK (controller->type == Type::controller);
    CHECK (controller->number == 74);
    CHECK (controller->value == doctest::Approx (1.0f));
    CHECK (allOff->type == Type::allNotesOff);
    CHECK_FALSE (engine::toNoteEvent (juce::MidiMessage::songPositionPointer (16), 505).has_value());

    // Each on the MIDI channel it came on (counted from 0), a program change too: its number is the program.
    const auto program = engine::toNoteEvent (juce::MidiMessage::programChange (5, 3), 505);
    const auto onSixteen = engine::toNoteEvent (juce::MidiMessage::noteOn (16, 62, (juce::uint8) 100), 7);
    REQUIRE (program.has_value());
    REQUIRE (onSixteen.has_value());
    CHECK (program->type == Type::programChange);
    CHECK (program->number == 3);
    CHECK (program->channel == 4);
    CHECK (onSixteen->channel == 15);
    CHECK (on->channel == 0);
    CHECK (engine::toNoteEvent (juce::MidiMessage::pitchWheel (9, 0), 0)->channel == 8);

    // The keys' pressure (known bug 173: dropped): a note's, and the channel's.
    const auto aftertouch = engine::toNoteEvent (juce::MidiMessage::aftertouchChange (1, 61, 100), 10);
    const auto pressure = engine::toNoteEvent (juce::MidiMessage::channelPressureChange (1, 127), 11);
    REQUIRE (aftertouch.has_value());
    REQUIRE (pressure.has_value());
    CHECK (aftertouch->type == Type::aftertouch);
    CHECK (aftertouch->number == 61);
    CHECK (aftertouch->value == doctest::Approx (100.0f / 127.0f));
    CHECK (pressure->type == Type::channelPressure);
    CHECK (pressure->value == doctest::Approx (1.0f));

    // An instrument gets them at their samples, and plays into silence: the track's audio isn't heard.
    auto device = std::make_unique<TestTone>();
    auto& tone = *device;
    engine::DeviceRunner runner (TestTone::info, std::move (device));
    runner.prepare (rate, deviceBlock);
    REQUIRE (runner.isInstrument());

    std::vector<dev::NoteEvent> events { *allOff, *bend, *on, *off, *controller };
    const auto values = getDefaults (TestTone::info);
    engine::DeviceRunner::Block block;
    block.values = values;
    block.events = events;
    auto buffer = makeLevel (2, deviceBlock, 0.3f);
    runner.process (buffer, 0, deviceBlock, block);

    REQUIRE (tone.received.size() == 5);
    CHECK (tone.received[0].type == Type::allNotesOff);
    CHECK (tone.received[1].sample == 96);
    CHECK (tone.received[2].sample == 240);
    CHECK (tone.received[3].sample == 475);
    CHECK (tone.received[4].sample == 504);

    CHECK (buffer.getSample (0, 239) == doctest::Approx (0.0f));
    CHECK (buffer.getSample (0, 300) == doctest::Approx (64.0f / 127.0f));
    CHECK (buffer.getSample (1, 300) == doctest::Approx (64.0f / 127.0f));
    CHECK (buffer.getSample (1, 480) == doctest::Approx (0.0f));
}

TEST_CASE ("An effect's runner blends its sound with what came in at its mix, lined up with its latency")
{
    engine::DeviceRunner runner (TestDelay::info, std::make_unique<TestDelay>());
    runner.prepare (rate, deviceBlock);
    std::vector<float> values { 1.0f };
    engine::DeviceRunner::Block block;
    block.values = values;

    const auto play = [&] (float level, float mix, int length)
    {
        values[0] = mix;
        auto buffer = makeLevel (2, length, level);
        runner.process (buffer, 0, length, block);
        return buffer;
    };

    // At 100 %, only the effect: what came in, upside down.
    CHECK (play (1.0f, 1.0f, 512).getSample (0, 511) == doctest::Approx (-1.0f));

    // At 0 %, only what came in; half way, the two cancel. (Each first block ramps from the last mix.)
    play (1.0f, 0.0f, 512);
    CHECK (play (1.0f, 0.0f, 512).getSample (1, 300) == doctest::Approx (1.0f));
    play (1.0f, 0.5f, 512);
    CHECK (std::abs (play (1.0f, 0.5f, 512).getSample (0, 300)) < 1.0e-6f);

    // The sound that came in is delayed as much as the effect's, so a click and its echo come out together.
    runner.reset();
    play (0.0f, 0.5f, 512);
    auto click = makeLevel (2, 256, 0.0f);
    click.setSample (0, 0, 1.0f);
    click.setSample (1, 0, 1.0f);
    runner.process (click, 0, 256, block);
    CHECK (click.getSample (0, 0) == doctest::Approx (0.0f));
    CHECK (click.getSample (0, TestDelay::latency) == doctest::Approx (0.0f)); // half the click and half of it upside down
}

TEST_CASE ("Runners sleep once what comes in and what they play have been silent a while, and wake at the first sound")
{
    auto effectDevice = std::make_unique<TestGain>();
    auto& gain = *effectDevice;
    engine::DeviceRunner effect (TestGain::info, std::move (effectDevice));
    auto instrumentDevice = std::make_unique<TestTone>();
    auto& tone = *instrumentDevice;
    engine::DeviceRunner instrument (TestTone::info, std::move (instrumentDevice));
    effect.prepare (rate, deviceBlock);
    instrument.prepare (rate, deviceBlock);

    const std::vector<float> gainValues { -6.0206f, 0.0f };
    const auto toneValues = getDefaults (TestTone::info);
    engine::DeviceRunner::Block effectBlock, instrumentBlock;
    effectBlock.values = gainValues;
    instrumentBlock.values = toneValues;
    juce::AudioBuffer<float> buffer (2, deviceBlock);

    // The song stopped, a quarter of a second of silence (24 blocks), then both sleep: the effect too, though it reports a
    // tail of a second and a half, as nothing has come into it since it was prepared to ring with.
    const auto playSilence = [&] (int blocks)
    {
        for (int b = 0; b < blocks; ++b)
        {
            buffer.clear();
            effect.process (buffer, 0, deviceBlock, effectBlock);
            instrument.process (buffer, 0, deviceBlock, instrumentBlock);
        }
    };

    playSilence (150);
    CHECK (gain.processed == 24);
    CHECK (tone.processed == 24);

    // The first sound wakes the effect, which treats it whole.
    buffer = makeLevel (2, deviceBlock, 1.0f);
    effect.process (buffer, 0, deviceBlock, effectBlock);
    CHECK (gain.processed == 25);
    CHECK (buffer.getSample (0, 0) == doctest::Approx (0.5f).epsilon (0.001));

    // Having heard sound, it sleeps once silence has lasted as long as its tail (141 blocks).
    playSilence (150);
    CHECK (gain.processed == 25 + 141);

    // While the song plays, it waits for its tail even after a reset, nothing heard: its inner motion runs on as a render's
    // does, for a sound that comes within it.
    effect.reset();
    effectBlock.isPlaying = true;
    const auto before = gain.processed;
    playSilence (150);
    CHECK (gain.processed == before + 141);
    effectBlock.isPlaying = false;

    // A note wakes the instrument, which plays it from its sample.
    std::array<dev::NoteEvent, 1> note { dev::NoteEvent { dev::NoteEvent::Type::noteOn, 48, 60, 1.0f } };
    instrumentBlock.events = note;
    buffer.clear();
    instrument.process (buffer, 0, deviceBlock, instrumentBlock);
    CHECK (tone.processed == 25);
    CHECK (buffer.getSample (0, 47) == doctest::Approx (0.0f));
    CHECK (buffer.getSample (0, 48) == doctest::Approx (1.0f));
}

TEST_CASE ("A runner wakes a sleeping device that asks for it when its values change, not for the same values; others sleep on")
{
    // A device that a change of its values alone can make sound (devices::Played::wakesWhenValuesChange: the Filter
    // switched to Driven) was left asleep, deaf to its lanes (known bug 203 until 2026-11-18).
    for (const auto asks : { true, false })
    {
        CAPTURE (asks);
        auto device = std::make_unique<TestGain>();
        auto& gain = *device;
        gain.wakesOnValues = asks;
        engine::DeviceRunner effect (TestGain::info, std::move (device));
        effect.prepare (rate, deviceBlock);

        std::vector<float> gainValues { 0.0f, 0.0f };
        engine::DeviceRunner::Block block;
        block.values = gainValues; // each block reads them as they are then
        juce::AudioBuffer<float> buffer (2, deviceBlock);

        const auto playSilence = [&] (int blocks)
        {
            for (int b = 0; b < blocks; ++b)
            {
                buffer.clear();
                effect.process (buffer, 0, deviceBlock, block);
            }
        };

        // The song stopped, nothing heard: asleep after a quarter of a second (24 blocks). Its values again, each block told
        // they may have changed, don't wake it.
        playSilence (100);
        CHECK (gain.processed == 24);
        CHECK (block.valuesChanged);

        // Its Mode switched: one that asks wakes at once, plays the new values, and stays awake for the quarter of a second
        // again before it sleeps; one that doesn't sleeps on, as before.
        gainValues[1] = 1.0f;
        playSilence (1);
        CHECK (gain.processed == (asks ? 25 : 24));

        if (asks)
            CHECK (gain.lastValues[1] == doctest::Approx (1.0f));

        playSilence (99);
        CHECK (gain.processed == (asks ? 48 : 24));

        // Asleep on the new values, those again don't wake it.
        playSilence (50);
        CHECK (gain.processed == (asks ? 48 : 24));
    }
}

TEST_CASE ("A runner doesn't take what isn't a number for silence: its effect stays awake for it, however long it lasts")
{
    // An effect asleep doesn't look at what comes in. One that slept while what came in was no number would let it by,
    // where awake it plays silence in its place (devices::silenceWhatIsNotSound()).
    auto device = std::make_unique<TestGain>();
    auto& gain = *device;
    engine::DeviceRunner effect (TestGain::info, std::move (device));
    effect.prepare (rate, deviceBlock);

    const std::vector<float> gainValues { 0.0f, 0.0f };
    engine::DeviceRunner::Block block;
    block.values = gainValues;
    juce::AudioBuffer<float> buffer (2, deviceBlock);
    constexpr int numBlocks = 200; // longer than the silence and the tail it sleeps after (141 blocks)

    for (int b = 0; b < numBlocks; ++b)
    {
        buffer = makeLevel (2, deviceBlock, std::numeric_limits<float>::quiet_NaN());
        effect.process (buffer, 0, deviceBlock, block);
    }

    CHECK (gain.processed == numBlocks);
}

TEST_CASE ("A delay stays awake through the silence between its echoes: played live, it sounds as a render of it does")
{
    // A hit of 50 ms into Phazite's delay, a quarter note at 140 BPM (0.43 s), its echoes alone, at 44.1 kHz in blocks of
    // 441, then three seconds of silence. Until 2026-11-13 its runner put it to sleep a quarter of a second after the hit,
    // whatever tail it reported: the echoes never came, or came late, after the next sound woke it.
    constexpr double sampleRate = 44100.0;
    constexpr int block = 441, numBlocks = 300;
    using Delay = dev::Delay;

    const auto play = [] (bool isRendering)
    {
        engine::DeviceRunner runner (Delay::info, std::make_unique<Delay>());
        runner.prepare (sampleRate, block);
        auto values = getDefaults (Delay::info);
        values[Delay::note] = 8.0f; // 1/4
        values[Delay::feedback] = 0.5f;
        values[Delay::mix] = 1.0f;

        engine::DeviceRunner::Block in;
        in.values = values;
        in.tempo = 140.0;
        in.isRendering = isRendering;
        std::vector<float> out;
        juce::AudioBuffer<float> buffer (2, block);

        for (int i = 0; i < numBlocks; ++i)
        {
            buffer.clear();

            if (i < 5)
                for (int channel = 0; channel < 2; ++channel)
                    for (int sample = 0; sample < block; ++sample)
                        buffer.setSample (channel, sample, ((i * block + sample) / 20) % 2 == 0 ? 0.5f : -0.5f);

            runner.process (buffer, 0, block, in);
            in.sample += block;
            out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + block);
        }

        return out;
    };

    const auto live = play (false), rendered = play (true);
    const auto loudestFrom = [] (const std::vector<float>& sound, double fromSeconds, double toSeconds)
    {
        auto loudest = 0.0f;

        for (auto i = (size_t) (fromSeconds * sampleRate); i < (size_t) (toSeconds * sampleRate); ++i)
            loudest = std::max (loudest, std::abs (sound[i]));

        return loudest;
    };

    // The render has its first two echoes, 0.43 and 0.86 s after the hit, with silence before each.
    CHECK (loudestFrom (rendered, 0.1, 0.4) < 1.0e-4f);
    CHECK (loudestFrom (rendered, 0.43, 0.5) > 0.2f);
    CHECK (loudestFrom (rendered, 0.86, 0.95) > 0.1f);
    CHECK (live == rendered);
}

TEST_CASE ("A continuous parameter that moves between blocks glides there over the next, while choices jump")
{
    auto device = std::make_unique<TestGain>();
    auto& gain = *device;
    engine::DeviceRunner runner (TestGain::info, std::move (device));
    runner.prepare (rate, deviceBlock);
    constexpr auto step = engine::DeviceRunner::smoothingStep;
    std::vector<float> values { 0.0f, 0.0f };
    engine::DeviceRunner::Block block;
    block.values = values;
    juce::AudioBuffer<float> buffer;

    const auto play = [&]
    {
        buffer = makeLevel (2, deviceBlock, 1.0f);
        runner.process (buffer, 0, deviceBlock, block);
    };

    play();
    CHECK (buffer.getSample (0, 0) == doctest::Approx (1.0f));
    CHECK (gain.processed == 1); // a block that changes nothing plays whole

    // From 0 dB to -6 dB: a step of the way each stretch, there by the block's end.
    values[0] = -6.0206f;
    play();
    CHECK (gain.processed == 1 + deviceBlock / step);
    CHECK (buffer.getSample (0, 0) == doctest::Approx (juce::Decibels::decibelsToGain (-6.0206f * step / deviceBlock)).epsilon (0.001));
    CHECK (buffer.getSample (0, deviceBlock - 1) == doctest::Approx (0.5f).epsilon (0.001));

    for (int i = step; i < deviceBlock; i += step)
        CHECK (buffer.getSample (0, i) < buffer.getSample (0, i - step));

    // Settled: the next block plays whole again. A choice that changes jumps, with no glide.
    play();
    CHECK (gain.processed == 2 + deviceBlock / step);
    values[1] = 1.0f;
    play();
    CHECK (gain.processed == 3 + deviceBlock / step);
    CHECK (buffer.getSample (0, 0) == doctest::Approx (-0.5f).epsilon (0.001));
}

TEST_CASE ("Each stretch of a block played in stretches is handed where the song is as the stretch starts")
{
    // An LFO in time with the song takes its phase from the beat it is handed: handed the block's start again for each
    // stretch, it would be pulled back every few milliseconds while a parameter glides or is automated.
    auto device = std::make_unique<TestGain>();
    auto& gain = *device;
    engine::DeviceRunner runner (TestGain::info, std::move (device));
    runner.prepare (rate, deviceBlock);
    constexpr auto step = engine::DeviceRunner::smoothingStep;
    std::vector<float> values { 0.0f, 0.0f };
    engine::DeviceRunner::Block block;
    block.values = values;
    block.isPlaying = true;
    block.tempo = 120.0;
    block.beatsPerSample = block.tempo / 60.0 / rate;
    block.beat = 8.0;
    auto buffer = makeLevel (2, deviceBlock, 1.0f);
    runner.process (buffer, 0, deviceBlock, block);
    CHECK (gain.beats[0] == doctest::Approx (8.0));

    // A value that moves: the next block plays in stretches.
    values[0] = -6.0206f;
    block.beat = 8.0 + deviceBlock * block.beatsPerSample;
    const auto before = gain.processed;
    buffer = makeLevel (2, deviceBlock, 1.0f);
    runner.process (buffer, 0, deviceBlock, block);
    REQUIRE (gain.processed - before == deviceBlock / step);

    for (int stretch = 0; stretch < deviceBlock / step; ++stretch)
    {
        CAPTURE (stretch);
        CHECK (gain.beats[(size_t) (before + stretch) % gain.beats.size()]
               == doctest::Approx (block.beat + stretch * step * block.beatsPerSample));
    }
}

TEST_CASE ("A device's node keeps its values set by hand in their ranges, plays them, and nothing while it is off")
{
    engine::DeviceNode node (TestGain::info, std::make_unique<TestGain>());
    auto& gain = dynamic_cast<TestGain&> (node.getRunner().getProcessor());
    node.getRunner().prepare (rate, deviceBlock);

    // Its parameters start at their defaults; a value is kept to its parameter's range, a choice's to a whole number.
    CHECK (node.getValue (0) == doctest::Approx (0.0f));
    CHECK (node.getValue (1) == doctest::Approx (0.0f));
    node.setValue (0, -100.0f);
    CHECK (node.getValue (0) == doctest::Approx (-60.0f));
    node.setValue (0, -6.0206f);
    node.setValue (1, 0.7f);
    CHECK (node.getValue (1) == doctest::Approx (1.0f));

    // It plays them, and keeps what it played for the controls.
    auto buffer = makeLevel (2, deviceBlock, 1.0f);
    node.process (buffer, 0, deviceBlock, {});
    CHECK (buffer.getSample (0, 0) == doctest::Approx (-0.5f).epsilon (0.001));
    CHECK (node.getPlayedValue (0) == doctest::Approx (-6.0206f));
    CHECK (node.getPlayedValue (1) == doctest::Approx (1.0f));

    // Off, it lets the sound through untouched, without playing.
    const auto played = gain.processed;
    node.setOn (false);
    buffer = makeLevel (2, deviceBlock, 1.0f);
    node.process (buffer, 0, deviceBlock, {});
    CHECK (gain.processed == played);
    CHECK (buffer.getSample (0, 0) == doctest::Approx (1.0f));

    node.setOn (true);
    buffer = makeLevel (2, deviceBlock, 1.0f);
    node.process (buffer, 0, deviceBlock, {});
    CHECK (gain.processed > played);
    CHECK (buffer.getSample (0, 0) == doctest::Approx (-0.5f).epsilon (0.001));

    // Once nothing has moved for a block, it leaves its values as they are; a value set by hand then still comes in, gliding
    // there over a block, and is what it plays, and keeps for the controls, from the next.
    for (int block = 0; block < 3; ++block)
    {
        buffer = makeLevel (2, deviceBlock, 1.0f);
        node.process (buffer, 0, deviceBlock, {});
    }

    CHECK (node.getRunner().isSettled());
    CHECK (buffer.getSample (0, deviceBlock - 1) == doctest::Approx (-0.5f).epsilon (0.001));
    node.setValue (0, 0.0f);
    buffer = makeLevel (2, deviceBlock, 1.0f);
    node.process (buffer, 0, deviceBlock, {});
    CHECK_FALSE (node.getRunner().isSettled());
    CHECK (buffer.getSample (0, deviceBlock - 1) == doctest::Approx (-1.0f).epsilon (0.001));
    CHECK (node.getPlayedValue (0) == doctest::Approx (0.0f));

    for (int block = 0; block < 2; ++block)
    {
        buffer = makeLevel (2, deviceBlock, 1.0f);
        node.process (buffer, 0, deviceBlock, {});
    }

    CHECK (node.getRunner().isSettled());
    CHECK (buffer.getSample (0, 0) == doctest::Approx (-1.0f).epsilon (0.001));
    CHECK (node.getPlayedValue (0) == doctest::Approx (0.0f));
}

//==============================================================================
TEST_CASE ("The tempo map places each beat in samples, beats being quarter notes whatever the time signature")
{
    const engine::TempoMap plain ({ { 0.0, 120.0 } }, { { 0.0, 4, 4 } }, rate);
    CHECK (plain.toSamples (1.0) == doctest::Approx (24000.0));
    CHECK (plain.toBeats (36000.0) == doctest::Approx (1.5));
    CHECK (plain.getTempoAt (3.0) == doctest::Approx (120.0));
    CHECK (plain.getBarStart (5.5) == doctest::Approx (4.0));
    CHECK (plain.toSamples (-1.0) == doctest::Approx (-24000.0)); // before the song's start, as its first tempo goes on

    // A tempo change: the beats after it are as long as it says.
    const engine::TempoMap slower ({ { 0.0, 120.0 }, { 4.0, 60.0 } }, {}, rate);
    CHECK (slower.toSamples (5.0) == doctest::Approx (4 * 24000.0 + 48000.0));
    CHECK (slower.toBeats (4 * 24000.0 + 24000.0) == doctest::Approx (4.5));
    CHECK (slower.getSamplesPerQuarterNote (3.0) == doctest::Approx (24000.0));
    CHECK (slower.getSamplesPerQuarterNote (4.0) == doctest::Approx (48000.0));

    // In 6/8 a beat is still a quarter note, and a bar three of them, its own beat an eighth; in 3/4 a bar has three.
    const engine::TempoMap eighths ({ { 0.0, 120.0 } }, { { 0.0, 6, 8 } }, rate);
    CHECK (eighths.toSamples (1.0) == doctest::Approx (24000.0));
    CHECK (eighths.getBarStart (7.0) == doctest::Approx (6.0));
    CHECK (eighths.getBarLength (7.0) == doctest::Approx (3.0));
    CHECK (eighths.getBeatLength (7.0) == doctest::Approx (0.5));
    CHECK (eighths.getBarsAt (7.5) == doctest::Approx (2.5));
    CHECK (eighths.getSamplesPerQuarterNote (1.0) == doctest::Approx (24000.0));

    const engine::TempoMap waltz ({ { 0.0, 90.0 } }, { { 0.0, 3, 4 } }, rate);
    CHECK (waltz.getBarStart (4.5) == doctest::Approx (3.0));
    CHECK (waltz.toSamples (1.0) == doctest::Approx (32000.0));
}

TEST_CASE ("The tempo map ramps from tempo to tempo, straight or bent, holds and jumps, as an automation lane's line goes")
{
    // A straight ramp from 60 to 120 BPM over four beats: 90 half way, its beats as long as the ramp makes them (a beat
    // lasts 60 / tempo seconds, so the four last 4 ln 2 seconds), then 120 held.
    const engine::TempoMap ramp ({ { 0.0, 60.0, 0.0f }, { 4.0, 120.0 } }, {}, rate);
    CHECK (ramp.getTempoAt (2.0) == doctest::Approx (90.0));
    CHECK (ramp.getTempoAt (6.0) == doctest::Approx (120.0));
    CHECK (ramp.toSamples (4.0) == doctest::Approx (rate * 4.0 * std::log (2.0)));
    CHECK (ramp.toSamples (5.0) == doctest::Approx (rate * (4.0 * std::log (2.0) + 0.5)));
    CHECK (ramp.getSamplesPerQuarterNote (2.0) == doctest::Approx (rate * 60.0 / 90.0));
    CHECK_FALSE (ramp.isSteadyBetween (1.0, 3.0));
    CHECK (ramp.isSteadyBetween (4.0, 10.0));
    CHECK (ramp.isSteadyBetween (-2.0, 0.0)); // before the song's start, its first tempo goes on as it is
    CHECK (ramp.toSamples (-1.0) == doctest::Approx (-rate));

    // A step holds its tempo, then jumps to the next; -1 jumps to it at once.
    const engine::TempoMap step ({ { 0.0, 60.0, 1.0f }, { 4.0, 120.0 } }, {}, rate);
    CHECK (step.getTempoAt (3.99) == doctest::Approx (60.0));
    CHECK (step.toSamples (4.0) == doctest::Approx (rate * 4.0));
    CHECK (step.isSteadyBetween (0.0, 3.99));
    const engine::TempoMap jump ({ { 0.0, 60.0, -1.0f }, { 4.0, 120.0 } }, {}, rate);
    CHECK (jump.getTempoAt (0.5) == doctest::Approx (120.0));
    CHECK (jump.toSamples (4.0) == doctest::Approx (rate * 2.0));

    // A bent ramp, slow at first, is under the straight one half way and takes longer; every beat comes back from its
    // sample, through the ramps, before them and after them.
    const engine::TempoMap bent ({ { 0.0, 60.0, 0.5f }, { 4.0, 120.0 } }, {}, rate);
    CHECK (bent.getTempoAt (2.0) == doctest::Approx (66.0).epsilon (0.01));
    CHECK (bent.toSamples (4.0) > ramp.toSamples (4.0));

    for (const auto* map : { &ramp, &step, &bent })
        for (auto beat = -1.0; beat < 8.0; beat += 0.37)
            CHECK (map->toBeats (map->toSamples (beat)) == doctest::Approx (beat));

    // Down again: a ramp from 120 to 60 is as long as the one up.
    const engine::TempoMap down ({ { 0.0, 120.0, 0.0f }, { 4.0, 60.0 } }, {}, rate);
    CHECK (down.toSamples (4.0) == doctest::Approx (ramp.toSamples (4.0)));
    CHECK (down.getTempoAt (1.0) == doctest::Approx (105.0));
}

TEST_CASE ("At 120 BPM a quarter note lasts half a second in any time signature: a bar of 6/8 1.5 s, of 7/8 1.75 s")
{
    struct Signature
    {
        int numerator, denominator;
        double bar; // in quarter notes
    };

    for (const auto& signature : { Signature { 4, 4, 4.0 }, Signature { 6, 8, 3.0 }, Signature { 7, 8, 3.5 }, Signature { 3, 8, 1.5 },
                                   Signature { 2, 2, 4.0 }, Signature { 3, 4, 3.0 } })
    {
        CAPTURE (signature.numerator);
        CAPTURE (signature.denominator);
        const engine::TempoMap map ({ { 0.0, 120.0 } }, { { 0.0, signature.numerator, signature.denominator } }, rate);
        const auto bar = signature.bar;

        // Places count quarter notes, each half a second, whatever the time signature.
        CHECK (map.toSamples (1.0) == doctest::Approx (0.5 * rate));
        CHECK (map.toBeats (1.5 * rate) == doctest::Approx (3.0));
        CHECK (map.getTempoAt (bar) == doctest::Approx (120.0));

        // A bar is as many quarter notes as the time signature says (numerator x 4 / denominator), each half a second.
        CHECK (map.getBarStart (bar - 0.25) == doctest::Approx (0.0));
        CHECK (map.getBarStart (bar) == doctest::Approx (bar));
        CHECK (map.getBarStart (2.5 * bar) == doctest::Approx (2.0 * bar));
        CHECK (map.toSamples (map.getBarStart (bar + 0.1)) == doctest::Approx (bar * 0.5 * rate));
    }

    // A bar of 4/4, then 6/8: its bars three quarter notes, a second and a half each.
    const engine::TempoMap changing ({ { 0.0, 120.0 } }, { { 0.0, 4, 4 }, { 4.0, 6, 8 } }, rate);
    CHECK (changing.getBarStart (6.9) == doctest::Approx (4.0));
    CHECK (changing.getBarStart (7.0) == doctest::Approx (7.0));
    CHECK (changing.toSamples (7.0) == doctest::Approx (3.5 * rate));
    CHECK (changing.getTimeSignatureAt (7.0).denominator == 8);

    // Its bars counted from the song's start; its beats quarter notes, then eighths.
    CHECK (changing.getBarsAt (2.0) == doctest::Approx (0.5));
    CHECK (changing.getBarsAt (8.5) == doctest::Approx (2.5));
    CHECK (changing.getBarLength (3.0) == doctest::Approx (4.0));
    CHECK (changing.getBeatLength (5.0) == doctest::Approx (0.5));
    CHECK (changing.getBeatAtOrAfter (3.2) == doctest::Approx (4.0));
    CHECK (changing.getBeatAtOrAfter (4.2) == doctest::Approx (4.5));
    CHECK (changing.getBeatAtOrAfter (5.0) == doctest::Approx (5.0));
    CHECK (changing.getNextBeat (3.0) == doctest::Approx (4.0));
    CHECK (changing.getNextBeat (4.0) == doctest::Approx (4.5));

    // 6/8 part of the way through a bar of 4/4 ends that bar there, and starts on a beat of its own.
    const engine::TempoMap cut ({ { 0.0, 120.0 } }, { { 0.0, 4, 4 }, { 2.5, 6, 8 } }, rate);
    CHECK (cut.getNextBeat (2.0) == doctest::Approx (2.5));
    CHECK (cut.getNextBeat (2.5) == doctest::Approx (3.0));
    CHECK (cut.getBarStart (2.6) == doctest::Approx (2.5));
    CHECK (cut.getBarsAt (2.5) == doctest::Approx (1.0));
    CHECK (cut.getBarsAt (7.0) == doctest::Approx (2.5));
}

namespace
{
// A plan at 120 BPM in 4/4 at the test's rate, with the metronome on.
std::unique_ptr<engine::Plan> makeClickPlan (std::optional<engine::Plan::BeatRange> loop = {}, double bpm = 120.0)
{
    auto plan = std::make_unique<engine::Plan>();
    plan->tempo = engine::TempoMap ({ { 0.0, bpm } }, { { 0.0, 4, 4 } }, rate);
    plan->loop = loop;
    plan->metronome = true;
    return plan;
}

// What the metronome should play: a click starting at each of these samples (an accented one at those marked).
juce::AudioBuffer<float> expectClicks (int numSamples, std::initializer_list<std::pair<int, bool>> clicks)
{
    juce::AudioBuffer<float> expected (2, numSamples);
    expected.clear();
    const auto click = engine::makeClick (rate, false), accent = engine::makeClick (rate, true);

    for (const auto& [start, accented] : clicks)
    {
        const auto& sound = accented ? accent : click;
        const auto length = std::min (sound.getNumSamples(), numSamples - start);

        for (int channel = 0; channel < 2; ++channel)
        {
            // A click stops where the next starts.
            expected.clear (channel, start, numSamples - start);
            expected.copyFrom (channel, start, sound, 0, 0, length);
        }
    }

    return expected;
}

void requireSame (const juce::AudioBuffer<float>& actual, const juce::AudioBuffer<float>& expected)
{
    REQUIRE (actual.getNumSamples() == expected.getNumSamples());

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < actual.getNumSamples(); ++i)
            if (! juce::exactlyEqual (actual.getSample (channel, i), expected.getSample (channel, i)))
                FAIL ("sample " << i << " on channel " << channel << ": " << actual.getSample (channel, i) << ", expected "
                                << expected.getSample (channel, i));
}
} // namespace

TEST_CASE ("The engine's metronome clicks on each beat's sample, a bar's first louder, whatever the block size")
{
    for (const auto blocks : { 64, 256, 1000 })
    {
        CAPTURE (blocks);
        engine::Engine player;
        player.prepare (rate, blocks);
        player.setPlan (makeClickPlan());

        // Two seconds at 120 BPM: four beats, the first a bar's.
        requireSame (player.render (96000), expectClicks (96000, { { 0, true }, { 24000, false }, { 48000, false }, { 72000, false } }));
    }
}

TEST_CASE ("In 6/8 and 7/8 the metronome clicks on each eighth, a bar's first louder: six a bar, and seven")
{
    // At 120 BPM an eighth lasts a quarter of a second, 12000 samples. Played from bar 2, three quarter notes into 6/8 and
    // three and a half into 7/8: the first click a bar's, and the next bar's first click 1.5 and 1.75 seconds later.
    for (const auto& [numerator, barStart] : { std::pair (6, 3.0), std::pair (7, 3.5) })
    {
        CAPTURE (numerator);
        engine::Engine player;
        player.prepare (rate, blockSize);
        auto plan = makeClickPlan();
        plan->tempo = engine::TempoMap ({ { 0.0, 120.0 } }, { { 0.0, numerator, 8 } }, rate);
        player.setPlan (std::move (plan));
        player.locate (barStart);

        std::vector<std::pair<int, bool>> clicks;

        for (int eighth = 0; eighth <= numerator; ++eighth)
            clicks.emplace_back (eighth * 12000, eighth % numerator == 0);

        const auto length = numerator * 12000 + 6000;
        auto expected = expectClicks (length, {});

        for (const auto& [start, accented] : clicks)
        {
            const auto sound = engine::makeClick (rate, accented);

            for (int channel = 0; channel < 2; ++channel)
            {
                expected.clear (channel, start, length - start);
                expected.copyFrom (channel, start, sound, 0, 0, std::min (sound.getNumSamples(), length - start));
            }
        }

        requireSame (player.render (length), expected);
    }
}

TEST_CASE ("The count-in lasts a bar of the time signature where playback starts, a click on each of its beats, its first louder")
{
    // From bar 2 at 120 BPM, the metronome on: a bar of eighths (six in 6/8, 1.5 s; seven in 7/8, 1.75 s), the first a bar's,
    // then the song from bar 2, its first click a bar's again. In 4/4, four quarter notes, two seconds.
    struct Case
    {
        int numerator, denominator;
        double barStart;  // in quarter notes
        int clickSamples; // from one click to the next
    };

    for (const auto& [numerator, denominator, barStart, clickSamples] :
         { Case { 6, 8, 3.0, 12000 }, Case { 7, 8, 3.5, 12000 }, Case { 4, 4, 4.0, 24000 } })
    {
        CAPTURE (numerator);
        CAPTURE (denominator);
        engine::Engine player;
        player.prepare (rate, blockSize);
        auto plan = makeClickPlan();
        plan->tempo = engine::TempoMap ({ { 0.0, 120.0 } }, { { 0.0, numerator, denominator } }, rate);
        player.setPlan (std::move (plan));
        player.locate (barStart);
        player.play (true);

        const auto bar = numerator * clickSamples;
        const auto length = bar + 2 * clickSamples;
        juce::AudioBuffer<float> played (2, length);
        played.clear();

        for (int done = 0; done < length; done += blockSize)
        {
            float* channels[] = { played.getWritePointer (0, done), played.getWritePointer (1, done) };
            player.process (channels, 2, std::min (blockSize, length - done));
        }

        juce::AudioBuffer<float> expected (2, length);
        expected.clear();

        for (int click = 0; click <= numerator + 1; ++click)
        {
            const auto start = click * clickSamples;
            const auto sound = engine::makeClick (rate, click == 0 || click == numerator);

            for (int channel = 0; channel < 2; ++channel)
            {
                expected.clear (channel, start, length - start);
                expected.copyFrom (channel, start, sound, 0, 0, std::min (sound.getNumSamples(), length - start));
            }
        }

        requireSame (played, expected);
    }
}

TEST_CASE ("The engine's loop starts again at its start on the sample its end is on")
{
    engine::Engine player;
    player.prepare (rate, 256);

    // A loop of beats 2 to 3: from 1.5, it clicks on beat 2, then on each start again.
    player.setPlan (makeClickPlan (engine::Plan::BeatRange { 2.0, 3.0 }));
    player.locate (1.5);
    requireSame (player.render (12000 + 3 * 24000),
                 expectClicks (12000 + 3 * 24000, { { 12000, false }, { 36000, false }, { 60000, false } }));

    // Past its end, it starts at the loop's start.
    player.stop();
    player.locate (7.0);
    requireSame (player.render (24000), expectClicks (24000, { { 0, false } }));
}

namespace
{
// A plan at a tempo in 4/4 at a rate of its own, with the metronome on.
std::unique_ptr<engine::Plan> makeClickPlanAt (double sampleRate, double bpm)
{
    auto plan = std::make_unique<engine::Plan>();
    plan->tempo = engine::TempoMap ({ { 0.0, bpm } }, { { 0.0, 4, 4 } }, sampleRate);
    plan->metronome = true;
    return plan;
}

// What the metronome should play at a rate: a click starting at each of these samples, each fourth accented from the first.
juce::AudioBuffer<float> expectClicksAt (double sampleRate, int numSamples, const std::vector<int>& starts)
{
    juce::AudioBuffer<float> expected (2, numSamples);
    expected.clear();

    for (size_t i = 0; i < starts.size(); ++i)
    {
        const auto sound = engine::makeClick (sampleRate, i % 4 == 0);
        const auto start = starts[i];

        for (int channel = 0; channel < 2; ++channel)
        {
            expected.clear (channel, start, numSamples - start); // a click stops where the next starts
            expected.copyFrom (channel, start, sound, 0, 0, std::min (sound.getNumSamples(), numSamples - start));
        }
    }

    return expected;
}
} // namespace

TEST_CASE ("The metronome clicks on every beat at a tempo whose beats fall between samples, a block starting on a click's sample or not")
{
    // At 128 BPM and 44.1 kHz a beat is 20671.875 samples: beat 1 is first heard on sample 20672, where a block of 64 starts
    // (323 of them), and every beat after it on a multiple of that. Until 2026-11-13 the block before left such a click to
    // the next, which looked for its beats after its own first sample: the click was never played.
    constexpr double sampleRate = 44100.0, beatSamples = 60.0 / 128.0 * sampleRate;
    const auto length = (int) (8.5 * beatSamples);
    std::vector<int> starts;

    for (int beat = 0; beat < 9; ++beat)
        starts.push_back ((int) std::ceil (beat * beatSamples));

    REQUIRE (starts[1] % 64 == 0);

    for (const auto blocks : { 64, 441, 512 })
    {
        CAPTURE (blocks);
        engine::Engine player;
        player.prepare (sampleRate, blocks);
        player.setPlan (makeClickPlanAt (sampleRate, 128.0));
        requireSame (player.render (length), expectClicksAt (sampleRate, length, starts));
    }
}

TEST_CASE ("The count-in clicks on every beat of its bar at a tempo whose beats fall between samples")
{
    // As above, from bar 2: the count-in's bar, four clicks, then the song's, each on the first sample at or after its beat.
    constexpr double sampleRate = 44100.0, beatSamples = 60.0 / 128.0 * sampleRate;
    const auto length = (int) (5.5 * beatSamples);
    std::vector<int> starts;

    for (int beat = 0; beat < 6; ++beat)
        starts.push_back ((int) std::ceil (beat * beatSamples));

    for (const auto blocks : { 64, 441 })
    {
        CAPTURE (blocks);
        engine::Engine player;
        player.prepare (sampleRate, blocks);
        player.setPlan (makeClickPlanAt (sampleRate, 128.0));
        player.locate (4.0);
        player.play (true);

        juce::AudioBuffer<float> played (2, length);
        played.clear();

        for (int done = 0; done < length; done += blocks)
        {
            float* channels[] = { played.getWritePointer (0, done), played.getWritePointer (1, done) };
            player.process (channels, 2, std::min (blocks, length - done));
        }

        requireSame (played, expectClicksAt (sampleRate, length, starts));
    }
}

TEST_CASE ("The engine stops and locates as the message thread asks, at its next block")
{
    engine::Engine player;
    player.prepare (rate, 256);
    player.setPlan (makeClickPlan());

    // A locate between beats: the next beat, a bar's first, clicks half a beat later.
    player.locate (3.5);
    CHECK (player.getPlayheadBeat() == doctest::Approx (3.5)); // shown at once
    requireSame (player.render (24000), expectClicks (24000, { { 12000, true } }));
    CHECK (player.isPlaying());

    player.stop();
    CHECK_FALSE (player.isPlaying());
    juce::AudioBuffer<float> silence (2, 1024);
    float* channels[] = { silence.getWritePointer (0), silence.getWritePointer (1) };
    player.process (channels, 2, 1024);
    CHECK (silence.getMagnitude (0, 1024) == 0.0f);
}

TEST_CASE ("Asked more than its queue holds while no device plays it, the engine plays the transport as last asked once one does")
{
    engine::Engine player;
    player.prepare (rate, 256);
    player.setPlan (makeClickPlan());

    // Played and stopped, again and again, then put between beats and played: past 64, the queue drops what is asked.
    for (int i = 0; i < 40; ++i)
    {
        player.play();
        player.stop();
    }

    player.locate (3.5);
    player.play();

    // A device starts (prepares it): the next beat, a bar's first, clicks half a beat later.
    player.prepare (rate, 256);
    CHECK (player.getPlayheadBeat() == doctest::Approx (3.5));
    juce::AudioBuffer<float> played (2, 24000);
    played.clear();

    for (int done = 0; done < played.getNumSamples(); done += 256)
    {
        float* channels[] = { played.getWritePointer (0, done), played.getWritePointer (1, done) };
        player.process (channels, 2, std::min (256, played.getNumSamples() - done));
    }

    requireSame (played, expectClicks (24000, { { 12000, true } }));
}

TEST_CASE ("The engine tells of blocks that started more than two blocks' length after the one before, once")
{
    engine::Engine player;
    player.prepare (rate, 480); // 10 ms
    juce::AudioBuffer<float> block (2, 480);
    float* channels[] = { block.getWritePointer (0), block.getWritePointer (1) };

    // By a clock that moves only as the test says (devices/core/Clock.h), however late this thread runs. Back to back: none
    // late, and no gap.
    phazite::test::HeldClock clock;
    player.process (channels, 2, 480);
    player.process (channels, 2, 480);
    auto times = player.takeBlockTimes();
    CHECK (times.blockLength == doctest::Approx (0.01));
    CHECK (times.longestGap == doctest::Approx (0.0));
    CHECK (times.late == 0);

    // One just under two blocks' length after the one before isn't late; one 30 ms after is, and is told of once.
    clock.advance (19.0);
    player.process (channels, 2, 480);
    CHECK (player.takeBlockTimes().late == 0);
    clock.advance (30.0);
    player.process (channels, 2, 480);
    times = player.takeBlockTimes();
    CHECK (times.late == 1);
    CHECK (times.longestGap == doctest::Approx (0.03));
    CHECK (times.longestBlock < times.longestGap);
    CHECK (player.takeBlockTimes().late == 0);

    // A device started again (prepared): its first block is no gap.
    clock.advance (30.0);
    player.prepare (rate, 480);
    player.process (channels, 2, 480);
    CHECK (player.takeBlockTimes().late == 0);
}

TEST_CASE ("A new plan with another tempo leaves the playhead on its beat")
{
    engine::Engine player;
    player.prepare (rate, 256);
    player.setPlan (makeClickPlan());
    player.render (141 * 256); // to sample 36096, beat 1.504: a render plays whole blocks

    // At 60 BPM a beat is a second: from beat 1.5, the next click is half a second on.
    player.setPlan (makeClickPlan ({}, 60.0));
    player.stop();
    const auto after = player.render (48000);

    auto first = -1;

    for (int i = 0; i < after.getNumSamples() && first < 0; ++i)
        if (! juce::exactlyEqual (after.getSample (0, i), 0.0f))
            first = i;

    // The click's first sample is silent (its attack starts at 0): its second is the first heard.
    // Beat 1.504 is at sample 72192 at 60 BPM, and beat 2 at 96000.
    CHECK (first - 1 == 96000 - 72192);
}

//==============================================================================
namespace
{
// An instrument that plays a single sample of 0.5 for each note it is played, as many samples late as it says it looks ahead.
class Ticker final : public dev::Processor
{
public:
    static inline const dev::DeviceInfo info { .typeID = "testTicker",
                                               .name = "Ticker",
                                               .kind = dev::DeviceKind::instrument,
                                               .family = dev::DeviceFamily::instrument };

    explicit Ticker (int lookAhead)
        : latency (lookAhead)
    {
    }

    void prepare (double, int) override {}
    void reset() override { numDue = 0; }
    int getLatencySamples() const override { return latency; }

    dev::Played process (const dev::ProcessContext& context) override
    {
        for (const auto& event : context.events)
            if (event.type == dev::NoteEvent::Type::noteOn && numDue < (int) due.size())
                due[(size_t) numDue++] = event.sample + latency;

        for (int i = 0; i < numDue;)
        {
            if (due[(size_t) i] < context.numSamples)
            {
                for (int channel = 0; channel < context.numChannels; ++channel)
                    context.channels[channel][due[(size_t) i]] += 0.5f;

                due[(size_t) i] = due[(size_t) --numDue];
            }
            else
            {
                due[(size_t) i++] -= context.numSamples;
            }
        }

        return dev::restsOnceQuiet;
    }

private:
    int latency = 0;
    std::array<int, 64> due {};
    int numDue = 0;
};

// An effect that rings at a level of 0.25 from the first sound it hears until it is reset: a tail without an end.
class Ringer final : public dev::Processor
{
public:
    static inline const dev::DeviceInfo info { .typeID = "testRinger",
                                               .name = "Ringer",
                                               .kind = dev::DeviceKind::effect,
                                               .family = dev::DeviceFamily::instrument };

    void prepare (double, int) override {}
    void reset() override { ringing = false; }

    dev::Played process (const dev::ProcessContext& context) override
    {
        for (int i = 0; i < context.numSamples; ++i)
        {
            ringing = ringing || ! juce::exactlyEqual (context.channels[0][i], 0.0f);

            for (int channel = 0; channel < context.numChannels; ++channel)
                context.channels[channel][i] = ringing ? 0.25f : 0.0f;
        }

        return dev::neverRests;
    }

private:
    bool ringing = false;
};

// An instrument that keeps each note event it is given, at its sample from the first block's start.
class EventRecorder final : public dev::Processor
{
public:
    static inline const dev::DeviceInfo info { .typeID = "testEventRecorder",
                                               .name = "Event Recorder",
                                               .kind = dev::DeviceKind::instrument,
                                               .family = dev::DeviceFamily::instrument };

    std::vector<dev::NoteEvent> events;

    void prepare (double, int) override {}
    void reset() override {}

    dev::Played process (const dev::ProcessContext& context) override
    {
        for (auto event : context.events)
        {
            event.sample += done;
            events.push_back (event);
        }

        done += context.numSamples;
        return dev::restsOnceQuiet;
    }

private:
    int done = 0;
};

// A track of a plan: its notes, into one instrument, which is made and prepared for it.
engine::Plan::Strip makeTrack (std::int64_t id, const dev::DeviceInfo& info, std::unique_ptr<dev::Processor> instrument,
                               std::vector<engine::NoteSequence::Note> notes, int maximumBlockSize)
{
    engine::Plan::Strip strip;
    strip.id = id;
    strip.state = std::make_shared<engine::StripState>();
    strip.state->prepare (rate, maximumBlockSize);
    strip.notes = std::make_shared<const engine::NoteSequence> (std::move (notes), std::vector<engine::NoteSequence::Control> {});
    auto node = std::make_shared<engine::DeviceNode> (info, std::move (instrument));
    node->getRunner().prepare (rate, maximumBlockSize);
    strip.latency = node->getRunner().getLatencySamples();
    strip.devices.push_back ({ std::move (node), {} });
    strip.hasInstrument = true;
    return strip;
}

// The master of a plan's tracks, each delayed to line up with the latest.
engine::Plan::Strip makeMaster (const engine::Plan& plan, int maximumBlockSize)
{
    engine::Plan::Strip master;
    master.state = std::make_shared<engine::StripState>();
    master.state->prepare (rate, maximumBlockSize);

    for (const auto& strip : plan.strips)
        master.latency = std::max (master.latency, strip.latency);

    for (int i = 0; i < (int) plan.strips.size(); ++i)
    {
        const auto delay = master.latency - plan.strips[(size_t) i].latency;
        master.inputs.push_back ({ i, delay > 0 ? std::make_shared<engine::Delay> (delay) : nullptr });
    }

    return master;
}
} // namespace

TEST_CASE ("A track's notes sounding at a place are found by the sequence's index, as a look through every note before it finds them")
{
    // Known bug 85: a loop's wrap and a jump looked through every note before the playhead, on every track, in one block.
    // Notes of every length on few pitches (a long pad under short ones, notes cut short by the next on their pitch, notes
    // that start together), asked at random places and at their own edges.
    juce::Random random (85);
    std::vector<engine::NoteSequence::Note> notes;

    for (int i = 0; i < 3000; ++i)
    {
        const auto start = random.nextInt (4000) * 0.25;
        const auto length = random.nextInt (10) == 0 ? random.nextDouble() * 400.0 : 0.05 + random.nextDouble() * 2.0;
        notes.push_back ({ start, start + length, 40 + random.nextInt (24), 0.8f });
    }

    const engine::NoteSequence sequence (notes, {});
    std::vector<double> places;

    for (int i = 0; i < 2000; ++i)
        places.push_back (random.nextDouble() * 1100.0);

    for (const auto& note : sequence.getNotes())
        for (const auto offset : { -1.0e-9, 0.0, 1.0e-9 })
            places.push_back (note.start + offset);

    auto mismatches = 0;

    for (const auto before : places)
    {
        for (const auto after : { before, before + 1.0e-6, before + 0.3 })
        {
            std::vector<const engine::NoteSequence::Note*> walked, indexed;

            for (const auto& note : sequence.getNotes())
            {
                if (note.start >= before)
                    break;

                if (note.end > after)
                    walked.push_back (&note);
            }

            sequence.forEachSounding (before, after, [&indexed] (const engine::NoteSequence::Note& note) { indexed.push_back (&note); });
            mismatches += walked != indexed ? 1 : 0;
        }
    }

    CHECK (mismatches == 0);
    CHECK (sequence.getNotes().size() > 2000);

    // An import whose notes overlap on one pitch (each long, starting every quarter beat): each ends where the next starts,
    // so one of them sounds at any place, as the look through them finds.
    std::vector<engine::NoteSequence::Note> overlapping;

    for (int i = 0; i < 1000; ++i)
        overlapping.push_back ({ i * 0.25, i * 0.25 + 20.0, 60, 0.8f });

    const engine::NoteSequence oneLine (overlapping, {});

    for (const auto before : { 0.1, 10.1, 100.3, 249.9, 260.0 })
    {
        std::vector<const engine::NoteSequence::Note*> found;
        oneLine.forEachSounding (before, before, [&found] (const auto& note) { found.push_back (&note); });
        CHECK (found.size() == (before < 269.75 ? 1u : 0u));
    }

    // None, and one.
    auto count = 0;
    engine::NoteSequence().forEachSounding (10.0, 10.0, [&count] (const auto&) { ++count; });
    engine::NoteSequence ({ { 1.0, 3.0, 60, 0.8f } }, {}).forEachSounding (2.0, 2.0, [&count] (const auto&) { ++count; });
    CHECK (count == 1);
}

TEST_CASE ("Two notes of one pitch on two MIDI channels both play, each to its own end; on one channel the second ends the first")
{
    using Type = phazite::devices::NoteEvent::Type;
    using Played = std::tuple<double, Type, int>; // beat, type, channel (from 0)

    const auto played = [] (const engine::NoteSequence& sequence)
    {
        std::vector<Played> events;

        for (const auto& event : sequence.getEvents())
            events.emplace_back (event.beat, event.type, (int) event.channel);

        return events;
    };

    const auto soundingAt = [] (const engine::NoteSequence& sequence, double beat)
    {
        auto count = 0;
        sequence.forEachSounding (beat, beat, [&count] (const auto&) { ++count; });
        return count;
    };

    // Note 60 on channel 1 from beat 0 to 4, and on channel 2 from beat 1 to 3: both sound at beat 2.
    const engine::NoteSequence two ({ { 0.0, 4.0, 60, 0.8f, false, false, 0 }, { 1.0, 3.0, 60, 0.8f, false, false, 1 } }, {});
    CHECK (played (two)
           == std::vector<Played> { { 0.0, Type::noteOn, 0 },
                                    { 1.0, Type::noteOn, 1 },
                                    { 3.0, Type::noteOff, 1 },
                                    { 4.0, Type::noteOff, 0 } });
    CHECK (soundingAt (two, 2.0) == 2);
    CHECK (soundingAt (two, 3.5) == 1);

    // The same on one channel: the second ends the first where it starts, as a MIDI note can't play twice at once.
    const engine::NoteSequence one ({ { 0.0, 4.0, 60, 0.8f, false, false, 2 }, { 1.0, 3.0, 60, 0.8f, false, false, 2 } }, {});
    CHECK (played (one)
           == std::vector<Played> { { 0.0, Type::noteOn, 2 },
                                    { 1.0, Type::noteOff, 2 },
                                    { 1.0, Type::noteOn, 2 },
                                    { 3.0, Type::noteOff, 2 } });
    CHECK (soundingAt (one, 2.0) == 1);
}

TEST_CASE ("A sequence's controllers are each channel's own where playback starts, and a program change's is its program")
{
    // The mod wheel on channel 1 at beat 1 and on channel 2 at beat 2, a program change to 7 on channel 2 at beat 0.5: each
    // as it is just before a beat, by its channel, the program as its number.
    using Type = phazite::devices::NoteEvent::Type;
    const engine::NoteSequence sequence (
        { { 0.0, 8.0, 60, 0.8f } },
        { { 1.0, Type::controller, 1, 0.5f, 0 }, { 2.0, Type::controller, 1, 0.25f, 1 }, { 0.5, Type::programChange, 7, 0.0f, 1 } });
    using Found = std::tuple<Type, int, int, int, bool>; // type, channel, number, value in hundredths, held

    const auto controlsAt = [&sequence] (double beat)
    {
        std::vector<Found> found;
        sequence.forEachControlAt (beat, beat,
                                   [&found] (const engine::NoteSequence::ControlAt& control)
                                   {
                                       found.emplace_back (control.type, (int) control.channel, control.number,
                                                           juce::roundToInt (control.value * 100.0f), control.held);
                                   });
        std::sort (found.begin(), found.end());
        return found;
    };

    CHECK (controlsAt (3.0)
           == std::vector<Found> { { Type::controller, 0, 1, 50, true },
                                   { Type::controller, 1, 1, 25, true },
                                   { Type::programChange, 1, 7, 0, true } });
    CHECK (controlsAt (1.5)
           == std::vector<Found> { { Type::controller, 0, 1, 50, true },
                                   { Type::controller, 1, 1, 0, false },
                                   { Type::programChange, 1, 7, 0, true } });
    CHECK (controlsAt (0.25)
           == std::vector<Found> { { Type::controller, 0, 1, 0, false },
                                   { Type::controller, 1, 1, 0, false },
                                   { Type::programChange, 1, 0, 0, false } });
}

TEST_CASE ("The engine plays a track's notes on their samples, and ends what sounds at the loop's end and starts it again")
{
    auto plan = makeClickPlan (engine::Plan::BeatRange { 1.0, 2.0 });
    plan->metronome = false;

    // A note from beat 0.5 to 3, around the loop's start and end; at 120 BPM a beat is 24000 samples.
    plan->strips.push_back (makeTrack (1, HeldLevel::info, std::make_unique<HeldLevel>(), { { 0.5, 3.0, 60, 0.8f } }, blockSize));
    plan->strips.push_back (makeMaster (*plan, blockSize));

    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (std::move (plan));
    const auto played = player.render (24000 * 3);

    CHECK (played.getSample (0, 11999) == 0.0f);
    CHECK (played.getSample (0, 12000) == 0.5f); // the note starts
    CHECK (played.getSample (0, 47998) == 0.5f);
    CHECK (played.getSample (0, 47999) == 0.0f); // the loop's last sample: the note ends there
    CHECK (played.getSample (0, 48000) == 0.5f); // and starts again with the loop
    CHECK (played.getSample (1, 48000) == 0.5f);
}

TEST_CASE ("A slide note reaches the instrument as a slide to its pitch over its length in seconds, a portamento note as one gliding in")
{
    auto plan = makeClickPlan();
    plan->metronome = false;
    auto recorder = std::make_unique<EventRecorder>();
    auto* recorded = recorder.get();

    // C4 from beat 0 to 4, a slide to E4 at beat 1 a beat long, and G4 a portamento note at beat 4; a beat is 24000 samples.
    plan->strips.push_back (makeTrack (1, EventRecorder::info, std::move (recorder),
                                       { { 0.0, 4.0, 60, 0.8f }, { 1.0, 2.0, 64, 0.8f, true }, { 4.0, 5.0, 67, 0.8f, false, true } },
                                       blockSize));
    plan->strips.push_back (makeMaster (*plan, blockSize));

    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (std::move (plan));
    player.render (24000 * 6);

    using Type = dev::NoteEvent::Type;
    std::vector<dev::NoteEvent> events;
    std::copy_if (recorded->events.begin(), recorded->events.end(), std::back_inserter (events),
                  [] (const dev::NoteEvent& event) { return event.type != Type::allNotesOff; });

    REQUIRE (events.size() == 5);
    CHECK ((events[0].type == Type::noteOn && events[0].number == 60 && events[0].sample == 0));
    CHECK ((events[1].type == Type::slide && events[1].number == 64 && events[1].sample == 24000));
    CHECK (events[1].value == doctest::Approx (0.5f)); // a beat at 120 BPM, in seconds
    CHECK ((events[2].type == Type::noteOff && events[2].number == 60 && events[2].sample == 96000));
    CHECK ((events[3].type == Type::portamentoOn && events[3].number == 67 && events[3].sample == 96000));
    CHECK ((events[4].type == Type::noteOff && events[4].number == 67 && events[4].sample == 120000));
}

TEST_CASE ("Another song in place of the one playing has its controllers and programs played at once, what sounds in both going on; a "
           "change of the song has not")
{
    using Type = dev::NoteEvent::Type;
    using Notes = std::shared_ptr<const engine::NoteSequence>;

    // A note from beat 0 to one that rounds to the 100th block's first sample, and one that both hold on past it; the mod wheel
    // and a program from beat 0. At 120 BPM a beat is 24000 samples.
    constexpr auto switchedAt = 100 * blockSize;
    const auto makeNotes = [] (float wheel, int program) -> Notes
    {
        return std::make_shared<const engine::NoteSequence> (
            std::vector<engine::NoteSequence::Note> { { 0.0, (switchedAt - 0.3) / 24000.0, 60, 0.8f }, { 0.0, 8.0, 64, 0.8f } },
            std::vector<engine::NoteSequence::Control> { { 0.0, Type::controller, 1, wheel, 0 },
                                                         { 0.0, Type::programChange, program, 0.0f, 0 } });
    };

    const auto first = makeNotes (0.25f, 3), second = makeNotes (0.75f, 5);
    auto recorder = std::make_unique<EventRecorder>();
    auto* recorded = recorder.get();
    const auto track = makeTrack (1, EventRecorder::info, std::move (recorder), {}, blockSize);
    const auto makePlan = [&track] (const Notes& notes, std::uint64_t song)
    {
        auto plan = makeClickPlan();
        plan->metronome = false;
        plan->song = song;
        plan->strips.push_back (track);
        plan->strips.back().notes = notes;
        plan->strips.push_back (makeMaster (*plan, blockSize));
        return plan;
    };

    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (makePlan (first, 1));
    player.render (switchedAt);
    recorded->events.clear();

    // What it is played in the block after, each at its first sample: the wheel in hundredths, or -1 for none; and its program.
    auto wheel = -1, program = -1;

    SUBCASE ("The song changed")
    {
        player.setPlan (makePlan (second, 1));
    }

    SUBCASE ("Another song")
    {
        player.setPlan (makePlan (second, 2));
        wheel = 75;
        program = 5;
    }

    SUBCASE ("Another song with the same notes: on the program it has")
    {
        player.setPlan (makePlan (first, 2));
        wheel = 25;
    }

    player.render (blockSize);
    std::vector<int> wheels, programs, ends, others;

    for (const auto& event : recorded->events)
    {
        CHECK (event.sample == switchedAt);
        auto& of = event.type == Type::controller      ? wheels
                   : event.type == Type::programChange ? programs
                   : event.type == Type::noteOff       ? ends
                                                       : others;
        of.push_back (event.type == Type::controller ? juce::roundToInt (event.value * 100.0f) : event.number);
    }

    const auto once = [] (int value) { return value >= 0 ? std::vector<int> { value } : std::vector<int> {}; };
    CHECK (wheels == once (wheel));
    CHECK (programs == once (program));
    CHECK (ends == once (60)); // on its sample
    CHECK (others.empty());
}

TEST_CASE ("What the notes before left elsewhere goes back to rest where none of those played now changes it: another song's at once, "
           "a deleted lane's as the loop goes round")
{
    using Type = dev::NoteEvent::Type;
    using Notes = std::shared_ptr<const engine::NoteSequence>;

    // The pedal, expression and a volume on channel 1, a bend and pressure on channel 3, and the mod wheel, all from beat 0,
    // under a note; then the wheel alone, under that note and one more. A pedal left down held every note after it.
    std::vector<engine::NoteSequence::Control> controls { { 0.0, Type::controller, 1, 0.5f, 0 } };
    const auto wheelAlone = std::make_shared<const engine::NoteSequence> (
        std::vector<engine::NoteSequence::Note> { { 0.0, 8.0, 60, 0.8f }, { 0.0, 8.0, 64, 0.8f } }, controls);

    for (const auto& control : { engine::NoteSequence::Control { 0.0, Type::controller, 64, 1.0f, 0 },
                                 engine::NoteSequence::Control { 0.0, Type::controller, 11, 0.25f, 0 },
                                 engine::NoteSequence::Control { 0.0, Type::controller, 7, 0.25f, 0 },
                                 engine::NoteSequence::Control { 0.0, Type::pitchBend, 0, 0.5f, 2 },
                                 engine::NoteSequence::Control { 0.0, Type::channelPressure, 0, 0.75f, 2 } })
        controls.push_back (control);

    const auto all =
        std::make_shared<const engine::NoteSequence> (std::vector<engine::NoteSequence::Note> { { 0.0, 8.0, 60, 0.8f } }, controls);

    auto recorder = std::make_unique<EventRecorder>();
    auto* recorded = recorder.get();
    const auto track = makeTrack (1, EventRecorder::info, std::move (recorder), {}, blockSize);
    const auto makePlan = [&track] (const Notes& notes, std::uint64_t song)
    {
        auto plan = makeClickPlan (engine::Plan::BeatRange { 0.0, 2.0 });
        plan->metronome = false;
        plan->song = song;
        plan->strips.push_back (track);
        plan->strips.back().notes = notes;
        plan->strips.push_back (makeMaster (*plan, blockSize));
        return plan;
    };

    // What is sent in a stretch, in its order: a note by its start or end and its pitch, a control by what it is, its channel
    // and its value in hundredths.
    const auto takeSent = [recorded]
    {
        juce::StringArray sent;

        for (const auto& event : std::exchange (recorded->events, {}))
        {
            const auto value = " on " + juce::String (event.channel + 1) + " at " + juce::String (juce::roundToInt (event.value * 100.0f));
            sent.add (event.type == Type::noteOn            ? "start " + juce::String (event.number)
                      : event.type == Type::noteOff         ? "end " + juce::String (event.number)
                      : event.type == Type::controller      ? "CC " + juce::String (event.number) + value
                      : event.type == Type::pitchBend       ? "bend" + value
                      : event.type == Type::channelPressure ? "pressure" + value
                                                            : juce::String ("other"));
        }

        return sent.joinIntoString (", ").toStdString();
    };

    const std::string rest = "CC 11 on 1 at 100, CC 64 on 1 at 0, bend on 3 at 0, pressure on 3 at 0"; // the volume rests nowhere
    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (makePlan (all, 1));
    player.render (100 * blockSize);
    recorded->events.clear();

    SUBCASE ("Another song, before its notes start; and only once")
    {
        player.setPlan (makePlan (wheelAlone, 2));
        player.render (blockSize);
        CHECK (takeSent() == rest + ", CC 1 on 1 at 50, start 64");
        player.setPlan (makePlan (wheelAlone, 3));
        player.render (blockSize);
        CHECK (takeSent() == "CC 1 on 1 at 50");
    }

    SUBCASE ("Another song without notes on the track, or the song's own deleted: what sounded ends, no pedal holding it")
    {
        auto song = 1u;

        SUBCASE ("another song")
        {
            song = 2;
        }

        SUBCASE ("the song's own deleted")
        {
        }

        player.setPlan (makePlan (nullptr, song));
        player.render (blockSize);
        CHECK (takeSent() == "end 60, CC 1 on 1 at 0, " + rest);
    }

    SUBCASE ("The song's lanes deleted: as they were until the loop goes round")
    {
        player.setPlan (makePlan (wheelAlone, 1));
        player.render (blockSize);
        CHECK (takeSent() == "start 64");
        player.render (48000);
        CHECK (takeSent() == "end 60, end 64, " + rest + ", CC 1 on 1 at 50, start 60, start 64");
        player.render (48000);
        CHECK (takeSent() == "end 60, end 64, CC 1 on 1 at 50, start 60, start 64");
    }
}

TEST_CASE ("The engine played from where one note ends and the next starts plays the next alone, however its beat rounds")
{
    // At 140 BPM, beat 8 is at sample 164571.43: on sample 164571, a little before the beat.
    auto plan = makeClickPlan ({}, 140.0);
    plan->metronome = false;
    REQUIRE (plan->tempo.toBeats ((double) std::llround (plan->tempo.toSamples (8.0))) < 8.0);

    plan->strips.push_back (
        makeTrack (1, Ticker::info, std::make_unique<Ticker> (0), { { 7.0, 8.0, 60, 0.8f }, { 8.0, 9.0, 62, 0.8f } }, blockSize));
    plan->strips.push_back (makeMaster (*plan, blockSize));

    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (std::move (plan));
    player.locate (8.0);
    const auto played = player.render (blockSize);

    CHECK (played.getSample (0, 0) == 0.5f); // the second note alone: the first, which ends there, doesn't start again
    CHECK (played.getMagnitude (0, 1, blockSize - 1) == 0.0f);
}

TEST_CASE ("A note that starts on the loop's end never plays in the loop, however the loop's end rounds to a sample")
{
    // At 140 BPM and 48 kHz, beat 2 is at sample 41142.86: the loop ends on sample 41143, a little after the beat, so the
    // loop's last sample ends past the beat a note of the next bar starts on. Until 2026-11-13 that note played on the
    // loop's last sample every time round, a drum's hit in full.
    auto plan = makeClickPlan (engine::Plan::BeatRange { 0.0, 2.0 }, 140.0);
    plan->metronome = false;
    const auto loopEnd = std::llround (plan->tempo.toSamples (2.0));
    REQUIRE (plan->tempo.toBeats ((double) loopEnd) > 2.0);

    auto recorder = std::make_unique<EventRecorder>();
    auto* recorded = recorder.get();
    plan->strips.push_back (
        makeTrack (1, EventRecorder::info, std::move (recorder), { { 0.0, 1.0, 60, 0.8f }, { 2.0, 3.0, 62, 0.8f } }, blockSize));
    plan->strips.push_back (makeMaster (*plan, blockSize));

    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (std::move (plan));
    player.render ((int) (2.5 * (double) loopEnd)); // twice round and a half

    using Type = dev::NoteEvent::Type;
    std::vector<int> firstNoteStarts;

    for (const auto& event : recorded->events)
    {
        CHECK (event.number != 62);

        if (event.type == Type::noteOn && event.number == 60)
            firstNoteStarts.push_back (event.sample);
    }

    // The loop's own note starts with it each time round.
    CHECK (firstNoteStarts == std::vector<int> { 0, (int) loopEnd, 2 * (int) loopEnd });
}

TEST_CASE ("Playback started or jumping starts from silence: a tail rings on after a stop, but not into what plays next")
{
    auto plan = makeClickPlan();
    plan->metronome = false;
    auto track = makeTrack (1, Ticker::info, std::make_unique<Ticker> (0), { { 0.0, 1.0, 60, 0.8f } }, blockSize);
    auto ringer = std::make_shared<engine::DeviceNode> (Ringer::info, std::make_unique<Ringer>());
    ringer->getRunner().prepare (rate, blockSize);
    track.devices.push_back ({ std::move (ringer), {} });
    plan->strips.push_back (std::move (track));
    plan->strips.push_back (makeMaster (*plan, blockSize));

    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (std::move (plan));

    // The note at the song's start sets it ringing; a jump while playing cuts it off, where no note is, once what sounded
    // has faded out (engine::Engine::fadeSeconds).
    const auto fade = (int) std::lround (engine::Engine::fadeSeconds * rate);
    CHECK (player.render (blockSize).getSample (0, blockSize - 1) == 0.25f);
    player.locate (8.0);
    const auto jumped = player.render (blockSize);
    CHECK (jumped.getMagnitude (0, 0, fade) < 0.25f);
    CHECK (jumped.getMagnitude (0, fade, blockSize - fade) == 0.0f);

    // Back to the note, it rings again (once what follows the jump has faded in), and on after a stop.
    player.locate (0.0);
    CHECK (player.render (2 * blockSize).getSample (0, 2 * blockSize - 1) == 0.25f);
    player.stop();
    juce::AudioBuffer<float> stopped (2, blockSize);
    float* channels[] = { stopped.getWritePointer (0), stopped.getWritePointer (1) };
    player.process (channels, 2, blockSize);
    CHECK (stopped.getSample (0, blockSize - 1) == 0.25f);

    // Played again, where no note is, it is silent from the first sample.
    player.locate (8.0);
    CHECK (player.render (blockSize).getMagnitude (0, 0, blockSize) == 0.0f);
}

TEST_CASE ("The instruments of a song played after one closed as it played rest as it opens, though that one's stop reaches them")
{
    // Known bug 195: a project closed as it plays asks the engine to stop and lets go of its plan (player/playback/
    // PlaybackHost::remove()), which no block plays, so the stop is taken as the next project's plan comes, whose instruments
    // are handed its all-notes-off. Each took that for something heard, and worked through its tail before it rested as
    // that project opened, stopped (the drum sampler's 2.2 s).
    engine::Engine player;
    player.prepare (rate, blockSize);
    juce::AudioBuffer<float> out (2, blockSize);
    float* channels[] = { out.getWritePointer (0), out.getWritePointer (1) };
    const auto play = [&] (int blocks)
    {
        for (int i = 0; i < blocks; ++i)
            player.process (channels, 2, blockSize);
    };

    auto last = makeClickPlan();
    last->metronome = false;
    player.setPlan (std::move (last));
    player.play();
    play ((int) rate / blockSize);
    REQUIRE (player.isPlaying());

    // Closed as it plays, as the playback host closes it: stopped, its plan let go of, two blocks played without one, gone.
    player.stop();
    player.setPlan (nullptr);
    play (2);
    player.dropPlans();

    // The next song, of an instrument that says it rings for two seconds, stopped, from its start, as its playback session
    // gives it to the engine: it works for a quarter of a second, and no more.
    auto device = std::make_unique<Tailed>();
    auto& tailed = *device;
    auto next = makeClickPlan();
    next->metronome = false;
    next->strips.push_back (makeTrack (1, Tailed::info, std::move (device), {}, blockSize));
    next->strips.push_back (makeMaster (*next, blockSize));
    player.stop();
    player.locate (0.0);
    player.setPlan (std::move (next));

    play ((int) (rate / 4) / blockSize + 2);
    REQUIRE (tailed.blocksPlayed > 0);
    const auto played = tailed.blocksPlayed;
    play (10);
    CHECK (tailed.blocksPlayed == played);
}

namespace
{
// An instrument that plays a level of 0.5 all the time, taking its blocks whole, and keeps the longest it was handed.
class LongestBlock final : public dev::Processor
{
public:
    static inline const dev::DeviceInfo info { .typeID = "testLongestBlock",
                                               .name = "Longest Block",
                                               .kind = dev::DeviceKind::instrument,
                                               .family = dev::DeviceFamily::instrument,
                                               .traits = { .takesWholeBlocks = true } };

    int longest = 0;

    void prepare (double, int) override {}
    void reset() override {}

    dev::Played process (const dev::ProcessContext& context) override
    {
        longest = std::max (longest, context.numSamples);

        for (int channel = 0; channel < context.numChannels; ++channel)
            juce::FloatVectorOperations::fill (context.channels[channel], 0.5f, context.numSamples);

        return dev::neverRests;
    }
};
} // namespace

TEST_CASE ("A plan made for shorter blocks than the device's plays in parts that long until the plan made for them comes")
{
    // A plan made for blocks of 256 samples, whose instrument would take four times as many (so that nothing overflows if the
    // engine handed it more than its plan was made for).
    constexpr int longer = 4 * blockSize;
    const auto makePlan = [] (int madeFor, LongestBlock*& probe)
    {
        auto plan = makeClickPlan();
        plan->metronome = false;
        plan->maximumBlockSize = madeFor;
        auto instrument = std::make_unique<LongestBlock>();
        probe = instrument.get();
        plan->strips.push_back (makeTrack (1, LongestBlock::info, std::move (instrument), {}, longer));
        plan->strips.push_back (makeMaster (*plan, longer));
        return plan;
    };

    LongestBlock* probe = nullptr;
    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (makePlan (blockSize, probe));
    juce::AudioBuffer<float> played (2, longer);
    float* channels[] = { played.getWritePointer (0), played.getWritePointer (1) };
    player.process (channels, 2, blockSize);
    CHECK (probe->longest == blockSize);

    // The device starts again with blocks four times as long, and the plan made for them is still being built: the one
    // before plays them a quarter at a time, without a gap.
    player.prepare (rate, longer);
    player.process (channels, 2, longer);
    CHECK (probe->longest == blockSize);
    CHECK (juce::FloatVectorOperations::findMinAndMax (played.getReadPointer (0), longer) == juce::Range (0.5f, 0.5f));

    // The plan made for them plays them whole.
    player.setPlan (makePlan (longer, probe));
    player.process (channels, 2, longer);
    CHECK (probe->longest == longer);
}

TEST_CASE ("The engine's master lines its tracks up, each delayed as much as the latest is late")
{
    auto plan = makeClickPlan();
    plan->metronome = false;

    // A note on beat 1 on two tracks, one of whose instruments plays 100 samples late.
    plan->strips.push_back (makeTrack (1, Ticker::info, std::make_unique<Ticker> (100), { { 1.0, 1.5, 60, 0.8f } }, blockSize));
    plan->strips.push_back (makeTrack (2, Ticker::info, std::make_unique<Ticker> (0), { { 1.0, 1.5, 60, 0.8f } }, blockSize));
    plan->strips.push_back (makeMaster (*plan, blockSize));
    REQUIRE (engine::Engine::getOutputLatency (*plan) == 100);

    // A render plays ahead by the master's latency, so both ticks land together on the beat's sample.
    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (std::move (plan));
    const auto played = player.render (48000);

    CHECK (played.getSample (0, 23999) == 0.0f);
    CHECK (played.getSample (0, 24000) == 1.0f);
    CHECK (played.getSample (0, 24001) == 0.0f);
}

TEST_CASE ("A channel's pan keeps a sound's power, at its level in the middle")
{
    const auto middle = engine::getPanGains (0.0f);
    CHECK (middle.left == doctest::Approx (1.0f));
    CHECK (middle.right == doctest::Approx (1.0f));

    const auto right = engine::getPanGains (1.0f);
    CHECK (right.left == doctest::Approx (0.0f).epsilon (1.0e-6));
    CHECK (right.right == doctest::Approx (std::sqrt (2.0f)));

    for (const auto pan : { -0.8f, -0.3f, 0.25f, 0.6f })
    {
        const auto gains = engine::getPanGains (pan);
        CHECK (gains.left * gains.left + gains.right * gains.right == doctest::Approx (2.0f));
    }
}

namespace
{
// A file's samples in memory: on its first channel the sample's number in a thousandths' cycle, on any other the same negated;
// or one value throughout.
struct MemoryReader final : engine::SampleReader
{
    MemoryReader (int channels, double sampleRate, std::int64_t samples, std::optional<float> constant = {})
        : numChannels (channels),
          fileRate (sampleRate),
          length (samples),
          value (constant)
    {
    }

    int getNumChannels() const override { return numChannels; }
    double getSampleRate() const override { return fileRate; }
    std::int64_t getLength() const override { return length; }

    static float at (int channel, std::int64_t sample) { return (channel == 0 ? 1.0f : -1.0f) * (float) (sample % 1000) / 1000.0f; }

    bool read (juce::AudioBuffer<float>& buffer, std::int64_t start, int numSamples) override
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < numSamples; ++i)
                buffer.setSample (channel, i, value.has_value() ? *value : at (channel, start + i));

        return true;
    }

    // Its samples are worked out from their place: read again, the same (unless a test says otherwise).
    bool readsAgainTheSame() const override { return exact; }

    int numChannels;
    double fileRate;
    std::int64_t length;
    std::optional<float> value;
    bool exact = true;
};

// A mono file of a full-scale sine at a frequency, starting at its upward zero crossing.
struct SineReader final : engine::SampleReader
{
    SineReader (double sampleRate, double frequency, std::int64_t samples)
        : fileRate (sampleRate),
          hertz (frequency),
          length (samples)
    {
    }

    int getNumChannels() const override { return 1; }
    double getSampleRate() const override { return fileRate; }
    std::int64_t getLength() const override { return length; }

    bool read (juce::AudioBuffer<float>& buffer, std::int64_t start, int numSamples) override
    {
        for (int i = 0; i < numSamples; ++i)
            buffer.setSample (0, i, (float) std::sin (juce::MathConstants<double>::twoPi * hertz * (double) (start + i) / fileRate));

        return true;
    }

    double fileRate, hertz;
    std::int64_t length;
};

// How a stretch of a channel holds a sine at a frequency: its level, in decibels against full scale, and how far everything
// else in it (aliases, images, noise) is under that, in decibels; by least squares.
struct ToneFit
{
    double decibels = 0.0, othersUnder = 0.0;
};

ToneFit fitTone (const float* samples, int numSamples, double frequency, double sampleRate)
{
    double ss = 0.0, cc = 0.0, sc = 0.0, ys = 0.0, yc = 0.0;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto phase = juce::MathConstants<double>::twoPi * frequency * i / sampleRate;
        const auto s = std::sin (phase), c = std::cos (phase);
        ss += s * s;
        cc += c * c;
        sc += s * c;
        ys += samples[i] * s;
        yc += samples[i] * c;
    }

    const auto determinant = ss * cc - sc * sc;
    const auto a = (ys * cc - yc * sc) / determinant, b = (yc * ss - ys * sc) / determinant;
    auto residual = 0.0;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto phase = juce::MathConstants<double>::twoPi * frequency * i / sampleRate;
        const auto error = samples[i] - (a * std::sin (phase) + b * std::cos (phase));
        residual += error * error;
    }

    const auto amplitude = std::sqrt (a * a + b * b);
    const auto tonePower = 0.5 * amplitude * amplitude * numSamples;
    return { 20.0 * std::log10 (std::max (amplitude, 1.0e-12)), 10.0 * std::log10 (tonePower / std::max (residual, 1.0e-30)) };
}

// What a region plays from a sample of the song for so many, a block at a time, as a render plays it.
juce::AudioBuffer<float> playRegion (const engine::AudioRegion& region, std::int64_t from, int numSamples, double engineRate = rate)
{
    juce::AudioBuffer<float> out (2, numSamples), scratch (2, 8 * 64 + 16);
    out.clear();

    for (int done = 0; done < numSamples; done += 64)
    {
        const auto count = std::min (64, numSamples - done);
        float* channels[] = { out.getWritePointer (0, done), out.getWritePointer (1, done) };
        region.play (channels, from + done, count, engineRate, true, scratch);
    }

    return out;
}

engine::AudioRegion makeRegion (std::shared_ptr<engine::AudioFile> file, std::int64_t start, std::int64_t length, double engineRate = rate)
{
    engine::AudioRegion region;
    region.state = std::make_shared<engine::RegionState> (*file, engineRate);
    region.file = std::move (file);
    region.start = start;
    region.length = length;
    return region;
}
} // namespace

TEST_CASE ("A fade's curves start silent and end at their level: straight, convex quick at first, concave slow, S-curves between")
{
    using engine::FadeShape;
    const auto gain = [] (FadeShape shape, float bend, float along) { return engine::getFadeGain ({ shape, bend }, along); };

    for (const auto shape : { FadeShape::curve, FadeShape::sCurve })
    {
        for (const auto bend : { -1.0f, -0.5f, 0.0f, 0.3f, 1.0f })
        {
            CHECK (gain (shape, bend, 0.0f) == doctest::Approx (0.0f));
            CHECK (gain (shape, bend, 1.0f) == doctest::Approx (1.0f));

            // Rising all the way.
            for (auto along = 0.05f; along < 1.0f; along += 0.05f)
                CHECK (gain (shape, bend, along) > gain (shape, bend, along - 0.05f));
        }

        CHECK (gain (shape, 0.0f, 0.3f) == doctest::Approx (0.3f));
    }

    // Bent all the way: a quarter of a sine, quick at first or slow; an S-curve slow at both ends, or quick the other way.
    CHECK (gain (FadeShape::curve, 1.0f, 0.5f) == doctest::Approx (std::sqrt (0.5f)));
    CHECK (gain (FadeShape::curve, -1.0f, 0.5f) == doctest::Approx (1.0f - std::sqrt (0.5f)));
    CHECK (gain (FadeShape::sCurve, 1.0f, 0.5f) == doctest::Approx (0.5f));
    CHECK (gain (FadeShape::sCurve, 1.0f, 0.25f) < 0.25f);
    CHECK (gain (FadeShape::sCurve, 1.0f, 0.75f) > 0.75f);
    CHECK (gain (FadeShape::sCurve, -1.0f, 0.25f) > 0.25f);
    CHECK (gain (FadeShape::sCurve, -1.0f, 0.75f) < 0.75f);

    // Half way bent is half way from straight.
    CHECK (gain (FadeShape::curve, 0.5f, 0.5f) == doctest::Approx (0.25f + 0.5f * std::sqrt (0.5f)));
}

TEST_CASE ("An audio region plays its part of a file on its samples, at its gain, through its fades, and nothing outside")
{
    auto file = std::make_shared<engine::AudioFile> (std::make_unique<MemoryReader> (2, rate, 1000), nullptr);
    auto region = makeRegion (file, 100, 400);
    region.fileStart = 200.0;
    region.gain = 0.5f;
    region.fadeIn = 100;
    region.fadeOut = 100;
    region.fadeOutCurve = { engine::FadeShape::curve, 1.0f }; // convex

    const auto out = playRegion (region, 0, 600);
    CHECK (out.getMagnitude (0, 100) == 0.0f);
    CHECK (out.getMagnitude (500, 100) == 0.0f);

    // In the middle, the file from its start in the file, on both channels.
    for (const auto sample : { 200, 300, 399 })
    {
        const auto inFile = 200 + (sample - 100);
        CHECK (out.getSample (0, sample) == doctest::Approx (0.5f * MemoryReader::at (0, inFile)));
        CHECK (out.getSample (1, sample) == doctest::Approx (0.5f * MemoryReader::at (1, inFile)));
    }

    // Half way through the linear fade in and the convex fade out.
    CHECK (out.getSample (0, 150) == doctest::Approx (0.5f * 0.5f * MemoryReader::at (0, 250)));
    CHECK (out.getSample (0, 450) == doctest::Approx (0.5f * std::sqrt (0.5f) * MemoryReader::at (0, 550)));
}

TEST_CASE ("An audio region started inside fades in over 40 samples rather than click, and a mono file plays on both sides")
{
    auto file = std::make_shared<engine::AudioFile> (std::make_unique<MemoryReader> (1, rate, 1000, 0.8f), nullptr);
    const auto region = makeRegion (file, 0, 1000);

    const auto out = playRegion (region, 300, 200);
    CHECK (out.getSample (0, 0) < 0.1f);
    CHECK (out.getSample (0, 20) == doctest::Approx (0.8f * 21.0f / 40.0f));
    CHECK (out.getSample (0, 40) == doctest::Approx (0.8f));
    CHECK (out.getSample (1, 100) == doctest::Approx (0.8f));

    // Played on from where it played to, it doesn't fade again.
    const auto next = playRegion (region, 500, 64);
    CHECK (next.getSample (0, 0) == doctest::Approx (0.8f));
}

TEST_CASE ("An audio region of a file at another rate plays it at its own speed, in time from its first sample")
{
    auto file = std::make_shared<engine::AudioFile> (std::make_unique<MemoryReader> (1, rate / 2.0, 1000, 0.6f), nullptr);
    const auto region = makeRegion (file, 0, 2000);

    const auto out = playRegion (region, 0, 1000);
    CHECK (out.getSample (0, 500) == doctest::Approx (0.6f).epsilon (1.0e-4));
    CHECK (out.getSample (1, 999) == doctest::Approx (0.6f).epsilon (1.0e-4));

    // A low tone at 44.1 kHz comes out at 48 kHz where it was, sample for sample: the resampling hides its latency.
    constexpr double hertz = 100.0;
    auto tone = std::make_shared<engine::AudioFile> (std::make_unique<SineReader> (44100.0, hertz, 44100), nullptr);
    const auto played = playRegion (makeRegion (tone, 0, 48000), 0, 48000);
    auto worst = 0.0;

    for (int i = 2000; i < 46000; ++i)
        worst = std::max (worst, std::abs (played.getSample (0, i) - std::sin (juce::MathConstants<double>::twoPi * hertz * i / rate)));

    CHECK (worst < 0.005); // under a tenth of a sample late or early

    // A region whose state was made for another rate plays nothing rather than at the wrong speed.
    auto wrong = makeRegion (tone, 0, 48000);
    wrong.state = std::make_shared<engine::RegionState>();
    CHECK (playRegion (wrong, 0, 1000).getMagnitude (0, 1000) == 0.0f);
}

TEST_CASE ("A file at another rate keeps its top octave at its level, and nothing of it comes back as false tones")
{
    // Each tone at full scale, measured once the region has played a while.
    const auto measure = [] (double fileRate, double hertz)
    {
        auto file = std::make_shared<engine::AudioFile> (std::make_unique<SineReader> (fileRate, hertz, (std::int64_t) fileRate), nullptr);
        const auto played = playRegion (makeRegion (file, 0, 48000), 0, 40000);
        return fitTone (played.getReadPointer (0, 4000), 32768, hertz, rate);
    };

    // 44.1 kHz, the most common rate of samples, in a 48 kHz project: whole to 20 kHz (JUCE's Lagrange interpolation lost
    // 1.2 dB at 15 kHz and 4.4 dB at 20 kHz, and its false tones were 17.5 dB and 4.7 dB under them; docs/archive/dsp-audit.md).
    for (const auto hertz : { 1000.0, 10000.0, 15000.0, 20000.0 })
    {
        CAPTURE (hertz);
        const auto fit = measure (44100.0, hertz);
        CHECK (std::abs (fit.decibels) < 0.01);
        CHECK (fit.othersUnder > 100.0);
    }

    // 96 kHz, in the same project: what lies above 24 kHz is gone, not folded down (Lagrange interpolation dropped every other
    // sample there, so 30 kHz came back at 18 kHz at full level).
    for (const auto hertz : { 30000.0, 40000.0 })
    {
        CAPTURE (hertz);
        auto file = std::make_shared<engine::AudioFile> (std::make_unique<SineReader> (96000.0, hertz, 96000), nullptr);
        const auto played = playRegion (makeRegion (file, 0, 48000), 0, 40000);
        CHECK (played.getMagnitude (0, 4000, 32768) < 1.0e-5f); // more than 100 dB down
    }

    CHECK (std::abs (measure (96000.0, 15000.0).decibels) < 0.01);
}

TEST_CASE ("A file at another rate played from inside, or after a jump, fades in and plays in time from there")
{
    constexpr double hertz = 100.0;
    auto file = std::make_shared<engine::AudioFile> (std::make_unique<SineReader> (44100.0, hertz, 88200), nullptr);
    const auto region = makeRegion (file, 0, 96000);
    const auto ideal = [] (std::int64_t sample) { return std::sin (juce::MathConstants<double>::twoPi * hertz * (double) sample / rate); };

    // On from 9600, then a jump on to 28800, and back to 19200 (as to a loop's start): each where a sample of the file plays,
    // since a jump starts the file at the sample nearest (half a sample late or early at most, 11 microseconds here).
    for (const auto from : { std::int64_t { 9600 }, std::int64_t { 28800 }, std::int64_t { 19200 } })
    {
        CAPTURE (from);
        const auto played = playRegion (region, from, 6000);
        CHECK (std::abs (played.getSample (0, 0)) < 0.05f);
        auto worst = 0.0;

        for (int i = 2000; i < 6000; ++i)
            worst = std::max (worst, std::abs (played.getSample (0, i) - ideal (from + i)));

        CHECK (worst < 0.005);
    }
}

TEST_CASE ("A file at another rate made ready for where it plays from next plays from there as from nothing, to the last bit")
{
    // Known bug 85: at the loop's wrap, every clip of a file at another rate started its resampler from nothing, working
    // its filter's start through in the same block. A region's spare resampling is made ready a little a block for where it
    // plays from next (AudioRegion::prepare(): the loop's start here), and takes the first's place there.
    auto file = std::make_shared<engine::AudioFile> (std::make_unique<MemoryReader> (2, 44100.0, 200000), nullptr);
    file->readNow (0, file->getLength());
    const auto fresh = makeRegion (file, 0, 200000), warmed = makeRegion (file, 0, 200000);
    constexpr std::int64_t loopStart = 19200;
    constexpr int block = 128;
    const auto expected = playRegion (fresh, loopStart, 6000);

    // Played on further in, made ready for the loop's start a block at a time; then from there.
    juce::AudioBuffer<float> out (2, block), scratch (2, 8 * 64 + 16);
    const std::int64_t places[] = { loopStart };

    for (int b = 0; b < 100; ++b)
    {
        float* channels[] = { out.getWritePointer (0), out.getWritePointer (1) };
        const auto at = 40000 + (std::int64_t) b * block;
        warmed.play (channels, at, block, rate, false, scratch);
        warmed.prepare (at + block, true, places, rate, block);
    }

    const auto* spare = warmed.state->spare.get();
    const auto played = playRegion (warmed, loopStart, 6000);
    CHECK (warmed.state->conversion.get() == spare); // the one made ready played

    auto different = 0;

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < expected.getNumSamples(); ++i)
            different += juce::exactlyEqual (expected.getSample (channel, i), played.getSample (channel, i)) ? 0 : 1;

    CHECK (different == 0);

    // A region's own start, half a second ahead of where the song plays next, is made ready too; and nothing is for where it
    // plays on to anyway.
    auto later = makeRegion (file, 60000, 100000);
    const auto* laterSpare = later.state->spare.get();

    for (int b = 0; b < 100; ++b)
        later.prepare (60000 - 20000 + (std::int64_t) b * block, true, {}, rate, block);

    playRegion (later, 50000, 20000); // to its start and on
    CHECK (later.state->conversion.get() == laterSpare);
}

TEST_CASE ("A render's file lets go between its parts of what the last part didn't read, and plays the same, to the last bit")
{
    // The audit of 2026-11-20: a render's file let go of nothing, so an export held all the audio it had played, as floats.
    // Between two parts of a render it lets go of what the part just played didn't read (AudioFile::letGoOfUnread()), and
    // what plays is what played while it kept it all: a file two regions play in two places at once, and one at another
    // rate through its resampling, made ready ahead of its start as a render's blocks go.
    constexpr std::int64_t chunk = engine::AudioFile::chunkSamples, songLength = 30 * chunk;
    constexpr int block = 512, part = 8192;

    const auto render = [] (bool lettingGo, int& mostHeld)
    {
        // Longer than a short file (AudioFile::shortSeconds), which is kept whole: 41 s at 48 kHz, 45 s at 44.1.
        auto same = std::make_shared<engine::AudioFile> (std::make_unique<MemoryReader> (2, rate, 60 * chunk), nullptr);
        auto other = std::make_shared<engine::AudioFile> (std::make_unique<MemoryReader> (2, 44100.0, 60 * chunk), nullptr);
        auto first = makeRegion (same, 0, songLength), second = makeRegion (same, 5 * chunk, songLength - 5 * chunk),
             resampled = makeRegion (other, 3 * part + 100, songLength / 2);
        second.fileStart = 20.0 * (double) chunk + 17.0;
        resampled.fileStart = 1000.0;
        const engine::AudioRegion* regions[] = { &first, &second, &resampled };

        juce::AudioBuffer<float> out (2, (int) songLength), scratch (2, block);
        out.clear();
        mostHeld = 0;

        for (std::int64_t at = 0; at < songLength; at += block)
        {
            float* channels[] = { out.getWritePointer (0, (int) at), out.getWritePointer (1, (int) at) };

            for (const auto* region : regions)
            {
                region->play (channels, at, block, rate, true, scratch);
                region->prepare (at + block, true, {}, rate, block);
            }

            if ((at + block) % part == 0)
            {
                if (lettingGo)
                {
                    same->letGoOfUnread();
                    other->letGoOfUnread();
                }

                mostHeld = std::max (mostHeld, same->countChunksHeld() + other->countChunksHeld());
            }
        }

        return out;
    };

    auto keptAll = 0, keptSome = 0;
    const auto expected = render (false, keptAll);
    const auto played = render (true, keptSome);
    CHECK (keptAll > 30);
    CHECK (keptSome <= 6); // each place a file plays at, its chunk and the next at most

    auto different = 0;

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < expected.getNumSamples(); ++i)
            different += juce::exactlyEqual (expected.getSample (channel, i), played.getSample (channel, i)) ? 0 : 1;

    CHECK (different == 0);
    CHECK (played.getMagnitude (0, (int) songLength) > 0.5f);
}

TEST_CASE ("A render keeps whole a short file, and one whose reader may give other samples for a place read again")
{
    // The review of the audit's fix: JUCE's MP3 reader decodes a place read again from a frame before it, so a chunk let go
    // of and read again could differ from what the render played before; and a short one-shot played again and again would
    // be read from the disk each time. Only a longer file whose reader reads a place again the same is let go of.
    constexpr std::int64_t chunk = engine::AudioFile::chunkSamples;

    const auto playThrough = [] (engine::AudioFile& file)
    {
        // Every chunk read in turn, the file told between each to let go of what wasn't read since.
        for (std::int64_t at = 0; at < file.getLength(); at += chunk)
        {
            file.readNow (at, chunk);
            auto numSamples = 1;
            CHECK (file.getSamples (0, at, numSamples) != nullptr);
            file.letGoOfUnread();
        }

        return file.countChunksHeld();
    };

    auto unsure = std::make_unique<MemoryReader> (2, rate, 60 * chunk);
    unsure->exact = false;
    engine::AudioFile inexact (std::move (unsure), nullptr), shortFile (std::make_unique<MemoryReader> (2, rate, 40 * chunk), nullptr),
        exact (std::make_unique<MemoryReader> (2, rate, 60 * chunk), nullptr);

    CHECK (playThrough (inexact) == 60);   // not let go of: every chunk held
    CHECK (playThrough (shortFile) == 40); // 27 s: kept whole, as live playback keeps it
    CHECK (playThrough (exact) <= 1);      // let go of as it goes
}

TEST_CASE ("A file at another rate made ready for the loop's start follows the loop moved, and a jump's landing during its fade")
{
    // Known bug 85's review: its spare resampling is made ready for the loop's start as the plan has it now, and while a jump
    // fades out, for where it lands, all at once (the jump's 3 ms are about one block). A file of a minute at 44.1 kHz on a
    // 48 kHz engine in blocks of 128, read whole by the test after each block.
    constexpr int block = 128;
    engine::Engine player;
    player.prepare (rate, block);
    auto file = std::make_shared<engine::AudioFile> (std::make_unique<MemoryReader> (2, 44100.0, 60 * 44100), &player.getBlocksPlayed());
    file->keep (0);
    const auto region = makeRegion (file, 0, 50 * 48000);
    const auto planFor = [&region] (double loopStart, double loopEnd)
    {
        auto plan = std::make_unique<engine::Plan>();
        plan->tempo = engine::TempoMap ({ { 0.0, 120.0 } }, { { 0.0, 4, 4 } }, rate);
        plan->loop = engine::Plan::BeatRange { loopStart, loopEnd };
        plan->maximumBlockSize = block;
        engine::Plan::Strip track, master;
        track.id = 1;

        for (auto* strip : { &track, &master })
        {
            strip->state = std::make_shared<engine::StripState>();
            strip->state->prepare (rate, block);
        }

        track.audio.push_back (region);
        master.inputs.push_back ({ 0, nullptr });
        plan->strips.push_back (std::move (track));
        plan->strips.push_back (std::move (master));
        return plan;
    };

    juce::AudioBuffer<float> out (2, block);
    const auto play = [&] (int blocks)
    {
        for (int i = 0; i < blocks; ++i)
        {
            float* channels[] = { out.getWritePointer (0), out.getWritePointer (1) };
            player.process (channels, 2, block);

            while (file->readNext())
            {
            }
        }
    };

    // Playing in a loop from beat 4 to 8, which then moves to start at beat 6: its spare is made ready for beat 6, and
    // takes the first's place there as the loop goes round.
    player.setPlan (planFor (4.0, 8.0));
    player.locate (4.0);
    player.play();
    play (100);
    player.setPlan (planFor (6.0, 8.0));
    play (200); // the spare made ready for beat 6, ahead of the loop's end
    const auto* spare = region.state->spare.get();
    play (750); // round the loop: at beat 8 (2 s in), back to 6
    CHECK (region.state->conversion.get() == spare);

    // A jump to beat 7, in the loop: during its fade out, the spare made ready for where it lands, which plays from there.
    play (10);
    const auto* beforeJump = region.state->spare.get();
    player.locate (7.0);
    play (5);
    CHECK (region.state->conversion.get() == beforeJump);
}

namespace
{
// An instrument that keeps the pitch of each note's start it is given, and how many blocks it had played before it.
struct NoteStarts final : dev::Processor
{
    static inline const dev::DeviceInfo info { .typeID = "testNoteStarts",
                                               .name = "Note Starts",
                                               .kind = dev::DeviceKind::instrument,
                                               .family = dev::DeviceFamily::instrument };

    struct Start
    {
        int pitch = 0, block = 0, sample = 0;
    };

    void prepare (double, int) override { starts.reserve (64); }
    void reset() override {}

    dev::Played process (const dev::ProcessContext& context) override
    {
        for (const auto& event : context.events)
            if (event.type == dev::NoteEvent::Type::noteOn)
                starts.push_back ({ event.number, blocks, event.sample });

        ++blocks;
        return dev::restsOnceQuiet;
    }

    std::vector<Start> starts;
    int blocks = 0;
};

// An engine at 48 kHz in blocks of 128 playing one track of an audio clip of a stereo file in memory, read whole, at a rate
// of its own, from the song's start for 40 seconds; at 120 BPM. And, if asked, a track (ID 2) of an instrument played live.
struct LandingPlayer
{
    explicit LandingPlayer (double fileRate, bool holds = true, bool withInstrument = false)
    {
        player.prepare (rate, block);
        player.setHoldsLandings (holds);
        auto file =
            std::make_shared<engine::AudioFile> (std::make_unique<MemoryReader> (2, fileRate, (std::int64_t) (45.0 * fileRate)), nullptr);
        file->readNow (0, file->getLength());
        auto plan = std::make_unique<engine::Plan>();
        plan->tempo = engine::TempoMap ({ { 0.0, 120.0 } }, { { 0.0, 4, 4 } }, rate);
        plan->maximumBlockSize = block;
        engine::Plan::Strip track, live, master;
        track.id = 1;
        live.id = 2;

        for (auto* strip : { &track, &live, &master })
        {
            strip->state = std::make_shared<engine::StripState>();
            strip->state->prepare (rate, block);
        }

        region = makeRegion (file, 0, 40 * 48000);
        track.audio.push_back (region);
        master.inputs.push_back ({ 0, nullptr });
        plan->strips.push_back (std::move (track));

        if (withInstrument)
        {
            auto starts = std::make_unique<NoteStarts>();
            instrument = starts.get();
            auto node = std::make_shared<engine::DeviceNode> (NoteStarts::info, std::move (starts));
            node->getRunner().prepare (rate, block);
            live.devices.push_back ({ std::move (node), {} });
            live.hasInstrument = true;
            master.inputs.push_back ({ 1, nullptr });
            plan->strips.push_back (std::move (live));
        }

        plan->strips.push_back (std::move (master));
        player.setPlan (std::move (plan));
    }

    // So many blocks, what came out on the left.
    std::vector<float> play (int blocks)
    {
        std::vector<float> out;
        juce::AudioBuffer<float> buffer (2, block);

        for (int i = 0; i < blocks; ++i)
        {
            float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
            player.process (channels, 2, block);
            out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + block);
        }

        return out;
    }

    // How many of the samples played aren't silent.
    static int countSounding (const std::vector<float>& out)
    {
        return (int) std::count_if (out.begin(), out.end(), [] (float sample) { return ! juce::exactlyEqual (sample, 0.0f); });
    }

    static constexpr int block = 128;
    engine::Engine player;
    engine::AudioRegion region;
    NoteStarts* instrument = nullptr;
};
} // namespace

TEST_CASE ("A jump among clips at another rate is held, silent, for whole blocks while they are made ready, then plays as at once")
{
    // Known bug 85's review: forty clips at another rate made ready all at once in a jump's fade cost a block 46 % more on
    // four threads. A jump that lands among them is held, silent and for whole blocks, while each makes its resampling ready
    // a share of each block (20 ms at most), then plays from there to the last bit as it would have at once.
    LandingPlayer held (44100.0), atOnce (44100.0, false);

    for (auto* player : { &held, &atOnce })
    {
        player->player.locate (2.0);
        player->player.play();
    }

    auto heldOut = held.play (50), atOnceOut = atOnce.play (50);
    CHECK (heldOut == atOnceOut);

    held.player.locate (20.0);
    atOnce.player.locate (20.0);
    heldOut = held.play (40);
    atOnceOut = atOnce.play (40);

    // Where they part (the landing, after the 3 ms fade out), the held one is silent for whole blocks, then the same.
    size_t landing = 0;

    while (landing < heldOut.size() && juce::exactlyEqual (heldOut[landing], atOnceOut[landing]))
        ++landing;

    REQUIRE (landing < heldOut.size());
    auto blocksHeld = 0;

    for (int k = 1; k <= 8 && blocksHeld == 0; ++k)
    {
        const auto shift = (size_t) (k * LandingPlayer::block);
        auto same = landing + shift + 2000 <= heldOut.size();

        for (size_t i = 0; same && i < shift; ++i)
            same = juce::exactlyEqual (heldOut[landing + i], 0.0f);

        for (size_t i = 0; same && i < 2000; ++i)
            same = juce::exactlyEqual (heldOut[landing + shift + i], atOnceOut[landing + i]);

        if (same)
            blocksHeld = k;
    }

    CHECK (blocksHeld >= 1);
    CHECK (blocksHeld * LandingPlayer::block <= (int) (engine::Engine::maximumHoldSeconds * rate)); // 20 ms at most
}

TEST_CASE ("A jump with no clip at another rate to make ready, or one not read where it lands, isn't held at all")
{
    // A file at the engine's rate: the same as played at once, sample for sample.
    LandingPlayer held (rate), atOnce (rate, false);

    for (auto* player : { &held, &atOnce })
    {
        player->player.locate (2.0);
        player->player.play();
        player->play (50);
        player->player.locate (20.0);
    }

    CHECK (held.play (40) == atOnce.play (40));

    // A file at another rate not read where the jump lands: never waited for (it fades in once read).
    std::atomic<std::uint64_t> blocks { 0 };
    auto file = std::make_shared<engine::AudioFile> (std::make_unique<MemoryReader> (2, 44100.0, 600 * 44100), &blocks);
    const auto region = makeRegion (file, 0, 500 * 48000);
    CHECK_FALSE (region.needsPreparing (100 * 48000, rate));
    file->readNow (100 * 44100, 1);
    CHECK (region.needsPreparing (100 * 48000, rate));
}

TEST_CASE ("Held where a jump landed, the playhead waits there, a take starts there, and another jump is taken at once, not held")
{
    LandingPlayer held (44100.0);
    held.player.locate (2.0);
    held.player.play();
    held.play (50);

    // A take that goes on from where the jump lands (as Take::start() makes it).
    auto recording = std::make_unique<engine::Recording> (std::vector<std::unique_ptr<engine::Recording::Input>>());
    auto* take = recording.get();
    take->startAfterLocate (held.player.getLocatesTaken(), held.player.getLocatesAsked() + 1);
    held.player.setRecording (std::move (recording));
    held.player.locate (20.0);
    held.play (2); // the fade out (144 samples), and held from there

    CHECK_FALSE (take->hasStarted());
    CHECK (held.player.getPlayheadBeat() == doctest::Approx (20.0)); // waiting there
    held.play (10);
    REQUIRE (take->hasStarted());
    CHECK (take->getStartSample() == 20 * 24000);

    // Another jump while held, after a run's gap (a tenth of a second): taken at once, from silence (no fade out of what
    // doesn't sound), and not held again: it plays from there at once, from what is ready, as a jump did before holds.
    held.play (40);
    held.player.locate (15.0);
    const auto fading = held.play (2); // the fade out, and held
    CHECK (std::all_of (fading.end() - 100, fading.end(), [] (float sample) { return juce::exactlyEqual (sample, 0.0f); }));
    held.player.locate (25.0);
    const auto taken = held.play (1);
    CHECK (std::any_of (taken.begin(), taken.end(), [] (float sample) { return ! juce::exactlyEqual (sample, 0.0f); }));
    held.play (20);
    const auto beatsPerBlock = LandingPlayer::block / 24000.0;
    CHECK (held.player.getPlayheadBeat() >= 25.0 + 20 * beatsPerBlock - 1.0e-9);
    CHECK (held.player.getPlayheadBeat() < 25.0 + 22 * beatsPerBlock);
}

TEST_CASE ("A song started again among clips at another rate is held where it lands, as a jump is, unless it counts in there")
{
    // The count-in makes them ready itself, and the song starts when it ends, on its sample.
    for (const auto countsIn : { false, true })
    {
        CAPTURE (countsIn);
        LandingPlayer held (44100.0);
        held.player.play();
        held.play (50);
        auto recording = std::make_unique<engine::Recording> (std::vector<std::unique_ptr<engine::Recording::Input>>());
        const auto* take = recording.get();
        recording->startAfterLocate (held.player.getLocatesTaken(), held.player.getLocatesAsked() + 1);
        held.player.setRecording (std::move (recording));
        const auto landing = held.player.getClock() + (std::int64_t) std::lround (engine::Engine::fadeSeconds * rate);
        held.player.startAgain (20.0, countsIn);
        held.play (96000 / LandingPlayer::block + 20);
        REQUIRE (take->hasStarted());
        CHECK (take->getStartSample() == 20 * 24000);

        if (countsIn)
            CHECK (take->getStartClock() == landing + 96000);
        else
            CHECK (take->getStartClock() > landing);
    }
}

TEST_CASE ("Jumps in a run, as the playhead is dragged while the song plays, are held once at most: the drag sounds as it did")
{
    // The review of known bug 85: dragging the playhead while the song plays locates about every 16 ms, each among clips at
    // another rate not ready where it lands; each was held a block or more, so the drag was silent throughout, where before
    // holds each jump played on from where it landed until the next. A jump within a tenth of a second of the one before (or
    // during a hold) isn't held; so a run is silent for 20 ms at most, at its first jump.
    LandingPlayer held (44100.0), atOnce (44100.0, false);
    std::array<int, 2> sounding {};

    for (auto* player : { &held, &atOnce })
    {
        player->player.locate (2.0);
        player->player.play();
        player->play (50);
        auto& count = sounding[player == &held ? 0 : 1];

        for (int i = 0; i < 62; ++i) // a second, a locate every 6 blocks (16 ms)
        {
            player->player.locate (4.0 + std::fmod (i * 7.37, 70.0));
            count += LandingPlayer::countSounding (player->play (6));
        }
    }

    CAPTURE (sounding[0]);
    CAPTURE (sounding[1]);
    CHECK (sounding[1] > 62 * 6 * LandingPlayer::block / 2); // it sounds between the jumps
    CHECK (sounding[0] >= sounding[1] - (int) (engine::Engine::maximumHoldSeconds * rate));
}

TEST_CASE ("A jump during a count-in isn't held: the song starts on time after it")
{
    // The review of known bug 85: the count-in makes the clips ready where the song starts; a hold, which lasts a block at
    // least, made the downbeat late.
    LandingPlayer straight (44100.0), jumped (44100.0);
    straight.player.locate (20.0);
    straight.player.play (true);
    const auto expected = straight.play (750 + 40); // the count-in, a bar at 120 BPM: 750 blocks

    jumped.player.locate (2.0);
    jumped.player.play (true);
    auto played = jumped.play (100);
    jumped.player.locate (20.0);
    const auto rest = jumped.play (750 + 40 - 100);
    played.insert (played.end(), rest.begin(), rest.end());

    const auto songStart = (std::ptrdiff_t) (750 * LandingPlayer::block);
    REQUIRE (std::any_of (expected.begin() + songStart, expected.end(), [] (float sample) { return ! juce::exactlyEqual (sample, 0.0f); }));
    CHECK (std::equal (expected.begin() + songStart, expected.end(), played.begin() + songStart));
}

TEST_CASE ("Live notes taken into the block a hold starts in, after where it starts, play where it lands")
{
    // The review of known bug 85: what was played live in the last moments before a jump landed, which the block it landed
    // in took from the queue, was lost if the hold started before it.
    LandingPlayer held (44100.0, true, true);
    held.player.locate (2.0);
    held.player.play();
    held.play (50);
    REQUIRE (held.instrument != nullptr);
    REQUIRE (held.instrument->starts.empty());

    // The jump's fade out: 144 samples, so it lands 16 samples into the second block, and is held from there. A note played
    // a millisecond or more after the first block started falls after that in the second (48 samples or more in).
    held.player.locate (20.0);
    const auto firstStarted = juce::Time::getMillisecondCounterHiRes();
    held.play (1);

    while (juce::Time::getMillisecondCounterHiRes() < firstStarted + 1.0)
        std::this_thread::yield();

    held.player.playLive (2, { dev::NoteEvent::Type::noteOn, 0, 60, 1.0f });
    const auto landedIn = held.play (1);
    CHECK (std::all_of (landedIn.begin() + 16, landedIn.end(), [] (float sample) { return juce::exactlyEqual (sample, 0.0f); })); // held
    CHECK (held.instrument->starts.empty());

    // And one played while it is held.
    held.player.playLive (2, { dev::NoteEvent::Type::noteOn, 0, 62, 1.0f });
    held.play (10);
    REQUIRE (held.instrument->starts.size() == 2);
    CHECK (held.instrument->starts[0].pitch == 60);
    CHECK (held.instrument->starts[1].pitch == 62);
    CHECK (held.instrument->starts[0].block == held.instrument->starts[1].block); // both where it lands
}

TEST_CASE ("A note's pressure goes to the chain of an instrument container that holds the note, and the channel's to every chain")
{
    // Known bug 173's review: an instrument container splits notes by key and velocity among its chains.
    using Type = dev::NoteEvent::Type;
    engine::ChainState low, high;
    low.setNotes (0, 59, 1, 127);
    high.setNotes (60, 127, 1, 127);
    const dev::NoteEvent on { Type::noteOn, 0, 64, 0.8f }, pressed { Type::aftertouch, 1, 64, 0.5f },
        pressure { Type::channelPressure, 2, 0, 0.5f }, off { Type::noteOff, 3, 64, 0.0f };
    CHECK_FALSE (low.takes (on));
    CHECK (high.takes (on));
    CHECK_FALSE (low.takes (pressed));
    CHECK (high.takes (pressed));
    CHECK (low.takes (pressure));
    CHECK (high.takes (pressure));
    CHECK (high.takes (off));
    CHECK_FALSE (high.takes (pressed)); // the note ended there
}

TEST_CASE ("A take that goes on after a jump starts where the playhead lands, handed on by the take before while a block plays that one")
{
    // Known bug 38: the take after a jump started when the message thread gave it to the engine, after it had finished the
    // one before, and what played meanwhile from where the playhead landed wasn't recorded. Here the next take is made as the
    // jump is asked for, and given to the engine only later: the take before, which the engine still plays, hands it on.
    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (makeClickPlan());
    juce::AudioBuffer<float> out (2, blockSize);
    const auto playBlocks = [&player, &out] (int count)
    {
        for (int i = 0; i < count; ++i)
            player.process (out.getArrayOfWritePointers(), 2, blockSize);
    };

    auto first = std::make_unique<engine::Recording> (std::vector<std::unique_ptr<engine::Recording::Input>>());
    auto* firstTake = first.get();
    player.setRecording (std::move (first));
    player.play();
    playBlocks (10);
    CHECK (firstTake->getStartSample() == 0);
    CHECK (firstTake->getLength() == 10 * blockSize);

    // A jump to beat 8, which fades out over 144 samples first; the next take waits for it.
    player.locate (8.0);
    auto next = std::make_unique<engine::Recording> (std::vector<std::unique_ptr<engine::Recording::Input>>());
    next->startAfterLocate (player.getLocatesTaken(), player.getLocatesAsked());
    firstTake->continueInto (*next);
    playBlocks (10);
    CHECK (firstTake->getLength() == 10 * blockSize); // nothing while the jump faded out, nor after it
    REQUIRE (next->hasStarted());
    CHECK (next->getStartSample() == 8 * 24000);
    CHECK (next->getLength() == 10 * blockSize - 144);

    // Given to the engine, it goes on without a break; a stop ends it.
    auto* nextTake = next.get();
    player.setRecording (std::move (next));
    playBlocks (2);
    CHECK (nextTake->getLength() == 12 * blockSize - 144);
    player.stop();
    playBlocks (1);
    CHECK (nextTake->hasEnded());
    CHECK (nextTake->getLength() == 12 * blockSize - 144);

    // Given before the jump is taken, it records nothing until it is.
    player.play();
    auto waiting = std::make_unique<engine::Recording> (std::vector<std::unique_ptr<engine::Recording::Input>>());
    auto* waitingTake = waiting.get();
    waiting->startAfterLocate (player.getLocatesTaken(), player.getLocatesAsked() + 1);
    player.setRecording (std::move (waiting));
    playBlocks (2);
    CHECK_FALSE (waitingTake->hasStarted());
    player.locate (4.0);
    playBlocks (2);
    REQUIRE (waitingTake->hasStarted());
    CHECK (waitingTake->getStartSample() == 4 * 24000);
    player.setRecording (nullptr);
}

TEST_CASE ("The playhead heard a while ago is folded into a loop shorter than a block, and counts the times round")
{
    // A reviewer, of known bug 103's fix: the place heard took the loop's length off once, so with a loop shorter than a block
    // it could still be past the loop's end. Blocks of 10 ms at a beat a second (0.001 beats a millisecond), a loop of 0.004.
    // The engine counts its times round where it goes round (Engine::process()), and stamps each block with them.
    engine::PlayheadStamps stamps;
    stamps.publish ({ 1.0, 1000.0, 0.001, 10.0, 7, 0, false });  // beats 1 to 1.01
    stamps.publish ({ 1.01, 1010.0, 0.001, 10.0, 7, 0, false }); // on: the same round
    stamps.publish ({ 0.5, 1020.0, 0.001, 10.0, 7, 1, false });  // the loop went round as it started
    stamps.publish ({ 2.0, 1030.0, 0.001, 10.0, 8, 1, true });   // a locate; and round the loop in it

    CHECK (stamps.getPlaceBefore (1035.0, 0.0)->round == 1);
    CHECK (stamps.getPlaceBefore (1015.0 + 20.0, 20.0)->beat == doctest::Approx (2.0)); // not back across the locate

    // Folded: 2.009 into the loop from 2.0 to 2.004 is 0.001 into it, a round on.
    const auto folded = stamps.getPlaceBefore (1039.0, 0.0, 2.0, 2.004);
    REQUIRE (folded.has_value());
    CHECK (folded->beat >= 2.0);
    CHECK (folded->beat < 2.004);
    CHECK (folded->beat == doctest::Approx (2.001));
    CHECK (folded->round == 2);

    // A block that didn't go round, its starting speed running past the loop's end (the tempo slowing): at the end, the same
    // round (a reviewer, 2026-11-15: a round was counted there).
    stamps.publish ({ 3.0, 1040.0, 0.001, 10.0, 8, 1, false });
    const auto ahead = stamps.getPlaceBefore (1049.0, 0.0, 2.0, 3.005);
    REQUIRE (ahead.has_value());
    CHECK (ahead->beat == doctest::Approx (3.005));
    CHECK (ahead->round == 1);
}

TEST_CASE ("A recorded input whose reader falls a whole buffer behind gives silence for what it lost, and what came after it in its place")
{
    // Known bug 12 until 2026-11-10: what came in after the frames lost was read straight after what came before them, so
    // that a take played early after its writing thread stalled. A mono input into a buffer of 1000 frames (which holds 999),
    // in blocks of 100, each frame its own number from 1, so that silence shows.
    engine::Recording::Input input ({ 0 }, 1000);
    std::array<float, 100> block {};
    auto next = 1.0f;
    std::vector<float> taken;
    std::int64_t silent = 0;

    const auto write = [&input, &block, &next]
    {
        for (auto& sample : block)
            sample = next++;

        const float* channels[] = { block.data() };
        input.write (channels, 1, 0, (int) block.size());
    };

    const auto take = [&input, &taken, &silent] (std::int64_t most)
    {
        return input.read (
            most,
            [&taken] (const float* const* channels, int numChannels, int count)
            {
                CHECK (numChannels == 1);
                taken.insert (taken.end(), channels[0], channels[0] + count);
            },
            [&taken, &silent] (std::int64_t count)
            {
                taken.insert (taken.end(), (size_t) count, 0.0f);
                silent += count;
            });
    };

    // Nine blocks fit, frames 1 to 900; the next three find the buffer full, and are lost.
    for (int i = 0; i < 12; ++i)
        write();

    // The reader takes 500, which makes room: the next block comes in, the gap before it noted.
    CHECK (take (500) == 500);
    write();

    // The rest: what came in before the gap, silence for the 300 frames lost, then what came after, in its place.
    CHECK (take (1 << 16) == 800);
    CHECK (silent == 300);
    REQUIRE (taken.size() == 1300);

    for (size_t i = 0; i < taken.size(); ++i)
    {
        CAPTURE (i);
        CHECK (taken[i] == (i >= 900 && i < 1200 ? 0.0f : (float) (i + 1)));
    }

    CHECK (take (1 << 16) == 0);

    // A reader asked for less stops inside a gap, and goes on from there.
    for (int i = 0; i < 9; ++i)
        write(); // frames 1301 to 2200

    for (int i = 0; i < 2; ++i)
        write(); // lost: frames 2201 to 2400

    CHECK (take (100) == 100);     // room for the next block
    write();                       // frames 2401 to 2500, the gap before them noted
    CHECK (take (900) == 900);     // up to frame 2300, the last 100 of them silence
    CHECK (take (1 << 16) == 200); // the rest of the gap, then what came after it
    REQUIRE (taken.size() == 2500);

    for (size_t i = 1300; i < taken.size(); ++i)
    {
        CAPTURE (i);
        CHECK (taken[i] == (i >= 2200 && i < 2400 ? 0.0f : (float) (i + 1)));
    }
}

TEST_CASE ("A long audio file is read ahead of where it plays, each clip's start kept, and what it played long ago let go of")
{
    // At 1 kHz, 200 s is 7 chunks, of which it reads one ahead.
    std::atomic<std::uint64_t> blocks { 0 };
    engine::AudioFile file (std::make_unique<MemoryReader> (1, 1000.0, 200000), &blocks);
    const auto chunk = engine::AudioFile::chunkSamples;

    auto count = 64;
    CHECK (file.getSamples (0, 0, count) == nullptr); // not read yet: silence
    CHECK (count == 64);

    file.keep (3 * chunk + 10);
    CHECK (file.readNext()); // the clip's start first
    CHECK (file.readNext()); // then where it plays
    CHECK (! file.readNext());

    count = 64;
    const auto* samples = file.getSamples (0, 3 * chunk + 10, count);
    REQUIRE (samples != nullptr);
    CHECK (samples[0] == doctest::Approx (MemoryReader::at (0, 3 * chunk + 10)));

    count = 64;
    REQUIRE (file.getSamples (0, 0, count) != nullptr);

    // Played on to chunk 5, some blocks later: it reads that, and lets go of the first, which goes once the engine has played
    // on.
    blocks += 10;
    count = 64;
    CHECK (file.getSamples (0, 5 * chunk, count) == nullptr);
    CHECK (file.readNext());
    CHECK (! file.readNext());

    count = 64;
    CHECK (file.getSamples (0, 5 * chunk, count) != nullptr);
    count = 64;
    CHECK (file.getSamples (0, 3 * chunk + 10, count) != nullptr); // kept
    count = 64;
    CHECK (file.getSamples (0, 0, count) == nullptr);

    // The last samples of a chunk: as many as are left of it.
    count = 64;
    file.getSamples (0, 6 * chunk - 10, count);
    CHECK (count == 10);
}

TEST_CASE ("A long audio file two clips play at once is read ahead of both, and neither's part of it is let go")
{
    // At 1 kHz, 300 s is 10 chunks, of which it reads one ahead of each place it plays: one clip from the start, another from
    // chunk 6, both read in every block (a vocal doubled on a second track, a few seconds late).
    std::atomic<std::uint64_t> blocks { 0 };
    engine::AudioFile file (std::make_unique<MemoryReader> (1, 1000.0, 300000), &blocks);
    const auto chunk = engine::AudioFile::chunkSamples;
    const auto plays = [&file] (std::int64_t sample)
    {
        auto count = 64;
        return file.getSamples (0, sample, count) != nullptr;
    };

    const auto readAll = [&file]
    {
        while (file.readNext())
        {
        }
    };

    // Each block, the first clip reads before the second, and each reads all it needs.
    for (int step = 0; step < 3; ++step)
    {
        CAPTURE (step);
        const auto first = (std::int64_t) step * chunk, second = (std::int64_t) (6 + step) * chunk;

        for (int block = 0; block < 4; ++block, ++blocks)
        {
            plays (first);
            plays (second);
            readAll();
        }

        CHECK (plays (first));
        CHECK (plays (second));
    }
}

TEST_CASE ("An audio region whose file isn't read yet where it plays is silent, and fades in over 40 samples once it is")
{
    // A file of a minute at one level, of which one chunk is read, the one a clip would start in: played from the last 64
    // samples of that chunk on, as after a jump there, into the next, which the reading thread reads a block late.
    std::atomic<std::uint64_t> blocks { 0 };
    auto file = std::make_shared<engine::AudioFile> (std::make_unique<MemoryReader> (1, rate, 60 * 48000, 0.5f), &blocks);
    const auto region = makeRegion (file, 0, file->getLength());
    const auto from = (std::int64_t) 6 * engine::AudioFile::chunkSamples - 64;
    file->keep (from);
    REQUIRE (file->readNext());

    juce::AudioBuffer<float> out (2, 192), scratch (2, 64);
    out.clear();
    const auto play = [&] (int block)
    {
        float* channels[] = { out.getWritePointer (0, block * 64), out.getWritePointer (1, block * 64) };
        region.play (channels, from + block * 64, 64, rate, false, scratch);
    };

    // What is read, fading in after the jump; then silence where nothing is.
    play (0);
    CHECK (out.getSample (0, 0) == doctest::Approx (0.5f / 40.0f));
    CHECK (out.getSample (0, 63) == doctest::Approx (0.5f));
    play (1);
    CHECK (out.getMagnitude (64, 64) == 0.0f);

    // Read: it fades in again, though it played on without a jump.
    while (file->readNext())
    {
    }

    ++blocks;
    play (2);
    CHECK (out.getSample (0, 128) == doctest::Approx (0.5f / 40.0f));
    CHECK (out.getSample (1, 128 + 19) == doctest::Approx (0.25f));
    CHECK (out.getSample (0, 128 + 39) == doctest::Approx (0.5f));
    CHECK (out.getSample (0, 191) == doctest::Approx (0.5f));
}

TEST_CASE ("A file at another rate that isn't read yet where it plays fades in over 40 samples too once it is, in time from there")
{
    // What isn't read reaches the file's resampler as silence. Played on from that silence, the sound came out of the filter
    // some 150 samples late and all at once, its fade in over by then: a click.
    constexpr double hertz = 100.0;
    constexpr int block = 160; // 147 samples of the file, so that each block starts where one of them plays
    constexpr std::int64_t from = 336000;
    std::atomic<std::uint64_t> blocks { 0 };
    auto file = std::make_shared<engine::AudioFile> (std::make_unique<SineReader> (44100.0, hertz, 60 * 44100), &blocks);
    const auto region = makeRegion (file, 0, 60 * 48000);

    juce::AudioBuffer<float> out (2, 5 * block), scratch (2, block);
    out.clear();
    const auto play = [&] (int index)
    {
        float* channels[] = { out.getWritePointer (0, index * block), out.getWritePointer (1, index * block) };
        region.play (channels, from + index * block, block, rate, false, scratch);
    };

    play (0);
    play (1);
    CHECK (out.getMagnitude (0, 2 * block) == 0.0f);

    while (file->readNext())
    {
    }

    for (const auto index : { 2, 3, 4 })
    {
        ++blocks;
        play (index);
    }

    auto worst = 0.0;

    for (int i = 0; i < 3 * block; ++i)
    {
        const auto sine = std::sin (juce::MathConstants<double>::twoPi * hertz * (double) (from + 2 * block + i) / rate);
        worst = std::max (worst, std::abs (out.getSample (0, 2 * block + i) - sine * std::min (1.0, (i + 1) / 40.0)));
    }

    CHECK (worst < 0.05);
}

TEST_CASE ("A new plan keeps a file's clip start without waiting for a read from the disk under way")
{
    // Known bug 85: the reading thread held the file's lock across its read from the disk, and the message thread, which
    // keeps each clip's start at every new plan (AudioFile::keep()), waited for it: 25 ms at a cold read of 20 ms, and as
    // long as 1.2 s while one read followed another (Benchmarks.cpp). A read held here until the keep is done, or the hang
    // limit is reached.
    struct HeldReader final : engine::SampleReader
    {
        int getNumChannels() const override { return 1; }
        double getSampleRate() const override { return rate; }
        std::int64_t getLength() const override { return 120 * 48000; }

        bool read (juce::AudioBuffer<float>& buffer, std::int64_t, int numSamples) override
        {
            reading.store (true);
            released.wait (-1);
            buffer.clear (0, numSamples);
            return true;
        }

        std::atomic<bool> reading { false };
        juce::WaitableEvent released;
    };

    std::atomic<std::uint64_t> blocks { 0 };
    auto reader = std::make_unique<HeldReader>();
    auto& held = *reader;
    engine::AudioFile file (std::move (reader), &blocks);
    file.want (0);
    std::thread reading ([&file] { file.readNext(); });
    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.reading.load(); }));

    std::atomic<bool> kept { false };
    std::thread keeping (
        [&file, &kept]
        {
            file.keep (10 * engine::AudioFile::chunkSamples);
            kept.store (true);
        });

    CHECK (phazite::test::runTimersUntil ([&kept] { return kept.load(); }));
    held.released.signal();
    reading.join();
    keeping.join();
    CHECK (file.isRead (0));
}

TEST_CASE ("A long audio file plays from where the playhead was put and from the loop's start each time round, without a gap")
{
    // 140 BPM at 44.1 kHz in blocks of 441: a file of 70 s (95 chunks, read ten seconds ahead of where it plays) from the
    // song's start, and beats 40 to 56 looped, 17 to 24 s into it, nine chunks. Its reading thread is the test's, which
    // reads all it wants after each block. Until 2026-11-13 it read ahead of where the file last played only: playback from a
    // new place, and each time round the loop, started with silence until the chunk there was read.
    constexpr double sampleRate = 44100.0;
    constexpr int block = 441;
    constexpr std::int64_t loopStart = 756000, loopEnd = 1058400, playFrom = 982800; // beats 40, 56 and 52

    engine::Engine player;
    player.prepare (sampleRate, block);
    auto file = std::make_shared<engine::AudioFile> (std::make_unique<MemoryReader> (1, sampleRate, 70 * 44100), &player.getBlocksPlayed());
    file->keep (0);

    auto plan = std::make_unique<engine::Plan>();
    plan->tempo = engine::TempoMap ({ { 0.0, 140.0 } }, { { 0.0, 4, 4 } }, sampleRate);
    plan->loop = engine::Plan::BeatRange { 40.0, 56.0 };
    plan->maximumBlockSize = block;
    REQUIRE (std::llround (plan->tempo.toSamples (40.0)) == loopStart);
    REQUIRE (std::llround (plan->tempo.toSamples (56.0)) == loopEnd);

    engine::Plan::Strip track, master;
    track.id = 1;

    for (auto* strip : { &track, &master })
    {
        strip->state = std::make_shared<engine::StripState>();
        strip->state->prepare (sampleRate, block);
    }

    track.audio.push_back (makeRegion (file, 0, file->getLength(), sampleRate));
    master.inputs.push_back ({ 0, nullptr });
    plan->strips.push_back (std::move (track));
    plan->strips.push_back (std::move (master));
    player.setPlan (std::move (plan));

    // So many blocks, the reading thread's turn after each: what came out on the left.
    const auto play = [&player, &file] (int numBlocks)
    {
        std::vector<float> out;
        juce::AudioBuffer<float> buffer (2, block);

        for (int i = 0; i < numBlocks; ++i)
        {
            float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
            player.process (channels, 2, block);
            out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + block);

            while (file->readNext())
            {
            }
        }

        return out;
    };

    // Stopped at the song's start, then the playhead put at beat 52, further on than it had read ahead, and played from
    // there a little later.
    play (4);
    player.locate (52.0);
    play (4);
    player.play();
    const auto played = play (1500); // to the loop's end, round it, and most of the way round again

    // Each sample the file's at the song's sample it plays, fading in over 40 samples where playback starts and after each
    // jump back to the loop's start, and out before the loop's end, which cuts it (engine::Engine::fadeSeconds).
    auto songSample = playFrom;
    auto sinceJump = 0;
    auto wrong = 0, jumps = 0;
    std::int64_t firstWrong = -1;
    const auto fadeOut = std::lround (engine::Engine::fadeSeconds * sampleRate);

    for (size_t i = 0; i < played.size(); ++i)
    {
        auto fade = sinceJump < 40 ? (float) (sinceJump + 1) / 40.0f : 1.0f;

        if (songSample >= loopEnd - fadeOut)
            fade *= (float) (loopEnd - songSample) / (float) (fadeOut + 1);

        if (std::abs (played[i] - MemoryReader::at (0, songSample) * fade) > 1.0e-6f)
        {
            if (wrong++ == 0)
                firstWrong = (std::int64_t) i;
        }

        ++sinceJump;

        if (++songSample == loopEnd)
        {
            songSample = loopStart;
            sinceJump = 0;
            ++jumps;
        }
    }

    CAPTURE (firstWrong);
    CHECK (wrong == 0);
    CHECK (jumps == 2);
}

TEST_CASE ("A lane's line eases as far as it bends: quick or slow at first up to half way, then held at one end, and at the ends a jump")
{
    const auto valueAt = [] (float bend, double along)
    {
        const engine::Curve curve ({ { 0.0, 0.0f, bend }, { 1.0, 1.0f, 0.0f } });
        return curve.getValueAt (along);
    };

    // Straight; and bent half way, the most a lane's handle bends it, a tenth of the way at the middle (slow at first) or
    // nine tenths (quick at first).
    CHECK (valueAt (0.0f, 0.3) == doctest::Approx (0.3f));
    CHECK (valueAt (0.5f, 0.5) == doctest::Approx (0.1f));
    CHECK (valueAt (-0.5f, 0.5) == doctest::Approx (0.9f));

    // A bend and the same the other way are each other's mirror image, and rise all the way.
    for (const auto bend : { -0.9f, -0.3f, 0.2f, 0.5f, 0.8f })
    {
        for (const auto along : { 0.1, 0.4, 0.7 })
            CHECK (valueAt (bend, along) == doctest::Approx (1.0f - valueAt (-bend, 1.0 - along)).epsilon (1.0e-5));

        for (auto along = 0.05; along < 1.0; along += 0.05)
            CHECK (valueAt (bend, along) >= valueAt (bend, along - 0.05));
    }

    // Further, it holds for a part of the line: slow at first, at its start; quick at first, at its end; eased in the rest.
    CHECK (valueAt (0.75f, 0.4) == doctest::Approx (0.0f));
    CHECK (valueAt (0.75f, 0.75) == doctest::Approx (0.1f));
    CHECK (valueAt (-0.75f, 0.6) == doctest::Approx (1.0f));

    // All the way, a hold and a jump: at the line's end, or at its start.
    CHECK (valueAt (1.0f, 0.99) == doctest::Approx (0.0f));
    CHECK (valueAt (-1.0f, 0.01) == doctest::Approx (1.0f));
}

TEST_CASE ("A fader follows its automation on the song's control points and in a line between, the same at any block size")
{
    // Three beats at 120 BPM in 4/4 (24000 samples a beat): a bent line, one bent past half way, and a hold with a jump.
    const engine::Curve curve (
        { { 0.0, 0.2f, 0.0f }, { 1.0, 1.0f, 0.3f }, { 2.0, 0.5f, -0.8f }, { 2.5, 0.9f, 1.0f }, { 3.0, 0.3f, 0.0f } });
    constexpr int length = 72000;
    constexpr double samplesPerBeat = 24000.0;

    const auto playThrough = [&curve] (int samplesInBlock)
    {
        engine::Channel channel;
        channel.prepare (rate);
        juce::AudioBuffer<float> audio (2, length);

        for (int channelIndex = 0; channelIndex < 2; ++channelIndex)
            juce::FloatVectorOperations::fill (audio.getWritePointer (channelIndex), 1.0f, length);

        for (int done = 0; done < length; done += samplesInBlock)
        {
            engine::Channel::Automation automation;
            automation.volume = &curve;
            automation.sample = done;
            automation.beat = done / samplesPerBeat;
            automation.beatsPerSample = 1.0 / samplesPerBeat;
            float* channels[] = { audio.getWritePointer (0, done), audio.getWritePointer (1, done) };
            channel.process (channels, 2, std::min (samplesInBlock, length - done), automation);
        }

        return audio;
    };

    const auto reference = playThrough (256);

    for (const auto samplesInBlock : { 32, 100, 517 })
    {
        const auto other = playThrough (samplesInBlock);
        auto largest = 0.0f;

        for (int i = 0; i < length; ++i)
            largest = std::max (largest, std::abs (other.getSample (0, i) - reference.getSample (0, i)));

        CHECK (largest < 1.0e-5f);
    }

    // On each control point, exactly the lane's level (its positions on the fader's travel).
    for (const auto point : { 4800, 24000, 30016, 54016, 61984 })
    {
        const auto position = curve.getValueAt (point / samplesPerBeat);
        const auto gain = juce::Decibels::decibelsToGain (engine::faderPositionToDecibels (position), engine::Channel::silenceDb);
        CHECK (reference.getSample (0, point - 1) == doctest::Approx (gain).epsilon (1.0e-4));
    }
}

TEST_CASE ("A device's automation moves its parameter on the song's control points, wherever its blocks start, but while it is written")
{
    const auto& info = dev::Phaser::info;
    const auto depth = dev::findParameter (info, "depth");
    REQUIRE (depth >= 0);
    engine::DeviceNode node (info, std::make_unique<dev::Phaser>());
    node.getRunner().prepare (rate, 512);
    const auto curve = std::make_shared<const engine::Curve> (std::vector<engine::CurvePoint> { { 0.0, 0.0f, 0.0f }, { 1.0, 1.0f, 0.0f } });
    const engine::ParameterCurve automation[] = { { depth, curve } };
    juce::AudioBuffer<float> buffer (2, 512);
    constexpr double samplesPerBeat = 24000.0;
    std::int64_t sample = 0;

    for (const auto samplesInBlock : { 100, 37, 512, 1, 64, 300 })
    {
        buffer.clear();
        engine::DeviceRunner::Block block;
        block.isPlaying = true;
        block.sample = sample;
        block.automationBeat = block.beat = (double) sample / samplesPerBeat;
        block.beatsPerSample = 1.0 / samplesPerBeat;
        node.process (buffer, 0, samplesInBlock, block, automation);
        sample += samplesInBlock;

        // Its last stretch's: on the control point at or before the block's last sample.
        const auto point = (sample - 1) / engine::controlPointSpacing * engine::controlPointSpacing;
        CHECK (node.getPlayedBaseValue (depth) == doctest::Approx (curve->getValueAt ((double) point / samplesPerBeat)));
    }

    // Written by hand, it plays its value set by hand.
    node.setValue (depth, 0.25f);
    node.setWriting (depth, true);
    engine::DeviceRunner::Block block;
    block.isPlaying = true;
    block.sample = sample;
    block.automationBeat = block.beat = (double) sample / samplesPerBeat;
    block.beatsPerSample = 1.0 / samplesPerBeat;
    node.process (buffer, 0, 512, block, automation);
    CHECK (node.getPlayedBaseValue (depth) == doctest::Approx (0.25f));
}

namespace
{
// A device that takes its blocks whole (as a plug-in in its helper does), and keeps the changes it was given, each at its
// sample from the song's start.
class WholeBlocks final : public dev::Processor
{
public:
    static inline const dev::ParameterInfo parameters[] = { { .id = "a", .name = "A", .defaultValue = 0.5f },
                                                            { .id = "b", .name = "B", .defaultValue = 0.5f } };
    static inline const dev::DeviceInfo info { .typeID = "testWholeBlocks",
                                               .name = "Whole Blocks",
                                               .family = dev::DeviceFamily::instrument,
                                               .parameters = parameters,
                                               .traits = { .takesWholeBlocks = true } };

    std::vector<dev::ParameterChange> changes;
    int calls = 0;

    void prepare (double, int) override { changes.reserve (4096); }
    void reset() override {}

    dev::Played process (const dev::ProcessContext& context) override
    {
        ++calls;

        for (const auto& change : context.changes)
            changes.push_back ({ change.parameter, (int) played + change.sample, change.value });

        played += context.numSamples;
        return dev::restsOnceQuiet;
    }

private:
    std::int64_t played = 0;
};
} // namespace

TEST_CASE ("A device that takes its blocks whole gets each in one call, its automation's values on the song's control points as changes")
{
    auto device = std::make_unique<WholeBlocks>();
    auto& whole = *device;
    engine::DeviceNode node (WholeBlocks::info, std::move (device));
    node.getRunner().prepare (rate, 512);
    node.setValue (0, 0.25f);
    const auto curve = std::make_shared<const engine::Curve> (std::vector<engine::CurvePoint> { { 0.0, 0.0f, 0.0f }, { 1.0, 1.0f, 0.0f } });
    const engine::ParameterCurve automation[] = { { 0, curve } };
    juce::AudioBuffer<float> buffer (2, 512);
    constexpr double samplesPerBeat = 24000.0;
    std::int64_t sample = 0;

    const auto play = [&] (int numSamples, std::span<const engine::ParameterCurve> automated)
    {
        engine::DeviceRunner::Block block;
        block.isPlaying = true;
        block.sample = sample;
        block.automationBeat = block.beat = (double) sample / samplesPerBeat;
        block.beatsPerSample = 1.0 / samplesPerBeat;
        buffer.clear();
        node.process (buffer, 0, numSamples, block, automated);
        sample += numSamples;
    };

    // Blocks of any size, each in one call: A at its curve's value on the control point at or before each block's start,
    // then on each control point after, where the curve rises.
    for (const auto samplesInBlock : { 100, 37, 512, 1, 64, 300 })
        play (samplesInBlock, automation);

    CHECK (whole.calls == 6);
    std::set<int> samples;

    for (const auto& change : whole.changes)
    {
        CHECK (change.parameter == 0);
        const auto point = change.sample / engine::controlPointSpacing * engine::controlPointSpacing;
        CHECK (change.value == doctest::Approx (curve->getValueAt (point / samplesPerBeat)));
        samples.insert (change.sample);
    }

    for (int point = engine::controlPointSpacing; point < sample; point += engine::controlPointSpacing)
        CHECK (samples.contains (point));

    // Without its automation, A goes back to its value set by hand, once; B, never moved, never goes.
    whole.changes.clear();
    play (256, {});
    play (256, {});
    REQUIRE (whole.changes.size() == 1);
    CHECK (whole.changes[0].parameter == 0);
    CHECK (whole.changes[0].sample == (int) sample - 512);
    CHECK (whole.changes[0].value == doctest::Approx (0.25f));
}

namespace
{
// An instrument that takes its blocks whole and may be handed them early, as a plug-in instrument in its helper is: it
// plays a level while a note is held, worked out as it is handed the block, and notes what it was asked when.
class EarlyLevel final : public dev::Processor
{
public:
    // As handed its blocks early, and not.
    static inline const dev::DeviceInfo earlyInfo { .typeID = "testEarlyLevel",
                                                    .name = "Early Level",
                                                    .kind = dev::DeviceKind::instrument,
                                                    .family = dev::DeviceFamily::instrument,
                                                    .traits = { .takesWholeBlocks = true, .startsEarly = true } };
    static inline const dev::DeviceInfo lateInfo { .typeID = "testLateLevel",
                                                   .name = "Late Level",
                                                   .kind = dev::DeviceKind::instrument,
                                                   .family = dev::DeviceFamily::instrument,
                                                   .traits = { .takesWholeBlocks = true } };

    EarlyLevel (float playedLevel, int trackNumber, std::vector<std::string>* calls)
        : level (playedLevel),
          track (trackNumber),
          log (calls)
    {
    }

    void prepare (double, int maximumBlockSize) override { played.setSize (2, maximumBlockSize); }
    void reset() override { held = 0; }

    void start (const dev::ProcessContext& context) override
    {
        note ("start");
        play (context);
        started = true;
    }

    dev::Played process (const dev::ProcessContext& context) override
    {
        note ("process");

        if (! std::exchange (started, false))
            play (context);

        for (int channel = 0; channel < context.numChannels; ++channel)
            juce::FloatVectorOperations::copy (context.channels[channel], played.getReadPointer (channel), context.numSamples);

        return dev::restsOnceQuiet;
    }

private:
    const float level;
    const int track;
    std::vector<std::string>* log;
    juce::AudioBuffer<float> played;
    int held = 0;
    bool started = false;

    void note (const char* what)
    {
        if (log != nullptr)
            log->push_back (what + std::string (" ") + std::to_string (track));
    }

    void play (const dev::ProcessContext& context)
    {
        int done = 0;

        for (const auto& event : context.events)
        {
            fill (done, event.sample);
            done = event.sample;
            held += event.type == dev::NoteEvent::Type::noteOn ? 1 : event.type == dev::NoteEvent::Type::noteOff ? -1 : 0;
        }

        fill (done, context.numSamples);
    }

    void fill (int from, int to)
    {
        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::fill (played.getWritePointer (channel) + from, held > 0 ? level : 0.0f, to - from);
    }
};
} // namespace

TEST_CASE ("Instruments handed their blocks early get each before the tracks play, and sound as they would one after another")
{
    // Three tracks of the instrument, each its notes, and the master: played by one thread and by four, handed their
    // blocks early and not.
    const auto render = [] (bool early, int numThreads, std::vector<std::string>* log)
    {
        auto plan = makeClickPlan();
        plan->metronome = false;

        for (int track = 1; track <= 3; ++track)
            plan->strips.push_back (makeTrack (track, early ? EarlyLevel::earlyInfo : EarlyLevel::lateInfo,
                                               std::make_unique<EarlyLevel> (0.1f * (float) track, track, log),
                                               { { 0.5, 1.5, 60, 0.8f }, { 1.0 + 0.25 * track, 2.5, 64, 0.8f } }, blockSize));

        plan->strips.push_back (makeMaster (*plan, blockSize));
        engine::Engine player;
        player.prepare (rate, blockSize);
        player.setNumThreads (numThreads);
        player.setPlan (std::move (plan));
        return player.render (24000 * 3);
    };

    // Each block, every instrument handed it first, in the tracks' order; then each track takes what its instrument played.
    std::vector<std::string> log;
    log.reserve (6 * (24000 * 3 / blockSize + 1));
    const auto early = render (true, 1, &log);
    REQUIRE (log.size() >= 12);
    CHECK (log.size() % 6 == 0);

    for (size_t block = 0; block < 2; ++block)
        for (size_t i = 0; i < 6; ++i)
            CHECK (log[block * 6 + i] == (i < 3 ? "start " : "process ") + std::to_string (i % 3 + 1));

    // The same to the last bit as one after another, on one thread or four.
    const auto inTurn = render (false, 1, nullptr);
    const auto onFour = render (true, 4, nullptr);
    CHECK (early.getMagnitude (0, 0, early.getNumSamples()) > 0.1f); // they play

    for (const auto* other : { &inTurn, &onFour })
    {
        auto differing = 0;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < early.getNumSamples(); ++i)
                differing += juce::exactlyEqual (early.getSample (channel, i), other->getSample (channel, i)) ? 0 : 1;

        CHECK (differing == 0);
    }
}

namespace
{
// A modulator's parameters at their defaults, with some set.
std::vector<float> getModulatorValues (dev::ModulatorKind kind, std::initializer_list<std::pair<std::string_view, float>> set = {})
{
    std::vector<float> values;

    for (const auto& parameter : dev::getModulatorParameters (kind))
        values.push_back (parameter.defaultValue);

    for (const auto& [id, value] : set)
        values[(size_t) dev::findModulatorParameter (kind, id)] = value;

    return values;
}

// Where a song at 120 BPM in 4/4 is at a beat.
dev::SongPlace placeAt (double beat)
{
    return { beat / 2.0, beat, 120.0, 4.0, beat / 4.0 };
}
} // namespace

TEST_CASE ("An LFO runs free at its rate from its start, or follows the transport, or starts again with each note")
{
    using dev::ModulatorKind;
    constexpr double secondsPerPoint = engine::controlPointSpacing / rate;

    // Free at 2 Hz: a sine from its cycle's start, moving on by a control point's time each time.
    dev::Modulator lfo (ModulatorKind::lfo);
    lfo.prepare (rate, 1);
    const auto free = getModulatorValues (ModulatorKind::lfo, { { "rateType", 0.0f }, { "rate", 2.0f } });

    for (int point = 0; point < 3000; ++point)
    {
        const auto expected = (std::sin (juce::MathConstants<double>::twoPi * 2.0 * point * secondsPerPoint) + 1.0) / 2.0;
        REQUIRE (lfo.next (free, {}, placeAt (0.0), secondsPerPoint) == doctest::Approx (expected).epsilon (1.0e-4));
    }

    // Synced to the transport, a bar a cycle, a saw: where the song is in its bar, wherever it was before.
    const auto synced = getModulatorValues (ModulatorKind::lfo, { { "syncType", 1.0f }, { "wave", 2.0f } });

    for (const auto beat : { 0.0, 1.0, 2.5, 7.0, 13.0 })
        CHECK (lfo.next (synced, {}, placeAt (beat), secondsPerPoint) == doctest::Approx (std::fmod (beat / 4.0, 1.0)).epsilon (1.0e-5));

    // Synced to notes: a note starts its cycle again.
    lfo.reset();
    const auto noted = getModulatorValues (ModulatorKind::lfo, { { "syncType", 2.0f }, { "wave", 2.0f }, { "rateType", 0.0f } });

    for (int point = 0; point < 100; ++point)
        lfo.next (noted, {}, placeAt (0.0), secondsPerPoint);

    CHECK (lfo.next (noted, {}, placeAt (0.0), secondsPerPoint) > 0.05f);
    lfo.noteOn (60, 100);
    CHECK (lfo.next (noted, {}, placeAt (0.0), secondsPerPoint) == doctest::Approx (0.0f));
}

TEST_CASE ("An LFO's bar is as long as the time signature's, three quarter notes in 6/8, and its 1/4 a quarter note in any")
{
    using dev::ModulatorKind;
    constexpr double secondsPerPoint = engine::controlPointSpacing / rate;

    // Where a song at 120 BPM in 6/8 is at a beat.
    const auto placeIn68 = [] (double beat) { return dev::SongPlace { beat / 2.0, beat, 120.0, 3.0, beat / 3.0 }; };

    // With the transport, a saw a bar a cycle: where the song is in its bar; and a quarter note a cycle.
    dev::Modulator lfo (ModulatorKind::lfo);
    lfo.prepare (rate, 1);
    const auto bar = getModulatorValues (ModulatorKind::lfo, { { "syncType", 1.0f }, { "wave", 2.0f } });

    for (const auto beat : { 0.0, 1.0, 2.5, 4.0, 7.5 })
        CHECK (lfo.next (bar, {}, placeIn68 (beat), secondsPerPoint) == doctest::Approx (std::fmod (beat / 3.0, 1.0)).epsilon (1.0e-5));

    const auto quarter = getModulatorValues (ModulatorKind::lfo, { { "syncType", 1.0f }, { "wave", 2.0f }, { "rateType", 8.0f } });

    for (const auto beat : { 0.25, 1.5, 2.75 })
        CHECK (lfo.next (quarter, {}, placeIn68 (beat), secondsPerPoint) == doctest::Approx (std::fmod (beat, 1.0)).epsilon (1.0e-5));

    // Free, a bar a cycle: half way round three quarters of a second in, half a bar of 6/8 at 120 BPM.
    dev::Modulator free (ModulatorKind::lfo);
    free.prepare (rate, 1);
    const auto freeBar = getModulatorValues (ModulatorKind::lfo, { { "wave", 2.0f } });
    const auto halfBar = (int) std::lround (0.75 / secondsPerPoint);

    for (int point = 0; point < halfBar; ++point)
        free.next (freeBar, {}, placeIn68 (point * secondsPerPoint * 2.0), secondsPerPoint);

    CHECK (free.next (freeBar, {}, placeIn68 (1.5), secondsPerPoint) == doctest::Approx (0.5).epsilon (1.0e-4));
}

TEST_CASE ("A step sequencer, a breakpoint envelope and a random source move as they are set, the random one the same each time")
{
    using dev::ModulatorKind;
    constexpr double secondsPerPoint = engine::controlPointSpacing / rate;

    // Four steps a quarter note each, synced to the transport: the step the song is on.
    dev::Modulator steps (ModulatorKind::steps);
    steps.prepare (rate, 1);
    const auto stepValues = getModulatorValues (ModulatorKind::steps, { { "syncType", 1.0f }, { "numSteps", 4.0f }, { "rateType", 8.0f } });
    const std::vector<float> pattern { -1.0f, -0.25f, 0.5f, 1.0f };

    for (const auto& [beat, expected] : { std::pair (0.5, -1.0f), std::pair (1.2, -0.25f), std::pair (3.9, 1.0f), std::pair (6.0, 0.5f) })
        CHECK (steps.next (stepValues, pattern, placeAt (beat), secondsPerPoint) == doctest::Approx (expected));

    // The breakpoint envelope as it is made: up to 1 at a quarter of its cycle, to 0.5 at half, held, and down to 0.
    dev::Modulator envelope (ModulatorKind::breakpoints);
    envelope.prepare (rate, 1);
    const auto envelopeValues = getModulatorValues (ModulatorKind::breakpoints, { { "syncType", 1.0f } });

    for (const auto& [beat, expected] :
         { std::pair (0.5, 0.5f), std::pair (1.0, 1.0f), std::pair (1.5, 0.75f), std::pair (2.5, 0.5f), std::pair (3.5, 0.25f) })
        CHECK (envelope.next (envelopeValues, {}, placeAt (beat), secondsPerPoint) == doctest::Approx (expected).epsilon (1.0e-5));

    // Random values, the same each time for the same seed, another for another; held for a cycle each, from 0 to 1.
    const auto randomValues = getModulatorValues (ModulatorKind::random, { { "rateType", 0.0f }, { "rate", 50.0f } });
    const auto play = [&randomValues] (std::uint32_t seed)
    {
        dev::Modulator source (ModulatorKind::random);
        source.prepare (rate, seed);
        std::vector<float> values;

        for (int point = 0; point < 2000; ++point)
            values.push_back (source.next (randomValues, {}, placeAt (0.0), secondsPerPoint));

        return values;
    };

    const auto first = play (7);
    CHECK (first == play (7));
    CHECK (first != play (8));
    CHECK (std::all_of (first.begin(), first.end(), [] (float value) { return value >= 0.0f && value <= 1.0f; }));
    CHECK (std::set<float> (first.begin(), first.end()).size() > 20);
}

TEST_CASE ("An envelope follower rises and falls with what it hears, and a note follower follows the notes")
{
    using dev::ModulatorKind;

    // At 0.5 for a tenth of a second, its attack: it rises all but 37% of the way (a time constant: exp (-1) left); then in
    // silence, it falls.
    dev::Modulator follower (ModulatorKind::envelopeFollower);
    follower.prepare (rate, 1);
    const auto values = getModulatorValues (ModulatorKind::envelopeFollower);
    juce::AudioBuffer<float> sound (2, 4800);
    sound.clear();

    for (int channel = 0; channel < 2; ++channel)
        juce::FloatVectorOperations::fill (sound.getWritePointer (channel), 0.5f, 4800);

    follower.listen (sound.getArrayOfReadPointers(), 2, 4800, values);
    CHECK (follower.next (values, {}, placeAt (0.0), 0.0) == doctest::Approx (0.5 * (1.0 - std::exp (-1.0))).epsilon (0.01));

    sound.clear();
    follower.listen (sound.getArrayOfReadPointers(), 2, 4800, values);
    const auto fallen = follower.next (values, {}, placeAt (0.0), 0.0);
    CHECK (fallen < 0.45f);
    CHECK (fallen > 0.2f);

    // The note follower: -1 for the lowest note, 1 for the highest, in a line between; relative, a root and a spread.
    dev::Modulator notes (ModulatorKind::noteFollower);
    notes.prepare (rate, 1);
    const auto absolute = getModulatorValues (ModulatorKind::noteFollower);
    const auto relative = getModulatorValues (ModulatorKind::noteFollower, { { "mode", 1.0f } });

    for (const auto note : { 0, 32, 64, 96, 127 })
    {
        notes.noteOn (note, 100);
        CHECK (notes.next (absolute, {}, placeAt (0.0), 0.0) == doctest::Approx ((float) note / 63.5f - 1.0f));
    }

    notes.noteOn (72, 100);
    CHECK (notes.next (relative, {}, placeAt (0.0), 0.0) == doctest::Approx (1.0f));
}

TEST_CASE ("A modulator moves a fader on the song's control points, the same at any block size")
{
    // A note held for two beats, at 0.5, its volume swung by a bipolar LFO at 3 Hz by half the fader's travel.
    const auto play = [] (int samplesInBlock)
    {
        auto plan = makeClickPlan();
        plan->metronome = false;
        auto track = makeTrack (1, HeldLevel::info, std::make_unique<HeldLevel>(), { { 0.0, 2.0, 60, 0.8f } }, samplesInBlock);
        auto lfo = std::make_shared<engine::ModulatorNode> (dev::ModulatorKind::lfo);
        lfo->prepare (rate, samplesInBlock, 1);

        for (const auto& [id, value] : { std::pair ("rateType", 0.0f), std::pair ("rate", 3.0f), std::pair ("bipolar", 1.0f) })
            lfo->setParameter (dev::findModulatorParameter (dev::ModulatorKind::lfo, id), value);

        track.modulators.push_back (lfo);
        track.volumeModulation.push_back ({ 0, 0.5f });
        plan->strips.push_back (std::move (track));
        plan->strips.push_back (makeMaster (*plan, samplesInBlock));

        engine::Engine player;
        player.prepare (rate, samplesInBlock);
        player.setPlan (std::move (plan));
        return player.render (48000);
    };

    // It swings: loud at the top of the LFO's cycle (1/12 s), quiet at its bottom (1/4 s).
    const auto reference = play (256);
    CHECK (reference.getMagnitude (0, 3800, 400) > 0.9f);
    CHECK (reference.getMagnitude (0, 11800, 400) < 0.1f);

    for (const auto samplesInBlock : { 64, 333 })
    {
        const auto other = play (samplesInBlock);
        auto largest = 0.0f;

        for (int i = 0; i < 48000; ++i)
            largest = std::max (largest, std::abs (other.getSample (0, i) - reference.getSample (0, i)));

        CHECK (largest < 1.0e-5f);
    }
}

TEST_CASE ("The engine's loudness meter reads a sine as EBU R128 does, gates silence out, and starts again when reset")
{
    // A 997 Hz sine at a tenth of full scale on both channels is -20 LUFS (BS.1770's K-weighting is +0.69 dB there,
    // which its -0.691 takes back), its true peak -20 dBTP.
    engine::LoudnessMeter meter;
    meter.prepare (rate, 512);
    juce::AudioBuffer<float> sine (2, 512);
    const auto play = [&meter, &sine] (double seconds, float amplitude, int& sample)
    {
        for (int done = 0; done < (int) (seconds * rate); done += 512)
        {
            for (int i = 0; i < 512; ++i, ++sample)
                for (int channel = 0; channel < 2; ++channel)
                    sine.setSample (channel, i, amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * 997.0 * sample / rate));

            meter.process (sine.getArrayOfReadPointers(), 2, 512);
        }
    };

    int sample = 0;
    CHECK_FALSE (meter.getReadings().momentary.has_value());
    play (4.0, 0.1f, sample);
    const auto loud = meter.getReadings();
    REQUIRE (loud.momentary.has_value());
    REQUIRE (loud.shortTerm.has_value());
    REQUIRE (loud.integrated.has_value());
    REQUIRE (loud.truePeak.has_value());
    CHECK (*loud.momentary == doctest::Approx (-20.0f).epsilon (0.005));
    CHECK (*loud.shortTerm == doctest::Approx (-20.0f).epsilon (0.005));
    CHECK (*loud.integrated == doctest::Approx (-20.0f).epsilon (0.005));
    CHECK (*loud.truePeak == doctest::Approx (-20.0f).epsilon (0.01));

    // Silence below the gate leaves the integrated loudness as it was, but for the gating blocks that overlap the sine's
    // end, which R128 counts; and 10 dB quieter for as long as it was loud, it counts (it is within 10 LU of the rest),
    // between the two.
    play (2.0, 0.0f, sample);
    CHECK (*meter.getReadings().integrated == doctest::Approx (-20.0f).epsilon (0.01));
    play (4.0, 0.0316f, sample);
    const auto between = *meter.getReadings().integrated;
    CHECK (between < -20.5f);
    CHECK (between > -29.5f);

    // Reset: only what it hears after it counts, the loud start long gone.
    meter.reset();
    play (4.0, 0.0316f, sample);
    const auto after = meter.getReadings();
    REQUIRE (after.integrated.has_value());
    REQUIRE (after.truePeak.has_value());
    CHECK (*after.integrated == doctest::Approx (-30.0f).epsilon (0.005));
    CHECK (*after.truePeak == doctest::Approx (-30.0f).epsilon (0.01));
}

namespace
{
// An instrument gone wrong: while it holds C4 it plays what is no number and no finite one, and while it holds D4 a square
// wave of 1 kHz at half of full scale.
class Poison final : public dev::Processor
{
public:
    static inline const dev::DeviceInfo info { .typeID = "testPoison",
                                               .name = "Poison",
                                               .kind = dev::DeviceKind::instrument,
                                               .family = dev::DeviceFamily::instrument };

    void prepare (double, int) override {}
    void reset() override {}

    dev::Played process (const dev::ProcessContext& context) override
    {
        size_t next = 0;

        for (int i = 0; i < context.numSamples; ++i, ++played)
        {
            for (; next < context.events.size() && context.events[next].sample <= i; ++next)
            {
                const auto& event = context.events[next];

                if (event.type == dev::NoteEvent::Type::noteOn)
                    held = event.number;
                else if (event.type != dev::NoteEvent::Type::slide)
                    held = -1;
            }

            const auto bad = played % 2 == 0 ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
            const auto sample = held == 60 ? bad : held == 62 ? ((played / 24) % 2 == 0 ? 0.5f : -0.5f) : 0.0f;

            for (int channel = 0; channel < context.numChannels; ++channel)
                context.channels[channel][i] = sample;
        }

        return dev::restsOnceQuiet;
    }

private:
    int held = -1;
    std::int64_t played = 0;
};
} // namespace

TEST_CASE ("What is no finite number never reaches the engine's outputs, and the loudness meter reads on after it")
{
    // Half a second of what is no number from a track's instrument, at 120 BPM, then from beat 2 a square wave at half of
    // full scale. Until 2026-11-13 the first went out to the audio device as it was, and left the loudness meter's filters
    // without a number for good.
    auto plan = makeClickPlan();
    plan->metronome = false;
    plan->strips.push_back (
        makeTrack (1, Poison::info, std::make_unique<Poison>(), { { 0.0, 1.0, 60, 0.8f }, { 2.0, 8.0, 62, 0.8f } }, blockSize));
    plan->strips.push_back (makeMaster (*plan, blockSize));

    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (std::move (plan));
    player.play();

    juce::AudioBuffer<float> played (2, 3 * 48000);
    played.clear();

    for (int done = 0; done < played.getNumSamples(); done += blockSize)
    {
        float* channels[] = { played.getWritePointer (0, done), played.getWritePointer (1, done) };
        player.process (channels, 2, std::min (blockSize, played.getNumSamples() - done));
    }

    auto notFinite = 0;

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < played.getNumSamples(); ++i)
            notFinite += std::isfinite (played.getSample (channel, i)) ? 0 : 1;

    CHECK (notFinite == 0);
    CHECK (played.getMagnitude (0, 24000) == 0.0f);         // silence in its place
    CHECK (std::abs (played.getSample (0, 60000)) == 0.5f); // and the sound after it as it is
    CHECK (std::abs (played.getSample (1, 100000)) == 0.5f);

    // Two seconds of the square wave: about -3 LUFS (a square's power is its level's, -6 dB, on each of the two sides, and
    // its harmonics a little louder for the K-weighting's shelf).
    const auto readings = player.getLoudnessMeter().getReadings();
    REQUIRE (readings.momentary.has_value());
    CHECK (*readings.momentary > -6.0f);
    CHECK (*readings.momentary < 0.0f);
    REQUIRE (readings.truePeak.has_value());
    CHECK (std::isfinite (*readings.truePeak));
}

TEST_CASE ("The engine's workers run each task of a job once, on the audio thread and themselves, job after job")
{
    engine::Workers workers;
    workers.setNumThreads (4);
    std::array<std::atomic<int>, 64> runs {};

    struct Job
    {
        std::array<std::atomic<int>, 64>* runs;
        std::atomic<int> total { 0 };
    } job { &runs };

    for (int round = 0; round < 2000; ++round)
    {
        for (auto& count : runs)
            count.store (0);

        const auto numTasks = 1 + round % 64;
        workers.run (
            numTasks,
            [] (void* context, int index) noexcept
            {
                auto& running = *static_cast<Job*> (context);
                (*running.runs)[(size_t) index].fetch_add (1);
                running.total.fetch_add (1);
            },
            &job);

        for (int i = 0; i < 64; ++i)
            REQUIRE (runs[(size_t) i].load() == (i < numTasks ? 1 : 0));
    }
}

TEST_CASE ("The engine's workers take a long job's tasks beside the thread that starts it, wherever real-time threads aren't allowed too")
{
    // Tasks of 20 microseconds each, long enough for a worker asleep to wake, in jobs one after another until a worker has
    // taken one, however late the workers wake on a busy machine (a hang's time at most): some run on a worker. (On Linux
    // without real-time rights, JUCE started no thread at all for a real-time one, and the audio thread took every task.)
    engine::Workers workers;
    workers.setNumThreads (4);

    struct Job
    {
        std::thread::id caller;
        std::atomic<int> elsewhere { 0 };
    } job;

    job.caller = std::this_thread::get_id();
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds (phazite::test::hangTimeout);

    while (job.elsewhere.load() == 0 && std::chrono::steady_clock::now() < until)
    {
        workers.run (
            64,
            [] (void* context, int) noexcept
            {
                auto& running = *static_cast<Job*> (context);
                const auto taskEnd = std::chrono::steady_clock::now() + std::chrono::microseconds (20);

                while (std::chrono::steady_clock::now() < taskEnd)
                {
                }

                if (std::this_thread::get_id() != running.caller)
                    running.elsewhere.fetch_add (1);
            },
            &job);
    }

    CHECK (job.elsewhere.load() > 0);
}

TEST_CASE ("A render's workers are plain threads, where an audio device's play in its task")
{
    // An export plays flat out on every worker for as long as it takes: at the audio device's priority (MMCSS's Pro Audio
    // task on Windows, real-time threads elsewhere) its workers kept the window and other programs' sound waiting. Jobs of
    // tasks long enough for a worker asleep to wake, until a worker has taken one: whether it is one of Phazite's own audio
    // threads says which it was started as.
    struct Job
    {
        std::thread::id caller;
        std::atomic<int> elsewhere { 0 }, onAudioThreads { 0 };
    };

    const auto runOnWorkers = [] (engine::Workers& workers, Job& job)
    {
        job.caller = std::this_thread::get_id();
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds (phazite::test::hangTimeout);

        while (job.elsewhere.load() == 0 && std::chrono::steady_clock::now() < until)
        {
            workers.run (
                64,
                [] (void* context, int) noexcept
                {
                    auto& running = *static_cast<Job*> (context);
                    const auto taskEnd = std::chrono::steady_clock::now() + std::chrono::microseconds (20);

                    while (std::chrono::steady_clock::now() < taskEnd)
                    {
                    }

                    if (std::this_thread::get_id() != running.caller)
                    {
                        if (dev::isOwnAudioThread())
                            running.onAudioThreads.fetch_add (1);

                        running.elsewhere.fetch_add (1);
                    }
                },
                &job);
        }
    };

    engine::Workers workers;
    Job rendering;
    workers.setNumThreads (4, engine::Workers::Use::render);
    runOnWorkers (workers, rendering);
    REQUIRE (rendering.elsewhere.load() > 0);
    CHECK (rendering.onAudioThreads.load() == 0);

    // The same count for an audio device then: its workers are made anew, as its own.
    Job live;
    workers.setNumThreads (4);
    runOnWorkers (workers, live);
    REQUIRE (live.elsewhere.load() > 0);
    CHECK (live.onAudioThreads.load() == live.elsewhere.load());

    // And back.
    Job again;
    workers.setNumThreads (4, engine::Workers::Use::render);
    runOnWorkers (workers, again);
    REQUIRE (again.elsewhere.load() > 0);
    CHECK (again.onAudioThreads.load() == 0);
}

#if JUCE_WINDOWS
extern "C" __declspec (dllimport) void* __stdcall GetCurrentProcess();
extern "C" __declspec (dllimport) unsigned long __stdcall GetPriorityClass (void*);

TEST_CASE ("The engine's workers leave the app's priority class as it is, so that none of its other threads plays above other programs")
{
    constexpr unsigned long high = 0x80, realtime = 0x100; // HIGH_PRIORITY_CLASS, REALTIME_PRIORITY_CLASS
    engine::Workers workers;
    workers.setNumThreads (4);
    const auto priorityClass = GetPriorityClass (GetCurrentProcess());
    CHECK (priorityClass != high);
    CHECK (priorityClass != realtime);
}
#endif
