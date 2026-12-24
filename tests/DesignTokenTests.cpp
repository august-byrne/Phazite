// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestHelpers.h"
#include "model/arrangement/internal/Tracks.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <type_traits>

using namespace phazite::ui;

namespace
{
// A colour in CIE 1976 L*a*b*, from sRGB (D65).
std::array<double, 3> toLab (juce::Colour colour)
{
    const auto linear = [] (juce::uint8 value)
    {
        const auto v = value / 255.0;
        return v <= 0.04045 ? v / 12.92 : std::pow ((v + 0.055) / 1.055, 2.4);
    };
    const auto r = linear (colour.getRed()), g = linear (colour.getGreen()), b = linear (colour.getBlue());
    const auto f = [] (double t) { return t > 216.0 / 24389.0 ? std::cbrt (t) : (24389.0 / 27.0 * t + 16.0) / 116.0; };
    const auto x = f ((0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047);
    const auto y = f (0.2126 * r + 0.7152 * g + 0.0722 * b);
    const auto z = f ((0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883);
    return { 116.0 * y - 16.0, 500.0 * (x - y), 200.0 * (y - z) };
}

// How far apart two colours look (ΔE*ab): about 2.3 is the least an eye tells apart side by side.
double getColourDistance (juce::Colour a, juce::Colour b)
{
    const auto labA = toLab (a), labB = toLab (b);
    return std::hypot (labA[0] - labB[0], labA[1] - labB[1], labA[2] - labB[2]);
}

// Whether two colours are the same but for a step of rounding in each channel, as a blend drawn is.
bool isAbout (juce::Colour a, juce::Colour b)
{
    return std::abs (a.getRed() - b.getRed()) <= 2 && std::abs (a.getGreen() - b.getGreen()) <= 2
           && std::abs (a.getBlue() - b.getBlue()) <= 2;
}
} // namespace

TEST_CASE ("The contrast ratio matches WCAG's reference values")
{
    CHECK (getContrastRatio (juce::Colours::black, juce::Colours::white) == doctest::Approx (21.0));
    CHECK (getContrastRatio (juce::Colours::white, juce::Colours::white) == doctest::Approx (1.0));
    CHECK (getContrastRatio (juce::Colour (0xff767676), juce::Colours::white) == doctest::Approx (4.54).epsilon (0.01));
}

TEST_CASE ("Every theme meets WCAG 2.2's contrast for text and controls")
{
    for (auto theme : everyTheme)
    {
        CAPTURE ((int) theme);
        const auto p = getPalette (theme);

        // Text, on everything it is drawn on: 4.5:1.
        for (const auto& background : { p.background, p.surface, p.surfaceRaised })
        {
            CHECK (getContrastRatio (p.text, background) >= 4.5);
            CHECK (getContrastRatio (p.textMuted, background) >= 4.5);
        }

        CHECK (getContrastRatio (p.textOnAccent, p.accent) >= 4.5);

        // The settings' names and groups' titles, on the editor's background they show on; the text of their fields and lists to
        // pick from; their tick boxes' ticks and edges, parts of controls. (The modified line, VS Code's amber at 40 %, is a mark
        // beside a row whose menu also says it is modified, not text or a control's part.)
        CHECK (getContrastRatio (p.heading, p.background) >= 4.5);
        CHECK (getContrastRatio (p.text, p.settingsField) >= 4.5);
        CHECK (getContrastRatio (p.text, p.settingsDropdown) >= 4.5);
        CHECK (getContrastRatio (p.checkboxTick, p.checkbox) >= 3.0);
        CHECK (getContrastRatio (p.checkboxBorder, p.background) >= 3.0);

        // The accent marks selection and focus on panels: 3:1, like other parts of controls.
        CHECK (getContrastRatio (p.accent, p.surface) >= 3.0);
        CHECK (getContrastRatio (p.warning, p.surface) >= 3.0);
        CHECK (getContrastRatio (p.danger, p.surface) >= 3.0);

        // The loop, in the rulers.
        CHECK (getContrastRatio (p.loop, p.surfaceRaised) >= 3.0);

        // Modulation, around knobs on panels: a part of a control.
        CHECK (getContrastRatio (p.modulation, p.surface) >= 3.0);
        CHECK (getContrastRatio (p.modulation, p.background) >= 3.0);

        // Text on a button that needs attention.
        CHECK (getContrastRatio (p.text, p.surfaceRaised.interpolatedWith (p.warning, attentionTint)) >= 4.5);

        // A level brought up, in devices' graphs (on the background behind them).
        CHECK (getContrastRatio (p.boost, p.background) >= 3.0);

        // A track's switch, lit or soloed, on panels: a part of a control. (Its edge, in the background colour, keeps it apart
        // from a tinted header.)
        CHECK (getContrastRatio (p.playing, p.surface) >= 3.0);
        CHECK (getContrastRatio (p.soloed, p.surface) >= 3.0);
        CHECK (getContrastRatio (p.playing, p.background) >= 3.0);
        CHECK (getContrastRatio (p.soloed, p.background) >= 3.0);

        // A switch that is on (isDrawnAsSwitch()): its text and icon on its wash, and under the pointer, where it is on any of
        // the window's surfaces; its edge, a part of a control.
        for (const auto& behind : { p.background, p.surface, p.surfaceRaised })
        {
            const auto wash = behind.overlaidWith (p.switchedOn);
            CHECK (getContrastRatio (p.switchedOnInk, wash) >= 4.5);
            CHECK (getContrastRatio (p.switchedOnInk, wash.overlaidWith (p.hover)) >= 4.5);
            CHECK (getContrastRatio (p.switchedOnEdge, behind) >= 3.0);
        }

        // Each kind of device's colour, its knobs' arcs and graphs on panels and on graphs' backgrounds, and apart from the
        // modulation colour that rings its knobs and from the others.
        const DeviceFamily families[] = { DeviceFamily::dynamics, DeviceFamily::tone,   DeviceFamily::drive, DeviceFamily::space,
                                          DeviceFamily::motion,   DeviceFamily::stereo, DeviceFamily::voice };
        const auto distance = [] (juce::Colour a, juce::Colour b)
        { return std::abs (a.getRed() - b.getRed()) + std::abs (a.getGreen() - b.getGreen()) + std::abs (a.getBlue() - b.getBlue()); };

        // What changed since a version: the names and letters of the Versions view's changes, text on its panel.
        for (const auto kind : { ChangeKind::added, ChangeKind::changed, ChangeKind::removed })
        {
            CAPTURE ((int) kind);
            CHECK (getContrastRatio (getChangeColour (kind, theme), p.surface) >= 4.5);
        }

        CHECK_FALSE (getFamilyColour (DeviceFamily::instrument, theme).has_value()); // the accent

        for (const auto family : families)
        {
            CAPTURE ((int) family);
            const auto colour = getFamilyColour (family, theme);
            REQUIRE (colour.has_value());
            CHECK (getContrastRatio (*colour, p.surface) >= 3.0);
            CHECK (getContrastRatio (*colour, p.background) >= 3.0);
            CHECK (distance (*colour, p.modulation) >= 60);

            for (const auto other : families)
                if (other != family)
                    CHECK (distance (*colour, *getFamilyColour (other, theme)) >= 60);
        }
    }
}

TEST_CASE ("Text selected in a field reads on its highlight, in every theme")
{
    // It took the ink of the accent's own ground, on a highlight that is a wash of it: 2.4 to 1 in the dark theme, 2.2 in the
    // light (2026-12-22).
    LookAndFeel lookAndFeel;

    for (const auto theme : everyTheme)
    {
        CAPTURE ((int) theme);
        lookAndFeel.setTheme (theme);
        const auto p = getPalette (theme);
        const auto highlight = lookAndFeel.findColour (juce::TextEditor::highlightColourId);
        const auto ink = lookAndFeel.findColour (juce::TextEditor::highlightedTextColourId);

        for (const auto& field : { p.background, p.surface, p.settingsField })
            CHECK (getContrastRatio (ink, field.overlaidWith (highlight)) >= 4.5);
    }
}

TEST_CASE ("Track names and handles stay readable on their headers, in every theme and track color")
{
    // On the surface, a selected header's and a shown-below one's, in the header's ink (TrackHeader::updateColours()).
    for (auto theme : everyTheme)
    {
        const auto p = getPalette (theme);

        for (const auto background :
             { p.surface, getLiftedSurface (p.surface, theme, Lift::shown), getLiftedSurface (p.surface, theme, Lift::selected) })
        {
            CAPTURE ((int) theme);
            CAPTURE (background.toDisplayString (false));
            CHECK (getContrastRatio (getInkFor (background, p.text), background) >= 4.5);
        }
    }
}

TEST_CASE ("Classic draws each track colour in its exchange colour, and every theme gives each key a hue")
{
    // The palette's exchange colours are Classic's hues (the dark, light and high-contrast themes' track groups), so that what a
    // DAWproject exports is what Classic shows; and each theme's group names every key once, by its word (in the order CMake
    // reads the file's members, by name).
    REQUIRE (std::size (trackTokens) == phazite::getTrackColours().size());

    for (const auto& colour : phazite::getTrackColours())
    {
        CAPTURE (colour.word);
        const auto rows = std::count_if (std::begin (trackTokens), std::end (trackTokens), [&] (const auto& token)
                                         { return token.key == colour.key && juce::String (token.name) == juce::String (colour.word); });
        CHECK (rows == 1);

        for (auto theme : { ThemeName::dark, ThemeName::light, ThemeName::highContrast })
            CHECK (getTrackHue (colour.key, theme) == toColour (colour.exchange));
    }
}

TEST_CASE ("The window makes an opaque juce::Colour of a colour the model holds")
{
    CHECK (toColour ({ 0x12, 0x34, 0x56 }) == juce::Colour (0xff123456));
    CHECK (toColour ({}) == juce::Colours::black);
}

TEST_CASE ("The track colours' marks stay apart on their headers, and what is selected stands out, in every theme")
{
    // Each two marks at least 10 apart in CIELAB, which tells them at a glance (a mark is its colour, opaque, on the surface).
    // What is selected, a header on the surface and a mixer strip on the raised one: at least 10 from it, so that the selection
    // is unmistakable, and what is shown below apart from both; in the light themes, whose surfaces are near white, by an edge
    // that reads 3 to 1 on the surface around it (WCAG 1.4.11).
    const auto& colours = phazite::getTrackColours();

    for (auto theme : everyTheme)
    {
        const auto p = getPalette (theme);
        CAPTURE ((int) theme);

        for (const auto surface : { p.surface, p.surfaceRaised })
        {
            const auto selected = getLiftedSurface (surface, theme, Lift::selected), shown = getLiftedSurface (surface, theme, Lift::shown);

            if (const auto edge = getLiftEdge (theme, Lift::selected))
            {
                CHECK (getContrastRatio (selected.overlaidWith (*edge), surface) >= 3.0);
                REQUIRE (getLiftEdge (theme, Lift::shown).has_value());
                CHECK (getLiftEdge (theme, Lift::shown)->getFloatAlpha() < edge->getFloatAlpha());
            }
            else
            {
                CHECK (getColourDistance (selected, surface) >= 10.0);
                CHECK (getColourDistance (shown, surface) >= 4.5);
                CHECK (getColourDistance (shown, selected) >= 4.5);
            }
        }

        for (size_t i = 0; i < colours.size(); ++i)
        {
            CAPTURE (colours[i].name);

            for (auto j = i + 1; j < colours.size(); ++j)
            {
                CAPTURE (colours[j].name);
                const auto distance = getColourDistance (getTrackHue (colours[i].key, theme), getTrackHue (colours[j].key, theme));
                CAPTURE (distance);
                CHECK (distance >= 10.0);
            }
        }
    }
}

TEST_CASE ("A switch that is on is washed in blue in its edge; the main button, a choice of a group and Record stay filled")
{
    phazite::ui::LookAndFeel lookAndFeel;
    const auto& p = lookAndFeel.getPalette();
    juce::TextButton snap ("Snap"), tool ("Draw"), choice ("Sine");
    IconButton metronome ("Metronome", Icon::metronome), record ("Record", Icon::record), save ("Save", Icon::check);
    juce::Button* const buttons[] = { &snap, &tool, &choice, &metronome, &record, &save };

    for (auto* button : buttons)
    {
        button->setLookAndFeel (&lookAndFeel);
        button->setBounds (0, 0, 60, 24);
    }

    const juce::ScopeGuard noLook { [&buttons]
                                    {
                                        for (auto* button : buttons)
                                            button->setLookAndFeel (nullptr);
                                    } };

    tool.setRadioGroupId (1);                                        // one of the tools
    choice.setConnectedEdges (juce::Button::ConnectedOnRight);       // a segmented choice
    metronome.setConnectedEdges (juce::Button::ConnectedOnRight);    // joined to its options' arrow, still a switch
    record.setColour (juce::TextButton::buttonOnColourId, p.danger); // as the top bar's
    save.setAccented (true);

    CHECK_FALSE (isDrawnAsSwitch (snap)); // off

    for (auto* button : buttons)
        button->setToggleState (true, juce::dontSendNotification);

    CHECK (isDrawnAsSwitch (snap));
    CHECK (isDrawnAsSwitch (metronome));
    CHECK_FALSE (isDrawnAsSwitch (tool));
    CHECK_FALSE (isDrawnAsSwitch (choice));
    CHECK_FALSE (isDrawnAsSwitch (record));
    CHECK_FALSE (isDrawnAsSwitch (save));

    // Painted: inside, the wash over the surface behind it; at its edge, the edge's colour; a choice filled in the accent.
    const auto paintOnSurface = [&p] (juce::Component& button)
    {
        juce::Image image (juce::Image::ARGB, button.getWidth(), button.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        g.fillAll (p.surface);
        button.paintEntireComponent (g, false);
        return image;
    };

    const auto snapImage = paintOnSurface (snap), choiceImage = paintOnSurface (choice);
    const auto y = snap.getHeight() / 2;
    CHECK (isAbout (snapImage.getPixelAt (2, y), p.surface.overlaidWith (p.switchedOn)));
    CHECK (isAbout (snapImage.getPixelAt (0, y), p.switchedOnEdge));
    CHECK (isAbout (choiceImage.getPixelAt (2, y), p.accent));

    // Its text, and an IconButton's icon, in the switch's ink: the pixel inside it that stands out most from the wash is nearer
    // that blue than the text's colour or the one on the accent.
    const auto distance = [] (juce::Colour a, juce::Colour b)
    { return std::abs (a.getRed() - b.getRed()) + std::abs (a.getGreen() - b.getGreen()) + std::abs (a.getBlue() - b.getBlue()); };
    const auto inkOf = [&p, &distance] (const juce::Image& image)
    {
        const auto wash = p.surface.overlaidWith (p.switchedOn);
        auto ink = wash;

        for (auto row = 3; row < image.getHeight() - 3; ++row)
            for (auto column = 3; column < image.getWidth() - 3; ++column)
                if (const auto pixel = image.getPixelAt (column, row); distance (pixel, wash) > distance (ink, wash))
                    ink = pixel;

        return ink;
    };
    const auto isSwitchInk = [&p, &distance] (juce::Colour ink)
    {
        return distance (ink, p.switchedOnInk) < distance (ink, p.text) && distance (ink, p.switchedOnInk) < distance (ink, p.textOnAccent);
    };

    CHECK (isSwitchInk (inkOf (snapImage)));
    CHECK (isSwitchInk (inkOf (paintOnSurface (metronome))));
}

TEST_CASE ("A switch that is on shows the keyboard's focus in every theme: the focus outline, a gap, then its own edge")
{
    // In the light and the high-contrast themes the focus colour is the switch's edge's: the outline in the edge's place
    // showed no focus at all.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::TextButton snap ("Snap");
    snap.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&snap] { snap.setLookAndFeel (nullptr); } };
    snap.setBounds (0, 0, 60, 24);
    snap.setToggleState (true, juce::dontSendNotification);
    setShownFocused (snap);

    for (auto theme : everyTheme)
    {
        CAPTURE ((int) theme);
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        REQUIRE (isDrawnAsSwitch (snap));

        juce::Image image (juce::Image::ARGB, snap.getWidth(), snap.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (image);
            g.fillAll (p.surface);
            snap.paintEntireComponent (g, false);
        }

        // Its own edge: the switch's edge colour, but in Slate's light theme, where a lit face's rim is the ochre ink, darker
        // than the ochre it is tinted in, to read 3:1 against the face (ui/theme/Materials.h: drawLit()).
        const auto ownEdge = getLook (theme) == Look::slate && isLightTheme (theme) ? p.switchedOnInk : p.switchedOnEdge;
        const auto y = snap.getHeight() / 2, edge = (int) ButtonTint::focusGap;
        CHECK (isAbout (image.getPixelAt (0, y), p.focus));
        CHECK (isAbout (image.getPixelAt (edge - 1, y), p.surface));
        CHECK (isAbout (image.getPixelAt (edge, y), ownEdge));
    }
}

TEST_CASE ("A font that takes its size from its box takes the largest step of the scale that fits, and never less than the small")
{
    using phazite::ui::LookAndFeel;

    // The rule (LookAndFeel::getTextSizeFor()): the largest of the four sizes that the room holds, no larger than asked.
    CHECK (juce::exactlyEqual (LookAndFeel::getTextSizeFor (40.0f, TextSize::heading), TextSize::heading));
    CHECK (juce::exactlyEqual (LookAndFeel::getTextSizeFor (20.0f, TextSize::heading), TextSize::title));
    CHECK (juce::exactlyEqual (LookAndFeel::getTextSizeFor (16.9f, TextSize::heading), TextSize::body));
    CHECK (juce::exactlyEqual (LookAndFeel::getTextSizeFor (40.0f), TextSize::body)); // the body size unless asked for more
    CHECK (juce::exactlyEqual (LookAndFeel::getTextSizeFor (13.9f), TextSize::small));
    CHECK (juce::exactlyEqual (LookAndFeel::getTextSizeFor (4.0f), TextSize::small)); // never less: cut short instead

    // A text button's and a list's, at the heights they take: a size of the scale at every height, never one between.
    LookAndFeel lookAndFeel;
    juce::TextButton button ("Button");
    juce::ComboBox box;

    for (int height = 8; height <= 48; ++height)
    {
        CAPTURE (height);
        box.setSize (100, height);

        for (const auto size :
             { lookAndFeel.getTextButtonFont (button, height).getHeight(), lookAndFeel.getComboBoxFont (box).getHeight() })
            CHECK ((juce::exactlyEqual (size, TextSize::small) || juce::exactlyEqual (size, TextSize::body)));
    }

    // A list as tall as the controls keeps the body size, as it had (85 % of 28 is 23.8).
    box.setSize (100, phazite::ui::controlHeight);
    CHECK (juce::exactlyEqual (lookAndFeel.getComboBoxFont (box).getHeight(), TextSize::body));
}

TEST_CASE ("A text button's text stays on one line where the button is one line tall, cut short rather than broken in two")
{
    phazite::ui::LookAndFeel lookAndFeel;
    const auto& p = lookAndFeel.getPalette();
    juce::TextButton button ("Reverb Return Bus");
    button.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&button] { button.setLookAndFeel (nullptr); } };
    button.setBounds (0, 0, 60, 24);

    juce::Image image (juce::Image::ARGB, button.getWidth(), button.getHeight(), true, juce::SoftwareImageType());
    {
        juce::Graphics g (image);
        g.fillAll (p.surface);
        button.paintEntireComponent (g, false);
    }

    // The rows the text marks, inside the button's border: no more than one line's.
    auto top = button.getHeight(), bottom = -1;

    for (auto row = 2; row < button.getHeight() - 2; ++row)
        for (auto column = 3; column < button.getWidth() - 3; ++column)
            if (! isAbout (image.getPixelAt (column, row), p.surface))
            {
                top = std::min (top, row);
                bottom = std::max (bottom, row);
            }

    REQUIRE (bottom >= top);
    CHECK (bottom - top + 1 <= (int) std::ceil (TextSize::body) + 2);
}

