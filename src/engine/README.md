# src/engine

Phazite's own playback engine, engine-neutral like `src/devices/`, in the library `phazite_engine`. It uses JUCE's
`juce_core`, `juce_audio_basics` and `juce_dsp`, r8brain-free-src and `src/devices/`, and nothing of the layers above;
the player compiles the song into what it plays (`src/player/playback/internal/SongPlayer.h`;
[docs/architecture.md](../../docs/architecture.md)).

## core/

| File | What it holds |
|---|---|
| `Engine.h` | The engine: it plays a plan, handed to it whole, and its transport, which the message thread drives through the state it last asked for (atomic values) and reads back through its playhead, with fades at a stop, a jump, the loop's end and a plan whose delay compensation changed. A return after a stop (`returnTo()`: Stop going back, the song's end) puts the playhead back as a locate does but leaves what plays where the song stopped, until the song plays or a locate moves it; `startAgain()` starts a song that plays again from a beat, as from a stop, with what sounds fading out first; and `getInputMeter()` measures what comes into each input. Live, the player's playback host calls it from the audio device's callback; a render makes an engine of its own. It connects the parts below; its own code is in five files: `Engine.cpp` (preparing, the plans given and dropped, a block played in parts, the master's sound out with its fades, the block's times, a render), `EngineTransport.cpp` (a start, a stop and a jump as the audio thread takes them, the hold where a jump lands, where the audio clips' files play next), `EngineStrips.cpp` (a stretch played through the strips, each a task: notes, live notes, modulators, devices, containers, sends, faders and taps), `EnginePlayhead.cpp` (where the playhead is, for any thread) and `EngineAhead.cpp` (render-ahead, off unless asked for (the app's setting turns it on): the tracks whose sound the workers make ahead of the audio device while they would wait, by what the audio thread predicts of the song's future at the end of each part, and what it publishes; and the tracks that play live by themselves meanwhile, the track live MIDI goes to and those played live into or set by hand in the last 2 seconds: `setLiveTrack()`, `playsLiveByItself()`). |
| `PlanSwitch.h` | How the engine moves from the plan it plays to one given while the song plays: the dip across a plan whose delay compensation changed, the fades of the paths that leave and the hold across a leave, the plan played kept alive by the handover meanwhile. |
| `LiveInput.h` | What is played live into tracks' instruments: from any thread into each part of a block at its sample, followed (what each source, an input, holds live on a track, let go of when live MIDI goes elsewhere or the source closes, a note another source still holds sounding on until that one lets go, and whether a track holds any, which keeps it live), the ends that come while there is no plan kept for the next, and what is recordable handed back as it was played. |
| `Plan.h` | What the engine plays, built on the message thread from the song and never changed once built. What sounds on from one plan to the next (a device's voices, a reverb's tail, a channel's fader) is pointed at, kept by the song's IDs. A device whose sidechain comes later than its own sound waits for it, through a delay of what comes into it (`Device::inputDelay`). A track others play into or send to adds them to its own sound before its effects (`Strip::inputsAt`), its own sound held back to meet them (`Strip::ownSoundDelay`). |
| `PlanEnd.h` | A plan made to end at a beat, past which nothing of the song plays, or to go round from one beat to another, for the export of a part of it. |
| `Handover.h` | How the audio thread is handed what it plays, whole, and frees nothing: what it replaces is freed on the message thread, but for what the audio thread says it keeps playing a while longer. |
| `Workers.h` | The threads that help the engine play a block, each strip a task, and between blocks the work they do while they would wait (render-ahead's). |
| `RenderAhead.h` | What render-ahead shares between the audio thread and the workers: the prediction of the song's future (its plan, where the playhead goes, the loop, a cut) that the audio thread publishes at the end of each part and raises the number of where it no longer holds (a start, a jump, a moved loop, a new tempo map, a plan switch's hold), published without a lock for any thread to read whole; and the guard that keeps what a worker reads of a plan alive until it has left. |
| `Recording.h` | What the engine records of a take: the armed inputs, and where the take started, known to the sample; the take after a jump, started where the playhead lands. |
| `PlayheadClock.h` | Where the playhead was as each of the last blocks started, on a clock smoothed over them, which the window reads at its frames' own times. |
| `TempoMap.h` | The song's tempo map in samples, a beat a quarter note whatever the time signature, its ramps played exactly and bent ones in straight pieces, with its bars and the time signature's beats that the count-in and the metronome click on. |
| `EventQueue.h` | Live notes from any thread into the engine: a lock-free queue for several threads into one. |
| `FixedList.h` | A list the audio thread fills, in each block or over a few, its room made when it is prepared: one added to a full list is dropped, never grown into, and what it holds is taken out in place. |

## nodes/

| File | What it holds |
|---|---|
| `DeviceRunner.h` | One of Phazite's devices, or a plug-in in its helper, as any engine plays it: what every device gets around its DSP (its parameters glided, automated and modulated on the song's control points, its mix; for an instrument that takes every MIDI channel as one, a note's end only where no other channel still holds its pitch). |
| `DeviceNode.h` | A device as Phazite's engine keeps it from plan to plan, with its values set by hand. |
| `NoteSequence.h` | A track's notes and controllers' changes (program changes too), in beats, each on its MIDI channel, with an index of the notes sounding at a place and each controller's changes by its channel, made with it, which a start, a jump and the loop's wrap find them and the controllers' values (the chase) by. |
| `PartOutput.h` | A part of a device's sound on a mixer channel of its own (a drum sampler's pad on a track of its own): the buffer the device plays it into, which the pad's track adds up. |
| `Channel.h`, `LevelMeter.h` | A channel's fader, pan, mute and meter, and the cut of its own sound while a solo keeps it only as it carries what plays into it. |
| `Strip.h` | A track's, bus's or the master's state (with its count of values set by hand, by which it plays live for a while: render-ahead), with what joins paths: the rings of what came out of a strip at a point (its taps, which the paths from there share), the delay that lines a path up (a sidechain's, a chain's, and what a device holds back for its sidechain too) and a send's level, which follows its automation and modulation as a fader's volume does. And `StripListener`, what hears a strip by itself in an offline render that asks for it (a mix check's). |
| `AheadSound.h` | A track's sound after its devices, made ahead of the audio device by the engine's workers: a ring of it by the engine's clock, the clock it is made up to and the prediction it was made under, and the claim that lets one thread at a time play the track's devices. |
| `Container.h` | A container's chains, each in a buffer of its own, its split of what comes in and its mix. |
| `LoudnessMeter.h` | The loudness of what goes out, by EBU R128. |
| `Comparison.h` | A version's bounce heard against the song (A/B) after the master, each measured as it is and the louder turned down to the other's level at each switch, until the comparison ends. |

