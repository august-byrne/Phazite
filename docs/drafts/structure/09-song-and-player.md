# Draft: the song and what plays it, as two layers (branch structure/09-song-and-player)

**Drafted, not built.** Nothing here was ever configured, compiled, linked or run, the tests included. The branch starts
from `structure/07b-split-model` at `02810812`. What was run, by script:

- `sh tools/format.sh --changed` and `sh tools/check-architecture.sh`, on each commit, and the check's self-test where a
  commit changes the check;
- each of the ten commits that a script made, made again on the commit before it: the same tree, to the byte;
- a search of the last tree for names, as a compiler looks them up: no file uses a name whose header it gave up, and
  nothing is declared in one of the two layers and defined in the other;
- merges with `main`, the `ai/` branches and the other `structure/` branches, on copies, each finished as this page says
  until the check counted 0 for every rule.

The scripts of these searches and trials aren't in the repository.

## What is drafted

`src/model/` keeps the song: what it holds, the commands that edit it, undo, saving and the versions. What plays,
records and renders it, hosts its plug-ins and opens the audio devices is in a layer of its own, `src/player/`, with a
folder for each area. The player may include the song. The song includes nothing of the player's, and the check holds it
to that (`upward-includes`, at 0). And the song asks the program for its main thread, where it called JUCE's message
manager.

| | C++ files | Lines |
| --- | --- | --- |
| `src/model/` on the base | 397 | 145,113 |
| `src/model/` | 348 | 122,102 |
| `src/player/` | 88 | 24,155 |

What the user sees and hears, what a song saves and the undo steps stay as they were. No golden file changes, and no
limit of a performance gate.

### How the two meet

What the song asks of what plays it goes through interfaces of the song's, which the player answers.
`docs/architecture.md` tells how the song becomes sound with them.

| Interface, in `src/model/` | For what | Who answers, in `src/player/` | For a song that nobody plays |
| --- | --- | --- | --- |
| `Playing` (`base/internal/Playing.h`), set on the song | Whether the song plays, records or is being rendered, its playhead, the live track, what a parameter played last. And what editing has it do: play, move the playhead, sound notes or a pad, follow the MIDI links, play a version's bounce beside the song | `SessionPlaying`, which the playback session sets | It is stopped, its playhead where playback starts. What it would be told is told to nobody |
| `LoadedPlugins` and `LoadedPlugin` (`plugins/internal/LoadedPlugins.h`), found through `Playing` | The hosted plug-ins' parameters and how their values read, how each plays, their states for a save | `PluginInstances`, `SandboxedInstance` | None is loaded: their parameters go by the plug-ins' own IDs, from 0 to 1 |
| `ProjectPlayer` (`project/internal/ProjectPlayer.h`), held by the project context | The session of each song opened, the plug-ins known on the computer, the versions' bounces and DAWprojects | `ContextPlayer` | Phazite's own devices alone can be added; no bounce, no DAWproject |
| `PlayerMaker` (`project/PlayerMaker.h`), given to a context as it is made | That player | `EngineContext` | `ProjectContext()` takes none |

`AutomationPasses`, on the song too, came with `structure/06-player-listens`.

What is there only while a song plays is asked of the player, by headers that the window and the app include too:
`PlayedLevels.h`, `PlayedModulators.h`, `PlayedDevice.h` (a device's scope, its DSP, a synth's tables),
`InstrumentLoads.h`, `PlaybackModel.h`, `RecordingModel.h`, `Freezing.h`, `ReloadedPlugins.h` and `Export.h`.

### The commits

