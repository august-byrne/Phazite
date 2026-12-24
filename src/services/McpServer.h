// SPDX-License-Identifier: AGPL-3.0-or-later
// The Model Context Protocol (https://modelcontextprotocol.io) over HTTP, as its streamable HTTP transport has it (revisions
// 2025-11-25, 2025-06-18 and 2025-03-26), for AI Control (AiControl.h): a handler of HttpServer's requests that offers an AI
// app Phazite's commands as tools (AiTools.h). Before anything else it asks where a request comes from: its Host must be
// 127.0.0.1 at the server's port, and its Origin, where it has one, http:// and the same, so that no web page reaches it
// (DNS rebinding); then for the token, as a bearer's, compared in constant time. Those refusals close their connections. Each client's session begins with initialize,
// whose answer names it (Mcp-Session-Id), and every later request carries it. A request is one JSON-RPC 2.0 message, read
// with readJson() (CommandValue.h); no batches, and no event stream (GET is refused, and the tools' list never changes).
// A pure handler, HttpRequest in and HttpResponse out, for any thread and several at once, so that the tests drive it
// without sockets.
#pragma once

#include "services/AiTools.h"
#include "services/HttpServer.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

namespace phazite
{
// An AI app's session: its id, and the app as it introduced itself (its clientInfo).
struct AiClient
{
    juce::String session {}; // 32 hexadecimal digits
    juce::String name {}, title {}, version {};
};

// Digits of hexadecimal from the operating system's source of secure random numbers (std::random_device is that on MSVC
// and with libstdc++): a session's id, AI Control's token.
juce::String makeSecretHex (int digits);

// Whether two texts are the same, in a time that depends on the expected one's length alone, so that how long a refusal
// takes tells nothing of how much of a guess was right.
bool isSameSecret (std::string_view expected, std::string_view given) noexcept;

class McpServer
{
public:
    // What a call of a tool does: runs its command with the arguments, on the request's thread, waiting for its result.
    using CallTool = std::function<CommandResult (const AiClient&, const AiTool&, const CommandValue& arguments)>;

    // The tools offered now; any thread.
    using GetTools = std::function<std::shared_ptr<const std::vector<AiTool>>()>;

    // Told of a session that ended: by the client (DELETE), by the 17th taking its place, or by endSessions().
    using SessionEnded = std::function<void (const AiClient&)>;

    McpServer (GetTools, CallTool, SessionEnded = nullptr);

    // The port its Host and Origin must name (the server's, as it listens), and the token a request must carry. Any thread.
    void setPort (int);
    void setToken (const juce::String&);

    // Answers a request; any thread, several at once.
    HttpResponse handle (const HttpRequest&);

    // What handle() refuses a request for by its head alone (where it comes from, its token, its path and its method), for
    // HttpServer to answer before the body is read; none for a head it takes. Any thread.
    std::optional<HttpResponse> checkHead (const HttpRequest&) const;

    // Ends every session, each told (as the server stops).
    void endSessions();

    int countSessions() const;

    static constexpr const char* path = "/mcp"; // not user text: the endpoint's path
    static constexpr int maxSessions = 16;      // the 17th takes the place of the one used longest ago
    static constexpr std::size_t maxMessageBytes = 4 * 1024 * 1024;

    // The protocol's revisions it speaks, the newest first: an initialize that asks for another gets the newest; a later
    // request without MCP-Protocol-Version speaks the oldest.
    static const juce::StringArray& getProtocolVersions();

private:
    struct Session
    {
        AiClient client {};
        juce::String protocolVersion {};
        std::uint64_t lastUsed = 0;
    };

    const GetTools getTools;
    const CallTool callTool;
    const SessionEnded sessionEnded;

    mutable std::mutex lock; // guards what follows, which requests on several threads read and change
    int port = 0;
    juce::String token;
    std::map<juce::String, Session> sessions;
    std::uint64_t uses = 0;

    HttpResponse handlePost (const HttpRequest&);
    HttpResponse handleDelete (const HttpRequest&);
    HttpResponse initialize (const CommandValue& id, const CommandValue* params);
    CommandValue listTools() const;
    HttpResponse answerCall (const AiClient&, const CommandValue& id, const CommandValue* params);

    bool isFromHere (const HttpRequest&) const;
    bool hasToken (const HttpRequest&) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (McpServer)
};
} // namespace phazite
