// SPDX-License-Identifier: AGPL-3.0-or-later
// The playlist's parts, for its own .cpp files: Playlist.cpp is the view (the lanes, the panel's layout, and what it
// listens to), PlaylistRows.cpp lays out the tracks' rows and their clips, PlaylistTools.cpp is the tools (the mouse in
// the lanes), PlaylistDrops.cpp takes files and browser items dropped on it, PlaylistAutomation.cpp shows the automation
// lanes under the tracks and edits them, PlaylistTracks.cpp handles the track headers and their menus, and holds the
// playlist's commands, and PlaylistRecording.cpp shows what is being recorded as it comes in.
#pragma once

#include "Playlist.h"
#include "model/transport/RecordingModel.h"
#include "ui/components/TypedField.h"
#include "ui/timeline/TimelineGesture.h"

#include <map>
#include <utility>

namespace phazite::ui
{
//==============================================================================
// What is being recorded on a track, as the playlist shows it (PlaylistRecording.cpp): what the model says of it, an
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
// Logic, Cubase and REAPER. Right-clicking it offers a folder or a return track too.
struct Playlist::AddTrackRow : public juce::Button
{
    explicit AddTrackRow (Playlist&);

    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    void mouseDown (const juce::MouseEvent&) override;

    Playlist& playlist;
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
                                      private juce::Timer
{
    AutomationLaneView (Playlist&, TrackID, const ParameterRef&);

    void update (juce::Colour, bool isCollapsed); // its color, whether it is a thin row, and what it shows now

    // A click's point where nothing is: on the grid unless Alt is held, as its own undo step, and selected.
    void addPointAt (juce::Point<float>, const juce::ModifierKeys&);

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    // What a press does once it drags.
    enum class Drag
    {
        none,
        pending, // not dragging yet: a click, unless the mouse moves far enough
        movePoints,
        bend,
        draw,
        paint,
        select,
        erase,
        forward // to the playlist's own tools (Zoom)
    };

    Playlist& playlist;
    const TrackID track;
    const ParameterRef parameter;
    ParameterHandle handle;                // its range, value and texts
    juce::NormalisableRange<float> travel; // its range as read when the lane was made or shown again (update()), which it paints
    ParameterKind kind = ParameterKind::other;
    juce::Colour colour;
    bool collapsed = false;
    std::vector<AutomationPoint> points; // as shown: read again by its own edits, and as the playlist hears of the curve's changes
    float shownValue = 0.0f;             // without points: the parameter's value its dashed line shows

    // Without points, the line shows the parameter's value, which a knob may move at any time: read a few times a second,
    // rather than heard of as a change to the song (docs/archive/performance-audit.md, U1), and the whole line drawn again when it
    // moved. Read as a part of the lane repaints (under the playhead, at each frame), it kept the timer from seeing the change,
    // and the line showed the new value only where the playhead had been.
    void timerCallback() override;

    Drag drag = Drag::none, pendingDrag = Drag::none;
    TimelineGesture gesture;
    juce::Point<float> start;            // where the mouse went down
    std::vector<AutomationPoint> before; // the points then
    std::vector<int> moving;             // the points that move
    int pressed = -1;                    // the point, or the line after the point, the mouse went down on
    int hovered = -1;                    // the line, by the point it starts at, whose bend handle shows: the one under the mouse
    bool clickSelectsAlone = false;      // a click on a selected point selects it alone, unless it starts a drag
    float valueDrag = 0.0f;              // how far a drag has moved the points up or down, in pixels, each move a fifth with Shift
    float lastDragY = 0.0f;              // and where the drag was last
    std::optional<int> addedByClick;     // the point a click on empty space added, which a double-click it began leaves
    std::map<double, float> steps;       // Draw: each grid cell's position, by its start in beats
    std::vector<AutomationPoint> stroke; // Draw with Alt: the free line, by beat
    std::optional<BeatRange> drawn;      // Draw and Paint: what they have replaced so far
    std::vector<int> selectedBefore;     // Select with Ctrl: the points selected when it began
    juce::Rectangle<float> rubberBand;   // Select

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
    SelectionAtPress selectionAtPress;

    void pressPoint (int index, const juce::ModifierKeys&); // selects it as a click does, ready to move it
    void pullPointFrom (const juce::MouseEvent&);           // a press on the line: a point there, which a drag moves
    void beginDrag (const juce::MouseEvent&);
    void dragPoints (const juce::MouseEvent&);
    void bendLine (const juce::MouseEvent&);
    void drawTo (const juce::MouseEvent&);
    void paintTo (const juce::MouseEvent&);
    void selectIn (juce::Rectangle<float>, bool addToSelection);
    void eraseAt (juce::Point<float>);
    void replaceDrawn (BeatRange, std::vector<AutomationPoint>); // keeps what was there outside it, as it was
    void refreshPoints();                                        // reads them, and repaints
    void readPoints();                                           // as the song holds them now
};

//==============================================================================
// An automation lane's header, under its track's header, with the track's color and its folders' rails running on down its
// left edge (paintTrackStrips()): the parameter it shows (in a lane without automation, a button that shows another of the
// track's), and the track's write mode. A double-click collapses the lane to a thin row, or expands it, as a track's
// header does; dragging its bottom edge resizes the lane, collapsing it as a track collapses; right-clicking shows its menu.
struct Playlist::AutomationLaneHeader : public juce::Component
{
    AutomationLaneHeader (Playlist&, TrackID, const ParameterRef&);

