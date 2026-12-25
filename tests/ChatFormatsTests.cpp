// SPDX-License-Identifier: AGPL-3.0-or-later
// How the AI Assistant speaks with each provider's server (services/ChatFormats.h), with no network: the addresses and the
// keys it takes; what it asks each server in that server's own JSON, a conversation begun with another model included; the
// answers read to the same text and calls wherever their bytes are cut, and each way they end; the models listed; and what
// the user is told of a failure, their key never among it.
#include "ChatServer.h"
#include "ChatStreams.h"
#include "TestHelpers.h"
#include "services/ChatFormats.h"

#include <PhaziteText/services.h>
#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
using namespace phazite::test;
using namespace std::string_view_literals;
using phazite::ChatAnswer;
using phazite::ChatAnswerReader;
using phazite::ChatConnection;
using phazite::ChatFormat;
using phazite::ChatMessage;
using phazite::ChatProvider;
using phazite::CommandValue;
namespace words = ::phazite::text::services::assistant;

constexpr ChatProvider allProviders[] { ChatProvider::ollama, ChatProvider::lmStudio, ChatProvider::claude,
                                        ChatProvider::openAi, ChatProvider::gemini,   ChatProvider::other };

ChatConnection connectTo (ChatProvider provider, const juce::String& model = "a-model")
{
    const auto& facts = phazite::getFacts (provider);
    const juce::String address (facts.address);
    return { .provider = provider,
             .address = address.isNotEmpty() ? address : juce::String ("https://ai.example.com/v1"),
             .key = facts.needsKey ? "test-key-0123" : "",
             .model = model };
}

std::vector<phazite::AiTool> makeTools()
{
    auto schema = makeRecordOf ({ { "type", "object" },
                                  { "properties", makeRecordOf ({ { "bpm", makeRecordOf ({ { "type", "number" } }) } }) },
                                  { "required", makeListOf ({ "bpm" }) },
                                  { "additionalProperties", false } });
    return { { .name = "tempo_set",
               .commandID = "tempo.set",
               .title = "Set Tempo",
               .description = "Sets the tempo.",
               .inputSchema = std::move (schema) } };
}

CommandValue bpm (int value)
{
    return makeRecordOf ({ { "bpm", value } });
}

// The user's message, an answer that calls two tools, and their results, the second a failure.
std::vector<ChatMessage> makeConversation (const juce::String& origin = {}, const CommandValue& raw = {})
{
    ChatMessage asked { .from = ChatMessage::From::user, .text = "Faster, please" };
    ChatMessage answered { .from = ChatMessage::From::model,
                           .text = "Two tries.",
                           .calls = { { .id = "a", .name = "tempo_set", .arguments = bpm (140) },
                                      { .id = "b", .name = "tempo_set", .arguments = bpm (9000) } },
                           .raw = raw,
                           .origin = origin };
    ChatMessage results { .from = ChatMessage::From::tools,
                          .results = { { .id = "a", .name = "tempo_set", .text = "{\"bpm\":140}" },
                                       { .id = "b", .name = "tempo_set", .text = "Too fast.", .failed = true } } };
    return { asked, answered, results };
}

CommandValue makeBody (const ChatConnection& connection, const std::vector<ChatMessage>& conversation)
{
    const auto request = phazite::makeAnswerRequest (connection, "Be brief.", conversation, makeTools());
    REQUIRE (request.body.has_value());
    const auto read = phazite::readJson (*request.body);
    REQUIRE (read.value.has_value());
    return *read.value;
}

CommandValue field (const CommandValue& value, const juce::String& name)
{
    const auto* found = value.find (name);
    INFO (name);
    REQUIRE (found != nullptr);
    return *found;
}
} // namespace

TEST_CASE ("Each provider of the AI Assistant has an ID and a name of its own, and one that needs a key a safe address and a page")
{
    std::set<juce::String> ids, names;

    for (const auto provider : allProviders)
    {
        const auto& facts = phazite::getFacts (provider);
        INFO (facts.id);
        CHECK (facts.provider == provider);
        CHECK (phazite::findChatProvider (facts.id) == provider);
        CHECK (ids.insert (facts.id).second);
        CHECK (names.insert (phazite::getProviderName (provider)).second);
        CHECK (phazite::isOnThisComputer (facts.address) == facts.isLocal);

        if (facts.needsKey)
        {
            CHECK (facts.takesKey);
            CHECK (juce::String (facts.address).startsWith ("https://"));
            CHECK (juce::String (facts.keyPage).startsWith ("https://"));
            CHECK (juce::String (facts.preferredModel).isNotEmpty());
        }
    }

    CHECK (phazite::findChatProvider ("none") == ChatProvider::none);
    CHECK (phazite::findChatProvider ("someone") == ChatProvider::none);
}

