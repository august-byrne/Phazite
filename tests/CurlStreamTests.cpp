// SPDX-License-Identifier: AGPL-3.0-or-later
// The web on Linux, over the system's libcurl (src/services/CurlStream.h): what a cancel ends, and how fast, what a time limit
// does, what is read of an answer, and that a server on this computer is asked itself. What the AI Assistant sends and takes
// over it is in ChatSetupTests.cpp, and a download's rules in UpdatesTests.cpp and SoundPackTests.cpp. Nothing on other systems.
#include "TestHelpers.h"

#if JUCE_LINUX || JUCE_BSD

    #include "ChatServer.h"
    #include "services/CurlStream.h"

    #include <algorithm>
    #include <arpa/inet.h>
    #include <array>
    #include <atomic>
    #include <cstdlib>
    #include <fcntl.h>
    #include <filesystem>
    #include <limits>
    #include <memory>
    #include <netinet/in.h>
    #include <string>
    #include <sys/socket.h>
    #include <thread>
    #include <unistd.h>
    #include <vector>

using phazite::CurlStream;
using phazite::test::ChatServer;
using phazite::test::hangTimeout;

namespace
{
// A port of this computer's that listens and says nothing: the system takes a connection to it, and nobody ever answers. With
// its queue full, not even that: a connection is never made.
class SilentPort
{
public:
    explicit SilentPort (bool full = false)
        : listener (::socket (AF_INET, SOCK_STREAM, 0))
    {
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
        REQUIRE (listener >= 0);
        REQUIRE (::bind (listener, reinterpret_cast<const sockaddr*> (&address), sizeof (address)) == 0);
        REQUIRE (::listen (listener, full ? 0 : 16) == 0);

        socklen_t size = sizeof (address);
        REQUIRE (::getsockname (listener, reinterpret_cast<sockaddr*> (&address), &size) == 0);

        // A queue of none still takes one or two.
        for (int i = 0; full && i < 4; ++i)
        {
            waiting.push_back (::socket (AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0));
            ::connect (waiting.back(), reinterpret_cast<const sockaddr*> (&address), sizeof (address));
        }
    }

    ~SilentPort()
    {
        for (const auto socket : waiting)
            ::close (socket);

        ::close (listener);
    }

    SilentPort (const SilentPort&) = delete;
    SilentPort& operator= (const SilentPort&) = delete;

    juce::String getAddress (const juce::String& scheme = "http") const
    {
        return scheme + "://127.0.0.1:" + juce::String ((int) ntohs (address.sin_port));
    }

private:
    const int listener;
    sockaddr_in address {};
    std::vector<int> waiting;
};

// An environment variable set while this lives, then as it was.
class Variable
{
public:
    Variable (const char* variable, const char* value)
        : name (variable)
    {
        if (const auto* was = std::getenv (name))
            before = std::make_unique<std::string> (was);

        ::setenv (name, value, 1);
    }

    ~Variable()
    {
        if (before != nullptr)
            ::setenv (name, before->c_str(), 1);
        else
            ::unsetenv (name);
    }

    Variable (const Variable&) = delete;
    Variable& operator= (const Variable&) = delete;

private:
    const char* const name;
    std::unique_ptr<std::string> before;
};

double getNow()
{
    return juce::Time::getMillisecondCounterHiRes();
}
} // namespace

TEST_CASE ("The web on Linux: this machine has a libcurl that can do it")
{
    // Without one Phazite runs all the same, and has no web (Download::canUseWeb()): the cases below need it.
    REQUIRE (CurlStream::isAvailable());
}

