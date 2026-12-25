// SPDX-License-Identifier: AGPL-3.0-or-later
// AI Control's Model Context Protocol (src/services/McpServer.h), driven without sockets: where a request comes from (Host
// and Origin, 403), the token (401), the path (404), the methods (405), sessions (400, 404, the 17th), the protocol's
// revisions, notifications and the client's answers (202), JSON-RPC's errors (-32700, -32600, -32601, -32602), the tools'
// list for each set, and a call's result, a success and a failure.
#include "TestHelpers.h"
#include "model/commands/CommandRegistry.h"
#include "model/engine/AppInfo.h"
#include "services/AiTools.h"
#include "services/McpServer.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
using phazite::AiClient;
using phazite::AiTool;
using phazite::CommandResult;
using phazite::CommandValue;
using phazite::HttpRequest;
using phazite::HttpResponse;
using phazite::McpServer;

constexpr int port = 4830;
const auto token = juce::String::repeatedString ("0123456789abcdef", 4); // a token of the right form: 64 hexadecimal digits

CommandValue readBody (const HttpResponse& response)
{
    const auto read = phazite::readJson (response.body);
    INFO (response.body);
    REQUIRE (read.value.has_value());
    return *read.value;
}

// A JSON-RPC answer's error code, or 0.
std::int64_t getErrorCode (const HttpResponse& response)
{
    const auto body = readBody (response);
    const auto* error = body.find ("error");
    return error != nullptr && error->find ("code") != nullptr ? error->find ("code")->asInteger().value_or (0) : 0;
}

// A server whose tools come from a registry of test commands, in the set the test chooses, and whose calls give back what
// the test says, as AiControl's would after the message thread ran them.
struct Mcp
{
    Mcp()
    {
        using phazite::AssistantTools;
        using Kind = CommandValue::Kind;

        registry.add ({ .id = "song.describe",
                        .name = "Describe Song",
                        .description = "Says what the song holds.",
                        .perform = [] {},
                        .readsOnly = true,
                        .assistant = AssistantTools::small });
        registry.add ({ .id = "track.setMute",
                        .name = "Mute Track",
                        .description = "Mutes a track.",
                        .perform = [] {},
                        .parameters = { { .name = "track", .kind = Kind::integer, .description = "The track.", .required = true } },
                        .assistant = AssistantTools::full });
        registry.add ({ .id = "view.zoomIn", .name = "Zoom In", .description = "Zooms in.", .perform = [] {} });

        server.setPort (port);
        server.setToken (token);
    }

    phazite::CommandRegistry registry;
    phazite::AiToolSet set = phazite::AiToolSet::small;
    std::vector<std::pair<AiClient, juce::String>> calls;
    CommandValue lastArguments;
    CommandResult nextResult = CommandResult::success();
    std::vector<AiClient> ended;

    McpServer server { [this] { return std::make_shared<const std::vector<AiTool>> (phazite::makeAiTools (registry, set)); },
                       [this] (const AiClient& client, const AiTool& tool, const CommandValue& arguments)
                       {
                           calls.emplace_back (client, tool.commandID);
                           lastArguments = arguments;
                           return nextResult;
                       },
                       [this] (const AiClient& client) { ended.push_back (client); } };

    static HttpRequest make (const juce::String& method, const std::string& body = {})
    {
        HttpRequest request;
        request.method = method;
        request.target = McpServer::path;
        request.headers = { { "host", "127.0.0.1:" + juce::String (port) },
                            { "authorization", "Bearer " + token },
                            { "content-type", "application/json" } };
        request.body = body;
        return request;
    }

    static HttpRequest post (const std::string& body, const juce::String& session = {}, const juce::String& version = {})
    {
        auto request = make ("POST", body);

        if (session.isNotEmpty())
            request.headers.emplace_back ("mcp-session-id", session);

        if (version.isNotEmpty())
            request.headers.emplace_back ("mcp-protocol-version", version);

        return request;
    }

