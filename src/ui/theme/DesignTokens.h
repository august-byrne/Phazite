// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's design tokens: the named colours, text sizes and spacings that every component uses
// (docs/design.md, "Design language"). Change the look in the token files rather than in components.
//
// The tokens' values are data, in resources/design/*.tokens.json (the Design Tokens Community Group's format; the guide is
// docs/designer-guide.md), made into C++ as Phazite builds (cmake/DesignTokens.cmake) and included below: base.tokens.json
// holds what no theme changes, each of its groups a namespace here (TextSize, Space, Shell...), and the seven theme files each
// theme's colours (ThemeName: dark.tokens.json, light.tokens.json, high-contrast.tokens.json, porcelain-dark.tokens.json...).
// This header holds what isn't data: the types the colours fill, the tokens worked out from others, and the functions that
// read them.
//
// The dark and light themes are VS Code's 2026 Dark and 2026 Light, and the sizes those of its Modern UI (docs/vscode-look.md,
// where each value comes from): VS Code's source is under the MIT licence, whose notice ships next to the app
// (licenses/VSCode.txt). The high contrast theme is Phazite's own.
#pragma once

#include "devices/core/DeviceInfo.h"
#include "model/arrangement/TrackColours.h"
#include "model/base/RgbColour.h"

#include <juce_graphics/juce_graphics.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace phazite::ui
{
// A theme file (resources/design/<theme>.tokens.json): Classic's three, then Porcelain's and Slate's dark and light ones. A
// look changes surfaces and colour only, never layout or meaning; high contrast is Classic's alone (getThemeFor()).
enum class ThemeName
{
    dark,
    light,
    highContrast,
    porcelainDark,
    porcelainLight,
    slateDark,
    slateLight
};

// Every theme, in ThemeName's order: the gallery's list, the tokens' golden file.
inline constexpr ThemeName everyTheme[] { ThemeName::dark,          ThemeName::light,          ThemeName::highContrast,
                                          ThemeName::porcelainDark, ThemeName::porcelainLight, ThemeName::slateDark,
                                          ThemeName::slateLight };

// The window's look (services/Settings.h: Settings::look): what its surfaces are made of. Classic is flat, outlined, as a code
// editor draws its controls; Porcelain matte plates and glazed keys; Slate cut stone lit amber. Drawn by the materials
// (ui/theme/Materials.h), which each look draws its own way.
enum class Look
{
    classic,
    porcelain,
    slate
};

// What the window is drawn in apart from its look (Settings::theme, shown as "Mode"): dark, light or high contrast.
enum class ThemeMode
{
    dark,
    light,
    highContrast
};

// A theme's look: Classic's for its three.
constexpr Look getLook (ThemeName theme) noexcept
{
    switch (theme)
    {
        case ThemeName::porcelainDark:
        case ThemeName::porcelainLight:
            return Look::porcelain;
        case ThemeName::slateDark:
        case ThemeName::slateLight:
            return Look::slate;
        case ThemeName::dark:
        case ThemeName::light:
        case ThemeName::highContrast:
            break;
    }

    return Look::classic;
}

// Whether a theme is a light one, dark text on light surfaces (in every look); high contrast is dark.
constexpr bool isLightTheme (ThemeName theme) noexcept
{
    return theme == ThemeName::light || theme == ThemeName::porcelainLight || theme == ThemeName::slateLight;
}

// A theme's mode: dark, light or high contrast.
constexpr ThemeMode getMode (ThemeName theme) noexcept
{
    return theme == ThemeName::highContrast ? ThemeMode::highContrast : isLightTheme (theme) ? ThemeMode::light : ThemeMode::dark;
}

// Whether the look can be chosen in a mode: not in high contrast, which always draws the Classic way (the look's commands and
// the settings' Look row are disabled then, and say why, rather than hidden).
constexpr bool canChooseLook (ThemeMode mode) noexcept
{
    return mode != ThemeMode::highContrast;
}

// The theme a look draws in a mode. High contrast is always Classic's: it is there for legibility, and a material's shades and
// glazes lower contrast.
constexpr ThemeName getThemeFor (Look look, ThemeMode mode) noexcept
{
    if (mode == ThemeMode::highContrast)
        return ThemeName::highContrast;

    const auto light = mode == ThemeMode::light;

    switch (look)
    {
        case Look::porcelain:
            return light ? ThemeName::porcelainLight : ThemeName::porcelainDark;
        case Look::slate:
            return light ? ThemeName::slateLight : ThemeName::slateDark;
        case Look::classic:
            break;
    }

    return light ? ThemeName::light : ThemeName::dark;
}

// Each with the colour of VS Code's it is (in the dark theme). The theme files have a colour of each name in their
// palette group (resources/design/<theme>.tokens.json), and only those.
struct Palette
{
    juce::Colour background;       // the song's views, as VS Code's editor: the playlist, the piano roll, the mixer (editor)
    juce::Colour surface;          // the window's frame and the side panels, the browser and the inspector (sideBar, titleBar)
    juce::Colour surfaceRaised;    // what pops up, fields and rulers (menu, editorWidget)
    juce::Colour border;           // the panels' edges and the lines between parts, decorative (surface.border, widget.border)
    juce::Colour controlBorder;    // around a field, a list to pick from and a button that isn't filled (input.border)
    juce::Colour text;             // (foreground)
    juce::Colour textMuted;        // secondary text, still readable (descriptionForeground)
    juce::Colour textBright;       // on a selected row, and the tab that shows (list.activeSelectionForeground)
    juce::Colour accent;           // the main button, and the one chosen of a group, a tool (button.background)
    juce::Colour textOnAccent;     // (button.foreground)
    juce::Colour focus;            // the keyboard focus's outline, and a menu's highlighted item (focusBorder, menu.selectionBorder)
    juce::Colour hover;            // a wash under the pointer, translucent (list.hoverBackground)
    juce::Colour selected;         // a wash behind what is selected, translucent (list.activeSelectionBackground)
    juce::Colour selectedInactive; // a list's selected row without the keys, a device shown beside (list.inactiveSelectionBackground)
    juce::Colour switchedOn;       // behind a switch on: a wash, or a fill where opaque (inputOption.activeBackground)
    juce::Colour switchedOnEdge;   // the edge of a switch that is on (inputOption.activeBorder)
    juce::Colour switchedOnInk;    // the icon and the text of a switch that is on, Phazite's own (VS Code's: white or black)
    juce::Colour scrollThumb;      // a scroll bar's thumb, translucent; lighter under the pointer (scrollbarSlider.background)
    juce::Colour indentGuide;      // a tree's line down each level, under the selection's (tree.indentGuidesStroke)
    juce::Colour warning;          // (list.warningForeground)
    juce::Colour danger;           // (errorForeground)
    juce::Colour loop;             // where playback loops, in the rulers
    juce::Colour modulation;       // what modulation does to a control: the ring around a knob, a modulator's output
    juce::Colour frozen;           // a frozen track's frost, over its clips and its snowflake (FrozenTint)
    juce::Colour boost;            // a level brought up, as upward compression does (danger: one turned down), in devices' graphs
    juce::Colour playing;          // a track's switch while the track plays, lit as FL Studio's mute switch is (TrackSwitch.h)
    juce::Colour soloed;           // a soloed track's switch, in the yellow most DAWs light solo with
    juce::Colour heading;          // a settings group's title and setting's name, the contents' entry in view (settings.headerForeground)
    juce::Colour modified;         // the line beside a setting changed from its default (settings.modifiedItemIndicator)

    // The settings, in their modal card (ui/components/ModalCard.h, ui/shell/SettingsPanel.h), as VS Code colours its own:
    juce::Colour panelBorder;         // the card's header line, the settings' header line and their sash (titleBar.border, panel.border)
    juce::Colour toolbarHover;        // an action bar's button under the pointer: the card's header, the search's (toolbar.hoverBackground)
    juce::Colour toolbarActive;       // and pressed (toolbar.activeBackground)
    juce::Colour settingsField;       // a field of the settings and their search (settings.textInputBackground, numberInputBackground)
    juce::Colour settingsFieldBorder; // (settings.textInputBorder, settings.numberInputBorder)
    juce::Colour settingsDropdown;    // a list to pick from in the settings (settings.dropdownBackground)
    juce::Colour settingsDropdownBorder; // (settings.dropdownBorder)
    juce::Colour checkbox;               // a tick box in the settings (settings.checkboxBackground)
    juce::Colour checkboxBorder;         // (settings.checkboxBorder)
    juce::Colour checkboxTick;           // (settings.checkboxForeground)
};

// Each family of built-in device's colour (its description says its family: devices::DeviceFamily; ui/devices/DeviceTint.h), so
// that each has a character of its own and its kind shows at a glance: the dynamics warm, the EQ and the filter cyan, the
// saturator and Age red, the delay and the reverb blue, Motion green, Stereo teal and the vocoder pink; instruments keep the
// accent. Each is at least 3:1 against the surface in every theme, and apart from the modulation colour, which rings their knobs.
using DeviceFamily = devices::DeviceFamily;

// The changes since a commit (ui/versions/VersionsView.h), as VS Code colors what git finds changed: what was added green,
// what changed amber, what was taken away red, its letter beside each, so that color is never the only sign. VS Code's 2026
// Dark and 2026 Light colors (gitDecoration.*), and High Contrast's.
enum class ChangeKind
{
    added,
    changed,
    removed
};

// A colour in each theme, as the theme files give it (as juce::Colour takes it: 0xAARRGGBB), in ThemeName's order.
struct ThemeColourValues
{
    juce::uint32 dark = 0, light = 0, highContrast = 0, porcelainDark = 0, porcelainLight = 0, slateDark = 0, slateLight = 0;
};

// The theme files' colours, as the build makes them into tables (paletteTokens, familyTokens, changeTokens and trackTokens,
// below): each with its name in its group of the files, what it colours here, its value in each theme and its description.
struct PaletteToken
{
    const char* name;
    juce::Colour Palette::* role;
    ThemeColourValues values;
    const char* description;
};

struct FamilyToken
{
    const char* name;
    DeviceFamily family;
    ThemeColourValues values;
    const char* description;
};

struct ChangeToken
{
    const char* name;
    ChangeKind kind;
    ThemeColourValues values;
    const char* description;
};

// A track colour's hue: its key's word is its name in the files' track group.
struct TrackToken
{
    const char* name;
    TrackColourKey key;
    ThemeColourValues values;
    const char* description;
};

// What forEachDesignToken() and forEachComputedToken() tell of a token beside its value: its name as C++ reads it
// ("Space::xs", "partColours[2]"), its type in the files (color, dimension, number or duration), its unit (px, ms, s, or
// none) and its description.
struct TokenFacts
{
    const char* name;
    const char* type;
    const char* unit;
    const char* description;
};
} // namespace phazite::ui

