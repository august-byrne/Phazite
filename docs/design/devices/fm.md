# FM

*Design section 9.*

A four-operator FM synth for electric pianos, bells, basses, brass, mallets, organs and synthesized percussion. Each
operator is an oscillator with its own envelope; an algorithm says which operators are heard and which bend the others'
waves. A new FM plays a soft electric piano, so that it is a finished sound from the start.

## Parameters

Parameter names are the ones automation and modulation list. The editor shortens some of its labels, as noted.

### Algorithm and Timbre

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Algorithm | Stack, Two Into Stack, Chain And One, Three Into One, Two Pairs, Stack And One, One Into Three, Four Carriers | Two Pairs | Which operators modulate which, and which are heard (the carriers). See the list below. |
| Timbre | 0 to 200 % | 100 % | Turns every modulator's depth and every operator's feedback up or down at once: 0 % is none, 100 % as set, 200 % twice as deep. Feedback never goes past its full depth. |

The eight algorithms, with operator 4 the highest (`4 > 3` reads "4 modulates 3", `|` separates what is heard side by
side):

| Algorithm | Shape | Carriers |
| --- | --- | --- |
| Stack | 4 > 3 > 2 > 1 | 1 |
| Two Into Stack | 4 and 3 > 2 > 1 | 1 |
| Chain And One | 4 > 3, and 3 and 2 > 1 | 1 |
| Three Into One | 4, 3 and 2 > 1 | 1 |
| Two Pairs | 4 > 3 \| 2 > 1 | 1 and 3 |
| Stack And One | 4 > 3 > 2 \| 1 | 1 and 2 |
| One Into Three | 4 > 3, 2 and 1 | 1, 2 and 3 |
| Four Carriers | 4 \| 3 \| 2 \| 1 | all four |

### Each operator

Every operator has the same 19 parameters, named "Op 1 ..." to "Op 4 ...". The defaults that differ between operators
are in the second table.

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Op N On | Off, On | On | Switches the operator on or off. |
| Op N Wave | Sine, Triangle, Saw, Square | Sine | Its wave. Triangle, saw and square are band-limited. |
| Op N Feedback | -100 to +100 % | see below | Feeds its own wave back into itself: above 0 toward a saw (every harmonic), below 0 toward a square (odd harmonics only). Brightest at 50 % either way; further, rougher, and toward noise at 100 %. |
| Op N Start Phase | 0 to 360° | 0° | Where in its wave it starts each note while the synth's Phase is Reset. Nothing while Phase is Free. |
| Op N Ratio | 0.5 to 32, in steps of 0.5 | see below | Its pitch as a multiple of the note's. |
| Op N Fine | 0 to 0.49, in steps of 0.01 | 0 | Added to the ratio, for pitches between its steps. |
| Op N Detune | -50 to +50 cents | see below | Pulls it off its ratio, so that two operators a few cents apart beat. |
| Op N Fixed | Off, On | Off | Plays it at Frequency whatever the note, rather than at a ratio of the note's pitch. |
| Op N Frequency | 1 Hz to 10 kHz | 440 Hz | Its frequency while Fixed is on. |
| Op N Level | 0 to 100 % | see below | A carrier's loudness, or a modulator's depth: how strongly it bends what it modulates. |
| Op N Velocity | 0 to 100 % | see below | How much a note's velocity changes its level: on a carrier louder, on a modulator brighter. |
| Op N Key Scale | -100 to +100 % | see below | How its level follows the key. At 100 %, half the level for each octave above middle C and double for each below; below 0 the other way. |
| Op N Attack | 0.5 ms to 10 s | see below | The time its envelope takes to reach its peak. |
| Op N Decay | 0 ms to 10 s | see below | The time it then takes to fall to its sustain. |
| Op N Sustain | 0 to 100 % | 0 % | Where it stays while the key is held. |
| Op N Release | 0.5 ms to 10 s | see below | The time it takes to fall silent after the key is let go. |
| Op N Attack Curve | -100 to +100 % | -15 % | How the attack bends: 0 % is a straight line, below it fast at first and slowing into its target, above it slow at first. |
| Op N Decay Curve | -100 to +100 % | -46 % | The same for the decay. |
| Op N Release Curve | -100 to +100 % | -46 % | The same for the release. |

