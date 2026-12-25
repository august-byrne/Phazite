// SPDX-License-Identifier: AGPL-3.0-or-later
// The playlist's drags in its lanes, each kind a class (ui/timeline/TimelineGesture.h), for PlaylistTools.cpp, which makes
// them as the mouse goes down, and PlaylistDrags.cpp, which holds what they do.
#pragma once

#include "PlaylistParts.h"
#include "model/arrangement/PlaylistModel.h"
#include "ui/timeline/TimelineGesture.h"

#include <optional>
#include <vector>

namespace phazite::ui
{
// What the kinds share: the playlist, and the press, which holds the drag's undo step.
struct Playlist::Gesture::LanesDrag : public TimelineDrag
{
    explicit LanesDrag (Playlist& p)
        : playlist (p),
          gesture (*p.gesture)
    {
    }

    BeatPosition getBeatAt (const juce::MouseEvent&) const;
    int getRowAt (const juce::MouseEvent&) const; // where the pointer is, or at the edge it is past
    juce::Point<int> getStart() const;            // where the mouse went down, in the lanes as they are now

    // Whether the pointer, so far along the song from the press, is further from it than another clip's edge catches from
    // (Playlist::findClipEdge()). Until then none does, so that a click whose pointer slips takes a clip nowhere.
    bool isClearOfPress (BeatDuration pointed) const;

    Playlist& playlist;
    Gesture& gesture;
};

//==============================================================================
// Clips moved along their tracks and between them: the clip pressed with the rest of the selection, or a clip the Draw tool
// placed at the press. With Ctrl, copies of them move instead, and with Ctrl and Shift, aliases (copies that stay linked to
// their originals): made once the drag moves them, so that a Ctrl+click whose pointer slipped a few pixels leaves no copies on
// the clips. One undo step with what the press did; one that moves nothing in the end is taken back.
struct Playlist::Gesture::MoveClips : public LanesDrag
{
    explicit MoveClips (Playlist&);                        // a press on a clip: starts once the mouse has moved far enough
    MoveClips (Playlist&, ClipID placed, BeatPosition at); // a clip the press placed, which moves from the press

    bool start (const juce::MouseEvent&) override;
    bool move (const juce::MouseEvent&) override;
    void finish (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::both;
    }
    juce::String describe() const override;

    // A clip being moved, and where it started: its row, and its track and place there, whose automation goes with it.
    struct MovingClip
    {
        ClipID clip;
        BeatPosition start;
        int row = -1;
        ClipPlace place {};
    };

    ClipID clip; // the clip under the mouse, or its copy once copies move; it is the one that snaps
    std::vector<MovingClip> moving;
    BeatPosition anchorStart; // where it started
    int rowOffset = 0;        // how many rows the moving clips have moved
    juce::String refusal;     // why they can't go to the row under the pointer, for the hint bar; empty where they can
    BeatDuration moved;       // and how far along
    bool copying = false;     // copies (or aliases) of the clips move, and the originals stay

    // A move that began as a drag: the clip the mouse went down on, also while its copy is what moves; whether its click
    // waited for the mouse to go up; whether the drag began the undo step, so that one that moves nothing in the end is taken
    // back; and with Ctrl, that copies move, or aliases, with what was selected until they were made.
    ClipID pressed;
    bool waitedForClick = false, stepIsTheDrags = false, copies = false, aliases = false;
    std::vector<ClipID> clipsBeforeCopies;

    // What was selected already, as the drag began: a Ctrl+click whose pointer slipped toggles the clip in it.
    std::vector<TrackID> tracksBefore;
    std::vector<ClipID> clipsBefore;
    std::vector<SectionID> sectionsBefore;

    // Another clip's start or end that the clip under the pointer catches by its own start or end, whichever is nearer (Playlist::
    // findClipEdge()), and how far that takes it, given how far the pointer and the grid do.
    struct Caught
    {
        BeatPosition edge;
        BeatDuration delta;
    };

