// SPDX-License-Identifier: AGPL-3.0-or-later
// The functions that make a song like another (model/versions/internal/ApplySong.h) given the other as a tree, as many tests
// hold it (a song's copy: copyWholeSong(); a version's song read: VersionHistory::readSong()): the tree read into a state with
// its stand-ins kept beside it (TreeForm.h: readSongTreeInPart(), the tests' form of the model's reading of a version's
// song in part), then made like it as the model makes it; the comparison with the tree form (ApplyAlike.h) given the tree.
#pragma once

#include "ApplyAlike.h"
#include "TreeForm.h"
#include "model/base/IDs.h"
#include "model/base/Song.h"
#include "model/versions/internal/ApplySong.h"
#include "model/versions/internal/SongPieces.h"

#include <juce_data_structures/juce_data_structures.h>

namespace phazite
{
inline void makeSongLike (Song& song, const juce::ValueTree& other)
{
    const auto read = readSongTreeInPart (other);
    const test::TreeGiven given (read.state, other);
    makeSongLike (song, read.state, read.standIns);
}

inline void makeSongTheSame (Song& song, const juce::ValueTree& other)
{
    const auto read = readSongTreeInPart (other);
    const test::TreeGiven given (read.state, other);
    makeSongTheSame (song, read.state, read.standIns);
}

inline bool makeTrackLike (Song& song, ChannelRef line, const juce::ValueTree& other)
{
    const auto read = readSongTreeInPart (other);
    const test::TreeGiven given (read.state, other);
    return makeTrackLike (song, line, read.state, read.standIns);
}

inline bool givesTrackIDsHeldElsewhere (const Song& song, ChannelRef line, const juce::ValueTree& other)
{
    const auto read = readSongTreeInPart (other);
    const test::TreeGiven given (read.state, other);
    return givesTrackIDsHeldElsewhere (song, line, read.state, read.standIns);
}

inline void makeSongOwnLike (Song& song, const juce::ValueTree& other)
{
    const auto read = readSongTreeInPart (other);
    const test::TreeGiven given (read.state, other);
    makeSongOwnLike (song, read.state, read.standIns);
}
} // namespace phazite
