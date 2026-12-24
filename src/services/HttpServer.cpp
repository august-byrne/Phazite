// SPDX-License-Identifier: AGPL-3.0-or-later
#include "HttpServer.h"

#include <algorithm>
#include <chrono>
#include <exception>

#include <PhaziteText/services.h>

namespace phazite
{
namespace words = ::phazite::text::services;

namespace
{
    // How long each wait of the server's threads lasts before it looks again at whether it should stop.
    constexpr int waitMilliseconds = 50;

    // The most bytes one read takes, and one write gives, at a time.
    constexpr int readBytes = 16 * 1024;
    constexpr std::size_t writeBytes = 64 * 1024;

    constexpr std::size_t maxMethodBytes = 32;
    constexpr std::size_t maxChunkSizeDigits = 8;   // a chunk of up to 4 GiB, which the body's limit stops long before
    constexpr std::size_t maxChunkLineBytes = 1024; // a chunk's size line, its extensions with it
    constexpr int maxEmptyLinesBefore = 8;          // before the request line, which RFC 9112 asks a server to pass over

    using Clock = std::chrono::steady_clock;

    bool isTokenChar (unsigned char c)
    {
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
            return true;

        // not user text: HTTP's token characters besides letters and digits (RFC 9110, section 5.6.2)
        return std::string_view ("!#$%&'*+-.^_`|~").find ((char) c) != std::string_view::npos;
    }

    bool isToken (std::string_view text)
    {
        return ! text.empty() && std::all_of (text.begin(), text.end(), [] (char c) { return isTokenChar ((unsigned char) c); });
    }

    bool isDigits (std::string_view text)
    {
        return ! text.empty() && std::all_of (text.begin(), text.end(), [] (char c) { return c >= '0' && c <= '9'; });
    }

    int hexValue (char c)
    {
        if (c >= '0' && c <= '9')
            return c - '0';

        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;

        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;

        return -1;
    }

    std::string_view trimSpaces (std::string_view text)
    {
        while (! text.empty() && (text.front() == ' ' || text.front() == '\t'))
            text.remove_prefix (1);

        while (! text.empty() && (text.back() == ' ' || text.back() == '\t'))
            text.remove_suffix (1);

        return text;
    }

    juce::String toText (std::string_view bytes)
    {
        return juce::String::fromUTF8 (bytes.data(), (int) bytes.size());
    }

    // Where the line that starts at a place in the bytes ends: found (its length, without its CR LF), not yet, or never (a CR
    // or an LF in it that isn't the CR LF that ends it).
    struct Line
    {
        enum class End
        {
            found,
            more,
            bad
        };

        End end = End::more;
        std::size_t length = 0;
    };

    Line findLine (std::string_view bytes, std::size_t from)
    {
        for (auto i = from; i < bytes.size(); ++i)
        {
            const auto c = bytes[i];

            if (c == '\n')
                return { Line::End::bad, 0 };

            if (c == '\r')
            {
                if (i + 1 == bytes.size())
                    return { Line::End::more, 0 };

                if (bytes[i + 1] != '\n')
                    return { Line::End::bad, 0 };

                return { Line::End::found, i - from };
            }
        }

        return { Line::End::more, 0 };
    }

    // findLine() for a line looked through as far as `scanned` already, which it goes on from, and leaves where it stopped
    // (on a CR that may be the line's end); `looked` counts the bytes it looks at.
    Line findLineFrom (std::string_view bytes, std::size_t from, std::size_t& scanned, std::size_t& looked)
    {
        for (auto i = std::max (from, scanned); i < bytes.size(); ++i)
        {
            ++looked;
            const auto c = bytes[i];

            if (c == '\n')
                return { Line::End::bad, 0 };

            if (c == '\r')
            {
                if (i + 1 == bytes.size())
                {
                    scanned = i;
                    return { Line::End::more, 0 };
                }

                if (bytes[i + 1] != '\n')
                    return { Line::End::bad, 0 };

                return { Line::End::found, i - from };
            }
        }

        scanned = bytes.size();
        return { Line::End::more, 0 };
    }

