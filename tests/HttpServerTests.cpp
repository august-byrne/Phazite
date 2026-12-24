// SPDX-License-Identifier: AGPL-3.0-or-later
// AI Control's HTTP server (src/services/HttpServer.h): its reader of requests over bytes, whole and in pieces, chunked, at
// every limit and against what HTTP/1.1 refuses; its answers; and a real server on a free port, reached over sockets from
// the test's thread: keep-alive, Connection: close, the ninth connection, the idle close, stop() with connections open, the
// head checked before the body (Expect: 100-continue), clients that leave in the middle of an answer, and that nothing but
// this computer reaches it. A reader fed a byte at a time looks at about as many bytes as one fed whole. And the writer to a
// socket that its answers go through (src/services/SocketWriter.h).
#include "HttpTestClient.h"
#include "TestHelpers.h"
#include "services/HttpServer.h"
#include "services/SocketWriter.h"

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
using phazite::HttpLimits;
using phazite::HttpParse;
using phazite::HttpReader;
using phazite::HttpRequest;
using phazite::HttpResponse;
using phazite::HttpServer;
using phazite::parseHttpRequest;
using Outcome = HttpParse::Outcome;
using phazite::test::HttpTestClient;

int refusal (std::string_view bytes, const HttpLimits& limits = {})
{
    const auto parsed = parseHttpRequest (bytes, limits);
    return parsed.outcome == Outcome::refused ? parsed.status : 0;
}

bool needsMore (std::string_view bytes, const HttpLimits& limits = {})
{
    return parseHttpRequest (bytes, limits).outcome == Outcome::needMore;
}

// A request's head with a Host, then what follows.
std::string withHost (const std::string& requestLine, const std::string& rest = "\r\n")
{
    return requestLine + "\r\nHost: 127.0.0.1:4830\r\n" + rest;
}

std::string makeGet (const juce::String& target, int port, const std::string& more = {})
{
    return "GET " + target.toStdString() + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string (port) + "\r\n" + more + "\r\n";
}

// Answers each request with what it was: its method, its target and its body.
HttpServer::Handler echo()
{
    return [] (const HttpRequest& request)
    {
        return HttpResponse::make (200, request.method.toStdString() + " " + request.target.toStdString() + " " + request.body,
                                   "text/plain");
    };
}

bool waitFor (const std::function<bool()>& condition)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds (phazite::test::hangTimeout);

    while (! condition())
    {
        if (std::chrono::steady_clock::now() > end)
            return false;

        juce::Thread::sleep (1);
    }

    return true;
}
} // namespace

//==============================================================================
TEST_CASE ("A request is read whole: its method, target, headers by their names in any case, trimmed, and its body")
{
    const std::string bytes = "POST /mcp?x=1 HTTP/1.1\r\nHost: 127.0.0.1:4830\r\nContent-Length: 5\r\nX-Thing:  two words \t\r\n"
                              "Content-Type: application/json\r\n\r\nhello";
    const auto parsed = parseHttpRequest (bytes);
    REQUIRE (parsed.outcome == Outcome::request);
    const auto& request = parsed.request;
    CHECK (request.method == "POST");
    CHECK (request.target == "/mcp?x=1");
    CHECK (request.getPath() == "/mcp");
    CHECK_FALSE (request.http10);
    CHECK (request.keepAlive);
    CHECK (request.body == "hello");
    CHECK (parsed.used == bytes.size());
    CHECK (request.getHeader ("x-thing") == juce::String ("two words"));
    CHECK (request.getHeader ("content-type") == juce::String ("application/json"));
    CHECK (request.headers.size() == 4);
    CHECK (request.headers[1].first == "content-length");
    CHECK_FALSE (request.getHeader ("authorization").has_value());

    // A header named twice is no one value: a caller that reads it refuses the request.
    const auto twice = parseHttpRequest (withHost ("GET / HTTP/1.1", "Origin: a\r\norigin: b\r\n\r\n"));
    REQUIRE (twice.outcome == Outcome::request);
    CHECK (twice.request.countHeader ("origin") == 2);
    CHECK_FALSE (twice.request.getHeader ("origin").has_value());

    // Empty lines before the request line are passed over.
    CHECK (parseHttpRequest ("\r\n\r\n" + withHost ("GET / HTTP/1.1")).outcome == Outcome::request);

    // An asterisk for the whole server, which the handler refuses as no path of its own.
    CHECK (parseHttpRequest (withHost ("OPTIONS * HTTP/1.1")).request.target == "*");

    // Any method of HTTP's token characters is read; the handler refuses those it doesn't take.
    CHECK (parseHttpRequest (withHost ("PATCH / HTTP/1.1")).request.method == "PATCH");
}

