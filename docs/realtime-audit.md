# Real-time audit

*Phazite's own engine, with JUCE 9.0.5; measured on 2026-11-05.* This is [roadmap](roadmap.md) step 0.3. It records:
- how Phazite checks that the audio thread follows the real-time rules in `CLAUDE.md`;
- what is known to break them, in JUCE's code, a plug-in's, or Phazite's own until it was fixed;
- what Phazite does about each finding.

A problem in Phazite's own code is fixed; one in JUCE's is worked around, or accepted where it is harmless. The findings keep the numbers that code and other documents cite them by; the numbers of findings that no longer apply aren't used again.

## How it is measured

- **The scenarios:** [tests/RealtimeAuditTests.cpp](../tests/RealtimeAuditTests.cpp) builds small projects through the model (`tests/TestSong.h`) and plays them in real time through Phazite's engine, as the app plays them. Playback goes through the tests' own audio device (`tests/TestAudioDevice.h`), opened on Phazite's device manager as the app opens a device, on a separate thread that acts as the audio thread.
  - The settings are 48 kHz with 256-sample blocks.
  - The engine plays on four threads, that one and three workers, and the monitor counts what the workers do too; two scenarios play on that thread alone, one as a machine with one core does, and the one that takes a lock on purpose.
  - Like the app, the device opens no audio inputs unless a scenario asks for them; a tone comes into its two inputs.
