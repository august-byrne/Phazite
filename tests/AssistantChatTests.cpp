// SPDX-License-Identifier: AGPL-3.0-or-later
// The AI Assistant's conversation (services/AssistantChat.h) with a model's server of the tests' own (ChatServer.h): an
// answer shown as it is written, whole however long showing it takes and in few steps however many its pieces, with all that
// was said before sent again; the tools it calls run on a branch of its own, one for the whole conversation, a version saved in
// the model's name as its answer ends, and what each gave, or why it failed, sent back; Stop, in the panel and in the transport
// bar, at every stage, and by itself as the provider, its address or its key changes, or as less is to leave this computer; a
// failure and Try Again; a declined message forgotten; a model that goes in circles ended; and another project, a new
// conversation and Phazite's close in the middle of an answer.
#include "ChatServer.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/internal/Undo.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/scripting/AssistantEdits.h"
#include "model/versions/VersionsModel.h"
#include "services/AssistantChat.h"
#include "services/ChatSetup.h"
#include "services/SecretStore.h"
#include "services/Settings.h"

#include <PhaziteText/model-scripting.h>
#include <PhaziteText/services.h>
#include <algorithm>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
using namespace phazite::test;
using namespace std::string_view_literals;
using phazite::AssistantChat;
using phazite::ChatProvider;
using phazite::CommandValue;
using Entry = phazite::AssistantChat::Entry;
using Kind = phazite::AssistantChat::Entry::Kind;
using State = phazite::AssistantChat::Entry::State;
namespace words = ::phazite::text::services::assistant;

// Answers in the order they are given, the last one for every request after it.
class Script
{
public:
    explicit Script (std::vector<ChatServer::Answer> given)
        : answers (given.begin(), given.end())
    {
    }

    ChatServer::Answer next()
    {
        const std::lock_guard held (lock);
        auto answer = answers.front();

        if (answers.size() > 1)
            answers.pop_front();

        return answer;
    }

private:
    std::mutex lock;
    std::deque<ChatServer::Answer> answers;
};

// A saved song and a conversation about it with a model named "qwen3:8b" on this computer, whose server answers as the
// script says.
struct ChatSong
{
    explicit ChatSong (std::vector<ChatServer::Answer> answers, ChatProvider provider = ChatProvider::ollama)
        : script (std::move (answers)),
          models (
              provider == ChatProvider::ollama
                  ? makeOllamaModels ({ "qwen3:8b" })
                  : ChatServer::Answer { .pieces = { "{\"data\":[{\"id\":\"claude-opus-5-5\",\"display_name\":\"Claude Opus 5.5\"}]}" } }),
          server ([this] (const ChatServer::Request& request) { return request.method == "GET" ? models : script.next(); })
    {
        setup.setAddressForTests (provider, server.getAddress());
        setup.setProvider (provider);

        if (phazite::getFacts (provider).needsKey)
            REQUIRE (setup.setKey ("test-key").isEmpty());

        REQUIRE (dispatchMessagesUntil ([this] { return setup.isReady(); }));
        chat = std::make_unique<AssistantChat> (setup, s.commands, s.context);
    }

    const std::vector<Entry>& getEntries() const { return chat->getEntries(); }

    void waitForEnd()
    {
        REQUIRE (dispatchMessagesUntil ([this] { return ! chat->isRunning(); }));
    }

    void say (const juce::String& message)
    {
        REQUIRE (chat->send (message));
        waitForEnd();
    }

    // What the model was sent, after the list of models.
    std::vector<CommandValue> getAsked() const
    {
        std::vector<CommandValue> asked;

        for (const auto& request : server.getRequests())
            if (request.method == "POST")
                asked.push_back (request.readBody());

        return asked;
    }

    juce::StringArray getTrackNames()
    {
        juce::StringArray names;
        const auto& song = *phazite::findSong (s.context);

        for (const auto track : phazite::getTrackIDs (song))
            names.add (phazite::getTrackName (song, track));

        return names;
    }

