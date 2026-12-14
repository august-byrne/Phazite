// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TransportDisplay.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Materials.h"

namespace phazite::ui
{
DisplayField::DisplayField (const juce::String& title, double minimum, double maximum, double stepToUse, double defaultValue)
    : NumberField (title, minimum, maximum, stepToUse, defaultValue)
{
    // Its text box made again, now that it is a part of the display: NumberField's constructor made it before it was
    // one.
    sendLookAndFeelChange();
}

void paintDisplay (juce::Graphics& g, const juce::Component& on, juce::Rectangle<int> box, std::span<const juce::Component* const> readouts)
{
    if (box.isEmpty() || readouts.empty())
        return;

    const auto& p = getPalette (on);
    const auto look = getLook (on);
    const auto area = box.toFloat();
    drawField (g, look, p,
               { .kind = FieldKind::display,
                 .shape = MaterialShape::rounded (area, cornerRadius),
                 .bounds = on.getLocalBounds().toFloat(),
                 .fill = readouts.front()->findColour (juce::Slider::textBoxBackgroundColourId),
                 .edge = p.controlBorder });
    g.setColour (getDisplayInks (look, p).divider);

    for (size_t i = 1; i < readouts.size(); ++i)
    {
        const auto x = (readouts[i - 1]->getRight() + readouts[i]->getX()) / 2;
        g.fillRect (x, juce::roundToInt (area.getY()) + Shell::displayDividerInset, 1,
                    juce::roundToInt (area.getHeight()) - 2 * Shell::displayDividerInset);
    }
}
} // namespace phazite::ui
