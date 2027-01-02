// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's icons: line drawings from Lucide (ISC licence; a few, from Feather, MIT; see
// resources/icons/lucide/LICENSE), compiled into the app. They take any color, so they follow the theme, and are drawn
// by their design frames with lines of one weight at every size (drawIconWithin()).
#pragma once

#include "DesignTokens.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
enum class Icon
{
    play,
    stop,
    record,
    capture,
    keyboard,
    search,
    detach,
    plus,
    magnet,
    loop,
    metronome,
    expanded,     // a chevron pointing down: something open that can fold
    folded,       // pointing right: folded
    collapseAll,  // two chevrons folding onto a line: every row made a thin one (two chevrons pointing together read as an x)
    expandAll,    // unfolding from it: every row at its full height
    shrinkOthers, // a tall row between two thin ones: every track small but the selected ones
    stepBack,     // a chevron pointing left: a step to the one before (ui::StepButton)
    stepForward,  // pointing right: a step to the next
    // The playlist's tools
    smartTool,
    draw,
    paint,
    slice,
    slip,
    mute,
    erase,
    select,
    zoom,
    follow, // the view follows the playhead while the song plays: a target, as maps show "follow my position"
    // The browser
    folder,
    openFolder, // a folder in the playlist whose tracks show
    addFolder,
    goesTo,      // where a channel's sound goes, before the name of the place: an arrow pointing right
    returnTrack, // a track that only plays what comes into it from others, as a reverb they send to: the Return key's arrow
    favorite,
    recent,
    sound,
    midi,
    instrument,
    effect,
    preview,
    download,
    close,      // closes something
    frozen,     // a frozen track: it plays a file of its sound
    lowLatency, // the Low Latency switch: a lightning bolt
    power,      // an on/off switch drawn as a power symbol, as Logic and Cubase draw a device's (ui/components/PowerSwitch.h)
    alias,      // a clip that is an alias of others in the playlist: a link
    normalize,  // an audio clip's gain set so that its loudest peak plays at the level Normalize sets: an arrow up to a line
    reverse,    // an audio clip played backwards: two arrowheads pointing back
    ghost,      // the piano roll's ghost notes: the other tracks' notes, faint behind the clip's
    volume,     // the master's volume in the top bar: a speaker
    // The lower panel's corner (ui/shell/PanelLayout.h), with detach and close
    maximizePanel,
    restorePanels,
    // The activity bar (ui/shell/ActivityBar.h): the left panel's views, then the settings at its foot
    library,   // the browser
    project,   // what the project holds: a clipboard's list
    history,   // the Versions view: the song's history, versions and automatic saves alike: a clock with an arrow turning back
    assistant, // the AI Assistant: a speech bubble, as VS Code marks its chat
    mixCheck,  // the check of the mix: a list with ticks
    settings,
    reload, // a crashed plug-in loaded again (ui/project/ProjectView.h): an arrow going round
    // The Versions view (ui/versions/VersionsView.h)
    check,       // Save Version, and the branch the song is on
    branch,      // a branch of the song's versions (the branch button, the branch picker)
    moreActions, // a view's menu of what else it does: three dots
    song,        // a change to the song's own: its tempo, sections, chords
    // The AI Assistant (ui/shell/AssistantView.h)
    send, // the message sent: a paper plane
    // The title bar (ui/shell/TitleBar.h)
    menu, // the menus, folded
    undo,
    redo,
    layout, // the Layout menu
    minimiseWindow,
    maximiseWindow,
    restoreWindow,
    // The notices (ui/shell/Notices.h), as VS Code marks its notifications: something done, and something that went wrong; and
    // the boxes that ask or tell something (LookAndFeel::drawAlertBox()): news as a notice's, a question, and a warning
    info,
    error,
    question,
    warning,
    // The settings' search (ui/shell/SettingsPanel.h), as VS Code's: Clear (a list with an x) and Filter (a funnel)
    clearSearch,
    filter
};