    TestSong s;
    phazite::Settings settings;
    phazite::ChatSetup setup { settings, std::make_unique<phazite::MemorySecretStore>() };
    Script script;
    const ChatServer::Answer models;
    ChatServer server;
    std::unique_ptr<AssistantChat> chat;
};

CommandValue named (const juce::String& name)
{
    return makeRecordOf ({ { "name", name } });
}

CommandValue messageOf (const CommandValue& request, int index)
{
    const auto* messages = request.find ("messages");
    REQUIRE (messages != nullptr);
    return (*messages)[index < 0 ? messages->size() + index : index];
}

juce::String textOf (const CommandValue& value, const juce::String& name)
{
    const auto* found = value.find (name);
    return found != nullptr ? found->asText().value_or (juce::String()) : juce::String();
}

// Hears what the chat tells, and does as the test says each time.
struct Watcher final : public AssistantChat::Listener
{
    explicit Watcher (AssistantChat& c, std::function<void()> f = {})
        : chat (c),
          then (std::move (f))
    {
        chat.addListener (this);
    }

    ~Watcher() override { chat.removeListener (this); }

    void assistantChatChanged (int) override
    {
        ++count;

        if (then != nullptr)
            then();
    }

    AssistantChat& chat;
    std::function<void()> then;
    int count = 0;
};

std::vector<Kind> kindsOf (const std::vector<Entry>& entries)
{
    std::vector<Kind> kinds;

    for (const auto& entry : entries)
        kinds.push_back (entry.kind);

    return kinds;
}
} // namespace

TEST_CASE ("An answer shows as it is written, and the next message goes with all that was said before it")
{
    auto first = makeOllamaAnswer ({ "\n", "It has ", "one track." }, {}, false);
    first.holds = true;
    ChatSong song ({ first, makeOllamaAnswer ({ "In C." }) });
    auto& chat = *song.chat;

    CHECK_FALSE (chat.send ("  \n "));
    REQUIRE (chat.send (" What is in it? "));
    CHECK (chat.isRunning());
    CHECK_FALSE (chat.send ("And now?")); // one at a time
    REQUIRE (dispatchMessagesUntil ([&song] { return song.getEntries().size() == 2 && song.getEntries()[1].text == "It has one track."; }));
    CHECK (song.getEntries()[0].kind == Kind::user);
    CHECK (song.getEntries()[0].text == "What is in it?");
    CHECK (song.getEntries()[1].kind == Kind::model);
    CHECK (song.getEntries()[1].state == State::running);

    // Its server goes before the answer is whole: what came stays to be read, but isn't taken for the answer.
    song.server.release();
    song.waitForEnd();
    REQUIRE (song.getEntries().size() == 3);
    CHECK (song.getEntries()[1].state == State::done);
    CHECK (song.getEntries()[2].kind == Kind::problem);
    CHECK (song.getEntries()[2].text == juce::String (words::brokenOff));

    // The message without an answer and the next are one, and then each answer goes before the message after it.
    song.say ("What key?");
    CHECK (song.getEntries().back().text == "In C.");
    song.say ("Thanks");
    const auto asked = song.getAsked();
    REQUIRE (asked.size() == 3);
    CHECK (textOf (messageOf (asked[0], 0), "role") == "system");
    CHECK (textOf (messageOf (asked[0], 0), "content").contains (juce::String (words::instructions)));
    CHECK (messageOf (asked[1], -1) == makeRecordOf ({ { "role", "user" }, { "content", "What is in it?\n\nWhat key?" } }));
    CHECK (asked[2].find ("messages")->size() == 4);
    CHECK (textOf (messageOf (asked[2], 2), "content") == "In C.");
    CHECK (textOf (messageOf (asked[2], 3), "content") == "Thanks");

    // Talk alone makes no branch.
    CHECK (phazite::getBranches (song.s.context).size() == 1);
}