    // A header field's value: tabs, spaces, visible ASCII, and UTF-8 beyond ASCII; no other control character.
    bool isFieldValue (std::string_view value)
    {
        auto beyondAscii = false;

        for (const auto c : value)
        {
            const auto byte = (unsigned char) c;

            if ((byte < 0x20 && byte != '\t') || byte == 0x7f)
                return false;

            beyondAscii = beyondAscii || byte >= 0x80;
        }

        return ! beyondAscii || juce::CharPointer_UTF8::isValidString (value.data(), (int) value.size());
    }

    // A header line, "name: value", as a name in small letters and its value trimmed; none for one HTTP doesn't allow.
    std::optional<std::pair<juce::String, juce::String>> readField (std::string_view line)
    {
        if (line.empty() || line.front() == ' ' || line.front() == '\t') // a folded line, which HTTP/1.1 no longer allows
            return std::nullopt;

        const auto colon = line.find (':');

        if (colon == std::string_view::npos || ! isToken (line.substr (0, colon)))
            return std::nullopt;

        const auto value = trimSpaces (line.substr (colon + 1));

        if (! isFieldValue (value))
            return std::nullopt;

        return std::make_pair (toText (line.substr (0, colon)).toLowerCase(), toText (value));
    }

    HttpParse makeRefusal (int status)
    {
        HttpParse parse;
        parse.outcome = HttpParse::Outcome::refused;
        parse.status = status;
        return parse;
    }

    HttpParse makeNeedMore (std::size_t wanted = 0)
    {
        HttpParse parse;
        parse.wanted = wanted;
        return parse;
    }

    // The request line's version: 1.1 or 1.0, refused (505) for another HTTP, or none (400) for no version at all.
    enum class Version
    {
        http11,
        http10,
        other,
        none
    };

    Version readVersion (std::string_view text)
    {
        if (text == "HTTP/1.1")
            return Version::http11;

        if (text == "HTTP/1.0")
            return Version::http10;

        const auto isDigit = [] (char c) { return c >= '0' && c <= '9'; };

        if (text.size() == 8 && text.substr (0, 5) == "HTTP/" && isDigit (text[5]) && text[6] == '.' && isDigit (text[7]))
            return Version::other;

        return Version::none;
    }

} // namespace

//==============================================================================
std::optional<juce::String> HttpRequest::getHeader (std::string_view name) const
{
    std::optional<juce::String> found;

    for (const auto& [each, value] : headers)
    {
        if (each == toText (name))
        {
            if (found.has_value())
                return std::nullopt;

            found = value;
        }
    }

    return found;
}

int HttpRequest::countHeader (std::string_view name) const
{
    const auto wanted = toText (name);
    return (int) std::count_if (headers.begin(), headers.end(), [&wanted] (const auto& header) { return header.first == wanted; });
}

juce::String HttpRequest::getPath() const
{
    return target.upToFirstOccurrenceOf ("?", false, false);
}

namespace
{
    // A request's head, read whole, or why not yet or never.
    struct HeadRead
    {
        HttpParse parse;           // refused, needMore, or request: the head read, its body not yet
        std::size_t bodyStart = 0; // where its body begins
        bool chunked = false;      // its body is chunked, else Content-Length long (0 without one)
        std::size_t length = 0;
        std::size_t checkAt = 0; // needMore: with no line ended, the bytes at which a limit is passed
    };

    HeadRead refuseHead (int status)
    {
        HeadRead read;
        read.parse = makeRefusal (status);
        return read;
    }

