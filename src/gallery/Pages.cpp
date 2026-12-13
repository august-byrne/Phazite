// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Pages.h"

#include "Gallery.h"

#include "model/modulation/ModulationValues.h"
#include "ui/components/Controls.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/SectionHeader.h"
#include "ui/components/ToolRow.h"
#include "ui/components/ViewTitle.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <utility>

namespace phazite::gallery
{
namespace
{
    using ui::Palette;
    using ui::ThemeName;

    const int margin = ui::Space::l;
    const int lineHeight = ui::ListRow::height;
    const int swatchWidth = ui::Space::xl * 3;

    ThemeName getThemeOf (const juce::Component& component)
    {
        if (const auto* look = dynamic_cast<const ui::LookAndFeel*> (&component.getLookAndFeel()))
            return look->getTheme();

        return ThemeName::dark;
    }

    // Inter at a size, in a weight: "Regular", "Medium" or "Bold" (which Phazite's look draws in Inter's SemiBold).
    juce::Font makeFont (float size, const char* weight = "Regular")
    {
        return juce::Font (juce::FontOptions (size).withStyle (weight));
    }

    // A section's heading, across the page at y: the y under it.
    int drawHeading (juce::Graphics& g, const Palette& p, const juce::String& text, int y, int width)
    {
        g.setColour (p.heading);
        g.setFont (makeFont (ui::TextSize::title, "Bold"));
        g.drawText (text, margin, y + ui::Space::m, width - 2 * margin, lineHeight, juce::Justification::centredLeft);
        return y + ui::Space::m + lineHeight + ui::Space::xs;
    }

    // A line of muted text across the page at y, wrapped: the y under it.
    int drawNote (juce::Graphics& g, const Palette& p, const juce::String& text, int y, int width)
    {
        g.setColour (p.textMuted);
        g.setFont (makeFont (ui::TextSize::small));
        g.drawFittedText (text, margin, y, width - 2 * margin, lineHeight * 2, juce::Justification::topLeft, 2, 1.0f);
        return y + lineHeight * 2;
    }

    int getHeadingHeight()
    {
        return ui::Space::m + lineHeight + ui::Space::xs;
    }

    // A colour in a rounded box, over a check that shows how much of what is behind a translucent one shows through.
    void drawSwatch (juce::Graphics& g, const Palette& p, juce::Rectangle<float> area, juce::Colour colour)
    {
        juce::Path shape;
        shape.addRoundedRectangle (area, ui::cornerRadius);
        {
            const juce::Graphics::ScopedSaveState saved (g);
            g.reduceClipRegion (shape);
            g.fillCheckerBoard (area, (float) ui::Space::s, (float) ui::Space::s, p.background, p.surfaceRaised);
            g.setColour (colour);
            g.fillRect (area);
        }

        g.setColour (p.controlBorder);
        g.strokePath (shape, juce::PathStrokeType (1.0f));
    }

    // A colour as a designer writes it: #rrggbb, and how opaque where it isn't.
    juce::String describeColour (juce::Colour colour)
    {
        auto text = "#" + colour.toDisplayString (false).toLowerCase();

        if (colour.getAlpha() < 255)
            text << " at " << juce::roundToInt (colour.getFloatAlpha() * 100.0f) << " %";

        return text;
    }

    //==============================================================================
    // Colours: each theme's palette, the device families', the changes' and the track colours' hues, with what each is for, and the
    // contrast each pair DesignTokenTests.cpp checks has in the theme shown.
    struct ContrastPair
    {
        juce::String what;
        juce::Colour ink, ground;
        double least;
    };

    // The pairs tests/DesignTokenTests.cpp checks ("Every theme meets WCAG 2.2's contrast for text and controls"): change
    // both together.
    std::vector<ContrastPair> getContrastPairs (const Palette& p, ThemeName theme)
    {
        std::vector<ContrastPair> pairs {
            { "text on background", p.text, p.background, 4.5 },
            { "text on surface", p.text, p.surface, 4.5 },
            { "text on surfaceRaised", p.text, p.surfaceRaised, 4.5 },
            { "textMuted on background", p.textMuted, p.background, 4.5 },
            { "textMuted on surface", p.textMuted, p.surface, 4.5 },
            { "textMuted on surfaceRaised", p.textMuted, p.surfaceRaised, 4.5 },
            { "textOnAccent on accent", p.textOnAccent, p.accent, 4.5 },
            { "heading on background", p.heading, p.background, 4.5 },
            { "text on settingsField", p.text, p.settingsField, 4.5 },
            { "text on settingsDropdown", p.text, p.settingsDropdown, 4.5 },
            { "checkboxTick on checkbox", p.checkboxTick, p.checkbox, 3.0 },
            { "checkboxBorder on background", p.checkboxBorder, p.background, 3.0 },
            { "accent on surface", p.accent, p.surface, 3.0 },
            { "warning on surface", p.warning, p.surface, 3.0 },
            { "danger on surface", p.danger, p.surface, 3.0 },
            { "loop on surfaceRaised", p.loop, p.surfaceRaised, 3.0 },
            { "modulation on surface", p.modulation, p.surface, 3.0 },
            { "modulation on background", p.modulation, p.background, 3.0 },
            { "text on a button asking for attention", p.text, p.surfaceRaised.interpolatedWith (p.warning, ui::attentionTint), 4.5 },
            { "boost on background", p.boost, p.background, 3.0 },
            { "playing on surface", p.playing, p.surface, 3.0 },
            { "soloed on surface", p.soloed, p.surface, 3.0 },
            { "playing on background", p.playing, p.background, 3.0 },
            { "soloed on background", p.soloed, p.background, 3.0 },
        };

        for (const auto& token : ui::changeTokens)
            pairs.push_back (
                { "change." + juce::String (token.name) + " on surface", ui::getChangeColour (token.kind, theme), p.surface, 4.5 });

        for (const auto& token : ui::familyTokens)
        {
            if (const auto colour = ui::getFamilyColour (token.family, theme))
            {
                pairs.push_back ({ "family." + juce::String (token.name) + " on surface", *colour, p.surface, 3.0 });
                pairs.push_back ({ "family." + juce::String (token.name) + " on background", *colour, p.background, 3.0 });
            }
        }

        return pairs;
    }

