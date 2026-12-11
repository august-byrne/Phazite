// SPDX-License-Identifier: AGPL-3.0-or-later
#include "KeptText.h"

#include <utility>

namespace phazite::ui
{
bool KeptText::Fit::isSameAs (const Fit& other) const noexcept
{
    // The sizes exactly: drawText()'s cache tells layouts apart by them so.
    return juce::exactlyEqual (width, other.width) && juce::exactlyEqual (height, other.height) && justification == other.justification
           && ellipses == other.ellipses;
}

KeptText::KeptText (juce::Font fontToUse, juce::String textToDraw)
    : font (std::move (fontToUse)),
      text (std::move (textToDraw))
{
}

void KeptText::setText (const juce::String& newText)
{
    if (newText == text)
        return;

    text = newText;
    width.reset();
    layout.reset();
}

float KeptText::getWidth()
{
    if (! width.has_value())
        width = juce::GlyphArrangement::getStringWidth (font, text);

    return *width;
}

void KeptText::draw (const juce::Graphics& g, juce::Rectangle<float> area, juce::Justification justification, bool useEllipsesIfTooBig)
{
    // What Graphics::drawText (const String&, Rectangle<float>, Justification, bool) does, step by step, but for the search for
    // its layout in the shared cache.
    if (text.isEmpty() || ! g.clipRegionIntersects (area.getSmallestIntegerContainer()))
        return;

    const Fit fit { area.getWidth(), area.getHeight(), justification.getFlags(), useEllipsesIfTooBig };

    if (! layout.has_value() || ! layout->fit.isSameAs (fit))
    {
        juce::GlyphArrangement laidOut;
        laidOut.addCurtailedLineOfText (font, text, 0.0f, 0.0f, fit.width, useEllipsesIfTooBig);
        laidOut.justifyGlyphs (0, laidOut.getNumGlyphs(), 0.0f, 0.0f, fit.width, fit.height, justification);

        // A copy, which keeps room for its own glyphs alone, not the 128 a new arrangement keeps room for.
        layout = Layout { fit, laidOut };
    }

    layout->glyphs.draw (g, juce::AffineTransform::translation (area.getX(), area.getY()));
}
} // namespace phazite::ui