TEST_CASE ("A tab bar's tabs: bare names, the one in front bright with a line under it as long as its name, in the text colour")
{
    // No view of Phazite's shows a juce::TabbedButtonBar's own tabs now (a view area's tabs are drawn as editor tabs:
    // LookAndFeel::drawViewTab()), so this is the one place that paints them; drawViewTab() paints its tabs the same.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::TabbedButtonBar bar (juce::TabbedButtonBar::TabsAtTop);
    bar.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&bar] { bar.setLookAndFeel (nullptr); } };
    bar.addTab ("Mixer", {}, -1);
    bar.addTab ("Piano Roll", {}, -1);
    bar.setCurrentTabIndex (0);
    bar.setBounds (0, 0, 300, 32);

    const auto p = getPalette (ThemeName::dark);
    juce::Image image (juce::Image::ARGB, bar.getWidth(), bar.getHeight(), true, juce::SoftwareImageType());
    {
        juce::Graphics g (image);
        g.fillAll (p.surface);
        bar.paintEntireComponent (g, false);
    }

    const auto front = bar.getTabButton (0)->getBounds(), behind = bar.getTabButton (1)->getBounds();
    const auto inset = (int) TabTint::pillInset;

    // In front: the line along its foot, under its name, in the text colour; not out to the tab's ends, as its name isn't.
    const auto foot = front.getBottom() - 1;
    CHECK (isAbout (image.getPixelAt (front.getCentreX(), foot), p.text));
    CHECK (image.getPixelAt (front.getX() + inset + 1, foot) == p.surface);
    CHECK (image.getPixelAt (front.getCentreX(), foot - (int) TabTint::line - 1) == p.surface);

    // No pill: beside the name, the bar's own surface, in front and behind; behind, no line.
    CHECK (image.getPixelAt (front.getX() + inset + 2, front.getCentreY()) == p.surface);
    CHECK (image.getPixelAt (behind.getX() + inset + 2, behind.getCentreY()) == p.surface);
    CHECK (image.getPixelAt (behind.getCentreX(), behind.getBottom() - 1) == p.surface);

    // Its name brighter than the names behind it.
    const auto brightest = [&image, &p] (juce::Rectangle<int> tab)
    {
        auto most = 0.0f;

        for (auto y = tab.getY(); y < tab.getBottom() - (int) TabTint::line - 1; ++y)
            for (auto x = tab.getX(); x < tab.getRight(); ++x)
                most = std::max (most, image.getPixelAt (x, y).getPerceivedBrightness() - p.surface.getPerceivedBrightness());

        return most;
    };

    CHECK (brightest (front) > brightest (behind) + 0.05f);
}

