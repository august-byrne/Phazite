// SPDX-License-Identifier: AGPL-3.0-or-later
// A dialog's keys go to what it shows.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
// For each dialog, once it is launched: what it shows has the keyboard whenever its window is given it, which on Linux may be
// only once the window manager has put it on the screen. So its content hears the keys, and Tab goes on from it to its controls,
// none of which a key presses before. A window that keeps the keyboard, as JUCE's does by itself, hears no key but Escape, and
// from it Tab leads nowhere.
inline void giveKeysToContent (juce::DialogWindow& dialog)
{
    auto* content = dialog.getContentComponent();
    content->setWantsKeyboardFocus (true);
    dialog.setWantsKeyboardFocus (false);

    if (dialog.hasKeyboardFocus (false))
        content->grabKeyboardFocus();
}
} // namespace phazite::ui