TEST_CASE ("What comes of an answer while the window is still at showing what came before it is shown after, to its end")
{
    auto answer = makeOllamaAnswer ({ "One" }, {}, false);
    answer.holds = true;
    answer.rest = makeOllamaAnswer ({ ", two", ", three" }).pieces;
    ChatSong song ({ answer });
    bool waited = false;
    const Watcher slow (*song.chat,
                        [&]
                        {
                            if (song.getEntries().back().kind != Kind::model || std::exchange (waited, true))
                                return;

                            // The message thread is at this until all the rest has come.
                            song.server.release();
                            const auto start = juce::Time::getMillisecondCounter();

                            while (! song.chat->isAnswerIn() && juce::Time::getMillisecondCounter() - start < (juce::uint32) hangTimeout)
                                juce::Thread::sleep (1);
                        });
    song.say ("Count");
    CHECK (waited);
    REQUIRE (kindsOf (song.getEntries()) == std::vector { Kind::user, Kind::model });
    CHECK (song.getEntries()[1].text == "One, two, three");
    CHECK (song.getEntries()[1].state == State::done);
}

TEST_CASE ("An answer in many pieces is shown in a few steps, as the panel lays out all of it at each")
{
    juce::StringArray pieces;

    for (int i = 0; i < 1000; ++i)
        pieces.add (juce::String (i) + " ");

    ChatSong song ({ makeOllamaAnswer (pieces) });
    const Watcher watcher (*song.chat);
    const auto start = juce::Time::getMillisecondCounterHiRes();
    song.say ("Count");
    const auto took = juce::Time::getMillisecondCounterHiRes() - start;
    CHECK (song.getEntries().back().text == pieces.joinIntoString ({}));
    INFO (took);
    CHECK (watcher.count <= took / AssistantChat::textInterval + 10); // the message, what is asked and the end beside the steps
}

TEST_CASE ("What the model changes lands on a branch of its own, saved as a version in its name as its answer ends")
{
    ChatSong song ({ makeOllamaAnswer ({ "On it." }, { { "track_insert", named ("Bass") }, { "track_insert", named ("Pads") } }),
                     makeOllamaAnswer ({ "Two tracks added." }), makeOllamaAnswer ({}, { { "track_insert", named ("Lead") } }),
                     makeOllamaAnswer ({ "One more." }) });
    const auto mine = phazite::getCurrentBranch (song.s.context)->id;
    song.say ("Add a bass and pads");

    CHECK (kindsOf (song.getEntries()) == std::vector { Kind::user, Kind::model, Kind::step, Kind::step, Kind::model });
    CHECK (song.getEntries()[2].text == "Insert Track");
    CHECK (song.getEntries()[2].state == State::done);
    CHECK (song.getTrackNames().contains ("Bass"));
    CHECK (song.getTrackNames().contains ("Pads"));

    const auto branch = *phazite::getCurrentBranch (song.s.context);
    CHECK (branch.id != mine);
    CHECK (branch.name.startsWith ("qwen3:8b "));

    // Its results went back with its next request, each in its place, under its tool's name.
    const auto asked = song.getAsked();
    REQUIRE (asked.size() == 2);
    REQUIRE (asked[1].find ("messages")->size() == 5);
    CHECK (textOf (messageOf (asked[1], 3), "tool_name") == "track_insert");
    CHECK (textOf (messageOf (asked[1], 3), "content").contains ("\"track\":"));

    const auto findMade = [&song, &branch]
    {
        const auto versions = phazite::getVersions (song.s.context);
        return (int) std::count_if (versions.begin(), versions.end(), [&branch] (const phazite::VersionInfo& version)
                                    { return version.branch == branch.id && version.madeBy == "qwen3:8b"; });
    };
    REQUIRE (dispatchMessagesUntil ([&findMade] { return findMade() == 1; }));

    // The next message goes on there.
    song.say ("And a lead");
    CHECK (phazite::getCurrentBranch (song.s.context)->id == branch.id);
    CHECK (song.getTrackNames().contains ("Lead"));
    REQUIRE (dispatchMessagesUntil ([&findMade] { return findMade() == 2; }));
    REQUIRE (waitForVersionHistory (song.s.context));
}