TEST_CASE ("A request in pieces needs more bytes until it is whole, and then takes only its own, leaving the next request")
{
    const std::string first = withHost ("POST /a HTTP/1.1", "Content-Length: 3\r\n\r\nabc");
    const std::string chunked = withHost ("POST /b HTTP/1.1", "Transfer-Encoding: chunked\r\n\r\n3\r\nxyz\r\n2\r\n12\r\n0\r\n\r\n");

    for (const auto* bytes : { &first, &chunked })
    {
        for (std::size_t length = 0; length < bytes->size(); ++length)
        {
            INFO (bytes->substr (0, length));
            const auto parsed = parseHttpRequest (std::string_view (*bytes).substr (0, length));
            REQUIRE (parsed.outcome == Outcome::needMore);

            // What it says it wants, where it knows, is never more than the request holds.
            CHECK (parsed.wanted <= bytes->size());
        }
    }

    // Two at once (pipelined): the first takes its own bytes, the rest are the second.
    const auto both = first + chunked;
    const auto one = parseHttpRequest (both);
    REQUIRE (one.outcome == Outcome::request);
    CHECK (one.used == first.size());
    const auto two = parseHttpRequest (std::string_view (both).substr (one.used));
    REQUIRE (two.outcome == Outcome::request);
    CHECK (two.request.target == "/b");
    CHECK (two.request.body == "xyz12");
    CHECK (two.used == chunked.size());

    // A body by its length says how many bytes it wants in all, so that a connection reads on without reading it again.
    const auto partial = parseHttpRequest (std::string_view (first).substr (0, first.size() - 2));
    CHECK (partial.wanted == first.size());
}

TEST_CASE ("A chunked body is its chunks joined, extensions and trailers passed over; a chunk without its line end is refused")
{
    const auto parsed =
        parseHttpRequest (withHost ("POST /mcp HTTP/1.1", "Transfer-Encoding: Chunked\r\n\r\n4\r\nWiki\r\n5;name=value\r\npedia\r\n"
                                                          "E \r\n in\r\n\r\nchunks.\r\n0\r\nExpires: never\r\n\r\n"));
    REQUIRE (parsed.outcome == Outcome::request);
    CHECK (parsed.request.body == "Wikipedia in\r\n\r\nchunks.");

    const auto chunks = [] (const std::string& body)
    { return refusal (withHost ("POST / HTTP/1.1", "Transfer-Encoding: chunked\r\n\r\n" + body)); };

    CHECK (chunks ("3\r\nabcd\r\n0\r\n\r\n") == 400); // longer than it said
    CHECK (chunks ("g\r\nab\r\n0\r\n\r\n") == 400);   // no hexadecimal size
    CHECK (chunks ("\r\nab\r\n0\r\n\r\n") == 400);    // no size at all
    CHECK (chunks ("123456789\r\n") == 400);          // more digits than any chunk takes
    CHECK (chunks ("2;\x01\r\nab\r\n") == 400);       // a control character in an extension
    CHECK (chunks ("0\r\nno colon\r\n\r\n") == 400);  // a trailer that isn't a header
    CHECK (chunks ("2\nab\r\n0\r\n\r\n") == 400);     // a bare line feed

    // A size line within 1 KiB, its extensions with it, whole or not yet.
    CHECK (chunks ("1;" + std::string (1000, 'e') + "\r\nb\r\n0\r\n\r\n") == 0);
    CHECK (chunks ("1;" + std::string (1100, 'e') + "\r\nb\r\n0\r\n\r\n") == 400);
    CHECK (chunks ("1;" + std::string (1100, 'e')) == 400);

    // A size line of 1024 bytes read up to its CR, its LF yet to come, waits for it.
    const auto longest = "1;" + std::string (1022, 'e');
    CHECK (chunks (longest + "\r") == 0);
    CHECK (chunks (longest + "\r\nb\r\n0\r\n\r\n") == 0);
    phazite::HttpReader split;
    const auto request = withHost ("POST / HTTP/1.1", "Transfer-Encoding: chunked\r\n\r\n" + longest + "\r\nb\r\n0\r\n\r\n");
    const auto cr = request.find ('\r', request.find (longest));
    CHECK (split.read (std::string_view (request).substr (0, cr + 1)).outcome == Outcome::needMore);
    const auto whole = split.read (request);
    REQUIRE (whole.outcome == Outcome::request);
    CHECK (whole.request.body == "b");

    // At most 8 empty lines before the request line.
    CHECK (refusal ("\r\n\r\n\r\n\r\n\r\n\r\n\r\n\r\n" + withHost ("GET / HTTP/1.1")) == 0);
    CHECK (refusal ("\r\n\r\n\r\n\r\n\r\n\r\n\r\n\r\n\r\n" + withHost ("GET / HTTP/1.1")) == 400);
}