| Default | Op 1 | Op 2 | Op 3 | Op 4 |
| --- | --- | --- | --- | --- |
| Ratio | 1 | 14 | 1 | 1 |
| Detune | +4 cents | 0 cents | -4 cents | 0 cents |
| Level | 100 % | 30 % | 100 % | 45 % |
| Velocity | 25 % | 90 % | 25 % | 70 % |
| Key Scale | 0 % | 25 % | 0 % | 0 % |
| Feedback | 0 % | 0 % | 0 % | 10 % |
| Attack | 1 ms | 0.5 ms | 1 ms | 1 ms |
| Decay | 3 s | 350 ms | 2.5 s | 1.2 s |
| Release | 400 ms | 300 ms | 400 ms | 300 ms |

### Pitch Envelope

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Pitch Amount | -48 to +48 semitones | 0 semitones | How far above (or below) its pitch each note starts. The editor's label is Amount. |
| Pitch Decay | 1 ms to 2 s | 60 ms | How fast the pitch falls back to the note's. The editor's label is Decay. |
| Key Time | 0 to 100 % | 25 % | How much shorter every envelope is up the keys. At 100 %, half the times for each octave above middle C and double for each below, between an eighth and eight times. |

### Voice

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Voices | Poly, Mono | Poly | Poly plays up to 16 notes; Mono plays one, legato. The editor's label is Mode. |
| Glide | 0 ms to 2 s | 0 ms | How long the pitch takes to move from the last note to the new one. |
| Bend Range | 0 to 24 semitones | 2 semitones | How far the pitch wheel bends the pitch. The editor's label is Bend. |
| Phase | Reset, Free | Reset | Reset starts every operator at its own Start Phase at each note, so that a note sounds the same every time; Free lets the operators run on from where they were. |
| Spread | 0 to 50 cents | 0 cents | Above 0, each note plays twice, that far apart, the lower on the left and the higher on the right. |
| Level | -36 to +6 dB | -6 dB | The synth's output level. |

### Filter

The filter is switched by the switch at its title (Filter On).

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Filter On | Off, On | Off | Switches the filter on or off. |
| Filter Type | Low Pass, High Pass, Band Pass, Notch, Comb +, Comb -, Vowel, Phaser, Sample & Hold | Low Pass | The filter's type, the same nine the [Synth](synth.md) and the [Filter](filter.md) have. |
| Cutoff | 20 Hz to 20 kHz | 5 kHz | The filter's frequency. |
| Resonance | 0 to 100 % | 10 % | How much the filter rings at its cutoff. |
| Filter Slope | 12 dB, 24 dB | 24 dB | The slope per octave. |
| Filter Envelope | -48 to +48 semitones | 0 semitones | How far the filter's envelope opens the cutoff, or closes it below 0. At 0 the envelope does nothing. The editor's label is Amount, in the Filter Envelope's part. |
| Key Tracking | 0 to 100 % | 50 % | How much the cutoff follows the note. The editor's label is Key. |
| Filter Velocity | 0 to 100 % | 0 % | How far a softer note's cutoff falls: at 100 %, four octaves at velocity 0. |

### Filter Envelope

The filter's envelope is switched by the switch at its title (Filter Envelope On), as the [Sampler](sampler.md)'s is.

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Filter Envelope On | Off, On | On | Whether the envelope moves the cutoff: off, the cutoff stays where its key tracking, velocity and the LFO put it. |
| Filter Attack | 0 ms to 10 s | 1 ms | The envelope's attack. Key Time shortens the filter's envelope with the operators'. |
| Filter Decay | 0 ms to 10 s | 400 ms | Its decay. |
| Filter Sustain | 0 to 100 % | 20 % | Its sustain. |
| Filter Release | 0 ms to 10 s | 300 ms | Its release. |
| Filter Attack Curve | -100 to +100 % | -15 % | How the attack bends, as an operator's. |
| Filter Decay Curve | -100 to +100 % | -46 % | How the decay bends. |
| Filter Release Curve | -100 to +100 % | -46 % | How the release bends. |

### LFO

