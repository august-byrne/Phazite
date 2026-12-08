// SPDX-License-Identifier: AGPL-3.0-or-later
// What the tests hold as juce::ValueTree (a song's copy: copyWholeSong(), changed by hand where a test makes what no model
// function makes), given to the model's functions that take the model's own tree (ElementTree.h) or a record: the same
// names, each converting its trees there and back. The model keeps no juce::ValueTree; the tests keep theirs here.
#pragma once

#include "model/base/internal/ElementView.h"
#include "model/versions/internal/AreaClashes.h"
#include "model/versions/internal/SongMerge.h"
#include "model/versions/internal/SongPieces.h"

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace phazite
{
class Song;
} // namespace phazite

namespace phazite::test
{
// A tree of juce::ValueTree's own as the model's (ElementTree.h), and back: each element's type, its properties with their
// values as they are (their types too) in their order, and its children in theirs; invalid for invalid.
ElementTree toElementTree (const juce::ValueTree&);
juce::ValueTree toValueTree (const ElementTree&);

// What a clash's choice reads of each side (AreaClashes.h), from trees.
MergeSides sidesOf (const juce::ValueTree& base, const juce::ValueTree& before, const juce::ValueTree& theirs);

// A song joined from its pieces (SongPieces.h: joinSong(), VersionStore::readSong(), VersionHistory::readSong() and
// readSnapshot()) as a tree: a whole song's state written as the song holds it (WholeState.h: writeSongTree()), a song in
// part or a piece that is no song as its consistent Document holds it; invalid for none.
juce::ValueTree toTree (const JoinedSong&);
} // namespace phazite::test

namespace phazite
{
// VersionHistory.h: setWaitingMerge(), given the merge waiting as its element (SongOwnValue.h: writeMergingElement()):
// none for an invalid one.
void setWaitingMerge (Song&, const juce::ValueTree& merging);

// SongMerge.h: translateIDs(), in the tree given; findTranslation(); findByPath(), the element of the tree given. translateIDs()
// translates a copy and copies it into the tree given whole (juce::ValueTree::copyPropertiesAndChildrenFrom()): its children
// are new elements then, so a handle to one taken before the call is stale; find them again after it.
void translateIDs (const juce::ValueTree& song, const std::vector<RenumberedID>&);
Translation findTranslation (const juce::ValueTree& base, const juce::ValueTree& theirs, const std::vector<RenumberedID>& recorded,
                             const std::function<std::uint64_t()>& makeID, const std::vector<RenumberedID>& crossed = {});
juce::ValueTree findByPath (const juce::ValueTree& song, const juce::StringArray& path);

// VersionHistory.h: holdsEachIDOnce(), crossRenumbering().
bool holdsEachIDOnce (const juce::ValueTree& song);
std::vector<RenumberedID> crossRenumbering (const std::vector<RenumberedID>& theirMerges, const std::vector<RenumberedID>& ourMerges,
                                            const std::vector<RenumberedID>& theirMergesAtParting,
                                            const std::vector<RenumberedID>& ourMergesAtParting, const juce::ValueTree& base,
                                            const juce::ValueTree& theirSong, const std::function<std::uint64_t()>& makeID);

// SongPieces.h: holdsStandIn(); splitSong() of a tree.
bool holdsStandIn (const juce::ValueTree& element);
SongPieces splitSong (const juce::ValueTree& song, const PluginParameterValues& = {});

// A whole song's tree that is consistent already (toTree() of joinSong()'s, or a merge's result made of such trees) read as
// a song in part: its stand-ins kept beside it and the rest read as the song holds it, as joinSongInPart() reads a joined
// Document. An empty state with none for a tree that is no song's.
SongInPart readSongTreeInPart (const juce::ValueTree& consistent);

// An element as a piece writes a plain record: its properties in the order of their names, its children in their order,
// with no pieces of their own; and read back by Phazite's reader of XML (XmlReader.h), invalid for what isn't one.
juce::MemoryBlock writeElement (const juce::ValueTree&);
juce::ValueTree readElement (const juce::MemoryBlock&);

// VersionStore.h: findAudioFilePaths() of a tree.
juce::StringArray findAudioFilePaths (const juce::ValueTree& song);
} // namespace phazite
