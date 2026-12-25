// SPDX-License-Identifier: AGPL-3.0-or-later
// JUCE's message thread as the song's main thread (model/base/MainThread.h), for a program that runs the song's code in
// JUCE's message loop.
#pragma once

namespace phazite
{
// Once, as the program starts, before it makes a song. The song's jobs then wait in JUCE's own queue, in the order they and
// JUCE's messages are posted, until JUCE's message manager goes: from then on none runs, and no thread is the main thread.
void useJuceMainThread() noexcept;
} // namespace phazite
