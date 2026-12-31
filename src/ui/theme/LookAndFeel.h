// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "DesignTokens.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>
#include <vector>

namespace phazite::ui
{
class TintedIcon; // Icons.h

// The side of a tab that faces what it shows, where the line of the one in front goes.
enum class TabSide
{
    below, // a row of tabs above their content
    right  // the activity bar, whose panel is to its right
};

// How a tab paintTab() paints looks, where tabs differ, in three sizes of the one drawing: an icon tab (the activity bar's), its
// icon alone; a view tab (a view area's, LookAndFeel::drawViewTab(), and a juce::TabbedButtonBar's, drawTabButton()), in body
// text, Medium; a page tab (a device layout's pages and parts, ui/devices/DeviceLayout.h; the FM editor's groups; the
// Multiband's bands; the catalogue's), in small text, cut with an ellipsis where too narrow, the More tab with its icon.
struct TabLook
{
    float pillHeight = 0.0f;    // the tallest its veil under the pointer (and its focus outline) is, in the middle of the tab
    float pillInset = 0.0f;     // between the tab's ends and its veil's
    float textSize = 0.0f;      // its name's
    bool medium = false;        // its name in Inter's Medium weight (a view tab's)
    bool ellipsis = false;      // whether a name that doesn't fit is cut with an ellipsis
    TintedIcon* icon = nullptr; // at the veil's right end, inside the inset, the name beside it (the More tab's)
    float iconSize = 0.0f;      // the icon's square
    float iconTextInset = 0.0f; // where there is an icon: between the veil's ends and the icon and the name
    bool iconAlone = false;     // the icon in the middle and no name (an icon tab's: its name is its title)
    TabSide side = TabSide::below;
    float leading = 0.0f;   // room at its left before its name (a device part's power switch)
    float nameAlpha = 1.0f; // its name's: fainter for a part that is off
    juce::uint32 line = 0;  // its line's colour (ARGB), where not the text's: a band's, the accent for the editor in use
    juce::uint32 badge = 0; // where set, its name on a dot of this colour (ARGB), as the graph beside it draws what it shows
    bool hollow = false;    // with a badge: the dot a ring alone, as the graph draws what is off

