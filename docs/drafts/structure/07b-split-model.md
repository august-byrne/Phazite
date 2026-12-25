# Draft: SongPlayer.cpp and DawProject.cpp, each split into files (branch structure/07b-split-model)

**Drafted, not built.** Nothing here was ever configured, compiled, linked or run, the tests included. The branch starts
from `structure/06-player-listens` at `e5ea3c37`. What was run, by script:

- `sh tools/format.sh --changed` and `sh tools/check-architecture.sh`, on each commit;
- `split_cpp.py --check` on each of the eight splits: the tree has what the plan makes, to the byte;
- the same splits with a second script, written apart from the tool: the same code in the same files, but for the
  helpers' namespace;
- merges with the `ai/` branches and the other `structure/` branches, in memory;
- the commands of "On a newer tree", on copies: with `ai/amp`, and with a branch made for the trial that changes code
  which moved.

The scripts of these trials aren't in the repository.

## What is drafted

| Commit | What it does | Its plan, in this folder |
| --- | --- | --- |
| 1 | The nine plans, and `split_cpp.py` as `structure/07a-split-files` has it since its review | |
| 2 | The two files made ready, by hand | |
| 3 | What the song player's files share goes into `internal/SongPlayerParts.h` | `07b-1-parts.toml` |
| 4 | Mute, solo and the faders go into `SongPlayerFaders.cpp` | `07b-2-faders.toml` |
| 5 | Automation's curves go into `SongPlayerCurves.cpp` | `07b-3-curves.toml` |
| 6 | The audio clips and their files go into `SongPlayerAudio.cpp` | `07b-4-audio.toml` |
| 7 | Routing and delay compensation go into `SongPlayerRouting.cpp` | `07b-5-routing.toml` |
| 8 | The reader goes into `DawProjectReader.cpp` | `07b-6-reader.toml` |
| 9 | The import, as a new song or as a branch, goes into `DawProjectImport.cpp` | `07b-7-import.toml` |
| 10 | The export's job goes into `DawProjectExport.cpp`, with a header of its own | `07b-8-export.toml` |
| 11 | What is left of `DawProject.cpp` is the writer, and is called `DawProjectWriter.cpp` | `07b-9-writer.toml` |
| 12 | The lists that `compile()` cleared are in a struct made for each compile, by hand | |
| 13 | This page | |
| 14 | What a second reader found: a comment of `SongValues.h`, and this page | |

Commits 3 to 11 are moves alone. Each holds what a script made with its plan: `split_cpp.py` with the first eight,
`move_files.py` with the ninth.

What the user sees and hears, what a song and an export hold and the undo steps stay as they were. No golden file
changes.

### SongPlayer.cpp

| In `src/model/playback/` | What it has | Lines |
| --- | --- | --- |
| `SongPlayer.cpp` | What the player hears of the song and takes of it at once; `compile()`, with the notes, the devices, the containers and the modulation | 1,972 of its 3,286 |
| `SongPlayerFaders.cpp` | Which channels are heard by mute and solo, and each one's fader with the VCAs over it | 225 |
| `SongPlayerCurves.cpp` | The curves, each along the travel of its parameter's control; volume's and pan's | 208 |
| `SongPlayerAudio.cpp` | The audio clips, each at its place in its file; a frozen track's file; a version's bounce compared with the song; what is known of each file on the disk; the inputs that a track hears | 401 |
| `SongPlayerRouting.cpp` | The channels' order, what plays into each, the delays with their rings and taps, the sends' levels, what a render leaves out | 515 |
| `internal/SongPlayerParts.h` | What two or more of these use, the struct among it | 142 |
| `internal/SongPlayer.h` | The class, without the 27 members that commit 12 took out | 642 of its 673 |

### DawProject.cpp

| In `src/model/project/` | What it has | Lines |
| --- | --- | --- |
| `DawProjectWriter.cpp` | A song written: `project.xml`, `metadata.xml` and the zip | 1,146 of `DawProject.cpp`'s 2,823 |
| `DawProjectReader.cpp` | A DAWproject read: its texts, its audio unpacked, what it holds taken into a song | 1,331 |
| `DawProjectImport.cpp` | `importDawProjectAsNew()` and `importDawProjectAsBranch()` | 224 |
| `DawProjectExport.cpp` | The export as a job with its progress: the bounces rendered, then the zip | 200 |
| `internal/DawProjectExport.h` | `startDawProjectExport()`, declared | 24 |
| `internal/DawProject.h` | All else, declared | 167 of its 173 |

