// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's undo history (Song::getHistory()): its steps, each named, each the changes it made, in order; those done, which
// Undo takes back newest first, and those undone, which Redo does again in order. Phazite's own, no juce::UndoManager:
// of JUCE it uses juce_core's strings, an array (juce::OwnedArray, a step's changes) and a listener list.
//
// A step begins at its first change: beginStep() names the next step, and the next change recorded makes it, so a step that
// changes nothing is no step. The step made last stays open until another is begun, or an undo or a redo: what is recorded
// meanwhile joins it (a model function that begins no step of its own joins its caller's), and an area's later change in it
// gives that area's change another value after (findInOpenStep(): model/base/internal/ValueArea.h). After an undo or a redo,
// a change recorded with no step begun makes a step without a name.
//
// A new step drops the steps to redo. The open step keeps them aside until it closes, so that taking it back alone (a drag's
// Escape, a trial put back: takeBackOpenStep()) brings them back as they were; once it closes they go.
//
// It keeps the last so many steps done (setLimit(): the song's, Song::setUndoSteps()), the oldest going as a change is
// recorded past it, never as the limit falls; none while dropping is paused (a version open: Song::setShowingOther()).
//
// A move (undoStep(), redoStep(), takeBackOpenStep()) puts each change of a step back, the last first, or forward, the first
// first, isMoving() true meanwhile; then it tells its listeners (SongHistoryListener) once, the move whole. Nothing is
// recorded while it moves, and nothing begun, recorded or moved while it tells (asserted). Only the undo code moves it
// (model/commands/internal/Undo.h; tools/check-architecture.sh: model-undo-steps). Message thread only.
#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace phazite
{
// What follows the song's history as it moves (Song::HistoryListener, which says who and when: model/base/Song.h), told by
// the history once each move is whole.
struct SongHistoryListener
{
    virtual ~SongHistoryListener() = default;
    virtual void historyMoved() = 0;
};

class SongHistory final
{
public:
    // A part of a step: one change, already made as it is recorded, which an Undo puts back and a Redo puts forward again.
    struct Change
    {
        virtual ~Change() = default;
        virtual void putBack() = 0;
        virtual void putForward() = 0;

        // What it changes (an area's state: ValueArea.h), which findInOpenStep() looks for; none for a change that nothing
        // finds again (the range selected: RangeSelection::setInUndoStep()).
        virtual const void* getOwner() const noexcept { return nullptr; }

        // What it holds of its own, in bytes: its record, not what its values share with the song and the other steps.
        virtual std::size_t getSizeInBytes() const noexcept = 0;
    };

    explicit SongHistory (int stepsKept); // the song's: Song::getUndoSteps()
    ~SongHistory();

    //==============================================================================
    // A change made, recorded as a part of the open step, or of a new one, named as begun last, which drops the steps to
    // redo and then the oldest past the limit. Refused while it moves (asserted): nothing changes the song during an undo.
    void record (std::unique_ptr<Change>);

    // The open step's change of an owner, if it has one; none with no step open.
    Change* findInOpenStep (const void* owner) const noexcept;

    // Whether it is putting a step back or forward now: what an area's listener hears meanwhile is a move, not an edit.
    bool isMoving() const noexcept { return moving; }

    //==============================================================================
    // What only the undo code calls (model/commands/internal/Undo.h; tools/check-architecture.sh counts each call elsewhere in
    // the model and the services: model-undo-steps).

    // The next change recorded makes a step of this name; the open step closes, nothing joining it any more.
    void beginStep (const juce::String& name);

    // The open step renamed; with none open, the step begun and not made yet.
    void renameStep (const juce::String& name);

    // The last step done put back, or the next undone put forward, and then no step open; then its listeners told (even with
    // no step). Whether there was a step.
    bool undoStep();
    bool redoStep();

    // The open step put back and forgotten, as if it never was, the steps to redo it dropped as it was made back after it;
    // then no more steps to redo than so many (those there were as what takes it back began), and its listeners told. With
    // no step open, only the steps to redo past so many dropped, and its listeners told.
    void takeBackOpenStep (int redoStepsBefore);

    // The steps to redo past the first so many dropped (a version's steps, undone as it closes: Trial::putBackHeld()).
    void dropRedoStepsPast (int kept);

    // Only the last so many steps done kept (at least one: the open step among them, still open), and none to redo, neither
    // those ahead nor those the open step set aside: a history that starts again at an edit (startHistoryAgain()).
    void keepLastSteps (int count);

    // A move by hand counted (an undo, a redo, a step begun by an UndoStep, a gesture or a trial: Undo.h,
    // countHistoryMoves()); not a recording's step.
    void noteMoveByHand() noexcept { ++movesByHand; }

    //==============================================================================
    // What the song, its project and the undo code call.

    // Every step forgotten, none open; the next change makes a step under the name begun last (a project opened, restored
    // or made another song whole: model/project/internal/Project.h, model/versions/internal/ApplySong.h).
    void clear();

    // The steps done it keeps (at least one), and whether dropping them is paused (Song::setShowingOther()). Neither drops
    // anything now: the next change recorded does.
    void setLimit (int count);
    void pauseDropping (bool shouldPause);

    //==============================================================================
    bool canUndo() const noexcept { return done > 0; }
    bool canRedo() const noexcept { return done < (int) steps.size(); }
    int countDone() const noexcept { return done; }
    int countAhead() const noexcept { return (int) steps.size() - done; }
    std::uint64_t countMovesByHand() const noexcept { return movesByHand; }

    juce::String getUndoName() const;       // the step Undo takes back; empty without one
    juce::String getRedoName() const;       // the step Redo does again; empty without one
    juce::StringArray getUndoNames() const; // newest first, as Undo reaches them
    juce::StringArray getRedoNames() const; // in order, as Redo reaches them

    int countChangesInOpenStep() const noexcept;

    // Each step's number, given as it is made, from 1 up, and never again: what tells a step from every other, whatever
    // their names and whoever made them (a recording's, too). The last given; that of the step Undo takes back, or of one so
    // many before it (0 where there is none); and whether a step's changes are in the song now: done, or done as it was let
    // go of (past the limit, or the history begun again), and not undone and dropped, nor taken back. While a trial holds the
    // history, the song's redo steps are among those done: isStepInSong() (Undo.h) knows them.
    std::uint64_t getLastNumber() const noexcept { return lastNumber; }
    std::uint64_t getUndoNumber (int before = 0) const noexcept;
    bool isInSong (std::uint64_t number) const noexcept;

    // What it holds of its own: its lists' storage, every step's name and changes, those kept aside by the open step
    // included, and which numbers no step let go of had (kept for as long as the history).
    std::size_t getSizeInBytes() const noexcept;

    void addListener (SongHistoryListener*);
    void removeListener (SongHistoryListener*);

private:
    struct Step
    {
        juce::String name {};
        juce::OwnedArray<Change> changes {}; // a JUCE array: no allocation but its storage's, in every build
        std::uint64_t number = 0;
    };

    std::vector<Step> steps {};    // done, then to redo
    std::vector<Step> setAside {}; // the steps to redo the open step dropped as it was made
    int done = 0, limit = 1;
    bool stepOpen = false;    // the last step done takes what is recorded (never with steps to redo)
    juce::String nextName {}; // the name the next step made takes
    bool paused = false, moving = false, telling = false;
    std::uint64_t movesByHand = 0;
    std::uint64_t lastNumber = 0, letGo = 0; // the last step's made, and the last done step's let go of

    // Up to letGo, the numbers that no step let go of had, their steps undone and dropped, or taken back, before: those
    // between two steps let go of one after the other. At most one for each step made after an undo or a step taken back.
    struct Gap
    {
        std::uint64_t after = 0, before = 0;
    };

    std::vector<Gap> gaps {};
    juce::ListenerList<SongHistoryListener> listeners {};

    void closeOpenStep();     // nothing joins it any more, and what it kept aside goes
    void letGoOf (int count); // the oldest so many steps done, which nothing takes back any more
    void dropPastLimit();     // unless paused, the oldest steps done while more than the limit
    void tellMoved();

    JUCE_DECLARE_NON_COPYABLE (SongHistory)
    JUCE_DECLARE_NON_MOVEABLE (SongHistory)
};
} // namespace phazite
