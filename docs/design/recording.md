# Recording and Capture

*Design section 17.*

Recording puts what is played into the song: the notes played on MIDI keyboards and the computer keyboard, and the
sound that comes into the audio device's inputs. Capture makes a clip of the notes that were just played, without
Record having been pressed.

## Status

| Feature | State | Note |
| --- | --- | --- |
| Live MIDI plays one track, without arming it by hand | Built | |
| MIDI recording, with Overdub and Quantize Recordings | Built | |
| Notes, controllers and program changes recorded on the MIDI channel they were played on | Built | |
| Capture: the last 30 seconds of MIDI as a clip | Built | |
| An arm switch on every track that records | Built | |
| Audio recording from an input, one channel or a pair | Built | Not yet tried by a person with an ASIO® interface |
| Hearing the input: while armed, always or never | Built | |
| Record an Input on a New Track | Built | |
| Count-in | Built | |
| Pre-roll: recording plays the song from two bars before | Built | |
| Record Again: the take being recorded dropped, and recorded again from where it began | Built | |
| A meter of how loud an armed track's input comes in, with a light that stays on once it clipped | Built | |
| Metronome on the time signature's beats | Built | |
| A click grouped into dotted quarters for compound meters | Planned | No roadmap step |
| Punch In over the looped range | Built | |
| Takes round a looped range, with Next Take and Previous Take | Built | |
| Moving the playhead while recording | Built | |
| A clip that grows on each track as it records | Built | |
| Recordings placed where they were played, to the sample | Built | Recording correction for a driver that reports its delays wrongly |
| Recordings follow the song's tempo | Built | |
| A drive that stalls leaves silence, and the take stays in time | Built | |
| A take cut off by a crash or a power cut comes back as its project opens again | Built | |
| Hearing the input only inside the punch range | Planned | No roadmap step |
| Several MIDI tracks armed at once | Planned | Roadmap step S7.6, with a MIDI input for each track |
| Resampling: an audio track records what another track, a bus or the master plays | Planned | Roadmap step S5.17 |
| A track that plays another track's notes | Planned | Roadmap step S7.6, with a MIDI input for each track |
| Take lanes and comping | Planned | After v1, item 4 |
| Audio Capture | Planned | After v1; no roadmap step |
| A setting for what monitoring's latency does to where a take lands | Declined | 2026-12-04: the Recording correction places a take |

## What records

Every track that records has an arm switch, beside its mute and solo switch in its playlist header and in its mixer
strip. It is one switch shown in both places: always while it is on, and while it is off only on the track in use there,
the selected one or the one under the pointer or with the keyboard's focus. Folders have none, nor has a track that only
takes in others (a reverb's, a drum pad's own) until an input is chosen for it. Off, it is the record sign, a ring with a
dot inside; armed, a red dot.

