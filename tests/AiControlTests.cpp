// SPDX-License-Identifier: AGPL-3.0-or-later
// AI Control as the app owns it (src/services/AiControl.h): the settings start, stop and move it, a port in use says so; its
// token's file (made the first time it is turned on, 64 hexadecimal digits, kept across a new AiControl, replaced by
// makeNewToken()); a client on a test thread over a real socket while the message thread runs, its call reaching the hook
// with the client's name and the arguments and its result coming back; DELETE reaching the session-ended hook; a call
// without the app's hook refused; a call that isn't answered in time, or whose message thread never runs it, or that waits
// as AI Control is turned off; AI Control destroyed during a call; a new token with each new port, none where it can't be
// stored; the tool set changed ending the sessions; refused requests closing their connections; and a head checked before
// its body.
#include "HttpTestClient.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/commands/CommandRegistry.h"
#include "services/AiControl.h"
#include "services/Settings.h"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#if ! JUCE_WINDOWS
    #include <sys/stat.h>
#endif

namespace
{
using phazite::AiClient;
using phazite::AiControl;
using phazite::CommandResult;
using phazite::CommandValue;
using phazite::Settings;
using phazite::test::HttpTestClient;

// A port no one listens on now: one the system picked for a moment.
int findFreePort()
{
    juce::StreamingSocket socket;
    REQUIRE (socket.createListener (0, "127.0.0.1"));
    return socket.getBoundPort();
}

// What a client of the protocol sends: a request to /mcp with this computer's Host, the token and, after initialize, the
// session.
std::string makePost (int port, const juce::String& token, const std::string& body, const juce::String& session = {})
{
    auto request = "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string (port) + "\r\nAuthorization: Bearer " + token.toStdString()
                   + "\r\nContent-Type: application/json\r\nAccept: application/json, text/event-stream\r\n";

    if (session.isNotEmpty())
        request += "Mcp-Session-Id: " + session.toStdString() + "\r\nMCP-Protocol-Version: 2025-11-25\r\n";

    return request + "Content-Length: " + std::to_string (body.size()) + "\r\n\r\n" + body;
}

CommandValue readBody (const phazite::test::HttpTestAnswer& answer)
{
    return phazite::readJson (answer.body).value.value_or (CommandValue());
}

struct Fixture
{
    Fixture()
    {
        registry.add ({ .id = "track.setMute",
                        .name = "Mute Track",
                        .description = "Mutes a track.",
                        .perform = [] {},
                        .assistant = phazite::AssistantTools::small });
        registry.add ({ .id = "song.export",
                        .name = "Export Song",
                        .description = "Exports the song.",
                        .perform = [] {},
                        .assistant = phazite::AssistantTools::full });
        makeControl();
    }

    void makeControl()
    {
        control = std::make_unique<AiControl> (settings, registry, temporary.folder);
        control->callTool = [this] (const AiClient& client, const juce::String& commandID, const CommandValue& arguments,
                                    std::function<void (CommandResult)> done)
        {
            calls.push_back ({ client, commandID, arguments });

            if (answers)
            {
                auto value = CommandValue::makeRecord();
                value.set ("muted", true);
                done (CommandResult::success (value));
            }
            else
            {
                kept.push_back (std::move (done));
            }
        };
        control->sessionEnded = [this] (const AiClient& client) { ended.push_back (client); };
    }

    // Turned on at a port no one uses.
    void turnOn()
    {
        settings.set (Settings::aiControlPort, findFreePort());
        settings.set (Settings::aiControl, true);
        REQUIRE (control->getState() == AiControl::State::listening);
    }

    struct Call
    {
        AiClient client;
        juce::String commandID;
        CommandValue arguments;
    };

    phazite::test::TemporaryFolder temporary;
    Settings settings;
    phazite::CommandRegistry registry;
    std::unique_ptr<AiControl> control;
    std::vector<Call> calls;
    std::vector<AiClient> ended;
    bool answers = true;
    std::vector<std::function<void (CommandResult)>> kept;
};

// A client of the protocol on a thread of its own, which runs its steps while the test's thread runs the message loop.
class ClientThread
{
public:
    explicit ClientThread (std::function<void()> steps)
        : thread (
              [this, s = std::move (steps)]
              {
                  s();
                  finished = true;
              })
    {
    }