TEST_CASE ("A model's server is reached over HTTPS, or over plain HTTP on this computer, or without a key on the local network")
{
    using phazite::isAllowedChatAddress;

    for (const auto* safe : { "https://ai.example.com/v1", "https://ai.example.com:8443", "HTTPS://EXAMPLE.COM", "http://localhost:1234/v1",
                              "http://127.0.0.1:11434", "http://127.1.2.3", "http://[::1]:8080/v1" })
    {
        INFO (safe);
        CHECK (isAllowedChatAddress (safe, true));
        CHECK (isAllowedChatAddress (safe, false));
    }

    for (const auto* near :
         { "http://192.168.1.20:11434", "http://10.0.0.5/v1", "http://172.16.0.1", "http://studio.local:1234", "http://studio" })
    {
        INFO (near);
        CHECK_FALSE (isAllowedChatAddress (near, true));
        CHECK (isAllowedChatAddress (near, false));
    }

    for (const auto* never :
         { "", "ai.example.com", "ftp://example.com", "http://example.com/v1", "http://127.0.0.1.example.com",
           "http://127.0.0.1@example.com", "https://user:word@example.com", "https://example.com/v1?key=1", "https://example.com/#a",
           "https://", "https://exa mple.com", "https://example.com:0", "https://example.com:99999", "https://example.com:12a",
           "http://172.32.0.1", "http://8.8.8.8", "https://example.com\\@evil.com", "http://[::2]", "file:///C:/a.txt" })
    {
        INFO (never);
        CHECK_FALSE (isAllowedChatAddress (never, false));
    }

    // Other ways to write an IPv4 address, which would pass for a name on the local network: 8.8.8.8, and this computer's.
    for (const auto* number : { "http://134744072", "http://0x08080808", "http://010.1.2.3", "http://2130706433", "http://0x7f000001",
                                "http://0177.0.0.1", "http://127.1", "http://127.0.0.1.", "https://134744072", "http://studio.0x1" })
    {
        INFO (number);
        CHECK_FALSE (isAllowedChatAddress (number, false));
        CHECK_FALSE (phazite::isOnThisComputer (number));
    }

    CHECK (isAllowedChatAddress ("http://studio2", false)); // a name that has a number in it

    CHECK (phazite::tidyChatAddress ("  https://ai.example.com/v1//\n") == "https://ai.example.com/v1");
    CHECK (phazite::isOnThisComputer ("http://127.0.0.1:1234/v1"));
    CHECK_FALSE (phazite::isOnThisComputer ("https://ai.example.com"));
    CHECK (phazite::getServerName (ChatProvider::other, "https://ai.example.com/v1") == "ai.example.com");
    CHECK (phazite::getServerName (ChatProvider::other, {}) == phazite::getProviderName (ChatProvider::other));
    CHECK (phazite::getServerName (ChatProvider::claude, "https://api.anthropic.com/v1") == "Claude");
}

TEST_CASE ("A key is one word a header can carry, and a header carries nothing else")
{
    CHECK (phazite::isChatKey ("test-key_0123.ABC"));
    CHECK (phazite::isChatKey (juce::String::repeatedString ("a", phazite::maxKeyLength)));

    for (const auto& never : { juce::String(), juce::String ("two words"), juce::String ("a\r\nX-Other: 1"), juce::String ("a\tb"),
                               juce::String::fromUTF8 ("k\xc3\xb6"), juce::String::repeatedString ("a", phazite::maxKeyLength + 1) })
        CHECK_FALSE (phazite::isChatKey (never));

    // One that got into the store another way makes no header.
    auto connection = connectTo (ChatProvider::claude);
    connection.key = "a\r\nX-Other: 1";
    CHECK_FALSE (phazite::makeModelsRequest (connection).headers.contains ("X-Other"));
    CHECK_FALSE (phazite::makeModelsRequest (connection).headers.contains ("x-api-key"));
}

