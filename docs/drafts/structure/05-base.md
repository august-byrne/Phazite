# Draft: base/ as the bottom of the model (branch structure/05-base)

**Drafted, not built.** Nothing here was ever configured, compiled, linked or run, the new test included. The branch
starts from `structure/01-checks`, `structure/02-colour` and `structure/03-version-writes`, merged. What was run:

- `sh tools/check-architecture.sh` and `sh tools/format.sh --changed`, on each commit;
- the three scripts below, each also a second time, which stops it; and `move_files.py` with 15 wrong plans, which it
  refuses, on 22 trees changed after it, which its proof finds, and on each `ai/` branch merged with this one;
- a scan of `src/` for functions that a header of `src/model/base/` declares and another folder defines, and the
  reverse: there is none of either.

The scan and the trials aren't in the repository.

## What is drafted

`src/model/base/` includes nothing of the model's other folders, so the budget of `model-base-upward` goes from 13 to 0.
And it defines all that its headers declare. Eight commits, in this order:

1. **Two declarations** for the two halves of `Notes.cpp`: `clampPitch()` in `NoteValues.h`, which both use, and
   `describeLegato()` in `src/model/notes/internal/Notes.h`, beside the command that it names.
2. **The scripts and their plans**, in this folder.
3. **Ten files moved** into `src/model/base/`: `TempoValues.h` and `.cpp` from `transport/`; `GridSettings.h`,
   `TrackColours.h` and `.cpp` from `arrangement/`; `NoteValues.h` from `notes/`; `ContainerValues.h` from `mixer/`; and
   `ParameterRef.h`, `internal/Devices.h` and `Devices.cpp` from `devices/`.
4. **`Notes.cpp` split.** What `NoteValues.h` declares is defined in `src/model/base/NoteValues.cpp`.
5. **`Grid.cpp` split.** What `GridSettings.h` declares is defined in `src/model/base/GridSettings.cpp`.
6. **Five groups of texts moved** to `resources/strings/en/model-base.json`, as an area is a source folder's: `scales`,
   `chordStamps`, `lanes` and `drums` from `model-notes.json`, and `trackColours` from `model-arrangement.json`.
7. **The two calls that still led up**, with a test: "The three source files" below.
8. **Comments** in `base/` that went by what it may include, and this page.

What the user sees and hears, what a song saves and the undo steps stay as they were. No golden file changes.

### The scripts

Commits 3 to 6 hold what these made and nothing else. On a newer tree they run in this order, from the repository's
root, with Python 3.11 or newer:

```
python docs/drafts/structure/move_files.py docs/drafts/structure/05-base.toml
python docs/drafts/structure/split_cpp.py docs/drafts/structure/05-notes.toml
python docs/drafts/structure/split_cpp.py docs/drafts/structure/05-grid.toml
python docs/drafts/structure/move_texts.py docs/drafts/structure/05-texts.toml
```

Each says at its top how a plan is written and what stops it. A function that `Notes.cpp` or `Grid.cpp` has and the plan
doesn't name stops the split, which prints the line to add to the plan. `split_cpp.py` is the script of
`structure/07a-split-files`, as its second reader left it. The two splits come out of it as they are here, to the byte.

### The three source files

| File | What it asked of another folder | Where that is now |
| --- | --- | --- |
| `DevicesValue.cpp` | `findOwnDevice()`: one of Phazite's own devices by its type | `base/internal/Devices.h`, moved whole with `Devices.cpp`. The list of those devices knows the devices' layer alone |
| `DevicesArea.cpp` | `switchesSidechain()`: whether a parameter turns on or off what a device hears of its sidechain | `base/internal/DevicesValue.h`, as that is a device's own to say. Its other half is beside it: `hearsSidechainAsSet()`, which was a part of the mixer's `hearsSidechain()`. What is left there is whether the device has a source, asked first as before |
| `Selection.cpp` | `hasTrack()`: whether a selected track is still there | The tracks' value says it (`SongTracks::find()`), as the clips' value does of a clip. It finds the master by its ID and nothing for an ID of none, as before |