    ~ClientThread() { thread.join(); }

    bool finishes()
    {
        return phazite::test::dispatchMessagesUntil ([this] { return finished.load(); });
    }

private:
    std::atomic<bool> finished { false };
    std::thread thread;
};

// initialize, as a client sends it, and the session it began; none if it wasn't answered.
juce::String initialize (HttpTestClient& client, int port, const juce::String& token, const char* name = "Test Client")
{
    const auto answer = client.ask (makePost (port, token,
                                              R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25",)"
                                              R"("capabilities":{},"clientInfo":{"name":")"
                                                  + std::string (name) + R"(","version":"1.0"}}})"));

    if (! answer.has_value() || answer->status != 200)
        return {};

    return answer->getHeader ("mcp-session-id");
}
} // namespace

//==============================================================================
TEST_CASE ("AI Control is off until its setting turns it on, at its port; a port change moves it, and turning it off stops it")
{
    Fixture fixture;
    auto& control = *fixture.control;

    int changes = 0;

    struct Counter final : AiControl::Listener
    {
        explicit Counter (int& c)
            : count (c)
        {
        }

        void aiControlChanged() override { ++count; }
        int& count;
    } counter (changes);

    control.addListener (&counter);

    CHECK (control.getState() == AiControl::State::off);
    CHECK (control.getAddress().isEmpty());
    CHECK (control.getToken().isEmpty());
    CHECK_FALSE (AiControl::getTokenFile (fixture.temporary.folder).exists());

    const auto first = findFreePort();
    fixture.settings.set (Settings::aiControlPort, first);
    CHECK (control.getState() == AiControl::State::off);

    fixture.settings.set (Settings::aiControl, true);
    REQUIRE (control.getState() == AiControl::State::listening);
    CHECK (control.getPort() == first);
    CHECK (control.getAddress() == "http://127.0.0.1:" + juce::String (first) + "/mcp");
    CHECK (changes == 1);

    {
        HttpTestClient client (first);
        CHECK (initialize (client, first, control.getToken()).length() == 32);
    }

    // Moved, as its port changes: the old port refuses, the new one answers.
    const auto second = findFreePort();
    fixture.settings.set (Settings::aiControlPort, second);
    REQUIRE (control.getState() == AiControl::State::listening);
    CHECK (control.getPort() == second);
    CHECK (changes == 2);
    CHECK (fixture.ended.size() == 1); // the first port's session ended as it moved

    {
        juce::StreamingSocket old;
        CHECK_FALSE (old.connect ("127.0.0.1", first, phazite::test::refusedWithin));
        HttpTestClient client (second);
        CHECK (initialize (client, second, control.getToken()).isNotEmpty());
    }

    // The tools' set as it is set: what tools/list gives. Each session was told the tools never change, so every one ends,
    // told, and its client initializes and lists them again.
    CHECK (control.getTools()->size() == 1);
    REQUIRE (control.countSessions() == 1);
    fixture.settings.set (Settings::aiControlTools, "full");
    CHECK (control.getTools()->size() == 2);
    CHECK (control.getState() == AiControl::State::listening);
    CHECK (control.getPort() == second);
    CHECK (control.countSessions() == 0);
    CHECK (fixture.ended.size() == 2);

    // A command for the assistant added later is a tool at once.
    fixture.registry.add ({ .id = "clip.add",
                            .name = "Add Clip",
                            .description = "Adds a clip.",
                            .perform = [] {},
                            .assistant = phazite::AssistantTools::small });
    CHECK (control.getTools()->size() == 3);

    fixture.settings.set (Settings::aiControl, false);
    CHECK (control.getState() == AiControl::State::off);
    CHECK (control.getAddress().isEmpty());
    CHECK (changes == 3);
    CHECK (fixture.ended.size() == 2); // no session was left to end

    juce::StreamingSocket late;
    CHECK_FALSE (late.connect ("127.0.0.1", second, phazite::test::refusedWithin));

    control.removeListener (&counter);
}

