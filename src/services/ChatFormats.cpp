// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ChatFormats.h"
#include "model/base/Utf8.h"

#include <PhaziteText/services.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::services::assistant;

namespace
{
    // not user text in the block below: the settings' words, addresses and the models' own names
    constexpr ChatProviderFacts providers[] {
        { .provider = ChatProvider::none, .id = "none" },
        { .provider = ChatProvider::ollama,
          .id = "ollama",
          .format = ChatFormat::ollama,
          .address = "http://127.0.0.1:11434",
          .isLocal = true },
        { .provider = ChatProvider::lmStudio,
          .id = "lmStudio",
          .format = ChatFormat::completions,
          .address = "http://127.0.0.1:1234/v1",
          .isLocal = true,
          .takesKey = true },
        { .provider = ChatProvider::claude,
          .id = "claude",
          .format = ChatFormat::claude,
          .address = "https://api.anthropic.com/v1",
          .takesKey = true,
          .needsKey = true,
          .preferredModel = "claude-opus-5-5",
          .keyPage = "https://platform.claude.com/settings/keys" },
        { .provider = ChatProvider::openAi,
          .id = "openAi",
          .format = ChatFormat::responses,
          .address = "https://api.openai.com/v1",
          .takesKey = true,
          .needsKey = true,
          .preferredModel = "gpt-6.2-sol",
          .keyPage = "https://platform.openai.com/api-keys" },
        { .provider = ChatProvider::gemini,
          .id = "gemini",
          .format = ChatFormat::completions,
          .address = "https://generativelanguage.googleapis.com/v1beta/openai",
          .takesKey = true,
          .needsKey = true,
          .preferredModel = "gemini-4-neon",
          .keyPage = "https://aistudio.google.com/apikey" },
        { .provider = ChatProvider::other, .id = "other", .format = ChatFormat::completions, .takesKey = true },
    };

    constexpr int claudeMaxTokens = 32000; // of one answer: every Claude model that takes tools may write as many
    constexpr int maxServerWords = 300;    // of a server's own message, in characters
    constexpr int maxToolName = 64;        // the longest name of a tool the providers take, in characters

    //==============================================================================
    // A value inside another by its members' names, or none.
    const CommandValue& at (const CommandValue& value, std::initializer_list<const char*> path)
    {
        static const CommandValue none;
        const auto* found = &value;

        for (const auto* name : path)
        {
            found = found->find (name);

            if (found == nullptr)
                return none;
        }

        return *found;
    }

    juce::String textAt (const CommandValue& value, std::initializer_list<const char*> path)
    {
        return at (value, path).asText().value_or (juce::String());
    }

    CommandValue record (std::initializer_list<std::pair<const char*, CommandValue>> members)
    {
        auto made = CommandValue::makeRecord();

        for (const auto& [name, value] : members)
            made.set (name, value);

        return made;
    }

    void addAll (CommandValue& list, const CommandValue& items)
    {
        for (int i = 0; i < items.size(); ++i)
            list.add (items[i]);
    }

    // Whether a text says anything: some models write a line's end before they call a tool, which Claude's server refuses as a
    // text of its own.
    bool hasWords (const juce::String& text)
    {
        return text.trim().isNotEmpty();
    }

    // A tool's arguments as a server wrote them: JSON of an object, or nothing for none.
    void readArguments (ChatToolCall& call, std::string_view json)
    {
        call.arguments = CommandValue::makeRecord();

        if (json.find_first_not_of (" \t\r\n") == std::string_view::npos)
            return;

        auto read = readJson (json);

        if (read.value.has_value() && read.value->isRecord())
            call.arguments = std::move (*read.value);
        else
            call.problem = words::argumentsNotRead (read.error.isNotEmpty() ? read.error : juce::String (words::argumentsNotObject));
    }

    //==============================================================================
    // An address in its parts, as far as Phazite reads one: a scheme, a host, and what follows it.
    struct AddressParts
    {
        bool isHttps = false;
        juce::String host {};
    };

    // The four numbers of an IPv4 address, or none: a name that only begins as one ("127.0.0.1.example.com") is none, and so
    // is one with a number that begins with 0, which some programs read as octal.
    std::optional<std::array<int, 4>> readIPv4 (const juce::String& host)
    {
        const auto parts = juce::StringArray::fromTokens (host, ".", "");
        std::array<int, 4> numbers {};

        if (parts.size() != 4)
            return std::nullopt;

        for (int i = 0; i < 4; ++i)
        {
            const auto& part = parts[i];

            if (part.isEmpty() || part.length() > 3 || ! part.containsOnly ("0123456789") || part.getIntValue() > 255
                || (part.length() > 1 && part.startsWithChar ('0')))
                return std::nullopt;

            numbers[(size_t) i] = part.getIntValue();
        }

        return numbers;
    }

    // Whether a host ends in a number, and so is an IPv4 address to whoever connects to it, however it is written:
    // "134744072" is 8.8.8.8, and "0x7f.1" 127.0.0.1.
    bool endsInNumber (const juce::String& host)
    {
        const auto last = host.trimCharactersAtEnd (".").fromLastOccurrenceOf (".", false, false);
        return last.containsOnly ("0123456789")
               || (last.startsWithIgnoreCase ("0x") && last.substring (2).containsOnly ("0123456789abcdefABCDEF"));
    }

