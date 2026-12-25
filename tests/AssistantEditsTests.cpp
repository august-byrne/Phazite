// SPDX-License-Identifier: AGPL-3.0-or-later
// An AI client's edits through AI Control (model/scripting/AssistantEdits.h; docs/design/ai.md): a fake MCP client over a
// real socket adds a track, which lands on a branch of the client's own while the user's branch keeps its song; each change
// one undo step named for its command, mute none; Stop saving a version with who made it; the refusals (another session, the
// user gone to another branch, a project never saved, a version open) and a change that waits for the user's drag to end;
// calls in order while the branch is made, and a read behind a change the registry has; the user's edits during the first
// save kept on their branch; Stop and a session's end (AI Control turned off, its tools changed) waiting for a running change,
// while starting, and saving once the user is back on the AI's branch; another project, a close begun, the limits; Stop
// holding every app until Continue; an app that connects again or goes quiet; playing without a branch; ai.undo; the
// Assistant panel's own model; madeBy in a version's record; and the tool lists' golden files.
#include "AppScreen.h"
#include "GoldenFiles.h"
#include "HttpTestClient.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/drums/DrumSampler.h"
#include "model/arrangement/internal/AudioWork.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Utf8.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/DrumKit.h"
#include "model/mixer/internal/Mixer.h"
#include "model/presets/PresetModel.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/scripting/AssistantEdits.h"
#include "model/scripting/internal/AssistantEdits.h"
#include "model/transport/internal/Playhead.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"
#include "model/versions/internal/VersionStore.h"
#include "services/AiControl.h"
#include "services/AiTools.h"
#include "services/Settings.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-scripting.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace
{
using namespace phazite::test;
using phazite::CommandResult;
using phazite::CommandValue;
namespace words = ::phazite::text::model::scripting::assistant;

const phazite::AssistantClient lmStudio { "0123456789abcdef0123456789abcdef", "LM Studio", "0.3.31" };
const phazite::AssistantClient otherClient { "fedcba9876543210fedcba9876543210", "Other Client", "2.0" };

// A call's answer, once it comes.
using Answer = std::shared_ptr<std::optional<CommandResult>>;

Answer ask (phazite::ProjectContext& context, phazite::CommandRegistry& registry, const phazite::AssistantClient& client,
            const juce::String& commandID, const CommandValue& arguments = {})
{
    auto answer = std::make_shared<std::optional<CommandResult>>();
    phazite::runForAssistant (context, registry, client, commandID, arguments,
                              [answer] (CommandResult result) { *answer = std::move (result); });
    return answer;
}

Answer ask (TestSong& s, const phazite::AssistantClient& client, const juce::String& commandID, const CommandValue& arguments = {})
{
    return ask (s.context, s.commands, client, commandID, arguments);
}

CommandResult answered (const Answer& answer)
{
    REQUIRE (dispatchMessagesUntil ([&answer] { return answer->has_value(); }));
    return **answer;
}

CommandResult call (TestSong& s, const phazite::AssistantClient& client, const juce::String& commandID, const CommandValue& arguments = {})
{
    return answered (ask (s, client, commandID, arguments));
}

CommandValue named (const juce::String& name)
{
    auto value = CommandValue::makeRecord();
    value.set ("name", name);
    return value;
}

// A track's ID as an insert gave it back.
CommandValue madeTrack (const CommandResult& result)
{
    REQUIRE (result.ok);
    const auto* track = result.value.find ("track");
    REQUIRE (track != nullptr);
    return *track;
}

CommandValue renamed (const CommandValue& track, const juce::String& name)
{
    auto value = CommandValue::makeRecord();
    value.set ("track", track);
    value.set ("name", name);
    return value;
}

CommandValue muted (const CommandValue& track)
{
    auto tracks = CommandValue::makeList();
    tracks.add (track);
    auto value = CommandValue::makeRecord();
    value.set ("tracks", tracks);
    value.set ("muted", true);
    return value;
}

// A drum kit of the user's own among their presets, by the name preset.load takes, with a sound beside it that loading it copies
// into the project in the background: Phazite's own kits have none to copy.
juce::String writeOwnKit (const TestSong& s)
{
    const juce::String name = "Own Kit";
    TestSong other;
    const auto drums = other.setInstrument (other.firstTrack, phazite::devices::DrumSampler::typeID);
    const auto sound = writeSound (other.getSoundsFolder().getChildFile ("Boom.wav"), 2.0);
    REQUIRE (phazite::makeDeviceHandle (*phazite::findSong (other.context), drums).setPadSound (0, sound));
    waitForAudioWork (other.context);
    const auto folder = s.getPresetsFolder().getChildFile (phazite::getPresetFolderName (other.context, drums));
    REQUIRE (phazite::saveDevicePreset (other.context, drums, folder.getChildFile (name + phazite::presetExtension)));
    return name;
}

// Holds the reads of a song's audio work, those of a preset's sounds, until the gate it gives is set open.
std::shared_ptr<std::atomic<bool>> holdReads (const TestSong& s)
{
    auto open = std::make_shared<std::atomic<bool>> (false);
    phazite::getAudioWork (s.context).setOnReadStep (
        [open] (int, const phazite::BackgroundJobs::ShouldStop& shouldStop)
        {
            while (! *open && ! shouldStop())
                juce::Thread::sleep (1);
        });
    return open;
}

juce::StringArray getTrackNames (const phazite::ProjectContext& context)
{
    juce::StringArray names;
    const auto& song = *phazite::findSong (context);

    for (const auto track : phazite::getTrackIDs (song))
        names.add (phazite::getTrackName (song, track));

    return names;
}

juce::String getCurrentBranchName (const phazite::ProjectContext& context)
{
    const auto current = phazite::getCurrentBranch (context);
    return current.has_value() ? current->name : juce::String();
}

juce::String getLastStep (const phazite::Song& song, int back = 0)
{
    const auto done = phazite::getHistorySteps (song).done;
    return done[done.size() - 1 - back];
}

// A branch's last version.
std::optional<phazite::VersionInfo> findHead (const phazite::ProjectContext& context, const juce::String& branchID)
{
    for (const auto& branch : phazite::getBranches (context))
        if (branch.id == branchID)
            for (const auto& version : phazite::getVersions (context))
                if (version.id == branch.head)
                    return version;

    return std::nullopt;
}

// Waits until the branch's last version is one an AI made: what Stop and a session's end save.
phazite::VersionInfo waitForMadeBy (phazite::ProjectContext& context, const juce::String& branchID)
{
    REQUIRE (dispatchMessagesUntil (
        [&]
        {
            const auto head = findHead (context, branchID);
            return head.has_value() && head->madeBy.isNotEmpty();
        }));
    REQUIRE (waitForVersionHistory (context));
    return *findHead (context, branchID);
}

bool switchTo (TestSong& s, const juce::String& branchID)
{
    return finished (s.context, [&] { return phazite::switchBranch (s.context, branchID, s.save); });
}

void keepVersion (phazite::ProjectContext& context, const juce::String& name)
{
    REQUIRE (waitForVersionHistory (context));
    phazite::setVersionDraft (context, name, {});
    std::optional<juce::Result> result;
    REQUIRE (phazite::saveVersion (context, [&result] (juce::Result r) { result = r; }));
    REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }));
    REQUIRE (result->wasOk());
    REQUIRE (waitForVersionHistory (context));
}

// "<client> <time of day>", as an AI's branch is named: "LM Studio 14:32".
bool isNamedForClientAndTime (const juce::String& branchName, const juce::String& client)
{
    const auto time = branchName.fromLastOccurrenceOf (" ", false, false);
    return branchName == client + " " + time && time.length() == 5 && time[2] == ':'
           && time.removeCharacters (":").containsOnly ("0123456789");
}

// A client of the protocol on a thread of its own, which runs its steps while the test's thread runs the message loop.
class ClientThread
{
public:
    explicit ClientThread (std::function<void()> steps)
        : thread (
              [this, s = std::move (steps)]
              {
                  s();
                  done = true;
              })
    {
    }

    ~ClientThread() { thread.join(); }

    bool finishes()
    {
        return dispatchMessagesUntil ([this] { return done.load(); });
    }

private:
    std::atomic<bool> done { false };
    std::thread thread;
};

std::string makePost (int port, const juce::String& token, const std::string& body, const juce::String& session = {})
{
    auto request = "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string (port) + "\r\nAuthorization: Bearer " + token.toStdString()
                   + "\r\nContent-Type: application/json\r\nAccept: application/json, text/event-stream\r\n";

    if (session.isNotEmpty())
        request += "Mcp-Session-Id: " + session.toStdString() + "\r\nMCP-Protocol-Version: 2025-11-25\r\n";

    return request + "Content-Length: " + std::to_string (body.size()) + "\r\n\r\n" + body;
}

int findFreePort()
{
    juce::StreamingSocket socket;
    REQUIRE (socket.createListener (0, "127.0.0.1"));
    return socket.getBoundPort();
}