`DawProjectExport.cpp` alone needs what plays the song. It has all seven of the player's headers that `DawProject.cpp`
included, so `model-editing-to-player` stays at 80.

### What changed besides the file

The splits, of which `python docs/drafts/structure/split_cpp.py --check --from HEAD~ <its plan>` prints every line that
is new or gone, on the split's own commit:

- What one part alone uses went with it, also from outside the lines that the task gave: `FormatReader` with the audio,
  `getRingRoom()` with the routing, the second `findCurve()` with the curves, each count with what it counts.
- Five helpers and the count `clipsLooked`, which several of the player's files use, left the nameless namespace for
  `phazite::songPlayerInternal`. Three of the helpers are `inline` there: the only three lines of code that differ.
- An include that nothing used went, `WholeState.h` in `DawProject.cpp`.
- `VersionsModel.cpp`, which starts the export, includes the job's header in place of `internal/DawProject.h`.
- The comments, docs and backlog rows that named one of the two files for what moved name the file that has it now.
  `SongValues.h` said that an export takes the song's state whole; that is the import as a branch.

Commit 2, so that the rest could move as it is:

- The player's six counters were one declaration. Each has its own, as they go to three files.
- `SongPlayer::HeldTracks` is defined above the file's helpers, and a separator line went.
- `bounceRate` and `bounceSuffix` are in `internal/DawProject.h`: the writer, the reader and the job each use one of
  them or both. `bounceBlockSize` is beside the job, which alone uses it.
- `internal/DawProject.h` no longer declares `PluginInstances` ahead, which nothing in it names.

### The struct

`SongPlayer::Compiling` (`internal/SongPlayerParts.h`) has what one compile holds of its own: the 20 lists that
`compile()` cleared by hand, seven values that it set anew, and the tempo by which clips are placed, a local of
`compile()` before. It is made as `compile()` starts, handed to the 21 functions that fill it or read it, and gone at
the end. `getHeardInput()` and `replace()` are told the one thing that they read of it, and are static.

`compile()` still clears two lists by hand, `modulated` and `containerChains`, and `readCurves()` a third, `faders`, as
the player reads them between two plans. These and what else a compile leaves in the player for later:

| In the player | Read after the compile by |
| --- | --- |
| `modulated` | `isMoved()`, `setWriting()` |
| `faders` | `getPlayedValue()`, `setWriting()` |
| `containerChains`, `heldStore` | `updateChainAudibility()`; the first by `takeStoreEntry()` too |
| `rendered`, `heldSends`, `heldTracks` | `updateAudibility()` |
| `itemTracks` | `countMoveByHand()` |
| `clipsRead`, `notesRead`, `curvesFrom`, `fadersOf`, `deviceFrom`, `pathLengths`, `pathDestinations`, `leftInto`, `fileKeys`, `audioFolders` | The next compile, which compares with them; `fileKeys` by `playsFile()` too |
| What plays: the nodes, strips, delays, taps, files, curves and notes | The plans, the next compile, and what sets or asks a value between two plans |

Three things are not as they were, line for line:

- **The strips to let go of** are found by the places that `compile()` has of the channels, no longer by a set of the
  plan's strips' IDs. The two hold the same: every channel gets a strip and a place, and the master's strip always
  stays.
- **What the lists held goes as the compile ends**, not as the next one starts. The pads' outputs in `tapParts` are the
  one thing among it that plays, and the player and the plan hold those too.
- **Allocations.** Counted by reading MSVC's library as a Debug build has it, a compile makes 40 allocations that it
  didn't, as each list is made anew. It leaves out four, and one for each channel, nearly all of them the set of IDs that
  went. So the gates' song of 40 tracks, 41 channels with the master, takes 5 fewer, and a song of one track 34 more.
  With libstdc++, whose empty lists allocate nothing, it is one more, and one fewer for each channel. No gate goes over
  its limit by that, and the limits stay as they are. Each gate prints its count.