    // Its name's font, as paintTab() draws it and a tab measures its name by.
    juce::Font getFont() const;
};

// A tab (TabTint), in an area of it: a tab changes what you see, so its name (trimmed) or its icon bare, with no pill or box.
// In front: its name bright, and a line on the side that faces what it shows (TabLook::side), as long as its name or its icon
// (TabTint::lineLeast at least), in the text colour or the look's own; behind, its name muted; under the pointer, the hover
// wash behind it (the selection's while pressed); ringed while it has the keyboard focus. Never the colour of something
// switched on: a tab switches nothing on. The wash and the ring have a control's corners (cornerRadius), or, where the tab's
// row sits in a corner of its panel's card, corners concentric with the card's (getCornerInCard()).
void paintTab (juce::Graphics&, juce::Button& tab, juce::Rectangle<float> area, bool front, bool isMouseOver, bool isMouseDown,
               const TabLook&);

// The corner of a pill (a tab's wash and its focus ring, a key's) in a corner of the panel's card it sits in, so far in from
// the card's edges across and down: concentric with the card's corner in a look (getPanelCorner(), ui/theme/Materials.h), as
// Apple's concentric rule has it, so that the two curves run parallel: the card's corner less the pill's gap from its edges,
// the larger gap where the two differ, so that the pill's curve keeps at least its smaller gap from the card's all round its
// corner; never less than the least corner given (a control's, or the pill's own). Classic's and Slate's corners less the gaps
// their rows leave come to no more than a control's, so their pills keep theirs.
float getConcentricCorner (Look, float gapAcross, float gapDown, float least = cornerRadius);

// Where a pill sits in a corner of its panel's card: so far in from the card's edges across (x) and down (y), as the place that
// lays out its row works them out (a view area's tabs, the activity bar's icons, a side panel's title actions, a panel's
// corner buttons), the same for every pill of the row, which is one row; or nowhere (nullopt). Setting it repaints the
// component only when it changes.
void setCardCornerGaps (juce::Component&, std::optional<juce::Point<float>> gaps);

// The corner a component draws its pill with: its own, or, where it sits in a corner of its card (setCardCornerGaps()), the
// one concentric with the card's in the component's look where that is larger (getConcentricCorner()); its own in a window
// without cards (setWithoutCards()), whatever its gaps.
float getCornerInCard (const juce::Component&, float own);

// A window whose content is no card: a panel in a window of its own (ui/shell/ShellLayout.h), whose rows' pills keep their own
// corners (getCornerInCard()), as nothing round them is rounded.
void setWithoutCards (juce::Component& window);

// How the option in effect of a choice is lit: as a switch that is on (switchedOn, switchedOnEdge, its text in switchedOnInk:
// getChoiceChip()), or in the group's own colours where it has them (a device's tint).
struct ChoiceChip
{
    juce::Colour fill, edge, ink;
    bool switchColours = false; // the palette's switch colours (getChoiceChip()), not the group's own
};

ChoiceChip getChoiceChip (const Palette&);

// A choice (ChoiceTint): what picks one value of several is one control. The component that lays its options out paints
// their one frame, round all of them (a hairline in the control border, corners of itemCornerRadius), and each option paints
// itself in its area: on a chip inset ChoiceTint::chipInset from it while it is the one in effect, else the hover wash on the
// chip's place under the pointer (the selection's while pressed); the focus colour on the chip's outline while it has the
// keyboard focus. Half as opaque while disabled. Each in the look of the component that paints it: the frame a field of the
// group kind, the chip a key (ui/theme/Materials.h).
void paintChoiceFrame (juce::Graphics&, const juce::Component& group, juce::Rectangle<float> frame, float alpha = 1.0f);
void paintChoiceOption (juce::Graphics&, const juce::Component& option, juce::Rectangle<float> area, const ChoiceChip&, bool chosen,
                        bool isMouseOver, bool isMouseDown, bool focused, float alpha = 1.0f);

// The smallest rectangle round a choice's options that show: where its group paints its frame.
juce::Rectangle<int> getChoiceFrame (const juce::Component& group);

// A list to pick one of (FieldKind::list, ui/theme/Materials.h), in its bounds: a juce::ComboBox (LookAndFeel::drawComboBox()),
// or a button that opens a list of one kind of thing and names the one chosen (the piano roll's lane chooser). Its field in the
// list's colours (juce::ComboBox's colour IDs, the component's own or its look's), washed under the pointer, outlined in the
// focus colour while it has the keyboard; its arrow at its right, its middle so far in (a juce::ComboBox's Space::m; a list
// too narrow to spare that, nearer), in the list's arrow colour; half as opaque while disabled. The name chosen is the
// component's to write, left of the arrow (getListFieldNameArea()).
void paintListField (juce::Graphics&, const juce::Component& list, bool isMouseOver, bool focused, int arrowInset = Space::m);

// Its chevron alone, for a button that opens a menu among lists (ui/mixer/StripRows.h: RowButton): the same mark for the same
// thing.
void drawListArrow (juce::Graphics&, const juce::Component& list, juce::Rectangle<float> bounds, int arrowInset = Space::m);

// Where the name of a list that writes its own fits (the piano roll's lane chooser), in a list so wide, its arrow so far in
// (paintListField()): from its left inset to the arrow, less a gap. A juce::ComboBox's name is its label's, which
// LookAndFeel::positionComboBoxText() places where JUCE's label puts it, with its own border.
juce::Rectangle<float> getListFieldNameArea (juce::Rectangle<float> bounds, int arrowInset = Space::m);

// A picture of a choice's option, of its sound (a wave, a filter's response, a fade's curve): a path within the box given, which
// a choice's button draws in place of the option's name and a list beside it (PicturedList), in the colour the name takes.
using OptionPicture = std::function<juce::Path (int option, juce::Rectangle<float> box)>;

// The box an option's picture takes: an icon's width (Space::xl), as tall as small text.
juce::Rectangle<float> getOptionPictureBox();

// An option's picture stroked in a colour, its lines one weight (iconLineWeight) at every size, as an icon's are.
void strokeOptionPicture (juce::Graphics&, const juce::Path&, juce::Colour);

// What a list whose options show pictures beside their names (ui::PictureList, ui/components/PictureList.h) gives its look:
// the pictures, or none for a list of names alone. The look draws the picture of the option chosen at the left of the closed
// list, its name after it where that name has the room and alone where it hasn't (getListWidthFor(), showsPictureAlone();
// LookAndFeel::drawComboBox(), positionComboBoxText(), which places the name again as the option chosen sets it), and each
// option's picture before its name in the list as it opens (drawPopupMenuItemWithOptions()), each in its name's colour,
// faint where the list is disabled.
class PicturedList
{
public:
    virtual ~PicturedList() = default;
    virtual const OptionPicture& getOptionPictures() const = 0;