TEST_CASE ("Claude is asked with its messages, its tools and the version of its API, and to stand in for a model that declines")
{
    const auto connection = connectTo (ChatProvider::claude, "claude-opus-5-5");
    const auto request = phazite::makeAnswerRequest (connection, "Be brief.", makeConversation(), makeTools());
    CHECK (request.address == "https://api.anthropic.com/v1/messages");
    CHECK (juce::StringArray::fromLines (request.headers)
           == juce::StringArray { "Content-Type: application/json", "x-api-key: test-key-0123", "anthropic-version: 2026-10-21",
                                  "anthropic-beta: server-side-fallback-2026-07-01" });

    const auto body = makeBody (connection, makeConversation());
    CHECK (field (body, "model") == CommandValue ("claude-opus-5-5"));
    CHECK (field (body, "stream") == CommandValue (true));
    CHECK (field (body, "fallbacks") == CommandValue ("default"));
    CHECK (field (body, "system") == CommandValue ("Be brief."));
    CHECK (field (field (body, "tools")[0], "input_schema") == makeTools()[0].inputSchema);
    CHECK (field (field (body, "tools")[0], "eager_input_streaming") == CommandValue (true));

    // What a Claude of now refuses isn't sent.
    for (const auto* gone : { "temperature", "top_p", "tool_choice", "thinking" })
        CHECK (body.find (gone) == nullptr);

    const auto messages = field (body, "messages");
    REQUIRE (messages.size() == 3);
    CHECK (field (messages[1], "role") == CommandValue ("assistant"));
    CHECK (field (messages[1], "content")
           == makeListOf (
               { makeRecordOf ({ { "type", "text" }, { "text", "Two tries." } }),
                 makeRecordOf ({ { "type", "tool_use" }, { "id", "call_1_0" }, { "name", "tempo_set" }, { "input", bpm (140) } }),
                 makeRecordOf ({ { "type", "tool_use" }, { "id", "call_1_1" }, { "name", "tempo_set" }, { "input", bpm (9000) } }) }));

    // Every result in the one message that follows.
    CHECK (field (messages[2], "role") == CommandValue ("user"));
    CHECK (field (messages[2], "content")
           == makeListOf (
               { makeRecordOf ({ { "type", "tool_result" }, { "tool_use_id", "call_1_0" }, { "content", "{\"bpm\":140}" } }),
                 makeRecordOf (
                     { { "type", "tool_result" }, { "tool_use_id", "call_1_1" }, { "content", "Too fast." }, { "is_error", true } }) }));

    // Every Claude is asked so, as one without another to stand in for it answers alone; a list of models isn't an answer.
    const auto haiku = connectTo (ChatProvider::claude, "claude-haiku-5-5");
    CHECK (field (makeBody (haiku, makeConversation()), "fallbacks") == CommandValue ("default"));
    CHECK (phazite::makeAnswerRequest (haiku, {}, makeConversation(), {}).headers == request.headers);
    CHECK_FALSE (phazite::makeModelsRequest (haiku).headers.contains ("anthropic-beta"));
}

TEST_CASE ("OpenAI is asked through its Responses, which it is told not to keep")
{
    const auto connection = connectTo (ChatProvider::openAi);
    const auto request = phazite::makeAnswerRequest (connection, "Be brief.", makeConversation(), makeTools());
    CHECK (request.address == "https://api.openai.com/v1/responses");
    CHECK (juce::StringArray::fromLines (request.headers)
           == juce::StringArray { "Content-Type: application/json", "Authorization: Bearer test-key-0123" });

    const auto body = makeBody (connection, makeConversation());
    CHECK (field (body, "store") == CommandValue (false));
    CHECK (field (body, "instructions") == CommandValue ("Be brief."));
    CHECK (field (field (body, "tools")[0], "name") == CommandValue ("tempo_set"));
    CHECK (
        field (body, "input")
        == makeListOf (
            { makeRecordOf ({ { "role", "user" }, { "content", "Faster, please" } }),
              makeRecordOf ({ { "role", "assistant" }, { "content", "Two tries." } }),
              makeRecordOf (
                  { { "type", "function_call" }, { "call_id", "call_1_0" }, { "name", "tempo_set" }, { "arguments", "{\"bpm\":140}" } }),
              makeRecordOf (
                  { { "type", "function_call" }, { "call_id", "call_1_1" }, { "name", "tempo_set" }, { "arguments", "{\"bpm\":9000}" } }),
              makeRecordOf ({ { "type", "function_call_output" }, { "call_id", "call_1_0" }, { "output", "{\"bpm\":140}" } }),
              makeRecordOf (
                  { { "type", "function_call_output" }, { "call_id", "call_1_1" }, { "output", "{\"error\":\"Too fast.\"}" } }) }));
}

