# Draft: a library for each layer, and the engine tested alone (branch structure/08-libraries)

**Drafted, not built.** Nothing here was ever configured, compiled, linked or run, the tests included. The branch starts
from `structure/09-song-and-player` with `structure/04-lock-test`, `structure/07a-split-files` and
`structure/10-plugin-class` merged in, so it holds all ten drafts. What was run, by script:

- `sh tools/format.sh --changed` and `sh tools/check-architecture.sh`, on each commit;
- a reader of `CMakeLists.txt`, on each commit, for Windows and Linux, each in Debug and in Release. It follows the file
  as CMake does, and checks: each C++ file is in one target; each include is found in a library that the target links
  itself; the generated headers are made before what includes them; every target sees JUCE with the same definitions; one
  entry of ctest runs each test file. It was tried on eight planted faults and named all eight;
- the same reader once more, for what each file was compiled with before the branch and is now;
- a search of the source for a function, a member or a variable that a layer declares and a layer above it defines: there is
  none;
- the same search in the object files of a finished build of `6566d595`, the code before the ten drafts. There was nothing
  but what the song needed of what plays it, 103 functions, and `structure/09-song-and-player` answers each of them;
- commit 10 held against the two old files by another script than the tool: every line is there, in its order;
- merges with the `ai/` branches and `main`, on copies.

The scripts of these trials aren't in the repository.

## What is drafted

| Commit | What it does |
| --- | --- |
| 1 | JUCE is compiled in a library of its own, `phazite_juce`. `phazite_core` links it and still holds every layer |
| 2 | `phazite_text`, the strings table's support code |
| 3 | `phazite_devices`, with Rubber Band. The sound kit links it and nothing else of Phazite's |
| 4 | `phazite_engine`, with r8brain-free-src |
| 5 | `phazite_sandbox`. The plug-ins' helper programs link nothing of the song any more |
| 6 | `phazite_model`, with immer |
| 7 | `phazite_player` |
| 8 | `phazite_services`. `phazite_core` and `phazite_use_core()` are gone, and each program links what its own files include |
| 9 | The tests' runner made ready to be taken apart, by hand; the plan of commit 10, `08-runner.toml`; and `split_cpp.py` with two things more: a plan may give a source a whole new head, and `leaves` takes patterns |
| 10 | `tests/TestRunner.cpp` and `tests/TestBasics.h`, a move alone: `split_cpp.py` made it with that plan |
| 11 | `phazite_engine_tests`, a small program that links the engine and what is below it, with its one test |
| 12 | This page |
| 13 | `phazite_song_tests`, a small program that links the model and what is below it, and no player, with its one test, out of `phazite_tests`. It can be left out |
| 14 | What a second reader found: a path in `docs/building.md`, and this page |

What the user sees and hears, what a song holds and the undo steps stay as they were. No golden file changes.

### The libraries

Each is static and named for its folder. PUBLIC is what its headers include, PRIVATE what its `.cpp` files alone do.

| Library | PUBLIC | PRIVATE | On it besides |
| --- | --- | --- | --- |
| `phazite_text` | | | The folder of the generated headers |
| `phazite_devices` | JUCE | text | Rubber Band's folder |
| `phazite_engine` | devices, JUCE | text | r8brain-free-src's folder |
| `phazite_sandbox` | JUCE | devices, text | The system's own file for a helper's process |
| `phazite_model` | engine, sandbox, devices, text, JUCE | data | immer's folder and its setting; what `AppInfo.cpp` says of Phazite |
| `phazite_player` | model, engine, sandbox, devices, JUCE | text | Windows' device tree (`cfgmgr32`) |
| `phazite_services` | player, model, JUCE | devices, text | |
| `phazite_ui` | services, player, model, devices, text, JUCE | data | The design tokens |
| `phazite_app` | ui, services, player, model, JUCE | devices, text | |
| `phazite_host` | sandbox, JUCE | devices, text | |

`phazite_options` holds what all of them are compiled with: C++20, `src/`, JUCE's recommended warnings and flags.
`phazite_juce` has no file of its own. JUCE's modules add theirs to whoever links them, so it links them PRIVATE, and hands
their folders and definitions on in two lines of its own.

