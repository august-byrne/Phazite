// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's undo history as a class (model/base/internal/SongHistory.h), with changes of a test's own: one of four numbers
// set (a slot), its owner the slot, each change counted while it lives. Its steps, the open step, the redo steps a new step
// drops and keeps aside, a step taken back alone, its limit, its listeners and its memory; and operations drawn by lot
// against a model of whole states.
//   phazite_tests.exe --source-file=*SongHistoryTests*
#include "TestHelpers.h"
#include "model/base/Song.h"
#include "model/base/internal/SongHistory.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
// The four numbers the test's changes set, and what the changes saw.
struct Slots
{
    std::array<int, 4> values {};
    const phazite::SongHistory* history = nullptr;
    int liveChanges = 0;
    int movedWhileStill = 0; // changes put back or forward while the history said it wasn't moving
};

// One slot's change: its value before and after, put back and forward.
struct SlotChange final : phazite::SongHistory::Change
{
    SlotChange (Slots& s, size_t slotIndex, int valueBefore, int valueAfter)
        : slots (s),
          slot (slotIndex),
          before (valueBefore),
          after (valueAfter)
    {
        ++slots.liveChanges;
    }

    ~SlotChange() override { --slots.liveChanges; }

    void putBack() override { moveTo (before); }
    void putForward() override { moveTo (after); }
    const void* getOwner() const noexcept override { return &slots.values[slot]; }
    std::size_t getSizeInBytes() const noexcept override { return sizeof (*this); }

    void moveTo (int value)
    {
        if (slots.history == nullptr || ! slots.history->isMoving())
            ++slots.movedWhileStill;

        slots.values[slot] = value;
    }

    Slots& slots;
    size_t slot = 0;
    int before = 0, after = 0;
};

// What follows the history's moves: told once for each, never while it moves.
struct MoveCounter final : phazite::Song::HistoryListener
{
    explicit MoveCounter (phazite::SongHistory& h)
        : history (h)
    {
        history.addListener (this);
    }

    ~MoveCounter() override { history.removeListener (this); }

    void historyMoved() override
    {
        ++told;

        if (history.isMoving())
            ++toldWhileMoving;
    }

    phazite::SongHistory& history;
    int told = 0, toldWhileMoving = 0;

    JUCE_DECLARE_NON_COPYABLE (MoveCounter)
};

// A history with its slots, set as an area of the song is (ValueArea.h): a value the same as now records nothing, and a
// slot's later change in the open step gives its change another value after.
struct TestHistory
{
    explicit TestHistory (int limit = phazite::Song::defaultUndoSteps)
        : history (limit)
    {
        slots.history = &history;
    }

    void set (size_t slot, int value)
    {
        auto& now = slots.values[slot];

        if (now == value)
            return;

        if (auto* open = static_cast<SlotChange*> (history.findInOpenStep (&now)))
        {
            open->after = value;
            now = value;
            return;
        }

        auto change = std::make_unique<SlotChange> (slots, slot, now, value);
        now = value;
        history.record (std::move (change));
    }

    // A step of one change, named.
    void step (const juce::String& name, size_t slot, int value)
    {
        history.beginStep (name);
        set (slot, value);
    }

    std::string undoNames() const { return history.getUndoNames().joinIntoString (", ").toStdString(); }
    std::string redoNames() const { return history.getRedoNames().joinIntoString (", ").toStdString(); }

    Slots slots;
    phazite::SongHistory history;
    MoveCounter moves { history };
};
} // namespace

TEST_CASE ("Song history: a step begins at its first change, none without one, and an owner's later change is the same change")
{
    TestHistory h;
    h.history.beginStep ("Nothing");
    CHECK_FALSE (h.history.canUndo());
    CHECK (h.history.countChangesInOpenStep() == 0);

    h.history.beginStep ("Move");
    h.set (0, 1);
    CHECK (h.history.canUndo());
    CHECK (h.history.getUndoName() == juce::String ("Move"));
    h.set (0, 2);
    h.set (0, 2); // the same value: nothing
    CHECK (h.history.countChangesInOpenStep() == 1);
    CHECK (h.slots.liveChanges == 1);
    CHECK (h.history.findInOpenStep (&h.slots.values[0]) != nullptr);
    CHECK (h.history.findInOpenStep (&h.slots.values[1]) == nullptr);

    h.set (1, 5);
    CHECK (h.history.countChangesInOpenStep() == 2);

    // Undone, both changes go back in one move, however often the step changed the first.
    REQUIRE (h.history.undoStep());
    CHECK (h.slots.values == std::array<int, 4> { 0, 0, 0, 0 });
    REQUIRE (h.history.redoStep());
    CHECK (h.slots.values == std::array<int, 4> { 2, 5, 0, 0 });
    CHECK (h.history.countDone() == 1);
}

