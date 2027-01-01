// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's header in the playlist, on the panel's surface: a rail in the color of each folder it is in and its own color's
// mark (paintTrackStrips()), a folder's icon or that of a track that only takes in others (a folder, open while its tracks
// show, as most DAWs mark their folders and groups, or the Return key's arrow), its name, its switch for mute and solo with
// a bar beside it of how loud it plays now (as FL Studio's playlist shows that a track sounds), an arm switch for a track
// that records, an input or MIDI (with what it records under its name while armed, in the danger colour while Record
// records onto it, and how loud an input comes in: InputMeter.h), and a snowflake while it is frozen (a click unfreezes it),
// the switches one size at every height of the row. The row in use, the selected one or the one the user is at (InUse.h),
// also shows what can be done with it there, as a mixer's strip does (the owner, 2026-12-22): the arm switch, which the others
// show while it is on, and the track's volume, in the line under its name where the row has one. Clicking selects the track,
// dragging it anywhere moves the selected tracks, as Bitwig, Logic Pro and Studio One move tracks by their headers,
// double-clicking collapses it to a thin row or expands it (a folder hides its tracks or shows them), and dragging the bottom
// edge resizes it, where its height can be set (TrackHeights.h: canSetTrackHeight()). All of that holds on the volume too: only
// a drag along it is the volume's.
#pragma once

