// SPDX-License-Identifier: AGPL-3.0-or-later
// A second start of Phazite on Linux, as a project opened in the file manager makes while Phazite runs: it tells the Phazite
// that runs, over a socket in a folder of the user's own, and quits. JUCE tells it on the other systems, and says nothing on
// Linux: JUCE workaround W92 (docs/juce-workarounds.md). Message thread only.
#pragma once

#include <juce_core/juce_core.h>

#include <functional>

namespace phazite
{
class SecondStart
{
public:
    // The Phazite that runs: onStart is called with the command line of each second start, from the message loop, for as long
    // as this lives. One Phazite listens at a time (JUCE's lock lets one run), so what an earlier one left in the socket's
    // place goes.
    explicit SecondStart (std::function<void (const juce::String& commandLine)> onStart, const juce::File& socket = getDefaultSocket());
    ~SecondStart();

    // The second one: hands its command line to the Phazite that listens there, and waits for no answer. False if none does.
    static bool tell (const juce::String& commandLine, const juce::File& socket = getDefaultSocket());

    // In the folder the system keeps for the user's running programs, which only they can open and which goes as they log out;
    // or, where there is none, beside Phazite's settings.
    static juce::File getDefaultSocket();

private:
    const std::function<void (const juce::String&)> started;
    const juce::File place;
    int listener = -1; // none where the socket couldn't be made: a second start then only quits

    void takeStarts();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SecondStart)
};
} // namespace phazite