TEST_CASE ("A model's changes stay on one branch as its name comes with its provider's list")
{
    const std::vector<TestCall> bass { { "track_insert", named ("Bass") } }, pads { { "track_insert", named ("Pads") } };
    ChatSong song ({ makeClaudeAnswer ({}, bass, "tool_use"), makeClaudeAnswer ("Done."), makeClaudeAnswer ({}, pads, "tool_use"),
                     makeClaudeAnswer ("Done.") },
                   ChatProvider::claude);

    // As Phazite opens, the model chosen is known by its ID alone until the list comes.
    song.setup.setAddressForTests (ChatProvider::claude, song.server.getAddress());
    REQUIRE (song.setup.getModelName() == "claude-opus-5-5");
    song.say ("Add a bass");
    const auto branch = *phazite::getCurrentBranch (song.s.context);
    CHECK (branch.name.startsWith ("claude-opus-5-5 "));

    REQUIRE (dispatchMessagesUntil ([&song] { return song.setup.getModelName() == "Claude Opus 5.5"; }));
    song.say ("And pads");
    CHECK (song.getTrackNames().contains ("Pads"));
    CHECK (phazite::getCurrentBranch (song.s.context)->id == branch.id);
    CHECK (phazite::getBranches (song.s.context).size() == 2);
    REQUIRE (waitForVersionHistory (song.s.context));
}

TEST_CASE ("A call that can't run says why, to the user and to the model, and the others run")
{
    ChatSong song ({ makeOllamaAnswer ({}, { { "disk\nformat", CommandValue::makeRecord() },
                                             { "track_rename", named ("No track given") },
                                             { "song_describe", CommandValue::makeRecord() } }),
                     makeOllamaAnswer ({ "Sorry." }) });
    song.say ("Try");

    const auto& entries = song.getEntries();
    REQUIRE (kindsOf (entries) == std::vector { Kind::user, Kind::step, Kind::step, Kind::step, Kind::model });
    CHECK (entries[1].state == State::failed);
    CHECK (entries[1].text == "disk format"); // on one line, as any server's words
    CHECK (entries[1].detail == juce::String (words::unknownTool ("disk format"sv)));
    CHECK (entries[2].text == "Rename Track");
    CHECK (entries[2].state == State::failed);
    CHECK (entries[2].detail.isNotEmpty());
    CHECK (entries[3].state == State::done);

    const auto last = song.getAsked().back();
    const auto told = [&last] (int fromEnd) { return textOf (messageOf (last, fromEnd), "content"); };
    CHECK (told (-3).contains (juce::String (words::unknownTool ("disk format"sv))));
    CHECK (told (-2).contains (entries[2].detail.replace ("\"", "\\\"")));
    CHECK (told (-1).contains ("tracks"));
    CHECK (phazite::getBranches (song.s.context).size() == 1);
}

TEST_CASE ("While Phazite closes, no tool of the model's runs")
{
    ChatSong song ({ makeOllamaAnswer ({}, { { "track_insert", named ("Late") } }), makeOllamaAnswer ({ "Oh." }) });
    song.chat->whyNoCalls = [] { return juce::String ("Closing."); };
    song.say ("Add a track");
    CHECK (song.getEntries()[1].detail == "Closing.");
    CHECK_FALSE (song.getTrackNames().contains ("Late"));
}

TEST_CASE ("Stop ends an answer at once, keeps what was said, and the next message goes on")
{
    auto held = makeOllamaAnswer ({ "First I" }, {}, false);
    held.holds = true;
    ChatSong song ({ held, makeOllamaAnswer ({ "Fine." }) });
    REQUIRE (song.chat->send ("Tell me"));
    REQUIRE (dispatchMessagesUntil ([&song] { return song.getEntries().size() == 2; }));
    song.chat->stop();
    CHECK_FALSE (song.chat->isRunning());
    REQUIRE (kindsOf (song.getEntries()) == std::vector { Kind::user, Kind::model, Kind::note });
    CHECK (song.getEntries()[1].state == State::done);
    CHECK (song.getEntries()[2].text == juce::String (words::stopped));
    CHECK_FALSE (song.chat->canTryAgain());
    REQUIRE (dispatchMessagesUntil ([&song] { return song.server.countGone() == 1; }));

    song.say ("Shorter");
    const auto last = song.getAsked().back();
    CHECK (textOf (messageOf (last, 2), "content") == "First I");
    CHECK (textOf (messageOf (last, 3), "content") == "Shorter");
    CHECK (song.getEntries().back().text == "Fine.");
}