    // A session begun as a client begins one, its id.
    juce::String initialize (const juce::String& name = "Test Client")
    {
        const auto answer =
            server.handle (post (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18",)"
                                 R"("capabilities":{},"clientInfo":{"name":")"
                                 + name.toStdString() + R"(","title":"Test","version":"1.2"}}})"));
        REQUIRE (answer.status == 200);
        const auto session = answer.getHeader ("Mcp-Session-Id");
        REQUIRE (session.has_value());
        return *session;
    }

    HttpResponse request (const juce::String& session, const std::string& method, const std::string& params = "{}", int id = 2)
    {
        return server.handle (
            post (R"({"jsonrpc":"2.0","id":)" + std::to_string (id) + R"(,"method":")" + method + R"(","params":)" + params + "}", session,
                  "2025-06-18"));
    }
};
} // namespace

//==============================================================================
TEST_CASE ("A request whose Host or Origin isn't 127.0.0.1 at the server's port, localhost too, is refused 403 and its connection "
           "closed, before its token is asked for")
{
    Mcp mcp;
    const auto initialize = std::string (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})");

    const auto withHeader = [&] (const juce::String& name, const juce::String& value)
    {
        auto request = Mcp::post (initialize);

        for (auto& header : request.headers)
            if (header.first == name)
                header.second = value;

        if (request.countHeader (name.toStdString()) == 0)
            request.headers.emplace_back (name, value);

        return mcp.server.handle (request).status;
    };

    CHECK (withHeader ("host", "127.0.0.1:4830") == 200);

    // Not localhost, which a client may try at ::1 first, where Phazite doesn't listen and another program could.
    for (const auto* host : { "localhost:4830", "LOCALHOST:4830", "127.0.0.1:4831", "127.0.0.1", "evil.example:4830",
                              "localhost.evil.example:4830", "0.0.0.0:4830", "[::1]:4830", "" })
    {
        INFO (host);
        CHECK (withHeader ("host", host) == 403);
    }

    CHECK (withHeader ("origin", "http://127.0.0.1:4830") == 200);

    // A page with no origin of its own (a sandboxed frame, a file) sends "null".
    for (const auto* origin : { "http://localhost:4830", "http://evil.example", "https://127.0.0.1:4830", "http://127.0.0.1:4831", "null",
                                "http://localhost", "http://127.0.0.1:4830/" })
    {
        INFO (origin);
        CHECK (withHeader ("origin", origin) == 403);
    }

    // The refusal says where Phazite answers, and closes the connection; checkHead() refuses it alike, before a body.
    auto elsewhere = Mcp::post (initialize);
    elsewhere.headers[0].second = "localhost:4830";
    const auto refused = mcp.server.handle (elsewhere);
    CHECK (refused.status == 403);
    CHECK (refused.close);
    CHECK (juce::String (refused.body).contains ("Copy Setup"));
    const auto checked = mcp.server.checkHead (elsewhere);
    REQUIRE (checked.has_value());
    CHECK (checked->status == 403);
    CHECK (checked->close);
    CHECK_FALSE (mcp.server.checkHead (Mcp::post (initialize)).has_value());

    // HTTP/1.0, which needs no Host, without one: refused as any request without one is.
    const auto parsed = phazite::parseHttpRequest ("POST /mcp HTTP/1.0\r\nAuthorization: Bearer " + token.toStdString()
                                                   + "\r\nContent-Length: " + std::to_string (initialize.size()) + "\r\n\r\n" + initialize);
    REQUIRE (parsed.outcome == phazite::HttpParse::Outcome::request);
    CHECK (parsed.request.http10);
    CHECK (mcp.server.handle (parsed.request).status == 403);

    // No Host, two Hosts or two Origins: refused too.
    auto request = Mcp::post (initialize);
    request.headers.erase (request.headers.begin());
    CHECK (mcp.server.handle (request).status == 403);
    request = Mcp::post (initialize);
    request.headers.emplace_back ("host", "127.0.0.1:4830");
    CHECK (mcp.server.handle (request).status == 403);
    request = Mcp::post (initialize);
    request.headers.emplace_back ("origin", "http://127.0.0.1:4830");
    request.headers.emplace_back ("origin", "http://127.0.0.1:4830");
    CHECK (mcp.server.handle (request).status == 403);

    // Before it listens (no port), nothing is from here.
    mcp.server.setPort (0);
    CHECK (withHeader ("host", "127.0.0.1:0") == 403);

    // A wrong token behind a wrong Host is still 403: where it comes from is asked first.
    mcp.server.setPort (port);
    auto both = Mcp::post (initialize);
    both.headers[0].second = "evil.example";
    both.headers[1].second = "Bearer wrong";
    CHECK (mcp.server.handle (both).status == 403);
}