    std::optional<AddressParts> readAddress (const juce::String& address)
    {
        // Printable ASCII alone, without what would hide another host or a password in it.
        if (address.length() > 500)
            return std::nullopt;

        for (auto text = address.getCharPointer(); ! text.isEmpty();)
            if (const auto c = text.getAndAdvance(); c <= 0x20 || c >= 0x7f || juce::String ("@\\?#%\"<>").containsChar (c))
                return std::nullopt;

        AddressParts parts;
        parts.isHttps = address.startsWithIgnoreCase ("https://");

        if (! parts.isHttps && ! address.startsWithIgnoreCase ("http://"))
            return std::nullopt;

        const auto rest = address.fromFirstOccurrenceOf ("://", false, false);
        const auto authority = rest.upToFirstOccurrenceOf ("/", false, false);
        juce::String port;

        if (authority.startsWithChar ('['))
        {
            parts.host = authority.upToFirstOccurrenceOf ("]", true, false);
            port = authority.substring (parts.host.length());

            // not user text: what an IPv6 address is written with
            if (! parts.host.endsWithChar (']') || ! parts.host.containsOnly ("[]:.0123456789abcdefABCDEF"))
                return std::nullopt;
        }
        else
        {
            parts.host = authority.upToFirstOccurrenceOf (":", false, false);
            port = authority.substring (parts.host.length());

            // An IPv4 address written another way than as four numbers would pass for a name on the local network.
            if (! parts.host.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._")
                || (endsInNumber (parts.host) && ! readIPv4 (parts.host).has_value()))
                return std::nullopt;
        }

        if (port.isNotEmpty())
        {
            const auto digits = port.substring (1);

            if (! port.startsWithChar (':') || digits.isEmpty() || digits.length() > 5 || ! digits.containsOnly ("0123456789")
                || digits.getIntValue() < 1 || digits.getIntValue() > 65535)
                return std::nullopt;
        }

        if (parts.host.isEmpty() || parts.host == "[]")
            return std::nullopt;

        return parts;
    }

    bool isThisComputer (const juce::String& host)
    {
        const auto numbers = readIPv4 (host);
        return host.equalsIgnoreCase ("localhost") || host == "[::1]" || (numbers.has_value() && (*numbers)[0] == 127);
    }

    bool isOnLocalNetwork (const juce::String& host)
    {
        if (const auto numbers = readIPv4 (host))
        {
            const auto [a, b, c, d] = *numbers;
            return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) || (a == 169 && b == 254);
        }