    HeadRead readHead (std::string_view bytes, const HttpLimits& limits)
    {
        // Empty lines before the request line are passed over, as RFC 9112 (section 2.2) asks.
        std::size_t pos = 0;

        for (int empty = 0; bytes.size() - pos >= 2 && bytes[pos] == '\r' && bytes[pos + 1] == '\n'; ++empty)
        {
            if (empty == maxEmptyLinesBefore)
                return refuseHead (400);

            pos += 2;
        }

        const auto headStart = pos;
        const auto overHead = [&] (std::size_t end) { return end - headStart > limits.maxHeadBytes; };
        const auto needMore = [&] (std::size_t checkAt)
        {
            HeadRead read;
            read.checkAt = checkAt;
            return read;
        };

        // The request line: a method, a target and a version, a space between each.
        const auto requestLine = findLine (bytes, pos);

        if (requestLine.end == Line::End::bad)
            return refuseHead (400);

        if (requestLine.end == Line::End::more)
        {
            const auto lineLimit = limits.maxTargetBytes + maxMethodBytes + 16;

            if (bytes.size() - pos > lineLimit)
                return refuseHead (414);

            return overHead (bytes.size()) ? refuseHead (431) : needMore (std::min (pos + lineLimit, headStart + limits.maxHeadBytes) + 1);
        }

        const auto line = bytes.substr (pos, requestLine.length);
        const auto firstSpace = line.find (' ');
        const auto secondSpace = firstSpace == std::string_view::npos ? std::string_view::npos : line.find (' ', firstSpace + 1);

        if (secondSpace == std::string_view::npos || line.find (' ', secondSpace + 1) != std::string_view::npos)
            return refuseHead (400);

        const auto method = line.substr (0, firstSpace);
        const auto target = line.substr (firstSpace + 1, secondSpace - firstSpace - 1);
        const auto version = readVersion (line.substr (secondSpace + 1));

        if (! isToken (method) || method.size() > maxMethodBytes)
            return refuseHead (400);

        if (target.size() > limits.maxTargetBytes)
            return refuseHead (414);

        if (target.empty() || (target.front() != '/' && target != "*")
            || ! std::all_of (target.begin(), target.end(), [] (char c) { return c > 0x20 && c < 0x7f; }))
            return refuseHead (400);

        if (version == Version::none)
            return refuseHead (400);

        if (version == Version::other)
            return refuseHead (505);

        if (overHead (pos + requestLine.length + 2))
            return refuseHead (431);

        HttpRequest request;
        request.method = toText (method);
        request.target = toText (target);
        request.http10 = version == Version::http10;
        pos += requestLine.length + 2;

        // The headers, to the empty line that ends the head.
        for (;;)
        {
            const auto header = findLine (bytes, pos);

            if (header.end == Line::End::bad)
                return refuseHead (400);

            if (header.end == Line::End::more)
                return overHead (bytes.size()) ? refuseHead (431) : needMore (headStart + limits.maxHeadBytes + 1);

            if (overHead (pos + header.length + 2))
                return refuseHead (431);

            if (header.length == 0)
            {
                pos += 2;
                break;
            }

            auto field = readField (bytes.substr (pos, header.length));

            if (! field.has_value())
                return refuseHead (400);

            if ((int) request.headers.size() >= limits.maxHeaders)
                return refuseHead (431);

            request.headers.push_back (std::move (*field));
            pos += header.length + 2;
        }

        // How the body is framed. Two framings, or one given twice, are how requests are smuggled past a proxy: refused.
        // not user text in the block below: HTTP's header names and words
        const auto hosts = request.countHeader ("host");
        const auto lengths = request.countHeader ("content-length");
        const auto encodings = request.countHeader ("transfer-encoding");

        if (hosts > 1 || (hosts == 0 && ! request.http10) || lengths > 1 || encodings > 1 || (lengths == 1 && encodings == 1))
            return refuseHead (400);

        if (const auto connection = request.getHeader ("connection"))
            for (const auto& token : juce::StringArray::fromTokens (*connection, ",", {}))
                if (token.trim().equalsIgnoreCase ("close"))
                    request.keepAlive = false;

        if (request.http10)
            request.keepAlive = false;

        HeadRead read;
        read.parse.outcome = HttpParse::Outcome::request;

        if (encodings == 1)
        {
            if (request.http10)
                return refuseHead (400);

            if (! request.getHeader ("transfer-encoding")->equalsIgnoreCase ("chunked"))
                return refuseHead (501);

            read.chunked = true;
        }
        else if (lengths == 1)
        {
            const auto text = request.getHeader ("content-length")->toStdString();

            if (! isDigits (text))
                return refuseHead (400);

            if (text.size() > 12)
                return refuseHead (413);

            read.length = (std::size_t) std::stoull (text);

            if (read.length > limits.maxBodyBytes)
                return refuseHead (413);
        }
        else if (request.method == "POST")
        {
            return refuseHead (411);
        }

        read.parse.request = std::move (request);
        read.bodyStart = pos;
        return read;
    }
} // namespace

HttpParse parseHttpRequest (std::string_view bytes, const HttpLimits& limits)
{
    return HttpReader (limits).read (bytes);
}

//==============================================================================
HttpReader::HttpReader (const HttpLimits& l)
    : limits (l)
{
}

const HttpRequest* HttpReader::getHead() const noexcept
{
    return stage != Stage::head && stage != Stage::finished ? &request : nullptr;
}

void HttpReader::reset()
{
    const auto counted = looked;
    *this = HttpReader (limits);
    looked = counted;
}

HttpParse HttpReader::refuse (int status)
{
    stage = Stage::finished;
    return makeRefusal (status);
}

HttpParse HttpReader::finish (std::size_t used)
{
    stage = Stage::finished;
    HttpParse parse;
    parse.outcome = HttpParse::Outcome::request;
    parse.request = std::move (request);
    request = {}; // nothing read of it after, but never a moved-from value
    parse.used = used;
    return parse;
}

HttpParse HttpReader::read (std::string_view bytes)
{
    jassert (bytes.size() >= seen && stage != Stage::finished);

    if (stage == Stage::finished)
        return makeNeedMore();

    if (stage == Stage::head)
    {
        // Read again only where a line may have ended since (an LF came, or a byte after a CR, which ends a line or is
        // refused), or a limit has been passed: each line of the head ends once.
        const auto fresh = bytes.substr (std::min (seen, bytes.size()));
        const auto crFrom = seen > 0 ? seen - 1 : 0; // a CR the last call ended on is decided now
        const auto decided = bytes.size() > crFrom + 1 ? bytes.substr (crFrom, bytes.size() - 1 - crFrom) : std::string_view();
        const auto lineMayEnd = fresh.find ('\n') != std::string_view::npos || decided.find ('\r') != std::string_view::npos;
        looked += fresh.size();
        seen = bytes.size();

        if (tried && ! lineMayEnd && bytes.size() < checkAt)
            return makeNeedMore();

        tried = true;
        auto head = readHead (bytes, limits);
        looked += head.parse.outcome == HttpParse::Outcome::request ? head.bodyStart : bytes.size();

        if (head.parse.outcome == HttpParse::Outcome::refused)
            return refuse (head.parse.status);

        if (head.parse.outcome == HttpParse::Outcome::needMore)
        {
            checkAt = head.checkAt;
            return makeNeedMore();
        }

        request = std::move (head.parse.request);
        headers = (int) request.headers.size();
        pos = head.bodyStart;
        scanned = pos;
        end = pos + head.length;
        stage = head.chunked ? Stage::chunkSize : Stage::length;
    }

    seen = bytes.size();

    if (stage == Stage::length)
    {
        if (bytes.size() < end)
            return makeNeedMore (end);

        request.body.assign (bytes.substr (pos, end - pos));
        looked += end - pos;
        return finish (end);
    }

    // A chunked body: each chunk's size line (its size in hexadecimal, then extensions after a ';', passed over), its bytes
    // and their line end, to a chunk of size 0, then trailers, each a header line, to the empty line that ends the body.
    for (;;)
    {
        if (stage == Stage::chunkData)
        {
            if (bytes.size() - pos < chunk + 2)
                return makeNeedMore (pos + chunk + 2);

            request.body.append (bytes.substr (pos, chunk));
            looked += chunk + 2;
            pos += chunk;

            if (bytes.substr (pos, 2) != "\r\n")
                return refuse (400);

            pos += 2;
            framing += 2;
            scanned = pos;
            stage = Stage::chunkSize;
            continue;
        }

        const auto line = findLineFrom (bytes, pos, scanned, looked);

        if (line.end == Line::End::bad)
            return refuse (400);

        if (line.end == Line::End::more)
        {
            if (framing + (bytes.size() - pos) > limits.maxHeadBytes)
                return refuse (413);

            // The line so far, without a CR that may be its end's.
            const auto open = bytes.size() - pos - (bytes.size() > pos && bytes.back() == '\r' ? 1 : 0);

            if (stage == Stage::chunkSize && open > maxChunkLineBytes)
                return refuse (400);

            return makeNeedMore();
        }

        framing += line.length + 2;

        if (framing > limits.maxHeadBytes)
            return refuse (413);

        const auto text = bytes.substr (pos, line.length);
        pos += line.length + 2;
        scanned = pos;

        if (stage == Stage::trailers)
        {
            if (text.empty())
                return finish (pos);

            if (! readField (text).has_value())
                return refuse (400);

            if (++headers > limits.maxHeaders)
                return refuse (431);

            continue;
        }

        if (text.size() > maxChunkLineBytes)
            return refuse (400);

        const auto semicolon = text.find (';');
        const auto sizeText = trimSpaces (text.substr (0, semicolon));

        if (semicolon != std::string_view::npos && ! isFieldValue (text.substr (semicolon)))
            return refuse (400);

        if (sizeText.empty() || sizeText.size() > maxChunkSizeDigits)
            return refuse (400);

        std::size_t size = 0;

        for (const auto c : sizeText)
        {
            const auto digit = hexValue (c);

            if (digit < 0)
                return refuse (400);

            size = size * 16 + (std::size_t) digit;
        }

        if (size == 0)
        {
            stage = Stage::trailers;
            continue;
        }

        if (size > limits.maxBodyBytes - request.body.size())
            return refuse (413);

        chunk = size;
        stage = Stage::chunkData;
    }
}

//==============================================================================
HttpResponse HttpResponse::make (int status, std::string body, const juce::String& contentType)
{
    HttpResponse response;
    response.status = status;
    response.body = std::move (body);

    if (contentType.isNotEmpty())
        response.headers.emplace_back ("Content-Type", contentType); // not user text: a header's name

    return response;
}

std::optional<juce::String> HttpResponse::getHeader (const juce::String& name) const
{
    for (const auto& [each, value] : headers)
        if (each.equalsIgnoreCase (name))
            return value;

    return std::nullopt;
}

namespace
{
    // not user text in the block below: HTTP's reason phrases (RFC 9110, section 15)
    const char* getReasonPhrase (int status)
    {
        switch (status)
        {
            case 200:
                return "OK";
            case 202:
                return "Accepted";
            case 400:
                return "Bad Request";
            case 401:
                return "Unauthorized";
            case 403:
                return "Forbidden";
            case 404:
                return "Not Found";
            case 405:
                return "Method Not Allowed";
            case 411:
                return "Length Required";
            case 413:
                return "Content Too Large";
            case 414:
                return "URI Too Long";
            case 415:
                return "Unsupported Media Type";
            case 431:
                return "Request Header Fields Too Large";
            case 500:
                return "Internal Server Error";
            case 501:
                return "Not Implemented";
            case 503:
                return "Service Unavailable";
            case 505:
                return "HTTP Version Not Supported";
            default:
                return "Unknown";
        }
    }