TEST_CASE ("The web on Linux: a cancel ends a request at once, whatever it waits for")
{
    // JUCE's own stream over libcurl waits on for its whole limit, ten minutes for a model's answer, where it is cancelled as
    // it connects. JUCE workaround W90 (docs/juce-workarounds.md).
    std::unique_ptr<SilentPort> silent;
    std::unique_ptr<ChatServer> server;
    juce::String address;

    SUBCASE ("a connection that is never made")
    {
        silent = std::make_unique<SilentPort> (true);
        address = silent->getAddress();
    }
    SUBCASE ("a server that takes it and never answers")
    {
        silent = std::make_unique<SilentPort>();
        address = silent->getAddress();
    }
    SUBCASE ("a server that never answers HTTPS's greeting")
    {
        silent = std::make_unique<SilentPort>();
        address = silent->getAddress ("https");
    }
    SUBCASE ("an answer that stops in the middle")
    {
        server = std::make_unique<ChatServer> ([] (const ChatServer::Request&)
                                               { return ChatServer::Answer { .pieces = { "first" }, .holds = true }; });
        address = server->getAddress();
    }

    CurlStream stream (juce::URL (address), false);
    stream.withConnectionTimeout (10 * hangTimeout);
    std::array<char, 64> block;
    std::atomic<bool> isWaiting { false };
    auto connected = false;
    auto got = 0;
    auto cameBack = 0.0;
    std::thread reader (
        [&]
        {
            // For the connection or the answer; or, where one comes, for more of it than the first piece.
            isWaiting = server == nullptr;
            connected = stream.connect (nullptr);

            if (connected)
                got = stream.read (block.data(), 5);

            isWaiting = true;
            got += stream.read (block.data(), (int) block.size());
            cameBack = getNow();
        });

    while (! isWaiting)
        juce::Thread::sleep (1);

    // As it begins to wait, or a while into its wait, which this makes the likelier: a cancel ends both.
    juce::Thread::sleep (300);
    const auto cancelled = getNow();
    stream.cancel();
    reader.join();
    CHECK (cameBack - cancelled < hangTimeout);
    MESSAGE ("The request came back ", cameBack - cancelled, " ms after its cancel.");
    CHECK (connected == (server != nullptr));
    CHECK (got == (server != nullptr ? 5 : 0));
    CHECK (stream.isExhausted());

    // And nothing after.
    CHECK_FALSE (stream.connect (nullptr));
    CHECK (stream.read (block.data(), (int) block.size()) == 0);
}

TEST_CASE ("The web on Linux: a plug-in's helper started meanwhile gets no part of a request")
{
    // It would hold the connection open for its server after Phazite has cancelled the request, for as long as the plug-in is
    // loaded: a model on this computer went on writing an answer that nobody reads. What a program started gets are the open
    // files that aren't closed as it starts (FD_CLOEXEC).
    ChatServer server { [] (const ChatServer::Request&) { return ChatServer::Answer { .pieces = { "first" }, .holds = true }; } };
    const auto port = (int) juce::URL (server.getAddress()).getPort();
    CurlStream stream (juce::URL (server.getAddress()), false);
    REQUIRE (stream.withConnectionTimeout (hangTimeout).connect (nullptr));

    auto ours = 0;
    for (const auto& entry : std::filesystem::directory_iterator ("/proc/self/fd")) // each a link named for its number
    {
        const auto file = std::stoi (entry.path().filename().string());
        sockaddr_in other {};
        socklen_t size = sizeof (other);

        if (::getpeername (file, reinterpret_cast<sockaddr*> (&other), &size) == 0 && other.sin_family == AF_INET
            && ntohs (other.sin_port) == port)
        {
            ++ours;
            CHECK ((::fcntl (file, F_GETFD) & FD_CLOEXEC) != 0);
        }
    }

    CHECK (ours == 1);
}