### On a newer tree

The plans need both files whole, as commit 2 has them last. So what to do with a branch that changed one of them depends
on where that code is now. This shows what it changed:

```
git diff e5ea3c37...<branch> -- src/model/playback/SongPlayer.cpp src/model/project/DawProject.cpp
```

**Code that stayed in `SongPlayer.cpp`**: merge as usual. `ai/amp` is such a branch.

**Code that moved**: git stops at it, in `SongPlayer.cpp` with a conflict over what is gone from there, in
`DawProject.cpp` with `CONFLICT (modify/delete)`. Abort that merge (`git merge --abort`) and make the splits again on a
tree that has the change. In Git Bash, from the repository's root, with Python 3.11 or newer.
`git log --oneline --first-parent e5ea3c37..structure/07b-split-model` lists the hashes:

```
git switch -c structure/07b-again <commit 2> &&
git merge <what structure/07b-split-model has merged since, if anything> &&
git merge <branch> &&
for plan in docs/drafts/structure/07b-[1-8]-*.toml; do
  python docs/drafts/structure/split_cpp.py $plan || break
done
```

What else the merge of an `ai/` branch stops at is in `05-base.md` and `06-player-listens.md`. A plan that stops has
written nothing. Mend it, and go on from it with the ones that are left. After the eighth:

```
git add -N src &&
python docs/drafts/structure/move_files.py docs/drafts/structure/07b-9-writer.toml &&
sh tools/format.sh --changed &&
sh tools/check-architecture.sh &&
git add CMakeLists.txt docs src tests &&
git commit -m "The splits made again" &&
git cherry-pick <commit 12, and what came after it but for merges>
```

Solve what the cherry-pick stops at (`git cherry-pick --continue`). Then that tree becomes the merge of the two
branches:

```
git switch structure/07b-split-model &&
git merge -s ours --no-commit <branch> &&
git restore --source=structure/07b-again --staged --worktree . &&
git commit &&
git branch -D structure/07b-again
```

- **A function, type or constant that no plan knows** stops the first plan of its file, `07b-1-parts.toml` or
  `07b-6-reader.toml`, with the line to paste into its `[stays]`. If it belongs with what goes to a new file, paste it
  into that file's plan too.
- **Includes.** Each plan's `drops` names those that the old file needs no longer. Newer code that stays there may need
  one, such as `<cmath>`. The tool can't see that.
- **The cherry-pick of commit 12** stops where the newer code is beside a line that it changed. And what merges without
  a conflict can still use a member that is in the struct now. The commit's change of `internal/SongPlayer.h` has their
  names.
- Don't run a plan with `--again` on this branch's head: it writes over the new files, which commit 12 changed since.

## What is missing

Nothing that was asked for is left out. That the golden renders and the pictures are unchanged, only a build can show.
What stays:

- `compile()` is one function of 326 lines still, `addDevices()` one of 152. The class is one too: its header declares
  what all five files define.
- No test is new, as nothing changed that a test can see. The tests, the golden files and the gates are the check.
- The row of `docs/backlog.md` on the previews' sync and the song player's size stays open. This draft is its second
  half.

## Never compiled or run

All of it. As far as reading shows, nothing behaves otherwise, and none of this code runs on the audio thread. The
likeliest first errors:

- **Commit 12**, by far: a reference among the struct's members, set by a designated initializer; the lambdas that
  capture the struct; the two functions that are static now.
- `using namespace songPlayerInternal;` in `SongPlayer.cpp`, `SongPlayerAudio.cpp` and `SongPlayerRouting.cpp`. A newer
  tree that has one of its names in `phazite` too makes the call ambiguous.
- An include that a new file lacks. One of JUCE's or of the standard library's shows only without precompiled headers.
- A finding of clang-tidy's analyzer, which CI runs over the files that a push changes. It reads one file at a time, so
  it no longer sees into a function that is in another file now.

## Reviewed by reading

A second reader went through the draft on 2026-12-24: its commits one by one, each changed file whole, and what calls the
changed code in `src/` and `tests/`. Nothing was built for it either.

