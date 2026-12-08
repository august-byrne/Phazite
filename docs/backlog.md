# Backlog

Everything that is open in Phazite and is not a bug: quality gaps, design changes, missing features, tests, docs and
structure, one row for each item, by area. Each row is ready to become a GitHub issue: it says what is to be done, where
in the repository it starts, how large it is and when the plan takes it up. Bugs are in [known-bugs.md](known-bugs.md),
and nothing is listed in both.

**The columns.**

- **Where** is the file or folder to start reading in, not all that the item touches.
- **Size** is the plan's: S under a day, M one to three days, L about a week, XL several weeks. A size in brackets is
  that of the plan's step the row is a part of. A dash means the plan gives none.
- **Stage** is the plan's stage that takes the item up; a dash means the plan names none yet.
- **Source** names where the item comes from: an area of the whole-project quality audit with the finding's number there
  (`engine 10`), one of the five older audits, which are kept as history in `archive/` (the DSP, recording, format,
  source control and performance audits), or the plan itself. Several sources on a row mean that several readers found
  the same thing.

**The plan's stages**, in order:

| Stage | Name | What it is |
|---|---|---|
| 1 | Safe | The bugs that lose work, and the rest of the bugs |
| 2 | Caught | The test nets, and the docs put in order |
| 3 | Checked | Checks by hand: [hand-checks.md](hand-checks.md) |
| 4 | Decided | Decisions built: the versions cut down, backups kept by age, automation along a control's travel, mute and solo that silence the output only, files from others untrusted |
| 5 | Wide | Wider notes and strips, warped clips heard at once, controllers recorded and edited, MIDI learn, MP3 export, resampling, the release process. Then a beta anyone can download, with no promise that its projects open later |
| 6 | Deep | Every built-in device and its editor brought to the best plug-ins' standard |
| 7 | Professional | MIDI out, note effects, multi-out, comping, a cue mix, the Multisampler |
| 8 | Release | A signed installer, the guide, crash reports, the promise of compatibility. Then 1.0 |

