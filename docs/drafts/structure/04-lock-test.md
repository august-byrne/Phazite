# Draft: the locks an audio thread takes, counted by the real-time audit (branch structure/04-lock-test)

**Drafted, not built.** Nothing here was ever configured, compiled, linked or run, the tests included. What was run:

- `sh tools/format.sh --changed` and `sh tools/check-architecture.sh`, on each commit;
- merges with the `ai/` branches and the other `structure/` drafts, in memory (`git merge-tree`).

The branch starts from `device-ux-2026-12-18` at `6566d595`.

## What is drafted

1. **Two findings** in `docs/realtime-audit.md`: 31, the lock that JUCE's device manager holds through each callback,
   and 32, the test sound that the audio thread frees. `docs/juce-workarounds.md` names them with the others.
2. **The monitor counts locks.** In Linux builds with glibc and no sanitizer the test program has a `pthread_mutex_lock`
   of its own, and 16 functions more, for whatever a thread waits for another with (the end of
   `tests/AudioThreadMonitor.cpp`). Each notes the call and hands it on to glibc's.
   - `AudioThreadMonitor::getLockSites()` gives each place with its stack, and with the reason where the table
     `allowedLocks` has a line for it.
   - `TestAudioDevice::process()` only tries its own lock.
   - Five tests: a `juce::CriticalSection`; `std::mutex` and `std::shared_mutex`; a wait for an event and one for a
     value; a message posted, by `callAsync()` and by an `AsyncUpdater`; and a lock that another thread takes, which
     counts for nothing.
3. **The guard.** A guarded scenario fails if an audio thread locked or waited anywhere the table has no line for, and
   says where and in which block. Every scenario's report lists both kinds.
   - Two scenarios: JUCE's lock, seen once in every callback and allowed; and a lock taken on purpose in one block,
     which the guard's list of what isn't allowed then has, with its place and that block.
   - `CLAUDE.md`, `CONTRIBUTING.md`, `tests/README.md` and three of the design's pages say what the audit counts now.
4. **The guard's name**, `checkPlaybackStaysClean()`, as it checks more than allocations. One line made it:

   ```
   sed -i 's/\bcheckSteadyPlaybackDoesNotAllocate\b/checkPlaybackStaysClean/g' tests/RealtimeAuditTests.cpp
   ```

5. **This page**, and its line in `docs/README.md`.
6. **What a second reader changed**: "Reviewed by reading" below.

## The locks that reading found

On the audio thread and the engine's workers, while a guarded scenario plays:

| Where | What | In the draft |
| --- | --- | --- |
| JUCE: `AudioDeviceManager::audioDeviceIOCallbackInt()` | The manager's lock, once a callback | Allowed by name, finding 31 |
| The tests: `TestAudioDevice::process()` | The device's lock, once a block | Tried, which isn't counted: a block that meets `start()` or `stop()` is skipped |
| Phazite: `Workers::Worker::run()` (`src/engine/core/Workers.cpp`) | A worker's sleep until its next job | Allowed by name: no block waits for it |
| Phazite: `SandboxedProcessor::collect()`, in `Bell::sleepWhile()` (`src/sandbox/core/SharedMemory.cpp`) | A track's sleep until its plug-in answers, or a deadline | Allowed by name, finding 9 |

Nothing else of Phazite's locks or posts there. The other locks and posts in `src/engine/`, `src/devices/`,
`src/sandbox/` and the model's `playback/`, `engine/` and `plugins/` are the message thread's, a render's, or those of
the threads that read files, make the reverb's responses, hear the helpers and take MIDI in. Of JUCE's spin locks, which
the monitor doesn't see, the load meter's is only tried in a callback, and its FFT's is in no block: Phazite's own FFT
(`src/devices/dsp/Fft.h`) plays there.

## What is missing

- A run on Linux. Until then the table above comes from reading, and findings 31 and 32 say "source".
- Locks on Windows and macOS. Those builds check what they did before.
- What `docs/realtime-audit.md` lists as not seen, sleeps and blocking system calls first.
- The long run (`tests/LongRun.cpp`) checks allocations alone. The nightly runs it under the sanitizers, which count no
  locks.
- `docs/roadmap.md` still says, under its risks, that the guarded scenarios fail "if steady playback allocates". A draft
  leaves the roadmap as it is.
- `docs/backlog.md` still has the row that asks for a recount of the guarded scenarios. Commit 3 has the count, so the
  row goes once this is built.

