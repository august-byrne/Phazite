// SPDX-License-Identifier: AGPL-3.0-or-later
// A merge of three songs (model/versions/internal/SongMerge.h) given as trees, as many tests hold them (a song's copy:
// copyWholeSong(), changed by hand where a test makes what no model function makes). The model's merge of them as states
// (each tree read into one, the parting none for the empty song), which the comparison with the tree form checks
// (MergeAlike.h, with those states written as trees); and the same merge of the trees as they are (SongMerge.h: mergeElementTrees(), given the IDs
// the first was given, in their order), whose own tree, as the merge made it, before any reader reads it, is the song the
// test reads: what it holds that the readers would drop or fold (an element Phazite doesn't know, an ID twice, an element
// out of its place) is there for the test to see. The two merges' clashes, notes and IDs given anew are the same, and so are
// their songs once read: checked here.
#pragma once

#include "MergeAlike.h"
#include "ReferenceDiff.h"
#include "SongCheck.h"
#include "TestHelpers.h"
#include "model/base/internal/ElementTree.h"
#include "model/base/internal/SongState.h"
#include "model/versions/internal/SongDiff.h"
#include "model/versions/internal/SongMerge.h"

#include <juce_data_structures/juce_data_structures.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace phazite::test
{
// A merge's result with its song as a tree.
struct MergedTrees
{
    juce::ValueTree song;
    std::vector<MergeClash> clashes;
    juce::StringArray notes;
    std::vector<RenumberedID> renumbered;
};
} // namespace phazite::test

namespace phazite
{
inline test::MergedTrees mergeSongs (const juce::ValueTree& base, const juce::ValueTree& ours, const juce::ValueTree& theirs,
                                     const std::function<std::uint64_t()>& makeID)
{
    // The parting none where it is the empty song (two lines that share no version), as the versions merge them.
    const auto noParting = base.getNumProperties() == 0 && base.getNumChildren() == 0;
    const auto lines = findChanges (base, theirs);
    std::vector<std::uint64_t> made;
    const auto byState =
        mergeSongs (noParting ? std::nullopt : std::optional (readSongTree (base)), readSongTree (ours), readSongTree (theirs), lines,
                    [&made, &makeID]
                    {
                        made.push_back (makeID());
                        return made.back();
                    });

    // The same merge of the trees themselves, given the same IDs in their order.
    std::size_t asked = 0;
    auto byTree = mergeElementTrees (test::toElementTree (base), test::toElementTree (ours), test::toElementTree (theirs), lines,
                                     [&made, &asked, &makeID]() -> std::uint64_t
                                     {
                                         if (asked < made.size())
                                             return made[asked++];

                                         ++asked;
                                         return makeID();
                                     });

    CHECK (asked == made.size());
    CHECK (byTree.clashes.size() == byState.clashes.size());
    CHECK (byTree.notes == byState.notes);
    CHECK (byTree.renumbered == byState.renumbered);

    for (const auto& difference : test::findStateDifferences (byState.song, readElementTree (byTree.song)))
        FAIL_CHECK ("the merge of the trees as they are, read, differs from the merge of their states in " << difference);

    return { test::toValueTree (byTree.song), std::move (byTree.clashes), std::move (byTree.notes), std::move (byTree.renumbered) };
}
} // namespace phazite