TEST_CASE ("A request without the token, or with another, is refused 401 with WWW-Authenticate: Bearer")
{
    Mcp mcp;
    const auto initialize = std::string (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})");

    const auto withAuthorization = [&] (std::optional<juce::String> value)
    {
        auto request = Mcp::post (initialize);
        request.headers.erase (request.headers.begin() + 1);

        if (value.has_value())
            request.headers.emplace_back ("authorization", *value);

        return mcp.server.handle (request);
    };

    CHECK (withAuthorization ("Bearer " + token).status == 200);
    CHECK (withAuthorization ("bearer " + token).status == 200);
    CHECK (withAuthorization ("Bearer  " + token + " ").status == 200);

    for (const auto& value : { juce::String(), juce::String ("Bearer"), juce::String ("Bearer "), "Basic " + token, token,
                               "Bearer " + token.dropLastCharacters (1), "Bearer " + token + "0", "Bearer " + token.toUpperCase(),
                               "Bearer " + token.replaceCharacter ('f', 'e') })
    {
        INFO (value);
        const auto refused = withAuthorization (value);
        CHECK (refused.status == 401);
        CHECK (refused.getHeader ("WWW-Authenticate") == juce::String ("Bearer"));
        CHECK (refused.body.empty());
        CHECK (refused.close); // so that refused clients can't hold the server's connections
    }

    // Two Authorization headers, even both right: refused, as no one header says which.
    auto twice = Mcp::post (initialize);
    twice.headers.emplace_back ("authorization", "Bearer " + token);
    CHECK (mcp.server.handle (twice).status == 401);
    CHECK (mcp.server.checkHead (twice).has_value());

    const auto missing = withAuthorization (std::nullopt);
    CHECK (missing.status == 401);
    CHECK (missing.getHeader ("WWW-Authenticate") == juce::String ("Bearer"));

    // Without a token set, none is right.
    mcp.server.setToken ({});
    CHECK (withAuthorization (juce::String ("Bearer ")).status == 401);
    CHECK (withAuthorization (juce::String ("Bearer x")).status == 401);
}

TEST_CASE ("A secret is compared whole: every length, every byte")
{
    CHECK (phazite::isSameSecret ("abc", "abc"));
    CHECK_FALSE (phazite::isSameSecret ("abc", "abd"));
    CHECK_FALSE (phazite::isSameSecret ("abc", "ab"));
    CHECK_FALSE (phazite::isSameSecret ("abc", "abcd"));
    CHECK_FALSE (phazite::isSameSecret ("abc", ""));
    CHECK_FALSE (phazite::isSameSecret ("", ""));
    CHECK_FALSE (phazite::isSameSecret ("xbc", "abc"));

    const auto secret = phazite::makeSecretHex (64);
    CHECK (secret.length() == 64);
    CHECK (secret.containsOnly ("0123456789abcdef"));
    CHECK (secret != phazite::makeSecretHex (64));
    CHECK (phazite::makeSecretHex (32).length() == 32);
    CHECK (phazite::makeSecretHex (5).length() == 5);
}

