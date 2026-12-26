// SPDX-License-Identifier: AGPL-3.0-or-later
// A second start of Phazite on Linux, handed to the one that runs (src/app/SecondStart.h). Nothing on other systems, where JUCE
// does it.
#include "TestHelpers.h"

#if JUCE_LINUX || JUCE_BSD

    #include "PlainFolder.h"
    #include "UiTestHelpers.h"
    #include "app/SecondStart.h"

    #include <cstring>
    #include <memory>
    #include <string_view>
    #include <sys/socket.h>
    #include <sys/un.h>
    #include <unistd.h>

using phazite::SecondStart;
using phazite::test::dispatchMessagesUntil;
using phazite::test::PlainFolder;

namespace
{
// Bytes sent there as any program could send them.
void sendBytes (const juce::File& socket, std::string_view bytes)
{
    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    std::strncpy (address.sun_path, socket.getFullPathName().toRawUTF8(), sizeof (address.sun_path) - 1);
    const auto sender = ::socket (AF_UNIX, SOCK_DGRAM, 0);
    REQUIRE (sender >= 0);
    CHECK (::sendto (sender, bytes.data(), bytes.size(), 0, reinterpret_cast<const sockaddr*> (&address), sizeof (address))
           == (ssize_t) bytes.size());
    ::close (sender);
}
} // namespace

TEST_CASE ("A second start on Linux reaches the Phazite that runs with its command line, from the message loop, and none once it has gone")
{
    const PlainFolder folder;
    const auto socket = folder.folder.getChildFile ("run/phazite.socket");
    const auto opened = juce::String::fromUTF8 ("\"/home/me/Songs/Sch\xc3\xb6n \\ 1/Sch\xc3\xb6n \\ 1.phazite\"");
    juce::StringArray heard;

    CHECK_FALSE (SecondStart::tell (opened, socket)); // none runs

    auto running = std::make_unique<SecondStart> ([&heard] (const juce::String& line) { heard.add (line); }, socket);
    REQUIRE (SecondStart::tell (opened, socket));
    REQUIRE (SecondStart::tell ("", socket)); // started with nothing, only to come forward
    CHECK (heard.isEmpty());
    REQUIRE (dispatchMessagesUntil ([&heard] { return heard.size() == 2; }));
    CHECK (heard == juce::StringArray { opened, "" });

    running = nullptr;
    CHECK_FALSE (socket.exists());
    CHECK_FALSE (SecondStart::tell (opened, socket));
    CHECK (heard.size() == 2);
}

TEST_CASE ("A Phazite on Linux hears second starts where one that crashed left its socket, and drops what is no text")
{
    const PlainFolder folder;
    const auto socket = folder.folder.getChildFile ("phazite.socket");
    REQUIRE (socket.replaceWithText ("left behind"));
    juce::StringArray heard;
    const SecondStart running ([&heard] (const juce::String& line) { heard.add (line); }, socket);

    sendBytes (socket, "\xff\xfe\xc0 no text");
    sendBytes (socket, std::string_view ("two\0parts", 9));
    REQUIRE (SecondStart::tell ("after", socket));
    REQUIRE (dispatchMessagesUntil ([&heard] { return heard.contains ("after"); }));
    CHECK (heard == juce::StringArray { "two", "after" });
}

TEST_CASE ("A second start on Linux tells nobody where the socket's path is longer than the system takes, or its command line")
{
    const PlainFolder folder;
    const auto tooDeep = folder.folder.getChildFile (juce::String::repeatedString ("deep/", 30) + "phazite.socket");
    auto calls = 0;
    const SecondStart nowhere ([&calls] (const juce::String&) { ++calls; }, tooDeep);
    CHECK_FALSE (SecondStart::tell ("song.phazite", tooDeep));

    const auto socket = folder.folder.getChildFile ("phazite.socket");
    const SecondStart running ([&calls] (const juce::String&) { ++calls; }, socket);
    CHECK_FALSE (SecondStart::tell (juce::String::repeatedString ("long", 5000), socket));
    CHECK (calls == 0);
}

TEST_CASE ("A second start on Linux finds the socket in the folder the system keeps for the user's running programs")
{
    const auto socket = SecondStart::getDefaultSocket();
    CHECK (socket.getFileName() == "phazite.socket");

    if (const auto running = juce::SystemStats::getEnvironmentVariable ("XDG_RUNTIME_DIR", {}); running.isNotEmpty())
        CHECK (socket.getParentDirectory() == juce::File (running));
}
#endif