TEST_CASE ("A port in use says so, and AI Control listens once the port is free or another is chosen")
{
    Fixture fixture;
    auto& control = *fixture.control;

    juce::StreamingSocket taken;
    REQUIRE (taken.createListener (0, "127.0.0.1"));
    const auto port = taken.getBoundPort();

    fixture.settings.set (Settings::aiControlPort, port);
    fixture.settings.set (Settings::aiControl, true);
    CHECK (control.getState() == AiControl::State::failed);
    CHECK (control.getWhyNot().contains (juce::String (port)));
    CHECK (control.getWhyNot().contains ("Choose another port, then copy the setup again"));
    CHECK (control.getAddress().isEmpty());
    CHECK (control.getToken().length() == 64); // turned on: its token is made all the same

    fixture.settings.set (Settings::aiControlPort, findFreePort());
    CHECK (control.getState() == AiControl::State::listening);
    CHECK (control.getWhyNot().isEmpty());
}

TEST_CASE ("The token is made the first time AI Control is turned on, in a file of its own, kept across a new AiControl, and "
           "replaced by makeNewToken(), after which the old one is refused")
{
    Fixture fixture;
    const auto file = AiControl::getTokenFile (fixture.temporary.folder);
    CHECK (file.getFileName() == "ai-control-token.txt");

    fixture.turnOn();
    const auto token = fixture.control->getToken();
    CHECK (token.length() == 64);
    CHECK (token.containsOnly ("0123456789abcdef"));
    REQUIRE (file.existsAsFile());
    CHECK (file.loadFileAsString() == token);

    // The settings hold no part of it.
    CHECK_FALSE (fixture.settings.get (Settings::aiControlTools).contains (token));

#if ! JUCE_WINDOWS
    // Readable and writable by its user alone.
    struct stat info {};
    REQUIRE (::stat (file.getFullPathName().toRawUTF8(), &info) == 0);
    CHECK ((info.st_mode & 0777) == 0600);
#endif

    // The setup an MCP client's settings take: the address and the token.
    const auto setup = phazite::readJson (fixture.control->getClientSetup().toStdString());
    REQUIRE (setup.value.has_value());
    const auto* server = setup.value->find ("mcpServers")->find ("phazite");
    REQUIRE (server != nullptr);
    CHECK (server->find ("type")->asText() == juce::String ("http"));
    CHECK (server->find ("url")->asText() == fixture.control->getAddress());
    CHECK (server->find ("headers")->find ("Authorization")->asText() == "Bearer " + token);

    // A new AiControl reads it again.
    fixture.control = nullptr;
    fixture.makeControl();
    CHECK (fixture.control->getToken() == token);
    REQUIRE (fixture.control->getState() == AiControl::State::listening); // the settings still say on

    const auto port = fixture.control->getPort();
    {
        HttpTestClient client (port);
        CHECK (initialize (client, port, token).isNotEmpty());
    }

    fixture.control->makeNewToken();
    const auto replaced = fixture.control->getToken();
    CHECK (replaced.length() == 64);
    CHECK (replaced != token);
    CHECK (file.loadFileAsString() == replaced);

    HttpTestClient client (port);
    const auto refused = client.ask (makePost (port, token, R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})"));
    REQUIRE (refused.has_value());
    CHECK (refused->status == 401);
    CHECK (client.closesByServer()); // a refusal closes its connection
    HttpTestClient again (port);
    CHECK (initialize (again, port, replaced).isNotEmpty());

    // A token file someone damaged is no token: turned on again, a new one is made.
    fixture.control = nullptr;
    REQUIRE (file.replaceWithText ("not a token"));
    fixture.settings.set (Settings::aiControl, false);
    fixture.makeControl();
    CHECK (fixture.control->getToken().isEmpty());
    fixture.turnOn();
    CHECK (fixture.control->getToken().length() == 64);
}

