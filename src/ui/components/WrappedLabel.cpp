// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WrappedLabel.h"

#include <cmath>

namespace phazite::ui
{
const juce::TextLayout& WrappedLabel::layOutFor (int width) const
{
    const Parts parts { .text = getText().trim(), // a layout's height leaves out the empty lines it begins with
                        .font = getFont(),
                        .colour = findColour (juce::Label::textColourId),
                        .justification = getJustificationType(),
                        .width = juce::jmax (1, width - getBorderSize().getLeftAndRight()) };

    if (laidOut != parts)
    {
        juce::AttributedString text;
        text.append (parts.text, parts.font, parts.colour);
        text.setJustification (parts.justification);
        text.setWordWrap (juce::AttributedString::byChar); // which ends a line between two words all the same, wherever it can
        layout.createLayout (text, (float) parts.width);
        laidOut = parts;
    }

    return layout;
}

int WrappedLabel::getHeightFor (int width) const
{
    if (! getText().containsNonWhitespaceChars())
        return 0;

    const auto spare = juce::jmax (getFont().getHeight() / 4.0f, (float) getBorderSize().getTopAndBottom());
    return (int) std::ceil (layOutFor (width).getHeight() + spare);
}

void WrappedLabel::paint (juce::Graphics& g)
{
    layOutFor (getWidth()).draw (g, getBorderSize().subtractedFrom (getLocalBounds()).toFloat());
}
} // namespace phazite::ui
