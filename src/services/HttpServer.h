// SPDX-License-Identifier: AGPL-3.0-or-later
// A small HTTP/1.1 server for this computer alone, on JUCE's sockets, for AI Control (AiControl.h): it listens on 127.0.0.1
// and no other address, and closes at once a connection from anywhere but this computer. Its reader of requests is a pure
// function over bytes (parseHttpRequest()), which bounds everything it reads and refuses what HTTP/1.1 doesn't allow or a
// request smuggler would use (a bare line feed, a folded header, two lengths, a length beside chunks), and reads on where it
// stopped as more bytes come (HttpReader), so that a request sent a byte at a time costs no more than one sent whole. A
// request's head is shown to a check before its body is read (HeadCheck), which answers Expect: 100-continue. One thread accepts;
// each connection is served on a thread of its own, at most a few at once (when full, the oldest whose head hasn't passed
// makes room), each closed when idle or when its head is slow to come, however its bytes trickle; every wait is short and checks whether the
// thread should stop, so that stop() ends every thread with stopThread (-1) within a fraction of a second. Answers always
// have a Content-Length, never chunks.
#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
// How much a request may hold.
struct HttpLimits
{
    int maxHeaders = 100;                       // a chunked body's trailers count too
    std::size_t maxHeadBytes = 32 * 1024;       // the request line and the headers together; a chunked body's framing apart
    std::size_t maxBodyBytes = 4 * 1024 * 1024; // as it arrives, by Content-Length or its chunks together
    std::size_t maxTargetBytes = 8 * 1024;      // the request line's target
};

// A request, as parseHttpRequest() read it.
struct HttpRequest
{
    juce::String method {};                                        // as it came, case and all: "POST"
    juce::String target {};                                        // "/mcp", with its query where it has one
    bool http10 = false;                                           // HTTP/1.0 rather than HTTP/1.1
    std::vector<std::pair<juce::String, juce::String>> headers {}; // in their order, names in small letters, values trimmed
    std::string body {};                                           // its bytes, chunks joined
    bool keepAlive = true;                                         // whether the connection stays open after the answer

    // A header's value, by its name in small letters, where the request has it exactly once; none where it has none, or
    // more than one (which a caller that cares refuses: countHeader()).
    std::optional<juce::String> getHeader (std::string_view name) const;
    int countHeader (std::string_view name) const;

    // The target before its query.
    juce::String getPath() const;
};

// What parseHttpRequest() made of the bytes a connection holds.
struct HttpParse
{
    enum class Outcome
    {
        request,  // a whole request, in request, which took the first `used` bytes
        needMore, // a request begun: wait for more bytes (at least `wanted` in all, where that is known)
        refused   // never a request: answer `status` and close
    };

    Outcome outcome = Outcome::needMore;
    HttpRequest request;
    std::size_t used = 0, wanted = 0;
    int status = 0; // 400, 411, 413, 414, 431, 501 or 505
};

// Reads the first request in bytes from a client: the request line (a method of HTTP's token characters, a target that
// starts with '/' or is '*', HTTP/1.1 or HTTP/1.0), the headers (at most maxHeaders, the head at most maxHeadBytes: 431),
// then a body by Content-Length or chunked (at most maxBodyBytes: 413; Transfer-Encoding other than chunked: 501; both, or
// either twice: 400; neither on a POST: 411). Every line ends in CR LF. HTTP/1.1 needs a Host header, once. Empty lines
// before the request line are passed over. Text in a header that is no UTF-8 is refused.
HttpParse parseHttpRequest (std::string_view bytes, const HttpLimits& = {});

// parseHttpRequest() for a connection, whose bytes come a few at a time: each read() goes on from where the last one
// stopped, so that what it does for a request is about as much as its bytes, however they are cut. Its head is read again
// only where a line may have ended since (at most once for each of a request line, 8 empty lines before it and 100
// headers), never a body.
class HttpReader
{
public:
    explicit HttpReader (const HttpLimits& = {});

    // The request so far, from its first byte: the bytes the last call was given and any that came after them.
    HttpParse read (std::string_view bytes);

    // The request's head (its request line and headers, no body yet), once it has been read and until the request is whole.
    const HttpRequest* getHead() const noexcept;

    // For the next request, whose bytes begin where this one's ended.
    void reset();