#include "model/arrangement/PlaylistModel.h"
#include "ui/components/ArmButton.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/FrozenButton.h"
#include "ui/components/InUse.h"
#include "ui/components/InputMeter.h"
#include "ui/components/PeakBar.h"
#include "ui/components/TrackSwitch.h"
#include "ui/theme/Icons.h"
#include "ui/theme/Materials.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace phazite::ui
{
class TimelineGesture;

// A header's left edge, as a track's and its automation lanes' show it: a column for each folder the track is in, outermost
// first, down which the folder's mark runs as a rail from the folder's header to the foot of its last track; then the
// track's own column, its mark (ui/theme/Materials.h: drawTrackMark()) from the top of its header to the foot of its last
// lane. Each mark is drawn a part by each row it runs down, and which of a row's columns run on from the row above it and
// into the row below (its first ones: a folder's tracks follow it) the playlist works out from the rows as they show
// (StripRuns), so that the parts meet as one. And how wide that is, and where a row's own mark is.
struct StripRuns
{
    int fromAbove = 0; // how many of its columns, the first ones, run on from the row above it
    int intoBelow = 0; // and into the row below

    bool operator== (const StripRuns&) const = default;
};

int getTrackStripsWidth (const TrackRow&);
void paintTrackStrips (juce::Graphics&, const juce::Component&, const TrackRow&, StripRuns);
TrackMarkSpec getOwnTrackMark (const juce::Component&, const TrackRow&, StripRuns); // the row's own column's part, in its colour

class TrackHeader : public juce::Component,
                    public juce::TooltipClient // what its colour mark does, under the pointer
{
public:
    // What a header leaves to the playlist.
    struct Owner
    {
        virtual ~Owner() = default;

        virtual void trackClicked (TrackID, const juce::ModifierKeys&) = 0; // selects it
        virtual void showTrackMenu (TrackID) = 0;
        virtual void showColourMenu (TrackID, juce::Component& target) = 0;
        virtual void trackDragged (TrackHeader&, const juce::MouseEvent&) = 0; // moving the selected tracks to another place
        // While moving them: true if it went out of the playlist and is now carried elsewhere (into the browser, to save it).
        virtual bool trackDraggedOut (TrackHeader&, const juce::MouseEvent&) = 0;
        virtual void trackDragEnded (TrackHeader&, const juce::MouseEvent&) = 0;
        virtual void trackHeightChanged() = 0;          // while its edge is dragged
        virtual bool isShrunk (TrackID) const = 0;      // made small by Shrink Other Tracks, whatever its own height is
        virtual void headerFocusedByKeys (TrackID) = 0; // the Tab key gave one of its switches the focus: bring it into view
        virtual void headerPicked (TrackID) = 0;        // a plain click on it, with neither Ctrl nor Shift, that became no drag
        virtual void headerLetKeysGo() = 0;             // its volume, done with the keys a press gave it: the tracks have them
        virtual void headerDoubleClicked (TrackID, const juce::MouseEvent&) = 0; // its row to turn thin, or whole again
        virtual bool isWhereLastFolded (const juce::MouseEvent&) const = 0;      // where the last of those was, on its row
        virtual bool putBackLastFolded (const juce::MouseEvent&) = 0;            // that row put back, if so
        virtual void pointerMovedOnHeaders (const juce::MouseEvent&) = 0;        // off that place, it is one no more
    };

    TrackHeader (Owner&, ProjectContext&, const TrackRow&);
    ~TrackHeader() override;

    TrackID getTrack() const noexcept { return row.id; }

    // Shows the track as it is now (getPlaylistRows() in model/arrangement/PlaylistModel.h): its name, color, mute and
    // solo, whether it is collapsed and the folders it is in (it is indented as far, beside their rails), whether it is
    // selected (a wash of its colour), and whether the lower panel shows its devices (model/mixer/MixerModel.h:
    // getShownChannel()), which washes one that isn't selected, half as much.
    void update (const TrackRow&, bool isSelected, bool showsInLowerPanel = false);
    bool isLitAsShown() const noexcept { return shownBelow && ! selected; }

    // Whether it shows what can be done with the track: selected, or with the user at it.
    bool isInUse() const noexcept { return inUse; }

    // The track's volume, once the row was in use with room for it, else nullptr, and the menu a right-click on it shows (for
    // tests).
    ValueSlider* getVolumeFader() const noexcept;
    juce::PopupMenu makeVolumeMenu();

    // Which of its marks run on from the row above it and into the row below (the playlist's rows as they show).
    void setStripRuns (StripRuns);

    void startRenaming(); // shows the name in a text field

    // The snowflake, which shows while the track is frozen (for tests).
    IconButton& getFrozenButton() noexcept { return frozenButton; }

    // The bar of what it plays now, at its right edge, and once it was armed with an audio input, the meter of what comes in,
    // else nullptr (for tests).
    PeakBar& getPeakBar() noexcept { return peak; }
    InputMeter* getInputMeter() const noexcept { return inputMeter.get(); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override { updateColours(); } // the theme's colors
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;

    // Over its colour mark, that a click there chooses another colour; elsewhere nothing, so that the hint bar says what the
    // header does (its description).
    juce::String getTooltip() override;
    bool isColourStripLit() const noexcept { return overColour; } // under the pointer (for tests)
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void focusOfChildComponentChanged (FocusChangeType) override;

private:
    // What a press does (ui/timeline/TimelineGesture.h): anywhere but on the bottom edge, once the mouse has moved far enough
    // (until then the press is a click), the selected tracks moved to another place, or carried out of the playlist, after which
    // it does nothing more; on the bottom edge, from the press, the track's height.
    struct MoveTracks;
    struct ResizeTrack;

    // The track's volume, made as the row first comes into use with room for it.
    struct Volume;

    Owner& owner;
    ProjectContext& context;
    TrackRow row; // as it was shown last
    juce::Label nameLabel;
    TrackSwitch muteSolo;                   // mute (a click) and solo (a right-click)
    PeakBar peak;                           // what it plays now, beside them
    ArmButton arm;                          // a track's that records, an input or MIDI
    juce::Label inputLabel;                 // what it records, while it is armed
    std::unique_ptr<InputMeter> inputMeter; // how loud an audio input comes in, made as the track is first armed with one
    FrozenButton frozenButton;              // while it is frozen
    std::unique_ptr<Volume> volume;
    std::unique_ptr<juce::Drawable> kindIcon;       // a folder's, or a track's that only takes in others, before its name
    juce::Colour kindIconColour { madeIconColour }; // the color the drawing is in now
    juce::Rectangle<int> kindIconArea;
    bool selected = false;
    bool shownBelow = false; // the lower panel shows its devices (lit, less than a selected one)

    bool isFolder() const noexcept { return row.kind == TrackType::folder; }
    bool isMaster() const noexcept { return row.kind == TrackType::master; }
    juce::String getAccessibleName() const;     // its name, and what it is if it isn't a track
    juce::Colour getBackground() const;         // the surface, or the wash of a selected header, or of one shown below, over it
    juce::Rectangle<float> getWashArea() const; // where that wash is: inside the column, between its marks and its level strip
    StripRuns runs;
    void updateColours();
    void updateKindIcon(); // a folder's, open or closed
    void showArmedInput();

    InUseWatcher use { *this, [this] { updateInUse(); } };
    bool inUse = false;
    void updateInUse();
    void placeInputMeter (juce::Rectangle<int>& line); // at its start, which it takes, or hidden: not armed, or no room
    void placeVolume (juce::Rectangle<int>);           // there, or hidden where there is no room (empty)
    void updateVolumeLook();                           // lifted as the header is

    // What tells it nothing: its track armed elsewhere, a menu closed with the pointer gone.
    TickedLook lookAtUse;

    // From the press until the mouse goes up. A click on a selected track selects it alone as the mouse goes up, unless it
    // starts a drag (TimelineGesture::clickOnMouseUp).
    std::unique_ptr<TimelineGesture> gesture;
    bool plainPress = false;  // the press that began it had neither Ctrl nor Shift: let go without a drag, it picks the track
    bool lightPutOut = false; // the click before put the input's light out (InputMeter.h), and is part of a double-click if one more comes
    void openTrackMenu();     // the track selected first

    juce::Rectangle<int> getColourArea() const;    // the track's own column, its mark in it
    juce::Rectangle<int> getColourHitArea() const; // what takes a click for its menu: the column and some of the header beside it
    bool isOnResizeEdge (juce::Point<int>) const;
    bool overColour = false; // the pointer is over the colour mark's hit area
};
} // namespace phazite::ui
