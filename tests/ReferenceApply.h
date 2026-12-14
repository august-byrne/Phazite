// SPDX-License-Identifier: AGPL-3.0-or-later
// The tree form of making a song like another (model/versions/internal/ApplySong.h), as the model had it before its passes read
// the other song's state: each pass reads the other's whole tree, its stand-ins as elements in their places. Kept as it was
// (but for what the model's has been fixed in since, alike in both: a track's line looked for among the tracks alone, the
// master's by its flag: makeTrackLike()), for the tests alone, as a second form every apply of the model's is compared with
// (ApplyAlike.h), until the trees leave the model. The same names, in their own namespace, each taking the other song as a
// tree (TreeForm.h: writeSongTree(), with its stand-ins: ApplyAlike.h, writeWithStandIns()).
#pragma once

#include "TestHelpers.h"
#include "model/base/IDs.h"
#include "model/base/Song.h"
#include "model/base/internal/SongState.h"

#include <juce_data_structures/juce_data_structures.h>

#include <cstdint>

namespace phazite::reference
{
void makeSongLike (Song&, const juce::ValueTree& other);
void makeSongTheSame (Song&, const juce::ValueTree& other);
void makeSongAsCopied (Song&, const SongState& now);
bool makeTrackLike (Song&, ChannelRef channel, const juce::ValueTree& other);
bool givesTrackIDsHeldElsewhere (const Song&, ChannelRef channel, const juce::ValueTree& other);
void makeSongOwnLike (Song&, const juce::ValueTree& other);

// How many writes its passes made of what the devices' store holds, by every song since the program started.
std::uint64_t countDeviceStorePassWrites() noexcept;
} // namespace phazite::reference
