// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Pages.h"

#include "Gallery.h"
#include "StandIns.h"

#include "model/engine/AudioFiles.h"
#include "model/modulation/ModulationValues.h"
#include "services/BrowserModel.h"
#include "ui/browser/FilterBar.h"
#include "ui/components/Controls.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/SectionHeader.h"
#include "ui/components/ToolRow.h"
#include "ui/components/ViewTitle.h"
#include "ui/playlist/TrackHeights.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/timeline/SmartTool.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <utility>

#include <PhaziteText/devices-delay.h>
#include <PhaziteText/model-transport.h>
#include <PhaziteText/player-transport.h>
#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/ui-playlist.h>
#include <PhaziteText/ui-shell.h>
#include <PhaziteText/ui-timeline.h>
#include <PhaziteText/ui-versions.h>

namespace phazite::gallery
{
namespace
{
    using ui::Palette;
    using ui::ThemeName;

    // The window's words for the controls it shows, from the strings table.
    namespace delayWords = ::phazite::text::devices::delay;
    namespace mixerWords = ::phazite::text::ui::mixer;
    namespace playlistWords = ::phazite::text::ui::playlist::playlist;
    namespace shellWords = ::phazite::text::ui::shell;
    namespace timelineWords = ::phazite::text::ui::timeline::timelineEditor;
    namespace transportWords = ::phazite::text::player::transport::commands::transport;
    namespace versionsWords = ::phazite::text::ui::versions::versionsView::buttons;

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
        { ui::Icon::expandAll, "expandAll" }, { ui::Icon::stepBack, "stepBack" }, { ui::Icon::stepForward, "stepForward" },
        { ui::Icon::smartTool, "smartTool" }, { ui::Icon::draw, "draw" },
        { ui::Icon::paint, "paint" }, { ui::Icon::slice, "slice" }, { ui::Icon::slip, "slip" }, { ui::Icon::mute, "mute" },
        { ui::Icon::erase, "erase" }, { ui::Icon::select, "select" }, { ui::Icon::zoom, "zoom" }, { ui::Icon::follow, "follow" },
        { ui::Icon::folder, "folder" }, { ui::Icon::openFolder, "openFolder" }, { ui::Icon::addFolder, "addFolder" },
        { ui::Icon::goesTo, "goesTo" }, { ui::Icon::returnTrack, "returnTrack" }, { ui::Icon::favorite, "favorite" },
        { ui::Icon::recent, "recent" },
        { ui::Icon::sound, "sound" }, { ui::Icon::midi, "midi" }, { ui::Icon::instrument, "instrument" },
        { ui::Icon::effect, "effect" }, { ui::Icon::preview, "preview" }, { ui::Icon::download, "download" },
        { ui::Icon::close, "close" }, { ui::Icon::frozen, "frozen" }, { ui::Icon::lowLatency, "lowLatency" }, { ui::Icon::power, "power" },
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
            // Buttons, each named by its kind and its intent: each declares what the window's buttons of its kind
            // declare (ui/theme/ButtonRole.h), which a look draws its key by (ui/theme/Materials.h), and every intent
            // shows on each face whose key it changes, with the words of the window's button its comment names, from
            // the strings table. Their states under the pointer and pressed set by hand (the pointer, moving over one,
            // takes it back). On, a button that switches something on is lit, and one chosen of a group filled or
            // glazed as its look draws it (ui::isDrawnAsSwitch()). An act never stays on: its row has no On.
            addButtonRow ({ .name = "Button: act", // the versions' Hear Its Bounce
                            .make = makeTextButton (versionsWords::hearBounce, ui::ButtonIntent::act),
                            .canBeOn = false });
            addButtonRow ({ .name = "Button: toggle", // the top bar's A/B
                            .make = makeTextButton (shellWords::topBar::controls::compare, ui::ButtonIntent::toggle) });
            addButtonRow ({ .name = "Button: open", // the devices view's Presets
                            .make = makeTextButton (mixerWords::devicesView::texts::presets, ui::ButtonIntent::open),
                            .canBeOn = false });
            // A strip's + Effect: a look draws an empty slot by the ground it is on. A strip that isn't in use hides it
            // (DeviceSlots::setAddShown()), never disables it.
            addButtonRow ({ .name = "Button on a mixer strip: add",
                            .make = makeTextButton (mixerWords::deviceSlots::addEffect, ui::ButtonIntent::add),
                            .canBeOn = false,
                            .canBeDisabled = false,
                            .ground = Ground::mixerStrip });
            // The Delay's Character.
            addButtonRow ({ .name = "Choice option, its chip (its group draws the frame): pick",
                            .make = []
                            {
                                std::unique_ptr<juce::Button> button = std::make_unique<juce::TextButton> (delayWords::characters::clean);
                                ui::setButtonRole (*button, ui::ButtonRole::choiceOption);
                                ui::setButtonIntent (*button, ui::ButtonIntent::pick); // as a device's choice declares
                                return button;
                            } });
            // The settings' Count-In, a tick box without words beside its row's.
            addButtonRow ({ .name = "Tick box: toggle",
                            .make = []
                            {
                                std::unique_ptr<juce::Button> button = std::make_unique<juce::ToggleButton>();
                                button->setTitle (transportWords::countIn::name);
                                ui::setButtonIntent (*button, ui::ButtonIntent::toggle);
                                return button;
                            } });
            addButtonRow ({ .name = "Radio, one of a list: pick", // Welcome's DAW you come from
                            .make = []
                            {
                                std::unique_ptr<juce::Button> button =
                                    std::make_unique<juce::ToggleButton> (shellWords::welcome::comingFrom::flStudio::name);
                                button->setRadioGroupId (2);
                                ui::setButtonIntent (*button, ui::ButtonIntent::pick);
                                return button;
                            } });
            addButtonRow ({ .name = "Icon button: act", // the top bar's Capture
                            .make = makeIconButton (transportWords::capture::name, ui::Icon::capture, ui::ButtonIntent::act),
                            .canBeOn = false });
            addButtonRow ({ .name = "Icon button: toggle", // the top bar's Loop
                            .make = makeIconButton (::phazite::text::model::transport::commands::transport::loop::name, ui::Icon::loop,
                                                    ui::ButtonIntent::toggle) });
            addButtonRow (
                { .name = "Icon button: open", // a device's Open in a window, on while its window shows
                  .make = makeIconButton (mixerWords::devicesView::texts::openInAWindow, ui::Icon::detach, ui::ButtonIntent::open) });
            addButtonRow ({ .name = "Icon button with words: add", // the playlist's Add track
                            .make =
                                []
                            {
                                auto button = makeIconButton (playlistWords::addTrack::title, ui::Icon::plus, ui::ButtonIntent::add)();
                                button->setButtonText (playlistWords::addTrack::label);
                                return button;
                            },
                            .canBeOn = false });
            addButtonRow ({ .name = "Quiet icon button, one of a group: pick", // an editor's tools
                            .make = makeIconButton (timelineWords::toolTitle (ui::getToolName (ui::Tool::draw)), ui::Icon::draw,
                                                    ui::ButtonIntent::pick, Face::quiet, 1) });
            addButtonRow (
                { .name = "Quiet icon button: toggle", // an editor's Snap
                  .make = makeIconButton (timelineWords::titles::snap, ui::Icon::magnet, ui::ButtonIntent::toggle, Face::quiet) });
            addButtonRow ({ .name = "Toolbar icon button: open", // the settings' filter
                            .make = makeIconButton (shellWords::settingsPanel::search::filter, ui::Icon::filter, ui::ButtonIntent::open,
                                                    Face::toolbar),
                            .canBeOn = false });
            addButtonRow ({ .name = "Power switch: toggle", // it declares its intent itself
                            .make = [] { return std::unique_ptr<juce::Button> (std::make_unique<ui::PowerSwitch>()); } });