        return host.endsWithIgnoreCase (".local") || ! host.containsAnyOf (".[");
    }

    //==============================================================================
    // Each message's calls' IDs as they are written, the results' of the message after them the same: a server's own go back
    // to it as they were, and those another gave, which may repeat (Ollama's) or be written as this one doesn't take, become
    // IDs by their place in the conversation. Results come in the calls' order, one for each.
    std::vector<juce::StringArray> nameCalls (const std::vector<ChatMessage>& conversation, const juce::String& origin)
    {
        std::vector<juce::StringArray> names (conversation.size());

        for (size_t i = 0; i < conversation.size(); ++i)
        {
            const auto& message = conversation[i];

            if (message.from == ChatMessage::From::tools)
            {
                if (i > 0)
                    names[i] = names[i - 1];

                jassert ((size_t) names[i].size() == message.results.size());
                continue;
            }

            for (size_t k = 0; k < message.calls.size(); ++k)
                names[i].add (message.origin == origin
                                  ? message.calls[k].id
                                  : "call_" + juce::String ((int) i) + "_" + juce::String ((int) k)); // not user text: an ID
        }

        return names;
    }

    // A call's name as every provider takes one, for a server that didn't give it: a model may have made up a tool, whose
    // name another provider refuses the whole conversation for.
    juce::String toToolName (const juce::String& name)
    {
        juce::String made;

        for (auto c = name.getCharPointer(); ! c.isEmpty() && made.length() < maxToolName;)
        {
            const auto next = c.getAndAdvance();
            const auto isLetter = (next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z');
            const auto fits = isLetter || (made.isNotEmpty() && ((next >= '0' && next <= '9') || next == '-'));
            made << (fits ? next : (juce::juce_wchar) '_');
        }

        return made.isNotEmpty() ? made : juce::String ("_");
    }

    // A tool's schema as a server takes it: Gemini's refuses a keyword it doesn't know.
    CommandValue withoutAdditionalProperties (const CommandValue& schema)
    {
        if (schema.isRecord())
        {
            auto made = CommandValue::makeRecord();

            for (int i = 0; i < schema.size(); ++i)
                if (schema.getName (i) != "additionalProperties")
                    made.set (schema.getName (i), withoutAdditionalProperties (schema[i]));

            return made;
        }

        if (schema.isList())
        {
            auto made = CommandValue::makeList();

            for (int i = 0; i < schema.size(); ++i)
                made.add (withoutAdditionalProperties (schema[i]));

            return made;
        }

        return schema;
    }

    // A result's text for a server that has no mark for a failure of its own.
    juce::String describeResult (const ChatToolResult& result)
    {
        return result.failed ? toString (writeJson (record ({ { "error", toString (result.text) } }))) : toString (result.text);
    }

    // not user text in the block below: the four formats' own words

    //==============================================================================
    // Claude's Messages (https://platform.claude.com/docs/en/api/messages).
    CommandValue makeClaudeBody (const ChatConnection& connection, const juce::String& instructions,
                                 const std::vector<ChatMessage>& conversation, const std::vector<AiTool>& tools)
    {
        const auto origin = makeOrigin (connection);
        const auto ids = nameCalls (conversation, origin);
        auto messages = CommandValue::makeList();

        for (size_t i = 0; i < conversation.size(); ++i)
        {
            const auto& message = conversation[i];
            auto content = CommandValue::makeList();

            if (message.from == ChatMessage::From::model && message.origin == origin)
            {
                content = message.raw;
            }
            else if (message.from == ChatMessage::From::tools)
            {
                for (size_t k = 0; k < message.results.size(); ++k)
                {
                    const auto& result = message.results[k];
                    auto block =
                        record ({ { "type", "tool_result" }, { "tool_use_id", ids[i][(int) k] }, { "content", toString (result.text) } });

                    if (result.failed)
                        block.set ("is_error", true);

                    content.add (std::move (block));
                }
            }
            else
            {
                if (hasWords (message.text))
                    content.add (record ({ { "type", "text" }, { "text", message.text } }));

                for (size_t k = 0; k < message.calls.size(); ++k)
                    content.add (record ({ { "type", "tool_use" },
                                           { "id", ids[i][(int) k] },
                                           { "name", toToolName (message.calls[k].name) },
                                           { "input", message.calls[k].arguments } }));
            }

            if (content.size() > 0)
                messages.add (
                    record ({ { "role", message.from == ChatMessage::From::model ? "assistant" : "user" }, { "content", content } }));
        }

        auto offered = CommandValue::makeList();

        for (const auto& tool : tools)
            offered.add (record ({ { "name", tool.name },
                                   { "description", tool.description },
                                   { "input_schema", tool.inputSchema },
                                   { "eager_input_streaming", true } }));

        // Where the model's safeguards decline a request, the server has another Claude answer it (fallbacks), which it picks
        // itself; a model with none to stand in answers alone.
        return record ({ { "model", connection.model },
                         { "max_tokens", claudeMaxTokens },
                         { "stream", true },
                         { "fallbacks", "default" },
                         { "cache_control", record ({ { "type", "ephemeral" } }) },
                         { "system", instructions },
                         { "tools", offered },
                         { "messages", messages } });
    }

    //==============================================================================
    // OpenAI's Responses (https://developers.openai.com/api/docs/guides/function-calling), which keeps nothing of it (store).
    CommandValue makeResponsesBody (const ChatConnection& connection, const juce::String& instructions,
                                    const std::vector<ChatMessage>& conversation, const std::vector<AiTool>& tools)
    {
        const auto origin = makeOrigin (connection);
        const auto ids = nameCalls (conversation, origin);
        auto input = CommandValue::makeList();

        for (size_t i = 0; i < conversation.size(); ++i)
        {
            const auto& message = conversation[i];

            if (message.from == ChatMessage::From::model && message.origin == origin)
            {
                addAll (input, message.raw);
                continue;
            }

            if (hasWords (message.text))
                input.add (
                    record ({ { "role", message.from == ChatMessage::From::model ? "assistant" : "user" }, { "content", message.text } }));

            for (size_t k = 0; k < message.calls.size(); ++k)
                input.add (record ({ { "type", "function_call" },
                                     { "call_id", ids[i][(int) k] },
                                     { "name", toToolName (message.calls[k].name) },
                                     { "arguments", toString (writeJson (message.calls[k].arguments)) } }));

            for (size_t k = 0; k < message.results.size(); ++k)
                input.add (record ({ { "type", "function_call_output" },
                                     { "call_id", ids[i][(int) k] },
                                     { "output", describeResult (message.results[k]) } }));
        }

        auto offered = CommandValue::makeList();

        for (const auto& tool : tools)
            offered.add (record ({ { "type", "function" },
                                   { "name", tool.name },
                                   { "description", tool.description },
                                   { "parameters", tool.inputSchema },
                                   { "strict", false } }));

        auto include = CommandValue::makeList();
        include.add ("reasoning.encrypted_content");
        return record ({ { "model", connection.model },
                         { "stream", true },
                         { "store", false },
                         { "include", include },
                         { "instructions", instructions },
                         { "tools", offered },
                         { "input", input } });
    }

    //==============================================================================
    // Chat completions, as LM Studio (https://lmstudio.ai/docs/developer/openai-compat/tools), Gemini
    // (https://aistudio.google.com/docs/openai) and most servers take them; and Ollama's own chat
    // (https://docs.ollama.com/api/chat), whose messages differ by the calls' arguments and what names a result.
    CommandValue makeCompletionsBody (const ChatConnection& connection, const juce::String& instructions,
                                      const std::vector<ChatMessage>& conversation, const std::vector<AiTool>& tools)
    {
        const auto isOllama = getFacts (connection.provider).format == ChatFormat::ollama;
        const auto origin = makeOrigin (connection);
        const auto ids = nameCalls (conversation, origin);
        auto messages = CommandValue::makeList();
        messages.add (record ({ { "role", "system" }, { "content", instructions } }));

        for (size_t i = 0; i < conversation.size(); ++i)
        {
            const auto& message = conversation[i];

            if (message.from == ChatMessage::From::model && message.origin == origin)
            {
                messages.add (message.raw);
                continue;
            }

            if (message.from == ChatMessage::From::tools)
            {
                for (size_t k = 0; k < message.results.size(); ++k)
                {
                    const auto& result = message.results[k];
                    auto made = record ({ { "role", "tool" }, { "content", describeResult (result) } });
                    made.set (isOllama ? "tool_name" : "tool_call_id", isOllama ? result.name : ids[i][(int) k]);
                    messages.add (std::move (made));
                }

                continue;
            }

            auto made =
                record ({ { "role", message.from == ChatMessage::From::model ? "assistant" : "user" }, { "content", message.text } });
            auto calls = CommandValue::makeList();

            for (size_t k = 0; k < message.calls.size(); ++k)
            {
                const auto& call = message.calls[k];
                const auto arguments = isOllama ? call.arguments : CommandValue (toString (writeJson (call.arguments)));
                auto item = CommandValue::makeRecord();

                if (! isOllama)
                {
                    item.set ("id", ids[i][(int) k]);
                    item.set ("type", "function");
                }

                // Gemini signs what it thought with the first call of each answer, and refuses one of the message it is
                // answering without: these are Google's own words for a call that another model made
                // (https://aistudio.google.com/docs/thought-signatures).
                if (connection.provider == ChatProvider::gemini && k == 0)
                    item.set ("extra_content",
                              record ({ { "google", record ({ { "thought_signature", "skip_thought_signature_validator" } }) } }));

                // Ollama takes any name, and its results are told apart by it.
                item.set ("function", record ({ { "name", isOllama ? call.name : toToolName (call.name) }, { "arguments", arguments } }));
                calls.add (std::move (item));
            }

            if (calls.size() > 0)
                made.set ("tool_calls", std::move (calls));

            messages.add (std::move (made));
        }

        auto offered = CommandValue::makeList();

        for (const auto& tool : tools)
            offered.add (record ({ { "type", "function" },
                                   { "function", record ({ { "name", tool.name },
                                                           { "description", tool.description },
                                                           { "parameters", connection.provider == ChatProvider::gemini
                                                                               ? withoutAdditionalProperties (tool.inputSchema)
                                                                               : tool.inputSchema } }) } }));

        auto body = record ({ { "model", connection.model }, { "stream", true }, { "messages", messages }, { "tools", offered } });

        if (isOllama)
            body.set ("options", record ({ { "num_ctx", ollamaContextTokens } }));

        return body;
    }

    // not user text in the block below: HTTP's headers
    juce::String makeHeaders (const ChatConnection& connection, bool withBody)
    {
        juce::StringArray lines;
        const auto isClaude = getFacts (connection.provider).format == ChatFormat::claude;

        if (withBody)
            lines.add ("Content-Type: application/json");

        // Never one that could end its line and begin another.
        if (isChatKey (connection.key))
            lines.add ((isClaude ? "x-api-key: " : "Authorization: Bearer ") + connection.key);

        if (isClaude)
            lines.add ("anthropic-version: 2026-10-21");

        // For every Claude, with one to stand in for it or none: an answer that another took over goes back marked so, which a
        // request without this refuses.
        if (isClaude && withBody)
            lines.add ("anthropic-beta: server-side-fallback-2026-07-01");

        return lines.joinIntoString ("\r\n");
    }

    //==============================================================================
    // Server-sent events: an event's data lines joined, given as its blank line comes.
    class EventStreamReader : public ChatAnswerReader
    {
    protected:
        using ChatAnswerReader::ChatAnswerReader;

        void readLine (std::string_view line) override
        {
            constexpr std::string_view field = "data:"; // not user text: a field's name in the stream

            if (line.empty())
                return flush();

            // A server that doesn't stream answers with the whole as one line of JSON.
            if (line.front() == '{')
                return readJsonEvent (line);

            if (line.substr (0, field.size()) != field)
                return;

            line.remove_prefix (field.size());

            if (! line.empty() && line.front() == ' ')
                line.remove_prefix (1);

            if (! data.empty())
                data += '\n';

            data += line;
        }

        void flush() override
        {
            const auto event = std::exchange (data, {});

            if (event == "[DONE]")
                sentDone = true;
            else if (! event.empty())
                readJsonEvent (event);
        }

        bool sentDone = false;

    private:
        std::string data;
    };

    //==============================================================================
    class ClaudeReader final : public EventStreamReader
    {
    public:
        using EventStreamReader::EventStreamReader;

    private:
        struct Block
        {
            CommandValue start {};
            std::map<juce::String, std::string> added {}; // the texts its deltas brought, by their names
            std::string arguments {};                     // a call's, as JSON
        };

        void readEvent (const CommandValue& event) override
        {
            const auto type = textAt (event, { "type" });

            if (type == "error")
                return breakOff (textAt (event, { "error", "message" }));

            if (type == "message_delta")
            {
                if (const auto reason = textAt (event, { "delta", "stop_reason" }); reason.isNotEmpty())
                    stopReason = reason;
            }
            else if (type == "message_stop")
            {
                stopped = true;
            }
            else if (type == "content_block_start")
            {
                auto& block = blocks[at (event, { "index" }).asInteger().value_or (0)];
                block.start = at (event, { "content_block" });

                if (textAt (block.start, { "type" }) == "text")
                    addText (textAt (block.start, { "text" }));
            }
            else if (type == "content_block_delta")
            {
                takeDelta (blocks[at (event, { "index" }).asInteger().value_or (0)], at (event, { "delta" }));
            }
        }

        // What a delta brings goes on the end of its block's text of the same name (its text, its thinking, its signature),
        // those of a kind Phazite doesn't know too, so that each block goes back as it was; a call's arguments come as pieces
        // of their JSON.
        void takeDelta (Block& block, const CommandValue& delta)
        {
            for (int i = 0; i < delta.size(); ++i)
            {
                const auto name = delta.getName (i);
                const auto piece = delta[i].asText();

                if (piece.has_value() && name.isNotEmpty() && name != "type")
                    (name == "partial_json" ? block.arguments : block.added[name]) += getBytes (*piece);
            }

            if (textAt (delta, { "type" }) == "text_delta")
                addText (textAt (delta, { "text" }));
        }

        void complete (ChatAnswer& answer) override
        {
            if (! stopped)
                return;

            // Where another Claude took over partway, a block says so: of what came before the last such, only what it said
            // counts. What it thought isn't taken back, and what it called isn't run
            // (https://platform.claude.com/docs/en/build-with-claude/refusals-and-fallback/server-side-fallback/responses).
            std::optional<std::int64_t> takenOver;

            for (const auto& [index, block] : blocks)
                if (textAt (block.start, { "type" }) == "fallback")
                    takenOver = index;

            auto content = CommandValue::makeList();

            for (const auto& [index, block] : blocks)
            {
                const auto type = textAt (block.start, { "type" });

                if (type.isEmpty() || (index < takenOver.value_or (index) && type != "text" && type != "fallback"))
                    continue;

                auto made = block.start;

                for (const auto& [name, added] : block.added)
                {
                    const auto* begun = made.find (name);
                    made.set (name, (begun != nullptr ? begun->asText().value_or (juce::String()) : juce::String()) + toString (added));
                }

                // One that says nothing isn't taken back.
                if (type == "text" && ! hasWords (textAt (made, { "text" })))
                    continue;

                if (type == "tool_use")
                {
                    ChatToolCall call { .id = textAt (made, { "id" }), .name = textAt (made, { "name" }) };
                    readArguments (call, block.arguments);
                    made.set ("input", call.arguments);
                    answer.calls.push_back (std::move (call));
                }

                content.add (std::move (made));
            }

            answer.raw = std::move (content);
            answer.end = stopReason == "refusal"                                                       ? ChatAnswer::End::declined
                         : stopReason == "max_tokens" || stopReason == "model_context_window_exceeded" ? ChatAnswer::End::cutShort
                                                                                                       : ChatAnswer::End::finished;
        }

        std::map<std::int64_t, Block> blocks;
        juce::String stopReason;
        bool stopped = false;
    };

    //==============================================================================
    class ResponsesReader final : public EventStreamReader
    {
    public:
        using EventStreamReader::EventStreamReader;

    private:
        void readEvent (const CommandValue& event) override
        {
            const auto type = textAt (event, { "type" });

            if (type == "response.output_text.delta" || type == "response.refusal.delta")
                addText (textAt (event, { "delta" }));
            else if (type == "response.output_item.done")
                items.add (at (event, { "item" }));
            else if (type == "error")
                breakOff (textAt (event, { "message" }).isNotEmpty() ? textAt (event, { "message" })
                                                                     : textAt (event, { "error", "message" }));
            else if (type == "response.failed")
                breakOff (textAt (event, { "response", "error", "message" }));
            else if (type == "response.completed")
                end = ChatAnswer::End::finished;
            else if (type == "response.incomplete")
                end = textAt (event, { "response", "incomplete_details", "reason" }) == "content_filter" ? ChatAnswer::End::declined
                                                                                                         : ChatAnswer::End::cutShort;
        }

        void complete (ChatAnswer& answer) override
        {
            for (int i = 0; i < items.size(); ++i)
            {
                if (textAt (items[i], { "type" }) != "function_call")
                    continue;

                ChatToolCall call { .id = textAt (items[i], { "call_id" }), .name = textAt (items[i], { "name" }) };
                const auto arguments = textAt (items[i], { "arguments" });
                readArguments (call, getBytes (arguments));
                answer.calls.push_back (std::move (call));
            }

            answer.raw = items;
            answer.end = end;
        }

        CommandValue items = CommandValue::makeList();
        ChatAnswer::End end = ChatAnswer::End::broken;
    };

    //==============================================================================
    class CompletionsReader final : public EventStreamReader
    {
    public:
        using EventStreamReader::EventStreamReader;

    private:
        struct Call
        {
            std::optional<std::int64_t> index {};
            juce::String id {}, name {};
            std::string arguments {};
            CommandValue extra {}; // what Gemini sends with a call, to be sent back with it
        };

        void readEvent (const CommandValue& event) override
        {
            if (const auto& error = at (event, { "error" }); ! error.isNone())
                return breakOff (error.isRecord() ? textAt (error, { "message" }) : error.asText().value_or (juce::String()));

            const auto& choice = at (event, { "choices" })[0];
            const auto& delta = choice.find ("delta") != nullptr ? at (choice, { "delta" }) : at (choice, { "message" });
            addText (textAt (delta, { "content" }));

            const auto& given = at (delta, { "tool_calls" });

            for (int i = 0; i < given.size(); ++i)
                takeCall (given[i]);

            if (const auto reason = textAt (choice, { "finish_reason" }); reason.isNotEmpty())
                finishReason = reason;
        }

        // A call's pieces come under its index, its ID with the first alone. Gemini gives every call the same index and an ID
        // of its own, and some servers no index, so another ID is another call; and a name without an index or an ID begins
        // one.
        void takeCall (const CommandValue& given)
        {
            const auto index = at (given, { "index" }).asInteger();
            const auto id = textAt (given, { "id" });
            const auto name = textAt (given, { "function", "name" });
            const auto isFor = [&] (const Call& c)
            {
                if (id.isNotEmpty() && c.id.isNotEmpty())
                    return c.id == id;

                return index.has_value() ? c.index == index : (id.isEmpty() && name.isEmpty());
            };

            auto found = std::find_if (calls.rbegin(), calls.rend(), isFor);

            if (found == calls.rend())
            {
                calls.push_back ({ .index = index });
                found = calls.rbegin();
            }

            auto* call = &*found;

            if (id.isNotEmpty())
                call->id = id;

            if (name.isNotEmpty())
                call->name = name;

            if (const auto& arguments = at (given, { "function", "arguments" }); arguments.isRecord())
                call->arguments += writeJson (arguments);
            else
                call->arguments += getBytes (arguments.asText().value_or (juce::String()));

            if (const auto& extra = at (given, { "extra_content" }); ! extra.isNone())
                call->extra = extra;
        }

        void complete (ChatAnswer& answer) override
        {
            if (finishReason.isEmpty() && ! sentDone)
                return;

            auto written = CommandValue::makeList();
            int count = 0;

            for (const auto& each : calls)
            {
                ChatToolCall call { .id = each.id.isNotEmpty() ? each.id : "call_" + juce::String (++count), .name = each.name };
                readArguments (call, each.arguments);
                auto item =
                    record ({ { "id", call.id },
                              { "type", "function" },
                              { "function", record ({ { "name", call.name }, { "arguments", toString (writeJson (call.arguments)) } }) } });

                if (! each.extra.isNone())
                    item.set ("extra_content", each.extra);

                written.add (std::move (item));
                answer.calls.push_back (std::move (call));
            }

            answer.raw = record ({ { "role", "assistant" }, { "content", toString (text) } });

            if (written.size() > 0)
                answer.raw.set ("tool_calls", std::move (written));

            answer.end = finishReason == "length"           ? ChatAnswer::End::cutShort
                         : finishReason == "content_filter" ? ChatAnswer::End::declined
                                                            : ChatAnswer::End::finished;
        }

        std::vector<Call> calls;
        juce::String finishReason;
    };

    //==============================================================================
    // Ollama's chat: a JSON object a line.
    class OllamaReader final : public ChatAnswerReader
    {
    public:
        using ChatAnswerReader::ChatAnswerReader;

    private:
        void readLine (std::string_view line) override
        {
            if (! line.empty())
                readJsonEvent (line);
        }

        void readEvent (const CommandValue& event) override
        {
            if (event.find ("error") != nullptr)
                return breakOff (textAt (event, { "error" }));

            addText (textAt (event, { "message", "content" }));
            thinking += getBytes (textAt (event, { "message", "thinking" }));
            addAll (calls, at (event, { "message", "tool_calls" }));

            if (at (event, { "done" }).asBoolean().value_or (false))
                doneReason = textAt (event, { "done_reason" }).isNotEmpty() ? textAt (event, { "done_reason" }) : juce::String ("stop");
        }

        void complete (ChatAnswer& answer) override
        {
            if (doneReason.isEmpty())
                return;

            for (int i = 0; i < calls.size(); ++i)
            {
                ChatToolCall call { .id = textAt (calls[i], { "id" }), .name = textAt (calls[i], { "function", "name" }) };

                if (call.id.isEmpty())
                    call.id = "call_" + juce::String (i + 1);

                const auto& arguments = at (calls[i], { "function", "arguments" });

                if (arguments.isRecord())
                    call.arguments = arguments;
                else
                    readArguments (call, getBytes (arguments.asText().value_or (juce::String())));

                answer.calls.push_back (std::move (call));
            }

            answer.raw = record ({ { "role", "assistant" }, { "content", toString (text) } });

            if (! thinking.empty())
                answer.raw.set ("thinking", toString (thinking));

            if (calls.size() > 0)
                answer.raw.set ("tool_calls", calls);

            answer.end = doneReason == "length" ? ChatAnswer::End::cutShort : ChatAnswer::End::finished;
        }

        std::string thinking;
        CommandValue calls = CommandValue::makeList();
        juce::String doneReason;
    };

    //==============================================================================
    // Whether a model of OpenAI's or Google's list talks, as far as its name says: the lists hold every kind.
    bool canTalk (ChatProvider provider, const juce::String& id)
    {
        static const juce::StringArray others { "audio", "realtime", "image", "transcribe", "tts",         "search",
                                                "embed", "instruct", "live",  "robotics",   "computer-use" };

        for (const auto& other : others)
            if (id.containsIgnoreCase (other))
                return false;

        if (provider == ChatProvider::openAi)
            return id.startsWith ("gpt-") || (id.length() > 1 && id[0] == 'o' && juce::CharacterFunctions::isDigit (id[1]));

        return provider != ChatProvider::gemini || id.startsWith ("gemini-");
    }
} // namespace

