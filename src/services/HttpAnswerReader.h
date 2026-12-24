// SPDX-License-Identifier: AGPL-3.0-or-later
// An HTTP server's answer read as its bytes come, however they are cut (HttpAnswerReader): its status, its headers, and its
// body handed on by its length, by its chunks, or until the server closes the connection. A reader of bytes alone, for a
// model's server asked over a plain socket (ChatExchange.h). A line may end in a line feed alone, as HTTP lets a client read
// it. It bounds the lines and how many there are; how much of the body is wanted, whoever takes it says.
#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
class HttpAnswerReader
{
public:
    // Takes the next bytes of the body, never none, once the status and the headers are in: false where no more are wanted.
    using TakeBody = std::function<bool (std::string_view)>;

    // Reads the next bytes of the answer. False where no more are worth reading: it is whole, isn't HTTP, or its taker wants
    // no more.
    bool read (std::string_view bytes, const TakeBody&);

    int getStatus() const noexcept { return status; }        // 0 until the headers are in, and for what isn't HTTP
    juce::String getHeader (const juce::String& name) const; // the first of that name, in any case, or nothing

    // A line of the head, of a chunk's size or after the chunks; and how many of them the head and what follows the chunks have
    // together.
    static constexpr std::size_t maxLineBytes = 16 * 1024;
    static constexpr int maxHeadLines = 200;

private:
    enum class Part
    {
        statusLine,
        headers,
        counted,     // a body by its length, of which `left` bytes are to come
        untilClosed, // a body without one
        chunkSize,
        chunk, // of which `left` bytes are to come
        chunkEnd,
        trailers,
        over
    };

    Part part = Part::statusLine;
    std::string line; // the one being read, as far as it came
    int headLines = 0;
    int said = 0;   // the status line's
    int status = 0; // the answer's own, once its headers are in
    std::vector<std::pair<juce::String, juce::String>> headers;
    std::uint64_t left = 0;

    void readLine (const juce::String&);
    void readStatusLine (const juce::String&);
    void finishHead();
    void readChunkSize (const juce::String&);
};
} // namespace phazite