TEST_CASE ("Song history: a change after a step ended joins it until a step begins, an undo or a redo; after an undo, a change "
           "with no step begun makes a step without a name")
{
    TestHistory h;
    h.step ("A", 0, 1);
    h.set (1, 1); // nothing begun since: it joins A
    CHECK (h.history.countDone() == 1);
    CHECK (h.history.countChangesInOpenStep() == 2);

    h.history.beginStep ("B");
    CHECK (h.history.countChangesInOpenStep() == 0); // A is closed: nothing joins it any more
    CHECK (h.history.findInOpenStep (&h.slots.values[0]) == nullptr);
    h.set (2, 1);
    CHECK (h.undoNames() == "B, A");

    // After an undo: a step without a name (known bug 238's ground), and the redo step gone.
    h.history.undoStep();
    CHECK (h.history.countChangesInOpenStep() == 0);
    h.set (3, 1);
    CHECK (h.history.getUndoName().isEmpty());
    CHECK (h.history.countDone() == 2);
    CHECK_FALSE (h.history.canRedo());

    // After a redo the same.
    h.history.undoStep();
    h.history.redoStep();
    h.set (0, 9);
    CHECK (h.history.countDone() == 3);
    CHECK (h.history.getUndoName().isEmpty());
}

TEST_CASE ("Song history: a rename names the open step, or with none open the step begun and not made yet")
{
    TestHistory h;
    h.step ("A", 0, 1);
    h.history.renameStep ("A Renamed");
    CHECK (h.history.getUndoName() == juce::String ("A Renamed"));

    h.history.beginStep ("B");
    h.history.renameStep ("B Renamed");
    CHECK (h.history.getUndoName() == juce::String ("A Renamed"));
    h.set (1, 1);
    CHECK (h.undoNames() == "B Renamed, A Renamed");
}

TEST_CASE ("Song history: a new step drops the redo steps, which it keeps aside while it is open")
{
    TestHistory h;
    h.step ("A", 0, 1);
    h.step ("B", 1, 1);
    h.history.undoStep();
    h.history.undoStep();
    CHECK (h.redoNames() == "A, B");

    h.step ("C", 2, 1);
    CHECK_FALSE (h.history.canRedo());
    CHECK (h.slots.liveChanges == 3); // A's and B's kept aside

    h.history.beginStep ("D"); // C closes: they go
    CHECK (h.slots.liveChanges == 1);
    CHECK (h.undoNames() == "C");
}

TEST_CASE ("Song history: it keeps the last steps up to its limit, the oldest going as a change is recorded, none while paused")
{
    TestHistory h (10);

    for (int i = 0; i < 15; ++i)
        h.step ("Step " + juce::String (i), (size_t) (i % 4), i + 1);

    CHECK (h.history.countDone() == 10);
    CHECK (h.history.getUndoNames()[9] == juce::String ("Step 5"));
    CHECK (h.slots.liveChanges == 10);

    // A lower limit drops nothing until the next change.
    h.history.setLimit (5);
    CHECK (h.history.countDone() == 10);
    h.set (0, 100); // joins the open step, and drops
    CHECK (h.history.countDone() == 5);
    CHECK (h.slots.liveChanges == 6); // the open step holds two

    // Paused, nothing drops; unpaused, the next change drops to the limit.
    h.history.pauseDropping (true);

    for (int i = 0; i < 8; ++i)
        h.step ("Held " + juce::String (i), (size_t) (i % 4), 200 + i);

    CHECK (h.history.countDone() == 13);
    h.history.pauseDropping (false);
    CHECK (h.history.countDone() == 13);
    h.step ("After", 1, 300);
    CHECK (h.history.countDone() == 5);
    CHECK (h.history.getUndoName() == juce::String ("After"));

    // A limit of one keeps the step being made.
    h.history.setLimit (1);
    h.step ("Only", 2, 400);
    CHECK (h.history.countDone() == 1);
    CHECK (h.history.getUndoName() == juce::String ("Only"));
    h.set (3, 401);
    CHECK (h.history.countChangesInOpenStep() == 2);
}