//==============================================================================
const ChatProviderFacts& getFacts (ChatProvider provider)
{
    for (const auto& facts : providers)
        if (facts.provider == provider)
            return facts;

    return providers[0];
}

ChatProvider findChatProvider (const juce::String& id)
{
    for (const auto& facts : providers)
        if (id == facts.id)
            return facts.provider;

    return ChatProvider::none;
}

juce::String getProviderName (ChatProvider provider)
{
    switch (provider)
    {
        case ChatProvider::ollama:
            return words::providers::ollama;
        case ChatProvider::lmStudio:
            return words::providers::lmStudio;
        case ChatProvider::claude:
            return words::providers::claude;
        case ChatProvider::openAi:
            return words::providers::openAi;
        case ChatProvider::gemini:
            return words::providers::gemini;
        case ChatProvider::other:
            return words::providers::other;
        case ChatProvider::none:
            break;
    }

    return words::providers::none;
}

bool isAllowedChatAddress (const juce::String& address, bool withKey)
{
    const auto parts = readAddress (address);

    if (! parts.has_value())
        return false;

    return parts->isHttps || isThisComputer (parts->host) || (! withKey && isOnLocalNetwork (parts->host));
}

bool isOnThisComputer (const juce::String& address)
{
    const auto parts = readAddress (address);
    return parts.has_value() && isThisComputer (parts->host);
}

