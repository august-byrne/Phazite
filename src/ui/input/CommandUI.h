// SPDX-License-Identifier: AGPL-3.0-or-later
// Menus and tooltips that show commands, with their shortcuts, and the color menu that tracks and sections
// share.
#pragma once

#include "CommandBridge.h"
#include "model/arrangement/TrackColours.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
// The text with the command's shortcuts after it (the first two), such as "Play or stop (Space)" or
// "Paint tool: ... (B or 3)".
juce::String withShortcut (const CommandBridge&, const juce::String& text, const juce::String& commandID);

// A key as a sentence names it, from JUCE's description of it: "Ctrl+Shift+R" for "ctrl + shift + R", "Space" for
// "spacebar".
juce::String formatKey (const juce::String& description);

// The command's first key, as formatKey() writes it, or nothing if it has none.
juce::String getKeyText (const CommandBridge&, const juce::String& commandID);

// The command's name as menus show it now, for a sentence that names it; nothing for an id that isn't registered.
juce::String getCommandName (const CommandBridge&, const juce::String& commandID);

// Adds commands to a menu, by id, with their shortcuts; ids that aren't registered are left out.
void addCommandItem (juce::PopupMenu&, CommandBridge&, const juce::String& id);
void addCommandItems (juce::PopupMenu&, CommandBridge&, std::initializer_list<const char*> ids);

// A menu of the track palette's colours (phazite::getTrackColours()), each drawn in the target's look's hue, with the current
// one ticked (none where it is nothing). Calls back with the key chosen, unless the menu is dismissed or the target has been
// deleted by then.
void showColourMenu (juce::Component& target, std::optional<TrackColourKey> current, std::function<void (TrackColourKey)> onChosen);
} // namespace phazite::ui