// As the app turns the client AI Control names into the model's (app/Main.cpp): its title where it gave one, else its name.
phazite::AssistantClient toAssistantClient (const phazite::AiClient& client)
{
    return { client.session, client.title.isNotEmpty() ? client.title : client.name, client.version };
}

// A tool list as a golden file: a JSON list of the tools as tools/list gives them, one a line.
juce::String writeToolList (const phazite::CommandRegistry& registry, phazite::AiToolSet set)
{
    juce::StringArray lines;

    for (const auto& tool : phazite::makeAiTools (registry, set))
        lines.add ("  " + phazite::toString (phazite::writeJson (tool.toJson())));

    return "[\n" + lines.joinIntoString (",\n") + "\n]\n";
}

juce::StringArray compareToolLines (const juce::String& expected, const juce::String& actual)
{
    return compareLines (expected, actual, 10);
}

// A command of the test's that inserts a track named Held as one undo step, once the plug-ins' states are in, which the
// registry's gate holds until the test lets them in: a change the registry has while other things happen.
struct HeldCommand
{
    explicit HeldCommand (TestSong& song)
        : s (song)
    {
        s.commands.setPluginStatesGate ([this] (std::function<void (bool)> run) { held = std::move (run); });
        REQUIRE (s.commands.add ({ .id = "test.heldInsert",
                                   .name = "Held Insert",
                                   .description = "Inserts a track named Held once the plug-ins' states are in.",
                                   .undoTarget = [this] { return s.context.getSongHistory(); },
                                   .needsPluginStates = true,
                                   .performWith =
                                       [this] (const CommandValue&)
                                   {
                                       s.addTrack ("Held");
                                       return CommandResult::success();
                                   },
                                   .assistant = phazite::AssistantTools::small }));
    }

    Answer ask (const phazite::AssistantClient& client)
    {
        auto answer = ::ask (s, client, "test.heldInsert", CommandValue::makeRecord());
        REQUIRE (dispatchMessagesUntil ([this] { return held != nullptr; }));
        return answer;
    }

    void letIn()
    {
        REQUIRE (held != nullptr);
        std::exchange (held, nullptr) (true);
    }

    TestSong& s;
    std::function<void (bool)> held;
};

// AI Control on a free port, its hooks as the app sets them (app/Main.cpp), and a client of it over a real socket.
struct AiHarness
{
    explicit AiHarness (TestSong& song)
        : s (song)
    {
        control.callTool = [this] (const phazite::AiClient& client, const juce::String& commandID, const CommandValue& arguments,
                                   std::function<void (CommandResult)> done)
        { phazite::runForAssistant (s.context, s.commands, toAssistantClient (client), commandID, arguments, std::move (done)); };
        control.sessionEnded = [this] (const phazite::AiClient& client)
        { phazite::endAssistantSession (s.context, toAssistantClient (client)); };

        settings.set (phazite::Settings::aiControlPort, findFreePort());
        settings.set (phazite::Settings::aiControl, true);
        REQUIRE (control.getState() == phazite::AiControl::State::listening);
        port = control.getPort();
        token = control.getToken();
    }

    // A session begun as a client begins one: initialize, then notifications/initialized.
    juce::String initialize()
    {
        juce::String session;
        ClientThread client (
            [&]
            {
                HttpTestClient http (port);
                const auto answer = http.ask (
                    makePost (port, token,
                              R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},)"
                              R"("clientInfo":{"name":"Fake Client","version":"1.0"}}})"));

                if (! answer.has_value())
                    return;

                session = answer->getHeader ("mcp-session-id");
                http.ask (makePost (port, token, R"({"jsonrpc":"2.0","method":"notifications/initialized"})", session));
            });
        REQUIRE (client.finishes());
        return session;
    }

    // tools/call of a tool with its arguments (JSON), and whether it answered without an error.
    bool callTool (const juce::String& session, const std::string& tool, const std::string& arguments)
    {
        std::optional<HttpTestAnswer> called;
        ClientThread client (
            [&]
            {
                HttpTestClient http (port);
                called = http.ask (makePost (port, token,
                                             R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":")" + tool
                                                 + R"(","arguments":)" + arguments + "}}",
                                             session));
            });
        REQUIRE (client.finishes());
        REQUIRE (called.has_value());
        const auto body = phazite::readJson (called->body).value.value_or (CommandValue());
        return body.find ("result") != nullptr && body.find ("result")->find ("isError")->asBoolean() == false;
    }

    TestSong& s;
    TemporaryFolder temporary;
    phazite::Settings settings;
    phazite::AiControl control { settings, s.commands, temporary.folder };
    int port = 0;
    juce::String token;
};

// A version's song as its pieces hold it, read from the store: what it saved, without switching to it.
phazite::Song::Ptr readVersionSong (const phazite::ProjectContext& context, const juce::String& versionID)
{
    auto* history = phazite::getVersionHistory (context);
    REQUIRE (history != nullptr);
    const auto* version = history->findVersion (versionID);
    REQUIRE (version != nullptr);
    auto state = phazite::readCommitState (*history->getStore(), version->song);
    REQUIRE (state.has_value());
    auto song = phazite::makeSong (std::move (*state));
    REQUIRE (song != nullptr);
    return song;
}

juce::StringArray getTrackNames (const phazite::Song& song)
{
    juce::StringArray names;

    for (const auto track : phazite::getTrackIDs (song))
        names.add (phazite::getTrackName (song, track));

    return names;
}

// How many versions a branch holds.
int countVersionsOn (const phazite::ProjectContext& context, const juce::String& branchID)
{
    const auto versions = phazite::getVersions (context);
    return (int) std::count_if (versions.begin(), versions.end(), [&branchID] (const auto& version) { return version.branch == branchID; });
}

// The branches' names, sorted.
juce::StringArray getBranchNames (const phazite::ProjectContext& context)
{
    juce::StringArray names;

    for (const auto& branch : phazite::getBranches (context))
        names.add (branch.name);

    names.sort (false);
    return names;
}
} // namespace

//==============================================================================
TEST_CASE ("The owner's test: a fake MCP client that adds a track leaves the user's branch unchanged, while the AI's branch, "
           "named for the client and the time, has the track; the user's changes are saved first, and its end saves who made "
           "the AI's")
{
    TestSong s;
    const auto mainBranch = phazite::getCurrentBranch (s.context)->id;
    s.addTrack ("Bass"); // the user's change since the song's version

    TemporaryFolder temporary;
    phazite::Settings settings;
    phazite::AiControl control (settings, s.commands, temporary.folder);
    control.callTool = [&s] (const phazite::AiClient& client, const juce::String& commandID, const CommandValue& arguments,
                             std::function<void (CommandResult)> done)
    { phazite::runForAssistant (s.context, s.commands, toAssistantClient (client), commandID, arguments, std::move (done)); };
    control.sessionEnded = [&s] (const phazite::AiClient& client) { phazite::endAssistantSession (s.context, toAssistantClient (client)); };

    settings.set (phazite::Settings::aiControlPort, findFreePort());
    settings.set (phazite::Settings::aiControl, true);
    REQUIRE (control.getState() == phazite::AiControl::State::listening);
    const auto port = control.getPort();
    const auto token = control.getToken();

    juce::String session;
    std::optional<HttpTestAnswer> called;

    {
        ClientThread client (
            [&]
            {
                HttpTestClient http (port);
                const auto initialized = http.ask (
                    makePost (port, token,
                              R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},)"
                              R"("clientInfo":{"name":"Fake Client","version":"1.0"}}})"));

                if (! initialized.has_value())
                    return;

                session = initialized->getHeader ("mcp-session-id");
                http.ask (makePost (port, token, R"({"jsonrpc":"2.0","method":"notifications/initialized"})", session));
                called = http.ask (makePost (
                    port, token,
                    R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"track_insert","arguments":{"name":"Pads"}}})",
                    session));
            });
        REQUIRE (client.finishes());
    }

    REQUIRE (called.has_value());
    CHECK (called->status == 200);
    const auto result = phazite::readJson (called->body).value.value_or (CommandValue());
    REQUIRE (result.find ("result") != nullptr);
    CHECK (result.find ("result")->find ("isError")->asBoolean() == false);
    CHECK (result.find ("result")->find ("structuredContent")->find ("track") != nullptr);

    // On the AI's branch, with the track.
    const auto editing = phazite::getAssistantEditing (s.context);
    REQUIRE (editing.has_value());
    CHECK (editing->client == "Fake Client");
    CHECK (editing->changes == 1);
    CHECK (editing->branch != mainBranch);
    CHECK (phazite::getCurrentBranch (s.context)->id == editing->branch);
    CHECK (isNamedForClientAndTime (getCurrentBranchName (s.context), "Fake Client"));
    CHECK (getTrackNames (s.context).contains ("Pads"));
    CHECK (getTrackNames (s.context).contains ("Bass"));

    // The user's change was saved first on main, with no madeBy: the changes are the user's.
    const auto before = findHead (s.context, mainBranch);
    REQUIRE (before.has_value());
    CHECK (before->madeBy.isEmpty());
    CHECK (before->note == juce::String (words::savedBefore (juce::String ("Fake Client"))));
    CHECK_FALSE (before->hasOwnName);

    // The client's end (its DELETE) saves the AI's changes as a version on its branch, with who made them.
    {
        ClientThread client (
            [&]
            {
                HttpTestClient http (port);
                http.ask ("DELETE /mcp HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string (port) + "\r\nAuthorization: Bearer "
                          + token.toStdString() + "\r\nMcp-Session-Id: " + session.toStdString() + "\r\n\r\n");
            });
        REQUIRE (client.finishes());
    }

    const auto made = waitForMadeBy (s.context, editing->branch);
    CHECK (made.madeBy == "Fake Client 1.0");
    CHECK (made.note == "Insert Track.");
    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());

    // main is as the user left it: Bass, and no Pads.
    REQUIRE (switchTo (s, mainBranch));
    CHECK (getTrackNames (s.context).contains ("Bass"));
    CHECK_FALSE (getTrackNames (s.context).contains ("Pads"));
    CHECK (findHead (s.context, mainBranch)->id == before->id);

    REQUIRE (switchTo (s, editing->branch));
    CHECK (getTrackNames (s.context).contains ("Pads"));
}