    // What the look worked out last for the closed list, which it works out again only where the option chosen or the list's
    // size changed, so that painting it measures and makes nothing: how it shows the option (for that name at that size) and
    // the option's picture (for that option at that size). The look's alone to read and write (LookAndFeel.cpp).
    struct Kept
    {
        juce::String name;
        juce::Point<int> size { -1, -1 };
        int shown = 0; // the look's ShownPicture
        int option = -1;
        juce::Point<int> pictureSize { -1, -1 };
        juce::Path picture;
    };

    Kept kept;
};

// How much further from its left a list with pictures puts its name than a list of names does: the picture and the gap after
// it, so that a list as wide as its longest name and this shows every name whole beside its picture.
int getListPictureRoom();

// The width of a list that shows the longest of these names whole in a font, after its picture where it has pictures: the
// names' room inside its label's border, the chevron's and a pixel for rounding. A closed list with pictures shows the
// option chosen's name beside its picture where it is as wide as that for the name, else its picture alone where that
// fits (showsPictureAlone()).
int getListWidthFor (const std::vector<juce::String>& names, const juce::Font&, bool withPictures);

// Whether a closed list shows its option's picture alone, too narrow for that option's name whole beside it: its tooltip
// then names the option (PictureList::getTooltip()).
bool showsPictureAlone (juce::ComboBox&);

// The room before an option's picture in the list as it opens, so that the tick in the margin stands clear of it.
int getMenuPictureGap();

// A knob's lanes (KnobLane), from its middle out, which never touch, as radii from its centre in pixels: the pointer, the
// device's own modulation on the inner disc's rim, the groove the keyboard's focus lights, the track and value arcs, a clear
// gap, and outermost the modulation ring, whose dot reaches the knob's bounds. LookAndFeel::drawRotarySlider() draws the knob
// by them and ui::Knob its rings, and a drag takes the ring from ringFrom outward. Only a knob that can show the device's own
// modulation (setOwnModulationLane(), set once by its editor: the knobs of a device that has its own modulation, the
// Synth) keeps its lane inside the disc; another's pointer reaches nearer the rim. A compact knob (a square under KnobLane::compactBelow) has one modulation lane,
// the ring's, which the device's own modulation shares; its groove is the focus line alone and its pointer runs from the
// centre.
struct KnobLanes
{
    juce::Point<float> centre;
    bool compact = false;                       // one modulation lane, shared
    float pointerFrom = 0.0f, pointerTo = 0.0f; // the pointer's ends
    float pointerWidth = 0.0f;                  // the pointer's thickness
    bool ownLane = false;                       // a lane of its own inside the disc for the device's own modulation
    float own = 0.0f;                           // the device's own modulation's arc: inside the disc, or else the ring's
    float disc = 0.0f;                          // the inner disc's rim
    float line = 0.0f;                          // the arcs' width
    float arc = 0.0f;                           // the arcs' middle
    float ring = 0.0f;                          // the modulation ring's middle
    float ringFrom = 0.0f;                      // where a drag takes the ring rather than the knob: the middle of the gap