TEST_CASE ("A client over a socket initializes, lists the tools and calls one, which runs on the message thread through the "
           "hook with the client's name and the arguments, its result coming back; its DELETE reaches the session-ended hook")
{
    Fixture fixture;
    fixture.turnOn();
    const auto port = fixture.control->getPort();
    const auto token = fixture.control->getToken();

    juce::String session;
    std::optional<phazite::test::HttpTestAnswer> initialized, listed, called, deleted;

    {
        ClientThread client (
            [&]
            {
                HttpTestClient http (port);
                session = initialize (http, port, token, "Fake Client");
                initialized = http.ask (makePost (port, token, R"({"jsonrpc":"2.0","method":"notifications/initialized"})", session));
                listed = http.ask (makePost (port, token, R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})", session));
                called = http.ask (makePost (
                    port, token,
                    R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"track_set_mute","arguments":{"track":4}}})",
                    session));
                deleted = http.ask ("DELETE /mcp HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string (port) + "\r\nAuthorization: Bearer "
                                    + token.toStdString() + "\r\nMcp-Session-Id: " + session.toStdString() + "\r\n\r\n");
            });
        REQUIRE (client.finishes());
    }

    CHECK (session.length() == 32);
    REQUIRE (initialized.has_value());
    CHECK (initialized->status == 202);

    REQUIRE (listed.has_value());
    const auto tools = readBody (*listed);
    REQUIRE (tools.find ("result") != nullptr);
    CHECK (tools.find ("result")->find ("tools")->size() == 1);

    REQUIRE (fixture.calls.size() == 1);
    CHECK (fixture.calls[0].client.name == "Fake Client");
    CHECK (fixture.calls[0].client.version == "1.0");
    CHECK (fixture.calls[0].client.session == session);
    CHECK (fixture.calls[0].commandID == "track.setMute");
    CHECK (phazite::writeJson (fixture.calls[0].arguments) == R"({"track":4})");

    REQUIRE (called.has_value());
    CHECK (called->status == 200);
    const auto result = readBody (*called);
    CHECK (phazite::writeJson (*result.find ("result")->find ("structuredContent")) == R"({"muted":true})");
    CHECK (result.find ("result")->find ("isError")->asBoolean() == false);

    REQUIRE (deleted.has_value());
    CHECK (deleted->status == 200);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&fixture] { return fixture.ended.size() == 1; }));
    CHECK (fixture.ended[0].name == "Fake Client");
    CHECK (fixture.ended[0].session == session);
    CHECK (fixture.control->countSessions() == 0);
}

TEST_CASE ("Without the app's hook a call is refused, never run through the registry on the song as it is")
{
    Fixture fixture;
    fixture.control->callTool = nullptr;
    fixture.turnOn();
    const auto port = fixture.control->getPort();
    const auto token = fixture.control->getToken();
    std::optional<phazite::test::HttpTestAnswer> refused;

    {
        ClientThread client (
            [&]
            {
                HttpTestClient http (port);
                const auto session = initialize (http, port, token);
                refused = http.ask (makePost (
                    port, token, R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"track_set_mute"}})", session));
            });
        REQUIRE (client.finishes());
    }

    CHECK (fixture.calls.empty());
    REQUIRE (refused.has_value());
    const auto body = readBody (*refused);
    CHECK (body.find ("result")->find ("isError")->asBoolean() == true);
    CHECK ((*body.find ("result")->find ("content"))[0].find ("text")->asText() == juce::String ("AI Control isn't ready."));
}