TEST_CASE ("LM Studio, Gemini and any other server are asked with chat completions, and Ollama in its own chat with room for the tools")
{
    const auto lmStudio = makeBody (connectTo (ChatProvider::lmStudio), makeConversation());
    const auto call = [] (const char* id, int tempo)
    {
        return makeRecordOf ({ { "id", id },
                               { "type", "function" },
                               { "function", makeRecordOf ({ { "name", "tempo_set" },
                                                             { "arguments", phazite::toString (phazite::writeJson (bpm (tempo))) } }) } });
    };
    CHECK (field (lmStudio, "messages")
           == makeListOf (
               { makeRecordOf ({ { "role", "system" }, { "content", "Be brief." } }),
                 makeRecordOf ({ { "role", "user" }, { "content", "Faster, please" } }),
                 makeRecordOf ({ { "role", "assistant" },
                                 { "content", "Two tries." },
                                 { "tool_calls", makeListOf ({ call ("call_1_0", 140), call ("call_1_1", 9000) }) } }),
                 makeRecordOf ({ { "role", "tool" }, { "content", "{\"bpm\":140}" }, { "tool_call_id", "call_1_0" } }),
                 makeRecordOf ({ { "role", "tool" }, { "content", "{\"error\":\"Too fast.\"}" }, { "tool_call_id", "call_1_1" } }) }));
    CHECK (field (field (field (lmStudio, "tools")[0], "function"), "parameters") == makeTools()[0].inputSchema);
    CHECK (lmStudio.find ("options") == nullptr);

    // Without a key, no header that carries one.
    const auto request = phazite::makeAnswerRequest (connectTo (ChatProvider::lmStudio), {}, makeConversation(), {});
    CHECK (request.address == "http://127.0.0.1:1234/v1/chat/completions");
    CHECK (request.headers == "Content-Type: application/json");

    // Gemini refuses a schema's keyword it doesn't know.
    const auto gemini = makeBody (connectTo (ChatProvider::gemini), makeConversation());
    const auto parameters = field (field (field (gemini, "tools")[0], "function"), "parameters");
    CHECK (parameters.find ("additionalProperties") == nullptr);
    CHECK (field (parameters, "required") == makeListOf ({ "bpm" }));

    // And an answer that another model gave, whose first call carries no signature: Google's own words stand for it.
    const auto geminiCalls = field (field (gemini, "messages")[2], "tool_calls");
    CHECK (field (geminiCalls[0], "extra_content")
           == makeRecordOf ({ { "google", makeRecordOf ({ { "thought_signature", "skip_thought_signature_validator" } }) } }));
    CHECK (geminiCalls[1].find ("extra_content") == nullptr);

    const auto ollama = makeBody (connectTo (ChatProvider::ollama), makeConversation());
    CHECK (field (field (ollama, "options"), "num_ctx") == CommandValue (phazite::ollamaContextTokens));
    const auto messages = field (ollama, "messages");
    CHECK (field (field (field (messages[2], "tool_calls")[0], "function"), "arguments") == bpm (140));
    CHECK (messages[3] == makeRecordOf ({ { "role", "tool" }, { "content", "{\"bpm\":140}" }, { "tool_name", "tempo_set" } }));
    CHECK (phazite::makeAnswerRequest (connectTo (ChatProvider::ollama), {}, {}, {}).address == "http://127.0.0.1:11434/api/chat");
}

TEST_CASE ("A model's own answer goes back to it as it was given, with the IDs it gave, and to any other written afresh")
{
    for (const auto provider : allProviders)
    {
        INFO (phazite::getFacts (provider).id);
        const auto connection = connectTo (provider);
        const auto isList = provider == ChatProvider::claude || provider == ChatProvider::openAi;
        const auto mark = makeRecordOf ({ { "role", "assistant" }, { "mark", "as it was" } });
        const auto conversation = makeConversation (phazite::makeOrigin (connection), isList ? makeListOf ({ mark }) : mark);

        const auto same = *phazite::makeAnswerRequest (connection, {}, conversation, {}).body;
        CHECK (same.find ("as it was") != std::string::npos);
        CHECK (same.find ("Two tries.") == std::string::npos);
        CHECK (same.find ("call_1_0") == std::string::npos);

        // Another model of the same provider's is another, but for Claude's, whose server leaves out what another can't read.
        const auto other = *phazite::makeAnswerRequest (connectTo (provider, "another"), {}, conversation, {}).body;
        const auto isTaken = provider == ChatProvider::claude;
        CHECK ((other.find ("as it was") != std::string::npos) == isTaken);
        CHECK ((other.find ("Two tries.") == std::string::npos) == isTaken);

        // Another provider's always is.
        const auto next = provider == ChatProvider::claude ? ChatProvider::openAi : ChatProvider::claude;
        const auto elsewhere = *phazite::makeAnswerRequest (connectTo (next), {}, conversation, {}).body;
        CHECK (elsewhere.find ("as it was") == std::string::npos);
        CHECK (elsewhere.find ("Two tries.") != std::string::npos);
    }
}

TEST_CASE ("What a model said or called that another server would refuse is written so that it takes it")
{
    // White space alone, which some models write before they call a tool, is no text for Claude or OpenAI.
    auto conversation = makeConversation();
    conversation[1].text = " \n\n";
    const auto claude = field (field (makeBody (connectTo (ChatProvider::claude), conversation), "messages")[1], "content");
    REQUIRE (claude.size() == 2);
    CHECK (field (claude[0], "type") == CommandValue ("tool_use"));
    CHECK (field (makeBody (connectTo (ChatProvider::openAi), conversation), "input").size() == 5);

    // Nor a tool made up under a name that isn't one: letters, digits, _ and -, at most 64.
    const std::pair<juce::String, juce::String> names[] { { "tempo_set-2", "tempo_set-2" },
                                                          { "disk format!", "disk_format_" },
                                                          { "9lives", "_lives" },
                                                          { juce::String::fromUTF8 ("gr\xc3\xb6\xc3\x9f"
                                                                                    "er"),
                                                            "gr__er" },
                                                          { {}, "_" },
                                                          { juce::String::repeatedString ("a", 100),
                                                            juce::String::repeatedString ("a", 64) } };

    for (const auto& [given, written] : names)
    {
        INFO (given);
        conversation[1].calls[0].name = given;
        const auto toClaude = field (field (makeBody (connectTo (ChatProvider::claude), conversation), "messages")[1], "content");
        CHECK (field (toClaude[0], "name") == CommandValue (written));
        CHECK (field (field (makeBody (connectTo (ChatProvider::openAi), conversation), "input")[1], "name") == CommandValue (written));
        const auto toGemini = field (field (makeBody (connectTo (ChatProvider::gemini), conversation), "messages")[2], "tool_calls");
        CHECK (field (field (toGemini[0], "function"), "name") == CommandValue (written));

        // Ollama takes any, and tells a call's result by it.
        const auto toOllama = field (field (makeBody (connectTo (ChatProvider::ollama), conversation), "messages")[2], "tool_calls");
        CHECK (field (field (toOllama[0], "function"), "name") == CommandValue (given));
    }
}