    // The track's color, folders and write mode, the parameter's name, and whether the lane is collapsed.
    void update (const TrackRow&, const LaneRow&);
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
        {
            playlist.makeUntil = juce::Time::getMillisecondCounterHiRes() + makingBudgetMs;
            playlist.makingLeft = false;
            playlist.madeThisPass = 0;
        }
    }

    ~MakingPass()
    {
        if (! outer)
            return;

        playlist.budgeted = false;

        if (playlist.makingLeft)
            playlist.makeRestLater();
    }

    Playlist& playlist;
    const bool outer;

    JUCE_DECLARE_NON_COPYABLE (MakingPass)
};

//==============================================================================
// What the mouse is doing in the lanes, from the moment it goes down until it goes up.
struct Playlist::Gesture : public TimelineGesture
{
    enum class Kind
    {
        pending, // not dragging yet: a click, unless the mouse moves far enough
        move,
        trimStart,
        trimEnd,
        fadeIn,
        fadeOut,
        selectRange,
        crossfade,
        slip,   // the Slip tool
        paint,  // the Paint tool
        mute,   // the Mute tool, over clips
        erase,  // the Delete tool (or right-click, in FL Studio's keymap), over clips
        select, // the Select tool's rectangle
        zoom,   // the Zoom tool's range
        pan     // the middle button: moves the view, as in the piano roll, and never edits
    };

    // A clip being moved, and where it started: its row, and its track and place there, whose automation goes with it.
    struct MovingClip
    {
        ClipID clip;
        BeatPosition start;
        int row = -1;
        ClipPlace place {};
    };

    // Which ways the lanes scroll when this drags past their edges, if at all.
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const
    {
        switch (kind)
        {
            case Kind::move:
            case Kind::selectRange:
            case Kind::mute:
            case Kind::erase:
            case Kind::select:
                return TimelineEditor::ScrollDirections::both;
            case Kind::trimStart:
            case Kind::trimEnd:
            case Kind::paint:
            case Kind::zoom:
                return TimelineEditor::ScrollDirections::sideways;
            case Kind::pending:
            case Kind::fadeIn:
            case Kind::fadeOut:
            case Kind::crossfade:
            case Kind::slip:
            case Kind::pan:
            default:
                return std::nullopt;
        }
    }

    Kind kind = Kind::pending;
    ClipID clip;                  // the clip the mouse went down on, if any
    std::optional<ClipZone> zone; // and where on it
    int startRow = -1;            // the row it went down on

    std::vector<MovingClip> moving;
    BeatPosition anchorStart; // where the clip under the mouse (or its copy) started; it is the one that snaps
    int rowOffset = 0;        // how many rows the moving clips have moved
    juce::String refusal;     // why they can't go to the row under the pointer, for the hint bar; empty where they can
    BeatDuration moved;       // and how far along
    bool copying = false;     // copies (or aliases) of the clips move, and the originals stay

    // A move that began as a drag (Playlist::beginDrag()): the clip the mouse went down on, also while its copy is what moves;
    // whether its click waited for the mouse to go up (clickOnMouseUp, as it was); whether the drag began the undo step, so
    // that one that moves nothing in the end is taken back; and with Ctrl, that copies move, or aliases, made once the drag
    // moves them, with what was selected until then.
    ClipID pressed;
    bool waitedForClick = false, stepIsTheDrags = false, copies = false, aliases = false;
    std::vector<ClipID> clipsBeforeCopies;

    std::optional<CrossfadeSpot> crossfade; // where the mouse went down to draw a crossfade
    double startOffset = 0.0;               // Slip: the clip's offset when the drag began, in seconds
    BeatPosition panViewStart;              // the middle button: where the view started

    // Select with Ctrl, and a move: what was selected already, as the drag began.
    std::vector<TrackID> tracksBefore;
    std::vector<ClipID> clipsBefore;
    std::vector<SectionID> sectionsBefore;

    SelectionAtPress selectionAtPress; // which Escape puts back (Playlist::cancelDrag())
};
} // namespace phazite::ui