            // Neither stays on as it shows: the versions' Save Version, accented while there is something to save, is
            // an act; an editor's Follow, asking to be turned back on, is off.
            {
                const auto row = addRow ("Icon button, accented: act", controlRowHeight);
                auto accented = makeIconButton (versionsWords::save, ui::Icon::check, ui::ButtonIntent::act)();
                dynamic_cast<ui::IconButton&> (*accented).setAccented (true);
                place (std::move (accented), row, restColumn);
            }

            {
                const auto row = addRow ("Quiet icon button, asking: toggle", controlRowHeight);
                auto attention =
                    makeIconButton (timelineWords::titles::followPlayback, ui::Icon::follow, ui::ButtonIntent::toggle, Face::quiet)();
                dynamic_cast<ui::IconButton&> (*attention).setAttention (true);
                place (std::move (attention), row, restColumn);
            }

            // What adds a track at the playlist's foot, as tall as a track, on the editor's surface: a slot
            // (AddTrackSlot, StandIns.h).
            addButtonRow ({ .name = "The playlist's Add track row: add",
                            .make = [] { return std::unique_ptr<juce::Button> (std::make_unique<AddTrackSlot>()); },
                            .canBeOn = false,
                            .canBeDisabled = false,
                            .ground = Ground::editorSurface,
                            .height = ui::TrackHeight::standard + ui::Space::s });

