// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestHelpers.h"
#include "model/arrangement/internal/Tracks.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"

using namespace phazite::ui;

TEST_CASE ("The contrast ratio matches WCAG's reference values")
{
    CHECK (getContrastRatio (juce::Colours::black, juce::Colours::white) == doctest::Approx (21.0));
    CHECK (getContrastRatio (juce::Colours::white, juce::Colours::white) == doctest::Approx (1.0));
    CHECK (getContrastRatio (juce::Colour (0xff767676), juce::Colours::white) == doctest::Approx (4.54).epsilon (0.01));
}

TEST_CASE ("Every theme meets WCAG 2.2's contrast for text and controls")
{
    for (auto theme : { ThemeName::dark, ThemeName::light, ThemeName::highContrast })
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

TEST_CASE ("Track names and handles stay readable on their headers, in every theme and track color")
{
    for (auto theme : { ThemeName::dark, ThemeName::light, ThemeName::highContrast })
    {
        const auto p = getPalette (theme);

        for (const auto& trackColour : phazite::getTrackColours())
        {
            for (auto tint : { TrackTint::header, TrackTint::shownHeader, TrackTint::selectedHeader })
            {
                CAPTURE ((int) theme);
                CAPTURE (trackColour.name);
                CAPTURE (tint);
                const auto background = p.surface.interpolatedWith (trackColour.colour, tint);
                CHECK (getContrastRatio (getInkFor (background), background) >= 4.5);
            }
        }
    }
}

TEST_CASE ("A tab bar's tabs as VS Code's panels': a pill inset from each tab's ends, filled behind the one in front, as tall as its token")
{
    // No view of Phazite's shows a juce::TabbedButtonBar's own tabs now (a view area's tabs are drawn as editor tabs:
    // LookAndFeel::drawViewTab()), so this is the one place that paints them.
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
    REQUIRE (front.getHeight() > juce::roundToInt (TabTint::pillHeight) + 2);
    const auto inset = (int) TabTint::pillInset;
    const auto pillTop = front.getCentreY() - juce::roundToInt (TabTint::pillHeight / 2.0f);

    // In front: the pill from just inside its inset, as tall as its token; the inset and above it, the bar's own.
    CHECK (image.getPixelAt (front.getX() + inset + 2, front.getCentreY()) != p.surface);
    CHECK (image.getPixelAt (front.getX() + inset + 2, pillTop + 4) != p.surface);
    CHECK (image.getPixelAt (front.getX(), front.getCentreY()) == p.surface);
    CHECK (image.getPixelAt (front.getRight() - 1, front.getCentreY()) == p.surface);
    CHECK (image.getPixelAt (front.getX() + inset + 2, pillTop - 2) == p.surface);

    // Behind, untouched by the pointer: no pill.
    CHECK (image.getPixelAt (behind.getX() + inset + 2, behind.getCentreY()) == p.surface);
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
