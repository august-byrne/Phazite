// SPDX-License-Identifier: AGPL-3.0-or-later
// An arrow beside what it steps through, to the one before or the next (the FM synth's algorithm, the synth's oscillator's
// table): a quiet icon button (ui/theme/Icons.h) with Lucide's chevron, the hover wash under the pointer and the focus outline
// while it is drawn with the keyboard's focus (ui::isDrawnFocused()). Space clicks it, as Enter and a click do. Whether it
// takes the keyboard's focus is its user's (the FM's algorithm view takes the arrow keys itself, and leaves its arrows out).
// As tall as its row and StepButtonTint::width wide.
#pragma once

#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
class StepButton : public IconButton
{
public:
    enum class Direction
    {
        back,
        forward
    };

    // The title is what screen readers say ("Osc 1: next table"); the tooltip what a step does.
    StepButton (const juce::String& title, Direction, const juce::String& tooltip);

    bool keyPressed (const juce::KeyPress&) override;
};
} // namespace phazite::ui
