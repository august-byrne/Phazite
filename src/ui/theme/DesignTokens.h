// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's design tokens: the named colours, text sizes and spacings that every component uses
// (docs/design.md, "Design language"). Change the look here rather than in components.
//
// The dark and light themes are VS Code's 2026 Dark and 2026 Light, and the sizes those of its Modern UI (docs/vscode-look.md,
// where each value comes from): VS Code's source is under the MIT licence, whose notice ships next to the app
// (licenses/VSCode.txt). The high contrast theme is Phazite's own.
#pragma once

#include "devices/core/DeviceInfo.h"

#include <juce_graphics/juce_graphics.h>

#include <optional>

namespace phazite::ui
{
enum class ThemeName
{
    dark,
    light,
    highContrast
};

// Each with the colour of VS Code's it is (in the dark theme).
struct Palette
{
    juce::Colour background;       // the song's views, as VS Code's editor: the playlist, the piano roll, the mixer (editor)
    juce::Colour surface;          // the window's frame and the side panels, the browser and the inspector (sideBar, titleBar)
    juce::Colour surfaceRaised;    // what pops up, fields and rulers (menu, editorWidget)
    juce::Colour border;           // the panels' edges and the lines between parts, decorative (surface.border, widget.border)
    juce::Colour controlBorder;    // around a field, a list to pick from and a button that isn't filled (input.border)
    juce::Colour text;             // (foreground)
    juce::Colour textMuted;        // secondary text, still readable (descriptionForeground)
    juce::Colour textBright;       // on a selected row, and the activity bar's view that shows (list.activeSelectionForeground)
    juce::Colour accent;           // the main button and what is switched on (button.background)
    juce::Colour textOnAccent;     // (button.foreground)
    juce::Colour focus;            // the keyboard focus's outline, and a menu's highlighted item (focusBorder, menu.selectionBorder)
    juce::Colour hover;            // a wash under the pointer, translucent (list.hoverBackground)
    juce::Colour selected;         // a wash behind what is selected, translucent (list.activeSelectionBackground)
    juce::Colour selectedInactive; // the tab that shows, and the activity bar's view (list.inactiveSelectionBackground)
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

inline Palette getPalette (ThemeName theme)
{
    using juce::Colour;

    switch (theme)
    {
        case ThemeName::light:
            return { .background = Colour (0xffffffff),
                     .surface = Colour (0xfffafafd),
                     .surfaceRaised = Colour (0xfff0f0f3),
                     .border = Colour (0xffe4e5e6),
                     .controlBorder = Colour (0xffd8d8d8),
                     .text = Colour (0xff202020),
                     .textMuted = Colour (0xff606060),
                     .textBright = Colour (0xff202020),
                     .accent = Colour (0xff0069cc),
                     .textOnAccent = Colour (0xffffffff),
                     .focus = Colour (0xff0069cc),
                     .hover = Colour (0x14000000),
                     .selected = Colour (0x25000000),
                     .selectedInactive = Colour (0xffe7e7e8),
                     .scrollThumb = Colour (0xc0646464),
                     .indentGuide = Colour (0xffa9a9a9),
                     .warning = Colour (0xff895503),
                     .danger = Colour (0xffad0707),
                     .loop = Colour (0xff1a7f5a),
                     .modulation = Colour (0xff7b3fd4),
                     .frozen = Colour (0xff2b8fd6),
                     .boost = Colour (0xff1e7d3c),
                     .playing = Colour (0xff1f8a43),
                     .soloed = Colour (0xffb07d00),
                     .heading = Colour (0xff1f1f1f),
                     .modified = Colour (0x66bb8009),
                     .panelBorder = Colour (0xfff0f1f2),
                     .toolbarHover = Colour (0x1f000000),
                     .toolbarActive = Colour (0xffd6d6d8),
                     .settingsField = Colour (0xffffffff),
                     .settingsFieldBorder = Colour (0xffcecece),
                     .settingsDropdown = Colour (0xffffffff),
                     .settingsDropdownBorder = Colour (0xffcecece),
                     .checkbox = Colour (0xffeaeaea),
                     .checkboxBorder = Colour (0xff868686),
                     .checkboxTick = Colour (0xff606060) };

        case ThemeName::highContrast:
            return { .background = Colour (0xff000000),
                     .surface = Colour (0xff000000),
                     .surfaceRaised = Colour (0xff1a1a1a),
                     .border = Colour (0xffffffff),
                     .controlBorder = Colour (0xffffffff),
                     .text = Colour (0xffffffff),
                     .textMuted = Colour (0xffe6e6e6),
                     .textBright = Colour (0xffffffff),
                     .accent = Colour (0xffffd400),
                     .textOnAccent = Colour (0xff000000),
                     .focus = Colour (0xffffd400),
                     .hover = Colour (0x33ffffff),
                     .selected = Colour (0x4dffffff),
                     .selectedInactive = Colour (0xff333333),
                     .scrollThumb = Colour (0x99ffffff),
                     .indentGuide = Colour (0xffe6e6e6),
                     .warning = Colour (0xffffb000),
                     .danger = Colour (0xffff6b6b),
                     .loop = Colour (0xff00ff9c),
                     .modulation = Colour (0xffff5cff),
                     .frozen = Colour (0xff00e5ff),
                     .boost = Colour (0xff3dff7a),
                     .playing = Colour (0xff3dff7a),
                     .soloed = Colour (0xffffe14d),
                     .heading = Colour (0xffffffff),
                     .modified = Colour (0xffffd400),
                     .panelBorder = Colour (0xffffffff),
                     .toolbarHover = Colour (0x33ffffff),
                     .toolbarActive = Colour (0x4dffffff),
                     .settingsField = Colour (0xff000000),
                     .settingsFieldBorder = Colour (0xffffffff),
                     .settingsDropdown = Colour (0xff000000),
                     .settingsDropdownBorder = Colour (0xffffffff),
                     .checkbox = Colour (0xff1a1a1a),
                     .checkboxBorder = Colour (0xffffffff),
                     .checkboxTick = Colour (0xffffffff) };

        case ThemeName::dark:
        default:
            return { .background = Colour (0xff121314),
                     .surface = Colour (0xff191a1b),
                     .surfaceRaised = Colour (0xff202122),
                     .border = Colour (0xff2a2b2c),
                     .controlBorder = Colour (0xff333536),
                     .text = Colour (0xffbfbfbf),
                     .textMuted = Colour (0xff8c8c8c),
                     .textBright = Colour (0xffededed),
                     .accent = Colour (0xff297aa0),
                     .textOnAccent = Colour (0xffffffff),
                     .focus = Colour (0xff3994bc),
                     .hover = Colour (0x14ffffff),
                     .selected = Colour (0x22ffffff),
                     .selectedInactive = Colour (0xff2c2d2e),
                     .scrollThumb = Colour (0x85a8a9aa),
                     .indentGuide = Colour (0xff585858),
                     .warning = Colour (0xffe5ba7d),
                     .danger = Colour (0xfff48771),
                     .loop = Colour (0xff3fbf8f),
                     .modulation = Colour (0xffb48cff),
                     .frozen = Colour (0xffa8dcff),
                     .boost = Colour (0xff6fdc8c),
                     .playing = Colour (0xff4fd47c),
                     .soloed = Colour (0xfff7c948),
                     .heading = Colour (0xffffffff),
                     .modified = Colour (0x66bb8009),
                     .panelBorder = Colour (0xff2a2b2c),
                     .toolbarHover = Colour (0x505a5d5e),
                     .toolbarActive = Colour (0x33ffffff),
                     .settingsField = Colour (0xff191a1b),
                     .settingsFieldBorder = Colour (0xff333536),
                     .settingsDropdown = Colour (0xff313131),
                     .settingsDropdownBorder = Colour (0xff3c3c3c),
                     .checkbox = Colour (0xff242526),
                     .checkboxBorder = Colour (0xff707070),
                     .checkboxTick = Colour (0xff8c8c8c) };
    }
}

// Text sizes at 100 % scale (JUCE font heights, in pixels), as VS Code's: its body text (fontSize.body1), its labels, menus and
// status bar (fontSize.label1) and its badges' counts (fontSize.label3). Two weights, regular and semibold (Inter's
// SemiBold, what a bold font is), as VS Code's.
namespace TextSize
{
    inline constexpr float small = 12.0f;
    inline constexpr float body = 13.0f;
    inline constexpr float title = 16.0f;
    inline constexpr float heading = 20.0f;
    inline constexpr float badge = 10.0f; // a count in a badge, such as the activity bar's
} // namespace TextSize

// Spacing, on a 4-pixel grid.
namespace Space
{
    inline constexpr int xs = 4;
    inline constexpr int s = 8;
    inline constexpr int m = 12;
    inline constexpr int l = 16;
    inline constexpr int xl = 24;
} // namespace Space

inline constexpr int controlHeight = 28;

// How thick an icon's lines are, in pixels, at whatever size it is drawn (ui::drawIconWithin()): 1.45, what a full-size
// icon's lines have in a 16-pixel box as Lucide draws them (2 of the 22 units its drawings take), so that the activity
// bar's big icons, a tool's and a clip tag's small ones weigh the same.
inline constexpr float iconLineWeight = 2.0f * 16.0f / 22.0f;

// The colour an icon's drawing is in as createIcon() makes it (ui/theme/Icons.h), in every theme: Lucide draws in
// "currentColor", which JUCE reads as black. A tint replaces it (juce::Drawable::replaceColour()), so whatever tints a
// drawing keeps the colour the drawing is in now, starting from this one (the colour, as juce::Colour takes it).
inline constexpr juce::uint32 madeIconColour = 0xff000000;

// What a mask is drawn in: an image of one channel (juce::Image::SingleChannel), which keeps only how much of each pixel a
// drawing covers and is filled in a colour of the theme's where it is drawn, as a clip's waveform is
// (ui/playlist/ClipWaveform.cpp). Wholly opaque, as juce::Colour takes it.
inline constexpr juce::uint32 maskColour = 0xffffffff;

// What an empty view says in its middle, as the playlist does while the song has no tracks: no wider than a paragraph
// reads easily.
inline constexpr int emptyHintWidth = 400;

// Corners, as VS Code's: a control's, a button's, a field's, a row's or a tab's (cornerRadius.small); a menu's items
// (cornerRadius.medium); and the panels' cards and what pops up, menus, lists and tooltips (cornerRadius.large).
inline constexpr float cornerRadius = 4.0f;
inline constexpr float itemCornerRadius = 6.0f;
inline constexpr float cardCornerRadius = 8.0f;

// A scroll bar, as VS Code's Modern UI's: so wide, its thumb rounded and no track behind it; the thumb's colour
// (Palette::scrollThumb) this much more opaque under the pointer and while it is dragged.
namespace ScrollTint
{
    inline constexpr int width = 8;
    inline constexpr float hoverAlpha = 1.08f, dragAlpha = 1.17f;