TEST_CASE ("An answer is read to the same text and calls wherever its bytes are cut")
{
    for (const auto& [format, bytes] : chatStreams)
    {
        INFO ((int) format);
        const auto whole = readAnswer (format, *bytes);
        const auto expected = juce::String::fromUTF8 ("Gr\xc3\xb6\xc3\x9f"
                                                      "er \xe2\x99\xaa");
        CHECK (whole.answer.end == ChatAnswer::End::finished);
        CHECK (whole.answer.error.isEmpty());
        CHECK (whole.answer.text == expected);
        CHECK (whole.told == expected);
        REQUIRE (whole.answer.calls.size() == 1);
        CHECK (whole.answer.calls[0].id == "toolu_1");
        CHECK (whole.answer.calls[0].name == "tempo_set");
        CHECK (whole.answer.calls[0].arguments == bpm (140));
        CHECK (whole.answer.calls[0].problem.isEmpty());

        const auto isSame = [&whole] (const ReadAnswer& read)
        {
            return read.answer.end == whole.answer.end && read.answer.text == whole.answer.text && read.told == whole.told
                   && read.answer.raw == whole.answer.raw && read.answer.calls.size() == 1
                   && read.answer.calls[0].arguments == whole.answer.calls[0].arguments;
        };

        bool allSame = true;
        std::vector<std::size_t> everyByte;

        for (std::size_t cut = 1; cut < bytes->size(); ++cut)
        {
            allSame = allSame && isSame (readAnswer (format, *bytes, { cut }));
            everyByte.push_back (cut);
        }

        CHECK (allSame);
        CHECK (isSame (readAnswer (format, *bytes, everyByte)));

        // One that ends before it is whole is never taken for whole: no call of it is run.
        for (std::size_t length = 0; length < bytes->size() / 2; length += 7)
            CHECK (readAnswer (format, std::string_view (*bytes).substr (0, length)).answer.end == ChatAnswer::End::broken);
    }
}

TEST_CASE ("What a model thought goes back with its answer")
{
    const auto claude = readAnswer (ChatFormat::claude, claudeStream).answer.raw;
    REQUIRE (claude.size() == 3);
    CHECK (claude[0] == makeRecordOf ({ { "type", "thinking" }, { "thinking", "" }, { "signature", "c2ln" } }));
    CHECK (field (claude[2], "input") == bpm (140));

    const auto responses = readAnswer (ChatFormat::responses, responsesStream).answer.raw;
    REQUIRE (responses.size() == 3);
    CHECK (field (responses[0], "encrypted_content") == CommandValue ("c2ln"));
    CHECK (field (readAnswer (ChatFormat::ollama, ollamaStream).answer.raw, "thinking") == CommandValue ("Hm"));

    // Gemini's signature comes beside its call, and every call of its has the index 0.
    const std::string gemini =
        "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"x\",\"extra_content\":{\"google\":{\"thought_signature\":\"s\"}},"
        "\"function\":{\"name\":\"tempo_set\",\"arguments\":\"{\\\"bpm\\\":1}\"}}]}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"y\",\"function\":{\"name\":\"tempo_set\",\"arguments\":"
        "\"{\\\"bpm\\\":2}\"}}]},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n";
    const auto read = readAnswer (ChatFormat::completions, gemini).answer;
    REQUIRE (read.calls.size() == 2);
    CHECK (read.calls[0].arguments == bpm (1));
    CHECK (read.calls[1].arguments == bpm (2));
    CHECK (field (field (read.raw, "tool_calls")[0], "extra_content")
           == makeRecordOf ({ { "google", makeRecordOf ({ { "thought_signature", "s" } }) } }));
    CHECK (field (read.raw, "tool_calls")[1].find ("extra_content") == nullptr);
}

