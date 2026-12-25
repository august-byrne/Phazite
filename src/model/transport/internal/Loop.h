// SPDX-License-Identifier: AGPL-3.0-or-later
// Where playback loops, and punch (docs/design.md, sections 6 and 17). As in FL Studio's song mode, the loop is the whole
// song unless something else is looped on purpose: from the song's start to the end of the bar its last clip ends in
// (Playhead.h: getSongEnd()), so the loop grows as clips go later. A time range selected in the playlist, or a section, can
// be looped instead. The song keeps the loop, in beats, and punch's switch (Schema.h: loop, punch), without undo steps, so
// that the loop stays on its beats as the tempo changes.
#pragma once

#include "model/arrangement/internal/Selection.h"
#include "model/base/Beats.h"
#include "model/base/Song.h"
#include "model/base/internal/Selection.h"

#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
class CommandRegistry;
struct Section;

// The song as a loop: from its start to its end (getSongEnd()), and at least a bar long, so that a song without clips
// loops its first bar.
BeatRange getSongLoopBeats (const Song&);

// Whether the loop is the song's, and follows it, rather than a range looped on purpose. Kept in the project.
bool doesLoopFollowSong (const Song&);

// Loops the song, or a range of it (an empty range changes nothing). Both turn looping on.
void loopSong (Song&);
void loopBeats (Song&, BeatRange);

// The loop as a time line's ruler shows and changes it, in song beats: where it is while playback loops (nothing while
// it doesn't), and a range to loop, which turns looping on (an empty range changes nothing).
std::optional<std::pair<double, double>> getLoopBeatRange (const Song&);
void loopBeatRange (Song&, double startBeat, double endBeat);

// What the loop goes around: the song's loop range while the loop follows the song, or else the range looped on purpose,
// in song beats; and the same while looping is on, nothing while it is off (what plays looped).
BeatRange getLoopBeats (const Song&);
std::optional<BeatRange> getLoop (const Song&);

// The range looped on purpose last, while looping is off: what turning it on loops again, which a ruler shows meanwhile. None
// while looping is on, nor where the loop is the song's.
std::optional<BeatRange> getLoopSetAside (const Song&);

// What the loop commands do. Looping is on or off; turning it on puts the loop around the song again if it follows
// the song. The song is looping when looping is on and the loop follows it.
bool isLoopOn (const Song&);
void toggleLoop (Song&);
bool isLoopingSong (const Song&);

// Loops the time range selected in the playlist, or the song when none is. A range is played from its start (startAtLoop()).
void loopSelection (Song&, const RangeSelection&);

// Loops around the sections, from the earliest start to the latest end, played from there. Nothing without sections.
void loopSections (Song&, const std::vector<Section>&);

// Playback starts at the loop's start from now on: as a loop is made by hand (drawn on a ruler, a selection or a section
// looped) or by a script, so that Play plays it at once rather than the song up to it. Not while the song plays, which goes
// on, and back to where it was started as it stops; nor while Record punches into the loop (Recording.h), which is heard
// from before it; nor for the song's own loop, or none. Returns whether it put the playhead there.
bool startAtLoop (Song&);

// The loop's commands: on or off, around the selection, the selected sections or the song.
void addLoopCommands (CommandRegistry&, Selection&, RangeSelection&);

// Punch (TransportModel.h): the project's switch, kept with it like the loop's, not an undo step; it punches only while a
// range is looped on purpose (canPunch()), and shows as on only then.
bool isPunchOn (const Song&);
bool canPunch (const Song&);
void setPunchOn (Song&, bool);
bool isPunching (const Song&); // on, and a range looped
void togglePunch (Song&);
} // namespace phazite
