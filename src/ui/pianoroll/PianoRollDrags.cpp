// SPDX-License-Identifier: AGPL-3.0-or-later
// What the piano roll's drags in its note grid do (PianoRollDrags.h).
#include "PianoRollDrags.h"

#include <algorithm>
#include <cmath>
#include <memory>

#include <PhaziteText/ui-pianoroll.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::pianoroll;

std::unique_ptr<TimelineDrag> PianoRoll::NoteGrid::Gesture::makeCandidate (NoteGrid& noteGrid, std::vector<NoteRef> selectionBefore,
                                                                           ClipEnds clipEndsAtPress) const
{
    if (noteGrid.roll.getTool() == Tool::zoom)
        return std::make_unique<ZoomToRange> (noteGrid);

    if (noteGrid.roll.getTool() == Tool::select)
        return std::make_unique<SelectNotes> (noteGrid, std::unordered_set<NoteRef>());

    if (! note.isValid())
        return nullptr; // nothing under the mouse to drag

    if (zone == Zone::body)
        return std::make_unique<MoveNotes> (noteGrid, std::move (clipEndsAtPress), std::move (selectionBefore));

    return std::make_unique<ResizeNotes> (noteGrid, zone, std::move (clipEndsAtPress));
}

juce::Point<int> PianoRoll::NoteGrid::Gesture::GridDrag::getStart() const
{
    return gesture.getStart (roll.getView(), roll.scrollY);
}

//==============================================================================
PianoRoll::NoteGrid::Gesture::NoteDrag::NoteDrag (NoteGrid& g, Zone dragged, ClipEnds endsAtPress)
    : GridDrag (g),
      zone (dragged),
      note (gesture.note),
      clipEndsAtPress (std::move (endsAtPress))
{
}

bool PianoRoll::NoteGrid::Gesture::NoteDrag::start (const juce::MouseEvent&)
{
    if (! roll.hasProject())
        return false;

    // The note pressed is dragged with the selected notes: pressed with Ctrl or Shift while unselected, it joins them first, as
    // a clip does in the playlist.
    if (! roll.getSelectedNoteRefs().contains (note))
        roll.selectNotes ({ note }, true);

    // A note added by this click and the drag that moves it are one step, the click's.
    gesture.beginStep (roll.context, getStepName());
    setDraggedNotes (roll.getSelectedNotesHere());
    return anchor.note.isValid();
}

juce::String PianoRoll::NoteGrid::Gesture::NoteDrag::describe() const
{
    // The note under the pointer: its pitch and where it starts, and while its edges move, how long it is.
    const auto shown = getNote (roll.context, anchor.note);

    if (! shown.has_value())
        return {};

    return words::noteGrid::dragged (roll.describePitch (shown->pitch),
                                     zone == Zone::body ? roll.describePlace (shown->start)
                                                        : roll.describeSpan (shown->start, shown->start + shown->length));
}

void PianoRoll::NoteGrid::Gesture::NoteDrag::setDraggedNotes (const std::vector<NoteData>& notes)
{
    // Where each note's clip starts: no note goes before it.
    const auto shownClips = roll.getShownClips();
    originals.clear();
    anchor = {};

    for (const auto& n : notes)
    {
        const auto clip = std::find_if (shownClips.begin(), shownClips.end(), [&n] (const NoteClip& c) { return c.id == n.clip; });
        const Original original { n.getRef(),
                                  n.start,
                                  n.length,
                                  n.pitch,
                                  clip != shownClips.end() ? clip->range.getStart() : BeatPosition(),
                                  clip != shownClips.end() ? std::optional (clip->latestNoteStart) : std::nullopt };
        originals.push_back (original);

        if (n.getRef() == note)
            anchor = original;
    }
}

void PianoRoll::NoteGrid::Gesture::NoteDrag::putClipEndsBack()
{
    // The clips as long as they were at the press, which grow again to hold where the notes go now.
    restoreClipEnds (roll.context, clipEndsAtPress);
}

void PianoRoll::NoteGrid::Gesture::NoteDrag::add (std::vector<NoteData>& moved, const Original& original, BeatPosition start,
                                                  BeatDuration length, int pitch)
{
    moved.push_back ({ .clip = original.note.clip, .id = original.note.note, .pitch = pitch, .start = start, .length = length });
}

//==============================================================================
PianoRoll::NoteGrid::Gesture::MoveNotes::MoveNotes (NoteGrid& g, ClipEnds endsAtPress, std::vector<NoteRef> selectedAtPress)
    : NoteDrag (g, Zone::body, std::move (endsAtPress)),
      selectionBefore (std::move (selectedAtPress))
{
}

