# Draft: editing no longer calls the player (branch structure/06-player-listens)

**Drafted, not built.** Nothing here was ever configured, compiled, linked or run, the tests included. The branch starts
from `structure/05-base` at `29e7905a`. That branch's last commit, `97cf53d2`, which changes its page and a script, is
merged in. What was run:

- `sh tools/check-architecture.sh` and `sh tools/format.sh --changed`, on each commit;
- a script that follows the include lines of each file that gave up a header of the player's, before and after: no file
  uses a name that it no longer reaches;
- a script that lists each test with more than one project context or `setSong()`: none gives one song two sessions;
- merges with the other branches, in memory, and a count of the player's includes in each.

The scripts aren't in the repository.

## What is drafted

Four commits, in this order:

1. **The automation being written by hand.** `AutomationPasses` (`src/model/base/internal/AutomationPasses.h`) is what
   editing tells of it: a control grabbed, let go of or taken back, a MIDI controller turned, a folder's volume renamed. And
   what editing asks: whether a pass writes a parameter, and whether any is under way. The song gives it
   (`Song::getAutomationPasses()`). The session's `AutomationWriter` is one: it sets itself on the song as it is made and
   takes itself off as it goes. A song that nothing plays has none, and is edited the same.
2. **Many values set at once**, by a preset or by a sampler's or a reverb's sound. The scope is the song's now
   (`Song::ManyValuesSetByHand`). The writer asks the song (`isSettingManyValues()`) and begins no automation for them.
3. **The files a song plays changed.** What changes them tells the song (`Song::tellPlayedFilesChanged()`). The session
   listens (`Song::PlayedFilesListener`) and makes a new plan: "The notice" below.
4. **This page.**

What the user sees and hears, what a song saves and the undo steps stay as they were. No golden file changes. Nothing was
moved or split as it stood, so there is no script to run again.

The budget of `model-editing-to-player` goes from 85, in 33 files, to 80, in 31. What the files of the change still include
of the player:

| File | Header | For what |
| --- | --- | --- |
| `Buses.cpp`, `ClipRenders.cpp`, `ReverbSound.cpp` | None | |
| `Automation.cpp` | `PluginInstances.h` | The parameters of a plug-in that can be automated |
| `SamplerSound.cpp` | `Playback.h` | Where playback starts: how long a bar is there, for the slices, and where Slices to Clip puts its clip |
| `ParameterHandle.cpp` | `PluginInstances.h`, `SandboxedInstance.h` | A typed value, as the plug-in reads it |
| `Project.cpp` | `PluginInstances.h`, `Playback.h`, `Recording.h`, `SamplerInstruments.h` | The plug-ins' states for a save; whether the song plays or records, for the automatic one; a copy's instruments |
| `Parameters.cpp` | `PlaybackSession.h`, `PluginInstances.h` | The value played now, and a plug-in's parameters |
| `MidiLinks.cpp` | `PlaybackSession.h` | What the MIDI inputs send while a parameter learns, and which controllers are linked |
| `Presets.cpp` | `PlaybackSession.h`, `PluginHost.h`, `EngineContext.h`, `SamplerInstruments.h` | A plug-in's settings stored before a preset of its own loads, and the preset's given to it; the plug-ins installed; the file of a sampler's instrument |
| `VersionsModel.cpp` | `PlaybackSession.h`, `PluginInstances.h`, `EngineContext.h`, `Playback.h`, `Recording.h` | A bounce made, and heard beside the song; whether a render has the song's plug-ins; their states; the song's end, and whether it plays or records |

`Project.cpp` had `PluginInstances.h` through the session's header, and includes it itself now.

### The notice

It says what happened, not what to do about it. The session answers in the call, with the `update()` that was called
before, as what tells goes on with what the new plan did:

| Who tells | What follows |
| --- | --- |
| `announceClipRenders()`, renders newly made for clips | The renders are looked for again, by what the plan found gone; or the song is played or rendered at once |
| `Project::setFile()`, the project moved | It is saved in the new folder. Where that fails it goes back, and the new folder is deleted, from which nothing may play by then |
| `deleteOnceFree()` in `VersionsModel.cpp`, a bounce to delete | The file is tried again 100 ms later, once the plans that played it are gone |