    class ColoursPage final : public Page
    {
    public:
        int getHeightFor (int) const override
        {
            const auto pairs = getContrastPairs (ui::getPalette (ThemeName::dark), ThemeName::dark).size();
            const auto rows = std::size (ui::paletteTokens) + std::size (ui::familyTokens) + 1 + std::size (ui::changeTokens)
                              + std::size (ui::trackTokens) + fixedColours.size();
            return 6 * getHeadingHeight() + 4 * lineHeight + (int) rows * rowHeight + (int) pairs * contrastRowHeight + margin;
        }

        void paint (juce::Graphics& g) override
        {
            const auto& p = ui::getPalette (*this);
            const auto theme = getThemeOf (*this);
            const auto width = getWidth();
            g.fillAll (p.background);

            auto y = drawHeading (g, p, "Palette", 0, width);

            for (const auto& token : ui::paletteTokens)
                y = drawColourRow (g, p, juce::String ("palette.") + token.name, p.*(token.role), token.description, y);

            y = drawHeading (g, p, "Device families", y, width);

            for (const auto& token : ui::familyTokens)
                y = drawColourRow (g, p, juce::String ("family.") + token.name,
                                   ui::getFamilyColour (token.family, theme).value_or (p.accent), token.description, y);

            y = drawColourRow (g, p, "instrument", p.accent, "An instrument has no family colour of its own: it takes the accent", y);
            y = drawHeading (g, p, "Changes", y, width);

            for (const auto& token : ui::changeTokens)
                y = drawColourRow (g, p, juce::String ("change.") + token.name, ui::getChangeColour (token.kind, theme), token.description,
                                   y);

            y = drawHeading (g, p, "Track colours", y, width);

            for (const auto& token : ui::trackTokens)
                y = drawColourRow (g, p, juce::String ("track.") + token.name, ui::getTrackHue (token.key, theme), token.description, y);

            y = drawHeading (g, p, "Colours no theme changes", y, width);
            y = drawNote (g, p, "In base.tokens.json: compiled in, so a change shows after a build.", y, width);

            for (const auto& colour : fixedColours)
                y = drawColourRow (g, p, colour.name, colour.colour, colour.description, y);

            y = drawHeading (g, p, "Contrast", y, width);
            y = drawNote (g, p,
                          "WCAG 2.2's contrast between each pair the tests check (tests/DesignTokenTests.cpp): 4.5:1 for text, 3:1 "
                          "for the parts of controls. A theme file that falls short shows here at once, and fails the build's tests.",
                          y, width);

            for (const auto& pair : getContrastPairs (p, theme))
                y = drawContrastRow (g, p, pair, y);
        }

    private:
        struct FixedColour
        {
            juce::String name, description;
            juce::Colour colour;
        };

        // The colour tokens of base.tokens.json, the same in every theme.
        static std::vector<FixedColour> getFixedColours()
        {
            std::vector<FixedColour> colours;
            const auto visit = [&colours] (const ui::TokenFacts& facts, auto value)
            {
                if (juce::String (facts.type) == "color")
                    colours.push_back ({ facts.name, facts.description, juce::Colour ((juce::uint32) value) });
            };

            ui::forEachDesignToken (visit);
            return colours;
        }

        const std::vector<FixedColour> fixedColours = getFixedColours();
        static constexpr int rowHeight = ui::ListRow::height * 2;
        static constexpr int contrastRowHeight = ui::ListRow::height + ui::Space::xs;

        int drawColourRow (juce::Graphics& g, const Palette& p, const juce::String& name, juce::Colour colour,
                           const juce::String& description, int y) const
        {
            auto row = juce::Rectangle<int> (margin, y, getWidth() - 2 * margin, rowHeight).reduced (0, ui::Space::xs);
            drawSwatch (g, p, row.removeFromLeft (swatchWidth).toFloat(), colour);
            row.removeFromLeft (ui::Space::m);

            auto top = row.removeFromTop (row.getHeight() / 2);
            g.setColour (p.text);
            g.setFont (makeFont (ui::TextSize::body, "Medium"));
            g.drawText (name, top.removeFromLeft (top.getWidth() / 2), juce::Justification::centredLeft);
            g.setColour (p.textMuted);
            g.setFont (ui::LookAndFeel::getNumberFont (ui::TextSize::body));
            g.drawText (describeColour (colour), top, juce::Justification::centredLeft);

            g.setFont (makeFont (ui::TextSize::small));
            g.drawText (description, row, juce::Justification::centredLeft, true);
            return y + rowHeight;
        }

        int drawContrastRow (juce::Graphics& g, const Palette& p, const ContrastPair& pair, int y) const
        {
            auto row = juce::Rectangle<int> (margin, y, getWidth() - 2 * margin, contrastRowHeight).reduced (0, ui::Space::xs / 2);
            const auto sample = row.removeFromLeft (swatchWidth).toFloat();
            g.setColour (pair.ground);
            g.fillRoundedRectangle (sample, ui::cornerRadius);
            g.setColour (pair.ink);
            g.setFont (makeFont (ui::TextSize::body, "Medium"));
            g.drawText ("Aa", sample, juce::Justification::centred);
            row.removeFromLeft (ui::Space::m);

            const auto ratio = ui::getContrastRatio (pair.ink, pair.ground);
            const auto meets = ratio >= pair.least;
            g.setColour (p.text);
            g.setFont (makeFont (ui::TextSize::body));
            g.drawText (pair.what, row.removeFromLeft (row.getWidth() / 2), juce::Justification::centredLeft, true);
            g.setFont (ui::LookAndFeel::getNumberFont (ui::TextSize::body));
            g.drawText (juce::String (ratio, 2) + ":1", row.removeFromLeft (ui::Space::xl * 3), juce::Justification::centredLeft);
            g.setColour (meets ? p.textMuted : p.danger);
            g.setFont (makeFont (ui::TextSize::body, meets ? "Regular" : "Bold"));
            g.drawText ((meets ? "meets " : "below ") + juce::String (pair.least, 1) + ":1", row, juce::Justification::centredLeft);
            return y + contrastRowHeight;
        }
    };

