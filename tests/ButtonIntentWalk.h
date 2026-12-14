// SPDX-License-Identifier: AGPL-3.0-or-later
// The walk of every button in a component, hidden ones included, for one that says neither what it is for (its
// intent, ui::ButtonIntent) nor that it is a tab or a choice's option (ui::ButtonRole): the looks draw a button's key by
// its intent (ui/theme/Materials.h), so a button without one would be drawn as nothing in particular.
// tests/ButtonIntentTests.cpp walks the window, each view and every device editor; each test of a card or a dialog
// walks its own. The walk is the window's own (ui::findButtonsWithoutIntent(), ui/theme/ButtonRole.h), which the
// gallery's smoke test walks its pages with too.
#pragma once

#include "TestHelpers.h"
#include "ui/theme/ButtonRole.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::test
{
// Checks (CHECK) that every button in the component declares an intent or a tab's role, naming each that doesn't.
inline void checkButtonIntents (juce::Component& c, const juce::String& where)
{
    juce::StringArray found;
    ui::findButtonsWithoutIntent (c, where, found);
    INFO ("Buttons that declare no intent (ui::setButtonIntent()):\n" << found.joinIntoString ("\n").toStdString());
    CHECK (found.isEmpty());
}
} // namespace phazite::test
