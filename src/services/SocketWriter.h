// SPDX-License-Identifier: AGPL-3.0-or-later
// Writing to a socket of JUCE's: all of some bytes, a piece at a time as the other side takes them, in waits short enough to
// be told to stop (writeToSocket()). Where the other side has gone the write fails: juce::StreamingSocket::write() would end
// the whole program there on Linux and macOS, whose systems send it a signal for that.
#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <string_view>

namespace phazite
{
// On the one thread that uses the socket. False where shouldStop() said so, the other side didn't take them all within the
// time, or the connection failed.
bool writeToSocket (juce::StreamingSocket&, std::string_view bytes, int milliseconds, const std::function<bool()>& shouldStop = {});
} // namespace phazite