TEST_CASE ("Where another Claude takes over partway, what the first said stays, and what it thought and called goes")
{
    // not user text in the block below: Claude's events
    const auto block = [] (int index, const std::string& start, const std::string& delta = {})
    {
        const auto at = std::to_string (index);
        const auto begun = "data: {\"type\":\"content_block_start\",\"index\":" + at + ",\"content_block\":" + start + "}\n\n";
        return delta.empty() ? begun : begun + "data: {\"type\":\"content_block_delta\",\"index\":" + at + ",\"delta\":" + delta + "}\n\n";
    };
    const std::string end = "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"tool_use\"}}\n\n"
                            "data: {\"type\":\"message_stop\"}\n\n";
    const std::string thinking = "{\"type\":\"thinking\",\"thinking\":\"\",\"signature\":\"\"}", text = "{\"type\":\"text\",\"text\":\"\"}";
    const auto call = [] (const std::string& id)
    { return "{\"type\":\"tool_use\",\"id\":\"" + id + "\",\"name\":\"tempo_set\",\"input\":{}}"; };
    const std::string arguments = "{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"bpm\\\":140}\"}";
    const std::string fallback = "{\"type\":\"fallback\",\"from\":{\"model\":\"claude-opus-5-5\"},\"to\":{\"model\":\"claude-opus-4-8\"}}";

    const auto stream = block (0, thinking, "{\"type\":\"signature_delta\",\"signature\":\"b25l\"}")
                        + block (1, text, "{\"type\":\"text_delta\",\"text\":\"Let me\"}") + block (2, call ("toolu_1"), arguments)
                        + block (3, fallback) + block (4, thinking, "{\"type\":\"signature_delta\",\"signature\":\"dHdv\"}")
                        + block (5, text, "{\"type\":\"text_delta\",\"text\":\" do it.\"}") + block (6, call ("toolu_2"), arguments) + end;
    const auto taken = readAnswer (ChatFormat::claude, stream).answer;
    CHECK (taken.end == ChatAnswer::End::finished);
    CHECK (taken.text == "Let me do it.");
    REQUIRE (taken.calls.size() == 1);
    CHECK (taken.calls[0].id == "toolu_2");
    REQUIRE (taken.raw.size() == 5);
    juce::StringArray types;

    for (int i = 0; i < taken.raw.size(); ++i)
        types.add (field (taken.raw[i], "type").asText().value_or (juce::String()));

    CHECK (types == juce::StringArray { "text", "fallback", "thinking", "text", "tool_use" });
    CHECK (taken.raw[1] == *phazite::readJson (fallback).value); // as it came
    CHECK (field (taken.raw[2], "signature") == CommandValue ("dHdv"));

    // A block of a kind Phazite doesn't know goes back as it was too, its texts whole, whatever their names, and what is no
    // text of it left alone; and one that says nothing doesn't, as Claude's server refuses it.
    const auto unknown = block (0, "{\"type\":\"connector_text\",\"connector_text\":\"\"}",
                                "{\"type\":\"connector_text_delta\",\"connector_text\":\"Look\"}")
                         + "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"connector_text_delta\","
                           "\"connector_text\":\"ing\",\"\xc3\xbc\":\"1\",\"note\":{\"a\":1}}}\n\n"
                         + block (1, text, "{\"type\":\"text_delta\",\"text\":\"\\n\"}") + block (2, call ("toolu_3"), arguments) + end;
    const auto kept = readAnswer (ChatFormat::claude, unknown).answer;
    REQUIRE (kept.raw.size() == 2);
    auto whole = makeRecordOf ({ { "type", "connector_text" }, { "connector_text", "Looking" } });
    whole.set (juce::String::fromUTF8 ("\xc3\xbc"), "1");
    CHECK (kept.raw[0] == whole);
    CHECK (field (kept.raw[1], "id") == CommandValue ("toolu_3"));
    CHECK (kept.calls.size() == 1);
}

