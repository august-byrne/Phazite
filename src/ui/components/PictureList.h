// SPDX-License-Identifier: AGPL-3.0-or-later
// A list to pick one of, each option with a picture of its sound beside its name (a wave, a filter's response, a fade's
// curve): in the list as it opens, and the option chosen's in the closed list, before its name where the list has the room
// for that name whole beside its picture (ui::getListWidthFor()), else alone, its name then in its tooltip, before what the
// list picks. Its name is placed again as another option is chosen, as that option's name decides. It is a juce::ComboBox,
// so that its keys, its focus, the wheel, its screen reader's name and value (the option's name) and what links it to a
// parameter (ChoiceAttachment) work as any list's do; the look draws its pictures (ui/theme/LookAndFeel.h, PicturedList), in
// its names' colour, their lines one weight, as an icon's, faint where the list is disabled or still.
#pragma once

#include "ui/theme/LookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

namespace phazite::ui
{
class PictureList : public juce::ComboBox,
                    public PicturedList
{
public:
    // Its options' pictures, by their places in its items (none: a list of names alone, as a juce::ComboBox is).
    explicit PictureList (OptionPicture pictures = nullptr);

    const OptionPicture& getOptionPictures() const override { return pictures; }

    // What it picks (its tooltip as set), after the option chosen's name where it shows that option's picture alone.
    juce::String getTooltip() override;

    // The width of a list (with pictures, or not) that shows the longest of these names whole, in body text
    // (ui::getListWidthFor()); a closed list with pictures shows its option's name beside its picture where that name fits so.
    static int getWidthFor (const std::vector<juce::String>& names, bool withPictures);

private:
    const OptionPicture pictures;
};
} // namespace phazite::ui
