// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's tempo and time signature (docs/design.md, section 4; roadmap step 1.7), which the top bar shows and
// changes, and their changes along the song: the tempo's, which the playlist's tempo lane shows and changes, each tempo from
// a beat on, held until the next or ramping to it, straight or bent (TempoChange, TempoValues.h); and the time signature's,
// which the rulers show, each from the start of a bar until the next (TimeSignatureChange; roadmap step S7.8). Clips stay on
// their beats when either changes, as the playlist's time line is in beats:
// those that follow the tempo stretch with it, along its changes too, the others keep their speed (TempoStretch,
// TempoValues.h). The song holds them in its tempo map, a value (getTempoMapValue()), which Phazite's engine
// plays (getTempoMap()).
#pragma once

#include "engine/core/TempoMap.h"
#include "model/base/Beats.h"
#include "model/base/Song.h"
#include "model/base/TempoValues.h"
#include "model/base/internal/Selection.h"
#include "model/base/internal/TempoMapValue.h"

#include <optional>
#include <vector>

namespace phazite
{
class CommandRegistry;
class SongTempoMap; // model/transport/SongTempoMap.h

//==============================================================================
// The song's tempo map as a value (model/base/internal/TempoMapValue.h), what the readers below read it from: each kind by
// beat, at least one of each. The song holds it in an area of its values (SongValues.h), which this refers to, valid until
// its next change; the edits below compute the next value from it and set it once (SongValues::setTempoMap()).
const TempoMapValue& getTempoMapValue (const Song&);

// The song's tempo map (TempoValues.h), and its bars.
std::vector<TempoChange> getTempoChanges (const Song&);
std::vector<TimeSignatureChange> getTimeSignatureChanges (const Song&);
Bars getBars (const Song&);
Bars getBars (const TempoMapValue&);

// The song's tempo map as a value a view keeps (model/transport/SongTempoMap.h), sharing the song's value of it.
SongTempoMap getSongTempoMap (const Song&);

// The song's tempo map as Phazite's engine plays it (engine/core/TempoMap.h), at a sample rate: at one sample a second, its
// beats in seconds, which audio clips, fades, recordings and renders count in. The song keeps the map made of its value for
// the last two sample rates asked, so that it is made once for each change of the tempo map (SongValues.h: PlayedTempoMap),
// and the readers below read it there; this returns a copy. And the same of a tempo map's value (a version's:
// model/versions/).
engine::TempoMap getTempoMap (const Song&, double sampleRate = 1.0);
engine::TempoMap getTempoMap (const TempoMapValue&, double sampleRate);

// Where a beat is in seconds from the song's start, and the other way round; and its tempo at a beat, in beats per minute.
double toSeconds (const Song&, BeatPosition);
BeatPosition toBeats (const Song&, double seconds);
double getTempoAt (const Song&, BeatPosition);

// The time edits (model/arrangement/internal/Arrangement.h): the tempos and time signatures after a beat move later by a
// length; and those in a range go, the ones after it moving earlier by its length. The first, at the song's start, stays.
void insertTempoMapTime (Song&, BeatPosition, BeatDuration);
void removeTempoMapTime (Song&, BeatRange);

// The song's time signatures as they would be with a range moved to a destination outside it, or copied there after room is
// made for it (Arrangement.h: moveTime(), copyTime()): each stretch of the song keeps the bars its music was written in, and
// so does what comes after them, if anything does (goesOn). What setTimeSignatureChanges() then gives the song, nothing for a
// song of one time signature. Tempos stay where they are.
std::vector<TimeSignatureChange> getTimeSignaturesMoved (const Song&, BeatRange, BeatPosition destination, bool goesOn);
std::vector<TimeSignatureChange> getTimeSignaturesCopied (const Song&, BeatRange, BeatPosition destination, bool goesOn);

//==============================================================================
// The song's tempo: the first in its tempo map.
double getTempo (const Song&);

// Changes the tempo, as one undo step, "Change Tempo" (a drag's changes join the drag's step). It stays within the
// limits (TempoValues.h), to a hundredth of a beat per minute.
void setTempo (Song&, double bpm);

// Changes the tempo where a beat is, as the top bar's field does where the playhead is: the tempo change in effect there
// (the last at or before it), as one undo step, "Change Tempo". With one tempo, that is setTempo().
void setTempoAt (Song&, BeatPosition, double bpm);

//==============================================================================
// The tempo's changes along the song, as the tempo lane changes them (model/transport/TempoModel.h): each by its place in
// getTempoChanges(), from 0, the first at the song's start. Each is a change of its own, one undo step named for it, which
// a drag's step takes in while one is open. Tempos stay within the limits, to a hundredth.

// Whether the song has more than one tempo, which shows the tempo lane.
bool hasTempoChanges (const Song&);

// A tempo from a beat, "Add Tempo Change": on the tempo's line there, so that nothing changes until it moves, unless a bpm
// is given; its line to the next goes as the one it was on did (a step, unless it was on a ramp). A tempo already at that
// beat takes the bpm instead. Returns its place.
int addTempoChange (Song&, BeatPosition, std::optional<double> bpm = std::nullopt);

// Adds a tempo change where the playhead is, at the tempo there, as Add Tempo Change does.
void addTempoChangeAtPlayhead (Song&);

// Moves a tempo to a beat and a bpm, "Move Tempo Change": between those beside it, no nearer to either than
// TempoChange::minGap, and the first stays at the song's start. Where those beside it leave no room for that (a file can bring
// tempos so close), it stays on its beat and only its bpm changes. Its place among them stays: returned, or -1 for none.
int moveTempoChange (Song&, int index, BeatPosition, double bpm);

// Sets how a tempo's line to the next goes, "Change Tempo Ramp" (TempoChange::curve): a step at 1 or -1, as for anything past
// them, and between them a ramp, bent by TempoChange::maxBend at the most. bendTempoRamp() is what a drag of a ramp gives,
// however far it goes: a ramp still, never a step.
void setTempoCurve (Song&, int index, float curve);
void bendTempoRamp (Song&, int index, float bend);

// Deletes a tempo, "Delete Tempo Change" (never the first); and every tempo but the first, "Delete All Tempo Changes", which
// leaves the song at its first tempo throughout.
void deleteTempoChange (Song&, int index);
void removeTempoChanges (Song&);

// Puts tempos into the song from a beat on, as a file brings them (a MIDI file's, a DAWproject's), each with its line to the
// next: one at the song's start is its first tempo, and before the first of them the song's tempo goes on. Each is a change
// of its own, which the caller's undo step takes in while one is open.
void takeTempoChanges (Song&, const std::vector<TempoChange>&, BeatPosition from);

// What a change of the tempo stretches.
TempoStretch getTempoStretch (const Song&);

// The Samples Follow Tempo command's switch: on while every sample in the song follows the tempo (and there is one).
// Toggled, every sample follows it, or none does if all did (model/arrangement/internal/AudioClips.h).
bool doAllSamplesFollowTempo (const Song&);
void toggleSamplesFollowTempo (Song&);

// The Patterns Follow Tempo command's switch, the song's (schema::patternsKeepTheirSpeed): on, a tempo change leaves
// MIDI clips' notes on their beats, so they play faster or slower; off, it moves the notes to keep their times.
bool doPatternsFollowTempo (const Song&);
void togglePatternsFollowTempo (Song&);

// Registers the commands that say what a tempo change stretches.
void addTempoCommands (CommandRegistry&, Selection&);

//==============================================================================
// The song's time signature: the first in its tempo map; and changed, as setTimeSignatureAt() the song's start changes it.
TimeSignature getTimeSignature (const Song&);
void setTimeSignature (Song&, TimeSignature);

// The time signature's changes along the song, by the beat each starts at (getTimeSignatureChanges(), the first the song's
// own). One always starts a bar. Added or moved, it goes to the start of a bar; when what is before it changes (an earlier
// one, or time inserted or removed), it stays on its beat with the music, and the bar before it ends there, short. One that
// changes nothing, the time signature already there from the start of a bar, is none: it isn't added, and an edit that leaves
// one so takes it out. Each edit is a change of its own, one undo step named for it. A time signature that isn't valid
// (isValid()), and a beat where none starts, change nothing.

// Whether the song has more than one, which the rulers then show; and the one where a beat is.
bool hasTimeSignatureChanges (const Song&);
TimeSignature getTimeSignatureAt (const Song&, BeatPosition);

// The one where a beat is made another, "Change Time Signature", up to the next change.
void setTimeSignatureAt (Song&, BeatPosition, TimeSignature);

// One from the start of the bar a beat is in, "Add Time Signature Change"; one that starts there already is made it.
void addTimeSignatureChange (Song&, BeatPosition, TimeSignature);

// One (never the first) moved to the start of the bar nearest a beat, "Move Time Signature Change", in the place of one that
// starts there; and where that is, among the bars as they are without it, never the song's start. None for no such change.
std::optional<BeatPosition> getTimeSignatureMove (const Song&, BeatPosition from, BeatPosition to);
void moveTimeSignatureChange (Song&, BeatPosition from, BeatPosition to);

// One gone, "Delete Time Signature Change" (never the first); and every one but the first, "Delete All Time Signature Changes".
void deleteTimeSignatureChange (Song&, BeatPosition);
void removeTimeSignatureChanges (Song&);

// How much of a bar is missing before a change that cuts it short; nothing before one that starts where a bar ends.
// completeBarBefore() inserts it (model/arrangement/internal/Arrangement.h).
BeatDuration getTimeMissingBefore (const Song&, BeatPosition change);

// Puts time signatures into the song from a beat on, as a file brings them (a MIDI file's, a DAWproject's), as one change,
// "Change Time Signatures": each starts a bar where the file has it, the bar before it ending there, but for one a hair from a
// bar line, as another program's rounding writes one, which goes onto it; two closer than the shortest bar are one, the later
// given. Before the first of them the song's go on, and those after it make way. At most maxTimeSignaturesTaken in all, so that
// a file can't bring more than a song has use for: returns how many were left out past those.
inline constexpr int maxTimeSignaturesTaken = 1000;
int takeTimeSignatureChanges (Song&, std::vector<TimeSignatureChange>, BeatPosition from);

// Gives the song these time signatures along it, each from its beat (in any order: they are put in order by beat), as a
// change of its own, one undo step, "Change Time Signatures", as they are given: what the edits above and tests of what plays
// give it. Nothing changes for none, for one that isn't valid (isValid()) or starts before the song, for a list whose first doesn't
// start at the song's start, or for the time signatures the song holds already. Two given at one beat are both kept, in the
// order given.
void setTimeSignatureChanges (Song&, const std::vector<TimeSignatureChange>&);
} // namespace phazite