    // A header's name or value as the answer writes it: no line break that would end it early.
    std::string withoutLineBreaks (const juce::String& text)
    {
        jassert (! text.containsAnyOf ("\r\n"));
        return text.removeCharacters ("\r\n").toStdString();
    }
} // namespace

// not user text in the block below: HTTP's own words
std::string writeHttpResponse (const HttpResponse& response, bool closing)
{
    std::string out = "HTTP/1.1 " + std::to_string (response.status) + " " + getReasonPhrase (response.status) + "\r\n";

    for (const auto& [name, value] : response.headers)
    {
        if (name.equalsIgnoreCase ("content-length") || name.equalsIgnoreCase ("connection") || name.equalsIgnoreCase ("transfer-encoding"))
            continue;

        out += withoutLineBreaks (name) + ": " + withoutLineBreaks (value) + "\r\n";
    }

    out += "Content-Length: " + std::to_string (response.body.size()) + "\r\n";
    out += "Cache-Control: no-store\r\n";

    if (closing)
        out += "Connection: close\r\n";

    out += "\r\n";
    out += response.body;
    return out;
}

bool isLoopbackAddress (const juce::String& address)
{
    if (address == "::1")
        return true;

    auto ipv4 = address;

    // not user text: IPv6's prefix of an IPv4 address
    if (address.startsWithIgnoreCase ("::ffff:"))
        ipv4 = address.substring (7);

    juce::StringArray parts;
    parts.addTokens (ipv4, ".", {});

    if (parts.size() != 4)
        return false;

    for (const auto& part : parts)
        if (part.isEmpty() || part.length() > 3 || ! part.containsOnly ("0123456789") || part.getIntValue() > 255)
            return false;

    return parts[0].getIntValue() == 127;
}

//==============================================================================
// Accepts each connection, on a thread of its own, looking a few times a second at whether it should stop.
class HttpServer::Listener final : public juce::Thread
{
public:
    Listener (HttpServer& s, std::unique_ptr<juce::StreamingSocket> listening)
        : juce::Thread ("Phazite HTTP"), // not user text: a thread's name
          server (s),
          socket (std::move (listening))
    {
    }