- **A track with an instrument records MIDI.** Live MIDI, from every MIDI keyboard and the computer keyboard, plays
  one track: the selected track with an instrument, or the first track with one. That track's arm switch is lit
  without a click. A click on another instrument track's switch sends live MIDI there, armed. A click on the lit one
  stops that track recording MIDI; it still plays, and records again when it is clicked or when live MIDI moves to
  another track. A MIDI keyboard unplugged or switched off ends the notes it held there, and lets its sustain pedal go
  (each note's end recorded where it went); what the other keyboards and the computer keyboard hold plays on: a note
  that another holds too sounds until that one lets go of it, and a pedal another keyboard still holds down stays down.
- **A track without an instrument or notes records an audio input** (audio and notes don't share a track). A click
  arms or disarms that track alone. On a track with no input yet, the click opens the input list instead, and choosing
  an input arms the track. A right-click offers the inputs, when the input is heard, and **Arm Only This Track**.
  **Arm Track** (`track.arm`) arms the selected tracks. A track armed and then given notes or an instrument stays
  armed, its switch lit and its strip saying "Armed: In 1", until a click or Arm Track disarms it (which arms no track
  that can't record audio); its take goes on a new track right below it (Record, below).
- Arming is not saved and is not an undo step. A project opens with nothing armed, so that a microphone that is
  heard can't feed back as it opens.

What a track records shows under its name: "In 1", "In 1+2" or "MIDI". While Record records onto it, the text turns to
the danger colour and reads "Rec In 1". The mixer strip says "Armed: In 1" or "Armed: MIDI" where it says what feeds
the channel.

**The input's meter** lies beside its name for as long as the track is armed: how loud the input comes in, on two bars
(a pair's left and right, or a single input on both), whether it is heard or not and whatever the track's devices,
fader and switches do to it. It is what a recording holds, so the level is set by it before Record, where the sound
comes in. Once the input reaches 0 dB, where a converter clips, a red light comes on at the meter's end and stays on,
so that a take that clipped is seen after it. A click on the meter puts it out, and so does the song starting to play.
A header too narrow for the meter and the volume shows the meter: nothing mends afterwards what came in too loud, and
the volume is in the mixer too. A track folded to a thin row shows neither.

## Inputs and hearing them

- **The input list** has each of the audio device's input channels alone ("In 1"), then each pair ("In 1+2"), the
  one chosen last on any track first, and **No input**. New tracks start with no input.
- The inputs are those of the audio device chosen in the audio settings. Phazite opens an input's channels while a
  track needs them and closes them again after, leaving open those the audio settings opened.
- A track's input is saved with the project. Changing it is one undo step, "Change Input".
- **Hearing the input** (monitoring) has three settings: **While armed** (the default), **Always**, and **Never**,
  for an audio interface that plays its input to its player itself. The setting is saved, and changing it is one
  undo step. The input is heard through the track's devices and fader.

## Record

- **Record** (`transport.record`, R) records what is played on MIDI onto the track live MIDI plays, and the inputs
  of the armed tracks, all as one undo step, "Record".
- A track given notes or an instrument while it records audio (a pasted clip, a click of the pencil) can no longer hold
  audio, as audio and notes don't share a track: its notes stay, and its take goes on a new track right below it, named
  `<name> (audio)`, in the colour it shows, playing where it plays, in the same step, every clip of the take (a loop's,
  a punch's) together, and the takes after a jump in the same recording on that track too.
- It starts from where playback starts, after the count-in and the pre-roll when those are on, or from where the song
  is if it plays already.
- Its tooltip names what it records onto: "Record onto Lead (MIDI) and Vocals (In 1)".
- **With nothing to record onto, Record is not greyed out.** A click opens its menu, headed "Nothing records yet".
  **Record an Input on a New Track** lists the inputs; choosing one adds a track called "Audio" ("Audio 2", and so
  on) after the selected track, with that input, armed and selected, as one undo step, "Add Audio Track".
- The song's own loop does not loop a recording, which runs on past the song's end. A range looped on purpose does.
- The menu beside its button has **Record Again** ([below](#record-again)) and Record's options: **Count-In**
  (`transport.countIn`), **Pre-Roll** (`transport.preRoll`), **Punch In** (`transport.punch`), **Overdub**
  (`transport.overdub`), **Quantize Recordings** (`transport.quantizeRecordings`) and Record an Input on a New Track.
  Count-In, Pre-Roll, Overdub and Quantize Recordings are the app's settings, for every project. Punch In is in the
  rulers' right-click menu too, beside the loop, which it records into.

### MIDI

- **Overdub**, on by default, adds the notes played to the clip already there: the first of the track's MIDI clips
  that they overlap, or else a new clip over what was recorded. With Overdub off, the notes take the place of the
  clips there.
- **Quantize Recordings** moves recorded notes to sixteenths as they go in. It is off by default.
- A note played live is placed where it was heard: earlier by the output's delay and the song's delay compensation.
- **A note played a moment early,** up to a tenth of a second before the take's start (a downbeat played just before
  the count-in or the pre-roll ends), starts on the take's first beat, as Ableton Live, Logic Pro and Cubase keep it.
- **Controllers:** the sustain pedal, the mod wheel, every other controller, the pitch bend and the keys' pressure (the
  channel's, and each note's: polyphonic aftertouch) played from a MIDI keyboard go into the take's clips beside its
  notes, where they were heard, as a MIDI file's import keeps them, and play back to the track's instrument, Phazite's
  own (which take them without using them yet) or a plug-in. The piano roll's controller lane shows them, draws and
  deletes them ([piano-roll.md](piano-roll.md#controller-lanes)). Only what is played during the take (notes, or
  controllers moved) makes a clip, as Ableton Live records controllers alone; a pedal held from before, with nothing played, leaves the track's clips as they were. Only notes take the
  place of the clips there without Overdub: controllers moved without notes go into the clips there, and make a clip of
  their own only where the track has none across the take. The pedal held down, the bend away from its middle and the
  channel's pressure held as the take starts are written at its start (as they were when it started, however long the
  take), and a pedal still down, a bend still away from the middle or the channel's pressure still held at its end is
  let go of just before the end of a clip the take made, so that the next clip's notes aren't held; in a clip that was
  there and goes on, the take's end gets the value that clip had there, so that what follows plays as it did. A note's
  pressure goes with its note. Nothing is let go of between the parts of one performance: the part before a looped
  range and the range's, and a take and the next after a jump that lands where it ended (the next takes back what the
  one before let go of at its end, in its own undo step). A value that repeats the one before it is left out, and each
  controller (a note's pressure by its note) keeps at most one value a millisecond, the latest at the time of the first:
  not to be heard, as a MIDI cable carries a message a millisecond at most for all of them together, and a bound on a long
  take of a keyboard that sends its keys' pressure all the time (ten keys held for five minutes keep 3 million values at
  most). Capture thins them the same way. A controller recorded into a clip that was there takes the place of
  its earlier values there from its first move in the take to its last. Capture keeps them too. A controller linked to a
  parameter (MIDI learn, [automation-and-modulation.md](automation-and-modulation.md)) turns that parameter alone: no
  take or Capture keeps it. The computer keyboard plays notes alone. A take after a jump keeps no notes from before its
  start: the take before kept them, whose clips, as Stop's, wait for a drag under way to end, a Record step of their own
  that the drag's Escape doesn't take back.
- **MIDI channels:** a note and a controller are recorded on the MIDI channel they were played on (the computer
  keyboard plays on channel 1), and everything above holds for each channel on its own: a note's end is its start's on
  its channel and pitch; the pedal, the bend and the channel's pressure held as the take starts or let go of at its
  end are each channel's, on that channel; a controller is thinned, and with Overdub takes the place of its earlier
  values, on its channel alone. A program change played during a take is recorded as a value of its own on its channel,
  thinned as the others, and never let go of.

### Audio

- **Files:** each input is written as a WAV file, 24 bits at the device's rate, into the project's `Audio` folder
  (the untitled project's, before its first save), named "*track* Take *n*.wav".
- **In time:** Phazite's engine knows the song's sample its take started on. What came in is moved earlier by the
  delays the device's driver reports for its input and output, and by the song's delay compensation. The audio
  settings' **Recording correction**, in milliseconds, 0 by default, moves it further, for a driver that reports its
  delays wrongly.
- **Following the tempo:** a recording comes in following the song's tempo, from the tempo it was played at, so that
  it keeps to its beats when the tempo changes later. One recorded where the tempo changes keeps its own speed.
  Nothing is rendered until the tempo changes.

## Pre-roll

With **Pre-Roll** on, recording from a stop plays the song from two bars before where playback starts, so that whoever
plays comes in with the music. What comes in is kept from where playback starts.

- The bars are the time signature's there. Within two bars of the song's start, it plays from the start.
- With Count-In on too, the bar of clicks comes first, then the pre-roll.
- Stopped before the pre-roll is over, recording leaves nothing: no clip, no file and no undo step. After a crash in
  it nothing comes back either.
- Notes played in it are left out, but for one a moment early. The pedal held down, the bend and the channel's
  pressure held as it ends are written at the take's start, as those held when Record was pressed are.
- An input's file holds the pre-roll too: the clip's left edge can be drawn out over a breath or a pick-up before the
  beat.
- With Punch In on, the song plays from two bars before the range, or from where playback starts if that is earlier.
  The range is what is kept, as ever.
- Recording from within a looped range, all that is played in the range the first time round is kept, the pre-roll's
  bars too, as each time round is a take of the whole range.
- The song that plays already is recorded at once, and so is the take after a jump: there is no pre-roll then, as
  there is no count-in.
- Automation is written from where the song plays, as ever: on a track in Write mode the pre-roll's bars are written
  over too, a step of its own to undo.

## Record Again

**Record Again** (`transport.recordAgain`, Alt+R in each keymap, and in the menu beside Record) drops the take being
recorded and records it again from where it began, as Logic Pro's Record Repeat does. The song goes back there and
plays, after the count-in and the pre-roll when those are on.

- Nothing of the dropped take stays: no clip, no undo step, no sound file, and nothing that would bring it back after
  a crash. So nothing brings it back at all.
- **Where a take began** is where playback started for one recorded from a stop, where Record was pressed for one
  begun while the song played, and where the playhead landed for one after a jump. The takes before a jump are clips
  already and stay.
- Round a looped range the take is every time round so far. In the count-in or the pre-roll, the key begins them
  again.
- It records on the tracks armed by then: another one can be armed meanwhile. With nothing left to record onto, the
  key does nothing, and the take goes on.
- Where playback starts isn't moved, so Stop goes back there as ever. Automation written by hand meanwhile stays, as
  after Stop.
- What sounds fades out over 3 ms before the song starts again, as at a jump, and the new take begins on the very
  sample the song starts from. What is played before the key is the dropped take's; a pedal held down through it is
  held at the new one's start.
- It works while a plug-in's window has the keyboard too: Alt and a letter are typed into no field.

## While it records

A clip grows on each track that records, in the track's colour with its edge in the danger colour, tagged
"Recording" ("Recording take 2" round a loop).

- It runs from where recording started to the playhead's line, and shows once the pre-roll is over. Round a loop it
  starts where this time round began; punched in, at the punch's start.
- Round a range that recording started before, once it has gone round, what was played before the range shows
  beside it, whole, as the clip it will be.
- An input's waveform is drawn as it comes in.
- Notes show as they are played, a held note growing, from the first note played. Round a loop they fold in as they
  will be kept.
- When recording stops, the take's clips take its place.

## Punch In

With **Punch In** on, Record keeps only what is played in the looped range, in place of what was there.

- The take does not loop: it plays straight through, and the loop's switch stays on.
- The punched clip's edges cross-fade with what was there over 10 ms.
- While the loop follows the whole song there is nothing to punch into, and Punch In is off.
- While it is on, the loop shows red in the rulers, and one drawn anew leaves where Play starts alone, so that the bars
  before it are heard first.
- The switch is saved with the project, as the loop is, and is not an unsaved change.

## Takes

Recording round a range looped on purpose, of any length, makes one clip over the range with a take for each time
round.

- **The last whole take plays.** A take cut short by Stop is kept, but the last whole one plays; if there is no
  whole one, the last one plays.
- **Started before the range:** what was played before the range becomes a clip of its own, where it was played. The
  first time round from the range's start is the range clip's first take.
- **Started within the range:** the first, partial time round is a take too. Its file starts with silence from the
  range's start, so that every take lies where the range does, each as long as it.
- **Stopped before the playhead first reaches the range's end:** the take is one clip of what was played, where it
  was played.
- **Notes** go the same way: those played before the range go into a clip of their own, and those of the times round
  fold into the range's clip.
- The clip's tag shows "Take 2/3". Its menu lists the takes; choosing one is one undo step, "Choose Take".
  **Next Take** (`clip.nextTake`) and **Previous Take** (`clip.previousTake`) step through them; the Phazite keymap
  gives them no key.
- One rule says which time round a moment of a take is on, for its audio, its notes and what shows while it records
  (`TakeLoop` in `src/player/transport/internal/AudioRecorder.h`).

## Moving the playhead while recording

Recording goes on after a jump. What was recorded so far is kept as a take, as Stop would keep it, in a "Record" undo
step of its own, and recording goes on from the new place as another take
(`PlaybackSession::locateWhileRecording()`). The new take records the inputs of the tracks the first one recorded; a
track armed since then is not recorded until recording has stopped and started again.

The new take is made whole, its files open, and handed to the engine before the jump is asked for; it waits for that
jump and starts where the playhead lands, to the sample, however soon the audio thread takes the jump and however long
finishing the first take takes: the engine's take hands what it records on to the next one once the jump is taken
(`src/engine/core/Recording.h`). A new take that can't make an input's file says so.

Where the jump lands among audio clips at another rate not ready there, the playhead is held there, silent, for up to
20 ms in whole blocks while they make their resampling ready ([engine.md](engine.md)). What comes into the inputs
meanwhile goes into neither take: the take before ended at the jump, and the take after starts at the landing, where
the song plays on from, so it stays in time with what is heard. Monitoring is silent for the hold too.

A press in the ruler moves the playhead once. A drag in the ruler takes it no further than its press while a take
records, because every move would end one take and start another. A drag of the top bar's place or time takes the
playhead only where it is let go, and Escape leaves it where it was.

## A drive that stalls

Each input has a buffer of 8 seconds between the audio thread and the thread that writes its file.

- Past that, what comes in is lost. The audio thread notes where and how much in a small queue beside the buffer,
  without a lock or an allocation.
- The writing thread writes silence there, so the take stays in time and recording goes on.
- Once the clips are placed, one error, "Part of the recording was lost", names each track that lost sound, where
  each gap starts and how long it is.
- Stop waits for the writing thread to finish what it is writing, however long the drive takes, and so does the
  autosave that a recording's end starts. A thread ended in the middle of a write can leave the file broken.

## A drive that fills up, and a device that changes its rate

- **A write that fails** (a full drive, one unplugged) ends the files there, whole: their headers say what was
  written. Recording and playback stop, the take is kept as Stop keeps it, its clips covering what the files hold, and
  the error "Recording stopped" says where the recording ends, or, still in the pre-roll, that there was nothing to
  keep yet. Pro Tools and Logic Pro stop recording on a full drive too. The files are written straight to the drive,
  unbuffered, so that a failed write is known as it fails.
- **Before recording,** where the drive has room for less than ten minutes of the armed inputs, "Little room left to
  record" says how long a recording fits; recording starts anyway. An input whose file can't be made is said too.
- **An audio device that starts again** during a take, at another rate (an interface unplugged, another program
  changing the rate) or at the same with another buffer or delays (Low Latency switched), ends the take there, kept as
  Stop keeps it, at the rate it was recorded at, and "Recording stopped" says why. Meanwhile the engine records nothing
  at a new rate, and no take starts until the song is given for it.
- **A take stopped during a drag** (Stop's key while the mouse is down, or a stop by itself) makes its clips as a
  "Record" step of its own once the drag has ended, so that the drag's Escape doesn't take the take back.
- **Closing the project or quitting while recording**, Save As, and an untitled project's first save stop recording
  first, as Stop does, keeping the take (and placing one still waiting for a drag), which the save then holds.
  Switching to another branch can't run while recording.
- **A take's audio and notes** are placed in beats by the tempo the take was recorded at, both of them, whatever the
  song's tempo is by the time they are placed (a tempo dragged as the take stopped).

## A crash or a power cut

A take that Phazite or the computer went down in the middle of comes back as its project opens again: its sound, its
notes and its controllers, on the tracks they were recorded on, in the clips Stop would have made of them at that
moment. Nothing is asked. A notice, "Recordings recovered", names the tracks, one "Record" undo step takes it all out
again, and the song has unsaved changes, as after any recording.

- **What a take writes down as it records:** its journal, a small text file in the project's `Backups` folder
  ("*project* (recording 2026-12-31 10-00-00).jsonl"), which says where in the song it started, on which tracks and
  into which files it records, the tempo map it plays by, what is played live, and how long it has got. The message
  thread hands on what is new 30 times a second and a thread of its own writes it, so neither the audio thread nor the
  one that writes the sound has anything to do with it. A journal that can't be written, as the drive is full, costs
  the recording nothing, and is tried again every few seconds. One that is very long, as after half an hour of a wheel
  that never rests, has each controller's last value of each thirtieth of a second from then on.
- **The sound files** say in their headers how much they hold about once a second, so that what a crash leaves plays
  in any program. As the take comes back its files' headers are put right from how long the files are.
- **What is lost** when Phazite goes down is the last moment, well under a tenth of a second. When the computer does,
  it is the last few seconds: the system is told to write the take out to the drive as it starts and every 5 seconds
  after (on Windows its journal alone: there the system writes the sound files out by itself, within seconds).
- **The song around it:** what isn't saved yet as a recording begins is saved then, or autosaved, so that a track made
  just for it is there. A track the song still hasn't comes back as a new one of its name, at the end, with all of its
  takes; and what a track can't take any more, as it holds the other kind of clips by then, goes on a new one too.
- **Once.** A take that the project's file holds stays as it is there, and so does one that was undone or deleted
  before the file was saved. The song's count of its IDs says which: it goes on as a take's clips are made, and no
  edit or Undo takes it back. A take that was stopped but not saved yet comes back too.
- **Never in the way.** Where Phazite stops each time it puts a take back, three times in a row, it leaves the take
  out from then on, and says so once, with the folder its sound is in. A take whose files can't be used as the project
  opens, as another program holds them or the drive is full, waits for the next time, and Phazite says that a
  recording may be missing. Its journal says so as soon as it can be written, so that the take comes back though the
  song was changed and saved without it. The first save of an untitled project and Save As take a waiting take along,
  and an untitled project that has one isn't closed without a question.
- **No sound is thrown away.** A sound file that a power cut left empty, or without its header, stays where it is, and
  its track and folder are named once; the take's notes come back without it. Stop deletes the files of a take it
  keeps nothing of. After a crash these stay too, as only a file in the project's folder says whose they are, and the
  project may come from someone else.
- What isn't back is said in a message that stays until it is closed.
- The journals go as the project closes, saved or not, but for those of takes that wait or were left out, and a
  dropped take's goes at once. An untitled project's takes come back as the project is restored.

## Capture

Phazite keeps the last 30 seconds of what MIDI keyboards and the computer keyboard played, recording or not.
**Capture** (`transport.capture`, Ctrl+Shift+C) turns them into a clip on the track live MIDI plays, as one undo
step, "Capture", and selects it.

- While the song plays, the notes stay where they were played in it.
- While it is stopped, the clip goes at the bar the play start is in, or after the clips already there, with the
  first note on the bar's first beat.
- In a song without clips, Capture first sets the song's tempo from what was played, when it can tell: a whole
  number of beats a minute between 80 and 160, from at least four notes over at least a second.
- The clip runs whole bars, and its notes are quantized to sixteenths when Quantize Recordings is on.
- The sustain pedal, the other controllers, the pitch bend and the keys' pressure played with the notes go into the
  clip, where they were played; the pedal held down as the first note was played, at the clip's start.

## Metronome and count-in

- **The metronome** (`transport.metronome`, O) is Phazite's own click, synthesized as it plays. It clicks on each of
  the time signature's beats, the note it counts: six eighths a bar in 6/8, two half notes in 2/2. Each bar's first
  click is louder.
- The song keeps whether the metronome is on, as it keeps the loop. Switching it is not an undo step.
- **The count-in** is a bar of clicks before recording starts from a stop, or again, on the same beats, at the tempo
  there, while the song waits. It is heard with the metronome off too.
- Both click as late as the song's sound comes out of its delay compensation, so a note played to the click lands on
  its beat in the take, which places what was played by that delay.

## How it works

Phazite's engine takes the audio device's inputs in its own callback and plays them through the tracks that hear them,
and measures each of them for the armed tracks' meters. From the first sample the song plays after Record, after the
count-in, it copies each armed track's input into a buffer of its own that no lock or allocation touches; a pre-roll's
sound goes along, and the take's clip starts after it. A thread of Phazite's writes that buffer into the file, and
keeps the loudest sample of every stretch for the waveform the playlist draws. The notes played live come out of the
engine with the moment they came in. The [real-time audit](../realtime-audit.md) has guarded scenarios for a take
being recorded and for an input that falls a whole buffer behind.

Joining clips, warping and quantizing recorded audio are described with the playlist and the audio clip editor:
Consolidate in [playlist.md](playlist.md), warp markers and Quantize Audio in [piano-roll.md](piano-roll.md).

## Decisions

- Arming is per track, not exclusive: a click arms one track and leaves the others, and Arm Only This Track is the
  exception. Several inputs are often recorded at once.
- Live MIDI follows the selected instrument track by itself, so that playing a track never needs a click on its arm
  switch first.
- An arm switch that is off shows only on the track in use (the owner, 2026-12-22). One on every track, in a song that
  records on one or none, said nothing; what matters at a glance is what Record would record onto. Arming several takes
  no more than before, a click on each, as its switch comes under the pointer.
- Arming is not saved, so that opening a project can never start feedback through a monitored microphone.
- A new audio track starts with no input, so that nothing is recorded or heard by accident.
- Record never makes a track by itself. With nothing to record onto, it asks what to record.
- Punch In uses the loop's range rather than a range of its own: one range to set, shown red.
- Every time round a looped range is kept, a partial first one too, and what was played before the range is kept as
  a clip of its own. Nothing played is thrown away.
- Sound lost to a slow drive becomes silence in place, and recording goes on. Stopping the recording with an alert
  would lose the rest of the performance.
- A drive that fills up stops recording, keeping what was written: nothing more could be kept, and playing on would
  only seem to record.
- A take that a crash cut off is put back without a question: after a crash there are questions enough, nobody wants
  the recording gone, and Undo takes it out.
- Any start of the audio device during a take ends the take, rather than going on with delays that may have changed:
  nothing recorded is misplaced (the owner, 2026-11-15).
- Recording goes on after the playhead is moved, keeping the take so far.
- Record Again asks nothing. Its key takes two fingers, and a question between two takes would cost the player's flow
  each time, for the few times one is dropped by mistake.
- The pre-roll is one switch of two bars, not a number to set: long enough to come in with the song, short enough to
  wait for before each take. It is apart from the count-in, whose bar of clicks one may want before a song's first
  beat, where there is nothing to play before.
- A pre-roll's sound stays in the input's file and out of the clip. A breath cut off is had back by drawing the clip's
  edge out, and nobody has to cut the bars of waiting away.
- The input's meter is in the header of an armed track, not in the list of inputs. A level beside each input there
  would need them all open, and Phazite opens no microphone that nobody armed or hears.
- Next Take and Previous Take have no key in the Phazite keymap: T is the Mute tool.
- The count-in, the pre-roll, Overdub and Quantize Recordings belong to the app, not to a project.

## Not built

- Hearing the input only inside the punch range: Planned.
- Several MIDI tracks armed at once: Planned, in roadmap step S7.6.
- A metronome click grouped into dotted quarters for compound meters: Planned.
- Take lanes and comping: Planned, after v1.
- Audio Capture: Planned, after v1.
- A setting that keeps the monitoring chain's latency in the recorded audio: Declined (the owner, 2026-12-04). The
  Recording correction is what places a take.

## In the code

- `src/player/transport/RecordingModel.h`, with the values of `src/model/transport/RecordingValues.h`: recording as
  the UI reaches it (inputs, arming, how loud an input comes in, monitoring, what is being recorded now,
  `addTrackForInput()`, `describeRecordTargets()`); punch in `src/model/transport/TransportModel.h`, a clip's takes in
  `src/model/arrangement/ClipTakes.h`.
- `src/player/transport/internal/Recording.h`: Record, Record Again, the pre-roll (`findRecordFrom()`), Overdub,
  Quantize Recordings and Arm Track, with the commands Punch In (`src/model/transport/internal/Loop.h`), Next and
  Previous Take (`src/model/arrangement/internal/ClipTakes.h`).
- `src/player/transport/internal/Take.h`: a take recorded through Phazite's engine, and where its clips go.
- `src/player/transport/internal/TakeJournal.h`: what a take writes down for a crash, and a sound file's header put
  right; `TakeRecovery.h` beside it: the takes put back as their project opens.
- `src/player/transport/internal/AudioRecorder.h`: arming, the device's inputs the tracks need, `TakeLoop`.
- `src/player/transport/internal/Capture.h`, `CountIn.h`; `src/model/transport/internal/Metronome.h`, `Playhead.h`
  (`movePlayhead()`).
- `src/player/playback/internal/PlaybackSession.h`: `startTake()`, `startTakeAgain()`, `locateWhileRecording()`.
- `src/model/transport/internal/LiveTrack.h`: the track that live MIDI plays; `src/player/engine/internal/LiveInput.h`,
  `AudioIO.h` (the recordings' options and the Recording correction).
- `src/engine/core/Recording.h`: what the engine records of a take; `src/engine/core/Engine.h`: the song started again
  (`startAgain()`) and the inputs' meters (`getInputMeter()`); `src/engine/transport/Click.h`: the click.
- `src/ui/components/ArmButton.h` and `InputMeter.h`, `src/ui/playlist/PlaylistRecording.cpp`, `src/ui/shell/TopBar.h`
  (Record and its menu).
- Tests: `tests/RecordingTests.cpp`, `tests/AudioRecordingTests.cpp`, `tests/TakeRecoveryTests.cpp`,
  `tests/PlaylistTests.cpp`, `tests/MetronomeTests.cpp`, `tests/EngineTransportTests.cpp`, `tests/ControlsTests.cpp`.

ASIO is a registered trademark of Steinberg Media Technologies GmbH.