bool PianoRoll::NoteGrid::Gesture::MoveNotes::start (const juce::MouseEvent& e)
{
    pressed = note;
    waitedForClick = gesture.clickOnMouseUp;
    copies = e.mods.isCommandDown();
    stepIsTheDrags = ! gesture.hasStep();
    return NoteDrag::start (e);
}

juce::String PianoRoll::NoteGrid::Gesture::MoveNotes::getStepName() const
{
    return copies ? words::noteGrid::steps::copyNotes : words::noteGrid::steps::moveNotes;
}

juce::String PianoRoll::NoteGrid::Gesture::ResizeNotes::getStepName() const
{
    return words::noteGrid::steps::resizeNotes;
}

std::optional<TimelineEditor::ScrollDirections> PianoRoll::NoteGrid::Gesture::MoveNotes::getAutoScrollDirections() const
{
    return TimelineEditor::ScrollDirections::both;
}

bool PianoRoll::NoteGrid::Gesture::MoveNotes::move (const juce::MouseEvent& e)
{
    putClipEndsBack();

    // The notes move by the grid's steps from where they were, so that a note off the grid stays as far off it, and a drag up
    // or down alone moves none in time (TimelineEditor::snapMove()); none goes before its clip's start, or on to where its clip
    // doesn't play it.
    const auto beat = roll.getView().xToBeat (e.position.x);
    auto delta = roll.snapMove (anchor.start, beat - gesture.startBeat, e.mods);

    for (const auto& original : originals)
    {
        delta = BeatDuration::max (delta, original.getRoomBefore());

        if (const auto room = original.getRoomAfter())
            delta = BeatDuration::min (delta, *room);
    }

    // Up or down by rows, as far as every note stays on one. Past an edge, the row there counts (the rows scroll along).
    const auto rowAtPointer = roll.getRowAt (juce::jlimit (0, grid.getHeight() - 1, e.y));
    const auto mouseRow = rowAtPointer >= 0 ? rowAtPointer : roll.getNumRows() - 1;
    auto rowDelta = mouseRow - roll.getRowForPitch (anchor.pitch);

    for (const auto& original : originals)
        if (const auto row = roll.getRowForPitch (original.pitch); row >= 0)
            rowDelta = juce::jlimit (-row, roll.getNumRows() - 1 - row, rowDelta);

    // Copies are made as the drag first takes them somewhere: until then, nothing changes. Back where they began, they go
    // again, rather than lying on their originals, unseen and playing twice, until the mouse goes up.
    if (copies && delta == BeatDuration() && rowDelta == 0)
    {
        removeCopies();
        movedBy = {};
        movedRows = 0;
        return true;
    }

    if (copies && copied.empty())
    {
        copyDraggedNotes();

        if (! anchor.note.isValid())
            return false; // nothing was copied to move
    }

    movedBy = delta;
    movedRows = rowDelta;
    std::vector<NoteData> moved; // where the drag puts each note

    for (const auto& original : originals)
    {
        const auto row = roll.getRowForPitch (original.pitch);

        if (row < 0)
            continue;

        auto pitch = roll.getPitchForRow (row + rowDelta);

        if (const auto key = roll.getKey(); roll.snapToKey && key.has_value() && ! roll.drumMode)
            pitch = phazite::snapToKey (pitch, *key);

        add (moved, original, original.start + delta, original.length, pitch);
    }

    setNotes (roll.context, moved);

    // The note under the mouse plays when it changes pitch.
    if (const auto shown = getNote (roll.context, anchor.note); shown.has_value() && shown->pitch != auditionedPitch)
    {
        auditionedPitch = shown->pitch;
        roll.audition (anchor.note.clip, shown->pitch, shown->velocity, shown->channel);
    }

    return true;
}

void PianoRoll::NoteGrid::Gesture::MoveNotes::finish (const juce::MouseEvent& e)
{
    if (! endMoveThatWentNowhere())
        return;

    // A Ctrl+click or a Shift+click whose pointer slipped still toggles the note, as its click would. A plain press on a selected
    // note that became a drag leaves the selection as it was: a drag by less than half a grid step moves nothing, and isn't a
    // click that selects the note alone.
    if (waitedForClick && (e.mods.isCommandDown() || e.mods.isShiftDown()) && getNote (roll.context, pressed).has_value())
    {
        roll.selectNotes (selectionBefore, false);
        grid.clickNote (pressed, e.mods);
    }
}