TEST_CASE ("Each of an AI's changes is the one undo step of its command, which Undo takes back; mute makes none, as mute never "
           "is one")
{
    TestSong s;
    const auto pads = madeTrack (call (s, lmStudio, "track.insert", named ("Pads")));
    auto& song = *phazite::findSong (s.context);
    CHECK (getLastStep (song) == "Insert Track");

    UndoCheck undo (s.context);
    undo.check ("an AI's rename", [&] { REQUIRE (call (s, lmStudio, "track.rename", renamed (pads, "Keys")).ok); });
    CHECK (undo.getNumSteps() == 1);
    CHECK (getLastStep (song) == "Rename Track");
    CHECK (getTrackNames (s.context).contains ("Keys"));

    // Mute is no undo step in Phazite (CLAUDE.md), the AI's no more than the user's.
    undo.check ("an AI's mute", [&] { REQUIRE (call (s, lmStudio, "track.setMute", muted (pads)).ok); });
    CHECK (undo.getNumSteps() == 1);
    CHECK (phazite::getAssistantEditing (s.context)->changes == 2);

    undo.walkBackAndForth();
}

TEST_CASE ("Stop saves the AI's changes as a version on its branch, with who made them and its steps in the note; its "
           "changes are refused after it, its reads run, and once apps may continue another edits on a branch of its own")
{
    TestSong s;
    const auto* stopCommand = s.commands.find ("ai.stopEditing");
    REQUIRE (stopCommand != nullptr);
    CHECK_FALSE (stopCommand->isEnabled());

    const auto pads = madeTrack (call (s, lmStudio, "track.insert", named ("Pads")));
    REQUIRE (call (s, lmStudio, "track.rename", renamed (pads, "Keys")).ok);
    const auto editing = phazite::getAssistantEditing (s.context);
    REQUIRE (editing.has_value());
    CHECK (editing->changes == 2);
    CHECK (stopCommand->isEnabled());

    REQUIRE (s.commands.invoke ("ai.stopEditing"));
    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
    CHECK_FALSE (stopCommand->isEnabled());
    CHECK_FALSE (phazite::stopAssistantEditing (s.context));

    const auto made = waitForMadeBy (s.context, editing->branch);
    CHECK (made.madeBy == "LM Studio 0.3.31");
    CHECK (made.note == "Insert Track and Rename Track.");
    CHECK_FALSE (made.hasOwnName);

    // The user stays on the AI's branch, to hear it.
    CHECK (phazite::getCurrentBranch (s.context)->id == editing->branch);

    const auto refused = call (s, lmStudio, "track.insert", named ("Strings"));
    CHECK_FALSE (refused.ok);
    CHECK (refused.error == juce::String (words::stopped));
    CHECK_FALSE (getTrackNames (s.context).contains ("Strings"));
    CHECK (call (s, lmStudio, "track.list").ok);

    // Let go on, another app edits, on a branch of its own.
    REQUIRE (s.commands.invoke ("ai.letContinue"));
    REQUIRE (call (s, otherClient, "track.insert", named ("Strings")).ok);
    const auto again = phazite::getAssistantEditing (s.context);
    REQUIRE (again.has_value());
    CHECK (again->client == "Other Client");
    CHECK (again->branch != editing->branch);
    CHECK (isNamedForClientAndTime (getCurrentBranchName (s.context), "Other Client"));
    CHECK (getTrackNames (s.context).contains ("Strings"));
}

TEST_CASE ("Stop's note lists the first 20 steps and how many more")
{
    TestSong s;
    const auto pads = madeTrack (call (s, lmStudio, "track.insert", named ("Pads")));

    for (int i = 1; i <= 22; ++i)
        REQUIRE (call (s, lmStudio, "track.rename", renamed (pads, "Pads " + juce::String (i))).ok);

    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    REQUIRE (phazite::stopAssistantEditing (s.context));

    juce::StringArray listed { "Insert Track" };

    for (int i = 1; i < 20; ++i)
        listed.add ("Rename Track");

    CHECK (waitForMadeBy (s.context, branch).note == listed.joinIntoString (", ") + " and 3 more.");
}

TEST_CASE ("While one AI edits, another session's change is refused and its reads run")
{
    TestSong s;
    REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);

    const auto refused = call (s, otherClient, "track.insert", named ("Strings"));
    CHECK_FALSE (refused.ok);
    CHECK (refused.error == juce::String (words::otherEditing (juce::String ("LM Studio"))));
    CHECK_FALSE (getTrackNames (s.context).contains ("Strings"));
    CHECK (call (s, otherClient, "track.list").ok);
    CHECK (phazite::getAssistantEditing (s.context)->client == "LM Studio");
}

TEST_CASE ("Once the user switched to another branch, the AI's changes are refused, saying where its branch is, and the user's "
           "branch keeps its song")
{
    TestSong s;
    const auto mainBranch = phazite::getCurrentBranch (s.context)->id;
    REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);
    const auto aiBranch = getCurrentBranchName (s.context);

    REQUIRE (switchTo (s, mainBranch));
    const auto names = getTrackNames (s.context);
    CHECK_FALSE (names.contains ("Pads"));

    const auto refused = call (s, lmStudio, "track.insert", named ("Strings"));
    CHECK_FALSE (refused.ok);
    CHECK (refused.error == juce::String (words::notOnBranch (aiBranch)));
    CHECK (getTrackNames (s.context) == names);
    CHECK (phazite::getCurrentBranch (s.context)->id == mainBranch); // never switched back
}

TEST_CASE ("A project never saved keeps no versions, so an AI's change is refused, asking for a save first")
{
    TestSong withCommands; // for its registry: the refusal comes before any command runs

    auto song = phazite::createSong();
    phazite::ProjectContext context { getEngineContext() };
    phazite::setSong (context, song.get());

    struct Detacher
    {
        phazite::ProjectContext& context;
        ~Detacher() { phazite::setSong (context, nullptr); }
    } detacher { context };

    const auto names = getTrackNames (context);
    const auto refused = answered (ask (context, withCommands.commands, lmStudio, "track.insert", named ("Pads")));
    CHECK_FALSE (refused.ok);
    CHECK (refused.error == juce::String (words::saveFirst));
    CHECK (getTrackNames (context) == names);
    CHECK_FALSE (phazite::getAssistantEditing (context).has_value());
}

TEST_CASE ("While a version is open in the song's place, an AI's change is refused")
{
    TestSong s;
    const auto first = phazite::getLastVersion (s.context)->id;
    s.addTrack ("Bass");
    keepVersion (s.context, "Bass");
    REQUIRE (finished (s.context, [&] { return phazite::openVersion (s.context, first, s.save); }));
    REQUIRE (phazite::getOpenVersion (s.context) == first);

    const auto refused = call (s, lmStudio, "track.insert", named ("Pads"));
    CHECK_FALSE (refused.ok);
    CHECK (refused.error == juce::String (words::versionOpen));
    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
    CHECK (phazite::getOpenVersion (s.context) == first);
    CHECK (phazite::backToNow (s.context));
}

TEST_CASE ("An AI's change during the user's drag waits until the drag ends, then runs as a step of its own")
{
    TestSong s;
    auto& song = *phazite::findSong (s.context);
    const auto mainBranch = phazite::getCurrentBranch (s.context)->id;

    SUBCASE ("its first, which saves the user's drag on their branch first")
    {
        auto drag = std::make_unique<phazite::Gesture> (song, "Drag");
        s.setVolume (s.firstTrack, -6.0f);
        const auto answer = ask (s, lmStudio, "track.insert", named ("Pads"));
        dispatchPendingMessages();
        CHECK_FALSE (answer->has_value());
        CHECK (phazite::getCurrentBranch (s.context)->id == mainBranch);

        drag->commit();
        drag = nullptr;
        CHECK (answered (answer).ok);
        CHECK (phazite::getCurrentBranch (s.context)->id != mainBranch);
        CHECK (getLastStep (song) == "Insert Track");
        CHECK (getLastStep (song, 1) == "Drag");
        CHECK (findHead (s.context, mainBranch)->note == juce::String (words::savedBefore (juce::String ("LM Studio"))));
    }

    SUBCASE ("a later one, on its branch")
    {
        const auto pads = madeTrack (call (s, lmStudio, "track.insert", named ("Pads")));
        auto drag = std::make_unique<phazite::Gesture> (song, "Drag");
        s.setVolume (s.firstTrack, -6.0f);
        const auto answer = ask (s, lmStudio, "track.rename", renamed (pads, "Keys"));
        dispatchPendingMessages();
        CHECK_FALSE (answer->has_value());

        drag->commit();
        drag = nullptr;
        CHECK (answered (answer).ok);
        CHECK (getLastStep (song) == "Rename Track");
        CHECK (getLastStep (song, 1) == "Drag");
        CHECK (phazite::getAssistantEditing (s.context)->changes == 2);
    }
}