TEST_CASE ("The transport bar's Stop ends the answer and its calls, each of which the model is told of")
{
    ChatSong song ({ makeOllamaAnswer ({}, { { "track_insert", named ("Bass") } }), makeOllamaAnswer ({ "There." }),
                     makeOllamaAnswer ({}, { { "track_insert", named ("Pads") }, { "track_insert", named ("Strings") } }),
                     makeOllamaAnswer ({ "Fine." }) });
    song.say ("Add a bass");
    REQUIRE (song.getTrackNames().contains ("Bass"));

    {
        // The user drags something meanwhile, which the first call waits for.
        phazite::Gesture drag (*phazite::findSong (song.s.context), "Drag");
        REQUIRE (song.chat->send ("Add two"));
        REQUIRE (dispatchMessagesUntil ([&song] { return phazite::getAssistantEditing (song.s.context).has_value(); }));
        CHECK (song.getEntries().back().kind == Kind::step);
        REQUIRE (phazite::stopAssistantEditing (song.s.context));
        REQUIRE (dispatchMessagesUntil ([&song] { return ! song.chat->isRunning(); }));
    }

    CHECK (song.getEntries().back().text == juce::String (words::stopped));
    CHECK_FALSE (song.getTrackNames().contains ("Pads"));
    CHECK_FALSE (song.getTrackNames().contains ("Strings"));

    // The user's next message lets it go on, with a result for each call it made.
    song.say ("Go on");
    CHECK (song.getEntries().back().text == "Fine.");
    const auto last = song.getAsked().back();

    CHECK (textOf (messageOf (last, -3), "role") == "tool");
    CHECK (textOf (messageOf (last, -3), "content").contains (juce::String (::phazite::text::model::scripting::assistant::stoppedHere)));
    CHECK (textOf (messageOf (last, -2), "role") == "tool");
    CHECK (textOf (messageOf (last, -2), "content").contains (juce::String (words::stoppedCall)));

    REQUIRE (waitForVersionHistory (song.s.context));
}

TEST_CASE ("An answer ends as the user turns the AI Assistant off, chooses another provider, or removes or replaces its key; another "
           "model answers from the next message on")
{
    auto answer = makeClaudeAnswer ("Well");
    answer.holds = true;
    answer.rest.assign (answer.pieces.begin() + 2, answer.pieces.end());
    answer.pieces.resize (2);
    ChatSong song ({ answer }, ChatProvider::claude);
    auto& setup = song.setup;
    const auto begin = [&]
    {
        setup.setProvider (ChatProvider::claude);
        REQUIRE (setup.setKey ("test-key").isEmpty());
        REQUIRE (
            dispatchMessagesUntil ([&setup] { return setup.isReady() && setup.getModelsState() == phazite::ChatSetup::Models::listed; }));
        REQUIRE (song.chat->send ("Hello"));
        REQUIRE (dispatchMessagesUntil ([&song] { return song.getEntries().back().kind == Kind::model; }));
    };

    // The last as the settings' own Reset does it.
    const std::vector<std::function<void()>> ways { [&setup] { setup.setProvider (ChatProvider::none); },
                                                    [&setup] { setup.setProvider (ChatProvider::other); }, // which has no address yet
                                                    [&setup] { setup.setKey ({}); }, [&setup] { setup.setKey ("another-key"); }, [&song]
                                                    { song.settings.set (phazite::Settings::assistantProvider, juce::String ("none")); } };

    for (int i = 0; i < (int) ways.size(); ++i)
    {
        INFO (i);
        begin();
        ways[(size_t) i]();
        CHECK_FALSE (song.chat->isRunning());
        CHECK (song.getEntries().back().text == juce::String (words::stopped));
        REQUIRE (dispatchMessagesUntil ([&song, i] { return song.server.countGone() == i + 1; }));
    }

    begin();
    setup.setModel ("claude-haiku-5-5");
    CHECK (song.chat->isRunning());
    song.server.release();
    song.waitForEnd();
    CHECK (song.getEntries().back().text == "Well");
    CHECK (textOf (song.getAsked().back(), "model") == "claude-opus-5-5");
    song.server.release();
    song.say ("And?");
    CHECK (textOf (song.getAsked().back(), "model") == "claude-haiku-5-5");
}