void PianoRoll::NoteGrid::Gesture::MoveNotes::copyDraggedNotes()
{
    // Copies of the notes as they are, where they are, which are what is selected and moves from here on.
    originalsOfCopies = originals;
    anchorOfCopies = anchor;
    std::vector<NoteData> notes;

    for (const auto& original : originals)
        if (const auto n = getNote (roll.context, original.note))
            notes.push_back (*n);

    const auto anchorIndex =
        std::find_if (notes.begin(), notes.end(), [this] (const NoteData& n) { return n.getRef() == note; }) - notes.begin();
    selectionBeforeCopies = roll.getSelectedRefsHere();
    copied = replaceNotes (roll.context, {}, notes);
    roll.selectNotes (copied, false);

    if (juce::isPositiveAndBelow ((int) anchorIndex, (int) copied.size()))
        note = copied[(size_t) anchorIndex];

    notes.clear();

    for (const auto& ref : copied)
        if (const auto n = getNote (roll.context, ref))
            notes.push_back (*n);

    setDraggedNotes (notes);
}

void PianoRoll::NoteGrid::Gesture::MoveNotes::removeCopies()
{
    if (copied.empty())
        return;

    // In the drag's step, which a drag that ends where it began takes back whole.
    deleteNotes (roll.context, copied);
    copied.clear();
    originals = originalsOfCopies;
    anchor = anchorOfCopies;
    note = pressed;
    roll.selectNotes (selectionBeforeCopies, false);
}

bool PianoRoll::NoteGrid::Gesture::MoveNotes::endMoveThatWentNowhere()
{
    if (movedBy != BeatDuration() || movedRows != 0)
        return false;

    // The notes are where they began: a step the drag began is taken back, leaving nothing to undo or redo, and copies made on
    // the way go, which would lie on their originals, unseen and playing twice.
    if (stepIsTheDrags)
        gesture.rollBack();
    else if (! copied.empty())
        deleteNotes (roll.context, copied);

    if (! copied.empty())
        roll.selectNotes (selectionBeforeCopies, false);

    return true;
}

//==============================================================================
std::optional<TimelineEditor::ScrollDirections> PianoRoll::NoteGrid::Gesture::ResizeNotes::getAutoScrollDirections() const
{
    return TimelineEditor::ScrollDirections::sideways;
}

bool PianoRoll::NoteGrid::Gesture::ResizeNotes::move (const juce::MouseEvent& e)
{
    putClipEndsBack();

    const auto beat = roll.getView().xToBeat (e.position.x);
    std::vector<NoteData> moved; // where the drag puts each note

    if (zone == Zone::end)
    {
        const auto end = roll.snap (anchor.start + anchor.length + (beat - gesture.startBeat), e.mods);
        const auto change = end - (anchor.start + anchor.length);

        for (const auto& original : originals)
            add (moved, original, original.start, original.length + change, original.pitch);

        setNotes (roll.context, moved);

        if (const auto shown = getNote (roll.context, anchor.note))
            roll.lastLength = shown->length;

        return true;
    }

    // The starts move and the ends stay, but no note gets shorter than the minimum or starts before its clip.
    auto change = roll.snap (anchor.start + (beat - gesture.startBeat), e.mods) - anchor.start;

    for (const auto& original : originals)
    {
        change = BeatDuration::min (change, original.length - getMinimumNoteLength());
        change = BeatDuration::max (change, original.getRoomBefore());

        if (const auto room = original.getRoomAfter())
            change = BeatDuration::min (change, *room);
    }

    for (const auto& original : originals)
        add (moved, original, original.start + change, original.length - change, original.pitch);

    setNotes (roll.context, moved);
    return true;
}

//==============================================================================
PianoRoll::NoteGrid::Gesture::SelectNotes::SelectNotes (NoteGrid& g, std::unordered_set<NoteRef> alreadySelected)
    : GridDrag (g),
      selectedBefore (std::move (alreadySelected))
{
}

bool PianoRoll::NoteGrid::Gesture::SelectNotes::start (const juce::MouseEvent& e)
{
    if (e.mods.isCommandDown())
        selectedBefore = roll.getSelectedNoteRefs();

    return true;
}

bool PianoRoll::NoteGrid::Gesture::SelectNotes::move (const juce::MouseEvent& e)
{
    grid.rubberBand = juce::Rectangle<int> (getStart(), e.getPosition());
    std::vector<NoteRef> inside;

    for (const auto& n : roll.getDrawnNotes().notes) // as painted, the song's as it is now
        if (roll.getNoteBounds (n).intersects (grid.rubberBand.toFloat()) || selectedBefore.contains (n.getRef()))
            inside.push_back (n.getRef());

    roll.selectNotes (inside, false);
    grid.repaint();
    return true;
}

//==============================================================================
PianoRoll::NoteGrid::Gesture::PaintNotes::PaintNotes (NoteGrid& g, std::vector<int> pitches, BeatPosition origin)
    : GridDrag (g),
      paintPitches (std::move (pitches)),
      paintOrigin (origin)
{
}