TEST_CASE ("A call the message thread doesn't answer in time fails, and one whose message thread didn't run it never runs")
{
    Fixture fixture;
    fixture.turnOn();
    fixture.control->setCallTimeout (200);
    const auto port = fixture.control->getPort();
    const auto token = fixture.control->getToken();
    const auto call = std::string (R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"track_set_mute"}})");

    // The message thread runs it, but the hook never calls done.
    fixture.answers = false;
    std::optional<phazite::test::HttpTestAnswer> late;

    {
        ClientThread client (
            [&]
            {
                HttpTestClient http (port);
                const auto session = initialize (http, port, token);
                late = http.ask (makePost (port, token, call, session));
            });
        REQUIRE (client.finishes());
    }

    CHECK (fixture.calls.size() == 1);
    REQUIRE (late.has_value());
    const auto failed = readBody (*late);
    CHECK (failed.find ("result")->find ("isError")->asBoolean() == true);
    CHECK ((*failed.find ("result")->find ("content"))[0].find ("text")->asText()->contains ("two minutes"));

    // Its done, called after, changes nothing.
    REQUIRE (fixture.kept.size() == 1);
    fixture.kept[0](CommandResult::success());

    // The message thread runs nothing while the client waits: the call fails, and never runs after.
    fixture.answers = true;
    std::atomic<bool> finished { false };
    std::optional<phazite::test::HttpTestAnswer> unrun;

    std::thread client (
        [&]
        {
            HttpTestClient http (port);
            const auto session = initialize (http, port, token);
            unrun = http.ask (makePost (port, token, call, session));
            finished = true;
        });

    // The message loop doesn't run meanwhile.
    const auto end = juce::Time::getMillisecondCounterHiRes() + phazite::test::hangTimeout;

    while (! finished.load() && juce::Time::getMillisecondCounterHiRes() < end)
        juce::Thread::sleep (1);

    CHECK (finished.load());

    client.join();
    phazite::test::dispatchPendingMessages();
    CHECK (fixture.calls.size() == 1);
    REQUIRE (unrun.has_value());
    CHECK (readBody (*unrun).find ("result")->find ("isError")->asBoolean() == true);
}

TEST_CASE ("AI Control destroyed during a call answers it with a failure, or closes its connection, and ends every thread")
{
    Fixture fixture;
    fixture.turnOn();
    fixture.answers = false;
    const auto port = fixture.control->getPort();
    const auto token = fixture.control->getToken();

    std::atomic<bool> finished { false };
    std::optional<phazite::test::HttpTestAnswer> answer;

    std::thread client (
        [&]
        {
            HttpTestClient http (port);
            const auto session = initialize (http, port, token);
            answer = http.ask (
                makePost (port, token, R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"track_set_mute"}})", session));
            finished = true;
        });

    REQUIRE (phazite::test::dispatchMessagesUntil ([&fixture] { return fixture.calls.size() == 1; }));

    fixture.control = nullptr;
    CHECK (fixture.ended.empty()); // not told as it goes

    REQUIRE (phazite::test::dispatchMessagesUntil ([&finished] { return finished.load(); }));
    client.join();

    if (answer.has_value())
    {
        const auto body = readBody (*answer);
        CHECK (body.find ("result")->find ("isError")->asBoolean() == true);
    }

    // Its done, called after it is gone, does nothing.
    REQUIRE (fixture.kept.size() == 1);
    fixture.kept[0](CommandResult::success());
    phazite::test::dispatchPendingMessages();
}

TEST_CASE ("A new port makes a new token, on or off, so that a program that held the old port caught nothing that opens it")
{
    Fixture fixture;
    fixture.turnOn();
    const auto file = AiControl::getTokenFile (fixture.temporary.folder);
    const auto first = fixture.control->getToken();

    const auto port = findFreePort();
    fixture.settings.set (Settings::aiControlPort, port);
    REQUIRE (fixture.control->getState() == AiControl::State::listening);
    const auto second = fixture.control->getToken();
    CHECK (second.length() == 64);
    CHECK (second != first);
    CHECK (file.loadFileAsString() == second);

    HttpTestClient client (port);
    const auto refused = client.ask (makePost (port, first, R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})"));
    REQUIRE (refused.has_value());
    CHECK (refused->status == 401);

    // Off, too; the same port set again makes none.
    fixture.settings.set (Settings::aiControl, false);
    fixture.settings.set (Settings::aiControlPort, findFreePort());
    const auto third = fixture.control->getToken();
    CHECK (third != second);
    CHECK (file.loadFileAsString() == third);
    fixture.settings.set (Settings::aiControlPort, fixture.settings.get (Settings::aiControlPort));
    CHECK (fixture.control->getToken() == third);
}

