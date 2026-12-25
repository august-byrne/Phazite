// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SocketWriter.h"

#include <chrono>
#include <cstddef>

#if ! JUCE_WINDOWS
    #include <sys/socket.h>
    #include <sys/types.h>
#endif

namespace phazite
{
namespace
{
    constexpr int waitMilliseconds = 50;          // each wait, before it looks again whether to stop
    constexpr std::size_t pieceBytes = 64 * 1024; // the most one write gives
    constexpr int maxRefusals = 100;              // in a row

    // Writes what the socket takes now: how many bytes, or -1. JUCE's write() asks the system for no exception from the signal
    // (SIGPIPE) that ends a program writing to a connection whose other side has gone. JUCE workaround W81
    // (docs/juce-workarounds.md).
    int writeSome (juce::StreamingSocket& socket, std::string_view bytes)
    {
#if JUCE_WINDOWS
        return socket.write (bytes.data(), (int) bytes.size());
#else
        const auto handle = socket.getRawSocketHandle();
    #if JUCE_MAC
        const int on = 1; // macOS has it as the socket's own setting
        ::setsockopt (handle, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof (on));
        constexpr int flags = MSG_DONTWAIT;
    #else
        constexpr int flags = MSG_DONTWAIT | MSG_NOSIGNAL;
    #endif
        return (int) ::send (handle, bytes.data(), bytes.size(), flags);
#endif
    }
} // namespace

bool writeToSocket (juce::StreamingSocket& socket, std::string_view bytes, int milliseconds, const std::function<bool()>& shouldStop)
{
    using Clock = std::chrono::steady_clock;
    const auto end = Clock::now() + std::chrono::milliseconds (milliseconds);
    int refusals = 0;

    while (! bytes.empty())
    {
        if ((shouldStop != nullptr && shouldStop()) || Clock::now() >= end)
            return false;

        const auto ready = socket.waitUntilReady (false, waitMilliseconds);

        if (ready < 0)
            return false;

        if (ready == 0)
            continue;

        const auto written = writeSome (socket, bytes.substr (0, pieceBytes));

        if (written < 0)
        {
            // Ready, yet refused: the socket's buffer filled meanwhile, or the connection failed. The waits say it failed only
            // where the write didn't take the system's error for itself, so it ends after so many refusals too.
            if (++refusals > maxRefusals)
                return false;

            juce::Thread::sleep (1);
            continue;
        }

        refusals = 0;
        bytes.remove_prefix ((std::size_t) written);
    }

    return true;
}
} // namespace phazite