TEST_CASE ("Song history: each step has a number of its own, which says whether its changes are in the song")
{
    TestHistory h (3);
    CHECK (h.history.getUndoNumber() == 0);
    CHECK (h.history.getLastNumber() == 0);
    CHECK_FALSE (h.history.isInSong (0));

    h.step ("Same", 0, 1);
    h.step ("Same", 1, 1);
    CHECK (h.history.getUndoNumber() == 2);
    CHECK (h.history.getUndoNumber (1) == 1);
    CHECK (h.history.getUndoNumber (2) == 0);

    // Undone, it isn't; done again, it is the same step; dropped for another, it never comes back.
    REQUIRE (h.history.undoStep());
    CHECK (h.history.getUndoNumber() == 1);
    CHECK_FALSE (h.history.isInSong (2));
    REQUIRE (h.history.redoStep());
    CHECK (h.history.getUndoNumber() == 2);
    CHECK (h.history.isInSong (2));
    REQUIRE (h.history.undoStep());
    h.step ("Same", 1, 2);
    CHECK (h.history.getUndoNumber() == 3);
    CHECK_FALSE (h.history.isInSong (2));

    // Let go of past the limit, or as the history begins again: done, though nothing takes it back.
    for (int i = 0; i < 3; ++i)
        h.step ("More", 2, i + 1);

    CHECK (h.history.countDone() == 3);
    CHECK (h.history.isInSong (1));
    CHECK (h.history.isInSong (3));
    CHECK_FALSE (h.history.isInSong (2)); // undone and dropped before them, so not let go of with them
    REQUIRE (h.history.undoStep());
    h.history.clear();
    CHECK (h.history.isInSong (5));
    CHECK_FALSE (h.history.isInSong (6));
    CHECK (h.history.getUndoNumber() == 0);
    CHECK (h.history.getLastNumber() == 6);

    // And once a later one is let go of.
    h.step ("After", 3, 1);
    h.history.clear();
    CHECK (h.history.isInSong (7));
    CHECK_FALSE (h.history.isInSong (6));
    CHECK (h.history.isInSong (5));
    CHECK_FALSE (h.history.isInSong (2));
}

TEST_CASE ("Song history: a step taken back alone brings back the redo steps it dropped, and none dropped before it")
{
    TestHistory h;
    h.step ("A", 0, 1);
    h.step ("B", 1, 1);
    h.step ("C", 2, 1);

    // Two steps undone; a step made and taken back alone: the same two to redo, and Redo does them.
    h.history.undoStep();
    h.history.undoStep();
    const auto redoBefore = h.history.countAhead();
    h.history.beginStep ("Drag");
    h.set (3, 7);
    h.set (0, 8);
    h.history.takeBackOpenStep (redoBefore);
    CHECK (h.slots.values == std::array<int, 4> { 1, 0, 0, 0 });
    CHECK (h.redoNames() == "B, C");
    CHECK (h.undoNames() == "A");
    REQUIRE (h.history.redoStep());
    REQUIRE (h.history.redoStep());
    CHECK (h.slots.values == std::array<int, 4> { 1, 1, 1, 0 });

    // Redo steps dropped long before (C's, by E's step), and a step made with none to redo and taken back: none to redo.
    h.history.undoStep();
    h.step ("E", 3, 2);
    h.history.beginStep ("Drag");
    const auto noneBefore = h.history.countAhead();
    REQUIRE (noneBefore == 0);
    h.set (0, 3);
    h.history.takeBackOpenStep (noneBefore);
    CHECK_FALSE (h.history.canRedo());
    CHECK (h.undoNames() == "E, B, A");
    CHECK (h.slots.liveChanges == 3);
}

