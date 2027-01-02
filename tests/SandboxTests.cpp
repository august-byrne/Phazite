// SPDX-License-Identifier: AGPL-3.0-or-later
// The sandbox (src/sandbox/, src/host/): a block channel's round trip, its deadline, a block the helper answers late,
// and its limits, the same on both sides; the control channel's messages, one struct each, read whole or refused; and
// the tests' helper program, started for real, asked what Phazite never asks, and hosting the tests' stand-ins: a
// plug-in opened from its description with its parameters by their own IDs, parameters' changes played at their
// samples, values set by hand and the plug-in's own changes and gestures, its state, an instrument's notes, latency, a
// sidechain, the text of a value, another sample rate, two instances side by side, a pipe kept up while quiet, a
// plug-in that hangs and one that crashes, a helper ended, and one that never connects to its pipe as it starts, which a
// plug-in scan cancelled meanwhile ends at once; and a helper's process as Phazite holds it (one that can't start, a wait
// ended by its end or a wake, the job on Windows, nothing left of many), and a helper ended from outside.
#include "ControlMessages.h"
#include "SandboxedPlugins.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "host/SandboxTestHelpers.h"
#include "player/engine/internal/PluginScanner.h"
#include "sandbox/client/HelperProcess.h"
#include "sandbox/core/BlockChannel.h"
#include "sandbox/core/PluginInfo.h"
#include "sandbox/core/Protocol.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <memory>
#include <set>
#include <thread>
#include <type_traits>
#include <vector>

// Last, so that its macros can't change the headers above.
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#else
 #include <csignal>
 #include <dirent.h>
 #include <sys/types.h>
#endif

namespace
{
namespace sandbox = phazite::sandbox;
using phazite::test::playBlock;
using phazite::test::TestHelper;
using Kind = phazite::test::TestPlugins::Kind;

using phazite::test::makeChannelName;

// A parameter's index among an instance's, by its own ID.
int indexOf (const sandbox::RemoteInstance& instance, const juce::String& id)
{
    const auto& parameters = instance.getInfo().parameters;

    for (size_t i = 0; i < parameters.size(); ++i)
        if (parameters[i].id == id)
            return (int) i;

    FAIL ("no parameter " << id);
    return -1;
}

void addChange (sandbox::RemoteInstance& instance, int index, int sample, float value)
{
    auto& info = instance.getChannel().getInfo();
    instance.getChannel().getChanges()[info.numChanges++] = { index, sample, value };
}

void addNote (sandbox::RemoteInstance& instance, int sample, int note, bool on)
{
    auto& info = instance.getChannel().getInfo();
    auto& event = instance.getChannel().getEvents()[info.numEvents++];
    event.sample = sample;
    event.size = 3;
    event.bytes[0] = on ? 0x90 : 0x80;
    event.bytes[1] = (std::uint8_t) note;
    event.bytes[2] = on ? 100 : 0;
}

// What the plug-in told of itself, as its listener heard it (on the pipe's thread).
struct Told final : sandbox::RemoteInstance::Listener
{
    std::mutex lock;
    std::vector<std::pair<int, float>> changes;
    std::vector<std::pair<int, bool>> gestures;
    std::atomic<int> latency { -1 }, states { 0 };

    void parameterChanged (const sandbox::RemoteInstance::ToldValue& told) override
    {
        const std::lock_guard held (lock);
        changes.emplace_back (told.index, told.value);
    }

    void gestureChanged (int index, bool starting) override
    {
        const std::lock_guard held (lock);
        gestures.emplace_back (index, starting);
    }

    void latencyChanged (int samples) override { latency = samples; }
    void stateChanged (std::int64_t, bool) override { ++states; }
    void parametersChanged (const std::vector<sandbox::ParameterInfo>&) override {}
    void editorResized (int, int) override {}
    void editorKey (bool, int, int, int) override {}
};

bool waitFor (const std::function<bool()>& condition, int milliseconds = phazite::test::hangTimeout)
{
    return phazite::test::dispatchMessagesUntil (condition, milliseconds);
}

// A variable of the tests' environment, which the helpers they start inherit, set while it lasts.
class EnvironmentVariable
{
public:
    EnvironmentVariable (const char* variableName, const char* value)
        : name (variableName)
    {
#if JUCE_WINDOWS
        _putenv_s (name, value);
#else
        setenv (name, value, 1);
#endif
    }

    ~EnvironmentVariable()
    {
#if JUCE_WINDOWS
        _putenv_s (name, "");
#else
        unsetenv (name);
#endif
    }

    EnvironmentVariable (const EnvironmentVariable&) = delete;
    EnvironmentVariable& operator= (const EnvironmentVariable&) = delete;

private:
    const char* name;
};

// A thread of a test's, told to finish and joined however the test ends: a REQUIRE that throws while a std::thread can
// still be joined would end the whole test program (std::terminate) instead of failing the one test. Checks inside the
// thread are CHECKs, which never throw.
class JoinedThread
{
public:
    JoinedThread (std::atomic<bool>& finishFlag, std::function<void()> run)
        : finish (finishFlag),
          thread (std::move (run))
    {
    }

    ~JoinedThread() { join(); }

    void join()
    {
        finish = true;

        if (thread.joinable())
            thread.join();
    }

    JoinedThread (const JoinedThread&) = delete;
    JoinedThread& operator= (const JoinedThread&) = delete;

private:
    std::atomic<bool>& finish;
    std::thread thread;
};
} // namespace

TEST_CASE ("A block channel hands a block over and gets it back played, one round trip")
{
    const auto name = makeChannelName();
    auto engineSide = sandbox::BlockChannel::create (name, phazite::test::makeLimits());
    REQUIRE (engineSide != nullptr);
    auto helperSide = sandbox::BlockChannel::open (name, phazite::test::makeLimits());
    REQUIRE (helperSide != nullptr);

    // The helper doubles what comes in.
    std::atomic<bool> stop { false };
    JoinedThread helper (stop,
                         [&]
                         {
                             while (! stop)
                             {
                                 if (! helperSide->waitForBlock (10'000'000))
                                     continue;

                                 const auto& info = helperSide->getInfo();

                                 for (int channel = 0; channel < info.numChannels; ++channel)
                                     juce::FloatVectorOperations::multiply (helperSide->getChannel (channel), 2.0f, info.numSamples);

                                 helperSide->finish();
                             }
                         });

    for (int block = 0; block < 100; ++block)
    {
        auto& info = engineSide->getInfo();
        info.numSamples = 128;
        info.numChannels = 2;

        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::fill (engineSide->getChannel (channel), (float) block, 128);

        REQUIRE (engineSide->play (20'000, 1'000'000'000) == sandbox::BlockChannel::Played::done);
        CHECK (engineSide->getChannel (1)[127] == doctest::Approx (2.0f * (float) block));
    }

    helper.join();
}

