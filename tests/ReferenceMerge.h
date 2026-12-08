// SPDX-License-Identifier: AGPL-3.0-or-later
// The merge of three songs as the model made it on their trees, before it merged their states
// (model/versions/internal/SongMerge.h): what the comparison (MergeAlike.h) holds each merge the model makes against. Its
// result is the merged song's tree, with the same clashes, notes and IDs given anew as the model's. Goes when the versions
// keep no trees.
#pragma once

#include "model/versions/internal/SongMerge.h"

#include <juce_data_structures/juce_data_structures.h>

#include <functional>
#include <vector>

namespace phazite::reference
{
struct MergeResult
{
    juce::ValueTree song; // this side's, with the other's lines taken in
    std::vector<MergeClash> clashes;
    juce::StringArray notes;
    std::vector<RenumberedID> renumbered;
};

MergeResult mergeSongs (const juce::ValueTree& base, const juce::ValueTree& ours, const juce::ValueTree& theirs,
                        const std::vector<SongChange>& lines, const std::function<std::uint64_t()>& makeID);
MergeResult mergeSongs (const juce::ValueTree& base, const juce::ValueTree& ours, const juce::ValueTree& theirs,
                        const std::function<std::uint64_t()>& makeID);
} // namespace phazite::reference