    // One over what it scrolls, as the playlist's rows' is (as FL Studio's): so wide, its thumb this much fainter, over a track
    // in the text colour this opaque; shown while the pointer is over its editor, and for so long after it leaves, fading
    // in and out over so long (milliseconds; ui/components/ScrollBarFade.h), a step at each of so many frames a second, and
    // looked at so many times a second while it shows (the owner, 2026-11-07: "a bit wider, and slightly more opaque").
    inline constexpr int overlayWidth = 10;
    inline constexpr float overlayThumb = 0.85f, overlayTrack = 0.08f;
    inline constexpr double fadeHoldMs = 1500.0, fadeInMs = 100.0, fadeOutMs = 300.0;
    inline constexpr int fadeFramesPerSecond = 60, fadeChecksPerSecond = 4;
} // namespace ScrollTint

// The overview of the whole time line along the playlist's and the piano roll's time bars (ui/timeline/TimelineOverview.cpp:
// TimelineOverview): its marks, the clips or the notes, this opaque, muted ones this, under the see-through thumb of
// the part in view, in the text colour this opaque, brighter under the pointer, and its edge (stronger since 2026-11-07, the
// owner: it "could also do to be a bit more visible").
namespace OverviewTint
{
    inline constexpr float clip = 0.85f, muted = 0.3f;
    inline constexpr float thumb = 0.2f, thumbLit = 0.3f, thumbEdge = 0.55f;
} // namespace OverviewTint

// A list's rows, as VS Code's: so tall, and their hover and selection washes inset this far from the list's sides, rounded
// (cornerRadius).
namespace ListRow
{
    inline constexpr int height = 22;
    inline constexpr float inset = 4.0f;
    inline constexpr float inactiveGuide = 0.4f; // a tree's other indent guides, shown while the pointer is over it (an alpha)
} // namespace ListRow

// The views of a side panel (the browser, Source Control), as VS Code's Modern UI lays out its side bar's views (docs/
// vscode-look.md): the title along the top (ui/components/ViewTitle.h), so tall, its name this far from the panel's edge, its
// actions so big, so far apart and the last so far from the edge; a section's header, as a pane's (the Graph's), so tall, its
// chevron and its title this far in, under a line inset this far at each end; a tree's rows: the first level's chevron this
// far in, each level this much further, a chevron so big, and the text (or an icon, then the text) this far after a chevron
// or an icon, what a heading is about this far after its name; an action on a row or a heading this wide, and a count's
// badge so tall (ui/components/SectionHeader.h); and the fields and buttons at the top (the commit's message and Commit, the
// search), this far from the panel's sides, in rows so tall, themselves so tall.
namespace SideBar
{
    inline constexpr int titleHeight = 32, titleInset = 12, titlePadding = 4;
    inline constexpr int actionSize = 22, actionGap = 4;
    inline constexpr int paneHeaderHeight = 28, paneChevron = 10, paneText = 28, paneLineInset = 8;
    inline constexpr int rowChevron = 12, indent = 8, chevronSize = 16, gap = 6, detailGap = 10;
    inline constexpr int rowActionWidth = 22;
    inline constexpr float badgeHeight = 16.0f;
    inline constexpr int fieldLeft = 12, fieldRight = 8;
    inline constexpr int inputRowHeight = 34, buttonRowHeight = 36, controlHeight = 26;
} // namespace SideBar

// The browser's filters (ui/browser/FilterBar.h), as VS Code's filter tags: a chip for each, so tall and round, its name this
// far from its ends, the x of one that is set so big, the chips so far apart in a row and between rows (four fit the side
// panel's width at first, 2026-11-07); one that is set washed in the accent this opaque.
namespace FilterChipTint
{
    inline constexpr int height = 22, textInset = 6, iconSize = 10, gap = 3;
    inline constexpr float corner = 11.0f, setFill = 0.22f;
} // namespace FilterChipTint

// Swap in the browser (docs/design.md, section 11): over the tree while a sound or a preset is tried in place, a strip so
// tall, washed in the accent this opaque, its text and buttons this far from its sides and so tall.
namespace SwapTint
{
    inline constexpr int height = 56, inset = 8, buttonHeight = 22, buttonWidth = 72;
    inline constexpr float fill = 0.16f;
} // namespace SwapTint

// Tabs, as VS Code's panels' in its Modern UI (the settings' and a list's of choices): pills so tall in the middle of the bar,
// so far apart, their names this far from their ends. A view area's tabs (ui/shell/Panels.h) are VS Code's editor tabs
// instead, as wide: each as tall as the bar, the one that shows on the view's own background (the editor's), joined to the
// view under it, with a line in the accent this thick along its top (tab.activeBorderTop); the others on the bar's, their
// names quieter. A device editor's pages' tabs (ui/devices/DeviceLayout.h) are pills, smaller.
namespace TabTint
{
    inline constexpr float pillHeight = 24.0f, pillInset = 2.0f, activeLine = 1.0f;
    inline constexpr int textInset = 10;
    inline constexpr float pagePillHeight = 20.0f;
    inline constexpr int pageTextInset = 8;
    inline constexpr float pageMoreIcon = 14.0f; // a pages' bar's More tab (ui/devices/DeviceLayout.h): its icon, so big