TEST_CASE ("A request is refused at every limit: headers, the head, the target, the body by its length or its chunks, and "
           "the chunks' framing")
{
    // At most 100 headers, the Host among them.
    std::string headers;

    for (int i = 1; i < 100; ++i)
        headers += "X-" + std::to_string (i) + ": a\r\n";

    CHECK (parseHttpRequest (withHost ("GET / HTTP/1.1", headers + "\r\n")).outcome == Outcome::request);
    CHECK (refusal (withHost ("GET / HTTP/1.1", headers + "X-More: a\r\n\r\n")) == 431);

    // The head within 32 KiB, refused as soon as it passes them, before it ends.
    const std::string big (33 * 1024, 'a');
    CHECK (refusal (withHost ("GET / HTTP/1.1", "X-Big: " + big + "\r\n\r\n")) == 431);
    CHECK (refusal (withHost ("GET / HTTP/1.1", "X-Big: " + big)) == 431);
    CHECK (parseHttpRequest (withHost ("GET / HTTP/1.1", "X-Big: " + std::string (30 * 1024, 'a') + "\r\n\r\n")).outcome
           == Outcome::request);

    // The target within 8 KiB.
    CHECK (refusal (withHost ("GET /" + std::string (9 * 1024, 'a') + " HTTP/1.1")) == 414);
    CHECK (refusal ("GET /" + std::string (9 * 1024, 'a')) == 414);

    // The body within 4 MiB: its length refused before it arrives, its chunks as they pass it.
    CHECK (refusal (withHost ("POST / HTTP/1.1", "Content-Length: 4194305\r\n\r\n")) == 413);
    CHECK (refusal (withHost ("POST / HTTP/1.1", "Content-Length: 99999999999999999999\r\n\r\n")) == 413);
    CHECK (needsMore (withHost ("POST / HTTP/1.1", "Content-Length: 4194304\r\n\r\n")));

    HttpLimits small;
    small.maxBodyBytes = 10;
    small.maxHeadBytes = 256;
    CHECK (refusal (withHost ("POST / HTTP/1.1", "Transfer-Encoding: chunked\r\n\r\n6\r\nabcdef\r\n5\r\n"), small) == 413);
    CHECK (parseHttpRequest (withHost ("POST / HTTP/1.1", "Transfer-Encoding: chunked\r\n\r\n6\r\nabcdef\r\n4\r\nabcd\r\n0\r\n\r\n"), small)
               .outcome
           == Outcome::request);

    // The chunks' framing (their size lines, extensions and trailers) within the head's limit, so that a body of many
    // empty-handed chunks can't run on.
    std::string many;

    for (int i = 0; i < 100; ++i)
        many += "0001;" + std::string (20, 'e') + "\r\na\r\n";

    small.maxBodyBytes = 1000;
    CHECK (refusal (withHost ("POST / HTTP/1.1", "Transfer-Encoding: chunked\r\n\r\n" + many), small) == 413);
}