    float getFocusRadius() const noexcept { return (disc + arc - line / 2.0f) / 2.0f; } // the groove's middle
    float getFocusWidth() const noexcept;                                               // the groove, less a little
};

// A knob's lanes in its bounds (the whole square the knob is drawn in, its rings inside), with or without a lane inside the
// disc for the device's own modulation (a compact knob has none either way).
KnobLanes getKnobLanes (juce::Rectangle<float> bounds, bool canShowOwnModulation);

// Whether a knob can show the device's own modulation, and so keeps a lane for it inside its disc, routed or not, so that it
// looks the same when a route is added: a fixed property its editor sets once (ui::Knob::setCanShowOwnModulation()), never
// from whether a route exists. Setting it repaints the knob only when it changes.
void setOwnModulationLane (juce::Component& knob, bool);
bool hasOwnModulationLane (const juce::Component& knob);

// How a slider is drawn where it isn't as its kind is elsewhere, marked on it as it is made:
// - a vertical fader laid over its meter (ui/components/Controls.h: MeterFader), as its thumb alone (MeterFaderTint), the
//   meter's bar its groove;
void setOverMeter (juce::Slider&);
bool isOverMeter (const juce::Slider&);

// - a horizontal fader in a row no taller than a line of text, with a thumb no taller than one over a meter, so that it keeps
//   clear of the rows above and below it;
void setSlim (juce::Slider&);
bool isSlim (const juce::Slider&);

// - a horizontal fader whose value goes both ways from its middle, a pan, slim, with a line at its middle and its groove filled
//   from there to the value;
void setFilledFromMiddle (juce::Slider&);
bool isFilledFromMiddle (const juce::Slider&);

// - a number field (ui::NumberField) in a column of fields under one another (the inspector's), its value at its left, where a
//   list's and a text's in the same column start, rather than in its middle.
void setValueAtLeft (juce::Slider&);
bool isValueAtLeft (const juce::Slider&);

// A text field that floats over a control (ui/components/TypedField.h), rather than set into what it sits on: nothing under it
// shows through it.
void setFloating (juce::TextEditor&);
bool isFloating (const juce::TextEditor&);

// Where the words in a closed list, a number field so marked and a row's button (ui/mixer/StripRows.h: RowButton) start, from
// their left edge: the same in all, so that they line up under one another.
int getFieldTextInset();

// A colour Phazite's look takes from a control where it is set on it (setThemeColour()), beyond JUCE's own IDs: a number field's
// edge (ui::NumberField, whose fill is juce::Slider::textBoxBackgroundColourId). The settings' controls take the settings'
// colours so (ui/shell/SettingsPanel.h). Every tick box and radio has the settings' fill and edge (drawTickBox()).
enum ColourIds
{
    numberFieldEdgeColourId = 0x7fa50003
};

// A part of the transport's display (ui/shell/TopBar.h: the tempo, the time signature, where the playhead is and its time),
// which draws one box behind them all, a faint line between neighbours: a number field (ui::NumberField) or a text button that
// is one too is drawn without a box of its own, its text in the display's font (getDisplayFont()), a button washed under the
// pointer, and either outlined in the focus colour while it has the keyboard focus, inside the display's box. A readout of
// the display, not a field of a form (2026-12-12).
struct DisplayPart
{
    virtual ~DisplayPart() = default;
};

bool isDisplayPart (const juce::Component&);

// Phazite's look: the design tokens applied to JUCE's components, and the Inter typeface; JUCE's controls drawn as VS Code's
// Modern UI draws its own (docs/vscode-look.md). While it lives (the app's, for the whole session), it keeps every one of
// JUCE's standard mouse pointers: JUCE keeps a pointer only while something holds it, so a view that switches between two (a
// clip's halves, select and move) would make one again at each switch, the hand's from an image (docs/archive/performance-audit.md,
// section 8). JUCE workaround W15 (docs/juce-workarounds.md).
class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel(); // with Inter from fonts/Inter next to the app, where the build copies it, and Newsreader from fonts/Newsreader

    // With Inter's files from that folder, and Newsreader's from the folder beside it (Newsreader): the tests have none next to
    // them, so the README's picture (tests/ReadmePicture.cpp) takes the source tree's.
    explicit LookAndFeel (const juce::File& interFolder);

    void setTheme (ThemeName);
    ThemeName getTheme() const noexcept { return theme; }
    const Palette& getPalette() const noexcept { return palette; }

    // This look on a surface lifted (DesignTokens.h: getLiftedPalette()), in every theme this one is switched to: given to a
    // component (setLookAndFeel()), all that stands on it is drawn lighter with it. It lives as long as this; the component
    // gives it back (setLookAndFeel (nullptr)) before it goes.
    LookAndFeel& getLifted (Lift);

    // A font for numbers that change (tempo, time, levels): fixed-width digits, so they don't jitter.
    static juce::Font getNumberFont (float height);

    // The transport's display's font (DisplayPart): its readouts at the title size, in Inter's Medium, with fixed-width digits.
    static juce::Font getDisplayFont();

    // The largest size of the scale (TextSize: small, body, title, heading) no larger than largest that a line of text fits in
    // so many pixels up and down; the small size where none fits, never a size between the steps or under the small one (a
    // text too long for its box then is cut short with an ellipsis, never shrunk). A text button's, a list's and every font that
    // takes its size from its box take it so.
    static float getTextSizeFor (float room, float largest = TextSize::body);

    // True if Inter's files were found; otherwise the system font is used.
    bool hasInter() const noexcept { return regular != nullptr; }

    // Phazite's second font, a serif, Newsreader, for where it speaks to you rather than shows a control: an empty song's title
    // (ui/playlist/Playlist.h). Its title's font: Newsreader's Medium at Serif::titleSize, or, where its file wasn't found,
    // Inter's SemiBold at the heading size.
    bool hasSerif() const noexcept { return serif != nullptr; }
    juce::Font getVoiceTitleFont() const;

    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;