TEST_CASE ("Calls sent back to back while the AI's branch is being made run in order, the reads among them too")
{
    TestSong s;
    s.addTrack ("Bass"); // so that a version is saved first, on the history's thread

    auto order = std::make_shared<juce::StringArray>();
    const auto logged = [&s, order] (const juce::String& commandID, const CommandValue& arguments, const juce::String& label)
    {
        auto answer = std::make_shared<std::optional<CommandResult>>();
        phazite::runForAssistant (s.context, s.commands, lmStudio, commandID, arguments,
                                  [answer, order, label] (CommandResult result)
                                  {
                                      order->add (label);
                                      *answer = std::move (result);
                                  });
        return answer;
    };

    const auto a = logged ("track.insert", named ("A"), "A");
    const auto b = logged ("track.insert", named ("B"), "B");
    const auto listed = logged ("track.list", {}, "list");
    CHECK (order->isEmpty());

    CHECK (answered (a).ok);
    CHECK (answered (b).ok);
    const auto list = answered (listed);
    CHECK (list.ok);
    CHECK (*order == juce::StringArray { "A", "B", "list" });

    const auto json = phazite::toString (phazite::writeJson (list.value));
    CHECK (json.contains ("\"A\""));
    CHECK (json.contains ("\"B\""));
    const auto names = getTrackNames (s.context);
    CHECK (names.indexOf ("A") >= 0);
    CHECK (names.indexOf ("B") == names.indexOf ("A") + 1);
}

TEST_CASE ("A version's record keeps who made it, absent where none did, and made safe as it is read; a client's name and "
           "version are made safe too")
{
    phazite::VersionRecord record;
    record.song = juce::String::repeatedString ("a", 64);
    record.branch = "main";
    record.saved = 1;

    const auto person = phazite::writeVersionRecord (record);
    CHECK_FALSE (person.toString().contains ("madeBy"));
    CHECK (phazite::readVersionRecord (person, "v")->madeBy.isEmpty());

    record.madeBy = "LM Studio 0.3.31";
    const auto ai = phazite::writeVersionRecord (record);
    CHECK (ai.toString().contains ("madeBy"));
    CHECK (phazite::readVersionRecord (ai, "v")->madeBy == "LM Studio 0.3.31");

    // Anyone may have written the file: one line, no format characters, at most maxMadeBy.
    const auto rightToLeft = juce::String::charToString (0x202e);
    record.madeBy = "LM\tStudio\n" + rightToLeft + juce::String::repeatedString ("a", 300);
    const auto read = phazite::readVersionRecord (phazite::writeVersionRecord (record), "v")->madeBy;
    CHECK (read.startsWith ("LM Studio "));
    CHECK (read.length() <= phazite::maxMadeBy);
    CHECK_FALSE (read.containsAnyOf ("\t\n" + rightToLeft));

    // As the network gave them.
    const auto name = phazite::toClientName ("Fake\x01\tClient " + juce::String::repeatedString ("b", 300));
    CHECK (name.startsWith ("Fake Client "));
    CHECK (name.length() <= phazite::maxBranchName);
    CHECK_FALSE (name.containsAnyOf ("\x01\t"));
    CHECK (phazite::toClientName ("\n\t ") == juce::String (words::unnamedClient));
    CHECK (phazite::toClientVersion (juce::String::repeatedString ("1", 300)).length() <= phazite::maxBranchName);
}

TEST_CASE ("A version saved for an AI keeps who made it in the project's versions, also after the project opens again")
{
    TestSong s;
    s.addTrack ("Bass");
    REQUIRE (waitForVersionHistory (s.context));

    std::optional<juce::Result> result;
    REQUIRE (phazite::saveVersionWith (s.context, {}, {}, "LM Studio\t0.3.31", [&result] (juce::Result r) { result = r; }));
    REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }));
    REQUIRE (result->wasOk());
    REQUIRE (waitForVersionHistory (s.context));
    const auto id = phazite::getLastVersion (s.context)->id;
    CHECK (phazite::getLastVersion (s.context)->madeBy == "LM Studio 0.3.31");

    s.reopen();
    REQUIRE (waitForVersionHistory (s.context));

    for (const auto& version : phazite::getVersions (s.context))
        CHECK (version.madeBy == (version.id == id ? juce::String ("LM Studio 0.3.31") : juce::String()));
}

TEST_CASE ("What the user changes while the first save is written is saved on their branch again, never carried to the AI's")
{
    TestSong s;
    const auto mainBranch = phazite::getCurrentBranch (s.context)->id;
    s.addTrack ("Bass");

    const auto answer = ask (s, lmStudio, "track.insert", named ("Pads"));
    CHECK_FALSE (answer->has_value()); // its version is written on the history's thread
    s.addTrack ("Drums");              // meanwhile: the window isn't held

    CHECK (answered (answer).ok);
    const auto aiBranch = phazite::getAssistantEditing (s.context)->branch;
    const auto head = findHead (s.context, mainBranch);
    CHECK (head->madeBy.isEmpty());
    CHECK (phazite::getBaseVersion (s.context)->id == head->id); // the AI's branch grows from it

    // main's last version holds what the user did, read as it saved it.
    const auto saved = getTrackNames (*readVersionSong (s.context, head->id));
    CHECK (saved.contains ("Bass"));
    CHECK (saved.contains ("Drums"));
    CHECK_FALSE (saved.contains ("Pads"));

    REQUIRE (switchTo (s, mainBranch));
    CHECK (getTrackNames (s.context).contains ("Drums"));
    CHECK_FALSE (getTrackNames (s.context).contains ("Pads"));

    REQUIRE (switchTo (s, aiBranch));
    CHECK (getTrackNames (s.context).contains ("Pads"));
    CHECK (getTrackNames (s.context).contains ("Drums"));
}

TEST_CASE ("A value set by hand while the first save is written is saved on the user's branch again, never carried to the AI's")
{
    TestSong s;
    const auto mainBranch = phazite::getCurrentBranch (s.context)->id;
    s.addTrack ("Bass");

    const auto answer = ask (s, lmStudio, "track.insert", named ("Pads"));
    CHECK_FALSE (answer->has_value());
    s.setVolume (s.firstTrack, -6.0f); // meanwhile, as a fader's value typed in: a change the song's version count leaves out

    CHECK (answered (answer).ok);
    const auto head = findHead (s.context, mainBranch);
    CHECK (phazite::getBaseVersion (s.context)->id == head->id);
    CHECK (phazite::getChannelVolume (*readVersionSong (s.context, head->id), s.firstTrack) == doctest::Approx (-6.0f));
    CHECK (phazite::getChannelVolume (*phazite::findSong (s.context), s.firstTrack) == doctest::Approx (-6.0f));
}

TEST_CASE ("Whether a save's copy is the song as its answer comes counts a change outside the undo history, as a plug-in's own "
           "settings changed in its window are")
{
    // A plug-in's own change can't be placed between a save's copy and its answer from a test (its helper reports it on a
    // thread of its own, at a time of its own), so the song is marked changed outside its history there, as that report marks
    // it (Song::markChangedOutsideHistory()).
    TestSong s;
    const auto save = [&s] (const std::function<void()>& meanwhile)
    {
        std::optional<juce::Result> result;
        REQUIRE (phazite::saveVersionWith (s.context, {}, {}, {}, [&result] (juce::Result r) { result = r; }));
        meanwhile();
        REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }));
        REQUIRE (waitForVersionHistory (s.context));
    };

    s.addTrack ("Bass");
    save ([&s] { phazite::findSong (s.context)->markChangedOutsideHistory(); });
    CHECK_FALSE (phazite::didLastSaveCopyTheSong (s.context));

    save ([] {});
    CHECK (phazite::didLastSaveCopyTheSong (s.context)); // found nothing else changed, the song as it copied it
}