## audio/

| File | What it holds |
|---|---|
| `AudioFile.h`, `FileReader.h` | Audio files, read ahead of where they play by a reading thread, so that the audio thread never waits for the disk, and where a jump lands first, the message thread never waiting for a read either; what isn't a number in a file of floats read as silence; a render's files read as they play, and those longer than a short file whose format reads a place again the same (WAV, AIFF, FLAC, Ogg Vorbis) let go between its parts of what they no longer read; others kept whole. A file's shape (`AudioFile::Shape`, `AudioFileShape`) sets its chunks, what is short and how far ahead it is read, and whether it is read only where voices read it (an instrument's recording). The reading thread reads what each file wants first, then a chunk of each in turn, what is wanted read again after each, and finds a file it is given by its serial; a test whose engine plays faster than real time lets it catch up (`FileReader::waitUntilCaughtUp()`). |
| `RecordingFile.h` | A recording a Sampler's instrument plays, read from its file as it plays: the start of each region kept from its load on (its head, whose length the header argues), the rest read 2 s ahead of each voice that reads it and let go of once none does; nothing given where the disk was late (the voice fades out, and its instrument counts it), a file that fails as it is read ending there; its file open only while it reads, at most so many at once (`OpenFiles`); a copy for a render, which reads what it lacks as it plays. |
| `AudioRegion.h` | An audio clip as the engine plays it: a part of a file at its gain, through its fades; one of a file at another rate with a second resampling, made ready a little a block for where it plays from next (the loop's start, its own start ahead). |
| `Resampler.h` | A file at another rate than the engine's, resampled as it plays by r8brain-free-src, header-only (`external/r8brain-free-src`): `Resampler.cpp` turns its warnings off, and its folder is a system include for GCC and Clang. |

## Other folders

| Folder | What it holds |
|---|---|
| `analysis/` | `MixMeter.h`: what a mix check measures of a sound as an offline render plays it (the song cut into windows, each one's peaks, loudness and power in eight bands, its sides apart, and the lows' trace), never the sound itself; and the loudness range of EBU Tech 3342. Offline only. |
| `automation/` | `Curve.h`: a parameter's automation as the engine plays it, its points positions along the control's travel turned into the parameter's units by its range, and the control points, one every 32 samples from the song's start, that automation and modulation move what they move on. |
| `modulation/` | `ModulatorNode.h`: a track's modulator or macro as the engine plays it, kept by its ID, its values on a block's control points (a macro's from its automation, where it has one and isn't being written, which what it moves reads where it reads its own automation: `getValuesLate()`), and its history for its editor. |
| `transport/` | `Click.h`: the metronome's click, synthesized; `Metronome.h`: its clicks as the engine plays them, on the time signature's beats and a count-in's, as late as the song's sound; `TransportRequests.h`: what the message thread asks of the transport, as the state last asked, which the audio thread takes as each part starts. |