    // Knobs, faders and buttons in the design tokens' colors, with a visible keyboard focus. A knob in its lanes
    // (getKnobLanes()): its track and value arcs and its pointer, the keyboard's focus lighting the groove inside the arcs.
    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos, float startAngle, float endAngle,
                           juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider&) override;

    // A bar slider is a number field (ui::NumberField): a box with its value, in the number font, typed in after a click. Its
    // box fills it, as a button's or a combo box's does.
    juce::Label* createSliderTextBox (juce::Slider&) override;
    juce::Slider::SliderLayout getSliderLayout (juce::Slider&) override;

    // Buttons as VS Code's (ButtonTint): the main one filled in the accent, and one chosen of a group; a switch that is on
    // washed in blue in its edge (isDrawnAsSwitch()); else clear in a border; the hover wash under the pointer; the focus
    // outline, the fill inside it. A text button marked as a tab or a choice's option (setButtonRole()) is drawn as one
    // (paintTab(), paintChoiceOption()).
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour, bool isHighlighted,
                               bool isDown) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;

    // The words' font a text button of a height has (getTextButtonFont(), but for a part of the transport's display), for a
    // button that draws its words itself as one does.
    static juce::Font getButtonFont (int buttonHeight);

    // A text button's text, on as many lines as its height holds (one, on a button of the usual height), squeezed a little
    // where that makes it fit (JUCE's way, to 70 % of its width) and else cut short with an ellipsis; JUCE's own breaks it onto
    // two lines that a short button cuts through ("→ Reverb" on a mixer's send). A switch that is on in its ink (switchedOnInk),
    // and a choice's option in effect in its chip's; a tab's name is paintTab()'s.
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool isHighlighted, bool isDown) override;

    // A tick box beside its text; one of a radio group's (a list of which one is chosen) round, with a dot in the accent while
    // chosen (ChoiceTint), as a tick box says "any number of these".
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool isHighlighted, bool isDown) override;
    void drawTickBox (juce::Graphics&, juce::Component&, float x, float y, float width, float height, bool ticked, bool isEnabled,
                      bool isHighlighted, bool isDown) override;

    // Scroll bars as VS Code's: a rounded thumb without a track or buttons, lighter under the pointer and while dragged.
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int width, int height, bool isVertical, int thumbStart,
                        int thumbSize, bool isMouseOver, bool isMouseDown) override;
    int getDefaultScrollbarWidth() override { return ScrollTint::width; }
    bool areScrollbarButtonsVisible() override { return false; }

    // Fields and lists to pick from as VS Code's inputs and dropdowns: rounded, in the control border, outlined in the
    // focus colour while they have the keyboard focus.
    void fillTextEditorBackground (juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown, int buttonX, int buttonY, int buttonWidth,
                       int buttonHeight, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Label* createComboBoxTextBox (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

    // What pops up over the window, as VS Code's: inside the main window on frosted glass (ui/theme/Popups.h), its colour a
    // tint over what is behind it, blurred; solid in the high contrast theme, where the operating system is set to reduce
    // transparency (setTransparencyReduced()), and on the desktop. Each rounded, outlined and over a soft shadow. A call-out
    // is frosted with FrostedGlass::Shape::outlined glass behind it (the command search, the pickers).
    bool isFrosted() const noexcept { return theme != ThemeName::highContrast && ! transparencyReduced; }
    void setTransparencyReduced (bool);
    float getPopupAlpha() const noexcept; // the popups' colour over their glass: Popup::frostTint, or 1 where not frosted

    // Where the operating system is set to show less motion (ui/theme/Popups.h: isMotionReducedBySystem()), what moves by
    // itself in the window shows where it ends at once: a scroll by hand arrives without gliding, an overlay scroll bar shows
    // and goes without fading, a lesson's ring stands still. What follows the song (the playhead, the meters, a view following
    // the playhead) moves as it does, and so does JUCE's glide of a drag-and-drop's picture, which has no switch.
    // isMotionReduced (component) asks a component's.
    bool isMotionReduced() const noexcept { return motionReduced; }
    void setMotionReduced (bool) noexcept;
    void drawCallOutBoxBackground (juce::CallOutBox&, juce::Graphics&, const juce::Path&, juce::Image& cachedImage) override;
    float getCallOutBoxCornerSize (const juce::CallOutBox&) override { return cardCornerRadius; }
    std::unique_ptr<juce::DropShadower> createDropShadowerForComponent (juce::Component&) override;

    // Menus as VS Code's (Popup): inside the window that they are opened from, where it is marked for it
    // (findWindowForPopups()), over their glass and with their keys to themselves (keepKeysInMenu()); rounded items inset
    // from the menu's sides, the highlighted one in a wash of the focus colour outlined in it, a tick at the left of one
    // that is ticked, its shortcut fainter at the right. The list of a list with pictures (PicturedList, the menu's target)
    // has each option's picture before its name, as wide again as that takes.
    juce::Component* getParentComponentForMenuOptions (const juce::PopupMenu::Options&) override;
    void preparePopupMenuWindow (juce::Component&) override;
    void drawPopupMenuBackgroundWithOptions (juce::Graphics&, int width, int height, const juce::PopupMenu::Options&) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted,
                            bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
                            const juce::Drawable* icon, const juce::Colour* textColour) override;
    void drawPopupMenuItemWithOptions (juce::Graphics&, const juce::Rectangle<int>& area, bool isHighlighted, const juce::PopupMenu::Item&,
                                       const juce::PopupMenu::Options&) override;
    void drawPopupMenuSectionHeader (juce::Graphics&, const juce::Rectangle<int>& area, const juce::String& sectionName) override;
    void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardMenuItemHeight, int& idealWidth,
                                    int& idealHeight) override;
    void getIdealPopupMenuItemSizeWithOptions (const juce::String& text, bool isSeparator, int standardMenuItemHeight, int& idealWidth,
                                               int& idealHeight, const juce::PopupMenu::Options&) override;
    int getPopupMenuBorderSize() override { return Popup::itemInset; }
    juce::Font getPopupMenuFont() override;

    // Menu bars: each name lit under the pointer and while its menu is open; the title bar's (ui/shell/TitleBar.h), with
    // onBarProperty set, on the bar's own background, and others, such as a plug-in window's, on the raised surface.
    static constexpr const char* onBarProperty = "phaziteMenuBarOnBar";
    void drawMenuBarBackground (juce::Graphics&, int width, int height, bool isMouseOverBar, juce::MenuBarComponent&) override;
    void drawMenuBarItem (juce::Graphics&, int width, int height, int itemIndex, const juce::String& itemText, bool isMouseOverItem,
                          bool isMenuOpen, bool isMouseOverBar, juce::MenuBarComponent&) override;
    juce::Font getMenuBarFont (juce::MenuBarComponent&, int itemIndex, const juce::String& itemText) override;
    int getMenuBarItemWidth (juce::MenuBarComponent&, int itemIndex, const juce::String& itemText) override;

    // Whether Phazite's windows, the main one too, wear the title bar Phazite draws rather than the system's: always on Windows,
    // never on macOS, whose windows keep their own buttons, and on Linux unless the settings ask for the system's
    // (Settings::systemTitleBars). A window follows it as it is made; drawsTitleBars (component) asks a component's.
    bool drawsTitleBars() const noexcept;
    void setTitleBarsDrawn (bool) noexcept;

    // The windows beside the main one (ui/components/WindowFrame.h) as it: on the window's frame, the logo and the window's
    // name at the left of the title bar and the window's buttons at its right (WindowButton), faint while another window is in
    // front; and what the window shows on the window's own background. Those with the system's title bar have the background
    // alone. On Linux, whose window managers draw nothing round a window without their title bar (some a shadow), a line edges
    // each; Windows draws its own.
    void fillResizableWindowBackground (juce::Graphics&, int width, int height, const juce::BorderSize<int>&,
                                        juce::ResizableWindow&) override;
    void drawResizableWindowBorder (juce::Graphics&, int width, int height, const juce::BorderSize<int>&, juce::ResizableWindow&) override;
    void drawResizableFrame (juce::Graphics&, int width, int height, const juce::BorderSize<int>&) override;
    void drawDocumentWindowTitleBar (juce::DocumentWindow&, juce::Graphics&, int width, int height, int titleX, int titleWidth,
                                     const juce::Image* icon, bool titleOnLeft) override;
    juce::Button* createDocumentWindowButton (int buttonType) override;
    void positionDocumentWindowButtons (juce::DocumentWindow&, int x, int y, int width, int height, juce::Button* minimise,
                                        juce::Button* maximise, juce::Button* close, bool onLeft) override;

    // A table's column headings (the plug-ins window's list, JUCE's own) in the theme's colours, the one it is sorted by with its
    // arrow.
    void drawTableHeaderBackground (juce::Graphics&, juce::TableHeaderComponent&) override;
    void drawTableHeaderColumn (juce::Graphics&, juce::TableHeaderComponent&, const juce::String& columnName, int columnId, int width,
                                int height, bool isMouseOver, bool isMouseDown, int columnFlags) override;

    // The boxes that ask or tell something (juce::AlertWindow), whose text and buttons JUCE lays out: edged as the other
    // windows, with Phazite's icons in place of JUCE's, a warning's in the warning colour. On Linux they tell the window manager
    // what Phazite's other windows do (WindowHints.h) as they get their buttons, whose widths JUCE asks the look for: of each box,
    // those it makes itself too (a plug-in scan's).
    void drawAlertBox (juce::Graphics&, juce::AlertWindow&, const juce::Rectangle<int>& textArea, juce::TextLayout&) override;
    juce::Array<int> getWidthsForTextButtons (juce::AlertWindow&, const juce::Array<juce::TextButton*>&) override;

    // Tooltips as VS Code's hovers: rounded and outlined on the raised surface, solid, or as a tint over frosted glass (inside
    // the main window: ui::Tooltips, which paints them with paintTooltip()). Their windows aren't opaque, so that their
    // corners show what is behind.
    juce::Rectangle<int> getTooltipBounds (const juce::String& text, juce::Point<int> screenPosition,
                                           juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
    void paintTooltip (juce::Graphics&, const juce::String& text, juce::Rectangle<float> bounds, bool frosted);

    // A tab bar's tabs as view tabs (paintTab()): their names in body text, Medium, the one that shows bright with its line
    // under its name, on the bar's own background.
    int getTabButtonBestWidth (juce::TabBarButton&, int tabDepth) override;
    int getTabButtonOverlap (int) override { return 0; }
    void drawTabButton (juce::TabBarButton&, juce::Graphics&, bool isMouseOver, bool isMouseDown) override;
    juce::Font getTabButtonFont (juce::TabBarButton&, float height) override;
    void drawTabbedButtonBarBackground (juce::TabbedButtonBar&, juce::Graphics&) override {}
    void drawTabAreaBehindFrontButton (juce::TabbedButtonBar&, juce::Graphics&, int, int) override {}

    // A view area's tab (ui/shell/Panels.h), a view tab as a tab bar's (paintTab()). The line of the tab whose editor the time
    // line's commands act on (setTabInUse()) is in the accent: one line says where you are, the accent where your keys go.
    void drawViewTab (juce::TabBarButton&, juce::Graphics&, bool isMouseOver, bool isMouseDown);

private:
    LookAndFeel (const LookAndFeel& base, Lift); // a lifted one of another, with its fonts

    ThemeName theme = ThemeName::dark;
    const std::optional<Lift> lift;                           // none but for a lifted look
    std::unique_ptr<LookAndFeel> liftedShown, liftedSelected; // made as they are first asked for
    bool transparencyReduced = false, motionReduced = false, titleBarsDrawn = true;
    Palette palette;
    juce::Typeface::Ptr regular, medium, semiBold, serif;
    std::vector<juce::MouseCursor> standardPointers;
    std::unique_ptr<juce::Drawable> logo; // the title bars', made as the first is drawn

    // A menu's item, as drawPopupMenuItem() says, with a picture of its option before its name where one is given.
    void drawMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted,
                       bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
                       const juce::Drawable* icon, const juce::Colour* textColour, const OptionPicture* pictures, int option);
};

