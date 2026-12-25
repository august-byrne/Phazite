// SPDX-License-Identifier: AGPL-3.0-or-later
// Recording (docs/design.md, section 17; roadmap steps 1.7 and 3.4). What MIDI keyboards and the computer keyboard play is
// recorded onto the track live MIDI plays (LiveTrack.h), with no track to arm first, and the armed tracks record their
// audio inputs (RecordingModel.h, which Phazite records itself: AudioRecorder.h, and through its own engine, Take.h): from
// where playback starts, after the count-in when it is on (CountIn.h), or from where the song is if it plays already.
// With a range looped, recording goes round with it, each time round a take of an audio clip; with Punch on (Loop.h), only what is
// played in the looped range is kept, the take not looping. Overdub, the default, adds the notes to the clips already
// there; with it off, they take those clips' place. Recorded notes can be quantized to sixteenths as they go in. However
// recording stops, the take is one undo step, "Record" (Playback.h's stop functions keep it too). Overdub and quantizing
// are the app's settings, for every project, which Phazite keeps (player/engine/internal/AudioIO.h). The song records
// through its playback session (player/playback/internal/PlaybackSession.h) while Phazite's engine plays it: without one,
// nothing records.
#pragma once

#include "model/base/Song.h"
#include "model/base/internal/Selection.h"

namespace phazite
{
class AudioIO;
class CommandRegistry;

// Whether recording can start: the engine plays the song, and live MIDI plays one of its tracks, or a track is armed with
// an input.
bool canRecord (const Song&);

// Starts recording, playing from where playback starts (after the count-in, when it is on), or from where the song is
// if it plays already. Nothing if it can't. With a version open in the song's place, the branch an edit makes is made first
// (model/commands/internal/Undo.h: Trial::makeWayForEdit()), and nothing records where it can't be.
void startRecording (Song&);

// Stops recording and playback, back where playback started, and keeps what was played as one undo step, "Record".
void stopRecording (Song&);

// The Record command: stops a recording, or starts one if it can.
void toggleRecording (Song&);
bool canToggleRecording (const Song&);

bool isOverdubOn (const AudioIO&);
void setOverdubOn (AudioIO&, bool);
void toggleOverdub (AudioIO&);

bool isRecordQuantizeOn (const AudioIO&);
void setRecordQuantizeOn (AudioIO&, bool);
void toggleRecordQuantize (AudioIO&);

// Arm Track: the selected tracks that can record audio and have inputs armed, or disarmed if they all were.
bool canArmSelectedTracks (const Selection&);
bool areSelectedTracksArmed (const Selection&);
void toggleArmSelectedTracks (const Selection&);

// The commands, for the selection's song and the app's audio: Record, Overdub, Quantize Recordings, Punch In, Arm Track,
// and Next and Previous Take.
void addRecordingCommands (CommandRegistry&, Selection&, AudioIO&);
} // namespace phazite
