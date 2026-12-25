// SPDX-License-Identifier: AGPL-3.0-or-later
// Playing the song, and stopping it (docs/design.md, section 6): the song's playback session does both
// (player/playback/internal/PlaybackSession.h), and without one, nothing plays. What loops is the song's own (Loop.h), as is
// where playback starts (Playhead.h).
#pragma once

#include "model/base/Beats.h"
#include "model/base/Song.h"
#include "model/base/internal/Selection.h"

namespace phazite
{
class CommandRegistry;
class PlaybackHost;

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

// Where the playhead is heard at a moment (milliseconds by devices::Clock (JUCE's getMillisecondCounterHiRes() unless a test holds it)): its session's
// (PlaybackSession::getHeardPlayhead()), or where playback starts without one.
BeatPosition getHeardPlayheadBeat (const Song&, double milliseconds);

// The Low Latency switch (PlaybackHost.h: setLowLatency()).
bool isLowLatencyOn (const PlaybackHost&);
void toggleLowLatency (PlaybackHost&);

//==============================================================================
// The transport's commands: Play and Stop, Play and Pause, the playhead's, and Low Latency.
void addTransportCommands (CommandRegistry&, Selection&, PlaybackHost&);
} // namespace phazite
