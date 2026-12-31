// SPDX-License-Identifier: AGPL-3.0-or-later
// A model's server for the tests of the AI Assistant (services/ChatExchange.h, ChatSetup.h, AssistantChat.h), at a free port
// of 127.0.0.1: it takes one request after another on a thread of its own, keeps each, and answers it as the test says, its
// body in pieces, each once the client can have read the one before it, the connection held open after them where the test
// asks, until it lets the rest come; or an answer that goes on while it takes others. And what Ollama and Claude answer,
// written as they write it.
#pragma once

#include "TestHelpers.h"
#include "model/base/Utf8.h"
#include "model/commands/CommandValue.h"
#include "services/SocketWriter.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite::test
{
class ChatServer final : private juce::Thread
{
public:
    struct Request
    {
        juce::String method {}, path {}, head {}; // the head whole, its request line first
        std::string body {};

        // A header's value, or nothing.
        juce::String getHeader (const juce::String& name) const
        {
            for (const auto& line : juce::StringArray::fromLines (head))
                if (line.upToFirstOccurrenceOf (":", false, false).equalsIgnoreCase (name))
                    return line.fromFirstOccurrenceOf (":", false, false).trim();

            return {};
        }

        CommandValue readBody() const { return readJson (body).value.value_or (CommandValue()); }
    };

    struct Answer
    {
        int status = 200;
        std::vector<std::string> pieces {};
        juce::String headers {};          // more lines of its head, each with its end
        bool holds = false;               // nothing after the pieces until release(), or until the client goes
        std::vector<std::string> rest {}; // what comes then, to a client that is still there

        // Where there is one, the answer goes on after its pieces with what this gives, asked again and again on a thread of
        // its own, while others are answered: nothing for now, or none, which ends it, as the client's going does.
        std::function<std::optional<std::string>()> next {};
    };

    // Answers each request as this says, called on the server's thread, once it has read it all or, where it reads no bodies,
    // its head.
    explicit ChatServer (std::function<Answer (const Request&)> answerWith, bool readBodies = true)
        : juce::Thread ("Test model server"),
          answer (std::move (answerWith)),
          readsBodies (readBodies)
    {
        REQUIRE (listener.createListener (0, "127.0.0.1"));
        port = listener.getBoundPort();
        startThread();
    }

    ~ChatServer() override
    {
        signalThreadShouldExit();
        released.signal();

        // A connection of its own ends the wait for the next.
        juce::StreamingSocket last;
        last.connect ("127.0.0.1", port, hangTimeout);
        stopThread (-1);
        goingOn.clear();
    }

    juce::String getAddress() const { return "http://127.0.0.1:" + juce::String (port); }

    std::vector<Request> getRequests() const
    {
        const std::lock_guard held (lock);
        return requests;
    }

    int countRequests() const { return (int) getRequests().size(); }
    int countGone() const noexcept { return gone.load(); } // the clients that left while they were held

    // Lets the answer held, or the next to be, go on to its end.
    void release() { released.signal(); }

private:
    // An answer that goes on, on its connection.
    class GoingOn final : private juce::Thread
    {
    public:
        GoingOn (ChatServer& s, std::unique_ptr<juce::StreamingSocket> c, Answer a)
            : juce::Thread ("Test model server's answer"),
              server (s),
              connection (std::move (c)),
              given (std::move (a))
        {
            startThread();
        }

        ~GoingOn() override { stopThread (-1); }

    private:
        ChatServer& server;
        std::unique_ptr<juce::StreamingSocket> connection;
        Answer given;

        void run() override
        {
            // As it ends the client sees that, and what the test keeps in the answer goes.
            const auto to = std::move (connection);
            const auto next = std::exchange (given.next, nullptr);
            const auto shouldStop = [this] { return threadShouldExit(); };
            auto isThere = server.send (*to, given, shouldStop);

            while (isThere && ! threadShouldExit())
            {
                const auto more = next();
                isThere = more.has_value() && server.isThere (*to) && writeToSocket (*to, *more, hangTimeout, shouldStop);
                wait (5);
            }
        }
    };

    const std::function<Answer (const Request&)> answer;
    const bool readsBodies;
    std::vector<std::unique_ptr<GoingOn>> goingOn;
    juce::StreamingSocket listener;
    int port = 0;
    juce::WaitableEvent released;
    std::atomic<int> gone { 0 };
    mutable std::mutex lock; // guards requests
    std::vector<Request> requests;

    void run() override
    {
        while (! threadShouldExit())
        {
            std::unique_ptr<juce::StreamingSocket> connection (listener.waitForNextConnection());

            if (connection == nullptr || threadShouldExit())
                continue;

            if (auto request = readRequest (*connection))
            {
                {
                    const std::lock_guard held (lock);
                    requests.push_back (*request);
                }

                if (auto given = answer (*request); given.next != nullptr)
                    goingOn.push_back (std::make_unique<GoingOn> (*this, std::move (connection), std::move (given)));
                else
                    send (*connection, given, [this] { return threadShouldExit(); });
            }
        }
    }

    std::optional<Request> readRequest (juce::StreamingSocket& connection)
    {
        std::string bytes;

        for (;;)
        {
            if (const auto headEnd = bytes.find ("\r\n\r\n"); headEnd != std::string::npos)
            {
                Request request;
                request.head = juce::String (bytes.substr (0, headEnd));
                const auto line = juce::StringArray::fromTokens (request.head.upToFirstOccurrenceOf ("\r\n", false, false), " ", "");
                request.method = line[0];
                request.path = line[1];
                const auto length = readsBodies ? (std::size_t) request.getHeader ("Content-Length").getIntValue() : 0;

                if (bytes.size() >= headEnd + 4 + length)
                {
                    request.body = bytes.substr (headEnd + 4, length);
                    return request;
                }
            }

            char block[4096];

            if (connection.waitUntilReady (true, hangTimeout) != 1)
                return std::nullopt;

            const auto got = connection.read (block, (int) sizeof (block), false);

            if (got <= 0)
                return std::nullopt;

            bytes.append (block, (std::size_t) got);
        }
    }

    // Whether the client is there still: nothing more comes from it, so what can be read is its end.
    bool isThere (juce::StreamingSocket& connection)
    {
        const auto isGone = connection.waitUntilReady (true, 0) == 1;
        gone += isGone ? 1 : 0;
        return ! isGone;
    }

    // Whether all of it went.
    bool send (juce::StreamingSocket& connection, const Answer& given, const std::function<bool()>& shouldStop)
    {
        const auto write = [&] (std::string_view bytes) { return writeToSocket (connection, bytes, hangTimeout, shouldStop); };
        const auto head = "HTTP/1.1 " + juce::String (given.status) + " Status\r\nConnection: close\r\n" + given.headers + "\r\n";

        if (! write (head.toStdString()) || ! std::ranges::all_of (given.pieces, write))
            return false;

        while (given.holds && ! shouldStop() && ! released.wait (10))
            if (! isThere (connection))
                return false;

        return std::ranges::all_of (given.rest, write);
    }

    JUCE_DECLARE_NON_COPYABLE (ChatServer)
};

//==============================================================================
inline CommandValue makeRecordOf (std::initializer_list<std::pair<const char*, CommandValue>> members)
{
    auto made = CommandValue::makeRecord();

    for (const auto& [name, value] : members)
        made.set (name, value);

    return made;
}

inline CommandValue makeListOf (std::initializer_list<CommandValue> items)
{
    auto made = CommandValue::makeList();

    for (const auto& item : items)
        made.add (item);

    return made;
}

// Ollama's list of models, those named so running on its maker's servers.
inline ChatServer::Answer makeOllamaModels (const juce::StringArray& here, const juce::StringArray& elsewhere = {})
{
    auto models = CommandValue::makeList();

    for (const auto& name : here)
        models.add (makeRecordOf ({ { "name", name }, { "details", makeRecordOf ({ { "family", "qwen3" } }) } }));

    for (const auto& name : elsewhere)
        models.add (makeRecordOf ({ { "name", name }, { "remote_host", "https://ollama.com:443" } }));

    return { .pieces = { writeJson (makeRecordOf ({ { "models", models } })) } };
}

// Ollama's answer: its text, a line for each part, and the tools it calls, each a name and its arguments; ended by its last
// line, unless it is cut there.
using TestCall = std::pair<juce::String, CommandValue>;

inline ChatServer::Answer makeOllamaAnswer (const juce::StringArray& text, const std::vector<TestCall>& calls = {}, bool isWhole = true)
{
    ChatServer::Answer answer;
    const auto addLine = [&answer] (const CommandValue& line) { answer.pieces.push_back (writeJson (line) + "\n"); };

    for (const auto& part : text)
        addLine (makeRecordOf ({ { "message", makeRecordOf ({ { "role", "assistant" }, { "content", part } }) }, { "done", false } }));

    if (! calls.empty())
    {
        auto made = CommandValue::makeList();

        for (const auto& [name, arguments] : calls)
            made.add (makeRecordOf ({ { "function", makeRecordOf ({ { "name", name }, { "arguments", arguments } }) } }));

        addLine (makeRecordOf (
            { { "message", makeRecordOf ({ { "role", "assistant" }, { "content", "" }, { "tool_calls", made } }) }, { "done", false } }));
    }

    if (isWhole)
        addLine (makeRecordOf (
            { { "message", makeRecordOf ({ { "role", "assistant" }, { "content", "" } }) }, { "done", true }, { "done_reason", "stop" } }));

    return answer;
}

// Claude's: its text and the tools it calls, an event a piece, ended with why it stopped, or cut before its end where it
// says none.
inline ChatServer::Answer makeClaudeAnswer (const juce::String& text, const std::vector<TestCall>& calls = {},
                                            const juce::String& stopReason = "end_turn")
{
    ChatServer::Answer answer;
    const auto addEvent = [&answer] (const CommandValue& event) { answer.pieces.push_back ("data: " + writeJson (event) + "\n\n"); };
    int index = 0;
    const auto addBlock = [&] (const CommandValue& block, const CommandValue& delta)
    {
        addEvent (makeRecordOf ({ { "type", "content_block_start" }, { "index", index }, { "content_block", block } }));
        addEvent (makeRecordOf ({ { "type", "content_block_delta" }, { "index", index }, { "delta", delta } }));
        ++index;
    };

    if (text.isNotEmpty())
        addBlock (makeRecordOf ({ { "type", "text" }, { "text", "" } }), makeRecordOf ({ { "type", "text_delta" }, { "text", text } }));

    for (const auto& [name, arguments] : calls)
        addBlock (makeRecordOf ({ { "type", "tool_use" },
                                  { "id", "toolu_" + juce::String (index) },
                                  { "name", name },
                                  { "input", CommandValue::makeRecord() } }),
                  makeRecordOf ({ { "type", "input_json_delta" }, { "partial_json", toString (writeJson (arguments)) } }));

    if (stopReason.isNotEmpty())
    {
        addEvent (makeRecordOf ({ { "type", "message_delta" }, { "delta", makeRecordOf ({ { "stop_reason", stopReason } }) } }));
        addEvent (makeRecordOf ({ { "type", "message_stop" } }));
    }

    return answer;
}
} // namespace phazite::test
