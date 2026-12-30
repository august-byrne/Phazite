// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestLabels.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace phazite::test
{
namespace
{
    constexpr juce::juce_wchar ellipsis = 0x2026; // what JUCE ends a text with that it cuts short

    // A software renderer that draws no letters but counts them, those with something to see (a space has nothing), all of
    // them or those within an area. JUCE workaround T13 (docs/juce-workarounds.md).
    class LetterCounter final : public juce::LowLevelGraphicsSoftwareRenderer
    {
    public:
        LetterCounter (const juce::Image& image, std::optional<juce::Rectangle<float>> within)
            : juce::LowLevelGraphicsSoftwareRenderer (image),
              area (within)
        {
        }

        int letters = 0;
        int dots = 0; // how many of the letters are the dots of a text cut short

        void drawGlyphs (juce::Span<const uint16_t> glyphs, juce::Span<const juce::Point<float>> positions,
                         const juce::AffineTransform& transform) override
        {
            const auto& font = getFont();
            const auto typeface = font.getTypefacePtr();
            const auto dotsGlyph = typeface->getNominalGlyphForCodepoint (ellipsis);
            const auto height = font.getHeightInPoints();

            for (size_t i = 0; i < glyphs.size(); ++i)
            {
                const auto place = juce::AffineTransform::scale (height * font.getHorizontalScale(), height)
                                       .translated (positions[i])
                                       .followedBy (transform);
                const auto seen = typeface->getGlyphBounds (glyphs[i]).transformedBy (place);

                if (seen.isEmpty() || (area.has_value() && ! area->contains (seen)))
                    continue;

                ++letters;

                if (dotsGlyph == glyphs[i])
                    ++dots;
            }
        }

    private:
        const std::optional<juce::Rectangle<float>> area;
    };
} // namespace

bool showsWhole (juce::Label& label)
{
    const auto bounds = label.getLocalBounds();
    const juce::Image image (juce::Image::ARGB, std::max (1, bounds.getWidth()), std::max (1, bounds.getHeight()), true,
                             juce::SoftwareImageType());

    // The whole text, each paragraph of it on one line, however long.
    LetterCounter whole (image, {});
    juce::GlyphArrangement lines;
    lines.addJustifiedText (label.getFont(), label.getText(), 0.0f, 0.0f, 1.0e6f, juce::Justification::left);
    lines.draw (juce::Graphics (whole));

    LetterCounter shown (image, bounds.toFloat().expanded (1.0f));
    juce::Graphics g (shown);
    label.paintEntireComponent (g, true);

    // Not fewer: a pair of letters that the font draws as one is two where a line ends between them.
    return shown.letters >= whole.letters && shown.dots == whole.dots;
}
} // namespace phazite::test
