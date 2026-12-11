// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestHelpers.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/KeptText.h"
#include "ui/theme/LookAndFeel.h"

#include <vector>

namespace
{
// Every pixel of two images the same.
bool isSamePicture (const juce::Image& a, const juce::Image& b)
{
    if (a.getBounds() != b.getBounds())
        return false;

    for (int y = 0; y < a.getHeight(); ++y)
        for (int x = 0; x < a.getWidth(); ++x)
            if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                return false;

    return true;
}

// Text painted in black on a clear image, by JUCE's own renderer, the same on every system.
template <typename Paint>
juce::Image paintText (Paint&& paint)
{
    juce::Image image (juce::Image::ARGB, 240, 40, true, juce::SoftwareImageType());

    {
        juce::Graphics g (image);
        g.setColour (juce::Colours::black);
        paint (g);
    }

    return image;
}

bool hasInk (const juce::Image& image)
{
    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 0; x < image.getWidth(); ++x)
            if (image.getPixelAt (x, y).getAlpha() != 0)
                return true;

    return false;
}
} // namespace

TEST_CASE ("A kept text draws what Graphics::drawText() draws, in every area it is drawn in, and is as wide as it measures")
{
    using phazite::ui::KeptText;
    namespace TextSize = phazite::ui::TextSize;

    const std::vector<juce::Font> fonts { juce::Font (juce::FontOptions (TextSize::small)),
                                          juce::Font (juce::FontOptions (TextSize::small, juce::Font::bold)),
                                          phazite::ui::LookAndFeel::getNumberFont (TextSize::small) };

    // Chords' names and numerals, bars' numbers, clips' names: short and long, with signs and a script written from the right.
    const std::vector<juce::String> texts { "Am7",
                                            "Cmaj7/G",
                                            juce::String::fromUTF8 ("\xe2\x99\xad"
                                                                    "VII"),
                                            "vi",
                                            "128",
                                            "Bass line (take 2 of 3)",
                                            juce::String::fromUTF8 ("\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d") };

    const std::vector<juce::Justification> justifications { juce::Justification::centredLeft, juce::Justification::centred,
                                                            juce::Justification::centredRight };

    for (const auto& font : fonts)
    {
        for (const auto& text : texts)
        {
            CAPTURE (text);
            KeptText kept (font, text);
            CHECK (juce::exactlyEqual (kept.getWidth(), juce::GlyphArrangement::getStringWidth (font, text)));

            // Wide enough, as wide as it measures, and too narrow (cut, with an ellipsis or without), at whole pixels and parts of
            // one; drawn again in areas of other sizes and back, so that the kept layout is made again for each and kept.
            const auto width = kept.getWidth();

            for (const auto areaWidth : { 200.0f, std::ceil (width), width, width * 0.5f, 7.0f, std::ceil (width), 200.0f })
            {
                for (const auto justification : justifications)
                {
                    for (const auto ellipses : { true, false })
                    {
                        CAPTURE (areaWidth);
                        CAPTURE (justification.getFlags());
                        CAPTURE (ellipses);
                        const juce::Rectangle<float> area (3.25f, 2.5f, areaWidth, 30.0f);

                        const auto drawn = paintText (
                            [&] (juce::Graphics& g)
                            {
                                g.setFont (font);
                                g.drawText (text, area, justification, ellipses);
                            });

                        const auto keptDrawn = paintText ([&] (juce::Graphics& g) { kept.draw (g, area, justification, ellipses); });

                        // Drawn at all, where every system has the font's letters: not the signs and the script other fonts
                        // stand in for, which a system can lack.
                        if (areaWidth >= width && text.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ()/"))
                            CHECK (hasInk (drawn));

                        CHECK (isSamePicture (drawn, keptDrawn));
                    }
                }
            }

            // Its text changed: laid out and measured again.
            kept.setText (text + "x");
            CHECK (juce::exactlyEqual (kept.getWidth(), juce::GlyphArrangement::getStringWidth (font, text + "x")));
            const juce::Rectangle<float> area (0.0f, 0.0f, 200.0f, 30.0f);
            const auto drawn = paintText (
                [&] (juce::Graphics& g)
                {
                    g.setFont (font);
                    g.drawText (text + "x", area, juce::Justification::centredLeft, true);
                });
            CHECK (isSamePicture (drawn,
                                  paintText ([&] (juce::Graphics& g) { kept.draw (g, area, juce::Justification::centredLeft, true); })));
        }
    }
}

TEST_CASE ("A kept text with no text draws nothing, as drawText() draws nothing of an empty string")
{
    phazite::ui::KeptText kept (juce::Font (juce::FontOptions (phazite::ui::TextSize::small)), {});
    CHECK (juce::exactlyEqual (kept.getWidth(), 0.0f));
    CHECK_FALSE (hasInk (
        paintText ([&] (juce::Graphics& g)
                   { kept.draw (g, juce::Rectangle<float> (0.0f, 0.0f, 200.0f, 30.0f), juce::Justification::centredLeft, true); })));
}