    // The bytes it has looked at and copied, in all (tests).
    std::size_t countBytesLookedAt() const noexcept { return looked; }

private:
    enum class Stage
    {
        head,
        length,
        chunkSize,
        chunkData,
        trailers,
        finished
    };

    HttpLimits limits;
    Stage stage = Stage::head;
    HttpRequest request;
    bool tried = false;      // the head has been read at least once
    std::size_t seen = 0;    // the bytes the last call was given
    std::size_t checkAt = 0; // with no line ended since, the head is read again at this many bytes (a limit passed)
    std::size_t pos = 0;     // where the body goes on
    std::size_t end = 0;     // a body by its length: where it ends
    std::size_t chunk = 0;   // the chunk being read: its size
    std::size_t framing = 0; // a chunked body's size lines, their line ends and its trailers
    std::size_t scanned = 0; // how far the line being read has been looked through
    std::size_t looked = 0;
    int headers = 0;

    HttpParse finish (std::size_t used);
    HttpParse refuse (int status);
};

// An answer. Content-Length, Connection (close where the connection closes after it) and Cache-Control (no-store) are the
// server's to write.
struct HttpResponse
{
    int status = 200;
    std::vector<std::pair<juce::String, juce::String>> headers {}; // such as Content-Type
    std::string body {};
    bool close = false; // the connection closes after it

    static HttpResponse make (int status, std::string body = {}, const juce::String& contentType = {});
    std::optional<juce::String> getHeader (const juce::String& name) const; // by its name in any case
};

// An answer as bytes, with its status line, its headers and its body; closing: whether it says Connection: close.
std::string writeHttpResponse (const HttpResponse&, bool closing);

// Whether an address a connection came from is this computer: 127.0.0.0/8, ::1, or 127.0.0.0/8 written as IPv6
// (::ffff:127.0.0.1). Anything else, and anything that isn't an address, is not.
bool isLoopbackAddress (const juce::String& address);

// How an HttpServer serves: outside its class, so that its constructor's default argument can make one (a class's own
// struct with default member initializers isn't complete there for GCC and Clang).
struct HttpServerOptions
{
    int maxConnections = 8;        // served at once; one more closes the oldest whose head hasn't passed, else gets 503
    int idleMilliseconds = 30000;  // a connection without a whole request for this long is closed
    int headMilliseconds = 5000;   // and one whose head isn't whole and checked this long after it connected or was answered
    int writeMilliseconds = 30000; // an answer the client doesn't take within this long closes the connection
    HttpLimits limits {};
};

//==============================================================================
class HttpServer
{
public:
    // Called on a connection's thread, from several at once, for each request.
    using Handler = std::function<HttpResponse (const HttpRequest&)>;

    // Shown each request's head (no body yet) as soon as it is read, on the same threads: an answer refuses it, before its
    // body is read, and closes the connection; none lets it go on, and a client that asked (Expect: 100-continue) is told to
    // send its body.
    using HeadCheck = std::function<std::optional<HttpResponse> (const HttpRequest&)>;

    using Options = HttpServerOptions;

    explicit HttpServer (Handler, Options = {}, HeadCheck = nullptr);
    ~HttpServer(); // stop()

    // Listens on 127.0.0.1 at the port (0: any free one, getPort() says which), stopping first if it listened. False, with
    // why, where it can't (the port is in use).
    bool start (int port, juce::String* whyNot = nullptr);

    // Stops listening and ends every connection, each thread with stopThread (-1), waiting for a handler that runs.
    void stop();

    bool isListening() const noexcept { return listening.load(); }
    int getPort() const noexcept { return port.load(); } // 0 while it doesn't listen

    // How many connections are served now, and how many of them serve a request whose head passed (tests).
    int countConnections() const;
    int countPassedHeads() const;

    // Whether a connection from this address is served (isLoopbackAddress()); others are closed as they are accepted.
    static bool acceptsPeer (const juce::String& address) { return isLoopbackAddress (address); }

private:
    class Listener;
    class Connection;

    const Handler handler;
    const Options options;
    const HeadCheck headCheck;
    std::unique_ptr<Listener> listener;
    std::atomic<bool> listening { false };
    std::atomic<int> port { 0 };

    mutable std::mutex connectionsLock; // guards connections, which the listener's thread adds to and stop() ends
    std::vector<std::unique_ptr<Connection>> connections;

    void accept (std::unique_ptr<juce::StreamingSocket>); // on the listener's thread
    void removeFinished();                                // the same

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HttpServer)
};
} // namespace phazite