TEST_CASE ("Song history: taken back with no step open, only the redo steps past so many go, and its listeners are told")
{
    TestHistory h;
    h.step ("A", 0, 1);
    h.step ("B", 1, 1);
    h.step ("C", 2, 1);
    h.history.undoStep();
    h.history.undoStep();
    h.history.undoStep();
    h.history.beginStep ("Nothing Yet");

    const auto toldBefore = h.moves.told;
    h.history.takeBackOpenStep (1);
    CHECK (h.redoNames() == "A");
    CHECK (h.moves.told == toldBefore + 1);
    CHECK (h.slots.values == std::array<int, 4> {});
}

TEST_CASE ("Song history: a step rolled back leaves nothing of its own to redo, and the song as it was")
{
    TestHistory h;
    h.step ("A", 0, 1);
    h.history.beginStep ("Drag");
    h.set (1, 5);
    h.set (2, 6);
    h.set (1, 7);
    h.history.takeBackOpenStep (0);

    CHECK (h.slots.values == std::array<int, 4> { 1, 0, 0, 0 });
    CHECK_FALSE (h.history.canRedo());
    CHECK (h.undoNames() == "A");
    CHECK (h.history.countChangesInOpenStep() == 0);
    CHECK (h.slots.liveChanges == 1);

    // The next change makes a step without a name: as after an undo.
    h.set (3, 1);
    CHECK (h.history.getUndoName().isEmpty());
}

TEST_CASE ("Song history: only the last steps kept, the redo steps past so many dropped, and a clear that keeps the name begun")
{
    TestHistory h;
    h.step ("A", 0, 1);
    h.step ("B", 1, 1);
    h.step ("C", 2, 1);
    h.step ("D", 3, 1);
    h.history.keepLastSteps (2);
    CHECK (h.undoNames() == "D, C");
    CHECK (h.history.countChangesInOpenStep() == 1); // D still open
    h.set (0, 5);
    CHECK (h.history.countChangesInOpenStep() == 2);
    CHECK (h.slots.liveChanges == 3);

    h.history.undoStep();
    h.history.undoStep();
    CHECK (h.redoNames() == "C, D");
    h.history.dropRedoStepsPast (1);
    CHECK (h.redoNames() == "C");
    h.history.dropRedoStepsPast (0);
    CHECK_FALSE (h.history.canRedo());
    CHECK (h.slots.liveChanges == 0);

    // Cleared, the next change makes a step under the name begun last, whether that step was made or not.
    h.history.beginStep ("E");
    h.history.clear();
    h.set (1, 9);
    CHECK (h.undoNames() == "E");

    h.history.beginStep ("F");
    h.set (2, 9);
    h.history.clear();
    CHECK_FALSE (h.history.canUndo());
    h.set (3, 9);
    CHECK (h.undoNames() == "F");
}

TEST_CASE ("Song history: its listeners are told once after each undo, redo and take-back, and never while it moves")
{
    TestHistory h;
    h.history.undoStep(); // nothing to undo: told all the same
    CHECK (h.moves.told == 1);

    h.step ("A", 0, 1);
    h.step ("B", 1, 1);
    CHECK (h.moves.told == 1); // a step begun and a change recorded tell no one

    h.history.undoStep();
    h.history.redoStep();
    h.history.beginStep ("C");
    h.set (2, 1);
    h.history.takeBackOpenStep (0);
    h.history.keepLastSteps (1);
    h.history.dropRedoStepsPast (0);
    h.history.clear();
    CHECK (h.moves.told == 4);
    CHECK (h.moves.toldWhileMoving == 0);
    CHECK (h.slots.movedWhileStill == 0); // each change put back or forward while it said it moved
    CHECK_FALSE (h.history.isMoving());
}

