// SPDX-License-Identifier: AGPL-3.0-or-later
// The song whole, as values, at one moment: every area of the song's values (SongValues.h) as it was when it was taken, and
// the converters between it and the file's form of the song (Schema.h): writeProjectText(), the file's text written from it;
// writeSongTree(), the same as a tree (a whole copy of the song: WholeState.h, copyWholeSong()); and readSongElements(), the
// areas read from the elements the loader made consistent (model/project/internal/SongLoader.h: loadSong()), which a song is
// made of (Song.h: Song (SongState)).
//
// Any thread may read a state once taken, while the message thread goes on changing the song: each member is a value that
// shares what it holds and changes none of it (immer's containers, juce::String, the store's bytes behind a std::shared_ptr to
// a const block), whose counts of what shares it are atomic (immer's memory policy as it comes, but for its list of free
// nodes, which CMakeLists.txt turns off, as Immer.h explains: nothing turns its thread safety off, IMMER_NO_THREAD_SAFETY;
// juce::String's and std::shared_ptr's are atomic too);
// none is a juce::ValueTree, a juce::var that could hold an object, or a pointer into the song.
#pragma once

#include "model/base/internal/ChordLaneValue.h"
#include "model/base/internal/ClipNotesValue.h"
#include "model/base/internal/ClipsValue.h"
#include "model/base/internal/CurveValues.h"
#include "model/base/internal/DeviceStoreValue.h"
#include "model/base/internal/DevicesOutside.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/MidiLinksValue.h"
#include "model/base/internal/ModulationValue.h"
#include "model/base/internal/SectionsValue.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/TempoMapValue.h"
#include "model/base/internal/TrackSwitchesValue.h"
#include "model/base/internal/TracksOutside.h"
#include "model/base/internal/TracksValue.h"

#include <juce_data_structures/juce_data_structures.h>

#include <cstdint>

namespace phazite
{
class Song;

// The song whole, as values, at one moment: each area's value (SongValues.h's recipe, a member for each area, which
// getSongState() and readSongElements() take, a line each). What its root holds in a file follows from the values alone: its
// TEMPOMAP, TRACKS and MASTER always; its AUTOMATION while it holds a curve; its MIDILINKS and its SECTIONS while it holds a
// link or a section (an empty list is none); its CHORDLANE while its lane is placed (ChordLaneValue.h: placed).
struct SongState
{
    NotesByClip notes {};
    SongClips clips {};
    TempoMapValue tempoMap {};        // none (no entry of either kind) of a state made empty
    ChordLaneValue chordLane {};      // empty of a song without chords or keys; and whether the song has a lane at all (placed)
    MidiLinksValue midiLinks {};      // none of a song without links
    SongCurves curves {};             // none of a song without automation
    SectionsValue sections {};        // none of a song without sections
    SongModulation modulation {};     // none of a song without modulators or macros
    SongSends sends {};               // none of a song without sends
    DeviceStore deviceStore {};       // none of a song without what devices store
    DevicesOutside devicesOutside {}; // none of a song whose windows never moved
    SongDevices devices {};           // none of a song without devices
    TrackSwitches trackSwitches {};   // none of a song without a switch on
    TracksOutside tracksOutside {};   // none of a song whose rows were never set
    SongTracks tracks {};             // every track and the master, which whole state writes into the TRACKS and the MASTER
    SongOwnValue songOwn {};          // the song's own (SongOwnValue.h)
    SongStanding songStanding {};
    SongOutside songOutside {};
    std::uint64_t nextID = 0; // the song's count of IDs (Song.h: makeID()): 0, none written, for a state made empty
};

// The song whole, as it is now: a copy of each area's value (cheap: a count of what shares it raised for each, never an area
// read or walked: nothing allocated, whatever the song's size: tests/PerformanceGateTests.cpp). Message thread; any thread may
// read it after.
SongState getSongState (const Song&);

// The song's file form, written from a state alone (no song read): a root (PHAZITE) with the song's own properties and its
// count of IDs, and its children in one fixed order, its description's (Schema.h: PHAZITE's elements in the order they are
// described: LASTKEY, TEMPOMAP, PIANOROLL, TRACKS, MASTER, AUTOMATION, MIDILINKS, MERGING, SECTIONS, CHORDLANE), each written
// where the state holds it (SongState, above), each element by one function of its kind (WholeState.h). A file whose root's
// children came in another order is written in this one.
//
// As a project file's text (ElementSink.h: TextSink), written into the stream as the elements are made, with no tree between:
// what a save writes, on its writer's thread. Any thread.
void writeProjectText (juce::OutputStream&, const SongState&);
// As a tree no one else holds (ElementSink.h: TreeSink), the same elements: what the versions, the comparisons and the tests
// take. Any thread.
juce::ValueTree writeSongTree (const SongState&);

// One of the root's elements written whole from a state, as writeSongTree() writes it (its TRACKS with every track, its
// TEMPOMAP with the map, its SECTIONS with the sections...): an invalid tree for one the state's root doesn't hold (a MIDILINKS
// without links, a CHORDLANE not placed) or one that isn't the root's own place (LASTKEY, PIANOROLL and MERGING are the song's
// own, written by writeSongTree() alone). What asks a part of the song whole that is one of them asks it here (a version's
// MIDI links and sections compared with the song's: model/versions/ApplySong.cpp). Any thread.
juce::ValueTree writeSongPart (const SongState&, const juce::Identifier& type);

// A state read from a song's elements as the loader made them consistent (model/project/internal/SongLoader.h), through any
// view (ElementView.h: a Document's, a tree's), each area by its reader as the song holds it (the areas' readHeld<Area>In(), a
// line each, in the order of the areas, the song's own first: each element read once, nothing changed), and its curves'
// points given keys from 1 (CurveValues.h: PointValue; never saved nor compared). What a song is made of as it opens. Any
// thread.
template <ElementView View>
SongState readSongElements (const View& consistent);
extern template SongState readSongElements (const NodeView&);
extern template SongState readSongElements (const TreeView&);
extern template SongState readSongElements (const ElementTree&);

// The same of a tree (the tests'; a version's song given the changes' worker as a tree, read on the history's thread:
// model/versions/internal/ChangesWorker.h).
SongState readSongTree (const juce::ValueTree& consistent);
} // namespace phazite