## Never compiled or run

All of it. The likeliest first errors:

- `tests/AudioThreadMonitor.cpp`, the functions at its end against the system's headers: which of them are `noexcept`
  was read for glibc 2.39, which CI has.
- The same file, `constinit` on the objects that hold a `std::atomic` with a function's address.
- `linux-release`, an allowed function's frame without its name. Inlined into its caller, each still has a name in the
  table, up to a virtual function; but a part that the compiler splits off, or a copy that it makes for a constant
  argument, has none that the program exports. Every guarded scenario then fails, and its message shows the stack, with
  an address in that place. The program's file has a name for those too, in its whole symbol table (`.symtab`): read the
  names from there then. The likeliest is a copy of the library's wait, `std::__atomic_wait_address_v()`, under
  `Workers::Worker::run()`.
- A lock that nobody found by reading: the same message shows it.
- The monitor's tests look for functions' names in the stacks, which are there only for functions the program exports.
- glibc before 2.30 has none of the functions with a clock: the audit then ends the program and says which it lacks.

## Reviewed by reading

A second reader went through the draft on 2026-12-24. Nothing was built for it either.

- **Read:** the five commits: the monitor, the audit and the tests' device whole, and each change of a page. Beside
  them, Ubuntu 24.04's glibc 2.39 (its headers, the names it exports and the source of what the monitor calls), the
  headers of libstdc++ 13 and 14, JUCE 9.0.5's device manager, and GCC 13's rules for splitting and copying a function.
- **Found and fixed:** `std::mutex` and `std::shared_mutex` lock through a static function of the library's headers. An
  unoptimised build calls that function, and it has no name in a stack. So in `linux-debug` and `linux-clang` the place
  of such a lock began with an address, not with who took it, and a line of the table for one could never have matched.
  It begins with who took it in every build now, and the test of the two mutexes asks for that.
- **The functions at the end of the monitor:** each is declared as glibc's headers have it, with `noexcept` where they
  do, and glibc 2.39 exports them all. `dlsym()` doesn't come back to them: the loader looks up its own lock's function
  in glibc itself. `reset()` waits for no thread that sleeps, as a call is noted before it is handed on.
- **The guarded scenarios**, each by the code that its audio thread and the workers run: no lock or wait but the four in
  the table above. Why the nearest others don't come:
  - the locks of the thread that reads files: a block asks for a chunk with an atomic and wakes nobody. What wakes that
    thread, `AudioFile::want()`, is the message thread's;
  - those of the reverb's responses, of the factory sounds and tables, and r8brain's: taken where a sound, a response or
    a resampler is made, on the message thread, the reverb's own or a render's;
  - a `static` inside a function: two threads that meet at its first use wait on a futex, which the monitor counts. Each
    one that a block uses is made before, as its device is made or prepared;
  - a plug-in that hangs: the audio thread tells its helper with an atomic.
- **The tests' device, where its try fails:** the block is left as a stopped device leaves it. No test meets one: the
  device starts and stops on the message thread, before a test's audio thread begins or after it ends.
- **Names in `linux-release`:** by GCC 13's rules no function of the table is split before its lock or wait. That a copy
  of the library's wait isn't worth its size to GCC is an estimate, so that doubt stays above.
- **Counted and made again:** 87 cases, six of them the monitor's own, and 76 of the other 81 guarded; and the rename,
  whose line gives the same file.

## Open choices

| Choice | The draft takes | What else there is |
| --- | --- | --- |
| What counts besides `pthread_mutex_lock` | Every wait for another thread, one on a futex too: so a worker's sleep and a plug-in's answer need lines in the table | `pthread_mutex_lock` alone: less code, but a condition variable, a semaphore and `std::atomic`'s wait go unseen |
| A try (`pthread_mutex_trylock`) | Not counted, as it never waits | Counted apart, and printed |
| A scenario's warm-up | Covers allocations alone: a lock fails from the first block on | Covers locks too. No scenario has a warm-up now |
| The tests' device | Tries its lock | Waits for it as before, with a line in the table |
| What names a lock's place | `getLockSites()`, beside `describeCallSites()`, which names allocations and frees: the guard needs the place's reason and its first block, not a line of text | `describeCallSites()` for both, the locks' lines among the others |
| The scenario that locks on purpose | Passes when the guard's list of what isn't allowed has that lock alone | doctest's `should_fail()` around the guard itself. The run then prints a failure, which CI shows as an annotation |
| The guard's name | The new one, in a commit of its own | The old one: leave commit 4 out |
| The findings' numbers | 31 and 32, as `ai/amp` has a finding 30 | 30 and 31, if that branch is dropped |
| The long run | Allocations alone | Locks too, for a run by hand in `linux-debug` |