// The tokens' values: every token of base.tokens.json as an inline constexpr of its namespace, the themes' tables, and
// forEachDesignToken(). Made into the build's folder from resources/design/ (cmake/DesignTokens.cmake).
#include <PhaziteDesignTokens.h>

namespace phazite::ui
{
static_assert (std::size (paletteTokens) * sizeof (juce::Colour) == sizeof (Palette),
               "Every field of Palette has a colour of its name in each theme file's palette group, and only those");
static_assert (std::size (trackTokens) == std::tuple_size_v<std::remove_cvref_t<decltype (getTrackColours())>>,
               "Every track colour has a hue of its word in each theme file's track group, and only those");

// The tokens worked out from others: these are code, not data.

// How thick an icon's lines are, in pixels, at whatever size it is drawn (ui::drawIconWithin()): 1.45, what a full-size
// icon's lines have in a 16-pixel box as Lucide draws them (2 of the 22 units its drawings take), so that the activity
// bar's big icons, a tool's and a clip tag's small ones weigh the same.
inline constexpr float iconLineWeight = 2.0f * 16.0f / 22.0f;

namespace Shell
{
    // Play, record, the tempo and the master level (ui/shell/TopBar.h): a row of controls right under the title bar's, and this
    // much room under it, which with the cards' gap leaves as much room between it and the panels' cards as shows between the
    // title bar's names and icons and it (the owner, 2026-11-07: centred in 44 pixels, it showed more room above than below).
    inline constexpr int transportBarHeight = controlHeight + Space::s;