    ~Listener() override
    {
        signalThreadShouldExit();
        stopThread (-1); // its waits are short: never ended by force
    }

    void run() override
    {
        while (! threadShouldExit())
        {
            server.removeFinished();
            const auto ready = socket->waitUntilReady (true, waitMilliseconds);

            if (ready < 0)
            {
                wait (waitMilliseconds);
                continue;
            }

            if (ready == 0)
                continue;

            if (std::unique_ptr<juce::StreamingSocket> accepted { socket->waitForNextConnection() })
                server.accept (std::move (accepted));
        }
    }

private:
    HttpServer& server;
    const std::unique_ptr<juce::StreamingSocket> socket;
};

//==============================================================================
// One connection: requests read and answered in turn, until the client closes it, asks to, sends what isn't HTTP, or sends
// no whole request for the idle time.
class HttpServer::Connection final : public juce::Thread
{
public:
    Connection (HttpServer& s, std::unique_ptr<juce::StreamingSocket> accepted)
        : juce::Thread ("Phazite HTTP connection"), // not user text: a thread's name
          server (s),
          socket (std::move (accepted))
    {
    }

    ~Connection() override
    {
        signalThreadShouldExit();
        stopThread (-1); // its waits are short, and its handler answers: never ended by force
    }

    void run() override
    {
        std::string buffer;
        HttpReader reader { server.options.limits };
        std::size_t wanted = 0;
        bool headChecked = false;
        const auto idle = std::chrono::milliseconds (server.options.idleMilliseconds);
        const auto headTime = std::chrono::milliseconds (server.options.headMilliseconds);
        auto idleEnd = Clock::now() + idle;
        auto headEnd = Clock::now() + headTime;
        std::vector<char> chunk ((std::size_t) readBytes);

        while (! threadShouldExit())
        {
            if (! buffer.empty() && buffer.size() >= wanted)
            {
                auto parsed = reader.read (buffer);

                if (parsed.outcome == HttpParse::Outcome::refused)
                {
                    send (HttpResponse::make (parsed.status), true);
                    return;
                }

                // The head, as soon as it is read: refused before its body comes, or its body asked for.
                const auto* head = parsed.outcome == HttpParse::Outcome::request ? &parsed.request : reader.getHead();

                if (head != nullptr && ! headChecked)
                {
                    headChecked = true;

                    if (auto refusal = check (*head))
                    {
                        send (*refusal, true);
                        return;
                    }

                    passedHead = true; // no longer the one closed to make room

                    if (parsed.outcome == HttpParse::Outcome::needMore && wantsContinue (*head) && ! sendBytes (continueLine))
                        return;
                }

                if (parsed.outcome == HttpParse::Outcome::request)
                {
                    const auto response = answer (parsed.request);
                    const auto closing = response.close || ! parsed.request.keepAlive;

                    if (! send (response, closing) || closing)
                        return;

                    buffer.erase (0, parsed.used);
                    reader.reset();
                    headChecked = false;
                    passedHead = false;
                    wanted = 0;
                    idleEnd = Clock::now() + idle;
                    headEnd = Clock::now() + headTime;
                    continue;
                }

                wanted = parsed.wanted;
            }

            // On every pass, however the bytes come: a client that sends a byte now and then is closed all the same, and one
            // whose head isn't whole and checked soon after it connected or was last answered.
            const auto now = Clock::now();

            if (now >= idleEnd || (! headChecked && now >= headEnd))
                return;

            const auto ready = socket->waitUntilReady (true, waitMilliseconds);

            if (ready < 0)
                return;

            if (ready == 0)
                continue;

            const auto got = socket->read (chunk.data(), readBytes, false);

            if (got <= 0) // closed by the client
                return;

            buffer.append (chunk.data(), (std::size_t) got);
        }
    }

