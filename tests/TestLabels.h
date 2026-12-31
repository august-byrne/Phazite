// SPDX-License-Identifier: AGPL-3.0-or-later
// What a label shows of its text, for the tests of windows and cards that give a label the lines its text needs.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::test
{
// Whether a label shows all of its text: each letter of it within its bounds (give or take a pixel), and none left out for
// dots. It goes by the letters drawn, whether JUCE's label draws them or one of Phazite's that draws its text itself.
bool showsWhole (juce::Label&);
} // namespace phazite::test