TEST_CASE ("A song that keeps changing under the first save gives up at the start limit, with a bounded number of versions saved")
{
    TestSong s;
    const auto mainBranch = phazite::getCurrentBranch (s.context)->id;
    const auto branches = getBranchNames (s.context);
    const auto before = countVersionsOn (s.context, mainBranch);
    phazite::getAssistantEdits (s.context).setLimits (300, 90000);
    s.addTrack ("Bass");

    // A value set by hand under every save the AI's start makes, as a user turning a knob on and on: posted as each save
    // begins ("Saving...", told at once, before the history's thread takes its copy), so that it runs on the message thread
    // before the save's answer, which that thread posts after it, and every save finds the song changed since its copy.
    struct Changer final : phazite::ProjectContext::Listener
    {
        explicit Changer (TestSong& song)
            : s (song)
        {
            s.context.addListener (this);
        }

        ~Changer() override { s.context.removeListener (this); }

        void projectChanged() override {}

        void versionsChanged() override
        {
            // Each save once: a save that succeeds adds a version before the next can begin.
            const auto versions = (int) phazite::getVersions (s.context).size();

            if (! phazite::isSavingVersion (s.context) || versions == versionsAtChange)
                return;

            versionsAtChange = versions;
            ++changes;
            juce::MessageManager::callAsync (
                [kept = std::weak_ptr<bool> (alive), &song = s, turn = changes]
                {
                    if (! kept.expired())
                        song.setVolume (song.firstTrack, (float) -(turn % 12 + 1));
                });
        }

        TestSong& s;
        std::shared_ptr<bool> alive = std::make_shared<bool> (true);
        int versionsAtChange = -1;
        int changes = 0;
    } changer (s);

    const auto refused = call (s, lmStudio, "track.insert", named ("Pads"));
    CHECK_FALSE (refused.ok);
    CHECK (refused.error == juce::String (words::keptChanging));
    REQUIRE (waitForVersionHistory (s.context));
    CHECK (getBranchNames (s.context) == branches);
    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());

    // Every save met a change: the first, one again at once, then one at a tick of the AI's timer (50 ms) once the one
    // before answered, while the start limit (300 ms) hadn't passed at that answer. So at most two, the ticks within the
    // limit, and one begun at the first tick past it after an answer just inside it.
    const auto saved = countVersionsOn (s.context, mainBranch) - before;
    CHECK (saved >= 1);
    CHECK (saved == changer.changes);
    CHECK (saved <= 2 + 300 / phazite::AssistantEdits::retryInterval + 1);
}

TEST_CASE ("While a merge waits for its version, an AI's first change is refused at once, as its save would make it for the user")
{
    TestSong s;
    const auto mainBranch = phazite::getCurrentBranch (s.context)->id;
    const auto bass = s.addTrack ("Bass");
    const auto drums = s.addTrack ("Drums");
    keepVersion (s.context, "First");

    REQUIRE (finished (s.context, [&] { return phazite::newBranch (s.context, {}, s.save); }));
    s.setVolume (drums, -9.0f);
    keepVersion (s.context, "Drums down");
    const auto drumsVersion = phazite::getLastVersion (s.context)->id;

    REQUIRE (switchTo (s, mainBranch));
    s.setVolume (bass, -6.0f);
    keepVersion (s.context, "Bass down");
    REQUIRE (finished (s.context, [&] { return phazite::startMerge (s.context, drumsVersion); }));
    phazite::finishMerge (s.context);
    REQUIRE (phazite::isMerging (s.context));
    const auto branches = getBranchNames (s.context);

    const auto refused = call (s, lmStudio, "track.insert", named ("Pads"));
    CHECK_FALSE (refused.ok);
    CHECK (refused.error == juce::String (words::merging));
    CHECK (phazite::isMerging (s.context)); // still the user's to save
    CHECK (getBranchNames (s.context) == branches);
    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
}

TEST_CASE ("Stop, or the session's end, while the registry has a change of the AI's: Stop's version waits for it, and names it")
{
    TestSong s;
    HeldCommand held (s);
    REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);
    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    const auto first = findHead (s.context, phazite::getCurrentBranch (s.context)->id);
    const auto answer = held.ask (lmStudio);
    CHECK_FALSE (answer->has_value());

    SUBCASE ("Stop")
    {
        CHECK (phazite::stopAssistantEditing (s.context));
    }

    SUBCASE ("the session's end")
    {
        phazite::endAssistantSession (s.context, lmStudio);
    }

    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
    REQUIRE (waitForVersionHistory (s.context));
    CHECK (findHead (s.context, branch) == first); // nothing saved yet

    held.letIn();
    CHECK (answered (answer).ok);
    const auto made = waitForMadeBy (s.context, branch);
    CHECK (made.note == "Insert Track and Held Insert.");
    CHECK (getTrackNames (s.context).contains ("Held"));
}

TEST_CASE ("A read sent while a change of the same session runs waits for it, and reads what it made")
{
    TestSong s;
    HeldCommand held (s);
    REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);

    const auto change = held.ask (lmStudio);
    const auto read = ask (s, lmStudio, "track.list");
    dispatchPendingMessages();
    CHECK_FALSE (read->has_value());

    held.letIn();
    CHECK (answered (change).ok);
    const auto listed = answered (read);
    CHECK (listed.ok);
    CHECK (phazite::toString (phazite::writeJson (listed.value)).contains ("\"Held\""));
}

TEST_CASE ("AI Control turned off, or its tool set changed, while an AI edits ends its session: Stop's version, with who made it")
{
    TestSong s;
    AiHarness ai (s);
    const auto session = ai.initialize();
    REQUIRE (ai.callTool (session, "track_insert", R"({"name":"Pads"})"));
    const auto branch = phazite::getAssistantEditing (s.context)->branch;

    SUBCASE ("turned off")
    {
        ai.settings.set (phazite::Settings::aiControl, false);
    }

    SUBCASE ("its tool set changed")
    {
        ai.settings.set (phazite::Settings::aiControlTools, "full");
    }

    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
    CHECK (waitForMadeBy (s.context, branch).madeBy == "Fake Client 1.0");
}

TEST_CASE ("Another project opening while a session starts refuses its calls, and no branch is made")
{
    TestSong s;
    const auto branches = getBranchNames (s.context);
    s.addTrack ("Bass");

    const auto answer = ask (s, lmStudio, "track.insert", named ("Pads"));
    CHECK_FALSE (answer->has_value());
    phazite::setSong (s.context, nullptr);
    REQUIRE (answer->has_value());
    CHECK_FALSE ((*answer)->ok);
    CHECK ((*answer)->error == juce::String (words::anotherProject));

    phazite::setSong (s.context, &s.getProject().getSong());
    REQUIRE (waitForVersionHistory (s.context));
    CHECK (getBranchNames (s.context) == branches);
    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
    CHECK_FALSE (getTrackNames (s.context).contains ("Pads"));
}

TEST_CASE ("As a close or a quit begins, every AI call waiting is refused, a session starting makes no branch, and the sessions "
           "go on if it is cancelled")
{
    TestSong s;
    const auto branches = getBranchNames (s.context);
    const juce::String closing ("Closing.");

    SUBCASE ("a session starting")
    {
        s.addTrack ("Bass");
        const auto answer = ask (s, lmStudio, "track.insert", named ("Pads"));
        CHECK_FALSE (answer->has_value());
        phazite::refuseAssistantCalls (s.context, closing);
        REQUIRE (answer->has_value());
        CHECK ((*answer)->error == closing);

        REQUIRE (waitForVersionHistory (s.context));
        CHECK (getBranchNames (s.context) == branches);
        CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
    }

    SUBCASE ("calls behind a change the registry has")
    {
        HeldCommand held (s);
        REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);
        const auto running = held.ask (lmStudio);
        const auto waiting = ask (s, lmStudio, "track.rename", renamed (CommandValue (1), "Keys"));
        CHECK_FALSE (waiting->has_value());
        phazite::refuseAssistantCalls (s.context, closing);
        REQUIRE (waiting->has_value());
        CHECK ((*waiting)->error == closing);

        held.letIn();
        CHECK (answered (running).ok); // the registry's own goes on
    }

    // Cancelled: the AI goes on.
    REQUIRE (call (s, lmStudio, "track.insert", named ("Strings")).ok);
    CHECK (phazite::getAssistantEditing (s.context).has_value());
}

TEST_CASE ("A change refused as busy for longer than the limit gets the last refusal's words; so does a start")
{
    TestSong s;
    auto& song = *phazite::findSong (s.context);
    phazite::getAssistantEdits (s.context).setLimits (200, 90000);
    const auto inEdit = juce::String (phazite::text::model::commands::invoke::inEdit);

    SUBCASE ("a change on its branch")
    {
        const auto pads = madeTrack (call (s, lmStudio, "track.insert", named ("Pads")));
        phazite::Gesture drag (song, "Drag");
        const auto refused = call (s, lmStudio, "track.rename", renamed (pads, "Keys"));
        CHECK_FALSE (refused.ok);
        CHECK (refused.error == inEdit);
        drag.rollBack();
    }

    SUBCASE ("its first, which makes no branch")
    {
        const auto branches = getBranchNames (s.context);
        phazite::Gesture drag (song, "Drag");
        const auto refused = call (s, lmStudio, "track.insert", named ("Pads"));
        CHECK_FALSE (refused.ok);
        CHECK (refused.error == inEdit);
        drag.rollBack();
        CHECK (getBranchNames (s.context) == branches);
        CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
    }
}