TEST_CASE ("An answer ends as its server's address changes, and as a model on this computer is chosen in place of one that isn't")
{
    const auto isAnswering = [] (const ChatSong& song) { return song.getEntries().back().kind == Kind::model; };

    {
        auto answer = makeOllamaAnswer ({ "Well" });
        answer.holds = true;
        answer.rest.assign (answer.pieces.begin() + 1, answer.pieces.end());
        answer.pieces.resize (1);
        ChatSong song ({ answer });
        const auto begin = [&] (const juce::String& model)
        {
            song.setup.setModel (model);
            REQUIRE (song.chat->send ("Hello"));
            REQUIRE (dispatchMessagesUntil ([&] { return isAnswering (song); }));
        };

        begin ("big:cloud");
        song.setup.setModel ("small:cloud"); // as far away: from the next message on
        CHECK (song.chat->isRunning());
        song.setup.setModel ("qwen3:8b"); // from which nothing leaves, as the settings say now
        CHECK_FALSE (song.chat->isRunning());
        CHECK (song.getEntries().back().text == juce::String (words::stopped));
        REQUIRE (dispatchMessagesUntil ([&song] { return song.server.countGone() == 1; }));

        begin ("qwen3:8b");
        song.setup.setModel ("big:cloud"); // less leaves than they say
        CHECK (song.chat->isRunning());
        song.server.release();
        song.waitForEnd();
        CHECK (song.getEntries().back().text == "Well");
    }

    // A server without a key, whose own change would end it too.
    ChatSong song ({ { .pieces = { "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"Well\"}}]}\n\n" }, .holds = true } },
                   ChatProvider::other);
    CHECK_FALSE (song.setup.hasKey());
    REQUIRE (song.chat->send ("Hello"));
    REQUIRE (dispatchMessagesUntil ([&] { return isAnswering (song); }));
    song.setup.setAddressForTests (ChatProvider::other, song.server.getAddress() + "/elsewhere");
    CHECK_FALSE (song.chat->isRunning());
    CHECK (song.getEntries().back().text == juce::String (words::stopped));
    REQUIRE (dispatchMessagesUntil ([&song] { return song.server.countGone() == 1; }));
}

TEST_CASE ("An answer that didn't come says why and can be asked for again, the message sent once")
{
    ChatSong song (
        { ChatServer::Answer { .status = 500, .pieces = { "{\"error\":\"not enough memory\"}" } }, makeOllamaAnswer ({ "Here." }) });
    song.say ("Hello");
    REQUIRE (kindsOf (song.getEntries()) == std::vector { Kind::user, Kind::problem });
    CHECK (song.getEntries()[1].text == juce::String (words::refusedSaying ("Ollama"sv, "not enough memory"sv)));
    REQUIRE (song.chat->canTryAgain());
    song.chat->tryAgain();
    CHECK_FALSE (song.chat->canTryAgain());
    song.waitForEnd();
    CHECK (song.getEntries().back().text == "Here.");
    CHECK (song.getAsked()[0] == song.getAsked()[1]);
    CHECK_FALSE (song.chat->canTryAgain());

    // An empty answer is none.
    ChatSong empty ({ makeOllamaAnswer ({ " " }) });
    empty.say ("Hello");
    CHECK (empty.getEntries().back().text == juce::String (words::emptyAnswer));
    CHECK (empty.chat->canTryAgain());
}