## With the ai/ branches

Read through git on 2026-12-24: `ai/control` at `4f1c79bd`, `ai/models` at `fefbc53a`, `ai/stems` at `f6cc8ca2`,
`ai/sounds` at `e83fa252`, `ai/amp` at `713444d8` and `ai/mix-check` at `d666e2cc`. `ai/control-on-device-ux`, which is
`ai/control` on `6566d595`, merges without a conflict at `e5ad789b`.

- **`ai/amp`** merges without a conflict and then doesn't compile: its two scenarios call the guard by its old name. Run
  the line of commit 4 again. The guard then holds the Amp to its locks too, on Linux. By reading, a block of the Amp
  takes none, nor does the library in the networks that the Amp plays. The lock in its finding 30, for a network slimmed
  while it plays, is a spin, which the monitor doesn't see. The page's count of scenarios goes up by its two.
- **`ai/models` and `ai/stems`** conflict in `tests/README.md`, where `6566d595` alone doesn't. Keep their paragraph on
  the test that checks nothing unless it is given a file, and this branch's on the audit.
- **`docs/README.md`**: all but `ai/control` have a line for `drafts/` of their own. Keep one. This branch has
  `ai/amp`'s, word for word and in its place; `ai/models`, `ai/stems` and `ai/mix-check` have other words there, which
  conflicts; `ai/sounds` has the same words higher up, so that merge gives two without a conflict.
- **All six** change `CMakeLists.txt`, `docs/design/decisions.md` and `tests/README.md` too; `ai/amp` also `CLAUDE.md`,
  `CONTRIBUTING.md`, `docs/design/devices.md`, `docs/realtime-audit.md` and `tests/RealtimeAuditTests.cpp`; the other
  five also `docs/juce-workarounds.md`. Only `tests/README.md` conflicts, as above.

Of the other `structure/` drafts as they stood that day, `01-checks` conflicts in `docs/design/decisions.md`: each
branch changes one of two rows that stand side by side. Keep both.

## To begin with

Locks are counted on Linux alone. So start there, in WSL ([building.md](../../building.md#linux-and-wsl2)), from the
repository's root:

```
git submodule update --init --recursive --depth 1
cmake --preset linux-release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON -DPHAZITE_PRECOMPILED_HEADERS=OFF
cmake --build --preset linux-release --target phazite_tests
build/linux-release/phazite_tests_artefacts/Release/phazite_tests --test-suite=realtime-audit --test-case="*the monitor counts*,*a lock *,*the lock that*"
build/linux-release/phazite_tests_artefacts/Release/phazite_tests --test-suite=realtime-audit
```

The first test command runs the six tests of the monitor and the two scenarios on locks; the second, the whole audit.
Then the same with `linux-debug` and with `linux-clang` (`build/<preset>/phazite_tests_artefacts/Debug/phazite_tests`),
whose stacks have every function. Without a Linux at hand, push the branch: CI builds and tests `linux-release` and
`linux-clang`, and `linux-asan` and `linux-tsan`, which stay as they were.

On Windows, after `CLAUDE.md`'s check that no other build runs, the audit, then the tests that play through the tests'
device or count with the monitor:

```
cmake --preset windows-debug
cmake --build --preset windows-debug --target phazite_tests
build\windows-debug\phazite_tests_artefacts\Debug\phazite_tests.exe --test-suite=realtime-audit
ctest --preset windows-debug -R "AudioRecordingTests|AudioSettingsTests|DrumSamplerEditorTests|EngineTransportTests|LiveInputTests|MixerModelTests|PlaybackTests|SettingsModalTests|StatusBarTests|VersionsHearingTests|PerformanceGateTests|TempoMapValueTests"
```

And the whole, once:

```
cmake --build --preset windows-debug
ctest --preset windows-debug
sh tools/check-architecture.sh
```

Once a run on Linux has shown JUCE's lock where finding 31 has it, its "source" becomes "measured", with the date. The
same run measures finding 26, that waking the workers takes no lock: the guarded scenarios would fail at one.