juce::String tidyChatAddress (const juce::String& address)
{
    return address.trim().trimCharactersAtEnd ("/");
}

bool isChatKey (const juce::String& key)
{
    if (key.isEmpty() || key.length() > maxKeyLength)
        return false;

    for (auto text = key.getCharPointer(); ! text.isEmpty();)
        if (const auto c = text.getAndAdvance(); c <= 0x20 || c >= 0x7f)
            return false;

    return true;
}

juce::String makeOrigin (const ChatConnection& connection)
{
    const auto& facts = getFacts (connection.provider);
    const auto server = juce::String (facts.id) + " " + connection.address;
    return facts.format == ChatFormat::claude ? server : server + " " + connection.model;
}

ChatHttpRequest makeAnswerRequest (const ChatConnection& connection, const juce::String& instructions,
                                   const std::vector<ChatMessage>& conversation, const std::vector<AiTool>& tools)
{
    ChatHttpRequest request;
    request.headers = makeHeaders (connection, true);

    // not user text in the block below: the servers' paths
    switch (getFacts (connection.provider).format)
    {
        case ChatFormat::claude:
            request.address = connection.address + "/messages";
            request.body = writeJson (makeClaudeBody (connection, instructions, conversation, tools));
            break;

        case ChatFormat::responses:
            request.address = connection.address + "/responses";
            request.body = writeJson (makeResponsesBody (connection, instructions, conversation, tools));
            break;

        case ChatFormat::completions:
            request.address = connection.address + "/chat/completions";
            request.body = writeJson (makeCompletionsBody (connection, instructions, conversation, tools));
            break;

        case ChatFormat::ollama:
            request.address = connection.address + "/api/chat";
            request.body = writeJson (makeCompletionsBody (connection, instructions, conversation, tools));
            break;
    }

    return request;
}

