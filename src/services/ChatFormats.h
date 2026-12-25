// SPDX-License-Identifier: AGPL-3.0-or-later
// The models the Assistant (services/AssistantChat.h) may talk to, and how each one's server is spoken to: whose they are
// and where (ChatProvider), what is asked of them (a request's address, headers and JSON), and what comes back read as its
// bytes arrive (ChatAnswerReader). Four formats: Claude's Messages, OpenAI's Responses, the chat completions that LM Studio,
// Google Gemini and most other servers take, and Ollama's own chat, whose size of context a request can set. Values and
// functions alone: nothing here reaches the network (ChatExchange.h does), and what a server answers is read as anyone's
// bytes are, within limits.
#pragma once

#include "model/commands/CommandValue.h"
#include "services/AiTools.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phazite
{
enum class ChatProvider
{
    none, // the Assistant is off: nothing is sent anywhere
    ollama,
    lmStudio,
    claude,
    openAi,
    gemini,
    other // any server that takes chat completions, at an address the user gives
};

enum class ChatFormat
{
    claude,
    responses,
    completions,
    ollama
};

// What Phazite knows of a provider.
struct ChatProviderFacts
{
    ChatProvider provider = ChatProvider::none;
    const char* id = ""; // as the settings save it (Settings::assistantProvider) and its key is named
    ChatFormat format = ChatFormat::completions;
    const char* address = "";        // its API's, without a slash at its end; empty for other, whose address the user gives
    bool isLocal = false;            // a program on this computer (what it does with what it gets: ChatSetup::getReach())
    bool takesKey = false;           // whether it may ask for a key
    bool needsKey = false;           // and whether it always does
    const char* preferredModel = ""; // chosen at first where its list has it
    const char* keyPage = "";        // where its account makes a key
};

const ChatProviderFacts& getFacts (ChatProvider);
ChatProvider findChatProvider (const juce::String& id); // none for no provider's
juce::String getProviderName (ChatProvider);            // as shown: "Claude", "Ollama"

// Whether an address may be asked, with or without a key: HTTPS anywhere; plain HTTP only of this computer, or, without a
// key, of one on the local network, as anyone on the way reads what plain HTTP carries. An address with a name and a
// password in it, a query or a fragment is none. And an address as it is kept: trimmed, without a slash at its end.
bool isAllowedChatAddress (const juce::String& address, bool withKey);
juce::String tidyChatAddress (const juce::String& address);
bool isOnThisComputer (const juce::String& address);

// Whether a text can be a key: printable ASCII without spaces, as a header carries it, up to maxKeyLength.
bool isChatKey (const juce::String&);
inline constexpr int maxKeyLength = 1024;

// Who is asked: the provider at its address, with the key, for a model.
struct ChatConnection
{
    ChatProvider provider = ChatProvider::none;
    juce::String address {};
    juce::String key {};
    juce::String model {};
};

struct ChatModel
{
    juce::String id {};
    juce::String name {};   // as shown
    bool elsewhere = false; // listed by a server on this computer that runs it on another (Ollama's cloud models)
};

//==============================================================================
// The conversation, as it is sent again with each request.
struct ChatToolCall
{
    juce::String id {}, name {}; // the tool's name
    CommandValue arguments {};
    juce::String problem {}; // why its arguments couldn't be read, where they couldn't: the call isn't run
};

struct ChatToolResult
{
    juce::String id {}, name {}; // the call's
    std::string text {};         // JSON, or why it failed
    bool failed = false;
};

struct ChatMessage
{
    enum class From
    {
        user,
        model,
        tools
    };

    From from = From::user;
    juce::String text {};
    std::vector<ChatToolCall> calls {};
    std::vector<ChatToolResult> results {};

    // A model's answer as its server gave it, and whose it is (makeOrigin()): sent back whole to the same model, as what it
    // thought goes with it, and written afresh from the text and the calls for any other.
    CommandValue raw {};
    juce::String origin {};
};

// Who takes an answer back whole: its server's same model; for Claude's, every one of them, as its server leaves out itself
// what another can't read.
juce::String makeOrigin (const ChatConnection&);

// What its server is called in a sentence: the provider's name, or where another server is ("ai.example.com").
juce::String getServerName (ChatProvider, const juce::String& address);

struct ChatHttpRequest
{
    juce::String address {};
    juce::String headers {};            // a line each
    std::optional<std::string> body {}; // JSON; none for a GET
};

// The next answer asked for, streamed; and the models listed.
ChatHttpRequest makeAnswerRequest (const ChatConnection&, const juce::String& instructions, const std::vector<ChatMessage>&,
                                   const std::vector<AiTool>&);
ChatHttpRequest makeModelsRequest (const ChatConnection&);

// The models of an answer to that that can hold a conversation, as far as their names say, in the order shown: OpenAI's
// newest first, any other's as it lists them.
std::vector<ChatModel> readChatModels (ChatProvider, const CommandValue& answer);

// How many tokens of the conversation Ollama is asked to hold: its own choice for most graphics cards, 4,096, is less than
// the tools' descriptions take.
inline constexpr int ollamaContextTokens = 32768;

//==============================================================================
// A model's answer.
struct ChatAnswer
{
    enum class End
    {
        finished,
        cutShort, // at its limit of tokens: its calls aren't whole
        declined, // the provider's safeguards stopped it
        broken    // it ended before it was whole, or wasn't what the format says: why in error, where the server said
    };

    End end = End::broken;
    juce::String text {};
    std::vector<ChatToolCall> calls {};
    CommandValue raw {};
    juce::String error {};
};

// Reads an answer as its bytes come, however they are cut: tells the text it adds as it comes, and gives the whole at its
// end. One line at most maxLineBytes and the whole at most maxAnswerBytes, past which it is broken.
class ChatAnswerReader
{
public:
    explicit ChatAnswerReader (std::function<void (const juce::String&)> onText);
    virtual ~ChatAnswerReader() = default;
    static std::unique_ptr<ChatAnswerReader> make (ChatFormat, std::function<void (const juce::String&)> onText);

    void read (std::string_view bytes);
    bool isBroken() const noexcept { return broken; } // no more is worth reading
    ChatAnswer finish();                              // once, after the last byte

    static constexpr size_t maxLineBytes = 8 * 1024 * 1024, maxAnswerBytes = 64 * 1024 * 1024;

protected:
    virtual void readLine (std::string_view) = 0;     // without its line's end
    virtual void flush() {}                           // after the last line: an event no blank line ended
    virtual void readEvent (const CommandValue&) = 0; // one of the server's messages
    virtual void complete (ChatAnswer&) = 0;          // its text, calls, raw and end, where it wasn't broken

    void readJsonEvent (std::string_view);
    void addText (const juce::String&);
    void breakOff (const juce::String& why);

    std::string text; // what it added, as UTF-8

private:
    std::function<void (const juce::String&)> onText;
    std::string pending; // a line not ended yet
    size_t total = 0;
    bool broken = false;
    juce::String whyBroken;
};

// What a server says, fit to show: on one line, its first 300 characters, and never the key, should it repeat it.
juce::String tidyServerWords (const juce::String& said, const juce::String& key);

// Why a server refused (its answer's status and body, or no answer: status 0), said to the user, with the server's own words
// where they help, the key never among them.
juce::String describeChatFailure (const ChatConnection&, int status, const std::string& body, const juce::String& retryAfter);
} // namespace phazite