The test is in `tests/DevicesValueTests.cpp`: "Devices value: every device hears its sidechain but a compressor shaping
transients, and its mode alone switches that". It takes each parameter of each of Phazite's own devices from its lowest
value to its highest. So once `hearsSidechainAsSet()` goes by another parameter too, it fails until
`switchesSidechain()` names that one. The selection has its case already, in `tests/TrackReadersTests.cpp` ("A selected
track stays selected...").

## What is missing

Nothing that was asked for. What stays:

- The check counts includes. That `base/` defines what its headers declare is a rule for whoever reads a change
  (`docs/architecture.md`, "The rules").
- `TempoEntry` and `SignatureEntry` (`internal/TempoMapValue.h`) hold what `TempoChange` and `TimeSignatureChange`
  (`TempoValues.h`) hold, now in one folder. One pair could do.
- `NoteValues` is a file's name and, in `internal/ClipNotesValue.h`, a type's: a note as its clip holds it. The file's
  own type for a note is `NoteData`.

## Never compiled or run

All of it. The likeliest first errors:

- `src/model/base/NoteValues.cpp` and `GridSettings.cpp`, which are new, and what is left of `Notes.cpp` and `Grid.cpp`.
  Their includes were chosen by reading, and a script looked up each name they use of the standard library and of
  Phazite. A missing one shows only without precompiled headers.
- A file that had something through an include that is gone: `Sidechain.h` no longer includes `<string_view>`,
  `DevicesArea.cpp` no longer `Sidechain.h`, `Selection.cpp` no longer `Tracks.h`.
- A text read by its old area: `text::model::notes::scales` is `text::model::base::scales` now. A search by script found
  none left.
- The new test. It leans on the compressor's mode being the one parameter whose lowest value compresses and whose
  highest shapes transients.

## Reviewed by reading

A second reader went through the draft on 2026-12-24: the two merges it starts from, its eight commits one by one, the
scripts, and what calls the changed code in `src/` and `tests/`. Nothing was built for it either.

- **The merges** are what git makes of the three branches, and nothing in one of them is at odds with another.
- **The moves and the splits** were made again on a copy of commit 2: the scripts, with their four plans, gave the trees
  of commits 3 to 6, to the byte. Compared without the scripts, each line is there as often as before and in its order,
  but for includes, paths, the heads of the new files, and the entries and rows that went with a file.
- **The order of includes** changed in 111 files. A walk through every `.cpp` in the order a compiler reads, before and
  after, found no file that now comes before something it names and doesn't include.
- **The split files:** each name they use has its include. No function is used before it is declared, defined twice or
  left unused. Those that `base/`'s headers declare, 460 by a script's count, are defined there.
- **The three source files:** `hearsSidechain()` answers as before for every kind of device. The selection reads the
  same value as before, while an Undo runs too. Its look at a track no longer counts in `countTrackLooks()`. The one
  gate that reads that count, in `tests/PerformanceGateTests.cpp`, held none of the selection's looks.
- **The scripts on trees that differ**, changed by hand, moved already or merged with `ai/mix-check` and `ai/stems`:
  each finished the move, or stopped before it wrote and named the file or the line. `ai/control` was merged in memory
  at `7cee3b74` too, with the outcome that the table below has.
- **Found and fixed:** `move_texts.py` went on past a file that opens the old area with a using-directive, or takes its
  texts from a namespace above the area's. That file wouldn't have compiled. The script names it now and stops. No file
  does so today. And this page was wrong on three merges: the conflict with `structure/04-lock-test`, the rows to keep
  with `structure/07a-split-files`, and how many files conflict once the scripts have run on an `ai/` branch first.
- **In doubt:** no more than "Never compiled or run" names.

## Open choices

| Choice | The draft takes | What else there is |
| --- | --- | --- |
| How much of the notes and the grid goes down | `NoteValues.h` and `GridSettings.h` whole, with their half of `Notes.cpp` and `Grid.cpp` | Only what the song's values need, a key and its scale, in a header of their own, and the rest where it was |
| Where `switchesSidechain()` is | With the device's value, beside its other half | A field of the parameter's description in `src/devices/`. Then each value set by hand looks up its device's description, and `tests/golden/devices/descriptions.txt` changes. Or in `DevicesArea.cpp`, its one caller, away from its other half |
| Where the list of Phazite's own devices is | `src/model/base/internal/` | `src/devices/`: over a hundred uses get another namespace, and the window could then read the list past `getDeviceTypes()` |
| The moved texts | A commit of their own, made by a script | With the files' move. Or left in their old areas, which breaks the rule that an area is a source folder's |
| Headers of other folders that stand on `base/` alone: 82, `commands/internal/Undo.h` the most used | They stay, as `base/` needs none of them and each is its area's own | Moved down too, for the ones that many folders use |

## With the `ai/` branches

Tried in memory and on copies on 2026-12-24, with `ai/amp` at `713444d8`, `ai/control` at `4f1c79bd`,
`ai/control-on-device-ux` at `e5ad789b`, `ai/mix-check` at `d666e2cc`, `ai/models` at `fefbc53a`, `ai/sounds` at
`e83fa252` and `ai/stems` at `f6cc8ca2`.

**Merge the whole branch at once, then finish the move.** Git takes what an `ai/` branch changed in a file that moved to
its new place, `Devices.cpp` in `ai/amp` among them. What a branch added still names the old places. This changes it,
and nothing else:

```
python docs/drafts/structure/move_files.py docs/drafts/structure/05-base.toml --again
```

| Branch | Conflicts that this branch makes | What `--again` changes |
| --- | --- | --- |
| `ai/amp` | None | Nothing |
| `ai/control`, `ai/control-on-device-ux`, `ai/mix-check`, `ai/sounds` | None | 4 includes: `ScriptChanges.cpp`, `ScriptCommands.cpp`, `ScriptValues.h`, `ScriptCommandTests.cpp` |
| `ai/models` | One block of `CMakeLists.txt` | The same and 2 in `ChordDetection.h` |
| `ai/stems` | The same block | The same as in `ai/models` and 1 in `StemsModel.cpp` |

- The block of `CMakeLists.txt` is the entry of `GridSettings.h`, which went, beside those of the branch's own new
  files: keep theirs. If the old entry stays too, `--again` takes it out and says so.
- Merged and finished so, all seven had every include lead to a file, `model-base-upward` at 0 and nothing for the
  formatter to change. None reads a moved text by its old area, or declares in `base/` what it defines elsewhere.
- None changes `Notes.cpp` or `Grid.cpp`, so neither split has to be made again.
- `ai/amp` adds a device. The new test goes through its parameters too.
- To run the scripts on an `ai/` branch first and merge the rest after is worse: with `ai/amp`, eleven files conflict
  that don't otherwise.

## With the other branches

- `structure/07a-split-files`: `src/ui/README.md` conflicts, by what `structure/02-colour` brought: keep that branch's
  two rows on the materials and this one's on `DesignTokens.*`. `split_cpp.py` is the same file on both.
- `structure/10-plugin-class` takes two includes out of `SandboxedInstance.cpp`, one of which this branch changes: leave
  both out.
- `structure/04-lock-test`: `docs/design/decisions.md` conflicts, by what `structure/01-checks` brought: keep this
  branch's row on the architecture check and that one's on the audio thread.
- `device-ux-2026-12-18` at `e716fe70`, one commit after the one that these branches start from: no conflict.

## To begin with

From the repository's root, after `CLAUDE.md`'s check that no other build runs. The files of the change first:

```
git submodule update --init --recursive --depth 1
cmake --preset windows-debug
cmake --build --preset windows-debug --target phazite_tests
ctest --preset windows-debug -R "DevicesValueTests|SidechainTests|SongValuesDevicesTests|SelectionTests|TrackReadersTests"
```

Then what the moved code does, and what counts the work of an edit:

```
ctest --preset windows-debug -R "NoteTests|NoteIDTests|NotesModelTests|ControlLaneTests|ChordValueTests|TimelineTests|TimelineModelTests|SongPlaceTextTests|TempoTests|TrackTests|PerformanceGateTests|Golden"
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