// The icon, drawn in black (madeIconColour; IconButton recolors it), or nullptr if it couldn't be read. A filled icon has its shape
// filled as well as outlined, such as a favorite's star. Draw it with drawIconWithin(), not with JUCE's drawWithin(),
// which stretches what an icon draws to its area: a chevron as big as a folder, its lines thicker with it.
std::unique_ptr<juce::Drawable> createIcon (Icon, bool filled = false);

// How an icon fits the area it is drawn in.
enum class IconFit
{
    frame,  // by the frame its designer drew it in, so that a small shape, a chevron, stays small beside a full one
    drawing // what it draws fills the area: for a glyph a place sizes itself, as the window's buttons do theirs
};

// Draws an icon (createIcon()'s) in the middle of an area, its lines iconLineWeight thick at whatever size that makes
// it. By its frame, an icon fills the area as far as Lucide's drawings fill their frames: a full one reaches the area's
// edges at 16 pixels, and comes within a part of a pixel of them at other sizes, where its lines aren't Lucide's 2 units
// thick. Message thread; it sets the lines' thickness on the icon, which keeps it until it is drawn at another size.
void drawIconWithin (juce::Graphics&, juce::Drawable& icon, juce::Rectangle<float> area, IconFit = IconFit::frame, float opacity = 1.0f);

// Phazite's logo (resources/logo/phazite.svg), its own drawing in its own colours, which the theme doesn't tint: the title
// bar's, and the window's icon where the system takes it from the window (Linux). Nullptr if it couldn't be read.
std::unique_ptr<juce::Drawable> createLogo();

// The logo drawn on a transparent square so many pixels across, or an invalid image if it couldn't be read.
juce::Image createLogoImage (int size);

// An icon drawn in any color, as a list's rows draw theirs: recolored only when the color changes.
class TintedIcon
{
public:
    explicit TintedIcon (Icon);
    void draw (juce::Graphics&, juce::Rectangle<float> area, juce::Colour, IconFit = IconFit::frame);

    // Drawn by its frame as a picture made for its icon, size, colour, the window's scale and where it starts within a pixel
    // of the window (origin: its component's top left in its window, getWindowOrigin()), placed on the window's whole pixels:
    // the same pixels wherever a move by whole pixels puts it, which its lines drawn where they go aren't (JUCE strokes them
    // there). The pictures are kept for every icon drawn so, a few dozen, shared, so that one is made once for each kind,
    // not for each switch or at each frame. Message thread. JUCE workaround 77 (docs/juce-workarounds.md)
    void drawOnPixels (juce::Graphics&, juce::Rectangle<float> area, juce::Colour, juce::Point<float> origin);

private:
    Icon icon;
    std::unique_ptr<juce::Drawable> drawable;
    juce::Colour colour { madeIconColour }; // the color the drawing is in now
};

// For tests: how many pictures TintedIcon::drawOnPixels() has made since the program started.
int getIconPicturesMade();

//==============================================================================
// A button that shows an icon, with its text beside it if it has any, in the theme's colors.
class IconButton : public juce::Button
{
public:
    // The title is what screen readers say; it matters most for buttons that show only an icon.
    IconButton (const juce::String& title, Icon);

    void setIcon (Icon);

    // A quiet button shows only its icon, without a background until the mouse is over it: for small buttons
    // inside other controls, such as the chevron that collapses a track.
    void setQuiet (bool);

    // A button of an action bar as VS Code's (the modal card's header, the settings' search): no border, its icon in the muted
    // text colour (icon.foreground), toolbar.hoverBackground under the pointer and toolbar.activeBackground pressed, rounded as a
    // menu's items (itemCornerRadius).
    void setToolbarStyle (bool);

    // An accented button is a view's main one, in the accent color, as Save Version is.
    void setAccented (bool);
    bool isAccented() const { return accented; }

    // A button that asks for attention while it is off (Follow, paused by a scroll) is washed in the warning colour, as the
    // piano roll's instrument button is while the track has none.
    void setAttention (bool);

    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    Icon icon;
    bool quiet = false, toolbar = false, accented = false, attention = false;
    std::unique_ptr<juce::Drawable> drawable;
    juce::Colour drawableColour { madeIconColour }; // the color the drawing is in now
};
} // namespace phazite::ui