A listener that posted its answer instead would break all three, and no assertion would say so.

## What is missing

Nothing that was asked for. What stays:

- `VersionsModel.cpp` calls the session's `update()` in two places, `stopComparing()` and `hearVersion()`. Each has just
  changed something of the player's own: the bounce heard beside the song.
- `announceClipRenders()` does nothing off the message thread, as before. No test calls it there, nor does any code.
- The 80 includes that are left ask the player for other things. The audit leaves exports, freezing, meters, played values
  and guide notes. The rest are for the playhead, the loop and whether the song plays or records; for plug-ins'
  parameters, states and lists; for samplers' instruments; for MIDI learning; for bounces; and for the open project's own
  session.

## Never compiled or run

All of it. The likeliest first errors:

- A name that came through the session's header alone, in one of the five files that gave it up, `Project.cpp` first. One of
  JUCE's or of the standard library's shows only without precompiled headers.
- `tests/EditingWithoutPlayerTests.cpp`. Its first cases compare whole texts, such as "grabbed size 0.50 in a drag", which
  lean on the reverb's defaults and on the names of the steps.
- In the same file, "An open song's session hears of a render made for a clip...". It leans on no message being delivered
  between the song's opening and the render, so that the plan it finds is the notice's.

Eight assertions are new, all in `Song.cpp`. By reading, nothing breaks them; a Debug build says so for the first time, and
one that fires fails its test:

- five want the message thread: as a scope of many values begins, which only a comment asked for before; as the passes are
  set; as a listener of the notice is added, and as it is taken off; and as the notice is told;
- a song has one set of passes at a time (`Song::setAutomationPasses()`);
- the notice is never told while the undo history moves;
- and a scope of many values that ends was counted as it began.

## Reviewed by reading

A second reader went through the draft on 2026-12-24: its commits one by one, each changed file whole, and what calls the
changed code in `src/` and `tests/`. Nothing was built for it either.

- **Each call, old beside new:** the writer is told and asked the same, at the same moment and in the same undo step. A
  song that no session plays has nobody to tell, as no session was found for it before. Whether the session plays the
  project is the writer's to check now, not its callers'. So a MIDI controller's burst that ends after playback stopped
  reaches the writer, which does nothing.
- **As a session is made and goes:** the song has its passes from the writer's making to its end, a little longer than the
  session was found before. Nothing edits the song in those moments.
- **The notice:** what tells it runs on the message thread, and never while the undo history moves. A listener can be
  added, taken off or destroyed during the call.
- **The includes:** a second script, written apart from the first, looked up each name of Phazite's, of JUCE's and of the
  standard library's in the five files. Each is still declared in something they include.
- **The real-time rules:** the passes, the count of scopes and the list of listeners are read on the message thread alone.
  The engine and the devices know nothing of them.
- **The tests:** each of the 11 cases was followed through the code it runs, with its texts, counts and step names. Each
  fails without its change, and none can hang.
- **What still includes the player:** the 80 includes that are left were looked at one by one. None is there for the
  writer, and the two calls of `update()` under "What is missing" are the only ones left in what edits the song.
- **The merges** with the `ai/` branches and the others were made again in memory. The conflicts and the counts are those
  that this page has.
- **Found and fixed:** nothing in the code or the tests. This page's table of what the changed files still include of the
  player had left out `SamplerSound.cpp` and `Presets.cpp`, and its list of new assertions had four of the eight.
- **In doubt:** no more than "Never compiled or run" names.

## Open choices

| Choice | The draft takes | What else there is |
| --- | --- | --- |
| What a song that nothing plays gives | `nullptr`, which each of the eight places checks | An object that does nothing: no checks, but one class more, and nobody sees that nothing writes |
| Many values at once | A scope of the song's | Two more functions of the interface. Or a second name left in `Parameters.h` (`using ManyValuesSetByHand = Song::ManyValuesSetByHand;`), which spares two `ai/` branches a line each |
| Where the interface is | A header of its own in `base/internal/`, which the window can't include | Inside `Song`, as its listeners are: every file that includes the song then sees it |
| Who sets it on the song | The writer, as it is made and as it goes | The session, beside its other listeners |
| A song that may only be read | It can tell (`tellPlayedFilesChanged()` is `const`, its list `mutable`), as an export has its song so | `announceClipRenders()` and what leads to it take a song that may be changed |
| The names | `AutomationPasses`, `PlayedFilesListener`, `EditingWithoutPlayerTests.cpp`. `isPassUnderWay()` keeps the writer's name, which `ai/control` calls | Any others, while nothing outside this branch uses them |

