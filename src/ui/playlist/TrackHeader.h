// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's header in the playlist: a rail in the color of each folder it is in (paintTrackStrips()), its own color, a
// folder's or a return's icon (a folder, open while its tracks show, as most DAWs mark their folders and groups, or the
// Return key's arrow), its name, its switch for mute and solo with a bar beside it of how loud it plays now (as FL Studio's
// playlist shows that a track sounds), an arm switch for a track that records, an input or MIDI (with what it records under
// its name while armed, in the danger colour while Record records onto it), and a snowflake while it is frozen (a click
// unfreezes it). Clicking selects the track, dragging it anywhere
// moves the selected tracks, as Bitwig, Logic Pro and Studio One move tracks by their headers, double-clicking collapses it
// to a thin row or expands it (a folder hides its tracks or shows them), and dragging the bottom edge resizes it.
#pragma once

#include "model/arrangement/PlaylistModel.h"
#include "ui/components/ArmButton.h"
#include "ui/components/PeakBar.h"
#include "ui/components/TrackSwitch.h"
#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace phazite::ui
{
class TimelineGesture;

// A header's left edge, as a track's and its automation lanes' show it: for each folder the track is in, a rail in the
// folder's color, which runs on down the folder's tracks, beside the folder's tint; then the track's own color, which runs
// on down its lanes (and a folder's down its tracks' rails). And how wide that is.
int getTrackStripsWidth (const TrackRow&);
void paintTrackStrips (juce::Graphics&, const juce::Component&, const TrackRow&);

class TrackHeader : public juce::Component,
                    public juce::TooltipClient // what its colour strip does, under the pointer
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
        virtual void headerFocusedByKeys (TrackID) = 0; // the Tab key gave one of its switches the focus: bring it into view
        virtual void headerPicked (TrackID) = 0;        // a plain click on it, with neither Ctrl nor Shift, that became no drag
    };

    TrackHeader (Owner&, ProjectContext&, const TrackRow&);
    ~TrackHeader() override;

    TrackID getTrack() const noexcept { return row.id; }

    // Shows the track as it is now (getPlaylistRows() in model/arrangement/PlaylistModel.h): its name, color, mute and
    // solo, whether it is collapsed and the folders it is in (it is indented as far, beside their rails), whether it is
    // selected, and whether the lower panel shows its devices (model/mixer/MixerModel.h: getShownChannel()), which lights one
    // that isn't selected, less than a selected one.
    void update (const TrackRow&, bool isSelected, bool showsInLowerPanel = false);
    bool isLitAsShown() const noexcept { return shownBelow && ! selected; }

    void startRenaming(); // shows the name in a text field

    // The snowflake, which shows while the track is frozen (for tests).
    IconButton& getFrozenButton() noexcept { return frozenButton; }

    // The bar of what it plays now, at its right edge (for tests).
    PeakBar& getPeakBar() noexcept { return peak; }

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override; // the outline of a selected track, or of the one shown below
    void resized() override;
    void lookAndFeelChanged() override { updateColours(); } // the theme's colors
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;

    // Over its colour strip, that a click there chooses another colour; elsewhere nothing, so that the hint bar says what the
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

    Owner& owner;
    ProjectContext& context;
    TrackRow row; // as it was shown last
    juce::Label nameLabel;
    TrackSwitch muteSolo;                           // mute (a click) and solo (a right-click)
    PeakBar peak;                                   // what it plays now, beside them
    ArmButton arm;                                  // a track's that records, an input or MIDI
    juce::Label inputLabel;                         // what it records, while it is armed
    IconButton frozenButton;                        // while it is frozen
    std::unique_ptr<juce::Drawable> kindIcon;       // a folder's or a return's, before its name
    juce::Colour kindIconColour { madeIconColour }; // the color the drawing is in now
    juce::Rectangle<int> kindIconArea;
    bool selected = false;
    bool shownBelow = false; // the lower panel shows its devices (lit, less than a selected one)

    bool isFolder() const noexcept { return row.kind == TrackType::folder; }
    bool isMaster() const noexcept { return row.kind == TrackType::master; }
    juce::String getAccessibleName() const; // its name, and what it is if it isn't a track
    juce::Colour getBackground() const;     // the surface, tinted with the track's color
    void updateColours();
    void updateKindIcon(); // a folder's, open or closed
    void updateFrozenButton();
    void showArmedInput();

    // From the press until the mouse goes up. A click on a selected track selects it alone as the mouse goes up, unless it
    // starts a drag (TimelineGesture::clickOnMouseUp).
    std::unique_ptr<TimelineGesture> gesture;
    bool plainPress = false; // the press that began it had neither Ctrl nor Shift: let go without a drag, it picks the track

    juce::Rectangle<int> getColourArea() const;    // the track's colour strip, as drawn
    juce::Rectangle<int> getColourHitArea() const; // what takes a click for its menu: the strip and some of the header beside it
    bool isOnResizeEdge (juce::Point<int>) const;
    bool overColour = false; // the pointer is over the colour strip's hit area
};
} // namespace phazite::ui