- **Allocations (Windows Debug, and Linux):** [tests/AudioThreadMonitor.cpp](../tests/AudioThreadMonitor.cpp) counts every `malloc`, `realloc` and `free` on the audio thread and on the engine's workers (Phazite's own audio threads, `src/devices/core/AudioThreads.h`). That includes `operator new` and JUCE's `HeapBlock`. In Windows Debug builds it hooks the debug C runtime and records each one's call stack, which DbgHelp turns into function names. In Linux builds with glibc the test program's own `malloc` and `free` stand in for glibc's, hand each call on to it and record its stack; under AddressSanitizer and ThreadSanitizer their allocator's hooks count, without stacks. Windows Release builds and `windows-asan` count nothing.
- **Locks and waits (Linux):** in Linux builds with glibc and no sanitizer (`linux-debug`, `linux-release` and `linux-clang`), the test program's own `pthread_mutex_lock` stands in for glibc's as its `malloc` does, and so do the other functions a thread waits for another with: the timed locks and the read-write locks, the condition variables' and the semaphores' waits, a thread's join, and a wait on a futex made as a system call. Every library's locks come to them: `juce::CriticalSection`, `juce::WaitableEvent`, `std::mutex`, `std::condition_variable`, `std::atomic`'s wait, and a message posted to the message thread, whose queue has a lock. Each call counts, whether the thread went on at once or waited, with its call stack; a try and a wake don't, as neither waits. The sanitizers stand in for the same functions themselves, so their builds count no locks, nor does any build on Windows.
  - **Allowed by name:** `allowedLocks` in `tests/AudioThreadMonitor.cpp` lists where an audio thread may lock or wait, each with its reason: the lock of JUCE's device manager (finding 31), a worker of the engine asleep until its next job, for which no block waits, and a track that waits for its plug-in's answer (finding 9). The innermost function of the stack decides, past those that only say how it locked (`juce::ScopedLock`, `std::mutex`): a lock taken by something that JUCE's callback calls isn't allowed with JUCE's own.
  - **Not seen:** a lock spun for or tried (`juce::SpinLock`, finding 24's spins); glibc's own locks, inside its functions (printing, the allocator, the time zone of a local time, loading a library); `std::call_once`; sleeps, and system calls that can block (files, sockets); an audio device driver's own lock, as the tests play on a device of their own; and the threads of the helpers' processes, which the monitor isn't in.
- **Every block counts:** each scenario plays a set number of blocks, and every one must allocate and free nothing, from the first, unless the scenario names warm-up blocks with the reason (none does now). A lock or a wait that isn't allowed counts from the first block on, warm-up or not. The harness plays one block with the song stopped before it measures, for JUCE's one allocation in a device's first callback (finding 3).
- **Edited while it plays:** a scenario can list edits, each made on the message thread at a set block while the audio thread waits outside what is measured: a parameter and a fader turned, a note added, a clip moved, undo and redo; a parameter turned by the MIDI controller linked to it (what the input sends taken on the message thread, as a control's change), its burst kept and undone; effects added, removed and the instrument replaced; the loop moved and the playhead moved; a track muted and soloed out in the middle of its notes and heard again (its devices play on while it is muted), and a device with latency added and removed, across which the engine keeps the plan before playing while what goes out fades, and a delay grown past its ring, which reads the past from the ring before rather than copy it; and the everyday edits: a send added, switched before the fader and taken away, a track moved into a bus and a track deleted as it plays, whose paths alone fade out and in (a block's work bounded by the block's length, whatever the rings hold), and a track deleted with a latency changed at once, the mix held dipped until the paths that grew read past the leaving paths' fades (2026-11-15, known bugs 78 and 167). None allocates on the audio thread.
- **Memory errors and data races (Linux CI):** the same playback runs under AddressSanitizer and ThreadSanitizer (the `linux-asan` and `linux-tsan` presets). Their suppression files (`tools/lsan-suppressions.txt`, `tools/tsan-suppressions.txt`) are for leaks and races in code Phazite can't change, each explained there and here. The leaks' file suppresses what libX11 keeps as JUCE unloads it ([juce-workarounds.md](juce-workarounds.md), T16), which no audio thread meets; the races' file suppresses one report, which is no race: two threads making a `juce::Time` of a local date and time at once (JUCE's `mktime_local()`, as `juce::ZipFile` reads its entries' times while two sound packs unpack). glibc's `mktime()` reads the time zone again on every call while `TZ` is unset, freeing and copying its name under a lock of its own, which ThreadSanitizer cannot see inside libc, so it reports the one thread's free against the other's copy. (`tools/ubsan-suppressions.txt` is the same for undefined behaviour, which the `linux-asan` build also reports: it holds the FLAC decoder's sums over a damaged file's samples, [juce-workarounds.md](juce-workarounds.md), T12, which no audio thread makes.)
- **A JUCE assertion on the audio thread (Debug builds):** the tests' assertion net (`tests/TestRunner.cpp`) notes it there in a slot made before, without a lock or an allocation of its own, and the tests' thread fails the test with its place. JUCE makes the assertion's message, a `juce::String`, before the net hears of it (`juce_core/logging/juce_Logger.cpp`, `logAssertion()`; only replacing JUCE's undocumented `JUCE_LOG_CURRENT_ASSERTION` macro for `phazite_juce` and all that links it, the app's Debug build too, would avoid them), and on Linux `jassert` then asks whether a debugger is there to stop in (`juce_isRunningUnderDebugger()`, which reads `/proc/self/status` into strings each time: a file read and some 130 allocations): those allocations and frees, and any lock taken there, in a Debug test build only and on a path that fails the test anyway, are left out of what a scenario counts and lists (by their stacks: `AudioThreadMonitor::ofAssertions()`, `getLockSites()`), and its report says that an assertion fired instead. Under the sanitizers, whose counts have no stacks, they can't be told apart, and the test fails by the assertion all the same. One scenario fires one on purpose (known bug 153).
- **To run it:**

  ```
  build\windows-debug\phazite_tests_artefacts\Debug\phazite_tests.exe --test-suite=realtime-audit
  ```

- **Guards:** 79 of the 84 scenarios (the file's test cases without the six of the monitor itself, counted on 2027-01-01) must allocate and free nothing on the audio thread once playback is running, and lock or wait only where that is allowed, or the tests fail, saying where it was and in which block: an empty track whose every callback takes the lock of JUCE's device manager, seen and allowed (finding 31), the browser's preview of a loop, which plays from memory (step 2.18), one empty track, the metronome and a recording of the computer keyboard's notes (step 1.7), an audio input recorded onto an armed track that hears it, with notes played live from another thread (step 3.4), and a take's input whose reading thread is a whole buffer behind, noting what it loses (2026-11-10, known bug 12), audio clips read from their files as they play, and audio clips of a file at another rate than the engine's, resampled as they play (r8brain-free-src, [dsp-audit.md](archive/dsp-audit.md)), automation with an LFO, lanes sweeping the EQ a cycle a beat and fading a volume (step 2.2), every kind of modulator and a macro moving the EQ (step 2.3; the engine moves what they modulate every 32 samples), a container of the EQ and the compressor at half mix with its macro and the track's LFO turning them (step 2.4), containers' chains: three bands with an effect in each, a crossover moved by an LFO and a chain's volume by a macro, two layers, one muted and the other a delay, and an instrument container of two synths split by keys (step 4.11), the mix of step 1.4 (a tone through a bus, a send to a reverb's track, and the master's loudness meter, built with the functions the mixer uses), a frozen track playing its file (step 2.11), a version's bounce heard in place of the song, with both measured (versions, step V3), and Phazite's own devices (step 1.6: the EQ with every band on and its analyzer listening, the compressor ducked through its sidechain by a muted track (since 2026-11-11 in its Duck mode, and also under a kick track, held and let go along a curve, with Listen on), the limiter on the master, the reverb on a track others send to, the synth playing more notes than it has voices, and a beat on the drum sampler, since step 4.12 with its snare in two layers in turn and its kick on a track of its own; then the devices of step 2.10 in a row, the synth's unison and the filter types of steps 2.14 and 2.15; then, in step 2.17, every effect with its editor's displays listening, and the vocoder at 40 bands with another track as its carrier through the sidechain; then the sampler of step 4.6, a crash chopped into reversed slices that choke each other, an 808 gliding in mono through its filter and a loop crossfading under more notes than voices, with a slice played from its editor; and the FM synth of step 4.7, a stack at full feedback with its LFO on Timbre and a pitch envelope, and four operators side by side, one fixed, gliding in mono), and plug-ins in their helpers (step 3.3): an effect after Phazite's synth, and three synths, each handed its block as the engine's block starts; and, from 2026-11-10 (roadmap step 4.13), the chorus of many voices with the phaser's and the flanger's Safe Bass on (since 2026-11-18 Motion's three modes, its Mode automated), the synth's unison stacked and drifting, the FM synth's filter envelope and its operators' start phases, the sampler's sound made from its spectrum, the exciter (since 2026-11-18 the saturator's Band, its Quality automated), the vinyl (since 2026-11-18 Age, its medium and each part's switch automated) and the reverb as a plate; and the tempo changing along the song (step 4.8); and the reverb's Impulse space, its convolution playing a Reverse swell and a response made again for a new Decay while it plays, which its own thread makes and the audio thread takes whole (2026-12-07); and a Sampler's instrument whose long recordings are read from disk as they play, chords under the pedal and the instrument put on and taken off while it plays (2026-12-07, finding 28). Of the others, four only report (an audio clip, a loop stretched to the song's tempo, a clip pitched and reversed, and two tracks in a folder bus), and one takes a lock on purpose, and checks that it is what a guard fails at.

## Results (Windows Debug)

Every scenario plays as the app plays: its song opened as a project, the tests' device calling Phazite's callback on the one audio thread, and Phazite's engine on that thread, with a tone coming into the device's two inputs; the preview plays beside an empty song. The first column covers the warm-up after playback starts (about 0.5 s); the second covers the next second. Measured on 2026-11-10.

| Scenario | Warm-up | Next 1 s |
|---|---|---|
| One empty track | 1 allocation | 0 |
| The metronome, clicking louder on each bar's first beat | 0 | 0 |
| Phazite's engine: its transport and its metronome | 0 | 0 |
| Phazite's engine: chords on Phazite's synth through a track's EQ and fader into the master | 0 | 0 |
| Phazite's engine: audio clips on two tracks, one faded in, read from their files as they play | 0 | 0 |
| Audio clips of a 44.1 kHz file on two tracks, resampled to the 48 kHz engine's rate as they play (r8brain-free-src, 2026-11-06) | 0 | 0 |
| Phazite's engine: chords through a filter whose cutoff is automated, with the volume and the pan automated too | 0 | 0 |
| Phazite's engine: chords and the metronome through tempo changes that ramp, bend, hold and jump (step 4.8) | 0 | 0 |
| Phazite's engine: chords through a filter that an LFO, a note follower and a breakpoint envelope move, the pan and the volume by an envelope follower, steps, a random source and a macro | 0 | 0 |
| Phazite's engine: chords in a bus with a container, sends before and after the fader to other tracks, a sidechain and the loudness meter | 0 | 0 |
| Phazite's engine: chords through a plug-in in its helper (the tests' stand-in) after Phazite's synth | 0 | 0 |
| Phazite's engine: chords on three plug-in synths in their helpers, each handed its block as the engine's block starts, with lines on two more MIDI channels, each bent on its channel, and program changes | 0 | 0 |
| Phazite's engine recording a take: an armed track's input, heard and recorded, and notes played live from another thread | 0 | 0 |
| A take's input that falls a whole buffer behind, noting what it loses | 0 | 0 |
| A take dropped and recorded again while it plays, in its count-in and in the middle of it (2026-12-31) | 0 | 0 |
| Volume automation and an LFO on pan | 0 | 0 |
| A send's level following its lane and an LFO, the lane edited, redrawn, deleted and undone while it plays (known bug 192, 2026-11-17) | 0 | 0 |
| A tone through a bus, with a send to a reverb's track, into the loudness meter | 0 | 0 |
| Phazite's EQ, every band on and one automated, with its analyzer listening | 0 | 0 |
| Phazite's EQ with dynamic bands on the middle, the side and the left, a band's placement and another's Dynamic automated (step S6.4, 2026-11-18) | 0 | 0 |
| Phazite's EQ in Linear phase, a band's Frequency and Gain automated, a band dynamic and one on Mid (step S6.4, 2026-11-18) | 0 | 0 |
| Lanes sweeping Phazite's EQ, a cycle a beat, and fading a track's volume | 0 | 0 |
| Every kind of modulator, and a macro, moving Phazite's EQ | 0 | 0 |
| A container of Phazite's EQ and compressor at half mix, a macro and the track's LFO turning them | 0 | 0 |
| Containers' chains: three bands, their crossover modulated, layers muted, and two synths split by keys (2026-11-09) | 0 | 0 |
| Phazite's compressor, ducked by another track at 70 % mix, with its meters and its trail read | 0 | 0 |
| Phazite's compressor ducking under a kick track, held and let go along a curve, Listen on (2026-11-11) | 0 | 0 |
| Phazite's compressor keyed by another track, its mode, look-ahead and hold moved by lanes (2026-11-18, step S6.3) | 0 | 0 |
| A bass ducking under a kick through a linear-phase EQ, its sound waiting for its key (`Plan::Device::inputDelay`, 2026-11-19) | 0 | 0 |
| Edited while it plays: the EQ of a kick that keys a bass's compressor switched to Linear phase, back to Minimum and to Linear again, the bass's wait following (2026-11-19) | 0 | 0 |
| Edited while it plays: a filter's cutoff turned by the MIDI controller linked to it, its burst kept and undone, turned again (2026-11-20) | 0 | 0 |
| Edited while it plays: a track played into another (its own sound waiting for a limiter's look-ahead), the one playing into it soloed and then the other (its own sound cut and heard again), that one into a bus and back by Undo, a reverb's track into the bus, sends from the bus to another track, to a track that plays its own synth and to the bus, and a track given no output, soloed, heard through its send alone, and back by Undo (S7.4, 2026-12-07; 2026-12-22) | 0 | 0 |
| Phazite's multiband, its low band and master keyed by another track through the sidechain, its key cut, Listen on (2026-11-10) | 0 | 0 |
| Phazite's vocoder at 40 bands, its carrier another track through the sidechain | 0 | 0 |
| Phazite's limiter on the master, pushed 12 dB, with its meters and its trail read | 0 | 0 |
| Phazite's reverb on a track others send to, with an 8-second decay | 0 | 0 |
| Phazite's reverb as a plate on a track others send to, large and fully diffused, with an 8-second decay (2026-11-10) | 0 | 0 |
| Phazite's reverb on a track others send to as a large hall, its mode moved by a lane through the room, the plate and the hall (2026-11-18) | 0 | 0 |
| Phazite's reverb on a track others send to in its Impulse space, a Reverse swell of 4 s, its response made again for a new Decay while it plays (2026-12-07) | 0 | 0 |
| Phazite's amp with its gate, tone and cabinet on, its capture and its cabinet changed for others while it plays, one of them at another rate, and back by Undo (2027-01-01) | 0 | 0 |
| Phazite's amp on each of the example models of the library that plays its captures, on a long response and on networks in a row (2027-01-01) | 0 | 0 |
| MIDI into Phazite's synth, notes overlapping, with dark noise and its LFO | 0 | 0 |
| Phazite's synth with seven unison voices, spread wide, playing chords a sixteenth apart | 0 | 0 |
| Phazite's synth with eight unison voices, stacked two octaves and drifting (2026-11-10), and two oscillators warped, an envelope sweeping each note's table, LFOs fading in, legato glides, Drift and a slot moving another's amount, the fade and that amount automated (S6.7), and its Quality switched by a lane between 4x, 2x and 1x while chords sound, its filter Driven near singing and its Character switched by a lane every two beats (S6.7) | 0 | 0 |
| Phazite's filter, saturator, multiband, delay, Motion as a phaser, as a flanger and as a chorus (eight voices a side, each in its part of the sweep, with Shimmer, feedback, High Cut and Safe Bass; 2026-11-10; its Mode moved by a lane from mode to mode a beat each, so that its modes fade into each other all the time; 2026-11-18), Stereo (Spread, Bass Mono, Balance, Swap Sides and the DC filter on; 2026-11-18) and limiter in a row on a tone, the phaser's and the flanger's Safe Bass on at a quarter of the mix (half theirs before they were Motion's modes), the filter swept by a lane | 0 | 0 |
| Phazite's saturator on the synth's chords, its Band on (To at 12 kHz), driven 30 dB into a lopsided Tube and lifted 6 dB at half its mix, From swept by a lane from 1 to 8 kHz each beat and its Quality moved by a lane from 8x to 4x and 2x and back a beat each, its editor's scope listening and Listen on for the first half second (2026-11-18, in place of the exciter's of 2026-11-10) | 0 | 0 |
| Phazite's filter on the synth's chords, a low-pass at a Resonance of 97 % driven 18 dB at half its mix, its cutoff swept by a lane from 200 Hz to 4 kHz each beat, its Character switched by a lane every two beats and its Quality moved from 8x to 4x and 2x and back a beat each, its editor's display listening (2026-11-18, roadmap step S6.6) | 0 | 0 |
| Phazite's Age on the synth's chords: a deep wow and flutter, its drive, a head bump, the lows in mono, hiss, dense crackle and dropouts, its medium and each part's switch moved by lanes, its high cut swept by a lane, its editor's pitch, clicks and dropouts read (2026-11-10; Age since 2026-11-18) | 0 | 0 |
| Phazite's delay on the synth's chords: each side its own time, ping-pong, a feedback of 105 %, the modulation and the duck at work, both times swept by lanes, its Sync, Freeze, Character and Transition switched by lanes, its editor's display listening (2026-11-18, step S6.6) | 0 | 0 |
| Phazite's EQ, filter, saturator, compressor, multiband, delay, reverb, Motion and limiter in a row on a tone, every one's editor's displays listening | 0 | 0 |
| Phazite's Tuner on the synth's chords, its editor's tap listening and read, then Time three times in a row: in loops of a beat at 2/3 with its Mode moved by a lane through Half Speed, Stutter and Tape Stop a beat each, in Stutter (eighths, a new slice each beat, gated, climbing a fifth) and in Tape Stop (a synced quarter's stop, a short start), each one's Engage switched by a lane on for a beat and off for the next | 0 | 0 |
| Phazite's synth's Comb +, swept by Envelope 2, chords a sixteenth apart, and its filter's Comb - on a tone | 0 | 0 |
| Phazite's synth's Comb +, Envelope 2 opening the cutoff by four octaves at each note, chords a sixteenth apart | 0 | 0 |
| Phazite's synth's Vowel, swept by Envelope 2, chords a sixteenth apart, and its filter's Phaser on a tone | 0 | 0 |
| Phazite's synth's Sample & Hold, swept by an envelope at each note, chords a sixteenth apart | 0 | 0 |
| A beat on Phazite's drum sampler, its hats choking each other, its snare in two layers in turn, its kick on a track of its own, a pad played from its editor | 0 | 0 |
| Phazite's sampler: a crash chopped into reversed slices that choke each other, an 808 gliding in mono through its filter, a loop crossfading under more notes than voices, a seamless sound plucked from random starts with times and a filter that follow the key and the velocity (2026-11-10), a slice played from its editor | 0 | 0 |
| Phazite's sampler playing an instrument (its Instrument mode, roadmap 4.10): 64 notes at once and a run of short notes taking voices from them, the sustain pedal down and up holding them and its release sounds waiting for it, looped layers, round robin, release sounds on every key, through a comb filter; the sampler's first instrument given while it plays, with the memory of the filters past its 16th voice, which the audio thread takes in the same block, and the instrument swapped twice more (2026-12-07) | 0 | 0 |
| Phazite's sampler naming an instrument while the song plays (roadmap 4.10, `src/player/devices/internal/SamplerInstruments.h`): one named, loaded in the background and taken by the sampler without a plan; another named in its place; an Undo that finds the first kept; and a third named in one edit and looked for in a later one, arriving while blocks play (2026-12-07) | 0 | 0 |
| Phazite's FM synth: a stack at full feedback, chords a sixteenth apart, its LFO on Timbre, a pitch envelope, and four operators side by side, one fixed, one fed back toward a square, spread, gliding in mono, its filter opened by its envelope and by velocity on every note and two operators starting from their own phases (2026-11-10) | 0 | 0 |
| A frozen track: its synth's notes played from its frozen file | 0 | 0 |
| A version's bounce heard in place of the song, both measured as they play (Hear It); an edit, which brings the song back; and the bounce heard again (2026-12-25) | 0 | 0 |
| An old version opened live in the song's place while it plays, back to Now, and A/B twice (2026-11-19) | 0 | 0 |
| An audio clip | 0 | 0 |
| Two tracks in a folder bus with Phazite's compressor | 0 | 0 |
| A loop at 120 BPM stretched to 100 BPM, played from Phazite's render | 0 | 0 |
| An audio clip turned up 6 dB, pitched up 3 semitones and reversed, played from Phazite's render | 0 | 0 |
| A loop at 120 BPM previewed at 100 BPM, stretched by Phazite into memory as it starts (the browser's preview) | 0 | 0 |

Steady playback is clean everywhere, and the warm-up nearly so: what is left is JUCE's device callback sizing its buffer on a device's first callback (finding 3).

## Findings and actions

"Measured" means the audit saw it. "Source" means it was found by reading the code.

### Allocations

**3. JUCE's device callback** (measured): `juce::AudioDeviceManager` sizes a temporary buffer on its first callback, once per device. Accept it.

**32. JUCE's test sound** (source, 2026-12-24: `juce_AudioDeviceManager.cpp`).
- **What:** `playTestSound()` makes a second of a 440 Hz tone on the message thread, and the audio thread frees it, in the block it ends in (`testSound.reset()` in `audioDeviceIOCallbackInt()`): a second after a press of Test Sound in the settings' Audio group (`EngineContext::playTestSound()`), of Play a Test Sound in the welcome window, or of Test in JUCE's list of devices there (`src/ui/shell/Welcome.cpp`). Pressed again before that, or with the device stopped, the message thread frees it.
- **Action:** accept it: two frees for a press, as its tone ends. If that is ever heard, play a tone of Phazite's own on the previews' engine, as the startup sound is played (`src/player/engine/StartupSound.h`).

### Locks and messages

**9. Hosted plug-ins** (source).
- **What:** JUCE's plug-in hosting holds each plug-in's callback lock while it processes a block, which the message thread also takes when it prepares, resets or bypasses the plug-in.
- **Action:** every plug-in plays in a helper process of Phazite's (`player/plugins/internal/SandboxedProcessor.h`, since 2026-11-02, step 3.3): Phazite's audio thread takes no lock of a plug-in's; it hands the block to the helper through shared memory and waits for the answer, asleep, until a deadline of the block's own length (a millisecond at least), and the helper's audio thread holds the plug-in's lock as it plays, as any host's does (`src/host/core/Instance.h`). That lock is also the helper's message thread's while it sets the plug-in (a state, a program, the offline switch), which a sampler reading its library may hold for longer than a hang: a live block tries it, spinning for half its own length at most (`devices::pauseInSpin()`, as the engine's threads wait for each other), and is answered as one the plug-in didn't play (`BlockInfo::played`) where the message thread still has it, which Phazite plays as a late block, its notes and changes going with the next (since 2026-11-20; it waited before, and the helper was ended for a hang). A plug-in that misses the deadline makes its own block late, never the song's. The guarded scenarios with plug-ins play the tests' stand-ins through their helpers, an effect, and three synths each handed its block as the engine's block starts (`devices::DeviceTraits::startsEarly`, a field of its description), and allocate nothing in steady playback. Renders (exports, stems, freezing, bouncing) hand each block to the plug-in's helper too, and wait for it off the audio thread: as long as it takes (a plug-in may only be slow: known bug 42), a little at a time, until its helper has gone, which fails the render, naming the plug-in, or the render is cancelled; once a render has waited as long as a hang takes live, its window names the plug-in, so that the user can cancel it. A plug-in prepared for another rate or a longer block is asked for its channel without waiting (known bug 166), and skipped, as a late one is, until it has come.
- **Waiting for the offline switch (renders only):** a render's first block waits on the helper's thread that plays the plug-in, in sleeps of a millisecond, until the helper's message thread has told the plug-in that it plays offline (JUCE's VST3 host prepares a plug-in only on the message thread; `Instance::run()`, `src/host/core/Instance.cpp`). Only a block that says it is a render's waits so, and a render waits for its plug-ins anyway; a live block never does: the plug-in is told it plays live again as the render gives it back, on the message thread, and failing that a live block plays as the plug-in is, or is answered unplayed while the message thread switches it. The helper is kept out of Windows' power throttling (`keepFullSpeed()`, `src/host/core/Platform.cpp`), so that those sleeps last a millisecond, not a 15.6 ms tick, while no window of its shows.
- **Waiting for a program change (renders only):** a render's block that holds a program change waits the same way, in sleeps of a millisecond on the helper's thread that plays the plug-in, until the helper's message thread has set the program (JUCE's VST3 host sets a VST3's program parameter there; `Instance::run()`, `src/host/core/Instance.cpp`), so that the program plays from the start of that block in every render. A live block never waits: its program comes at the message thread's next tick.