- **The moves**, held against the two old files by another script than the tool: the 115 pieces of `SongPlayer.cpp` and
  the 49 of `DawProject.cpp` are each in one file, once and in their order. The three `inline` are all that differs.
- **`compile()`, old beside new, with the 21 functions:** nothing but `compile()` and what it alone calls read or set the
  27 members, and it has no way out but its end. So no later compile and no call between two plans leaned on what they
  held. What stays in the player is cleared and set at the same moments.
- **The strips let go of:** each channel with a place has a strip, and the reverse. Each `places[...]` before that line
  asks for a channel that has one by then, or gives a channel its own.
- **Threads:** a session and a render each compile with a player of their own, on the message thread, and nothing in a
  compile starts another. The struct goes on that thread too, and is never the last owner of something that still plays.
- **The new files as three compilers read them:** each name that they use is declared in something they include. Of the
  579 files that see a changed header, two see fewer headers than before, and neither uses a name of those. The 92
  functions that the class declares and the DAWproject's 16 have one definition each, of the same parameters. So have the
  counts and the tests' seams.
- **The tests:** what they call is declared as it was, and each means the same.
- **The commands of "On a newer tree" and the merges** were tried again on copies. They stop where this page says and end
  in the trees that it says.
- **Found and fixed:** nothing in the code or the tests. `SongValues.h` still named `Export.cpp` among what takes the
  song's state. An export doesn't: it compiles the song on the message thread. This page's table of what stays in the
  player had left out `faders` and `playsFile()`, and had `takeTrackSwitches()` read what it sets. Its count of
  allocations was for 40 tracks alone. Its command for the hashes listed other branches' commits too.
- **In doubt:** no more than "Never compiled or run" names.

## Open choices

| Choice | The draft takes | What else there is |
| --- | --- | --- |
| The export's job | A fourth file, with a header of its own | In the writer. The writer then needs what plays the song |
| What is left of `DawProject.cpp` | Renamed `DawProjectWriter.cpp`, in a commit of its own | The old name: leave out commit 11 |
| The helpers that several of the player's files use | In `phazite::songPlayerInternal` | Straight in `phazite`: `internal` in the first plan |
| `findCurve()` by a device's ID and a parameter's | With the curves | In `SongPlayer.cpp`, which asks it for the curves of sends and chains |
| The struct | Made anew for each compile | One that the player keeps, with a function that empties it: its lists' own allocations are spared |
| The notes, and what decides whether a track's are kept | In `SongPlayer.cpp` | `SongPlayerNotes.cpp`, about 200 lines |
| The gates' limits on allocations | As they are, until someone measures | 5 lower each, by the count above |

## With the `ai/` branches

Merged in memory on 2026-12-24: `ai/control` at `b0a22a93`, `ai/control-on-device-ux` at `e5ad789b`, `ai/models` at
`fefbc53a`, `ai/stems` at `f6cc8ca2`, `ai/sounds` at `e83fa252`, `ai/mix-check` at `d666e2cc` and `ai/amp` at
`713444d8`. None of them changes `DawProject.cpp` or `SongPlayer.h`, and `ai/amp` alone changes `SongPlayer.cpp`, 69
lines of code that stayed there. So a plain merge does for all seven.

| Branch | Conflicts that this branch makes | What to do |
| --- | --- | --- |
| `ai/amp` | Two, in `SongPlayer.cpp` | Below |
| `ai/mix-check` | None of its own. The one that `structure/06-player-listens` makes in `src/model/README.md` takes in two rows more | Of the rows of `playback/`, keep theirs of `OfflineRender.h` and this branch's of the others |
| The other five | None | Nothing |

In `ai/amp`'s merge:

1. Over `changesLatency()`: take their comment, and leave out `getRingRoom()`, which is in `SongPlayerRouting.cpp` now.
2. At the end of `getDevice()`: take their half.
3. A little above that, a condition merges without a conflict and wouldn't compile, as its three lists are in the
   struct's `changes` now:

   ```cpp
   if (node != nullptr && &node->getDeviceInfo() == info
       && (fileWritten || compiling.changes.sounds.contains (id)
           || (compiling.changes.soundsSet.contains (id) && ! compiling.changes.soundsTaken.contains (id))))
   ```