TEST_CASE ("What HTTP/1.1 doesn't allow, or a request smuggler would use, is refused")
{
    CHECK (refusal ("GET / HTTP/1.1\nHost: a\r\n\r\n") == 400);                    // a bare line feed
    CHECK (refusal ("GET / HTTP/1.1\r\nHost: a\rb\r\n\r\n") == 400);               // a bare carriage return
    CHECK (refusal (withHost ("GET / HTTP/1.1", "X-A: b\r\n c\r\n\r\n")) == 400);  // a folded header
    CHECK (refusal (withHost ("GET / HTTP/1.1", "X-A : b\r\n\r\n")) == 400);       // a space before the colon
    CHECK (refusal (withHost ("GET / HTTP/1.1", "X-A b\r\n\r\n")) == 400);         // no colon
    CHECK (refusal (withHost ("GET / HTTP/1.1", ": b\r\n\r\n")) == 400);           // no name
    CHECK (refusal (withHost ("GET / HTTP/1.1", "X-A: b\x01\r\n\r\n")) == 400);    // a control character
    CHECK (refusal (withHost ("GET / HTTP/1.1", "X-A: b\x7f\r\n\r\n")) == 400);    // DEL
    CHECK (refusal (withHost ("GET / HTTP/1.1", "X-A: \xff\xfe\r\n\r\n")) == 400); // no UTF-8
    CHECK (parseHttpRequest (withHost ("GET / HTTP/1.1", "X-A: caf\xc3\xa9\r\n\r\n")).request.getHeader ("x-a")
           == juce::String::fromUTF8 ("caf\xc3\xa9"));

    CHECK (refusal (withHost ("G(T / HTTP/1.1")) == 400);                    // a method of more than token characters
    CHECK (refusal (withHost ("GET mcp HTTP/1.1")) == 400);                  // a target that doesn't start with '/'
    CHECK (refusal (withHost ("GET http://127.0.0.1/mcp HTTP/1.1")) == 400); // a proxy's target
    CHECK (refusal (withHost ("GET /a\x80 HTTP/1.1")) == 400);               // a target beyond ASCII
    CHECK (refusal (withHost ("GET  / HTTP/1.1")) == 400);                   // two spaces
    CHECK (refusal (withHost ("GET / HTTP/1.1 x")) == 400);                  // something after the version
    CHECK (refusal (withHost ("GET /")) == 400);                             // no version
    CHECK (refusal (withHost ("GET / HTTP/2.0")) == 505);                    // another HTTP
    CHECK (refusal (withHost ("GET / http/1.1")) == 400);                    // the version's name is in capitals

    // A Host, once, in HTTP/1.1.
    CHECK (refusal ("GET / HTTP/1.1\r\n\r\n") == 400);
    CHECK (refusal (withHost ("GET / HTTP/1.1", "Host: b\r\n\r\n")) == 400);
    CHECK (parseHttpRequest ("GET / HTTP/1.0\r\n\r\n").outcome == Outcome::request);

    // One framing of the body, once.
    CHECK (refusal (withHost ("POST / HTTP/1.1", "Content-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n")) == 400);
    CHECK (refusal (withHost ("POST / HTTP/1.1", "Content-Length: 1\r\nContent-Length: 1\r\n\r\na")) == 400);
    CHECK (refusal (withHost ("POST / HTTP/1.1", "Transfer-Encoding: chunked\r\nTransfer-Encoding: chunked\r\n\r\n")) == 400);
    CHECK (refusal (withHost ("POST / HTTP/1.1", "Content-Length: +1\r\n\r\na")) == 400);
    CHECK (refusal (withHost ("POST / HTTP/1.1", "Content-Length: 1 1\r\n\r\na")) == 400);
    CHECK (refusal (withHost ("POST / HTTP/1.1", "Content-Length: -1\r\n\r\n")) == 400);
    CHECK (refusal (withHost ("POST / HTTP/1.1", "Transfer-Encoding: gzip, chunked\r\n\r\n")) == 501);
    CHECK (refusal ("POST / HTTP/1.0\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n") == 400);
    CHECK (refusal (withHost ("POST / HTTP/1.1")) == 411);

    // Without a body, a GET, a DELETE or an OPTIONS needs no length.
    for (const auto* method : { "GET", "DELETE", "OPTIONS" })
        CHECK (parseHttpRequest (withHost (std::string (method) + " /mcp HTTP/1.1")).outcome == Outcome::request);
}

TEST_CASE ("A connection stays open after an answer unless the request asks to close it, or is HTTP/1.0")
{
    CHECK (parseHttpRequest (withHost ("GET / HTTP/1.1")).request.keepAlive);
    CHECK_FALSE (parseHttpRequest (withHost ("GET / HTTP/1.1", "Connection: close\r\n\r\n")).request.keepAlive);
    CHECK_FALSE (parseHttpRequest (withHost ("GET / HTTP/1.1", "Connection: Upgrade, Close\r\n\r\n")).request.keepAlive);
    CHECK (parseHttpRequest (withHost ("GET / HTTP/1.1", "Connection: keep-alive\r\n\r\n")).request.keepAlive);
    CHECK_FALSE (parseHttpRequest ("GET / HTTP/1.0\r\nConnection: keep-alive\r\n\r\n").request.keepAlive);
}

TEST_CASE ("An answer has its status, its headers, a Content-Length, no-store, and Connection: close where it closes")
{
    auto response = HttpResponse::make (202, "ok", "text/plain");
    response.headers.emplace_back ("Mcp-Session-Id", "abc");
    const auto bytes = writeHttpResponse (response, false);
    CHECK (bytes
           == "HTTP/1.1 202 Accepted\r\nContent-Type: text/plain\r\nMcp-Session-Id: abc\r\nContent-Length: 2\r\n"
              "Cache-Control: no-store\r\n\r\nok");
    CHECK (writeHttpResponse (HttpResponse::make (404), true)
           == "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n");
    CHECK (response.getHeader ("mcp-session-id") == juce::String ("abc"));
}

TEST_CASE ("Only this computer's addresses are loopback")
{
    for (const auto* address : { "127.0.0.1", "127.255.0.9", "::1", "::ffff:127.0.0.1", "::FFFF:127.1.2.3" })
    {
        INFO (address);
        CHECK (phazite::isLoopbackAddress (address));
        CHECK (HttpServer::acceptsPeer (address));
    }

    for (const auto* address : { "192.168.1.20", "10.0.0.1", "0.0.0.0", "128.0.0.1", "::2", "::ffff:10.0.0.1", "127.0.0", "127.0.0.1.5",
                                 "127.0.0.256", "127.0.0.01x", "localhost", "", " 127.0.0.1" })
    {
        INFO (address);
        CHECK_FALSE (phazite::isLoopbackAddress (address));
        CHECK_FALSE (HttpServer::acceptsPeer (address));
    }
}

