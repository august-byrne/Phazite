# Phazite's engine

*Design section 23.*

Phazite plays, records and renders its songs with code of its own. It builds on JUCE for the audio and MIDI devices,
audio files, the plug-in formats and the windows, and on nothing else for playback. This page describes the three
parts and how they meet: the song, which is Phazite's own document; the engine, which plays a plan; and the step
between them, which compiles the song into what plays. The layers and where the code lives are in
[../architecture.md](../architecture.md).

## Status

| Feature | State | Note |
| --- | --- | --- |
| The song as Phazite's own document, with one undo history | Built | |
| Playback by Phazite's own engine | Built | |
| The same sound at any buffer size | Built | |
| Delay compensation on every path, sends and sidechains too (a key that comes later waited for) | Built | |
| Several threads playing each block | Built | |
| Audio files streamed from disk, and resampled where their rate differs | Built | |
| Tempo changes, ramps and time signatures along the song | Built | |
| Recording through the engine, known to the sample | Built | Not yet tried by a person with an ASIO® interface |
| Offline renders the same to the last bit on any number of threads | Built | |
| Plug-ins in helper processes | Built | [plugin-hosting.md](plugin-hosting.md) |
| Phazite's own devices, engine-neutral | Built | [devices.md](devices.md) |
| Audio clips stretched, pitched and reversed | Built | Offline, with one stretcher |
| Browser previews on an engine of their own | Built | |
| Every element of the song described once in code: its type, range, default and kind | Built | `src/model/base/internal/Schema.h`, `SchemaDescription.h`; `tests/SchemaTests.cpp` |
| The song as immutable values, an area for each part, in one undo history | Built | Roadmap step S5.20: `src/model/base/internal/SongValues.h`; the song holds no `juce::ValueTree`, and a file's tree is its form alone |
| Other stretch modes (slices at the hits, re-pitch) | Planned | No roadmap step |
| Tracks pre-rendered in the background | Planned | After v1; no roadmap step |
| Render-ahead: tracks nobody plays or touches played a little ahead on the worker threads | Built, on | Roadmap step S7.11 ([Render-ahead](#render-ahead)): the engine side, the tracks that play live by themselves and the setting, on by default |

## The song

The song is Phazite's own document: its tempo map, tracks and folders, clips with their notes, devices, containers,
sends, automation, modulators and macros, sections and the chord lane.

- **IDs.** Each item has an ID that the song gives. An ID is never given twice and never taken back by an undo.
  Everything outside the model names tracks, clips, notes, sections and devices by these IDs.
- **One schema.** Every name the song holds is defined once. A project file is the song alone, saved as XML
  ([projects-saving-export.md](projects-saving-export.md)).
- **One undo history.** The song keeps its own undo history, in which every change is one named step. Undo puts
  back what plays as well, the values set by hand included.
- **What is not an undo step:** mute and solo, freezing a track, the loop, and view state.
- **A device's own state.** What a plug-in holds of its own (its settings, program and channel layout) is stored
  into the song outside the undo history, before the song is saved or copied. A change made in the plug-in's window
  counts as an unsaved change.
- **Unsaved changes are found by comparing.** A value written again as another type notifies without changing
  anything, so the project keeps a copy of the song as opened or last saved and counts a change only when what
  counts differs from it.
- **Aliases.** The clips of an alias group hold ONE value of notes, the same under each clip's ID, so an edit through
  any of them changes every clip of the group in the same undo step.
- **The song is values.** The song holds immutable values in Phazite's own types, kept with the immer library, which
  share what a change leaves alone (`src/model/base/internal/SongValues.h`): an area for each part of it (the tracks,
  their switches and their rows' view; the clips; a MIDI clip's notes; the tempo map; the chord lane; the MIDI links;
  automation's curves; the sections; modulation; the sends; the devices, what they store and their windows' places; the
  song's own). It holds no `juce::ValueTree`. Only an area's own code changes it: every edit is a function from one value
  to the next, set once, and a value equal to the one held is no change.
- **Three kinds of area.** A plain area (`ValueArea.h`) is undone whole: what only a step writes (the clips, the
  devices, the tracks). A keyed area (`undoesByEntry`) is undone by entry, so that a write outside the history to an
  entry a step didn't change survives that step's Undo: what is written in steps and outside the history alike (the
  devices' store, the tracks' switches, the song's standing). A plug-in's state and all its values set by hand are undone
  as one. A value outside the history (`OutsideValue.h`) is never in a step: view state and how the song plays (the rows'
  view, the windows' places, the loop, the grids).
- **The history.** The song's undo history is Phazite's own (`SongHistory`, `src/model/base/internal/SongHistory.h`):
  named steps, each the changes it made, one for each area the step changed with the area's value before and after, and
  the range selected where a command moved it; Undo puts each back by its area's rule. A step begins at its first change
  and stays open until another begins, an undo or a redo. A whole song can't simply be put back, because three areas are
  written outside steps too. Gestures and trials (`src/model/commands/internal/Undo.h`) are steps kept open.
- **One listener.** What hears the song change (what plays it, the open project's views, the unsaved mark, the versions,
  frozen tracks) implements `SongValues::Listener`: a function for each area, told once for each change of its value, with
  what changed by ID. A listener only marks; it reads the song at a later moment, as during an Undo the step's other areas
  may not be back yet.
- **The song whole** is a state (`SongState.h`), a copy of every area's value at one moment, cheap to take and safe to
  read on any thread. A file's elements are the song's form alone: written from a state by one function for each kind
  of element, as a project file's text where a save needs it (`writeProjectText()`, with no tree between) and into any
  other sink (`writeSongInto()`): a version's pieces, or the model's own tree where a merge needs one
  (`ElementTree.h`: `writeElementTree()`); and read into a state as the song is made, the file's text by Phazite's own
  reader of XML, the elements made consistent by the loader and each area read by its reader (`readSongText()`, `loadSong()`: `src/model/project/internal/SongLoader.h`). A save in the
  background, an autosave, a version and the changes' worker take a state on the message thread and write on their own
  threads.
- **Time edits** make a section longer or shorter rather than cutting it in two.

### Time

- **Positions are beats,** and a beat is a quarter note whatever the time signature, as MIDI and DAWproject count
  them. A tempo counts quarter notes a minute. So clips, notes, automation and sections stay on their beats when
  the tempo or the time signature changes.
- **A time signature sets two things only:** how long its bar is (numerator x 4 / denominator quarter notes: 3 in
  6/8, 3.5 in 7/8, 4 in 2/2), and its own beat, the note it counts (4 / denominator quarter notes). The grid's Beat,
  the inspector's bar and beat, the count-in and the metronome go by that beat. Each change along the song starts a bar,
  and the bar before it ends there ([window.md](window.md#time-signatures-along-the-song)).
- **The tempo map** holds each tempo and time signature from a beat on. A tempo holds until the next and then
  jumps, or ramps to it, straight or bent. The engine plays ramps exactly, and bent ones in straight pieces.
- **A device's rate in time with the song** is a note value, in quarter notes, or so many of the song's bars, each
  as long as its time signature makes it. A "1 bar" LFO or delay is three quarter notes in 6/8, and a bar's LFO
  starts its cycle with each bar, across a change of time signature too.
- **A plug-in's playhead** has the song's place in quarter notes, its time in samples, the time signature, and the
  bar it is in. While the song is stopped, every piece of a block is where the playhead is, but after a Stop that sends
  the playhead back (to where playback started, or from the song's end): then what plays stays where the song stopped
  (below, "The transport").

## From the song to what plays

The song's player (`src/player/`) compiles the song into a **plan**: each track's notes, audio clips, devices, automation
and fader, its sends, and the buses, the tracks and the master they reach.

- **The engine is handed each plan whole** and frees nothing on the audio thread. The old plan is freed on the
  message thread.
- **What sounds, sounds on.** What plays from one plan to the next (each strip and channel, each device, each
  modulator) is kept by the song's IDs, so a note rings on through an edit.
- **A value set by hand reaches what plays at once,** without a new plan: a device's parameter or switch, a
  channel's volume, pan, mute and solo, and a plug-in's parameter. View state (a track's height, the grids, a lane
  shown, where a device's window was) makes no plan at all.
- **A new plan compiles again only what changed.** Each part the player keeps is kept with the values of the song it
  was compiled from, and the next compile keeps it exactly when the song holds the same values for it: each track's
  notes (its MIDI clips and their notes), its audio clips (its audio clips and the tempo map), each curve (its points,
  and what decides its parameter's travel), and each of Phazite's own devices' values (the device's value). The song's
  values compare by identity first, so a part nothing touched answers at once. So a part can't be kept across a
  change of something it reads, whoever made the change. What joins the channels (routing, delay compensation, sends,
  audibility) is worked out whole each time, being cheap. What the player keeps of a sound file is its identity on the
  disk as it was read (its path, size and modification time: `getFileIdentity()`, `src/model/engine/AudioFiles.h`).
  The disk is asked about a file again for a track whose clips changed, and for every file a plan plays once a second
  has passed since anything last asked (`trustFilesMilliseconds`), each once a plan however many clips play it, and the
  tempo map made once: a file another program writes again in its place plays as it is now from the first plan after
  that second, made for whatever reason, the audio of every track that plays it made again; within the second, as it
  was. A clip's render is named for its source's identity (`getRenderFile()`), so a source written again asks for a
  render of its own, which the project's renders make (they hear of the change), and plays it once it is made (silent
  meanwhile, as any render not made yet); the old render is asked for no more, and goes as the cache is purged when the
  project closes. A change of a source's modification time alone (files restored without their times) makes its
  stretched clips' renders anew too. A clip's waveform follows its file the same way: a paint never asks the disk, and
  the waveform shows the file again once a plan (or anything else that asks) finds it changed. With nothing edited, the
  files the song plays are looked at again as Phazite comes back to the front (`lookAgainAtFiles()`,
  `src/model/project/internal/ProjectContext.h`): their identities read on a thread of its own, and one found changed
  makes a plan, which plays its clips' file as it is now and loads again the sounds of Phazite's own devices that name
  it (a sampler's, a drum pad's, an oscillator's table), each read as it first was, at the plan, the old sound playing
  until then. What a device's loader read a file by (its size and time) is what is known of it, so a file only a device
  plays is compared too; and what the look read is trusted as an ask is, so the plan it starts asks the disk nothing
  again. What is known of files is forgotten as the app closes a project (`ProjectSession::setProject()`). Its file is opened in
  the background, never in a paint (`src/ui/playlist/ClipWaveform.cpp`), and the clip draws its waveform once it is open. Each job of a render
  (an export's stems, one after another) makes the clip renders it needs as its turn comes. Phazite's own renders, recordings, consolidations and imports take names that are free; a freeze
  writes its new file over the track's frozen one in its place, which the player asks about at every plan; and a writer
  that writes where a song played a file before (a DAWproject's audio unpacked into the project) tells the players to ask
  again at the next plan (`noteFilesWritten()`; known bug 198). The disk is asked only as a plan is made: a file written
  in its place while nothing is edited plays on from the old reader until the next plan. A sampler's sounds are read as
  they are loaded, and not again. The tests compare the plan of a player that keeps parts with a fresh player's whole
  compile (`tests/PlanCheck.h`) after every edit, Undo and Redo the undo check makes, every operation of the model's
  fuzzer (with songs applied, put back and switched to), every random edit and the steps of a song played through its
  session. A render compiles each of its jobs (an export's stems) as its turn comes, on the message thread, and lets go
  of the one before.
- **Each open project has a playback session.** It gives the engine the song again as it changes, owns the song's
  plug-in instances and its recorder, plays the transport, takes live MIDI into the song, and keeps the take it
  records.
- **The engine context** owns the audio device, the plug-in host and the engine on the device. It is made once, as
  the app starts, and outlives every project.
- **A second engine** beside the song's plays the browser's previews and the startup sound, so a preview never
  disturbs the song.

## The playback engine

The engine is engine-neutral: it knows nothing of the song model. It uses JUCE's core, audio and DSP modules,
r8brain-free-src and Phazite's devices only.

- **The transport** is driven by the message thread through the state it last asked for, in atomic values that can't
  overflow however fast it asks, and read back through the engine's playhead. The window reads where the playhead was
  at its frames' own times, from a clock smoothed over the last blocks.
- **Stop leaves what rings on as it was.** A Stop that sends the playhead back (Stop going back to where playback
  started, and the song's end) asks the engine for a return (`Engine::returnTo()`), not a locate: the playhead goes
  back, but what plays stays where the song stopped (every automated value, a device's parameters, a fader's volume and
  pan, a send's level, a chain's fader and crossover, and the song's place the devices and the modulators are given),
  so that a reverb's tail through a filter its lane had closed rings on closed, rather than blip as the lane's value at
  the start opens it again. FL Studio leaves its controls at their last values as it stops, and Ableton Live's song
  stays where it stopped. The values go to the playhead when the song plays again, or when the playhead is put
  somewhere by hand (a click in a ruler, Go to Start: a locate). What the transport itself does (the playhead shown,
  the audio clips' reading ahead and their fade after the stop) follows the playhead. A render never stops and
  returns.
- **The song started again while it plays** (`Engine::startAgain()`, Record Again's) is one thing asked for, not a stop,
  a locate and a play, which the audio thread could take all at once and cut what sounds: that fades out over 3 ms as at
  a jump, and the song then starts where it lands as from a stop, after a count-in if one was asked for. A take handed
  over just before it starts there, to the sample.
- **Fades at Stop, at a jump and at the loop's end,** as other DAWs make them: a jump while playing fades what sounds
  out over 3 ms, then in after it; a stop and the loop's end fade out the audio clips they cut, the rest ringing on as
  its notes end. A stop asked while a jump fades out waits for the fade to end, and stops where the jump lands. A song
  played without them plays as its render does, to the last bit.
- **Chase, where playback starts, jumps or goes round the loop:** each track's notes sounding there start, from where
  each started, and before them its clips' controllers, bend and channel pressure are set to their last values before
  there, as Cubase and Ableton Live chase them (a plug-in with the mod wheel on its filter, a note started in the middle
  of a bend). Where the clips hold no value before there, the bend goes to its middle and the pressure to none, and the
  controllers that MIDI's Reset All Controllers resets (RP-015: the mod wheel, breath, the foot and the pedals to none,
  expression to full) to that; any other controller they change only later (a volume, a pan) is left as it is, having no
  value of its own to go back to. A note's own pressure is set where it changed since that note started. Both are found
  by an index made with the plan (each track's notes sounding at a place, and its controllers' values at a place), so
  that the block that starts, lands or goes round does no more than a few hundred steps for a track. Where playback
  starts or lands, every device starts from silence, and so does every path's ring, which a reset leaves as it is in
  memory, its past silence. A track whose clips hold no controller gets none: only its notes. But what the notes played
  before left elsewhere than at rest and no clip changes any more goes back to rest first (another song's pedal, the
  bend of a lane deleted since: `StripState::controlsAway`), at once on a track whose notes have all gone. A controller
  that changes exactly where playback starts is sent once, its own value. Each MIDI channel's controllers, bend and
  pressure are its own, chased and reset on that channel. A program change is chased too, but sent only where it differs
  from the program the instrument was sent last on that channel (from the song or played live; each strip keeps these
  from one plan to the next, for the instrument they were sent to: another instrument in its place, or a plug-in loaded
  again after a crash, has been sent none, nor has one whose program changed otherwise since, which the message thread
  tells its node lock-free and the strip finds as the next stretch starts: `DeviceNode::forgetProgramsSent()`), so that
  a plug-in that loads samples for a program doesn't load them again at every round of a loop; before a channel's first
  program change in the clips nothing is sent, and the instrument keeps the program it has. After an edit, controllers
  and programs stay as they were until the next jump. Another song in the place of the one playing (a version opened, or
  Now again: `Plan::song`) has its own chased at once, the notes that both hold sounding on, and so has a strip new to
  the song.
- **MIDI channels.** A note and a controller play on their MIDI channel (the song's 1 to 16, the events' 0 to 15:
  `devices::NoteEvent::channel`): from the song, from a MIDI input as it was played (the computer keyboard and a note
  drawn in the piano roll are on channel 1), into a take. Two notes of one pitch on two channels both sound, each to
  its own end; on one channel the second ends the first, as MIDI can't play a note twice at once. All notes off and a
  slide are every channel's. Phazite's own instruments take every channel as one and ignore program changes: as they let
  go of a pitch at its first note-off, their runner (`DeviceRunner`) keeps which channels hold each pitch and hands one
  a note's end only where no other channel still holds it, so a pitch held on two channels sounds until the later end.
  A plug-in gets each message on its channel ([plugin-hosting.md](plugin-hosting.md)).
- **Audio clips at another rate** keep a second resampling, made ready a little each block ahead of where they play
  from next without playing on to there (the loop's start, where playback will start, their own start half a second
  ahead), so that the loop goes round without starting a resampler from nothing (it takes 832 samples of a 44.1 kHz file
  before one gives anything out at 48 kHz). Where a jump lands among clips not ready there, the playhead waits there,
  silent, for whole blocks while they make it ready a share of each block, never waiting for the disk (a clip whose
  file isn't read there plays as silence and fades in once it is), and then plays as it would have at once, later by
  those blocks. Live notes played meanwhile, and those played in the last moments before it landed, play where it
  lands; a take after the jump starts there, in time with what is heard ([recording.md](recording.md)).
  - The hold lasts 20 ms at most, in whole blocks; a block longer than 20 ms is never held. At the bound, the landing
    plays from there with the clips not ready yet started from nothing, as a jump did before holds: a 192 kHz file
    on a 44.1 kHz engine at small blocks can need more than 20 ms of shares and get there.
  - Never held: the loop's wrap (made ready ahead), a jump during a count-in (which makes them ready itself), a jump
    while stopped, a render, and a jump in a run: one asked for while it is held, which is taken at once, or within a
    tenth of a second of the jump before, as the playhead dragged while the song plays makes them. Those play from
    where they land at once, from what is ready, as before holds; so a run of jumps is silent for 20 ms at most, at
    its first.
- **A change of delay compensation while playing** (a plug-in with latency that loads or joins, a device switched
  that has one: the alignment of what goes on playing moved) fades what goes out over 3 ms on the plan before, which
  the engine keeps playing meanwhile, and in over 3 ms on the new one: plans that come during the fade make one dip.
  Every such change dips, whether or not the channel it comes from is heard: what listens to a channel that isn't
  heard (a send before a muted track's fader or to a soloed track, a sidechain) would hear its delay jump, and a 6 ms dip
  nobody hears is the lesser fault. Everyday edits touch nothing else: a path that goes (a track deleted or moved to
  another bus, a send taken away or switched before or after its fader) fades out alone over 3 ms on the plan before,
  everything else playing through it sample for sample, and a path that comes (a send added, a track moved into a bus)
  fades in alone. The plan before plays in place of the new one for those samples, never beside it. Each leaving path
  starts its own fade as the engine takes the plan it left in (one deleted during another's fade fades from full level),
  stays silent after it while the plan before is kept, and when the compensation moves during a leave the mix stays
  dipped until the new plan's paths that read what a leaving path went into (a track, a bus, and what they go into),
  where their delays grew, read nothing again from before the leaving paths' fades ended (a reverb's sound held what
  they still sent it as they faded): the leave's fade, the growth and the fade in at most after the last such edit,
  and a jump ends it at once. Live, every path into a sum reads a ring of
  what came into it, delayed or not, kept from plan to plan, with room for a third of a second more than its delay
  (16,384 samples at 48 kHz, 65,536 at 192 kHz), so that a delay that grows or shrinks within that plays on from the
  past it holds. The paths from one point of a strip share one, its tap, which the strip writes once a block (a
  track's sends after its fader and the sidechains that listen to it read its sound before its mute; its way to its
  bus or the master its output; a pad's track its sampler's part): 200 tracks sending to 8 others keep about 400
  rings, not 1,800. One that grows past its ring gets a longer one, which copies nothing: it reads what predates it
  from the ring before until it holds as much itself, so a block's work is bounded by its length. What a ring can't
  hold yet (a new path, a send added; or past a ring's reach) plays nothing and then fades in by itself, the rest of
  the mix playing on. A render (an export, a stem, a bounce, a freeze) plays the song once as it is: a path with no
  delay has no ring, one with a delay a tap as long as the longest delay from there and a block, and nothing is made
  for what it leaves out.
- **Mute silences a channel's output only,** fading over 5 ms: its sends before the fader go on; its instruments and
  effects play on, as in Ableton Live and most DAWs, so that a note held, a reverb's tail and a delay's echoes are
  heard at once as the channel is heard again ([mixer.md](mixer.md#mute-and-solo)). A muted track costs the CPU it
  costs unmuted live; Freeze frees it, and a render leaves out what it can't hear.
- **Control points.** Automation and modulation move what they move on the song's control points, one every 32
  samples from its start. So a song plays the same at any buffer size
  ([automation-and-modulation.md](automation-and-modulation.md)). A macro's automation sets the macro's value on
  them too (the plan's `Strip::modulatorCurves`), unless a hand writes it; what the macro moves reads its curve as
  late as it reads its own automation (`ModulatorNode::getValuesLate()`), and its knob shows the song's place.
- **Delay compensation** lines up every path to the master, the sends' and the sidechains' too. The Low Latency
  switch leaves it off for what is played live ([performance.md](performance.md)).
  A sidechain that comes later than the device's own sound (a kick through a linear-phase EQ keying a compressor on a
  bass) can't be heard earlier: the device's own sound waits for it instead, held back by a delay before the device
  (`Plan::Device::inputDelay`), and its track comes out as much later, which the rest of the song is lined up with, so
  that a duck stays on its kick whatever is on the kick's track. Live, a device with a sidechain keeps that ring
  whether it waits or not, so that a wait that comes (the EQ switched to Linear while the song plays) plays on from
  the past under the dip. What is held back is the strip's own sound, never a path that comes or goes: choosing a
  sidechain or taking it away while the song plays leaves the device's sound as it was, with no fade of its own; where
  it had waited (the sidechain taken away, its key's track or the device deleted), the sound comes that much earlier,
  across the dip a plan that lines its paths up otherwise makes. A
  sidechain chosen while the song plays whose key already comes late has no past to wait from: its device's sound
  is silent for as long as the wait, once, and fades in. An instrument's sound isn't held back (it takes notes): its
  sidechain is lined up where it can be; nor is a device's that is off, which doesn't play.
  A track others play into or send to ([mixer.md](mixer.md#into-a-track-or-nowhere)) adds what comes in to its
  own sound before its effects (`Plan::Strip::inputsAt`: after its instrument, or an instrument container, which play
  from silence, so a plug-in instrument started early is never handed the sum): what comes in later than its own sound
  is met by its own sound held back (`Plan::Strip::ownSoundDelay`, through the buffer's spare channels, keyed by the
  strip as a path's delay is, and kept from plan to plan), the same on one thread or many.
  An output, a send before the fader and a send after it from one channel into another are each a path of their own. A
  channel without an output goes into no sum by it, the master's neither.
  Kept heard under a solo only as it carries what is kept, its own sound (a drum pad's own track's its pad's part) is cut
  there, ahead of what comes in
  (`Channel::cutOwnSound()`, set from the message thread as its mute is, with the mute's 5 ms fade), its instrument
  playing on underneath; a solo's click compiles no plan.
  A device that sound comes into late (through devices before it, or the strips a bus adds up) is given the song's
  place less that latency, for its automation and for what it counts from the place itself (an LFO in time with the
  song, its grid of control steps, a noise that starts with the song), so that each meets the sound that belongs
  there; a strip's modulators are not moved so, but an automated macro's curve is, for each target it moves.
- **Worker threads** help play each block, each strip a task, at the audio thread's priority. They take the strips in
  the plan's order, and one that takes a strip before what it takes in is done spins for it. The plan places its strips
  by depth (those that take nothing in first, then those that take in only those, and so on, the master last), so that
  each strip comes after all it takes in, and a thread rarely reaches one before what feeds it has been taken; each
  strip adds up what it takes in in the same order whatever its place, so the sound is the same to the bit.
- **Audio files** are read ahead of where they play by a reading thread, so the audio thread never waits for the
  disk: ahead of where they play, of where playback will start and of the loop's start, a version's bounce compared
  with the song too. A jump into a part of a long file not read yet can't be read ahead of: as other DAWs do, playback
  goes on and the clip fades in when its file is read there. The jump asks for that part first, ahead of everything
  else, and wakes the reading thread at once, so the silence lasts as long as the read (a fraction of a millisecond
  from the system's cache, a disk's seek and read from a cold file). A file at another rate than the engine's is
  resampled as it plays. What a file of floats holds that isn't a number (NaN, an infinity) plays as silence, sample by
  sample. The same thread reads a second kind of file: the recordings of a Sampler's instrument
  (`src/engine/audio/RecordingFile.h`), of which the start of each region is kept in memory as it loads and the rest
  read only where voices play it, 2 s ahead of each, the chunk past the head a voice began in first of all; while no
  voice reads one, it has nothing to read and holds nothing past its heads. Its files are open only while they read, at
  most 64 at once. Where a voice reaches what isn't read yet, it fades out over 5 ms and ends, and its instrument counts
  it; a render reads what it lacks on its own thread and waits for it.
- **Live notes** come from any thread through a lock-free queue. The engine keeps the notes played live in the last
  30 seconds, for Capture.
- **Recording** is the engine's too: it knows the sample a take started on, and copies the armed inputs into buffers
  that a thread of Phazite's writes into files ([recording.md](recording.md)).
- **The metronome's click** is synthesized, and comes out as late as the song's sound does (its delay
  compensation), the count-in's too. The master's loudness is measured by EBU R128 ([mixer.md](mixer.md)).
- **One output channel** (a mono device, or one channel chosen) plays both sides of the mix, each at half.
- **A version's bounce** is heard in place of the song by a part of the plan that plays it after the master, in time
  with the playhead ([versions.md](versions.md)).

### Offline

Exports, stems, freezes, bounces and consolidations play the song, or a part of it, offline on a thread of their
own, through the same engine. The result is the same to the last bit however many threads play it. While the open song
renders, the render has the song's plug-ins and playback stops. An export of a part plays the song from its start,
unwritten, up to the part, and has the plan end where the part does (`engine::endPlanAt()`, `src/engine/core/PlanEnd.h`).
One of a part as a loop starts at the part and goes round it, written only the last time (`engine::loopPlan()`;
[projects-saving-export.md](projects-saving-export.md#a-part-of-the-song)).

### Render-ahead

Roadmap step S7.11 (the owner, 2026-12-08). Built (2026-12-09): the engine side (part A:
`src/engine/core/EngineAhead.cpp`, `RenderAhead.h`, `src/engine/nodes/AheadSound.h`), the tracks that play live by
themselves and the setting, on by default (part B: `Engine::playsLiveByItself()`, `Settings::renderAhead`,
`AppServices::followRenderAhead()`); `tests/RenderAheadTests.cpp`. Below, the design, then how it is built.

- **What plays ahead.** The devices of a track that nobody is playing, recording, monitoring or touching play ahead
  of the audio device: on the worker threads, between the audio device's blocks, in bigger blocks than the device's
  (about 10 ms), keeping each such track's sound after its devices ready about 40 ms ahead of the playhead (the lead,
  set by measuring). The audio device's block reads that sound where the playhead is and plays the rest live as it
  does now: every channel's fader, pan, mute, solo and meter, the sends, the buses, the master, the
  metronome and the tracks that play live. So a block that runs long borrows from the quiet ones: what can make a
  dropout is the song's mean, not its worst block, and a plug-in in its helper makes one round trip for each bigger
  block, not one for each of the device's.
- **A track's devices only go forward.** A track renders ahead by playing its devices' next block early, and goes
  live by no longer doing so: the audio device's block plays its devices from where they are once the playhead
  reaches the sound already made. Nothing is ever played twice or taken back, so a track moves between live and
  ahead without a seam, and a song sounds the same to the bit with render-ahead on or off (the devices sound the same
  at any block size). Where a track's lead has run out (the workers were late), the audio device's block plays its
  devices itself, as now.
- **What plays live, by itself:** the tracks live MIDI or the computer keyboard plays, armed or monitored tracks,
  tracks with a live input, and a track for a few seconds after a value of one of its devices, modulators or macros
  is set by hand (a knob turned, a value typed, a MIDI-learned controller moved, automation written). Only the first
  move of a knob on a track that was ahead is heard late, by at most the lead; the rest come at once. In its first
  version a track that takes something in from another strip (a sidechain, the tracks that play into it, a drum
  sampler's pad) plays live, and so does a drum sampler whose pads play on tracks of their own.
- **Faders and the like always answer at once.** A track's fader, pan, mute, solo and sends play in the audio
  device's block, after the sound made ahead: unmute is heard at once, as now. An edit that changes what a track plays
  (a note moved, a device added) reaches its sound within the lead.
- **The transport.** At Play and after a jump every track starts live and the workers build its lead in the time
  they have spare, so the first moments are played as now. The loop's wrap is known ahead and rendered across. A
  change to where the song goes next (a locate, the loop moved over the sound already made, a tempo change) makes
  the tracks start again from there, as a jump does, under the jump's fade. Stop reaches a track played ahead where
  its sound already made ends, up to the lead after the playhead: its notes end there and ring on, as at any stop.
- **The device meters** of a track played ahead (a compressor's reduction, an analyzer) show its sound when it is
  made, up to the lead before it is heard.
- **One switch.** Settings' Render Ahead, on by default; off, every track plays in the audio device's block, as it
  does now, for the stage, where every knob must answer at once. It has no levels: Phazite sets the lead.
- **Renders don't render ahead:** they play as fast as they can already.

As it is built:

- **Off costs nothing.** A render's engine (an export, a freeze, a clip's render, the golden renders) never turns it
  on. Off, no track has a ring, the plans are made for the audio device's blocks as before, and the audio device's
  block takes no claim and writes nothing for the workers per track or per stretch (a track's modulators keep neither
  the clock they played to nor their values): it plays as it did before render-ahead. Turned on, the tracks that may
  play ahead get their rings. Turned off again, each track plays out what was made, then plays as a track without a
  ring, taking no claim, and its ring is let go of with the next plan or as the engine is prepared: off is the same
  whether it was on before or not.
- **The lead.** The workers keep each track's sound made to the lead (2048 samples at 48 kHz, about 43 ms) and up to
  an ahead block more (512 samples), made in pieces as long as the audio device's longest block.
- **The audio device's block never waits for a worker when what it needs is made:** a stretch made whole, with
  nothing played live into the track in it, is read without the track's claim. Where it must play the track itself
  while a worker plays it, it asks for the claim and the worker lets go after its piece: the wait is no longer than the
  track takes to play such a block, and a plug-in in its helper that hangs is waited for no longer than its deadline
  for one, as with render-ahead off. A new plan doesn't wait for the workers either: they are offered nothing for
  about two of the audio device's blocks while those that read the plan before leave, which is kept for them meanwhile.
- **Which edits start a track again** (its devices from silence where the audio device's next block plays it, what was
  made fading out over 3 ms, but at a start or a jump, which fade every track themselves): a start, a jump, the loop
  moved before the playhead (all tracks); a tempo map or a loop that changes where the song goes over what was made (all
  tracks, crossfaded over the 3 ms: the master's fade would dip the tracks that play live too); a plan switch that fades
  out or lines up a track's own paths anew (a chain of its container removed, a chain's delay of another length, a
  device's latency changed while playing: that track alone); a plan that gives a track what it takes in (a sidechain,
  the tracks that play into it, an input, a pad's track), or makes it read a modulator played ahead whose values over
  the stretch it no longer holds (that track alone). Every other edit plays out what was made: a track deleted, a send
  removed, a track moved to another bus change no bit of the others, their containers' chains included (every chain of
  a live plan has a delay, which a plan that moves none of them keeps); and a track that stops playing ahead (an LFO
  put on its fader, a new one or its own that was played ahead) plays out what was made, then its devices, with no
  seam. Its fader reads what a modulator played ahead kept of the points it played, as far ahead as the ring holds;
  where the loop went round within them, the values played at the same place in the round after, which differ only
  for a modulator that runs free. A device restarted (another rate or block size) drops what was made, fading nothing.

- **What plays live by itself, and how.** A track plays live while live MIDI and the computer keyboard go to it (the
  engine is told the track, a value it reads: `Engine::setLiveTrack()`, from `AudioIO::setLiveMidi()`; no plan), for
  2 seconds after the last note or controller played live into it (any track: a MIDI link's, the piano roll's guide
  notes), while it holds a note or a pedal played live into it (so that a note held as the selection moves to another
  track ends at once there: `LiveInput::holdsLive()`), and for 2 seconds after a value of it set by hand changed: a
  device's parameter or switch, a modulator's or a macro's value, a container's mix, a chain's volume, pan, crossover,
  mute or solo, a parameter written by hand (automation's touch, latch and write), whatever set it (a knob, a typed
  value, MIDI learn, an undo). The player counts each once for the track (`StripState::countMoveByHand()`,
  `SongPlayer::countMoveByHand()`, which finds the item's track as the plan compiled last placed it), as the song tells
  it changed and as a control sets it; a plan's own setting of the values counts nothing. A plug-in's value counts only
  when a control set it or when the plug-in told it within a gesture of its own window (`PlaybackSession`): what a
  plug-in tells of itself as it plays (a meter, a value it moves itself, a program of its own) keeps no track live. An
  armed track doesn't play ahead in its plan (`Plan::Strip::armed`: arming makes a plan already, for its input);
  monitored tracks and those with a live input take something in, so never did. The audio device's block works the 2
  seconds out on the engine's clock and says, under the track's claim, whether it plays the track here
  (`StripState::playsHere`), then the count it saw (`movesSeen`, stored with release after `playsHere`); a worker reads
  that count first (with acquire), the track's count, `playsHere` and the track live MIDI goes to, three loads and one
  for a track, before it plays the track ahead and again once it holds the claim, so that a knob is seen by the next
  worker at once, not at the next block. The track goes live by playing out what was made, so only the first move
  is late, by what was made at most (the lead, two ahead blocks and the audio device's block: 3,328 samples at 48 kHz
  in blocks of 256, about 69 ms; the test measured the first turn of a knob 3,077 samples late); its next moves are
  heard at once, and it goes back to playing ahead with no seam, the same to the bit as if it had stayed live.
- **The setting.** `Settings::renderAhead`, on by default, is the settings' Audio group's Render Ahead switch (the
  command `options.renderAhead`); the app's services set it on the engine as they start and as it changes
  (`AppServices::followRenderAhead()`). A render's engine never plays ahead, and the tests' engine only where a test
  turns it on. Nothing per plug-in: no measurement asked for it.
- **What differs from the design.** "A few seconds" after a value set by hand is 2 seconds, and a note played live
  counts as such a value. A plug-in's value told outside a gesture of its window doesn't count, so a plug-in that turns
  its parameters from its window without a gesture is heard late on every move, by what was made at most.
  Live MIDI follows the selected instrument track (`followSelectedTrack()`), so in the app that track always plays
  live. The first move of a knob can be late by what was made, up to two ahead blocks and a block
  more than the lead. A modulator that runs free (not with the transport) is ahead after Play, a jump or a start again
  by as much as was made, as it would be after any jump. A modulator new to a track whose sound was made hears its
  notes from where its devices play them.

## Devices

Phazite's own instruments and effects are engine-neutral DSP: each knows only how it is described and what it does
with a block ([devices.md](devices.md)). The engine plays each through a runner, which gives every device the same
surroundings:

- it glides each continuous parameter from one block's value to the next, and moves the automated and modulated
  ones on the control points;
- it applies an effect's mix, with the sound coming in delayed as much as the effect delays its own;
- it plays a mono channel in stereo;
- it lets a device sleep on silence, but never an instrument while it holds a note or its sustain pedal; asleep, its
  parameters still play their modulation, so that what shows them moves. The device decides none of this: after each
  block it plays it says whether it may rest (never, for a plug-in, Age while the song plays and the Filter after a
  Driven block; otherwise once quiet), the tail it has then, and what besides sound and notes wakes it once it rests (`devices::Played`, what `Processor::process()`
  returns), and its runner decides from what the last block said and what only the runner sees. A device sleeps once
  what comes in and what it plays have been silent for a quarter of a second and for as long as the tail it said: a
  reverb rings out its decay, a delay its echoes, and a sampler or the drum sampler, while it plays a sound to its end, as long as that sound
  lasts at its pitch (tuned down, its silences last longer). While the song is stopped, one that has heard nothing since it was last reset or made ready
  (a project just opened, a device added or switched on) has nothing to ring with, and sleeps after the quarter of a
  second alone; only what can sound counts as heard (a note's start, sound coming in, a pad its editor played), not an
  all-notes-off, a note's end, a bend, a slide, pressure or a controller alone (the stop of a project closed as it
  played reaches the next project's instruments as an all-notes-off). A device is reset by Play, by a jump while the
  song plays and by being switched on; a jump while the song is stopped resets nothing, so what rings on before it is
  waited for. Every device's reset is made in the one block that starts or lands, so a reset must cost little (a
  Delay's two lines of five seconds take 0.35 % of a block of 128 samples to clear, a Reverb's 0.6 %:
  [performance.md](../performance.md)); the EQ's linear phase forgets its history and its partitions by a count of what
  came in since, and writes none of them. While the song plays, every device
  waits for its tail, so that one whose sound starts within it plays as a render does (a render never sleeps, and a
  reverb's sway runs on through silence). A muted track's devices sleep the same way. Age, whose noise
  plays with the song whatever comes in, says it may rest only while the song is stopped, and asks to be woken as it
  plays. Asleep, a device wakes for sound, a note's start or what waits in it to play (a pad its editor played); and a device that a change of
  its values alone can make sound (the Filter, which a lane can switch to Driven at a Resonance that sings) asks to be
  woken when they change (`Played::wakesWhenValuesChange`): its runner compares the values it would give it in each
  block, on each of the block's control points, automation and modulation applied, with those it gave it last before it
  fell asleep, and, where they differ and the device says it would sound for the new ones (`Processor::wakesFor()`: the Filter, only
  for values that make it Driven, so that an LFO on a Clean filter's cutoff doesn't keep it at work on a silent track),
  wakes it for the block, after which it stays awake as long as for sound come in. Other devices are never compared,
  and sleep through a change of their values.
  `tests/PerformanceGateTests.cpp` counts the blocks each of Phazite's devices works once stopped, which are none once
  its sound has ended.

A container of devices plays as one device, its chains each in a buffer of its own. A part of a device's sound can
play on a mixer channel of its own: a drum sampler's pad on a track of its own.

**Plug-ins run in helper processes:** `PhaziteHost`, one for each plug-in file, each block a round trip through
shared memory with a deadline. A plug-in that crashes or hangs takes only its own helper with it. The engine plays a
plug-in through the same runner as its own devices, and names its parameters by the plug-in's own IDs
([plugin-hosting.md](plugin-hosting.md)).

## Stretching and pitching audio clips

A clip that follows the song's tempo, is pitched or is reversed plays a render that Phazite makes in the background
with Rubber Band Library's R3 engine, into the project's `Cache` folder.

- A clip under the song's tempo changes, or with warp markers, is rendered along a time map.
- A clip that needs none of this plays its file as it is. A recording that follows the tempo is not rendered until
  the tempo changes.
- The browser's previews stretch the same way, rendered into memory as a loop starts and played as soon as a
  quarter of a second is ready, the render keeping ahead, so that a preview sounds as its clip will.
- Tests check that a stretched drum loop plays every hit once, on its beat, and that a held chord stays clean
  between its notes (`tests/StretchTests.cpp`).

## Decisions

- **An engine of Phazite's own, on JUCE alone.** Phazite owns its song model, its playback, its plug-in hosting and
  its renders, so that each can be fixed and measured where it is. Nothing else is built on for playback.
- **The song is the model's; the engine plays plans.** The engine and the devices know nothing of the song, so
  that either side can change, or be replaced, without the other.
- **What plays the song is a layer above it.** The model knows nothing of the player: a song is opened, edited, saved and
  compared with nothing that plays it, no audio device and no plug-in. The player hears the song change, and answers what
  editing asks of playback through a few small interfaces of the model's, which have an answer where nothing plays
  ([../architecture.md](../architecture.md), "How the song becomes sound").
- **The song is immutable values** (the owner, 2026-11-21; roadmap step S5.20, built 2026-11-24): plain values that
  share what a change leaves alone, kept with the immer library, in place of a JUCE `ValueTree`. A save, a render and a
  merge read a state of the song that no edit can change under them, and what changed is found by comparing values,
  identity first. Written for the notes and measured beside the tree, it was faster in every edit but one (notes deleted,
  only twice as fast, and its undo step larger), most of all in Undo, a merge and the copy a save takes
  ([decisions.md](decisions.md), "Engineering"). Every element is described once in code (roadmap step S5.19), which the
  values, the loader and the merge are made from. The history keeps one action for each area a step changed, not a whole
  song for each step, because the keyed areas must be undone entry by entry; the project file stays a tree of elements
  as its form.
- **Beats are quarter notes everywhere,** and a time signature only sets the bar's length and the counted beat.
  Everything that keeps time then agrees, in every meter.
- **Control points every 32 samples from the song's start,** so that what a song sounds like does not depend on
  the audio device's buffer.
- **Plans are handed over whole,** and what sounds is kept by ID, rather than the engine being edited in place: the
  audio thread never sees a half-made change.
- **Values set by hand bypass the plan,** so a knob is heard at once.
- **Stretching is done offline, by one stretcher.** Rubber Band's R3 engine was the one stretcher measured that did
  well on everything: no drum hit played twice, each hit on its beat, and the cleanest held chords. It is too slow
  to run as the song plays, so clips play renders. Stretchers that cut the sound into overlapping pieces play some
  drum hits twice when slowing a loop down; slicing at each hit leaves gaps and can't stretch a held note.
- **Previews stretch as clips do,** so that a sound auditioned in the browser is the sound that lands in the song.
- **Renders use the same engine as playback,** so an export is what was heard.
- **Rubber Band Library is GPL-2.0-or-later,** which Phazite's AGPL-3.0-or-later allows
  ([privacy-licences.md](privacy-licences.md)).

## Not built

- Other stretch modes, such as slicing drums at their hits or re-pitching: Planned.
- Tracks that aren't being edited pre-rendered in the background: Planned, after v1.
- A scheduler that takes a strip's task only once what it takes in is done (a graph of tasks, a list of the ready
  ones): Declined for now. Built and measured on 2026-12-08, it was 4 to 12 % slower on the song of 100 tracks than
  strips taken in the plan's order ([performance.md](../performance.md)).
- Audio Units and CLAP in the helper: Planned, after v1 ([plugin-hosting.md](plugin-hosting.md)).

## In the code

- `src/model/base/Song.h`: the song, its undo history, `Song::makeID()`, `Song::storeDeviceStates()`.
- `src/model/base/internal/Schema.h`: every name the song holds.
- `src/model/base/internal/SongValues.h`: the song's values, an area for each part, with the recipe for a new one;
  `SongState.h`: the song whole as a state, and its file's form (`writeProjectText()`, `WholeState.h`: `writeSongInto()`,
  `readSongElements()`; the model's own tree of it, `ElementTree.h`); `model/project/internal/SongLoader.h`: the loader.
- `src/model/commands/internal/Undo.h`: undo steps, `phazite::undo()` and `redo()`.
- `src/model/base/internal/Playing.h`, `AutomationPasses.h`, `src/model/project/internal/ProjectPlayer.h`: what the song
  and its project ask of what plays them.
- `src/model/base/TempoValues.h` (`TimeSignature`, `Bars`), `src/engine/core/TempoMap.h`,
  `src/devices/dsp/NoteValues.h`: time.
- `src/player/playback/internal/SongPlayer.h`: the song compiled into plans.
- `src/player/playback/internal/PlaybackSession.h`: an open song's session.
- `src/player/playback/internal/PlaybackHost.h`: the engine on the audio device, with the previews' engine beside it.
- `src/player/playback/internal/OfflineRender.h`: the song played offline.
- `src/player/engine/EngineContext.h`, `internal/EngineContext.h`, `internal/AudioIO.h`: the engine context and the
  audio and MIDI devices.
- `src/engine/core/`: `Engine.h` (its code in `Engine.cpp`, `EngineTransport.cpp`, `EngineStrips.cpp` and
  `EnginePlayhead.cpp`), `PlanSwitch.h`, `LiveInput.h`, `Plan.h`, `Handover.h`, `Workers.h`, `Recording.h`,
  `PlayheadClock.h`, `EventQueue.h`.
- `src/engine/nodes/`: `DeviceRunner.h`, `DeviceNode.h`, `Strip.h`, `Channel.h`, `Container.h`, `PartOutput.h`,
  `LoudnessMeter.h`, `Comparison.h`.
- `src/engine/audio/` (`FileReader.h`, `AudioRegion.h`, `RecordingFile.h`, `Resampler.h`), `src/engine/automation/Curve.h`
  (`controlPointSpacing`), `src/engine/modulation/ModulatorNode.h`, `src/engine/transport/` (`Click.h`, `Metronome.h`,
  `TransportRequests.h`).
- `src/devices/`: the devices' DSP; `src/devices/stretch/Stretch.h`: stretching.
- `src/model/arrangement/internal/ClipRenders.h`, `AudioClips.h`: clips' renders;
  `src/player/engine/internal/PreviewLoop.h`: previews.
- `src/sandbox/`, `src/host/`, `src/player/plugins/internal/`: plug-ins in helpers.
- Tests: `tests/EngineTests.cpp`, `tests/EnginePlaybackTests.cpp`, `tests/PlanSwitchTests.cpp`, `tests/PlaybackTests.cpp`,
  `tests/GoldenRenderTests.cpp`, `tests/StretchTests.cpp`, `tests/RealtimeAuditTests.cpp`.

ASIO is a registered trademark of Steinberg Media Technologies GmbH.
