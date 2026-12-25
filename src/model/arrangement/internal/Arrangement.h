// SPDX-License-Identifier: AGPL-3.0-or-later
// Edits of the song's time line across every track: inserting, removing, moving and copying a range of
// beats. Sections (Sections.h) and the Insert Time and Remove Time commands use them.
//
// Clips that cross a range's edges are split there, so what lies inside goes with the range, and so are the chord
// lane's chords (model/chords/internal/Chords.h) when a range is moved or copied. Sections are never split: one that an
// edit cuts into gets shorter or longer instead, as a chord does when time is inserted or removed. Automation goes with
// the clips, and so do the time signatures, as the bars they lay out are the music's. Tempo and key changes (the chord
// lane's too) move with inserted and removed time, but stay where they are when a range is moved or copied.
#pragma once

#include "model/base/Beats.h"
#include "model/base/Song.h"

namespace phazite
{
// Inserts empty time: everything at or after a beat moves later. A section the beat falls inside gets longer.
void insertTime (Song&, BeatPosition at, BeatDuration);

// Removes a range from the song: what lies inside is deleted, what comes after moves back, and sections
// that reach into it get shorter.
void removeTime (Song&, BeatRange);

// Moves what lies in a range so that it starts at the destination, and what lies between them the other
// way to make room. The destination is a beat outside the range, in the song as it is before the move: a
// range moved later goes just before what was at the destination.
void moveTime (Song&, BeatRange, BeatPosition destination);

// Copies what lies in a range to the destination (a beat outside the range), after inserting room for it
// there. With asAliases, the copied clips are aliases of the originals: editing one edits them all.
void copyTime (Song&, BeatRange, BeatPosition destination, bool asAliases);

// Completes the bar that a time signature change cuts short (Tempo.h: getTimeMissingBefore()): the time it is missing is
// inserted where the change starts, one undo step, "Complete Bar". Nothing before one that starts where a bar ends.
void completeBarBefore (Song&, BeatPosition change);
} // namespace phazite
