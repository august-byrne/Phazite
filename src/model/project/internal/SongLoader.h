// SPDX-License-Identifier: AGPL-3.0-or-later
// A song as a file holds it made one the model can work with, whoever wrote the file: Phazite takes in projects and presets from
// others, so whatever a file says is checked as it loads, and what doesn't hold together is left out or brought back within
// what Schema.h allows (docs/project-format.md, section 7). The text is read by Phazite's own reader of XML
// (model/base/internal/XmlReader.h) into a Document, which the loader's passes make consistent in place, in one order; then
// what every song has is added, and each area's reader reads its elements into the song's values (SongState.h:
// readSongElements()). A song Phazite saved itself is consistent already, and none of this changes it. Any thread: nothing here
// asks a plug-in's instance (a plug-in's curve is kept within 0 to 1 from its element) nor anything else of the message
// thread's.
#pragma once

#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/base/internal/XmlReader.h"

#include <juce_core/juce_core.h>

#include <memory>
#include <optional>

namespace phazite
{
// How much of a song there is to read: whole (a project file, a version's song read whole), or in part (a version's song
// some of whose pieces couldn't be read, with stand-ins for them: model/versions/internal/SongPieces.h, joinSong()). Read in
// part, what names an ID the song hasn't is kept, as it may name what wasn't read (a send to a track, a curve or a
// modulation of a device in a lost piece): the song it is taken into, which knows, removes what names nothing there
// (model/versions/internal/ApplySong.h: removeBrokenReferences()); and an alias group's clips aren't compared, nor a curve's
// or a link's parameter looked for.
enum class ReadAs
{
    whole,
    inPart
};

// The loader's passes on a Document, in place, in their order: before anything reads a number, each number whose exponent
// JUCE's reader of numbers would overflow made the same number in a text it reads (model/base/Json.h:
// makeExponentReadable()), and each switch and ID another tool wrote in another form ("true", "false", "12.0") written as
// Phazite writes it, as it plays, so that the versions see no change where there is none; each element of a type Phazite
// knows where Schema.h puts it (one somewhere else goes), and one of a type it doesn't know left as it is, with everything in
// it, to be written back; a device or modulator of a type Phazite has, and its values set by hand within their parameters'
// ranges; every number Schema.h gives a range brought within it, every word one of its words, every hexadecimal id of its
// form; no two elements of a parent with one key (Schema.h: getElementKey(); curves and MIDI links below), the first staying,
// so that nothing after this names what goes with another; every item's ID its own and below 2^62, and in a song whose IDs
// reach 3 * 2^60, every one at 2^61 or past it given anew, what named it following, the song stamped with its new numbering
// (Schema.h: renumberMark, idNumbering); a send to a channel the song hasn't, a lane, a curve or a modulation of something
// the song hasn't left out, as a sidechain or a pad's sampler that isn't there, and a sidechain the model would refuse, a
// device hearing its own track's sound round a loop (model/mixer/internal/SoundLoops.h: findSidechainLoopsIn()); no curve of
// a parameter its device hasn't or without a point, no point without a value, no MIDI link of no parameter, and of those
// left one curve of a parameter and one link of a controller and of a parameter; with a project's folder given, a sound
// file on a network share, or one that leaves the project's folder with "..", looked for by its name in the project's Audio
// folder; and an alias group's clips holding together. New IDs it gives come from the song's count (nextID). The
// description's tables given (Schema.h: schema::getTables()), or a test's changed copy of them. An element a version's
// stand-in is (xml::Node::keptOut) is left as it is, as one of a type Phazite doesn't know.
void makeDocumentConsistent (xml::Document&, const juce::File& projectFolder, ReadAs, const schema::Tables& = schema::getTables());

// Each number of a Document whose exponent JUCE's reader of numbers would overflow made one it reads, as the passes' first
// does, and nothing else: a version's piece joined alone, which is no song (model/versions/internal/SongPieces.h).
void makeExponentsReadable (xml::Document&);

// A Document's song as the song is made of it: the passes (makeDocumentConsistent()); what every song has that a file's may
// lack (its MASTER, with IDs of the song's count for the master and its fader; its count of IDs past every ID it holds;
// without the curves of what is gone, which no undo can bring back now: model/mixer/internal/Mixer.h, getItemIDs()); then
// each area's reader (SongState.h: readSongElements()), the tempo map a tempo and a time signature at its start where it has
// none of a kind. None for a Document whose root isn't a song's (Schema.h: PHAZITE).
std::optional<SongState> loadSong (xml::Document&, const juce::File& projectFolder, ReadAs = ReadAs::whole,
                                   const schema::Tables& = schema::getTables());

// The rest of loadSong(), of a Document the passes made consistent already: what every song has added, then each area read.
// None for a Document whose root isn't a song's. What a version's song is made of once the versions took out what no
// version holds (model/versions/internal/SongPieces.h: loadCommitDocument()).
std::optional<SongState> readConsistentSong (xml::Document&);

// A song's text (a project file's bytes, an autosave's, a backup's) read and loaded (loadSong()), its sound files' paths against
// the folder given; none, with what was wrong, for text that isn't XML (xml::Read::describe()) or holds no song.
std::optional<SongState> readSongText (std::shared_ptr<const juce::MemoryBlock> bytes, const juce::File& projectFolder,
                                       juce::String& whyNot);

// A project file's song read so (readSongText()), its folder the file's; none, with why, for a file that can't be read.
std::optional<SongState> readSongFile (const juce::File& file, juce::String& whyNot);

// How many times the loader ran (makeDocumentConsistent()) since Phazite started, on any thread: what the speed gates count of
// an open and a version's song (tests/PerformanceGateTests.cpp).
int countLoaderRuns();
} // namespace phazite
