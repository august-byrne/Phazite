// SPDX-License-Identifier: AGPL-3.0-or-later
// The window a plug-in's helper shows inside one of this process's windows (a plug-in's editor, in its socket:
// app/SandboxedEditor.h), as the system tells of it: found, looked at, and a key pressed in it. Through Windows' own calls, and
// on Linux through an X display of its own, which knows nothing of JUCE's. A test that opens one needs a screen: CI's Linux
// has a virtual one (xvfb-run, .github/workflows/ci.yml); where there is none, the test isn't run (isScreenMissing()).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::test
{
// Has X's errors ignored for the rest of the run, as JUCE has them in an app and not in the tests: X answers a call about a
// window that has gone, or about a test window, which has none of X's behind it, with one, and would end the program for it.
// Nothing on other systems. JUCE workaround T15 (docs/juce-workarounds.md).
void ignoreXErrors();

// Makes the names of a window's states in the X server, where they aren't there yet: a Linux desktop's window manager has, before
// any program starts, and a virtual screen has none. JUCE looks them up once, as its window system begins, so this comes before
// anything of its windows: without them it says of no window that it is maximized. Nothing on other systems. JUCE workaround T20
// (docs/juce-workarounds.md).
void makeWindowStateNames();

// Whether a window can show on this machine: everywhere but on a Linux without an X server.
bool hasScreen();

// For a test case that needs one, which returns where this is true: said there, as the case isn't run.
bool isScreenMissing();

// A window of the system's, by its native handle, as JUCE gives its peers'.
using SystemWindow = void*;

// The window another process has inside this one, at any depth; none while there is none.
SystemWindow findHelperWindow (const juce::Component& windowOnDesktop);

SystemWindow getWindowAround (SystemWindow);   // the window it is in
bool isWindowThere (SystemWindow);             // not destroyed
bool isWindowSeen (SystemWindow);              // shown, as every window it is in is
juce::Point<int> getWindowSize (SystemWindow); // in pixels; 0 by 0 for one that isn't there
void pressSpaceIn (SystemWindow);              // the space bar's press, as it comes to the window with the keyboard's focus
} // namespace phazite::test