TEST_CASE ("Song history: what it holds counted, falling with a clear, the limit's drops, redo steps dropped and a take-back")
{
    TestHistory h (10);
    CHECK (h.history.getSizeInBytes() == 0);

    h.step ("A", 0, 1);
    const auto one = h.history.getSizeInBytes();
    CHECK (one > 0);
    h.step ("B", 1, 1);
    const auto two = h.history.getSizeInBytes();
    CHECK (two > one);

    // A take-back.
    h.history.beginStep ("Drag");
    h.set (2, 1);
    const auto withDrag = h.history.getSizeInBytes();
    CHECK (withDrag > two);
    h.history.takeBackOpenStep (0);
    const auto afterTakeBack = h.history.getSizeInBytes();
    CHECK (afterTakeBack < withDrag);
    CHECK (afterTakeBack >= two); // the list's storage, as allocated, stays

    // Redo steps dropped.
    h.history.undoStep();
    CHECK (h.history.getSizeInBytes() == afterTakeBack);
    h.history.dropRedoStepsPast (0);
    CHECK (h.history.getSizeInBytes() < afterTakeBack);

    // The limit's drops.
    for (int i = 0; i < 20; ++i)
        h.step ("Step", (size_t) (i % 4), i + 2);

    const auto full = h.history.getSizeInBytes();
    h.history.setLimit (2);
    h.step ("Last", 0, 100);
    CHECK (h.history.getSizeInBytes() < full);
    CHECK (h.slots.liveChanges == 2);

    h.history.clear();
    CHECK (h.history.getSizeInBytes() <= 32); // which numbers the steps let go of didn't have, and nothing of a step
    CHECK (h.slots.liveChanges == 0);
}

//==============================================================================
namespace
{
// The history as whole states: each step's name, the state before it and after it, and how many changes it holds (one for
// each slot it changed).
struct ModelHistory
{
    struct Step
    {
        juce::String name {};
        std::array<int, 4> before {}, after {};
        std::array<bool, 4> changed {};
        std::uint64_t number = 0;

        int countChanges() const
        {
            auto count = 0;

            for (const auto each : changed)
                count += each ? 1 : 0;

            return count;
        }
    };

    std::array<int, 4> now {};
    std::vector<Step> steps {}, aside {};
    int done = 0, limit = 8, told = 0;
    bool open = false, paused = false;
    juce::String nextName {};
    std::uint64_t lastNumber = 0;
    std::set<std::uint64_t> letGo {}; // the numbers of the steps done that went past the limit, or as the history began again

    void letGoOf (int count)
    {
        for (int i = 0; i < count; ++i)
            letGo.insert (steps[(size_t) i].number);

        steps.erase (steps.begin(), steps.begin() + count);
        done -= count;
    }

    bool isInSong (std::uint64_t number) const
    {
        return letGo.count (number) > 0
               || std::any_of (steps.begin(), steps.begin() + done, [number] (const Step& step) { return step.number == number; });
    }

    void close()
    {
        open = false;
        aside.clear();
    }

    void dropAheadPast (int kept)
    {
        const auto keep = (size_t) (done + std::max (0, kept));

        if (steps.size() > keep)
            steps.resize (keep);
    }

    void set (size_t slot, int value)
    {
        if (now[slot] == value)
            return;

        // Steps drop as a change is recorded, not as a slot's change in the open step takes another value after.
        const auto recorded = ! open || ! steps.back().changed[slot];

        if (! open)
        {
            aside.assign (steps.begin() + done, steps.end());
            steps.resize ((size_t) done);
            steps.push_back ({ nextName, now, now, {}, ++lastNumber });
            ++done;
            open = true;
        }

        now[slot] = value;
        steps.back().after = now;
        steps.back().changed[slot] = true;

        while (recorded && ! paused && done > limit)
            letGoOf (1);
    }

    void undo()
    {
        if (done > 0)
        {
            now = steps[(size_t) --done].before;
            close();
            nextName = {};
        }

        ++told;
    }

    void redo()
    {
        if (done < (int) steps.size())
        {
            now = steps[(size_t) done++].after;
            close();
            nextName = {};
        }

        ++told;
    }

    void takeBack (int redoBefore)
    {
        if (open)
        {
            now = steps.back().before;
            steps.pop_back();
            --done;
            steps.insert (steps.end(), aside.begin(), aside.end());
            close();
            nextName = {};
        }

        dropAheadPast (redoBefore);
        ++told;
    }

    void keepLast (int count)
    {
        steps.resize ((size_t) done);
        aside.clear();

        if (done > count)
            letGoOf (done - count);
    }

    juce::StringArray undoNames() const
    {
        juce::StringArray names;

        for (auto i = done; --i >= 0;)
            names.add (steps[(size_t) i].name);

        return names;
    }

