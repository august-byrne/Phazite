// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's tempo changes as the playlist's tempo lane shows and changes them (docs/design.md, section 4), by plain values
// (TempoChange, TempoValues.h): each tempo from a beat on, the first at the song's start, by its place among them, and how
// its line goes on to the next, held and then jumping or ramping, as an automation lane's line goes. And its time signature
// changes, as the rulers and the top bar show and change them. Each function takes the open project's context, and gives
// nothing, or does nothing, while no project is open. Each change is an undo step of its own, as
// model/transport/internal/Tempo.h names them, which a drag's step takes in while one is open.
#pragma once

#include "model/base/Beats.h"
#include "model/base/TempoValues.h"

#include <optional>
#include <vector>

namespace phazite
{
class ProjectContext;

// The song's tempos in order, the first at its start; and whether there are more than one, which shows the lane.
std::vector<TempoChange> getTempoChanges (const ProjectContext&);
bool hasTempoChanges (const ProjectContext&);

// The tempo at a beat as the engine plays it, and at evenly spaced beats over a range, from its start to its end (at least
// two values), to draw the lane's line.
double getTempoAt (const ProjectContext&, BeatPosition);
std::vector<double> getTempoValues (const ProjectContext&, BeatRange, int count);
std::vector<double> getTempoValues (const ProjectContext&, const std::vector<BeatPosition>&); // at each of some beats

// A tempo from a beat, on the line there unless a bpm is given (a tempo already at that beat takes the bpm), its line to
// the next going as the one it was on did: returns its place, or -1 while no project is open. Moving one keeps it between
// those beside it, no nearer than TempoChange::minGap (the first stays at the song's start, and one without that room on its
// beat), and returns its place. A line made a ramp or a step (setTempoCurve()), and a ramp bent as a drag bends it, however
// far that goes, by TempoChange::maxBend at the most. Deleting one never deletes the first; removing the changes leaves the
// first tempo all the way through.
int addTempoChange (ProjectContext&, BeatPosition, std::optional<double> bpm = std::nullopt);
int moveTempoChange (ProjectContext&, int index, BeatPosition, double bpm);
void setTempoCurve (ProjectContext&, int index, float curve);
void bendTempoRamp (ProjectContext&, int index, float bend);
void deleteTempoChange (ProjectContext&, int index);
void removeTempoChanges (ProjectContext&);

// A tempo change's tempo set as it was typed, its beat and its line to the next staying, as "Change Tempo" (within the
// tempo's limits, to a hundredth).
void setTempoChangeBpm (ProjectContext&, int index, double bpm);

//==============================================================================
// The song's time signatures, each from the start of a bar until the next, the first the song's own; whether there are more
// than one, which shows them in the rulers; and the one where a beat is (4/4 while no project is open).
std::vector<TimeSignatureChange> getTimeSignatureChanges (const ProjectContext&);
bool hasTimeSignatureChanges (const ProjectContext&);
TimeSignature getTimeSignatureAt (const ProjectContext&, BeatPosition);

// The one where a beat is made another, up to the next change; and one from the start of the bar a beat is in, which one that
// starts there already becomes. One that changes nothing is none, and an edit that leaves one so takes it out.
void setTimeSignatureAt (ProjectContext&, BeatPosition, TimeSignature);
void addTimeSignatureChange (ProjectContext&, BeatPosition, TimeSignature);

// The change that starts at a beat (never the first): where it would go, moved to the bar line nearest another beat (nothing
// where none starts there); moved there, in the place of one that is there; and gone. Those after it stay on their beats,
// with the music.
std::optional<BeatPosition> getTimeSignatureMove (const ProjectContext&, BeatPosition from, BeatPosition to);
void moveTimeSignatureChange (ProjectContext&, BeatPosition from, BeatPosition to);
void deleteTimeSignatureChange (ProjectContext&, BeatPosition);

// How much of its bar is missing before the change that starts at a beat, where what is before it changed after it was put
// there; and that time inserted, everything from the change on moving later, "Complete Bar".
BeatDuration getTimeMissingBefore (const ProjectContext&, BeatPosition change);
void completeBarBefore (ProjectContext&, BeatPosition change);
} // namespace phazite