The LFO is switched by the switch at its title (LFO On).

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| LFO On | Off, On | Off | Switches the LFO on or off. |
| LFO Shape | Sine, Triangle, Saw Up, Saw Down, Square, Random | Sine | The LFO's wave. |
| LFO Target | Pitch, Timbre, Level, Cutoff | Pitch | What it moves: the pitch (up to a semitone either way), Timbre, the level (tremolo) or the cutoff (up to two octaves either way). |
| LFO Rate | 0.05 to 20 Hz | 5 Hz | Its speed. |
| LFO Depth | 0 to 100 % | 25 % | How far it moves its target. The mod wheel adds to it. |

## How it works

Each operator is a phase-modulated oscillator, as in every FM synth since the DX7: the operators that modulate it add
to its phase. Operators are only ever modulated by higher-numbered ones, so a voice works them out from operator 4 down.
The eight algorithms are Yamaha's 4-operator ones.

A modulator's depth is the square of its Level, up to 4π radians, and a carrier's gain is the square of its Level, so
that the knob turns evenly to the ear. Feedback at 100 % is 2π radians for what the operator puts out at its full
level, and it is averaged over the operator's last two samples so that it doesn't hunt. Negative feedback feeds back
the wave squared, which is the same in both halves of the cycle and so leaves only odd harmonics.

The operators run at twice the sample rate and come back down through polyphase IIR half-band filters
(`src/devices/dsp/Oversampling.h`), always, live and in renders alike, so that the sidebands FM makes above hearing
don't fold back down as aliasing. An operator whose frequency is above what that rate can play is silent. The saw and
triangle are read from band-limited tables, and the square is two such saws half a cycle apart. What is heard is the
carriers' sum, turned down by the square root of their number and by 5 dB more, so that changing the algorithm keeps
the level and chords stay under full scale. A DC blocker then takes away the offset that a modulator at its carrier's
ratio leaves (its first lower sideband at 0 Hz, as FM puts it there; a few cents apart, wandering at their beat and with
the modulator's envelope, as a new synth's electric piano has it): a 12 dB high-pass at 5 Hz, which keeps 20 Hz within
0.02 dB. What it can't take away are the sidebands that ratios a little apart from a whole multiple (Fine, Detune)
put a few hertz from 0 Hz: a blocker that took them would take the lowest notes too.

After the operators come the filter (`src/devices/dsp/MultimodeFilter.h`, with its own envelope, key tracking and
velocity, named and ranged as the [Sampler](sampler.md)'s, its envelope's stages as the [Synth](synth.md)'s Envelope
2's), and the output level. With Spread above 0 a voice plays two complete sets of operators, detuned apart, one on each
side, at twice the work.

Pitch, operator levels, the filter and the LFO are updated every 16 samples, on the song's own grid while it plays and
on a running count while it is stopped, as the [Synth](synth.md)'s. An operator's level follows the
square of a note's velocity, as far as its Velocity says, and what velocity and the key make of it is fixed as the
note starts.

Poly mode has 16 voices. Every note takes a voice of its own, a key played again too, so that what still rings of it
rings out over its release. With all voices busy, a new note takes the one that has rung out longest, or else the
oldest, which fades out over 3 ms from a copy of it in a place of its own (one for each voice, so a chord that takes
several at once fades each). Mono mode plays one voice, legato: it glides between held keys without starting the
envelopes again and goes back to a key still held when the newest is let go. The piano roll's slide and portamento
notes glide in both modes. The sustain pedal holds
notes, and the mod wheel adds to the LFO's depth.

## Its editor

`src/ui/devices/FmEditor.h`, in three views under tabs, as the [Synth](synth.md)'s editor has its own; a dock narrower
than a view shows it in pages (see [Devices](../devices.md) for the frame every editor shares). In a maximized window
(1192 by 398) every view is whole.

**Operators** shows the four operators as a compact overview and one of them large:

- **Algorithm**, down the left: its name between two arrows that step through the eight (the arrow keys too), and its
  picture. Each operator is a box with its number: the carriers in the device's colour along the line to the output,
  the modulators in modulation's colour over what they modulate, an operator that is fed back with a loop at its side,
  the selected one on a wash. The boxes glow with the newest note's envelopes. A click on the picture shows all eight
  algorithms, each with what it is good for; a click on one plays it, as one undo step. Under the picture, the
  harmonics: a bar for each half harmonic up to the 16th of what the operators make together, as a note strikes or as
  the newest note plays. Under them, Timbre.
- **The overview**, a table of value strips, an operator to a row: its number in its role's colour, what it does in
  this algorithm ("Heard", or what it modulates, "→ 1") and its switch at the head's end, then its Level, its Ratio (its frequency in the
  same column while it is fixed, the column still named Ratio) and its Fine (still while it is fixed), each column
  named once over it. An operator switched off shows faint, its strips still. A click on a row, its head or one of its
  strips, selects the operator; the operator under the pointer lights its box in the picture. Narrower than the table
  wants, the heads show the number and the switch alone.