    juce::StringArray redoNames() const
    {
        juce::StringArray names;

        for (auto i = (size_t) done; i < steps.size(); ++i)
            names.add (steps[i].name);

        return names;
    }

    int countChanges() const
    {
        auto count = 0;

        for (const auto* list : { &steps, &aside })
            for (const auto& step : *list)
                count += step.countChanges();

        return count;
    }
};
} // namespace

TEST_CASE ("Song history: 15,000 operations drawn by lot, the history at each the one a model of whole states gives")
{
    for (const auto seed : { 7, 1234, 990017 })
    {
        CAPTURE (seed);
        juce::Random random (seed), numbers (seed + 1);
        TestHistory h (8);
        ModelHistory model;
        auto redoAtBegin = 0, names = 0;

        for (int operation = 0; operation < 5000; ++operation)
        {
            CAPTURE (operation);
            const auto draw = random.nextInt (100);
            std::string what;

            if (draw < 12)
            {
                what = "begin";
                const auto name = "Step " + juce::String (++names);
                redoAtBegin = h.history.countAhead();
                h.history.beginStep (name);
                model.close();
                model.nextName = name;
            }
            else if (draw < 52)
            {
                const auto slot = (size_t) random.nextInt (4);
                const auto value = random.nextInt (5);
                what = "set " + std::to_string (slot) + " to " + std::to_string (value);
                h.set (slot, value);
                model.set (slot, value);
            }
            else if (draw < 62)
            {
                what = "undo";
                h.history.undoStep();
                model.undo();
            }
            else if (draw < 70)
            {
                what = "redo";
                h.history.redoStep();
                model.redo();
            }
            else if (draw < 76)
            {
                what = "take back";
                h.history.takeBackOpenStep (redoAtBegin);
                model.takeBack (redoAtBegin);
            }
            else if (draw < 81)
            {
                what = "rename";
                const auto name = "Renamed " + juce::String (++names);
                h.history.renameStep (name);

                if (model.open)
                    model.steps.back().name = name;
                else
                    model.nextName = name;
            }
            else if (draw < 83)
            {
                what = "clear";
                h.history.clear();
                model.letGoOf (model.done);
                model.steps.clear();
                model.aside.clear();
                model.open = false;
            }
            else if (draw < 86)
            {
                const auto count = 1 + random.nextInt (3);
                what = "keep the last " + std::to_string (count);
                h.history.keepLastSteps (count);
                model.keepLast (count);
            }
            else if (draw < 89)
            {
                const auto kept = random.nextInt (3);
                what = "drop the redo steps past " + std::to_string (kept);
                h.history.dropRedoStepsPast (kept);
                model.dropAheadPast (kept);
            }
            else if (draw < 95)
            {
                const auto limit = 1 + random.nextInt (8);
                what = "limit " + std::to_string (limit);
                h.history.setLimit (limit);
                model.limit = limit;
            }
            else
            {
                const auto pause = random.nextBool();
                what = pause ? "pause" : "unpause";
                h.history.pauseDropping (pause);
                model.paused = pause;
            }

            CAPTURE (what);
            REQUIRE (h.slots.values == model.now);
            REQUIRE (h.history.getUndoNames() == model.undoNames());
            REQUIRE (h.history.getRedoNames() == model.redoNames());
            REQUIRE (h.history.canUndo() == (model.done > 0));
            REQUIRE (h.history.canRedo() == (model.done < (int) model.steps.size()));
            REQUIRE ((h.history.countChangesInOpenStep() > 0) == model.open);
            REQUIRE (h.slots.liveChanges == model.countChanges());
            REQUIRE (h.moves.told == model.told);
            REQUIRE (h.moves.toldWhileMoving == 0);
            REQUIRE (h.slots.movedWhileStill == 0);
            REQUIRE (h.history.getLastNumber() == model.lastNumber);

            for (int i = 0; i < 4; ++i)
            {
                const auto number = (std::uint64_t) numbers.nextInt ((int) model.lastNumber + 2);
                CAPTURE (number);
                REQUIRE (h.history.isInSong (number) == model.isInSong (number));
            }
        }
    }
}