TEST_CASE ("Menus, buttons and scroll bars as VS Code's: items 24 pixels tall in menus at least 160 wide, buttons clear but the main one")
{
    phazite::ui::LookAndFeel lookAndFeel;
    int width = 0, height = 0;
    lookAndFeel.getIdealPopupMenuItemSize ("Undo", false, 0, width, height);
    CHECK (height == Popup::itemHeight);
    CHECK (width + 2 * lookAndFeel.getPopupMenuBorderSize() >= Popup::menuMinimumWidth);
    lookAndFeel.getIdealPopupMenuItemSize ({}, true, 0, width, height);
    CHECK (height == Popup::separatorHeight);

    // A long item is as wide as its text needs.
    lookAndFeel.getIdealPopupMenuItemSize (juce::String::repeatedString ("Export ", 20), false, 0, width, height);
    CHECK (width > Popup::menuMinimumWidth);

    CHECK (lookAndFeel.getDefaultScrollbarWidth() == ScrollTint::width);
    CHECK_FALSE (lookAndFeel.areScrollbarButtonsVisible());
    CHECK (lookAndFeel.findColour (juce::TextButton::buttonColourId).isTransparent());
    CHECK (lookAndFeel.findColour (juce::TextButton::buttonOnColourId) == getPalette (ThemeName::dark).accent);
    CHECK (lookAndFeel.findColour (juce::TextEditor::focusedOutlineColourId) == getPalette (ThemeName::dark).focus);
}