### What proves the layers

CMake lets static libraries link each other in a circle, so it refuses no wrong line. And in a program that links every
layer, the linker finds what a wrong call names. So three small programs link lower layers whole, every file of theirs, and
nothing above them (`phazite_link_whole()`). A call from any of these files to a layer above doesn't link there:

| Program | Whole | Its tests |
| --- | --- | --- |
| `phazite_engine_tests` | text, devices, engine | `EngineAloneTests.cpp`: Phazite's synth plays a note through a track and the master. Silence up to the note's sample, its pitch from there on, and nothing allocated or locked on the audio thread, where the monitor can count that |
| `phazite_test_host` | sandbox, host | None of its own. It is the tests' helper, as before |
| `phazite_song_tests` | model | `SongAloneTests.cpp`: a song made, edited, saved and opened again with nobody to play it |

An include alone still compiles, as all layers share `src/`. So `tools/check-architecture.sh` stays, and is as it was.

### What else changed

- **The tests' runner.** `runTests()` (`tests/TestRunner.h`) has what any test program needs, and `tests/TestMain.cpp` keeps
  what is `phazite_tests`' own. doctest calls two listeners where it called one: the model's comparisons first, then the
  assertion net, which closes the test case. Four things of `main()` have another place in its order, and none leans on
  another: the temporary folder's path is asked for first of all, the web is turned off once JUCE is up, doctest's suites
  are set right before the engine context is made, and doctest's own context goes as its run ends, before the threads
  left behind are waited for.
- **`phazite_test_support`** is a library of objects, with the runner, the audio thread's monitor and the report of a stalled
  test. A static library would leave out what no file names, doctest's listener and the monitor's own `malloc`.
- **ctest** has three entries more. `EngineAloneTests` is one. `OtherEngineTestFiles` and `OtherSongTestFiles` run what the
  small programs have in files that aren't called `...Tests.cpp`, nothing so far. Whoever builds `phazite_tests` builds the
  small programs with it.
- **The tests of a song alone** run without what `tests/TestMain.cpp` has the model compare in every test, and with no main
  thread but the test's own.
- **Precompiled headers.** Each library has its own, of the modules that its layer may use and its files include. JUCE's
  library, the text, the host, `phazite_test_support` and the small programs have none.
- **Names.** The targets that make the texts' headers are `phazite_text_headers` and `phazite_test_text_headers`, in CI's
  clang-tidy jobs and `tools/clang-tidy.sh` too.
- **`/bigobj`** is on every file with MSVC. `phazite_core` had it through JUCE's modules, and the tests by a line of their
  own.

## What is missing

- **No program takes the player or the services whole.** On Linux the order of the libraries on the link line still finds a
  call from one of them to a layer above, but only where nothing else has brought in what is called. And only GNU ld minds
  the order: `linux-asan` doesn't once `ai/control` is in, which links it with lld.
- **The 25 test files that need nothing above the engine** stay in `phazite_tests`: "Open choices".
- **What the script could say, now that the layers are libraries.** None of it is drafted:
  1. that each file of `src/<layer>/` is in that layer's library. A merge can put one into another list, where it compiles
     and links all the same;
  2. that each library links only what `docs/architecture.md`'s table lets it;
  3. that only `phazite_juce` links one of JUCE's modules or sets one of its options, but for the tests' VST3s;
  4. after a Linux build, that no library needs what only one above it has (`nm -u`): the whole proof, for every layer.
- **`docs/backlog.md`** has the row "Each layer a library of its own", and `docs/roadmap.md` the same as the first part of
  S5.15. Both stay until this is built. Then the row goes, and S5.15 keeps its other two parts.

## Never compiled or run

All of it. The likeliest first errors:

- **The programs that take libraries whole**, on Windows: `/WHOLEARCHIVE` in a Debug build, which links incrementally.
  Microsoft's pages name no clash of the two. On CI a warning of that linker is an error. `phazite_song_tests` takes in the
  most: the model alone was 1.87 GB in Debug. On Linux CMake writes `--whole-archive`, which GNU ld and lld both take.
