// SPDX-License-Identifier: AGPL-3.0-or-later
// A song's tree, the tests' working form of a song (WholeState.h: copyWholeSong()), loaded as a song's file is: what the
// app reads as text (SongLoader.h: readSongText()), the tests hold as trees. Each goes through what the app's loader does
// (a Document copied from the tree, ElementSink.h: DocumentSink; the passes, SongLoader.h: makeDocumentConsistent()).
#pragma once

#include "model/base/Song.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/project/internal/SongLoader.h"

#include <juce_data_structures/juce_data_structures.h>

#include <optional>

namespace phazite
{
// A tree's song loaded as a file's is: its elements copied into a Document and loaded (SongLoader.h: loadSong()).
std::optional<SongState> loadSongTree (const juce::ValueTree& song, const juce::File& projectFolder = {}, ReadAs = ReadAs::whole);

// A song made of a tree (Schema.h: PHAZITE), its elements loaded as a file's are (loadSongTree()), as Project.h's makeSong()
// makes one of a state. Nothing for a tree that isn't a song. Message thread.
Song::Ptr makeSong (const juce::ValueTree& state, const juce::File& file = {}, const juce::File& cacheFolder = {});

// A tree made consistent by the loader's passes (SongLoader.h: makeDocumentConsistent()) and written back in its place, each
// element then as the song holds it, as its area's reader reads it and its writer writes it (DevicesValue.h:
// keepDeviceAsHeld(), and the others of the tracks, the sends, modulation and the song's own): what the loader's tests
// inspect of a song made consistent. The description's tables given, or a test's changed copy of them.
void makeConsistent (juce::ValueTree& song, const juce::File& projectFolder = {}, ReadAs = ReadAs::whole);
void makeConsistent (juce::ValueTree& song, const juce::File& projectFolder, ReadAs, const schema::Tables&);
} // namespace phazite