    //==============================================================================
    // Type: each text size, in each of Inter's weights Phazite draws in and in the numbers' font.
    struct TextSizeToken
    {
        juce::String name, description;
        float size;
    };

    std::vector<TextSizeToken> getTextSizes()
    {
        std::vector<TextSizeToken> sizes;
        const auto visit = [&sizes] (const ui::TokenFacts& facts, auto value)
        {
            const juce::String name (facts.name);

            if (name.startsWith ("TextSize::") || name.endsWith ("textSize"))
                sizes.push_back ({ name, facts.description, (float) value });
        };

        ui::forEachDesignToken (visit);
        return sizes;
    }

    class TypePage final : public Page
    {
    public:
        int getHeightFor (int) const override
        {
            auto height = getHeadingHeight() + 2 * lineHeight + margin;

            for (const auto& token : sizes)
                height += getSizeHeight (token.size);

            return height;
        }

        void paint (juce::Graphics& g) override
        {
            const auto& p = ui::getPalette (*this);
            const auto width = getWidth();
            g.fillAll (p.background);

            auto y = drawHeading (g, p, "Type", 0, width);
            y = drawNote (g, p,
                          "Inter, in the sizes the design tokens give (TextSize, and the key caps'), each in the weights Phazite "
                          "draws text in and in the numbers' font, whose digits are all as wide.",
                          y, width);

            for (const auto& token : sizes)
            {
                g.setColour (p.textMuted);
                g.setFont (makeFont (ui::TextSize::small));
                g.drawText (token.name + "  " + juce::String (token.size) + " px  " + token.description, margin, y + ui::Space::s,
                            width - 2 * margin, lineHeight, juce::Justification::centredLeft, true);
                y += ui::Space::s + lineHeight;

                const auto sampleHeight = getSampleHeight (token.size);
                const std::pair<const char*, juce::Font> fonts[] {
                    { "Regular", makeFont (token.size) },
                    { "Medium", makeFont (token.size, "Medium") },
                    { "SemiBold", makeFont (token.size, "Bold") },
                    { "Numbers", ui::LookAndFeel::getNumberFont (token.size) },
                };

                for (const auto& [weight, font] : fonts)
                {
                    const auto isNumbers = juce::String (weight) == "Numbers";
                    g.setColour (p.text);
                    g.setFont (font);
                    g.drawText (juce::String (weight) + ": " + (isNumbers ? "120.00 BPM  1:01:000  -6.0 dB" : sample), margin, y,
                                width - 2 * margin, sampleHeight, juce::Justification::centredLeft, true);
                    y += sampleHeight;
                }
            }
        }

    private:
        const std::vector<TextSizeToken> sizes = getTextSizes();
        static constexpr const char* sample = "The quick brown fox jumps over the lazy dog";

        static int getSampleHeight (float size) { return (int) std::ceil (size * 1.5f); }

        static int getSizeHeight (float size) { return ui::Space::s + lineHeight + 4 * getSampleHeight (size); }
    };

    //==============================================================================
    // Sizes: every size in pixels base.tokens.json gives, drawn to scale: the spacings, the corners, the heights of rows and
    // bars, the lines' weights, and the rest.
    enum class SizeKind
    {
        spacing,
        corner,
        height,
        line,
        other
    };

    struct SizeToken
    {
        juce::String name, description;
        double size;
        SizeKind kind;
    };

    SizeKind getKindOf (const juce::String& name)
    {
        if (name.startsWith ("Space::"))
            return SizeKind::spacing;

        if (name.containsIgnoreCase ("corner") || name.containsIgnoreCase ("radius"))
            return SizeKind::corner;

        if (name.endsWith ("height") || name.endsWith ("Height"))
            return SizeKind::height;

        if (name.containsIgnoreCase ("weight") || name.containsIgnoreCase ("thickness") || name.containsIgnoreCase ("outline")
            || name.containsIgnoreCase ("stroke") || name.endsWithIgnoreCase ("line") || name.endsWith ("lineWidth")
            || name.endsWith ("LineWidth") || name.endsWith ("curveWidth"))
            return SizeKind::line;

        return SizeKind::other;
    }

    std::vector<SizeToken> getSizes()
    {
        std::vector<SizeToken> sizes;
        const auto visit = [&sizes] (const ui::TokenFacts& facts, auto value)
        {
            if (juce::String (facts.unit) == "px")
                sizes.push_back ({ facts.name, facts.description, (double) value, getKindOf (facts.name) });
        };

        ui::forEachDesignToken (visit);
        ui::forEachComputedToken (visit);
        return sizes;
    }

    class SizesPage final : public Page
    {
    public:
        int getHeightFor (int) const override
        {
            auto height = margin + 2 * lineHeight;

            for (const auto& section : sections)
            {
                height += getHeadingHeight();

                for (const auto& token : sizes)
                    if (token.kind == section.kind)
                        height += getRowHeight (token);
            }

            return height;
        }

        void paint (juce::Graphics& g) override
        {
            const auto& p = ui::getPalette (*this);
            const auto width = getWidth();
            g.fillAll (p.background);

            auto y = drawNote (g, p,
                               "Sizes are compiled in: change resources/design/base.tokens.json and build again to see them here. "
                               "Each is drawn at the gallery's scale.",
                               ui::Space::s, width);

            for (const auto& section : sections)
            {
                y = drawHeading (g, p, section.title, y, width);

                for (const auto& token : sizes)
                    if (token.kind == section.kind)
                        y = drawRow (g, p, token, y);
            }
        }