    // Whether its request's head has passed the check (until its answer): one that hasn't may be closed to make room.
    bool hasPassedHead() const noexcept { return passedHead.load(); }

private:
    HttpServer& server;
    const std::unique_ptr<juce::StreamingSocket> socket;
    std::atomic<bool> passedHead { false };

    // not user text: HTTP's interim answer
    static constexpr std::string_view continueLine = "HTTP/1.1 100 Continue\r\n\r\n";

    // Whether a client waits to be told to send its body (RFC 9110, section 10.1.1), as curl does for a large one.
    static bool wantsContinue (const HttpRequest& head)
    {
        const auto expect = head.getHeader ("expect"); // not user text: a header's name
        return ! head.http10 && expect.has_value() && expect->equalsIgnoreCase ("100-continue");
    }

    std::optional<HttpResponse> check (const HttpRequest& head) const
    {
        if (server.headCheck == nullptr)
            return std::nullopt;

        try
        {
            return server.headCheck (head);
        }
        catch (const std::exception&) // such as memory running out
        {
            return HttpResponse::make (500);
        }
    }

    HttpResponse answer (const HttpRequest& request) const
    {
        try
        {
            return server.handler (request);
        }
        catch (const std::exception&) // such as memory running out
        {
            auto failed = HttpResponse::make (500);
            failed.close = true;
            return failed;
        }
    }