- **The selected operator**, beside the overview: its envelope as one picture, whose points drag and whose stages bend,
  over Attack, Decay, Sustain and Release; its tone (the wave's four pictures, each named in its tooltip, over Feedback
  and Start Phase, still while the phases run free); its pitch (Fixed and Detune) over its scaling (Velocity and Key
  Scale); and its stages' curves (Attack Curve, Decay Curve, Release Curve). The first two parts say the operator's
  number ("Op 2 Envelope", "Op 2 Tone"). While the operator is off, its parts show as its strips in the overview do:
  their titles faint, their controls faint and still, each keeping its menu and its tooltip. The editor keeps the
  operator selected while it lives, as what it shows rather than an undo step; operator 1 at first.
- In the default dock (552 by 260) the first page holds the algorithm, the overview and the selected operator's
  envelope; the second its tone, its pitch over its scaling, and its curves. At a third of the dock the header shows
  the three views as one list, as every editor's header does where its views' tabs don't fit.

**Voice & Pitch Envelope** shows the Pitch Envelope (Amount and Decay), then the Voice (Mode, Glide, Bend, Key Time,
Phase and Spread; Key Time shortens every envelope up the keys), and the Level last, as every instrument has it: at the
editor's right end while views show side by side in a dock wide enough for it beside them (a 2560 by 1440 window's).

**Filter & LFO** shows the **Filter** with its response drawn as the Synth's is, a dot on the curve at the cutoff that a
drag moves (the cutoff sideways, the resonance up and down), switched on at its title, its **Filter Envelope** beside it,
switched on at its own title as the [Sampler](sampler.md)'s is (faint while either is off), and the **LFO** with its
wave drawn, switched on at its title. They are the blocks the Synth and the Sampler share, their controls in one order:
the Filter's Type (a list with each type's response drawn, as the Synth's), Slope (faint for a type it doesn't shape), Cutoff, Resonance and Key, then Velocity; the
envelope's Attack, Decay, Sustain and Release, then its curves named in full and its Amount; the LFO's Shape (a list with each
shape's wave drawn, as the Synth's; six picture buttons where the part has the room for them), Rate and Depth, then its Target.

Each operator control's tooltip says what it does in the operator's present role: a carrier's Level is how loud it
plays, a modulator's how bright it makes what it bends.

## Limits

- Four operators and eight fixed algorithms: no six-operator sounds, no import of DX7 or other FM patches, no routing
  matrix and no algorithms of the user's own. FM8, Dexed and Sytrus have six operators and 32 algorithms or a matrix.
- Envelopes are ADSRs whose stages bend: no multi-stage or looping envelopes, no DX-style rates and levels.
- Key scaling is one slope around middle C: no breakpoint and no separate curves below and above it.
- One LFO for the whole synth, free-running, with one target: no tempo sync, no restart at each note, no amount for each
  operator, and at most a semitone of pitch.
- Expression is the pitch wheel, the mod wheel (LFO depth) and the sustain pedal: no aftertouch, no MPE, no modulation
  matrix inside the synth. The track's [modulators](../automation-and-modulation.md) reach every parameter, but not per
  voice.
- Unison is Spread's two voices only; operators have no pan of their own, and waves can't be drawn.
- Pitch, operator levels and the cutoff are set once every 16 samples and not smoothed between, so fast modulation
  moves in steps.
