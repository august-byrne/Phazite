// SPDX-License-Identifier: AGPL-3.0-or-later
// What differs between two songs (docs/design/versions.md: Differences): by track, the master and the song itself, in Phazite's
// own words, leaving out what is no change (model/base/internal/Schema.h: isUncountedProperty(), isUncountedElement()).
// Elements are matched by their keys (schema::getElementKey()): items by their IDs, wherever they moved. Plain functions, for
// any thread, of two songs' states (SongState.h), which say what the same two songs' files compared element by element would
// (tests/ChangesAlike.h checks it against tests/ReferenceDiff.h).
#pragma once

#include "SongPieces.h"
#include "model/base/IDs.h"
#include "model/base/internal/SongState.h"
#include "model/base/internal/TracksValue.h"
#include "model/devices/ParameterRef.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <memory>
#include <set>
#include <vector>

namespace phazite
{
// The values of the plug-ins' parameters then and now, if known (SongPieces.h): a plug-in whose knobs moved is changed,
// named by them ("Serum: Cutoff 40% → 55%"), as its state says nothing to anyone but the plug-in. And, if given, the
// plug-ins (by their devices' IDs) that said they changed since then (Song::markChangedOutsideHistory()): a plug-in's state
// that differs counts as a change only for those, or for one whose knobs moved, as some plug-ins write other bytes each
// time with nothing changed. Without it, every state that differs counts.
struct PluginValues
{
    const PluginParameterValues* before = nullptr;
    const PluginParameterValues* after = nullptr;
    const std::set<std::uint64_t>* reported = nullptr;
};

// How many elements the comparisons looked at since the program started, on every thread, and on the message thread alone:
// each entry compared by what it holds (a track, a device, a clip, a note, a send, a modulator, a store's entries of an
// item...), none that the two share (the same value, skipped by its identity).
// What the performance tests count (tests/PerformanceGateTests.cpp), of the changes' comparisons. A merge's comparisons of
// its own trees (SongMerge.h) aren't among them: no gate counts a merge by them (each counts the changes' rounds, with no merge
// in between), and the speed gates count a merge by the elements it writes (ElementTree.h: countElementsWritten()) and what
// it allocates.
juce::int64 countElementsCompared();
juce::int64 countElementsComparedOnMessageThread();

// What changed of one thing: a track (a folder too), the master, or the song's own (its tempo, its sections,
// its chords, the order of its tracks).
struct SongChange
{
    enum class Where
    {
        track,
        master,
        song
    };

    enum class Kind
    {
        added,
        removed,
        changed
    };

    Where where = Where::song;
    Kind kind = Kind::changed;
    std::uint64_t trackID = 0;      // the track's, or the master's
    juce::String name;              // as the song shows it: "Bass", "Track 3", "Master"; "Song" for the song's own
    juce::StringArray what;         // "volume", "12 notes", "Limiter", "+ Reverb", "2 clips added"
    bool automationChanged = false; // a curve of what it holds changed, which what names once (nameAutomation())

    bool operator== (const SongChange&) const = default;
};

// Marks that a changed line's automation changed, and names it in what the line lists, once, however often it is found.
void nameAutomation (SongChange&);

// Why a version's song numbered otherwise than the song (Schema.h: idNumbering, areNumberedAlike()) isn't matched with it by
// ID, after the version's name ("\"Before\""), true whichever of the two is the older: a version from before the song's IDs
// were given anew as it opened, or the song itself (after Restore This Version of a version from before, or on a second
// computer still on the song from before) against a version saved after. Matched by ID, an item of one would be taken for
// another of the other's (known bug 186). The one sentence a line's restore, a merge and the changes list say it in.
juce::String describeNumberedOtherwise (const juce::String& version);

// The changes list's one line against a version numbered otherwise (ChangesWorker.h), the song's own, which says so: no
// track is listed as removed and added that is only numbered anew. And whether a line is that one.
SongChange makeNumberedOtherwiseLine();
bool isNumberedOtherwiseLine (const SongChange&);

// A commit's message while it has none of its own, as git's are written: what its changes are about, "Add Strings;
// update Bass and Drums".
juce::String summarise (const std::vector<SongChange>&);

//==============================================================================
// The changes from one song to another: its tracks in the song's order, then the tracks it doesn't have any more, the
// master, and the song's own; nothing for a song that is the same. What the versions' own comparisons and the changes' worker
// (ChangesWorker.h) ask, without a tree made of either song. Each area, list and entry the two share (immer's values keep
// what an edit didn't touch) is the same without a look inside; the rest is compared by what its file would hold (the
// descriptions' uncounted properties left out; elements matched by their keys, those with an order in that order), each
// line in its words, counts and order. Two values that aren't equal are compared as their file would hold them
// (ElementSink.h: ElementListSink), so that numbers that differ past the digits a file holds (a song against a version of it
// read back) are the same (SongText.h: isSameValue()). A song without a master's ID (SongState's own, which no song has) has
// no master to compare: no master's line. Any thread.
std::vector<SongChange> findChanges (const SongState& before, const SongState& after, const PluginValues& = {});

// What stands for no song on one side of a comparison, each made once. Any thread.
// - The song of nothing: the state read from an empty song element (Schema.h: PHAZITE), which holds what every song read
//   holds, the default tempo map among it: a branch's baseline where its last version offers no song (one unreadable).
// - No song at all: the empty state, which holds nothing, a tempo map neither, so that all a song holds is its changes, its
//   tempo and time signature too, as the tree form listed them from the empty element: the changes of a first version and of
//   a version saved with no baseline, the changes' worker given no song, and the lines of a merge of two lines that share
//   no version, which its clashes are found from (tests/VersionsTwoComputersTests.cpp holds them to the tree form's).
const std::shared_ptr<const SongState>& getSongOfNothing();
const std::shared_ptr<const SongState>& getNoSong();

// The parts of it: one track's line (by its ID, in either song or both: added, removed or changed), the master's (changed,
// where both songs have one), each without its automation and its name, which the caller gives it from the song it names it
// in (getTrackNameIn(): one order made for many lines); the song's own line ("Song"); the devices whose automation changed,
// and the curves that changed, each by its parameter (CurveValues.h); and whether two states hold the same curve of a
// parameter (none in both, or points alike as their file holds them).
SongChange findTrackChange (const SongState& before, const SongState& after, TrackID, const PluginValues& = {});
SongChange findMasterChange (const SongState& before, const SongState& after, const PluginValues& = {});
SongChange findSongChange (const SongState& before, const SongState& after);
std::set<std::uint64_t> findAutomatedDevicesChanged (const SongState& before, const SongState& after);
std::vector<ParameterRef> findCurvesChanged (const SongState& before, const SongState& after);
bool holdSameCurveAsWritten (const SongState& before, const SongState& after, const ParameterRef&);

// The IDs a track (by its ID) or the master holds in a state of what automation names: its channel's fader and VCA, its
// devices, containers and chains (and those in its containers' chains), its containers' macros, its own modulators
// and macros, a track's sends.
std::set<std::uint64_t> getAutomatableIDs (const SongState&, TrackID);
std::set<std::uint64_t> getMasterAutomatableIDs (const SongState&);

// A track's name as the song shows it ("Bass", "Folder", "Synth", "Track 3"), of its tracks, the order made of them
// (TracksValue.h: makeTrackOrder()) and what those without a name are called (model/arrangement/internal/TrackNames.h:
// makeTrackNames()); "Master" for the master.
juce::String getTrackNameIn (const SongTracks&, const TrackOrder&, const TrackNames&, TrackID);
} // namespace phazite