// not user text in the block below: the servers' paths
ChatHttpRequest makeModelsRequest (const ChatConnection& connection)
{
    const auto format = getFacts (connection.provider).format;
    const auto path = format == ChatFormat::ollama ? "/api/tags" : (format == ChatFormat::claude ? "/models?limit=1000" : "/models");
    return { .address = connection.address + path, .headers = makeHeaders (connection, false) };
}

std::vector<ChatModel> readChatModels (ChatProvider provider, const CommandValue& answer)
{
    struct Listed
    {
        ChatModel model;
        std::int64_t made = 0;
    };

    std::vector<Listed> listed;

    // not user text in the block below: the lists' fields
    if (provider == ChatProvider::ollama)
    {
        const auto& models = at (answer, { "models" });

        for (int i = 0; i < models.size(); ++i)
        {
            const auto id = textAt (models[i], { "name" });

            // One that only turns text into numbers (an embedding model) can't answer.
            if (id.isNotEmpty() && ! id.containsIgnoreCase ("embed") && ! textAt (models[i], { "details", "family" }).contains ("bert"))
                listed.push_back ({ { .id = id, .name = id, .elsewhere = textAt (models[i], { "remote_host" }).isNotEmpty() } });
        }
    }
    else
    {
        const auto& models = at (answer, { "data" });

        for (int i = 0; i < models.size(); ++i)
        {
            auto id = textAt (models[i], { "id" });

            if (provider == ChatProvider::gemini && id.startsWith ("models/"))
                id = id.substring (7);

            const auto isListOfAllKinds = provider == ChatProvider::openAi || provider == ChatProvider::gemini;

            if (id.isEmpty() || (isListOfAllKinds ? ! canTalk (provider, id) : id.containsIgnoreCase ("embed")))
                continue;

            const auto name = textAt (models[i], { "display_name" });
            const auto isSaidShort = provider == ChatProvider::claude && name.isNotEmpty();
            listed.push_back ({ { .id = id, .name = isSaidShort ? name : id }, at (models[i], { "created" }).asInteger().value_or (0) });
        }
    }

    // A model's dated copy says nothing its own name, listed too, doesn't.
    if (provider == ChatProvider::openAi)
    {
        constexpr int dateLength = 11; // "-2026-08-01"
        juce::StringArray ids;

        for (const auto& each : listed)
            ids.add (each.model.id);

        const auto isDatedCopy = [&ids] (const Listed& each)
        {
            const auto& id = each.model.id;
            const auto date = id.getLastCharacters (dateLength);
            return date.startsWithChar ('-') && date.containsOnly ("-0123456789") && ids.contains (id.dropLastCharacters (dateLength));
        };

        listed.erase (std::remove_if (listed.begin(), listed.end(), isDatedCopy), listed.end());
        std::stable_sort (listed.begin(), listed.end(), [] (const Listed& a, const Listed& b) { return a.made > b.made; });
    }

    std::vector<ChatModel> made;

    for (auto& each : listed)
        made.push_back (std::move (each.model));

    return made;
}

