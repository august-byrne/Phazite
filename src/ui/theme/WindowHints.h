// SPDX-License-Identifier: AGPL-3.0-or-later
// What a window of Phazite's says of itself to a Linux desktop's window manager, as it is made.
#pragma once

namespace juce
{
class Component;
}

namespace phazite::ui
{
// Gives a window on the desktop Phazite's icon, which the taskbar and the window switcher show, and, where it has no title bar of
// the system's, says so in full: JUCE's word for it is too short for some window managers, which draw theirs above Phazite's. JUCE
// workaround W112 (docs/juce-workarounds.md). Called each time the window is made on the desktop, best before it shows. On Windows
// and macOS, which take the icon from the program, it does nothing.
void giveWindowHints (juce::Component& window);
} // namespace phazite::ui