TEST_CASE ("Only /mcp is served: any other path is 404; GET, OPTIONS and any other method but POST and DELETE are 405")
{
    Mcp mcp;

    for (const auto* target : { "/", "/mcp/", "/MCP", "/sse", "*", "/mcpx" })
    {
        INFO (target);
        auto request = Mcp::make ("POST", R"({"jsonrpc":"2.0","id":1,"method":"ping"})");
        request.target = target;
        const auto refused = mcp.server.handle (request);
        CHECK (refused.status == 404);
        CHECK (refused.close);
    }

    auto withQuery = Mcp::make ("POST", R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})");
    withQuery.target = "/mcp?x=1";
    CHECK (mcp.server.handle (withQuery).status == 200);

    for (const auto* method : { "GET", "OPTIONS", "PUT", "PATCH", "HEAD", "post" })
    {
        INFO (method);
        const auto refused = mcp.server.handle (Mcp::make (method));
        CHECK (refused.status == 405);
        CHECK (refused.getHeader ("Allow") == juce::String ("POST, DELETE"));
    }
}

TEST_CASE ("initialize begins a session, named in Mcp-Session-Id, speaking the revision asked for if it speaks it, else the "
           "newest; the session keeps the client as it introduced itself")
{
    Mcp mcp;
    const auto answer = mcp.server.handle (
        Mcp::post (R"({"jsonrpc":"2.0","id":"first","method":"initialize","params":{"protocolVersion":"2025-03-26","capabilities":{},)"
                   R"("clientInfo":{"name":"LM Studio","title":"LM Studio App","version":"0.4"}}})"));
    REQUIRE (answer.status == 200);
    CHECK (answer.getHeader ("Content-Type") == juce::String ("application/json"));

    const auto session = answer.getHeader ("Mcp-Session-Id");
    REQUIRE (session.has_value());
    CHECK (session->length() == 32);
    CHECK (session->containsOnly ("0123456789abcdef"));

    const auto body = readBody (answer);
    CHECK (body.find ("id")->asText() == juce::String ("first"));
    const auto& result = *body.find ("result");
    CHECK (result.find ("protocolVersion")->asText() == juce::String ("2025-03-26"));
    CHECK (phazite::writeJson (*result.find ("capabilities")) == R"({"tools":{"listChanged":false}})");
    const auto& info = *result.find ("serverInfo");
    CHECK (info.find ("name")->asText() == juce::String ("phazite"));
    CHECK (info.find ("title")->asText() == juce::String ("Phazite"));
    CHECK (info.find ("version")->asText() == phazite::getVersionString());
    CHECK (result.find ("instructions")->asText()->contains ("branch"));
    CHECK (mcp.server.countSessions() == 1);

    // Asked for one it doesn't speak, or none: the newest.
    for (const auto* params : { R"({"protocolVersion":"2024-11-05"})", R"({})", R"({"protocolVersion":7})" })
    {
        INFO (params);
        const auto other =
            mcp.server.handle (Mcp::post (R"({"jsonrpc":"2.0","id":2,"method":"initialize","params":)" + std::string (params) + "}"));
        REQUIRE (other.status == 200);
        CHECK (readBody (other).find ("result")->find ("protocolVersion")->asText() == juce::String ("2025-11-25"));
    }

    // The client as it introduced itself reaches a call, and a client's long name is cut.
    mcp.request (*session, "tools/call", R"({"name":"song_describe"})");
    REQUIRE (mcp.calls.size() == 1);
    CHECK (mcp.calls[0].first.session == *session);
    CHECK (mcp.calls[0].first.name == "LM Studio");
    CHECK (mcp.calls[0].first.title == "LM Studio App");
    CHECK (mcp.calls[0].first.version == "0.4");
    CHECK (mcp.calls[0].second == "song.describe");

    const auto longName = mcp.initialize (juce::String::repeatedString ("n", 1000));
    mcp.request (longName, "tools/call", R"({"name":"song_describe"})");
    CHECK (mcp.calls.back().first.name.length() == 256);
}