//==============================================================================
ChatAnswerReader::ChatAnswerReader (std::function<void (const juce::String&)> told)
    : onText (std::move (told))
{
}

std::unique_ptr<ChatAnswerReader> ChatAnswerReader::make (ChatFormat format, std::function<void (const juce::String&)> onText)
{
    switch (format)
    {
        case ChatFormat::claude:
            return std::make_unique<ClaudeReader> (std::move (onText));
        case ChatFormat::responses:
            return std::make_unique<ResponsesReader> (std::move (onText));
        case ChatFormat::ollama:
            return std::make_unique<OllamaReader> (std::move (onText));
        case ChatFormat::completions:
            break;
    }

    return std::make_unique<CompletionsReader> (std::move (onText));
}

void ChatAnswerReader::read (std::string_view bytes)
{
    total += bytes.size();

    if (total > maxAnswerBytes)
        breakOff (words::tooLargeAnswer);

    while (! bytes.empty() && ! broken)
    {
        const auto end = bytes.find ('\n');
        pending += bytes.substr (0, end);

        if (pending.size() > maxLineBytes)
            return breakOff (words::tooLargeAnswer);

        if (end == std::string_view::npos)
            return;

        bytes.remove_prefix (end + 1);

        if (! pending.empty() && pending.back() == '\r')
            pending.pop_back();

        const auto whole = std::exchange (pending, {});
        readLine (whole);
    }
}