**11. Stretched, pitched and reversed clips** (measured, steps 1.5, 2.6 and 2.18).
- **What:** stretching or pitching audio as it plays would grow the stretcher's buffers on the audio thread, and cost far more than reading a file.
- **Action:** since step 2.18 (2026-10-28) Phazite renders those clips itself, with Rubber Band's R3 engine, on two background threads of its own (`model/arrangement/internal/ClipRenders.h`), and the engine plays each render as a plain clip: only a file read, ahead of where it plays, by the engine's reading thread (`engine/audio/FileReader.h`). The clip is silent until its render is ready, usually well under a second for a loop. The audit's two scenarios play from those renders.

**13. Recording** (measured, step 3.4; through Phazite's engine since 2026-11-02).
- **What:** a take must not lock, allocate or write files on the audio thread, and must not lose its first blocks while the message thread is slow to hear that recording started.
- **Action:** Phazite's engine takes the audio device's inputs in its own callback, plays them through the tracks that hear them, and copies each armed track's input, from the first sample the song plays after the take is given to the engine (after the count-in), into a buffer of its own that one reading thread empties into a file (`engine/core/Recording.h`, `player/transport/internal/Take.h`). The take is made and freed on the message thread and handed to the engine whole; the engine knows the song's sample it started on, so nothing depends on when the message thread hears that recording started. The notes played live come out of the engine with the clock they came in at. The guarded scenario records a tone onto an armed track that hears it, with notes played live from another thread, and allocates nothing once recording runs. Since 2026-11-10 (known bug 12), what an input loses while its reading thread is a whole buffer behind (a drive that stalls) is noted, where and how much, in a queue of a fixed size beside the buffer, which the reader fills with silence so that the take stays in time; a second guarded scenario checks that noting it allocates nothing. Since 2026-11-15 (known bug 38), the take that goes on after a jump is made whole and handed to the engine before the jump is asked for, and waits for the jump by the engine's count of locates taken, an atomic; a block that still plays the take before hands what it records on to it through an atomic pointer, so it starts where the playhead lands, to the sample, with neither thread waiting for the other. A write of a take's file that fails is noted in an atomic flag by the writing thread, never the audio thread, which the message thread's timer reads. Since 2026-12-31, the take that Record Again drops goes on the message thread, once the engine has let go of it, and the next is made whole and handed over as one after a jump is, waiting for the start asked for right after; a guarded scenario does it in a count-in and in the middle of a take. Each input is measured as it comes in, for the armed tracks' meters, by a meter as the channels have (atomics written by the audio thread alone).

**17. Previews** (measured, step 1.5; fixed 2026-10-28): stretching a previewed loop as it played grew the stretcher's buffers in its first blocks, so a preview started while the song played could make it glitch.
- **Action (step 2.18):** Phazite stretches a previewed loop itself, as its clip would be, with Rubber Band's R3 engine (`player/engine/internal/PreviewLoop.h`): on a thread of its own, into memory, at the output's rate, starting at once (R3 offline needs no study pass, which only counts frames), and the preview plays as soon as a quarter of a second is ready with the render running at least twice as fast as it plays: about 55 ms after it is chosen for four bars (`windows-profile`).
- **Since 2026-11-02:** previews play on Phazite's engine for previews, beside the song's (`player/playback/internal/PlaybackHost.h`). The stretched loop is an audio region whose file the previews' own reading thread reads from memory, waiting there for the render, and a loop starts once the first 32768 frames are stretched (the part the engine reads of a file at once). The guarded scenario plays it beside an empty song and allocates nothing, in steady playback or (since JUCE 9) its warm-up.

**22. Live MIDI** (source; found by the performance audit, 2026-10-21, finding R8).
- **What:** a note played live comes from another thread (a MIDI input's, or the message thread for the computer keyboard) while the audio thread plays; a lock between them would make the audio thread wait whenever a note arrives as a block is processed.
- **Action:** live notes reach the engine through a queue of a fixed size that any thread pushes into and the audio thread takes from, without locks or allocation (`engine/core/EventQueue.h`), and play in the next block. Watch it in the benchmark of a live note (`tests/Benchmarks.cpp`); `tests/LiveInputTests.cpp` checks that a live note sounds at once, and that every live note sounds however long the message thread was busy.

**24. Yielding while another thread's task finishes** (measured, 2026-11-02, after the owner heard crackling "in different scenarios": the Fold Lead preset played live, House Groove's start).
- **What:** Phazite's engine plays a block's strips as tasks on the audio thread and its workers (`engine/core/Workers.h`). A task waits for the inputs other tasks are playing, and the audio thread for the tasks the workers took, and both waited with `std::this_thread::yield()`. On Windows that is `SwitchToThread()`, which hands the core to any thread ready on it, a busy UI thread at the normal priority included, for the rest of its time slice. Measured on Windows 11 with a normal thread busy on the core of a thread in MMCSS's Pro Audio task, idle 2 ms between blocks as an audio thread is: a third of 30,000 yields took over 1 ms, and the worst 16.6 ms, several blocks. `Sleep (0)` was no better (a fifth over 1 ms, worst 15.8 ms). A spin with the processor's pause instruction never took a measurable time. A busy UI while the song plays (the playlist repainting, keys being played) therefore cost blocks whenever it shared a core with a waiting audio thread.
- **Action:** the engine's threads spin for each other (`devices::spinUntil()` in `devices/core/AudioThreads.h`), never giving the core away: the tasks they wait for are real-time safe and end by the block's deadline (a plug-in's round trip has one), so a wait costs at most that long a spin.

**26. Waking the workers** (source, 2026-11-30: libstdc++ 13's `bits/atomic_wait.h`, which Ubuntu 24.04's GCC 13 and Clang 18 both build with; not measured).
- **What:** the audio thread wakes the engine's workers at each block with `std::atomic<std::uint32_t>::notify_all()` (`Workers::run()`, `engine/core/Workers.cpp`), and the C++ standard doesn't promise that a notify neither locks nor calls the system.
- **Action:** none needed on Linux. For a scalar the size of a futex's word, which the workers' count is, libstdc++ waits on the atomic's own address. A notify reads a count of waiting threads (an atomic load) and makes one `FUTEX_WAKE` system call only if some thread waits; that call wakes and never waits. It takes no lock: the mutex and the condition variable are the branch for systems without a futex. A worker spins 50 microseconds for the next block before it sleeps, so blocks played back to back (a render) make no call, and live playback makes the one a block that waking a sleeping thread costs on any system. The counts of waiting threads are sixteen, shared by address, so a thread that waits on another atomic can cost the call too. Keep the workers' count four bytes wide: a wider type waits through a word it shares with other atomics. The libraries of Windows and macOS were not read for this.

**31. The lock of JUCE's device manager** (source, 2026-12-24: `juce_AudioDeviceManager.cpp`).
- **What:** `audioDeviceIOCallbackInt()` takes a lock of the manager's (`audioCallbackLock`, a `juce::CriticalSection`) as each of the device's callbacks begins and holds it until the block is done, so the audio thread waits for any other thread that has it. The others take it when an audio callback is added or removed, when a device starts, stops or fails, when the manager's own MIDI output changes (Phazite gives it none), and twice as the test sound begins (finding 32), to swap a pointer.
- **Action:** accept it. Phazite adds one callback, as the app starts, and removes it as the app closes (`src/player/playback/PlaybackHost.cpp`), and a device starts before its first block and stops after its last. So while blocks play only the test sound takes the lock, for a pointer's swap. Nothing may add or remove a callback, or take `getAudioCallbackLock()`, while the song plays. Phazite tries that lock, never waiting for it, only where a device that is on asks for no block (`PlaybackHost::runBetweenBlocks()`): to free the plans that no block will play, four times a second once the device is silent (its hardware unplugged, or nothing connected to JACK's ports), and as a render that waited in vain for a block takes the song's plug-ins. A block that comes in that moment waits until they are freed, once, after a silence.

**33. The lock of JUCE's Linux devices** (source, 2026-12-26: `juce_ALSA_linux.cpp`, `juce_JackAudio.cpp`).
- **What:** an ALSA device and a JACK one each hold a lock of their own (`callbackLock`, a `juce::CriticalSection`) while a block plays. The others take it as the device starts or stops, to swap a pointer; JACK's also as another program connects or disconnects Phazite's outputs, which stops the device for a moment.
- **Action:** accept it, as 31: while blocks play, only a connection of Phazite's made or cut in a patchbay takes it, which interrupts its sound anyway.

### Work in one block

**25. Every device reset at Play and at a jump** (source, the threading audit of 2026-11-20; measured the same day).
- **What:** Play, and every jump while the song plays, resets every device of every track in the block that starts or lands (`Engine::flushStrip()`), on the audio thread and its workers, and a delay line's reset writes silence over the whole of it: a Delay's two lines of five seconds (2 MiB at 48 kHz, 8 MiB at 192 kHz), a Reverb's lines of all three modes (1.35 MiB), and until now the EQ's linear phase (0.3 MiB). The audit, reading the code, expected a dropout at small buffers. Measured (`Benchmark: each device's reset`, [performance.md](performance.md)): a Delay's reset takes 0.35 % of a block of 128 samples and a Reverb's 0.6 %, so ten of each take about a tenth of one block, once, shared by the workers.
- **Action:** the EQ's linear phase forgets its history and its convolution's partitions by a count of what came in since its reset, to the bit what the cleared memory gave, and writes none of them (it costs nothing for each sample: a run of silence before the run that reads, and fewer partitions summed just after a reset); what its convolution still clears is counted (`devices/dsp/ClearedSamples.h`), and `tests/EnginePlaybackTests.cpp` holds a Play's and a jump's block to a small bound of what is counted so. A delay line and a comb are cleared whole as before: the same count there puts a compare on every read of a line, which made the Reverb 40 % dearer and the Delay 16 % for as long as they play (measured, 2026-11-20), to save a tenth of one block at Play. If Play is ever heard to drop out with dozens of delays at 64 samples, a line can clear only what it took in since its last reset, counted for each block by its device ([backlog.md](backlog.md)).

**27. The Reverb's Impulse space: its responses made off the audio thread, but in a render on the render's own** (source and
measured, 2026-12-07).
- **What:** a convolution's response for a new Source, Decay or Size is seconds of taps transformed into spectra (up to 10
  MB at 48 kHz): far too much for a block, and it allocates.
