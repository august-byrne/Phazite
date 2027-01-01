# Performance

Phazite's performance targets, its benchmarks, and the latest number recorded for each; the gates that fail a change
that makes Phazite slower; and the long run.

**The numbers on this page are those of one run of the whole benchmark suite on 2026-11-16, on the PC below with
nothing else running**, but where a row or a section gives another date: the long run (2026-11-14), the comparisons
that record what a change did (marked where they were measured while other builds loaded the machine), and the few rows
that the run doesn't measure, whose "From" column names the audit's section.
The audit ([archive/performance-audit.md](archive/performance-audit.md)) is a history of sessions, each of which
measured what it changed; the "From" column of each table names the audit's section a number comes from, where the way
it was measured and the numbers before it are, or the date of the run that measured it. A number that no run records is
listed as "not recorded". Run the benchmark before relying on a number.

## What the numbers were measured on

As the audit states it: a PC with an Intel Core i9-9900K (8 cores, 16 threads) on Windows 11; the `windows-profile`
build (optimised, with symbols) unless a row says otherwise; 48 kHz and blocks of 480 samples, on one audio thread
unless a row says otherwise. The audit estimates that a mid-range laptop is 1.5 to 2 times slower; no benchmark has run
on one. The paint times of "the UI's work on a big song" and "scrolling and zooming a big song" are those of JUCE's
software renderer; the two benchmarks of a song scrolling continuously, the looks' frames and their gate paint
through Direct2D, as the window does.
The run of 2026-11-16 had the machine to itself; a number measured while other builds loaded it says so where it
stands. Times depend on the machine and on what else runs: compare runs on one machine only.

## Targets

The design sets four targets ([design/performance.md](design/performance.md)), and the audit's plan added five checks.
"Met?" is the audit's own verdict (its section 13 for the design's targets, section 7 for the plan's), checked against
the run of 2026-11-16.