Solved so, the tree is the one that the commands of "On a newer tree" make with `ai/amp`, to the byte.

- The counts of `model-editing-to-player` in each merge are those that `06-player-listens.md` gives.
- Of these branches' new files, `MixCheck.cpp` (`ai/mix-check`) alone uses `SongPlayer`: its constructor and `RenderOf`,
  which are as they were.
- Files that both sides change, each in other places: `CMakeLists.txt` and `src/model/README.md` in all of them;
  `VersionsModel.cpp`, `docs/juce-workarounds.md` and `docs/known-bugs.md` in all but `ai/amp`; and
  `docs/design/projects-saving-export.md` in `ai/stems`.

## With the other branches

- `structure/07a-split-files` at `fd6b10ef`: `src/ui/README.md` conflicts, by what `structure/02-colour` brought. Keep
  that branch's two rows on the materials and this one's on `DesignTokens.*`.
- `structure/05-base`, `structure/06-player-listens`, `structure/04-lock-test`, `structure/10-plugin-class` and `main`
  at `e716fe70`: this branch adds no conflict.
- A branch that moves the player's files out of `src/model/` finds all that the DAWproject needs of them in
  `DawProjectExport.cpp`.

## To begin with

From the repository's root, after `CLAUDE.md`'s check that no other build runs. The files of the player first, then
those of the DAWproject:

```
git submodule update --init --recursive --depth 1
cmake --preset windows-debug
cmake --build --preset windows-debug --target phazite_tests
ctest --preset windows-debug -R "EnginePlaybackTests|PlaybackTests|PlanSwitchTests|SidechainTests|DrumSamplerTests|FreezeTests|ExportTests|SongValuesSendsTests|SongValuesTracksTests|SongValuesTracksKeeperTests|CurveValuesTests|AutomationModelTests|PluginParametersTests|ModelFuzzTests|RandomSongTests"
ctest --preset windows-debug -R "DawProjectTests|DeviceReadersTests|TrackReadersTests|SendsValueTests|CleanUpTests|^FuzzTests|InconsistentProjectTests|VersionsOpenTests|XmlReaderTests|AppTests"
```

After random edits, `ModelFuzzTests` and `RandomSongTests` compare the plan of a player that has compiled before with a
new player's. What the struct could break shows there first. Then the golden renders, the player's gates and the audio
thread:

```
ctest --preset windows-debug -R "Golden|PerformanceGateTests"
build\windows-debug\phazite_tests_artefacts\Debug\phazite_tests.exe --test-suite=realtime-audit
```

Then every file without precompiled headers and with warnings as errors, as CI builds, which shows a missing include:

```
cmake --preset windows-debug -B build/windows-no-pch -DPHAZITE_PRECOMPILED_HEADERS=OFF -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build/windows-no-pch
```

Then whole songs and pictures against the code before this branch, which gets a folder beside this one:

```
git worktree add ../Phazite-before e5ea3c37
```

In each of the two, in PowerShell, with two empty folders made for it, and optimized, as whole songs take long in a
Debug build:

```
git submodule update --init --recursive --depth 1
cmake --preset windows-profile
cmake --build --preset windows-profile --target phazite_tests
$env:PHAZITE_SONG_EXPORT = "<folder for the songs>"
$env:PHAZITE_SITE_PICTURES = "<folder for the pictures>"
build\windows-profile\phazite_tests_artefacts\RelWithDebInfo\phazite_tests.exe --test-suite=song-export --no-skip
build\windows-profile\phazite_tests_artefacts\RelWithDebInfo\phazite_tests.exe --test-suite=site-pictures --no-skip
```

The first suite writes each example song's mix and stems. The second paints the window's parts, the mixer and the
devices as a song plays. Run both twice with the old build first, to see what differs from run to run anyway. Where two
folders are the same, this prints nothing:

```
git diff --no-index --stat <folder before> <folder after>
```

And the whole, once:

```
cmake --build --preset windows-debug
ctest --preset windows-debug
```
