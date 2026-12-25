// SPDX-License-Identifier: AGPL-3.0-or-later
// The playlist's parts, for its own .cpp files: Playlist.cpp is the view (the lanes, the panel's layout, and what it
// listens to), PlaylistRows.cpp lays out the tracks' rows and their clips, PlaylistTools.cpp is the tools (the mouse in
// the lanes) and PlaylistDrags.* their drags, PlaylistDrops.cpp takes files and browser items dropped on it,
// PlaylistAutomation.cpp shows the automation lanes under the tracks and edits them, PlaylistTracks.cpp handles the track
// headers and their menus, and holds the playlist's commands, and PlaylistRecording.cpp shows what is being recorded as it
// comes in.
#pragma once

#include "Playlist.h"
#include "player/transport/RecordingModel.h"
#include "ui/components/TypedField.h"
#include "ui/timeline/TimelineGesture.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite::ui
{
//==============================================================================
// What is being recorded on a track, as the playlist shows it (PlaylistRecording.cpp): what the player says of it, an
// input's waveform as it comes in, and the clip that shows it.
struct Playlist::ShownRecording
{
    RecordingInProgress recording;
    std::unique_ptr<ClipWaveform> waveform; // an input's; it goes after the clip that draws it
    std::unique_ptr<ClipComponent> clip;
};

//==============================================================================
// The tracks' rows, with the grid, and the clips on them. The hint bar shows what the mouse does where
// it is (the description changes as it moves).
struct Playlist::Lanes : public juce::Component
{
    explicit Lanes (Playlist&);

    void paint (juce::Graphics&) override;

    // Where a row is in the lanes, cut to the part that shows: scrolling rows don't show in the pinned band.
    juce::Rectangle<int> getRowArea (const Row&) const;

    // Over the clips: the time range selected across tracks, and the Select or Zoom tool's rectangle.
    void paintOverChildren (juce::Graphics&) override;

    // The tools' work is the playlist's.
    void mouseMove (const juce::MouseEvent& e) override { playlist.lanesMouseMove (e); }
    void mouseDown (const juce::MouseEvent& e) override { playlist.lanesMouseDown (e); }
    void mouseDrag (const juce::MouseEvent& e) override { playlist.lanesMouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override { playlist.lanesMouseUp (e); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { playlist.lanesDoubleClick (e); }

    Playlist& playlist;
};

//==============================================================================
// After the last track's header: a row that adds a track at the end, as the space after the tracks does in
// Logic, Cubase and REAPER. Right-clicking it offers a folder too.
struct Playlist::AddTrackRow : public juce::Button
{
    explicit AddTrackRow (Playlist&);

    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override { playlist.putBackLastFolded (e); }

    Playlist& playlist;
    bool pressIsItsOwn = false; // the press adds a track, if the mouse goes up on it
};

//==============================================================================
// A lane's automation (docs/design.md, section 10), under its track's clips. It shows the points and the line between
// them as the engine plays it, in the track's color. The tools edit it. The Smart Tool needs no keys: a click adds a
// point (pressed on the line, the new point sits on it, and a drag pulls it), a point drags, the handle in the middle of
// the line under the mouse bends that line, a drag on empty space selects the points in a rectangle, and a double-click
// deletes a point or straightens a line at its handle; a point's right-click menu types its value. Draw draws steps on the
// grid (or, with Alt, a free line); Paint draws the chosen shape; Delete deletes the points it passes; Select selects. Each
// drag is one undo step. Collapsed, it shows the line in a thin row, and a double-click expands it.
struct Playlist::AutomationLaneView : public juce::Component,
                                      public juce::SettableTooltipClient,
                                      private DisplayTicker::Display
{
    AutomationLaneView (Playlist&, TrackID, const ParameterRef&);

    void update (TrackColourKey, bool isCollapsed); // its track's colour, whether it is a thin row, and what it shows now
    void lookAndFeelChanged() override;             // its track colour in the new look's hue

    // A click's point where nothing is: on the grid unless Alt is held, as its own undo step, and selected.
    void addPointAt (juce::Point<float>, const juce::ModifierKeys&);

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    // What a press does, from the moment the mouse goes down until it goes up, each kind a class (PlaylistAutomation.cpp).
    struct PointsDrag; // what the kinds share
    struct MovePoints;
    struct BendLine;
    struct ReplacePoints; // what Draw and Paint share
    struct DrawPoints;
    struct PaintShape;
    struct SelectPoints;
    struct ErasePoints;
    struct ForwardToPlaylist; // to the playlist's own tools (Zoom)

    Playlist& playlist;
    const TrackID track;
    const ParameterRef parameter;
    ParameterHandle handle;                // its range, value and texts
    juce::NormalisableRange<float> travel; // its range as read when the lane was made or shown again (update()), which it paints
    ParameterKind kind = ParameterKind::other;
    TrackColourKey colourKey {};
    juce::Colour colour; // colourKey's hue, worked out as it is shown and again when the look changes
    bool collapsed = false;
    std::vector<AutomationPoint> points; // as shown: read again by its own edits, and as the playlist hears of the curve's changes
    float shownValue = 0.0f;             // without points: the parameter's value its dashed line shows

    // Without points, the line shows the parameter's value, which a knob may move at any time: read ten times a second at the
    // displays' ticks, rather than heard of as a change to the song (docs/archive/performance-audit.md, U1), and the whole line
    // drawn again when it moved. Read as a part of the lane repaints (under the playhead, at each frame), it kept the tick from
    // seeing the change, and the line showed the new value only where the playhead had been.
    void tick() override;

    std::unique_ptr<TimelineGesture> gesture; // from the press until the mouse goes up
    bool isHeld() const;                      // a press does something still: a click, or a drag
    int getLineBent() const;                  // the line a press on its handle bends, or -1
    int pressed = -1;                         // the point the mouse went down on
    int hovered = -1;                         // the line, by the point it starts at, whose bend handle shows: the one under the mouse
    bool clickSelectsAlone = false;           // a click on a selected point selects it alone, unless it starts a drag
    bool clickAddsPoint = false;              // a click on empty space adds a point, unless it starts a drag
    std::optional<int> addedByClick;          // the point a click added, which a double-click it began leaves
    juce::Rectangle<float> rubberBand;        // Select

    // Geometry: the curve's area, and where positions along the control's travel (bottom to top) and beats are in it.
    juce::Rectangle<float> getCurveArea() const;
    float positionToY (float) const;
    float yToPosition (float) const; // on the parameter's steps
    float beatToX (BeatPosition) const;
    BeatPosition xToBeat (float) const;
    int getViewOffset() const;                   // where the lane starts in the view's columns (TimelineView::beatToColumn())
    BeatPosition limitBeat (BeatPosition) const; // where points can go: the song
    std::optional<int> getPointAt (juce::Point<float>) const;
    std::optional<float> getPositionAt (BeatPosition) const;      // the line's, as the engine plays the points shown
    bool isOnLine (juce::Point<float>) const;                     // anywhere along it, before the first point and after the last too
    int getLineUnder (float x) const;                             // the point that starts the line across x, or -1
    std::optional<juce::Point<float>> getHandle (int line) const; // in its middle, unless too short or flat to bend
    std::optional<int> getHandleAt (juce::Point<float>) const;    // the line whose handle is under the pointer
    juce::String getValueText (float position) const;             // the parameter's value there, as its control shows it
    juce::String describeHere (juce::Point<float>) const;         // for the hint bar
    void setHovered (int line);

    // A point's value typed in a field over it (Playlist::typeAutomationValue()): the selected points of this lane take what it
    // says. The field while it is open, and until a message after it closed.
    void typeValue (int point);
    std::unique_ptr<TypedField> valueField;

    // Escape while the mouse is down (Playlist::cancelDrag()): what the press and its drag did goes, leaving nothing to redo,
    // and what was selected is as it was. False if nothing was being done, or the playlist's own tools do it (Zoom).
    bool cancelDrag();

    void pressPoint (int index, const juce::MouseEvent&); // selects it as a click does, ready to move it
    void pullPointFrom (const juce::MouseEvent&);         // a press on the line: a point there, which a drag moves
    void refreshPoints();                                 // reads them, and repaints
    void readPoints();                                    // as the song holds them now
};

//==============================================================================
// An automation lane's header, under its track's header, on the panel's surface, with the track's mark and its folders' rails
// running on down its left edge (paintTrackStrips()): the parameter it shows (in a lane without automation, a button that
// shows another of the track's), and the track's write mode. A double-click collapses the lane to a thin row, or expands
// it, as a track's header does; dragging its bottom edge resizes the lane, collapsing it as a track collapses;
// right-clicking shows its menu.
struct Playlist::AutomationLaneHeader : public juce::Component
{
    AutomationLaneHeader (Playlist&, TrackID, const ParameterRef&);

    // The track's color, folders and write mode, the parameter's name, and whether the lane is collapsed.
    void update (const TrackRow&, const LaneRow&);
    void setStripRuns (StripRuns);                          // which of its marks run on into the row below (and from above)
    void updateColours();                                   // the write mode's and the name's, in the theme's colours
    void lookAndFeelChanged() override { updateColours(); } // another theme

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void focusOfChildComponentChanged (FocusChangeType) override;

    Playlist& playlist;
    const TrackID track;
    const ParameterRef parameter;
    TrackRow row;
    StripRuns runs;
    bool collapsed = false, automated = false;
    juce::Label nameLabel;                        // with automation: the parameter it sets
    juce::TextButton parameterButton, modeButton; // without: the parameter it shows, which a click changes
    bool resizing = false;
    int heightAtDragStart = 0;

    void showParameterMenu();
    void showModeMenu();
    bool isOnResizeEdge (juce::Point<int>) const;
};

//==============================================================================
// While it lives (a scroll, a jump along the song), the components made count against a part of a frame (Playlist.h:
// makingBudgetMs); what is left is made a turn of the message loop later.
struct Playlist::MakingPass
{
    explicit MakingPass (Playlist& p)
        : playlist (p),
          outer (! std::exchange (p.budgeted, true))
    {
        if (outer)
            playlist.making = MakingBudget (makingBudgetMs, alwaysMade);
    }

    ~MakingPass()
    {
        if (! outer)
            return;

        playlist.budgeted = false;

        if (std::exchange (playlist.making, MakingBudget()).leftSome())
            playlist.makeRestLater();
    }

    Playlist& playlist;
    const bool outer;

    JUCE_DECLARE_NON_COPYABLE (MakingPass)
};

//==============================================================================
// What the mouse is doing in the lanes, from the moment it goes down until it goes up: what the press found, and the drag
// it makes, each kind a class (PlaylistDrags.h). Pressed on a clip, a click that waited for the mouse to go up selects it.
struct Playlist::Gesture : public TimelineGesture
{
    struct LanesDrag; // what the kinds share
    struct MoveClips;
    struct TrimClip;
    struct FadeClip;
    struct SelectRange;
    struct DrawCrossfade;
    struct SlipClip;
    struct PaintClips;
    struct MuteOrDeleteClips;
    struct SelectClips;
    struct ZoomToRange;
    struct PanView;

    // The drag a press that is a click until the mouse moves far enough makes: what the tool, and what the press found, say.
    std::unique_ptr<TimelineDrag> makeCandidate (Playlist&) const;

    int startRow = -1;                      // the row it went down on
    ClipID clip;                            // the clip it went down on, if any
    std::optional<ClipZone> zone;           // and where on it
    std::optional<CrossfadeSpot> crossfade; // where two clips meet, where it went down to draw a crossfade
    bool selectsClips = false;              // with Ctrl on empty space: a drag selects the clips in a rectangle
};
} // namespace phazite::ui