    // What the buttons in the lower panel's top right corner take of it (panelButtonSize, panelCornerButtons), with their
    // margins, so that what is there leaves them room.
    constexpr int getPanelCornerWidth (int buttons)
    {
        return buttons * panelButtonSize + buttons * (Space::xs / 2);
    }
} // namespace Shell

namespace History
{
    // A change's row in the Source Control view, one level into its group as VS Code's: its icon where a chevron would be,
    // its name after it.
    inline constexpr int rowIcon = SideBar::rowChevron + SideBar::indent, rowText = rowIcon + SideBar::chevronSize + SideBar::gap;
} // namespace History

// The tokens above, for the gallery and the golden test of the tokens' values, as forEachDesignToken() tells the others.
template <typename Visit>
void forEachComputedToken (Visit&& visit)
{
    // The computed tokens' facts, which only the gallery and the tokens' golden file show, as the token files' own.
    // not user text: as above
    visit (TokenFacts { "iconLineWeight", "dimension", "px", "How thick an icon's lines are, at whatever size it is drawn." },
           iconLineWeight);
    // not user text: as above
    visit (TokenFacts { "Shell::transportBarHeight", "dimension", "px", "The transport bar's height: a control's and Space::s." },
           Shell::transportBarHeight);
    // not user text: as above
    visit (TokenFacts { "History::rowIcon", "dimension", "px", "Where a change's icon is in its row." }, History::rowIcon);
    // not user text: as above
    visit (TokenFacts { "History::rowText", "dimension", "px", "Where a change's name is in its row." }, History::rowText);
}

// A theme's palette: the theme files' colours as Phazite was built, or the ones replaceThemeColours() put in their place.
Palette getPalette (ThemeName);

// How far a thing among others side by side is lifted from its surface (LiftTint): a mixer strip or a track's header that is
// selected, or one that isn't while the lower panel shows its devices.
enum class Lift
{
    shown,
    selected
};

// A theme's palette for what stands on a lifted surface: the raised surface, the lines and the text on it lighter, all else as
// it is. ui::LookAndFeel draws with it for the components given its lifted look (getLifted()).
Palette getLiftedPalette (ThemeName, Lift);

// A surface lifted so, opaque, what the ink on it reads against; and the edge a lifted thing has in a light theme, whose
// surfaces are near white already, so that it reads 3 to 1 there: none in the others.
juce::Colour getLiftedSurface (juce::Colour surface, ThemeName, Lift);
std::optional<juce::Colour> getLiftEdge (ThemeName, Lift);

// A device family's colour in a theme; none for an instrument, which keeps the accent.
std::optional<juce::Colour> getFamilyColour (DeviceFamily, ThemeName);

// A kind of change's colour in a theme.
juce::Colour getChangeColour (ChangeKind, ThemeName);

// The hue a theme draws a track colour in (a track's, a section's, a version branch's): what every view draws for a palette's
// key, never its exchange colour (model/arrangement/TrackColours.h). ui/theme/TrackHue.h has it by a component's theme.
juce::Colour getTrackHue (TrackColourKey, ThemeName);

// A colour as the model holds one (model/base/RgbColour.h), made a juce::Colour, opaque.
juce::Colour toColour (RgbColour) noexcept;

// A theme's colours, as a theme file gives them (resources/design/<theme>.tokens.json; ui/theme/ThemeFile.h reads one): its
// palette, and its device families', its changes' and its track colours' colours.
struct ThemeColours
{
    Palette palette;
    std::vector<std::pair<DeviceFamily, juce::Colour>> families;
    std::vector<std::pair<ChangeKind, juce::Colour>> changes;
    std::vector<std::pair<TrackColourKey, juce::Colour>> tracks;
};

// Puts a theme's colours in place of the ones Phazite was built with, or puts those back (nullopt): what getPalette(),
// getFamilyColour(), getChangeColour() and getTrackHue() give for the theme from then on, which a LookAndFeel takes at its next
// setTheme().
// For the gallery (src/gallery/), which shows a theme file's colours as it is saved; the app never reads a token file. On
// the message thread.
void replaceThemeColours (ThemeName, std::optional<ThemeColours>);

// The piano roll's keys (ui/pianoroll/PianoRollLanes.cpp), which look like a piano's in every theme: a white key the raised
// surface mixed this far with white, a black key the background mixed this far with black.
inline juce::Colour getWhiteKeyColour (const Palette& p)
{
    return p.surfaceRaised.interpolatedWith (juce::Colours::white, 0.85f);
}

inline juce::Colour getBlackKeyColour (const Palette& p)
{
    return p.background.interpolatedWith (juce::Colours::black, 0.6f);
}

// WCAG 2.2's contrast ratio between two colours, from 1 (none) to 21 (black on white). Text needs at
// least 4.5, and the parts of a control that identify it at least 3.
inline double getContrastRatio (juce::Colour a, juce::Colour b)
{
    const auto luminance = [] (juce::Colour c)
    {
        const auto channel = [] (juce::uint8 value)
        {
            const auto v = value / 255.0;
            return v <= 0.04045 ? v / 12.92 : std::pow ((v + 0.055) / 1.055, 2.4);
        };

        return 0.2126 * channel (c.getRed()) + 0.7152 * channel (c.getGreen()) + 0.0722 * channel (c.getBlue());
    };

    const auto la = luminance (a), lb = luminance (b);
    return (std::max (la, lb) + 0.05) / (std::min (la, lb) + 0.05);
}

// Black or white, whichever reads better on a color: for text on track, clip and section colors.
inline juce::Colour getInkFor (juce::Colour background)
{
    return getContrastRatio (juce::Colours::black, background) >= getContrastRatio (juce::Colours::white, background)
               ? juce::Colours::black
               : juce::Colours::white;
}

// The text colour where it reads on a colour (4.5:1, WCAG 2.2's least for text: 1.4.3), else black or white, whichever reads
// better: a track header's ink, on the surface or a selected header's wash.
inline juce::Colour getInkFor (juce::Colour background, juce::Colour text)
{
    return getContrastRatio (text, background) >= 4.5 ? text : getInkFor (background);
}
} // namespace phazite::ui
