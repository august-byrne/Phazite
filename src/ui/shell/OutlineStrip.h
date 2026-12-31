// SPDX-License-Identifier: AGPL-3.0-or-later
// A song outline's sections drawn along the song (model/arrangement/Outlines.h), as the Genre Guide shows them: each as wide as
// it is long and filled as high as its energy, in the color it gets in a song, with its name and, under it, the bar it starts
// at. A click on one selects it. The list beside it says all of it in words, so screen readers pass the picture by.
#pragma once

#include "model/arrangement/Outlines.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace phazite::ui
{
class OutlineStrip : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    OutlineStrip();

    void setOutline (const Outline&); // one of getBuiltInOutlines(), which stay
    void setSelected (int section);   // -1 for none
    int getSelected() const noexcept { return selected; }

    // A section was clicked.
    std::function<void (int section)> onSelect;

    // A section's column: as wide as it is long, over the bars' numbers; and the part of it filled, as high as its energy.
    juce::Rectangle<int> getColumn (int section) const;
    juce::Rectangle<int> getFilled (int section) const;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    const Outline* outline = nullptr;
    int selected = -1;

    int getNumSections() const;
    int barToX (int bar) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OutlineStrip)
};
} // namespace phazite::ui