    // The tab of the editor that the time line's commands act on (the one used last; ui/timeline/TimelineEditor.h): a line this
    // thick in the accent colour along its pill's foot, so far in from the pill's ends.
    inline constexpr float inUseLine = 2.0f, inUseInset = 8.0f;
} // namespace TabTint

// A view's controls in its area's tab row, right of its tabs (ui/components/ToolRow.h), as Bitwig 6 puts each panel's tools
// at its top and VS Code an editor's actions beside its tabs: each button so big, square (a tool's, the snap's, the More
// button), so far from the next, a group (the grid, the tools, Follow) this much further from the one before; and the room
// between the tabs and the row, with a hairline in its middle in the border colour, so wide, as tall as the row less this
// much at each end, which tells the tools from the tabs.
namespace ToolRowTint
{
    inline constexpr int button = 24, gap = 2, groupGap = 10, fromTabs = 12;
    inline constexpr int divider = 1, dividerInset = Space::s;
} // namespace ToolRowTint

// A row's button that names what is chosen and opens its menu (ui/components/ToolRow.h: RowMenuButton, the grid's, the
// piano roll's key and chord stamp): its menu's arrow, in a frame so big (ui::drawIconWithin()), so far from its text.
namespace RowMenuButtonTint
{
    inline constexpr float arrowSize = 12.0f;
    inline constexpr int arrowGap = 4;
} // namespace RowMenuButtonTint

// A shortcut's keys as VS Code's command search shows them (drawKeyCaps()): each in a little box with these corners, so tall,
// its text so big and so far from its ends, the boxes so far apart; filled in the muted text colour this opaque, outlined in
// the control border.
namespace KeyCap
{
    inline constexpr float corner = 3.0f, height = 18.0f, textSize = 11.0f, padding = 5.0f, gap = 3.0f;
    inline constexpr float fill = 0.17f;
} // namespace KeyCap

// The shortcuts editor (ui/shell/ShortcutsEditor.h), as VS Code's Keyboard Shortcuts editor: a row's pencil so big at its
// left; the command's column this share of the rest, the key's what is left beside the source's, so wide; the record button
// so wide beside the search; the lines of help under the list so many; and the card that asks for a key so wide, so far
// inside, over the editor washed in its background this opaque. The keymap's list at the top so wide, after its label.
namespace ShortcutsTint
{
    inline constexpr int pencil = 16, sourceWidth = 96, recordWidth = 32, helpLines = 3;
    inline constexpr float commandShare = 0.55f;
    inline constexpr int captureWidth = 440, captureInset = 16;
    inline constexpr float scrim = 0.7f;
    inline constexpr int keymapLabelWidth = 80, keymapBoxWidth = 220;
} // namespace ShortcutsTint

// A modal card over the main window (ui/components/ModalCard.h), as VS Code's modal editor, which its Settings open in
// (modalEditorPart.css and .ts; docs/vscode-look.md): the whole window under black this opaque, in every theme (the colour,
// as juce::Colour takes it), with no blur; the card this share of the window's width and of its height under the title bar,
// at most so wide and so tall, centred in the whole window but never over its title bar; maximized, the window's width less
// this much, and its height under the title bar less as much or the title bar's height, whichever is more. The card rounded
// (cardCornerRadius), edged 1 px in the border colour (editorWidget.border), over a shadow this dark and this wide around it
// (--vscode-shadow-xl: 0 0 20px), its body on the editor's background; its header so tall over a 1 px line in the panel
// border's colour (titleBar.border), on the title bar's colour, padded so at its left and right; its icon so big and this far
// from its title, which is TextSize::small, semibold, in the title bar's text colour (the muted text); its buttons so big,
// so far apart, rounded (itemCornerRadius).
namespace ModalTint
{
    inline constexpr juce::uint32 backdrop = 0x80000000, shadow = 0x26000000;
    inline constexpr int shadowRadius = 20;
    inline constexpr float share = 0.8f;
    inline constexpr int maximumWidth = 1400, maximumHeight = 900, maximizedMargin = 16;
    inline constexpr int headerHeight = 32, headerLeft = 10, headerRight = 8, iconGap = 6;
    inline constexpr float iconSize = 16.0f;
    inline constexpr int buttonSize = 22, buttonGap = 4;
} // namespace ModalTint

// The Settings (ui/shell/SettingsPanel.h), as VS Code's Settings editor (settingsEditor2.css, settingsEditor2.ts,
// tocTree.ts, settingsEditorColorRegistry.ts; docs/vscode-look.md), in the modal card (ModalTint), on the editor's background:
// - the header: the search field so far from the top and the sides, as tall as VS Code's input boxes, and a line in the panel
//   border's colour this far under it, the body this far under the line; at the field's right end, inside it, its count while
//   it searches ("N Settings Found") so big in the muted text colour, this far before its buttons (its badge's padding and
//   margin), raised by this much (its widget's padding-bottom), and the buttons (Clear and Filter), each so big, the last this
//   far inside the field's edge and top;
// - the table of contents so wide at the left as it starts, at least so wide, its entries sideInset from the card's edge, its
//   rows so tall, the others' names at this much of the text colour, the one under the pointer the heading colour at this much,
//   a group's count while searching at this much; the Shortcuts entry set apart below a line this far from the entries above
//   (Phazite's own); the list beside it at least so wide, a 1 px line in the panel border's colour between them, which a drag
//   moves (the sash); narrower than both at their least, the table of contents hides and the rows' contents start this far in;
// - a group's title so big, semibold, this far inside its row, its left this far in, its line so tall (the row 42 px tall),
//   the text in the middle of the row's first line (lineHeight);
// - a setting's row: its contents this far inside the list's sides, padded so (top, sides, bottom; a switch's bottom more, as
//   its sentence is beside its tick box), its group and its name ("Audio: Driver") this far over its description, the group
//   at this much of the heading colour, lines so tall, the description at this much of the text colour (VS Code's foreground
//   at 90 %), the control this far under the description and so tall, a list to pick from so wide, a number field so wide, a
//   tick box this far before its sentence; washed in list.hoverBackground at this much under the pointer and this much while it
//   is the row focused last, outlined then in the focus colour while the keyboard is in the list;
// - the modified line so wide, this far from the contents' left, from this far below its top to this far above its foot (a
//   switch's further up);
// - the gear that opens a row's menu: so big, this far down, in the gutter left of the contents;
// - "No Settings Found" this far under the header's line.
namespace SettingsTint
{
    inline constexpr int headerTop = 14, sideInset = 24, searchHeight = 26, lineGap = 10, bodyTop = 14;
    inline constexpr float countTextSize = 11.0f;
    inline constexpr int countGap = 6, countRaise = 3, searchButtonSize = 22, searchButtonInset = 2;
    inline constexpr int tocWidth = 200, tocMinimumWidth = 100, listMinimumWidth = 500, narrowRowInset = 33;
    inline constexpr int tocRowHeight = ListRow::height, tocSeparator = Space::s;
    inline constexpr float tocOtherAlpha = 0.9f, tocHoverAlpha = 0.7f, tocCountAlpha = 0.8f;
    inline constexpr float groupTitleSize = 26.0f;
    inline constexpr int groupTitlePadding = 10, groupTitleLeft = 15, groupTitleLine = 22;
    inline constexpr int rowInset = 24, padTop = 12, padSide = 14, padBottom = 18, switchPadBottom = 26;
    inline constexpr int titleGap = 2, lineHeight = 18, valueGap = 9, controlHeight = 26;
    inline constexpr int choiceWidth = 320, numberWidth = 200, tickGap = 9;
    inline constexpr float groupAlpha = 0.9f, descriptionAlpha = 0.9f, hoverWash = 0.3f, focusWash = 0.6f;
    inline constexpr float disabledAlpha = 0.5f; // a row whose command can't run now: its words, as a disabled control's
    inline constexpr int modifiedWidth = 2, modifiedLeft = 5, modifiedTop = 15, modifiedBottom = 18, switchModifiedBottom = 23;
    inline constexpr int gearSize = 22, gearTop = 8;
    inline constexpr int noResultsTop = 20;
} // namespace SettingsTint

// The main window's bars and panels (ui/shell/AppShell.h, PanelLayout.h, TitleBar.h, StatusBar.h).
namespace Shell
{
    inline constexpr int titleBarHeight = 35; // the menus, Undo and Redo, the command search and the panels' switches