//==============================================================================
TEST_CASE ("A server on a free port answers requests over a socket, several on one connection, and closes one that asks")
{
    HttpServer server { echo() };
    juce::String why;
    REQUIRE (server.start (0, &why));
    CHECK (why.isEmpty());
    CHECK (server.isListening());
    const auto port = server.getPort();
    REQUIRE (port > 0);

    HttpTestClient client (port);
    REQUIRE (client.connected);

    // Two requests sent at once, and a third after: each answered in turn on the one connection.
    REQUIRE (client.send (makeGet ("/one", port) + "POST /two HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string (port)
                          + "\r\nContent-Length: 4\r\n\r\nbody"));

    auto answer = client.receive();
    REQUIRE (answer.has_value());
    CHECK (answer->status == 200);
    CHECK (answer->body == "GET /one ");
    CHECK (answer->getHeader ("content-type") == "text/plain");
    CHECK (answer->headers.count ("connection") == 0);

    answer = client.receive();
    REQUIRE (answer.has_value());
    CHECK (answer->body == "POST /two body");

    REQUIRE (client.send (makeGet ("/three", port, "Connection: close\r\n")));
    answer = client.receive();
    REQUIRE (answer.has_value());
    CHECK (answer->body == "GET /three ");
    CHECK (answer->getHeader ("connection") == "close");
    CHECK (client.closesByServer());

    // What isn't HTTP is answered with its refusal, and the connection closed.
    HttpTestClient garbage (port);
    REQUIRE (garbage.send ("NOT HTTP AT ALL\r\n\r\n"));
    answer = garbage.receive();
    REQUIRE (answer.has_value());
    CHECK (answer->status == 400);
    CHECK (garbage.closesByServer());

    // A second server can't take the port while the first listens, and says why.
    HttpServer second { echo() };
    CHECK_FALSE (second.start (port, &why));
    CHECK (why.contains (juce::String (port)));
    CHECK_FALSE (second.isListening());
    CHECK (second.getPort() == 0);
}

TEST_CASE ("A server serves 8 connections at once: with each serving a request that passed, a ninth is answered 503 and "
           "closed, and one closed makes room again")
{
    HttpServer server { echo() };
    REQUIRE (server.start (0));
    const auto port = server.getPort();

    // Each in the middle of a request whose head was read (and so passed: this server has no check).
    std::vector<std::unique_ptr<HttpTestClient>> clients;
    const auto half = "POST /half HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string (port) + "\r\nContent-Length: 4\r\n\r\nab";

    for (int i = 0; i < 8; ++i)
    {
        clients.push_back (std::make_unique<HttpTestClient> (port));
        REQUIRE (clients.back()->connected);
        REQUIRE (clients.back()->send (half));
    }

    REQUIRE (waitFor ([&server] { return server.countConnections() == 8; }));
    REQUIRE (waitFor ([&server] { return server.countPassedHeads() == 8; }));

    HttpTestClient ninth (port);
    REQUIRE (ninth.connected);
    const auto busy = ninth.receive();
    REQUIRE (busy.has_value());
    CHECK (busy->status == 503);
    CHECK (busy->getHeader ("connection") == "close");
    CHECK (ninth.closesByServer());
    CHECK (server.countConnections() == 8);

    // Each of the eight is still served.
    REQUIRE (clients[3]->send ("cd"));
    const auto served = clients[3]->receive();
    REQUIRE (served.has_value());
    CHECK (served->status == 200);
    CHECK (served->body == "POST /half abcd");

    clients[0] = nullptr;
    REQUIRE (waitFor ([&server] { return server.countConnections() == 7; }));

    HttpTestClient another (port);
    REQUIRE (another.send (makeGet ("/room", port)));
    const auto answer = another.receive();
    REQUIRE (answer.has_value());
    CHECK (answer->status == 200);
}

TEST_CASE ("A connection without a whole request for the idle time is closed; one that keeps sending them stays")
{
    HttpServer::Options options;
    options.idleMilliseconds = 300;
    HttpServer server { echo(), options };
    REQUIRE (server.start (0));
    const auto port = server.getPort();

    // Nothing sent, or half a request trickled: closed after the idle time either way.
    HttpTestClient silent (port);
    HttpTestClient trickling (port);
    REQUIRE (trickling.send ("GET / HTTP/1.1\r\n"));
    CHECK (silent.closesByServer());
    CHECK (trickling.closesByServer());

    // Answered, then idle: closed too.
    HttpTestClient served (port);
    REQUIRE (served.send (makeGet ("/", port)));
    REQUIRE (served.receive().has_value());
    CHECK (served.closesByServer());
    REQUIRE (waitFor ([&server] { return server.countConnections() == 0; }));
}