    private:
        struct Section
        {
            SizeKind kind;
            const char* title;
        };

        static constexpr Section sections[] {
            { SizeKind::spacing, "Spacing" },     { SizeKind::corner, "Corners" },         { SizeKind::height, "Heights of rows and bars" },
            { SizeKind::line, "Lines' weights" }, { SizeKind::other, "Every other size" },
        };

        const std::vector<SizeToken> sizes = getSizes();

        static int getRowHeight (const SizeToken& token)
        {
            if (token.kind == SizeKind::height)
                return std::max (lineHeight, (int) std::ceil (token.size) + ui::Space::s);

            return lineHeight;
        }

        int drawRow (juce::Graphics& g, const Palette& p, const SizeToken& token, int y) const
        {
            auto row = juce::Rectangle<int> (margin, y, getWidth() - 2 * margin, getRowHeight (token));
            auto text = row.removeFromLeft (row.getWidth() * 2 / 5);
            g.setColour (p.text);
            g.setFont (makeFont (ui::TextSize::body));
            g.drawText (token.name, text.removeFromTop (lineHeight), juce::Justification::centredLeft, true);
            g.setColour (p.textMuted);
            g.setFont (ui::LookAndFeel::getNumberFont (ui::TextSize::body));
            g.drawText (juce::String (token.size) + " px", row.removeFromLeft (ui::Space::xl * 3).removeFromTop (lineHeight),
                        juce::Justification::centredLeft);

            auto drawing = row.toFloat();
            const auto size = (float) token.size;
            const auto middle = (float) y + (float) lineHeight / 2.0f;

            switch (token.kind)
            {
                case SizeKind::corner:
                {
                    const auto box =
                        juce::Rectangle<float> (drawing.getX(), (float) y + 1.0f, (float) swatchWidth, (float) lineHeight - 2.0f);
                    g.setColour (p.surfaceRaised);
                    g.fillRoundedRectangle (box, size);
                    g.setColour (p.controlBorder);
                    g.drawRoundedRectangle (box.reduced (0.5f), size, 1.0f);
                    break;
                }
                case SizeKind::height:
                {
                    const auto box = juce::Rectangle<float> (drawing.getX(), (float) y + (float) ui::Space::xs, (float) swatchWidth, size);
                    g.setColour (p.selected);
                    g.fillRect (box);
                    g.setColour (p.controlBorder);
                    g.drawRect (box, 1.0f);
                    break;
                }
                case SizeKind::line:
                    g.setColour (p.text);
                    g.fillRect (juce::Rectangle<float> (drawing.getX(), middle - size / 2.0f, (float) swatchWidth, size));
                    break;
                case SizeKind::spacing:
                case SizeKind::other:
                default:
                {
                    const auto bar = juce::Rectangle<float> (drawing.getX(), middle - (float) ui::Space::xs / 2.0f,
                                                             std::min (size, drawing.getWidth()), (float) ui::Space::xs);
                    g.setColour (size > drawing.getWidth() ? p.warning : p.accent);
                    g.fillRect (bar);
                    break;
                }
            }

            return y + getRowHeight (token);
        }
    };

    //==============================================================================
    // Icons: every one of ui::Icon's, at each size the design tokens draw icons at.
    struct NamedIcon
    {
        ui::Icon icon;
        const char* name;
    };

    // clang-format off
    constexpr NamedIcon namedIcons[] {
        { ui::Icon::play, "play" }, { ui::Icon::stop, "stop" }, { ui::Icon::record, "record" }, { ui::Icon::capture, "capture" },
        { ui::Icon::keyboard, "keyboard" }, { ui::Icon::search, "search" }, { ui::Icon::detach, "detach" }, { ui::Icon::plus, "plus" },
        { ui::Icon::magnet, "magnet" }, { ui::Icon::loop, "loop" }, { ui::Icon::metronome, "metronome" },
        { ui::Icon::expanded, "expanded" }, { ui::Icon::folded, "folded" }, { ui::Icon::collapseAll, "collapseAll" },
        { ui::Icon::expandAll, "expandAll" }, { ui::Icon::smartTool, "smartTool" }, { ui::Icon::draw, "draw" },
        { ui::Icon::paint, "paint" }, { ui::Icon::slice, "slice" }, { ui::Icon::slip, "slip" }, { ui::Icon::mute, "mute" },
        { ui::Icon::erase, "erase" }, { ui::Icon::select, "select" }, { ui::Icon::zoom, "zoom" }, { ui::Icon::follow, "follow" },
        { ui::Icon::folder, "folder" }, { ui::Icon::openFolder, "openFolder" }, { ui::Icon::addFolder, "addFolder" },
        { ui::Icon::returnTrack, "returnTrack" }, { ui::Icon::favorite, "favorite" }, { ui::Icon::recent, "recent" },
        { ui::Icon::sound, "sound" }, { ui::Icon::midi, "midi" }, { ui::Icon::instrument, "instrument" },
        { ui::Icon::effect, "effect" }, { ui::Icon::preview, "preview" }, { ui::Icon::download, "download" },
        { ui::Icon::close, "close" }, { ui::Icon::frozen, "frozen" }, { ui::Icon::lowLatency, "lowLatency" },
        { ui::Icon::alias, "alias" }, { ui::Icon::normalize, "normalize" }, { ui::Icon::reverse, "reverse" },
        { ui::Icon::ghost, "ghost" }, { ui::Icon::volume, "volume" }, { ui::Icon::maximizePanel, "maximizePanel" },
        { ui::Icon::restorePanels, "restorePanels" },
        { ui::Icon::library, "library" }, { ui::Icon::project, "project" }, { ui::Icon::history, "history" },
        { ui::Icon::settings, "settings" }, { ui::Icon::reload, "reload" }, { ui::Icon::check, "check" }, { ui::Icon::branch, "branch" },
        { ui::Icon::moreActions, "moreActions" }, { ui::Icon::song, "song" }, { ui::Icon::menu, "menu" },
        { ui::Icon::undo, "undo" }, { ui::Icon::redo, "redo" }, { ui::Icon::layout, "layout" },
        { ui::Icon::minimiseWindow, "minimiseWindow" }, { ui::Icon::maximiseWindow, "maximiseWindow" },
        { ui::Icon::restoreWindow, "restoreWindow" }, { ui::Icon::info, "info" }, { ui::Icon::error, "error" },
        { ui::Icon::clearSearch, "clearSearch" }, { ui::Icon::filter, "filter" },
    };
    // clang-format on