// The palette of the LookAndFeel a component uses (the dark theme if that isn't Phazite's).
const Palette& getPalette (const juce::Component&);

// The look a component stands in, lifted so far (LookAndFeel::getLifted()), to give it, or none for the look as it is: asked of
// its parent, as its own may be a lifted one already.
juce::LookAndFeel* findLiftedLook (const juce::Component&, std::optional<Lift>);

// A surface lifted, and its edge, in the theme of the LookAndFeel a component uses (DesignTokens.h).
juce::Colour getLiftedSurface (juce::Colour surface, const juce::Component&, Lift);
std::optional<juce::Colour> getLiftEdge (const juce::Component&, Lift);

// The font of a title in Phazite's voice (LookAndFeel::getVoiceTitleFont()) of the LookAndFeel a component uses, or Inter's
// SemiBold at the heading size if that isn't Phazite's.
juce::Font getVoiceTitleFont (const juce::Component&);

// Whether the LookAndFeel a component uses shows less motion (LookAndFeel::isMotionReduced(); false if that isn't Phazite's).
bool isMotionReduced (const juce::Component&);

// Whether the LookAndFeel a window uses draws its title bar (LookAndFeel::drawsTitleBars(); false if that isn't Phazite's).
bool drawsTitleBars (const juce::Component&);