TEST_CASE ("The web on Linux: a server that says nothing is given up once the time is up, and one cancelled first isn't asked")
{
    const SilentPort silent, full (true);

    for (const auto& address : { silent.getAddress(), silent.getAddress ("https"), full.getAddress() })
    {
        CAPTURE (address);
        CurlStream stream (juce::URL (address), false);
        CHECK_FALSE (stream.withConnectionTimeout (1000).connect (nullptr));
        CHECK (stream.getStatusCode() == 0);
    }

    ChatServer server { [] (const ChatServer::Request&) { return ChatServer::Answer { .pieces = { "here" } }; } };
    CurlStream stream (juce::URL (server.getAddress()), false);
    stream.cancel();
    CHECK_FALSE (stream.connect (nullptr));
    CHECK (server.countRequests() == 0);
}

TEST_CASE ("The web on Linux: an answer is read whole, a read waiting for all it asks for, and its headers in any case")
{
    ChatServer server { [] (const ChatServer::Request&)
                        {
                            return ChatServer::Answer { .status = 200,
                                                        .pieces = { "one", "two", "three" },
                                                        .headers = "lOcation: https://example.com/a\r\nEmpty:\r\n" };
                        } };
    CurlStream stream (juce::URL (server.getAddress()).withParameter ("q", "a b"), false);
    REQUIRE (stream.withConnectionTimeout (hangTimeout).connect (nullptr));
    CHECK (stream.getStatusCode() == 200);
    CHECK (stream.getResponseHeaders()["Location"] == "https://example.com/a");
    CHECK (stream.getResponseHeaders().containsKey ("Empty"));
    CHECK_FALSE (stream.isExhausted());

    std::array<char, 64> block {};
    CHECK (stream.read (block.data(), 5) == 5);
    CHECK (std::string (block.data(), 5) == "onetw");
    CHECK (stream.getPosition() == 5);
    CHECK (stream.read (block.data(), (int) block.size()) == 6);
    CHECK (std::string (block.data(), 6) == "othree");
    CHECK (stream.getPosition() == 11);
    CHECK (stream.read (block.data(), (int) block.size()) == 0);
    CHECK (stream.isExhausted());

    // Asked once, for the address with its parameters as juce::URL writes them, by a name that says nothing of Phazite.
    REQUIRE (server.countRequests() == 1);
    CHECK (server.getRequests()[0].path == "/?q=a%20b");
    CHECK (server.getRequests()[0].getHeader ("User-Agent") == "juce");
}

TEST_CASE ("The web on Linux: a long request goes whole at once, and an empty one is a request all the same")
{
    ChatServer server { [] (const ChatServer::Request&) { return ChatServer::Answer { .pieces = { "got it" } }; } };

    for (const auto size : { (size_t) 3 * 1024 * 1024, (size_t) 0 })
    {
        CAPTURE (size);
        const juce::MemoryBlock body (size, true);
        CurlStream stream (juce::URL (server.getAddress()).withPOSTData (body), false);
        REQUIRE (
            stream.withExtraHeaders ("Content-Type: application/json\r\nX-One: 1").withConnectionTimeout (hangTimeout).connect (nullptr));
        CHECK (stream.getStatusCode() == 200);

        const auto request = server.getRequests().back();
        CHECK (request.method == (size > 0 ? "POST" : "GET")); // a URL with nothing to post is one to get
        CHECK (request.body.size() == size);
        CHECK (request.getHeader ("Expect").isEmpty());
        CHECK (request.getHeader ("X-One") == "1");
    }
}