TEST_CASE ("Every text size is one of four, small 12, body 14, title 17 and heading 24, but the serif's, which reads at the heading's")
{
    // 2026-12-12: of the seven sizes before, 12 and 13 carried most of the text, too close to read as a hierarchy, and 10 and 11
    // were too small.
    CHECK (TextSize::small == 12.0f);
    CHECK (TextSize::body == 14.0f);
    CHECK (TextSize::title == 17.0f);
    CHECK (TextSize::heading == 24.0f);

    juce::StringArray sizes;
    const auto visit = [&sizes] (const TokenFacts& facts, auto value)
    {
        const juce::String name (facts.name);
        const auto own = name.fromLastOccurrenceOf ("::", false, false).toLowerCase();
        const auto isTextSize =
            name.startsWith ("TextSize::") || own.endsWith ("textsize") || own.endsWith ("lettersize") || own.endsWith ("titlesize");

        if constexpr (std::is_arithmetic_v<decltype (value)>)
        {
            if (! isTextSize)
                return;

            sizes.add (name);
            CAPTURE (name);

            if (name == "Serif::titleSize")
                CHECK ((float) value == doctest::Approx (TextSize::heading * 1.22f)); // Newsreader's letters are smaller than Inter's
            else
                CHECK ((juce::exactlyEqual ((float) value, TextSize::small) || juce::exactlyEqual ((float) value, TextSize::body)
                        || juce::exactlyEqual ((float) value, TextSize::title) || juce::exactlyEqual ((float) value, TextSize::heading)));
        }
    };
    forEachDesignToken (visit);
    forEachComputedToken (visit);

    // The reading finds those of other groups.
    CAPTURE (sizes.joinIntoString (", "));
    for (const auto* name : { "TextSize::badge", "KeyCap::textSize", "SettingsTint::countTextSize", "SettingsTint::groupTitleSize",
                              "History::letterSize", "FaderScaleTint::textSize", "Serif::titleSize" })
        CHECK (sizes.contains (name));
}