    static_assert (std::size (namedIcons) == (size_t) ui::Icon::filter + 1, "every icon has its name here");

    struct IconSize
    {
        const char* token;
        float size;
    };

    const IconSize iconSizes[] {
        { "FilterChipTint::iconSize", (float) ui::FilterChipTint::iconSize },
        { "ClipLabelTint::iconSize", (float) ui::ClipLabelTint::iconSize },
        { "Shell::statusIconSize", (float) ui::Shell::statusIconSize },
        { "ModalTint::iconSize", (float) ui::ModalTint::iconSize },
        { "Shell::activityIconSize", (float) ui::Shell::activityIconSize },
    };

    class IconsPage final : public Page
    {
    public:
        IconsPage()
        {
            for (const auto& named : namedIcons)
                icons.push_back (std::make_unique<ui::TintedIcon> (named.icon));
        }

        int getHeightFor (int) const override
        {
            return getHeadingHeight() + 3 * lineHeight + (int) std::size (namedIcons) * rowHeight + margin;
        }

        void paint (juce::Graphics& g) override
        {
            const auto& p = ui::getPalette (*this);
            const auto width = getWidth();
            g.fillAll (p.background);

            auto y = drawHeading (g, p, "Icons", 0, width);
            y = drawNote (g, p,
                          "Lucide's icons (resources/icons/lucide), drawn by their design frame with lines iconLineWeight thick at "
                          "every size: at the sizes the design tokens draw icons at, named in the columns.",
                          y, width);

            g.setColour (p.textMuted);
            g.setFont (makeFont (ui::TextSize::badge));

            for (size_t column = 0; column < std::size (iconSizes); ++column)
                g.drawText (iconSizes[column].token, getColumn ((int) column, y), juce::Justification::centredLeft, true);

            y += lineHeight;

            for (size_t i = 0; i < std::size (namedIcons); ++i)
            {
                g.setColour (p.text);
                g.setFont (makeFont (ui::TextSize::body));
                g.drawText (namedIcons[i].name, margin, y, nameWidth, rowHeight, juce::Justification::centredLeft);

                for (size_t column = 0; column < std::size (iconSizes); ++column)
                {
                    const auto size = iconSizes[column].size;
                    const auto cell = getColumn ((int) column, y).toFloat();
                    icons[i]->draw (g, juce::Rectangle<float> (cell.getX(), cell.getCentreY() - size / 2.0f, size, size), p.text);
                }

                y += rowHeight;
            }
        }

    private:
        static constexpr int rowHeight = ui::Shell::activityIconSize + ui::Space::s;
        static constexpr int nameWidth = ui::Shell::leftPanelWidth / 2 + ui::Space::xl;
        static constexpr int columnWidth = ui::Space::xl * 6;
        std::vector<std::unique_ptr<ui::TintedIcon>> icons;

        static juce::Rectangle<int> getColumn (int column, int y)
        {
            return { margin + nameWidth + column * columnWidth, y, columnWidth - ui::Space::s, rowHeight };
        }
    };