| Target | Met? |
|---|---|
| Audio: no dropouts at a buffer of 128 samples (about 3 ms) with a typical electronic project, 20 to 40 tracks and a dozen third-party synths, on a mid-range laptop | On the PC above, 20 tracks of synths with their effects with room to spare (16 % of a block on four threads; 40 tracks and the third-party synths not measured). At 128 samples, 100 busy tracks of Phazite's own devices take 52 to 54 % of a block on four threads on average as an audio device asks for them, and with Render Ahead (on by default) the block it waits for 4 to 5 %, none over its length in nine runs (without it, 0 to 2 blocks of 7,500 over); on eight threads 34 to 37 % (7 to 8 % with Render Ahead); one thread plays about 55 of them; at 512 samples on four, 47 % (none over in nine runs). The devices take 97 % of that time (the song of 100 tracks below, 2026-12-09). Not measured on a laptop |
| UI: 60 frames a second scrolling and zooming the playlist and the piano roll with 100 tracks or more | Yes: a wheel notch or a zoom takes under 0.7 ms of the message thread and the playlist's paint after it under 1.4 ms; a clip's move 2.4 ms, and its paint 3.2 ms. At 180 frames a second on a 3440 x 1440 screen, no: while the song scrolled continuously a quarter of the frames came a frame late ([the app playing on such a screen](#the-app-playing-on-a-3440-x-1440-screen-at-180-hz)). Text laid out once has since cut the paint by about 37 %; the live log isn't taken again yet. Porcelain and Slate scroll as Classic does (0.93 to 1.06 times its frame's paint, the top bar's position and time included) and paint the whole window in 1.00 to 1.09 times its time ([the looks' frames](#benchmark-a-frame-of-the-window-in-each-look-and-mode-painted-as-the-window-paints-it), 2026-12-17) |
| UI: near-zero CPU at rest, only what changed repainted | Nothing repaints at rest. The CPU is low, not zero: about 1 % of a core goes to the views' own timers |
| Startup: under 3 seconds to a project that plays, on an SSD, with the plug-in scan in the background | What Phazite does itself takes under 0.2 s. The whole start, with the process and the audio device, is not timed |
| Memory: long audio streams from disk rather than loading into memory | Yes |
| A key to its sound in under 15 ms with a wired output | Not measured |
| A stopped song of 20 tracks (a synth, an EQ, a compressor and a reverb each) costs under 2 % of a core | Yes, since 2026-11-16: 0.94 % on one thread, 0.52 % on four, on a quiet machine (7.5 % / 2.6 % before, its reverbs playing their tails from silence as it opened) |
| A parameter's change takes under 0.5 ms of the message thread | Yes |
| The check for unsaved changes takes under 1 ms | Yes, since 2026-11-16: 0.01 ms after a notification that changes nothing and 0.04 ms after a note added and taken back, in the song of "the UI's work on a big song" (22 ms before that day's fix); 8.3 ms after a change of the tracks' list, which compares every track |
| An autosave keeps the message thread under 15 ms | Yes |

## Running the benchmarks

The benchmarks are test cases of the suite `benchmark` in `tests/Benchmarks.cpp` and `tests/SandboxBenchmarks.cpp`.
ctest and CI skip them. Build the `windows-profile` preset, then, from the repository's root:

```
cmake --preset windows-profile
cmake --build --preset windows-profile
build\windows-profile\phazite_tests_artefacts\RelWithDebInfo\phazite_tests.exe --test-suite=benchmark --no-skip
```

To run one, add `--test-case` with a part of its name between asterisks, for example `--test-case="*live note*"`.
doctest splits a filter at commas, so use a part of the name that has none. Each prints its table. The sandbox's
benchmarks play Surge XT where it is installed (`tools\setup-windows.cmd -WithTestPlugin` installs it), and the tests'
stand-in plug-ins otherwise. Run them on a machine that does nothing else, before and after a change, and record the
new numbers here.

The benchmarks only print their numbers. What fails a change is in [The gates](#the-gates) below.

## The benchmarks

### Benchmark: each device's CPU, latency and time to sound

Each device plays 20 seconds of stereo sound in blocks of 480 samples, at its default settings unless the row says;
instruments hold their notes. The figure is the share of one core's time.

| Device, and what it plays | % of a core | From |
|---|---|---|
| Synth: 1 note / 8 notes / 8 notes with full unison | 0.23 / 1.73 / 6.71 | 2026-12-09 |
| Synth: 8 notes, full unison, stacked and drifting | 6.04 | 2026-12-09 |
| Synth, idle | 0.035 | 2026-12-09 |
| Synth: 1 note at 2x / at 4x | 0.57 / 1.15 | 2026-12-09 |
| Synth: 16 notes at 1x / 2x / 4x | 3.31 / 6.45 / 13.0 | 2026-12-09 |
| Synth: 1 note Driven at 1x / 2x / 4x; 16 notes Driven | 0.55 / 1.22 / 2.41; 8.30 | 2026-12-09 |
| Drum Sampler: 4 pads every 16th / idle | 0.695 / 0.006 | 2027-01-01 |
| Sampler: 1 note / 8 notes / 16 notes filtered, looping | 0.103 / 4.36 / 12.0 | 2026-12-09 |
| Sampler, idle | 0.035 | 2026-12-09 |
| FM: 1 note / 8 notes / 16 notes filtered, held | 0.62 / 5.15 / 11.4 | 2026-12-09 |
| FM: 8 notes held, with Spread, against the same without it in that run | 10.6 against 5.15 | 2026-12-09 |
| FM, idle | 0.028 | 2026-12-09 |
| EQ | 0.04 | 2026-12-09 |
| EQ, linear phase, eight bands on | 0.88 | 2026-12-09 |
| Filter | 0.13 | 2026-12-09 |
| Compressor | 0.27 | 2026-12-09 |
| Multiband: sound in / every band saturating / silence in | 0.97 / 2.42 / 0.79 | 2026-12-09 |
| Limiter | 0.34 | 2026-12-09 |
| Saturator / its Band from 1 to 8 kHz, Tube with Colour | 0.73 / 1.84 | 2026-12-09 |
| Amp, nothing loaded / its Gate and its Tone on (what a capture adds: [below](#benchmark-the-amps-captures-each-of-its-librarys-example-models-at-48-and-441-khz-in-blocks-of-128-samples-and-a-model-made-of-the-heaviest-captures-it-plays-too)) | 0.12 / 0.12 | 2027-01-01 |
| Age, a record: stopped / playing, everything on / silence in, stopped; a tape, playing, everything on | 1.34 / 1.44 / 0.012; 1.74 | 2026-12-09 |
| Delay | 0.23 | 2026-12-09 |
| Reverb: room / plate / room with silence in | 0.88 / 0.40 / 0.89 | 2026-12-09 |
| Reverb: hall | 1.37 | 2026-12-09 |
| Stereo, spreading | 0.29 | 2026-12-09 |
| Motion, phaser, six notches (then the Phaser) | 0.49 | 2026-12-09 |
| Motion, flanger (then the Flanger) | 0.18 | 2026-12-09 |
| Motion, chorus (then the Chorus): three voices with Shimmer / eight voices spread | 0.38 / 0.76 | 2026-12-09 |
| Time: Half Speed / Stutter, a new slice each beat, pitched / Tape Stop | 0.32 / 0.52 / 0.054 | 2026-12-09 |
| Tuner | 0.007 | 2026-12-09 |
| Vocoder, 40 bands | 3.22 | 2026-12-09 |

Since 2026-12-07 this table and the benchmark gate give each block the song's place where the last block ended; before,
every block was given the song's start, so a device that follows the song's place (the linear-phase EQ, Motion's control
grid, the Synth, the Sampler, the FM synth, Time) took each block as a jump and did the work a jump makes. A figure from
before then holds that work: compare it with a later one only for a device that doesn't follow the song's place, or run
both builds side by side. The run of 2026-12-07 (one run, each part started once no other build or test was running on
the machine, which other agents shared) had most devices dearer than before, which the change of harness can't make, as
it only takes work away: that day's machine as much as the devices, so measure a device beside `main` before reading a
change into it.

The table is the run of 2026-12-09: the build that ends the performance round (S7.2's Compressor, Saturator and Synth,
and the plan by depth) and the build before it (`4623f5ba`), each from `windows-profile`, run in turns three times with
nothing else running on the PC, the mean of the three. Against the build before: the Compressor 40 % cheaper (0.45 to
0.27), the Saturator 35 % (1.13 to 0.73; its Band with Tube 4 %), the Synth 12 to 18 % with notes playing (16 notes
3.90 to 3.31, at 4x 15.8 to 13.0), the FM synth 1 to 3 %; every other device within 3 %, or a few thousandths of a core
where it is idle, but three. The Multiband was 7.6 % dearer, the Drum Sampler 5.9 % and the Limiter 2.5 %, though the
round changed nothing the last two play. The Multiband's levels' decibels went through the fast maths of
`dsp/FastMath.h`, and the C library's `log10f` measured cheaper there: the test program with each, run in turns four
times, gave the Multiband 1.03 to 1.10 with the fast maths and 0.96 to 0.98 without, and the Compressor 0.27 to 0.28
either way, so the curves' decibels are the C library's again (the Multiband's row is that build's). The Limiter, whose
code neither touches, was 0.35 against 0.34 in those turns: a change in one file moves another device's figure by a
few percent through where the linker puts its code, so read a change under 5 % only beside the build before.

The Drum Sampler's beat costs twice what it did in that run (0.338), with its code as it was: the default kit's drums
are measured from real ones since 2026-12-25, which ring longer, so more hits sound at once.

The run of 2026-12-01 is the median of three on a quiet machine, taken to check the layer audit's work on the devices
(their parameters' tables and readers, the shared glides and voice pools, what a device says of resting after each
block, and the longest functions split into named steps). The pieces before the split were compared with the devices
as they were before them, two runs each, and no row was slower. For the split, the test program without it and the
one with it ran in turns, and no row moved by more than the turns differ among themselves (the Synth's 16 notes 3.86
before and 3.86 after, at 4x 15.7 and 15.9; the Compressor 0.445 and 0.448; the Saturator 1.16 and 1.14). The split
cost the Synth 12 to 14 % with several notes until its steps were forced inline: as plain functions a voice's control
step made about 13 calls and handed its working state between them in memory. Measure a device's split the same way:
single runs differ by 3 to 5 %, and other programs' load by far more.

Stage 6 made some of these dearer (the run of 2026-11-19, a quiet machine, once; not run beside `main`, so the older rows
are the comparison): the Synth by about 40 % a note and 60 % with full unison (its modulation, its filter and its sub glide
for every sample, and its tables keep 16 samples a cycle); the Saturator from 0.74 to 1.17 (its Quality's three rates are
kept ready, and the lower ones wait in a delay); the Compressor from 0.35 to 0.45 (its mode's hand-over ring and its
look-ahead line); the Delay from 0.14 to 0.24 (a line and a time for each side, its duck's follower). Each is a backlog
row's worth of looking at before 1.0, none is near a limit at these settings: a Synth voice at 4x costs 1.3 % of a core,
sixteen 16 %. A heavy patch is another matter ([Where the instruments' time goes](#where-the-instruments-time-goes)).

Three of these were higher in the run of 2026-11-16 than the audit's numbers that stood here before (the Compressor
0.35 against 0.19 of section 7, the Drum Sampler's beat 0.384 against 0.312 of section 18, the Vinyl (now Age) with silence in
0.012 against 0.005 of section 19). None is a change of the known-bugs round: `main` and the branch, run side by side on
2026-11-16 **while other agents' builds and benchmarks loaded the machine** (each three times):

| Device | `main` | The branch |
|---|---|---|
| Compressor (Clean, Drive at 0: its drive doesn't run) | 0.338, 0.370, 0.403 | 0.348, 0.344, 0.369 |
| Drum Sampler, 4 pads every 16th | 0.363, 0.610, 0.435 | 0.300, 0.359, 0.305 |
| Vinyl (now Age), silence in, stopped | 0.013, 0.014, 0.021 | 0.011, 0.011, 0.011 |

The audit's numbers came from older builds of these devices. At its defaults the compressor's drive (at twice the rate)
doesn't run at all, so the drive's cost is none of this. In the engine the Vinyl (now Age) sleeps while the song is stopped
and silent (2026-11-16), so its stopped cost there is none.

| Latency reported at 48 kHz | Samples | From |
|---|---|---|
| Synth, at every Quality | 5 | 2026-11-19 |
| Limiter | 101 | 2026-11-16 |
| Saturator, at every Quality | 7 | 2026-11-18 |
| Filter, at every Quality | 7 | 2026-11-18 |
| Compressor | 6 | 2026-11-16 |
| Multiband | 492 | 2026-11-16 |
| Age (then the Vinyl) | 531 | 2026-11-16 |
| EQ, linear phase | 4096 (by design: 4096 r, r = 1 up to 50 kHz) | 2026-11-18 |

The instruments sound 0.04 to 0.06 ms after their note to -60 dB, and 0.15 to 0.25 ms after it to -30 dB (2026-11-16; the Synth 2026-11-19, later by its 5 samples of latency:
the Synth 0.17 / 0.25 ms, the Sampler 0.04 / 0.15, the FM synth 0.06 / 0.25). The Drum Sampler's and the effects' times to sound are not recorded.

### Where the instruments' time goes

`Benchmark: where the instruments' time goes, by step` plays the Synth, the FM synth and the Sampler as the benchmark
above plays them (16 notes held from the first block, blocks of 480 samples at 48 kHz, one after another), each with a
plain patch (the benchmark's own "16 notes") and a heavy one, the heaviest a user could reasonably play, and samples the
thread that plays them every half millisecond (`tests/SamplingProfile.h`, Windows only) until 20,500 of its samples fall
inside the device's `process()`. Each sample is named by its frames, the inline frames included (most of a device's steps
are inlined: the Synth's are `forcedinline`), so a step's **self** share is the samples in its own code and its
**inside** share those in it or in what it calls or inlines; the tables list each step with 1 % or more of the device's
samples, the most self first. A step's shares hold under load where its times don't: the case profiles each patch twice,
and it ran twice (on 2026-12-01, in the `windows-profile` build, **while other agents' builds and tests loaded the
machine**); no share moved by more than 1 point between a run's two profiles, nor by more than 1.4 points across all
four. The tables are the first profiles of the second run. Outside `process()` (the harness) fell 1 to 15 samples of each
profile's 20,500, 0.1 % at most.

What each costs, as a share of a core (20 s of audio, not sampled), was measured by the case on a quiet machine on
2026-12-01; the loaded runs, high by up to half (the plain Synth's 4.70 and 7.44 against 4.07), are beside it. The
devices' benchmark the same day: the Synth's 16 notes 3.86, at 2x 7.88, at 4x 15.9.

| Instrument, patch | Quiet machine | Loaded machine (two runs) |
|---|---|---|
| Synth, 16 notes, plain | 4.07 | 4.70, 7.44 |
| Synth, 16 notes, heavy, at 4x | 218.24 | 233.69, 231.94 |
| Synth, 16 notes, heavy, at 1x / 2x / 4x | 54.47 / 110.10 / 219.17 | 55.79 / 112.38 / 223.82 |
| FM, 16 notes, plain | 11.76 | 12.29, 12.14 |
| FM, 16 notes, heavy | 29.15 | 31.61, 29.77 |
| Sampler, 16 notes, plain | 11.89 | 12.59, 11.93 |
| Sampler, 16 notes, heavy | 22.83 | 24.07, 23.06 |

#### The Synth

The plain patch: its defaults (Osc 1 alone, a saw, no unison; the filter Clean, low-pass 24 dB; Envelope 2 to the
cutoff), 1x.

The heavy patch, and what each part costs: both oscillators on, Osc 1's warp FM from Osc 2 at 50 % (which plays every
oscillator a sample at a time, `playOscillatorsWithFm()`, rather than each copy's stretch at once) and Osc 2's Mirror at
50 % (two reads of its frames a sample), Osc 2 a fifth up; Unison at eight copies of each (sixteen readers a voice),
detune 30 cents, position spread 50 % (each copy between two frames: two reads), drift 25 cents (each copy's pitch moves
each control step); the sub at 50 % and the noise at 20 %; the filter Driven (its loop solved by Newton's steps each
sample, a ceiling at twice the rate after it), low-pass 24 dB, resonance 50 %, drive 12 dB; Quality 4x (every sample
four times); and the modulation that moves a line every sample: Envelope 2 to the cutoff (as by default), LFO 1 (5 Hz)
to the cutoff, Osc 1's warp and the unison detune, LFO 2 (0.5 Hz) to both positions and Osc 2's warp, Drift to the
pitch, so that the filter's coefficients, the readers' places and their increments glide at every sample.

| Step, heavy patch | Self | Inside |
|---|---|---|
| `readCubic` (a frame read between its samples) | 19.3 % | 19.3 % |
| `Synth::playOscillatorsWithFm` | 14.3 % | 58.9 % |
| `readAt` (a frame pair read and morphed) | 13.0 % | 32.2 % |
| `dsp::MultimodeFilter::processDriven` | 5.3 % | 10.2 % |
| `dsp::Oversampler2x::runChain` (the ceiling's 2x: its half-band sections) | 5.3 % | 5.3 % |
| `Synth::place` (a reader's frame pair, where its frame moved) | 4.3 % | 5.2 % |
| `LineGlide::at` | 4.0 % | 4.0 % |
| `dsp::MultimodeFilter::curveAndSlope` | 3.7 % | 4.4 % |
| `dsp::AntialiasedCurve::process<KneeCurve>` (the ceiling) | 2.6 % | 8.1 % |
| `Synth::render` | 2.1 % | 99.8 % |
| `Synth::playSamples` | 1.8 % | 30.0 % |
| `dsp::AntialiasedCurve::level` | 1.8 % | 1.8 % |
| `exp`, `log` | 1.2 %, 1.1 % | 1.2 %, 1.1 % |
| `Synth::placeReaders` | 1.1 % | 1.7 % |
| `Synth::wrap` | 1.0 % | 2.1 % |
| `dsp::KneeCurve::integral` | 0.8 % | 3.7 % |
| `Synth::setOscillator` | 0.7 % | 3.8 % |
| `dsp::Oversampler2x::up`, `down` | 0.6 %, 0.6 % | 4.3 %, 2.2 % |
| `Synth::getMirroredPlace` | 0.6 % | 2.0 % |
| `Synth::setOscillators` | 0.5 % | 4.8 % |
| `log1p` | 0.4 % | 1.7 % |
| `dsp::AntialiasedShaper::process` (the ceiling at 2x) | 0.4 % | 14.0 % |
| `dsp::Noise::next` | 0.2 % | 1.7 % |
| `Synth::setFilter`, `floor`, `pow` | 0.2 % each | 2.5 %, 1.2 %, 1.0 % |
| `dsp::makeDriven`, `Synth::setDrivenLoop` | 0.1 %, 0.0 % | 1.1 %, 1.2 % |
| `Synth::setControlStep` | 0.0 % | 8.3 % |
| `Synth::playVoice` | 0.0 % | 97.7 % |

The half-band filters that bring the 4x down (`Synth::playOut()`, JUCE's oversampler) take under 1 %.

| Step, plain patch (those with 2 % or more self, or 10 % inside) | Self | Inside |
|---|---|---|
| `Synth::playSamples` (the filter, the gains) | 14.6 % | 34.2 % |
| `dsp::Filter::process` (a section) | 9.2 % | 9.2 % |
| `readCubic` | 7.1 % | 7.1 % |
| `LineGlide::at` | 6.3 % | 6.3 % |
| `Synth::playOscillators` | 5.0 % | 27.4 % |
| `dsp::MultimodeFilter::process` | 4.7 % | 14.5 % |
| `Synth::place` | 3.8 % | 4.5 % |
| `readAt` | 3.6 % | 10.7 % |
| `Synth::renderStep` | 2.9 % | 21.5 % |
| `Synth::setFilter` | 2.5 % | 18.6 % |
| `exp`, `tan`, `exp2`, `pow`, `log`, `cos` (the control step's) | 7.9 % together | |
| `dsp::makeMultimode` | 1.6 % | 10.3 % |
| `Synth::setOscillators` | 1.3 % | 10.3 % |
| `Synth::setControlStep` | 0.5 % | 33.8 % |

The plain patch spends a third of its time in the control step (`setControlStep()`, every 16 samples for each voice: the
filter's coefficients from the modulated cutoff, through `tan`, `pow`, `exp`), a third in the filter and the gains, and a
quarter in its one oscillator; the heavy patch spends nine tenths in its 256 oscillators' copies and its 16 voices'
filters, and the control step falls to 8 %.

#### The FM synth

The plain patch: its defaults (the electric piano: Two Pairs, four sines) with every operator's sustain at full, the
filter on (low-pass 24 dB).

The heavy patch: the Stack algorithm (4 > 3 > 2 > 1, three modulations in a row; every algorithm runs every operator that
is on, so the most modulating one costs about what any does), every operator a square (two reads of its band-limited saw a
sample, where a sine is a polynomial) with feedback at 40 %, ratios 1, 1, 2, 3, the modulators at 60 %, every sustain at
full; Spread at 12 cents (each note two lanes, left and right: the FM synth's only unison); the filter low-pass 24 dB,
resonance 40 %, its envelope 24 semitones, the LFO (5 Hz, 50 %) to the cutoff, so that the filter's coefficients are
worked out again at every control step. Phase modulation runs at twice the rate in any patch.

| Step | Plain: self | Plain: inside | Heavy: self | Heavy: inside |
|---|---|---|---|---|
| `runOperators` (a lane's four operators, a sample at 2x) | 28.2 % | 77.3 % | 34.5 % | 75.5 % |
| `dsp::sineOfPhase` | 35.5 % | 41.3 % | | |
| `readLevel` (a band-limited wave's table) | | | 31.0 % | 31.0 % |
| `FmSynth::render` (its envelopes, the DC blocker, the mix) | 7.3 % | 99.9 % | 10.4 % | 100.0 % |
| `floor`, through the C library's `floorf` | 12.7 % | 12.7 % | about 9 % | 9.1 % |
| `dsp::Oversampler2x` (down from 2x) | 4.8 % | 4.8 % | 4.3 % | 4.3 % |
| `dsp::MultimodeFilter::process`, with `dsp::Filter::process` | 4.6 % | 4.6 % | 4.0 % | 4.0 % |
| `dsp::Adsr::next` | 2.1 % | 2.1 % | 1.1 % | 1.1 % |
| `dsp::makeMultimode` | | under 1 % | 0.2 % | 1.4 % |

#### The Sampler

The plain patch: its default sound (the first factory sound, stereo and seamless, which reads round its ends), its loop
on, the filter on (low-pass 12 dB).

The heavy patch: a stereo sound of 20 seconds at 48 kHz; its root at 36 and Fine at -10 cents, so that the notes (48 to
93, every third key) play 11.9 to 56.9 semitones above it. The Sampler has one way of reading between samples, the
windowed sinc (`dsp/SincReader.h`), whose taps grow with how fast a sound is read: 32 a channel at the sound's rate or
slower, toward 64 just under an octave up. Past an octave it reads the octave made under its pitch (`Sound::octaves`,
three of them, so up to four octaves up), where the taps start again from 32; so 10 cents under an octave is the most a
note reads below four octaves up. Four of the notes sit there (64 taps), the others up to four octaves read 38, 46 or 54,
and the three highest, past the fourth octave, where no octave is made, read 76, 90 and 108: 59 a channel on average,
against 32 for a sound at its own pitch. The loop is the middle half of the sound, crossfaded over half
its length (the most: two reads a sample for half of it, with a `cos` and a `sin`); Start Random 50 %; the filter
low-pass 24 dB, resonance 40 %, its envelope (24 semitones) and Filter Velocity on, the LFO (5 Hz, 50 %) to the cutoff.
It has no stretch and no quality setting.

| Step | Plain: self | Plain: inside | Heavy: self | Heavy: inside |
|---|---|---|---|---|
| `dsp::SincReader::read` | 81.5 % | 84.3 % | 78.3 % | 84.2 % |
| `std::abs` in its loop (`fabsf`, inlined) | | | 4.5 % | 4.5 % |
| `Sampler::render` | 5.5 % | 99.8 % | 3.0 % | 99.9 % |
| `Sampler::readAt` | 4.0 % | 88.9 % | 2.5 % | 87.0 % |
| `dsp::MultimodeFilter::process`, with `dsp::Filter::process` | 2.1 % | 2.1 % | 4.2 % | 4.4 % |
| `cos`, `sin` (the crossfade's) | | | 2.1 % | 2.1 % |
| `dsp::Adsr::next` | 1.5 % | 1.5 % | under 1 % | |
| `ceil` (a read's reach) | 0.9 % | 1.9 % | 0.5 % | 1.2 % |

#### What vector code could gain

The steps that loop over independent lanes, which vector code could pack four or eight to a register, and their share
of each heavy patch:
- **The Synth: 89 %.** The oscillators (`playOscillatorsWithFm()`, 58.9 % inside): each voice's unison copies, 8 of each
  oscillator, 16 voices. Within a sample every copy of each oscillator depends only on itself and on what the same copy
  of the other oscillator played the sample before (FM reads its `last`, which both set once both have played), so the
  two oscillators are independent too: 256 lanes a sample. The voices' filters and drives (`playSamples()`, 30.0 %): 16
  voices on two sides, 32 lanes, each serial in time (a filter's state, the Newton steps of the Driven loop, the 2x shapers' half-band
  sections), independent across voices. What is left is the control step (8.3 %, per voice too, but made of `tan`,
  `pow` and `exp` from the C library), the block's own work and the 4x's way down (2 %).
- **The FM synth: 75 % to 95 %.** `runOperators()` (75.5 %): a lane's four operators, serial within a sample in the Stack
  (each takes the one above it into its phase), but independent across the 16 voices and their two lanes, 32 lanes;
  with the rest of the per-sample loop of a voice (its envelopes, the DC blocker, the way down from 2x and the filter,
  about 20 % more), 95 %.
- **The Sampler: 84 %.** `SincReader::read()`: a dot product over 32 to 108 taps of each of two channels, every tap
  independent; the 16 voices are lanes too.

Amdahl's rule: a device whose share p runs s times faster takes 1 - p + p / s of its time. With p = 0.89 (the Synth),
2x, 3x and 4x faster lanes make the whole device 1 / (0.11 + 0.445) = 1.80, 1 / (0.11 + 0.297) = 2.46 and
1 / (0.11 + 0.2225) = 3.01 times as fast; the FM synth, p from 0.75 to 0.95, 1.60 to 1.90, 2.00 to 2.73 and 2.29 to
3.48 times; the Sampler, p = 0.84, 1.72, 2.27 and 2.70 times. So the "2 to 4 times" that packing was guessed to give is
1.6 to 3.5 times for a whole instrument, and that only if the packed steps themselves run 2 to 4 times as fast. The
table reads and the instruction set below may keep them nearer 2 than 4 (an estimate, not measured).

What stands in the way, in the code as it is:
- **Table reads at indices each lane computes:** `readCubic()` reads four samples at a place that depends on the copy's
  phase, from a frame pair each copy chose (`place()`), and `readLevel()` and the sinc's kernel (`SincReader::read()`,
  a kernel point and the next at each tap's own distance) the same. Packed, each is a gather (a load for each lane), or
  another layout: the sinc's kernel kept for each of a few hundred fractions (polyphase), so that a read's weights lie
  side by side.
- **The instruction set:** no flag in `CMakeLists.txt`, `CMakePresets.json` or `cmake/` chooses one, so MSVC builds
  Windows on x64 for SSE2: four float lanes, no gather, and no instruction that rounds (SSE4.1's `roundss`), which is why
  `std::floor` is a call to the C library's `floorf` (9 to 13 % of the FM synth). Eight lanes and a gather need AVX2:
  either the processor Phazite asks for at least is raised to one with AVX2, or the packed loops are built twice and one
  is chosen as the program starts. JUCE doesn't choose at run time: `juce_dsp`'s `dsp::SIMDRegister<T>` wraps the
  instructions the build targets (AVX2's where `__AVX2__` is defined, SSE's otherwise on x64, NEON's on ARM), and loads
  only lanes that lie side by side (`fromRawArray()`), with no gather; a loop built twice could use it in each. Which way
  would be chosen before the rewrite, which the owner declined for now (below). It bears most on the Synth: of its
  oscillator step's 58.9 %, 36.6 points are the own time of `readCubic()` (19.3 %), `readAt()` (13.0 %) and `place()`
  (4.3 %), the reads at places each copy computes and the arithmetic on what they read. With SSE2 those reads stay a
  load for each lane (eight for a copy's read between two frames), and only the arithmetic around them packs, four to
  a register: the oscillator step would gain under 2 times (an estimate, not measured), the table's s = 2 below at best.
- **Branches each sample:** `playOscillatorsWithFm()` switches on each oscillator's warp for every copy and every sample,
  and tests whether each oscillator is on, mirror's amount and sync's jump; `playSamples()` tests the sub's and the
  noise's levels, the drive's blend, Driven against Clean and the glide; `runOperators()` switches on each operator's
  wave and tests whether it is on and silent at every sample. Each is the same for a whole block (or a control step), so
  it can be chosen once, outside the loop, as `renderStep()` already does for a warp.
- **State per voice in separate objects:** a voice's copies are `Reader` objects inside `OscillatorRun` inside `Voice`
  (each copy's phase, three `LineGlide`s, its frame pair and its pan, about 120 bytes apart), an FM lane's operators are
  `Oscillator` objects in `Lane` in `Voice`, a sampler voice's position and step are in its `Voice`: packing needs the
  same field of every lane side by side (a structure of arrays), a rewrite of each voice's state.
- **Serial loops in time:** each filter, the Driven loop's Newton steps (`curveAndSlope()`, a division each), the 2x
  shapers' half-band sections (`Oversampler2x::runChain()`) and the FM feedback carry state from sample to sample, so they
  pack across voices only, never across a block's samples, and voices start and stop: a pack of four must handle the
  voices that are free.
- **The order of the sums:** the copies are mixed one after another, and the sinc's taps summed one after another; packed,
  the sums come in another order, so every golden render of these instruments changes.
- No `std::function` or function pointer is called in these loops, and the 4x's half-band filters are JUCE's polyphase
  IIR, under 1 % of the time: neither stands in the way.

#### Against the limits

The limit is a block's length on one thread: past 100 % of a core a device can't keep up, at any block size (the
device's work is per sample; the song of 100 tracks below costs about the same share of a block on one thread at 128
samples as at 512, 175 % and 166 %). A track's devices play on one thread whatever the number of threads (each strip is
one task of the engine's workers, [design/engine.md](design/engine.md)), so a device alone over 100 % can't play live
at all. On the quiet machine:
- **The Synth, heavy, at 4x: past the limit.** 218 % of a core: no block of 128 or 512 samples fits even one such track.
  At 2x the same patch takes 110 %, at the limit, and at 1x 54 %, one to a core (each step of Quality doubles the cost).
- **The FM synth, heavy: not near it.** 29 %: three such tracks fit a core's block, at 128 samples as at 512. So its
  voices stay unpacked and its ended operators unskipped: the owner declined both (2026-12-05;
  [decisions.md](design/decisions.md), "Engineering").
- **The Sampler, heavy: not near it.** 23 %: four fit a core's block.

The heavy patch is far from an everyday one. The Synth's cost grows with the voices that sound: `render()` plays each
sounding voice in turn, and what a block does besides (its settings read once, each voice's envelopes set, the way down
from its Quality) is small, 0.031 % of a core with no voice sounding; the devices' benchmark shows it, 0.27 % for one
note, 1.96 for 8, 3.89 for 16. So the same patch as a chord of 4 notes costs about a quarter: 55 % at 4x, 28 % at 2x,
14 % at 1x. The plain patch's 16 notes cost 4 % (16 % at 4x): the heavy patch is about 54 times the plain one (218.24
against 4.07).

What packing would reach, by these shares and the quiet numbers. The whole device takes 1 - p + p / s of its time when
a share p of it runs s times faster: with the oscillators alone packed, p = 0.589, so at s = 2 it takes
0.411 + 0.589 / 2 = 0.706 of its time (1.42 times as fast), and the heavy patch at 4x 219.17 × 0.706 = 155 %.

| The heavy Synth patch, % of a core | Now | Oscillators packed (p = 0.589), s = 2 / 3 / 4 | Filters and drives too (p = 0.89), s = 2 / 3 / 4 |
|---|---|---|---|
| The whole device, times as fast | 1 | 1.42 / 1.65 / 1.79 | 1.80 / 2.46 / 3.01 |
| At 4x | 219.2 | 155 / 133 / 122 | 122 / 89 / 73 |
| At 2x | 110.1 | 78 / 67 / 61 | 61 / 45 / 37 |
| At 1x | 54.5 | 38 / 33 / 30 | 30 / 22 / 18 |

So the vector work opens for the Synth alone, and stays closed for the FM synth and the Sampler; and what it buys is
the 2x setting of this patch, which comes under a core with the oscillators packed, and this patch's smaller chords at
half their cost or less with the filters and drives packed too (the chord of 4 at 4x from 55 % to 30 to 18 %). The
plain patch gains less: a third of its time is its control step, so its lanes are 62 % of it (`playOscillators()` 27.4 %,
`playSamples()` 34.2 %), 1.44 times at s = 2. It doesn't make 4x of this patch playable: the oscillators packed leave it over a core at any
speed-up, and with the filters and drives packed across voices too it comes under one only at 3 times or more, which the
instruction set above makes unlikely with SSE2. Its first step: the unison copies of an oscillator packed in
`playOscillatorsWithFm()` and `renderStep()`, a voice's readers held as a structure of arrays (each field of eight
copies side by side), the warp chosen once a stretch rather than each sample, and `readCubic()`'s reads gathered, after
the owner has chosen the instruction set; measured against this profile, and the golden renders of the Synth made again
on purpose.

The decision is taken: the owner declined the vector work for now (2026-12-04; [decisions.md](design/decisions.md),
"Engineering"), as only this patch at 4x is past a core's time, and two cheaper gains come first, the FM synth's
`floor` and the Synth's control step (the backlog's rows in stage 6). No instruction set is chosen; this section stays
the measure to start from if a patch someone plays meets the limit.

### Benchmark: each device's reset, as Play and a jump reset every device in the block that starts or lands

Known bug 85's review: Play, and a jump while the song plays, reset every device on every track in the block that starts
or lands (a jump while it is stopped resets nothing), so a reset must cost little; a device is reset too as it is
switched on, and made ready anew by prepare(). Each device through its runner, as the engine resets it, after it has
played a while (8 notes held, or noise in), at 48 kHz in blocks of 128; the median of 50, as a share of a block's
2.67 ms. Run of 2026-11-16, on a quiet machine.

| Device | Its reset (% of a block of 128 at 48 kHz) | From |
|---|---|---|
| Synth / FM | 0.02 / 0.01 | 2026-11-16 |
| Drum Sampler / Sampler | 0.01 / 0.01 | 2026-11-16 |
| EQ / Filter / Compressor / Limiter / Stereo / Phaser (now Motion's mode) / Vocoder | 0.00 | 2026-11-16 |
| Multiband / Saturator / Chorus (now Motion's mode) | 0.01 | 2026-11-16 |
| Amp, nothing loaded | 0.00 | 2027-01-01 |
| Age, a record (then the Vinyl) | 0.02 | 2026-11-16 |
| Delay | 0.32 | 2026-11-16 |
| Reverb | 0.17 | 2026-11-16 |

| The paths' rings (known bug 85's review) | Share of a block of 128 at 48 kHz | From |
|---|---|---|
| 400 rings of 16,512 samples (a song of 200 tracks sending to 8 returns), reset: marked silent, nothing written | 0.1 % | 2026-11-16 |
| The same, cleared as a reset did before | 18.2 % | 2026-11-16 |

So the reset of a song of 200 tracks, each an instrument, an EQ and a compressor, takes about 4 % of the block that
starts; a delay or a reverb, which clear their lines, costs ten to twenty times what another device does.

### Benchmark: the sampler's Instrument mode, 64 voices of stereo recordings at 48 kHz in blocks of 128 samples

64 notes held, each on a key of its own playing a stereo recording of its own at 44.1 kHz (two seconds of noise), a few
semitones from its root, round a loop of a second: every voice reads between samples through the polyphase reader
(`src/devices/dsp/PolyphaseReader.h`), none from another's memory. 20 s timed after a warm-up. The target (roadmap
4.10's first step): under 25 % of a core without the filter, which the benchmark checks.

| 64 voices, 48 kHz, blocks of 128 | % of a core | From |
|---|---|---|
| Without the filter | 17.1 (16.6, 17.2, 17.1) | 2026-12-07 |
| With the filter | 20.0 (20.0, 20.4, 20.0) | 2026-12-07 |

Since 2026-12-07 the reader stretches its table past a step of 1.6 to 2.4 (by the engine's rate) and a voice asks only
within its region, and the sampler keeps the memory of its voices past 16 apart, made with its first instrument.
Measured three times against the program before that change, in turns, the Sampler's other modes (each device's benchmark, the median of three; two other test programs ran
throughout, the same for both):

| Sampler, as each device's benchmark plays it | Before | After |
|---|---|---|
| 16 notes, looping, filtered | 13.1 (13.09, 13.92, 13.14) | 13.6 (13.59, 13.79, 13.37) |
| Idle | 0.034 (0.035, 0.034, 0.033) | 0.042 (0.042, 0.041, 0.059) |

16 notes measured 13.6 % of a core after against 13.1 % before, the medians of three runs each in turns: after spread from 13.37 to 13.79, before from 13.09 to 13.92, so the two ranges overlap and the half a point between the medians is no larger than either's spread. Idle, a hundredth of a percent of a core more. A voice is larger by what only an instrument's region uses, which lies at its end, after every field Classic's inner loop reads.

### Benchmark: the Reverb's Impulse space, a 4 s stereo response at 48 kHz in blocks of 128 samples

A Reverse swell of 4 s on both sides, its convolution laid out for the longest response (10 s: 128 taps played directly,
then stages of partitions of 64 to 8,192 samples, `src/devices/dsp/StagedConvolution.h`), noise in, 20 s timed per
block after 4 s of warm-up; and the time the reverb's own thread takes to make the response. The targets: under 10 %
of a core, and the block that only one in a thousand is slower than no more than three times the mean, both of which
the benchmark checks in `windows-profile` (2026-12-08; the second was first set for the worst block of the run, which
is also what the system takes from the thread: below).

| 4 s stereo response, 48 kHz, blocks of 128 | % of a core | Worst block against the mean | Response made | From |
|---|---|---|---|---|
| `windows-debug`, another build running on the PC | 20.1 | 4.4 | 54.7 ms | 2026-12-07 |
| `windows-profile`, transforms split from 4,096 points, measured beside other builds (2 ninja, 2 test programs, 4 compilers), three runs | 5.21 to 5.36 | 3.25 to 3.49 | 10.3 to 14.5 ms | 2026-12-07 |
| `windows-profile`, transforms split from 2,048 points, measured beside other builds (7 or 8 Debug test programs, at most 1 ninja), five runs | 5.88 to 6.43 | 2.23, 2.94, 5.30, 6.18, 45.4 | 11.7 to 15.0 ms | 2026-12-07 |
| `windows-profile`, as it is, on a quiet machine, three runs | 4.09 to 4.28 | 2.57, 2.96 and 3.62 | 8.8 to 9.9 ms | 2026-12-08 |

With the transforms split from 2,048 points, the block that only one in a thousand is slower than took 1.88 to 2.26
times the mean in four runs and 3.10 in the one whose worst block was 45 times it: the worst blocks over three times
the mean are what the other programs took from the thread. On a quiet machine (2026-12-08) the block one in a
thousand is slower than took 2.17 to 2.35 times the mean in three runs, and the worst of each run's 7,500 blocks 2.57,
2.96 and 3.62 times it: a mean block is 0.11 ms, so 0.4 ms once in 20 s, which a thread at the normal priority loses to
the system now and then; the benchmark checks the block one in a thousand is slower than. In its own units of work
(the transforms', the products' and the copies', `tests/ConvolutionTests.cpp`), which no other program on the machine
can disturb, its largest block of 128 carries 1.15 times the mean (1.41 when the transforms were split from 4,096
points, where the stage of 1,024-sample partitions did its 2,048-point transforms whole).

### Benchmark: the Amp's captures, each of its library's example models at 48 and 44.1 kHz in blocks of 128 samples, and a model made, of the heaviest captures it plays too

A capture is nearly all that an Amp costs, and its network says how much: `wavenet_a1_standard` and `my_model` are the
trainer's standard network, `A2` its newer one, of which the largest of its sizes plays. 20 s of noise through each. All
of them were made at 48 kHz, so at 44.1 kHz the sound goes to that rate and back, 4.6 ms late. The medians of three runs
on a quiet machine.

| Capture | % of a core at 48 kHz | At 44.1 kHz | Its model made | From |
|---|---|---|---|---|
| wavenet_a1_standard | 9.2 | 9.5 | 8.5 ms | 2027-01-01 |
| my_model | 9.2 | 9.6 | 8.3 ms | 2027-01-01 |
| A2 | 9.8 | 10.0 | 12.0 ms | 2027-01-01 |
| wavenet_a2_feature_test | 6.2 | 6.4 | 1.1 ms | 2027-01-01 |
| slimmable_container | 2.5 | 2.6 | 2.4 ms | 2027-01-01 |
| slimmable_wavenet | 1.6 | 1.8 | 0.7 ms | 2027-01-01 |
| wavenet_condition_dsp | 1.2 | 1.4 | 0.2 ms | 2027-01-01 |
| lstm | 0.7 | 0.9 | 2.5 ms | 2027-01-01 |
| wavenet | 0.6 | 0.9 | 0.1 ms | 2027-01-01 |

A file may ask for no more warming up than these three, made to ask for nearly all that the Amp lets one ask for
(`src/devices/amp/CaptureFile.cpp`), each on the Amp's own thread:

| The heaviest | Its model made | From |
|---|---|---|
| Two LSTM layers of 90 cells | 347 ms | 2027-01-01 |
| 20 layers of 64 channels, 3 taps 320 samples apart | 292 ms | 2027-01-01 |
| 64 layers of 128 channels, each channel alone | 223 ms | 2027-01-01 |

The functions between a network's layers were most of the standard capture's cost. With the library alone, outside
Phazite, it took 21.7 % of a core with the library's own, which work out a sample at a time, and 9.6 % with Eigen's,
which work out four (`src/devices/amp/NamCapture.cpp`); the two sounds differ by something 130 dB quieter than they
are. MSVC's `/fp:fast` gained nothing (9.7 %). Built for AVX2 the standard capture took 5.3 % and A2 6.2 %, which is in
the [backlog](backlog.md).

### Benchmark: a sound made ready for the sampler as it loads, a minute of it in stereo

What the sampler does with a sound as it loads, on the message thread.

| For a minute of stereo sound at 48 kHz | Time | From |
|---|---|---|
| Its octaves made | 82.7 ms | 2026-11-16 |
| Its hits found | 207.7 ms | 2026-11-16 |

### Benchmark: a wavetable of 256 frames made

What the synth does with a table as it loads one, on the message thread: 256 frames of 2048 samples, each
a saw of all 1024 harmonics, read back as a table of 21 levels a frame, with what its warps leave off centre (each
level's area across its cycle at 128 places and its means bent at 49 bends, both exactly from the frame's harmonics,
`src/devices/wavetable/Wavetable.cpp`).

| A table of 256 frames, as it is made now (the best of three) | Time | From |
|---|---|---|
| Its levels, and the areas and bent means from its harmonics | 84.2 ms | 2026-11-16 |

What the areas and the bent means added, measured on 2026-11-15 **with other builds running on the machine**, so each
figure is the least of five runs, each the best of three; the same harness timed the table without the areas and the
bent means, in turns with it. The machine was busier for the second pair than for the first.

| A table of 256 frames, under load | Time | From |
|---|---|---|
| Its levels alone, against its levels, the areas from its levels' samples and the bent means | 93 ms against 106 (13 ms more) | 2026-11-15 |
| Its levels alone, against its levels and the areas and bent means from its harmonics | 120 ms against 141 (21 ms more, a sixth) | 2026-11-15 |
| As first built for the bent means (each level's samples summed again, the means in doubles harmonic by harmonic) | 388 ms, against 83 ms for its levels alone (about 300 ms more) | 2026-11-15 |

The first table made in a session also works out the bends' weights once, 49 transforms of 8192 points: about 15 ms.

### Benchmark: an analyzer's work on a second of sound, as an EQ's editor shows it

The spectrum a device's editor shows, taken in at the display's 30 refreshes a second, on the message thread while an
editor shows it.

| Sample rate | % of a core | From |
|---|---|---|
| 48 kHz | 0.79 | 2026-11-16 |
| 96 kHz | 1.20 | 2026-11-16 |

The benchmark times one channel's spectrum. Since 2026-11-15 an analyzer's trace (`SpectrumTrace`) analyzes each
channel apart and shows the louder (known bug 120), so a trace costs twice this.

### Benchmark: a device's graph repainted, its curve kept or worked out again

Each graph painted 200 times into a software image, its values as they were ("Kept") and with a value changed before
each paint ("Worked out again", the analyzer refreshed with it). Before known bug 130's fix: measured on 2026-11-15 on
the PC above, in the `windows-profile` build, the editors' code as it was; after: the run of 2026-11-16.

| Graph, a repaint | Before | After |
|---|---|---|
| EQ, its values as they were | 0.92 ms | 0.42 ms |
| Reverb, its values as they were | 1.41 ms | 0.37 ms |
| Sampler's sound, its values as they were | 0.12 ms | 0.10 ms (as before the fix: its peaks were already kept for each width; drawing its columns as filled paths took 1.05 ms, so it draws them as lines, as before) |

Worked out again (2026-11-16): the EQ 0.75 ms, the Reverb 0.35 ms, the sampler's sound 0.10 ms.

### Benchmark: a live note's way through Phazite's engine

How soon a note played live is heard: the delay Phazite's engine adds, from the start of the block after the note to
the synth's sound above -60 dBFS. The engine places a live note as far into the next block as it came after the last
block started (`LiveInput::take()`), so that notes keep their timing at a block's delay; the benchmark holds the
engine's clock (`HeldClock`), so that its note comes in as the last block started and what it measures is the engine's
own delay, the same on any machine, and it checks it: a limiter's latency for each limiter the note goes through or is
lined up with, none for one switched off.

| What | Value | From |
|---|---|---|
| A live note on a synth: heard after the next block starts | 2 samples, 0.04 ms (the synth's own rise) | 2026-11-16 |
| ... with a limiter on another track (delay compensation holds the played track back too) | 103 samples, 2.15 ms | 2026-11-16 |
| ... with that limiter switched off | 2 samples, 0.04 ms | 2026-11-16 |
| ... with a limiter on the master too | 204 samples, 4.25 ms | 2026-11-16 |

Before the clock was held, the note came in after the last block started by however long the test took between the two,
some tens of samples that changed from note to note: the run of 2026-11-16 recorded 70, 185, 115 and 292 samples, as if
the switched-off limiter delayed the note 45 samples. It delays nothing: a switched-off device's latency is left out of
the plan's delay compensation (`SongPlayer::addDevices()`), as the code says, and those 45 samples were the note's
place in its block.
| A live note's wait with blocks of 256 samples at 48 kHz (every note waits one block) | 5.3 ms | 9 |

### Benchmark: a project's CPU, stopped and playing

Songs of 20 tracks through Phazite's engine. The figure is the share of each 480-sample block that playing it takes,
on one thread and on four.

| Song | Stopped: 1 thread / 4 | Playing: 1 thread / 4 | From |
|---|---|---|---|
| 20 empty tracks | 0.39 % / 0.42 % | 0.39 % / 0.43 % | 2026-11-16 |
| 20 tracks, each a synth, an EQ, a compressor and a reverb, playing chords | 0.94 % / 0.52 % | 41.8 % / 11.3 % | 2026-11-16, the last run, on a quiet machine, after the fix below |
| 20 drum samplers, each a beat of a kick, a snare and sixteenth hats | 0.55 % / 0.39 % | 1.75 % / 0.84 % | 2026-11-16 |
| 20 plug-in synths in one helper (the tests' stand-in), playing chords | 1.21 % / 1.03 % | 1.43 % / 1.73 % | 2026-11-16 |

The stopped figure is the song's first seconds after it opens (20 blocks, then 500 timed: 5.2 seconds). The run of
2026-11-16 recorded 7.48 % / 2.61 % for the 20 tracks of synths: each reverb, which nothing had come into, played its two
seconds of tail from silence before it slept (`DeviceRunner` waited for a device's tail whether or not anything had come
in). That was not new: `main` (before the known-bugs round) measured the same, side by side with the branch on
2026-11-16 **while other agents' builds and benchmarks loaded the machine** (each three runs, `windows-profile`):

| 20 tracks of a synth, an EQ, a compressor and a reverb, stopped | 1 thread | 4 threads |
|---|---|---|
| `main` | 7.30, 12.04, 8.50 % | 2.38, 4.61, 3.00 % |
| The known-bugs branch, before the fix | 10.10, 7.32, 7.45 % | 4.04, 2.23, 2.23 % |
| After the fix: a device that has heard nothing since it was reset rests while the song is stopped without waiting for its tail | 1.10, 1.02, 1.17 % | 0.73, 0.55, 0.78 % |

The 1.39 % / 0.50 % that the audit recorded (sections 18 and 9) was measured with an earlier benchmark and reverb. A
stopped song's devices now work no block once their sound has ended, which `tests/PerformanceGateTests.cpp` counts for
each of Phazite's devices (see the gates); after Stop, as a chord ends, each rested after (in the gate, at 48 kHz in
blocks of 256, to a quarter of a second): the Delay 7.5 s (its echoes, then its tail), the Reverb 6.0 s (its decay to
silence, then its tail), the FM synth 3.8 s, the Drum Sampler and the Vinyl (now Age) 2.5 s (its noise's hold), the Phaser (now Motion's mode) 0.8 s,
and every other device 0.5 s. While the song plays, a device still waits for its tail after silence, so that one whose
sound starts within it plays as a render does (`docs/design/engine.md`).

The plug-in synths, stopped and playing, cost the same in `main` and in the branch, side by side on 2026-11-16 (stopped
1.13 to 2.28 % / 0.96 to 1.48 % against 1.15 to 1.23 % / 1.00 to 1.48 %; playing 1.44 to 2.21 % / 1.72 to 1.90 %
against 1.45 to 1.88 % / 1.74 to 1.87 %), under load: what the run of 2026-11-16 recorded above the 0.80 % / 0.79 %
and 1.10 % / 1.15 % of section 10 is not a change of the known-bugs round. No block's work changed on their path: a
plug-in never sleeps (it may play with nothing coming in), and each block is a round trip.

Muted tracks play on (their instruments and effects, for when they are heard again: known bug 78, 2026-11-15), so they
cost what heard ones do; Freeze frees them. Measured side by side on 2026-11-16, `windows-profile`:

| Song | Stopped: 1 thread / 4 | Playing: 1 thread / 4 |
|---|---|---|
| 20 tracks, each a synth, an EQ, a compressor and a reverb, playing chords | 7.48 % / 2.61 % | 42.97 % / 11.92 % |
| The same, every track muted | 7.49 % / 2.31 % | 41.77 % / 11.35 % |
| After the fix above, heard / muted (three runs each, under load) | 1.02 to 1.17 % / 0.55 to 0.78 %; 1.03 to 1.15 % / 0.56 to 0.71 % | 46 to 50 % / 12 to 15 %; 48 to 49 % / 13 to 14 % |

Every path into a sum keeps a ring of what came into it since 2026-11-15, a delay of none too (each block written into
it: two channels of the block's length). The same song heard, measured just before and after, `windows-profile`, **while
other builds ran**: 44.89 % / 18.79 % playing without the rings, 48.34 % / 14.85 % with them: within what varies from
one run to the next; with them, on 2026-11-16 on a quiet machine, 42.97 % / 11.92 %. The rings' memory: 128 KB a ring
at 48 kHz (16,384 samples on two channels), 512 KB at 192 kHz.

The paths from one point of a strip share one ring since 2026-11-15 (its tap: a track's sends after its fader read its
sound before its mute, its way to the master its output), which the strip writes once a block; before, each path had
its own. `Benchmark: 200 tracks each sending to 8 returns` (each track a Synth holding a chord, 8 returns with an EQ
each, one track's 64 samples of latency lining the others up; blocks of 10 ms played back to back), two runs of each,
the ring per path switched back on for the "before" runs, `windows-profile`, 2026-11-15 (the two to be compared with
each other), and the run of 2026-11-16 on a quiet machine:

| | Rings | Their memory, 48 kHz / 192 kHz | Playing at 48 kHz, 1 thread / 4 (mean) | At 192 kHz, 1 thread / 4 (mean) |
|---|---|---|---|---|
| A ring per path | 1,808 | 226.9 MB / 904.9 MB | 139.2 and 140.1 % / 47.6 and 50.0 % | 561.0 and 551.1 % / 200.5 and 182.1 % |
| A ring per tap | 408 | 52.7 MB / 210.2 MB | 145.7 and 131.0 % / 50.3 and 45.5 % | 517.9 and 635.3 % / 165.1 and 206.6 % |
| A ring per tap, 2026-11-16 | 408 | 52.7 MB / 210.2 MB | 96.4 % / 26.4 % | 372.8 % / 101.1 % |

The block's cost is the synths' (within what varies from one run to the next either way); the memory falls by
three quarters. A render keeps no room in its rings, and none for a path with no delay or for what it leaves out
(`tests/PerformanceGateTests.cpp` counts its samples): the stems benchmark below peaked at 138.5 MB for the whole test
process with a ring per path and room in renders, and at 130.8 MB now.

### Benchmark: the benchmark song's stems exported

The benchmark song (`tests/BenchmarkSong.h`) of 20 tracks and 16 beats, its 4 stems at 48 kHz, each a render of one
channel as it reaches the master. A render leaves out what it can't hear (2026-11-15): what doesn't reach the channel,
and a muted track that feeds nothing heard. The two ways measured on 2026-11-15, `windows-profile`, **while other
builds ran**; the last column is the export as it is now, on 2026-11-16 on a quiet machine.

| Song | Each render playing the whole song | Leaving out what it can't hear | Now, 2026-11-16 |
|---|---|---|---|
| As it is | 28.32 s | 13.75 s | 7.91 s |
| A quarter of its tracks muted | 28.44 s | 10.59 s | 5.86 s |

Each stem compiled as its turn comes (known bug 125, 2026-11-16): the export compiled every stem's player and plan on
the message thread before the first started, and held them all until it ended. The message thread's time in the call
that starts the export, and the most the process's memory grew by while it ran, the two builds one after the other as
for the song of 100 tracks below, **while other builds loaded the machine**; "now" is the run of 2026-11-16 on a quiet
machine:

| Song | Before the first stem starts: before / after | Memory's peak, above what it was: before / after | The export: before / after |
|---|---|---|---|
| As it is | 127 ms / 17 ms; now 14.0 ms | 112.5 MB / 32.1 MB; now 22.0 MB | 12.69 s / 10.43 s; now 7.91 s |
| A quarter of its tracks muted | 104 ms / 20 ms; now 13.2 ms | 112.5 MB / 28.7 MB; now 24.4 MB | 8.32 s / 8.23 s; now 5.86 s |

The song has 4 stems (its tracks are in buses): a song of more stems saved more.

| The whole process's CPU while it plays, blocks coming one each block's length | % of a core | From |
|---|---|---|
| 20 empty tracks: four threads / one | 9.4 / 2.3 | 2026-11-16 |
| 20 tracks of a synth, an EQ, a compressor and a reverb, chords: four threads / one | 53.5 / 41.4 | 2026-11-16 |
| The same, every track muted: four threads / one | 59.0 / 46.1 | 2026-11-16 |
| 20 drum samplers, a beat: four threads / one | 12.1 / 3.5 | 2026-11-16 |
| 20 plug-in synths in a helper (Phazite's process alone): one thread / four | 4.7 / 5.1 | 2026-11-16 |

Section 9 of the audit, before the changes that made the devices' song cost more to play (sections 15 and 19), had 7.4
for the 20 empty tracks on four threads and 39.4 / 30.8 for the 20 tracks of synths; section 10, two runs each, 5.1 and
2.7 / 13.3 and 10.2 for the plug-in synths.

### Benchmark: a song of 100 tracks, its blocks at 128 and 512 samples, its plan and an edit

The benchmark song (`tests/BenchmarkSong.h`) of 100 tracks, every one playing all the way through: an instrument on
each, in turn a Synth, an FM synth, a Drum Sampler and a Sampler, each with a part that suits it; an EQ
and a compressor after it, a saturator on every third track and a Motion (a chorus) on every fifth; a send to a reverb from every
track and to a delay from every other; buses of ten, each with a compressor; and automation on every fourth track's
volume and every Synth's cutoff. Ten seconds of blocks at 48 kHz, played one after another on the test's thread as the
audio device's thread plays them. The figure is each block's time as a share of the block's length, 2.67 ms at 128
samples and 10.67 ms at 512: over 100 % is a dropout.

Measured on 2026-11-16 on the PC above, from `windows-profile`, one run, on a quiet machine.

| Blocks of | Threads | Stopped: mean / 99th percentile / most | Playing: mean / 99th percentile / most |
|---|---|---|---|
| 128 samples | 1 | 7.6 % / 12.1 % / 20.8 % | 175.4 % / 253.0 % / 298.3 % |
| 128 samples | 4 | 4.2 % / 23.8 % / 36.3 % | 46.5 % / 65.7 % / 91.5 % |
| 512 samples | 1 | 4.8 % / 7.2 % / 9.2 % | 165.5 % / 196.4 % / 245.5 % |
| 512 samples | 4 | 2.5 % / 4.3 % / 5.2 % | 44.0 % / 54.9 % / 70.6 % |

| The message thread, with 100 tracks | Median | Most |
|---|---|---|
| A plan with nothing changed, given to the engine | 1.44 ms | 1.98 ms |
| A note added, with its new plan | 1.57 ms | 1.85 ms |
| A clip moved, with its new plan | 1.55 ms | 1.69 ms |
| A note added after every track's height changed | 1.54 ms | 1.97 ms |
| A whole compile, as a render's player makes it (every device made) | 85.8 ms | 91.7 ms |
| Save, after the song played and was edited, for a project file of 3,118 KB | 128.3 ms | |
| Save again, nothing changed | 110.6 ms | |

Measured again on 2026-12-01, for the engine's file split by job, the plan's parts kept by the values they were made
from, and eight threads: `main` (`b457de9c`) and the branch with those changes, each from `windows-profile`, built
beside each other and run in turn twice on a quiet machine (both runs given, the mean of a playing block and its 99th
percentile; `main`'s own figures are higher than 2026-11-16's, so compare the two columns with each other):

| Playing, blocks of | Threads | `main`: mean / 99th percentile | The branch: mean / 99th percentile |
|---|---|---|---|
| 128 samples | 1 | 231.5 / 273.8 % and 231.3 / 272.9 % | 232.6 / 279.1 % and 231.6 / 271.8 % |
| 128 samples | 4 | 63.1 / 94.0 % and 63.1 / 94.3 % | 62.3 / 89.2 % and 62.8 / 91.1 % |
| 128 samples | 8 | | 37.2 / 49.6 % and 37.4 / 50.8 % |
| 512 samples | 1 | 216.4 / 244.8 % and 216.4 / 244.9 % | 217.7 / 249.0 % and 216.8 / 247.5 % |
| 512 samples | 4 | 58.8 / 75.1 % and 58.6 / 71.9 % | 58.5 / 75.0 % and 58.7 / 74.7 % |
| 512 samples | 8 | | 34.1 / 43.9 % and 34.4 / 45.0 % |

| The message thread, with 100 tracks (the median) | `main` | The branch |
|---|---|---|
| A plan with nothing changed, given to the engine | 1.45 and 1.46 ms | 1.52 and 1.50 ms |
| A note added, with its new plan | 1.55 and 1.55 ms | 1.61 and 1.57 ms |
| A clip moved, with its new plan | 1.55 and 1.49 ms | 1.59 and 1.57 ms |
| A whole compile, as a render's | 131.6 and 133.7 ms | 132.8 and 132.0 ms |

The engine's blocks cost what they did: its jobs in files of their own changed nothing that runs for a strip or a
sample. A plan costs about 0.05 ms more (4 %): it finds what changed from the song's values (the difference of the
clips' and the notes' areas, each device's value compared) where the listeners' marks told it.

Measured again on 2026-12-08, for a scheduler that was built and not taken (S7.2). The engine's threads take a block's
strips in the plan's order, and one that takes a strip before what it takes in is done spins for it. The scheduler
measured against it takes a strip's task only once those of what it takes in are done: a graph of tasks made with the
plan, a count on each task of what it still waits for, and a lock-free list of the tasks that are ready, which a
thread that ends a task adds to; no thread spins for another's task, and a worker stays in a block until its last task
is taken. The sound is the same to the bit. The two builds, each from `windows-profile`, the scheduler their only
difference, run in turn three times with nothing else running on the PC (no other build or test process before any
run). The mean of a playing block / its 99th percentile, each run's, then the most of all three:

| Playing, blocks of | Threads | In the plan's order: mean / 99th percentile | Once ready: mean / 99th percentile | Most: the plan's order / once ready |
|---|---|---|---|---|
| 128 samples | 1 | 224.6 / 275.2, 220.0 / 265.1 and 218.6 / 256.3 % | 221.3 / 266.3, 218.7 / 256.5 and 218.8 / 259.1 % | 435 / 344 % |
| 128 samples | 4 | 61.0 / 83.5, 62.1 / 84.5 and 63.6 / 88.1 % | 64.7 / 86.4, 65.9 / 101.3 and 64.5 / 88.8 % | 114 / 122 % |
| 128 samples | 8 | 38.8 / 49.2, 36.8 / 46.3 and 35.9 / 44.7 % | 43.2 / 57.3, 41.2 / 55.1 and 40.9 / 55.2 % | 61 / 70 % |
| 512 samples | 1 | 209.8 / 242.7, 210.5 / 240.7 and 211.3 / 244.0 % | 209.4 / 236.1, 210.0 / 238.6 and 210.2 / 242.2 % | 299 / 297 % |
| 512 samples | 4 | 58.2 / 74.7, 56.4 / 70.0 and 55.6 / 69.7 % | 60.7 / 78.6, 60.8 / 78.0 and 59.9 / 79.8 % | 86 / 97 % |
| 512 samples | 8 | 33.0 / 40.6, 32.8 / 39.4 and 33.0 / 41.2 % | 36.0 / 47.3, 36.2 / 47.2 and 35.9 / 46.9 % | 49 / 51 % |

On one thread neither scheduler runs (a block's tasks play in order on the audio thread), so that row shows what varies
from one run to the next: under 3 %.

The same two builds, the same three turns, the song of 100 tracks and a song of a key track that 40 others duck to
(`buildDuckedSong()`: the key a synth with an EQ and a reverb, the 40 each a synth, an EQ and a compressor that listens
to the key, so that at a block's start the key alone can play and the 40 become ready together after it), as an audio
device asks for their blocks (`timeEngineBlocksLive()`: 7,500 blocks of 128 samples, each at its time, on a thread at
the workers' priority). The mean / 99th percentile / most of a block, then how many took longer than the block's
length and how many ended after the next was due:

| Song | Threads | In the plan's order | Once ready |
|---|---|---|---|
| 100 tracks | 4 | 62.6 / 89.7 / 121.4 %, 33, 61; 62.4 / 80.3 / 108.4 %, 9, 15; 62.6 / 83.4 / 113.7 %, 5, 6 | 63.6 / 95.9 / 113.6 %, 41, 66; 63.7 / 86.1 / 117.1 %, 16, 35; 63.6 / 85.4 / 116.1 %, 33, 46 |
| 100 tracks | 8 | 39.5 / 52.9 / 70.0 %, 0, 0; 40.4 / 54.5 / 131.4 %, 1, 1; 40.5 / 54.7 / 79.7 %, 0, 0 | 40.3 / 52.9 / 64.4 %, 0, 0; 40.9 / 54.0 / 64.8 %, 0, 0; 40.9 / 53.4 / 65.7 %, 0, 0 |
| A key and 40 tracks it ducks | 4 | 23.7 / 41.0 / 61.0 %; 23.6 / 40.8 / 63.5 %; 23.7 / 40.6 / 55.5 %; none over | 23.4 / 39.6 / 63.1 %; 23.6 / 40.4 / 66.5 %; 23.8 / 40.4 / 75.1 %; none over |
| A key and 40 tracks it ducks | 8 | 17.7 / 31.1 / 42.5 %; 17.5 / 31.1 / 44.1 %; 16.8 / 29.5 / 50.4 %; none over | 17.4 / 30.7 / 39.9 %; 17.0 / 30.2 / 46.3 %; 16.2 / 27.1 / 32.7 %; none over |

These figures are a little kind: the benchmark's thread spins until each block is due, which keeps its core clocked
up, and nothing runs on the message thread meanwhile.

The whole process's CPU while blocks come one each block's length (% of a core, four threads / one), the same turns:

| Song of 20 tracks | In the plan's order | Once ready |
|---|---|---|
| Empty | 2.0 / 2.0, 6.6 / 3.5 and 6.6 / 1.6 | 5.5 / 2.7, 4.3 / 3.1 and 4.7 / 0.8 |
| Each a synth, an EQ, a compressor and a reverb, chords | 63.6 / 67.6, 59.8 / 64.0 and 74.6 / 59.8 | 55.1 / 64.0, 73.4 / 61.7 and 68.7 / 62.9 |
| The same, every track muted | 80.8 / 63.7, 72.2 / 64.0 and 59.7 / 60.9 | 65.2 / 62.9, 77.3 / 62.1 and 73.4 / 63.3 |
| Each a drum sampler, a beat | 5.9 / 5.1, 3.9 / 4.3 and 2.0 / 2.0 | 10.9 / 3.1, 9.8 / 3.9 and 7.8 / 5.1 |
| Each a plug-in synth in a helper (Phazite's process alone) | 5.5 / 5.5, 4.7 / 5.1 and 16.4 / 6.6 | 14.5 / 5.5, 9.4 / 7.8 and 10.2 / 5.5 |

What the series shows. Taking tasks once they are ready is slower than taking them in the plan's order on every row
of the 100 tracks played back to back: by 4.5 % at 128 samples on four threads (65.0 % of a block against 62.2 %, the
three runs' means), by 12 % on eight (41.8 against 37.2 %), and by 7 and 9 % at 512 samples. As an audio device asks
for the blocks, it ran over the block's length about twice as often on four threads (90 blocks of 22,500 against 47),
was level on eight and on the ducked song (within a point), and its worst block on eight threads was shorter (64 to
66 % against 70 to 131 %). It costs the process about 6 points of a core more while 20 drum samplers play on four
threads; the other rows of the process's CPU differ less between the builds than between two runs of one. So the spin
it removes was never the cost: in these songs a block starts with more strips ready than there are threads, a thread
that takes a bus early spins only for the last of its tracks, and the count and the list that every thread shares cost
more than that. One thread needs about 2.2 times a block of 128 samples for the 100 tracks, so four threads' best is
about 55 % of a block; the plan's order stands 6 to 8 points from it, and neither scheduler has room to spare there.
Room at four threads is a matter of what a track costs, not of scheduling. The plan's order stays.

Measured again on 2026-12-08 against the step's check as the owner set it: no block over its length as an audio
device asks for them, at 128 samples on eight threads and at 512 samples on four. The same benchmark
(`timeEngineBlocksLive()`, the plan's order, `windows-profile`) played 7,500 blocks of 128 samples or 1,875 of 512,
each at its time, in three runs with nothing else running on the PC. The mean / 99th percentile / most of a block,
each run's, back to back and at their times, then how many took longer than the block and how many ended after the
next was due:

| Blocks of | Threads | Back to back | At their times | Over the block's length | Ended after the next was due |
|---|---|---|---|---|---|
| 128 samples | 4 | 63.5 / 98.3 / 131.0, 62.8 / 96.9 / 143.0 and 61.2 / 97.7 / 131.5 % | 61.7 / 81.8 / 114.9, 61.6 / 82.1 / 135.0 and 61.7 / 80.6 / 122.2 % | 5, 8 and 9 of 7,500 | 10, 10 and 14 |
| 128 samples | 8 | 36.2 / 45.4 / 58.0, 36.6 / 46.2 / 53.0 and 36.3 / 45.0 / 60.8 % | 41.5 / 63.0 / 126.0, 40.0 / 51.8 / 68.6 and 40.4 / 54.2 / 77.0 % | 1, 0 and 0 of 7,500 | 1, 0 and 0 |
| 512 samples | 4 | 55.9 / 74.5 / 80.1, 56.0 / 68.8 / 74.4 and 61.9 / 94.6 / 123.9 % | 57.1 / 72.8 / 90.0, 57.2 / 72.5 / 82.7 and 64.7 / 99.6 / 119.0 % | 0, 0 and 18 of 1,875 | 0, 0 and 26 |
| 512 samples | 8 | 33.1 / 40.5 / 42.5, 33.1 / 40.3 / 44.1 and 39.0 / 63.3 / 91.2 % | 35.0 / 47.6 / 57.8, 34.6 / 45.2 / 56.8 and 37.9 / 56.8 / 72.1 % | none | none |

Not met yet. On eight threads at 128 samples one block of 22,500 ran over (126 % of the block, in a run whose 99th
percentile was 63 %). On four at 512 samples none ran over in two runs; the third was slower throughout, back to back
too, and 18 ran over. On four threads at 128 samples the worst blocks take about twice the mean, so a check of no
block over its length needs the mean under half a block.

Measured again on 2026-12-09, after the performance round (the Compressor, the Saturator and the Synth cheaper, the plan
by depth) and with Render Ahead (S7.11: the workers make the sound of the tracks nobody plays ahead of the audio
device's block, into a ring the block reads, `docs/design/engine.md`). The build before the round (`4623f5ba`, which
has no Render Ahead) three times and the round's build nine times, with Render Ahead off and on in each turn, in turns,
with nothing else running on the PC. The mean of a block as an audio device asks for them, the range of the runs'
means, then the blocks over their length in each run (of 7,500 at 128 samples, of 1,875 at 512):

| Blocks of | Threads | Before the round | Render Ahead off | Render Ahead on |
|---|---|---|---|---|
| 128 samples | 4 | 61.5 to 62.6 %; 8, 31 and 7 over | 52.5 to 54.0 %; 0 to 2 over in seven runs | 4.3 to 5.2 %; none over |
| 128 samples | 8 | 38.8 to 39.3 %; none over | 34.2 to 37.0 %; one over in two runs of nine | 7.1 to 7.9 %; none over |
| 512 samples | 4 | 57.0 to 58.5 %; 4, 0 and 0 over | 47.2 to 47.7 %; none over | 3.3 to 3.9 %; none over |
| 512 samples | 8 | 34.2 to 34.5 %; none over | 28.7 to 29.2 %; none over | 4.1 to 4.2 %; none over |

Two of the nine runs at 128 samples on four threads with Render Ahead off were disturbed by something else on the PC
(the worst block 21 times its length) and ran over 84 and 245 times; the row leaves them out. With Render Ahead on, the
block the audio device waits for reads what the workers made between blocks, so its share is the audio thread's own:
its 99th percentile 8 to 11 % at 128 samples on four threads, its worst block 62 %. The work is not less: played back
to back, where there is no time between blocks to make sound ahead, a block takes 52 to 57 % with it on against 50 to
52 % off (128 samples, four threads; 51 to 55 against 46 to 47 % at 512), the rings' copies and the workers'
predictions. With the first synth played live (from the keyboard, so that its track plays at the block's time and the
rest ahead), three runs: 6.5 to 6.6 % of a block, its 99th percentile 12 %, none over; with Render Ahead off 53.0 to
53.3 %, and 5, 0 and 1 over. One thread, back to back, takes 1.83 times a block of 128 samples (2.2 before the round)
and 1.73 times a block of 512 (2.1).

Where the time goes: the 100 tracks played on one thread in blocks of 128 samples while a sampling profiler takes the
playing thread's stack 500 times a second (`Benchmark: where a song of 100 tracks' time goes`, the same build, 20,512
samples inside the engine's block). The share of the song's time inside each device's `process()`, with what it calls,
and that share for one of them, as a share of a block of 128 samples (the song needs 2.2 blocks on one thread):

| Device | How many | Share of the song's time | One of them, of a block |
|---|---|---|---|
| FM synth | 25 | 23.7 % | 2.1 % |
| Compressor | 110 (each track's and each bus's) | 22.7 % | 0.45 % |
| Synth | 25 | 17.4 % | 1.5 % |
| Saturator | 33 | 17.2 % | 1.1 % |
| Sampler | 25 | 7.3 % | 0.64 % |
| EQ | 100 | 2.3 % | 0.05 % |
| Motion | 20 | 1.8 % | 0.20 % |
| Drum Sampler | 25 | 1.0 % | 0.09 % |
| Reverb and Delay, the returns | 1 each | 0.5 and 0.2 % | 1.1 and 0.4 % |

The engine's own work, outside the devices (mixing, sends, faders, meters, taking the strips), is about 3 % of the
song's time. The steps with the most time of their own: the oscillators' sine (`dsp::sineOfPhase()`) 8.5 %, the FM
synth's operators' loop (`runOperators()`) 7.0 % (18.5 % with what it calls), the Sampler's reader
(`dsp::SincReader::read()`) 5.7 %, the filters 4.9 %, and the C library's `powf`, `log`, `floorf` and `log10f`
9.8 % together, called from the compressors' decibels, the Synth's control step and the FM synth's phases among
others.

The same profile of the round's build (2026-12-09, 20,499 samples inside the engine's block; the song 1.83 blocks of
128 samples on one thread): the FM synth 27.6 % of the song's time (2.0 % of a block each), the Synth 19.3 % (1.4 %),
the Compressor 18.0 % (0.30 %), the Saturator 13.1 % (0.73 %), the Sampler 8.6 % (0.63 %), the EQ 2.8 %, Motion
2.0 % and the Drum Sampler 1.3 %. The sine 9.0 % of its own, the FM synth's operators' loop 8.5 % (21.0 % with what it
calls), the Sampler's reader 6.6 %, the filters 4.4 %; of the C library, `log` 2.6 % and `floorf` 2.3 %, `powf` and
`log10f` under 1 % each (that profile's compressors' curves read their levels' decibels with the fast maths, since put
back to `log10f`: [the devices' table](#benchmark-each-devices-cpu-latency-and-time-to-sound)).

A save's parts, by temporary timers on the 40-track song of "saving and opening a big project" (2026-11-16, 1,353 KB):
the song written as text 17 ms, the file written and flushed to the disk 33 ms (`writeWholeFile()`), the copy kept to
compare with 2.5 to 4.8 ms, the backup 1.6 to 2.5 ms, the plug-ins' states stored 1.1 to 1.4 ms. The known-bugs round
added to a save only a test's hook and a debug build's check (`isLetThrough()`, `holdFolder()`); the 128 ms above
against 106 to 113 ms before is the disk's flush, which moves by as much from one save to the next (110.6 ms for the
save after it, nothing changed).

A plan compiles again only what changed (known bug 145, 2026-11-16). Measured from `windows-profile` with the build
before the change and the build after it run one after the other, **while other builds and a ctest run loaded the
machine** (so both are high; compare them with each other); "now" is the run of 2026-11-16 on a quiet machine:

| The message thread, with 100 tracks | Before | After | Now |
|---|---|---|---|
| A plan with nothing changed, given to the engine | 45.3 ms (most 54.4) | 1.95 ms (most 3.2) | 1.44 ms (most 1.98) |
| A note added, with its new plan | 45.5 ms | 2.04 ms | 1.57 ms |
| A clip moved, with its new plan | 46.6 ms | 2.16 ms | 1.55 ms |
| A whole compile, as a render's player makes it (every device made) | 219 ms | 114 ms | 85.8 ms |

Where a compile's time went before, by temporary timers around its parts (a plan with nothing changed, another run under
more load, 97.8 ms in all): reading every device's values from the song again, 93.1 ms, half of it to see whether the
values changed the device's latency and half to set them, each value's parameter name made a `juce::Identifier` from a
string (a lookup in JUCE's pool of names, under a lock); everything else 4.7 ms (the channels and their order 0.5, the
inputs and their delays 1.0, the notes and audio 0.2, the faders, modulation and plug-ins told what moves 0.4,
audibility 0.2, the rings 0.5, the automation 0.1). Now a device's values are read once its channel changed, each name
made once for each kind of device (what made the whole compile twice as fast); a track's notes and audio once its clips
changed; a curve once its points did. What joins the channels is worked out whole each time (2 ms at 100 tracks, under
load).

Measured again after the change's review (the channel marked only for a change of its devices, not of its height, mute
or a plug-in's stored state), the same two builds one after the other under heavier load: a plan with nothing changed
88.5 ms before and 3.2 ms after, a note added 90.5 and 3.4 ms, a clip moved 90.4 and 3.4 ms; and a note added after
every track's height changed, 4.3 ms (before the review it read every device of the song again, as a whole compile
reads them); on a quiet machine on 2026-11-16, 1.54 ms.

What it says of scale:
- **One thread can't play 100 busy tracks:** it takes about 1.8 times each block's length at 128 samples and 1.7
  times at 512 (2026-12-09; 2.2 and 2.1 before the performance round, 2026-12-08). About 55 such tracks are what one
  thread plays.
- **Four threads use about half of each block at 128 samples:** 52.5 to 54 % on average as an audio device asks for
  the blocks, and without Render Ahead 0 to 2 blocks of 7,500 still run over their length in a run (2026-12-09; 61 to
  64 % and 5 to 33 over before the performance round). At 512 samples they play (47 %, none over in nine runs).
- **Render Ahead takes the tracks nobody plays off the audio device's deadline** (S7.11, on by default, 2026-12-09):
  the block it waits for takes 4 to 5 % of its length on four threads at 128 samples, 7 to 8 % on eight, none over in
  nine runs of each, and 6.5 % with a synth played live. It saves no work (played back to back the blocks take a few
  points more), so a song that is past what the threads make in real time is past it still; it removes the misses that
  come from a block's work landing on its own deadline.
- **Eight threads play it 5.5 to 6 times as fast as one** (2026-12-09: 31 to 33 % of a block of 128 samples back to
  back against 183 %, and 3.6 times on four), with one block over its length in two runs of nine without Render Ahead.
- **Scheduling has little left to give:** four threads' best is about 46 % of a block of 128 samples, and tasks taken
  in the plan's order stand about 4 points from it (2026-12-09). A scheduler that takes a task only once what it takes
  in is done was built and measured on 2026-12-08 and was 4 to 12 % slower (its rows above), so tasks are still taken
  in the plan's order, which places the strips by depth since 2026-12-09 (those that take nothing in first: no change
  measured on this song, whose returns already came after every track); taking a depth's longest strips first was
  built and measured the same day and lowered nothing. More room on four threads comes from what a track costs.
- **An edit compiles what it changed** (2026-11-16): at 100 tracks a note added or each step of a drag takes about
  1.5 ms of the message thread, where it took 40 ms, more than two frames, compiling the whole song.

### Benchmark: an everyday edit's block while its paths fade, on the benchmark song

Known bug 167's review: an edit that changes where sound goes while the song plays (here a send taken away, then given
back by Undo, on each of 40 tracks in turn) fades the path that leaves out on the plan played, which plays in place of
the new plan for those samples (never beside it), and the new path fades in by itself. The block in which the edit's
plan is taken, against the ten blocks before each edit, on the benchmark song of 100 tracks (as above) playing at 48
kHz in blocks of 480 on one thread; each a share of the block's 10 ms. Run of 2026-11-16, on a quiet machine.

| 100 tracks, 48 kHz, blocks of 480, one thread | Mean | 99th percentile | From |
|---|---|---|---|
| The blocks around the edits | 166.4 % | 200.6 % | 2026-11-16 |
| The block that takes a send taken away or given back | 167.2 % | 211.3 % | 2026-11-16 |

The edit's block costs what the others do, within what varies from block to block: the fades replace the old plan's
work for their samples rather than add a second plan's. (One thread can't play this song in real time, as the section
above says; the comparison is what matters here.)

### Benchmark: a song of 500 audio clips, its plan and an edit

50 tracks of ten audio clips, each clip a file of its own (a song of recordings), half a second long, in the project's
Audio folder: a clip moved and the tempo changed (which places every clip again), each with its new plan through the
song's session, and a whole compile as a render's player makes it (every file opened). Known bug 124: every plan asked
the disk about each clip's file and made the tempo map several times for each clip. Measured 2026-11-16 as the song of
100 tracks above, the two builds one after the other **while other builds loaded the machine**; "now" is the run of
2026-11-16 on a quiet machine (the median; the most in brackets):

| The message thread, 500 clips of 500 files | Before | After | Now |
|---|---|---|---|
| A clip moved, with its new plan | 52.6 ms | 4.0 ms | 3.38 ms (3.84) |
| The tempo changed, with its new plan | 61.8 ms | 7.5 ms | 5.55 ms (5.91) |
| A whole compile, as a render's | 291 ms | 237 ms | 188 ms (194) |

A track's audio is placed again only once its clips changed (or the tempo, for every track), with one tempo map for
the plan; the disk is asked about a file again only for a track whose clips changed. A whole compile opens every file,
which is most of its time.

Measured again on 2026-12-01 as the song of 100 tracks above (`main` and the branch with the plan's parts kept by their
values, two runs each on a quiet machine, the median): a clip moved 1.80 and 1.78 ms on `main`, 1.80 and 1.77 ms on the
branch; the tempo changed 3.99 and 3.97 ms, and 4.27 and 4.25 ms (each track's kept audio is compared with the tempo
map's value, where one mark said the tempo changed); a whole compile 200 and 199 ms, and 200 and 198 ms.

### Benchmark: a loop's wrap and a jump on a song of 200 tracks

Known bug 85. Measured on 2026-11-16 on the PC above, from `windows-profile`: each figure is a block's time as a share
of a block of 128 samples at 48 kHz (2.67 ms). The figures of the run on a quiet machine are marked "2026-11-16";
the rest were measured the same day **while other agents' builds loaded the machine**.

The wrap's own work, alone (`Benchmark: a loop's wrap's own work`), the median of 50, the way before the change and the
way now each timed in the run of 2026-11-16: the notes sounding at the loop's start found on 200 tracks of 1,024 notes
each (a chord of four on every beat for 256 beats), and a block played from the loop's start by 40 clips of a stereo
file at 44.1 kHz.

| A loop's wrap, its own work | Before | Now |
|---|---|---|
| The notes sounding at its start found on 200 tracks | 8.9 % (a look through every note before it) | 0.5 % (each track's index of them) |
| 40 resampled clips playing their first block from its start | 36.8 % (each resampler started from nothing) | 0.9 % (each one's spare, made ready a little a block) |

A resampled clip's state holds about 276 KB, half of it the spare resampling (two channels of r8brain's filters and
buffers each): 5.5 MB for the spares of the song's 40 clips. A resampler gives nothing out until it has taken 832 samples
of a 44.1 kHz file (18.9 ms of it) at 48 kHz: what a jump's 3 ms of fade can't play through. Made ready all at once in
the fade's first block, as the second round of the review had it, forty of them took that block 46 % more than a steady
one on four threads; so a jump that lands among clips not ready there is held, silent, for whole blocks while each makes
its resampling ready a share of each block (20 ms at most, never waiting for the disk), and then plays as it would have
at once. The jumps of a run (a tenth of a second apart or less, as a drag of the playhead makes them) are held at their
first at most, the rest starting from what is ready as before, so a drag sounds as it did before holds.

The whole song (`Benchmark: a loop's wrap and a jump on a song of 200 tracks`): the benchmark song of 200 tracks with
256 beats of notes, and 40 tracks of those clips, looping two beats near the song's end; and a jump back to the loop's
start in the middle of a round, 20 times. The song is far more than one thread plays in time, and under the load the
blocks around moved by a quarter from run to run, so the loaded figures only show the order of what the wrap and the
jump add; the last two rows are the run of 2026-11-16 on a quiet machine.

| | Threads | Blocks around: median | The wrap's block: mean | A jump's block: mean |
|---|---|---|---|---|
| Before | 1 | 566 % | 744 % (+178) | 1036 % (+470) |
| Before | 4 | 167 % | 224 % (+57) | 281 % (+114) |
| Now, three runs | 1 | 629 to 714 % | 694 to 827 % (+66 to +161) | 731 to 929 % (+80 to +301) |
| Now, three runs | 4 | 163 to 208 % | 186 to 261 % (+23 to +53) | 255 to 295 % (+87 to +107) |
| Now, the rings reset in place, the landing prepared | 1 | 670 % | 718 % (+48) | 639 % (-31) |
| Now, the rings reset in place, the landing prepared | 4 | 182 % | 216 % (+34) | 252 % (+70) |
| Now, the landing held, a jump to half a beat into the loop (the clips not ready there), the most of the 8 blocks after it | 1 | 663 % | 796 % (+133) | 496 % (-167) |
| Now, the landing held, a jump to half a beat into the loop (the clips not ready there), the most of the 8 blocks after it | 4 | 131 % | 156 % (+25) | 152 % (+21) |
| 2026-11-16, as the row above | 1 | 349 % | 411 % (+63) | 377 % (+29) |
| 2026-11-16, as the row above | 4 | 95 % | 106 % (+11) | 105 % (+10) |

The blocks after such a jump, each by itself (a temporary timer in the engine, the means of 20 jumps), in milliseconds of
a 2.67 ms block, on four threads: before the hold, steady 7.53, the fade's first block 8.76 (its 40 clips' resamplers
started there: 2.25 ms of the strips' tasks' time) and the landing 7.89 (the resets of every device: 2.26 ms of the tasks'
time); now steady 6.30, the fade's first 6.74, a block held 3.19 (silent but for the fade's last 16 samples), the landing
5.93, then 4.4 to 4.9 while the spares are made ready again for the loop's start. On one thread, the same shape: steady
22.0, fade 20.2, held 5.6, landing 18.6.

Play, and a jump while the song plays, reset every device and every path's ring, which starts the song from silence
(`Benchmark: each device's reset`, 2026-11-16): a ring's reset writes nothing now, its past silence: 400 rings of a
third of a second at 48 kHz
in 0.1 % of a block, where clearing them, as a reset did before, takes 18.2 %. A device's own reset takes 0.02 % of a
block at most for the instruments, 0.32 % for the delay (its seconds of buffer) and 0.17 % for the reverb, 0.02 % or
less for the rest: which would make about 4 % for the song's 600 devices; measured in the landing block under load,
with what each runner resets of its own, they took 1.7 ms of one thread (64 % of a block; 2.3 to 2.7 ms of the tasks'
time on four, shared by them), and the chase of every track 0.3 ms.

A reset that writes nothing of a delay line was tried and taken back (2026-11-20, the audit of the threads): a line
counted what came in since its reset and read what was older as silence, which took the Delay's reset from 0.35 % of
a block to none and the Reverb's from 0.6 % to none (run with other builds going on the PC, each build twice in turn),
but put a compare on every read of a line: the Reverb went from 0.91 to 1.29 % of a core (its plate from 0.42 to
0.59, its hall from 1.51 to 1.98), the Delay from 0.23 to 0.27, the Compressor from 0.45 to 0.51, the Multiband from
1.44 to 1.67, Motion's chorus of three voices from 0.37 to 0.44. A cost on every sample for as long as a device plays,
against a tenth of one block at Play for ten Delays and ten Reverbs: the lines are cleared whole, as they were. The
EQ's linear phase keeps its own count, which costs nothing for each sample (its history read in two runs, its
partitions summed up to those filled).

The message thread's wait as a new plan keeps each clip's start in its file (`AudioFile::keep()`), while a reading
thread reads a file whose reads take 20 ms each, as a cold read of a slow or busy drive can
(`Benchmark: what the message thread waits for`): before, a median of 25 ms and as long as 1.2 s, as the reading thread
held the file's lock across each read and took it again for the next; now (2026-11-16) a median of 0.002 ms and at
most 0.006 ms, keep() taking a lock of its own that no read holds.

The chase's index of the controllers (`Benchmark: a long take dense with pressure`, 2026-11-16): each controller's
changes a list of places among the events, 4 bytes a change. A take of a minute, ten keys' pressure at 200 values a
second (120,000 values): a note added and the song compiled in 17.3 ms (the median), its sequence holding 3.2 MB; five
minutes at the bound a take keeps to (a thousand values a second for each key, 3 million): the sequence made in 196 ms,
holding 80 MB, of which 72 MB are the events themselves. The chase at a wrap on a track of sixty controllers with 2,000
changes each and ten keys' pressure: 0.037 % of a block of 128 at 48 kHz.

### Benchmark: saving and opening a big project

| A song of 40 tracks and 10,240 notes, of Phazite's own devices | Time | From |
|---|---|---|
| Save, for a project file of 1,353 KB | 48.1 ms | 2026-11-16, the last run, on a quiet machine |
| Save again | 54.6 ms | 2026-11-16, the last run, on a quiet machine |
| Autosave | 39.8 ms | 2026-11-16, the last run, on a quiet machine |
| Open | 47.9 ms | 2026-11-16, the last run, on a quiet machine (62.6 ms before that day's fix) |

Open took 28 ms when the audit measured it (section 12, 2026-11-04). Since then the project file holds each property
on a line of its own (2026-11-09: 1,353 KB for this song), whose parse by JUCE (`juce::XmlDocument`) and the tree made
of it take about 27 ms of the open alone, and the loader's checks (`makeConsistent()`) grew with the format audit
(2026-11-09) and the known-bugs round (numbers held as Phazite writes them, switches and IDs, exponents; known bugs 170
and 179). Those checks took 28 ms of the 62.6 ms; on 2026-11-16 their waste was taken out, every check kept: a type
looked up by its name's text in every walk (now by its pooled pointer), a list of each element's properties copied to
find the few that name an ID, a set's node for each note's ID and each element's keys, every row of the tables scanned
for each element, a copy of each number's text to read it, and each number written as text to see whether its file
wrote it as Phazite would (now told from the text itself, for the forms Phazite writes: `isPlainlyAsWritten()`), and a
second count of the song's IDs. Before and after, the two builds run in turns three times on the busy machine:

| | Before | After |
|---|---|---|
| Open, 40 tracks | 63.9 to 107.4 ms | 53.7 to 102.9 ms |
| `makeConsistent()` of 100,000 notes, the median of 5 | 372.6 to 478.1 ms | 189.4 to 224.2 ms |
$1
On a quiet machine, the last run of 2026-11-16: Open 47.9 ms, `makeConsistent()` 179.1 ms, `joinSong()` 526.5 ms.

What was left of an open then was JUCE's parse and tree (about half), the checks' walks of every element (each a few
properties looked up and read), and the song's first plan. Since 2026-11-28 the text is read by Phazite's own reader
into a Document, with no tree: Open 21.4 ms (the table of that day, under the piano roll's benchmark below).

### Benchmark: what a branch switch and a merge spend on the message thread, by part

The 32-track benchmark song of 64 beats, `windows-profile` (known bug 126): before, three runs, measured 2026-11-15;
after, the run of 2026-11-16 (the switch back to the first branch in brackets). Before, both commands read their songs,
split the song left and worked the merge out on the message thread, in the call; now they read and work out on the
history's thread, and the message thread is kept by the call and by the message that takes what was read in (the song
made the other branch's, its plan compiled; the merge's list shown).

| | Before: the call | After: the call | After: the longest message after it | After: the whole, start to end |
|---|---|---|---|---|
| A branch switch | 280 to 310 ms | 1.1 ms (1.2) | 78.0 ms (79.4) | 212.7 ms (197.7) |
| The start of a merge | 208 to 225 ms | 1.3 ms | 4.3 ms | 175.9 ms |
| Songs read, and split, on the message thread (switch, merge) | 2, 2 | 0, 0 | | |

A commit's song read, which now passes the loader's checks as it is joined (`joinSong()`), takes 53 ms on its thread
(2026-11-16; 61 to 80 ms before the checks, 2026-11-15); the song split into pieces 14 ms (33 to 37 ms before). What
still runs on the message thread of a DAWproject import as a branch: the commit's song made a song of its own
(`makeSong()`, which belongs there) with what came back taken in, its audio copied out of the file
(`takeDawProject()`): 22 ms for the song made (2026-11-16), plus the copy, which depends on the file.

The same loader on a song of 100,000 notes (`Benchmark: a song of 100,000 notes made consistent as it opens`,
2026-11-16, the median of 5): `makeConsistent()` 341.6 ms, `joinSong()` 698.7 ms on the quiet machine; 189 to 224 ms and
524 to 676 ms after that day's fix, on a busy one (where the build before it took 373 to 478 and 713 to 882 ms; "saving
and opening a big project" above).

### Benchmark: the versions' changes on a song of 100 tracks, worked out of the songs' values

The 100-track benchmark song of 64 beats, a version saved, then 20 edits (a note added to a clip each), `windows-profile`
(`Benchmark: the versions' changes on a song of 100 tracks`), 2026-12-07. The build before the change and the build
after it run in turns, three times each, each run started only once no build and no other test program ran on the PC
(the CPU's load as each started: 17% for the first, 1 to 5% after); the median of each run's median, the runs' range in
brackets. Before, the history and the changes' worker compared the song with its version as trees of the file's form;
now they compare the two songs' states (`SongDiff.h`), the version's read into a state on the history's thread once, and
the parts the song shares with the state its version was saved from skipped by their identity.

| 100 tracks, the versions' changes | Before | After |
|---|---|---|
| The message thread's work for an edit (the song's state taken and handed over) | 0.00 ms | 0.00 ms |
| Until the changes are in, worked out on the history's thread | 187.0 ms (185.8 to 187.6) | 187.0 ms (186.8 to 187.1) |
| The whole song compared as trees, its tree written | 67.7 ms (63.4 to 71.7) | 65.3 ms (63.9 to 65.9) |
| The whole song compared as values, two states that share nothing (a version read as a state) | | 1.51 ms (1.47 to 1.53) |
| The song's state compared with the state its version was saved from, after the 20 edits | | 0.21 ms (0.20 to 0.21) |

Until the changes are in is the history's tick (a round of the changes no sooner than 3/4 of its 250 ms after the one
before it), not the comparison. The comparison itself fell from the trees' 65 ms to 1.5 ms where the two states share
nothing and to 0.2 ms where they share what the edits didn't touch. The performance gates count what is compared, in
every ctest run (`tests/PerformanceGateTests.cpp`): the whole song against its version 3,910 elements before, 1,752
entries after; a note added 270, 66; a plug-in's own change 76, 0.

### Benchmark: a version of a song of 100 tracks saved, and saved again after one small edit

The 100-track benchmark song of 64 beats, `windows-profile` (`Benchmark: a version of a song of 100 tracks saved`),
2026-12-07, on a loaded machine (other builds ran through most runs; the CPU's load as each started 8 to 70%). The build
before the change (the song's tree written from its state, then cut) and the build after it (the pieces cut from the state
as it is written, a clip that didn't change since the last split given its pieces again) in turns: five runs before, three
after; the median of each run's median of 5, the runs' range in brackets.

| 100 tracks, a version saved | Before | After |
|---|---|---|
| The song cut into its pieces, cold (before: its tree written, then cut) | 57.5 ms (51.0 to 62.5) | 24.9 ms (23.5 to 39.3) |
| ... the tree alone cut, already written | 41.7 ms (37.7 to 45.4) | |
| ... after one note added (after: what the split before kept given again) | 52.8 ms (49.2 to 60.0) | 3.7 ms (3.1 to 4.7) |
| Save Version after one note added, to its end | 102.4 ms (90.6 to 117.7) | 66.6 ms (62.5 to 94.5) |
| A branch switch's split of the 32-track song (`what a branch switch and a merge spend`) | 17.3 ms (15.6 to 27.6) | 8.1 ms (7.7 to 8.4) |

What is left of Save Version after a small edit is the rest of its work: the song's tree still written whole for the audio
files it names and the version it grows from, its tracks, devices and curves cut and named again (only clips are given again),
and the pieces written. The switch and the merge as a whole, and a commit's song read, are as they were (their ranges overlap).

### Benchmark: a merge's list and Merge's merge, as trees and as states

The merge's list (worked out on the history's thread while the window shows "Reading ... to merge it") and Merge's merge
(on the message thread), `windows-debug` (`Benchmark: a merge's list and Merge's merge`), 2026-12-07, on a loaded machine
(other builds and tests ran), so the times are rough; allocations, then the shortest of three runs. Two songs: the speed
gate's (4 tracks of 8 beats) and one of 2,000 MIDI clips of 8 notes on 20 tracks, each line changing a track's volume (and
a note, in the large one). The tree form is how the versions merged before they merged states; the first values form read the
states, wrote the three songs and merged them whole for the list, and wrote and merged them again for Merge; now the list
writes the three once and finds the clashes alone, and Merge merges the same written songs and reads its song.

| | The list: tree form | The list: values, first | The list: now | Merge: tree form | Merge: values, first | Merge: now |
|---|---|---|---|---|---|---|
| The speed gate's song | 5,789, 9.7 ms | 11,875, 23.7 ms | 11,089, 24.7 ms | 6,360, 12.2 ms | 10,735, 20.5 ms | 7,115, 11.5 ms |
| 2,000 MIDI clips with notes | 356,374, 836 ms | 1,076,462, 2,740 ms | 1,010,032, 2,233 ms | 416,738, 985 ms | 955,736, 2,078 ms | 486,456, 1,086 ms |

Now's list on the large song, by its parts: the two states read of the store's trees 120,726 allocations, 427 ms; the three
songs written 469,280, 815 ms; the clashes found 420,026, 675 ms. Merge is back near the tree form's cost. The list costs about
three times the tree form's, because the versions still keep trees: each state is read from a tree and the three songs are
written again as trees for the merge. The last piece of the trees' cleanout, where the store gives states, takes that away.
The gate (`tests/PerformanceGateTests.cpp`) counts what is written: the list each song once, Merge none.

After the versions kept no tree (the same benchmark, `windows-debug`, 2026-12-07, loaded machine): the list reads the
parting's and the other line's songs as the history does, each version's pieces joined as a Document and read into a state
(`SongPieces.h`: `joinSongInPart()`), where it joined them, wrote a tree (`VersionStore::readSong()`) and read the state from
that tree. The rows above measured the list from the joined trees, which left the join out; the benchmark now measures the
reads both ways, from the pieces:

| | The two songs read: as trees, then states (before) | As states (now) | The list now, whole | Merge now |
|---|---|---|---|---|
| The speed gate's song | 6,969, 27.0 ms | 5,073, 28.2 ms | 15,024, 38.1 ms | 7,115, 11.3 ms |
| 2,000 MIDI clips with notes | 611,670, 2,945 ms | 402,334, 2,124 ms | 1,291,642, 3,666 ms | 486,456, 1,007 ms |

On the large song the list's reads allocate a third less and take about 0.8 s less; with the reads counted, the list was
about 1,500,978 allocations (611,670 + 469,280 + 420,028) and is 1,291,642. Merge is as it was (it reads nothing). What is
left of the list's cost is the three songs written as the model's trees for the merge and the clashes found in them.

### Benchmark: rendering audio clips stretched and pitched

| A clip of stereo sound | Rendered in | Times as fast as it plays | From |
|---|---|---|---|
| 8 s, stretched from 120 to 100 BPM | 910 ms | 8.8 | 2026-11-16 |
| 8 s, pitched up 3 semitones | 979 ms | 8.2 | 2026-11-16 |
| 60 s, stretched from 120 to 100 BPM | 6,763 ms | 8.9 | 2026-11-16 |
| 60 s, pitched up 3 semitones | 7,158 ms | 8.4 | 2026-11-16 |

### Benchmark: audio clips of files at another rate than the engine's

A clip of a file at another sample rate, resampled as it plays on a 48 kHz engine; the figure is for one stereo clip
of 64 playing at once.

| File | % of a core, a clip | From |
|---|---|---|
| 48 kHz, as the engine's (nothing resampled) | 0.002 | 2026-11-16 |
| 44.1 kHz | 0.226 | 2026-11-16 |
| 96 kHz | 0.163 | 2026-11-16 |

### Benchmark: a loop previewed in time, until it can start

Four bars, stretched from 120 to 100 BPM: ready to start in 99.5 to 104.4 ms, and all of it made in 999 to 1,008 ms
(three tries, 2026-11-16).

### Benchmark: the UI's work on a big song

The message thread's work on a song of 16 tracks, 256 clips and 16,384 notes, in the whole window.

| What | Time | From |
|---|---|---|
| A parameter's change, as the views handle it | 0.03 ms | 2026-11-16 |
| The whole window painted, its first paint | 20.7 ms | 2026-11-16 |
| The whole window painted, its second paint | 7.2 ms | 16 |
| An 11-pixel column of the window, as a playhead repaints it | 0.79 ms | 2026-11-16 |
| ... of the playlist / of the piano roll | 0.23 / 0.15 ms | 2026-11-16 |
| The check for unsaved changes after a notification that changes nothing: the first / the mean of 100 | 0.01 / 0.00 ms | 2026-11-16, after the fix |
| ... after a note added and taken back (its clip compared) | 0.04 ms | 2026-11-16, after the fix |
| ... after a track moved and moved back (every track compared) | 8.29 ms | 2026-11-16, the last run, on a quiet machine |
| Save | 79.7 ms | 2026-11-16, the last run, on a quiet machine |
| Autosave, on the message thread | 3.9 ms | 2026-11-16, the last run, on a quiet machine |
| A note moved a step, with what follows | 3.62 ms | 2026-11-16, the last run, on a quiet machine |

The note's row moves by 2 ms from run to run of one build. Save, which took 103 ms in section 12 and 145 ms in section
16, took 91.2 ms and then 79.7 ms in the two runs of 2026-11-16.

The check for unsaved changes (the title's star and Auto Save ask it after every notification) took 22 ms in the run
of 2026-11-16, 0.78 ms in section 7. Two causes, both older than the known-bugs round: since the versions came
(2026-11-04), the comparison with the saved copy writes every value of both as text to compare them (`isSameValue()`,
`src/model/base/SongText.cpp`), a `juce::String` each; and any notification on a track compared every track, as the
song's element it is in is the track list. Now the values are compared without making text (the same text is still
what decides), and a property that notified is compared alone, an element whose elements changed whole, each at its
place in the saved copy; past 64 notifications at once, the track each is in. Before and after, the two builds run in
turns three times on the busy machine:

| The check for unsaved changes | Before | After |
|---|---|---|
| After a notification that changes nothing: the first / the mean of 100 | 22.1 to 34.4 / 24.5 to 27.6 ms | 0.01 to 0.02 / 0.00 ms |
| After a track moved and moved back, every track compared | 21.2 to 35.6 ms | 8.1 to 9.9 ms |

### Benchmark: frosted glass behind popups over a big song

What a popup's glass costs over the song above, at 100 %: taking what is behind it once as it opens or moves, and each
paint of the glass after that.

| A popup | Taken as it opens | The glass painted | From |
|---|---|---|---|
| A tooltip, 220 x 30 | 0.49 ms | 1.35 ms | 2026-11-16 |
| A menu, 220 x 320 | 1.94 ms | 0.85 ms | 2026-11-16 |
| The command search, 530 x 480 | 5.30 ms | 1.17 ms | 2026-11-16 |

Section 14 of the audit had 0.33 / 1.13 ms, 1.73 / 0.69 ms and 4.71 / 1.08 ms. Nothing of the known-bugs round is in
a popup's glass; the build before the round's last fixes and the build after them, run in turns on a busy machine
(2026-11-16), both took 0.62 to 0.73 ms for the tooltip: the machine's load, not a change.

### Benchmark: scrolling and zooming a big song

The playlist with 100 tracks, 2,400 clips and 38,400 notes, in the whole window.

| What | The message thread's work | From |
|---|---|---|
| A wheel notch, scrolling down / up | 0.39 / 0.36 ms | 2026-11-16 |
| Shift and a wheel notch, scrolling in time | 0.59 ms | 2026-11-16 |
| Ctrl and a wheel notch, zooming in / out | 0.67 / 0.66 ms | 2026-11-16 |
| The mouse moved a pixel over the tracks | 0.13 ms | 2026-11-16 |
| The mouse moved from one half of a clip to the other | 0.18 ms | 2026-11-16 |
| A clip moved a beat, as each step of a drag moves it | 2.43 ms | 2026-11-16 |
| The playlist painted, after each of the above | 1.17 to 2.00 ms; 3.21 ms after the clip's move | 2026-11-16 |
| Clip components in the playlist | 12, those in view | 2026-11-16 |

Section 12 of the audit had 0.27 ms for a wheel notch, 0.53 ms for a zoom, 8 clip components. The clip's move took 3.2
to 3.3 ms in section 12 (0.8 ms of it the new plan and 1.5 ms the playlist's work) and 8.1 ms in section 16; 2.43 ms on
2026-11-16, since a plan compiles again only what an edit changed.

What a wheel notch costs (a sampling of the message thread over 300 notches, 2026-11-16): about half is the playlist
placing its clips (`layOutClips()`, which works out the bounds of every clip of the song, 2,400 here, to find those in
view), a quarter the mouse's move that follows the scroll (`getClipAt()`, which looks through every clip too), and a
tenth the track headers made and deleted as their rows come into and leave the view, which the mixer and playlist's
change of the known-bugs round brought (only what is in view is made, with one row more at either end, which the Tab
key goes on to: the 12 clip components here, 8 before). That tenth is the price of the playlist of 200 tracks making 19
headers rather than 200; the rest is older, and grows with the song's clips (in the backlog).

### Benchmark: the mixer of 200 tracks

200 tracks, each with a synth and an EQ, in a mixer 1600 pixels wide (about a dozen strips in view). The song's plans
aren't compiled (its session is lent, as to a render), so that the times are the mixer's work alone; a strip shows a
change at its next tick, about eight times a second (7.5: every fourth tick of the displays' ticker, since 2026-12-01).
Measured on 2026-11-15 from `windows-profile` on the PC above, **while
other builds loaded the machine**, before and after the fix of known bugs 127 and 144 (only the strips in view, and
only the changed channel's brought up to date). "Now" is the run of 2026-11-16 on a quiet machine, and the last column
the run of 2026-12-01 on a quiet machine (twice; both where they differ), after the layer audit's work on the mixer
(its strips', sends' and device lists' components kept across changes) and with the strips on the displays' ticker.

| What | Before | After | Now | 2026-12-01 |
|---|---|---|---|---|
| Opened: its strips made and laid out | 546 ms | 16.5 to 16.8 ms | 5.6 ms | 1.5 / 2.0 ms |
| Strips made / components | 200 / 6,025 | 13 / 415 | 13 / 415 | 13 / 415 |
| At rest: a tick of the strips, eight a second | 42.7 ms | 1.5 ms | 0.83 ms | 0.01 ms |
| A device added to a track in view: the change heard / shown at the next tick | 0.20 / 84.4 ms | 0.25 / 0.5 to 4.2 ms | 0.41 / 0.58 ms | 0.28 / 0.10 ms |
| A device added to a track out of view: the same | 0.24 / 171 ms | 0.29 to 0.68 / 0.9 to 2.0 ms | 0.35 / 0.28 ms | 0.26 to 0.29 / 0.03 ms |
| A fader's drag: a step / the next tick | 19.7 / 18.1 ms | 0.10 to 0.63 / 1.1 to 2.5 ms | 0.76 / 0.11 ms | 0.03 / 0.02 ms |
| Scrolled a strip sideways | 0.02 ms | 1.6 to 2.7 ms, a strip made as it comes into view | 0.72 ms | 0.11 ms |
| The scroll bar's thumb dragged end to end in 60 events: each event / the worst | | 6.9 / 11.1 ms; 9.2 / 33.7 ms under a heavier load | 4.85 / 10.68 ms | 0.25 to 0.38 / 0.46 to 0.74 ms |
| ... each event with what it left for the next turns of the message loop | | 9.7 ms; 18.4 ms under the heavier load | 5.00 ms | 0.27 to 0.41 ms |

What is left of a tick, about 0.06 ms a strip, is the model's lookups of each strip's values by ID (known bug 122).

The run of 2026-12-01 times a tick itself (every strip in view looks again, `DisplayTicker::tickNow()`), where the runs
before it timed 130 ms of the message loop with the strips' own timers in it. Measured that older way on the same day,
the build before the strips moved to the ticker took 0.15 ms for a tick at rest, 0.20 ms to show a device added in
view, 0.30 ms for a fader's step, and the same as the last column for the thumb's drag: so what the thumb's drag
gained since 2026-11-16 came before the ticker (from the work between the two runs, not traced to one change), and
the tick's and the fader's rows are in part the tick timed alone. The opening differs from run to run by what the
process has already loaded (36 ms in that build's one run).

A device added in view and a fader's step move from run to run more than "after" and "now" differ: the builds before
and after the round's last fixes, run in turns on a busy machine (2026-11-16), took 0.21 to 0.99 ms for the device
added in view and 0.37 to 0.94 ms for the fader's step, either build.

The thumb's drag was measured after the review's round (2026-11-15), whose first version made every strip a jump brought
into view, and deleted every one it took out, at once: 10.5 ms an event and 24 to 34 ms at the worst, over a frame. A jump
now makes and deletes what 6 ms of a frame can bear (two strips at least), the rest at the next turns of the message
loop; a strip also reads its channel once as it is made (twice before). Under load the two strips it always makes can
take a frame by themselves.

### Benchmark: the playlist of 200 tracks and 4,800 clips

200 tracks, each with 24 clips of 4 bars and 16 notes (4,800 clips, 76,800 notes), in a playlist 1600 by 900 pixels,
its plans not compiled, as above. Before and after measured the same day, the same way, **under load**; "now" is the
run of 2026-11-16 on a quiet machine.

| What | Before | After | Now |
|---|---|---|---|
| A note added to a clip in view: the work / asked to repaint | 306 ms / 1400 x 900 px | 2.9 to 3.0 ms / the clip, 384 x 47 px | 1.37 ms / 384 x 47 px |
| A note added to a clip out of view | 302 ms / 1400 x 900 px | 3.5 to 3.7 ms / nothing | 1.34 ms / nothing |
| A clip moved a beat, as a drag's step moves it | 294 ms / 1400 x 900 px | 3.5 to 3.9 ms / its row's part and the overview, 1400 x 184 px | 1.42 ms / 1400 x 184 px |
| A wheel notch, scrolling down / up | 9.1 / 1.3 ms | 7.3 to 7.5 / 1.0 ms | 4.52 / 0.64 ms |
| A track renamed | 326 ms | 130 ms | 13.3 ms |
| A track added at the end | 384 ms | 162 ms | 16.7 ms |
| Headers / clip components / components | 200 / 72 / 1,506 | 19 / 72 / 239 | 19 / 72 / 239 |
| The rows' scroll bar's thumb dragged top to bottom in 60 events: each event / the worst | | 4.5 / 7.9 ms; 6.1 / 17.0 ms under a heavier load | 0.77 / 0.98 ms |
| ... each event with what it left for the next turns of the message loop | | 23.8 ms; 141 ms under the heavier load | 9.28 ms |

What was left of a track renamed or added, after the change, was the playlist reading every clip again (`getClips()`,
about 0.6 ms a track of 24 clips, 122 ms for the 200), which was the model's lookups (known bug 122): a clip's
information looked its track up by ID, and an audio clip itself three times. The song's index (below) took
`getClips()` for the 200 tracks to 5.5 ms. A clip moved still reads its own track's clips again.

A jump of the rows (the thumb dragged) makes the headers, automation lanes and clips that come into view as 6 ms of a
frame can bear (four at least), the rest at the next turns of the message loop: before, the first version made them all
at once, 16 ms an event and up to 230 ms. What it leaves is mostly the clips' notes read from the song
(`getNoteShapes()`: about 0.45 ms a clip of 16 notes before the song's index, 0.0025 ms with it).

### Benchmark: a song scrolling continuously as it plays, each frame painted as the window paints it

600 frames of the example song House Groove at 22 pixels a beat and 1920 x 1080, painted through Direct2D.

| Each frame | Mean / 95th percentile | From |
|---|---|---|
| Its work: the song's position shown, and what that posts | 0.12 / 0.28 ms (0.38 / 0.55 ms until the scroll bar kept the content's end it had, the same day) | 2026-11-16 |
| Its paint | 4.46 / 4.81 ms | 2026-11-16 |
| ... of which the lanes, with their clips and automation lanes | 1.23 / 1.39 ms | 2026-11-16 |
| ... of which the MIDI clips | 0.48 / 0.61 ms | 2026-11-16 |
| ... of which the audio clips | 0.35 / 0.49 ms | 2026-11-16 |
| ... of which the ruler, the sections' strip and the chord lane | 0.68 / 0.75 ms | 2026-11-16 |
| The first frame's paint, which makes the clips' pictures | 36.3 ms | 2026-11-16 |
| Frames whose work and paint took more than half a frame (8 ms) | 2 of 600, the first among them | 2026-11-16 |

### Benchmark: a frame of the window in each look and mode, painted as the window paints it

The three looks, each dark and light, switched as Settings switches them, in the example song House Groove
(`tests/LookFrames.h`), each frame painted as the window paints it and the window's paint timed apart from the image's
end: the song scrolling continuously as it plays at 22 pixels a beat, the window given the display's frames as the
app's window is, each frame what it asked to repaint (the time line, the piano roll's playhead, and the top bar's
position and time as they change), at 3440 x 1440 at 180 Hz and at 1920 x 1080 at 60 Hz; and the whole window at
once (as a theme switch or a window brought back repaints it) in the Mix layout, the mixer over the Devices view
showing the lead's Synth. It measures once the clips' waveforms have every level they will have and the library's
walk of the sounds has ended. The looks take turns, in three rounds, each run after four frames that warm it up: 150
frames of each look scrolling, 36 of the whole window (the median of an even count is the mean of the middle two).
Three runs on 2026-12-13, `windows-profile`, on the PC above, every frame drawn by Direct2D on its GeForce GTX 1080
(each of the benchmark's tables names what drew it), nothing else running; each cell gives the least and the most of
the three runs.

| The song scrolling, 150 frames | 3440 x 1440: median / 95th percentile | Against Classic's in its mode | 1920 x 1080: median / 95th percentile | Against Classic's in its mode |
|---|---|---|---|---|
| Classic, dark | 2.56 to 2.57 / 3.08 to 3.44 ms | 1 | 1.58 to 1.67 / 2.05 to 2.26 ms | 1 |
| Porcelain, dark | 2.48 to 2.56 / 2.99 to 3.09 ms | 0.96 to 1.00 / 0.87 to 0.97 | 1.55 to 1.57 / 1.92 to 2.04 ms | 0.93 to 0.99 / 0.85 to 0.99 |
| Slate, dark | 2.51 to 2.53 / 2.88 to 2.97 ms | 0.97 to 0.99 / 0.85 to 0.94 | 1.56 to 1.59 / 1.96 to 2.25 ms | 0.94 to 0.99 / 0.92 to 1.10 |
| Classic, light | 2.52 to 2.56 / 2.88 to 3.39 ms | 1 | 1.53 to 1.56 / 1.89 to 2.06 ms | 1 |
| Porcelain, light | 2.51 to 2.53 / 3.00 to 3.12 ms | 0.98 to 1.00 / 0.92 to 1.04 | 1.55 to 1.56 / 1.91 to 2.09 ms | 1.00 to 1.01 / 1.00 to 1.02 |
| Slate, light | 2.53 to 2.56 / 3.17 to 3.32 ms | 0.99 to 1.02 / 0.95 to 1.10 | 1.56 to 1.64 / 2.00 to 2.30 ms | 1.02 to 1.06 / 0.99 to 1.20 |

| The whole window, 36 frames | 3440 x 1440: median / 95th percentile | Against Classic's in its mode | 1920 x 1080: median / 95th percentile | Against Classic's in its mode |
|---|---|---|---|---|
| Classic, dark | 17.0 to 17.2 / 17.6 to 17.7 ms | 1 | 10.7 to 10.8 / 11.0 to 11.9 ms | 1 |
| Porcelain, dark | 19.3 to 19.6 / 19.9 to 20.7 ms | 1.14 to 1.15 / 1.13 to 1.18 | 12.9 / 13.4 to 14.0 ms | 1.20 to 1.21 / 1.14 to 1.25 |
| Slate, dark | 19.8 to 20.0 / 20.6 to 21.4 ms | 1.17 to 1.18 / 1.17 to 1.21 | 13.2 / 13.8 to 14.1 ms | 1.23 to 1.24 / 1.16 to 1.26 |
| Classic, light | 17.1 to 17.2 / 18.7 to 21.0 ms | 1 | 10.8 to 11.0 / 11.4 to 13.8 ms | 1 |
| Porcelain, light | 20.9 to 21.1 / 21.9 to 22.4 ms | 1.21 to 1.22 / 1.07 to 1.18 | 14.2 / 14.9 to 15.4 ms | 1.29 to 1.32 / 1.11 to 1.31 |
| Slate, light | 19.4 to 19.8 / 20.1 to 20.3 ms | 1.14 to 1.15 / 0.96 to 1.08 | 12.9 to 13.2 / 13.9 to 16.0 ms | 1.20 to 1.21 / 1.01 to 1.40 |

Once warm, no look made anything it keeps (outlines, knobs' pictures, shadows, glows) in any frame measured. With the
image's end (Direct2D's EndDraw, as a window's frame ends, and JUCE's copy of the image back to memory, which a
window's frame doesn't do) a frame took 4.2 to 4.5 ms scrolling at 1920 x 1080 and 8.4 to 8.9 ms at 3440 x 1440, and
the whole window 3.2 to 6.6 ms more than its paint, alike in every look. Earlier runs that day, before the frames were
given the display's frames and waited for the waveforms and the library's walk, took six times as long, their image's
end 33 to 132 ms a frame, and their figures moved from run to run by up to a fifth; these move by a few hundredths.
Each run takes about 35 seconds.

Scrolling, the looks cost what Classic does (0.93 to 1.06 times its median): the time line's clips, lanes, ruler and
chord lane are drawn alike in all three, and the top bar's position and time, which the looks draw on displays of
their own, repaint a few times a second, 0.02 ms a frame. The whole window costs Porcelain and Slate 14 to 32 % more
than Classic (the gate's median of ten runs: 1.21 to 1.32), where they draw keys, knobs and faders of their own.
Where that goes, sampled at 1920 x 1080 earlier that day (150 frames of each theme, a sample every 0.2 ms, the samples
inside the components' paints), and in the benchmark's breakdown by kind at 3440 x 1440:
- their keys, tiles, fields and faders' thumbs are filled paths (each outline kept, but Direct2D makes a path geometry
  of it afresh at every fill, and tessellates it): 19 to 27 samples a frame in `Direct2DGraphicsContext::fillPath`
  against Classic's 3, whose keys are rounded rectangles Direct2D draws as they are; their knobs stroke more arcs
  (stroked paths in the knobs: 20 in Porcelain's dark mode and 30 in Slate's against Classic's 11);
- Direct2D puts off much of that drawing and does it where it must, as a clip is taken back or text is drawn, so part
  of the paths' cost lands outside the looks' code: in Porcelain's light mode 17 samples a frame where clips are taken
  back, against Classic's 0.5 (the breakdown: 5.9 to 6.2 ms between the components' paints at 3440 x 1440 against
  Classic's 2.3 to 2.5 ms), and in Porcelain's dark mode in the fader scales' and strips' text (13 samples against
  0.6);
- Porcelain's light panels' shadows, nine pieces each drawn through an image of their alpha (Direct2D pushes a layer
  for each): left out (a switch for the measurement, not kept) Porcelain's light whole window at 1920 x 1080 took
  17.7 ms instead of 18.6 ms, 1.25 times Classic's instead of 1.34, in a run each;
- Slate's lights and glows drawn the same way, through an image of their alpha: about 5 samples a frame; and its
  synth's table and envelope views' lines drawn with a thickness, 1.1 and 1.0 ms a frame against 0.1 in its light
  mode at 3440 x 1440.

Classic's whole window took 92 samples a frame (dark) and 90 (light), Porcelain's 110 and 113, Slate's 115 and
114. Drawing a key as Direct2D's own rounded rectangle where its outline is one, or keeping a key's fill as a picture
as the knobs' are, would take most of the paths' share; a Direct2D geometry kept from frame to frame is JUCE's to
offer. On Windows the whole window in Porcelain's light mode painted into a JUCE software image took 143 ms against
Classic's 21 ms (an earlier run of the benchmark had that scene), most likely for the shadows' pieces, which are
Direct2D images that a software paint reads back; the window doesn't pay it, nor Linux, where the platform's images
are the software renderer's.

On 2026-12-17 the looks drew what that sampling found the dearest another way, a step at a time, each measured alone:
a key, a tile, a field, a fader's thumb and a selected header's wash whose outline is a plain rounded rectangle (its four
corners round, not joined to a neighbour) or an ellipse is filled and edged as Direct2D's own shape, and a stone key's
and a thumb's light along the top as that shape cut to its first row (Porcelain's keys' corners became quarter circles
for it, no rounder than its continuous ones were at their size, within a tenth of a pixel of them at 6 px); the light
panels' shadows' nine pieces kept as pictures in the shadow's colour, drawn as they are, not through a layer; and a
shape's foot's shade, its crown of light and an empty slot's dashes, which are no shape Direct2D draws, as pictures kept
by their outline, colour, scale and quarter of a pixel, placed by their component's place in its window so that they land
on its whole pixels at every scale, as the knobs' bodies are. A run of the frames' benchmark after each
step, `windows-profile`, on the PC above, no build running beside them (another agent's builds ran between them), the
whole window's median against Classic's in its mode:

| The whole window, against Classic's | Porcelain, dark | Slate, dark | Porcelain, light | Slate, light |
|---|---|---|---|---|
| Before, 3440 x 1440 / 1920 x 1080 (two runs) | 1.13 / 1.14 to 1.16 | 1.17 to 1.18 / 1.18 | 1.24 to 1.28 / 1.26 to 1.27 | 1.13 to 1.15 / 1.18 to 1.20 |
| Keys, tiles, fields and thumbs as Direct2D's shapes | 1.10 / 1.16 | 1.14 / 1.20 | 1.19 / 1.25 | 1.15 / 1.19 |
| And the shadows' pieces in their colour | 1.09 / 1.13 | 1.17 / 1.18 | 1.16 / 1.20 | 1.15 / 1.14 |
| And the feet and crowns as pictures (two runs) | 1.08 / 1.06 to 1.08 | 1.10 to 1.12 / 1.15 to 1.17 | 1.15 to 1.16 / 1.13 to 1.16 | 1.10 to 1.11 / 1.14 to 1.17 |
| And the slots' dashes as pictures | 1.00 / 1.00 | 1.06 / 1.09 | 1.05 / 1.05 | 1.04 / 1.08 |

Scrolling stayed as it was (0.98 to 1.03 times Classic's), Classic's own frame too (the whole window 16.9 to 17.1 ms at
3440 x 1440, 10.4 to 10.5 ms at 1920 x 1080), and no look made anything it keeps once warm. The gate after the last step
(the least of five tries' medians, 1920 x 1080), the whole window against Classic's: Porcelain 1.00 dark and 1.08 light,
Slate 1.08 and 1.07; scrolling 0.92 to 1.00. The paths' share was most of what was left: with the feet, crowns and
dashes left out (a switch for the measurement, not kept) the whole window took 1.00 to 1.05 times Classic's, and an empty
slot's dashes, a path of many short pieces in every strip's and chain's Add, cost more than all the feet and crowns. What
remains: Slate's lights and glows, drawn through an image of their alpha with a layer each, its synth's lines drawn with
a thickness, and the knobs' arcs, stroked as paths in every look.

The same benchmark again at the round's end (2026-12-17, the branch's head with the parts placed by their window's
pixels, the concentric corners, the lanes on the canvas and the mixer's nested strips; the same PC, nothing else
running), two runs, the whole window's median against Classic's, 3440 x 1440 / 1920 x 1080: Porcelain dark 1.00 to 1.03
/ 1.01 to 1.10, Slate dark 1.08 to 1.09 / 1.08 to 1.16, Porcelain light 1.05 to 1.06 / 1.06 to 1.07, Slate light 1.05
to 1.07 / 1.05 to 1.08; scrolling 0.96 to 1.02. The higher figures are the second run's at 1920 x 1080, whose 95th
percentiles in the looks measured after Classic rose to 14.6 to 16.7 ms where the first run's stayed under 13.1 ms
(Classic's 12.4 ms in both): noise in part of that run rather than a look's work. The first run matches the table above.

### Benchmark: the mouse moving over the playlist while the song scrolls continuously, at the display's pace

1,200 frames paced at 60 a second, the mouse moving over the track headers and the lanes, four moves a frame.

| What | Value | From |
|---|---|---|
| A move of the mouse over the playlist, mean / most: without the window's tooltips / with them | 0.01 / 0.31 ms; 0.01 / 0.07 ms | 2026-11-16 |
| A frame's work with its moves, mean / 95th percentile / most: without tooltips / with them | 0.46 / 0.86 / 2.40 ms; 0.46 / 0.86 / 1.70 ms | 2026-11-16 |
| A frame's paint, mean / 95th percentile / most: the mouse still / moving without tooltips / with them | 6.71 / 9.36 / 32.2 ms; 9.08 / 10.45 / 14.5 ms; 9.01 / 10.64 / 18.0 ms | 2026-11-16 |
| Frames whose work and paint took more than 8 ms, of 1,200: the mouse still / moving without tooltips / with them | 482; 1,200; 1,128 | 2026-11-16 |
| Frames missed: the mouse still / moving without tooltips / with them | 1; 0; 1 | 2026-11-16 |
| A tooltip shown over the lanes, on frosted glass: median / most, over clips kept as pictures / painted afresh | 0.27 / 0.62 ms; 0.28 / 0.39 ms | 2026-11-16 |

Section 16 of the audit had a move's most at 1.0 ms, a frame's work at 0.56 / 1.60 / 2.2 ms, and no frame missed.

The mouse adds nothing to a frame's paint (looked for on 2026-11-16, after the run above). The paint's column was the
window's paint into the benchmark's Direct2D image and, as that image's `juce::Graphics` goes, JUCE copying the image
back from the graphics card (its persistent backup), which waits for the card and which a window's frame doesn't do;
that copy grows as a run goes on, the mouse moving or not. With the mouse still once more after it moved, and the
window's paint timed on its own (the benchmark's columns since; "frames over 8 ms" now count the work and the window's
paint), on a busy machine:

| 1,200 frames, three runs | The window's paint, mean / 95th percentile | With the image copied back, mean | Frames whose work and the window's paint took over 8 ms | Frames missed |
|---|---|---|---|---|
| The mouse still | 1.81 to 2.12 / 2.30 to 2.68 ms | 7.06 to 7.75 ms | 1 to 2 | 2 to 3 |
| The mouse moving, without tooltips | 1.74 to 1.96 / 2.19 to 2.51 ms | 9.27 to 9.74 ms | 0 to 2 | 0 to 2 |
| The mouse still again | 1.76 to 1.98 / 2.21 to 3.01 ms | 9.32 to 9.79 ms | 0 to 1 | 1 to 2 |
| The mouse moving, with the window's tooltips | 1.77 to 1.88 / 2.29 to 2.49 ms | 9.13 to 9.37 ms | 1 to 2 | 1 to 3 |

The frames missed here are those during which the busy machine ran something else (a frame's work and its window's
paint stay near 2.5 ms); on the quiet machine the run of 2026-11-16 missed 0 or 1.

The areas each frame asks to repaint are the same with the mouse moving as with it still, but for a header's small
part as the mouse goes over it. A sampling of the message thread found the window's paint about a fifth of the paint's
column, and the copy back the rest.

### Benchmark: the time bar's overview dragged, at each of the mouse's reports and at the display's frames

*The owner, 2026-11-16: "when scrolling the horizontal bar on a playlist song, it can be visually choppy/laggy", the
song playing, either scroll bar dragged, in the release build.* House Groove at 22 pixels a beat and 1920 x 1080, the
overview's part in view dragged 480 pixels along the bar and back, a pixel at each of the mouse's reports, sixteen
reports a frame (a pixel of the bar moves the song 6.1 pixels). JUCE takes every report Windows gives (the owner's
mouse gives up to a thousand a second), and a frame paints once no report is waiting: a frame bears its paint and the
work of every report since the last.

| `windows-profile`, 2026-11-16: mean / 95th percentile / most | Each report moving the view (until that day) | The view moved at the display's frames (now) |
|---|---|---|
| A report of the mouse | 0.45 / 0.62 / 1.64 ms | 0.02 / 0.06 / 1.61 ms |
| A frame's own work: the view moved, and what that posts | 0.02 / 0.06 / 0.12 ms | 0.09 / 0.15 / 0.55 ms |
| A frame's paint of what was asked to repaint | 3.94 / 6.01 / 6.82 ms | 3.33 / 5.80 / 6.88 ms |
| A frame's reports, work and paint at 125 reports a second (2.1 a frame): mean / at the 95th percentiles | 4.90 / 7.36 ms | 3.47 / 6.07 ms |
| ... at 500 (8.3 a frame) | 7.74 / 11.23 ms | 3.62 / 6.43 ms |
| ... at 1,000 (16.7 a frame) | 11.53 / 16.39 ms | 3.82 / 6.91 ms |

Two things made a report cost 0.45 ms, and neither was laying out or painting the song. Nine tenths of it was the
scroll bar brought up to date at every move of the view: it asked the model where the content ends, which looks
through the whole song (its clips, sections and chords; 0.39 ms for House Groove, more for a longer song). A move of
the view at each frame (a scroll by hand on its way, the playhead followed continuously) now keeps the end the scroll
bar has, which the editor's tick reads again a few times a second. And every report moved the view, fifteen of sixteen
to a place no frame showed: a scroll by hand now says where the view is to go (`TimelineEditor::scrollViewTo()`,
`scrollRowsTo()`), and the next frame takes it there, gliding sideways by parts of a pixel. `windows-debug`, before:
5.73 ms a report and 24.3 ms a paint, 120 ms for a frame's worth at a thousand reports a second.

At a thousand reports a second a frame's reports and paint took two thirds of its 16.7 ms on average before, and
all of it at the 95th percentiles; now a quarter, and under half.

### Benchmark: starting up, and the window at rest

| What | Value | From |
|---|---|---|
| The services, the commands and the window's content, at startup | 12.2 ms | 2026-11-16, the last run, on a quiet machine (20.0 ms in that day's first run: the row swings with the process's first fonts) |
| The first start's project opened and the window painted | 22.3 ms | 2026-11-16, the last run, on a quiet machine |
| The example song House Groove (64 bars) opened from Help and painted | 116.4 ms | 2026-11-16, the last run, on a quiet machine |
| At rest for 5 seconds, an example song open and stopped: what was asked to repaint | nothing | 2026-11-16 |
| At rest: the process's CPU | 1.25 % of a core | 2026-11-16, the last run, on a quiet machine |
| At rest: the message thread's CPU | 0.94 % of a core | 2026-11-16 |

The services, the commands and the window's content took 12.7 ms in section 14 of the audit. That row is the first
window made in the process, which is also the first text shaped and the first fonts read: the same made again 25 times
in one process (2026-11-16, a busy machine) took 12.7 to 29.7 ms, so one run's row moves by more than its change since
section 14. A sampling of those starts found no service or view of the known-bugs round dear (the library's listing
threads start only as a folder is listed); the largest parts were text laid out and shaped for the first time (the
Project view's lists, the tabs), every icon read from its SVG again for each button (about an eighth), and, here only,
the piano roll asking Windows where the mouse is as it starts (`NoteGrid::cancelGesture()`, the same before the round),
a call that is slow on this test machine's desktop. Each icon is now read once and copied for each button
(`createIcon()`, `src/ui/theme/Icons.cpp`). The two builds in turns, three times each, on the busy machine:

| | Before | After |
|---|---|---|
| The services, the commands and the window's content, the first | 23.1 to 132.8 ms | 21.8 to 31.2 ms |
| ... again, the median of 10 | 21.4 to 23.4 ms | 18.5 to 21.6 ms |

### Benchmark: a clip of 5,000 notes edited in the piano roll, and what views read of a song of 4,800 clips

Known bug 122: the model found each track, clip and note by looking through the song at every call, several times for each
note an edit touched, and the piano roll read every note of its clips, and the other tracks' notes, at each move of the
mouse. From 2026-11-15 the song kept an index of where its tracks, clips and notes were by their IDs in its tree (since
roadmap step S5.20 there is neither: the song's values hold them by their IDs, `src/model/base/internal/SongValues.h`),
and the piano roll finds what is under the mouse among the notes it paints.

The first table: the piano roll in a window (`PianoRollScreen`), a clip of 5,000 notes, four a beat over twelve rows,
with another track's 5,000 as ghosts; each through the mouse or the command, the song's changes delivered after it, the
engine's new plan included. The second: the model's reads a view makes in a song of 200 tracks of 24 clips of 16 notes.
Before and after measured 2026-11-15, the `windows-profile` build, **on a machine other builds shared**; "now" is the
run of 2026-11-16 on a quiet machine.

| What | Before | After | Now |
|---|---|---|---|
| The mouse moved over the notes (hover) | 7.96 ms | 5.5 ms (finding the note under the mouse 0.013 ms of it; the rest is the hint and the cursor, which change at every move here, the notes a fifth of a pixel apart: not measured further) | 2.88 ms |
| ... over empty rows, where ghosts are looked for | 5.36 ms | 0.56 ms | 0.41 ms |
| A step of a rectangle selecting across the clip | 122.5 ms | 2.9 ms | 2.53 ms |
| A step of a drag of 500 notes | 22.1 ms | 4.5 ms | 3.26 ms |
| ... its Undo | 18.0 ms | 7.1 ms | 7.54 ms |
| Select All | 340.8 ms | 3.2 ms | 3.09 ms |
| Transpose Up, every note / its Undo | 2,377 / 356 ms | 22 / 12 ms | 21.9 / 9.5 ms |
| Quantize, every note / its Undo | 2,500 / 530 ms | 58 / 20 ms | 38.4 / 18.0 ms |
| Duplicate, every note / its Undo | 6,286 / 805 ms | 37 / 9.5 ms | 38.2 / 8.7 ms |
| Delete, every note / its Undo | 1,944 / 408 ms | 27 / 15 ms | 23.6 / 11.9 ms |
| Every track's clips (`getClips()`, 200 calls) | 253 ms | 5.9 ms | 5.49 ms |
| A clip's info by its ID (`getClip()`) | 0.173 ms | 0.0014 ms | 0.0013 ms |
| A clip found by its ID (`findClipState()`), alone | not measured | 350 to 440 ns, of which the check of the answer against the tree (it still has the ID, on a track in the track list) is about 250: 90 to 170 ns without it | 163 ns, with the check |
| A track's row (`getTrackRow()`) | 0.091 ms | 0.0026 ms | 0.0020 ms |
| A clip's note shapes (`getNoteShapes()`) | 0.127 ms | 0.0030 ms | 0.0025 ms |
| A clip moved, as a drag's step moves it (the model alone) | 0.134 ms | 0.0034 ms | 0.0027 ms |

Where the time went, counted before the change (`SongIndex::countElementsVisited()`, which the walks counted then): a
step of a drag of 20 notes in a song of 10 tracks looked at 14,988 elements, and of 200 notes in a clip of 2,000 at
1,229,268, about 6,000 for each note moved: each note was looked for through its clip's notes three times (the drag's
`setNotes()`, `placeNote()`'s read of it and its change), and its clip through the tracks four times. Ten moves of the
mouse read 15,000 notes from the song (each move every note of the clip twice, and the ghosts), and ten steps of a
rectangle 9,181, which then compared each note chosen with every other (`Selection::selectNotes()`: the square of the
notes, 12.5 million comparisons for Select All). Every clip's info looked up its track's name, whose number ("Track 3")
was counted through every track. After: 623 elements for the step of 20 notes, 6,203 for 200 in a clip of 2,000, 623
in a song of ten times the tracks (counting the model's own walks of a track's clips too, which each note's move makes to
find how far its clip can grow: 24 elements); no notes read by the hover.

What the index cost, while there was one: about 100 bytes a track and a clip, made in one walk as the song is first asked for one (as a
single lookup walked before), and about 60 bytes a note of each clip whose notes were asked for, made as the first is
(until the notes became a value, 2026-11-21: the index holds none since, and a note is found in its clip's value);
each change to the song cost it a lookup in a hash table at most, and each answer a check that the element was still where the index held it (above), and a change it didn't follow (an ID changed in
place, a track made a folder) made it again at the next lookup.

**The notes as a value (roadmap step S5.20, 2026-11-21).** A clip's notes and controllers' values became an
immutable value, in the song's one undo history (`src/model/base/internal/SongValues.h`), and the edits
of notes are functions from one value to the next. Measured on `main` (f70b396f) and on the branch in turns, the
median of five runs of each, the `windows-profile` build on a quiet machine, the same benchmark as the tables above
(the piano roll in a window, each through the mouse or the command, the views and the engine's new plan included):

| What | `main` | The notes as a value |
|---|---|---|
| A step of a rectangle selecting across the clip | 2.65 ms | 2.15 ms |
| A step of a drag of 500 notes / its Undo | 3.69 / 8.28 ms | 2.82 / 1.00 ms |
| Select All | 3.33 ms | 2.56 ms |
| Transpose Up, every note / its Undo | 24.4 / 10.7 ms | 18.1 / 3.4 ms |
| Quantize, every note / its Undo | 42.3 / 20.1 ms | 26.9 / 3.0 ms |
| Duplicate, every note / its Undo | 42.3 / 9.9 ms | 35.4 / 2.5 ms |
| Delete, every note / its Undo | 25.2 / 13.4 ms | 14.6 / 3.1 ms |
| Every track's clips (`getClips()`, 200 calls) | 5.94 ms | 4.83 ms |
| A clip's note shapes (`getNoteShapes()`) | 0.0026 ms | 0.0013 ms |
| The check for unsaved changes after a track moved and moved back (every track compared; "the UI's work on a big song") | 8.14 ms | 0.18 ms |
| Autosave, on the UI thread (the same benchmark) | 4.9 ms | 5.3 ms |

An Undo of notes is their value put back: what is left of each Undo's time above is the piano roll's and the plan's
work after it. A clip's notes are compared with their saved copy by whether the two are one value, which is what the
unsaved check gained. What grew: a copy of the whole song has each clip's notes written back into it (the autosave's
row; and the benchmark song of 100 tracks compared whole, which nothing does on the message thread since S4.5, went
from 47 to 62 ms), until what saves and compares reads values.

The model alone (`--test-case="*notes as values*"`, a song of 100 tracks with a clip of 5,000 notes, no window; the
median of three runs):

| What | Time |
|---|---|
| A step of a drag of 500 notes (`placeNotes()` in a gesture) / the drag undone | 1.10 ms / 0.001 ms |
| 5,000 notes transposed / undone | 10.8 ms / 0.001 ms |
| 500 notes deleted / undone | 1.40 ms / under 0.001 ms |
| A note added to the clip of 5,000 / through a clip with seven aliases | 0.025 ms / 0.013 ms |
| The song copied whole (`copyWholeSong()`) | 4.0 ms |

The spike that measured the idea first (written for the notes alone, with the model's rules, checked equal to the
song's; in the history at d0d651b1) took 0.08 ms for the drag's step and 0.62 ms for the transpose: about 2
microseconds a note are still spent in the model's functions around the value (each note's own look at its clip's
place in the tree and at where the clip can grow to), which the clips' move takes next.

**The clips and the tempo map as values (roadmap step S5.20, 2026-11-22).** The song's clips (with each track's order
of them and the alias groups) and its tempo map are values beside the tree too, and the engine's tempo map is made
once for a change of the song's. Measured as above: `main` (f70b396f) and the branch (f1f72912) in turns, the median
of five runs (three where said), the `windows-profile` build on a quiet machine.

The piano roll in a window, a clip of 5,000 notes in a song of 4,800 clips:

| What | `main` | The notes, the clips and the tempo map as values |
|---|---|---|
| A step of a rectangle selecting across the clip | 2.67 ms | 1.00 ms |
| A step of a drag of 500 notes / its Undo | 3.68 / 8.52 ms | 2.02 / 1.11 ms |
| Select All | 3.43 ms | 1.18 ms |
| Transpose Up, every note / its Undo | 24.9 / 10.9 ms | 8.6 / 2.1 ms |
| Quantize, every note / its Undo | 43.2 / 20.5 ms | 15.3 / 1.7 ms |
| Duplicate, every note / its Undo | 45.4 / 10.6 ms | 19.3 / 1.7 ms |
| Delete, every note / its Undo | 26.3 / 13.7 ms | 5.3 / 1.8 ms |
| Every track's clips (`getClips()`, 200 calls) | 5.67 ms | 4.33 ms |
| A clip's info by its ID (`getClip()`) / a track's row / a clip's note shapes | 1.4 / 2.1 / 2.7 µs | 0.9 / 1.4 / 1.1 µs |
| A clip moved, as a drag's step moves it (the model alone) | 3.0 µs | 3.5 µs |

The playlist of 200 tracks and 4,800 clips, in a window:

| What | `main` | As values |
|---|---|---|
| A note added to a clip in view / out of view | 1.28 / 1.23 ms | 0.58 / 0.56 ms |
| A clip moved a beat, as a drag's step moves it | 1.31 ms | 0.62 ms |
| A track renamed / added at the end | 13.9 / 17.6 ms | 11.8 / 15.5 ms |
| A wheel notch down / up; the scroll bar's thumb dragged | 5.83 / 0.59 / 0.57 ms | 5.73 / 0.59 / 0.55 ms |

Plans, saves and the versions (the median of three runs):

| What | `main` | As values |
|---|---|---|
| A song of 500 audio clips: a clip moved, with its new plan | 3.77 ms | 1.78 ms |
| ...the tempo changed, with its new plan | 7.38 ms | 3.96 ms |
| ...a whole compile, as a render's | 205 ms | 202 ms |
| A song of 100 tracks: a note added / a clip moved, with its new plan | 1.67 / 1.63 ms | 1.56 / 1.56 ms |
| ...a whole compile; Save | 137 ms; 105 ms | 134 ms; 105 ms |
| The check for unsaved changes after a track moved and moved back | 8.19 ms | 0.04 ms |
| A note moved a step, with what follows (the views, the plan) | 3.84 ms | 3.32 ms |
| The whole window painted | 21.2 ms | 19.8 ms |
| A branch switch: the longest the message thread is kept (32 tracks) | 73 ms | 57 ms |
| A big project (40 tracks, 10,240 notes): Save / Autosave / Open | 55 / 35 / 46 ms | 58 / 42 / 55 ms |
| Autosave, on the UI thread ("the UI's work on a big song") | 4.5 ms | 5.6 ms |
| The song of 100 tracks compared whole (nothing does it on the message thread) | 49 ms | 63 ms |

What fell is what reads and changes notes, clips and tempos: a value is found in a map and changed by making the
next one, an Undo puts a value back, and a plan asks the song for beats and seconds without making a tempo map each
time. What grew is what takes the song WHOLE: a project opened has its notes, clips and tempo map read into values
after the loader made its tree consistent (Open), and a copy for an autosave or a comparison has them written back
into a tree, until the file is read and written from values and the versions compare values (the end of step
S5.20). A clip moved through the model alone costs half a microsecond more (a value made where two properties were
set).

The model alone (`--test-case="*notes as values*"`, the median of three): a step of a drag of 500 notes 0.67 ms
(1.10 before the clips moved); 5,000 notes transposed 6.2 ms (10.8); 500 notes deleted 1.07 ms (1.40); the song
copied whole 4.3 ms (4.0); what a drag of 500 notes over 60 moves keeps in the undo history 352 KB.

**The whole song as values, no tree (the end of roadmap step S5.20, 2026-11-24).** Every area of the song is a
value, the song holds no tree, and what takes it whole takes its state. `main` (before steps S5.19 and S5.20) built
beside the branch, `windows-profile`, each case run three times in turn on a quiet machine, the median of the
three:

| What | `main` | The song as values |
|---|---|---|
| Piano roll, a clip of 5,000 notes: a step of a drag of 500 notes | 4.38 ms | 2.12 ms |
| ... its Undo | 13.69 ms | 2.20 ms |
| A step of a rectangle selecting across the clip | 3.50 ms | 1.11 ms |
| Select All | 3.59 ms | 1.49 ms |
| Transpose Up, every note | 27.49 ms | 11.02 ms |
| Quantize, every note | 47.48 ms | 16.80 ms |
| Duplicate, every note | 50.31 ms | 16.54 ms |
| Delete, every note | 32.65 ms | 6.04 ms |
| Every track's clips, 200 tracks of 24 (`getClips()`) | 5.95 ms | 3.44 ms |
| A clip found by its ID | 207 ns | 30 ns |
| A track's row (`getTrackRow()`) | 0.0024 ms | 0.0005 ms |
| The check for unsaved changes after a track moved and moved back (16 tracks) | 8.90 ms | 0.00 ms |
| Autosave, on the UI thread (16 tracks, 16,384 notes) | 5.6 ms | 0.3 ms |
| A note moved a step, with the views and the engine's new plan | 3.54 ms | 3.13 ms |
| A branch switch of 32 tracks: the message thread's longest stretch | 78.0 ms | 58.0 ms |
| ... the start of a merge: the call + the longest message after | 1.6 + 6.3 ms | 0.1 + 5.1 ms |
| 100 tracks: the plan's compile given to the engine | 1.69 ms | 1.51 ms |
| ... a note added, with its new plan | 1.73 ms | 1.62 ms |
| ... blocks of 128 samples playing, mean of the block's time | 73.3 % | 70.4 % |
| Save (40 tracks, 10,240 notes, 1,353 KB) | 58.6 ms | 54.5 ms |
| Open of it | 55.9 ms | 70.5 ms |
| An autosave written on the calling thread (`Project::autosave()`) | 26.6 ms | 35.1 ms |
| `makeConsistent()` of 100,000 notes | 196.6 ms | 225.9 ms |
| `joinSong()` of it | 554.1 ms | 598.7 ms |
| A song made of a commit's (what a DAWproject import does on the message thread) | 11.4 ms | 18.3 ms |

The model alone, on the branch (`--test-case="*notes as values*"`; `main` has no such case): a step of a drag of
500 notes 0.74 ms, undone in 0.001 ms; 5,000 notes transposed 6.6 ms, undone in under a microsecond; 500 notes
deleted 1.16 ms; the song copied whole 4.8 ms; what a drag of 500 notes over 60 moves keeps in the undo history
132 KB (352 KB while only the notes, the clips and the tempo map were values).

What fell: every edit, its Undo, what views read, the unsaved check and what a save, an autosave and a branch
switch keep the message thread for. What grew is what makes a song from a file: the file's text is parsed into a
tree, the tree is made consistent, every area is read from it into values, and the tree is let go (Open 14 ms more
on the big project, a commit's song 7 ms more), and an autosave written on the calling thread builds the tree from
the state first (the app's autosave builds it on the writer's thread).

**The project's file from the song's values, and the song's own undo history (2026-11-28).** A project's text is read
by Phazite's own reader of XML into a Document, made consistent there and read into the values, and a save writes the
text from the values, with no tree in either; the song's undo history is Phazite's own (`SongHistory`), no
`juce::UndoManager`. Three programs built `windows-profile` and run in turn, each case three times, the median of the
three: `main` (`f70b396f`, before the song became values), the branch before the two changes (`c21ea5cc`) and after
them (`584a4eab`):

| What | `main` | Before | After |
|---|---|---|---|
| Open (40 tracks, 10,240 notes, 1,353 KB) | 53.0 ms | 68.9 ms | 21.4 ms |
| Save of it (the three runs: 50 to 109, 57 to 100, 42 to 65 ms) | 70.7 ms | 86.0 ms | 57.8 ms |
| An autosave written on the calling thread (41 to 90, 41 to 52, 28 to 45 ms) | 56.0 ms | 43.3 ms | 37.3 ms |
| Save, 100 tracks after the song played and was edited (2,991 KB) | 114.3 ms | 117.7 ms | 88.4 ms |
| ... again, nothing changed | 99.7 ms | 105.7 ms | 82.0 ms |
| Save, 16 tracks and 16,384 notes (the UI's case) | 92.2 ms | 89.6 ms | 67.6 ms |
| 100,000 notes made consistent: the loader's passes alone | 182.3 ms | 213.2 ms | 85.9 ms |
| ... its text read, made consistent and read into values, the whole | | | 198.1 ms |
| ... a version's song from its pieces (`joinSong()`; now joined, then loaded once) | 517.6 ms | 562.7 ms | 267.0 ms |
| A commit's song read, 32 tracks | 42.4 ms | 43.4 ms | 28.3 ms |
| A branch switch of 32 tracks, the whole | 204.9 ms | 184.5 ms | 150.3 ms |
| ... the message thread's longest stretch | 74.7 ms | 57.8 ms | 55.7 ms |
| The start of a merge, the whole | 195.0 ms | 189.6 ms | 157.6 ms |
| A song made of a commit's (what a DAWproject import does on the message thread) | 10.8 ms | 17.0 ms | 17.7 ms |
| The whole song compared as trees, on the history's thread | 50.5 ms | 64.2 ms | 68.0 ms |
| Piano roll, a clip of 5,000 notes: a step of a drag of 500 notes | 3.66 ms | 1.82 ms | 1.77 ms |
| ... its Undo | 10.99 ms | 1.80 ms | 1.62 ms |
| Transpose Up, every note | 25.79 ms | 9.00 ms | 9.07 ms |
| Delete, every note | 26.34 ms | 5.72 ms | 5.73 ms |
| 100 tracks: a note added, with its new plan | 1.70 ms | 1.53 ms | 1.58 ms |
| The model alone: a step of a drag of 500 notes | | 0.714 ms | 0.720 ms |
| ... an edit for each of 100 notes of a clip of 5,000 (`placeNote()`), all of them | | 3.66 ms | 4.59 ms |
| ... a note added through a clip with seven aliases | | 0.011 ms | 0.088 ms |

The 100,000 notes by part, after: the reader 38.8 ms, the loader's passes 85.9 ms, the areas' readers 65.1 ms; a
version's song: its pieces joined 105.7 ms, the loader on them 158.1 ms. The lines that write to the disk (the first
three) vary from run to run by more than the programs differ; the saves of the larger songs are steadier.

What fell is what makes a song from text and text from a song: an Open is a third of what it was (and under half of
`main`'s), a version's song half, a save a fifth to a quarter less. What stayed: every edit and its Undo, and what
still goes through a tree (a song made of a commit's; the whole song compared, 4 ms more through the tree's sink).

Two lines of the model alone grew, each looked into:
- **A note added through a clip with seven aliases, 0.011 to 0.088 ms**, and two Undos by 0.003 and 0.02 ms: no new
  work. The steps to redo that a new step drops are let go when the next step begins or the history next moves;
  JUCE's manager kept them in its stash until the history was cleared, which the benchmark doesn't time. With a step
  begun before the timed edit, the line reads 0.011 ms again (measured). Their memory is given back sooner.
- **An edit for each of 100 notes of a clip of 5,000, 36 to 46 µs an edit:** it came with the file's change (the
  history's change alone, built by itself: 36 µs). Each set of a clip's notes walks all its notes to keep their beats
  within their range (`keepBeatsDescribed()`, `src/model/notes/Notes.cpp`), and the one range rule the loader and the
  readers now share (`keepRanged()`: whole numbers, powers of two, no -0) is about a nanosecond a value more than the
  plain limit it replaced: 10,000 values a set here. Read from the code, not profiled. A drag's step, which sets a
  clip's notes once, shows nothing of it.

What a drag keeps in the history showed no difference the process's memory can show (0 to 168 KB before, 0 to 96 KB
after, from run to run).

**The values' nodes from the heap (known bug 252, 2026-12-01).** immer's list of free nodes is off
(`IMMER_NO_FREE_LIST`, `CMakeLists.txt`: threads shared it without a lock, and it could hand one node to two of them), so a
value's nodes come from `operator new` and go back to it. The tests built `windows-profile` before the change
(`6e9ec8cf`) and after it, run in turn on a quiet machine, each three times, the median of the three; in brackets, how
far apart the three runs before were:

| What | Before | After |
|---|---|---|
| The model alone, a clip of 5,000 notes: one edit of them all, as a drag's step (`placeNotes()`) | 8.05 ms (0.11) | 9.03 ms |
| ... 5,000 notes transposed | 5.78 ms (0.16) | 6.41 ms |
| ... a step of a drag of 500 notes | 0.726 ms (0.026) | 0.767 ms |
| ... 500 notes deleted, undone | 0.019 ms (0.001) | 0.026 ms |
| ... an edit for each of 100 notes (`placeNote()`), all of them | 4.60 ms (0.07) | 4.22 ms |
| ... a note added | 0.048 ms (0.002) | 0.039 ms |
| 100 tracks: a note added, with its new plan | 1.57 ms (0.06) | 1.54 ms |
| 100,000 notes: its text read, made consistent and read into values, the whole | 194.7 ms (5.9) | 195.0 ms |
| ... a version's song from its pieces | 262.8 ms (13.1) | 259.3 ms |
| Open (40 tracks, 10,240 notes) | 21.4 ms (2.1) | 20.6 ms |
| Save of it | 52.9 ms (4.9) | 53.7 ms |
| A branch switch of 32 tracks, the whole | 153.7 ms (15.9) | 140.3 ms |

An edit that makes every leaf of a clip's notes anew costs a tenth more, a millisecond on 5,000 notes; 500 notes deleted
and undone, 7 µs more, as the nodes dropped go back to the heap. An edit of one note is no slower (a little faster here, not
looked into). What makes a song from text, saves it or switches a branch is the same within what its runs differ by.

The performance gates' allocation counts rose by 1 to 4 an edit, and a track moved by 4 on 20 tracks and 13 on 200:
every node an edit makes is counted now, where the list handed an edit back the nodes it had itself just freed. They
are also the same in every run, where they depended on what the tests before had left in the list: 10,000 points read
into a song counted 144 allocations in its file's run and 1,439 alone (2026-11-24), and count 1,443 now.

### Benchmark: a sandboxed plug-in's round trip at 128 samples

One plug-in played in a helper, a block of 128 samples (2.67 ms at 48 kHz) at a time, against the same plug-in in
Phazite's process. A block's time is from handing it over to having it back; the waiting thread sleeps at once.

| One plug-in | In Phazite's process: median / 99th percentile / worst | In a helper | The thread that waits | The helper's memory | From |
|---|---|---|---|---|---|
| The tests' stand-in effect (a gain) | 1.6 / 2.9 / 30 µs | 35.3 / 102 / 1037 µs | 0.88 % of a core (0.59 % in the helper) | 1.3 MB empty, 1.4 MB with it | 2026-11-16 |
| Surge XT Effects | 21.0 / 67 / 147 µs | 54.1 / 142 / 251 µs | 1.46 % (1.46 % in the helper) | 17.3 MB | 2026-11-16 |
| Surge XT, a chord held | 80.1 / 200 / 1037 µs | 115.6 / 242 / 926 µs | 1.03 % (3.37 % in the helper) | 42.7 MB | 2026-11-16 |

A round trip costs about 34 microseconds a block (28 in section 10 of the audit). The benchmark also times a waiting
thread that spins for 30 µs, or until the helper answers, before it sleeps: each is slower than sleeping at once (a
median of 56 to 67 µs for the stand-in, 74 to 86 µs for Surge XT Effects, 136 to 147 µs for Surge XT) and costs more
of a core here.

The 34 against 28 microseconds is not a change of the known-bugs round: `main` and the branch, run side by side on
2026-11-16 **while other agents' builds and benchmarks loaded the machine**, gave the same (the stand-in in a helper, a
median of 23.7 to 34.6 µs in `main`, 34.3 to 35.3 µs in the branch; Surge XT Effects 57.3 and 63.8 µs against 29.5 to
52.7 µs; Surge XT 90.6 and 153.6 µs against 91.3 to 121.9 µs). This benchmark plays the helper's channel directly
(`sandbox::RemoteInstance`), and nothing on that path changed in the round; section 10 measured on an older build and
Windows.

### Benchmark: eight sandboxed synths in a block at 128 samples

Eight Surge XTs, a chord each, in a block of 128 samples.

| How they are played | Median | 99th percentile | Worst | CPU | Memory | From |
|---|---|---|---|---|---|---|
| In Phazite's process, one after another | 479 µs | 735 µs | 3.4 ms | 18.6 % of a core | | 2026-11-16 |
| In Phazite's process, on the engine's workers | 251 µs | 389 µs | 3.9 ms | 67 % (the whole process) | | 2026-11-16 |
| A helper each, each waited for in turn | 493 µs | 816 µs | 8.1 ms | 2.3 % here, 22.0 % in the helpers | 339 MB | 2026-11-16 |
| A helper each, all handed over first, then waited for | 275 µs | 362 µs | 1.7 ms | 1.9 % here, 66 % in the helpers | 339 MB | 2026-11-16 |
| One helper with all eight, each waited for in turn | 489 µs | 855 µs | 3.8 ms | 2.6 % here, 17.3 % in the helper | 244 MB | 2026-11-16 |
| One helper with all eight, handed over first | 259 µs | 338 µs | 1.2 ms | 3.2 % here, 37 % in the helper | 245 MB | 2026-11-16 |

The helpers' CPU varies most from run to run: side by side on 2026-11-16 under load, a helper each, handed over first,
47.8 to 51.0 % in `main` against 36.9 to 57.9 % in the branch, and one helper with all eight 43.7 to 50.5 % against 32.4
to 51.7 %. The 66 % and 37 % above, against the 54 % and 45 % of sections 13 and 10, are within that.

### Benchmark: what the browser's search and the commands that read audio files keep the message thread for

`tests/MessageThreadWorkBenchmarks.cpp` (known bugs 128 and 123): before, measured 2026-11-15; after, the run of
2026-11-16. Before: the browser searched the whole index on the message thread at each key, and an import, Normalize
and Quantize Audio read their audio there.

The browser's search, typing "kick deep" key by key into a library of 50,000 sounds (empty files in sample packs'
folders, indexed by the library) and an index of 500,000 made in the test:

| What | Before | After |
|---|---|---|
| 50,000 sounds: the message thread, per key | 60 to 83 ms (the whole search) | 0.05 to 0.08 ms (the search started; the rows made once its results are in) |
| 50,000 sounds: until the results show | the same | 4.4 to 11.3 ms |
| 50,000 sounds: the search itself, wherever it runs | 60 to 83 ms | 2.6 to 4.1 ms (search keys made with the index) |
| 500,000 sounds: the search itself, on its own thread | (the index stopped at 50,000) | 24.6 to 33.7 ms |

The browser's filters' counts, which a filter's menu shows (`the browser's filters' counts and its filtered places`,
2026-11-16, both ways timed in the run): before, counted on the message thread as the menu opened; now counted on the
search's thread, the menu opening once they are in.

| Words, filters | Before: the message thread (ms) | Now: the call (ms) | Now: the counts there after (ms) |
|---|---|---|---|
| none, none | 9.8 | 0.06 | 11.2 |
| "kick", none | 3.3 | 0.00 | 5.2 |
| none, Type Kick | 9.9 | 0.01 | 16.9 |
| "deep", Type Kick | 3.9 | 0.01 | 4.3 |

The places a filter leaves, each with how many of its sounds have its values (the Type filter set to Kick, in the same
library): before, listed on the message thread at each filter set and each change of the index, a walk of the index for
each place, 18.7 ms; now listed on the search's thread in one walk, the call 0.01 ms, the places there after 20.3 ms,
the tree showing the places it showed until then.

A folder of 20,000 sounds (empty WAV files) opened in the browser (`a folder of 20,000 sounds opened in the browser`,
2026-11-16, on a local SSD, both ways timed in the run): before, read from the disk on the message thread as it opened;
now, from the index where it holds the folder whole (the rows made from it on the message thread), and read again on a
listing thread all the same, to show what changed outside since; else read on a listing thread alone.

| How | The message thread (ms) | The rows there after (ms) |
|---|---|---|
| Before: read on the message thread | 351.6 | the same |
| Now: from the index | 9.98 | 10.1 |
| Now: the same folder read again in the background, whether it changed | none | 145.2 (nothing differs: the rows stay) |
| Now: read on a listing thread alone | 0.12 | 144.2 |

A folder of 1,000 presets the index doesn't hold (a library larger than it holds, or the first seconds of a start), each
preset's header read for its row on the listing thread (`a folder of 1,000 presets the index doesn't hold`, 2026-11-16,
on a local SSD): 163.7 ms until the rows are there, the message thread free meanwhile. So the rows come once with each
preset's kind, not twice.

A ten-minute stereo recording at 48 kHz, 24-bit (173 MB), with a file of the same name in the project already:

| Command | Before: the message thread | After: the call | After: the message thread in all | After: done after |
|---|---|---|---|---|
| Import (the file compared with the one there) | 512 ms | 0.07 ms | 5.6 ms | 71 ms |
| Normalize | 470 ms | 0.50 ms | 6.6 ms | 203 ms |
| Quantize Audio (its hits found first) | 4,247 ms | 0.19 ms | 98.8 ms | 2,086 ms |

"The message thread in all" is the call and everything the message thread ran until the change was made: the change
itself, the plan it compiles, the clip's render it starts, and the other timers. The reading is on a thread of its own;
the window takes no input meanwhile, and a job that takes longer than a second shows its progress window with Cancel.

Quantize Audio's change itself, on a ten-minute clip (`Quantize Audio's edit of 1,000 and 5,000 hits`): the edit, then
what the message thread runs for a second after it (the plan, the render's recipe). Most of what came after was the name
of the clip's render, a key of thousands of points built by appending to a string, which copied it whole at each point,
several times for each plan; written into a stream now (`getRenderFile()`, `src/model/arrangement/AudioClips.cpp`).

| Hits | The edit (ms) | After it, before (ms) | After it, now (ms) |
|---|---|---|---|
| 1,000 | 2.3 | 181 | 55.6 |
| 5,000 | 9.1 | 381 | 61.8 |

The edit and "now" are the run of 2026-11-16.

A sound tried on a drum pad by Swap (`a sound tried on a drum pad by Swap`, 20 tries): median 0.07 ms before and after
when it was first measured (a try copies nothing: the sound kept is copied in by its keep, in the background); on
2026-11-16, median 0.41 ms, slowest 0.53 ms. A sampling of 2,000 tries (2026-11-16) found nearly all of a try in the
pad's sound read on the message thread as the song's player takes the sound (`loadPadSound()`, `src/model/devices/DrumKit.cpp`,
as before the known-bugs round), most of that in the file system's calls (a file's size and attributes asked, its bytes
read): the test's sounds are written just before they are tried, which the system's indexer and virus scanner look at
first. So the change is the disk's, not Phazite's; a pad's sound read on the message thread is in the backlog.

### Benchmark: the library's start, and an index of 200,000 sounds

`tests/Benchmarks.cpp` (`a start's walk of 20,000 small sounds in 400 folders` and `an index of 200,000 sounds made`),
2026-12-01, `windows-profile`, two runs each (given as the first / the second), on a machine busy with other builds
(the "after" runs on a busier one than the "before": the same steps took a fifth to a third longer): the runs differ
by up to a quarter in the short times. "Before" is the index kept from one start to the next as first built; "after"
is with the items made cheaply (each word's and each folder's tags worked out once), the kept index holding each
sound's finished form in the index's order, read on a thread of its own beside the walk.

A start, 20,000 small WAV files in 400 folders, the system's cache warm:

| Start | Search finds them, before | The walk ends, before | Search finds them, after | The walk ends, after |
|---|---|---|---|---|
| The first: nothing kept, every header read | 1.81 / 1.79 s | 9.54 / 9.15 s | 0.85 / 0.66 s | 9.35 / 8.04 s |
| The facts kept, no index (every start before the index was kept) | 1.92 / 1.84 s | 1.98 / 1.89 s | 0.96 / 0.96 s | 1.10 / 1.13 s |
| The facts and the index kept | 1.88 / 1.64 s | 2.38 / 2.13 s | 0.20 / 0.17 s | 0.89 / 0.78 s |

Reading the WAV files' headers (their loop data) is most of a first-ever start: 7 to 8 s of it here, about 0.4 ms a
file; listing the folders is 0.4 to 0.5 s of every start, making the items 0.2 to 0.4 s, the kept index's read 0.2 s.

An index of 200,000 sounds, made without the disk:

| What | Before | After |
|---|---|---|
| Made from what a walk lists | 16.7 / 16.9 s | 5.93 / 5.18 s |
| Search "k" (201,500 found) | 19.9 / 19.9 ms | 22.3 / 18.8 ms |
| Search "zebra" (200 found) | 13.5 / 13.7 ms | 14.6 / 12.9 ms |
| Search "deep kick" (1,667 found) | 14.5 / 14.6 ms | 15.9 / 14.0 ms |
| Search "xylophonic" (none found) | 13.0 / 13.1 ms | 13.8 / 12.7 ms |
| The kept index written | 335 / 324 ms (12.7 MB) | 864 / 790 ms (15.5 MB) |
| The kept index read, its index made | 17.8 / 17.7 s | 0.95 / 0.87 s |
| What the index holds in memory (counted from its structure) | 160.3 MB | 160.3 MB |

### The code's new structure beside the code before it, 2026-12-25

The ten changes to the code's structure ([changelog](changelog.md), 2026-12-25) move and split what plays and paints a
song, and should cost nothing. `main` before them (`49234427`) and the branch with them (`097d4a15`), each from
`windows-profile`, ran in turn on the PC above, at high priority, with a browser open that took 15 to 20 % of it. So
compare the two columns with each other, not with the tables above.

| What | Before | After |
|---|---|---|
| A frame of the song scrolling, 3440 x 1440, in each look and mode (medians, 4 turns) | 2.41 to 2.49 ms | 2.43 to 2.47 ms |
| The whole window at once, the same | 18.8 to 19.9 ms | 18.9 to 20.0 ms |
| The song of 100 tracks playing, blocks of 128 samples on 1 thread: mean / 99th percentile (2 turns) | 199 / 292 % | 196 / 279 % |
| The same on 4 threads | 52.6 / 76.5 % | 53.8 / 79.9 % |
| The same on 8 threads | 33.3 / 45.8 % | 33.5 / 46.4 % |
| ... a note added, with its new plan | 1.80 ms | 1.67 ms |
| ... a whole compile, as a render's | 151 ms | 146 ms |
| The song of 500 audio clips: a clip moved, with its new plan (the least of 7 turns) | 1.88 ms | 1.87 ms |
| ... a whole compile, as a render's | 201 ms | 200 ms |
| The index of 200,000 sounds, made from what a walk lists (the least of 7 turns) | 4.87 s | 4.62 s |
| ... what it holds in memory | 167.6 MB | 156.4 MB |

The index is smaller as each of its items has room for the song's own `PluginIdentity`, not for JUCE's
`PluginDescription`. The other benchmarks run (an everyday edit's block, a loop's wrap, the playlist and the mixer of
200 tracks, scrolling and zooming, saving and opening, a long take, a device's graph) moved by no more than their
turns did.

Two devices looked dearer, over four turns: the FM synth with 8 notes held (5.2 to 5.3 % of a core before, 5.3 to 5.8
% after) and the Sampler with one note (0.104 to 0.119 %, then 0.111 to 0.128 %). The machine code of all 91 files of
`src/devices/` and `src/engine/` is the same in both builds, byte for byte, so what moved is where the linker put it.
A device whose number moves this little as something else changes needn't have become dearer by its own code.

## The gates

Timings can't be compared with stored numbers on a shared or another machine, so two kinds of gate fail a change that
makes Phazite slower without comparing a time with a number.

**The performance gates** (`tests/PerformanceGateTests.cpp`) run in every ctest run, on every preset. They count work,
which is the same on any machine (`tests/PerformanceCounts.h`):
- each edit gives the engine one plan, however many changes it makes in one turn of the message loop, and a value set
  by hand, a mute, a selection, the playhead moved or a save gives it none (`PlanCounter`);
- a new plan keeps what didn't change: a note added on one track compiles that track's notes again and no other's,
  and every device sounds on;
- an edit's plan reads the values of the devices whose values it changed (a device added, one; the knob turned, that
  device) and no others, the automation curve it changed and no others (none for a note, a clip moved or the tempo),
  works out no curve's travel for a track renamed, looks at the clips of the track it changed alone (a note added on
  one of 24 tracks of 8 clips, that track's), and asks the disk about the files of the track whose clips it changed,
  each once (none for the tempo), and about every file the song plays, each once, only once a second has passed since
  it last did (known bug 198); view state (a grid, a lane shown, a device's window moved) gives no plan; a track's
  height, a mute, a device's window moved or a plug-in's state stored (as every save stores it) leave the next note's
  plan reading no device's values; and an export of stems compiles its first stem alone before it starts
  (`countDevicesRead()`, `countCurvesRead()`, `countTravelsWorkedOut()`, `countClipsLooked()`, `countFilesAsked()`;
  known bugs 124, 125 and 145);
- the playlist of 200 tracks makes as many clip components, track headers and components in all as that of 20 (and
  with every track's automation lane shown, as many components), and the mixer of 200 tracks as many strips and
  components as that of 20;
- what an edit repaints in the playlist: nothing for a volume or a pan set by hand, and only its clip for a note added;
  in a playlist of 4,800 clips, a note added repaints its clip alone, or nothing if the clip is out of view, a clip
  moved its old and new places and the overview, and a note added allocates less than twice what it does in one of
  480 clips;
- a device changed on one channel brings only that channel's strip up to date, a send switched before the fader only
  its track's, and a send added only its track's and its return's (every strip reads where sound can go, which the send
  knobs follow, and shows only what differs); a track's rename, colour, mute or effect among six brings its strip alone
  up to date and repaints it alone (all six, and the whole mixer repainted, before 2026-12-01);
- the allocations a note added and a save make, at 16 and 64 tracks, grow no faster than the song, and a save writes
  the song's text once (`countAllocations()`, counted in Windows Debug builds only; elsewhere the case checks nothing
  and says so).
- the changes since the last commit compare nothing while nothing changed, however often the versions tell, and
  only its track for a note added or a plug-in's own change: 270 and 172 elements of the 4,096 the whole song of 32
  tracks compares, measured 2026-11-15 (`countElementsCompared()`; known bug 126).
- a step of a drag of notes looks at as many elements as it moves notes, whatever the song and the clip: ten times the
  notes in a clip of ten times as many, under twenty times the elements; ten times the tracks, under twice
  (`countElementsVisited()`, `src/model/base/internal/Visits.h`; known bug 122: 623, 6,203 and 623 measured 2026-11-15, the model's walks of a
  track's and a clip's elements counted too (`countVisited()`); 14,988, 1,229,268 and 22,368 before, the walks by ID alone);
  and a step of a drag of 500 notes, or a paste of 500 past the clip's end, looks through its track's clips once, not
  once for each note: on a track of 200 clips under 1,000 elements more than on one of 20 (2,521 and 2,701 for the drag
  step, 1,020 and 1,200 for the paste, measured 2026-11-16; 13,501 and 103,501, 4,020 and 26,700 before).
- the piano roll's hover reads no notes from the song, and ten steps of its selection rectangle fewer than its clip
  holds, choosing each note once (`countNotesRead()`, `Selection::getNoteComparisons()`; 0 and 362 of 500 measured,
  15,000 and 9,181 before).
- a note added in a clip the piano roll doesn't show (another of its track's, or another track's with the ghost notes
  off) repaints nothing there and reads no note again; with the ghost notes on, another track's clip repaints the notes
  alone (`countNotesRead()`, `KeptSong::getContentAsks()`; until 2026-12-01 the piano roll threw away all it had
  read and repainted all of itself at any change of clips).
- a point moved on one of three automation lanes, and its Undo, read that lane's points alone, and a note added none
  (`Playlist::countLaneReads()`; every lane's at any change of automation, and again at the next paint after any change
  of the song, before 2026-12-01).
- a lane's edge dragged with a point selected, and that point dragged, read the points selected at most once a move, of
  three lanes (`Playlist::countSelectedPointsReads()`; once for each lane, and again after each of a lane's own mouse
  events, before 2026-12-01).
- the loop moved moves no version of the song, and the piano roll reads no note again for it nor asks where its content
  ends (`countNotesRead()`, `KeptSong::getContentAsks()`).
- while the whole song loops, a clip moved far from the song's end walks the song's clips for their end no more often
  than what plays does, which reads the loop's end as its plan is made (`countClipsEndWalks()`, on a project with no window: 8 in four steps of 48
  clips, 4 with the loop off, 12 for a clip in the last bar; one more each step before 2026-12-01, when every change of
  clips compared the loop's end).
- a tempo change and an effect added repaint none of the pictures of the MIDI clips in view, which then show as a fresh
  paint does (`ClipComponent::countPaints()`; every clip in view, its notes read again, before 2026-12-01).
- an import, Normalize and Quantize Audio read no byte of audio on the message thread (`AudioWork::getMessageThreadReads()`,
  known bug 123), and a key typed in the browser's search looks through none of the library there
  (`Library::getItemsSearchedOnMessageThread()`, in `tests/BrowserTests.cpp`; known bug 128), nor does a filter's menu
  as it counts what it offers (in `tests/BrowserFilterTests.cpp`).
- a branch switch, a whole version's restore, the start of a merge and Merge read, split and write no song on
  the message thread (`VersionStore::countSongsRead()`, `countSongsWritten()`, `countSongsSplit()`; known bug 126).
- a stopped song's devices work no block once their sound has ended, each of Phazite's own (an instrument alone, an
  effect after a synth, and a reverb an LFO modulates): none in a second as the song opens, nothing played, and none in
  a second after Stop once each has rested (`DeviceRunner::getBlocksWorked()`; until 2026-11-16 a reverb that had heard
  nothing still played its two seconds of tail as a project opened, and the vinyl never rested).
- the check for unsaved changes (the title's star, Auto Save) compares no element after a notification that changes
  nothing, only the property that notified, and only its clip after a note added and taken back: 321 elements of the
  3,713 the song of 16 tracks holds, measured 2026-11-16; before, every track, whose every value it wrote as text
  (`Project::countElementsCompared()`).
- the loader's checks (`makeDocumentConsistent()`) of a song read from its text by Phazite's reader make fewer
  allocations than a tenth of its notes, and leave Phazite's own text as it is: 833 for 4,000 notes (10,419 notes,
  controllers, points and warp markers), measured 2026-11-28 on the Document; 248 on the tree, measured 2026-11-16; about seven a note before
  (a text for each number compared, a list of each element's properties, a set's node for each note's ID and for each
  element's keys).

They don't see anything that does the same amount of work more slowly: a device three times as costly, a slower
paint.

**The benchmark gates** (`tests/BenchmarkGates.cpp`, suite `benchmark-gate`) measure costs as ratios within one run,
each the least of several tries (seven; five for the looks), taking turns with what it is compared with:
- each of Phazite's devices against a fixed reference workload written in the test (a row of biquad filters on
  noise), which no change to Phazite touches;
- the benchmark song of 100 tracks against the same song of 10, stopped and playing at 512 samples on one thread, the
  plan's compile, a note added and a save: about ten times the work is allowed (15 or 20 times), far short of the 100
  times of work that grows as the square of the tracks;
- a frame of the window in Porcelain and in Slate against Classic's in the same mode (`tests/LookFrames.h`), at
  1920 x 1080: the song scrolling continuously and the whole window with the mixer over a Synth's editor, each look's
  frame the median of a try's frames, the least of five tries, the six themes taking turns, checked only on the
  renderer its bounds were measured on. A look whose drawing becomes about twice as costly as it is now (2.0 to 2.7
  times Classic's) fails; one that costs the same in every look doesn't show.

Their bounds are twice what a `windows-profile` build measured on the PC above, so they catch a device that has become
two or three times as costly, not one 30 % slower, and they hold for MSVC's optimised builds only; a Debug build
reports the ratios without checking them. They don't see a cost that grows in both of what is compared (the engine's
own work for each track, doubled, shows only where it is a device's). ctest skips them; the nightly workflow
(`.github/workflows/nightly.yml`) runs them, or run them from `windows-profile`:

```
build\windows-profile\phazite_tests_artefacts\RelWithDebInfo\phazite_tests.exe --test-suite=benchmark-gate --no-skip
```

After a change that makes a device costlier on purpose, measure again and set its bound to twice the new ratio, saying
why in the commit message.

The bounds of the looks' gate are measured on each renderer and checked only on the one that drew the frames (the
gate's report names it), as a look's drawing weighs differently against Classic's on each: the drawing Direct2D puts
off until a clip is taken back or text is drawn is the graphics card's on one, and the processor's, within the paint,
on Microsoft's Basic Render Driver (WARP), which CI's runners, having no graphics card, draw with. Through Direct2D on
a graphics card (any card is checked against these, though only this PC's was measured), from ten runs on 2026-12-13
(in the same way as
[the frames' benchmark](#benchmark-a-frame-of-the-window-in-each-look-and-mode-painted-as-the-window-paints-it), on
its GeForce GTX 1080), each twice the median measured, rounded up to a tenth:

| A frame against Classic's in its mode | Scrolling: least to most, median / bound | The whole window: least to most, median / bound |
|---|---|---|
| Porcelain, dark | 0.944 to 1.030, 0.991 / 2.0 | 1.182 to 1.238, 1.208 / 2.5 |
| Porcelain, light | 0.961 to 1.041, 1.004 / 2.1 | 1.307 to 1.346, 1.322 / 2.7 |
| Slate, dark | 0.973 to 1.031, 1.007 / 2.1 | 1.213 to 1.281, 1.235 / 2.5 |
| Slate, light | 0.969 to 1.065, 1.006 / 2.1 | 1.194 to 1.244, 1.212 / 2.5 |

Classic's own frame in those runs: 1.52 to 1.67 ms scrolling, 10.5 to 10.9 ms for the whole window; a run's ratios
strayed from the median by 0.059 at most. Through Direct2D on WARP, from three runs of the nightly job on 2026-12-14
(`gh workflow run nightly.yml -f only=benchmark-gates`), on GitHub's `windows-2025-vs2026` runners, of 4 processors, set
the same way:

| A frame against Classic's in its mode | Scrolling: least to most, median / bound | The whole window: least to most, median / bound |
|---|---|---|
| Porcelain, dark | 0.993 to 1.015, 1.005 / 2.1 | 1.133 to 1.165, 1.137 / 2.3 |
| Porcelain, light | 0.996 to 1.012, 1.001 / 2.1 | 1.376 to 1.389, 1.380 / 2.8 |
| Slate, dark | 0.995 to 1.031, 1.023 / 2.1 | 1.225 to 1.255, 1.252 / 2.6 |
| Slate, light | 0.982 to 1.009, 0.985 / 2.0 | 1.163 to 1.171, 1.167 / 2.4 |

Classic's own frame there: 1.62 to 2.24 ms scrolling, 7.56 to 10.99 ms for the whole window, from runner to runner;
the ratios strayed from the median by 0.028 at most, as a runner's speed weighs on Classic's frame and a look's alike.
On JUCE's software renderer (Linux's, or JUCE's fallback where Direct2D can't draw) and in a Debug build it reports and
checks nothing. The run takes about 12 seconds. After a change that makes a look's drawing costlier on purpose, measure
again and set its bounds the same way.

## The long run

`tests/LongRun.cpp` (suite `long-run`) plays two songs, each looped, through Phazite's engine, in blocks of 256 samples
at 48 kHz, one after another as the audio device plays them, for an hour of music between them: half an hour of the
benchmark song of 8 tracks, then half an hour of a song of other kinds (audio clips of a file at 48 kHz and of one at
44.1 kHz, a loop of clicks stretched along a tempo map that ramps, holds and jumps, the tests' plug-in in its helper after
a Synth, and an FM bass through a container of two chains). Meanwhile it edits each song from a fixed seed every two
seconds of music (notes, clips, values set by hand, effects added and removed, Undo
and Redo, the loop, the tempo and the playhead moved) and saves it every 60 edits. It checks that nothing allocates on
the audio thread (in Windows Debug builds); that the process's memory, once the run has warmed up, grows by no more
than 64 MB (512 MB under a sanitizer) and 16 KB an edit for its undo steps; that what plays stays finite and within
reason; that the song's IDs stay whole; and that the song saved and opened again at the end is the same song.

Measured on 2026-11-14 from `windows-profile`, on the PC above: an hour of music in 674 seconds, with 1,919 edits and
31 saves; the process's memory went from 85 to 103 MB. In a Debug build an hour of music takes about an hour.
On 2026-12-03, in a Debug build beside two other builds, 30 seconds of each song (`PHAZITE_LONG_RUN_SECONDS=60`): the
busy song in 46 s (0.65 times as fast as it plays), the song of other kinds in 13 s (2.4 times): halving the busy song
takes about a third off the run's time.

ctest skips it; the nightly workflow runs it under `linux-asan` and `linux-tsan`. On GitHub's machines (2026-11-15)
the `linux-tsan` job took about 80 minutes with its build, and the `linux-asan` job about four hours: an hour of music
in about two and a half, then the file readers' fuzzer with 20,000 rounds.
Started by hand, the workflow runs one job alone, which doesn't wait behind a whole run
(`gh workflow run nightly.yml -f only=long-run`, or `fuzz`, or `benchmark-gates`, or `windows-asan`). Run the long run from any
build:

```
build\windows-profile\phazite_tests_artefacts\RelWithDebInfo\phazite_tests.exe --test-suite=long-run --no-skip
```

`PHAZITE_LONG_RUN_SECONDS` sets the seconds of music (3600 unless set; 60 tries it quickly), and
`PHAZITE_LONG_RUN_SEED` the seed of its edits (1 unless set).

## Measured outside the benchmarks

| What | Value | How the audit has it |
|---|---|---|
| A key to its sound through Bluetooth headphones | about 170 to 300 ms | The stages added up, section 1: the link itself is about 150 to 250 ms, from published measurements |
| A key to its sound through a wired output, Windows' shared mode, 480 samples | about 20 to 50 ms | An estimate, section 1 |
| The same with a low-latency output at 128 to 256 samples | about 8 to 15 ms | An estimate, section 1; to be measured by hand |

### The app playing on a 3440 x 1440 screen at 180 Hz

The app as a user runs it, not a benchmark. The setup:
- `windows-profile`, built from the tree of 2b8fdfbd, on the PC above with a GeForce GTX 1080 and one 3440 x 1440
  screen at 180 Hz and 100 %.
- Windows' shared mode at 48 kHz, in blocks of 480 samples.
- The example song House Groove, the window maximised, the playlist scrolling continuously, nothing else running.
- 2026-12-11, one run of each state.

Each thread's time was read from outside the process by its cycle count (`QueryThreadCycleTime`). The message thread is
the process's first thread. The audio threads are the seven at Windows' Pro Audio priority: the audio device's thread
and six workers. The scripts that read them are not in the repository.

The process's CPU, by threads (% of a core):

| Threads | Playing, in front | Playing, minimised | Stopped, in front |
|---|---|---|---|
| The message thread | 32.5 | 3.7 | 1.6 |
| The graphics driver's (NVIDIA's) | 12.8 | 1.3 | 0.1 |
| Windows' thread pool, busy only while the window paints (Direct2D's work, by all signs) | 11.7 | 1.2 | 0.0 |
| JUCE's thread that waits for the display's frames | 0.7 | 0.7 | 0.6 |
| The seven audio threads | 30.2 | 37.2 | 10.7 |
| The whole process | 91.3 | 43.9 | 12.2 |

So while the song plays in view, the window's threads take about twice what the audio's do.
- **The audio threads:** their time includes the workers spinning while they wait for each other. The minimised run
  played a later part of the song (1:00 to 1:20, against 0:03 to 0:34).
- **The graphics card:** Phazite took 9.5 % of its 3D engine while playing in front, 0.2 % minimised and none stopped.
- **The compositor:** Windows' compositor (DWM) took 28.9 % of a core while the song played in front, against 15.5 %
  stopped in front and 0.3 % before Phazite started. Its count includes whatever else the screen shows.

The frames while the song played in front, from the app's own frame log (`src/ui/timeline/FrameLog.cpp`). Phazite's log
(`%APPDATA%\Phazite\Phazite.log`) gets this summary each time playback stops:

| 56.6 s of playing | Value |
|---|---|
| The display's frames the message thread handled | 9,626 (170 a second) |
| Frames it missed | 560 (5.5 %) |
| A frame's move painted only at a later frame | 2,333 (24 %) |
| New pictures a second (frames handled, less those painted later) | 129 |
| Handled after their vertical blank: mean / most | 0.1 / 1.0 ms |
| A move's longest wait for its paint | 9.4 ms |

The message thread's work came in bursts. Its cycle count was read every 0.1 ms over 20 s of the same playing, and a
gap of 0.4 ms ended a burst; the reading thread spun on a core of its own meanwhile.
- **How many:** 193.5 bursts a second.
- **The bursts that paint:** most took 4.0 to 4.5 ms (3.5 to 5.5 ms in all), against a frame of 5.56 ms.
- **The long ones:** 16 % of all bursts took over 4.5 ms and 3.7 % over a whole frame; the longest took 9.2 ms.
- **The short ones:** the 40 % under 0.5 ms are frames whose paint was put off.

So a frame often has no room to paint. JUCE's Direct2D window paints at a frame only if its last paint ended at least
1 ms before, and its swap chain is ready for another (`checkPaintReady()`, `juce_Direct2DHwndContext_windows.cpp`).
Otherwise it tries again at the next frame. A paint of 4 to 4.5 ms leaves less than that at 180 Hz, so the next
frame's paint often waits: the song moves on screen in a mix of 5.6 ms and 11.1 ms steps.

The owner's own frame logs agree, though which build each run used isn't recorded (runs of 1,000 frames or more):
- At 60 Hz, 56 runs up to 2026-11-29: at most 1.8 % of frames missed, under 1 % painted late.
- At 180 Hz, 18 runs since 2026-12-02: 0.3 to 26 % painted late, and 10 % or more in 12 of them.

Where the paint goes, from a one-off copy of `Benchmark: a song scrolling continuously as it plays`, not kept in the
repository. The copy ran the same day and build, at 3440 x 1400 and 180 frames a second, for 1,200 frames, with a
`SamplingProfile` every 0.25 ms (16,406 samples inside the paint):
- **The paint:** a mean of 3.44 ms, a median of 3.31, a 95th percentile of 4.24 and at most 6.26 ms.
- **The area:** 1.77 million pixels asked to repaint at each frame, the playlist's whole time line.
- **Outside the paint:** each frame's own work took 0.11 ms on average. The image's Direct2D end and JUCE's copy back
  (6.15 ms) are the benchmark's own and not the window's.

| A frame's paint, by what it went to | Share of the samples |
|---|---|
| The chord lane (`ChordLane::paint()`) | 41 % |
| ... of which each chord's name measured again (`GlyphArrangement::getStringWidth()`, which shapes the text anew) | 20 % |
| The clips (`ClipComponent::paint()`), mostly their notes | 17 % |
| The ruler | 14 % |
| The automation lanes, whose curves Direct2D makes into new geometry at each paint | 10 % |
| The lanes' grid and sections | 7 % |
| Across them all: Direct2D's transform set and reset around each shape, as the parts' fractional shift takes JUCE off its whole-pixel path | 18 % |
| Across them all: text drawn (`Graphics::drawText()`), of which 9 % JUCE finding its laid-out text again | 21 % |
| Across them all: memory allocated and freed | about 17 % |
| Across them all: Windows asked about the displays and the registry, the benchmark's own (below) | about 5 % |

That last share is DirectWrite reading the screen's text settings when a new Direct2D device context draws its first
text. JUCE makes a new context each time a `juce::Graphics` opens on a Direct2D image (`juce_Direct2DImage_windows.cpp`),
which the benchmark does at every frame. The window makes its context once (`Direct2DHwndContext::prepare()`), so the
window doesn't pay it.

#### Text laid out once

The chord names, the ruler's bar numbers and the clips' names are now laid out once and drawn from what was kept
(`ui::KeptText`, `src/ui/theme/KeptText.h`; JUCE workaround W73). Before, each frame shaped them again with
`getStringWidth()` and searched `drawText()`'s cache for them. The same one-off benchmark compared the two builds on a
quiet machine: built from 0a31b985 without the change and with it, run alternately, two runs of each, 2026-12-11. Three
earlier pairs, run the same way before the change's review, agreed.

| 1,200 frames at 180 Hz, a paint (ms) | Mean | Median | 95th percentile | Most |
|---|---|---|---|---|
| Before, run 1 | 3.89 | 3.76 | 5.29 | 20.35 |
| Before, run 2 | 4.16 | 4.03 | 5.73 | 8.33 |
| After, run 1 | 2.62 | 2.48 | 3.64 | 6.48 |
| After, run 2 | 2.35 | 2.21 | 3.13 | 18.50 |

So the paint is about 37 % shorter at the mean and 35 to 40 % at the 95th percentile. The most is one frame's and
varies with what else the machine did. The frame's own work went from 0.15 to 0.12 ms.

| A frame's paint after the change, by what it went to | Share of the samples |
|---|---|
| The clips, of which their notes 21 % | 24 % |
| The chord lane | 21 % |
| The automation lanes | 15 % |
| The ruler, with the benchmark's own display query | 14 % |
| The lanes' grid and sections | 10 % |
| Across them all: Direct2D's transform set and reset around each shape and run of text, now the largest share | 26 % |
| Across them all: the kept texts drawn (`KeptText::draw()`) | 16 % |

The transform's set and reset comes from the time line's fractional shift (`TimelineParts::setShift()`): each part is
drawn moved by a fraction of a pixel, which takes JUCE's Direct2D context off its whole-pixel path. Keeping the parts
as pictures while the song scrolls, placed at the fraction, would remove it (`docs/backlog.md`).

The live frame log hasn't been taken again since the change.
