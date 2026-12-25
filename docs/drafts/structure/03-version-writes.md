# Draft: uncounted version writes, and four editing rules moved into the model (branch structure/03-version-writes)

**Drafted, not built.** Nothing here was ever configured, compiled, linked or run, the tests included. What was run, on
each commit: `sh tools/format.sh --changed` and `sh tools/check-architecture.sh`. The branch starts from
`device-ux-2026-12-18` at `6566d595`.

## What is drafted

Eight commits, in this order:

1. **Known bug 291, with two tests that show it.** An unsaved project's folder is deleted under a read of its versions
   that still writes there.
2. **Its fix**, in `src/model/versions/VersionHistory.cpp`: "The writes" below.
3. **Slicing a note.** `canSplitNote()` and `splitNotes()` are in the notes' code (`src/model/notes/`), as
   `splitClips()` is in the clips'. The piano roll's Slice tool keeps its grid and its undo step, "Split Note".
4. **Quantize Clips.** `quantizeClips()` is in the clips' code (`src/model/arrangement/`). The playlist hands it the
   selected clips and its grid's lines.
5. **Tempo limits.** `TempoChange::minGap` and `TempoChange::maxBend` are in `src/model/transport/TempoValues.h`.
   `moveTempoChange()` keeps the gap; `setTempoCurve()` and `bendTempoRamp()`, a new one, keep the bend. The tempo lane
   hands them what the mouse gives.
6. **Imported audio.** `importDawProjectAsNew()` (`src/model/project/DawProject.cpp`) makes the new project's `Audio`
   folder, moves the unpacked files into it and takes the DAWproject in. `ProjectSession::importUnpacked()` still makes
   the project and says what couldn't come in.
7. **This page**, and the folder's line in `docs/README.md`.
8. **What a second reader changed**, in words alone: "Reviewed by reading" below.

Nothing was moved or split as it stood, so there is no script to run again.

Each of the four rules has tests that run without a window: in `tests/NoteTests.cpp` and `tests/NotesModelTests.cpp`; in
`tests/ClipTests.cpp`, `tests/PlaylistModelTests.cpp` and `tests/AutomationFollowsClipsTests.cpp`; in
`tests/TempoTests.cpp`; and in `tests/DawProjectTests.cpp`.

Two older cases expect something else now. In `tests/AppTests.cpp`, the one about restoring an untitled project after a
crash waits for a closed project's folder to go, which it expected at once. In `tests/TempoTests.cpp`, a tempo change
moved onto another's beat stays a gap from it, where the model put both on one beat.

What the user sees and hears stays as it was, with the same undo steps, and no golden file changes. A project file may
still hold a ramp bent further than the tempo lane bends one. It opens, plays and is saved as the file has it, and comes
within the limit once it is bent, as it did under the lane's drag.

## The writes

`VersionHistory::run()` gives a job to the history's thread as one that writes or one that reads. As a history goes, its
writes are finished and its reads are let go: one that hasn't begun never runs. These are given as reads, and write into
the project's folder all the same:

- a switch of branch (`keepLeftIn()`), a merge worked out (`keepSongBeforeMerge()`) and a merge put into the song
  (`finishMerge()`), each of which keeps the song as it was before it in the store;
- a DAWproject brought in as a branch (`importDawProjectAsBranch()`), which unpacks its audio into `Audio` and keeps its
  song in the store;
- a history's first read, which joins the store's packs (`sweepStore()`), and the copies of another computer's versions
  (`adoptVersions()`), which only tests turn on.

**What the folder waits for.** Its deletion (`whenNoVersionsWriteInto()`) waits until no job is left on the thread of a
history that went, whatever each was given as. A job counts from the moment it is given until what it holds is gone. So
none is missed for being given as the wrong kind, and none begins unseen between its own look at `closing` and the
folder's look at the count. No other comes, as only a history that is still there gives its thread jobs, on the message
thread.

Once a first save has moved the project, its history is in the new folder, so the old one's deletion, as the project
closes, waits for none of its jobs. None writes there by then: the versions are copied on the history's thread, after
every job given before the copy, and no command's read begins until the project has moved.

**What stays counted as the user's work.** `writesLeft` counts commits and snapshots, as before. The quit's window goes
by it (`countVersionsBeingFinished()`, `getProjectsBeingFinished()`), and Clean Up Unused Audio (`isWriting()`), which
can't be asked for while a command's read holds the window.

**At a quit**, Phazite waits for these threads as it ends (`waitForVersionsFinished()`), as before, and now runs what
waited for them. A program that ends without that call leaves the folder, marked, to the next start.

**Why the two tests fail before the fix**, by reading:

- `tests/AppTests.cpp`, "An unsaved project closed while a branch's song is read keeps its folder...". A switch always
  writes a pack, as the song it leaves names its branch and no version's song does. The test holds that write once the
  pack is whole in its temporary file, and closes the project as a quit does. No job given as a write is left, so the
  folder is deleted at once (on Windows too: none of its files is open), and the first `CHECK (folder.isDirectory())`
  fails. Let go, the write doesn't find its temporary file, where JUCE's `TemporaryFile` asserts in a Debug build. With
  the fix the job counts until it is over, and the folder goes then.
- `tests/VersionsKeptWholeTests.cpp`, "A folder's deletion waits for the read under way...".
  `whenNoVersionsWriteInto()` runs its action at once, so the first `CHECK_FALSE (*ran)` fails. With the fix the action
  runs once the held read is let go, and the read behind it never runs.

Both let go of what they hold as they end, so neither hangs.

## What is missing

Nothing that was asked for. What stays:

- The line in `docs/changelog.md`, under "The known bugs", that says 291 is fixed.
- Known bug 240, rewritten to what is left of it: a tempo change moved between two that are a 64th of a beat apart or
  less.

## Never compiled or run

All of it. Two tests lean on what reading can't settle:

- `tests/AppTests.cpp`, 2587 to 2596, the end of the new test: the folder is deleted in one attempt. A virus scanner
  that holds the pack just written would keep it there on Windows, and only these last checks would fail. Look first at
  whether a `.pack` is all that is left in it.
- `tests/TempoLaneTests.cpp`, 335 to 366: two drags with the mouse, at places worked out from the default zoom. If one
  changes nothing, look first at whether it began on the point or the handle, inside the lane.

## Reviewed by reading

A second reader went through the draft on 2026-12-24: the seven commits before its own, one by one, with what calls the
changed code in `src/`, `tests/` and `tools/`, and JUCE 9.0.5's sources where the code leans on them. Nothing was built
for it either.

- **Found and fixed:** `docs/design/versions.md` and two comments in the versions' code said that a read under way stops
  at its next step as its history goes. The first read and Verify History do. A switch's and a merge's go on to their
  end, as `docs/backlog.md` had it of a merge's. The folder waits for either kind, so the code stays as it was.
- **The wait for the folder:** what waits is run on the message thread, with no lock held. Each way that a project
  closes lets its history go before it asks for the folder. The last job on each thread kept brings the next look at
  what waits, so nothing waits for ever while the message loop runs.
- **The two tests of the first commit** fail on it and hold on the second, by the code.
- **The four rules**, as the window reaches them, old and new side by side: the same clips, notes, tempos and files,
  under the same undo steps.
- **Worked out again by script:** the tempos that `tests/TempoTests.cpp` expects, from `Curve.cpp` and `TempoMap.cpp`.
  The pieces of Studio One's text that `tests/DawProjectTests.cpp` replaces are each there once.
- **Found and left**, as the base has it too: a DAWproject imported as a new project loses clips where two of its paths
  hold files of one name and the same bytes. `unpackEntry()` (`src/model/project/DawProject.cpp`) gives the second path
  the file it made for the first. `importDawProjectAsNew()` moves that file for the first path and finds it gone for the
  second, whose clips are left out and said to be audio clips whose files aren't in it. An import as a branch moves no
  file and keeps them. It is known bug 292. Known bug 293 is from the review of `structure/10-plugin-class`, and what the
  drafts' readers found besides is a row of `docs/backlog.md`: this branch has them all, as it changes those pages.
- **In doubt:** no more than the two tests above.

## Open choices

| Choice | The draft takes | What else there is |
| --- | --- | --- |
| What an unsaved project's folder waits for | Every job left on the thread of a history that went | A count of the jobs that run, each counting itself before it looks at `closing`; or a third kind of `Work`, for reads that write, with an assertion where the store writes |
| What still waits at a quit | `waitForVersionsFinished()` runs it | The folder stays, marked, and goes at the next start |
| The bug's number | 291, as `ai/control-on-device-ux` has a 290 of its own | The next free one when the branches meet |
| Where the Slice tool asks whether a note can be split | Before it begins its step (`canSplitNote()`): a step begun for nothing would keep a Swap being tried, and count as a move by hand | It begins the step, and `splitNotes()` does nothing |
| Splitting notes among the random edits (`tests/RandomEdits.cpp`) | Not added: one more kind of edit changes what every seed makes | Added |
| The automation under the clips that Quantize moves | It stays where it is, as before | It goes along, as it does with a nudge and a drag, and as `docs/design/decisions.md` has it of clips that move |
| Who keeps the gap between tempo changes | `moveTempoChange()`, whoever calls it | A function that the lane asks before it moves one |
| A tempo change between two that leave no room for the gap (known bug 240) | It lands a 64th of a beat after the one before, as the lane had it | It stays on its beat and only its bpm changes, which closes the bug |
| The curves a project file may hold (`Schema.h`, `tests/golden/format/song-schema.json`) | -1 to 1, as it was | Narrowed to the bends an edit makes, and to -1 and 1, which are steps: no longer one range |
| What `importDawProjectAsNew()` does | Everything that fills the new project: the audio moved, the DAWproject taken in, the files no clip plays deleted | The move alone, with the rest left in the session |