    //==============================================================================
    // Controls: every base control (ui/components/Controls.h, and JUCE's buttons, lists and tick boxes in Phazite's look)
    // in its states, live.
    class ControlsPage final : public Page
    {
    public:
        ControlsPage()
        {
            // Buttons: their states under the pointer and pressed set by hand (the pointer, moving over one, takes it back).
            // On, a button that switches something on is washed in blue in its edge, and one chosen of a group filled in the
            // accent (ui::isDrawnAsSwitch()).
            addButtonRow ("Button", [] { return std::make_unique<juce::TextButton> ("Bounce"); }, true);
            addButtonRow (
                "Button, one of a group",
                []
                {
                    auto button = std::make_unique<juce::TextButton> ("Draw");
                    button->setRadioGroupId (1);
                    return button;
                },
                true);
            addButtonRow ("Tick box", [] { return std::make_unique<juce::ToggleButton> ("Loop"); }, true);
            addButtonRow (
                "Radio, one of a list",
                []
                {
                    auto button = std::make_unique<juce::ToggleButton> ("FL Studio");
                    button->setRadioGroupId (2);
                    return button;
                },
                true);
            addButtonRow (
                "Choice option, its chip (its group draws the frame)",
                []
                {
                    auto button = std::make_unique<juce::TextButton> ("Clean");
                    ui::setButtonRole (*button, ui::ButtonRole::choiceOption);
                    return button;
                },
                true);
            addButtonRow ("Icon button", [] { return std::make_unique<ui::IconButton> ("Snap", ui::Icon::magnet); }, true);
            addButtonRow (
                "Quiet icon button",
                []
                {
                    auto button = std::make_unique<ui::IconButton> ("Expand", ui::Icon::expanded);
                    button->setQuiet (true);
                    return button;
                },
                false);
            addButtonRow (
                "Toolbar icon button",
                []
                {
                    auto button = std::make_unique<ui::IconButton> ("Filter", ui::Icon::filter);
                    button->setToolbarStyle (true);
                    return button;
                },
                false);
            addButtonRow ("Power switch", [] { return std::make_unique<ui::PowerSwitch> ("LFO on"); }, true);

            {
                const auto row = addRow ("Icon button, accented or asking", controlRowHeight);
                auto accented = std::make_unique<ui::IconButton> ("Save Version", ui::Icon::check);
                accented->setAccented (true);
                place (std::move (accented), row, onColumn);
                auto attention = std::make_unique<ui::IconButton> ("Follow", ui::Icon::follow);
                attention->setAttention (true);
                place (std::move (attention), row, restColumn);
            }

            {
                const auto row = addRow ("List to pick from", controlRowHeight);

                for (const auto column : { restColumn, focusedColumn, disabledColumn })
                {
                    auto list = std::make_unique<juce::ComboBox> ("Shape");
                    list->setTitle ("Shape");
                    list->addItemList ({ "Sine", "Triangle", "Saw", "Square" }, 1);
                    list->setSelectedId (1, juce::dontSendNotification);
                    list->setEnabled (column != disabledColumn);
                    place (std::move (list), row, column);
                }
            }

            {
                const auto row = addRow ("Number field", controlRowHeight);

                for (const auto column : { restColumn, focusedColumn, onColumn, disabledColumn })
                {
                    auto field = std::make_unique<ui::NumberField> ("Tempo", 20.0, 999.0, 1.0, 120.0);
                    field->textFromValueFunction = [] (double value) { return juce::String (value, 2) + " BPM"; };
                    field->setValue (column == onColumn ? 140.5 : 120.0, juce::dontSendNotification);
                    field->setEnabled (column != disabledColumn);
                    field->updateText();
                    place (std::move (field), row, column);
                }
            }

            {
                const auto row = addRow ("Knob", ui::knobSize + ui::Space::s);

                for (const auto column : { restColumn, focusedColumn, onColumn, modulatedColumn, disabledColumn })
                {
                    auto knob = std::make_unique<ui::Knob> ("Cutoff", 0.5);
                    knob->setRange (0.0, 1.0);
                    knob->setValue (column == restColumn ? 0.5 : 0.8, juce::dontSendNotification);

                    if (column == modulatedColumn)
                        knob->setModulation (ModulationRange { 0.55f, 0.95f, 0.7f, true });

                    knob->setEnabled (column != disabledColumn);
                    place (std::move (knob), row, column);
                }
            }

            {
                const auto row = addRow ("Fader", controlRowHeight);

                for (const auto column : { restColumn, focusedColumn, onColumn, disabledColumn })
                {
                    auto fader = std::make_unique<ui::Fader> (ui::Fader::Direction::horizontal, "Pan", 0.5);
                    fader->setRange (0.0, 1.0);
                    fader->setValue (column == onColumn ? 0.8 : 0.5, juce::dontSendNotification);
                    fader->setEnabled (column != disabledColumn);
                    place (std::move (fader), row, column);
                }
            }

            {
                const auto row = addRow ("Volume fader, with its scale", ui::knobSize * 3);

                for (const auto column : { restColumn, focusedColumn, onColumn, disabledColumn })
                {
                    auto fader = std::make_unique<ui::Fader> (ui::Fader::Direction::vertical, "Volume", 0.75);
                    fader->setRange (0.0, 1.0);
                    fader->setValue (column == onColumn ? 0.9 : 0.75, juce::dontSendNotification);
                    fader->setEnabled (column != disabledColumn);
                    auto scale = std::make_unique<ui::FaderScale> (*fader);
                    scales.push_back ({ fader.get(), scale.get() });
                    place (std::move (fader), row, column);
                    addAndMakeVisible (*scale);
                    owned.push_back (std::move (scale));
                }
            }

            {
                const auto row = addRow ("Meter, a level and a reduction", ui::knobSize);
                auto level = std::make_unique<ui::ValueMeter> ("Level", -60.0f, 6.0f, ui::ValueMeter::Fill::fromBottom);
                level->update (-12.0f);
                place (std::move (level), row, onColumn);
                auto reduction = std::make_unique<ui::ValueMeter> ("Reduction", 0.0f, 24.0f, ui::ValueMeter::Fill::fromTop);
                reduction->update (6.0f);
                place (std::move (reduction), row, modulatedColumn);
                auto silent = std::make_unique<ui::ValueMeter> ("Level", -60.0f, 6.0f, ui::ValueMeter::Fill::fromBottom);
                silent->reset();
                place (std::move (silent), row, restColumn);
            }

            {
                const auto row = addRow ("Search field", controlRowHeight);

                for (const auto column : { restColumn, focusedColumn, onColumn, disabledColumn })
                {
                    auto field = std::make_unique<ui::SearchField>();
                    field->setTitle ("Search");
                    // In the theme shown: the gallery sets the page's colours again as it shows it (ui::refreshTheme()),
                    // which gives the empty field's text the theme's muted colour then, and at each switch.
                    field->setTextToShowWhenEmpty ("Search devices", ui::getPalette (*field).textMuted);

                    if (column == onColumn)
                        field->setText ("reverb", false);

                    field->setEnabled (column != disabledColumn);
                    place (std::move (field), row, column);
                }
            }
        }

        int getHeightFor (int) const override
        {
            auto height = getHeadingHeight() + 3 * lineHeight + margin;

            for (const auto& row : rows)
                height += row.height;

            return height;
        }

        int getMinimumWidth() const override { return 2 * margin + labelWidth + numColumns * columnWidth; }