TEST_CASE ("An answer cut short, declined or broken off says so, with the server's words where it gave some")
{
    using End = ChatAnswer::End;

    struct Ending
    {
        ChatFormat format;
        std::string bytes;
        End end;
        juce::String error {};
    };

    const auto claudeEnd = [] (const std::string& reason)
    {
        return "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"" + reason + "\"}}\n\ndata: {\"type\":\"message_stop\"}\n\n";
    };

    const Ending endings[] {
        { ChatFormat::claude, claudeEnd ("end_turn"), End::finished },
        { ChatFormat::claude, claudeEnd ("max_tokens"), End::cutShort },
        { ChatFormat::claude, claudeEnd ("model_context_window_exceeded"), End::cutShort },
        { ChatFormat::claude, claudeEnd ("refusal"), End::declined },
        { ChatFormat::claude, "data: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}\n\n",
          End::broken, "Overloaded" },
        { ChatFormat::responses,
          "data: {\"type\":\"response.incomplete\",\"response\":{\"incomplete_details\":{\"reason\":\"max_output_tokens\"}}}\n\n",
          End::cutShort },
        { ChatFormat::responses,
          "data: {\"type\":\"response.incomplete\",\"response\":{\"incomplete_details\":{\"reason\":\"content_filter\"}}}\n\n",
          End::declined },
        { ChatFormat::responses, "data: {\"type\":\"response.failed\",\"response\":{\"error\":{\"message\":\"No luck\"}}}\n\n", End::broken,
          "No luck" },
        { ChatFormat::responses, "data: {\"type\":\"error\",\"message\":\"Not now\"}\n\n", End::broken, "Not now" },
        { ChatFormat::completions, "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"length\"}]}\n\n", End::cutShort },
        { ChatFormat::completions, "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"content_filter\"}]}\n\n", End::declined },
        { ChatFormat::completions, "data: {\"error\":{\"message\":\"Model crashed\"}}\n\n", End::broken, "Model crashed" },
        { ChatFormat::completions, "data: {\"error\":\"Model gone\"}\n\n", End::broken, "Model gone" },
        { ChatFormat::completions, "{\"choices\":[{\"message\":{\"content\":\"Whole\"},\"finish_reason\":\"stop\"}]}", End::finished },
        { ChatFormat::ollama, "{\"message\":{\"content\":\"a\"},\"done\":true,\"done_reason\":\"length\"}\n", End::cutShort },
        { ChatFormat::ollama, "{\"error\":\"out of memory\"}\n", End::broken, "out of memory" },
        { ChatFormat::ollama, "<html>\n", End::broken, words::unreadableAnswer },
        { ChatFormat::claude, "data: {\"type\":\n\n", End::broken, words::unreadableAnswer },
    };

    for (const auto& ending : endings)
    {
        INFO (ending.bytes);
        const auto read = readAnswer (ending.format, ending.bytes).answer;
        CHECK (read.end == ending.end);
        CHECK (read.error == ending.error);
    }

    CHECK (readAnswer (ChatFormat::completions, endings[13].bytes).answer.text == "Whole");
}

TEST_CASE ("A call whose arguments can't be read isn't one to run, and says why")
{
    const std::string cut =
        "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"x\",\"function\":{\"name\":\"tempo_set\",\"arguments\":\"{\\\"bpm\\\":\"}}]},"
        "\"finish_reason\":\"tool_calls\"}]}\n\ndata: [DONE]\n\n";
    const auto read = readAnswer (ChatFormat::completions, cut).answer;
    REQUIRE (read.calls.size() == 1);
    CHECK (read.calls[0].problem.isNotEmpty());
    CHECK (read.calls[0].arguments == CommandValue::makeRecord());

    // None at all are no arguments, which some tools take.
    const std::string none =
        "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"x\",\"function\":{\"name\":\"song_get\",\"arguments\":\"\"}}]},"
        "\"finish_reason\":\"tool_calls\"}]}\n\n";
    CHECK (readAnswer (ChatFormat::completions, none).answer.calls.at (0).problem.isEmpty());

    const std::string list =
        "{\"message\":{\"tool_calls\":[{\"function\":{\"name\":\"song_get\",\"arguments\":\"[1]\"}}]},\"done\":true}\n";
    CHECK (readAnswer (ChatFormat::ollama, list).answer.calls.at (0).problem
           == juce::String (words::argumentsNotRead (words::argumentsNotObject)));
}

TEST_CASE ("An answer longer than Phazite reads is broken off, and nothing more of it is taken")
{
    const auto reader = ChatAnswerReader::make (ChatFormat::ollama, nullptr);
    const std::string block (1024 * 1024, 'a');

    for (std::size_t read = 0; read <= ChatAnswerReader::maxLineBytes && ! reader->isBroken(); read += block.size())
        reader->read (block);

    CHECK (reader->isBroken());
    const auto answer = reader->finish();
    CHECK (answer.end == ChatAnswer::End::broken);
    CHECK (answer.error == juce::String (words::tooLargeAnswer));
}