- **Action:** live, the audio thread only says what it wants (a number in an atomic) and takes a response made whole
  (`src/devices/reverb/ImpulseSpace.h`): the message thread's device timer (`releaseUnused()`) wakes a thread of the
  reverb's own, which makes it and puts it where the audio thread takes it as a block begins, by exchanging a pointer.
  What the audio thread lets go of (the response before, once the glide to the new one is over) it pushes into a lock-free
  queue (`juce::AbstractFifo`, 32 places) that the message thread frees from; it takes a new response only while the
  queue has room for two, so it never has to keep one it can't give back. Its convolution's memory for the longest
  response is made off the audio thread too: as the reverb is prepared, if the values it is prepared with play the
  Impulse space; otherwise, once it is turned to that space while it plays, by the reverb's own thread with its first
  response, which the audio thread takes whole by a pointer as it takes a response (silence until then). The guarded scenario plays a Reverse
  swell and makes a new one for a new Decay while the song plays. In a render (a freeze, a bounce, an export), where no
  one listens as it goes and the result must be the same whatever the blocks and however fast the machine, the reverb
  makes its response itself, on the render's thread, as it starts and where its largest partitions' lines fall (if the
  Source, the Decay or the Size changed and nothing glides): that thread allocates there, and waits for nothing.

**28. A Sampler's instrument read from disk as it plays** (source and measured, 2026-12-07, roadmap 4.10).
- **What:** an instrument's recordings are hundreds of megabytes: held whole they don't fit, and the audio thread must
  never read a file, wait for one, or free what it read.
