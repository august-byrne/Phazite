// SPDX-License-Identifier: AGPL-3.0-or-later
// The piano roll's drags in its note grid, each kind a class (ui/timeline/TimelineGesture.h), for PianoRollNoteTools.cpp,
// which makes them as the mouse goes down, and PianoRollDrags.cpp, which holds what they do.
#pragma once

#include "PianoRollParts.h"
#include "ui/timeline/TimelineGesture.h"

#include <optional>
#include <unordered_set>
#include <vector>

namespace phazite::ui
{
// What the kinds share: the grid, the piano roll, and the press, which holds the drag's undo step.
struct PianoRoll::NoteGrid::Gesture::GridDrag : public TimelineDrag
{
    explicit GridDrag (NoteGrid& g)
        : grid (g),
          roll (g.roll),
          gesture (*g.gesture)
    {
    }

    juce::Point<int> getStart() const; // where the mouse went down, in the grid as it is now (it may have scrolled since)

    NoteGrid& grid;
    PianoRoll& roll;
    Gesture& gesture;
};

//==============================================================================
// Notes moved or resized: the note pressed (or added by the press) with the selected notes. One undo step with what the press
// did (a note added, then moved). The hint bar says where the note under the pointer is: "E4 at 3.2.1".
struct PianoRoll::NoteGrid::Gesture::NoteDrag : public GridDrag
{
    NoteDrag (NoteGrid&, Zone, ClipEnds endsAtPress);

    bool start (const juce::MouseEvent&) override;
    juce::String describe() const override;

    // A note as it was when the drag began, and where its clip starts (no note goes before it).
    struct Original
    {
        NoteRef note;
        BeatPosition start;
        BeatDuration length;
        int pitch = 60;
        BeatPosition clipStart;
        std::optional<BeatPosition> latestStart {}; // its clip's NoteClip::latestNoteStart

        // How far back its start can go: to its clip's start, and not at all if it starts before it already (a note that a
        // split or a trim cut), which then stays where it is rather than being pulled to the clip's start.
        BeatDuration getRoomBefore() const noexcept { return BeatDuration::min (BeatDuration(), clipStart - start); }

        // And how far on: to where its clip, grown as far as it can, still plays it, so that a drag can't leave it in its
        // clip unplayed, where the piano roll wouldn't show it, nor bring the notes dragged with it closer together. None
        // for a note whose clip isn't shown.
        std::optional<BeatDuration> getRoomAfter() const noexcept
        {
            return latestStart.has_value() ? std::optional (BeatDuration::max (BeatDuration(), *latestStart - start)) : std::nullopt;
        }
    };

    virtual juce::String getStepName() const = 0;

    void setDraggedNotes (const std::vector<NoteData>&); // what the drag moves or resizes, as it is now
    void putClipEndsBack();                              // the clips as long as they were at the press, before each step
    static void add (std::vector<NoteData>&, const Original&, BeatPosition start, BeatDuration length, int pitch);

    const Zone zone;
    NoteRef note; // the note under the mouse, or its copy once copies move
    std::vector<Original> originals;
    Original anchor;          // the note under the mouse, as it was
    ClipEnds clipEndsAtPress; // where the shown clips ended as the mouse went down, which each step puts back
};

//==============================================================================
// Notes moved along and across rows. With Ctrl, copies of them move, as the playlist copies clips (Phazite's one meaning for
// Ctrl): made once the drag moves them, so that a Ctrl+click whose pointer slipped a few pixels leaves no copies on the notes.
// One that moves nothing in the end is taken back.
struct PianoRoll::NoteGrid::Gesture::MoveNotes : public NoteDrag
{
    MoveNotes (NoteGrid&, ClipEnds endsAtPress, std::vector<NoteRef> selectedAtPress);

    bool start (const juce::MouseEvent&) override;
    bool move (const juce::MouseEvent&) override;
    void finish (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override;
    juce::String getStepName() const override;

    void copyDraggedNotes();       // the copies, which move from here on
    void removeCopies();           // and back where they began, the copies go
    bool endMoveThatWentNowhere(); // as the mouse goes up: whether the move left its notes where they began

    std::vector<NoteRef> selectionBefore;       // the notes here selected when the mouse went down, for a click that slipped
    NoteRef pressed {};                         // the note the mouse went down on, also while its copy is what moves
    bool waitedForClick = false;                // the press's click waited for the mouse to go up
    bool stepIsTheDrags = false;                // the drag began the undo step: one that moves nothing in the end is taken back
    bool copies = false;                        // Ctrl+drag: copies of the notes move
    std::vector<NoteRef> copied;                // the copies, once made,
    std::vector<NoteRef> selectionBeforeCopies; // and what was selected until then,
    std::vector<Original> originalsOfCopies;    // and the notes they copy, which move again if the copies go
    Original anchorOfCopies;
    BeatDuration movedBy; // how far the notes are from where they began,
    int movedRows = 0;    // along and in rows
    int auditionedPitch = -1;
};

//==============================================================================
// Notes' starts or ends moved together, the other ends staying where they are.
struct PianoRoll::NoteGrid::Gesture::ResizeNotes : public NoteDrag
{
    using NoteDrag::NoteDrag;

    bool move (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override;
    juce::String getStepName() const override;
};

//==============================================================================
// A rectangle: the notes in it, with Ctrl added to those selected as it began.
struct PianoRoll::NoteGrid::Gesture::SelectNotes : public GridDrag
{
    SelectNotes (NoteGrid&, std::unordered_set<NoteRef> alreadySelected);

    bool start (const juce::MouseEvent&) override;
    bool move (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::both;
    }

    std::unordered_set<NoteRef> selectedBefore;
};

//==============================================================================
// The Paint tool: the notes (a chord, with a chord stamp) laid at each step of the grid from the step the drag began on to the
// pointer, either way, on the row it began on. The first replace the selection, as a click's note does; the rest join them.
struct PianoRoll::NoteGrid::Gesture::PaintNotes : public GridDrag
{
    PaintNotes (NoteGrid&, std::vector<int> pitches, BeatPosition origin);

    bool move (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::sideways;
    }

    const std::vector<int> paintPitches;
    const BeatPosition paintOrigin;
    std::optional<BeatRange> painted; // from the first step of the grid painted so far to the last's start: none yet
    bool paintedAny = false;
};

//==============================================================================
// The Delete and Mute tools, and right-click: each note the pointer passes over, once. A right-click on empty grid that
// deletes nothing clears the selection.
struct PianoRoll::NoteGrid::Gesture::EraseOrMuteNotes : public GridDrag
{
    EraseOrMuteNotes (NoteGrid&, bool erases, bool deselectsIfNothingDeleted);

    bool move (const juce::MouseEvent&) override;
    void finish (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::both;
    }

    const bool erase;
    const bool deselectIfNothingDeleted;
    OncePerDrag passed;
};

//==============================================================================
// The Zoom tool's range: the time dragged across fills the grid as the mouse goes up.
struct PianoRoll::NoteGrid::Gesture::ZoomToRange : public GridDrag
{
    using GridDrag::GridDrag;

    bool move (const juce::MouseEvent&) override;
    void finish (const juce::MouseEvent&) override;
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::sideways;
    }
};

//==============================================================================
// The middle button, whatever the tool, as in FL Studio: moves the view, and never edits.
struct PianoRoll::NoteGrid::Gesture::PanView : public GridDrag
{
    explicit PanView (NoteGrid&);

    bool move (const juce::MouseEvent&) override;
    void cancel() override;

    const BeatPosition viewStart; // where the view started
};
} // namespace phazite::ui
