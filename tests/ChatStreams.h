// SPDX-License-Identifier: AGPL-3.0-or-later
// One answer, the same text and the same call of a tool, as each kind of model's server streams it (services/ChatFormats.h),
// and read whole or cut at any of its bytes: for the tests of the formats and the fuzzer.
#pragma once

#include "TestHelpers.h"
#include "services/ChatFormats.h"

#include <juce_core/juce_core.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace phazite::test
{
struct ReadAnswer
{
    ChatAnswer answer;
    juce::String told; // the text as it came
};

// Read from a stream cut at some of its bytes.
inline ReadAnswer readAnswer (ChatFormat format, std::string_view stream, const std::vector<std::size_t>& cuts = {})
{
    ReadAnswer made;
    const auto reader = ChatAnswerReader::make (format, [&made] (const juce::String& added) { made.told << added; });
    std::size_t from = 0;

    for (const auto cut : cuts)
    {
        reader->read (stream.substr (from, cut - from));
        from = cut;
    }

    reader->read (stream.substr (from));
    made.answer = reader->finish();
    return made;
}

// not user text in the block below: what each server sends, as its documentation shows it
inline const std::string claudeStream =
    "event: message_start\r\n"
    "data: {\"type\":\"message_start\",\"message\":{\"id\":\"msg_1\",\"role\":\"assistant\",\"content\":[]}}\r\n\r\n"
    ": a comment\r\n\r\n"
    "event: content_block_start\r\n"
    "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\",\"signature\":\"\"}}\r\n\r\n"
    "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"signature_delta\",\"signature\":\"c2ln\"}}\r\n\r\n"
    "data: {\"type\":\"content_block_stop\",\"index\":0}\r\n\r\n"
    "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\r\n\r\n"
    "event: ping\r\ndata: {\"type\":\"ping\"}\r\n\r\n"
    "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"Gr\xc3\xb6\xc3\x9f\"}}\r\n\r\n"
    "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"er \xe2\x99\xaa\"}}\r\n\r\n"
    "data: {\"type\":\"content_block_stop\",\"index\":1}\r\n\r\n"
    "data: {\"type\":\"content_block_start\",\"index\":2,\"content_block\":{\"type\":\"tool_use\",\"id\":\"toolu_1\",\"name\":\"tempo_set\","
    "\"input\":{}}}\r\n\r\n"
    "data: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"bp\"}}\r\n\r\n"
    "data: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"m\\\":140}\"}}\r\n\r\n"
    "data: {\"type\":\"content_block_stop\",\"index\":2}\r\n\r\n"
    "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"tool_use\"},\"usage\":{\"output_tokens\":9}}\r\n\r\n"
    "event: message_stop\r\ndata: {\"type\":\"message_stop\"}\r\n\r\n";

inline const std::string responsesStream =
    "event: response.created\ndata: {\"type\":\"response.created\",\"response\":{\"id\":\"resp_1\"}}\n\n"
    "event: response.output_item.done\n"
    "data: {\"type\":\"response.output_item.done\",\"output_index\":0,\"item\":{\"type\":\"reasoning\",\"id\":\"rs_1\",\"summary\":[],"
    "\"encrypted_content\":\"c2ln\"}}\n\n"
    "data: {\"type\":\"response.output_text.delta\",\"output_index\":1,\"delta\":\"Gr\xc3\xb6\xc3\x9f\"}\n\n"
    "data: {\"type\":\"response.output_text.delta\",\"output_index\":1,\"delta\":\"er \xe2\x99\xaa\"}\n\n"
    "data: {\"type\":\"response.output_item.done\",\"output_index\":1,\"item\":{\"type\":\"message\",\"id\":\"msg_1\",\"role\":\"assistant\","
    "\"content\":[{\"type\":\"output_text\",\"text\":\"Gr\xc3\xb6\xc3\x9f"
    "er \xe2\x99\xaa\"}]}}\n\n"
    "data: {\"type\":\"response.function_call_arguments.delta\",\"output_index\":2,\"delta\":\"{\\\"bpm\\\"\"}\n\n"
    "data: {\"type\":\"response.output_item.done\",\"output_index\":2,\"item\":{\"type\":\"function_call\",\"id\":\"fc_1\","
    "\"call_id\":\"toolu_1\",\"name\":\"tempo_set\",\"arguments\":\"{\\\"bpm\\\":140}\"}}\n\n"
    "event: response.completed\ndata: {\"type\":\"response.completed\",\"response\":{\"id\":\"resp_1\",\"status\":\"completed\"}}\n\n";

inline const std::string completionsStream =
    "data: {\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":\"Gr\xc3\xb6\xc3\x9f\"},\"finish_reason\":null}]}\n\n"
    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"er \xe2\x99\xaa\"}}]}\n\n"
    "data: {\"choices\":[{\"index\":0,\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"toolu_1\",\"type\":\"function\",\"function\":"
    "{\"name\":\"tempo_set\",\"arguments\":\"\"}}]}}]}\n\n"
    "data: {\"choices\":[{\"index\":0,\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"arguments\":\"{\\\"bpm\\\"\"}}]}}]}\n\n"
    "data: {\"choices\":[{\"index\":0,\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"arguments\":\":140}\"}}]}}]}\n\n"
    "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n"
    "data: {\"choices\":[],\"usage\":{\"total_tokens\":9}}\n\n"
    "data: [DONE]\n\n";

inline const std::string ollamaStream =
    "{\"model\":\"qwen3:8b\",\"message\":{\"role\":\"assistant\",\"content\":\"\",\"thinking\":\"Hm\"},\"done\":false}\n"
    "{\"model\":\"qwen3:8b\",\"message\":{\"role\":\"assistant\",\"content\":\"Gr\xc3\xb6\xc3\x9f\"},\"done\":false}\n"
    "{\"model\":\"qwen3:8b\",\"message\":{\"role\":\"assistant\",\"content\":\"er \xe2\x99\xaa\"},\"done\":false}\n"
    "{\"model\":\"qwen3:8b\",\"message\":{\"role\":\"assistant\",\"content\":\"\",\"tool_calls\":[{\"id\":\"toolu_1\",\"function\":"
    "{\"name\":\"tempo_set\",\"arguments\":{\"bpm\":140}}}]},\"done\":false}\n"
    "{\"model\":\"qwen3:8b\",\"message\":{\"role\":\"assistant\",\"content\":\"\"},\"done\":true,\"done_reason\":\"stop\"}\n";

struct ChatStream
{
    ChatFormat format;
    const std::string* bytes;
};

inline const ChatStream chatStreams[] { { ChatFormat::claude, &claudeStream },
                                        { ChatFormat::responses, &responsesStream },
                                        { ChatFormat::completions, &completionsStream },
                                        { ChatFormat::ollama, &ollamaStream } };
} // namespace phazite::test