    // Play, record, the tempo and the master level (ui/shell/TopBar.h): a row of controls right under the title bar's, and this
    // much room under it, which with the cards' gap leaves as much room between it and the panels' cards as shows between the
    // title bar's names and icons and it (the owner, 2026-11-07: centred in 44 pixels, it showed more room above than below).
    inline constexpr int transportBarHeight = controlHeight + Space::s;

    // Its controls in groups (play, record and capture; the loop and the metronome; the tempo and the time signature; where
    // the playhead is; A/B; the master's meter and volume; the computer keyboard), so far apart in a group and the groups so
    // far apart; each button with an icon so wide (one with text as wide as its text), and the options arrow joined to Record
    // and to the metronome, as one control with it, so wide.
    inline constexpr int transportGap = Space::xs, transportGroupGap = Space::m;
    inline constexpr int transportButtonWidth = 36, transportArrowWidth = 18;

    // Its controls with text, each as wide as its text needs: the tempo ("120 BPM"), the time signature, where the playhead
    // is ("100.4.4") and its time ("12:34.5"), A/B, the master's meter (its bar so tall) and volume, and the computer keyboard
    // ("C#4", "Off").
    inline constexpr int transportTempoWidth = 96, transportTimeSignatureWidth = 52, transportPositionWidth = 84;
    inline constexpr int transportTimeWidth = 72, transportCompareWidth = 44, transportMeterWidth = 64, transportMeterHeight = 12;
    inline constexpr int transportVolumeWidth = 120, transportKeyboardWidth = 76;
    inline constexpr int tempoStretchWidth = 320; // what a tempo change stretches, under the tempo field as it changes
    inline constexpr int tempoStretchSeconds = 4; // how long that stays once the tempo stops changing

    // Whether the project is saved, the selection, the hints, the audio output...: as VS Code's status bar, its items so
    // tall in the middle of it, each lit under the pointer in the hover wash, rounded; an item's icon before its text so big
    // (Low Latency's, which is lit in the accent while on).
    inline constexpr int statusBarHeight = 28, statusItemHeight = 22, statusIconSize = 14;

    // As VS Code's Modern UI lays out its parts: each panel a card, rounded (cardCornerRadius) and outlined in the border
    // colour, so far apart and from the window's sides and foot, on the window's frame (the surface).
    inline constexpr int cardGap = 4;

    // The title bar's parts: the window's buttons, as wide as Windows 11's, with their glyphs, Close red under the pointer as
    // VS Code's (in every theme); the command search, as wide as it can be in the middle and as tall as VS Code's command
    // center; the project's name at its widest; the
    // panels' switches, a little window with the panel's part filled while it shows; and how faint the bar's text goes while
    // another window is in front. The window's edges resize it within this band.
    inline constexpr int windowButtonWidth = 46;
    inline constexpr float windowGlyphSize = 10.0f;
    inline constexpr juce::uint32 closeButtonColour = 0xe6e81123, closeButtonText = 0xffffffff;
    inline constexpr int searchMinimumWidth = 240, searchMaximumWidth = 520, searchIconSize = 14, searchHeight = 22;
    inline constexpr int projectNameWidth = 200;
    inline constexpr float panelSwitchWidth = 16.0f, panelSwitchHeight = 12.0f, panelSwitchCorner = 2.0f;
    inline constexpr float panelSwitchSideShare = 0.35f, panelSwitchBottomShare = 0.4f; // of the little window, the panel's part
    inline constexpr float inactiveAlpha = 0.6f;

    // Phazite's logo at the title bar's left end, as VS Code's is at its: in a slot as wide as the bar is tall, so big in its
    // middle. And the window's icon, where the system takes it from the window (Linux), so many pixels across.
    inline constexpr int logoSlotWidth = 35, logoSize = 16;
    inline constexpr int windowIconSize = 128;

    inline constexpr int resizeBand = 5; // along the top and the title bar's sides
    inline constexpr int edgeInset = 8;  // the panels keep out of the band along a restored window's sides, which resizes it

    // The status bar's CPU in the warning colour from here, in percent: the sound is close to breaking up.
    inline constexpr int busyCpuPercent = 80;

    // The status bar's bar of how far clips being stretched in the background have come; and the least room its items leave
    // the hints, which drop the least needed items rather than shrink below it.
    inline constexpr int statusProgressWidth = 80, statusProgressHeight = 6;
    inline constexpr int statusHintsMinimumWidth = 240;

    inline constexpr int dividerSize = cardGap; // between panels, dragged to size them
    inline constexpr int dividerGrab = 2;       // and taking drags this far into the cards beside it (PanelDivider::place())
    inline constexpr float dividerLit = 0.5f;   // the focus colour's alpha on a divider under the pointer

    // A divider dragged until its panel would be smaller than this part of the least it shrinks to closes the panel, as
    // VS Code's sashes close its side bar and panel (at half their least); dragged back before the drag ends, it opens again.
    inline constexpr double dividerSnap = 0.5;

    // The buttons in the lower panel's top right corner: maximize, a window of its own and hide; and what they take of it,
    // with their margins, so that what is there leaves them room.
    inline constexpr int panelButtonSize = 26, panelCornerButtons = 3;

    constexpr int getPanelCornerWidth (int buttons)
    {
        return buttons * panelButtonSize + buttons * (Space::xs / 2);
    }

    inline constexpr int minimumLeftPanelWidth = 160, maximumLeftPanelWidth = 480, leftPanelWidth = 240; // the browser or the versions

    // The activity bar along the window's left edge (ui/shell/ActivityBar.h), as VS Code's Modern UI's: its width, its items'
    // height and the room between them, their icons, and the rounded box behind the icon of the view that shows and under
    // the pointer; and the badge on the Source Control icon with how many changes the song has since its last commit, up to
    // the most it counts ("99+" past it).
    inline constexpr int activityBarWidth = 44, activityItemHeight = 36, activityItemGap = 8, activityIconSize = 24;
    inline constexpr float activityBoxSize = 32.0f;
    inline constexpr float activityBadgeHeight = 16.0f;
    inline constexpr int activityBadgeMost = 99;
    inline constexpr int minimumInspectorWidth = 180, maximumInspectorWidth = 420, inspectorWidth = 260;
    inline constexpr int minimumCentreWidth = 300, minimumCentreHeight = 120; // the song's views, and the editor dock
    inline constexpr int minimumAreaWidth = 240; // an area of views beside another in a row of the centre (ui/shell/Panels.h)
    inline constexpr double minimumEditorShare = 0.1, maximumEditorShare = 0.85, editorShare = 0.45; // of the centre's height
    inline constexpr double mixEditorShare = 0.4; // in the Mix layout, which gives the mixer more
} // namespace Shell

// Each family of built-in device's colour (its description says its family: devices::DeviceFamily; ui/devices/DeviceTint.h), so
// that each has a character of its own and its kind shows at a glance: the dynamics warm, the EQ and the filter cyan, the
// saturator and Age red, the delay and the reverb blue, Motion green, Stereo teal and the vocoder pink; instruments keep the
// accent. Each is at least 3:1 against the surface in every theme, and apart from the modulation colour, which rings their knobs.
using DeviceFamily = devices::DeviceFamily;

inline std::optional<juce::Colour> getFamilyColour (DeviceFamily family, ThemeName theme)
{
    const auto pick = [theme] (juce::uint32 dark, juce::uint32 light, juce::uint32 highContrast)
    {
        return juce::Colour (theme == ThemeName::light ? light : theme == ThemeName::highContrast ? highContrast : dark);
    };

    // clang-format off
    switch (family)
    {   //                                    dark        light       high contrast
        case DeviceFamily::dynamics: return pick (0xffff9a5c, 0xffb4501c, 0xffffa05a);
        case DeviceFamily::tone:     return pick (0xff3ecbe0, 0xff00708a, 0xff2fe6ff);
        case DeviceFamily::drive:    return pick (0xffff5f73, 0xffc42540, 0xffff6b80);
        case DeviceFamily::space:    return pick (0xff6fa8ff, 0xff2f5fd0, 0xff7fb2ff);
        case DeviceFamily::motion:   return pick (0xff5fd38d, 0xff3b7d12, 0xff4dff9a);
        case DeviceFamily::stereo:   return pick (0xff26d4a8, 0xff0b7d64, 0xff2bffc8);
        case DeviceFamily::voice:    return pick (0xffff7fd0, 0xffb3317d, 0xffff7fb8);
        case DeviceFamily::instrument:
        default:                     return std::nullopt;
    }
    // clang-format on
}

// The Source Control view (ui/versions/VersionsView.h): its rows, and the graph, a line for each branch in its color with a
// dot for each of its commits.
namespace History
{
    inline constexpr int changeRowHeight = ListRow::height, versionRowHeight = 30, noteHeight = 52;
    inline constexpr int laneWidth = 12; // a branch's line's column
    inline constexpr float dotSize = 8.0f, lineWidth = 2.0f;
    inline constexpr int buttonWidth = 72; // Done, Merge and Cancel, at their widest
    inline constexpr int playWidth = 20;   // a version's play mark's column, while any has a bounce
    inline constexpr float playSize = 8.0f;