## With the ai/ branches

Read through git on 2026-12-24: `ai/control` at `4f1c79bd`, `ai/models` at `fefbc53a`, `ai/stems` at `f6cc8ca2`,
`ai/sounds` at `e83fa252`, `ai/amp` at `713444d8`, `ai/mix-check` at `d666e2cc`, and `ai/control-on-device-ux` at
`e5ad789b`, which is `ai/control` merged into the commit this branch starts from, and two commits more.

- **All but `ai/amp`** change `VersionHistory.cpp`, `VersionsModel.h`, `internal/VersionHistory.h`, `Main.cpp`,
  `ProjectSession.cpp`, `docs/design/versions.md`, `docs/known-bugs.md` and `src/model/README.md`, each in other places
  than this branch. None gives a history's thread a job of a new kind, or one from another thread, so what the folder
  waits for is right for them as it is.
- **Some change more of the same files**, in other places too: `ai/models` and `ai/stems` `PlaylistTools.cpp`,
  `ai/stems` `docs/design/projects-saving-export.md`, `ai/sounds` `tests/AppTests.cpp`, `ai/mix-check`
  `docs/design/window.md`, and `ai/amp` `src/model/README.md`.
- **None** changes the notes', the clips' or the tempo's code, or `DawProject.*`, nor calls a function whose behaviour
  changed here.
- **Merges tried in memory** (`git merge-tree`): `ai/control-on-device-ux` and `ai/amp` give no conflict. With the
  others, this branch adds one to those that `6566d595` has without it: the line for `drafts/` in `docs/README.md`, with
  `ai/models`, `ai/stems` and `ai/mix-check`. Keep one line. This branch has `ai/amp`'s, word for word and in its place;
  `ai/sounds` has the same words higher up, so that merge gives two without a conflict.

Of the other `structure/` branches, `structure/02-colour` changes `src/model/README.md`, `DawProject.cpp` and
`tests/DawProjectTests.cpp` too, and `structure/10-plugin-class` `src/model/README.md`. Merged in memory with each as it
stood that day, this branch had no conflict.

## To begin with

From the root of the clone or worktree that has this branch checked out, after `CLAUDE.md`'s check that no other build
runs. First the two tests on the commit that adds them, where both should fail:

```
git switch --detach ":/^Known bug 291"
git submodule update --init --recursive --depth 1
cmake --preset windows-debug
cmake --build --preset windows-debug --target phazite_tests
build\windows-debug\phazite_tests_artefacts\Debug\phazite_tests.exe --test-case="An unsaved project closed while a branch's song is read*,A folder's deletion waits for the read under way*"
```

Then the branch, with the test files of the change:

```
git switch structure/03-version-writes
cmake --build --preset windows-debug --target phazite_tests
ctest --preset windows-debug -R "AppTests|VersionsKeptWholeTests|NoteTests|NotesModelTests|ClipTests|PlaylistModelTests|AutomationFollowsClipsTests|TempoTests|TempoLaneTests|DawProjectTests"
```

Then what uses the same code, and the golden files, which this change leaves as they are:

```
ctest --preset windows-debug -R "Version|CleanUp|AudioWork|ProjectTests|PianoRoll|Playlist|EditorDrag|EditorTool|Tempo|Golden"
```

Then every file without precompiled headers and with warnings as errors, as CI builds:

```
cmake --preset windows-debug -B build/windows-no-pch -DPHAZITE_PRECOMPILED_HEADERS=OFF -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build/windows-no-pch
```

And the whole, once:

```
cmake --build --preset windows-debug
ctest --preset windows-debug
sh tools/check-architecture.sh
```

By hand, in the app, nothing should look or sound different: slice a note; quantize a few clips; drag a tempo change
against the next one, and a ramp's handle far past the lane; import a DAWproject with audio as a new project. And in a
large song that was never saved, switch to another branch and quit at once, without saving: its folder in `Unsaved
Projects`, in Phazite's application data, is gone afterwards.