TEST_CASE ("Full, a newcomer closes the oldest connection whose head hasn't passed, so that silent ones can't keep it out")
{
    HttpServer server { echo() };
    REQUIRE (server.start (0));
    const auto port = server.getPort();

    std::vector<std::unique_ptr<HttpTestClient>> silent;

    for (int i = 0; i < 8; ++i)
    {
        silent.push_back (std::make_unique<HttpTestClient> (port));
        REQUIRE (silent.back()->connected);
        REQUIRE (waitFor ([&server, i] { return server.countConnections() == i + 1; }));
    }

    HttpTestClient newcomer (port);
    const auto answer = newcomer.ask (makeGet ("/in", port));
    REQUIRE (answer.has_value());
    CHECK (answer->status == 200);
    CHECK (silent[0]->closesByServer());
    REQUIRE (waitFor ([&server] { return server.countConnections() == 8; }));
}

TEST_CASE ("A connection sending a byte now and then is closed at the idle time all the same, and one whose head is slow to "
           "come at the head's time")
{
    // A byte every 10 ms against an idle time of 300 ms.
    {
        HttpServer::Options options;
        options.idleMilliseconds = 300;
        options.headMilliseconds = phazite::test::hangTimeout;
        HttpServer server { echo(), options };
        REQUIRE (server.start (0));

        HttpTestClient trickling (server.getPort());
        REQUIRE (trickling.send ("GET / HTTP/1.1\r\nX: "));
        bool closed = false;
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds (phazite::test::hangTimeout);

        while (! closed && std::chrono::steady_clock::now() < end)
        {
            if (! trickling.send ("a"))
                closed = true;
            else if (trickling.socket.waitUntilReady (true, 10) != 0) // the server sends nothing: readable is its close
                closed = true;
        }

        CHECK (closed);
    }

    // The head's own time, shorter than the idle time: closed silent or trickling; a head in time is answered.
    HttpServer::Options options;
    options.headMilliseconds = 300;
    HttpServer server { echo(), options };
    REQUIRE (server.start (0));
    const auto port = server.getPort();

    HttpTestClient silent (port);
    CHECK (silent.closesByServer());

    HttpTestClient answered (port);
    REQUIRE (answered.ask (makeGet ("/", port)).has_value());
    CHECK (answered.closesByServer()); // its next head didn't come in time either
    REQUIRE (waitFor ([&server] { return server.countConnections() == 0; }));
}

TEST_CASE ("stop() ends every connection, mid-request ones too, and the port takes no more")
{
    HttpServer server { echo() };
    REQUIRE (server.start (0));
    const auto port = server.getPort();

    HttpTestClient idle (port), midRequest (port), served (port);
    REQUIRE (midRequest.send ("POST / HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 100\r\n\r\nabc"));
    REQUIRE (served.send (makeGet ("/", port)));
    REQUIRE (served.receive().has_value());
    REQUIRE (waitFor ([&server] { return server.countConnections() == 3; }));

    // How soon is what is tested: each thread's waits are short, so stop() comes back within a fraction of a second; five
    // seconds leave a busy machine room.
    const auto started = std::chrono::steady_clock::now();
    server.stop();
    CHECK (std::chrono::steady_clock::now() - started < std::chrono::seconds (5));

    CHECK_FALSE (server.isListening());
    CHECK (server.getPort() == 0);
    CHECK (server.countConnections() == 0);

    for (auto* client : { &idle, &midRequest, &served })
        CHECK (client->closesByServer());

    juce::StreamingSocket late;
    CHECK_FALSE (late.connect ("127.0.0.1", port, phazite::test::refusedWithin));

    // Started again, on the same port.
    REQUIRE (server.start (port));
    HttpTestClient again (port);
    REQUIRE (again.send (makeGet ("/again", port)));
    const auto answer = again.receive();
    REQUIRE (answer.has_value());
    CHECK (answer->body == "GET /again ");
}

//==============================================================================
TEST_CASE ("Writing to a connection whose other side has gone fails, and ends nothing else, however often it is tried")
{
    juce::StreamingSocket listener, client;
    REQUIRE (listener.createListener (0, "127.0.0.1"));
    REQUIRE (client.connect ("127.0.0.1", listener.getBoundPort(), phazite::test::hangTimeout));
    std::unique_ptr<juce::StreamingSocket> other (listener.waitForNextConnection());
    REQUIRE (other != nullptr);
    REQUIRE (phazite::writeToSocket (client, "hello", phazite::test::hangTimeout));
    char came[5] {};
    CHECK (other->read (came, 5, true) == 5);
    CHECK (std::string (came, 5) == "hello");
    other = nullptr;

    // The first may still go out, and the system tells once that the other side has gone: it is a write after that which
    // Linux and macOS end a program for. A short time for each, as one that fails is tried again until then.
    int failed = 0;
    REQUIRE (waitFor (
        [&]
        {
            failed += phazite::writeToSocket (client, "gone", 100) ? 0 : 1;
            return failed == 4;
        }));

    // Told to stop, it writes nothing.
    juce::StreamingSocket second;
    REQUIRE (second.connect ("127.0.0.1", listener.getBoundPort(), phazite::test::hangTimeout));
    CHECK_FALSE (phazite::writeToSocket (second, "hello", phazite::test::hangTimeout, [] { return true; }));
}

