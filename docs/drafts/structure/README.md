# Bringing an older branch into the new structure

The ten changes that the audit of Phazite's structure asked for (2026-12-24) are in `main` since 2026-12-25. The
[changelog](../../changelog.md) says what they are, and [architecture.md](../../architecture.md) how the code is laid
out now. A branch that was begun before them still has the old files, folders, functions and texts. This page says how
to join the two, and what each of the `ai/` drafts needs.

The scripts here made every move and split, each in a commit of its own, and finish it on a branch that comes later.
This folder goes once the last of those drafts is merged or dropped, `rename_model.py` has run, and the last branch
begun before it has joined.

The ten changes' own pages, with what a second reader found and every choice that was made, are in the history:
`git show c16ba49e:docs/drafts/structure/09-song-and-player.md`, and the same for `01-checks`, `02-colour`,
`03-version-writes`, `04-lock-test`, `05-base`, `06-player-listens`, `07a-split-files`, `07b-split-model`,
`08-libraries` and `10-plugin-class`.

## Where things are now

| Was | Is |
| --- | --- |
| One library, `phazite_core`, and `phazite_use_core()` | A library for each layer, and `phazite_juce` for JUCE. A program links the ones whose headers its files include |
| What plays, records and renders, in `src/model/` | `src/player/`, a layer above it, with the same area folders |
| `src/ui/theme/Materials.cpp` | That and `MaterialsClassic.cpp`, `MaterialsPorcelain.cpp`, `MaterialsSlate.cpp`, `MaterialsShapes.*` |
| `src/services/Library.cpp` | That and `LibraryIndex.cpp`, `LibraryKeptIndex.cpp`, `LibraryTags.cpp`, `LibraryFavorites.cpp` |
| `SongPlayer.cpp` | That and `SongPlayerFaders.cpp`, `SongPlayerCurves.cpp`, `SongPlayerAudio.cpp`, `SongPlayerRouting.cpp`, in `src/player/playback/`. What `compile()` cleared by hand is in the struct `Compiling` |
| `DawProject.cpp` | `DawProjectWriter.cpp`, `DawProjectReader.cpp` and `DawProjectImport.cpp` in `src/model/project/`, `DawProjectExport.cpp` in `src/player/project/` |
| `TempoValues`, `GridSettings.h`, `TrackColours`, `NoteValues.h`, `ContainerValues.h`, `ParameterRef.h`, `internal/Devices.h` in their areas | `src/model/base/` |
| `juce::Colour` in the model | `phazite::RgbColour` |
| JUCE's message manager, in the model | `runOnMainThread()` and `isMainThread()` (`src/model/base/MainThread.h`) |
| The tests' engine, in `TestHelpers.h` | `tests/TestEngine.h`, which a test that plays includes |

Files that had both halves were cut:

| Cut, in `src/model/` | The song's half, in `src/model/` | The player's half, in `src/player/` |
| --- | --- | --- |
| `transport/Playback.*` and `Recording.*` | `transport/internal/Playhead.h` (the playhead, where playback starts, the song's end, whether it plays or records) and `Loop.h` (the loop, punch) | `transport/internal/Playback.h`, `Recording.h`, and `transport/PlaybackModel.h` |
| `transport/RecordingModel.*` | `arrangement/ClipTakes.h`, with one in `internal/` | `transport/RecordingModel.h` |
| `transport/Metronome.*` | The same files: whether it is on | `transport/internal/CountIn.h`: the count-in and the commands |
| `transport/TransportModel.*`, `arrangement/TimelineModel.*` | The same files | `transport/PlaybackModel.h` |
| `engine/LiveInput.*` | `transport/internal/LiveTrack.h` | `engine/internal/LiveInput.h` |
| `devices/SamplerInstruments.*`, `SamplerInstrumentModel.h` | `devices/internal/InstrumentPaths.h`, `SamplerInstrumentModel.h` | `devices/internal/SamplerInstruments.h`, `devices/InstrumentLoads.h` |
| `devices/DeviceHandle.*` | The same files | `devices/PlayedDevice.h`, `devices/InstrumentLoads.h` |
| `mixer/Freeze.cpp`, `FreezeModel.h` | The same files | `mixer/Freezing.h` |
| `mixer/MixerModel.*` | The same files | `mixer/PlayedLevels.h`, `plugins/ReloadedPlugins.h` |
| `modulation/ModulationModel.*` | The same files | `modulation/PlayedModulators.h` |
| `project/ProjectContents.h`, `base/internal/DevicesValue.h` | `plugins/PluginState.h`, `base/PluginIdentity.h` | |

## To finish a merge

First the conflicts. In a block of includes, of `CMakeLists.txt`'s entries or of a table's rows, keep `main`'s lines and
add those that the branch brought new. `PHAZITE_TEXT_AREAS` keeps `main`'s list and gets the branch's new areas. Then,
from the repository's root, with Python 3.11 or newer:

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
  still includes the player: those are changed by hand. The merge can be committed once `sh tools/check-architecture.sh`
  counts 0 for every rule, as the hook refuses it before.
- **Look at which list each new file stands in** in `CMakeLists.txt`: its folder's library. In another one it compiles
  and links all the same, so nothing tells.
- `move_files.py` says under "To know" that `tools/check-architecture.sh` has neither the old `player_files` nor the
  new, and that `src/model/README.md` has neither the old lines nor the new. Both are right, as later commits took those
  lines out. `move_texts.py` says the same of the list of areas in `CMakeLists.txt` where a branch added one.
- A file that included a header which was cut gets one half's. If it needs the other's, the compiler names what is
  missing, and the table above has the header.
- A target of the branch's own that has `phazite_use_core()` stops the configure. It links what its files include
  instead.

**Code that a branch changed in a file that was split** is carried over by hand, to where that code is now:
`git diff <where the branch left main>...<branch> -- <the file>` shows it. Where there is much of it, the split can be
made again on the newer file: `split_cpp.py --help` says how, and `07a-split-files.md` and `07b-split-model.md` in the
history give the commands for their files.

## What each `ai/` draft needs

As the drafts stood on 2026-12-25. Each was merged with `main` on a copy; the amp's was finished to 0 for every rule.
None of it was compiled. The table has what the structure adds. All but the amp conflict in more files, with AI Control
as it is in `main` or with each other.

| Draft | Files that conflict by the structure | What to do |
| --- | --- | --- |
| `ai/models` at `33721f34` | `CMakeLists.txt`, `docs/README.md`, `src/services/README.md` | Both sides' lines. `phazite_data` PRIVATE on `phazite_services`, for `ModelStore.cpp` |
| `ai/stems` at `b2d0ccb9` | The same, and `tests/README.md` | The same. In `tests/README.md` keep its paragraph on the test that checks nothing unless it is given a file, and `main`'s on the audit. While it has ONNX Runtime: `phazite_fetch_onnxruntime(phazite_services)` after the services' list in place of `phazite_core`, `ModelRunner.cpp` among the files that skip the precompiled header, and `phazite_add_onnxruntime(phazite_tests)` kept |
| `ai/sounds` at `2adfe939` | `CMakeLists.txt`, `tests/AppScreen.h`, `tests/FuzzTests.cpp` | Both sides' lines |
| `ai/amp` at `ef929f1b` | `CLAUDE.md`, `CMakeLists.txt`, `Import.cpp`, `internal/Import.h`, `DeviceHandle.h`, `DeviceHandle.cpp`, `SongPlayer.cpp`, `tests/FuzzTests.cpp` | "The amp" |
| `ai/mix-check` at `f85968e8` | `CMakeLists.txt`, `docs/README.md`, `model-mixer.json`, `src/model/README.md`, `internal/ProjectContext.h`, `OfflineRender.h` | "The mix's check" |

A command that a draft adds for AI Control asks the song's own interfaces, as those in `src/model/scripting/` do:
`isRendering()`, `findLoadedPlugin()`, `getPlaying()`, `getAutomationPasses()`.

### The amp

- `CMakeLists.txt`: `phazite_nam` PRIVATE on `phazite_devices`, in place of `phazite_core`: that line merges without a
  conflict and stops the configure. r8brain-free-src's folder on `phazite_devices` too, for `RateMatch.cpp`.
  `NamCapture.cpp` and `RateMatch.cpp` skip the precompiled header. Keep the draft's two lines on `phazite_nam` in the
  tests' part.
- `CLAUDE.md`: its words in the line on the devices, and its row of `external/`, with `phazite_devices` where that says
  `phazite_core`.
- `Import.cpp`, `internal/Import.h` and `FuzzTests.cpp`: the includes of both, with
  `model/devices/SamplerInstrumentModel.h` for the old `internal/SamplerInstruments.h`.
- `DeviceHandle.h` and `.cpp`: its functions for the amp, without `getInstrumentInfo()` and `getInstrumentPlayCounts()`,
  which are in `src/player/devices/InstrumentLoads.h`.
- `SongPlayer.cpp`: over `changesLatency()` its comment, without `getRingRoom()`, which is in `SongPlayerRouting.cpp`;
  at the end of `getDevice()` its half. A little above that, a condition merges without a conflict and doesn't compile,
  as its three lists are in the struct's `changes` now:

  ```cpp
  if (node != nullptr && &node->getDeviceInfo() == info
      && (fileWritten || compiling.changes.sounds.contains (id)
          || (compiling.changes.soundsSet.contains (id) && ! compiling.changes.soundsTaken.contains (id))))
  ```

- After the scripts: `Song::ManyValuesSetByHand` in `AmpSound.cpp`, line 138. In `tests/AmpTests.cpp` a preset is given
  the known plug-ins, `getPluginHost (...).getIdentities()`, with `player/plugins/internal/PluginHost.h`. And in
  `tests/RealtimeAuditTests.cpp` its two scenarios call the guard by its new name, `checkPlaybackStaysClean()`, which
  holds the amp to its locks too, on Linux.

### The mix's check

Its five files render and measure the song, so they are the player's. Before the scripts run, add them to the plans: in
`09-player.toml`, `"MixCheck*.*"` and `"internal/MixCheck.h"` to what goes of `src/model/mixer/`; in `09-texts.toml`,
`"mixCheck"` and `"commands.mix"` to the groups that go of `model-mixer`. The scripts leave their entries of
`CMakeLists.txt` in `phazite_model`'s list: take them into `phazite_player`'s. `src/engine/analysis/MixMeter.*` is the
engine's.

One include of the song's still points up after them, as the project context holds the latest check. `ContextPlayer` can
hold it instead:

- `ContextPlayer::getMixCheck (const ProjectContext&)` makes it when it is first asked for, and `setSong()` first has it
  `forget()`.
- `findMixCheck (const ProjectContext&)`, in `internal/MixCheck.h`, finds it through `getPlayer (context)`, and finds
  none in a context that nobody plays. `MixCheck.cpp` and `MixCheckCommands.cpp` ask that.
- `MixCheck` takes a `const ProjectContext&`, which is all it needs.
- `mixCheckChanged()`, by which the context's listeners hear of a new result, stays the context's.

`MixCheck.cpp`, `MixCheckCommands.cpp` and `tests/MixCheckTests.cpp` include `model/transport/internal/Playhead.h` too.

## The scripts and their plans

Each script says at its top how a plan is written and what stops it. In the order in which they were run:

| Script | Plans | What they made |
| --- | --- | --- |
| `move_files.py` | `05-base.toml` | The song's foundation, `src/model/base/`, with what it needs |
| `split_cpp.py` | `05-notes.toml`, `05-grid.toml` | The halves of `Notes.cpp` and `Grid.cpp` that went there |
| `move_texts.py` | `05-texts.toml` | Their texts |
| `split_cpp.py` | `materials.toml`, `library.toml` | The looks' files and the browser's library's |
| `split_cpp.py` | `07b-1-parts.toml` to `07b-5-routing.toml` | The song player's files |
| `split_cpp.py` | `07b-6-reader.toml`, `07b-7-import.toml`, `07b-8-export.toml` | The DAWproject's files |
| `move_files.py` | `07b-9-writer.toml` | What was left of `DawProject.cpp`, called `DawProjectWriter.cpp` |
| `split_cpp.py` | `09-transport.toml`, `09-instruments.toml`, `09-freezing.toml`, `09-played.toml` | The files that had both the song's half and the player's |
| `change_uses.py` | `09-main-thread.toml`, `09-played-device.toml`, `09-device-types.toml`, `09-test-engine.toml` | The callers of what got another name or another place |
| `move_files.py` | `09-player.toml` | `src/player/` |
| `move_texts.py` | `09-texts.toml` | The player's texts |
| `split_cpp.py` | `08-runner.toml` | The tests' runner, apart from `phazite_tests`' own `main()` |

`rename_model.py` hasn't run yet. It renames `src/model/` to `src/song/` once the drafts are in
([the backlog](../../backlog.md)), and says at its top how a branch that was begun before that joins.
