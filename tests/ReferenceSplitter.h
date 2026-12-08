// SPDX-License-Identifier: AGPL-3.0-or-later
// A second writer of a song's pieces (docs/versions-format.md), apart from the model's cutter (model/versions/internal/
// SongPieces.h: splitSong()): it walks a song's tree element by element and writes each piece with SongText.h's plain
// functions, as the format describes them. The tests compare the cutter's pieces with its, names and bytes
// (PiecesAlike.h: checkPiecesAlike(); TestMain.cpp: every split of a song's state in every test), so that the cutter's way
// of writing (from the song's values, through its own escaping, its runs, its pieces kept from the split before) is checked
// against a writer that shares none of it. Kept as the model keeps no tree: the one check of the cutter's bytes that isn't
// the cutter's own writing.
//
// One shape the two write apart, which no comparison gives them: a note or a point (Schema.h: goesInRuns()) that holds elements,
// among fewer than 128 of its kind. This writer cuts what is in it into pieces of their own; the cutter writes it whole, in the
// note's text, as it writes a note in a run. Only a hostile tree has one: Schema.h puts no element in a note or a point, so
// the loader takes out any (SongLoader.h: makeDocumentConsistent()), no song's state holds one, and the trees Phazite cuts are
// a state written or a version's song joined and made consistent.
#pragma once

#include "model/base/internal/SongState.h"
#include "model/versions/internal/SongPieces.h"

#include <juce_data_structures/juce_data_structures.h>

namespace phazite::test
{
// A tree's pieces as the format describes them: a song (Schema.h: PHAZITE), or any element of one, with its plug-ins'
// parameters' values if given.
SongPieces splitAsReference (const juce::ValueTree&, const PluginParameterValues& = {});

// The same of a song's state, written as a tree (WholeState.h: writeSongTree()): what every split of a state is compared
// with in the tests (SongPieces.h: setSplitReference()).
SongPieces splitStateAsReference (const SongState&, const PluginParameterValues&);
} // namespace phazite::test
