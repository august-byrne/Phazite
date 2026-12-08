// SPDX-License-Identifier: AGPL-3.0-or-later
// What differs between two songs (docs/design/versions.md: Differences): by track, the master and the song itself, in Phazite's
// own words, leaving out what is no change (model/base/internal/Schema.h: isUncountedProperty(), isUncountedElement()).
// Elements are matched by their keys (schema::getElementKey()): items by their IDs, wherever they moved. Plain functions, for
// any thread, of two songs' states (SongState.h), or of two trees of the file's form for what holds a song as a tree (a merge,
// its preview, a version applied: model/versions/SongMerge.cpp, VersionsModel.cpp, ApplySong.cpp). The two say the same of the
// same two songs (tests/ChangesAlike.h checks it).
#pragma once

#include "SongPieces.h"
#include "model/base/IDs.h"
#include "model/base/internal/SongState.h"
#include "model/base/internal/TracksValue.h"
#include "model/devices/ParameterRef.h"

#include <juce_data_structures/juce_data_structures.h>

#include <cstdint>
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

// Whether two elements hold the same, counted as a project's changes are: the same properties, and the same children by
// their keys, those with an order in the same order.
bool holdTheSame (const juce::ValueTree& a, const juce::ValueTree& b);

// How many elements the comparisons looked at since the program started, on every thread, and on the message thread alone:
// of two trees, each element read; of two states, each entry compared by what it holds (a track, a device, a clip, a note, a
// send, a modulator, a store's entries of an item...), none that the two share (the same value, skipped by its identity).
// What the performance tests count (tests/PerformanceGateTests.cpp), of the changes' comparisons. A merge's comparisons of
// its own trees (SongMerge.h) aren't among them: no gate counts a merge by them (each counts the changes' rounds, with no merge
// in between), and the speed gates count a merge by the elements it writes (ElementTree.h: countElementsWritten()) and what
// it allocates.
juce::int64 countElementsCompared();
juce::int64 countElementsComparedOnMessageThread();

// What changed of one thing: a track (a folder or a return too), the master, or the song's own (its tempo, its sections,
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
    std::uint64_t trackID = 0; // the track's, or the master's
    juce::String name;         // as the song shows it: "Bass", "Track 3", "Master"; "Song" for the song's own
    juce::StringArray what;    // "volume", "12 notes", "Limiter", "+ Reverb", "2 clips added"

    bool operator== (const SongChange&) const = default;
};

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

// The changes from one song to another: its tracks in the song's order, then the tracks it doesn't have any more, the
// master, and the song's own. Nothing for a song that is the same.
std::vector<SongChange> findChanges (const juce::ValueTree& songBefore, const juce::ValueTree& songAfter, const PluginValues& = {});

// The parts of findChanges(), for what works out the changes of a few things at a time: one track's or the master's own
// (from its element then to now; invalid then for one added, now for one removed), without its automation; the song's own;
// and the devices whose automation changed (Schema.h: CURVE, by curveDevice), which each track's line names.
SongChange findTrackChange (const juce::ValueTree& before, const juce::ValueTree& after, const juce::ValueTree& songBefore,
                            const juce::ValueTree& songAfter, const PluginValues& = {});
SongChange findSongChange (const juce::ValueTree& songBefore, const juce::ValueTree& songAfter);
std::set<std::uint64_t> findAutomatedDevicesChanged (const juce::ValueTree& songBefore, const juce::ValueTree& songAfter);

// The IDs a track's (or the master's) element holds of what automation names: its devices', its containers', its channel's
// fader and VCA, its sends', its modulators' and its macros'. Not its tracks', which are lines of their own.
std::set<std::uint64_t> getAutomatableIDs (const juce::ValueTree& track);

// Every track's element in a song, folders' tracks after their folder, as the playlist shows them top to bottom, and the
// name it shows (Tracks.h: getTrackName()).
std::vector<juce::ValueTree> getTrackElements (const juce::ValueTree& song);
juce::String getTrackNameIn (const juce::ValueTree& song, const juce::ValueTree& track);

// A commit's message while it has none of its own, as git's are written: what its changes are about, "Add Strings;
// update Bass and Drums".
juce::String summarise (const std::vector<SongChange>&);

//==============================================================================
// The same of two songs' states, without a tree made of either: what the versions' own comparisons and the changes' worker
// (ChangesWorker.h) ask. Each area, list and entry the two share (immer's values keep what an edit didn't touch) is the same
// without a look inside; the rest is compared by what its file would hold, by the same rule as the trees' (the descriptions'
// uncounted properties, each line's words, counts and order), so that each says exactly what findChanges() of the two songs
// written as trees (WholeState.h: writeSongTree()) says. Two values that aren't equal are compared as their file would hold
// them (ElementSink.h: ElementListSink), so that numbers that differ past the digits a file holds (a song against a version
// of it read back) are the same, as they are of the trees (SongText.h: isSameValue()). A song without a master's ID
// (SongState's own, which no song has) has no master to compare: no master's line. Any thread.
std::vector<SongChange> findChanges (const SongState& before, const SongState& after, const PluginValues& = {});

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

// The IDs a track (by its ID) or the master holds in a state of what automation names, as getAutomatableIDs() reads them of
// its element: its channel's fader and VCA, its devices, containers and chains (and those in its containers' chains), its
// containers' macros, its own modulators and macros, a track's sends.
std::set<std::uint64_t> getAutomatableIDs (const SongState&, TrackID);
std::set<std::uint64_t> getMasterAutomatableIDs (const SongState&);

// A track's name as the song shows it ("Bass", "Folder", "Track 3"), of its tracks and the order made of them
// (TracksValue.h: makeTrackOrder()); "Master" for the master.
juce::String getTrackNameIn (const SongTracks&, const TrackOrder&, TrackID);
} // namespace phazite
