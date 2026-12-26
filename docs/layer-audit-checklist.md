# Layer audit: checklist

The audit of 2026-11-22 asked of every source folder but `src/model` whether it uses the right tool for its job. None of the seven needs a new design: each item below removes a fact written in two places, a copy of shared code, or a gap at an edge. The folders run from the quickest to work through (`src/host`) to the largest (`src/ui`), and inside each folder the items run the same way.

## How to use this list

Tick an item (`- [x]`) in the commit that finishes it. The paragraph under each item says where the code is, why it is on the list and when it counts as done. An agent given an item gets that paragraph as its scope: it reports what else it finds instead of fixing it.

| Mark | What it means |
| --- | --- |
| **S** | One or two files, nothing saved, played or shown changes |
| **M** | Several files in one folder, nothing saved, played or shown changes |
| **L** | Crosses folders, or changes what is saved, played or shown |
| **Check** | Measure or verify first; the result decides whether there is work |
| **Decide** | The owner's to decide before anyone builds it |

- **What it rests on:** seven readers audited the folders on 2026-11-22. The findings with a line number were checked again against the code on 2026-11-29 (commit `f3a94005`, branch `song-as-values`).
- **What it does not rest on:** nothing was built, run or measured. Timings come from [performance.md](performance.md).
- **Line numbers drift.** The function or type named beside each one is the stable pointer: find it again before working an item.
- **Coverage:** the readers read the largest files in full and sampled the rest, so a folder may hold repetition that is not listed.
- **Already tracked elsewhere:** where an item would fix a known bug or a backlog row, it names it; the bug stays in [known-bugs.md](known-bugs.md) until fixed.

## 1. src/host (2,000 lines)

The helper program fits its job and needs no change of design. Two small items, the second only when macOS work starts.

- [x] **Check, S.** Every reader of a message in the helper has a fuzz case.

    Where: `readLimits()` and `setEditorKeys()` in `src/host/core/Host.cpp`; `tests/FuzzTests.cpp` names `setEditorKeys`, and no case for `readLimits` was found. Why: the helper reads what Phazite sends with hand-written readers, and CLAUDE.md asks a fuzz case of every reader of what comes from outside. Done when: each message type the helper reads is fed truncated and random fields in `FuzzTests.cpp`.

- [ ] **M, when macOS starts.** One file per operating system for each concern, in place of `#ifdef` inside functions.

    Where: `src/host/core/Editor.cpp`, `Platform.cpp`, and in the sandbox `SharedMemory.cpp`, `Helper.cpp`. Why: two systems fit inside one function; a third makes each function three functions interleaved. Done when: a function body holds no `#if JUCE_WINDOWS` / `JUCE_LINUX` branch, and macOS is added as new files.

**Not on the list:** the plug-in's editor shown inside Phazite's window stays as it is. It is the fragile part (JUCE workarounds W50 to W53), and the only alternative is a separate window per editor, which is a product choice already made.

## 2. src/sandbox (2,700 lines)