// One of a component's colours in a role of the palette's (&Palette::textMuted, say), at that much of its alpha: set now, and
// again from the palette of each theme switched to later (refreshTheme()), unless something else set that colour since. A
// colour that comes straight from the palette needs no lookAndFeelChanged() of its component, then.
void setThemeColour (juce::Component&, int colourId, juce::Colour Palette::* role, float alpha = 1.0f);

// After the theme changed (LookAndFeel::setTheme()), in a window and everything in it: the colours set by role in the new
// palette's; the text already in each field in the field's text colour, which a juce::TextEditor otherwise keeps from when it
// was typed, and its placeholder in the muted one; then the look-and-feel change, which each component's lookAndFeelChanged()
// takes for the colours it works out itself (an attention tint, a track's ink).
void refreshTheme (juce::Component& window);

// A view area's tab that shows the editor the time line's commands act on (ui/shell/Panels.h: ViewArea::markEditorInUse()),
// whose line drawViewTab() draws in the accent colour. Setting it repaints the tab only when it changes.
void setTabInUse (juce::TabBarButton&, bool);
bool isTabInUse (const juce::TabBarButton&);

// Whether a control draws its outline in the focus colour: while it has the keyboard focus (juce::Component::hasKeyboardFocus(),
// with trueIfChildIsFocused as there), or where it is marked to show that state without it (setShownFocused()). JUCE gives
// the focus to one component at a time, and only in a window the system has given the keys to: the gallery (src/gallery/)
// marks one control of each kind, beside the others' states, and nothing in Phazite's window is marked.
bool isDrawnFocused (const juce::Component&, bool trueIfChildIsFocused = false);
void setShownFocused (juce::Component&);