TEST_CASE ("Every later request needs its session: none is 400, one unknown or ended is 404; at most 16, the 17th taking the "
           "place of the one used longest ago, which is told it ended")
{
    Mcp mcp;
    const auto ping = std::string (R"({"jsonrpc":"2.0","id":5,"method":"ping"})");

    const auto none = mcp.server.handle (Mcp::post (ping));
    CHECK (none.status == 400);
    CHECK (getErrorCode (none) == -32000);
    CHECK (readBody (none).find ("id")->asInteger() == 5);

    const auto unknown = mcp.server.handle (Mcp::post (ping, juce::String::repeatedString ("0", 32)));
    CHECK (unknown.status == 404);
    CHECK (getErrorCode (unknown) == -32001);

    // A notification needs its session too.
    CHECK (mcp.server.handle (Mcp::post (R"({"jsonrpc":"2.0","method":"notifications/initialized"})")).status == 400);

    std::vector<juce::String> sessions;

    for (int i = 0; i < McpServer::maxSessions; ++i)
        sessions.push_back (mcp.initialize ("Client " + juce::String (i)));

    CHECK (mcp.server.countSessions() == 16);

    // The first used again, so the second is the one used longest ago.
    CHECK (mcp.server.handle (Mcp::post (ping, sessions[0])).status == 200);

    const auto seventeenth = mcp.initialize ("Seventeenth");
    CHECK (mcp.server.countSessions() == 16);
    REQUIRE (mcp.ended.size() == 1);
    CHECK (mcp.ended[0].session == sessions[1]);
    CHECK (mcp.ended[0].name == "Client 1");
    CHECK (mcp.server.handle (Mcp::post (ping, sessions[1])).status == 404);
    CHECK (mcp.server.handle (Mcp::post (ping, sessions[0])).status == 200);
    CHECK (mcp.server.handle (Mcp::post (ping, seventeenth)).status == 200);

    // Two session headers name no one session.
    auto twice = Mcp::post (ping, sessions[0]);
    twice.headers.emplace_back ("mcp-session-id", sessions[0]);
    CHECK (mcp.server.handle (twice).status == 400);

    // endSessions() ends every one, each told.
    mcp.ended.clear();
    mcp.server.endSessions();
    CHECK (mcp.ended.size() == 16);
    CHECK (mcp.server.countSessions() == 0);
    CHECK (mcp.server.handle (Mcp::post (ping, sessions[0])).status == 404);
}

TEST_CASE ("MCP-Protocol-Version on later requests: missing is the oldest revision, one it speaks is taken, any other is 400")
{
    Mcp mcp;
    const auto session = mcp.initialize();
    const auto ping = std::string (R"({"jsonrpc":"2.0","id":1,"method":"ping"})");

    CHECK (mcp.server.handle (Mcp::post (ping, session)).status == 200);

    for (const auto* version : { "2025-11-25", "2025-06-18", "2025-03-26" })
        CHECK (mcp.server.handle (Mcp::post (ping, session, version)).status == 200);

    for (const auto* version : { "2024-11-05", "2026-01-01", "latest" })
    {
        INFO (version);
        const auto refused = mcp.server.handle (Mcp::post (ping, session, version));
        CHECK (refused.status == 400);
        CHECK (readBody (refused).find ("error")->find ("message")->asText()->contains (version));
    }
}

TEST_CASE ("Notifications and the client's answers are taken with 202 and no body; ping answers {}")
{
    Mcp mcp;
    const auto session = mcp.initialize();

    for (const auto* message : { R"({"jsonrpc":"2.0","method":"notifications/initialized"})",
                                 R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":3,"reason":"stop"}})",
                                 R"({"jsonrpc":"2.0","method":"notifications/anything"})", R"({"jsonrpc":"2.0","id":9,"result":{}})",
                                 R"({"jsonrpc":"2.0","id":"x","error":{"code":-1,"message":"no"}})" })
    {
        INFO (message);
        const auto taken = mcp.server.handle (Mcp::post (message, session));
        CHECK (taken.status == 202);
        CHECK (taken.body.empty());
    }

    const auto pong = mcp.request (session, "ping");
    CHECK (pong.status == 200);
    CHECK (pong.body == R"({"jsonrpc":"2.0","id":2,"result":{}})");
}