TEST_CASE ("A call that waited past the wait limit is refused rather than run late")
{
    TestSong s;
    HeldCommand held (s);
    REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);
    phazite::getAssistantEdits (s.context).setLimits (30000, 200);

    const auto running = held.ask (lmStudio);
    const auto late = answered (ask (s, lmStudio, "track.insert", named ("Strings")));
    CHECK_FALSE (late.ok);
    CHECK (late.error == juce::String (words::tooLate));

    held.letIn();
    CHECK (answered (running).ok);
    CHECK_FALSE (getTrackNames (s.context).contains ("Strings"));
}

TEST_CASE ("Where the user's changes were put back as they were, the save finds nothing to keep, and the branch is made all the "
           "same")
{
    TestSong s;
    const auto mainBranch = phazite::getCurrentBranch (s.context)->id;
    const auto head = findHead (s.context, mainBranch);
    std::optional<CommandResult> inserted;
    s.commands.invoke ("track.insert", named ("Bass"), [&inserted] (CommandResult r) { inserted = std::move (r); });
    REQUIRE (inserted.has_value());
    REQUIRE (inserted->ok);
    phazite::undo (*phazite::findSong (s.context)); // as it was
    REQUIRE_FALSE (getTrackNames (s.context).contains ("Bass"));
    REQUIRE (phazite::mayHaveChangesSinceLastVersion (s.context)); // what a save then finds nothing in

    CHECK (call (s, lmStudio, "track.insert", named ("Pads")).ok);
    CHECK (phazite::getAssistantEditing (s.context).has_value());
    CHECK (findHead (s.context, mainBranch)->id == head->id);
}

TEST_CASE ("Where a branch has the name an AI's would have, its name gets a number")
{
    TestSong s;
    const auto mainBranch = phazite::getCurrentBranch (s.context)->id;
    const auto time = juce::Time::getCurrentTime();

    // This minute's and the next's, so that the AI's name is taken whenever it is made.
    for (const auto& when : { time, time + juce::RelativeTime::minutes (1) })
    {
        REQUIRE (phazite::newBranchNamed (s.context, "LM Studio " + when.formatted ("%H:%M")).isNotEmpty());
        REQUIRE (switchTo (s, mainBranch));
    }

    REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);
    const auto name = getCurrentBranchName (s.context);
    CHECK (name.startsWith ("LM Studio "));
    CHECK (name.endsWith (" 2"));
}

TEST_CASE ("Stop while a session starts refuses its calls, and no branch is made")
{
    TestSong s;
    const auto branches = getBranchNames (s.context);
    s.addTrack ("Bass");

    const auto answer = ask (s, lmStudio, "track.insert", named ("Pads"));
    CHECK_FALSE (answer->has_value());
    CHECK (phazite::stopAssistantEditing (s.context));
    REQUIRE (answer->has_value());
    CHECK ((*answer)->error == juce::String (words::stopped));

    REQUIRE (waitForVersionHistory (s.context));
    CHECK (getBranchNames (s.context) == branches);
    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
    CHECK (call (s, lmStudio, "track.insert", named ("Pads")).error == juce::String (words::stopped));
}

TEST_CASE ("Stop after the user left the AI's branch saves its version once they come back to it")
{
    TestSong s;
    const auto mainBranch = phazite::getCurrentBranch (s.context)->id;
    REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);
    const auto aiBranch = phazite::getAssistantEditing (s.context)->branch;
    const auto before = findHead (s.context, aiBranch);

    REQUIRE (switchTo (s, mainBranch));
    CHECK (phazite::stopAssistantEditing (s.context));
    REQUIRE (waitForVersionHistory (s.context));
    CHECK (findHead (s.context, aiBranch) == before);

    REQUIRE (switchTo (s, aiBranch));
    const auto made = waitForMadeBy (s.context, aiBranch);
    CHECK (made.madeBy == "LM Studio 0.3.31");
    CHECK (made.note == "Insert Track.");
}

TEST_CASE ("Stop keeps every AI app from changing or playing the song, whoever asks and in whatever session, until Continue")
{
    TestSong s;
    const auto* letContinue = s.commands.find ("ai.letContinue");
    REQUIRE (letContinue != nullptr);
    CHECK_FALSE (letContinue->isEnabled());
    CHECK_FALSE (phazite::areAssistantAppsStopped (s.context));

    REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);
    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    REQUIRE (phazite::stopAssistantEditing (s.context));
    CHECK (phazite::areAssistantAppsStopped (s.context));
    CHECK (letContinue->isEnabled());
    waitForMadeBy (s.context, branch);
    const auto names = getTrackNames (s.context);

    // The same app connected again, another app, and one that ended its session first: none of them.
    auto again = lmStudio;
    again.session = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    phazite::endAssistantSession (s.context, lmStudio);

    for (const auto& client : { lmStudio, again, otherClient })
    {
        for (const auto* id : { "track.insert", "transport.play" })
        {
            const auto refused = call (s, client, id, CommandValue::makeRecord());
            CHECK_FALSE (refused.ok);
            CHECK (refused.error == juce::String (words::stopped));
        }

        CHECK (call (s, client, "track.list").ok);
    }

    CHECK (getTrackNames (s.context) == names);
    CHECK_FALSE (phazite::isSongPlaying (*phazite::findSong (s.context)));

    REQUIRE (s.commands.invoke ("ai.letContinue"));
    CHECK_FALSE (phazite::areAssistantAppsStopped (s.context));
    CHECK_FALSE (letContinue->isEnabled());

    // It goes on where it was: on its branch, which the user never left.
    REQUIRE (call (s, again, "track.insert", named ("Strings")).ok);
    CHECK (phazite::getAssistantEditing (s.context)->branch == branch);
    CHECK (getTrackNames (s.context).contains ("Strings"));
}

TEST_CASE ("An app that connects again, or asks in a second session, goes on with the same edit on the same branch")
{
    TestSong s;
    REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);
    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    auto second = lmStudio;
    second.session = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

    // A second chat of the same app, while the first is open.
    REQUIRE (call (s, second, "track.insert", named ("Bass")).ok);
    CHECK (phazite::getAssistantEditing (s.context)->branch == branch);
    CHECK (phazite::getAssistantEditing (s.context)->changes == 2);

    // Both ended: its version saved. Connected again, it goes on there.
    phazite::endAssistantSession (s.context, lmStudio);
    phazite::endAssistantSession (s.context, second);
    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
    waitForMadeBy (s.context, branch);

    auto third = lmStudio;
    third.session = "cccccccccccccccccccccccccccccccc";
    REQUIRE (call (s, third, "track.insert", named ("Strings")).ok);
    CHECK (phazite::getAssistantEditing (s.context)->branch == branch);
    CHECK (getTrackNames (s.context).contains ("Pads"));
    CHECK (getTrackNames (s.context).contains ("Strings"));
}

TEST_CASE ("An app that asks nothing for the idle limit rests, its version saved, and another may edit")
{
    TestSong s;
    phazite::getAssistantEdits (s.context).setLimits (30000, 90000, 200);
    REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);
    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    REQUIRE (dispatchMessagesUntil ([&s] { return ! phazite::getAssistantEditing (s.context).has_value(); }));
    CHECK_FALSE (phazite::areAssistantAppsStopped (s.context)); // quiet, not stopped
    CHECK (waitForMadeBy (s.context, branch).note == "Insert Track.");

    REQUIRE (call (s, otherClient, "track.insert", named ("Strings")).ok);
    CHECK (phazite::getAssistantEditing (s.context)->client == "Other Client");
    CHECK (phazite::getAssistantEditing (s.context)->branch != branch);
}

TEST_CASE ("Playing, stopping, the loop and the selection's read make no branch for an AI")
{
    TestSong s;
    const auto branches = getBranchNames (s.context);
    auto from = CommandValue::makeRecord();
    from.set ("start", 4);
    REQUIRE (call (s, lmStudio, "transport.play", from).ok);
    REQUIRE (call (s, lmStudio, "transport.stop", CommandValue::makeRecord()).ok);
    auto loop = CommandValue::makeRecord();
    loop.set ("on", true);
    loop.set ("start", 8);
    loop.set ("end", 16);
    REQUIRE (call (s, lmStudio, "transport.setLoop", loop).ok);
    REQUIRE (call (s, lmStudio, "selection.get").ok);
    CHECK (getBranchNames (s.context) == branches);
    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
}

TEST_CASE ("An AI's branch deleted while it rests: its next change begins another branch")
{
    TestSong s;
    const auto mainBranch = phazite::getCurrentBranch (s.context)->id;
    REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);
    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    phazite::endAssistantSession (s.context, lmStudio);
    waitForMadeBy (s.context, branch);
    REQUIRE (switchTo (s, mainBranch));
    REQUIRE (phazite::deleteBranch (s.context, branch));
    REQUIRE (waitForVersionHistory (s.context));

    REQUIRE (call (s, lmStudio, "track.insert", named ("Strings")).ok);
    const auto again = phazite::getAssistantEditing (s.context);
    REQUIRE (again.has_value());
    CHECK (again->branch != branch);
    CHECK (again->branch != mainBranch);
    CHECK_FALSE (getTrackNames (s.context).contains ("Pads"));
}