// Whether a button that is on draws as a switch (a wash of blue in its edge, its text and icon blue: switchedOn,
// switchedOnEdge, switchedOnInk), as VS Code's Modern themes draw a toggled option (Match Case), rather than filled in the
// accent: Snap, Loop, the metronome, the computer keyboard. What stays filled: one chosen of a group (a radio group's, as the
// tools are, or a text button joined to others, a segmented choice), and a button whose on colour isn't the accent (Record's
// red, an EQ band's colour), and the main one (IconButton::setAccented()).
bool isDrawnAsSwitch (const juce::Button&);

// Whether a button's on colour is one it sets itself (Record's red, an EQ band's colour), not the theme's (the accent, which
// Slate lights in the switch's colours): what a key that is on is lit in (KeySpec::litIn, ui/theme/Materials.h).
bool isOnInOwnColour (const juce::Button&);

// A row of a list as VS Code's lists draw theirs: under the pointer, the hover wash; selected, the selection's wash (or, where
// the keyboard isn't in the list, the inactive selection's), rounded and inset from the list's sides (ListRow). The colour its
// text is drawn in: the bright text's on a selection.
juce::Colour drawListRow (juce::Graphics&, const juce::Component& list, juce::Rectangle<float> row, bool selected, bool hovered,
                          bool listHasFocus = true);

// A shortcut as VS Code's command search shows one, each key in a little box ("Ctrl", "Shift", "P"), in the middle of the area
// and ending at its right, its text in that colour: the width it took.
float drawKeyCaps (juce::Graphics&, const Palette&, const juce::String& shortcut, juce::Rectangle<float> area, juce::Colour text);

// A shortcut's keys, each as its cap shows it ("Ctrl", "Numpad +", "+"), from JUCE's description ("ctrl + +") or a sentence's
// ("Ctrl++"); a key JUCE writes by its number ("#e9", for é and every character from 176 on) as its character.
juce::StringArray splitKeyCaps (const juce::String& shortcut);

// A character as a key's cap shows it, in upper case: towupper() in the C locale leaves Latin-1's letters (é, ö) as they are.
juce::juce_wchar toKeyCapCase (juce::juce_wchar);

// A shortcut's description with each key JUCE writes by its number ("#e9") as its character ("É"), as menus show it.
juce::String showKeyCharacters (const juce::String& description);

// A place, or a rectangle's edges, moved to the nearest of the screen's pixels at the context's scale, so that a shape filled
// there, or an outline drawn half its width inside it, isn't smeared across two pixels at its edges.
float snapToPixels (juce::Graphics&, float);
juce::Rectangle<float> snapToPixels (juce::Graphics&, juce::Rectangle<float>);
} // namespace phazite::ui