ChatAnswer ChatAnswerReader::finish()
{
    if (! broken && ! pending.empty())
    {
        const auto last = std::exchange (pending, {});
        readLine (last);
    }

    if (! broken)
        flush();

    ChatAnswer answer;

    if (! broken)
        complete (answer);

    answer.text = toString (text);
    answer.error = whyBroken;
    return answer;
}

void ChatAnswerReader::readJsonEvent (std::string_view json)
{
    if (broken)
        return;

    const auto read = readJson (json);

    if (read.value.has_value())
        readEvent (*read.value);
    else
        breakOff (words::unreadableAnswer);
}

void ChatAnswerReader::addText (const juce::String& added)
{
    if (added.isEmpty())
        return;

    text += getBytes (added);

    if (onText != nullptr)
        onText (added);
}

void ChatAnswerReader::breakOff (const juce::String& why)
{
    broken = true;
    whyBroken = why.isNotEmpty() ? why : juce::String (words::unreadableAnswer);
}

//==============================================================================
juce::String tidyServerWords (const juce::String& said, const juce::String& key)
{
    // On one line, without what isn't a character of its own, at most so long; and never the key, should a server repeat it.
    auto text = key.isNotEmpty() ? said.replace (key, "...") : said;
    juce::String made;
    int count = 0;

    for (auto c = text.getCharPointer(); ! c.isEmpty();)
    {
        const auto next = c.getAndAdvance();
        made << (next < 0x20 || next == 0x7f ? (juce::juce_wchar) ' ' : next);

        if (++count >= maxServerWords)
            break;
    }

    return made.trim();
}

juce::String getServerName (ChatProvider provider, const juce::String& address)
{
    const auto parts = readAddress (address);
    return provider == ChatProvider::other && parts.has_value() ? parts->host : getProviderName (provider);
}

juce::String describeChatFailure (const ChatConnection& connection, int status, const std::string& body, const juce::String& retryAfter)
{
    const auto& facts = getFacts (connection.provider);
    const auto name = getServerName (connection.provider, connection.address);

    if (status == 0)
        return isOnThisComputer (connection.address) ? words::notRunning (name) : words::notReached (name);

    // The server's own words, where it gave some: Google's come as the one item of a list.
    const auto read = readJson (body).value.value_or (CommandValue());
    const auto& answer = read.isList() ? read[0] : read;
    auto said = textAt (answer, { "error", "message" });

    if (said.isEmpty())
        said = textAt (answer, { "error" });

    if (said.isEmpty())
        said = textAt (answer, { "message" });

    said = tidyServerWords (said, connection.key);

    // not user text in the block below: what the servers say

    // Google's refuses a key that is none with a 400, as a request it can't read.
    const auto& details = at (answer, { "error", "details" });
    auto isKeyRefused = status == 401 || said.containsIgnoreCase ("API key not valid");

    for (int i = 0; i < details.size(); ++i)
        isKeyRefused = isKeyRefused || textAt (details[i], { "reason" }) == "API_KEY_INVALID";

    if (isKeyRefused)
        return connection.key.isNotEmpty() ? words::keyRefused (name) : words::keyWanted (name);

    if (status == 402 || textAt (answer, { "error", "code" }) == "insufficient_quota")
        return words::noCredit (name);

    if (said.contains ("does not support tools"))
        return words::noTools (connection.model);

    if (status == 429)
        return retryAfter.getIntValue() > 0 ? words::tooManyFor (name, retryAfter.getIntValue()) : words::tooMany (name);

    // A server on the user's own computer says what it lacks (memory, a model's file); a provider's, only that it is in trouble.
    if (status >= 500 && (said.isEmpty() || facts.needsKey))
        return words::serverTrouble (name, status);

    return said.isNotEmpty() ? words::refusedSaying (name, said) : words::refused (name, status);
}
} // namespace phazite
