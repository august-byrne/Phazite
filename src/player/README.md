# src/player

What plays Phazite's song, without window code, in the `phazite_player` static library: the song compiled into what the
engine plays, the transport, recording, exports, freezes and bounces, the audio devices, live MIDI, previews and the
plug-ins' hosting. One folder per area, named as the model's area that it plays. The player may include `src/song/`,
its `internal/` headers too, `src/engine/`, `src/sandbox/` and `src/devices/`, and nothing above it; the model includes
nothing of the player ([docs/architecture.md](../../docs/architecture.md)).

It follows the song: the playback session hears each change of the song's values (`SongValues::Listener`), marks what
changed and gives the engine a new plan. It changes the song through the model's functions, as an edit does. And it
answers what editing asks of what plays the song, through interfaces of the model's:

- `Playing` (`src/song/base/internal/Playing.h`): `playback/internal/SessionPlaying.h`;
- `AutomationPasses` (`src/song/base/internal/AutomationPasses.h`): `playback/internal/AutomationWriter.h`;
- `LoadedPlugins` and `LoadedPlugin` (`src/song/plugins/internal/LoadedPlugins.h`):
  `plugins/internal/PluginInstances.h` and `plugins/internal/HostedPlugin.h`;
- `ProjectPlayer` (`src/song/project/internal/ProjectPlayer.h`), what plays the song open in a project context, which
  a `PlayerMaker` makes (`src/song/project/PlayerMaker.h`): `project/internal/ContextPlayer.h`, made by the engine
  context (`engine/EngineContext.h`).

Each area's `internal/` folder holds its insides, for the player, the app and the tests; the UI includes none of them.
Most `internal/` headers have their `.cpp` in the area's folder.

Paths below are relative to the area's folder.

## playback/

The song as Phazite's engine plays it.