TEST_CASE ("A block answered late stays the helper's: the next finds the channel busy until it is answered")
{
    const auto name = makeChannelName();
    auto engineSide = sandbox::BlockChannel::create (name, phazite::test::makeLimits());
    auto helperSide = sandbox::BlockChannel::open (name, phazite::test::makeLimits());
    REQUIRE (engineSide != nullptr);
    REQUIRE (helperSide != nullptr);

    std::atomic<bool> release { false };
    JoinedThread helper (release,
                         [&]
                         {
                             const auto got = helperSide->waitForBlock (-1);
                             CHECK (got);

                             while (! release)
                                 std::this_thread::sleep_for (std::chrono::milliseconds (1));

                             if (got)
                                 helperSide->finish();
                         });

    engineSide->getInfo().numSamples = 128;
    CHECK (engineSide->play (0, 2'000'000) == sandbox::BlockChannel::Played::late); // 2 ms
    CHECK (engineSide->isBusy());
    CHECK (engineSide->play (0, 2'000'000) == sandbox::BlockChannel::Played::busy);

    release = true;
    helper.join();
    CHECK_FALSE (engineSide->isBusy());
}

TEST_CASE ("A wait for a block is woken by its own process at once, as a thread told to stop is, not once its time is up")
{
    // The audit of 2026-11-20: an instance's thread in the helper slept up to a tenth of a second before it saw it was to
    // stop, and re-preparing or closing a helper's instances waited that long for each, one after another.
    const auto name = makeChannelName();
    auto engineSide = sandbox::BlockChannel::create (name, phazite::test::makeLimits());
    auto helperSide = sandbox::BlockChannel::open (name, phazite::test::makeLimits());
    REQUIRE (engineSide != nullptr);
    REQUIRE (helperSide != nullptr);

    // Waiting for as long as twenty seconds: woken, it returns as though its time were up, well before it (half of it tells
    // them apart however busy the machine is), whether the wake came as it waited or just before.
    constexpr std::int64_t limit = 20'000'000'000;
    std::atomic<bool> finished { false }, waiting { false }, got { true };
    std::atomic<double> took { 0.0 };
    JoinedThread waiter (finished,
                         [&]
                         {
                             waiting = true;
                             const auto from = juce::Time::getMillisecondCounterHiRes();
                             got = helperSide->waitForBlock (limit);
                             took = juce::Time::getMillisecondCounterHiRes() - from;
                         });

    REQUIRE (waitFor ([&waiting] { return waiting.load(); }));
    helperSide->wakeWaiter();
    waiter.join();
    CHECK_FALSE (got.load());
    CHECK (took.load() < (double) limit / 1.0e6 / 2.0);

    // A block handed over after it is waited for as ever.
    REQUIRE (engineSide->handOver());
    CHECK (helperSide->waitForBlock (limit));
    helperSide->finish();
    CHECK (engineSide->waitForAnswer (0, limit) == sandbox::BlockChannel::Played::done);
}

TEST_CASE ("A block channel opens only with the limits it was made with, and with none past what a channel can have")
{
    // The two sides work out the channel's layout each from the limits it was told: a helper told others would read and
    // write the block where Phazite didn't put it (on Linux, past the memory's end).
    const auto name = makeChannelName();
    const auto limits = phazite::test::makeLimits();
    auto engineSide = sandbox::BlockChannel::create (name, limits);
    REQUIRE (engineSide != nullptr);

    for (const auto field : { &sandbox::BlockChannel::Limits::maxSamples, &sandbox::BlockChannel::Limits::maxChannels,
                              &sandbox::BlockChannel::Limits::maxSidechainChannels, &sandbox::BlockChannel::Limits::maxEvents,
                              &sandbox::BlockChannel::Limits::maxChanges })
    {
        for (const auto value : { limits.*field - 1, limits.*field + 1, 0, -1, sandbox::BlockChannel::maxLimit + 1,
                                  std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::min() })
        {
            auto other = limits;
            other.*field = value;
            CHECK_MESSAGE (sandbox::BlockChannel::open (name, other) == nullptr, value);

            // Past what any channel can have: not even made.
            if (value < 0 || value > sandbox::BlockChannel::maxLimit)
                CHECK_MESSAGE (sandbox::BlockChannel::create (makeChannelName(), other) == nullptr, value);
        }
    }

    // With its own, as ever.
    auto helperSide = sandbox::BlockChannel::open (name, limits);
    REQUIRE (helperSide != nullptr);
    REQUIRE (engineSide->handOver());
    CHECK (helperSide->waitForBlock (-1));
    helperSide->finish();
    CHECK (engineSide->waitForAnswer (0, -1) == sandbox::BlockChannel::Played::done);
}

TEST_CASE ("Each control message has a struct of its own, and reads back as it was written, but not cut short or with more")
{
    using sandbox::MessageType;

    // Every type there is, from a switch that names each (the compiler checks that it does), and the structs of each.
    std::vector<MessageType> types;

    for (int i = 0; i <= 127; ++i)
    {
        switch (const auto type = (MessageType) i)
        {
            case MessageType::hello:
            case MessageType::heartbeat:
            case MessageType::openInstance:
            case MessageType::closeInstance:
            case MessageType::prepareInstance:
            case MessageType::getState:
            case MessageType::setState:
            case MessageType::parameterText:
            case MessageType::parameterValue:
            case MessageType::stats:
            case MessageType::setProgram:
            case MessageType::openEditor:
            case MessageType::closeEditor:
            case MessageType::scan:
            case MessageType::playLive:
            case MessageType::quit:
            case MessageType::setParameter:
            case MessageType::placeEditor:
            case MessageType::setEditorKeys:
            case MessageType::parameterChanged:
            case MessageType::gesture:
            case MessageType::latencyChanged:
            case MessageType::stateChanged:
            case MessageType::parametersChanged:
            case MessageType::editorResized:
            case MessageType::editorKey:
            case MessageType::programPlayed:
            case MessageType::reply:
            case MessageType::refused:
                types.push_back (type);
                break;
        }
    }

    // One struct for each, but the answers', which are their requests'.
    for (const auto type : types)
    {
        auto structs = 0;
        sandbox::AllMessages::forEach ([&structs, type] (auto as) { structs += decltype (as)::type::type == type ? 1 : 0; });
        CHECK_MESSAGE (structs == (type == MessageType::reply ? 0 : 1), "type " << (int) type);
    }

    // Every message and answer read whole and written again the same (what a plug-in tells of itself as Phazite keeps it,
    // which then reads the same again: PluginInfo.h); cut short anywhere, or with a byte more, not read.
    std::set<int> typesRead;

    for (const auto& example : phazite::test::makeControlMessageExamples())
    {
        const auto readings = phazite::test::forEachReading (
            example,
            [&example, &typesRead] (const auto& message)
            {
                using Message = std::decay_t<decltype (message)>;
                typesRead.insert ((int) Message::type);
                const auto request = sandbox::MessageReader (example).getRequest();
                const auto again = sandbox::encode (message, request);

                if constexpr (std::is_same_v<Message, sandbox::messages::OpenInstance::Reply>
                              || std::is_same_v<Message, sandbox::messages::ParametersChanged>)
                {
                    const auto kept = sandbox::decode<Message> (again);
                    REQUIRE (kept.has_value());
                    CHECK (sandbox::encode (*kept, request) == again);
                }
                else
                {
                    CHECK (again == example);
                }

                juce::MemoryBlock longer (example);
                longer.append ("", 1);
                CHECK_FALSE (sandbox::decode<Message> (longer).has_value());

                for (size_t size = 0; size < example.getSize(); ++size)
                    if (sandbox::decode<Message> (juce::MemoryBlock (example.getData(), size)).has_value())
                        FAIL_CHECK ("a message of " << example.getSize() << " bytes read from its first " << size);
            });

        CHECK (readings > 0);
    }

    CHECK (typesRead.size() == types.size()); // an example of each
}