TEST_CASE ("A token that can't be stored is none: AI Control doesn't listen, and says why, even while off, until one is stored")
{
    phazite::test::TemporaryFolder temporary;
    Settings settings;
    phazite::CommandRegistry registry;

    // Its folder's place taken by a file, so that the folder can't be made.
    const auto folder = temporary.folder.getChildFile ("data");
    REQUIRE (folder.replaceWithText ("a file, not a folder"));

    settings.set (Settings::aiControlPort, findFreePort());
    AiControl control (settings, registry, folder);
    settings.set (Settings::aiControl, true);
    CHECK (control.getState() == AiControl::State::failed);
    CHECK (control.getWhyNot().contains (AiControl::getTokenFile (folder).getFullPathName()));
    CHECK (control.getToken().isEmpty());
    CHECK (control.getAddress().isEmpty());

    juce::StreamingSocket socket;
    CHECK_FALSE (socket.connect ("127.0.0.1", juce::roundToInt (settings.get (Settings::aiControlPort)), phazite::test::refusedWithin));

    // Off, it still says so; makeNewToken() fails the same.
    settings.set (Settings::aiControl, false);
    CHECK (control.getState() == AiControl::State::failed);
    control.makeNewToken();
    CHECK (control.getState() == AiControl::State::failed);
    CHECK (control.getToken().isEmpty());

    // The folder free again: a new token is stored, and turned on, it listens.
    REQUIRE (folder.deleteFile());
    control.makeNewToken();
    CHECK (control.getToken().length() == 64);
    CHECK (control.getState() == AiControl::State::off);
    settings.set (Settings::aiControl, true);
    REQUIRE (control.getState() == AiControl::State::listening);

    // Its folder lost while it listens: a new token that can't be stored stops it, and the old one opens nothing.
    const auto port = control.getPort();
    const auto old = control.getToken();
    REQUIRE (folder.deleteRecursively());
    REQUIRE (folder.replaceWithText ("a file again"));
    control.makeNewToken();
    CHECK (control.getState() == AiControl::State::failed);
    CHECK (control.getToken().isEmpty());
    CHECK (control.getClientSetup().contains ("Bearer \""));
    CHECK_FALSE (control.getClientSetup().contains (old));
    juce::StreamingSocket late;
    CHECK_FALSE (late.connect ("127.0.0.1", port, phazite::test::refusedWithin));
}

TEST_CASE ("A request refused for its Host, its token or its path closes its connection, so that refused clients can't keep "
           "the one with the token out; a head is refused before its body, and one taken is told to go on")
{
    Fixture fixture;
    fixture.turnOn();
    const auto port = fixture.control->getPort();
    const auto token = fixture.control->getToken();
    const auto ping = std::string (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})");

    // As many as the server serves at once, each refused: each closed after its answer.
    std::vector<std::unique_ptr<HttpTestClient>> refused;

    for (int i = 0; i < 8; ++i)
    {
        auto& client = *refused.emplace_back (std::make_unique<HttpTestClient> (port));
        REQUIRE (client.connected);
        auto request = makePost (port, i % 2 == 0 ? juce::String ("wrong") : token, ping);

        if (i % 4 == 1)
            request.replace (request.find ("127.0.0.1:"), 9, "localhost");
        else if (i % 4 == 3)
            request.replace (request.find ("/mcp"), 4, "/other");

        const auto answer = client.ask (request);
        REQUIRE (answer.has_value());
        CHECK ((answer->status == 401 || answer->status == 403 || answer->status == 404));
        CHECK (answer->getHeader ("connection") == "close");
        CHECK (client.closesByServer());
    }

    REQUIRE (phazite::test::dispatchMessagesUntil ([&fixture] { return fixture.control->countConnections() == 0; }));

    HttpTestClient allowed (port);
    CHECK (initialize (allowed, port, token).isNotEmpty());

    // A head with the wrong token and a large body to come is refused before the body; the right one is told to send it.
    HttpTestClient early (port);
    REQUIRE (early.send ("POST /mcp HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string (port)
                         + "\r\nAuthorization: Bearer wrong\r\nExpect: 100-continue\r\nContent-Length: 4000000\r\n\r\n"));
    const auto refusal = early.receive();
    REQUIRE (refusal.has_value());
    CHECK (refusal->status == 401);
    CHECK (early.closesByServer());

    HttpTestClient going (port);
    const auto body = std::string (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})");
    REQUIRE (going.send ("POST /mcp HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string (port) + "\r\nAuthorization: Bearer "
                         + token.toStdString() + "\r\nExpect: 100-continue\r\nContent-Length: " + std::to_string (body.size())
                         + "\r\n\r\n"));
    const auto interim = going.receive();
    REQUIRE (interim.has_value());
    CHECK (interim->status == 100);
    REQUIRE (going.send (body));
    const auto answer = going.receive();
    REQUIRE (answer.has_value());
    CHECK (answer->status == 200);
}

