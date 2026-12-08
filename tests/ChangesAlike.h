// SPDX-License-Identifier: AGPL-3.0-or-later
// The versions' differences of two songs' states (model/versions/internal/SongDiff.h: findChanges() of two SongStates, what the
// history and the changes' worker compare) against those of the same two songs written as trees (WholeState.h: writeSongTree())
// and compared as trees (ReferenceDiff.h: findChanges() of two trees, the comparison the model kept while it held trees):
// the same lines, with the same words, counts and names, in the same order. A test that has two songs asks it of them:
//
//     phazite::test::checkChangesAlike (before, after);                 // two states
//     phazite::test::checkChangesAlike (versionTree, songTree, values); // two trees as the loader leaves them, read as states
//
// A failure lists both. countPairsCompared() says how many pairs were compared since the program started; with the
// environment variable PHAZITE_CHANGES_ALIKE_COUNT set, the program prints it as it ends.
#pragma once

#include "ReferenceDiff.h"
#include "model/base/internal/SongState.h"
#include "model/versions/internal/SongDiff.h"

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

#include <vector>

namespace phazite::test
{
void checkChangesAlike (const SongState& before, const SongState& after, const PluginValues& = {});
void checkChangesAlike (const juce::ValueTree& before, const juce::ValueTree& after, const PluginValues& = {});

// A line each: its kind, where it is, its track's ID, its name and what changed.
juce::StringArray describeChanges (const std::vector<SongChange>&);

int countPairsCompared();
} // namespace phazite::test