    std::optional<Caught> findCaught (BeatDuration pointed, BeatDuration onGrid, juce::ModifierKeys) const;
    bool originalsStay() const { return copies && ! copying; } // Ctrl held and no copy made yet: `moving` holds the originals
    void setMovingClips (const std::vector<ClipID>&);          // what the drag moves, as it is now
    void copyMovingClips();                                    // Ctrl+drag: the copies, which move from here on
    void removeCopies();                                       // and back where they began, the copies go
    void endMoveThatWentNowhere (const juce::ModifierKeys&);   // as the mouse goes up with the clips where they began
};

//==============================================================================
// A clip's start or end, trimmed to the pointer, on the grid unless Alt is held.
struct Playlist::Gesture::TrimClip : public LanesDrag
{
    TrimClip (Playlist&, bool trimsStart);

    bool start (const juce::MouseEvent&) override;
    bool move (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::sideways;
    }
    juce::String describe() const override;

    const ClipID clip;
    const bool atStart;
};

//==============================================================================
// An audio clip's fade in or out, as long as the pointer is far from the clip's edge.
struct Playlist::Gesture::FadeClip : public LanesDrag
{
    FadeClip (Playlist&, bool fadesIn);

    bool start (const juce::MouseEvent&) override;
    bool move (const juce::MouseEvent&) override;

    const ClipID clip;
    const bool fadeIn;
};

//==============================================================================
// A time range selected across tracks, from where the drag began to the pointer, across the rows between them. It is the
// selection from the start: nothing else stays selected, so Delete can't take a whole track when a range was meant. With FL
// Studio's keymap it loops, and is played from its start, as a loop made by hand is.
struct Playlist::Gesture::SelectRange : public LanesDrag
{
    using LanesDrag::LanesDrag;

    bool start (const juce::MouseEvent&) override;
    bool move (const juce::MouseEvent&) override;
    void finish (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::both;
    }
    juce::String describe() const override;
};

//==============================================================================
// Where two audio clips meet: a crossfade drawn as long as the drag, each playing over the other.
struct Playlist::Gesture::DrawCrossfade : public LanesDrag
{
    DrawCrossfade (Playlist&, const CrossfadeSpot&);

    bool start (const juce::MouseEvent&) override;
    bool move (const juce::MouseEvent&) override;

    const CrossfadeSpot spot;
};

//==============================================================================
// The Slip tool: what is inside a clip follows the pointer, and the clip stays where it is.
struct Playlist::Gesture::SlipClip : public LanesDrag
{
    SlipClip (Playlist&, ClipID);

    bool move (const juce::MouseEvent&) override;

    const ClipID clip;
    const double startOffset; // the clip's offset when the drag began, in seconds
};

//==============================================================================
// The Paint tool: after the clip the press placed, another copy each time the pointer passes the end of the last one.
struct Playlist::Gesture::PaintClips : public LanesDrag
{
    PaintClips (Playlist&, BeatPosition nextStart);

    bool move (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::sideways;
    }

    BeatPosition nextPaintStart; // where the next copy goes
};

//==============================================================================
// The Mute and Delete tools (and right-click, in FL Studio's keymap): each clip the pointer passes over, once.
struct Playlist::Gesture::MuteOrDeleteClips : public LanesDrag
{
    MuteOrDeleteClips (Playlist&, bool deletes);

    bool move (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::both;
    }

    const bool deleteThem;
    OncePerDrag passed;
};

//==============================================================================
// The rectangle of the Select tool, and of Ctrl and a drag on empty space with the others: the clips in it, with Ctrl added to
// the clips selected as the drag began. Nothing else stays selected, so that Delete takes the clips and no section or track.
struct Playlist::Gesture::SelectClips : public LanesDrag
{
    using LanesDrag::LanesDrag;

    bool start (const juce::MouseEvent&) override;
    bool move (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::both;
    }

    std::vector<ClipID> clipsBefore;
};

//==============================================================================
// The Zoom tool's range: the time dragged across fills the playlist as the mouse goes up.
struct Playlist::Gesture::ZoomToRange : public LanesDrag
{
    using LanesDrag::LanesDrag;

    bool move (const juce::MouseEvent&) override;
    void finish (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::sideways;
    }
};

//==============================================================================
// The middle button: moves the view, as in the piano roll, and never edits.
struct Playlist::Gesture::PanView : public LanesDrag
{
    explicit PanView (Playlist&);

    bool move (const juce::MouseEvent&) override;
    void cancel() override;

    const BeatPosition viewStart; // where the view started
};
} // namespace phazite::ui