TEST_CASE ("Turned off while a call waits on the message thread, the call is answered at once with a failure, and nothing of it "
           "runs after: not a call begun, whose done is then ignored, nor one not yet begun")
{
    Fixture fixture;
    fixture.turnOn();
    fixture.answers = false;
    const auto port = fixture.control->getPort();
    const auto token = fixture.control->getToken();
    const auto call = std::string (R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"track_set_mute"}})");

    const auto isStopped = [] (const std::optional<phazite::test::HttpTestAnswer>& answer)
    {
        if (! answer.has_value() || answer->status != 200)
            return false;

        const auto body = readBody (*answer);
        const auto* result = body.find ("result");
        return result != nullptr && result->find ("isError")->asBoolean() == true
               && (*result->find ("content"))[0].find ("text")->asText()->contains ("turned off");
    };

    // Begun: the hook holds its done.
    {
        std::optional<phazite::test::HttpTestAnswer> answer;
        ClientThread client (
            [&]
            {
                HttpTestClient http (port);
                const auto session = initialize (http, port, token);
                answer = http.ask (makePost (port, token, call, session));
            });

        REQUIRE (phazite::test::dispatchMessagesUntil ([&fixture] { return fixture.kept.size() == 1; }));
        fixture.settings.set (Settings::aiControl, false);
        REQUIRE (client.finishes());
        CHECK (isStopped (answer));

        fixture.kept[0](CommandResult::success()); // too late: nothing to answer
        phazite::test::dispatchPendingMessages();
        CHECK (fixture.calls.size() == 1);
    }

    // Not yet begun: posted to a message thread that hasn't run it.
    fixture.turnOn();
    const auto again = fixture.control->getPort();
    const auto newToken = fixture.control->getToken();
    std::atomic<bool> finished { false };
    std::optional<phazite::test::HttpTestAnswer> answer;

    std::thread client (
        [&]
        {
            HttpTestClient http (again);
            const auto session = initialize (http, again, newToken);
            answer = http.ask (makePost (again, newToken, call, session));
            finished = true;
        });

    // The message loop doesn't run meanwhile.
    const auto end = juce::Time::getMillisecondCounterHiRes() + phazite::test::hangTimeout;

    while (fixture.control->countCallsWaiting() == 0 && juce::Time::getMillisecondCounterHiRes() < end)
        juce::Thread::sleep (1);

    REQUIRE (fixture.control->countCallsWaiting() == 1);
    fixture.settings.set (Settings::aiControl, false);

    while (! finished.load() && juce::Time::getMillisecondCounterHiRes() < end)
        juce::Thread::sleep (1);

    client.join();
    CHECK (isStopped (answer));
    phazite::test::dispatchPendingMessages();
    CHECK (fixture.calls.size() == 1); // the posted call never ran
    CHECK (fixture.control->countCallsWaiting() == 0);
}
