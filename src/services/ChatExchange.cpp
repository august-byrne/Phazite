// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ChatExchange.h"
#include "services/Download.h"
#include "services/HttpAnswerReader.h"
#include "services/SocketWriter.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <utility>

namespace phazite
{
namespace
{
    // The most one read asks for, and one piece holds.
    constexpr size_t pieceBytes = 4096;

    // How much one read of an answer shown as it is written asks JUCE's web stream for: it gives nothing until all that was
    // asked for has come, on every system, so such an answer is read a byte at a time, from what the system holds of it. JUCE
    // workaround W80 (docs/juce-workarounds.md).
    constexpr int streamedRead = 1;

    // Over a plain socket: each wait, before it looks again whether it was cancelled; the most each of a server's addresses has
    // to take the connection, a wait that nothing ends; and how long the answer of a server that didn't take the whole request
    // is waited for.
    constexpr int waitMilliseconds = 50, connectMilliseconds = 5000, earlyAnswerMilliseconds = 1000;

    bool isStreamed (const ChatExchange::Result& result, const ChatExchange::TakePiece& takePiece)
    {
        return result.status == 200 && takePiece != nullptr;
    }

    // Takes what came of an answer's body, once its status is known. False where no more of it is wanted.
    bool takeBody (std::string_view came, const ChatExchange::TakePiece& takePiece, ChatExchange::Result& result)
    {
        if (isStreamed (result, takePiece))
            return takePiece (came);

        const auto room = (result.status == 200 ? ChatExchange::maxBodyBytes : ChatExchange::maxErrorBytes) - result.body.size();
        result.body.append (came.substr (0, room));
        result.whole = came.size() <= room;
        return result.whole;
    }

    // Where an address leads, for a connection made here. Only one Phazite allows comes to it (isAllowedChatAddress()).
    struct Destination
    {
        juce::String server {}; // as the address names it, its port with it
        juce::String host {};
        int port = 80;
        juce::String target {}; // what is asked of it
    };

    Destination readDestination (const juce::String& address)
    {
        const auto rest = address.fromFirstOccurrenceOf ("://", false, false);
        Destination found { .server = rest.upToFirstOccurrenceOf ("/", false, false) };
        found.target = rest.substring (found.server.length());

        if (found.target.isEmpty())
            found.target = "/";

        // An IPv6 address, in brackets, has colons of its own.
        const auto colon = found.server.lastIndexOfChar (':');
        const auto hasPort = colon > found.server.lastIndexOfChar (']');
        found.host = (hasPort ? found.server.substring (0, colon) : found.server).removeCharacters ("[]");

        if (hasPort)
            found.port = found.server.substring (colon + 1).getIntValue();

        return found;
    }

    // not user text in the block below: HTTP's own words
    std::string writeRequest (const ChatHttpRequest& request, const Destination& destination)
    {
        juce::String head;
        head << (request.body.has_value() ? "POST " : "GET ") << destination.target << " HTTP/1.1\r\nHost: " << destination.server
             << "\r\nConnection: close\r\n";

        for (const auto& line : juce::StringArray::fromLines (request.headers))
            if (line.isNotEmpty())
                head << line << "\r\n";

        if (request.body.has_value())
            head << "Content-Length: " << juce::String ((juce::int64) request.body->size()) << "\r\n";

        return (head + "\r\n").toStdString() + request.body.value_or (std::string());
    }
} // namespace

ChatExchange::Result ChatExchange::run (const ChatHttpRequest& request, int timeout, const TakePiece& takePiece)
{
    Result result;

    // On a Linux without libcurl JUCE's web stream would still ask over HTTP, as JUCE's own client, which isn't used: a cancel
    // races with its reads, a read caught by one waits its whole limit, and a server that leaves ends the program. JUCE
    // workaround W82 (docs/juce-workarounds.md).
    if (Download::canUseWeb())
        runOverWeb (request, timeout, takePiece, result);
    else if (request.address.startsWithIgnoreCase ("http:")) // not user text: an address's scheme
        runOverSocket (request, timeout, takePiece, result);

    return result;
}

void ChatExchange::cancel()
{
    const juce::ScopedLock sl (lock);
    cancelled = true;

    if (stream != nullptr)
        stream->cancel(); // ends a connect or a read that waits
}

void ChatExchange::runOverWeb (const ChatHttpRequest& request, int timeout, const TakePiece& takePiece, Result& result)
{
    auto url = juce::URL (request.address);

    if (request.body.has_value())
        url = url.withPOSTData (juce::MemoryBlock (request.body->data(), request.body->size()));

    auto made = std::make_unique<WebStream> (url, false);
    made->withExtraHeaders (request.headers).withConnectionTimeout (timeout).withNumRedirectsToFollow (0);
    auto& reading = *made;

    {
        const juce::ScopedLock sl (lock);

        if (cancelled)
            return;

        stream = std::move (made);
    }

    if (reading.connect (nullptr) && ! cancelled)
    {
        result.status = reading.getStatusCode();
        result.retryAfter = reading.getResponseHeaders()["Retry-After"]; // not user text: an HTTP header's name

        const auto streamed = isStreamed (result, takePiece);
        std::array<char, pieceBytes> block;
        std::string piece;

        while (! cancelled)
        {
            const auto got = reading.read (block.data(), streamed ? streamedRead : (int) block.size());

            if (got <= 0)
                break;

            piece.append (block.data(), (size_t) got);

            // Read by the byte, a piece goes on at each line's end.
            if (! streamed || piece.back() == '\n' || piece.size() >= pieceBytes)
                if (! takeBody (std::exchange (piece, {}), takePiece, result))
                    break;
        }

        if (! piece.empty() && ! cancelled)
            takeBody (piece, takePiece, result);
    }

    const juce::ScopedLock sl (lock);
    stream = nullptr;
}

void ChatExchange::runOverSocket (const ChatHttpRequest& request, int timeout, const TakePiece& takePiece, Result& result)
{
    using Clock = std::chrono::steady_clock;
    const auto destination = readDestination (request.address);
    juce::StreamingSocket socket;

    // This thread alone uses the socket, and looks at `cancelled` after each short wait.
    if (cancelled || ! socket.connect (destination.host, destination.port, std::min (timeout, connectMilliseconds)))
        return;

    // A server that refuses a request (one too large, a wrong key) can say so and close before it has read it all: the rest
    // can't be sent then, and what it said is read all the same.
    const auto isSent = writeToSocket (socket, writeRequest (request, destination), timeout, [this] { return isCancelled(); });

    HttpAnswerReader reader;
    const HttpAnswerReader::TakeBody take = [&] (std::string_view came)
    {
        result.status = reader.getStatus();
        return takeBody (came, takePiece, result);
    };
    std::array<char, pieceBytes> block;
    auto end = Clock::now() + std::chrono::milliseconds (isSent ? timeout : earlyAnswerMilliseconds);

    while (! cancelled && Clock::now() < end)
    {
        if (socket.waitUntilReady (true, waitMilliseconds) == 0)
            continue;

        // Read where the connection failed too: what came before is still there. 0 once nothing is, the server having closed it.
        const auto got = socket.read (block.data(), (int) block.size(), false);

        if (got <= 0 || ! reader.read ({ block.data(), (size_t) got }, take))
            break;

        end = Clock::now() + std::chrono::milliseconds (timeout);
    }

    result.status = reader.getStatus();
    result.retryAfter = reader.getHeader ("retry-after");
}
} // namespace phazite
