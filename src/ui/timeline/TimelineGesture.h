// SPDX-License-Identifier: AGPL-3.0-or-later
// What the editors' tools do while the mouse is down (roadmap phase A2). A press makes a drag (TimelineDrag): each kind of
// drag is a class of its own, in a file with the drags of its area, which keeps what it alone needs. TimelineGesture is the
// press and drives its drag: where the mouse went down, when the press becomes a drag (until then it is a click), the undo
// step of what the drag changes, and what was selected, which Escape puts back. The editors' mouse callbacks choose which drag
// a press makes and hand the events on.
#pragma once

#include "TimelineEditor.h"
#include "TimelineView.h"
#include "model/arrangement/SongRange.h"
#include "model/arrangement/SongSelection.h"
#include "model/base/IDs.h"
#include "model/commands/SongGesture.h"
#include "model/project/ProjectContext.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite::ui
{
// Everything selected in the open project as the mouse went down, whatever its kind (tracks, clips, sections, devices, notes
// with the clips they are of, automation points), and the time range selected across tracks: what Escape puts back as it
// takes a drag back (TimelineEditor::keyPressed()).
struct SelectionAtPress
{
    static SelectionAtPress take (ProjectContext&);
    void putBack (ProjectContext&) const; // changes nothing where it is so already

    std::vector<TrackID> tracks;
    std::vector<ClipID> clips;
    std::vector<SectionID> sections;
    std::vector<DeviceID> devices;
    std::vector<ClipID> noteClips;
    std::vector<NoteRef> notes;
    SongSelection::AutomationPoints points;
    std::optional<std::pair<BeatRange, std::vector<TrackID>>> range;
};

//==============================================================================
// A kind of drag: what the mouse does from the moment a press becomes a drag until it goes up. A press makes it, from what
// was under the mouse, either running from the press (what the press began goes on: the Delete tool's drag, a clip the Draw
// tool placed, then moved) or as a candidate, which starts once the mouse has moved far enough (TimelineGesture). It is made
// at the press, so that the mouse's moves make nothing.
class TimelineDrag
{
public:
    virtual ~TimelineDrag() = default;

    // A candidate the mouse has moved far enough to start, with the keys as they are now (Ctrl copies what a move takes): it
    // begins its undo step here, if it changes the song. False where it finds nothing to drag: it does nothing more.
    virtual bool start (const juce::MouseEvent&) { return true; }

    // Each report of the mouse while it drags, and each repeat while the mouse rests past an edge, after the view scrolled.
    // False where it can go no further (what it holds is gone): it does nothing more until the mouse goes up.
    virtual bool move (const juce::MouseEvent&) = 0;

    // The mouse went up: what it did stays, in its step.
    virtual void finish (const juce::MouseEvent&) {}

    // Escape, after its step was taken back and what was selected put back: what it changed outside the song goes back too
    // (the view a pan moved).
    virtual void cancel() {}

    // Which ways the view scrolls when it drags past the edges, if at all.
    virtual std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const { return std::nullopt; }

    // Where what it moves is now, for the hint bar (TimelineEditor::getDragReadout()); nothing for a drag that moves nothing.
    virtual juce::String describe() const { return {}; }
};

//==============================================================================
// For a drag that acts once on each thing the mouse passes over (the Delete and Mute tools): true the first time for each
// thing, which then counts as done.
class OncePerDrag
{
public:
    bool doOnce (NoteRef);

    template <typename Kind>
    bool doOnce (ItemID<Kind> thing)
    {
        if (std::find (doneIDs.begin(), doneIDs.end(), thing.getRaw()) != doneIDs.end())
            return false;

        doneIDs.push_back (thing.getRaw());
        return true;
    }

    // Whether doOnce() let anything through: a Delete drag that met no note did nothing.
    bool hasDoneAny() const noexcept { return ! doneNotes.empty() || ! doneIDs.empty(); }

private:
    std::vector<NoteRef> doneNotes;
    std::vector<std::uint64_t> doneIDs;
};

//==============================================================================
// A press in an editor's time line, from the moment the mouse goes down until it goes up, and the drag it makes. Until the
// mouse moves past the threshold, the press is a click (isPending()), unless a drag runs from the press already; past it, the
// press's candidate starts, if it made one. Each editor's gesture adds what its presses find.
class TimelineGesture
{
public:
    // A press becomes a drag once the mouse moves this many pixels.
    static constexpr int dragThreshold = 4;
    static bool isPastDragThreshold (const juce::MouseEvent& e) { return e.getDistanceFromDragStart() >= dragThreshold; }

    // The drag the press makes: one that runs from now on, or a candidate, which starts once the mouse has moved far enough.
    void begin (std::unique_ptr<TimelineDrag>);
    void propose (std::unique_ptr<TimelineDrag>);

    // Whether the press is a click still: no drag runs from it, and the mouse hasn't moved far enough to start its candidate.
    bool isPending() const noexcept { return pending; }

    // Whether the press does anything still: it is a click, or its drag runs; not once the drag can go no further, or the
    // mouse went far enough with nothing to drag.
    bool isActive() const noexcept { return pending || drag != nullptr; }

    // The drag the press made, the candidate as much as the one that runs, for what a view shows of it; nullptr without one.
    const TimelineDrag* getDrag() const noexcept { return drag.get(); }

    // A report of the mouse while it is down: a candidate the mouse has moved far enough starts. Returns false while the press
    // is a click still; otherwise the editor scrolls the view (getAutoScrollDirections()) and moves the drag.
    bool startIfFarEnough (const juce::MouseEvent&);

    // What the running drag does and says (TimelineDrag); nothing without one.
    void move (const juce::MouseEvent&);
    void finish (const juce::MouseEvent&); // the mouse went up, after the press became a drag
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const;
    juce::String describe() const;

    // Escape: takes back all the step changed, leaving nothing to redo, what was selected as the mouse went down where it was
    // taken (selectionAtPress), and what the drag changed outside the song.
    void cancel (ProjectContext&);

    // Where the mouse went down, where that is now: its beat, and its height moved by how far the content has scrolled
    // since. Positions above unscrolledHeight (the playlist's pinned tracks) don't scroll.
    juce::Point<int> getStart (const TimelineView&, int scrollYNow, int unscrolledHeight = 0) const;

    // Begins the undo step of what the gesture changes in the open project, unless it has one already: what a click does
    // and the drag that follows it are one step (a note added, then moved). The step lasts until the gesture ends, or
    // endStep().
    void beginStep (ProjectContext&, const juce::String& name);
    void endStep() { step = nullptr; }
    bool hasStep() const noexcept { return step != nullptr; }

    // Takes back all the step changed, leaving nothing to redo.
    void rollBack();

    juce::Point<int> startPosition; // where the mouse went down, in the component it went down in
    BeatPosition startBeat;         // the beat under it then
    int startScrollY = 0;           // how far the content had scrolled then
    bool clickOnMouseUp = false;    // the click's selection waits for the mouse to go up without a drag

    std::optional<SelectionAtPress> selectionAtPress; // what Escape puts back, where the press took it

private:
    std::unique_ptr<SongGesture> step;
    std::unique_ptr<TimelineDrag> drag;
    bool pending = true;
};
} // namespace phazite::ui