    // As VS Code's Source Control view lays out its parts (SideBar): the message, at most so many lines tall as it grows;
    // Commit across the view with its menu's part at its right end; a section's count's badge; and a change's row, one level
    // into its group: its icon where a chevron would be, its name and what changed after it, its actions under the pointer and
    // its letter (U, A, M, D, C) at its end, so big.
    inline constexpr int messageLines = 6;
    inline constexpr int saveMenuWidth = 28;
    inline constexpr float rowIconSize = 14.0f;
    inline constexpr int rowIcon = SideBar::rowChevron + SideBar::indent, rowText = rowIcon + SideBar::chevronSize + SideBar::gap;
    inline constexpr int actionWidth = SideBar::rowActionWidth, letterWidth = 16;
    inline constexpr float letterSize = 11.0f;
    inline constexpr float branchBadgeAlpha = 0.25f;      // a branch's color behind its name on its last commit, in the graph
    inline constexpr float strikethroughThickness = 1.0f; // through the name of what was taken away
} // namespace History

// The changes since a commit (ui/versions/VersionsView.h), as VS Code colors what git finds changed: what was added green,
// what changed amber, what was taken away red, its letter beside each, so that color is never the only sign. VS Code's 2026
// Dark and 2026 Light colors (gitDecoration.*), and High Contrast's.
enum class ChangeKind
{
    added,
    changed,
    removed
};

inline juce::Colour getChangeColour (ChangeKind kind, ThemeName theme)
{
    const auto pick = [theme] (juce::uint32 dark, juce::uint32 light, juce::uint32 highContrast)
    {
        return juce::Colour (theme == ThemeName::light ? light : theme == ThemeName::highContrast ? highContrast : dark);
    };

    // clang-format off
    switch (kind)
    {   //                                 dark        light       high contrast
        case ChangeKind::added:   return pick (0xff73c991, 0xff587c0c, 0xffa1e3ad);
        case ChangeKind::removed: return pick (0xfff48771, 0xffad0707, 0xffff6b6b);
        case ChangeKind::changed:
        default:                  return pick (0xffe5ba7d, 0xff667309, 0xffe2c08d);
    }
    // clang-format on
}

// What pops up over the window, a menu, a tooltip or a list such as the command search, on frosted glass as VS Code's are
// (ui/theme/Popups.h): what is behind it blurred this much (CSS's blur(12px), a standard deviation), under the popup's own
// colour at this opacity (workbench.modernUIFrostedGlassOpacity's default), the blur worked out at this fraction of the
// screen's resolution, which it hides; solid where it isn't frosted. Rounded (cardCornerRadius), outlined in the border
// colour, over a soft shadow, black in every theme (the colour, as juce::Colour takes it), this wide and dark. A menu as
// VS Code's: at least so wide, its items so tall, each inset from its sides with its own corners (itemCornerRadius), the one
// highlighted in a wash of the focus colour outlined in it, its text and its shortcut, fainter, this far from its ends; its
// separators' rows so tall. And a picker's list (ui/versions/BranchPicker.h): its width, its rows and how many show at once,
// and its icons.
namespace Popup
{
    inline constexpr float frostBlur = 12.0f, frostTint = 0.8f, frostResolution = 0.25f;
    inline constexpr juce::uint32 shadowColour = 0xff000000;
    inline constexpr int shadowRadius = 12;
    inline constexpr float shadowAlpha = 0.36f;
    inline constexpr int menuMinimumWidth = 160, itemHeight = 24, itemInset = 4, itemTextInset = 12, separatorHeight = 9;
    inline constexpr float selectionWash = 0.15f, shortcutAlpha = 0.7f;
    inline constexpr int pickerWidth = 520, pickerRowHeight = 30, pickerRows = 10;
    inline constexpr float pickerIconSize = 16.0f;

    // A tooltip, as VS Code's hovers: its text this far from its edges, its lines at most so long; and so far from the pointer.
    inline constexpr int tooltipPaddingX = 8, tooltipPaddingY = 4, tooltipMaximumWidth = 400, tooltipOffset = 12;
} // namespace Popup

// A button as VS Code's: filled in the accent (the main one, or one switched on), else clear with a border in the control
// border colour, the hover wash over it under the pointer; outlined in the focus colour while it has the keyboard focus, its
// fill this far inside the outline, as VS Code's focus outline is drawn outside the button. A tick box this big, rounded.
namespace ButtonTint
{
    inline constexpr float focusGap = 2.0f;
    inline constexpr float tickBoxSize = 18.0f, tickBoxCorner = 3.0f;
} // namespace ButtonTint

// The knobs of devices' editors, square: a device's main controls large, the rest compact.
inline constexpr int knobSize = 64;
inline constexpr int compactKnobSize = 40;

// How far a drag with Shift held moves a value for each pixel the pointer goes, as a part of a plain drag's: a knob's, a
// fader's and a graph's handle's alike, and a notch of the wheel over a graph's handle.
inline constexpr float fineDragFactor = 0.2f;

// Colours that tell apart the parts of a device's editor, such as the EQ's bands. Each part also shows its number,
// with an outline in the theme's text colour, so that colour is never the only sign.
inline constexpr juce::uint32 partColours[] = { 0xffe5534b, 0xfff0883e, 0xffd4a72c, 0xff57ab5a,
                                                0xff39c5cf, 0xff539bf5, 0xff986ee2, 0xffe275ad };

// A device editor's graph, such as the EQ's: the analyzer's fill and line, the grid, the line at 0 dB and a selected
// part's own curve (alphas), then the curve's width, the dots' radius and the graph's height.
namespace GraphTint
{
    // The corners of a range a graph shades, such as what a filter keeps or how far a flanger sweeps; and of a bar or a mark,
    // such as a filter's ends, a delay's echoes, how far a phaser sweeps or where the correlation is.
    inline constexpr float rangeCorner = 3.0f, markCorner = 2.0f;

    inline constexpr float spectrumFill = 0.14f;
    inline constexpr float spectrumLine = 0.35f;
    inline constexpr float grid = 0.1f;
    inline constexpr float zeroLine = 0.25f;
    inline constexpr float partCurve = 0.25f;
    inline constexpr float partOff = 0.5f; // a part that is off, such as an EQ band's button
    inline constexpr float marker = 0.5f;  // a line that marks a setting, such as a compressor's threshold
    inline constexpr float curveWidth = 2.0f;
    inline constexpr float dotRadius = 8.0f;
    inline constexpr int height = 280;
    inline constexpr int minimumHeight = 120; // the least a graph shrinks to, in a Devices view shorter than its editor
    inline constexpr int minimumWidth = 200;  // and narrows to, in one narrower, before its editor shows its parts in pages
    // Stereo's image narrows further: in the default dock (552 pixels wide) its three columns fit side by side only with the
    // image 184 pixels wide, and at the others' least they would go into pages there.
    inline constexpr int stereoMinimumWidth = 160;
    inline constexpr float levelDotRadius = 5.0f; // a dot that rides a curve at a level, such as a synth's filter at its cutoff
    inline constexpr float curveWash = 0.15f;     // under a dynamics curve, as Maximus shades it
    inline constexpr float heardWash = 0.55f;     // and up to the level its compressor hears, which moves with the sound
    inline constexpr int meterWidth = 12;         // a meter beside a graph, such as how far a compressor turns down
    inline constexpr float padLit = 0.85f;        // how far a drum pad's colour fills it as it plays (partCurve when it doesn't)