TEST_CASE ("Clients that leave in the middle of a long answer end their own connection alone, and the next is answered")
{
    // More than the system holds of a connection for either side, so that the server is still writing as they go.
    const std::string longAnswer (4 * 1024 * 1024, 'a');
    HttpServer server { [&longAnswer] (const HttpRequest& request)
                        { return HttpResponse::make (200, request.target == "/long" ? longAnswer : "short", "text/plain"); } };
    REQUIRE (server.start (0));
    const auto port = server.getPort();

    for (int i = 0; i < 5; ++i)
    {
        auto leaving = std::make_unique<HttpTestClient> (port);
        REQUIRE (leaving->send (makeGet ("/long", port)));
        REQUIRE (leaving->socket.waitUntilReady (true, phazite::test::hangTimeout) == 1); // its answer has begun
        leaving = nullptr;
        REQUIRE (waitFor ([&server] { return server.countConnections() == 0; }));
    }

    HttpTestClient next (port);
    const auto answer = next.ask (makeGet ("/", port));
    REQUIRE (answer.has_value());
    CHECK (answer->body == "short");
}

TEST_CASE ("The server listens on 127.0.0.1 alone: its port can't be reached through this computer's other addresses")
{
    HttpServer server { echo() };
    REQUIRE (server.start (0));
    const auto port = server.getPort();

    int others = 0;

    for (const auto& address : juce::IPAddress::getAllAddresses (false))
    {
        const auto text = address.toString();

        if (phazite::isLoopbackAddress (text) || text == "0.0.0.0")
            continue;

        ++others;
        INFO (text);
        juce::StreamingSocket socket;
        CHECK_FALSE (socket.connect (text, port, phazite::test::refusedWithin));
    }

    if (others == 0)
        MESSAGE ("This computer has no IPv4 address but 127.0.0.1, so the server's port was tried there alone.");

    HttpTestClient here (port);
    CHECK (here.connected);
}

//==============================================================================
namespace
{
// Feeds a reader a request as a connection would: in pieces, reading on only once it has what it said it wants. The last
// outcome.
HttpParse feed (HttpReader& reader, const std::string& request, const std::vector<std::size_t>& cuts)
{
    std::string buffer;
    std::size_t wanted = 0, from = 0;
    HttpParse parsed;

    for (const auto cut : cuts)
    {
        buffer.append (request, from, cut - from);
        from = cut;

        if (buffer.size() < wanted)
            continue;

        parsed = reader.read (buffer);

        if (parsed.outcome != Outcome::needMore)
            return parsed;

        wanted = parsed.wanted;
    }

    return parsed;
}
} // namespace

TEST_CASE ("A reader fed a request a byte at a time looks at about as many bytes as its request holds: a 4 MiB chunk, then a "
           "long extension, then trailers; and its head again only at each line's end")
{
    const auto head = withHost ("POST /mcp HTTP/1.1", "Transfer-Encoding: chunked\r\n\r\n");
    const auto rest = "1;" + std::string (1000, 'e') + "\r\nb\r\n0\r\nX-Trailer: " + std::string (1000, 't') + "\r\n\r\n";
    const auto request = head + "3fffff\r\n" + std::string (4 * 1024 * 1024 - 1, 'a') + "\r\n" + rest;

    // The head whole, the big chunk in 64 KiB pieces, the rest a byte at a time.
    std::vector<std::size_t> cuts { head.size() };
    const auto restStart = request.size() - rest.size();

    for (auto at = head.size() + 64 * 1024; at < restStart; at += 64 * 1024)
        cuts.push_back (at);

    for (auto at = restStart; at <= request.size(); ++at)
        cuts.push_back (at);

    HttpReader reader;
    const auto parsed = feed (reader, request, cuts);
    REQUIRE (parsed.outcome == Outcome::request);
    CHECK (parsed.used == request.size());
    CHECK (parsed.request.body.size() == 4 * 1024 * 1024);
    CHECK (parsed.request.body.back() == 'b');

    // Read again from the start at every byte, it looked at thousands of times as many.
    INFO (reader.countBytesLookedAt());
    CHECK (reader.countBytesLookedAt() < 3 * request.size());

    // A head of 40 headers a byte at a time: read again at each line's end alone, as many times as it has lines.
    std::string headers;

    for (int i = 0; i < 40; ++i)
        headers += "X-" + std::to_string (i) + ": " + std::string (20, 'v') + "\r\n";

    const auto many = withHost ("GET / HTTP/1.1", headers + "\r\n");
    std::vector<std::size_t> bytes;

    for (std::size_t at = 1; at <= many.size(); ++at)
        bytes.push_back (at);

    HttpReader byBytes;
    const auto read = feed (byBytes, many, bytes);
    REQUIRE (read.outcome == Outcome::request);
    CHECK (read.request.headers.size() == 41);
    CHECK (byBytes.countBytesLookedAt() < 45 * many.size());

    // Reset, it reads the next request from its own first byte.
    byBytes.reset();
    CHECK (byBytes.getHead() == nullptr);
    CHECK (byBytes.read (makeGet ("/next", 4830)).request.target == "/next");
}

