// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceTint.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

namespace phazite::ui
{
void applyDeviceTint (juce::Component& editor, const DeviceHandle& device)
{
    const auto* info = device.getInfo();
    const auto* lookAndFeel = dynamic_cast<const LookAndFeel*> (&editor.getLookAndFeel());
    const auto theme = lookAndFeel != nullptr ? lookAndFeel->getTheme() : ThemeName::dark;

    if (info == nullptr)
        return;

    if (const auto colour = getFamilyColour (info->family, theme))
        editor.setColour (juce::Slider::rotarySliderFillColourId, *colour);
}

void applyPartTint (juce::Component& controls, juce::Colour colour)
{
    const auto& p = getPalette (controls);
    controls.setColour (juce::Slider::rotarySliderFillColourId, getTrackMarkInk (p, colour, p.surface));
    controls.repaint(); // JUCE repaints none of what takes a colour from it: a knob whose value stays kept the colour before
}

juce::Colour getDeviceTint (const juce::Component& component)
{
    for (auto* each = &component; each != nullptr; each = each->getParentComponent())
        if (each->isColourSpecified (juce::Slider::rotarySliderFillColourId))
            return each->findColour (juce::Slider::rotarySliderFillColourId);

    return getPalette (component).accent;
}
} // namespace phazite::ui
