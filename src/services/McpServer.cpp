// SPDX-License-Identifier: AGPL-3.0-or-later
#include "McpServer.h"
#include "model/engine/AppInfo.h"

#include <random>

#include <PhaziteText/services.h>

namespace phazite
{
namespace words = ::phazite::text::services::aiControl;

// not user text in the block below: JSON-RPC's and the Model Context Protocol's names, codes and header names
namespace
{
    constexpr int parseError = -32700, invalidRequest = -32600, methodNotFound = -32601, invalidParams = -32602;
    constexpr int badSession = -32000, sessionNotFound = -32001; // as the protocol's own servers answer those
    constexpr int maxClientText = 256;                           // the most characters kept of a client's name, title or version

    constexpr const char* json = "application/json";

    HttpResponse answerJson (int status, const CommandValue& message)
    {
        return HttpResponse::make (status, writeJson (message), json);
    }

    HttpResponse rpcError (int status, const CommandValue& id, int code, const juce::String& message)
    {
        auto error = CommandValue::makeRecord();
        error.set ("code", code);
        error.set ("message", message);

        auto answer = CommandValue::makeRecord();
        answer.set ("jsonrpc", "2.0");
        answer.set ("id", id);
        answer.set ("error", std::move (error));
        return answerJson (status, answer);
    }

    HttpResponse rpcResult (const CommandValue& id, CommandValue result)
    {
        auto answer = CommandValue::makeRecord();
        answer.set ("jsonrpc", "2.0");
        answer.set ("id", id);
        answer.set ("result", std::move (result));
        return answerJson (200, answer);
    }

    // A request's id, as JSON-RPC has it: text or a whole number (never null, as the Model Context Protocol asks).
    bool isRequestID (const CommandValue& id)
    {
        using Kind = CommandValue::Kind;
        return id.getKind() == Kind::text || id.getKind() == Kind::integer || (id.getKind() == Kind::number && id.asInteger().has_value());
    }

