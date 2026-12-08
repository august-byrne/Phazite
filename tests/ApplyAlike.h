// SPDX-License-Identifier: AGPL-3.0-or-later
// Every call that makes a song like another (model/versions/internal/ApplySong.h) compared with the same call of the tree
// form (ReferenceApply.h), in every test case but those that time or count what they do (TestMain.cpp). The song before the
// call is copied into a song of its own, and the tree form makes that copy like the other song given as a tree: the tree the
// other was read from where the test names it (TreeGiven, below: ApplyFromTree.h's calls, and the damaged versions' test,
// which gives the tree the store joins), else the other's state written as a tree with its stand-ins put back in their
// places (writeWithStandIns()). The two songs after are compared whole: area by area (SongCheck.h: findStateDifferences(),
// the lines of their project file's text shown where any differs), with their counts of IDs, what each call answered and
// how many writes each made of what the devices' store holds. For a call that is a step (the whole song, a line, the song's
// own), the values form makes a second copy like the other too, and both copies are undone and redone: after the Undo each
// is the song before and the two are the same, and after the Redo the two are the same again; for every call while an
// EveryApplyUndone lives and every call given stand-ins, for one in appliesUndoneOneIn elsewhere. A difference fails the test case it is in (FAIL_CHECK),
// with what differs, the calls being the message thread's; and it is counted (countAppliesDiffering()), which TestMain.cpp's
// listener reads as each test case ends, as it reads the merges' (MergeAlike.h). It goes when the versions keep no trees.
//
// What the comparison doesn't prove where a call is given stand-ins without the tree they were read from (a version read in
// part by the versions' model, in its own tests): writeWithStandIns() writes each stand-in from what the values form keeps of
// it, its type and its own properties alone (StandIns.h: StandIn::properties), at the place the values form counted
// (StandIn::place). So there it shows neither what a stand-in held inside it (a device whose plug-in's state is lost keeps
// its chain's devices in the tree), nor a stand-in's place counted wrong, as both forms place it by the same count. The
// damaged versions' test (ApplyAlikeTests.cpp) gives the tree form the tree the store joins, for both.
#pragma once

#include "model/base/Song.h"
#include "model/base/internal/SongState.h"
#include "model/versions/internal/ApplySong.h"
#include "model/versions/internal/StandIns.h"

#include <juce_data_structures/juce_data_structures.h>

#include <cstdint>
#include <functional>

namespace phazite::test
{
// What TestMain.cpp gives the model (ApplySong.h: setApplyReference()).
std::function<void (const Song& after, bool answered)> compareWithReference (const Song& before, const ApplyCall&);

// A song's state written as a tree (SongState.h: writeSongTree()) with what of it couldn't be read put back in its places
// as stand-ins (StandIns.h): the other song as the tree form reads a version's song read in part, where no tree is given.
juce::ValueTree writeWithStandIns (const SongState&, const StandIns&);

// How many calls were compared since the program started, how many of them differed, how many of them were undone and
// redone too, and how many were compared with a tree given (TreeGiven): for the tests of the comparison.
std::uint64_t countAppliesCompared() noexcept;
std::uint64_t countAppliesDiffering() noexcept;
std::uint64_t countAppliesUndone() noexcept;
std::uint64_t countAppliesGivenTree() noexcept;

// Of the calls that are steps, made while no EveryApplyUndone lives and given no stand-ins, the one in this many that is
// undone and redone; every one given stand-ins is.
constexpr std::uint64_t appliesUndoneOneIn = 8;

// While one lives, a call given this state (the same object: a call takes it by reference) is compared with the tree form
// given this tree. Message thread.
class TreeGiven
{
public:
    TreeGiven (const SongState&, const juce::ValueTree&);
    ~TreeGiven();

    TreeGiven (const TreeGiven&) = delete;
    TreeGiven& operator= (const TreeGiven&) = delete;

    const SongState& state;
    const juce::ValueTree tree;

private:
    const TreeGiven* const outer;
};

// While one lives, every call that is a step is undone and redone in both forms. Message thread.
class EveryApplyUndone
{
public:
    EveryApplyUndone() noexcept;
    ~EveryApplyUndone();

    EveryApplyUndone (const EveryApplyUndone&) = delete;
    EveryApplyUndone& operator= (const EveryApplyUndone&) = delete;
};

// While one lives, no call is compared: for a test that counts what a call does where the comparison's own call on its copy
// of the song would count too (the plug-in values' places listed, which every song counts together).
class AppliesNotCompared
{
public:
    AppliesNotCompared() noexcept;
    ~AppliesNotCompared();

    AppliesNotCompared (const AppliesNotCompared&) = delete;
    AppliesNotCompared& operator= (const AppliesNotCompared&) = delete;

private:
    ApplyReference before = nullptr;
};
} // namespace phazite::test
