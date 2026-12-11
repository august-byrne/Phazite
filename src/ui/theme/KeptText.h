// SPDX-License-Identifier: AGPL-3.0-or-later
// A line of text a view draws again at every frame (a chord's name on the chord lane, a bar's number on the ruler, a clip's
// name), laid out once rather than at each paint. Graphics::drawText() finds its layout in a cache that every drawText() in
// the program shares, by its font, text and area's size, at a search through it at each call, and lays the text out again
// where it isn't there; GlyphArrangement::getStringWidth() lays it out anew at each call. A kept text keeps its layout for the
// size it was drawn at last and its width, and draws exactly what drawText() draws: the same layout, made the same way, drawn
// at the same place. JUCE workaround W73 (docs/juce-workarounds.md).
#pragma once

#include <juce_graphics/juce_graphics.h>

#include <optional>

namespace phazite::ui
{
class KeptText
{
public:
    KeptText (juce::Font, juce::String);

    // The text it draws: laid out again only when it changes.
    void setText (const juce::String&);
    const juce::String& getText() const noexcept { return text; }

    // Its width as GlyphArrangement::getStringWidth() measures it, measured once.
    float getWidth();

    // As g.drawText (getText(), area, justification, useEllipsesIfTooBig) draws it with the kept font, in g's colour: laid out
    // again only where the area's size, the justification or the ellipses differ from the last draw's.
    void draw (const juce::Graphics&, juce::Rectangle<float> area, juce::Justification, bool useEllipsesIfTooBig);
    void draw (const juce::Graphics& g, juce::Rectangle<int> area, juce::Justification justification, bool useEllipsesIfTooBig)
    {
        draw (g, area.toFloat(), justification, useEllipsesIfTooBig);
    }

private:
    // What a layout was made for.
    struct Fit
    {
        float width = 0.0f, height = 0.0f;
        int justification = 0;
        bool ellipses = false;

        bool isSameAs (const Fit&) const noexcept;
    };

    // The text laid out at the last draw, as drawText() lays it out, and what for.
    struct Layout
    {
        Fit fit;
        juce::GlyphArrangement glyphs;
    };

    juce::Font font;
    juce::String text;
    std::optional<float> width;   // measured at the first ask
    std::optional<Layout> layout; // none until it is drawn: a text kept and never drawn holds no glyphs
};
} // namespace phazite::ui