TEST_CASE ("DELETE ends a session, which the host is told of; then it is 404, and a DELETE without one is 400")
{
    Mcp mcp;
    const auto session = mcp.initialize ("Ending");
    const auto other = mcp.initialize ("Staying");

    auto end = Mcp::make ("DELETE");
    end.headers.emplace_back ("mcp-session-id", session);
    CHECK (mcp.server.handle (end).status == 200);
    REQUIRE (mcp.ended.size() == 1);
    CHECK (mcp.ended[0].name == "Ending");
    CHECK (mcp.server.countSessions() == 1);

    CHECK (mcp.server.handle (end).status == 404);
    CHECK (mcp.request (session, "ping").status == 404);
    CHECK (mcp.request (other, "ping").status == 200);
    CHECK (mcp.server.handle (Mcp::make ("DELETE")).status == 400);
}

TEST_CASE ("A message that isn't JSON is -32700 with the reader's why; a batch or what isn't JSON-RPC 2.0 is -32600")
{
    Mcp mcp;
    const auto session = mcp.initialize();

    for (const auto* body : { "", "{", R"({"jsonrpc":"2.0",})", "nope", R"({"a":1} 2)" })
    {
        INFO (body);
        const auto refused = mcp.server.handle (Mcp::post (body, session));
        CHECK (refused.status == 400);
        CHECK (getErrorCode (refused) == -32700);
        CHECK (readBody (refused).find ("error")->find ("message")->asText() == phazite::readJson (body).error);
        CHECK (readBody (refused).find ("id")->isNone());
    }

    const auto batch = mcp.server.handle (Mcp::post (R"([{"jsonrpc":"2.0","id":1,"method":"ping"}])", session));
    CHECK (batch.status == 400);
    CHECK (getErrorCode (batch) == -32600);

    for (const auto* body : { R"(7)", R"("ping")", R"({"id":1,"method":"ping"})", R"({"jsonrpc":"1.0","id":1,"method":"ping"})",
                              R"({"jsonrpc":2,"id":1,"method":"ping"})", R"({"jsonrpc":"2.0","id":1,"method":5})",
                              R"({"jsonrpc":"2.0","id":null,"method":"ping"})", R"({"jsonrpc":"2.0","id":1.5,"method":"ping"})",
                              R"({"jsonrpc":"2.0","id":{},"method":"ping"})", R"({"jsonrpc":"2.0","id":1})", R"({"jsonrpc":"2.0"})",
                              R"({"jsonrpc":"2.0","result":{}})" })
    {
        INFO (body);
        const auto refused = mcp.server.handle (Mcp::post (body, session));
        CHECK (refused.status == 400);
        CHECK (getErrorCode (refused) == -32600);
    }
}

TEST_CASE ("A method it doesn't have is -32601; a tool not in the set, or a call without a name or with arguments that "
           "aren't an object, is -32602")
{
    Mcp mcp;
    const auto session = mcp.initialize();

    for (const auto* method : { "resources/list", "prompts/list", "tools/listx", "sampling/createMessage" })
    {
        INFO (method);
        const auto refused = mcp.request (session, method);
        CHECK (refused.status == 200);
        CHECK (getErrorCode (refused) == -32601);
        CHECK (readBody (refused).find ("id")->asInteger() == 2);
    }

    // The full set's tool isn't in the small set.
    for (const auto* params : { R"({"name":"track_set_mute","arguments":{"track":1}})", R"({"name":"view_zoom_in"})",
                                R"({"name":"song.describe"})", R"({"arguments":{}})", R"({"name":7})", R"([])", R"("x")",
                                R"({"name":"song_describe","arguments":[1]})", R"({"name":"song_describe","arguments":"x"})" })
    {
        INFO (params);
        const auto refused = mcp.request (session, "tools/call", params);
        CHECK (refused.status == 200);
        CHECK (getErrorCode (refused) == -32602);
    }

    const auto noParams = mcp.server.handle (Mcp::post (R"({"jsonrpc":"2.0","id":3,"method":"tools/call"})", session));
    CHECK (getErrorCode (noParams) == -32602);
    CHECK (mcp.calls.empty());
}