TEST_CASE ("A helper asked what Phazite never asks refuses or ignores each request, and its plug-in plays on")
{
    // Requests that read whole but are past reason: limits of nothing, less than nothing or past any channel's, sample rates
    // no plug-in plays at, a channel made with other limits, parameters, programs and instances that aren't there, keys that
    // are no keys, a value that is no number.
    namespace messages = sandbox::messages;
    using Limits = sandbox::BlockChannel::Limits;
    TestHelper helper;
    auto instance = helper.open (Kind::effect);
    auto& asking = helper.get();
    const auto id = instance->getID();
    const auto description = phazite::test::toXml (phazite::test::TestPlugins::getDescription (Kind::effect));
    const auto limits = phazite::test::makeLimits();
    const auto otherName = makeChannelName();
    const auto other = sandbox::BlockChannel::create (otherName, limits);
    REQUIRE (other != nullptr);
    constexpr auto most = std::numeric_limits<std::int32_t>::max(), least = std::numeric_limits<std::int32_t>::min();
    constexpr auto notANumber = std::numeric_limits<double>::quiet_NaN();
    constexpr auto wait = phazite::test::hangTimeout;

    std::vector<Limits> wild;

    for (const auto value : { 0, -1, least, most })
    {
        for (const auto field :
             { &Limits::maxSamples, &Limits::maxChannels, &Limits::maxSidechainChannels, &Limits::maxEvents, &Limits::maxChanges })
        {
            auto changed = limits;
            changed.*field = value;
            wild.push_back (changed);
        }
    }

    for (const auto& asked : wild)
    {
        const auto opened = asking.request (
            messages::OpenInstance { asking.makeNumber(), juce::String (otherName), asked, 48000.0, description, {} }, wait);
        REQUIRE (opened.has_value());
        CHECK_FALSE (opened->ok);
        const auto prepared = asking.request (messages::PrepareInstance { id, juce::String (otherName), asked, 48000.0 }, wait);
        REQUIRE (prepared.has_value());
        CHECK_FALSE (prepared->ok);
    }

    for (const auto rate : { 0.0, -48000.0, notANumber, 1.0e12 })
    {
        const auto opened =
            asking.request (messages::OpenInstance { asking.makeNumber(), juce::String (otherName), limits, rate, description, {} }, wait);
        REQUIRE (opened.has_value());
        CHECK_FALSE (opened->ok);
        const auto prepared = asking.request (messages::PrepareInstance { id, juce::String (otherName), limits, rate }, wait);
        REQUIRE (prepared.has_value());
        CHECK_FALSE (prepared->ok);
    }

    for (const auto index : { -1, least, most })
    {
        asking.post (messages::SetParameter { id, index, 0.5 });
        CHECK (asking.request (messages::SetProgram { id, index }, wait).has_value());
        const auto text = asking.request (messages::ParameterText { id, index, notANumber }, wait);
        REQUIRE (text.has_value());
        CHECK (text->text.isEmpty());
        const auto value = asking.request (messages::ParameterValue { id, index, juce::String::repeatedString ("9", 5000) }, wait);
        REQUIRE (value.has_value());
        CHECK (juce::exactlyEqual (value->value, 0.0));
    }

    asking.post (messages::SetParameter { id, 0, notANumber });
    asking.post (messages::SetEditorKeys { id, true, { { -1, least } }, { { most, most } } });

    // An instance that isn't there: nothing, or an answer with nothing.
    constexpr std::int64_t nowhere = -7;
    asking.post (messages::SetEditorKeys { nowhere, false, { { -1, least }, { most, most } }, { { least, -1 } } });
    asking.post (messages::PlaceEditor { nowhere, 0, least, least, -1, most });
    CHECK (asking.request (messages::PlayLive { nowhere }, wait).has_value());
    asking.post (messages::CloseInstance { nowhere });
    const auto state = asking.request (messages::GetState { nowhere }, wait);
    REQUIRE (state.has_value());
    CHECK (state->state.get().isEmpty());
    CHECK (asking.request (messages::SetState { nowhere, juce::MemoryBlock ("x", 1) }, wait).has_value());
    const auto editor = asking.request (messages::OpenEditor { nowhere }, wait);
    REQUIRE (editor.has_value());
    CHECK_FALSE (editor->ok);
    CHECK (asking.request (messages::CloseEditor { nowhere }, wait).has_value());

    // Still there, answering, and playing its blocks on the channel it had.
    CHECK (asking.request (messages::Heartbeat {}, wait).has_value());
    CHECK (playBlock (*instance, 128, 0.5f) == sandbox::BlockChannel::Played::done);
    CHECK (helper.getLosses() == 0);
    helper.forget (*instance);
}