bool PianoRoll::NoteGrid::Gesture::PaintNotes::move (const juce::MouseEvent& e)
{
    // The notes at each step of the grid from the step the drag began on to the pointer, either way, each as long as the step.
    if (paintPitches.empty())
        return true;

    constexpr int maxStepsAtOnce = 512;
    const auto pointer = roll.getView().xToBeat (e.position.x);
    std::vector<BeatPosition> starts; // of the steps not painted yet

    if (! painted.has_value())
    {
        starts.push_back (paintOrigin);
        painted = { paintOrigin, paintOrigin };
    }

    for (auto next = painted->getStart(); (int) starts.size() < maxStepsAtOnce && pointer < next; painted = painted->withStart (next))
    {
        next += roll.getGridMove (next, -1);
        starts.push_back (next);
    }

    for (auto next = painted->getEnd(); (int) starts.size() < maxStepsAtOnce; painted = painted->withEnd (next))
    {
        next += roll.getGridMove (next, 1);

        if (next > pointer)
            break;

        starts.push_back (next);
    }

    const auto notes = roll.getDrawnNotes().notes; // a copy: the steps below add notes

    for (const auto start : starts)
    {
        const auto length = roll.getGridMove (start, 1);

        // On a track without clips, the first note starts one.
        auto clip = roll.getClipForNewNote (start);

        if (! clip.isValid() && roll.getShownClips().empty())
            clip = roll.makeClipForNewNotes();

        if (! clip.isValid())
            continue;

        std::vector<NoteRef> added;

        for (const auto pitch : paintPitches)
        {
            const auto taken = std::any_of (notes.begin(), notes.end(), [pitch, start] (const NoteData& n)
                                            { return n.pitch == pitch && std::abs ((n.start - start).inBeats()) < 1.0e-6; });

            if (! taken)
                if (const auto n = addNote (roll.context, clip, pitch, start, length, roll.lastVelocity); n.isValid())
                    added.push_back (n);
        }

        if (added.empty())
            continue;

        roll.selectNotes (added, paintedAny);

        if (! paintedAny)
            roll.audition (clip, paintPitches, roll.lastVelocity);

        paintedAny = true;
    }

    return true;
}

//==============================================================================
PianoRoll::NoteGrid::Gesture::EraseOrMuteNotes::EraseOrMuteNotes (NoteGrid& g, bool erases, bool deselectsIfNothingDeleted)
    : GridDrag (g),
      erase (erases),
      deselectIfNothingDeleted (deselectsIfNothingDeleted)
{
}

bool PianoRoll::NoteGrid::Gesture::EraseOrMuteNotes::move (const juce::MouseEvent& e)
{
    const auto hit = grid.getNoteAt (e.position);

    // Each note once per drag, however long the mouse stays on it.
    if (! hit.has_value() || ! passed.doOnce (hit->getRef()))
        return true;

    if (erase)
        deleteNotes (roll.context, { hit->getRef() });
    else
        toggleNotesMuted (roll.context, { hit->getRef() });

    return true;
}

void PianoRoll::NoteGrid::Gesture::EraseOrMuteNotes::finish (const juce::MouseEvent&)
{
    if (deselectIfNothingDeleted && ! passed.hasDoneAny())
        roll.selectNotes ({}, false); // a right-click on empty grid
}

//==============================================================================
bool PianoRoll::NoteGrid::Gesture::ZoomToRange::move (const juce::MouseEvent& e)
{
    grid.rubberBand = juce::Rectangle<int> (getStart(), e.getPosition()).withY (0).withHeight (grid.getHeight());
    grid.repaint();
    return true;
}

void PianoRoll::NoteGrid::Gesture::ZoomToRange::finish (const juce::MouseEvent&)
{
    const auto& band = grid.rubberBand;

    if (band.getWidth() <= TimelineGesture::dragThreshold)
        return;

    roll.rememberZoom(); // for Zoom Back
    roll.zoomTo ({ roll.getView().xToBeat (band.getX()), roll.getView().xToBeat (band.getRight()) });
}

//==============================================================================
PianoRoll::NoteGrid::Gesture::PanView::PanView (NoteGrid& g)
    : GridDrag (g),
      viewStart (g.roll.getView().start)
{
}

bool PianoRoll::NoteGrid::Gesture::PanView::move (const juce::MouseEvent& e)
{
    // The notes follow the pointer, as a page dragged by hand does: at the display's next frame, straight there
    // (TimelineEditor::scrollViewTo()).
    roll.pauseFollowing();
    roll.scrollViewTo (viewStart - BeatDuration::fromBeats (e.getDistanceFromDragStartX() / roll.getView().pixelsPerBeat), false);
    roll.scrollRowsTo (gesture.startScrollY - e.getDistanceFromDragStartY());
    return true;
}

void PianoRoll::NoteGrid::Gesture::PanView::cancel()
{
    roll.setViewStart (viewStart);
    roll.setScrollY (gesture.startScrollY);
}
} // namespace phazite::ui