    // A point of a picture that a drag moves, such as an envelope's corner, and how near the pointer must come to take one
    // (pixels). A drag with Shift moves it as far as a knob's moves (fineDragFactor).
    inline constexpr float handleRadius = 4.5f;
    inline constexpr float grabDistance = 12.0f;
    inline constexpr float handleOutline = 1.5f; // a hollow handle's, such as a compressor's threshold ring

    // A handle under the pointer, or dragged, lights up as the EQ's dots do: ringed in the text colour, this far outside it
    // and this wide; a line, as wide in the text colour.
    inline constexpr float litGap = 1.0f, litWidth = 2.0f;
} // namespace GraphTint

// How far a button that needs attention, such as one asking for the instrument a track's notes need, is mixed with the
// warning color (as dark as VS Code's warning fields are, so that its text still reads at 4.5:1).
inline constexpr float attentionTint = 0.2f;

// The accent color's alpha behind something selected: a device's slot in the mixer, or a browser row while the browser
// hasn't the keyboard focus.
inline constexpr float selectionWash = 0.3f;

// The playhead (ui/timeline/TimelineEditor.h), in the focus colour, VS Code's light blue, so that it is easy to find: a marker
// at the foot of the ruler, square at the top and coming to a point (its body this tall, its top corners this round), and a
// line this wide from the point down over the time line; and its alpha while it shows the notes being edited playing in a
// linked clip elsewhere in the song, rather than the song's own position.
namespace PlayheadTint
{
    inline constexpr int markerWidth = 12, markerHeight = 12;
    inline constexpr float body = 6.0f, corner = 2.0f, lineWidth = 2.0f;
} // namespace PlayheadTint

inline constexpr float linkedPlayheadAlpha = 0.5f;

// Track colors are saved in projects, so their palette is in the model: phazite::getTrackColours(). A view that shows a track's
// colour where it doesn't know the track (one gone while the view still names it) shows grey, in every theme as the track
// colours are (as juce::Colour takes it).
inline constexpr juce::uint32 unknownTrackColour = 0xff808080;

// How strongly a track's color tints its header: how far the header's surface is mixed with it. The track's clips
// are in its color; its row in the playlist isn't (the owner's choice, 2026-10-16): a selected track's row is only a
// shade lighter, the alpha of the text color over the background. A track that isn't selected while the lower panel shows
// its devices (model/mixer/MixerModel.h: getShownChannel()) is lit between the two, so that the tracks always tell whose
// they are; its mixer strip is washed in the accent so much, a selected one's so much.
namespace TrackTint
{
    inline constexpr float selectedRow = 0.06f;
    inline constexpr float header = 0.3f;
    inline constexpr float shownHeader = 0.4f;
    inline constexpr float selectedHeader = 0.5f;
    inline constexpr float shownStrip = 0.07f;
    inline constexpr float selectedStrip = 0.15f;
} // namespace TrackTint

// A track's header's left edge in the playlist (ui/playlist/TrackHeader.h), and its automation lanes': the strip in its
// color, and how far each folder it is in moves it right, which the folder's rail, as wide as a strip, runs down (pixels).
// A click on the strip opens its colour menu: it takes clicks this wide, into the header beside it, and under the pointer it
// is washed in the bright text colour this much (the owner's UX audit, 2026-11-12: nothing showed the menu was there).
namespace TrackStrip
{
    inline constexpr int width = 8;
    inline constexpr int indent = 12;
    inline constexpr int hitWidth = 16;
    inline constexpr float hoverWash = 0.35f;
} // namespace TrackStrip

// A track's peak bar along its header's right edge (ui/components/PeakBar.h), as FL Studio's playlist shows that a track
// sounds: so wide, as tall as the row; filled in the track's colour, this much brighter, over a trough of it this opaque; a
// clip lit at its top this tall, for so many seconds.
namespace PeakBarTint
{
    inline constexpr int width = 4, clipHeight = 3;
    inline constexpr float brighter = 0.35f, trough = 0.3f, clipSeconds = 2.0f;
} // namespace PeakBarTint

// Tracks dragged in the playlist: the headers of those that move, this opaque while they move (an alpha); the accent line
// where they would go, this thick, from a dot this wide at the depth in folders they would go to; and a folder they would
// go into, outlined in the accent this thick, over a wash of it (an alpha).
namespace TrackDropTint
{
    inline constexpr float moving = 0.45f;
    inline constexpr float line = 2.0f;
    inline constexpr float dot = 7.0f;
    inline constexpr float outline = 2.0f;
    inline constexpr float wash = 0.12f;
} // namespace TrackDropTint

// A clip in the playlist (ui/playlist/ClipComponent.h): its fill, in its track's colour, this opaque, so that the grid and the
// sections' lines behind it show through, as they do through an automation lane (the owner, 2026-11-07; 0.7 at first, then
// "more transparent"), inside an outline of the colour itself (an alpha); and a muted clip, or one on a track that isn't
// heard, all of it but a selected one's outline, this opaque, faint as a folder's row and the overview draw a muted one
// (FolderTint::mutedClip, OverviewTint::muted). Its corners rounded so.
namespace ClipTint
{
    inline constexpr float body = 0.5f;
    inline constexpr float muted = 0.4f;
    inline constexpr float corner = 3.0f;
} // namespace ClipTint

// How a folder's row in the playlist shows its tracks' clips (model/arrangement/PlaylistModel.h: getFolderSummary()): a thin
// lane for each track that holds clips, at most this tall (pixels), between this much room above and below; each clip a bar
// in its track's color (alphas, a muted one fainter), a pixel apart from the next lane's.
namespace FolderTint
{
    inline constexpr float tallestLane = 5.0f;
    inline constexpr int inset = 3;
    inline constexpr float clip = 0.8f, mutedClip = 0.3f;
} // namespace FolderTint

// How a frozen track shows (docs/design.md, section 18; roadmap step 2.11): its clips under a wash of the palette's frozen
// color, with stripes of it across them this far apart (pixels), like frost (alphas); and its frozen devices' controls
// faded to this alpha.
namespace FrozenTint
{
    inline constexpr float frost = 0.28f;
    inline constexpr float stripes = 0.35f;
    inline constexpr float stripeSpacing = 8.0f;
    inline constexpr float stripeWidth = 1.5f;
    inline constexpr float frozenDevice = 0.45f;
} // namespace FrozenTint

// How an automation lane shows under its track (docs/design.md, section 10): its header's surface mixed with the track's
// color, less than the track's header; its background, the panels' surface this opaque over the playlist's, so that
// the grid shows through; the wash under its line, in the track's color; the dashed line where a parameter without
// automation sits (alphas); and its points' radius, a selected point's (filled with the text color and ringed in the
// accent, so that it stands out on a track of any color), its ring's thickness, the radius of the hollow handle that
// bends the line under the mouse, and how near the pointer must come to take a point, a handle or the line (pixels).
namespace LaneTint
{
    inline constexpr float header = 0.15f;
    inline constexpr float background = 0.6f;
    inline constexpr float wash = 0.12f;
    inline constexpr float idleLine = 0.5f;
    inline constexpr float pointRadius = 4.0f;
    inline constexpr float selectedPointRadius = 5.5f;
    inline constexpr float selectedRing = 2.0f;
    inline constexpr float handleRadius = 4.0f;
    inline constexpr float grabDistance = 8.0f;
} // namespace LaneTint

// The ring around a modulated knob (ui::Knob), in the modulation color: how thick its arc is, how far outside the knob's
// edge, the size of the dot where the value is now, and how far inside the edge a drag takes the ring rather than the
// knob (pixels); and how faint it is while its modulators are switched off, as is a modulator's meter (an alpha). While
// a modulator is dragged: how faint the ring is round each knob it could modulate, and how thick it is round the one under
// the pointer, over a wash of the modulation color (alpha).
namespace ModulationRing
{
    inline constexpr float width = 1.5f;
    inline constexpr float offset = 1.0f;
    inline constexpr float dotSize = 3.5f;
    inline constexpr float grabWidth = 3.0f;
    inline constexpr float offAlpha = 0.35f;
    inline constexpr float targetAlpha = 0.5f;
    inline constexpr float dropWidth = 2.5f;
    inline constexpr float dropWash = 0.2f;
    inline constexpr float dash = 2.5f, dashGap = 2.0f; // a device's own modulation (the Synth's matrix), dashed
    inline constexpr float ownInset = 2.0f;             // how far inside the solid ring the dashed one runs, so that both read
} // namespace ModulationRing

// A modulator being dragged by its grip (ui/mixer/StripParts.h): its grip lit in a wash of the modulation colour under
// the pointer and while dragging (alpha); the chip with its name that follows the pointer, its height, and how far right
// of and below the pointer it is, so that the knob under the pointer stays in view (pixels), and how opaque it is; and
// the outline of the slot it is dragged from.
namespace ModulatorDragTint
{
    inline constexpr float gripWash = 0.25f;
    inline constexpr int chipHeight = 20;
    inline constexpr int chipOffsetX = 14, chipOffsetY = 12;
    inline constexpr float chipAlpha = 0.92f;
    inline constexpr float sourceOutline = 1.5f;
} // namespace ModulatorDragTint

// How the song's sections show behind the playlist's tracks, as ghosts: a faint wash of each section's color
// (stronger while it is selected) and a line in it where the section starts (alphas); and a section's block in the
// sections' strip (ui/playlist/SectionsStrip.cpp), its corners rounded so.
namespace SectionTint
{
    inline constexpr float wash = 0.04f;
    inline constexpr float selectedWash = 0.1f;
    inline constexpr float edge = 0.6f;
    inline constexpr float corner = 3.0f;
} // namespace SectionTint

// A note in the piano roll (ui/pianoroll/PianoRollNotes.cpp), its corners rounded so (pixels).
namespace NoteTint
{
    inline constexpr float corner = 2.0f;
} // namespace NoteTint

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

// The piano roll's velocity lane (ui/pianoroll/PianoRollParts.h): each note's stem, this wide, centred on where the note
// starts, with a ball this wide on top, centred on the stem (pixels).
namespace VelocityTint
{
    inline constexpr float stem = 2.0f;
    inline constexpr float ball = 6.0f;
} // namespace VelocityTint

// The piano roll's controller lane (ui/pianoroll/PianoRollParts.h: ControlLaneView): what is under its stepped line, in the
// clip's colour, the clips' wash behind it and their edges (alphas, as the note grid shows them); its line's thickness, the
// dot at each value's start and how far apart values must be to have one, and a program change's line (pixels); the wash
// over what the Delete tool passed (alpha); and the mark on its chooser while the clips hold values it doesn't show (pixels).
namespace ControlLaneTint
{
    inline constexpr float fill = 0.3f;
    inline constexpr float clipWash = 0.06f;
    inline constexpr float clipEdge = 0.6f;
    inline constexpr float line = 1.5f;
    inline constexpr float dot = 5.0f;
    inline constexpr int dotSpacing = 8;
    inline constexpr float programLine = 2.0f;
    inline constexpr float eraseWash = 0.25f;
    inline constexpr float mark = 6.0f;
} // namespace ControlLaneTint

// The piano roll's marks on slide and portamento notes (model/notes/NoteValues.h), in the note's ink at its start: a slide
// note's triangle, pointing on as FL Studio's slide icon does, and a portamento note's rising stroke, each at most this big,
// this far inside the note, the stroke this thick (pixels).
namespace NoteMarkTint
{
    inline constexpr float size = 8.0f;
    inline constexpr float inset = 3.0f;
    inline constexpr float stroke = 1.5f;
} // namespace NoteMarkTint

// How the chord lane shows the song's chords (ui/playlist/ChordLane.h): each a block in a wash of the accent color,
// stronger under the pointer, with a line where it starts, and a line in the warning color where the key changes
// (alphas); the piano roll's wash over the rows of the notes of the chord there (an alpha of the accent color); the
// lane's height, the sections band's (it shows only while the song has chords: the owner, 2026-11-07), and how near a
// chord's right edge a drag takes the edge (pixels).
namespace ChordTint
{
    inline constexpr float block = 0.16f;
    inline constexpr float hoveredBlock = 0.28f;
    inline constexpr float edge = 0.7f;
    inline constexpr float keyChange = 0.9f;
    inline constexpr float pianoRollRows = 0.1f;
    inline constexpr int laneHeight = 18;
    inline constexpr int grabDistance = 6;
} // namespace ChordTint

// How the tempo lane shows the song's tempo (ui/playlist/TempoLane.h), in the accent color, with points, a bend handle and
// reach as an automation lane's (LaneTint): the wash under its line (an alpha); the lane's height (pixels); and the room it
// keeps above and below the tempos it shows, in beats per minute at least, and as a part of how far apart they are.
namespace TempoTint
{
    inline constexpr float wash = 0.12f;
    inline constexpr int laneHeight = 48;
    inline constexpr double minimumRoom = 5.0;
    inline constexpr double room = 0.15;
} // namespace TempoTint

// How an audio clip's fades show, in the playlist and the audio clip editor: what a fade takes away is shaded black above
// its curve from silence to full volume (alphas), and the curve's thickness; black in every theme (the colour, as juce::Colour
// takes it).
namespace FadeTint
{
    inline constexpr juce::uint32 colour = 0xff000000;
    inline constexpr float shade = 0.3f;
    inline constexpr float curve = 0.6f;
    inline constexpr float curveWidth = 1.5f;
} // namespace FadeTint

// How the audio clip editor shows its clip (ui/audioclip/AudioClipEditor.h): over the panels' background, the clip in a
// wash of its track's color with its audio in that color, and the audio its edges trim off in the muted text color
// (alphas); each edge a bracket, its line (thicker under the pointer) with ticks this long into the clip along its top and
// bottom, and a grip in its middle, which a drag trims; the round handles at its top, which a drag fades, larger under the
// pointer, ringed in the text color; the hollow handle in the middle of each fade's curve, which a drag up or down bends, as
// an automation lane's line bends, filled under the pointer (radii), shown on a fade at least so wide; how far a drag of
// half the clip's height bends a fade, from straight to all the way (a bend of 1); and how near the pointer must come to
// an edge or a handle to take it (pixels).
namespace AudioClipTint
{
    inline constexpr float clipWash = 0.16f;
    inline constexpr float trimmedAudio = 0.35f;
    inline constexpr float edgeWidth = 2.0f, hoveredEdgeWidth = 3.0f;
    inline constexpr float bracketLength = 10.0f;
    inline constexpr int gripWidth = 8;
    inline constexpr int gripHeight = 36;
    inline constexpr float handleRadius = 6.0f, hoveredHandleRadius = 7.5f, handleRing = 1.5f;
    inline constexpr float bendRadius = 5.0f, hoveredBendRadius = 6.5f;
    inline constexpr float minimumBendWidth = 24.0f;
    inline constexpr float bendPerHalfHeight = 1.0f;
    inline constexpr int grabDistance = 8;