        void paint (juce::Graphics& g) override
        {
            const auto& p = ui::getPalette (*this);
            const auto width = getWidth();
            g.fillAll (p.background);
            auto y = drawHeading (g, p, "Controls", 0, width);
            y = drawNote (g, p,
                          "The base controls, live: drag, click and type in them. Tab moves the keyboard focus from one to the next, "
                          "and the one that has it shows its outline, as those focused by the keyboard show it always.",
                          y, width);

            g.setColour (p.textMuted);
            g.setFont (makeFont (ui::TextSize::small));

            for (int column = 0; column < numColumns; ++column)
                g.drawText (columnNames[column], getCell (column, y, lineHeight), juce::Justification::centredLeft, true);

            y += lineHeight;

            for (const auto& row : rows)
            {
                g.setColour (p.text);
                g.setFont (makeFont (ui::TextSize::body));
                g.drawFittedText (row.name, margin, y, labelWidth - ui::Space::s, row.height, juce::Justification::centredLeft, 2, 1.0f);
                y += row.height;
            }
        }

        void resized() override
        {
            const auto top = getHeadingHeight() + 3 * lineHeight;

            for (const auto& cell : cells)
            {
                const auto& row = rows[(size_t) cell.row];
                auto area = getCell (cell.column, top + row.top, row.height).reduced (0, ui::Space::xs);

                if (auto* scale = findScaleOf (cell.component))
                    scale->setBounds (area.removeFromLeft (ui::FaderScaleTint::width + ui::Space::xl));

                if (dynamic_cast<ui::Knob*> (cell.component) != nullptr)
                    area = area.withSizeKeepingCentre (ui::knobSize, ui::knobSize).withX (area.getX());
                else if (dynamic_cast<ui::ValueMeter*> (cell.component) != nullptr)
                    area = area.withWidth (ui::Space::m);
                else if (dynamic_cast<ui::Fader*> (cell.component) != nullptr && row.height > controlRowHeight)
                    area = area.withWidth (ui::Space::xl);
                else if (dynamic_cast<juce::Button*> (cell.component) != nullptr
                         && dynamic_cast<juce::TextButton*> (cell.component) == nullptr
                         && dynamic_cast<juce::ToggleButton*> (cell.component) == nullptr)
                    area = area.withWidth (ui::controlHeight);

                cell.component->setBounds (area);
            }
        }

    private:
        static constexpr int numColumns = 7;
        static constexpr int restColumn = 0, overColumn = 1, downColumn = 2, focusedColumn = 3, onColumn = 4, modulatedColumn = 5,
                             disabledColumn = 6;
        static constexpr const char* columnNames[numColumns] {
            "At rest", "Under the pointer", "Pressed", "Focused by the keyboard", "On, or with a value", "Modulated, or a reduction",
            "Disabled"
        };
        static constexpr int controlRowHeight = ui::controlHeight + ui::Space::s;
        static constexpr int labelWidth = ui::Shell::leftPanelWidth;
        static constexpr int columnWidth = ui::Space::xl * 6;

        struct Row
        {
            juce::String name;
            int top, height;
        };

        struct Cell
        {
            juce::Component* component;
            int row, column;
        };

        std::vector<Row> rows;
        std::vector<Cell> cells;
        std::vector<std::unique_ptr<juce::Component>> owned;
        std::vector<std::pair<juce::Component*, ui::FaderScale*>> scales;

        int addRow (const juce::String& name, int height)
        {
            const auto top = rows.empty() ? 0 : rows.back().top + rows.back().height;
            rows.push_back ({ name, top, height });
            return (int) rows.size() - 1;
        }

        void place (std::unique_ptr<juce::Component> component, int row, int column)
        {
            // Drawn with the keyboard focus's outline, which JUCE gives one component at a time, in a window on screen alone.
            if (column == focusedColumn)
                ui::setShownFocused (*component);

            addAndMakeVisible (*component);
            cells.push_back ({ component.get(), row, column });
            owned.push_back (std::move (component));
        }

        // A row of a kind of button: at rest, under the pointer, pressed, on (where it can be) and disabled.
        template <typename Make>
        void addButtonRow (const juce::String& name, Make make, bool canBeOn)
        {
            const auto row = addRow (name, controlRowHeight);

            for (const auto column : { restColumn, overColumn, downColumn, focusedColumn, onColumn, disabledColumn })
            {
                if (column == onColumn && ! canBeOn)
                    continue;

                std::unique_ptr<juce::Button> button = make();

                if (column == onColumn)
                {
                    button->setClickingTogglesState (true);
                    button->setToggleState (true, juce::dontSendNotification);
                }

                if (column == overColumn)
                    button->setState (juce::Button::buttonOver);

                if (column == downColumn)
                    button->setState (juce::Button::buttonDown);

                button->setEnabled (column != disabledColumn);
                place (std::move (button), row, column);
            }
        }

        ui::FaderScale* findScaleOf (const juce::Component* fader) const
        {
            for (const auto& [scaled, scale] : scales)
                if (scaled == fader)
                    return scale;

            return nullptr;
        }

        static juce::Rectangle<int> getCell (int column, int y, int height)
        {
            return { margin + labelWidth + column * columnWidth, y, columnWidth - ui::Space::m, height };
        }
    };

    //==============================================================================
    // Window pieces: the parts of the window the tests build without a project. What needs a song (a track's header, the
    // mixer's strips, the editors, the browser, a device's editor) or the app's commands (the title bar, the transport) isn't
    // here: making them means making a project, its engine and its commands, which the app does and the gallery doesn't.
    class PiecesPage final : public Page
    {
    public:
        PiecesPage()
        {
            groupHeader.set ("Tracks", "3 shown", 3);
            paneHeader.set ("Plug-ins", {}, 12);
            gridButton.setText ("1/4 beat", "auto");
            tabs.setTitle ("Views");
            tabs.addTab ("Mixer", {}, -1);
            tabs.addTab ("Piano Roll", {}, -1);
            tabs.addTab ("Audio Clip", {}, -1);
            tabs.setCurrentTabIndex (0, false);
            menuButton.onClick = [this]
            {
                juce::PopupMenu menu;
                menu.addSectionHeader ("Edit");
                menu.addItem (1, "Undo", true, false);
                menu.addItem (2, "Redo", false, false);
                menu.addSeparator();
                menu.addItem (3, "Snap to the Grid", true, true);
                juce::PopupMenu more;
                more.addItem (4, "Quantize");
                menu.addSubMenu ("More", more);
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton));
            };