TEST_CASE ("Each theme names its look and whether it is light, and a look and a mode make it again, high contrast Classic's alone")
{
    struct Expected
    {
        ThemeName theme;
        Look look;
        ThemeMode mode;
        bool light;
    };

    constexpr Expected expected[] { { ThemeName::dark, Look::classic, ThemeMode::dark, false },
                                    { ThemeName::light, Look::classic, ThemeMode::light, true },
                                    { ThemeName::highContrast, Look::classic, ThemeMode::highContrast, false },
                                    { ThemeName::porcelainDark, Look::porcelain, ThemeMode::dark, false },
                                    { ThemeName::porcelainLight, Look::porcelain, ThemeMode::light, true },
                                    { ThemeName::slateDark, Look::slate, ThemeMode::dark, false },
                                    { ThemeName::slateLight, Look::slate, ThemeMode::light, true } };
    static_assert (std::size (expected) == std::size (everyTheme));

    for (size_t i = 0; i < std::size (expected); ++i)
    {
        const auto& each = expected[i];
        CAPTURE ((int) each.theme);
        CHECK (everyTheme[i] == each.theme); // in ThemeName's order, as the token tables' columns are
        CHECK (getLook (each.theme) == each.look);
        CHECK (getMode (each.theme) == each.mode);
        CHECK (isLightTheme (each.theme) == each.light);
        CHECK (getThemeFor (each.look, each.mode) == each.theme);
    }

    // High contrast is always Classic's: a look can't be chosen there, and any look with it makes it.
    for (const auto look : { Look::classic, Look::porcelain, Look::slate })
        CHECK (getThemeFor (look, ThemeMode::highContrast) == ThemeName::highContrast);

    CHECK_FALSE (canChooseLook (ThemeMode::highContrast));
    CHECK (canChooseLook (ThemeMode::dark));
    CHECK (canChooseLook (ThemeMode::light));
}

TEST_CASE ("Porcelain's themes have their own palette and keep Classic's device families' colours and all but one of its changes' "
           "colours")
{
    // Slate's palette, its device families' and its changes' colours are its own (its dark theme's families lean to what grows,
    // its changes to fern and lemon), held by the readability tests above alone, as every theme's are.
    for (const auto theme : { ThemeName::porcelainDark, ThemeName::porcelainLight })
    {
        CAPTURE ((int) theme);
        const auto classic = getThemeFor (Look::classic, getMode (theme));

        for (const auto& token : familyTokens)
            CHECK (getFamilyColour (token.family, theme) == getFamilyColour (token.family, classic));

        // Porcelain's light surface is a shade darker than Classic's: what was added a shade darker too, to stay 4.5:1 on it.
        for (const auto& token : changeTokens)
            if (! (theme == ThemeName::porcelainLight && token.kind == ChangeKind::added))
                CHECK (getChangeColour (token.kind, theme) == getChangeColour (token.kind, classic));
    }
}