TEST_CASE ("A message its provider declines is forgotten, so that the conversation can go on")
{
    ChatSong song ({ makeClaudeAnswer ("Hi."), makeClaudeAnswer ("I", {}, "refusal"), makeClaudeAnswer ("Sure.") }, ChatProvider::claude);
    song.say ("Hello");
    song.say ("Something it won't do");
    CHECK (song.getEntries().back().text == juce::String (words::declined ("Claude"sv)));
    CHECK_FALSE (song.chat->canTryAgain());
    song.say ("Then a bass line");

    const auto last = song.getAsked().back();
    REQUIRE (last.find ("messages")->size() == 3);
    CHECK (*messageOf (last, 1).find ("content") == makeListOf ({ makeRecordOf ({ { "type", "text" }, { "text", "Hi." } }) }));
    CHECK (textOf ((*messageOf (last, 2).find ("content"))[0], "text") == "Then a bass line");

    // A provider's own model has every tool; one on this computer the small set.
    ChatSong local ({ makeOllamaAnswer ({ "Hi." }) });
    local.say ("Hello");
    CHECK (last.find ("tools")->size() > local.getAsked().back().find ("tools")->size());
    CHECK (local.getAsked().back().find ("tools")->size() >= 20);

    // The key goes in its header alone.
    for (const auto& request : song.server.getRequests())
    {
        CHECK (request.getHeader ("x-api-key") == "test-key");
        CHECK (request.body.find ("test-key") == std::string::npos);
        CHECK_FALSE (request.path.contains ("test-key"));
    }
}

TEST_CASE ("A model that goes in circles is ended")
{
    ChatSong song ({ makeOllamaAnswer ({}, { { "song_describe", CommandValue::makeRecord() } }) });
    song.say ("Look at it");
    CHECK ((int) song.getAsked().size() == AssistantChat::maxRequests);
    CHECK (song.getEntries().back().kind == Kind::note);
    CHECK (song.getEntries().back().text == juce::String (words::tooManyRequests (AssistantChat::maxRequests)));
}

TEST_CASE ("A new conversation, another project and Phazite's close each end the answer under way and forget what was said")
{
    auto held = makeOllamaAnswer ({ "Well" }, {}, false);
    held.holds = true;
    ChatSong song ({ held, held, held, makeOllamaAnswer ({ "Fresh." }) });
    const auto begin = [&song]
    {
        const auto before = song.server.countRequests();
        REQUIRE (song.chat->send ("Hello"));
        REQUIRE (dispatchMessagesUntil ([&song] { return ! song.getEntries().empty() && song.getEntries().back().kind == Kind::model; }));
        CHECK (song.server.countRequests() == before + 1);
    };

    begin();
    song.chat->startNew();
    CHECK (song.getEntries().empty());
    CHECK_FALSE (song.chat->isRunning());

    begin();
    auto& own = song.s.getProject().getSong();
    phazite::setSong (song.s.context, nullptr);
    dispatchPendingMessages();
    CHECK (song.getEntries().empty());
    CHECK_FALSE (song.chat->isRunning());
    CHECK_FALSE (song.chat->send ("Anyone?")); // no project to talk about
    phazite::setSong (song.s.context, &own);
    dispatchPendingMessages();

    begin();
    song.chat = nullptr; // hangs where it waits for the server
    dispatchPendingMessages();

    song.chat = std::make_unique<AssistantChat> (song.setup, song.s.commands, song.s.context);
    song.say ("Hello again");
    CHECK (song.getAsked().back().find ("messages")->size() == 2);
    CHECK (song.getEntries().back().text == "Fresh.");
}

TEST_CASE ("Nothing is sent without a model")
{
    ChatSong song ({ makeOllamaAnswer ({ "Hi." }) });
    song.setup.setProvider (ChatProvider::none);
    const auto before = song.server.countRequests();
    CHECK_FALSE (song.chat->send ("Hello"));
    CHECK (song.getEntries().empty());
    CHECK (song.server.countRequests() == before);
}