- **Action:** each recording keeps the start of each region in memory from its load on, and the engine's reading
  thread reads the rest in chunks ahead of each voice that plays it (`src/engine/audio/RecordingFile.h`, an
  `AudioFile` read only where voices say they read it). The audio thread takes a chunk through an atomic pointer, says
  where a voice begins and ends with atomic counts, and asks for the chunk past a head through an atomic too, waking no
  one (the reading thread looks every 20 ms; the head's length covers that and a slow disk, by the sum in the header);
  a chunk let go of is freed by the reading thread once the engine's count of blocks shows no block can still read it.
  A Sampler that goes while its voices read (its track removed, every device made anew) ends their reading as it is
  destroyed, on the message thread, after the engine has let go of it. The files are opened and closed by the threads
  that read them, never the audio thread: the reading thread, a render's threads (which read their own copies, and may
  close a file the reading thread opened to make room), the load's (the heads), and whichever thread lets go of an
  instrument last (its files closed as its recordings go); at most 64 at once.
- **A late read is a known, handled case, not a fault:** where a voice reaches a chunk not read yet (a disk slower
  than the sum allows, more voices at once than it counts), the source gives nothing, and the voice fades out over 5 ms
  from the last sample it read and ends: no wait, no click, counted for its instrument (`InstrumentInfo::notesCutShort`,
  which the window shows). A file that fails as it is read (deleted, cut short, its drive gone) gives nothing from there,
  the same way, and is told once. The guarded scenario plays chords of long stereo recordings read from disk, held by
  the pedal and let go, with the instrument put on and taken off while it plays.