TEST_CASE ("The web on Linux: a request of another method goes with its body, which is told of as it goes")
{
    struct Told final : public CurlStream::Listener
    {
        std::vector<int> sent;
        int total = 0, goesOnFor = std::numeric_limits<int>::max();

        bool postDataSendProgress (CurlStream&, int bytesSent, int totalBytes) override
        {
            sent.push_back (bytesSent);
            total = totalBytes;
            return bytesSent < goesOnFor;
        }
    };

    const std::string song (5'000'000, 's');
    const auto url = [&song] (const ChatServer& server)
    { return juce::URL (server.getAddress() + "/song").withPOSTData (juce::MemoryBlock (song.data(), song.size())); };

    {
        const ChatServer server ([] (const ChatServer::Request&) { return ChatServer::Answer { .status = 200, .pieces = { "here" } }; });
        Told told;
        CurlStream stream (url (server), false);
        stream.withCustomRequestCommand ("PUT").withExtraHeaders ("Content-Type: audio/mp4").withConnectionTimeout (hangTimeout);
        REQUIRE (stream.connect (&told));
        CHECK (stream.readEntireStreamAsString() == "here");

        const auto requests = server.getRequests();
        REQUIRE (requests.size() == 1);
        CHECK (requests[0].method == "PUT");
        CHECK (requests[0].getHeader ("Content-Length") == "5000000");
        CHECK (requests[0].getHeader ("Content-Type") == "audio/mp4");
        CHECK (requests[0].body == song);

        REQUIRE (told.sent.size() > 3); // piece by piece, to its end
        CHECK (std::is_sorted (told.sent.begin(), told.sent.end()));
        CHECK (std::adjacent_find (told.sent.begin(), told.sent.end()) == told.sent.end());
        CHECK (told.sent.front() < told.total);
        CHECK (told.sent.back() == told.total);
        CHECK (told.total == 5'000'000);
    }

    {
        // Without a body.
        const ChatServer server ([] (const ChatServer::Request&) { return ChatServer::Answer { .status = 204 }; });
        CurlStream stream (juce::URL (server.getAddress() + "/song"), false);
        stream.withCustomRequestCommand ("DELETE").withConnectionTimeout (hangTimeout);
        REQUIRE (stream.connect (nullptr));
        CHECK (stream.getStatusCode() == 204);
        CHECK (server.getRequests().front().method == "DELETE");
        CHECK (server.getRequests().front().body.empty());
    }

    {
        // A server that takes nothing of it: what a cancel ends, and a listener that wants no more.
        const SilentPort silent;
        const auto to = juce::URL (silent.getAddress() + "/song").withPOSTData (juce::MemoryBlock (song.data(), song.size()));
        CurlStream stream (to, false);
        stream.withCustomRequestCommand ("PUT").withConnectionTimeout (hangTimeout);
        std::thread canceller (
            [&stream]
            {
                juce::Thread::sleep (100);
                stream.cancel();
            });
        const auto began = getNow();
        CHECK_FALSE (stream.connect (nullptr));
        CHECK (getNow() - began < 0.5 * hangTimeout);
        canceller.join();

        Told told;
        told.goesOnFor = 1;
        CurlStream another (to, false);
        another.withCustomRequestCommand ("PUT").withConnectionTimeout (hangTimeout);
        CHECK_FALSE (another.connect (&told));
        CHECK (told.sent.size() == 1);
    }
}

TEST_CASE ("The web on Linux: a server on this computer is asked itself, whatever proxy the environment names")
{
    // Nothing answers there.
    const Variable proxy ("http_proxy", "http://127.0.0.1:1"), all ("ALL_PROXY", "http://127.0.0.1:1"), none ("no_proxy", ""),
        NONE ("NO_PROXY", "");
    ChatServer server { [] (const ChatServer::Request&) { return ChatServer::Answer { .pieces = { "here" } }; } };
    CurlStream stream (juce::URL (server.getAddress()), false);
    CHECK (stream.withConnectionTimeout (hangTimeout).connect (nullptr));
    CHECK (server.countRequests() == 1);
}

TEST_CASE ("The web on Linux: an address that is neither HTTP nor HTTPS is never opened")
{
    const phazite::test::TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("secret.txt");
    REQUIRE (file.replaceWithText ("secret"));

    for (const auto& address : { juce::URL (file).toString (false), juce::String ("ftp://127.0.0.1/a"), juce::String ("127.0.0.1") })
    {
        CAPTURE (address);
        CurlStream stream (juce::URL (address), false);
        CHECK_FALSE (stream.connect (nullptr));
        char byte = 0;
        CHECK (stream.read (&byte, 1) == 0);
    }
}
#endif