            modalButton.onClick = [this]
            {
                if (auto* gallery = findParentComponentOfClass<Gallery>())
                    gallery->showModalCard();
            };

            for (auto* piece : std::initializer_list<juce::Component*> { &title, &groupHeader, &paneHeader, &gridButton, &tabs, &menuButton,
                                                                         &modalButton })
                addAndMakeVisible (piece);
        }

        int getHeightFor (int) const override
        {
            return getTop (Piece::painted) + 8 * lineHeight + ui::Popup::tooltipMaximumWidth / 2 + margin;
        }

        void resized() override
        {
            const auto width = std::min (getWidth() - 2 * margin, ui::Shell::leftPanelWidth * 2);
            title.setBounds (margin, getTop (Piece::title), width, ui::Shell::titleBarHeight);
            groupHeader.setBounds (margin, getTop (Piece::headers), width, groupHeader.getPreferredHeight());
            paneHeader.setBounds (margin, groupHeader.getBottom(), width, paneHeader.getPreferredHeight());
            gridButton.setBounds (margin, getTop (Piece::rowButton), gridButton.getIdealWidth(), ui::controlHeight);
            tabs.setBounds (margin, getTop (Piece::tabs), width, ui::controlHeight + ui::Space::s);
            menuButton.setBounds (margin, getTop (Piece::menu), ui::Space::xl * 6, ui::controlHeight);
            modalButton.setBounds (menuButton.getRight() + ui::Space::s, getTop (Piece::menu), ui::Space::xl * 7, ui::controlHeight);
        }

        void paint (juce::Graphics& g) override
        {
            const auto& p = ui::getPalette (*this);
            const auto width = getWidth();
            g.fillAll (p.background);

            drawHeading (g, p, "A view's title", getTop (Piece::title) - getHeadingHeight(), width);
            drawHeading (g, p, "Sections' headers: a group's and a pane's", getTop (Piece::headers) - getHeadingHeight(), width);
            drawHeading (g, p, "A row's menu button", getTop (Piece::rowButton) - getHeadingHeight(), width);
            drawHeading (g, p, "Tabs", getTop (Piece::tabs) - getHeadingHeight(), width);
            drawHeading (g, p, "A menu and the modal card (click to open them)", getTop (Piece::menu) - getHeadingHeight(), width);

            auto y = drawHeading (g, p, "A list's rows: at rest, under the pointer, selected, selected elsewhere", getTop (Piece::painted),
                                  width);
            const auto rowWidth = (float) std::min (getWidth() - 2 * margin, ui::Shell::leftPanelWidth);
            const std::pair<bool, bool> states[] { { false, false }, { false, true }, { true, false }, { true, false } };

            for (size_t i = 0; i < std::size (states); ++i)
            {
                const auto row = juce::Rectangle<float> ((float) margin, (float) y, rowWidth, (float) lineHeight);
                const auto ink = ui::drawListRow (g, *this, row, states[i].first, states[i].second, i != 3);
                g.setColour (ink);
                g.setFont (makeFont (ui::TextSize::body));
                g.drawText ("Drums", row.reduced ((float) ui::Space::s, 0.0f), juce::Justification::centredLeft);
                y += lineHeight;
            }

            y = drawHeading (g, p, "Key caps", y, width);
            ui::drawKeyCaps (g, p, "ctrl + shift + P",
                             juce::Rectangle<float> ((float) margin, (float) y, (float) ui::Shell::leftPanelWidth, (float) lineHeight),
                             p.text);
            y += lineHeight;

            y = drawHeading (g, p, "A tooltip", y, width);

            if (auto* look = dynamic_cast<ui::LookAndFeel*> (&getLookAndFeel()))
            {
                const juce::String tip ("Loop: plays the range between the loop's ends again and again");
                const auto bounds = look->getTooltipBounds (tip, {}, { 0, 0, ui::Popup::tooltipMaximumWidth * 2, getHeight() });
                look->paintTooltip (g, tip, bounds.toFloat().withPosition ((float) margin, (float) y), false);
            }
        }

    private:
        enum class Piece
        {
            title,
            headers,
            rowButton,
            tabs,
            menu,
            painted
        };

        ui::ViewTitle title { "Mixer" };
        ui::SectionHeader groupHeader { "Tracks", ui::SectionHeader::Style::group };
        ui::SectionHeader paneHeader { "Plug-ins", ui::SectionHeader::Style::pane };
        ui::RowMenuButton gridButton { "Grid" };
        juce::TabbedButtonBar tabs { juce::TabbedButtonBar::TabsAtTop };
        juce::TextButton menuButton { "Open a menu" };
        juce::TextButton modalButton { "Open the modal card" };

        static int getTop (Piece piece)
        {
            const auto slot = getHeadingHeight() + ui::Shell::titleBarHeight + ui::Space::s;
            return getHeadingHeight() + slot * (piece == Piece::painted ? 5 : (int) piece) + (piece > Piece::headers ? lineHeight : 0);
        }
    };

    template <typename PageType>
    std::unique_ptr<Page> makePage()
    {
        return std::make_unique<PageType>();
    }
} // namespace

const std::vector<PageMaker>& getPages()
{
    static const std::vector<PageMaker> pages {
        { "Colours", &makePage<ColoursPage> }, { "Type", &makePage<TypePage> },         { "Sizes", &makePage<SizesPage> },
        { "Icons", &makePage<IconsPage> },     { "Controls", &makePage<ControlsPage> }, { "Window pieces", &makePage<PiecesPage> },
    };

    return pages;
}
} // namespace phazite::gallery