**29. Tracks' devices played ahead by the workers** (source, 2026-12-09: render-ahead, `Engine::setRenderAhead()`, on in the app unless its setting is off, `Settings::renderAhead`; off in renders and in the tests' engine unless a test turns it on).
- **What:** with render-ahead on, the engine's workers play the devices of the tracks that may play ahead
  (`Plan::Strip::mayPlayAhead`) between the audio device's blocks, up to a lead past where it plays, into a ring each
  track keeps (`src/engine/nodes/AheadSound.h`), and the audio device's block reads what they made. Three things meet
  on the audio thread there: what the workers read of the plan, a track's devices played by two threads, and a block that
  needs a track a worker is playing.
- **Action:** with render-ahead off (as exports play) the plans prepare no rings and the engine offers the workers
  nothing, so it costs nothing (turned off, a track plays out what was made, then the block that holds its claim retires
  its ring, which no thread reads from then on, and the message thread lets go of it with the next plan); the plans keep
  the device's own longest block either way. The rings, the workers' buffers and their control points are made as a plan
  is prepared, or as render-ahead is turned on, on the message thread, so nothing allocates ahead. What the workers read
  of the song's future is the audio thread's prediction, published at the end of each part without a lock
  (`src/engine/core/RenderAhead.h`, a sequence count over a copy). The audio thread never waits for the workers to leave
  a plan: when the plan it offers changes, it offers nothing for two rounds of the readers' count (`AheadReaders`), by
  which time every worker that read the plan before has left it, while that plan is kept from being freed for them
  (`Handover::keepForReaders()`); the engine's count of blocks, which lets the message thread free what was replaced,
  moves on only when no worker reads, and only the message thread (`prepare()`, a plan given while the device is idle,
  the plans dropped) waits for the readers. A block reads what a worker has made of a track with no claim at all, when
  it is made past the block's end under the same prediction and nothing live is played into the track there. Otherwise
  one thread at a time plays a track's devices, by a claim on its ring: a worker takes it only if nobody holds it, plays
  in pieces no longer than the device's longest block, and plays no further piece once the block wants the track
  (`AheadSound::claimForBlock()`), once the track is to start again, or once a job is given or the workers are woken for
  a block. So the block spins (finding 24's pause, never a yield) for one piece of one track's devices at most, no
  longer than that track's own block would take; a plug-in in a helper that hangs holds it no longer than its deadline
  for that piece (`HostedPlugin::getDeadlineNanoseconds()`), as a block played live waits with render-ahead off.
  A track that plays live by itself (the track live MIDI goes to, one notes were played live into or a value set by
  hand on in the last 2 seconds) or no longer may play ahead is played by the block, which says so under the track's
  claim (`StripState::playsHere`, an atomic), then the count of values set by hand it saw (stored with release after
  it); a worker reads that count right after it takes the claim (with acquire), then the track's count (one atomic the
  message thread adds to, once for the track whatever was set), `playsHere` and the track live MIDI goes to, and lets
  go: so no worker still on the plan before plays a track's modulators while the block reads them for its fader
  outside the claim (it was known bug 281). Nothing of it locks or allocates: the block works the 2 seconds out on the
  engine's clock and looks through the live notes held (16 at most), and the message thread counts a change with one
  atomic add.
  The guarded scenario plays two tracks of Phazite's synth ahead and one of audio live, with a note added, the tempo
  changed and the loop moved while it plays.