| Commit | What it does | Its plan, in this folder |
| --- | --- | --- |
| 1 | The files with both halves made ready, and the plans of the four splits | |
| 2 | The transport split: the loop, punch, the song's end, takes and the metronome's switch are the song's | `09-transport.toml` |
| 3 | The sampled instruments split: how a song names one is the song's, its loads are the player's | `09-instruments.toml` |
| 4 | Freezing split: which tracks are frozen is the song's, the renders are the player's | `09-freezing.toml` |
| 5 | The meters, a modulator's output and a plug-in's reload in files of their own; `PluginState.h` and `PluginIdentity.h` | `09-played.toml` |
| 6 | The song's main thread, `src/model/base/MainThread.h`, and `change_uses.py` | |
| 7 | The song's calls to JUCE's message manager made calls to it | `09-main-thread.toml` |
| 8 | The check's rule `model-message-manager`, at 0 | |
| 9 to 11 | `Playing`, in three steps: whether it plays, the playhead and the live track; what is played, heard and learned; a version's bounce | |
| 12 | `PlayedDevice.h` and `InstrumentLoads.h`, which take a device's handle | |
| 13 | Their callers | `09-played-device.toml` |
| 14 | The handle's own functions for that go | |
| 15 | A new sound pack's instruments read again by what loads them | |
| 16 | `LoadedPlugins` | |
| 17 | A device type says which plug-in it is as the song names it (`PluginIdentity`) | |
| 18 | The tests read that | `09-device-types.toml` |
| 19 | The song takes the known plug-ins as it names them; JUCE's description stays with what hosts them | |
| 20 | `tests/TestEngine.h`, which gives the tests' engine | |
| 21 | The tests that use it include it | `09-test-engine.toml` |
| 22 | `ProjectPlayer`, `ContextPlayer` and `PlayerMaker` | |
| 23 | The versions' bounces and DAWprojects rendered through them | |
| 24 | A project context without a player | |
| 25 | `tests/SongAloneTests.cpp` | |
| 26 | The check knows `src/player/`; the proof of `move_files.py` takes a layer that the check knows before its files are there | |
| 27 | 88 files moved to `src/player/` | `09-player.toml` |
| 28 | The texts that both layers show stay the model's; `move_texts.py` moves single texts too, makes areas and takes emptied ones out | |
| 29 | The player's other texts moved to `player-*.json` | `09-texts.toml` |
| 30 | `model-editing-to-player` goes from the check; the song gets a list of JUCE modules | |
| 31 | The docs and the comments | |
| 32 | `--again` for `change_uses.py`, and mended in `move_texts.py` | |
| 33 | This page | |
| 34 | What a second reader found: a test of the synth's presets, some comments and docs, and this page | |

- Commits 2, 3, 4, 5, 7, 13, 18, 21, 27 and 29 are what a script made with its plan, with the budget that it lowers and
  the lines that the formatter then broke otherwise. The others are by hand.
- `change_uses.py` is new here, the other three scripts came with the base. Each says at its top how a plan is written
  and what stops it.
- `model-editing-to-player`, which counted what editing includes of the player, goes from 80 to 0 by commit 23. From
  commit 27 on, `upward-includes` holds the same.

### Where the halves of a cut file are