- Oversampling is fixed at twice the rate: there is no higher quality setting for very bright sounds.
- Its voices play one after another, every operator of a voice until all its carriers have let go: four voices
  packed into vector lanes, and operators skipped once their envelopes have ended, are declined (the owner,
  2026-12-05; [decisions.md](../decisions.md), "Engineering"). Its heaviest patch takes 29 % of a core
  ([performance.md](../../performance.md), "Where the instruments' time goes").
- The filter is linear: it doesn't self-oscillate and has no drive.
- An operator's settings can't be copied onto another, and there is no randomizer.
- The editor shows one operator's envelope, tone, pitch and scaling at a time; the overview shows all four's levels and
  ratios.

## Listening set

Ten minutes, on a track of its own. Stage 6 changed nothing in the FM synth, so this set judges it as it stands.

| What to play | The setting | Listen for |
| --- | --- | --- |
| Chords in the middle of the keys, soft then hard | A new FM, at its defaults (a soft electric piano) | Soft notes are darker as well as quieter, hard ones bark, and two operators a few cents apart beat gently |
| A held chord | A new FM; step through the eight algorithms with the arrows | The tone changes and the level stays about the same at each |
| A held low note, C2 | Algorithm Stack, Op 4 Feedback at +50 %, then -50 %, then +100 % | +50 % a saw's brightness, -50 % hollower (odd harmonics), +100 % rough toward noise, without a jump in level |
| A melody from C6 to C8 | `FM/Mallets/Bell`, then Timbre at 200 % | Bright bells with no tone that moves against the melody (the operators run at twice the rate, always); yours to judge at 200 % |
| A bass line with overlapping notes | `FM/Bass/FM Bass`, Voices Mono, Glide 80 ms | Overlapping notes slide without the attack starting again; detached ones strike |
| A log drum at four velocities | `FM/Percussion/Log Drum` | Each hit's pitch drop is the same every time (Phase Reset), louder with velocity |
| A held note at C4: the test tone | Algorithm Four Carriers, Op 1 alone; LFO On, Target Level, Rate 20 Hz, Depth 100 % | Whether a buzz or roughness sits under the tremolo: the LFO moves the level in steps of 16 samples, the Limits' weakest place (the Synth's stepping measured -47 dB under its note before S6.7) |
| A held low note, C2 | Two Pairs; Op 2 Ratio 1 and Fine 0.01 | A slow wobble of a few hertz under the note (known bug 136, up to 0.083 of the note's level): whether you hear it at all |

## Verdict

- It runs its operators at twice the rate through half-band filters, always, and its DC blocker keeps 20 Hz within
  0.02 dB while it leaves 0.0085 of an offset at the defaults (this page; known bug 136). No measure of its aliasing
  or of its modulation's steps is written down.
- Against a six-operator FM synth it lacks two operators, 32 algorithms or a matrix, DX7 patches, multi-stage
  envelopes and breakpoint key scaling (no backlog row).
- Its pitch, levels and cutoff move in steps of 16 samples, where the Synth glides between steps since S6.7, and its
  Quality is fixed at 2x (no backlog row).
- One free LFO with one target, no aftertouch or MPE (backlog: "Modulation and expression in the Synth, the FM synth
  and the Sampler"); its filter is Clean only (backlog: "The Filter's Driven character for the FM synth's and the
  Sampler's filters").
- **Short of it: six operators or a matrix, modulation that glides between steps, and expression past the wheels**
  (by measurement; to be confirmed by ear).

## In the code

- DSP: `src/devices/fm/FmSynth.h`, `src/devices/fm/FmSynth.cpp`. Shared: `src/devices/dsp/Oversampling.h`,
  `src/devices/dsp/MultimodeFilter.h`, `src/devices/dsp/Envelopes.h`, `src/devices/dsp/Oscillators.h`,
  `src/devices/wavetable/Wavetable.h` (the band-limited tables).
- Editor: `src/ui/devices/FmEditor.h`, `src/ui/devices/FmEditor.cpp`, with the envelope, filter and LFO views of
  `src/ui/devices/SynthParts.h`.
- Presets: `resources/presets/FM/`, described in [presets.md](../../presets.md).
- Tests: `tests/FmSynthTests.cpp`, `tests/FmEditorTests.cpp`, `tests/FactoryPresetTests.cpp`; the parameters in the
  test vector `tests/golden/format/devices.json`.