## Instruments and effects

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| The Reverb's Impulse space measured on a quiet machine: the 4 s stereo benchmark's worst block against its mean (target at most about 3x; beside other programs it measured 2.2x to 6x with one block in a thousand at 1.9x to 3.1x, and 5.9 % to 6.4 % of a core against a target of 10 %) | `tests/Benchmarks.cpp`, `docs/performance.md` | S | — | the Impulse space's piece, 2026-12-07 |
| True-stereo responses for the Reverb's Impulse space (four responses, each side into each side), and recorded spaces as a CC0 pack of their own with presets that name a pack's sound | `src/devices/reverb/ImpulseResponse.cpp`, `src/services/SoundPack.cpp` | L | — | the Impulse space's piece, 2026-12-07 |
| A device's sound file is read on the message thread as a project opens (`SongPlayer::loadSounds()`), and when a dropped file is already in the project's folder (`bringFilesIntoProject` runs the handle's `.prepare` there): for 20 s of stereo at 192 kHz the Reverb holds it 56 ms and the Sampler 660 ms in the profile build (338 ms and 6.5 s in Debug). Read both devices' sounds in a background job, as an instrument's recordings are | `src/model/playback/SongPlayer.cpp`, `src/model/devices/DeviceHandle.cpp` | M | — | the Impulse space's review, 2026-12-07 |
| Modulation and expression in the instruments: a second LFO and tempo sync in the FM synth and the Sampler (the Synth has two LFOs that follow the tempo), and aftertouch and MPE in all three | `src/devices/synth/Synth.cpp` | (XL) | 6 | devices-instruments 4 |
| The Synth's warps past its Quality (S6.7: 2x and 4x, a swept sync 60 and 74 dB under the note at C5): a longer BLEP at sync's reset and a PolyBLAMP for the pulse width's and the mirror's corners, to reach 80 dB at 4x; voices that fade at the old rate through a change of Quality, where they are cut now | `src/devices/synth/Synth.cpp` | (XL) | 6 | devices-instruments 6 |
| The Filter's Driven character for the FM synth's and the Sampler's filters, which share its code and still play Clean (the Synth has it since S6.7); a ladder or a diode model as a third character; the Synth's Clean drive at 1x aliases 61 dB under a note at C5 (its Quality at 2x takes it to 99) | `src/devices/dsp/MultimodeFilter.cpp` | (L) | 6 | devices-instruments 7 |
| A wavetable made from a sound file in the background, not on the message thread: since tables keep 16 samples a cycle (S6.7), a file of 256 frames takes 2.7 times as long to make as it did (it was 84 ms in a release build) and 54 MB | `src/model/devices/Wavetables.cpp` | M | 6 | S6.7's part A |
| Tremolo and auto-pan as track presets with a modulator on volume or pan: the last of the stock effects with no counterpart that the audit of 2026-11-17 placed ([decisions.md](design/decisions.md)) and that isn't made. A pitch shifter waits for [open question 57](open-questions.md); a convolution reverb is after 1.0 ([roadmap](roadmap.md#after-10)) | `resources/presets/` | S | 6 | devices-effects 2, product-gaps 5 |
| Time's Note readout shows the stop's cut: when Tape Stop's Note in time with the song is longer than its 8 s take lets it read (4 bars under 96 bpm at Curve +100 %), the stop is cut, but the control still shows 4 bars: the editor would need the song's tempo to show the length it plays | `src/ui/devices/TimeEditor.cpp` | S | — | the round of 2026-12-07 |
| Time's pitched Stutter costs 2.2 to 3.7 times the Delay (the sinc's kernel is widened against aliasing above speed 1): try a polyphase table, or a shorter kernel where the voice reads at the sound's own speed | `src/devices/time/Time.cpp` | S | — | the round of 2026-12-07 |
| A device told how long it rested: the runner knows how many samples a device slept, the device only guesses it from the song's place jumping forward. `ProcessContext` could carry it (the samples rested before this block), so that Time's wake is exact while the song is stopped and at Mix 0 ([known bug 270](known-bugs.md)), and the Reverb's sways could move on over a sleep | `src/devices/core/Processor.h`, `src/engine/nodes/DeviceRunner.h` | M | — | the round of 2026-12-07 |
| The Tuner's reading over a held note, frame by frame: tests of a vibrato, a tremolo and a sawtooth whose filter sweeps, each read at every refresh of two seconds, to bound how often `PitchDetector`'s check that a frame is one sound (`isOneSound`) refuses a steady pitch whose tone colour changes quickly | `tests/TunerTests.cpp`, `src/devices/tuner/PitchDetector.cpp` | S | — | the round of 2026-12-07 |
| The site's pictures of the devices painted with the Tuner and Time (`--test-suite=site-pictures`), and the guide's page of the devices' editors | the `phazite-site` repository | S | — | the round of 2026-12-07 |
| Compressor: stereo link options (unlinked, mid and side), an automatic release, a knee as a number | `src/devices/dynamics/Compressor.cpp` | M | 6 | devices-effects 4; the rest of that row was built in S6.3 |
| Reverb, after its Hall (S6.5): the Damping's top setting as off (the Hall's 2 kHz octave decays 6 to 10 % short at 20 s and the smallest Size); the Room's and the Plate's sways moved on over a sleep, by a closed form on a gap, so that live plays as a render after one; the Room's losses and dampings gliding when the Decay moves; a test of the Diffusion modulated fast under a 20 s tail; the ringing measure averaged over several takes | `src/devices/reverb/Reverb.cpp` | M | 6 | devices-effects 5; S6.5's review |
| EQ: more than eight bands, a sidechain and attack and release controls for its dynamic bands; for its linear phase (S6.4), a choice of kernel lengths (one length now: below 100 Hz a narrow bell or a steep cut is up to 5 dB off its curve), and Phase under automation (it plays as the one set by hand) | `src/devices/eq/Equalizer.cpp` | L | 6 | devices-effects 7; mid/side and dynamic bands were built in S6.4 |
| The Delay's Tape loop: its curve anti-aliased (it is as it was before S6.6). Reverse, diffusion, a width and a bucket-brigade character are after 1.0 ([roadmap](roadmap.md#after-10)) | `src/devices/delay/Delay.cpp` | S | 6 | devices-effects 8; the rest of that row was built in S6.6 |
| What stage 6 made dearer, to look at with a profiler: a Synth voice (0.19 to 0.27 % of a core; with full unison 4.0 to 6.4: lines worked out for every sample where nothing moves, tables of 16 samples a cycle), the Saturator at its defaults (0.74 to 1.17), the Compressor (0.35 to 0.45), the Delay (0.14 to 0.24) | `src/devices/synth/Synth.cpp` | M | 7 | benchmarks of 2026-11-19 ([performance.md](performance.md)) |
| Work the Multiband does for every sample that it could do less often: a mono Multiband runs both channels' filters, delays and detectors, the right a copy of the left; its detector's level is turned into a gain at every sample, though the level often stands still (the Compressor remembers the last level and works the gain out again only when it moves); and its meters call a library function for each band and sample (`std::max` of a list of three, where two plain ones would do). Each measured before and after, renders to the bit | `src/devices/dynamics/Multiband.cpp` | M | 7 | the backlog's sweep, 2026-12-03 |
| What each device's verdict names as short of the plug-ins producers own (S6.1): the table at the end of [design/devices.md](design/devices.md) has each device's standing and largest gap, its page's Verdict the rest. Short of the bar: the FM synth (four operators, eight fixed algorithms, stepping modulation), the Sampler (one zone; until the multisamples of 4.10), the Limiter (one release, one style, a fixed look-ahead), the Vocoder (its own carrier plays no chords) | `src/devices/` | L each | 7 | S6.1 |
| Stretch modes: a formant switch, re-pitch, and a mode that slices drums at their hits | `src/devices/stretch/Stretch.cpp` | (L) | 5 | devices-effects 6, recording audit |
| Multiband: its attack, release and curve worked out once a block for each band, not for every sample | `src/devices/dynamics/Multiband.cpp` | S | 6 | devices-effects 13, performance audit |
| Compressor and Multiband: the curve's table of 529 gains made at most once a block while a point of the curve moves (a lane, a modulator or a glide on it makes it again every 32 samples, each entry with two `expm1` calls: 1.5 to 6 % of a core for each moving curve, worked out, not measured) | `src/devices/dynamics/DynamicsCurve.cpp` | S | 6 | threading audit, 2026-11-20 |
| Drum sampler: only the parameters that move walked at each stretch of 32 samples (all 3,329 are, several times, whenever one of them is automated, modulated or gliding: about 1 % of a core, worked out), as the runner already does for a device asleep | `src/engine/nodes/DeviceRunner.cpp` | M | 6 | threading audit, 2026-11-20 |
| The devices' glides made alike where they differ for no reason, with new golden renders, now that they share one header (`core/Glide.h`): most never land on their target, Stereo and Age land within 1e-6, a tape's depth within 1e-5, the Filter's drive within a share of its target; some rest at nothing below a floor of their own (1e-4 to 1e-9); Stereo's are in doubles; some skip the step when exactly on target; the Saturator's four values each land at a distance of their own | `src/devices/core/Glide.h` | M | 6 | layer audit, 2026-12-01 |
| A fourth rule for `core/Glide.h`, the steady ramp: the clamped straight steps (a switch's share, a blend, a key's share, Age's swing, the Compressor's late curve) are still written out, and their first block's jump by hand; the Delay's time and the EQ's frequency and Q, which glide on a scale of their own, too | `src/devices/core/Glide.h` | M | 6 | layer audit, 2026-12-01 |
| A device's glides in one list that both its first aim and its `reset()` walk: Age, the Compressor, the Saturator, Stereo and the Multiband name them twice by hand, and a glide added to one list alone would glide from a stale value after a reset | `src/devices/core/Glide.h` | S | 6 | layer audit, 2026-12-01 |
| Age rests while the song plays when it has nothing to play: it says "never" for every playing block, as it did, though its noise may be off or silent; now that a device says after each block whether it may rest, it can say so by what it would play | `src/devices/age/Age.cpp` | S | 6 | layer audit, 2026-12-01 |
| FM synth: `std::floor` without a call to the C library's `floorf` (Windows on x64 builds for SSE2, which has no instruction that rounds): 9 to 13 % of the FM synth's time, two calls an operator a sample at twice the rate, one in `runOperators()` and one in `dsp::sineOfPhase()`. The second changes nothing for the phases its callers give today (the review found them from -0.25 to 1.25, the Reverb's plate up to 1.25): from 0 to 1.25 dropping it gives the same to the bit (`phase - 1` is exact there); just under 0 the floor's `phase + 1` rounds, so check the callers that can give a phase below 0 before dropping it, and state the range in `sineOfPhase()`'s comment; or a floor of Phazite's own, exact and inline. The renders stay the same to the bit | `src/devices/fm/FmSynth.cpp` | S | 6 | layer audit, 2026-12-01 |
| The Synth's control step, a third of its plain patch's time (`setControlStep()` 33.8 % inside for 16 notes at its defaults): every 16 samples, for each voice, the filter's coefficients from the modulated cutoff through `tan`, `pow` and `exp` from the C library (`dsp::makeMultimode()` 10.3 %); fewer of them (only where the cutoff moved, cheaper approximations within what the ear can tell), with the golden renders kept or made again on purpose | `src/devices/synth/Synth.cpp` | M | 6 | layer audit, 2026-12-01 |
| The Sampler's loop crossfade: a `cos` and a `sin` from the C library for every sample of every voice in the fade (2 % of the Sampler's time with the loop crossfaded over half its length, the most), where a table or a polynomial would do | `src/devices/sampler/Sampler.cpp` | S | 6 | layer audit, 2026-12-01 |
| The Trap kit's and the Percussion kit's shakers are one sound, and their tambourines too (`makeShaker()`, `makeTambourine()`): a sound of its own for each kit's, or one fewer | `src/devices/drums/FactoryDrums.cpp` | S | 6 | the backlog's sweep, 2026-12-03 |
| The FM synth's Phase says what it does from its description: it has no help there, and [its page](design/devices/fm.md) has the words | `src/devices/fm/FmSynth.cpp` | S | 6 | the backlog's sweep, 2026-12-02 |
| A sampler's sound made ready (its hits found, its octaves made) in the background, not on the message thread | `src/model/devices/SamplerSound.cpp` | M | — | performance audit |
| MP3 files: a test of where a click lands, then the encoder's delay and padding trimmed by the LAME tag | `src/model/engine/AudioFiles.cpp` | S | 5 | DSP audit |

