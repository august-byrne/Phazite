// SPDX-License-Identifier: AGPL-3.0-or-later
// Recording (docs/design.md, section 17; roadmap steps 1.7 and 3.4). What MIDI keyboards and the computer keyboard play is
// recorded onto the track live MIDI plays (LiveTrack.h), with no track to arm first, and the armed tracks record their
// audio inputs (RecordingModel.h, which Phazite records itself: AudioRecorder.h, and through its own engine, Take.h): from
// where playback starts, after the count-in when it is on (CountIn.h) and the pre-roll when that is, or from where the song
// is if it plays already. With a range looped, recording goes round with it, each time round a take of an audio clip; with
// Punch on (Loop.h), only what is played in the looped range is kept, the take not looping. Record Again drops the take being
// recorded and records it again from where it began, as Logic Pro's Record Repeat does. Overdub, the default, adds the notes
// to the clips already there; with it off, they take those clips' place. Recorded notes can be quantized to sixteenths as
// they go in. However recording stops, the take is one undo step, "Record" (Playback.h's stop functions keep it too).
// Overdub, quantizing and the pre-roll are the app's settings, for every project, which Phazite keeps
// (player/engine/internal/AudioIO.h). The song records through its playback session
// (player/playback/internal/PlaybackSession.h) while Phazite's engine plays it: without one, nothing records.
#pragma once

#include "model/base/Beats.h"
#include "model/base/Song.h"
#include "model/base/internal/Selection.h"

namespace phazite
{
class AudioIO;
class CommandRegistry;
struct RecordFrom;

// Whether recording can start: the engine plays the song, and live MIDI plays one of its tracks, or a track is armed with
// an input.
bool canRecord (const Song&);

// Starts recording, playing from where playback starts (after the count-in and the pre-roll, when they are on), or from where
// the song is if it plays already. Nothing if it can't. With a version open in the song's place, the branch an edit makes is
// made first (model/commands/internal/Undo.h: Trial::makeWayForEdit()), and nothing records where it can't be.
void startRecording (Song&);

// Stops recording and playback, back where playback started, and keeps what was played as one undo step, "Record".
void stopRecording (Song&);

// The Record command: stops a recording, or starts one if it can.
void toggleRecording (Song&);
bool canToggleRecording (const Song&);

// Record Again: the take being recorded is dropped, with its sound files, and leaves no clip and no undo step; and the song
// plays again from where it began, after the count-in and the pre-roll when they are on, recording on every track that would
// record now. Round a looped range the take is every time round so far; after a jump, what was recorded since. Where Play
// starts stays as it is, so Stop goes back there. Nothing unless a take is being recorded (the count-in too) and something
// would record still; where the next can't start (its files can't be made), the song stops, as Stop does.
void recordAgain (Song&);
bool canRecordAgain (const Song&);

bool isOverdubOn (const AudioIO&);
void setOverdubOn (AudioIO&, bool);
void toggleOverdub (AudioIO&);

bool isRecordQuantizeOn (const AudioIO&);
void setRecordQuantizeOn (AudioIO&, bool);
void toggleRecordQuantize (AudioIO&);

// The pre-roll: recording from a stop, or again, plays the song from so many bars before what is kept, or from its start, so
// that whoever plays comes in with it: enough bars to find the groove, where the count-in's one is clicks alone. What comes
// in meanwhile isn't kept, but an input's file holds it, and its clip can be drawn out over it.
inline constexpr int preRollBars = 2;
bool isPreRollOn (const AudioIO&);
void setPreRollOn (AudioIO&, bool);
void togglePreRoll (AudioIO&);

// From where in the song a take is recorded that is to begin at a beat (Take.h: RecordFrom): from right there, without the
// pre-roll. With it, from that many bars before; with Punch on, whose range is what is kept, from as many before the range, or
// from the beat if that is earlier. Round a looped range, from the range's start for a beat at or past its end, as the song
// plays then; and from within the range, all that is played of the first time round is kept, the pre-roll too, as each time
// round is a take of the whole range.
RecordFrom findRecordFrom (const Song&, const AudioIO&, BeatPosition begins);

// Arm Track: the selected tracks that can record audio and have inputs armed, or disarmed if they all were.
bool canArmSelectedTracks (const Selection&);
bool areSelectedTracksArmed (const Selection&);
void toggleArmSelectedTracks (const Selection&);

// The commands, for the selection's song and the app's audio: Record, Record Again, Pre-Roll, Overdub, Quantize Recordings,
// Punch In, Arm Track, and Next and Previous Take.
void addRecordingCommands (CommandRegistry&, Selection&, AudioIO&);
} // namespace phazite