## With the `ai/` branches

Merged in memory with this branch on 2026-12-24. The last column is what `sh tools/check-architecture.sh` will count for
`model-editing-to-player`. The merge commit writes it as the budget (`01-checks.md`, "Merges").

| Branch | Conflicts that this branch makes | What to change | Count |
| --- | --- | --- | --- |
| `ai/amp` at `713444d8` | None | `src/model/devices/AmpSound.cpp`, line 138: `const Song::ManyValuesSetByHand many (song);` | 80 |
| `ai/control` at `7cee3b74` | None | `src/model/scripting/ScriptDeviceChanges.cpp`, line 160: the same. And `ScriptChanges.cpp`: below | 88, or 87 |
| `ai/control-on-device-ux` at `e5ad789b`, `ai/models` at `fefbc53a`, `ai/sounds` at `e83fa252`, `ai/stems` at `f6cc8ca2` | None | Nothing | 85 |
| `ai/mix-check` at `d666e2cc` | `src/model/README.md`, the rows of `playback/`: keep this branch's `PlaybackSession.h` and `AutomationWriter.h`, and theirs of `OfflineRender.h` | Nothing | 91 |

- Without `Song::` those two lines don't compile. No other line has to change: none of these branches names anything else
  that was renamed here.
- `isTakingAutomation()` in `ai/control`'s `ScriptChanges.cpp` asks the session's writer whether a pass is under way. It
  compiles as it is. It is a question of editing's, so it can ask the song instead, with
  `model/base/internal/AutomationPasses.h` in place of the session's header, which takes one off the count:

  ```cpp
  const auto* passes = song.getAutomationPasses();
  return passes != nullptr && passes->isPassUnderWay();
  ```

- The four in one row, and `ai/mix-check`, hold an older `ai/control`. Once they take the newer one, what its row asks for
  is theirs to change too.
- What else these branches ask of a session is about renders and needs the player (`AssistantEdits.cpp`, `MixCheck.cpp`).
  None calls its `update()` but in a test.
- Files that both sides change, each in other places: `CMakeLists.txt`, `src/model/README.md` and `tests/README.md` in all
  of them; `VersionsModel.cpp` in all but `ai/amp`; and in `ai/amp` `CLAUDE.md`, `docs/architecture.md`, `ReverbSound.cpp`
  and `Presets.cpp`.

The other conflicts are those that `structure/05-base` has without this branch, and its script finishes the move of its
files (`05-base.md`).

## With the other branches

- `device-ux-2026-12-18` at `e716fe70`, `structure/04-lock-test`, `structure/07a-split-files` and
  `structure/10-plugin-class`: this branch adds no conflict, and none of them names what was renamed here.
- A branch that moves the player's files out of `src/model/` finds nothing here in its way: what the song gained names no
  type and no file of the player's. If the player may then not include the model's `internal/` headers,
  `AutomationPasses.h` moves up to `src/model/base/`, and only include lines change.

## To begin with

From the repository's root, after `CLAUDE.md`'s check that no other build runs. The new tests first:

```
git submodule update --init --recursive --depth 1
cmake --preset windows-debug
cmake --build --preset windows-debug --target phazite_tests
ctest --preset windows-debug -R "EditingWithoutPlayerTests"
```

Then what must stay as it is: automation written by hand; renders, moved projects and bounces as they are played; and the
counts of the work that an edit makes:

```
ctest --preset windows-debug -R "EnginePlaybackTests|ReferencesTests|MidiLinkTests|ParameterHandleTests|AutomationModelTests|VersionsOpenTests"
ctest --preset windows-debug -R "TempoTests|PlaybackTests|ExportTests|FreezeTests|ProjectTests|AppTests|VersionsHearingTests|EngineTransportTests|ActivityBarTests"
ctest --preset windows-debug -R "PerformanceGateTests|Golden"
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
