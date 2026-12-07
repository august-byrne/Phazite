// SPDX-License-Identifier: AGPL-3.0-or-later
// Every call that makes a song like another compared with the tree form (ApplyAlike.h).
#include "ApplyAlike.h"
#include "ReferenceApply.h"
#include "SongCheck.h"
#include "TestHelpers.h"
#include "UndoCheck.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/project/internal/Project.h"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace phazite::test
{
namespace
{
    std::atomic<std::uint64_t> appliesCompared { 0 }, appliesDiffering { 0 }, appliesUndone { 0 }, appliesGivenTree { 0 },
        stepsCompared { 0 };
    const TreeGiven* treeGiven = nullptr; // the innermost that lives
    int everyApplyUndone = 0;             // how many live

    juce::String describeKind (ApplyKind kind)
    {
        switch (kind)
        {
            case ApplyKind::songLike:
                return "makeSongLike()";
            case ApplyKind::songTheSame:
                return "makeSongTheSame()";
            case ApplyKind::songAsCopied:
                return "makeSongAsCopied()";
            case ApplyKind::trackLike:
                return "makeTrackLike()";
            case ApplyKind::trackIDsHeldElsewhere:
                return "givesTrackIDsHeldElsewhere()";
            case ApplyKind::songOwnLike:
                return "makeSongOwnLike()";
        }

        return {};
    }

    // Whether the call is one that joins its caller's step: one the comparison makes in a step of its own, and undoes.
    bool isStep (ApplyKind kind)
    {
        return kind == ApplyKind::songLike || kind == ApplyKind::trackLike || kind == ApplyKind::songOwnLike;
    }

    // A state as a project file's text, whole: what two songs are compared by first.
    juce::String writeText (const SongState& state)
    {
        juce::MemoryOutputStream out;
        writeProjectText (out, state);
        return out.toString();
    }

    // What differs between two states of a song: each area that differs (its count of IDs one), and where any does, the lines of
    // their text and the counts. None for the same: two states whose areas are alike write the same text.
    juce::StringArray describeStates (const SongState& expected, const SongState& actual)
    {
        const auto areas = findStateDifferences (expected, actual);

        if (areas.empty())
            return {};

        auto found = describeSongDifferences (writeText (expected), writeText (actual));

        for (const auto& area : areas)
            found.add ("area: " + juce::String (area));

        found.add ("count of IDs " + juce::String ((juce::uint64) actual.nextID) + " (expected "
                   + juce::String ((juce::uint64) expected.nextID) + ")");
        return found;
    }

    // An element's child named as a stand-in's path names it ("TRACK:12"); none if it hasn't one.
    juce::ValueTree findNamed (const juce::ValueTree& parent, const juce::String& name)
    {
        for (const auto& child : parent)
            if (child.getType().toString() + ":" + schema::getElementKey (child) == name)
                return child;

        return {};
    }

    // The song as it is, in a song of its own: made of its state, then made that state again where making it changed
    // anything (a frozen track's file gone, where it plays from), outside its history. Its cache folder the song's, so that its
    // frozen tracks stay frozen: nothing here deletes a file in it (a song deletes only a folder of its own as it goes, and
    // unfreezing a track only sets its switch). None, a failed check, where it can't be made the same.
    Song::Ptr copySong (const Song& before, const SongState& then, ApplyKind kind)
    {
        Song::Ptr copy = makeSong (then, before.getFile(), before.getCacheFolder());

        if (! findStateDifferences (then, getSongState (*copy)).empty())
            makeSongAsCopied (*copy, then);

        if (const auto differences = describeStates (then, getSongState (*copy)); ! differences.isEmpty())
        {
            FAIL_CHECK ("The song can't be copied to compare " << describeKind (kind) << ": " << differences.joinIntoString ("\n"));
            return nullptr;
        }

        return copy;
    }

    // The call's tree form on a copy; what it answered.
    bool applyTrees (Song& copy, const ApplyCall& call, const juce::ValueTree& other)
    {
        switch (call.kind)
        {
            case ApplyKind::songLike:
                reference::makeSongLike (copy, other);
                return true;
            case ApplyKind::songTheSame:
                reference::makeSongTheSame (copy, other);
                return true;
            case ApplyKind::songAsCopied:
                reference::makeSongAsCopied (copy, *call.other);
                return true;
            case ApplyKind::trackLike:
                return reference::makeTrackLike (copy, call.track, other);
            case ApplyKind::trackIDsHeldElsewhere:
                return reference::givesTrackIDsHeldElsewhere (copy, call.track, other);
            case ApplyKind::songOwnLike:
                reference::makeSongOwnLike (copy, other);
                return true;
        }

        return true;
    }

    // The call's values form on a copy, as the comparison's own (told nothing: ApplySong.cpp); what it answered.
    bool applyValues (Song& copy, const ApplyCall& call, const StandIns& standIns)
    {
        switch (call.kind)
        {
            case ApplyKind::songLike:
                phazite::makeSongLike (copy, *call.other, standIns);
                return true;
            case ApplyKind::songTheSame:
                phazite::makeSongTheSame (copy, *call.other, standIns);
                return true;
            case ApplyKind::songAsCopied:
                phazite::makeSongAsCopied (copy, *call.other);
                return true;
            case ApplyKind::trackLike:
                return phazite::makeTrackLike (copy, call.track, *call.other, standIns);
            case ApplyKind::trackIDsHeldElsewhere:
                return phazite::givesTrackIDsHeldElsewhere (copy, call.track, *call.other, standIns);
            case ApplyKind::songOwnLike:
                phazite::makeSongOwnLike (copy, *call.other, standIns);
                return true;
        }

        return true;
    }

    // A call applied in a step of its own where it is a step.
    bool applyInStep (Song& copy, ApplyKind kind, const std::function<bool()>& apply)
    {
        if (! isStep (kind))
            return apply();

        const UndoStep step (copy, "Compared");
        return apply();
    }

    // The two copies, the tree form's and the values form's, each made like the other song in a step: what differs between
    // them after, after both are undone (and between each and the song before), and after both are redone.
    juce::StringArray compareUndoAndRedo (Song& trees, Song& values, const juce::String& before)
    {
        juce::StringArray found;
        const auto add = [&found] (const juce::String& when, const juce::StringArray& differences)
        {
            for (const auto& difference : differences)
                found.add (when + ": " + difference);
        };

        const auto afterTrees = writeSong (trees, SongPart::undoable);

        if (trees.getHistory().countDone() != values.getHistory().countDone())
        {
            found.add ("the tree form made " + juce::String (trees.getHistory().countDone()) + " steps, the values form "
                       + juce::String (values.getHistory().countDone()));
            return found;
        }

        if (! canUndo (trees))
            return found; // no change, so no step: nothing to undo

        // Each against the song before: the values form's written too only where the two differ, as alike states write alike.
        undo (trees);
        undo (values);
        const auto undone = describeStates (getSongState (trees), getSongState (values));
        add ("after its Undo, the values form against the tree form", undone);
        add ("after its Undo, the tree form against the song before",
             describeSongDifferences (before, writeSong (trees, SongPart::undoable)));

        if (! undone.isEmpty())
            add ("after its Undo, the values form against the song before",
                 describeSongDifferences (before, writeSong (values, SongPart::undoable)));

        redo (trees);
        redo (values);
        add ("after its Redo, the values form against the tree form", describeStates (getSongState (trees), getSongState (values)));
        add ("after its Redo, the tree form against itself before",
             describeSongDifferences (afterTrees, writeSong (trees, SongPart::undoable)));
        return found;
    }
} // namespace

juce::ValueTree writeWithStandIns (const SongState& state, const StandIns& standIns)
{
    auto song = writeSongTree (state);

    for (const auto& standIn : standIns.all)
    {
        auto parent = song;

        for (const auto& step : standIn.path)
        {
            auto found = findNamed (parent, step);

            // An element its state writes only where it holds something (AUTOMATION without curves), whose key is its type
            // alone: made, as the stand-in was in it.
            if (const auto type = step.upToFirstOccurrenceOf (":", false, false); ! found.isValid() && type.isNotEmpty())
            {
                const juce::ValueTree made { juce::Identifier (type) };

                if (made.getType().toString() + ":" + schema::getElementKey (made) == step)
                {
                    parent.appendChild (made, nullptr);
                    found = made;
                }
            }

            parent = found;

            if (! parent.isValid())
                break;
        }

        if (! parent.isValid())
        {
            FAIL_CHECK ("A stand-in's place isn't in the song's state: " << standIn.path.joinIntoString (" ") << " "
                                                                         << standIn.type.toString() << ":" << standIn.key);
            continue;
        }

        juce::ValueTree element (standIn.type);

        for (const auto& property : standIn.properties)
            element.setProperty (property.name, property.value, nullptr);

        element.setProperty (schema::versions::missing, true, nullptr);

        // Before the element of its order that has its place now, else after the last of its order, else at the end.
        const auto order = orderOf (parent.getType(), standIn.type);
        auto seen = 0, index = -1;

        for (int i = 0; i < parent.getNumChildren(); ++i)
        {
            if (orderOf (parent.getType(), parent.getChild (i).getType()) != order)
                continue;

            if (seen == standIn.place)
            {
                index = i;
                break;
            }

            ++seen;
            index = i + 1;
        }

        parent.addChild (element, index, nullptr);
    }

    return song;
}

std::function<void (const Song& after, bool answered)> compareWithReference (const Song& before, const ApplyCall& call)
{
    if (call.other == nullptr)
        return nullptr;

    const auto then = getSongState (before);
    const auto trees = copySong (before, then, call.kind);

    if (trees == nullptr)
        return nullptr;

    // The other as the tree form reads it: the tree it was read from where the test names it, else its state written with
    // its stand-ins; none for a copy of the song itself, which the tree form takes as a state too.
    static const StandIns none;
    const auto& standIns = call.standIns != nullptr ? *call.standIns : none;
    const auto given = treeGiven != nullptr && &treeGiven->state == call.other;

    if (given)
        ++appliesGivenTree;
    const auto other = call.kind == ApplyKind::songAsCopied ? juce::ValueTree()
                       : given                              ? treeGiven->tree
                                                            : writeWithStandIns (*call.other, standIns);

    // Whether this one is undone and redone too: a second copy for the values form, made before either is changed.
    const auto undone = isStep (call.kind) && (everyApplyUndone > 0 || ! standIns.empty() || ++stepsCompared % appliesUndoneOneIn == 0);
    const auto values = undone ? copySong (before, then, call.kind) : nullptr;
    const auto thenText = values != nullptr ? writeSong (*trees, SongPart::undoable) : juce::String();

    const auto referenceWritesBefore = reference::countDeviceStorePassWrites();
    const auto answered = applyInStep (*trees, call.kind, [&] { return applyTrees (*trees, call, other); });
    const auto referenceWrites = reference::countDeviceStorePassWrites() - referenceWritesBefore;
    const auto expected = getSongState (*trees);
    ++appliesCompared;

    if (values != nullptr)
    {
        ++appliesUndone;
        const auto valuesAnswered = applyInStep (*values, call.kind, [&] { return applyValues (*values, call, standIns); });
        auto found = describeStates (expected, getSongState (*values));

        if (valuesAnswered != answered)
            found.add ("its answer on a copy differs from the tree form's");

        found.addArray (compareUndoAndRedo (*trees, *values, thenText));

        if (! found.isEmpty())
        {
            ++appliesDiffering;
            FAIL_CHECK (describeKind (call.kind) << " on a copy, undone and redone, differs from its tree form:\n"
                                                 << found.joinIntoString ("\n"));
        }
    }

    const auto writesBefore = countDeviceStorePassWrites();

    return [kind = call.kind, expected, referenceWrites, writesBefore, answered] (const Song& after, bool givenAnswer)
    {
        auto found = describeStates (expected, getSongState (after));
        const auto writes = countDeviceStorePassWrites() - writesBefore;

        if (givenAnswer != answered)
            found.add ("answered " + juce::String (givenAnswer ? "yes" : "no") + " (tree form " + juce::String (answered ? "yes" : "no")
                       + ")");

        if (writes != referenceWrites)
            found.add ("store writes " + juce::String ((juce::uint64) writes) + " (tree form "
                       + juce::String ((juce::uint64) referenceWrites) + ")");

        if (found.isEmpty())
            return;

        ++appliesDiffering;
        FAIL_CHECK (describeKind (kind) << " differs from its tree form:\n" << found.joinIntoString ("\n"));
    };
}

std::uint64_t countAppliesCompared() noexcept
{
    return appliesCompared.load();
}

std::uint64_t countAppliesDiffering() noexcept
{
    return appliesDiffering.load();
}

std::uint64_t countAppliesUndone() noexcept
{
    return appliesUndone.load();
}

std::uint64_t countAppliesGivenTree() noexcept
{
    return appliesGivenTree.load();
}

TreeGiven::TreeGiven (const SongState& givenState, const juce::ValueTree& givenTree)
    : state (givenState),
      tree (givenTree),
      outer (treeGiven)
{
    treeGiven = this;
}

TreeGiven::~TreeGiven()
{
    treeGiven = outer;
}

EveryApplyUndone::EveryApplyUndone() noexcept
{
    ++everyApplyUndone;
}

EveryApplyUndone::~EveryApplyUndone()
{
    --everyApplyUndone;
}

AppliesNotCompared::AppliesNotCompared() noexcept
    : before (getApplyReference())
{
    setApplyReference (nullptr);
}

AppliesNotCompared::~AppliesNotCompared()
{
    setApplyReference (before);
}
} // namespace phazite::test