TEST_CASE ("A request the helper can't read whole is refused at once, and the helper answers on")
{
    // Silence would keep its asker waiting out its time, the hang watch held off meanwhile.
    namespace messages = sandbox::messages;
    TestHelper helper;
    auto& asking = helper.get();
    const auto number = asking.makeNumber();
    const auto whole = sandbox::encode (messages::GetState { 3 }, number);
    const auto answer = asking.sendBytes<messages::GetState> (number, juce::MemoryBlock (whole.getData(), whole.getSize() - 1));

    REQUIRE (answer->wait (phazite::test::hangTimeout));
    CHECK_FALSE (answer.read().has_value());
    CHECK (asking.request (messages::Heartbeat {}, phazite::test::hangTimeout).has_value());
    CHECK (helper.getLosses() == 0);
}

TEST_CASE ("A plug-in's state in a message arrives byte for byte as it was sent, an empty one too")
{
    namespace messages = sandbox::messages;
    juce::MemoryBlock large (3 * 1024 * 1024);
    juce::Random random (7);
    random.fillBitsRandomly (large.getData(), large.getSize());

    for (const auto& state : { large, juce::MemoryBlock() })
    {
        const auto opened = sandbox::decode<messages::OpenInstance> (
            sandbox::encode (messages::OpenInstance { 3, "c0123456789abc", phazite::test::makeLimits(), 48000.0, "<PLUGIN/>", state }, 1));
        REQUIRE (opened.has_value());
        CHECK (opened->state.get() == state);

        const auto given = sandbox::decode<messages::SetState> (sandbox::encode (messages::SetState { 3, state }, 2));
        REQUIRE (given.has_value());
        CHECK (given->state.get() == state);

        auto taken = sandbox::decode<messages::GetState::Reply> (sandbox::encode (messages::GetState::Reply { state }, 3));
        REQUIRE (taken.has_value());
        CHECK (taken->state.take() == state);
    }
}

TEST_CASE ("A plug-in opens in a helper from its description, with its parameters by their own IDs, and plays a block")
{
    TestHelper helper;
    auto effect = helper.open (Kind::effect);
    const auto& info = effect->getInfo();
    CHECK (info.name == juce::String ("Test Effect"));
    CHECK_FALSE (info.isInstrument);
    CHECK (info.latencySamples == 0);
    CHECK (info.numInputChannels == 2);
    CHECK (info.numOutputChannels == 2);
    CHECK_FALSE (info.hasSidechain);

    // Its own IDs, in its order, with their names and values.
    REQUIRE (info.parameters.size() == 2);
    CHECK (info.parameters[0].id == juce::String ("1"));
    CHECK (info.parameters[0].name == juce::String ("Gain"));
    CHECK (info.parameters[0].defaultValue == doctest::Approx (1.0f));
    CHECK (info.parameters[1].id == juce::String ("0"));
    CHECK (info.parameters[1].name == juce::String ("Tone"));
    CHECK (info.parameters[1].value == doctest::Approx (0.5f));

    REQUIRE (playBlock (*effect, 128, 0.5f) == sandbox::BlockChannel::Played::done);
    CHECK (effect->getChannel().getChannel (1)[100] == doctest::Approx (0.5f));
    CHECK (effect->getParameterText (0, 0.5f, phazite::test::hangTimeout) == std::optional (juce::String ("50 %")));

    // A plug-in it doesn't have: none, with why.
    juce::String error;
    auto missing = phazite::test::TestPlugins::getDescription (Kind::effect);
    missing.fileOrIdentifier = "PhaziteTestNothing";
    CHECK (sandbox::RemoteInstance::open (helper.get(), phazite::test::toXml (missing), {}, 48000.0, phazite::test::makeLimits(), error,
                                          phazite::test::hangTimeout)
           == nullptr);
    CHECK (error.isNotEmpty());
    helper.forget (*effect);
}

TEST_CASE ("A block's parameter changes play at their samples, and a value set by hand comes in by the next blocks")
{
    TestHelper helper;
    auto effect = helper.open (Kind::effect);
    const auto gain = indexOf (*effect, "1");

    // The gain halved from sample 64, as automation moves it.
    addChange (*effect, gain, 64, 0.5f);
    REQUIRE (playBlock (*effect, 128, 0.5f) == sandbox::BlockChannel::Played::done);
    const auto* played = effect->getChannel().getChannel (0);
    CHECK (played[63] == doctest::Approx (0.5f));
    CHECK (played[64] == doctest::Approx (0.25f));

    // A value set by hand, through the control channel: its blocks take it once the helper has it.
    effect->setParameter (gain, 0.1f);
    CHECK (waitFor (
        [&]
        {
            playBlock (*effect, 128, 1.0f);
            return std::abs (effect->getChannel().getChannel (0)[0] - 0.1f) < 0.001f;
        }));
    helper.forget (*effect);
}

TEST_CASE ("A plug-in's state goes to Phazite and back, and opens a new instance as it was")
{
    TestHelper helper;
    auto effect = helper.open (Kind::effect);
    addChange (*effect, indexOf (*effect, "1"), 0, 0.3f);
    REQUIRE (playBlock (*effect, 64, 1.0f) == sandbox::BlockChannel::Played::done);

    const auto state = effect->getState (phazite::test::hangTimeout);
    REQUIRE (state.has_value());
    CHECK (state->getSize() == 8); // its two values

    auto again = helper.open (Kind::effect, *state);
    CHECK (again->getInfo().parameters[0].value == doctest::Approx (0.3f));
    REQUIRE (playBlock (*again, 64, 1.0f) == sandbox::BlockChannel::Played::done);
    CHECK (again->getChannel().getChannel (0)[10] == doctest::Approx (0.3f));

    // Set from Phazite: the gain back to full.
    juce::MemoryBlock full;
    juce::MemoryOutputStream (full, false).writeFloat (1.0f);
    juce::MemoryOutputStream (full, true).writeFloat (0.5f);
    REQUIRE (again->setState (full, phazite::test::hangTimeout));
    REQUIRE (playBlock (*again, 64, 1.0f) == sandbox::BlockChannel::Played::done);
    CHECK (again->getChannel().getChannel (0)[10] == doctest::Approx (1.0f));
    helper.forget (*effect);
    helper.forget (*again);
}

