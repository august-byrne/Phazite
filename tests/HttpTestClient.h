// SPDX-License-Identifier: AGPL-3.0-or-later
// A client of AI Control's HTTP server (src/services/HttpServer.h) over a real socket to 127.0.0.1, for the tests: it sends
// bytes and reads answers by their Content-Length, from whatever thread it is used on. Every wait has the hang timeout as
// its limit.
#pragma once

#include "TestHelpers.h"

#include <juce_core/juce_core.h>

#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace phazite::test
{
// How long a connection that must fail is tried: on Windows JUCE's connect() waits its whole limit for a refusal, as it
// waits for the socket to be writable alone, which a refused one never is. A time out is the outcome these tests ask for,
// so a short limit can't fail them on a loaded machine (a connection this computer takes comes in milliseconds). JUCE
// workaround T14 (docs/juce-workarounds.md).
inline constexpr int refusedWithin = 1000;

// An answer as the client reads it.
struct HttpTestAnswer
{
    int status = 0;
    std::map<juce::String, juce::String> headers; // names in small letters
    std::string body;

    // A header's value by its name in small letters, or nothing.
    juce::String getHeader (const juce::String& name) const
    {
        const auto found = headers.find (name);
        return found != headers.end() ? found->second : juce::String();
    }
};

class HttpTestClient
{
public:
    explicit HttpTestClient (int port) { connected = socket.connect ("127.0.0.1", port, hangTimeout); }

    bool send (std::string_view bytes)
    {
        std::size_t sent = 0;

        while (sent < bytes.size())
        {
            if (socket.waitUntilReady (false, hangTimeout) != 1)
                return false;

            const auto written = socket.write (bytes.data() + sent, (int) (bytes.size() - sent));

            if (written < 0)
                return false;

            sent += (std::size_t) written;
        }

        return true;
    }

    // The next answer, or none where the connection closes first.
    std::optional<HttpTestAnswer> receive()
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds (hangTimeout);

        for (;;)
        {
            if (const auto headEnd = buffer.find ("\r\n\r\n"); headEnd != std::string::npos)
            {
                HttpTestAnswer answer;
                const auto lines = juce::StringArray::fromLines (juce::String (buffer.substr (0, headEnd)));
                answer.status = lines[0].fromFirstOccurrenceOf (" ", false, false).getIntValue();

                for (int i = 1; i < lines.size(); ++i)
                    answer.headers[lines[i].upToFirstOccurrenceOf (":", false, false).toLowerCase()] =
                        lines[i].fromFirstOccurrenceOf (":", false, false).trim();

                const auto length = (std::size_t) answer.headers["content-length"].getLargeIntValue();

                if (buffer.size() >= headEnd + 4 + length)
                {
                    answer.body = buffer.substr (headEnd + 4, length);
                    buffer.erase (0, headEnd + 4 + length);
                    return answer;
                }
            }

            if (! readMore (end))
                return std::nullopt;
        }
    }

    // Sends a request and reads its answer.
    std::optional<HttpTestAnswer> ask (std::string_view request)
    {
        if (! send (request))
            return std::nullopt;

        return receive();
    }

    // Whether the server closes the connection (within the hang timeout), whatever it sends first.
    bool closesByServer()
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds (hangTimeout);

        while (readMore (end))
            buffer.clear();

        return std::chrono::steady_clock::now() < end;
    }

    juce::StreamingSocket socket;
    bool connected = false;

private:
    std::string buffer;

    bool readMore (std::chrono::steady_clock::time_point end)
    {
        char chunk[4096];

        while (std::chrono::steady_clock::now() < end)
        {
            const auto ready = socket.waitUntilReady (true, 50);

            if (ready < 0)
                return false;

            if (ready == 0)
                continue;

            const auto got = socket.read (chunk, (int) sizeof (chunk), false);

            if (got <= 0)
                return false;

            buffer.append (chunk, (std::size_t) got);
            return true;
        }

        return false;
    }
};
} // namespace phazite::test