TEST_CASE ("A reader shows a request's head once it is read, before its body comes, and none after the request is whole")
{
    HttpReader reader;
    const auto head = withHost ("POST /up HTTP/1.1", "Content-Length: 5\r\n\r\n");
    CHECK (reader.read (head.substr (0, 10)).outcome == Outcome::needMore);
    CHECK (reader.getHead() == nullptr);

    const auto waiting = reader.read (head + "he");
    CHECK (waiting.outcome == Outcome::needMore);
    CHECK (waiting.wanted == head.size() + 5);
    REQUIRE (reader.getHead() != nullptr);
    CHECK (reader.getHead()->target == "/up");
    CHECK (reader.getHead()->body.empty());

    const auto whole = reader.read (head + "hello");
    REQUIRE (whole.outcome == Outcome::request);
    CHECK (whole.request.body == "hello");
    CHECK (reader.getHead() == nullptr);
}

TEST_CASE ("A server shows each head to its check before the body: refused, it is answered and closed, its body never read; "
           "taken, a client that expects 100-continue is told to send its body")
{
    std::atomic<int> answered { 0 };

    HttpServer server { [&answered] (const HttpRequest& request)
                        {
                            ++answered;
                            return HttpResponse::make (200, request.method.toStdString() + " " + request.target.toStdString() + " "
                                                                + request.body);
                        },
                        {},
                        [] (const HttpRequest& head) -> std::optional<HttpResponse>
                        {
                            if (head.getHeader ("x-key") == juce::String ("open"))
                                return std::nullopt;

                            auto refused = HttpResponse::make (401);
                            refused.close = true;
                            return refused;
                        } };
    REQUIRE (server.start (0));
    const auto port = std::to_string (server.getPort());

    // Taken: told to go on, then answered.
    HttpTestClient client (server.getPort());
    REQUIRE (client.send ("POST /up HTTP/1.1\r\nHost: 127.0.0.1:" + port
                          + "\r\nX-Key: open\r\nExpect: 100-continue\r\nContent-Length: 5\r\n\r\n"));
    const auto interim = client.receive();
    REQUIRE (interim.has_value());
    CHECK (interim->status == 100);
    CHECK (interim->body.empty());
    REQUIRE (client.send ("hello"));
    auto answer = client.receive();
    REQUIRE (answer.has_value());
    CHECK (answer->status == 200);
    CHECK (answer->body == "POST /up hello");

    // Without Expect, no interim answer: the answer alone.
    answer = client.ask ("POST /again HTTP/1.1\r\nHost: 127.0.0.1:" + port + "\r\nX-Key: open\r\nContent-Length: 2\r\n\r\nhi");
    REQUIRE (answer.has_value());
    CHECK (answer->status == 200);
    CHECK (answer->body == "POST /again hi");

    // Refused: its refusal before any of its 4 MB body is sent, and closed.
    HttpTestClient refused (server.getPort());
    const auto before = answered.load();
    REQUIRE (refused.send ("POST /up HTTP/1.1\r\nHost: 127.0.0.1:" + port + "\r\nExpect: 100-continue\r\nContent-Length: 4000000\r\n\r\n"));
    const auto refusal = refused.receive();
    REQUIRE (refusal.has_value());
    CHECK (refusal->status == 401);
    CHECK (refusal->getHeader ("connection") == "close");
    CHECK (refused.closesByServer());
    CHECK (answered.load() == before);

    // A head refused with its body sent along is refused the same, the handler never asked.
    HttpTestClient whole (server.getPort());
    const auto refusedWhole = whole.ask ("GET / HTTP/1.1\r\nHost: 127.0.0.1:" + port + "\r\n\r\n");
    REQUIRE (refusedWhole.has_value());
    CHECK (refusedWhole->status == 401);
    CHECK (whole.closesByServer());
    CHECK (answered.load() == before);
}