| File | What it holds |
|---|---|
| `internal/PlaybackHost.h` | The app's engine on the audio device Phazite opens, with the previews' engine beside it, which `EngineContext` owns; the device's inputs, the Low Latency switch, and the notes played live in the last 30 seconds. |
| `internal/SongPlayer.h` | The song compiled into what the engine plays (plans), with what sounds on kept by the song's IDs and the values set by hand taken in at once; each plan keeps from the plan before each part (a track's notes and audio, a curve, a device's values) whose values in the song are those it was compiled from, which the tests compare with a fresh player's whole compile (`tests/PlanCheck.h`). Its code is in five files, which `internal/SongPlayerParts.h` names. |
| `internal/SongPlayerParts.h` | What the song player's own `.cpp` files share, and what each of them has. |
| `internal/PlaybackSession.h` | Each open song's session, which the project context's player makes for it, and `getSession()`, which finds a context's: it gives the engine the song again as it changes, or as the files it plays do (`Song::PlayedFilesListener`), owns the song's plug-in instances and its recorder, plays the transport, takes live MIDI and guide notes into it, and keeps the take it records. With `renderWithOwnEngine()`, the song rendered offline, which the session lends its plug-ins to while it plays them. |
| `internal/SessionPlaying.h` | A session as editing sees it: the song's `Playing` (`src/song/base/internal/Playing.h`) while its session lives. |
| `internal/OfflineRender.h` | The song or a part of it played offline on a thread of its own, for an export, a freeze, a bounce or a mix check (whose job is heard, its channels and what comes into them by themselves too, and writes no file), each job (an export's stem) compiled on the message thread as its turn comes, once the clips' renders it plays are made on its own thread; the sound files it plays let go of what it has played. |
| `internal/AutomationWriter.h` | The automation written by hand while the engine plays, in touch, latch and write: the song's `AutomationPasses` (`src/song/base/internal/AutomationPasses.h`) while its session lives. |

## devices/

| File | What it holds |
|---|---|
| `InstrumentLoads.h`, `internal/SamplerInstruments.h` | Instruments loaded for playing, SFZ files' (`src/song/devices/Sfz.h`) and Phazite's own (`src/song/devices/MeasuredInstrumentFile.h`, their notes made here): in the background, shared by every sampler that names the same real path (`makeInstrumentKey()`; its files checked unchanged for a new naming) and stopped once let go of (`SamplerInstruments`, which the playback session owns and polls; `OwnInstrumentLoads` for a render of a song no session plays); the reader's regions made the device's (`mapSfzRegions()`); and what the window shows of it (`InstrumentInfo`, `getInstrumentInfo()`), with the instruments still loading and those of a sound pack just installed, read again. |
| `PlayedDevice.h` | One of Phazite's own devices as the engine plays it, asked for by its handle each time: what goes into it and comes out (`findScope()`), its DSP for what an editor reads without waiting (`findProcessor()`), and the table a synth's oscillator plays. |

## engine/

The engine as the app and the UI reach it, and what Phazite opens around it.

| File | What it holds |
|---|---|
| `internal/LiveInput.h` | Live MIDI sent to one track of the open project (`src/song/transport/internal/LiveTrack.h`), which follows the selection. |
| `Preview.h`, `internal/Preview.h` | Previews from the browser: each sound a plan of its own on the engine for previews, beside the song's; a loop plays in time with the project. |
| `internal/PreviewLoop.h` | A preview's loop, stretched by Rubber Band into memory as it starts. |
| `StartupSound.h` | The sound Phazite makes once it has opened, synthesized, its echoes from Phazite's delay, which the previews' engine plays. |
| `AudioDevices.h` | The audio devices as Phazite chooses and describes them: a Bluetooth output, the first run's low-latency setup, and Linux's drivers, whose devices are looked for as the settings open. |
| `AudioDeviceWatch.h` | The audio devices plugged in while Phazite runs, watched, with the switch to one. |
| `internal/AudioIO.h` | Opens the audio devices and the MIDI inputs through JUCE's device manager, as Phazite's settings keep them, with the recordings' options. |
| `internal/MidiTap.h` | What the MIDI inputs send that MIDI learn takes before it is played live: a linked controller, or any while a parameter learns, handed to the message thread through a lock-free queue. |
| `internal/PluginScanner.h` | The plug-in scan, in the helper program, with a time limit for each file, and what a helper says a file holds read with limits (`readScannedPlugins()`). |
| `EngineContext.h` | The engine context as the UI reaches it: the audio devices, how busy the engine is, the MIDI inputs. It owns the audio device, the plug-in host and Phazite's engine on the device, and makes the player of a project context (`src/song/project/PlayerMaker.h`). |
| `internal/EngineContext.h` | The engine context as the app and the tests make it: `phazite::createEngineContext()`. |

## mixer/

| File | What it holds |
|---|---|
| `PlayedLevels.h` | What the mixer's meters show while the song plays: each channel's level, as a level source, and the time its devices take, the master's level and loudness, and the delay compensation. |
| `Freezing.h` | Freezing and bouncing a track in place, and consolidating clips, each a render the progress window shows (`src/song/base/Progress.h`). |
| `LevelSource.h`, `internal/LevelSource.h` | `phazite::LevelSource`, what a meter shows: one of Phazite's engine's meters. |
| `MixCheckModel.h` | Check Mix: likely problems of the song's mix, each with its tracks, bars and words, found by a render the progress window shows; Show Me, Dismiss and the target of loudness; and its commands, an AI's two among them (`MixCheckCommands.cpp`). |
| `internal/MixCheck.h` | Its insides: the thresholds, each with its reason, and the rules, plain functions of what was measured (`MixCheckRules.cpp`); the render, which hears the mix and each track beside it, past its buses, and what the open project keeps of the latest check (`MixCheck.cpp`). |

## modulation/

| File | What it holds |
|---|---|
| `PlayedModulators.h` | What modulators and macros put out as they play, for an editor's picture and a slot's meter. |

## plugins/

Plug-ins hosted in helper processes, the only way Phazite hosts them.

| File | What it holds |
|---|---|
| `internal/PluginHost.h` | The host that starts one helper for each plug-in file and makes its instances, which the engine context owns, opening them in the background beside each other as a project opens and ending each helper that goes on a thread of its own: the plug-ins scanning found (`getIdentities()`: as a song names them) and what it left out of a file (`takeScanProblems()`), the reload of one that crashed, the plug-ins kept off that crashed as they loaded, and none loaded after a crash of Phazite's until the user says (`setLoadsPlugins()`). |
| `internal/PluginInstances.h` | A song's plug-ins, each an instance by its device's ID, made from the song and kept in step with it, which its playback session owns and which stores their states into the song: loaded in the background as the song opens, as one is added, brought back or reloaded (a render of a song no session plays waits for them with `whenLoaded()`), and asked for their states at once, without the message thread waiting, as it saves. |
| `internal/HostedPlugin.h` | Each instance, a class of Phazite's own: what the model asks of a plug-in (its parameters by their own IDs, their values and how they read, its programs, its state, asked for without waiting), what the plug-in changes itself, told on the message thread, and its channel, held for a block at a time and prepared for the rate it plays at live or a render's; one whose helper has gone keeps its state and what is set of it meanwhile, and is given another helper's instance as it is reloaded, while that has the same parameters in the same places (another version of the plug-in, installed since, plays as an instance of its own). |
| `internal/SandboxedProcessor.h` | What Phazite's engine plays of it: a block whole through its channel, with a deadline, its events as MIDI on their channels. |
| `PluginFiles.h` | The plug-ins of files Phazite put in a folder of its own (the catalogue's installs: `services/CatalogueInstalls.h`): scanned as a scan takes any plug-in, in a helper of their own (`PluginFileScan`), and added to the plug-ins Phazite knows; forgotten as they are removed (`forgetPluginsIn()`). |
| `ReloadedPlugins.h` | A plug-in that crashed or didn't load loaded again, by its device's ID. |

## project/

| File | What it holds |
|---|---|
| `Export.h`, `internal/Export.h` | Exporting the song, its stems, or both for a share link, or its notes as a MIDI file; or a part of it. |
| `ExportPart.h`, `internal/ExportScope.h` | What of the song an export takes: all of it, or a part, the loop or a section, as the song has it or as a loop; the parts there are to choose from; and the channels heard there, which its stems are. |
| `internal/LeftOutPlugins.h` | The plug-ins that an export plays without, each with its track, said in its report. |
| `internal/Mp3Writer.h` | An MP3 file written with LAME, for an export. |
| `internal/OpusFile.h` | Opus sound in an MP4 file, one track or several, for a share link: libopus codes it, and the file around it is Phazite's own. |
| `internal/OpusWriter.h` | The song as such a file, for an export. |
| `internal/SharedStems.h` | The song's stems as one such file, a track for each, made from what an export played of them. |
| `internal/StemMastering.h` | The sound the master gives the song, in each of its stems, so that together they are the song ([docs/design/sharing.md](../../docs/design/sharing.md)). |
| `SharedSong.h`, `internal/SharedSong.h` | What a share link says of a song besides its sound ([docs/design/sharing.md](../../docs/design/sharing.md)): its title, its version, where its bars are, its sections, its waveform and its stems; and what a link takes. |
| `internal/DawProjectExport.h` | A song's export as a DAWproject, as a job with its progress: its bounces rendered, then the zip written. It alone of the DAWproject's parts needs what plays the song. |
| `internal/ContextPlayer.h` | The engine context's player: the open song's playback session, made as the context takes the song and gone as it lets go of it; and the latest check of the song's mix. |

## transport/

| File | What it holds |
|---|---|
| `internal/Playback.h` | Playing the song and stopping it, with the transport's commands. |
| `internal/CountIn.h` | The count-in, a setting of the app, with the metronome's commands. |
| `PlaybackModel.h` | Playback paused for a drag of the playhead, or stopped for what takes the song as it is, and the beat heard at a moment, for the display's frames. |
| `internal/Recording.h` | Record: MIDI recording onto the track live MIDI plays, and the armed tracks' audio, with a pre-roll or without; and Record Again, which drops the take and starts it over. |
| `internal/Capture.h` | Capture: the last 30 seconds of what was played live, made into a clip. |
| `RecordingModel.h` | Audio recording, which Phazite does itself: inputs, arming (audio and MIDI) by IDs, what Record records onto, a track for an input, how loud an armed track's input comes in, and what is being recorded as it comes in. |
| `internal/AudioRecorder.h` | The arming, and the device's inputs the tracks need. |
| `internal/Take.h` | A take recorded through Phazite's engine: its inputs into files, and the notes, controllers, bends and program changes played into clips, each on its MIDI channel. |
| `internal/TakeJournal.h` | What a take writes down as it records, for a crash or a power cut: where it is in the song, its tracks and files, what is played; and a sound file's header put right from the file's length. |
| `internal/TakeRecovery.h` | The takes that a crash kept out of a song, put back as its project opens again. |
