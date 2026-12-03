// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceTint.h"
#include "ui/theme/LookAndFeel.h"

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

juce::Colour getDeviceTint (const juce::Component& component)
{
    for (auto* each = &component; each != nullptr; each = each->getParentComponent())
        if (each->isColourSpecified (juce::Slider::rotarySliderFillColourId))
            return each->findColour (juce::Slider::rotarySliderFillColourId);

    return getPalette (component).accent;
}
} // namespace phazite::ui
