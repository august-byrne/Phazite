// SPDX-License-Identifier: AGPL-3.0-or-later
// Every merge of three songs' states (model/versions/internal/SongMerge.h: mergeSongs()) compared with the merge of their
// trees it replaced (ReferenceMerge.h), in every test case but those that time or count what they do (TestMain.cpp). The
// tree form merges the trees the caller wrote of its states for the merge where it gives them (SongMerge.h: MergeWritten, as
// the versions' model writes them on its history's thread), else the states written as trees (writeAsReference(), as the store
// gives a version's song and the song writes itself; the empty song for no parting). Its makeID gives the IDs the values
// form was given, in their order. The two results are compared whole: the merged song (the tree form's read as the versions
// read it, area by area and then as a project file's text, with its count of IDs), the clashes in their order (each one's
// line, track, path, property, its three values and their elements, and its words), the notes, the IDs given anew and how
// many IDs each asked for; a merge of its clashes alone (SongMerge.h: findMergeClashes()) with its merged tree read here.
// Before that, as the merge made it and before any reader reads it, the merged song's own tree is checked (findMergedTreeProblems()):
// each ID once, each element where Schema.h puts it, no element of a type Phazite doesn't know, and no ID in it past those the
// merge's makeID gave; the trees a caller wrote for the merge (SongMerge.h: MergeWritten) are those of its states, read back,
// and alike to the tree form's own writing of them (writeAsReference(), the empty song for no parting: a second writer, as the
// tree form merges the caller's trees); and the lines a caller gave are the tree form's of the trees merged (ReferenceDiff.h:
// findChanges(), from the empty song for no parting).
// A difference or a problem is counted, and fails the test case it is in: on the message thread with FAIL_CHECK at once; on
// another (the versions' history's) by its count, which TestMain.cpp's listener reads as each test case ends, in every build,
// with what differs in the log (and a JUCE assertion where there are any).
//
// What it doesn't compare, on purpose: a value's type where its text is the same (a whole number the values form holds as a
// 64-bit one where writeSongTree() makes an int of an int's), as the song reads either alike and the merge waiting saves its
// text; and an element's properties' order, which no reader of a clash's element follows. A clash's order and its element's
// clashes' order are compared, as the choices are by index. It goes when the merge works on values.
#pragma once

#include "TreeForm.h"
#include "model/base/internal/SongState.h"
#include "model/versions/internal/SongMerge.h"

#include <juce_data_structures/juce_data_structures.h>

#include <cstdint>
#include <string>
#include <vector>

namespace phazite::test
{
// What TestMain.cpp gives the model (SongMerge.h: setMergeReference()).
void compareMergeWithReference (const MergeCall&);

// A state as the tree form held the songs it merged: written as a tree (SongState.h: writeSongTree()). What the comparison
// merges where no trees are given; and what a test merges with the tree form itself.
juce::ValueTree writeAsReference (const SongState&);

// A state as a version's song the store reads (VersionStore.h: readSong()): cut into its pieces and joined again as a
// commit's song (SongPieces.h: joinSong(), JoinedAs::commit), what a version doesn't hold taken out. Any thread.
juce::ValueTree readAsVersion (const SongState&);

// The problems of a merge's own tree, before any reader reads it, a line each: an ID twice ("id"), an element where Schema.h
// doesn't put it ("place": SongCheck.h's rules), an element of a type Phazite doesn't know ("unknown"), and an ID past those
// makeID gave the merge and either side held ("counted"). The merged song's count of IDs is this side's, as the tree form's
// was: Merge counts on past what it holds as it takes it in (VersionsModel.cpp: takeMergeIn(), countIDs()).
std::vector<std::string> findMergedTreeProblems (const ElementTree& merged, const ElementTree& ours, const ElementTree& theirs,
                                                 const std::vector<std::uint64_t>& idsMade);

// Whether two values are alike as the comparison holds them (above): both none, or both some with the same text.
bool areValuesAlike (const juce::var&, const juce::var&);

// Whether two elements are alike: their types, their properties by name (each alike, in any order) and their children in
// their order. Two invalid ones are alike.
bool areElementsAlike (const juce::ValueTree&, const juce::ValueTree&);
bool areElementsAlike (const ElementTree&, const ElementTree&);

// How many merges were compared since the program started, how many of them differed (or whose tree had a problem), how many
// with the trees their caller gave, and how many with trees written of their states: for the tests of the comparison, and
// for TestMain.cpp's listener, which fails a test case in which the count of those differing grew.
std::uint64_t countMergesCompared() noexcept;
std::uint64_t countMergesDiffering() noexcept;
std::uint64_t countMergesGivenTrees() noexcept;
std::uint64_t countMergesWithTreesMade() noexcept;
} // namespace phazite::test