TEST_CASE ("tools/list gives every tool of the set at once, a cursor passed over")
{
    Mcp mcp;
    const auto session = mcp.initialize();

    const auto names = [&]
    {
        juce::StringArray found;
        const auto body = readBody (mcp.request (session, "tools/list", R"({"cursor":"abc"})"));
        const auto& tools = *body.find ("result")->find ("tools");

        for (int i = 0; i < tools.size(); ++i)
            found.add (*tools[i].find ("name")->asText());

        return found;
    };

    CHECK (names() == juce::StringArray { "song_describe" });

    mcp.set = phazite::AiToolSet::full;
    CHECK (names() == juce::StringArray { "song_describe", "track_set_mute" });

    const auto body = readBody (mcp.request (session, "tools/list"));
    const auto& mute = (*body.find ("result")->find ("tools"))[1];
    CHECK (phazite::writeJson (mute)
           == R"({"name":"track_set_mute","title":"Mute Track","description":"Mutes a track.","inputSchema":{"type":"object",)"
              R"("properties":{"track":{"type":"integer","description":"The track."}},"required":["track"],"additionalProperties":false},)"
              R"("annotations":{"readOnlyHint":false,"openWorldHint":false}})");
    CHECK (body.find ("result")->find ("nextCursor") == nullptr);
}

TEST_CASE ("tools/call runs the tool's command with its arguments: its value as JSON text and as structured content; its "
           "failure as isError with its why, never a JSON-RPC error")
{
    Mcp mcp;
    mcp.set = phazite::AiToolSet::full;
    const auto session = mcp.initialize();

    auto value = CommandValue::makeRecord();
    value.set ("track", 12);
    value.set ("name", juce::String::fromUTF8 ("Bass \xe2\x80\x94 low"));
    mcp.nextResult = CommandResult::success (value);

    const auto answer = mcp.request (session, "tools/call", R"({"name":"track_set_mute","arguments":{"track":3,"extra":[true]}})", 7);
    CHECK (answer.status == 200);
    REQUIRE (mcp.calls.size() == 1);
    CHECK (mcp.calls[0].second == "track.setMute");
    CHECK (phazite::writeJson (mcp.lastArguments) == R"({"track":3,"extra":[true]})");

    const auto body = readBody (answer);
    CHECK (body.find ("id")->asInteger() == 7);
    const auto& result = *body.find ("result");
    CHECK (result.find ("isError")->asBoolean() == false);
    CHECK (result.find ("structuredContent") != nullptr);
    CHECK (*result.find ("structuredContent") == value);
    const auto& content = (*result.find ("content"))[0];
    CHECK (content.find ("type")->asText() == juce::String ("text"));
    CHECK (content.find ("text")->asText() == juce::String::fromUTF8 (phazite::writeJson (value).c_str()));

    // A value that isn't a record is structured as { "result": value }; none as null; no arguments as none.
    mcp.nextResult = CommandResult::success (CommandValue (5));
    auto other = readBody (mcp.request (session, "tools/call", R"({"name":"song_describe"})"));
    CHECK (phazite::writeJson (*other.find ("result")->find ("structuredContent")) == R"({"result":5})");
    CHECK (mcp.lastArguments.isNone());

    mcp.nextResult = CommandResult::success();
    other = readBody (mcp.request (session, "tools/call", R"({"name":"song_describe","arguments":null})"));
    CHECK (phazite::writeJson (*other.find ("result")->find ("structuredContent")) == R"({"result":null})");
    CHECK (other.find ("result")->find ("content")->operator[] (0).find ("text")->asText() == juce::String ("null"));

    // A failure, with its why, for the model to read.
    mcp.nextResult = CommandResult::failure ("There is no track 3.");
    const auto failed = mcp.request (session, "tools/call", R"({"name":"track_set_mute","arguments":{"track":3}})");
    CHECK (failed.status == 200);
    const auto failedBody = readBody (failed);
    CHECK (failedBody.find ("error") == nullptr);
    const auto& failure = *failedBody.find ("result");
    CHECK (failure.find ("isError")->asBoolean() == true);
    CHECK ((*failure.find ("content"))[0].find ("text")->asText() == juce::String ("There is no track 3."));
    CHECK (failure.find ("structuredContent") == nullptr);
}