    // Writes the answer whole, a piece at a time as the client takes it; false if it doesn't within the time, or the
    // connection fails.
    bool send (const HttpResponse& response, bool closing) { return sendBytes (writeHttpResponse (response, closing)); }

    bool sendBytes (std::string_view bytes)
    {
        const auto end = Clock::now() + std::chrono::milliseconds (server.options.writeMilliseconds);
        std::size_t sent = 0;
        int refusals = 0;

        while (sent < bytes.size())
        {
            if (threadShouldExit() || Clock::now() >= end)
                return false;

            const auto ready = socket->waitUntilReady (false, waitMilliseconds);

            if (ready < 0)
                return false;

            if (ready == 0)
                continue;

            const auto written = socket->write (bytes.data() + sent, (int) std::min (writeBytes, bytes.size() - sent));

            if (written < 0)
            {
                // Ready, yet refused: the socket's buffer filled meanwhile, or the connection failed, which the next wait says.
                if (++refusals > 100)
                    return false;

                wait (1);
                continue;
            }

            refusals = 0;
            sent += (std::size_t) written;
        }

        return true;
    }
};

//==============================================================================
HttpServer::HttpServer (Handler h, Options o, HeadCheck c)
    : handler (std::move (h)),
      options (o),
      headCheck (std::move (c))
{
    jassert (handler != nullptr);
}

HttpServer::~HttpServer()
{
    stop();
}

bool HttpServer::start (int newPort, juce::String* whyNot)
{
    stop();

    auto socket = std::make_unique<juce::StreamingSocket>();

    // 127.0.0.1 alone: no other computer can reach it, whatever the firewall lets through.
    if (! juce::isPositiveAndBelow (newPort, 65536) || ! socket->createListener (newPort, "127.0.0.1"))
    {
        if (whyNot != nullptr)
            *whyNot = words::aiControl::portInUse (newPort);

        return false;
    }

    const auto bound = socket->getBoundPort();
    listener = std::make_unique<Listener> (*this, std::move (socket));
    port = bound;
    listening = true;
    listener->startThread();
    return true;
}

void HttpServer::stop()
{
    listener = nullptr; // accepts nothing more
    listening = false;
    port = 0;

    std::vector<std::unique_ptr<Connection>> ending;

    {
        const std::lock_guard held (connectionsLock);
        ending.swap (connections);
    }

    // Every connection told first, then each waited for: they end together, within a wait.
    for (auto& connection : ending)
        connection->signalThreadShouldExit();

    ending.clear();
}

int HttpServer::countConnections() const
{
    const std::lock_guard held (connectionsLock);
    return (int) std::count_if (connections.begin(), connections.end(),
                                [] (const auto& connection) { return connection->isThreadRunning(); });
}

int HttpServer::countPassedHeads() const
{
    const std::lock_guard held (connectionsLock);
    return (int) std::count_if (connections.begin(), connections.end(),
                                [] (const auto& connection) { return connection->isThreadRunning() && connection->hasPassedHead(); });
}

void HttpServer::accept (std::unique_ptr<juce::StreamingSocket> socket)
{
    // From anywhere but this computer: closed at once, unanswered. The listener is on 127.0.0.1 alone, so this is a second
    // lock on the same door.
    if (! acceptsPeer (socket->getHostName()))
        return;

    const std::lock_guard held (connectionsLock);
    const auto serving = [] (const auto& connection) { return connection->isThreadRunning() && ! connection->threadShouldExit(); };
    const auto running = std::count_if (connections.begin(), connections.end(), serving);

    // Full: the oldest connection whose head hasn't passed the check (silent, trickling, or idle between requests) makes room,
    // so that connections that send nothing can't keep a client with the token out; only where every one is serving a
    // request that passed is the newcomer turned away.
    if ((int) running >= options.maxConnections)
    {
        const auto oldest = std::find_if (connections.begin(), connections.end(), [&serving] (const auto& connection)
                                          { return serving (connection) && ! connection->hasPassedHead(); });

        if (oldest != connections.end())
        {
            (*oldest)->signalThreadShouldExit(); // ends within a wait, and removeFinished() takes it
            connections.push_back (std::make_unique<Connection> (*this, std::move (socket)));
            connections.back()->startThread();
            return;
        }

        auto busy = HttpResponse::make (503);
        busy.headers.emplace_back ("Retry-After", "1"); // not user text: a header
        const auto bytes = writeHttpResponse (busy, true);
        socket->write (bytes.data(), (int) bytes.size()); // a few bytes, into a new connection's empty buffer
        return;
    }

    connections.push_back (std::make_unique<Connection> (*this, std::move (socket)));
    connections.back()->startThread();
}

void HttpServer::removeFinished()
{
    std::vector<std::unique_ptr<Connection>> finished;

    {
        const std::lock_guard held (connectionsLock);

        for (auto it = connections.begin(); it != connections.end();)
        {
            if ((*it)->isThreadRunning())
            {
                ++it;
                continue;
            }

            finished.push_back (std::move (*it));
            it = connections.erase (it);
        }
    }
}
} // namespace phazite