The real-time half (shared memory, the block's round trip, the wake-ups) is right and stays. The control half has four items.

- [x] **S.** A `stateChanged` notice's program is checked against the plug-in's program list.

    Where: `RemoteInstance.cpp`, the two `MessageType::stateChanged` branches (lines 322 and 374), which take `std::max (0, readInt())`. Why: `readPluginInfo()` in `PluginInfo.cpp` checks the same number against the list; this path does not, and a helper's messages are untrusted. Done when: both branches use the same bounded reader, with a fuzz case.

- [x] **Check, S.** The helper compares the limits in the channel's header with the limits its message gave.

    Where: `BlockChannel.cpp` line 64 writes `header->limits`; no place that reads it was found. Why: the two sides work out the same layout from limits each was told separately; a check at `open()` turns a mismatch into a refusal. Done when: `BlockChannel::open()` refuses a channel whose header disagrees, or the field is removed as unused.

- [x] **M.** Each control message's fields are listed once, in one function that both writes and reads them.

    Where: `src/sandbox/core/Messages.h` (the comment at lines 22 to 66 is the only full list); the writers and readers are in `RemoteInstance.cpp`, `src/host/core/Host.cpp`, `Instance.cpp` and the model's `PluginScanner.cpp`. Why: a message's fields are written out three times (comment, writer, reader), and reading past the end returns zeros on purpose, so a mismatch is silent; `protocolVersion` is raised by hand. Done when: every message is a struct with one `fields()` function used for writing and reading, each request names its answer's type, and changing one side alone fails to compile. No new dependency: `PluginInfo.cpp` already keeps its write and read side by side.

- [x] **L.** Phazite starts the helper process itself and holds its handle.

    Where: `src/sandbox/client/Helper.cpp` (the process ID check near lines 107 to 162 and 345 to 354, the watch thread near 200 to 264). Why: `juce::ChildProcess` keeps its handle to itself, which is the reason for JUCE workarounds W5, W28, W31 and W32: the helper reports its own process ID, Phazite verifies it through a process snapshot, and until then the helper runs outside the Windows job. Done when: on Windows the helper starts suspended, joins the job, then runs; on Linux it starts with `posix_spawn` and is watched through a pidfd; a crash is noticed from the handle, not by polling; and the workarounds that no longer apply leave `docs/juce-workarounds.md`. JUCE's pipe can stay.

**Related, already tracked:** known bugs 218 (each plug-in's deadline counts from its own hand-over) and 220 (the hang hold-off counts from when a request was sent) sit next to this code and keep their own entries.

## 3. src/engine (10,000 lines)

The best-fitting layer: an immutable plan handed over whole. The items are housekeeping, and the golden renders guard every one of them.

- [x] **S.** One helper for "free this once the audio thread has finished a block".

    Where: `Handover::give()` in `src/engine/core/Handover.h` (lines 29 to 37) and `AudioFile.cpp` (`letGo`, lines 151 and 209) hold the same logic. Why: both count finished blocks and free what was replaced two counts later; one copy is one place to get the memory order right. Done when: both use one `Retiring<T>`-style helper, raced in `tests/LockFreeTests.cpp`. The delay lines' own chains stay: they hand over state as well.

- [x] **S.** Fixed-capacity lists where the audio thread appends.

    Where: `state.noteStarts` in `Engine.cpp` (near line 1886) and the list in `DeviceNode.cpp` (near line 102). Why: each `push_back` is safe today only because a capacity check stands beside it; a later edit that drops the check allocates on the audio thread. Done when: both are a fixed-capacity container that cannot grow, and the real-time audit still passes.

- [x] **Check, S.** `std::atomic::notify_all()` on the audio thread makes no system call or lock on Linux.

    Where: `Workers.cpp` lines 108 and 137. Why: the standard does not promise it, and the audit could not confirm it for libstdc++. Done when: `docs/realtime-audit.md` records the answer, from a RealtimeSanitizer run or from reading libstdc++. Found (2026-11-30, from libstdc++ 13's source): no lock, and one `FUTEX_WAKE` call only when a worker sleeps; nothing to change ([realtime-audit.md](realtime-audit.md), entry 26).

- [x] **Check, S.** The scheduler at 8 threads.

    Where: `Workers.cpp`, and the benchmark in `tests/Benchmarks.cpp`. Why: a thread that takes a bus right after its tracks spins while other ready work waits; at 4 threads it measures 3.8 times faster than 1 (`docs/performance.md`), so there is no case to change it yet. Done when: the 8-thread number is on `docs/performance.md`. Only a poor number opens a redesign (count each strip's unfinished inputs and queue it when they are done). Found (2026-12-01, a release build on a quiet machine; [performance.md](performance.md)): eight threads play the song of 100 tracks about 6.2 times as fast as one (37 % of a block of 128 samples against 232 %; 3.7 times on four), so there is no redesign to open.

- [x] **M.** The fades between plans in a class of their own.

    Where: `Realign`, `Leave` and `holdAcrossLeave` in `Engine.h` (near lines 336 to 382) and `Engine.cpp` (near 455 to 605). Why: this is the engine's most intricate logic and it shares one class with everything else. Done when: it is one type with its own header and tests, and the golden renders are unchanged.

- [x] **M.** `Engine.cpp` split by job.

    Where: `src/engine/core/Engine.cpp`, 2,275 lines in one class: the transport, plan switching, live input, the metronome, the playhead and the strips' processing. Why: six jobs in one file make each harder to read and to test alone. Done when: each job has its own file, `Engine` connects them, and the golden renders and the real-time audit are unchanged.

**Not on the list:** how a device says it may sleep (five separate questions the runner asks it) is under `src/devices`, because the interface is the devices'.

## 4. src/app (7,400 lines)

Building and owning everything in declaration order is sound and stays. The items are repetition first, then the two places where the mechanism strains: input blocking and the open, save and close flow.

- [x] **S.** One helper sets up a dialog's launch options.

    Where: `MainWindow.cpp`, eight `juce::DialogWindow::LaunchOptions` blocks (lines 797, 819, 845, 930, 952, 990, 1092, 1135). Why: the same settings are written out for each dialog. Done when: each dialog is one call that names its content and title.

- [x] **S.** The choice after a crash is written once.

    Where: `ProjectSession.cpp`, two `askHowToOpenAfterCrash()` call sites with the same body (near lines 281 and 318). Why: a change to one is easy to miss in the other. Done when: both call one function.

- [x] **M.** A render is found by its handle, and the session's waits have a progress window of their own.

    Where: `MainWindow::renderFinished()` (line 1012) finds the render by comparing titles; `ProjectSession.cpp` (near lines 58 to 94) makes its waits pose as renders to share the window's queue. Why: two renders with the same title can't be told apart, and a wait is not a render. Done when: the queue holds a progress item type that renders and waits both are, found by identity.

- [ ] **M.** One input gate owned by the window, in place of JUCE's modal state.

    Where: `src/app/InputHold.h`, `src/ui/components/ModalCard.cpp`, `KeyDispatcher::keyPressedOverModal()`, `PluginKeys`. Why: the settings card and the hold during a wait share JUCE's modal stack, and each key path has to know that separately. Would fix: known bugs 215, 216 and 217, whose own notes point at a gate. Done when: every key and mouse path asks one gate, and those three bugs leave `docs/known-bugs.md`. Done in part (2026-12-01): every key path asks one gate, `ui::InputGate`, and known bugs 216 and 217 are fixed. Not done: the mouse is still JUCE's modal state for the card and the hold, and known bug 215 stays. A card without the modal state was built and taken out again after two reviews each found a click that reached the song past its covers; the bug's entry says what such a card needs. The hold keeps the modal state on purpose: it is JUCE's documented way to keep every window, menu and dialog from input.

- [x] **M.** Clip waveforms are drawn in `src/ui`, from plain values a model function returns.

    Where: `src/app/ClipWaveforms.cpp`, which paints and includes four model `internal/` headers (`AudioClips.h`, `Clips.h`, `Schema.h`, `Tempo.h`). Why: the app may include those headers and the UI may not, so UI code that needs them ends up in the app; the app had 61 such includes (55 once this was done). Done when: the painting is in `src/ui/playlist/`, fed by a model function that takes IDs and returns plain values.

- [x] **M.** The window's process-wide hooks become constructor arguments.

    Where: `MainWindow.cpp` lines 197 to 227 set `ui::setPluginKeys`, `ui::setTypedValueHold`, `setPluginWindowServices` and `ui::setClipWaveformMaker`, and lines 304 to 308 clear them. Why: a hook hides what a component depends on, and every test has to set and clear it. Done when: what needs them is handed them, and no test sets a global.

- [x] **L.** Open, save and close as one explicit state.

    Where: `src/app/ProjectSession.cpp` (1,828 lines): callback chains guarded by an `alive` token, project numbers and counters (`ProjectSession.h` near lines 271 to 282), with `closeThen()` calling itself if another project opened meanwhile. Why: what the session is doing right now is spread over several counters instead of held in one variable. Done when: one value says opening, saving, closing or waiting, each step checks it, and the session's tests pass unchanged. Coroutines are not worth it here: they need a home-made task type and keep the same lifetime guards.

## 5. src/services (6,900 lines)

The settings table, the swapped-in library index and the hash-checked downloads are the right tools. The one real limit is the library's size, which ends in a decision of the owner's.

- [x] **S.** Settings tell their listeners only when a value changed.

    Where: `Settings::store()` in `Settings.cpp` (near line 118) calls every listener after each write, changed or not. Why: a drag or a device change that writes seven settings makes seven refreshes. Related: backlog row "The Settings window: one refresh a turn of the message loop". Done when: a write of the value already held tells no one.

- [x] **S.** The sound pack's download follows only HTTPS redirects.

    Where: `SoundPack.cpp` line 101 lets JUCE follow up to five redirects; `Updates.cpp` (lines 209 to 241) follows them itself and refuses anything but HTTPS. Why: harmless today because the pack's hash is pinned in the program, but the two downloads should hold one rule. Done when: both go through the same redirect loop (the next item does this).

- [x] **M.** One download function for the sound pack and the update.

    Where: the fetch loops in `SoundPack.cpp` (near lines 71 to 148) and `Updates.cpp` (near 186 to 279) are close copies. Why: size cap, cancel, hashing and redirects are security code, best written once. Done when: both call one function that streams to a temporary file with a size cap, a SHA-256 and a cancel.

- [x] **Check, S.** Linux can download at all.

    Where: `CMakeLists.txt` sets `JUCE_USE_CURL=0` (near line 785, per the audit; not checked again). Why: without curl, JUCE's web stream on Linux may have no HTTPS. Done when: the sound pack and the update check are tried on a Linux build, and the result is in `docs/building.md` or `docs/known-bugs.md`. Found (2026-11-30, from JUCE's source, not tried on a Linux build): it can't over HTTPS, and the code already refuses there (`SoundPack::canDownload()`, `Updates::canCheck()`); [building.md](building.md) says so. Building JUCE with curl on Linux would lift it: a dependency for the owner to decide. Since 2026-12-26 it can: Phazite has a stream of its own over the system's libcurl, which it opens as it runs and doesn't link (`src/services/CurlStream.h`, JUCE workaround W90).

- [x] **M.** Each setting states its range or its allowed words in the table.

    Where: `src/services/Settings.h`: the theme's words are a comment (near line 57), and Undo Steps' range of 10 to 100,000 is a comment there and a second copy in `SettingsPanel.cpp` (near line 1461). Why: the song's schema already works this way (`within()`, `oneOf()` in `Schema.h`), and the Settings panel repeats what the table could tell it. Done when: a `NumberSetting` carries its range and a choice its words, the panel reads them, and a value outside them is refused on read.

- [x] **M.** Saving a preset patches the library's index in place.

    Where: `Library::notePresetSaved()` in `Library.h` line 178 calls `reindex()`, which walks every root again. Why: one new file should not cost a walk of the whole library. Done when: a saved preset is added to the index by its path, with a test that counts no walk.

- [x] **M.** The library's index is kept between runs.

    Where: `Library.cpp`; loop data is already kept in `Library facts.txt`, keyed by path, size and modification time. Why: the audit found that every start walks every folder (not checked again). Done when: a start reads the kept index first and walks only to find what changed.

- [x] **Decide, L.** What happens beyond 50,000 sounds.

    Where: `Library::maxIndexed = 50000` in `Library.h` (line 433): a larger library is searched only that far. Why: Phazite 1.0 is for professionals, whose libraries pass that. Recommended: do the two items above first and measure search time and memory at 200,000 sounds; raise the cap if they hold. If they do not, the standard tool is an index on disk with full-text search (SQLite with FTS5). SQLite is public domain, which is not on the licence list in CLAUDE.md, so adopting it needs the owner's approval. Measured (2026-12-01, a release build, the two items above done; [performance.md](performance.md)): 200,000 sounds are made from a listing in about 4.5 s, a search as the user types takes 13 to 21 ms, the kept index reads in under a second, and the index holds about 160 MB. They hold, so the recommendation is to raise the cap to 200,000 and leave SQLite; the cap itself is still 50,000, as the decision is the owner's. Decided (the owner, 2026-12-04): the cap is 200,000 (`Library::maxIndexed`), and the kept index's file is bounded at a kibibyte a sound.

**Not on the list:** the update's publisher signature is already roadmap step 4.3; the text `BrowserModel` writes for the user moves with phase A4's strings table; and the folder-listing scheduler that copes with drives that stop answering stays, because it follows from never ending a thread by force.

## 6. src/model (three items the other folders need)

The model is not one of the seven, but three findings about the UI and the engine have their fix here. They are where the move to immutable values pays out above the model, and the first two come before most of `src/ui`.

- [x] **M.** `SongChanges` names the curves and sections that changed, as it names clips.

    Where: `src/model/project/ProjectContext.cpp`: `curvesChanged (const std::vector<ParameterRef>&)` (line 120) and `sectionsChanged (const std::vector<SectionID>&)` (line 126) receive the names and pass on only a yes or no. `SongChanges` in `ProjectContext.h` carries IDs for clips and device channels alone (lines 68 to 74). Why: the song's values already know exactly what changed; the views are told less, so they re-read everything in the group. Done when: `SongChanges` carries the changed items for automation, sections, tracks and modulation, in types the UI may use, with a test for each.

- [x] **M.** The plain values the UI reads can be compared cheaply.

    Where: the records the model hands out, such as `Channel` and `DeviceSlot` in `src/model/mixer/MixerModel.h`, `ClipInfo` and `TrackRow` in `PlaylistModel.h`. Why: a view that holds the last value it drew can skip its refresh when the new one is equal; with shared structure underneath, the model can answer that from identity without comparing every field. Done when: each record has `==` or an opaque stamp the model fills, no immer type reaches the UI, and one view (the mixer strip) uses it.

- [x] **L.** The plan compiler keeps a part when the value it was made from is the same value.

    Where: `src/player/playback/internal/SongPlayer.h`: it hears each area change through `SongValues::Listener` (lines 316 to 372), marks what to read again, and has a checking mode (`setChecking()`, line 180) in which the tests compare every kept part with a fresh read. Why: that mode exists because the marks were wrong before (known bugs 124 and 145, since fixed); comparing a track's clips or a curve with the value the last plan was compiled from is correct by construction. This is for correctness, not speed: a plan after an edit already takes about 1.5 ms at 100 tracks (`docs/performance.md`). Done when: each kept part is keyed by the value it came from, the marks are gone, the counts in `tests/PerformanceGateTests.cpp` do not rise, and the checking mode is a test and no longer a mode.

**Not on the list:** making the engine's `Plan` itself share structure between edits. At 1.5 ms an edit it buys nothing, and four things in the plan's types stand in the way (strips name each other by index, for one). Reopen it only if edits in a 1,000-track song are measured slow.

## 7. src/devices (35,000 lines)

The contract is right: a device is only sound code, and the engine's wrapper does the rest. The items make the compiler check what is kept in step by hand, and share what each instrument copies. The golden renders and the conformance suite guard them.

- [x] **Check, S.** `FallingValue` reads the clock tests can hold.

    Where: `src/devices/core/FallingValue.h` reads `juce::Time::getMillisecondCounterHiRes()` (near line 33), while `Clock.h` says a meter's peak hold reads Phazite's clock. Why: a test that holds the clock can't hold this one. Done when: it reads `Clock`, or `Clock.h`'s comment no longer claims it. Found (2026-12-01): it read JUCE's clock; it reads `Clock` now, and the compressor's test of it holds the clock.

- [x] **S.** The drum sampler uses the shared filter.

    Where: `DrumSampler.cpp` (near lines 653 to 657) holds an inline copy of the state-variable filter in `dsp/Filters.h` (near 78 to 82). Why: two copies of one filter can drift. Done when: one is left and the drum sampler's golden renders are unchanged. Done (2026-12-01) for the filter's steps, which were the copy; the drum sampler keeps its own coefficients, worked out in `float` where `makeFilter()` works in `double`, so that its sound stays the same to the bit.

- [x] **S.** One list of Phazite's own devices.

    Where: the two lists that must match in `src/model/base/Devices.cpp` (near lines 30 and 53). Why: a new device added to one list alone compiles. Done when: one table gives both.

- [x] **M.** Every parameter is written at its enum's place, and the compiler checks that none is missing.

    Where: nine devices keep the enum and the table as two parallel lists with no check (Age, Delay, Limiter, Filter, Motion, Reverb, Saturator, Stereo, Vocoder); four check only the count (`static_assert (std::size (parameters) == ...)` in `Compressor.cpp` line 134, `Sampler.cpp` line 165, and the like). In `Stereo.cpp` (line 16) swapping `invertLeft` and `invertRight` still compiles. Why: a parameter's ID is saved in projects, so a swap is a silent wrong sound. Done when: each table is filled by index, as the EQ and the drum sampler already fill theirs, with a compile-time check that every slot is set.

- [x] **S.** The compile-time builder of parameter IDs moves to `core/`, and the EQ uses it.

    Where: `DrumSampler.cpp` (near lines 60 to 109) builds its pads' IDs and names at compile time; `Equalizer.cpp` (near 22 to 57) types out 18 arrays for 8 bands by hand. Why: the next device with repeated parts (bands, operators, zones) needs the same. Done when: both use one helper in `src/devices/core/`, and the saved IDs are unchanged in the golden project.

- [x] **M.** Typed readers of a parameter's value.

    Where: the audit counted 83 `> 0.5f` tests for a switch and 57 casts to read a choice, across the devices. Why: the description already says which parameters are switches and choices; the reads repeat it untyped. Done when: `isOn (values, p)` and `choice<E> (values, p)` in `core/` replace them.

- [x] **M.** One helper for data the audio thread swaps in and frees later.

    Where: `freeRetired()` and its `Retired` list are the same in `Synth.cpp` (line 767), `Sampler.cpp` (line 316) and `DrumSampler.cpp` (near 290). Why: this is lock-free code, written three times here and twice more in the engine (section 3). Done when: one helper in `src/devices/core/` serves all three, and the engine's item uses it too, since the engine may include `devices/`.

- [x] **M.** One glide for parameters.

    Where: `Synth::Line`, `Saturator::Glide`, Stereo's `glide`, and a hand-written "first block: jump to the targets" in eight devices (for one, `Stereo.cpp` near lines 155 to 168). Why: each device re-solves the same smoothing. Done when: one type in `core/` does it, with the first block's jump built in, and the golden renders are unchanged. Done (2026-12-01) as one header, `core/Glide.h`, with the three rules there are (a straight line, one one-pole step, two), each taking its first target at once: one formula for all would change every device's sound. The devices' small differences (a landing here, none there; one in doubles) are kept as they were and listed in the backlog.

- [x] **M.** A shared voice pool for the instruments.

    Where: `findVoice()` and `stealVoice()` in `Synth.cpp` (lines 1078 and 1105), `FmSynth.cpp` (536 and 564) and `Sampler.cpp` (456 and 483), with a variant in `DrumSampler.cpp` (line 491); the comments say "as the Synth's does". Why: the next instrument (the multisampler, roadmap 4.10) would copy it a fifth time. Done when: a `VoicePool<Voice>` in `core/` owns finding, stealing and fading a taken voice, and the four instruments' golden renders are unchanged.

- [x] **M.** A device's fixed traits are fields of its description.

    Where: `src/devices/core/Processor.h` lines 164 to 194: `wakesWhenValuesChange`, `playsWithTheSong`, `takesWholeBlocks`, `startsEarly`, `playsChannelsApart`, `overridesMix` are virtual functions that each return a constant, most for one device. Why: a constant belongs in `DeviceInfo`, where the engine can read it without a call and a test can list it. Done when: those that never vary are fields, and only what depends on state stays virtual.

- [x] **L.** A device says after each block whether it may sleep.

    Where: `engine::DeviceRunner` asks five separate questions to decide (`getTailSeconds`, `isWaitingToPlay`, `wakesWhenValuesChange`, `wakesFor`, `playsWithTheSong`; `DeviceRunner.h` near lines 233 to 257), with special cases from known bugs 37 and 203. Why: one status returned from `process()` (keep going, may sleep, sleep once quiet, tail of so long), as CLAP does it, is one rule instead of five. Done when: the runner decides from that status alone and the conformance suite's sleep rules pass. It changes the contract between two folders, so do it before the next device is added, not after. Done (2026-12-01): `process()` returns what the device says of resting (`devices::Played`: whether it may once quiet, its tail, and whether a change of its values or the song starting wakes it), and the runner falls asleep by that alone. Two questions stay, asked of a device that isn't being played and so can say nothing: `wakesFor()` (would it sound for these values) and `isWaitingToPlay()` (a pad its editor played); and `getTailSeconds()` stays for a render's length.

- [x] **L.** The longest functions split into named steps.

    Where: `Synth::render()` is about 720 lines (`Synth.cpp` from near line 1498); `Saturator::process()` and `Compressor::compress()` about 350 each. Why: they are well commented but hard to change safely, and they are where FabFilter-grade work will happen. Done when: each is a sequence of named steps and the golden renders are unchanged to the bit. Done (2026-12-01): `Synth::render()` is 38 lines of named steps (a voice's control step, its modulation, its oscillators, sub and noise, filter, and its samples), `Compressor::compress()` 67, and the Saturator's long functions, which were `play()` and `playPath()`, the same; a hash of 25 cases and the golden renders are the same to the bit. Speed was the hard part: as plain calls the Synth's steps cost 12 to 14 %, so the steps a voice or a sample takes are forced inline, and each device measures as before in a release build, old and new run in turns ([performance.md](performance.md)).

- [x] **Check, L.** Profile the instruments before any SIMD.

    Where: the device loops process one sample at a time; the only vector calls are JUCE's helpers for clearing and scaling a buffer. `docs/performance.md` has the Synth at 15.9 % of a core for 16 notes at 4x, and says none is near a limit. Why: packing voices or unison copies into vector lanes could give 2 to 4 times (an estimate, not measured), at the cost of rewriting the inner loops and changing the golden renders. Done when: a profile of the Synth, FM and Sampler under a heavy patch is on `docs/performance.md`. Only a result near the limit opens the work. Done (2026-12-01): the profile is on [performance.md](performance.md) ("Where the instruments' time goes"), taken by a sampler in the tests (`tests/SamplingProfile.h`, Windows; the case "Benchmark: where the instruments' time goes, by step"). The FM synth and the Sampler are far from any limit (their heaviest patches 29 % and 23 % of a core); the Synth is past one only with its heaviest patch at 4x (218 %; 110 % at 2x), 54 times its everyday 16 notes. So the work opens for the Synth alone, and what it would reach is on that page: under a core at 2x, not at 4x, and under 2 times while the build targets SSE2. Whether to do it, and for which processors, was open question 66: declined for now (the owner, 2026-12-04; [decisions.md](design/decisions.md), "Engineering"); the backlog has the three cheaper gains the profile found.

**Not now:** a parameter list whose structure varies (the drum sampler pads a fixed list to 3,457 parameters) and a note's own identity in events (needed for MPE). Both change the contract and wait for the feature that needs them: the multisampler, an FM matrix, or MPE.

## 8. src/ui (85,000 lines)

The way the UI is built on JUCE is right: views hold plain copies by ID, hit-testing works from data, and editors list their parts as records. The work is repetition in the editors and the mixer, then the one mechanism that strains, how a view learns what changed. Its four parts run from the quickest to the largest.

### 8a. ui/devices (23,000 lines)

- [x] **S.** Every `Part` record names its fields.

    Where: `StereoEditor.cpp` line 345 writes `{ "Image", &shown, 240, 196, 120, true, 160 }`; `CompressorEditor.cpp` (near 270) names each field. Why: five bare numbers in a row can't be read or checked. Done when: every editor uses the named form.

- [x] **S.** One table maps a device type to its editor.

    Where: two if-chains over type IDs in `DeviceEditors.cpp` (near lines 58 and 117). Why: a new editor has to be added to both. Done when: one table serves both.

- [x] **S.** The fallback editor is built from `ParameterControls`.

    Where: `DeviceKnobs` in `DeviceEditors.cpp` (near lines 131 to 186), with its own 10 Hz timer (line 155), shows switches and choices as knobs. Why: it re-implements what `ParameterControls` does properly. Done when: a device without an editor of its own shows the same controls an editor would.

- [x] **S.** One tab painter and one click handler for choices.

    Where: `DeviceLayout.cpp` (near 76 to 106) and `ParameterControls.cpp` (near 476 to 498) paint tabs almost alike; `ChoiceButtons` and `ChoiceTabs` share a click handler word for word (near 365 and 525). Done when: each exists once.

- [x] **M.** Editors name parameters by the device's enum, with each shown name beside its ID.

    Where: `StereoEditor.cpp` lines 339 to 344 pass `{ "balance", "mono", "swap", ... }` and, separately, `{ "Balance", "Mono", "Swap", ... }`; the same in `FmEditor.cpp` (near 1574) and `MultibandEditor.cpp` (near 1348). `LimiterEditor.cpp` already uses the enum. Why: a wrong string is found only by a test, and two lists out of step mislabel a knob with nothing failing. Done when: `makeControlsPart()` takes entries of `{ parameter, shown name }` by enum, and no editor passes a parameter's ID as text.

- [x] **M.** A parameter's description carries its help text.

    Where: `ParameterInfo` in `src/devices/core/DeviceInfo.h` has no such field, so `CompressorEditor.cpp` (near lines 228 to 263) cuts up and rewrites the generated tooltips. Why: a tooltip is a fact about the parameter. Done when: the field exists, tooltips come from it, and the string surgery is gone. It adds a field in `src/devices`.

- [x] **M.** One builder for the synths' filter, envelope and LFO parts.

    Where: about 50 near-identical lines each in `SynthEditor.cpp` (near 548), `FmEditor.cpp` (near 1577) and `SamplerEditor.cpp` (near 880), and the "copy every parameter value" loop again in `CompressorEditor.cpp` (near 197) and `MultibandEditor.cpp` (near 1260). Done when: `SynthParts` builds the three parts for all three editors, and one function reads a device's values.

- [x] **M.** A graph's hit-testing, hover and readout live with its drag.

    Where: `graph::HandleDrag` in `DeviceGraph.h` (near 203 to 323) already gives 19 graphs one drag grammar and offers a readout and tooltip; each graph still writes its own `findTarget`, hover state and `describe` (for one, `MultibandEditor.cpp` near 531 and 795). Why: centralising the drag fixed known bugs 116, 117 and 140; this is the same step for what is left. Done when: a graph declares its handles (points, edges, bands) and the shared code finds, lights and describes them. Done (2026-12-01) for 18 of the 19 graphs; the step sequencer keeps its own code, as it is drawn freehand (a drag sets every step it passes) and has no handle to find.

### 8b. ui/mixer (7,900 lines)

- [x] **S.** One send control, one send menu, one wording for a channel's kind.

    Where: a send row in `Inspector.cpp` (near 568) and a send slot in `ChannelStrip.cpp` (near 18) with identical tooltips; `showSendMenu` in both (near 831 and 303); a channel's kind worded three ways (`ChannelStrip.cpp` near 329, `DevicesView.cpp` near 1657, `Inspector.cpp` near 728). Done when: each exists once in `StripParts`.

- [x] **S.** The Devices view's bodies share a small interface.

    Where: nine `dynamic_cast`s in `DevicesView.cpp` (near 1517 to 1630 and 1781 to 1795) tell its possible bodies apart. Done when: the bodies implement one interface and the casts are gone.

- [x] **M.** One device list for the strip and the Devices view.

    Where: "compare the ID list, rebuild all if it differs, else update each" in `DeviceSlots.cpp` (near 264) and `DevicesView.cpp` (near 552), and the drop handling in both (near 353 and 626). Done when: both views use one list component or one shared helper.

- [x] **M.** Every poll of values runs on the shared ticker.

    Where: private timers in `ChannelStrip.cpp` (line 156, 8 Hz), `Inspector.cpp` (1554, 10 Hz), `DevicesView.cpp` (1158, 15 Hz), `MasterStrip.cpp` (42, 5 Hz), each automation lane in `PlaylistAutomation.cpp` (104, 10 Hz), and the title, top and status bars (4 Hz each). Why: `ui::DisplayTicker` exists to be the one timer, and each of these checks `isShowing()` on its own. Done when: they register with the ticker at the rate they need and no view starts a polling timer. Done (2026-12-01): a display says its rate (`DisplayTicker::Display (component, timesPerSecond)`; `ui::TickedLook` for a look beside a component) and is ticked on the nearest whole number of the ticker's ticks (8 a second is 7.5, 4 is 3.75), those of one rate together; the strips, the inspector, the Devices view, the automation lanes, the four bars, the modulator's editor, the Progressions, Export and Render panels, the plug-in window's button and the audio clip editor's look are on it. Timers that do more than show values stay, each for its reason: the browser's (the previewer and folders read late), the Project view's (disk reads), the time-line editors' (a frame watchdog that must run where nothing shows), and the one-shots, fades and windows' lifecycles.

### 8c. ui/shell, browser, project, versions (23,600 lines)

- [x] **S.** A settings row takes its name and description from its command.

    Where: Scroll Continuously's description is written out at `AppShell.cpp` (near line 1572) and again at `SettingsPanel.cpp` (near 1453); `addSwitch()` takes the title, description and default by hand. Done when: `addSwitch()` takes the command's ID and the setting, and reads the rest.

- [x] **S.** The divider-drag rules move into `PanelLayout`.

    Where: about 90 lines of arithmetic in `AppShell.cpp` (near 951 to 1029). Why: `PanelLayout` is already a plain value with tests; these rules are the part of it that can't be tested without a window. Done when: they are functions on `PanelLayout` with tests.

- [x] **M.** One helper for "out of date: read again when seen".

    Where: solved three ways: `SightWatcher` in the Versions view, `visibilityChanged()` with a timer in the Project view and the browser, and a re-read of everything each second in the Settings. Done when: all four use `SightWatcher`. Done (2026-12-01): the Project view and the browser use it now, as the Versions view, the Devices view and the inspector did. The Settings need none (their panel exists only while it shows): their re-read of everything each second is gone; they are told of what can tell, and look four times a second at the three things that can't (the keyboard's layout, the track that plays live, Low Latency), and once a second at the devices' delays.

- [x] **M.** The Versions view draws a description a window-free function makes.

    Where: `VersionsView::refresh()` (`VersionsView.cpp` near 1580 to 1729) makes about 25 model queries and decides in the component what the empty list says, the save button's text and the history's rows and branch lines. Why: those decisions can only be tested through the component; `BrowserModel` shows the pattern. Done when: `describeVersionsView (context)` returns a plain struct, tested by value, and the view skips its work when the struct is equal.

- [x] **M.** `AppShell` hands the layout and the notices to classes of their own.

    Where: `AppShell.cpp`, 1,648 lines: it owns every view, wires about two dozen callbacks, registers about two dozen commands and turns version and MIDI-learn events into notices (near 356 to 393). Why: it gains code with every feature. Done when: a layout controller owns `PanelLayout` and `ViewPlaces`, the event-to-notice code is beside `Notices`, and `AppShell` is the wiring alone.

- [x] **L.** The browser's tree state is a value the browser owns.

    Where: `Browser.cpp` (2,885 lines) keeps the state of rows that arrive later in flags: `openingRows`, `queuedKey`, `wantedOpenness`, `afterFill`, `wantedSelection`, `restoringRows`, `justSelected` (`Browser.h` near 181 to 272), with JUCE workarounds W19 and W20 for the tree. Why: with open keys, the selected key and the scroll held as one value, and the tree's items drawn from it, most of the flags go. Done when: the browser's tests pass on the new state. It is a large rework of code that works, so do it when the browser next gains a feature. Done in part (2026-12-01): which rows are open, the row selected and the scroll are one value (`TreeState`, `OpenRows`: `src/ui/browser/TreeState.h`), which each root of the tree keeps and the tree is brought to as its rows come; `wantedOpenness`, `wantedSelection` and `restoringRows` are gone. `openingRows`, `queuedKey`, `justSelected` and `afterFill` stay, each for a reason its comment gives (folders being read in the background, a key pressed before its rows came, JUCE's doubled selection message, what waits for a fill).

### 8d. ui/timeline, playlist, pianoroll, audioclip (19,400 lines)

- [x] **S.** The piano roll ignores changes to clips it does not show.

    Where: `PianoRoll::songChanged()` (`PianoRoll.cpp` line 178) throws its cache away on any clip, tempo, track, view, device or chord change; `SongChanges::changedClips` already names the clips. Done when: a note added in another clip repaints nothing in the piano roll, counted in `tests/PerformanceGateTests.cpp`.

- [x] **M.** One helper for "keep, make or drop components by ID".

    Where: the same loop three times: `Playlist::layOutHeaders()` (`PlaylistRows.cpp` line 185), `layOutClips()` (line 586) and `layOutLanes()` (`PlaylistAutomation.cpp` line 1540); the mixer has a fourth (`MixerView.cpp` near 147). Why: each keeps components by ID, drops those out of view unless in use, and makes new ones within a time budget. Done when: one template does it for all four, and `tests/ScrollingFrameTests.cpp` passes.

- [x] **M.** An automation change re-reads only the lanes it touched.

    Where: any automation change runs `refreshLanes()` then `readPoints()` for every visible lane (`Playlist.cpp` near 522, `PlaylistAutomation.cpp` near 119 and 1621). Needs: section 6, item 1. Done when: a point moved on one lane reads one lane.

- [x] **M.** A tempo or device change keeps the pictures of clips that did not change.

    Where: `Playlist.cpp` (near 531) rebuilds every clip, and `ClipComponent::showClip()` (`ClipComponent.cpp` near 42) drops the cached picture and reads the notes again whether or not anything differs. Needs: section 6, item 2. Done when: `showClip()` with an equal `ClipInfo` does nothing.

- [x] **M.** `paint()` never asks the model.

    Where: `getSongSections()` in the paint of the lanes (`Playlist.cpp` near 32), the sections strip (`SectionsStrip.cpp` near 111) and the chord lane (`ChordLane.cpp` near 142); `getShownClips()` and `getLaneChords()` in the piano roll's (`PianoRollNotes.cpp` near 267 and 359). Why: views read the song three ways (in paint, from a cache stamped with the song's version, from copies kept by `songChanged()`), so a view can be stale for a reason that depends on which way it used. Done when: every view keeps copies updated by `songChanged()` and paints from them alone. Done (2026-12-01) for the song: the editors keep the sections, the chords and keys, the lanes' points, the tempo map as a value (`SongTempoMap`), the loop (told now: `SongChanges::loop`) and what is selected, and read a copy again at once after an edit of their own. Still read where they are used, each for a reason: the piano roll's notes, ghost notes and controller values, kept by the song's version (its tools find their own edits among them before the change is told); a recording's live levels; the waveforms' cache of file identities; and whether a project is open.

- [x] **M.** `TimelineEditor` split by job.

    Where: `src/ui/timeline/TimelineEditor.h` lines 138 to 560, one class with about 100 members: the view, scrolling, following the playhead, the grid, the tools, the zoom history, the overview and the frame log. Done when: each is a part the editor holds, and the three editors' tests pass.

- [x] **L.** A class for each kind of drag.

    Where: one `Gesture` struct with a `Kind` enum and fields for every kind (`PlaylistParts.h` near 258 to 345), driven by switches in the mouse callbacks (`PlaylistTools.cpp` near 374 and 578, `PianoRollNoteTools.cpp` near 92); separate `Drag` enums in the automation, velocity and controller lanes and the ruler. Why: adding a drag means touching every switch; a class with start, move, finish and cancel keeps each drag's state to itself (Ardour's editor is built this way). Done when: each drag is a class behind one interface that `TimelineGesture` drives, and `tests/EditorDragTests.cpp` passes. Done (2026-12-01): each kind of drag in the playlist, the piano roll, the audio clip editor, the lanes (automation, tempo, velocity, controllers), the chord lane, the sections' strip and the ruler is a `TimelineDrag` (`src/ui/timeline/TimelineGesture.h`: start, move, finish, cancel), which the editor's `TimelineGesture` drives; the playlist's are in `PlaylistDrags.cpp` and the piano roll's in `PianoRollDrags.cpp`. The time bar's overview and a track's header keep a small `Drag` enum of their own (two and three kinds, outside this item's list).

- [x] **L.** A view shows its own edit in the frame it made it.

    Where: `clipsBehind` (`Playlist.h` near 275) patches drags that scroll past an edge, because the playlist hears of its own edit one message later; `ClickWatcher` (`Playlist.cpp` near 147) guesses who changed the selection, because the notification does not say. Done when: a view can read the changes pending for this turn at its frame, a selection change says its origin, and both patches are gone. Done (2026-12-01): while a time-line editor has the mouse down in a press or a drag of its own, its frame tells the song's pending changes first (`ProjectContext::tellChangesNow()`, with what waits for the next turn written before it), so `clipsBehind` is gone; a change of the selection says who made it (`SelectionOrigin`, the scope `SongSelection::ByPointer`), so `ClickWatcher` is gone. Outside a drag, changes come by the posted message as before, back to back with the selection's. One thing shows: the playlist's Add Track button brings the new track into view, as its key always did.

**Not on the list:** a store-and-actions UI (Elm, Redux, the lager library). JUCE components are retained, so the keep-or-drop loops stay whatever tells a view of a change, and the commands with their undo steps already own the write side. Tokens and strings as data files are phase A4.

## Leave as it is

The audit found these to be the right tool for their job. They are listed so that nobody reopens them without new evidence.

| Folder | What stays | Why it is right |
| --- | --- | --- |
| `src/engine` | The plan as an immutable list of strips, swapped in whole through one atomic pointer | One reader, so counting finished blocks is all the safety it needs; nothing is freed on the audio thread |
| `src/engine` | Sound that carries on (tails, voices, faders) kept outside the plan, by the song's IDs | A new plan resets nothing |
| `src/engine` | The transport as "the latest state asked for" in atomics | Better than a queue of commands, which can fall behind |
| `src/engine` | Files read ahead in shared chunks by a reading thread | The audio thread never waits for the disk, and clips that share a file share its chunks |
| `src/devices` | A fixed parameter table, values as a list of numbers, the engine's wrapper doing mix, latency and sleep | A device is only sound code, and the conformance suite can hold every device to the same rules |
| `src/devices` | Lock-free taps and meters for the editors, made when an editor first listens | No cost until something is shown |
| `src/sandbox` | One round trip per block through shared memory, with a deadline; a futex on Linux and a named event on Windows | The right wake-up for each system; a plug-in that hangs makes only its own blocks late |
| `src/host` | Requests on the helper's message thread; the block thread kept apart by the plug-in's own lock | It is how VST3 and JUCE expect a plug-in to be called |
| `src/host` | The helper running with the user's full rights | Recorded decision: the sandbox is for surviving crashes, and plug-ins need the disk and the network |
| `src/services` | The library index built in the background and swapped in whole | Readers never lock, the same idea as the engine's plan |
| `src/services` | The sound pack pinned by size and SHA-256 in the program | The right trust model for fixed content |
| `src/app` | Ownership in declaration order, destroyed in reverse; every dialog asynchronous | An explicit composition root with no modal loops |
| `src/ui` | JUCE, retained components, listeners with change groups | Recorded decision; the items in section 8 sharpen it and do not replace it |
| `src/ui` | Hit-testing from data; one painted note grid; components only for clips in view | Already the canvas-plus-data model dense editors need |
| `src/ui` | The device editors' layout engine and hand-drawn pictures | FlexBox and Grid can't do its tabs and pages, and a FabFilter-grade editor is bespoke drawing |
| `src/ui` | `PanelLayout` and `ViewPlaces` as plain values saved as text | Layout is already a value, as in VS Code's workbench |
| `src/ui` | The one display ticker with `DrawnNumbers` | A quiet song repaints nothing |