TEST_CASE ("An instrument in a helper plays its notes from their samples, and tells of its own changes and gestures")
{
    TestHelper helper;
    auto synth = helper.open (Kind::synth);
    CHECK (synth->getInfo().isInstrument);
    CHECK (synth->getInfo().numInputChannels == 0);

    // A note from sample 32: silence before it.
    addNote (*synth, 32, 69, true);
    REQUIRE (playBlock (*synth, 128, 0.0f) == sandbox::BlockChannel::Played::done);
    const auto* played = synth->getChannel().getChannel (0);
    CHECK (played[31] == 0.0f);
    CHECK (std::abs (played[40]) > 0.0f);

    // Note 127 makes the stand-in turn its own Level to 0.75, in a gesture held while the note is, as a control of its
    // window would.
    Told told;
    synth->setListener (&told);
    addNote (*synth, 0, 127, true);
    REQUIRE (playBlock (*synth, 128, 0.0f) == sandbox::BlockChannel::Played::done);
    addNote (*synth, 0, 127, false);
    REQUIRE (playBlock (*synth, 128, 0.0f) == sandbox::BlockChannel::Played::done);
    REQUIRE (waitFor (
        [&]
        {
            const std::lock_guard held (told.lock);
            return told.gestures.size() >= 2 && ! told.changes.empty();
        }));

    {
        const std::lock_guard held (told.lock);
        CHECK (told.gestures[0] == std::pair (0, true));
        CHECK (told.changes.back().first == 0);
        CHECK (told.changes.back().second == doctest::Approx (0.75f));
        CHECK (told.gestures[1] == std::pair (0, false));
    }

    synth->setListener (nullptr);
    helper.forget (*synth);
}

TEST_CASE ("A block that asks for a reset plays from silence: what the plug-in still sounded with stops before it")
{
    TestHelper helper;
    auto synth = helper.open (Kind::synth);
    const auto* played = synth->getChannel().getChannel (0);

    // A note held from the first block sounds on in the next.
    addNote (*synth, 0, 69, true);
    REQUIRE (playBlock (*synth, 128, 0.0f) == sandbox::BlockChannel::Played::done);
    REQUIRE (playBlock (*synth, 128, 0.0f) == sandbox::BlockChannel::Played::done);
    CHECK (juce::FloatVectorOperations::findMaximum (played, 128) > 0.1f);

    // Reset as the block starts (playback starting from a stop): silent.
    synth->getChannel().getInfo().reset = 1;
    REQUIRE (playBlock (*synth, 128, 0.0f) == sandbox::BlockChannel::Played::done);
    synth->getChannel().getInfo().reset = 0;
    CHECK (juce::FloatVectorOperations::findMaximum (played, 128) == 0.0f);
    CHECK (juce::FloatVectorOperations::findMinimum (played, 128) == 0.0f);

    helper.forget (*synth);
}

TEST_CASE ("Where every note is to end, the helper ends each note it gave the plug-in, which needn't take the controller for it")
{
    // The stand-in takes no controller, as a VST3 that maps none to a parameter gets none from JUCE's VST3 host: all notes
    // off (123) and all sound off (120) end its notes by the note-offs the helper puts before them.
    TestHelper helper;
    auto synth = helper.open (Kind::synth);
    const auto* played = synth->getChannel().getChannel (0);

    for (const auto controller : { 123, 120 })
    {
        addNote (*synth, 0, 69, true);
        addNote (*synth, 0, 72, true);
        REQUIRE (playBlock (*synth, 128, 0.0f) == sandbox::BlockChannel::Played::done);
        CHECK (juce::FloatVectorOperations::findMaximum (played, 128) > 0.1f);

        // The controller half way through a block: the notes sound until it, and no further.
        auto& info = synth->getChannel().getInfo();
        auto& event = synth->getChannel().getEvents()[info.numEvents++];
        event.sample = 64;
        event.size = 3;
        event.bytes[0] = 0xb0;
        event.bytes[1] = (std::uint8_t) controller;
        event.bytes[2] = 0;
        REQUIRE (playBlock (*synth, 128, 0.0f) == sandbox::BlockChannel::Played::done);
        CHECK (juce::FloatVectorOperations::findMaximum (played, 64) > 0.1f);
        CHECK (juce::FloatVectorOperations::findMinAndMax (played + 64, 64) == juce::Range<float>());

        REQUIRE (playBlock (*synth, 128, 0.0f) == sandbox::BlockChannel::Played::done);
        CHECK (juce::FloatVectorOperations::findMinAndMax (played, 128) == juce::Range<float>());
    }

    helper.forget (*synth);
}