    // Warping (docs/design.md, section 7): the strip along the audio's top that holds its warp markers, so tall (pixels); each
    // marker a flag this wide at the strip's foot, in the palette's warning colour (Ableton Live's markers are yellow), with
    // a line down the audio this opaque; the hits found in the audio as ticks so tall at the strip's foot, this opaque.
    inline constexpr int warpStrip = 16;
    inline constexpr float warpFlag = 8.0f;
    inline constexpr float warpLine = 0.7f;
    inline constexpr float hitTick = 5.0f, hitAlpha = 0.6f;
} // namespace AudioClipTint

// A track's arm switch (ui/components/ArmButton.h): its dot, as a part of the button's height, and the dot's outline while
// it is off (pixels); lit, the dot is the danger colour, as record buttons are.
namespace ArmTint
{
    inline constexpr float dot = 0.55f;
    inline constexpr float outline = 1.5f;
} // namespace ArmTint

// What is being recorded, as the playlist draws it growing on each track that records (ui/playlist/PlaylistRecording.cpp),
// as Ableton Live draws a clip as it records: its edge this wide in the danger colour (pixels); its end at the playhead's
// line while that is no further than this past what has come in (pixels: an input comes in a few milliseconds late).
namespace RecordingTint
{
    inline constexpr float edge = 2.0f;
    inline constexpr int reach = 32;
} // namespace RecordingTint

// What shows over the bottom right corner of the window's centre, where VS Code shows its notifications: the lesson card
// (ui/shell/LessonCard.h) and the notices of audio devices plugged in (ui/shell/DeviceNotices.h), one column of cards
// (ui/shell/NoticeCard.h) as wide as this, raised as the popups are (Popup::shadowRadius and shadowAlpha), rounded as the
// panels' cards (cardCornerRadius) and edged in the border colour as both are, so far apart one over another; their buttons
// so wide, a notice's icon so big; and a notice goes by itself once it has shown for so many seconds while Phazite is in
// front and the pointer isn't over it (as long as VS Code shows an information), at most so many at once.
namespace NoticeTint
{
    inline constexpr int width = 380;
    inline constexpr int gap = 8;
    inline constexpr int buttonWidth = 80;
    inline constexpr float iconSize = 16.0f;
    inline constexpr double shownSeconds = 15.0;
    inline constexpr int mostShown = 3;
} // namespace NoticeTint

// The lesson card (ui/shell/LessonCard.h), a notice card as above: the dots of how far the lesson has come; and the ring
// around the control a step is about: its width and how far outside the control (pixels); as a step starts, so many rings
// that spread out this far and fade, over so many seconds, drawn so many times a second; and after, how many times a second
// the card looks whether the control moved and whether the song shows the step done.
namespace LessonTint
{
    inline constexpr float dot = 6.0f;
    inline constexpr float ringWidth = 2.5f, ringGap = 3.0f;
    inline constexpr int pulses = 3;
    inline constexpr float pulseSpread = 10.0f;
    inline constexpr double pulseSeconds = 1.8;
    inline constexpr int pulseFramesPerSecond = 30, checksPerSecond = 4;
} // namespace LessonTint

// A view's tab dragged over one of the two areas (ui/shell/Panels.h): the accent colour's alpha over the area, and the width of
// the line where its tab would go (pixels).
namespace ViewDropTint
{
    inline constexpr float wash = 0.12f;
    inline constexpr float line = 2.0f;
} // namespace ViewDropTint

// A track's mute and solo switch (ui/components/TrackSwitch.h), and every on/off switch, drawn as it is (PowerSwitch.h):
// its light, as a part of the switch's size, with an edge in the background colour that keeps it apart from a track's
// tinted header, and the ring of a muted one's light (its outline, an off switch's too) and of a soloed one's, this far
// outside it (pixels); and how faint the light is while other tracks' solos silence the track, or a switch is disabled
// (an alpha). A switch is this large to click, its light smaller.
namespace SwitchTint
{
    inline constexpr float light = 0.5f;
    inline constexpr float edge = 1.0f;
    inline constexpr float ring = 1.5f, ringGap = 2.0f;
    inline constexpr float silenced = 0.3f;
    inline constexpr int size = 20;
    inline constexpr int trackHitSize = 24; // a track header's mute and solo switch takes clicks this large, its light no larger
    inline constexpr float partOff = 0.45f; // a device's part while its switch is off (PowerSwitch.h), faint
} // namespace SwitchTint

// The decibels along a volume fader's travel in the mixer's strips (ui/components/Controls.h: FaderScale), as consoles print
// them and Pro Tools draws them beside its faders (the owner, 2026-11-07): at these levels, and silence at the bottom, each a
// tick so long towards the fader with its number left of it, so big, in the muted text colour; 0 dB in the text colour with a
// longer tick. The scale is so wide (pixels).
namespace FaderScaleTint
{
    inline constexpr float marks[] = { 6.0f, 0.0f, -6.0f, -12.0f, -18.0f, -24.0f, -36.0f };
    inline constexpr int width = 24, tick = 3, unityTick = 6, gap = 2;
    inline constexpr float textSize = 10.0f;
} // namespace FaderScaleTint

// What a clip in the playlist shows over its notes or its audio (ui/playlist/ClipComponent.h), without a strip of its own: its
// name where that says more than its track's header does (its own name, a sample's, a take), in a tag at its top left, and
// marks at its top right (an alias's link, the metronome of a sample that follows the tempo), each tag in the clip's colour, so
// tall, its text and icons so far inside it and so big, kept in view as the clip scrolls past the playlist's edges; none on a
// clip shorter than this (pixels; 2026-11-07, the owner: the name strip repeated the track's name over every clip).
namespace ClipLabelTint
{
    inline constexpr int height = 16, inset = 4, iconSize = 12, iconGap = 2, margin = 2;
    inline constexpr int minimumClipHeight = 24;
    inline constexpr float corner = 3.0f;
} // namespace ClipLabelTint

// An audio clip in the playlist while its render is being made (roadmap step 2.18), silent until then: its waveform faint
// (alpha), and a bar along its bottom edge of how far the render has come, over a track of the same ink (alpha, height).
namespace RenderingTint
{
    inline constexpr float waveform = 0.3f;
    inline constexpr float barTrack = 0.25f;
    inline constexpr float barHeight = 3.0f;
} // namespace RenderingTint

// How the loop shows in a ruler: its lane along the top, which a drag loops, in the hover wash under the pointer and
// otherwise as the rest of the ruler, a bar of the loop color in that lane over the part that loops, and a wash of it below
// (alphas); the lane's height, and how near the loop's edge a press takes the edge (pixels): 8 and 4 until the owner's UX
// audit (2026-11-12) made them easier to take.
namespace LoopTint
{
    inline constexpr float bar = 0.9f;
    inline constexpr float wash = 0.14f;
    inline constexpr int laneHeight = 10;
    inline constexpr int edgeGrab = 6;
} // namespace LoopTint

// How a ruler marks the time (ui/timeline/TimelineEditor.h: TimelineRuler), in the muted text colour, kept quiet (the owner,
// 2026-11-06: "less busy"): a numbered bar's tick up from the foot to the loop's lane, its number this far right of it; the
// other bars' and the beats' ticks shorter and fainter, and none between the beats, which the grid under the ruler shows
// (pixels, and alphas). Ticks show only where they are so far apart, and numbers where they are so far apart (pixels).
namespace RulerTint
{
    inline constexpr int barTick = 5, beatTick = 3, numberGap = 4;
    inline constexpr float numberTick = 0.4f, bar = 0.3f, beat = 0.2f;
    inline constexpr double tickSpacing = 10.0, numberSpacing = 36.0;
} // namespace RulerTint

// How the synth's editor draws an oscillator's table (ui/devices/SynthEditor.h): its frames one behind
// another in the muted text color, the further back the higher and further right (by these parts of the drawing's height
// and width at the back), the frame it plays in the accent color, and where a sound dropped on it would go in a wash of
// the accent color (alphas); at most so many frames, and the drawing's height, at most and at least (pixels).
namespace WavetableTint
{
    inline constexpr float frames = 0.22f;
    inline constexpr float rise = 0.35f, shift = 0.2f;
    inline constexpr float dropWash = 0.2f;
    inline constexpr float lineWidth = 1.0f, playedWidth = 2.0f;
    inline constexpr int framesDrawn = 24;
    inline constexpr int height = 120, minimumHeight = 44;
} // namespace WavetableTint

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
} // namespace phazite::ui