TEST_CASE ("The models that can hold a conversation are listed, as their providers name them")
{
    const auto getIDs = [] (const std::vector<phazite::ChatModel>& models)
    {
        juce::StringArray ids;

        for (const auto& model : models)
            ids.add (model.id);

        return ids;
    };
    const auto read = [] (ChatProvider provider, const std::string& json)
    {
        const auto value = phazite::readJson (json).value;
        REQUIRE (value.has_value());
        return phazite::readChatModels (provider, *value);
    };

    const auto ollama =
        read (ChatProvider::ollama, makeOllamaModels ({ "qwen3:8b", "nomic-embed-text:latest" }, { "big:cloud" }).pieces[0]);
    CHECK (getIDs (ollama) == juce::StringArray { "qwen3:8b", "big:cloud" });
    CHECK_FALSE (ollama[0].elsewhere);
    CHECK (ollama[1].elsewhere);

    // Newest first, without the kinds that don't talk and the dated copies.
    const auto openAi = read (
        ChatProvider::openAi,
        "{\"data\":[{\"id\":\"gpt-old\",\"created\":1},{\"id\":\"gpt-new\",\"created\":3},{\"id\":\"gpt-new-2026-08-01\",\"created\":2},"
        "{\"id\":\"gpt-new-audio\",\"created\":4},{\"id\":\"text-embedding-9\",\"created\":5},{\"id\":\"o9\",\"created\":2}]}");
    CHECK (getIDs (openAi) == juce::StringArray { "gpt-new", "o9", "gpt-old" });

    const auto claude = read (ChatProvider::claude, "{\"data\":[{\"id\":\"claude-opus-5-5\",\"display_name\":\"Claude Opus 5.5\"}]}");
    REQUIRE (claude.size() == 1);
    CHECK (claude[0].name == "Claude Opus 5.5");

    CHECK (getIDs (read (ChatProvider::gemini,
                         "{\"data\":[{\"id\":\"models/gemini-9\"},{\"id\":\"models/gemini-9-tts\"},{\"id\":\"models/veo-9\"}]}"))
           == juce::StringArray { "gemini-9" });
    CHECK (read (ChatProvider::other, "{\"models\":3}").empty());
    CHECK (read (ChatProvider::ollama, "[1, 2]").empty());

    CHECK (phazite::makeModelsRequest (connectTo (ChatProvider::ollama)).address == "http://127.0.0.1:11434/api/tags");
    CHECK (phazite::makeModelsRequest (connectTo (ChatProvider::claude)).address.startsWith ("https://api.anthropic.com/v1/models"));
    CHECK_FALSE (phazite::makeModelsRequest (connectTo (ChatProvider::openAi)).body.has_value());
}

TEST_CASE ("A server's failure is said in Phazite's words, with the server's own where they help, and never the key")
{
    const auto say = [] (ChatProvider provider, int status, const std::string& body = {}, const juce::String& retryAfter = {})
    { return phazite::describeChatFailure (connectTo (provider), status, body, retryAfter); };

    CHECK (say (ChatProvider::ollama, 0) == juce::String (words::notRunning ("Ollama"sv)));
    CHECK (say (ChatProvider::claude, 0) == juce::String (words::notReached ("Claude"sv)));
    CHECK (say (ChatProvider::other, 0) == juce::String (words::notReached ("ai.example.com"sv)));
    CHECK (say (ChatProvider::claude, 401) == juce::String (words::keyRefused ("Claude"sv)));
    CHECK (say (ChatProvider::lmStudio, 401) == juce::String (words::keyWanted ("LM Studio"sv)));
    CHECK (say (ChatProvider::openAi, 429, "{\"error\":{\"code\":\"insufficient_quota\",\"message\":\"x\"}}")
           == juce::String (words::noCredit ("OpenAI"sv)));
    CHECK (say (ChatProvider::openAi, 429) == juce::String (words::tooMany ("OpenAI"sv)));
    CHECK (say (ChatProvider::openAi, 429, {}, "20") == juce::String (words::tooManyFor ("OpenAI"sv, 20)));
    CHECK (say (ChatProvider::claude, 529, "{\"error\":{\"message\":\"Overloaded\"}}")
           == juce::String (words::serverTrouble ("Claude"sv, 529)));
    CHECK (say (ChatProvider::ollama, 500, "{\"error\":\"not enough memory\"}")
           == juce::String (words::refusedSaying ("Ollama"sv, "not enough memory"sv)));
    CHECK (say (ChatProvider::ollama, 400, "{\"error\":\"registry/gemma does not support tools\"}")
           == juce::String (words::noTools ("a-model"sv)));
    CHECK (say (ChatProvider::gemini, 400, "<html>") == juce::String (words::refused ("Google Gemini"sv, 400)));

    // Google refuses a wrong key as a request it can't read, in a list of one error.
    CHECK (
        say (ChatProvider::gemini, 400, "[{\"error\":{\"code\":400,\"message\":\"No.\",\"details\":[{\"reason\":\"API_KEY_INVALID\"}]}}]")
        == juce::String (words::keyRefused ("Google Gemini"sv)));
    CHECK (say (ChatProvider::gemini, 400, "[{\"error\":{\"message\":\"API key not valid. Please pass a valid API key.\"}}]")
           == juce::String (words::keyRefused ("Google Gemini"sv)));
    CHECK (say (ChatProvider::gemini, 400, "[{\"error\":{\"message\":\"Too long\"}}]")
           == juce::String (words::refusedSaying ("Google Gemini"sv, "Too long"sv)));

    // A server that repeats the key, or says more than a line.
    const auto repeated = say (ChatProvider::openAi, 400, "{\"error\":{\"message\":\"Bad key\\ntest-key-0123, really\"}}");
    CHECK_FALSE (repeated.contains ("test-key-0123"));
    CHECK (repeated == juce::String (words::refusedSaying ("OpenAI"sv, "Bad key ..., really"sv)));
    CHECK (phazite::tidyServerWords (juce::String::repeatedString ("long ", 1000), {}).length() <= 300);
}