| Cut, in `src/model/` | The song's half, in `src/model/` | The player's half, in `src/player/` |
| --- | --- | --- |
| `transport/Playback.*` and `Recording.*` | `transport/internal/Playhead.h` (the playhead, where playback starts, the song's end, whether it plays or records) and `Loop.h` (the loop, punch) | `transport/internal/Playback.h`, `Recording.h`, and `transport/PlaybackModel.h` |
| `transport/RecordingModel.*` | `arrangement/ClipTakes.h`, with one in `internal/` | `transport/RecordingModel.h` |
| `transport/Metronome.*` | The same files: whether it is on | `transport/internal/CountIn.h`: the count-in and the commands |
| `transport/TransportModel.*`, `arrangement/TimelineModel.*` | The same files | `transport/PlaybackModel.h` |
| `engine/LiveInput.*` | `transport/internal/LiveTrack.h` | `engine/internal/LiveInput.h` |
| `devices/SamplerInstruments.*`, `SamplerInstrumentModel.h` | `devices/internal/InstrumentPaths.h`, `SamplerInstrumentModel.h` | `devices/internal/SamplerInstruments.h`, `devices/InstrumentLoads.h` |
| `devices/DeviceHandle.*`, by hand | The same files | `devices/PlayedDevice.h`, `devices/InstrumentLoads.h` |
| `mixer/Freeze.cpp`, `FreezeModel.h` | The same files | `mixer/Freezing.h` |
| `mixer/MixerModel.*` | The same files | `mixer/PlayedLevels.h`, `plugins/ReloadedPlugins.h` |
| `modulation/ModulationModel.*` | The same files | `modulation/PlayedModulators.h` |
| `project/ProjectContents.h`, `base/internal/DevicesValue.h` | `plugins/PluginState.h`, `base/PluginIdentity.h` | |

### The main thread

`runOnMainThread()` runs a job there later, and `isMainThread()` says whether the calling thread is it. The program
gives both as it starts (`setMainThread()`). The app, the gallery and the tests give JUCE's message thread
(`useJuceMainThread()`, `src/services/JuceMainThread.h`), so a job waits in the queue it waited in before.

- Commit 7 changes 139 places in 34 files: 26 `callAsync()`, 17 `existsAndIsCurrentThread()`, and 96
  `JUCE_ASSERT_MESSAGE_THREAD`, each a `jassert (isMainThread())` now.
- Until the program gives one, no thread is the main one, and a job given is let go of (`runOnMainThread()` returns
  false). A Debug build's assertions say so.
- The player keeps JUCE's message manager, in 25 places.

### A song with nobody to play it

`ProjectContext()`, without arguments, opens a song that nothing plays. `tests/SongAloneTests.cpp` makes one, edits it,
saves it and opens it again, with nothing of the player's among its includes. By reading, this is what a program without
a window and without an audio device can do:

| The program | What it can do |
| --- | --- |
| Has the song's layer and runs JUCE's message loop | All that the song does |
| Has the song's layer and no message loop: it runs the jobs itself, on a thread that it says is the main one, and calls JUCE's timers when they are due, as the test does | Open, edit by commands, undo, import, save, and use the versions. It doesn't get what JUCE's `AsyncUpdater` brings: the news that the song changed comes only when asked for (`ProjectContext::tellChangesNow()`), stretched clips get no renders ahead of playing, and the commands for the parameter touched last stay off |
| Has the player too, and runs JUCE's message loop | Render a song into a file, by `startBackgroundExport()` (`src/player/project/internal/Export.h`). That needs a plug-in host (`PluginHost`), but no engine context and no playback session. It writes the mix, not stems |

## What couldn't be undone cleanly

1. **The song still leans on JUCE's message loop.** It names the message manager nowhere, but eight of its classes are a
   `juce::Timer`, five a `juce::AsyncUpdater` and two a `juce::ChangeBroadcaster` (the selection and the selected
   range), and two places call `juce::Timer::callAfterDelay()`. To need no loop of JUCE's, they would all go through
   `MainThread`, which would then run a job after a time too.
2. **The song includes headers of the engine and the sandbox**, for sums and names that both sides must agree on:
   `TempoMap.h`, `Curve.h` (a curve between its points), `AudioRegion.h` (where a clip's sound is in its file, and its
   fades), `Channel.h` (a fader's travel), `Container.h` (a crossover's range), and of the sandbox `PluginInfo.h` (a
   plug-in's parameter) and `Vst3State.h` (its settings in a DAWproject). It makes no engine, but a program with the
   song links the engine's library.
3. **`Playing` is broad**: 18 functions. Editing asks and tells that much. The versions' bounce has three of them, the
   notes and pads heard while editing three more.
4. **A song that nobody plays knows less of its plug-ins.** A plug-in tells its parameters' names, defaults and texts
   only while it is loaded. The song keeps their IDs and their values, so there they can be automated and saved, but not
   named.
5. **A track's input, its arming and its monitoring are the player's to change**, though the song saves them, as each
   change asks the audio devices. The player makes undo steps of its own besides: for a recording, a capture, Bounce in
   Place, Consolidate, and Add Audio Track for an input.
6. **The player knows the song's insides.** It is one way, but it is close: 286 includes in 65 files, 189 of them of
   `internal/` headers. Two files use the immer library through the model's `Immer.h`. Who changes how the song holds
   something still has the player to change.
7. **The song has places for its player**: `Song::setPlaying()`, `setAutomationPasses()` and `setDeviceStateStore()`,
   and the context's `ProjectPlayer`. `PlayerMaker.h` isn't among the `internal/` headers, as the window sees
   `EngineContext.h`, whose class is one.
8. **One test file stands for the cut.** The other tests of editing run as before, on contexts that the tests' engine
   plays: 130 files of the tests include `TestEngine.h`. And the two layers are still in one library, `phazite_core`, so
   nothing here shows that the song links without the player. That is `structure/08-libraries`'s to show.

## What is missing

Nothing else that was asked for. What stays:

- `src/player/plugins/internal/SandboxedInstance.h` says at its top what "the model" asks of a plug-in. It is the player
  that asks now. `structure/10-plugin-class` writes that file anew, so it was left.
- `01-checks.md` has commands for a rule that is gone since commit 30. `06-player-listens.md` says that two calls of
  `update()` stay in `VersionsModel.cpp`. They went with commit 11.
- Two things that look wrong were there before, and are kept:
  - Once a version's bounce was heard, the player keeps it beside the song, though the song is heard again. It reads and
    measures the bounce as the song plays, and a song that is louder stays turned down to the bounce's loudness
    (`ComparisonState::match()`). That ends as another bounce is heard, as this one is deleted, or with the project.
    After a save or a switch of branch the history has forgotten the bounce (`VersionHistory.cpp`, `bounceCompared`):
    deleting it then ends this only at the player's next plan, which finds its file gone.
  - `Progress.h` says that a bounce tells its window which plug-in it waits for. A version's bounce and an old version's
    DAWproject don't.

## Never compiled or run

All of it. The likeliest first errors:

- **An include that a new file lacks**, which shows only without precompiled headers: `SessionPlaying.cpp`,
  `ContextPlayer.cpp`, `PlayedDevice.cpp`, `LoadedPlugins.cpp`, and the new headers.
- **A function that two headers have by one name**, for other parameters, called in a file that includes only the other
  header. Both layers have an `isRecording()`, `getModulatorValue()`, `getTrackInput()`, `findKnownPlugin()` and
  `whenPluginStatesIn()`. And `getPlayheadBeat()`, `movePlayhead()` and `getLoop()` are in `Playhead.h` and `Loop.h` for
  a song, in `TimelineModel.h` for the open project.
- **`tests/SongAloneTests.cpp`**, written by reading alone: how many undo steps each command makes, and its list of the
  commands that stay off without a message loop.
- **Assertions, in a Debug build**: a song has one `Playing` at a time (`Song::setPlaying()`), the one assertion that is
  new; and the main thread's, in a program that makes a song before it gives its main thread.

Where it could behave otherwise than before, though reading found nothing:

- the order in which a context lets go of a song, its session and its versions, as another opens or the app ends;
- a take that is kept as the playhead is moved while it records;
- the example songs, which are made in a context without a player now. The golden songs would show it.

## Reviewed by reading

A second reader went through the draft on 2026-12-24: the commits made by hand one by one, each changed function beside
the old one, the tests' whole diff, and the last tree by scripts that look names up. Nothing was built for it either.

- **Behind each interface:** each function does what its callers did, for the song that plays, for one whose project
  isn't the one played, while a render has the plug-ins, and for a song that nobody plays. Two things go in another
  order, which nobody hears. `Swap::playAlone()` stops its note before it learns that another project plays. And the
  history notes which bounce is compared before that one is put beside the song.
- **Who goes first:** as a context opens another song, and as it ends, nothing asks a `Playing` or a player that is
  gone. No assertion would fire on the way.
- **The main thread:** each program gives it before its first song. What the 26 jobs capture can be copied, as
  `std::function` needs. The 17 places that ask for the thread get the answer that they got.
- **Names, as three compilers look them up:** each include of the 1,517 files names a file. Each name and member used is
  declared in what its file includes, and each class whole where it has to be. Each function is defined once, in the
  layer that declares it. `CMakeLists.txt` has each file once, and the table each text that the code reads, with none
  unread.
- **The audio thread:** the engine, the devices, the sandbox and the helper program changed in comments alone. What the
  song gets of the engine's values is read on the message thread, as it was.
- **A context without a player:** each place that reaches the player through a context has an answer for none. The
  example songs save the same bytes.
- **The tests:** each new one says what the code does, and fails without what it is for. Each older one means what it
  meant, but for the one below.
- **The texts taken from JUCE's description of a plug-in**, and from `PluginIdentity` now: the same, in the same places.
- **The check was run**, with its self-test: by `sh`, `dash` and `bash`, with gawk, and with gawk as a POSIX and as a
  traditional awk. Of 17 faults put into the lines that this branch changed, the self-test finds each. `--range`, `--ci`
  and `--staged` let commit 30 through, which takes a rule out.
- **The merges:** `ai/control-on-device-ux` was merged once more in a clone, and finished as this page says, to 0 for
  every rule. The conflicts in the tables were counted again for each branch: the same.
- **Found and fixed:** nothing in the code that ships. A test of the synth's presets asked for the table that the song
  names, where it means the one that plays. Some comments and docs had the model's headers in the player's folders, the
  model compiling the song, or immer in the model alone. This page said that a bounce which the player keeps can't be
  deleted.
- **In doubt:** no more than "Never compiled or run" names. CI's awk is mawk, which the check's self-test wasn't run
  with.

## Open choices

| Choice | The draft takes | What else there is |
| --- | --- | --- |
| The song layer's folder | `src/model/` | `src/song/`, by `move_files.py`: every path to its 348 files changes |
| `src/model/engine/`, which has `AudioFiles` and `AppInfo` left | The name stays | `src/model/files/` |
| The song's timers, updaters and broadcasters | JUCE's | Through `MainThread` ("What couldn't be undone cleanly", 1) |
| The player's own uses of JUCE's message manager | They stay | `MainThread` there too |
| Takes and the metronome's switch | The song's, as the song saves them | The player's, with what records and counts in |
| A track's input, arming and monitoring | The player's, whole | Split: the song's half sets what is saved, the player's asks the audio devices |
| The player's texts | In `player-*.json`, as an area is a source folder's | Left in `model-*.json` |
| `useJuceMainThread()` | In the services, once for the app, the gallery and the tests | In the app, with a copy in the other two |
| A known plug-in, as the song sees it | The song's own `PluginIdentity` | JUCE's `PluginDescription`, which brings JUCE's plug-in module into the song |
| JUCE's modules in the song | A list in the check: `juce_core`, `juce_events`, `juce_audio_basics`, `juce_audio_formats`, `juce_cryptography` | No list, as before |
| `tests/TestEngine.h` | Here | With `structure/08-libraries` |
| `Playing` | One interface | Three: what plays, what is heard while editing, a version's bounce |
| The names | `Playing`, `LoadedPlugins`, `ProjectPlayer`, `ContextPlayer`, `PlayerMaker`, `MainThread` | Any others |

## With the `ai/` branches

Merged on copies on 2026-12-24, and finished as below until the check counted 0 for every rule:
`ai/control-on-device-ux`, `ai/control` and `ai/amp` each straight onto this branch, the other four after the first.

How many files conflict:

| Branch | With this branch | With its base | After `ai/control-on-device-ux` | After `ai/control` |
| --- | --- | --- | --- | --- |
| `ai/control-on-device-ux` at `e5ad789b` | 12 | 0 | | 14 |
| `ai/control` at `f92715ca` | 15 | 0 | 27 | |
| `ai/models` at `0a92f7bb` | 19 | 10 | 4 | 16 |
| `ai/stems` at `89afae74` | 20 | 11 | 6 | 19 |
| `ai/sounds` at `e83fa252` | 21 | 9 | 5 | 9 |
| `ai/mix-check` at `d666e2cc` | 26 | 14 | 13 | 32 |
| `ai/amp` at `713444d8` | 7 | 1 | 7 | 7 |

**Merge one of the first two before the rest.** All but `ai/amp` have an older `ai/control` in them, which meets this
branch only once then. After the newer `ai/control`, most of what the next four stop at is between these drafts
themselves: 14, 18, 7 and 26 files conflict without this branch too.

What conflicts by this branch's doing, beside what conflicts with the base or between two drafts:

| Branch | Files | What to do |
| --- | --- | --- |
| `ai/control-on-device-ux` | `CMakeLists.txt`, `AppCommands.cpp`, `Main.cpp`, `ProjectSession.cpp`, `ProjectContext.cpp`, `src/services/README.md`, `SettingsPanel.cpp`, `TopBar.cpp`, and the tests of the last two | Both sides' lines, as below |
| | `VersionHistory.cpp`, `src/model/transport/Playback.cpp` | "The assistant's commands" |
| `ai/control` | The same but `Playback.cpp`, and `internal/Playback.h`, `AppCommands.h`, `AppScreen.h` and `TestSong.cpp` | The same |
| `ai/models` and `ai/stems`, after one of the two | `CMakeLists.txt`, `src/services/README.md`, `docs/README.md` | Both sides' lines |
| `ai/sounds`, after one of the two | `CMakeLists.txt`, `AppScreen.h`, `FuzzTests.cpp` | Both sides' lines |
| `ai/mix-check`, after one of the two | `CMakeLists.txt`, `docs/README.md`, `model-mixer.json`, `AppCommands.cpp`, `src/model/README.md`, `internal/ProjectContext.h`, `OfflineRender.h` | Both sides' lines, with this branch's paths |
| `ai/amp` | `CLAUDE.md`, `Import.cpp`, `internal/Import.h`, `DeviceHandle.h`, `DeviceHandle.cpp`, `SongPlayer.cpp`, `FuzzTests.cpp` | "The amp" |

### To finish a merge

First the conflicts. In a block of includes, of `CMakeLists.txt`'s entries or of a table's rows, keep this branch's
lines and add those that the other branch brought new. `PHAZITE_TEXT_AREAS` keeps this branch's list and gets their new
areas. Then, from the repository's root:

```
git add -A
python docs/drafts/structure/move_files.py docs/drafts/structure/05-base.toml --again
python docs/drafts/structure/move_files.py docs/drafts/structure/09-player.toml --again
python docs/drafts/structure/change_uses.py docs/drafts/structure/09-main-thread.toml --again
python docs/drafts/structure/change_uses.py docs/drafts/structure/09-played-device.toml --again
python docs/drafts/structure/change_uses.py docs/drafts/structure/09-device-types.toml --again
python docs/drafts/structure/change_uses.py docs/drafts/structure/09-test-engine.toml --again
python docs/drafts/structure/move_texts.py docs/drafts/structure/09-texts.toml --again
sh tools/format.sh
sh tools/check-architecture.sh --list upward-includes
```

- Each script changes what came with the branch, and nothing else. The last command names every file of the song that
  still includes the player: those are changed by hand. `ai/models`, `ai/stems` and `ai/sounds` have none of their own.
  The merge can be committed once `sh tools/check-architecture.sh` counts 0 for every rule, as the hook refuses it
  before.
- `move_files.py` says twice with `09-player.toml`, under "To know", that `tools/check-architecture.sh` has neither the
  old `player_files` nor the new. That is right, as commit 30 took both out. `move_texts.py` says the same of the list
  of areas in `CMakeLists.txt` where a branch added one.
- A file that included a header which was cut gets one half's. If it needs the other's, the compiler names what is
  missing, and "Where the halves of a cut file are" has the header.
- Code that a branch changed in a file that was cut is changed by hand where it is now, as `split_cpp.py` has no
  `--again`. `git diff 02810812...<branch> -- <the files that were cut>` shows it. `ai/control-on-device-ux` and
  `ai/amp` have such code: below.

### The assistant's commands

`ai/control-on-device-ux` and `ai/control`, while the conflicts are solved:

- `src/model/versions/VersionHistory.cpp`: `runOnMainThread (` in place of `juce::MessageManager::callAsync (`, with
  their captures.
- Each changes a file of the transport's that is gone here: `git rm` it. `ai/control-on-device-ux` changes
  `Playback.cpp`: its three `.assistant = AssistantTools::full` go to `transport.playStop` and `transport.goToStart` in
  `src/player/transport/Playback.cpp`, and to `transport.loop` in `src/model/transport/Loop.cpp`. `ai/control` changes a
  comment in `internal/Playback.h`: its words on `startAtLoop()` go to `internal/Loop.h`.
- `ai/control` alone changes `addSongCommands()` too. It takes both sides' parameters: `CommandRegistry&`,
  `ProjectContext&`, `EngineContext&`, `ProgressHost&`, `const PresetFolders& = {}` (`AppCommands.h` and `.cpp`,
  `Main.cpp`, and in the tests `AppScreen.h` and `TestSong.cpp`).

After the scripts, in `src/model/scripting/`:

| File | What it has | What it takes |
| --- | --- | --- |
| `AssistantEdits.cpp` | `const auto* playback = getSession (context); playback != nullptr && playback->isLentToRender()` | `isRendering (*song)`, of `model/transport/internal/Playhead.h` |
| `ScriptReads.cpp` | `findPluginInstance (song, device)` | `findLoadedPlugin (song, device)`, of `model/plugins/internal/LoadedPlugins.h` |
| `ScriptReads.cpp`, `ScriptValues.cpp` | A plug-in's `createIdentifierString()`, of JUCE's description | `getPluginTypeID()`, below |
| `ScriptReads.cpp`: `listDeviceTypes()`. `ScriptChanges.cpp`, in `ai/control` `ScriptDeviceChanges.cpp`: `insertDevice()` | Take a `const PluginHost&` | Take a `const std::vector<DeviceType>&`. `ScriptCommands.cpp` gives them `getDeviceTypes (context)`, of `model/mixer/MixerModel.h`, and nothing there takes a host or an engine context any more |
| `ScriptChanges.cpp`, in `ai/control` alone: `isTakingAutomation()` | Asks the session's writer | Asks the song, as `06-player-listens.md` has it |
| The same: `play()` and `stop()` | `playOrStop()` and `stopAndReturn()` | `song.getPlaying()->play()` and `stop()`, where it has one and doesn't do so already. `Playing` gets a `stop()` for it, which `SessionPlaying` answers with `stopAndReturn (session.getSong())` |
| `ScriptDeviceChanges.cpp`, in `ai/control` alone | `ManyValuesSetByHand` | `Song::ManyValuesSetByHand` (`06-player-listens.md`) |

The name that a script gives a plug-in stays the text it was, which `LibraryItem::getKey()` (`src/services/Library.cpp`)
writes too:

```cpp
juce::String getPluginTypeID (const PluginIdentity& plugin)
{
    return plugin.format + "-" + plugin.name + "-" + juce::String::toHexString (plugin.identifier.hashCode()) + "-"
           + juce::String::toHexString (plugin.uid);
}
```

In the tests, `ScriptCommandTests.cpp` and `AssistantEditsTests.cpp` take `model/transport/internal/Playhead.h` in place
of the player's `Playback.h`, `ScriptEditTests.cpp` that and `Loop.h`, and the stand-in in `PlayingTests.cpp` gets its
`stop()`.

### The mix's check

`ai/mix-check`'s five files render and measure the song, so they are the player's. Before the scripts run, add them to
the plans: in `09-player.toml`, `"MixCheck*.*"` and `"internal/MixCheck.h"` to what goes of `src/model/mixer/`; in
`09-texts.toml`, `"mixCheck"` and `"commands.mix"` to the groups that go of `model-mixer`.

One include of the song's still points up after them: the project context holds the latest check. `ContextPlayer` can
hold it instead:

- `ContextPlayer::getMixCheck (const ProjectContext&)` makes it when it is first asked for, and `setSong()` first has it
  `forget()`.
- `findMixCheck (const ProjectContext&)`, in `internal/MixCheck.h`, finds it through `getPlayer (context)`, and finds
  none in a context that nobody plays. `MixCheck.cpp` and `MixCheckCommands.cpp` ask that.
- `MixCheck` takes a `const ProjectContext&`, which is all it needs.
- `mixCheckChanged()`, by which the context's listeners hear of a new result, stays the context's.

That is 54 lines in nine files. `MixCheck.cpp`, `MixCheckCommands.cpp` and `tests/MixCheckTests.cpp` include
`model/transport/internal/Playhead.h` too.

### The amp

- `DeviceHandle.h` and `.cpp`: their functions for the amp, without `getInstrumentInfo()` and
  `getInstrumentPlayCounts()`, which are in `src/player/devices/InstrumentLoads.h`.
- `src/player/playback/SongPlayer.cpp`: as `07b-split-model.md` has it, the condition of `getDevice()` too.
- `CLAUDE.md`: their words in the line on the devices. `Import.cpp`, `internal/Import.h` and `FuzzTests.cpp`: the
  includes of both, with `model/devices/SamplerInstrumentModel.h` for the old `internal/SamplerInstruments.h`.
- After the scripts, `AmpSound.cpp` takes `Song::ManyValuesSetByHand` (`06-player-listens.md`), and `tests/AmpTests.cpp`
  gives a preset the known plug-ins: `getPluginHost (...).getIdentities()`, with `player/plugins/internal/PluginHost.h`.

## With the other branches

01, 02, 03, 05, 06 and 07b are in the base. The rest were merged on copies on 2026-12-24 and finished with the same
commands:

- **`main`** at `e716fe70` and **`structure/07b-split-model`** at `f5639daf`: no conflict, and nothing for the scripts.
- **`structure/04-lock-test`** at `78e923d5`: in `docs/design/decisions.md` keep this branch's row on the architecture
  check and that one's on the audio thread; in `docs/juce-workarounds.md` this branch's row on devices and files and
  that one's on the audio thread. The scripts change two paths in `docs/realtime-audit.md`.
- **`structure/07a-split-files`** at `fd6b10ef`: `src/ui/README.md` as `07b-split-model.md` says. In
  `src/services/Library.cpp` take theirs, and give `LibraryItem::getKey()`, which is in `LibraryFavorites.cpp` there,
  the body that it has here.
- **`structure/10-plugin-class`** at `939ed459`: `SandboxedInstance` is its class, with `public LoadedPlugin` as its
  first base and `override` on `getParameterInfos()`, `findParameter()`, `getParameterValue()`, `describeValue()` and
  `readValue()`; the `.cpp` has its includes. In `src/model/README.md` keep this branch's rows. Its words on
  `SandboxedInstance.h` go to `src/player/README.md`.

## To begin with

From the repository's root, after `CLAUDE.md`'s check that no other build runs. The new tests first:

```
git submodule update --init --recursive --depth 1
cmake --preset windows-debug
cmake --build --preset windows-debug --target phazite_tests
ctest --preset windows-debug -R "SongAloneTests|PlayingTests|ProjectPlayerTests|MainThreadTests|EditingWithoutPlayerTests"
```

Then what was cut, area by area: the transport and recording; plug-ins; instruments, meters and freezing; projects,
versions and exports:

```
ctest --preset windows-debug -R "PlaybackTests|RecordingTests|LiveInputTests|MetronomeTests|TransportModelTests|MidiLinkTests|EngineTransportTests|SwapTests"
ctest --preset windows-debug -R "SandboxedPluginTests|PluginParametersTests|DeviceStatesTests|Vst3PluginTests|PluginWindowTests|PresetTests|CatalogueInstallTests|LibraryTests|BrowserTests"
ctest --preset windows-debug -R "SamplerInstrument|PackOfferTests|MixerModelTests|ModulationModelTests|FreezeTests|ConsolidateTests"
ctest --preset windows-debug -R "ProjectTests|ProjectContextTests|Versions|ExportTests|DawProjectTests|ExampleSongTests|AppTests"
```

Then the golden files, the counts of the work that an edit makes, and the audio thread:

```
ctest --preset windows-debug -R "Golden|PerformanceGateTests"
build\windows-debug\phazite_tests_artefacts\Debug\phazite_tests.exe --test-suite=realtime-audit
```

Then every file without precompiled headers and with warnings as errors, as CI builds, which shows a missing include:

```
cmake --preset windows-debug -B build/windows-no-pch -DPHAZITE_PRECOMPILED_HEADERS=OFF -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build/windows-no-pch
```

And the whole, once:

```
cmake --build --preset windows-debug
ctest --preset windows-debug
```