            // A track's lamps, on a track's header and on a mixer strip, each at the size the window gives it there
            // (TrackHeader and ChannelStrip's resized()): its switch for mute and solo in each state it shows, and its
            // arm switch (ArmLamp, MuteSoloLight: StandIns.h). A track's switches are hidden with their track, never
            // disabled.
            for (const auto ground : { Ground::trackHeader, Ground::mixerStrip })
            {
                const auto size = ui::TrackHeight::collapsed - 1; // as tall as a header's, whose key is a strip's too
                const juce::String where = ground == Ground::trackHeader ? "on a track's header" : "on a mixer strip";
                addButtonRow ({ .name = "Arm, " + where + " (on: armed): toggle",
                                .make = [ground] { return std::unique_ptr<juce::Button> (std::make_unique<ArmLamp> (ground)); },
                                .canBeDisabled = false,
                                .ground = ground,
                                .size = size });

                const std::pair<const char*, MuteSolo> lights[] {
                    { "Mute and solo, ", MuteSolo {} },
                    { "Mute and solo, soloed, ", MuteSolo { .soloed = true } },
                    { "Mute and solo, silent while others solo, ", MuteSolo { .silencedBySolo = true } },
                };

                for (const auto& light : lights)
                    addButtonRow ({ .name = light.first + where + " (on: muted): toggle",
                                    .make = [shown = light.second, ground]
                                    { return std::unique_ptr<juce::Button> (std::make_unique<MuteSoloLight> (shown, ground)); },
                                    .canBeDisabled = false,
                                    .ground = ground,
                                    .size = size });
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

            // A value strip, a dense table's cell: one going one way, plain, filled from its start; one going both ways, named,
            // filled from its middle.
            for (const auto bothWays : { false, true })
            {
                const auto row = addRow (bothWays ? "Value strip, both ways, named" : "Value strip, one way", controlRowHeight);

                for (const auto column : { restColumn, focusedColumn, onColumn, modulatedColumn, disabledColumn })
                {
                    auto strip = std::make_unique<ui::ValueStrip> (bothWays ? "Gain" : "Amount", bothWays ? 0.0 : 0.5);

                    if (bothWays)
                    {
                        strip->setRange (-12.0, 12.0);
                        strip->textFromValueFunction = [] (double value)
                        { return (value > 0.0 ? "+" : "") + juce::String (value, 1) + " dB"; };
                        strip->setValue (column == restColumn ? 0.0 : 4.5, juce::dontSendNotification);
                        strip->setCaption ("Gain");
                    }
                    else
                    {
                        strip->setRange (0.0, 1.0);
                        strip->textFromValueFunction = [] (double value) { return juce::String (juce::roundToInt (value * 100.0)) + "%"; };
                        strip->setValue (column == restColumn ? 0.5 : 0.8, juce::dontSendNotification);
                    }

                    if (column == modulatedColumn)
                        strip->setModulation (ModulationRange { 0.55f, 0.95f, 0.7f, true });

                    strip->setEnabled (column != disabledColumn);
                    strip->refreshValue();
                    place (std::move (strip), row, column);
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

                // A control on a ground fills its cell, as a strip's buttons and the Add track row fill theirs; an icon
                // button with words is as wide as the playlist's Add track, one without as tall as it is wide.
                if (dynamic_cast<ui::ValueStrip*> (cell.component) != nullptr)
                    area = area.withSizeKeepingCentre (area.getWidth(), ui::valueStripHeight);
                else if (dynamic_cast<ui::Knob*> (cell.component) != nullptr)
                    area = area.withSizeKeepingCentre (ui::knobSize, ui::knobSize).withX (area.getX());
                else if (dynamic_cast<ui::ValueMeter*> (cell.component) != nullptr)
                    area = area.withWidth (ui::Space::m);
                else if (dynamic_cast<ui::Fader*> (cell.component) != nullptr && row.height > controlRowHeight)
                    area = area.withWidth (ui::Space::xl);
                else if (auto* icon = dynamic_cast<ui::IconButton*> (cell.component); icon != nullptr && icon->getButtonText().isNotEmpty())
                    area = area.withWidth (ui::Space::xl * 4);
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
        static constexpr int groundRowHeight = controlRowHeight + ui::Space::s; // a ground shows round what is on it
        static constexpr int labelWidth = ui::Shell::leftPanelWidth;
        static constexpr int columnWidth = ui::Space::xl * 6;

        using MakeButton = std::function<std::unique_ptr<juce::Button>()>;

        // A row of a kind of button, in the states it has in the window.
        struct ButtonRow
        {
            juce::String name {};
            MakeButton make {};
            bool canBeOn = true;             // it stays on: a switch, an option chosen (an act never does)
            bool canBeDisabled = true;       // the window disables it
            std::optional<Ground> ground {}; // what it sits on in the window, where its look draws it by that
            int size = 0;                    // on a ground: its size, square (else across the ground)
            int height = 0;                  // the row's, where its kind's isn't
        };

        enum class Face
        {
            plain,
            quiet,
            toolbar
        };

        static MakeButton makeTextButton (const juce::String& text, ui::ButtonIntent intent)
        {
            return [text, intent]
            {
                std::unique_ptr<juce::Button> button = std::make_unique<juce::TextButton> (text);
                ui::setButtonIntent (*button, intent);
                return button;
            };
        }

        // An icon button, plain, quiet or in a toolbar's style, one of a radio group where it is given one.
        static MakeButton makeIconButton (const juce::String& title, ui::Icon icon, ui::ButtonIntent intent, Face face = Face::plain,
                                          int radioGroup = 0)
        {
            return [title, icon, intent, face, radioGroup]
            {
                auto button = std::make_unique<ui::IconButton> (title, icon);
                button->setQuiet (face == Face::quiet);
                button->setToolbarStyle (face == Face::toolbar);
                button->setRadioGroupId (radioGroup);
                ui::setButtonIntent (*button, intent);
                return std::unique_ptr<juce::Button> (std::move (button));
            };
        }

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
            // Drawn with the keyboard focus's outline, which JUCE gives one component at a time, in a window on screen
            // alone: the control, inside its ground where it is on one.
            if (column == focusedColumn)
            {
                if (auto* onGround = dynamic_cast<OnGround*> (component.get()))
                    ui::setShownFocused (onGround->getControl());
                else
                    ui::setShownFocused (*component);
            }

            addAndMakeVisible (*component);
            cells.push_back ({ component.get(), row, column });
            owned.push_back (std::move (component));
        }

        // A row of a kind of button: at rest, under the pointer, pressed, focused, on and disabled, each where it has
        // it.
        void addButtonRow (const ButtonRow& spec)
        {
            const auto row = addRow (spec.name, spec.height > 0           ? spec.height
                                                : spec.ground.has_value() ? groundRowHeight
                                                                          : controlRowHeight);

            for (const auto column : { restColumn, overColumn, downColumn, focusedColumn, onColumn, disabledColumn })
            {
                if ((column == onColumn && ! spec.canBeOn) || (column == disabledColumn && ! spec.canBeDisabled))
                    continue;

                auto button = spec.make();
                auto& placed = *button;

                if (column == onColumn)
                {
                    button->setClickingTogglesState (true);
                    button->setToggleState (true, juce::dontSendNotification);
                }

                button->setEnabled (column != disabledColumn);

                if (spec.ground.has_value())
                    place (std::make_unique<OnGround> (*spec.ground, std::move (button), spec.size), row, column);
                else
                    place (std::move (button), row, column);

                // Once it shows: a button made visible takes its state from the pointer
                // (juce::Button::visibilityChanged()).
                if (column == overColumn)
                    placed.setState (juce::Button::buttonOver);

                if (column == downColumn)
                    placed.setState (juce::Button::buttonDown);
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
    // Window pieces: the parts of the window the tests build without a project, and those that need one (the
    // transport's display, the status bar's switch) made of the window's own parts and painters by stand-ins
    // (StandIns.h): the window's materials each in a place, as the window draws them in the look shown.
    // What needs a song whole (the editors, the mixer, a device's editor) isn't here: making them means making a
    // project, its engine and its commands, which the app does and the gallery doesn't. A track's lamps and the Add
    // track row are on the Controls page.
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
            ui::setButtonIntent (menuButton, ui::ButtonIntent::open);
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

            ui::setButtonIntent (modalButton, ui::ButtonIntent::open);
            modalButton.onClick = [this]
            {
                if (auto* gallery = findParentComponentOfClass<Gallery>())
                    gallery->showModalCard();
            };

            // The browser's filters with Tempo and Key set; Loop's chip under the pointer and Key's focused by the
            // keyboard.
            BrowserFilters filters;
            filters.tempo = 120;
            filters.key = SoundKey { 9, SoundKey::Mode::minor };
            filterBar.show (filters, false);
            filterBar.getChip (ui::FilterBar::Filter::loops).setState (juce::Button::buttonOver);
            ui::setShownFocused (filterBar.getChip (ui::FilterBar::Filter::key));

            for (auto* piece :
                 std::initializer_list<juce::Component*> { &title, &groupHeader, &paneHeader, &gridButton, &tabs, &menuButton, &modalButton,
                                                           &filterBar, &statusStrip, &restingDisplay, &pointedDisplay, &plates })
                addAndMakeVisible (piece);
        }

        int getHeightFor (int) const override
        {
            return getTop (Piece::painted) - getHeadingHeight() + 8 * lineHeight + ui::Popup::tooltipMaximumWidth / 2 + margin;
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

            // In the browser, the filters are inset from the side panel's sides (Browser::resized()).
            const auto filters = getFiltersGround();
            filterBar.setBounds (filters.getX() + ui::SideBar::fieldLeft, filters.getY() + ui::Space::s, filtersWidth,
                                 filterBar.getHeightForWidth (filtersWidth));

            statusStrip.setBounds (margin, getTop (Piece::status), width, ui::Shell::statusBarHeight);

            const auto display = getTop (Piece::display);
            restingDisplay.setBounds (margin, display, DisplayStrip::getPreferredWidth(), DisplayStrip::getPreferredHeight());
            pointedDisplay.setBounds (restingDisplay.getBounds().translated (0, restingDisplay.getHeight() + ui::Space::s));
            plates.setBounds (margin, getTop (Piece::plates), width, Plates::getPreferredHeight());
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
            drawHeading (g, p, "The browser's filters: Tempo and Key set, Loop under the pointer, Key focused",
                         getTop (Piece::filters) - getHeadingHeight(), width);
            drawHeading (g, p, "The status bar's switch: off, under the pointer, focused, on, on under the pointer",
                         getTop (Piece::status) - getHeadingHeight(), width);
            drawHeading (g, p, "The transport's display: at rest; its time signature pointed at and its position focused",
                         getTop (Piece::display) - getHeadingHeight(), width);
            drawHeading (g, p, "Plates: the window's frame, panels' cards, a ground, a column and a modal card",
                         getTop (Piece::plates) - getHeadingHeight(), width);

            // The browser's ground, the side panel's (Browser::paint()).
            g.setColour (p.surface);
            g.fillRect (getFiltersGround());

            auto y = drawHeading (g, p, "A list's rows: at rest, under the pointer, selected, selected elsewhere",
                                  getTop (Piece::painted) - getHeadingHeight(), width);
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
            filters,
            status,
            display,
            plates,
            painted
        };

        // The filters as wide as the browser gives them in a side panel of its first width.
        static constexpr int filtersWidth = ui::Shell::leftPanelWidth - ui::SideBar::fieldLeft - ui::SideBar::fieldRight;

        ui::ViewTitle title { "Mixer" };
        ui::SectionHeader groupHeader { "Tracks", ui::SectionHeader::Style::group };
        ui::SectionHeader paneHeader { "Plug-ins", ui::SectionHeader::Style::pane };
        ui::RowMenuButton gridButton { "Grid" };
        juce::TabbedButtonBar tabs { juce::TabbedButtonBar::TabsAtTop };
        juce::TextButton menuButton { "Open a menu" };
        juce::TextButton modalButton { "Open the modal card" };
        ui::FilterBar filterBar;
        StatusStrip statusStrip;
        DisplayStrip restingDisplay { false }, pointedDisplay { true };
        Plates plates;

        // How tall each piece is, under its heading.
        int getPieceHeight (Piece piece) const
        {
            switch (piece)
            {
                case Piece::title:
                    return ui::Shell::titleBarHeight;
                case Piece::headers:
                    return groupHeader.getPreferredHeight() + paneHeader.getPreferredHeight();
                case Piece::tabs:
                    return ui::controlHeight + ui::Space::s;
                case Piece::filters:
                    return filterBar.getHeightForWidth (filtersWidth) + 2 * ui::Space::s;
                case Piece::status:
                    return ui::Shell::statusBarHeight;
                case Piece::display:
                    return 2 * DisplayStrip::getPreferredHeight() + ui::Space::s;
                case Piece::plates:
                    return Plates::getPreferredHeight();
                case Piece::rowButton:
                case Piece::menu:
                case Piece::painted:
                default:
                    return ui::controlHeight;
            }
        }

        // The top of a piece, under its heading.
        int getTop (Piece piece) const
        {
            auto top = getHeadingHeight();

            for (auto before = Piece::title; before != piece; before = (Piece) ((int) before + 1))
                top += getPieceHeight (before) + ui::Space::s + getHeadingHeight();

            return top;
        }

        juce::Rectangle<int> getFiltersGround() const
        {
            return { margin, getTop (Piece::filters), ui::Shell::leftPanelWidth, getPieceHeight (Piece::filters) };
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