## Playback engine

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| A muted track's send knobs look the same whether the send still goes on (before the fader) or is silent with the track (after it): show which sends still sound | `src/ui/mixer/ChannelStrip.cpp` | S | 6 | known bug 78's fix |
| Files at another rate rendered to the engine's rate in the background, as stretched clips are. Today a clip of a 44.1 kHz file in a 48 kHz project is resampled as it plays (0.24 % of a core and about 276 KB of state for each stereo clip), and its resampler must take 832 samples of the file (18.9 ms) before it gives anything out, so a jump among such clips is held up to 20 ms of silence while they are made ready. Cost: disk space, and a render each time the project's rate changes | `src/engine/audio/AudioRegion.cpp` | L | 7 | known bug 85's fix |
| A sequence keeps its controllers' part when only notes change: each track's sequence is rebuilt whole at every compile, controllers included, so a note edit on a track that holds a five-minute pressure take at the bound (3 million values) takes 353 ms and makes an 80 MB sequence again (one minute of ten keys at 200 values a second: 23.7 ms). Split the controllers' events and index into a shared read-only part that `compileNotes()` reuses while no clip of the track changed a controller | `src/engine/nodes/NoteSequence.h` | M | 7 | known bug 173's fix |
| Stretched, pitched and reversed clips heard at once, stretched as they play, instead of silent until their render is done | `src/model/arrangement/ClipRenders.cpp` | L | 5 | model-arrangement 4, product-gaps 3 |
| Time-signature changes along the song, as a command and in the window (roadmap step S7.8): the model and the engine take them already (`setTimeSignatureChanges()`), and only an imported DAWproject brings them, each on a bar's start and at most 1,000; with the step, the same rule where a project file is read (the loader takes any number at any beat today), and the bars' finds by halving (`Bars::findRunAtBeat()` and `findRunOfBar()` go change by change, for each bar the grid and the ruler draw) | `src/model/transport/Tempo.cpp` | M | 7 | model-playback 12, product-gaps 14 |
| A DAWproject's tempo ramp timed in seconds is placed as if the ramp were straight in time, while the map it makes ramps straight in beats: a tempo point and a time signature at the same second land on different beats (120 to 60 BPM over 10 s: beat 15 and about 14.6) | `src/model/project/DawProject.cpp` | S | — | the owner's answers, 2026-12-04 |
| A DAWproject imported back as a branch keeps the version's tempo, time signatures and markers without a word (but where the version's song is empty): the import's notice says so, or takes them in | `src/model/project/DawProject.cpp` | S | — | the owner's answers, 2026-12-04 |
| Wider strips: mono tracks, more than one output pair, a cue mix | `src/engine/nodes/Strip.cpp` | XL | 7 | plan, product-gaps 10 |
| Scale: the benchmarks on a laptop, a scheduler that doesn't spin on what it waits for (the plan lists each folder's tracks and then its bus, depth first, and threads take strips in that order, so one that takes a bus spins for its tracks while the next folder's tracks wait untaken: with the plan ordered by depth, the strips that take nothing in first, fewer wait, the sound the same to the bit), strips played in smaller blocks than the device's, read-ahead before a jump. The 100-track benchmark is built and measured ([performance.md](performance.md)): one thread can't play 100 busy tracks, four can at 128 samples with little room | `src/engine/core/Workers.cpp` | XL | 7 | engine 11, performance audit |
| Parameter smoothing that lasts longer than one block, and channel meters that keep less than 64 blocks | `src/engine/nodes/DeviceRunner.cpp` | S | — | engine 14 |
| A render's start waits on the message thread, up to five seconds, for a block that stalls (the audio device's callback not returning) before it says that playback is busy: the lend moved into the render's first turn, off the message thread | `src/model/playback/OfflineRender.cpp` | M | — | the backlog's sweep, 2026-12-02 |
| The browser's sound view makes its waveform's reader inside JUCE (`thumbnail.setSource()`), outside the one function that makes every other reader (`makeAudioReader()`), so a file it refuses is still drawn: hand the thumbnail a reader made there | `src/ui/browser/SoundView.cpp` | S | — | the backlog's sweep, 2026-12-02 |
| The library's kept index, as it is read: each file copies its folder's path and searched text (up to 32 KiB each), so a well-formed file of a few megabytes that someone made, with one long folder and the most files, builds tens of gigabytes; the total of folder text the files take bounded, or the folder's text shared. And the index's cut-off at 200,000 sounds has no test (a way for a test to set the walk's limit would allow a cheap one) | `src/services/Library.cpp` | S | — | the owner's answers, 2026-12-04 |
| A change of the library's index copies the whole index: each folder whose listing differs, and each file Phazite writes (a preset saved), copies every item and sorts again, and the kept index is written whole after it (about 0.8 s and twice 160 MB for a moment at 200,000 sounds, off the message thread): a patch that touches the folder alone | `src/services/Library.cpp` | M | — | the owner's answers, 2026-12-04 |
| A strip's modulators follow the song as late as the sound comes into each device they move: a device after latency gets the place of its sound and its automation there (since 2026-11-18), but a modulator's values are worked out once for its strip, at the strip's own place | `src/engine/core/EngineStrips.cpp` | M | — | S6.7's review, 2026-11-18 |
| The click: a level to set. Audio files of more than two channels played whole are after 1.0 ([roadmap](roadmap.md#after-10)) | `src/engine/transport/Click.cpp` | S | 5 | engine 15 |
| The click's output chosen, among the output pairs that come with the cue mix (roadmap step S7.1) | `src/engine/transport/Click.cpp` | (XL) | 7 | engine 15 |
| A key to its sound measured with a wired output (the target is under 15 ms), and the whole start timed, by hand | `docs/hand-checks.md` | — | 3 | performance audit |
| A delay line's reset that clears only what the line took in since its last reset, counted for each block by its device (no cost for each sample; a count inside the line was measured and taken back: [performance.md](performance.md)), if Play is ever heard to drop out with dozens of Delays and Reverbs at 64 samples: their resets take 0.35 and 0.6 % of a block of 128 each, at Play and at every jump while the playhead is dragged | `src/devices/dsp/DelayLine.h` | M | — | threading audit, 2026-11-20 |

## Plug-in hosting

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| Renders name the plug-ins they rendered without: an export, a freeze, a bounce or a DAWproject export plays a plug-in that is missing on this computer, kept off after a crash, or crashed while loading as if it weren't there, and says nothing (it names only plug-ins still loading); the report should name them, for the open song and for an old version's own instances alike | `src/model/playback/OfflineRender.cpp` | S | 5 | known bug 166's review |
| The helper's platform code for macOS, and its Linux code tried by a person: the watch of the parent that ends a helper with Phazite, and shared memory unlinked once opened, are built and run only by the tests | `src/host/core/Platform.cpp` | S | 8 | plugin-hosting 15 |
| About twenty VST3s tried by hand | `docs/hand-checks.md` | M | 3 | product-gaps 7 |
| SysEx to plug-ins, and MIDI out of them (channels, the bend, controllers, pressure and program changes reach them) | `src/model/plugins/SandboxedProcessor.cpp` | L | 7 | plugin-hosting 7, product-gaps 2 |
| A track's own MIDI channel: every note and controller of the track sent on it, or each on its own as now, and the channels a keyboard's notes are taken from (roadmap steps S7.3 and S7.6). Today a channel is kept as it was played or written, so a plug-in that listens to one channel is silent for a keyboard on another | `src/model/playback/SongPlayer.cpp` | M | 7 | roadmap step S5.2 |
| Notes drawn on a channel chosen beforehand, and notes shown or coloured by their channel: today a new note is on channel 1 and the inspector's Channel field sets it | `src/ui/pianoroll/PianoRollNoteTools.cpp` | S | 7 | roadmap step S5.2 |
| Multi-out plug-ins, and plug-ins that aren't stereo | `src/host/core/Instance.cpp` | L | 7 | plugin-hosting 7, product-gaps 4 |
| The round trip of a plug-in's block: a short spin before the sleep on both sides (each block is two wake-ups across processes now, 10 to 100 microseconds each from an idle core, one after another for effects in series); an automated plug-in called once a block with its changes at their samples, or no finer than every 128 samples (the helper calls it once for each run between changes, so about 16 times in a block of 512) | `src/host/core/Instance.cpp` | M | 7 | threading audit, 2026-11-20 |
| To check on Windows: a helper's editor window parented into Phazite's attaches the two threads' input queues, so that keys and the mouse in Phazite could stall while the helper's message thread is busy (a plug-in's own window stuck, a long state); if so, detach them after parenting | `src/host/core/Editor.cpp` | S | — | threading audit, 2026-11-20 (suspected, not tried) |
| A program the song plays in a live block is set at the helper's next tick, which can come late while the helper's message thread is busy, so a program picked by hand in that gap can be set back to the song's (a render's block waits for its program) | `src/host/core/Instance.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| What the engine forgets of the programs it sent is counted on a plug-in's node, which is made anew when the plug-in's latency changes: a forget that lands on the old node just before the plan is swapped is lost, and one forget sends the whole strip's programs again: a mark for each strip | `src/engine/core/EngineStrips.cpp` | S | — | the backlog's sweep, 2026-12-03 |

## Song model

### Saving, undo and files

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| A sampler's instrument and the project's folder, what is left: an untitled project moved to its first place (`Project::moveTo()`) loses an instrument kept in its folder outside the copied folders; old versions inside a Save As copy keep an instrument's name relative to the old folder; and Recover Unused Audio doesn't shield an instrument's tree as Clean Up does | `src/model/project/Project.cpp`, `src/model/project/UnusedAudio.cpp` | M | — | 4.10's instrument loading, 2026-12-07 |
| Renders that play a sampler's instrument without a word when it has not loaded or has failed: Freeze and the DAWproject export don't show a render's notices (`ExportReport::notices`), and a freeze and the session's render of a song no session plays (`PlaybackSession.cpp`) don't load the instruments themselves (`OwnInstrumentLoads`) | `src/model/mixer/Freeze.cpp`, `src/model/playback/PlaybackSession.cpp`, `src/model/project/DawProject.cpp` | M | — | 4.10's instrument loading, 2026-12-07 |
| The song's values on a memory policy of Phazite's own: with immer's plain heap policy named exactly (`heap_policy<cpp_heap>`), immer keeps a list node's sizes inside the node, one allocation where there are two now and were with the free list (`get_prefer_fewer_bigger_objects`, `external/immer/immer/memory_policy.hpp`); to be measured on an edit of a whole clip's notes, which costs a tenth more since the free list went ([performance.md](performance.md)) | `src/model/base/internal/Immer.h` | S | — | known bug 252's review, 2026-12-01 |
| The formats named and versioned when compatibility starts: a file that names the store's format, its version and its hash, room for a pack's entries to grow, a format name and version on the project file | `src/model/versions/PieceStore.cpp` | (L) | 8 | format audit, product-gaps 12 |
| A file in the project's own folder whose first folder's name starts with a tilde is written by that path and not read back (a text that starts with a tilde is read as a path from the home folder): no folder Phazite makes is named so | `src/model/base/WholeFile.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| Plug-in states of hundreds of megabytes kept beside the project's text: a state is written into the text in base 64 (a third larger), and the reader takes a text of at most 2 GB (`src/model/base/internal/XmlReader.h`, `largestText`), so a project with a few such states can't open; and every save writes them again. Measure the largest states of the plug-ins users name, then keep a state past a size in a file of its own beside the project, named by its hash, as the versions keep a piece | `src/model/project/Project.cpp` | M | — | file-from-values review, 2026-11-28 |
| The undo history's memory measured in a large song, as it keeps its 1000 steps whatever their size | `src/ui/shell/SettingsPanel.cpp` | S | — | plan |
| A save by hand waits on the message thread for its backup, which the writer's thread makes (a held file is tried again for about a second), then writes the project's file there, and waits first for a background write under way: the write of a save by hand on the writer's thread too, the window held as a first save holds it (an automatic save's backup and write are off the message thread) | `src/model/project/Project.cpp` | S | — | threading audit, 2026-11-20 |
| A render's start (`findMissingClipRenders()`) and `getAudioClip()` still ask the disk on the message thread, for a render's file and for a source's size and time at each call: what is there taken from the clip renders' own list, and an identity that is known | `src/model/arrangement/ClipRenders.cpp` | S | — | the backlog's sweep, 2026-12-02 |
| As a project closes, the clip renders' list waits on the message thread for a look at its cache folder and for its render jobs, and `purgeClipRenders()` lists and deletes files there: ended on a thread of their own, as helpers are | `src/model/arrangement/ClipRenders.cpp` | S | — | the backlog's sweep, 2026-12-02 |
| A song with automation curves or MIDI links reads every track twice as it opens: the loader's check reads each once leniently before the song takes its values (446 reads for the benchmark's 222 tracks). One read, if the curves' check ran once the tracks are final and handed them on: a change of `loadSong()`'s order, to be measured first | `src/model/project/SongLoader.cpp` | M | — | the backlog's sweep, 2026-12-02 |

### Recording

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| Takes that survive a crash or a power cut: the file's header kept up to date, and the take found again | `src/model/transport/Take.cpp` | M | 5 | model-playback 8, product-gaps 10 |
| Arming a track never stops and reopens the audio device | `src/model/transport/AudioRecorder.cpp` | M | 5 | model-playback 4 |
| An input meter on the track while it is armed, a clip mark after 0 dBFS, and pre-roll | `src/model/transport/RecordingModel.h` | (M) | 5 | recording audit, product-gaps 10 |
| Several MIDI tracks armed at once, with a MIDI input for each track (roadmap step S7.6) | `src/model/transport/RecordingModel.h` | (L) | 7 | recording audit |
| Take lanes and comping: a lane for each take under its track, a range of a lane played in the main lane with short crossfades (Next Take and Previous Take are built) | `src/model/transport/RecordingModel.h` | L | 7 | recording audit, product-gaps 10 |
| Resampling: an audio track's input can be another track, a bus or the master, recorded as it is heard and placed to the sample (roadmap step S5.17) | `src/model/transport/AudioRecorder.cpp` | M | 5 | comparison with another DAW, 2026-11-17 |
| A key that drops the take being recorded and records it again from where it began, with no clip or file left of the dropped one | `src/model/transport/Take.cpp` | (M) | 5 | comparison with another DAW, 2026-11-17 |

### Arrangement

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| MIDI import of every track of a file, and MIDI export | `src/model/arrangement/Import.cpp` | M | 5 | model-arrangement 2, model-arrangement 11, product-gaps 11 |
| Warp markers written into and read from DAWproject files (roadmap step S5.8) | `src/model/project/DawProject.cpp` | (M) | 5 | recording audit |
| Linked tracks: a folder's switch that makes a move, a trim, a split or a deletion of one track's clip happen to the clips at the same place on its other tracks, as one undo step, for takes recorded on several microphones (roadmap step S7.10) | `src/model/arrangement/Tracks.cpp` | L | 7 | comparison with another DAW, 2026-11-17 |

### Mixer, automation and presets

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| DAWproject import: a channel's destination that names another track's or a bus's channel becomes the track's Out or its folder; until then the import says it was not taken | `src/model/project/DawProject.cpp` | M | — | S7.4, 2026-12-07 |
| The mixer's strips walk the song's order for the returns (`getSendTargets`) and each return's tracks (`getTracksFedBy`) for every strip at every change: read them from the routing worked out once per change (`SongValues`' kept routing) | `src/model/mixer/MixerModel.cpp` | S | — | S7.4, 2026-12-07 |
| The rule for a channel that only carries what a solo keeps is written twice: `SongPlayer::updateAudibility()` works it out again beside `makeSongRouting()`; make the player read the one routing, so that the strips' lights and what plays can't come apart | `src/model/playback/SongPlayer.cpp`, `src/model/base/TracksValue.cpp` | S | — | S7.4's review, 2026-12-07 |
| The travel of the knobs that are not in hertz, looked at one device at a time as stage 6 finishes it: times in milliseconds (attacks, releases, delays, envelopes, glides), the reverb's decay, Q, and the levels in decibels still turn on a power curve around a midpoint, where the best plug-ins' time knobs are logarithmic; a change moves what modulations and macros of them reach | `src/devices/core/DeviceInfo.h` | M | 6 | S4.7's review |
| Devices moved to another track, copied and duplicated, by commands and by dragging in the mixer and the Devices view (a device is removed, and moved within its channel or into a container's chain, already) | `src/model/mixer/MixerModel.h` | M | 5 | model-mixer 2, ui-core-mixer-app 4 |
| The strip: input trim, polarity, mono, width, a choice of pan law, a track delay | `src/model/mixer/MixerModel.h` | M | 5 | plan, ui-core-mixer-app 1 |
| Rename Preset and Delete Preset do their file work on the message thread (a preset's file and its Sounds folder moved, or sent to the Recycle Bin): on a slow or a network drive the window waits meanwhile | `src/model/presets/Presets.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| A preset's Sounds folder holds only what its preset names: a file of the user's own put there is swept with the copies no preset names any more, and a preset copied by hand in the file manager shares its original's Sounds folder, so that deleting one takes the other's sounds | `src/model/presets/Presets.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| Modulators' own settings automated; macros and modulators modulated (macros are automated, 2026-12-07) | `src/model/modulation/Modulation.cpp` | (L) | 7 | model-mixer 12 |
| Tempo-synced modulators play early behind latency: a strip's modulators (an LFO or a step sequencer on the grid, an envelope started with the song) play on the strip's control points at the song's place, so a device behind latency (a linear-phase EQ, a lookahead limiter) hears them that many samples early, where an automated macro is read late for each target (`ModulatorNode::getValuesLate()`). Give a synced modulator's values to each target from its own lateness, or play it once for each latency among its targets; measure the cost first. Done when a synced LFO that moves Test Gain behind Test Latency matches the same LFO with no latency, shifted by the latency, at every condition | `src/engine/core/EngineStrips.cpp` | M | — | S7.4's review, 2026-12-07 |
| An automated macro read late has tests for a device on a strip and a track's pan only: a send's level, a chain's fader and a device inside a chain are right by reading and unguarded; and the Touch test's window (0.3 to 0.7 beats) is wider than the latency it plays behind | `tests/EnginePlaybackTests.cpp` | S | — | S7.4's review, 2026-12-07 |

### Versions

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| Versions numbered otherwise than the song (`idNumbering`, known bug 186's fix), what is left: a merge waiting whose pieces are read again in a session past the mark (`findMergeAgain`, only once its kept copy is dropped) lists clashes that match nothing; a whole song put in the song's place from a version from before takes its count of IDs near the mark, which Undo doesn't put back, so a later session crosses again; and a commit's saved summary against such a version still lists every track as removed and added (`findChanges()`), where the changes list says one line | `src/model/versions/VersionHistory.cpp` | M | — | known bug 186's reviews |
| Free Up Space (roadmap step S4.4): a command that lists what the store holds that nothing on a branch names, each with its size, and removes what is ticked, in a history one computer alone has written; nothing is deleted by itself (the owner, 2026-11-20). The sweep under it is built, and off ([known bug 196](known-bugs.md)) | `src/model/versions/StoreSweep.cpp` | (M) | 4 | model-versions 7 |
| A choice of a merge's clash that is refused tells the user nothing: `VersionsView::showClashMenu()` ignores what `chooseClash()` answers, the refused entries stay enabled, and a click on one does nothing | `src/ui/versions/VersionsView.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| Nothing tells the user of a record of the versions kept aside because it couldn't be read (`working.unread`), and nothing removes it; while it is there the store stays unsure of what it may let go of: Verify History names it and offers to read what it can, or to remove it | `src/model/versions/VersionStore.cpp` | S | 4 | the backlog's sweep, 2026-12-03 |
| `files.xml`, the versions' record of the sound files' hashes, never forgets a path: past 64 MB (about 250,000 paths) it is no longer read, and every save hashes all the audio again | `src/model/versions/VersionStore.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| The comparison of the open song with its version on a thread of its own, so that the badge and the changes list don't wait behind Verify History or a version being written with a bounce | `src/model/versions/ChangesWorker.cpp` | S | 5 | S4.5 |
| The benchmark of an edit's versions work on the 100-track song run in `windows-profile` and entered in performance.md (its debug numbers: 0.35 ms on the message thread, where the whole comparison took 550 ms) | `tests/Benchmarks.cpp` | S | 5 | S4.5 |
| Undo Last Version on a merge's version | `src/model/versions/VersionHistory.cpp` | S | 5 | source control audit |

## UI and UX

### Timeline, playlist, piano roll and audio clip editor

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| Automation points selected across lanes: a selection of points is of one parameter's curve (`getSelectedPoints()`), so the points of two lanes can't be moved, copied or deleted together (a lane's drags scroll the view at its edges already) | `src/model/automation/Automation.cpp` | M | — | ui-timeline-editors 11 |
| The audio clip editor zooms and scrolls | `src/ui/audioclip/AudioClipEditor.cpp` | L | 5 | roadmap step S5.12, ui-timeline-editors 4 |
| The piano roll's lane, after the controller lanes: several lanes shown at once; values selected, copied and moved, and moved with their notes; a ramp or a curve kept as one shape that stays editable; a note's pressure drawn; then note chance and grooves | `src/ui/pianoroll/PianoRollControlLane.cpp` | L | 7 | roadmap step S5.3, product-gaps 9, model-arrangement 11 |
| Snapping to clips' edges and markers as well as the grid; trim and slice on several items at once | `src/ui/timeline/TimelineEditor.cpp` | M | 5 | ui-timeline-editors 10 |
| A wheel notch and a mouse move over the playlist look through every clip of the song (`layOutClips()`, `getClipAt()`: three quarters of a notch's cost in a song of 2,400 clips): the clips in view found by row | `src/ui/playlist/Playlist.cpp` | M | — | performance page, 2026-11-16 |
| Escape during a drag of the time bar's overview or of a track's header does nothing (the drag goes on, and a header's move is made as the button goes up), where every other drag in the editors is taken back: both are drags of the one interface now, which can cancel | `src/ui/timeline/TimelineOverview.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| Drags that edit the song applied once a frame, as scrolls by hand are: a move with Alt, a fine grid, a fade, a tempo ramp's bend, an automation point and a velocity change something at every report of the mouse, and each change makes a plan (1.5 to 5.5 ms each by the benchmarks of 2026-11-16), so a mouse that reports a thousand times a second keeps the message thread full. The latest place kept in the gesture and applied at the display's frame; or the session's plan made at most once a frame while a gesture is under way | `src/ui/playlist/PlaylistDrags.cpp` | M | 5 | threading audit, 2026-11-20 (likely, not measured) |
| A curve that appears or goes, and a drag of a lane's header, refresh only the lanes they change: they still read every track's lanes again and repaint every lane in view (`refreshLanes()`); a change of a curve's points refreshes its own lanes alone already | `src/ui/playlist/PlaylistAutomation.cpp` | M | 5 | threading audit, 2026-11-20 |
| A drum pad's sound read in the background, as other audio is: it is read on the message thread when Swap tries a sound or a pad's sound changes (`loadPadSound()`, as the song's player takes the value) | `src/model/devices/DrumKit.cpp` | S | — | performance page, 2026-11-16 |
| A waveform's picture kept while a long clip crosses the view's edge, and clips not repainted for a knob turned while playing | `src/ui/playlist/ClipWaveform.cpp` | M | — | performance audit |
| The displays ticked at the display's frames rather than the ticker's own timer, and the playback session's stopped while nothing plays (about 1 % of a core at rest); `DrawnNumbers::changed()` given its numbers without a copy at each tick | `src/ui/components/DisplayTicker.h` | M | — | performance audit |
| Frames that JUCE shows a frame late reported to JUCE with the measurements, if they bother anyone | `src/ui/timeline/FrameLog.cpp` | S | — | performance audit |

### Device editors

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| Graphs after S6.9's grammar: keyboard use (Tab to a graph, arrows to move a handle); the Synth's wavetable picture on the grammar; Space on a drum pad (Enter plays it); the handles no test drives yet (the review's list: band ends, bend handles, the Flanger's and the Phaser's dots...) | `src/ui/devices/DeviceGraph.h` | L | 6 | ui-device-editors 9 |
| The top bar's tempo and position fields' wheel as one burst (a plan a notch now); a touch or a pen press ending a wheel's burst before what is pressed takes it | `src/ui/shell/TopBar.cpp` | M | 6 | ui-device-editors 10 |
| Displays left from S6.9's pass: Age's and the Vocoder's don't start afresh when their editor is shown again; the Saturator's two views share one scope, so one's fresh start drops a tick of the other's; Stereo's line under Mono doesn't lean with a Balance; the EQ's curve in Linear at a Mix under 100 % is approximate while a dynamic band moves; the quietest value between two ticks isn't kept (the meters give the loudest) | `src/ui/devices/LevelHistoryView.cpp` | M | 6 | ui-device-editors 7 |
| The EQ's editor on the shared frame; no private timers, pixel sizes or alphas in single editors | `src/ui/devices/EqEditor.h` | M | 6 | ui-device-editors 15 |
| The editors against their rules ([design/devices.md](design/devices.md), "Where an editor puts things"), what S6.9 left: choices of two or three as buttons (`ParameterControls` makes every choice a list); the output as the last control of the last part on the Synth, the FM synth, the Sampler, the Saturator and the Compressor's Compress page; Age's Band switch out of its picture; the Compressor's picture first on Compress and Duck; a ring for Phazite's modulators drawn dashed too; a check that no editor shows a More tab in the default dock | `docs/design/devices.md` | M | 6 | comparison with another DAW, 2026-11-17 |
| The editor of a device without one of its own builds every control at once (1.3 s in a debug build for the drum sampler's 3,329 parameters, measured); only the tests' devices reach it now. If a device ever ships without an editor, build each page as it first shows | `src/ui/devices/DeviceEditors.cpp` | S | — | layer audit, 2026-12-01 |
| A device's parameter as a type doesn't know its device: another device's enum of parameters still builds where one is wanted (`findControl (Synth::cutoff)` in the EQ's editor), and `ui::getParameterOf()` asserts only on a place beyond the device's count; stopping it needs editors typed by their device | `src/devices/core/DeviceParameter.h` | M | — | the backlog's sweep, 2026-12-03 |
| `getParameterText()` names a choice for any value it is given, not only a held one (a value between two automation points, a typed one), with `roundToInt`, where every other reader of a choice uses the devices' one (`devices::choice`): at exactly x.5 the two name different choices (half to even, half away from 0) | `src/model/devices/Parameters.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| The Motion editor's two sweeps have two corners: the flanger's sweep range is drawn with the graphs' range corner (3 px) and the phaser's sweep reach with the marks' (2 px), one kind of thing; and the colour menu's swatch has a 3 px corner written as a number (`setCornerSize()`, which the architecture check's pattern doesn't see) | `src/ui/devices/MotionEditor.cpp`, `src/ui/input/CommandUI.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| A breakpoint modulator's handles jump when Shift goes down or up during a drag (`ModulatorEditor::Breakpoints::mouseDrag()` scales the whole distance from the press by the fine factor): its steps taken as `ui::FineDrag` takes them | `src/ui/devices/ModulatorEditor.cpp` | S | — | the backlog's sweep, 2026-12-03 |

### Mixer and controls

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| No change by a wheel that only scrolls past a knob or a fader: only a number field asks for the focus first (a burst of the wheel is one undo step already) | `src/ui/components/Controls.cpp` | (S) | 5 | ui-core-mixer-app 2 |
| Typed values take a decimal comma, and a bare number's unit shows | `src/ui/components/ValueText.cpp` | (S) | 5 | ui-core-mixer-app 9 |
| Several strips at once: linked faders, strips selected together and reordered; strip widths, a taller fader, RMS meters and a clip light that holds | `src/ui/mixer/ChannelStrip.cpp` | L | 5 | ui-core-mixer-app 1 |
| Right-click menus, and the rows' actions in the browser and the Versions view, reached from the keyboard | `src/ui/components/Controls.cpp` | M | 5 | ui-core-mixer-app 7, ui-shell-browser 12 |
| Numbers written one way everywhere, and checked by a test: a true minus sign, a thin space before the unit, an en dash in a range, and a fixed count of decimals for each unit | `src/ui/components/ValueText.cpp` | S | 5 | comparison with another DAW, 2026-11-17 |
| Right-click menus in one grammar: a first row that names the object, groups in a fixed order with the clipboard's commands always in the same order, and what deletes last | `src/ui/components/Controls.cpp` | M | 5 | comparison with another DAW, 2026-11-17 |
| A switch among the Devices view's key controls (a plug-in's, as Phazite's own switches) shows no modulation ring and takes no modulator dropped on it, where a knob does | `src/ui/mixer/DevicesView.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| A kept send control's undo step is named after its return's old name once the return is renamed ("Send to" and the old name): the name asked as each step is made | `src/ui/mixer/StripParts.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| The mixer strip's Pre/Post switch has no title (a screen reader says only its text) | `src/ui/mixer/StripParts.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| The picture of a thing dragged and dropped glides back or fades for 120 ms as the drag ends (JUCE's `DragAndDropContainer`), also where the system asks for less motion: JUCE has no switch for it | `src/ui/theme/Popups.cpp` | S | — | the backlog's sweep, 2026-12-03 |

### Shell

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| The top bar's readouts (position, tempo, time signature, grid) as plain large numbers with a small unit and no box of their own, and the transport's buttons in one well: it is the most boxed part of the window | `src/ui/shell/TopBar.cpp` | M | 5 | comparison with another DAW, 2026-11-17 |
| What is switched on or picked drawn apart from what is playing or recording: a soft tint of the accent for the first (Snap, the tool, Ghost Notes), the solid accent for the second alone, so that the eye finds what runs | `src/ui/theme/DesignTokens.h` | M | 5 | comparison with another DAW, 2026-11-17 |
| Secondary windows that don't block the main one: the plug-in scan, Chord Progressions and the rest (Settings is a card over the window, by the owner's decision) | `src/app/MainWindow.cpp` | M | 5 | ui-shell-browser 2, ui-core-mixer-app 6 |
| Plug-in instances that opening a version removes kept alive until Back to Now, so that the way back is instant with heavy plug-ins | `src/model/plugins/` | M | — | owner's round 2026-11-19 |
| The Devices view's Presets menu reads the presets' folders from the disk on the message thread as it opens: built from what the library knows, and made fresh in the background, as the plug-in window's menu is | `src/ui/browser/Browser.cpp` | S | — | the backlog's sweep, 2026-12-03 |
| The text the user reads in a strings table, with one term and one spelling for each thing (architecture phase A4; the design tokens' files and the gallery are built) | `src/ui/` | L | 8 | ui-shell-browser 11, docs 5 |
| A session with Narrator, and what it finds fixed | `docs/hand-checks.md` | M | 3 | plan |
| Clips, notes, automation points and graphs' handles in a form a screen reader finds | `src/ui/playlist/ClipComponent.cpp` | L | 7 | tests-ui 5 |

## App and services

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| The catalogue's leftovers: Stochas returns once notes come out of plug-ins (it is a sequencer that plays other instruments: nothing it can do in Phazite before that); Linux archives in `.tar.xz` and `.tgz` (several makers ship only those: the unpacker reads zips); releases on hosts other than GitHub (the reader's one list of hosts); Remove for an install that has an update waiting (its one button says Update); the online suite following a relative redirect; and a cloud placeholder left in `Plug-ins (work)` that JUCE's `deleteRecursively()` takes for a link stays until a later job (W70) | `src/services/CatalogueInstalls.cpp`, `resources/catalogue/catalogue.json` | M | — | the catalogue's piece and its review, 2026-12-07 |
| Updates and the installer signed: the update file's signature checked with a key built into Phazite, the installer's with Windows, and the file held from its check to its start | `src/services/Updates.cpp` | M | 8 | model-project-services 7, tests-model 14, product-gaps 15 |
| The browser's small leftovers of folders read in the background: a key held while a folder's rows are read moves one row (queue a count of moves, dropped after the moment); the scroll after a Swap ends is set before a folder still being read has its rows (scroll again as they come, unless the user scrolled); the details of a selected sound stay as the index's first publish had them until the row is looked at again (refresh them when the second lands); a subfolder deleted outside shows "No sounds here" until its parent is read again (remove its row and read the parent); and the name field of a new collection isn't placed again when rows come in above it | `src/ui/browser/Browser.cpp` | S | 6 | the known-bugs round's reviews |

## Tests

Stage 2 built the audit's test nets on Windows ([tests/README.md](../tests/README.md), "The nets"); the rows here are
what is left of them, and what came up while they were built.

| Item | Where | Size | Stage | Status | Source |
|---|---|---|---|---|---|
| `FuzzTests.cpp` takes 261 s alone in Debug and timed out once at ctest's 600 s beside three other builds' tests: split the file by reader, or give the readers fewer rounds in ctest and the many to the nightly run, so that it ends well inside the limit on a loaded machine | `tests/FuzzTests.cpp`, `CMakeLists.txt` | S | — | 4.10's instrument loading, 2026-12-07 |
| The real-time audit's count of guarded scenarios in [realtime-audit.md](realtime-audit.md) recounted against the suite (several pieces of 2026-12-07 added scenarios) | `docs/realtime-audit.md`, `tests/RealtimeAuditTests.cpp` | S | — | 4.10's instrument loading, 2026-12-07 |
| The benchmark gates' bounds for GCC's optimised builds, so that they can run on Linux too: today they hold for MSVC's alone | `tests/BenchmarkGates.cpp` | S | — | Open | plan |
| Waits for a fixed time left in tests, made to wait for a condition or named as checks that nothing happens meanwhile: `PlaylistTests.cpp` near 2508 (a second of the audio clip editor's looks), `ControlsTests.cpp` near 945 and 963, `BrowserTests.cpp` near 135, `EditorDragTests.cpp` near 2275 | `tests/PlaylistTests.cpp` | S | — | Open | the backlog's sweep, 2026-12-03 |
| A gate on instructions counted, for every push: each device and a few mixes rendered offline under Valgrind's Callgrind, for the commit `main` is at and for the push's, failing above a small rise (1 %, say). It gives the same count on every machine, where the benchmark gates measure time and run nightly | `tests/BenchmarkGates.cpp` | M | 7 | Open | comparison with another DAW, 2026-11-17 |
| What the audio thread calls marked `[[clang::nonblocking]]` and checked as it compiles by Clang's `-Wfunction-effects` in the `linux-clang` build, beside the real-time audit's counts as it runs. Needs Clang 20 or newer; CI's is 18 | `src/engine/core/Engine.h` | M | — | Open | comparison with another DAW, 2026-11-17 |

## Docs

Stage 2 put the docs in order: pages that say what is, with the history in `archive/`. What is left is the guide's.

| Item | Where | Size | Stage | Status | Source |
|---|---|---|---|---|---|
| The guide: a page for each device, once stage 6 has finished it; the views have their pages | `docs/guide/` | L | 8 | Open | product-gaps 15 |
| The guide's pictures listed in one file (a name, the screen, the part to cut out, both themes) and painted from it by the site-pictures test, with a check that every picture a page names exists; each device's page on one template, opened from the device's menu | `tests/SitePictures.cpp` | M | 8 | Open | comparison with another DAW, 2026-11-17 |
| A map from each feature to its guide page, with the version the page was checked against, and a check that fails when a feature has no page: today nothing but the rule keeps a page from going stale | `docs/guide/` | M | 8 | Open | comparison with another DAW, 2026-11-17 |
| The version and its date at the top of the website's home page, and a download for each system once there is more than Windows' (the `phazite-site` repository, once 4.5 makes releases; its Download page has the button, the version, the file's size and the SHA-256) | `docs/README.md` | S | 5 | Open | comparison with another DAW, 2026-11-17 |

## Product gaps

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| The checks by hand: recording through an ASIO® interface, a MIDI keyboard, a DAWproject opened in another DAW | `docs/hand-checks.md` | — | 3 | product-gaps 7, docs 2 |
| MIDI learn, what is left: a link that picks the control up where it is rather than jumping, a range for a link, relative encoders, 14-bit controllers and NRPN, pads and notes as switches, links kept for every project, Escape to cancel learning, and Delete on a row of the Project view's MIDI Links | `src/model/midi/MidiLinks.cpp` | M | 7 | roadmap step S5.4 |
| Export of a range or the loop, and templates to start a project from | `src/model/project/Export.h` | M | 5 | product-gaps 11 |
| MP3 export, beside WAV and FLAC (roadmap step S5.16): an encoder under a compatible licence chosen (LAME is LGPL), added to the notices and [third-party.md](third-party.md), a bit rate to choose, and the song's start kept where it is | `src/model/project/Export.h` | M | 5 | the owner, 2026-11-17; product-gaps 11 |
| Presets heard in the browser before they go into the song: an instrument's preset plays a short phrase that fits its kind, an effect's plays on a loop, both rendered beside the song and never through it (roadmap step S5.18) | `src/ui/browser/Browser.cpp` | M | 5 | comparison with another DAW, 2026-11-17 |
| Note effects that play as notes come in (an arpeggiator, chords, a scale), and MIDI from plug-ins | `src/devices/core/DeviceInfo.h` | L | 7 | product-gaps 2 |
| MIDI output, clock out, and a MIDI input for each track, which can be another track's notes, so that two instruments play one part | `src/model/engine/AudioIO.cpp` | L | 7 | product-gaps 1; comparison with another DAW, 2026-11-17 |
| The Multisampler as a plain SFZ player with one piano; with it, sampled acoustic instruments | `src/devices/sampler/Sampler.cpp` | XL | 7 | product-gaps 6 |
| Release work: crash reports with symbols, Linux tried, compatibility of projects from 1.0 on | `packaging/windows/Phazite.iss` | L | 8 | product-gaps 15, product-gaps 12 |

ASIO is a registered trademark of Steinberg Media Technologies GmbH.

## Structure and build

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| The eight analyzer checks turned off in `.clang-tidy`, and Clang's own warnings, triaged and then made errors; after them macOS and a measure of coverage (`windows-asan` runs every night in CI) | `.clang-tidy` | M | — | build-ci-tools 3, tests-infrastructure 13 |
| Each layer a library of its own, so that the build proves the layers and the architecture check doesn't only count them | `CMakeLists.txt` | L | 5 | build-ci-tools 7 |
| The size of files counted by the architecture check, as phase A2's limit of 1,000 lines isn't | `tools/check-architecture.sh` | S | 5 | docs 10 |
| The solo rule in one place, where the track list and the song player each have it; with it the previews' sync and the song player's size | `src/model/playback/SongPlayer.cpp` | M | 5 | model-playback 15 |
| Release builds with symbols kept, and a dump left by a user's crash | `CMakeLists.txt` | M | 8 | build-ci-tools 2 |
| Linux for a beta: PipeWire or JACK beside ALSA, HTTPS, install rules | `CMakeLists.txt` | L | 8 | build-ci-tools 5 |
| The installer's silent update tested, and an uninstaller that minds a helper still running | `tools/test-installer.ps1` | S | 8 | build-ci-tools 6 |
| The pins made whole: clang-format by its hash, `format.sh` warning of another version, action and submodule pins refreshed by a bot, a SECURITY.md | `tools/format.sh` | S | — | build-ci-tools 9 |
| The real-time audit's allocation stacks under the sanitizers, where it only counts | `tests/AudioThreadMonitor.cpp` | S | — | plan |

### What the model still holds of JUCE's trees and XML

A project's file and the song's undo history are Phazite's own since 2026-11-28 (the owner's aim: the model's logic
doesn't lean on JUCE). What is left, in the order to take it up, each row by its own reason; the counts are of
`juce::ValueTree` named in `src/model` on 2026-11-29 (730 in all, 358 of them in `src/model/versions`).

| Item | Where | Size | Stage | Source |
|---|---|---|---|---|
| The versions' differences worked out from values everywhere: the history and the changes' worker compare states since 2026-12-07; left on trees are the baselines set from a commit's tree (read into a state on the history's thread until a version's song is read straight into one), the comparison shown for a merge's preview, and the tree half of `SongDiff.cpp`, which goes with its last callers, the merge and a version applied | `src/model/versions/SongDiff.cpp`, `VersionHistory.cpp` | M | — | file-from-values design, table E |
| What is left of a version's pieces as trees, since they are cut from the song's values (2026-12-07): the tree form of `splitSong()` that a merge cuts; `joinSong()`'s tree for a version applied, shown or restored, and for the merge (a song made of a commit's takes 17.7 ms, 10.8 ms on `main` before); the merge waiting in a project's file, written and read as elements; the baseline's tree beside its state; and the tree `saveVersion` still writes whole for the audio files' paths and the baseline. Each goes with the row below that is its last caller. The split's memory covers clips only: devices, curves and plug-ins' states are cut again at every save | `src/model/versions/SongPieces.cpp`, `VersionHistory.cpp` | M | — | file-from-values design, table E |
| What is left of a version applied as trees, since it is applied as values (2026-12-07): a merge's result and Cancel Merge's song before it, read into a state at the call (`readSongTreeInPart()`) until the merge works on values; `chooseSongOwnClash()`'s trees; and the tests' tree form with its comparison (`tests/ReferenceApply.*`, `ApplyAlike.*`, `ApplyFromTree.h`, `StandIn::properties`, `setApplyReference()`), which goes once the versions keep no trees | `src/model/versions/ApplySong.cpp`, `VersionsModel.cpp` | S | — | file-from-values design, table E |
| The baselines kept as states: `VersionHistory::branchFromShown()` writes the shown version's song as a tree on the message thread for `moveBase()` (one, which the trees-written gate pins at 1), and Compare keeps a tree beside its state (`getComparedState()`) | `src/model/versions/VersionHistory.cpp` | S | — | V3's review, 2026-12-07 |
| Benchmarks owed for a version applied as values (`windows-profile`, a quiet machine, `main` built beside the branch): a version restored whole and a line restored on a big song (40 tracks, two full drum samplers), and a version opened and a branch switched to; their numbers into `docs/performance.md`. The gates bound their allocations meanwhile (`tests/PerformanceGateTests.cpp`) | `tests/Benchmarks.cpp` | S | — | V3's review, 2026-12-07 |
| A merge of three songs' values by ID, area by area, where it merges three trees and the result is loaded as a file is and can be refused (94 names of a tree): the riskiest of these to rewrite, as a merge holds people's work, so taken up for a bug or a feature that needs it, with the merge's tests kept as they are | `src/model/versions/SongMerge.cpp` | XL | — | file-from-values design, table E |
| The small helpers that still take a tree, each gone with its last caller above: the mixer's, the tracks', the audio clips', modulation's, the tempo's, the MIDI links' and the import's, and the readers' `keep*AsHeld()` and `is*WrittenAsHeld()`; then `TreeView` and `TreeSink` themselves and `juce_data_structures` out of what the model includes | `src/model/base/internal/ElementView.h` | M | — | file-from-values design, table E |
