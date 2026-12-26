// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SecondStart.h"

#include "services/Settings.h"

#include <juce_events/juce_events.h>

#include <array>
#include <cstring>
#include <optional>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace phazite
{
namespace
{
    constexpr size_t longestCommandLine = 16384; // bytes: more than a path can have, four times over

    // A socket's address in the file system: none for a path longer than the system takes (108 bytes).
    std::optional<sockaddr_un> getAddress (const juce::File& socket)
    {
        const auto path = socket.getFullPathName();
        sockaddr_un address {};
        address.sun_family = AF_UNIX;

        if (path.getNumBytesAsUTF8() >= sizeof (address.sun_path))
            return {};

        std::memcpy (address.sun_path, path.toRawUTF8(), path.getNumBytesAsUTF8());
        return address;
    }

    // One that sends or takes whole messages, never waits, and isn't handed on to the helpers Phazite starts.
    int makeSocket()
    {
        return ::socket (AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    }
} // namespace

juce::File SecondStart::getDefaultSocket()
{
    // not user text in the block below: the system's name for the folder, and the socket's
    const auto running = juce::SystemStats::getEnvironmentVariable ("XDG_RUNTIME_DIR", {});
    const auto folder = juce::File::isAbsolutePath (running) ? juce::File (running) : Settings::getFolder();
    return folder.getChildFile ("phazite.socket");
}

SecondStart::SecondStart (std::function<void (const juce::String&)> onStart, const juce::File& socket)
    : started (std::move (onStart)),
      place (socket)
{
    const auto address = getAddress (place);

    if (! address.has_value())
        return;

    place.getParentDirectory().createDirectory();
    ::unlink (address->sun_path);
    listener = makeSocket();

    if (listener >= 0 && ::bind (listener, reinterpret_cast<const sockaddr*> (&*address), sizeof (*address)) != 0)
        ::close (std::exchange (listener, -1));

    if (listener >= 0)
        juce::LinuxEventLoop::registerFdCallback (listener, [this] (int) { takeStarts(); });
}

SecondStart::~SecondStart()
{
    if (listener < 0)
        return;

    juce::LinuxEventLoop::unregisterFdCallback (listener);
    ::close (listener);
    ::unlink (place.getFullPathName().toRawUTF8()); // juce::File takes a socket for a folder, and deletes none so
}

void SecondStart::takeStarts()
{
    std::array<char, longestCommandLine> bytes;

    for (;;)
    {
        const auto size = ::recv (listener, bytes.data(), bytes.size(), 0);

        if (size < 0)
            return;

        // Another program of the user's could have sent anything.
        if (juce::CharPointer_UTF8::isValidString (bytes.data(), (int) size))
            started (juce::String::fromUTF8 (bytes.data(), (int) size));
    }
}

bool SecondStart::tell (const juce::String& commandLine, const juce::File& socket)
{
    const auto address = getAddress (socket);
    const auto size = commandLine.getNumBytesAsUTF8();
    const auto sender = address.has_value() && size <= longestCommandLine ? makeSocket() : -1;

    if (sender < 0)
        return false;

    const auto sent = ::sendto (sender, commandLine.toRawUTF8(), size, 0, reinterpret_cast<const sockaddr*> (&*address), sizeof (*address));
    ::close (sender);
    return sent == (ssize_t) size;
}
} // namespace phazite