- **An include that `TestRunner.cpp`, `TestBasics.h` or `EngineAloneTests.cpp` lacks.** They have no precompiled headers.
- **`phazite_juce`.** That CMake makes a library whose every file comes from what it links was read in CMake's source. The
  two lines that read its own folders and definitions are as JUCE's own build has them for a plug-in's shared code.
- **A file that leaned on a module that its library's precompiled header no longer has.** CI builds without those headers,
  so none is expected.
- **GNU ld**, which reads the libraries in their order: a call upward that one library had hidden. The object files show none
  on Windows. `HelperProcess_linux.cpp` was read as source alone.
- **`linux-asan` without `ai/control`.** GNU ld links `phazite_tests` there, near the 2 GB within which x86-64 code reaches
  its variables. `main`'s fitted, and with the 25,400 lines that `ai/control` adds it didn't ("relocation truncated to
  fit"). These drafts add 5,400. If it stops so here, take `49234427` of `ai/control`, which links the preset with lld: it
  goes in without a conflict. The small programs are far from the limit: by the object files of a Debug build on Windows,
  `phazite_song_tests` loads less than a third of what `phazite_tests` does.
- **`runTests()`**: what it sets up and takes down, and in which order. `TestProgramTests.cpp`, which starts its own program
  again, asks the most of it.
- **The disk of CI's Linux jobs.** They free none before they build, and each now links one more program with the whole
  model in it. What that takes with a sanitizer was never measured. Where a job stops for want of space,
  `phazite_song_tests` is the first thing to leave out: "Open choices".

## Reviewed by reading

A second reader went through the draft on 2026-12-24: the three merges it starts from, its commits one by one,
`CMakeLists.txt`, the tests' runner, `ci.yml` and `nightly.yml` whole, and the code of CMake, JUCE and doctest that the
draft leans on. Nothing was built for it either.

- **The merges:** every line that one of the three branches added is there, but for three that the merges wrote as
  `09-song-and-player` has them, and nothing that one took out came back. The audit's list of places that may lock or
  wait still names the functions that do.
- **The targets**, by other scripts than those the draft was checked with: each C++ file is in its folder's library, each
  include finds its layer among what the target links, and nothing that a layer's header declares is defined in another.
- **The link lines**, worked out as CMake 3.28 and 4.4 write them for GNU ld, lld and MSVC: on GNU ld's, what a library
  needs stands after it in every place. A library taken whole stands once on each line.
- **`runTests()`, the old `main()` beside it:** each step is there, in the same order but for the four that "What else
  changed" names. What asserts, fails, hangs or crashes is told of the same test case as before.
- **ctest and CI:** the older entries kept their names, their commands and their limits, but that `SongAloneTests` runs
  the small program. Each target, test and file that a workflow, a preset or a script names is there.
- **The two small programs' tests:** the level, the pitch and the silence that `EngineAloneTests.cpp` asks for are what
  the engine and the synth play by their code. `SongAloneTests.cpp` uses nothing that `tests/TestMain.cpp` made for it.
- **`split_cpp.py`**, as commit 9 leaves it, was run again with each of its 17 plans, on a copy of the tree before that
  plan's commit. The files came out as the commits have them.
- **`structure/09-song-and-player` has gone on since**, to `9f53c848`. It merges in without a conflict, and nothing here
  has to follow it.
- **Found and fixed:** nothing in the code, the build or the tests. In `docs/building.md` a path had lost its backslashes
  (in `main` too). This page had named three of the four steps that moved.
- **In doubt:** no more than "Never compiled or run" names. The disk of CI's Linux jobs is new there.

## Open choices

| Choice | The draft takes | What else there is |
| --- | --- | --- |
| The 25 test files that need nothing above the engine | They stay in `phazite_tests` | Moved to `phazite_engine_tests`: below |
| `phazite_song_tests` | Commit 13 | Left out: `git revert` that commit alone, and its test is in `phazite_tests` again. Only this page conflicts |
| What that program links of the model | All of it | What its test reaches: a quicker link, and half the proof |
| More of the song's tests there | None | 33 more test files, 397 cases, need the song and nothing above it but through `TestHelpers.h` |
| The proof for the player and the services | None | The fourth thing that the script could say |
| A precompiled header for each library | One each, but for the text and the host | None for the sandbox and the services either, which have 8 and 14 `.cpp` files: less disk, a little slower |
| Who builds the small programs | `phazite_tests` depends on them | They are built by name, or with everything. After `--target phazite_tests` alone, ctest then runs old ones |
| The libraries' lists of files | In the root's `CMakeLists.txt`, where they stood | A `CMakeLists.txt` in each layer's folder. Every branch that adds a file then conflicts once |

**The 25 files** hold 494 cases, and take about 156 of the 2,556 seconds that the tests' files take to compile: `AgeTests`,
`AntialiasingTests`, `ChorusTests`, `ConvolutionTests`, `DeviceInfoTests`, `DspTests`, `EngineTests`, `FastMathTests`,
`FilterTests`, `FmSynthTests`, `GlideTests`, `LimiterTests`, `MultibandTests`, `PlanSwitchTests`, `PlayheadClockTests`,
`RecordingFileTests`, `ReverbTests`, `SamplerTests`, `SaturatorTests`, `SpectralLoopTests`, `StereoTests`, `StretchTests`,
`SynthTests`, `TruePeakTests` and `VocoderTests`. A change of one of these devices would then need the small program alone.
To move them:

- each includes `TestBasics.h` in place of `TestHelpers.h`, which gives it three things more: `HeldClock`,
  `getFactoryPresetsFolder()` and how doctest prints a `juce::String`;
- `TestDevices.h`, which `EngineTests.cpp` includes, registers its devices with the model. Their processors go into a
  header of their own;
- `DspProbe.h` and `MotionTestHelpers.h` include `TestBasics.h`. The probe's constructor that asks the model for a device's
  processor (`createOwnDevice()`) goes, and its 29 calls, in 11 files, hand the processor over.

`TestProgramTests.cpp` needs nothing above the engine either, but it tests `phazite_tests` itself.

## With the `ai/` branches

Merged on copies on 2026-12-24: `ai/control` at `49234427`, `ai/control-on-device-ux` at `e5ad789b`, `ai/models` at
`0a92f7bb`, `ai/stems` at `89afae74`, `ai/sounds` at `e83fa252`, `ai/amp` at `713444d8` and `ai/mix-check` at `d666e2cc`.
What a merge stops at anyway is in the pages of the branches below this one. This branch adds:

| Branch | Conflicts more | What else it needs |
| --- | --- | --- |
| `ai/control`, `ai/control-on-device-ux`, `ai/sounds` | None | 1 |
| `ai/models`, `ai/stems` | Four parts of `CMakeLists.txt` | 1, 2 |
| `ai/mix-check` | One part of `CMakeLists.txt` | 1, 3 |
| `ai/amp` | Two parts of `CMakeLists.txt`, one of `CLAUDE.md` | 4 |

In all but `ai/amp`, the conflict at the head of the services' list, which the branches below have already, takes in the
sandbox's list too. Keep this branch's half, and put each file that the other branch adds into the list of its folder's
library, by its name. Then:

1. `src/app/Main.cpp` reads texts there: `phazite_text` on `Phazite`'s line.
2. `phazite_fetch_onnxruntime(phazite_services)` after the services' list, in place of `phazite_core`. `phazite_data` PRIVATE
   on `phazite_services`, for `ModelStore.cpp`. `ModelRunner.cpp` among the files that skip the precompiled header. In the
   tests' part, keep `phazite_add_onnxruntime(phazite_tests)`, and of the list's conflict the new test alone.
3. `src/engine/analysis/MixMeter.cpp` and its header are the engine's.
4. The line that links `phazite_nam` to `phazite_core` merges without a conflict and stops the configure: it goes PRIVATE on
   `phazite_devices`. r8brain-free-src's folder goes on `phazite_devices` too, for `RateMatch.cpp`. `NamCapture.cpp` and
   `RateMatch.cpp` skip the precompiled header. In the tests' part, keep that branch's two lines on `phazite_nam`. In
   `CLAUDE.md`, keep its row of `external/`, with `phazite_devices` where it says `phazite_core`.

With these, and the rest of the merge finished as `09-song-and-player.md` says, the reader of `CMakeLists.txt` finds
nothing on any of the seven. The model includes nothing of the player's there, and `tools/check-architecture.sh` counts 0
for every rule.

The scripts with which `09-song-and-player.md` ends a merge run on this branch too. Two things to know of them here:

- `move_files.py` leaves an entry of `CMakeLists.txt` in the list that it stands in. So the five files of `ai/mix-check`
  that go to `src/player/mixer/` still stand in `phazite_model`'s list after it: take their entries into
  `phazite_player`'s.
- With `09-player.toml` it says under "To know" that `src/model/README.md` has neither the old lines nor the new. That is
  right, as this branch changed them.

`phazite_song_tests` doesn't link on such a tree while a file of the model's there includes the player's:
`AssistantEdits.cpp` and `ScriptReads.cpp` in `src/model/scripting/` on all but `ai/amp`, `ScriptChanges.cpp` and
`ScriptCommands.cpp` beside them on `ai/control`, and `MixCheck.cpp` and `MixCheckCommands.cpp` in `src/model/mixer/` on
`ai/mix-check`. `tools/check-architecture.sh` counts the same includes (`upward-includes`), and `09-song-and-player.md`
says how each of these files is changed or moved.

## With the other branches

- `main` at `41bf2c5a`: no conflict, and nothing to do after it.
- **After any merge**, look at which list each new file stands in ("What is missing").
- A branch that brings a target with `phazite_use_core()` stops the configure there. The target links what its files include
  instead.

## What to measure

No faster build of everything is expected. On a quiet PC, before and after:

- the whole of `windows-debug`, and its folder's size. Before the drafts `phazite_core.lib` had 2.45 GB, of which the model
  was 1.87 and JUCE 0.34. Six precompiled headers come in place of one of 268 MB, about 1 GB more by estimate;
- one file of the model changed, then `phazite_tests`. Before, the library was made again in 22 s and the tests linked in 50
  to 70 s;
- one file of the devices changed, then `phazite_engine_tests`: the short way that this adds;
- the link of `phazite_song_tests` in `windows-debug`, which every change of a file of the model asks for;
- CI, once its compiler cache is warm again. The first run compiles everything, as each file's definitions and folders
  changed. ctest's entries come in another order, so the two halves of the sanitizers' tests hold other files: compare
  their times.

## To begin with

From the repository's root, after `CLAUDE.md`'s check that no other build runs. In a folder that was built before,
`phazite_core.lib` and its objects stay behind: delete `build\windows-debug` first. The small program is the first to
build, as it needs JUCE, the text, the devices and the engine alone:

```
git submodule update --init --recursive --depth 1
cmake --preset windows-debug
cmake --build --preset windows-debug --target phazite_engine_tests
ctest --preset windows-debug -R EngineAloneTests
```

Then the tests, and of them the song's alone and the files that ask the most of the runner, the monitor and the helper
programs:

```
cmake --build --preset windows-debug --target phazite_tests
ctest --preset windows-debug -R "EngineAloneTests|SongAloneTests|TestProgramTests|RealtimeAuditTests|AppInfoTests|SandboxTests|Vst3PluginTests|ShippedProgramsTests"
```

To see that the net holds, call a function of the model from a file of the engine for a moment, its header included:
`phazite_engine_tests` doesn't link, and the linker names both.

Then as CI builds on Windows, without precompiled headers, the compiler's and the linker's warnings as errors:

```
cmake --preset windows-release -B build/windows-as-ci -DPHAZITE_PRECOMPILED_HEADERS=OFF -DCMAKE_COMPILE_WARNING_AS_ERROR=ON -DCMAKE_LINK_WARNING_AS_ERROR=ON
cmake --build build/windows-as-ci
```

On Linux, where the order of the libraries counts and the monitor's own functions stand in for glibc's:

```
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug -R "EngineAloneTests|SongAloneTests|TestProgramTests|RealtimeAuditTests"
```

And the whole, once:

```
cmake --build --preset windows-debug
ctest --preset windows-debug
```
