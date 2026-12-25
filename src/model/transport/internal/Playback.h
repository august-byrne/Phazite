// SPDX-License-Identifier: AGPL-3.0-or-later
// Where playback loops (docs/design.md, section 6). As in FL Studio's song mode, the loop is the whole song
// unless something else is looped on purpose: from the song's start to the end of the bar its last clip ends
// in, so the loop grows as clips go later. A time range selected in the playlist, or a section, can be looped
// instead. The song keeps the loop, in beats, and where playback starts (Schema.h: loop, playStart), without undo steps,
// so that both stay on their beats as the tempo changes. The transport is the song's playback session's
// (model/playback/internal/PlaybackSession.h): without one, nothing plays.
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
class PlaybackHost;
struct Section;

// Where the song ends: at the end of the bar its last clip ends in, as a song in FL Studio ends with the last bar that
// has something in it, or at its start if it has no clips. Every clip on the song's tracks counts, muted or not, in
// folders too; sections don't, since an outline can run longer than what is in it so far. Go to End goes here, and the
// song's loop ends here.
BeatPosition getSongEnd (const Song&);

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

//==============================================================================
// Where playback starts: where the playhead was last put (a click in a ruler, Home or End), or the song's start when a
// project opens. Stopping goes back there, as in FL Studio and Ableton Live, so that a part can be heard again and
// again while it is tweaked; pausing leaves the playhead where it is. The song keeps it in beats.
BeatPosition getPlayStartBeat (const Song&);

// Where playback starts from now on, and Stop goes back to, the playhead staying where it is while the song plays (stopped, it
// shows there): what movePlayhead() sets, and Escape puts back after a drag of the playhead.
void setPlayStart (Song&, BeatPosition);

// Puts the playhead somewhere, as a click in a ruler does: playback starts there from now on (and goes on from there,
// if it is playing). While it records, recording goes on from there too, as Ableton Live's does: what was recorded up to
// the jump is kept as Stop keeps it (its own Record step), and another take starts there.
void movePlayhead (Song&, BeatPosition);

// Playback starts at the loop's start from now on: as a loop is made by hand (drawn on a ruler, a selection or a section
// looped), so that Play plays it at once rather than the song up to it. Not while the song plays, which goes on, and back to
// where it was started as it stops; nor while Record punches into the loop (Recording.h), which is heard from before it; nor
// for the song's own loop, or none. Returns whether it put the playhead there.
bool startAtLoop (Song&);

// Home: puts the playhead at the song's start, as a click in a ruler would (movePlayhead()): playback starts there.
void goToStart (Song&);

// End: moves the playhead to the song's end (getSongEnd()), as a click in a ruler would: playback starts there.
void goToEnd (Song&);

// Page Down and Page Up: from section to section (Sections.h), as a click in a ruler at each one's start would go. To the start of
// the next one after the playhead, and nowhere from the last. Back to the start of the one the playhead is in, or from there to the
// one's before it, and before the first, to the song's start; while the song plays, a start less than a second ago counts as there,
// so that a key pressed twice goes back two. A held key goes once, as each jump while recording starts another take. Whether the
// song has sections to go to.
void goToNextSection (Song&);
void goToPreviousSection (Song&);
bool hasSectionsToGoTo (const Song&);

// Space: plays from where playback starts, or stops and goes back there. A recording that these stop is kept as one
// undo step, "Record" (Recording.h).
void playOrStop (Song&);

// Plays from where the playhead is, or stops it where it is, as Shift+Space does in Ableton Live.
void playOrPause (Song&);

// Stops playback and puts the playhead back where playback starts. What rings on after the stop (a reverb's tail, a
// delay's echoes) rings on as it was: every automated control stays where the song stopped, and moves to the playhead
// when the song plays again or the playhead is put elsewhere (PlaybackSession::returnTo()).
void stopAndReturn (Song&);

// Stops playback where it is; a recording it stops is kept as one undo step, "Record" (Recording.h).
void stopPlaying (Song&);

// Whether the song plays, and where its playhead is, in its beats: its session's, or where playback starts without one.
bool isSongPlaying (const Song&);
BeatPosition getPlayheadBeat (const Song&);

// Where the playhead is heard at a moment (milliseconds by devices::Clock (JUCE's getMillisecondCounterHiRes() unless a test holds it)): its session's
// (PlaybackSession::getHeardPlayhead()), or where playback starts without one.
BeatPosition getHeardPlayheadBeat (const Song&, double milliseconds);

// The Low Latency switch (PlaybackHost.h: setLowLatency()).
bool isLowLatencyOn (const PlaybackHost&);
void toggleLowLatency (PlaybackHost&);

//==============================================================================
// The transport's commands: Play and Stop, Play and Pause, the playhead's, and Low Latency.
void addTransportCommands (CommandRegistry&, Selection&, PlaybackHost&);

// The loop's commands: on or off, around the selection, the selected sections or the song.
void addLoopCommands (CommandRegistry&, Selection&, RangeSelection&);
} // namespace phazite