TEST_CASE ("ai.undo takes back the AI's own latest steps, never the user's nor what lies before one of theirs")
{
    TestSong s;
    auto& song = *phazite::findSong (s.context);
    const auto steps = [] (int count)
    {
        auto value = CommandValue::makeRecord();
        value.set ("steps", count);
        return value;
    };

    // Before it changed anything, there is nothing of its own to take back.
    s.addTrack ("Mine");
    CHECK_FALSE (call (s, lmStudio, "ai.undo", steps (1)).ok);
    CHECK (getTrackNames (s.context).contains ("Mine"));

    const auto pads = madeTrack (call (s, lmStudio, "track.insert", named ("Pads")));
    REQUIRE (call (s, lmStudio, "track.rename", renamed (pads, "Keys")).ok);
    REQUIRE (call (s, lmStudio, "track.setMute", muted (pads)).ok); // no step

    const auto undone = call (s, lmStudio, "ai.undo", steps (1));
    REQUIRE (undone.ok);
    CHECK (undone.value.find ("undone")->size() == 1);
    CHECK (*(*undone.value.find ("undone"))[0].asText() == "Rename Track");
    CHECK (*undone.value.find ("left") == CommandValue (1));
    CHECK (getTrackNames (s.context).contains ("Pads"));

    // More than it made: its own alone.
    const auto rest = call (s, lmStudio, "ai.undo", steps (50));
    REQUIRE (rest.ok);
    CHECK (rest.value.find ("undone")->size() == 1);
    CHECK_FALSE (getTrackNames (s.context).contains ("Pads"));
    CHECK (getTrackNames (s.context).contains ("Mine"));

    // The user's step after its own stands between them.
    const auto bass = madeTrack (call (s, lmStudio, "track.insert", named ("Bass")));
    s.addTrack ("Mine Too");
    const auto refused = call (s, lmStudio, "ai.undo", steps (1));
    CHECK_FALSE (refused.ok);
    CHECK (refused.error == juce::String (words::nothingToUndo));
    CHECK (getTrackNames (s.context).contains ("Mine Too"));

    REQUIRE (call (s, lmStudio, "track.rename", renamed (bass, "Sub")).ok);
    const auto own = call (s, lmStudio, "ai.undo", steps (50));
    REQUIRE (own.ok);
    CHECK (own.value.find ("undone")->size() == 1);
    CHECK (getTrackNames (s.context).contains ("Bass"));
    CHECK (getTrackNames (s.context).contains ("Mine Too"));
    CHECK (phazite::canRedo (song));

    // What it took back is not in its version's note.
    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    phazite::endAssistantSession (s.context, lmStudio);
    CHECK (waitForMadeBy (s.context, branch).note == "Insert Track.");
}

TEST_CASE ("ai.undo leaves what recording wrote after the AI's step, and still works after a refused change")
{
    TestSong s;
    auto& song = *phazite::findSong (s.context);
    auto one = CommandValue::makeRecord();
    one.set ("steps", 1);
    const auto pads = madeTrack (call (s, lmStudio, "track.insert", named ("Pads")));

    // What a take of the user's automation leaves as the song stops: a step no move by hand is counted for.
    const auto volume = s.getVolumeParameter (s.firstTrack);
    {
        const phazite::RecordingStep step (song, "Record Automation");
        s.addAutomation (volume, { { phazite::BeatPosition::fromBeats (1), 0.5f } });
    }
    const auto recorded = phazite::getHistorySteps (song).done;
    CHECK (call (s, lmStudio, "ai.undo", one).error == juce::String (words::nothingToUndo));
    CHECK (phazite::getHistorySteps (song).done == recorded);

    // The AI's next is its own to take back, and what the user recorded still stands before the one before.
    REQUIRE (call (s, lmStudio, "track.rename", renamed (pads, "Keys")).ok);
    CHECK_FALSE (call (s, lmStudio, "track.rename", renamed (CommandValue (999999), "Nobody")).ok);
    auto many = CommandValue::makeRecord();
    many.set ("steps", 5);
    const auto undone = call (s, lmStudio, "ai.undo", many);
    REQUIRE (undone.ok);
    CHECK (undone.value.find ("undone")->size() == 1);
    CHECK (*undone.value.find ("left") == CommandValue (0));
    CHECK (phazite::getHistorySteps (song).done == recorded);
}

TEST_CASE ("What the user undoes of an AI's steps is not among its changes, nor in its version's note")
{
    TestSong s;
    auto& song = *phazite::findSong (s.context);
    const auto pads = madeTrack (call (s, lmStudio, "track.insert", named ("Pads")));
    REQUIRE (call (s, lmStudio, "track.rename", renamed (pads, "Keys")).ok);
    CHECK (phazite::getAssistantEditing (s.context)->changes == 2);
    phazite::undo (song);
    CHECK (phazite::getAssistantEditing (s.context)->changes == 1);
    phazite::redo (song);
    CHECK (phazite::getAssistantEditing (s.context)->changes == 2);
    phazite::undo (song);

    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    phazite::endAssistantSession (s.context, lmStudio);
    CHECK (waitForMadeBy (s.context, branch).note == "Insert Track.");
}

TEST_CASE ("An AI's call that can't change anything makes no branch: ai.undo first of all, and arguments that don't fit")
{
    TestSong s;
    s.addTrack ("Mine");
    const auto branches = getBranchNames (s.context);
    CHECK (call (s, lmStudio, "ai.undo", CommandValue::makeRecord()).error == juce::String (words::nothingToUndo));
    CHECK_FALSE (call (s, lmStudio, "track.rename", named ("No track given")).ok);
    CHECK (getBranchNames (s.context) == branches);
    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
}

TEST_CASE ("A drum kit's preset an AI loads is answered once its sounds are in, as a step of its own that ai.undo takes back")
{
    TestSong s;
    auto& song = *phazite::findSong (s.context);
    auto& work = phazite::getAudioWork (s.context);
    const auto drums = s.setInstrument (s.firstTrack, phazite::devices::DrumSampler::typeID);
    auto load = CommandValue::makeRecord();
    load.set ("device", CommandValue ((std::int64_t) drums.getRaw()));
    load.set ("preset", writeOwnKit (s));
    const auto open = holdReads (s);
    const auto playsOwnSound = [&]
    {
        const auto pads = phazite::getSoundingPads (song, drums);
        return std::any_of (pads.begin(), pads.end(), [] (const auto& pad) { return pad.second == "Boom"; });
    };

    // The calls after it wait for it: the track comes after the kit's step.
    const auto loading = ask (s, lmStudio, "preset.load", load);
    const auto adding = ask (s, lmStudio, "track.insert", named ("After"));
    REQUIRE (dispatchMessagesUntil ([&] { return work.isBusy() || loading->has_value(); }));
    CHECK_FALSE (loading->has_value());
    CHECK_FALSE (playsOwnSound());
    *open = true;
    const auto loaded = answered (loading);
    INFO (loaded.error);
    REQUIRE (loaded.ok);
    CHECK_FALSE (work.isBusy());
    CHECK (playsOwnSound());
    REQUIRE (answered (adding).ok);
    CHECK (phazite::getAssistantEditing (s.context)->changes == 2);
    CHECK (getLastStep (song) == "Insert Track");

    auto two = CommandValue::makeRecord();
    two.set ("steps", 2);
    const auto undone = call (s, lmStudio, "ai.undo", two);
    REQUIRE (undone.ok);
    CHECK (undone.value.find ("undone")->size() == 2);
    CHECK (*undone.value.find ("left") == CommandValue (0));
    CHECK_FALSE (playsOwnSound());

    // Cancelled as its sounds are copied: said, and nothing changed.
    const auto before = phazite::getHistorySteps (song).done;
    *open = false;
    const auto cancelled = ask (s, lmStudio, "preset.load", load);
    REQUIRE (dispatchMessagesUntil ([&] { return work.isBusy() || cancelled->has_value(); }));
    CHECK_FALSE (cancelled->has_value());
    work.giveUpAll ({});
    CHECK (answered (cancelled).error == juce::String (words::soundsNotIn));
    CHECK (phazite::getHistorySteps (song).done == before);
}