TEST_CASE ("A plug-in's latency is known as it opens and as it changes; a sidechain reaches its bus")
{
    TestHelper helper;
    auto delay = helper.open (Kind::latency);
    CHECK (delay->getLatencySamples() == 64);

    // Its sound 64 samples late.
    auto& channel = delay->getChannel();
    channel.getInfo().numSamples = 128;
    channel.getInfo().numChannels = 2;
    juce::FloatVectorOperations::clear (channel.getChannel (0), 128);
    channel.getChannel (0)[0] = 1.0f;
    REQUIRE (channel.play (0, 5'000'000'000) == sandbox::BlockChannel::Played::done);
    CHECK (channel.getChannel (0)[64] == doctest::Approx (1.0f));

    // Longer: told by the helper.
    addChange (*delay, indexOf (*delay, "40"), 0, 1.0f);
    REQUIRE (playBlock (*delay, 128, 0.0f) == sandbox::BlockChannel::Played::done);
    CHECK (waitFor ([&] { return delay->getLatencySamples() == 128; }));

    auto sidechained = helper.open (Kind::sidechain);
    CHECK (sidechained->getInfo().hasSidechain);
    auto& keyed = sidechained->getChannel();
    keyed.getInfo().numSidechainChannels = 2;
    juce::FloatVectorOperations::fill (keyed.getSidechain (0), 0.25f, 128);
    juce::FloatVectorOperations::fill (keyed.getSidechain (1), -0.25f, 128);
    keyed.getInfo().numSamples = 128;
    keyed.getInfo().numChannels = 2;
    juce::FloatVectorOperations::fill (keyed.getChannel (0), 0.9f, 128);
    juce::FloatVectorOperations::fill (keyed.getChannel (1), 0.9f, 128);
    REQUIRE (keyed.play (0, 5'000'000'000) == sandbox::BlockChannel::Played::done);
    CHECK (keyed.getChannel (0)[50] == doctest::Approx (0.25f));
    CHECK (keyed.getChannel (1)[50] == doctest::Approx (-0.25f));
    helper.forget (*delay);
    helper.forget (*sidechained);
}

TEST_CASE ("A plug-in plays another channel at another sample rate, and two in one helper play side by side")
{
    TestHelper helper;
    auto first = helper.open (Kind::effect);
    auto second = helper.open (Kind::effect);

    REQUIRE (first->prepare (96000.0, phazite::test::makeLimits (1024), phazite::test::hangTimeout));
    REQUIRE (playBlock (*first, 1024, 0.5f) == sandbox::BlockChannel::Played::done);
    CHECK (first->getChannel().getChannel (1)[1000] == doctest::Approx (0.5f));

    // Both handed over, then both waited for.
    for (auto* instance : { first.get(), second.get() })
    {
        auto& info = instance->getChannel().getInfo();
        info.numSamples = 256;
        info.numChannels = 2;
        juce::FloatVectorOperations::fill (instance->getChannel().getChannel (0), 0.75f, 256);
        REQUIRE (instance->getChannel().handOver());
    }

    for (auto* instance : { first.get(), second.get() })
    {
        REQUIRE (instance->getChannel().waitForAnswer (0, 5'000'000'000) == sandbox::BlockChannel::Played::done);
        CHECK (instance->getChannel().getChannel (0)[200] == doctest::Approx (0.75f));
    }

    helper.forget (*first);
    helper.forget (*second);
}

TEST_CASE ("A plug-in that hangs makes its blocks late, not Phazite's: they skip until it answers again")
{
    TestHelper helper;
    auto hanging = helper.open (Kind::hang);
    const auto hang = indexOf (*hanging, "30");

    // It hangs in its block: late by the deadline, then busy, the helper still there.
    addChange (*hanging, hang, 0, 1.0f);
    CHECK (playBlock (*hanging, 128, 0.5f, 20'000'000) == sandbox::BlockChannel::Played::late);
    CHECK (playBlock (*hanging, 128, 0.5f, 20'000'000) == sandbox::BlockChannel::Played::busy);
    CHECK (helper.get().isRunning());

    // Let go of (its parameter set by hand, which its message thread takes): it answers, and plays on.
    hanging->setParameter (hang, 0.0f);
    REQUIRE (waitFor ([&] { return ! hanging->getChannel().isBusy(); }));
    CHECK (playBlock (*hanging, 128, 0.5f) == sandbox::BlockChannel::Played::done);
    helper.forget (*hanging);
}

TEST_CASE ("A plug-in that crashes ends its helper alone, which Phazite hears of once; one ended is lost too")
{
    {
        TestHelper helper;
        auto crashing = helper.open (Kind::crash);
        addChange (*crashing, indexOf (*crashing, "20"), 0, 1.0f);
        CHECK (playBlock (*crashing, 128, 0.5f, 2'000'000'000) == sandbox::BlockChannel::Played::late);
        REQUIRE (waitFor ([&] { return helper.getLosses() > 0; }));
        CHECK_FALSE (helper.get().isRunning());
        CHECK (helper.getLosses() == 1);
        helper.forget (*crashing);
    }

    // A helper ended, as one that hangs is, with an instance in it, after six quiet seconds (the pipe stays up meanwhile:
    // a read that timed out once ended it).
    TestHelper helper;
    auto effect = helper.open (Kind::effect);
    juce::Thread::sleep (6000); // a lower bound only: at least six quiet seconds, however many more
    CHECK (helper.get().isRunning());
    REQUIRE (playBlock (*effect, 128, 0.5f) == sandbox::BlockChannel::Played::done);

    helper.get().kill();
    CHECK_FALSE (helper.get().isRunning());
    REQUIRE (waitFor ([&] { return helper.getLosses() > 0; }));
    CHECK (helper.getLosses() == 1);
    helper.forget (*effect);
}

TEST_CASE ("A helper that doesn't connect to its pipe as it starts is ended once its time is up, and lost at once if it ends")
{
    // Phazite's hello is a write, which waits for the helper to connect to the pipe: neither may leave it waiting for ever.
    // How long start() took, which fails.
    const auto fails = [] (const juce::File& program, int timeoutMilliseconds)
    {
        sandbox::Helper helper (program);
        const auto from = juce::Time::getMillisecondCounterHiRes();
        CHECK_FALSE (helper.start (timeoutMilliseconds));
        const auto took = juce::Time::getMillisecondCounterHiRes() - from;
        CHECK_FALSE (helper.isRunning());
        return took;
    };

    // (A start() that waited for ever would hang here: a hang's limit, however busy the machine.)
    SUBCASE ("It hangs before it connects: ended once the time start() gives it is up")
    {
        const EnvironmentVariable hangs ("PHAZITE_TEST_HOST_HANGS_AT_START", "1");
        // Not before its time (however busy the machine); after it, at a hang's limit at the most (start() says only that it
        // failed, not why: the time is all there is to tell a wait for ever from it).
        const auto took = fails (phazite::test::getTestHost(), 2000);
        CHECK (took >= 2000.0);
        CHECK (took < phazite::test::hangTimeout);
    }

    SUBCASE ("It ends before it connects, as a helper that can't start does: lost at once")
    {
        // A program that ends at once on an argument it doesn't know, as the helper's is.
#if JUCE_WINDOWS
        const auto program = juce::File::getSpecialLocation (juce::File::windowsSystemDirectory).getChildFile ("whoami.exe");
#else
        const juce::File program ("/bin/false");
#endif
        REQUIRE (program.existsAsFile());
        CHECK (fails (program, phazite::test::hangTimeout) < phazite::test::hangTimeout); // before its time is up
    }

    // The tests' helper starts as before.
    sandbox::Helper helper (phazite::test::getTestHost());
    CHECK (helper.start (phazite::test::hangTimeout));
}

TEST_CASE ("A plug-in scan cancelled while its helper starts ends that helper at once, not once its time to start is up")
{
    // The scan's thread held the scanner's lock for as long as a helper may take to start, and a cancel, which the message
    // thread asks for as the plug-in list's window closes, waited there for it: 20 seconds with the window dead, where
    // something kept the helper from starting. A helper that hangs before it connects, as that one did.
    const EnvironmentVariable hangs ("PHAZITE_TEST_HOST_HANGS_AT_START", "1");
    auto scanner = phazite::createPluginScanner (phazite::test::SandboxedPlugins::getHost());
    const auto format = phazite::test::TestPlugins::createFormat();
    juce::OwnedArray<juce::PluginDescription> found;
    std::atomic<bool> stop { false }, blacklisted { false };
    std::atomic<double> scanTook { 0.0 };

    JoinedThread scan (stop,
                       [&]
                       {
                           const auto from = juce::Time::getMillisecondCounterHiRes();
                           blacklisted = ! scanner->findPluginTypesFor (*format, found, "PhaziteTestEffect");
                           scanTook = juce::Time::getMillisecondCounterHiRes() - from;
                       });

    // Time for the scan to come to its helper's start (a lower bound only: a cancel that comes before it keeps the helper
    // from starting at all, which ends the scan as soon).
    juce::Thread::sleep (500);

    // A cancel that waited for the start, and a scan that went on to its end, would each last the helper's time to start:
    // half of that tells them apart however busy the machine is.
    const auto limit = phazite::pluginScanStartMilliseconds / 2.0;
    const auto from = juce::Time::getMillisecondCounterHiRes();
    phazite::cancelPluginScan (*scanner);
    CHECK (juce::Time::getMillisecondCounterHiRes() - from < limit);
    scan.join();
    CHECK (scanTook.load() < limit);

    // Cancelled, it found nothing and blacklisted nothing: the next scan tries the file again.
    CHECK (found.isEmpty());
    CHECK_FALSE (blacklisted.load());
    scanner->scanFinished();
}

namespace
{
constexpr const char* sideVariable = "PHAZITE_TEST_PHAZITE_SIDE";
constexpr const char* sideLine = "phazite-side";

// Whether a process runs, by its ID; and one ended, by it.
bool isProcessRunning (std::int64_t id)
{
#if JUCE_WINDOWS
    auto* process = OpenProcess (SYNCHRONIZE, FALSE, (DWORD) id);

    if (process == nullptr)
        return false;

    const auto running = WaitForSingleObject (process, 0) == WAIT_TIMEOUT;
    CloseHandle (process);
    return running;
#else
    return ::kill ((pid_t) id, 0) == 0;
#endif
}

void endProcess (std::int64_t id)
{
#if JUCE_WINDOWS
    if (auto* process = OpenProcess (PROCESS_TERMINATE, FALSE, (DWORD) id); process != nullptr)
    {
        TerminateProcess (process, 1);
        CloseHandle (process);
    }
#else
    ::kill ((pid_t) id, SIGKILL);
#endif
}

using sandbox::HelperProcess;
using Waited = HelperProcess::Waited;

// A program that ends at once, on an argument it doesn't know.
juce::StringArray getEndingProgram()
{
#if JUCE_WINDOWS
    return { juce::File::getSpecialLocation (juce::File::windowsSystemDirectory).getChildFile ("whoami.exe").getFullPathName(),
             "/no-such-option" };
#else
    return { "/bin/false" };
#endif
}

// How many handles (Windows) or file descriptors (Linux) this process has open.
int countHandles()
{
#if JUCE_WINDOWS
    DWORD count = 0;
    GetProcessHandleCount (GetCurrentProcess(), &count);
    return (int) count;
#else
    auto count = 0;

    if (auto* folder = opendir ("/proc/self/fd"); folder != nullptr)
    {
        while (readdir (folder) != nullptr)
            ++count;

        closedir (folder);
    }

    return count;
#endif
}
} // namespace

TEST_CASE ("A helper's process that can't be started fails cleanly: no such file, or a file that is no program")
{
    const auto missing =
        juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("PhaziteNoSuchProgram", ".exe");
    const juce::TemporaryFile text (".exe");
    REQUIRE (text.getFile().replaceWithText ("No program."));
#if ! JUCE_WINDOWS
    REQUIRE (text.getFile().setExecutePermission (true));
#endif

    for (const auto& program : { missing, text.getFile() })
    {
        CAPTURE (program.getFullPathName());
        HelperProcess process;
        CHECK_FALSE (process.start ({ program.getFullPathName() }));
        CHECK_FALSE (process.isRunning());
        CHECK (process.getID() == 0);
        CHECK (process.wait (0) == Waited::ended); // nothing to wait for
        CHECK (process.waitForEnd (0));
        CHECK_FALSE (process.endsWithThisProcess());
        process.kill(); // nothing to end
    }

    // A helper of such a program says it didn't start.
    sandbox::Helper helper (text.getFile());
    CHECK_FALSE (helper.start (phazite::test::hangTimeout));
    CHECK_FALSE (helper.isRunning());
}

TEST_CASE ("A helper's process ended from outside ends a wait at once, as a wake does, rather than at the wait's time")
{
    // The tests' helper, started without a pipe, lasts a minute as it hangs as it starts.
    const EnvironmentVariable hangs ("PHAZITE_TEST_HOST_HANGS_AT_START", "1");
    HelperProcess process;
    REQUIRE (process.start ({ phazite::test::getTestHost().getFullPathName() }));
    CHECK (process.isRunning());
    CHECK (process.getID() > 0);

    // A wake ends one wait, the next if none waits yet; and from another thread.
    process.wake();
    CHECK (process.wait (phazite::test::hangTimeout) == Waited::woken);
    CHECK (process.wait (0) == Waited::timedOut);

    std::atomic<bool> woke { false };
    JoinedThread waker (woke, [&process] { process.wake(); });
    CHECK (process.wait (phazite::test::hangTimeout) == Waited::woken);
    waker.join();
    CHECK (process.isRunning());

    // Ended from outside, as a crash ends it: the wait ends as it goes, not once its time (a hang's limit) is up.
    endProcess (process.getID());
    const auto from = juce::Time::getMillisecondCounterHiRes();
    CHECK (process.wait (phazite::test::hangTimeout) == Waited::ended);
    CHECK (juce::Time::getMillisecondCounterHiRes() - from < phazite::test::hangTimeout);
    CHECK_FALSE (process.isRunning());
    CHECK (process.waitForEnd (0));
    process.kill(); // ended: nothing, never another process that has its number now
}

TEST_CASE ("A helper's process is in the helpers' job before it runs (Windows): one that ends at once is too")
{
    HelperProcess process;
    REQUIRE (process.start (getEndingProgram()));
    CHECK (process.waitForEnd (phazite::test::hangTimeout));

#if JUCE_WINDOWS
    // Put there after it had run, it would have ended first, and stayed out.
    CHECK (process.endsWithThisProcess());
#else
    CHECK_FALSE (process.endsWithThisProcess()); // the helper watches for Phazite to go itself
#endif
}

TEST_CASE ("Nothing is left of a hundred helpers' processes started and ended: no process, and no handle")
{
    const EnvironmentVariable hangs ("PHAZITE_TEST_HOST_HANGS_AT_START", "1"); // for those that last until ended
    const auto before = countHandles();
    std::vector<std::int64_t> ids;

    for (int i = 0; i < 100; ++i)
    {
        HelperProcess process;

        // Each tenth lasts until it is ended; of the others, half are ended as they end by themselves.
        if (i % 10 == 0)
        {
            REQUIRE (process.start ({ phazite::test::getTestHost().getFullPathName() }));
            process.kill();
        }
        else
        {
            REQUIRE (process.start (getEndingProgram()));

            if (i % 2 == 0)
                process.kill();
        }

        ids.push_back (process.getID());
        CHECK (process.waitForEnd (phazite::test::hangTimeout));
    }

    // A few made meanwhile by the tests' other threads at most: a handle left by each process would be a hundred.
    CHECK (countHandles() - before < 50);

#if ! JUCE_WINDOWS
    // Reaped, not left as zombies (on Windows a process's number is free as its last handle goes: the count above tells).
    for (const auto id : ids)
        CHECK_FALSE (isProcessRunning (id));
#endif
}

TEST_CASE ("A helper ended from outside is lost at once, and one whose process has gone is let go of without waiting")
{
    {
        TestHelper helper;
        endProcess (helper.get().getProcessID());
        REQUIRE (waitFor ([&] { return helper.getLosses() > 0; }));
        CHECK (helper.get().hasProcessEnded());
        CHECK_FALSE (helper.get().isRunning());
        CHECK (helper.getLosses() == 1);
    }

    // Its process gone, whether its loss has been told yet or not: the helper goes without its time to quit (a hang's
    // limit here, which a wait for it would take whole).
    auto helper = std::make_unique<sandbox::Helper> (phazite::test::getTestHost());
    helper->setQuitMilliseconds (phazite::test::hangTimeout);
    REQUIRE (helper->start (phazite::test::hangTimeout));
    endProcess (helper->getProcessID());
    const auto from = juce::Time::getMillisecondCounterHiRes();
    helper = nullptr;
    CHECK (juce::Time::getMillisecondCounterHiRes() - from < phazite::test::hangTimeout);
}

TEST_CASE ("A request that can't reach a helper that is going finds it lost, rather than slow to answer")
{
    // One that quits lets go of its end of the pipe first, and its process ends some milliseconds later: a request that fell
    // between failed at once, while the helper still counted as running (known bug 213).
    for (int round = 0; round < 20; ++round)
    {
        CAPTURE (round);
        TestHelper helper;
        CHECK (helper.get().post (sandbox::messages::Quit {}));

        while (helper.get().request (sandbox::messages::Hello { sandbox::protocolVersion }, phazite::test::hangTimeout).has_value())
        {
        }

        CHECK_FALSE (helper.get().isRunning());
    }
}

// Phazite's side of a helper, for the case after this one, which runs it in a process of its own: a helper started, a
// plug-in opened in it (its channel's shared memory made), and the helper's message thread stopped for good (the hang
// stand-in's Stall), so that the pipe's loss can't quit it; then its process's ID and its channel's name written out,
// and nothing more until it is ended. Nothing in any other run.
TEST_CASE ("Phazite's side of a helper in a process of its own (for the case after it)")
{
    if (juce::SystemStats::getEnvironmentVariable (sideVariable, {}).isEmpty())
        return;

    TestHelper helper;
    auto hanging = helper.open (Kind::hang);
    hanging->setParameter (indexOf (*hanging, "31"), 1.0f);

    // Stalled once a request goes unanswered (the Stall is set before the helper's message thread takes it).
    while (hanging->getState (500).has_value())
        hanging->setParameter (indexOf (*hanging, "31"), 1.0f);

    std::printf ("%s %lld %s\n", sideLine, (long long) helper.get().getProcessID(), hanging->getChannel().getName().c_str());
    std::fflush (stdout);

    for (;;)
        juce::Thread::sleep (1000);
}

TEST_CASE ("Phazite's side ended by force leaves neither a helper nor its shared memory behind, whatever the helper does")
{
    // The audit of 2026-11-13: a helper quit only through its message thread as the pipe went, so one that a plug-in kept
    // outlived a Phazite that crashed, and POSIX shared memory was unlinked only by Phazite as it closed.
    juce::ChildProcess side;
    {
        const EnvironmentVariable variable (sideVariable, "1");
        const auto program = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName();
        REQUIRE (side.start (juce::StringArray { program, "--test-case=Phazite's side of a helper in a process of its own*" },
                             juce::ChildProcess::wantStdOut));
    }

    const juce::ScopeGuard endedAnyway { [&side] { side.kill(); } }; // however the case ends

    // Its line, read a byte at a time (a read of more waits for all of it), within a hang's limit: past that, the side is ended,
    // which ends the read.
    juce::String line;
    std::atomic<bool> read { false };
    std::atomic<bool> timedOut { false };
    JoinedThread minute (read,
                         [&]
                         {
                             const auto until = juce::Time::getMillisecondCounterHiRes() + phazite::test::hangTimeout;

                             while (! read && juce::Time::getMillisecondCounterHiRes() < until)
                                 juce::Thread::sleep (20);

                             if (! read)
                             {
                                 timedOut = true;
                                 side.kill();
                             }
                         });

    for (char byte = 0; side.readProcessOutput (&byte, 1) > 0;)
    {
        if (byte != '\n')
            line += juce::String::charToString ((juce::juce_wchar) (unsigned char) byte);
        else if (line.startsWith (sideLine))
            break;
        else
            line.clear();
    }

    minute.join();
    REQUIRE_MESSAGE (! timedOut, "Phazite's side wrote no line within a minute");
    const auto words = juce::StringArray::fromTokens (line.trim(), " ", "");
    REQUIRE_MESSAGE (words.size() == 3, "Phazite's side wrote: " << line);
    const auto helperID = words[1].getLargeIntValue();
    const auto channelName = words[2].toStdString();
    REQUIRE (helperID > 0);
    REQUIRE (isProcessRunning (helperID));

    // Ended by force, as a crash ends it: its helper goes with it, and nothing is left of its channel.
    REQUIRE (side.kill());
    const auto gone = waitFor ([helperID] { return ! isProcessRunning (helperID); });
    CHECK (gone);

    // Once Phazite's side has gone too: ended by force, it keeps the memory until Windows has taken its process apart, which
    // the helper's end can come before (under MSVC's AddressSanitizer it did, the nightly run of 2026-11-15).
    CHECK (waitFor ([&channelName] { return sandbox::SharedMemory::open (channelName, 64) == nullptr; }));

    if (! gone)
        endProcess (helperID);
}

TEST_CASE ("Why a plug-in didn't open, in its own words, ends as a sentence, so that Phazite's own sentence after it reads right")
{
    using phazite::sandbox::keepSentence;
    CHECK (keepSentence ("Couldn't create the plug-in") == "Couldn't create the plug-in.");
    CHECK (keepSentence ("Not found (code 3)  ") == "Not found (code 3).");
    CHECK (keepSentence ("It needs its licence.") == "It needs its licence.");
    CHECK (keepSentence ("Is it installed?") == "Is it installed?");
    CHECK (keepSentence ("It said \"no.\"") == "It said \"no.\"");
    CHECK (keepSentence ("(It said no!)") == "(It said no!)");
    CHECK (keepSentence ("") == "");
}
