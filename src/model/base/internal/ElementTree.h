// SPDX-License-Identifier: AGPL-3.0-or-later
// A song whole as the model's own tree of the file's form (ElementView.h: ElementTree): written from its state by the song's
// writers (writeElementTree()) and read back into a state by the song's readers (readElementTree()), as the versions merge three
// songs (model/versions/internal/SongMerge.h); the schema's rules for such a tree, and the song's next ID past every ID it holds.
#pragma once

#include "model/base/internal/ElementView.h"
#include "model/base/internal/Held.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
//==============================================================================
// The song whole of a state, as writeSongTree() writes it (WholeState.h: writeSongInto()): each value as the song's writers
// set it (a switch, a number as a double, a text; a whole number as an int64, where writeSongTree() makes an int of an int's),
// each element's properties in the order they are set. A version's song as the store reads it whole is such a tree too
// (VersionStore.h: readSong(), SongPieces.h: joinSong()).
ElementTree writeElementTree (const SongState&);

// A song's tree read into a state by the song's readers (SongState.h: readSongElements()), through a Document of it, as a
// consistent song is read from its file.
SongState readElementTree (const ElementTree& consistent);

// An element as a writer writes it into a sink (ElementSink.h: VirtualSink), its first element begun the tree's root, each
// value as the writer sets it (a whole number an int64): one item's element, which a merge's choice changes and reads back
// (model/modulation/Modulation.cpp: chooseModulationClash()). Not counted among the elements writeElementTree() wrote.
class VirtualSink;
ElementTree writeElementTreeOf (const std::function<void (VirtualSink&)>& write);

// How many elements writeElementTree() wrote since the program started, on any thread: what the speed gates count of a merge.
std::int64_t countElementsWritten() noexcept;

// The song's next ID, past every ID it holds (Schema.h: findNextID()).
std::uint64_t findNextID (const ElementTree& song);
} // namespace phazite