TEST_CASE ("What the user does while an AI's change waits, for the plug-ins' states or a preset's sounds, is never the AI's")
{
    auto many = CommandValue::makeRecord();
    many.set ("steps", 5);

    {
        TestSong s;
        HeldCommand held (s);
        const auto changing = held.ask (lmStudio);
        s.addTrack ("Mine"); // as a fader a MIDI controller moves would make a step
        held.letIn();
        REQUIRE (answered (changing).ok);
        CHECK (phazite::getAssistantEditing (s.context)->changes == 1);

        const auto undone = call (s, lmStudio, "ai.undo", many);
        REQUIRE (undone.ok);
        CHECK (undone.value.find ("undone")->size() == 1);
        CHECK (*undone.value.find ("left") == CommandValue (0));
        CHECK (getTrackNames (s.context).contains ("Mine"));
        CHECK_FALSE (getTrackNames (s.context).contains ("Held"));
    }

    TestSong s;
    auto& song = *phazite::findSong (s.context);
    auto& work = phazite::getAudioWork (s.context);
    const auto drums = s.setInstrument (s.firstTrack, phazite::devices::DrumSampler::typeID);
    auto load = CommandValue::makeRecord();
    load.set ("device", CommandValue ((std::int64_t) drums.getRaw()));
    load.set ("preset", writeOwnKit (s));
    const auto open = holdReads (s);

    // Cancelled, with a step of the user's made meanwhile: none of the AI's, and said to have changed nothing.
    const auto cancelled = ask (s, lmStudio, "preset.load", load);
    REQUIRE (dispatchMessagesUntil ([&] { return work.isBusy() || cancelled->has_value(); }));
    REQUIRE_FALSE (cancelled->has_value());
    s.addTrack ("Mine");
    work.giveUpAll ({});
    CHECK (answered (cancelled).error == juce::String (words::soundsNotIn));
    CHECK (phazite::getAssistantEditing (s.context)->changes == 0);

    const auto loading = ask (s, lmStudio, "preset.load", load);
    REQUIRE (dispatchMessagesUntil ([&] { return work.isBusy() || loading->has_value(); }));
    REQUIRE_FALSE (loading->has_value());
    s.addTrack ("Mine Too");
    *open = true;
    const auto loaded = answered (loading);
    INFO (loaded.error);
    REQUIRE (loaded.ok);
    CHECK (phazite::getAssistantEditing (s.context)->changes == 1);
    const auto kitStep = getLastStep (song);

    // Undone and done again by the user, it is the AI's all the same; its version names it alone.
    phazite::undo (song);
    CHECK (phazite::getAssistantEditing (s.context)->changes == 0);
    phazite::redo (song);
    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    phazite::endAssistantSession (s.context, lmStudio);
    CHECK (waitForMadeBy (s.context, branch).note == kitStep + ".");

    REQUIRE (call (s, lmStudio, "track.setMute", muted (CommandValue ((std::int64_t) s.firstTrack.getRaw()))).ok); // back at work
    const auto undone = call (s, lmStudio, "ai.undo", many);
    REQUIRE (undone.ok);
    CHECK (undone.value.find ("undone")->size() == 1);
    CHECK (getTrackNames (s.context).contains ("Mine"));
    CHECK (getTrackNames (s.context).contains ("Mine Too"));
}

TEST_CASE ("A preset's sounds just in, before the edits' next tick, the step is the AI's: the user's Undo then doesn't lose it, nor "
           "does another AI's first change take it for the user's")
{
    TestSong s;
    auto& song = *phazite::findSong (s.context);
    auto& work = phazite::getAudioWork (s.context);
    const auto drums = s.setInstrument (s.firstTrack, phazite::devices::DrumSampler::typeID);
    auto load = CommandValue::makeRecord();
    load.set ("device", CommandValue ((std::int64_t) drums.getRaw()));
    load.set ("preset", writeOwnKit (s));
    const auto open = holdReads (s);

    // The change under way, its sounds held; then runs as they are in, before the change is done.
    const auto beginLoading = [&] (const std::function<void()>& then)
    {
        *open = false;
        const auto before = work.countAdded();
        auto loading = ask (s, lmStudio, "preset.load", load);
        REQUIRE (dispatchMessagesUntil ([&] { return work.isBusy() || loading->has_value(); }));
        REQUIRE_FALSE (loading->has_value());
        work.whenEnded (before,
                        [loading, then] (const auto&)
                        {
                            CHECK_FALSE (loading->has_value());
                            then();
                        });
        return loading;
    };

    juce::String kitStep;
    const auto undone = beginLoading (
        [&]
        {
            kitStep = getLastStep (song);
            phazite::undo (song);
        });
    *open = true;
    REQUIRE (answered (undone).ok);
    CHECK (kitStep.isNotEmpty());
    CHECK (phazite::getAssistantEditing (s.context)->changes == 0);
    phazite::redo (song);
    CHECK (phazite::getAssistantEditing (s.context)->changes == 1);
    REQUIRE (call (s, lmStudio, "ai.undo", CommandValue::makeRecord()).ok);

    // The app gone while its sounds are copied: another's first change waits for the version that names the first.
    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    Answer other;
    const auto left = beginLoading ([&] { other = ask (s, otherClient, "track.insert", named ("Other")); });
    phazite::endAssistantSession (s.context, lmStudio);
    *open = true;
    REQUIRE (answered (left).ok);
    REQUIRE (other != nullptr);
    REQUIRE (answered (other).ok);
    CHECK (phazite::getAssistantEditing (s.context)->branch != branch);
    const auto kept = findHead (s.context, branch);
    REQUIRE (kept.has_value());
    CHECK (kept->madeBy == "LM Studio 0.3.31");
    CHECK (kept->note == kitStep + ".");
}

TEST_CASE ("Stopped while the user looks at a version, an AI's steps that they undid are not in its version's note")
{
    TestSong s;
    auto& song = *phazite::findSong (s.context);
    const auto first = phazite::getLastVersion (s.context)->id;
    s.addTrack ("Bass");
    keepVersion (s.context, "Bass");

    const auto pads = madeTrack (call (s, lmStudio, "track.insert", named ("Pads")));
    REQUIRE (call (s, lmStudio, "track.rename", renamed (pads, "Keys")).ok);
    phazite::undo (song);
    const auto branch = phazite::getAssistantEditing (s.context)->branch;

    // Opening one does the undone steps again out of sight, to go on top of them.
    REQUIRE (finished (s.context, [&] { return phazite::openVersion (s.context, first, s.save); }));
    REQUIRE (song.isShowingOther());
    CHECK (phazite::getAssistantEditing (s.context)->changes == 1);
    REQUIRE (phazite::stopAssistantEditing (s.context));
    CHECK (phazite::backToNow (s.context));
    CHECK (waitForMadeBy (s.context, branch).note == "Insert Track.");
    CHECK (phazite::canRedo (song));
}

TEST_CASE ("In the middle of its work, an AI whose branch was deleted or merged into the user's begins another")
{
    for (const auto merged : { true, false })
    {
        INFO (merged);
        TestSong s;
        const auto mainBranch = phazite::getCurrentBranch (s.context)->id;
        REQUIRE (call (s, lmStudio, "track.insert", named ("Pads")).ok);
        const auto branch = phazite::getAssistantEditing (s.context)->branch;
        keepVersion (s.context, "The AI's so far");
        REQUIRE (switchTo (s, mainBranch));

        if (merged)
        {
            REQUIRE (finished (s.context, [&] { return phazite::mergeBranch (s.context, branch); }));
            phazite::finishMerge (s.context);
            keepVersion (s.context, "Merged");
        }
        else
        {
            REQUIRE (phazite::deleteBranch (s.context, branch));
        }

        REQUIRE (waitForVersionHistory (s.context));
        REQUIRE (call (s, lmStudio, "track.insert", named ("Strings")).ok);
        const auto again = phazite::getAssistantEditing (s.context);
        REQUIRE (again.has_value());
        CHECK (again->branch != branch);
        CHECK (again->branch != mainBranch);
        CHECK (getTrackNames (s.context).contains ("Pads") == merged);
    }
}

TEST_CASE ("The Assistant panel's model edits as an app does, and Stop stops it for its turn alone")
{
    TestSong s;
    phazite::AssistantClient model { .session = "chat", .name = "qwen3:8b", .ownChat = true, .model = "ollama qwen3:8b", .turn = 1 };
    REQUIRE (call (s, model, "track.insert", named ("Pads")).ok);
    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    CHECK (isNamedForClientAndTime (getCurrentBranchName (s.context), "qwen3:8b"));

    REQUIRE (phazite::stopAssistantEditing (s.context));
    CHECK (phazite::isAssistantTurnStopped (s.context, 1));
    CHECK_FALSE (phazite::areAssistantAppsStopped (s.context));
    CHECK (call (s, model, "track.insert", named ("Late")).error == juce::String (words::stoppedHere));
    CHECK (waitForMadeBy (s.context, branch).madeBy == "qwen3:8b");

    // The user's next message lets it go on, on its branch.
    model.turn = 2;
    REQUIRE (call (s, model, "track.insert", named ("Strings")).ok);
    CHECK (phazite::getAssistantEditing (s.context)->branch == branch);
    CHECK_FALSE (getTrackNames (s.context).contains ("Late"));
}

TEST_SUITE ("golden")
{
    TEST_CASE ("Golden AI tools: the small and the full tool lists of the commands the app registers")
    {
        AppScreen screen;
        checkGoldenText ("ai/tools-small.json", writeToolList (screen.registry, phazite::AiToolSet::small), compareToolLines);
        checkGoldenText ("ai/tools-full.json", writeToolList (screen.registry, phazite::AiToolSet::full), compareToolLines);

        // Few enough for a local model to choose among well, enough to make a song with.
        const auto small = phazite::makeAiTools (screen.registry, phazite::AiToolSet::small).size();
        CHECK (small >= 20);
        CHECK (small <= 40);
    }
}
