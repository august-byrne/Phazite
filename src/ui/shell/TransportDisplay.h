// SPDX-License-Identifier: AGPL-3.0-or-later
// The transport's display (TopBar.h): the tempo, the time signature, where the playhead is and its time are one
// display, not four fields of a form: one box from the tempo to the last readout shown, with a faint line between
// neighbours, the readouts on it without boxes of their own (DisplayPart, ui/theme/LookAndFeel.h), their digits at the
// title size (2026-12-12). Its parts and its box, which the transport bar makes and paints, and the gallery
// (src/gallery) too, which shows the display in each look as the bar draws it.
#pragma once

#include "ui/components/Controls.h"
#include "ui/theme/LookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <span>

namespace phazite::ui
{
// A readout of the display: a number field, dragged, scrolled or typed in, with no box of its own.
struct DisplayField : public NumberField,
                      public DisplayPart
{
    DisplayField (const juce::String& title, double minimum, double maximum, double stepToUse, double defaultValue);
};

// A button of the display (the time signature's): its text alone on the display's box.
struct DisplayButton : public juce::TextButton,
                       public DisplayPart
{
    using juce::TextButton::TextButton;
};

// The display's box under its readouts, as the transport bar paints it on itself (on): the box given (from the first
// readout to the last shown), a field of the display kind (ui/theme/Materials.h) in a number field's fill (the first
// readout's text box's) and edge, with a faint line between neighbours, inset from its top and bottom. Nothing for an
// empty box or no readouts.
void paintDisplay (juce::Graphics&, const juce::Component& on, juce::Rectangle<int> box, std::span<const juce::Component* const> readouts);
} // namespace phazite::ui