    juce::String readClientText (const CommandValue* info, const char* name)
    {
        if (info == nullptr || ! info->isRecord())
            return {};

        const auto* value = info->find (name);
        const auto text = value != nullptr ? value->asText() : std::nullopt;
        return text.has_value() ? text->substring (0, maxClientText) : juce::String();
    }
} // namespace

//==============================================================================
juce::String makeSecretHex (int digits)
{
    static constexpr char hex[] = "0123456789abcdef";
    std::random_device source; // the operating system's secure source on MSVC and libstdc++
    juce::String text;
    text.preallocateBytes ((size_t) digits + 1);

    while (text.length() < digits)
    {
        auto bits = source();

        for (int i = 0; i < 8 && text.length() < digits; ++i, bits >>= 4)
            text << hex[bits & 0xf];
    }

    return text;
}

bool isSameSecret (std::string_view expected, std::string_view given) noexcept
{
    // Every byte of the expected one compared, whatever came before; the given one's length, which its sender knows, alone
    // decides anything else.
    unsigned difference = expected.size() == given.size() ? 0u : 1u;

    for (std::size_t i = 0; i < expected.size(); ++i)
        difference |= (unsigned) (unsigned char) expected[i] ^ (i < given.size() ? (unsigned) (unsigned char) given[i] : 0u);

    return difference == 0 && ! expected.empty();
}

//==============================================================================
McpServer::McpServer (GetTools tools, CallTool call, SessionEnded ended)
    : getTools (std::move (tools)),
      callTool (std::move (call)),
      sessionEnded (std::move (ended))
{
    jassert (getTools != nullptr && callTool != nullptr);
}

const juce::StringArray& McpServer::getProtocolVersions()
{
    static const juce::StringArray versions { "2025-11-25", "2025-06-18", "2025-03-26" }; // not user text: the protocol's revisions
    return versions;
}

void McpServer::setPort (int newPort)
{
    const std::lock_guard held (lock);
    port = newPort;
}

void McpServer::setToken (const juce::String& newToken)
{
    const std::lock_guard held (lock);
    token = newToken;
}

int McpServer::countSessions() const
{
    const std::lock_guard held (lock);
    return (int) sessions.size();
}

void McpServer::endSessions()
{
    std::map<juce::String, Session> ended;

    {
        const std::lock_guard held (lock);
        ended.swap (sessions);
    }

    if (sessionEnded != nullptr)
        for (const auto& [id, session] : ended)
            sessionEnded (session.client);
}

bool McpServer::isFromHere (const HttpRequest& request) const
{
    int listening = 0;

    {
        const std::lock_guard held (lock);
        listening = port;
    }

    if (listening <= 0)
        return false;

    // 127.0.0.1 alone, as the setup Copy Setup gives names it, never localhost: a client given localhost may try ::1 first,
    // where Phazite doesn't listen and another program could, and take the token.
    // not user text in the block below: this computer's address, as a Host and an Origin name it
    const auto here = "127.0.0.1:" + juce::String (listening);
    const auto host = request.getHeader ("host");

    if (! host.has_value() || *host != here)
        return false;

    // A browser sends the page's Origin with every request a page makes: none but this server's own is taken, so that no web
    // page reaches it, even through a name of its own that it points at 127.0.0.1 (nor a page with no origin: "null").
    if (request.countHeader ("origin") == 0)
        return true;

    const auto origin = request.getHeader ("origin");
    return origin.has_value() && *origin == "http://" + here;
}

bool McpServer::hasToken (const HttpRequest& request) const
{
    const auto authorization = request.getHeader ("authorization");

    if (! authorization.has_value() || ! authorization->startsWithIgnoreCase ("Bearer ")) // not user text: HTTP's scheme
        return false;

    const auto given = authorization->substring (7).trim().toStdString();
    std::string expected;

    {
        const std::lock_guard held (lock);
        expected = token.toStdString();
    }

    return isSameSecret (expected, given);
}

std::optional<HttpResponse> McpServer::checkHead (const HttpRequest& request) const
{
    // A refusal closes its connection, so that requests that are refused can't hold the server's few connections from the
    // client that is let in.
    if (! isFromHere (request))
    {
        const auto text = juce::String (words::notFromHere).toStdString();
        auto refused = HttpResponse::make (403, text, "text/plain; charset=utf-8"); // not user text: a media type
        refused.close = true;
        return refused;
    }

    if (! hasToken (request))
    {
        auto refused = HttpResponse::make (401);
        refused.headers.emplace_back ("WWW-Authenticate", "Bearer"); // not user text: HTTP's header and scheme
        refused.close = true;
        return refused;
    }

    if (request.getPath() != path)
    {
        auto refused = HttpResponse::make (404);
        refused.close = true;
        return refused;
    }

    if (request.method != "POST" && request.method != "DELETE")
    {
        // GET would open an event stream, which this server doesn't send: its tools never change and it asks the client nothing.
        auto refused = HttpResponse::make (405);
        refused.headers.emplace_back ("Allow", "POST, DELETE"); // not user text: HTTP's header and methods
        return refused;
    }

    return std::nullopt;
}

HttpResponse McpServer::handle (const HttpRequest& request)
{
    if (auto refused = checkHead (request))
        return std::move (*refused);

    return request.method == "POST" ? handlePost (request) : handleDelete (request);
}

HttpResponse McpServer::handlePost (const HttpRequest& request)
{
    const auto read = readJson (request.body, { .maxBytes = maxMessageBytes, .maxDepth = 64, .maxItems = 1 << 16 });

    if (! read.value.has_value())
        return rpcError (400, {}, parseError, read.error);

    const auto& message = *read.value;

    if (message.isList())
        return rpcError (400, {}, invalidRequest, words::oneMessage);

    const auto* version = message.isRecord() ? message.find ("jsonrpc") : nullptr;

    if (version == nullptr || version->asText() != juce::String ("2.0"))
        return rpcError (400, {}, invalidRequest, words::notJsonRpc);

    // A request (a method and an id), a notification (a method alone), or the client's answer (an id with a result or an error).
    const auto* method = message.find ("method");
    const auto* id = message.find ("id");
    const auto* params = message.find ("params");
    const auto methodName = method != nullptr ? method->asText() : std::nullopt;

    if (method != nullptr)
    {
        if (! methodName.has_value() || (id != nullptr && ! isRequestID (*id)))
            return rpcError (400, {}, invalidRequest, words::notJsonRpc);

        if (id != nullptr && *methodName == "initialize")
            return initialize (*id, params);
    }
    else if (id == nullptr || (message.find ("result") == nullptr && message.find ("error") == nullptr))
    {
        return rpcError (400, {}, invalidRequest, words::notJsonRpc);
    }

    const auto answerID = id != nullptr && method != nullptr ? *id : CommandValue();

    // Every later message, in its session, in a revision of the protocol this server speaks.
    const auto sessionID = request.getHeader ("mcp-session-id");

    if (! sessionID.has_value())
        return rpcError (400, answerID, badSession, words::noSession);

    AiClient client;

    {
        const std::lock_guard held (lock);
        const auto found = sessions.find (*sessionID);

        if (found == sessions.end())
        {
            auto ended = rpcError (404, answerID, sessionNotFound, words::sessionEnded);
            ended.close = true; // as every 404: a client that is let in opens another
            return ended;
        }

        found->second.lastUsed = ++uses;
        client = found->second.client;
    }

    const auto protocol = request.countHeader ("mcp-protocol-version") == 0
                              ? std::optional<juce::String> (getProtocolVersions().strings.getLast())
                              : request.getHeader ("mcp-protocol-version");

    if (! protocol.has_value() || ! getProtocolVersions().contains (*protocol))
        return rpcError (400, answerID, badSession,
                         words::unknownVersion (protocol.value_or (juce::String()), getProtocolVersions().joinIntoString (", ")));

    // Notifications (initialized, cancelled, any other) and the client's answers are taken, unanswered.
    if (method == nullptr || id == nullptr)
        return HttpResponse::make (202);

    if (*methodName == "ping")
        return rpcResult (*id, CommandValue::makeRecord());

    if (*methodName == "tools/list")
        return rpcResult (*id, listTools()); // every tool at once: a cursor is passed over

    if (*methodName == "tools/call")
        return answerCall (client, *id, params);

    return rpcError (200, *id, methodNotFound, words::unknownMethod (*methodName));
}

HttpResponse McpServer::handleDelete (const HttpRequest& request)
{
    const auto sessionID = request.getHeader ("mcp-session-id");

    if (! sessionID.has_value())
        return HttpResponse::make (400);

    std::optional<AiClient> ended;

    {
        const std::lock_guard held (lock);

        if (const auto found = sessions.find (*sessionID); found != sessions.end())
        {
            ended = found->second.client;
            sessions.erase (found);
        }
    }

    if (! ended.has_value())
    {
        auto unknown = HttpResponse::make (404);
        unknown.close = true; // as every 404
        return unknown;
    }

    if (sessionEnded != nullptr)
        sessionEnded (*ended);

    return HttpResponse::make (200);
}

// not user text in the block below: the Model Context Protocol's names
HttpResponse McpServer::initialize (const CommandValue& id, const CommandValue* params)
{
    // The revision the client asked for, where this server speaks it; else the newest, which the client may refuse.
    const auto* asked = params != nullptr && params->isRecord() ? params->find ("protocolVersion") : nullptr;
    const auto askedVersion = asked != nullptr ? asked->asText() : std::nullopt;
    const auto version =
        askedVersion.has_value() && getProtocolVersions().contains (*askedVersion) ? *askedVersion : getProtocolVersions()[0];

    const auto* info = params != nullptr && params->isRecord() ? params->find ("clientInfo") : nullptr;
    Session session;
    session.client = { .session = makeSecretHex (32),
                       .name = readClientText (info, "name"),
                       .title = readClientText (info, "title"),
                       .version = readClientText (info, "version") };
    session.protocolVersion = version;
    std::optional<AiClient> pushedOut;

    {
        const std::lock_guard held (lock);

        if ((int) sessions.size() >= maxSessions)
        {
            auto oldest = sessions.begin();

            for (auto it = sessions.begin(); it != sessions.end(); ++it)
                if (it->second.lastUsed < oldest->second.lastUsed)
                    oldest = it;

            pushedOut = oldest->second.client;
            sessions.erase (oldest);
        }

        session.lastUsed = ++uses;
        sessions.emplace (session.client.session, session);
    }

    if (pushedOut.has_value() && sessionEnded != nullptr)
        sessionEnded (*pushedOut);

    auto tools = CommandValue::makeRecord();
    tools.set ("listChanged", false);
    auto capabilities = CommandValue::makeRecord();
    capabilities.set ("tools", std::move (tools));

    auto server = CommandValue::makeRecord();
    server.set ("name", "phazite"); // not user text: the server's name, by which clients know it
    server.set ("title", appName);
    server.set ("version", getVersionString());

    auto result = CommandValue::makeRecord();
    result.set ("protocolVersion", version);
    result.set ("capabilities", std::move (capabilities));
    result.set ("serverInfo", std::move (server));
    result.set ("instructions", juce::String (words::instructions));

    auto answer = rpcResult (id, std::move (result));
    answer.headers.emplace_back ("Mcp-Session-Id", session.client.session);
    return answer;
}

CommandValue McpServer::listTools() const
{
    auto list = CommandValue::makeList();

    if (const auto tools = getTools())
        for (const auto& tool : *tools)
            list.add (tool.toJson());

    auto result = CommandValue::makeRecord();
    result.set ("tools", std::move (list));
    return result;
}

HttpResponse McpServer::answerCall (const AiClient& client, const CommandValue& id, const CommandValue* params)
{
    if (params == nullptr || ! params->isRecord())
        return rpcError (200, id, invalidParams, words::paramsNotObject);

    const auto* nameValue = params->find ("name");
    const auto name = nameValue != nullptr ? nameValue->asText() : std::nullopt;

    if (! name.has_value())
        return rpcError (200, id, invalidParams, words::noToolName);

    const auto tools = getTools();
    const auto* tool = tools != nullptr ? findAiTool (*tools, *name) : nullptr;

    if (tool == nullptr)
        return rpcError (200, id, invalidParams, words::unknownTool (*name));

    const auto* given = params->find ("arguments");

    if (given != nullptr && ! given->isRecord() && ! given->isNone())
        return rpcError (200, id, invalidParams, words::argumentsNotObject);

    // The command's failure is the tool's, with its why, for the model to read and correct itself; never a JSON-RPC error.
    const auto result = callTool (client, *tool, given != nullptr ? *given : CommandValue());

    auto text = CommandValue::makeRecord();
    text.set ("type", "text");

    auto answer = CommandValue::makeRecord();

    if (result.ok)
    {
        text.set ("text", juce::String::fromUTF8 (writeJson (result.value).c_str()));
        auto content = CommandValue::makeList();
        content.add (std::move (text));
        answer.set ("content", std::move (content));

        if (result.value.isRecord())
        {
            answer.set ("structuredContent", result.value);
        }
        else
        {
            auto wrapped = CommandValue::makeRecord();
            wrapped.set ("result", result.value);
            answer.set ("structuredContent", std::move (wrapped));
        }

        answer.set ("isError", false);
    }
    else
    {
        text.set ("text", result.error);
        auto content = CommandValue::makeList();
        content.add (std::move (text));
        answer.set ("content", std::move (content));
        answer.set ("isError", true);
    }

    return rpcResult (id, std::move (answer));
}
} // namespace phazite