**30. NeuralAmpModelerCore, which plays the Amp's captures** (source, 2026-12-24, its version 0.7.0; measured 2027-01-01).
- **What it allocates:** a model's memory as it is made, as `Reset()` is called and as it warms up. In a block: ConvNet
  always; the others nothing themselves, but Eigen, which multiplies their matrices, packs each product's sides into
  memory it takes from the stack up to 128 KB and from the heap past that. A network slimmed while it plays swaps a
  shared pointer, whose lock can make a block wait.
- **Action:** a model is made and warmed up off the audio thread and handed over whole (`src/devices/amp/CaptureStage.h`,
  as the Reverb's responses are, finding 27), and it is never reset there: a reset takes another model, kept ready. The
  file's checker (`src/devices/amp/CaptureFile.h`) refuses ConvNet and any network of more than 128 channels or with a
  larger matrix than those need (128 by 256), and plays a slimmable one at its largest size alone; the Amp plays 256
  samples at most at a time. A product's side is then 128 KB at the most, within the stack's share. Both guarded scenarios
  above show it, the second on the library's own example models and on the two kinds the Amp plays that they leave out,
  Linear and Sequential.

## Next

- **CI:** check the AddressSanitizer and ThreadSanitizer runs after every push that touches playback.
- **What else blocks:** a RealtimeSanitizer job (Clang 20 or newer, Linux) would find the sleeps and the system calls that the monitor doesn't see.
- **Re-run:** run this audit whenever a step touches playback, and after every JUCE update. The guards in the test suite catch regressions in the basic paths.
