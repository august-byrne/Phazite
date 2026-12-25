# Drum Sampler

*Design section 9.*

A pad on every MIDI note, 128 in all, each playing up to four sounds with its own envelope, tuning, filter and choke
group. A new drum sampler plays a default kit that comes with Phazite, on General MIDI's drum notes from the kick at
note 36, so that it needs no files.

## Parameters

Every pad has the same 25 parameters, named after its note: "Pad 38 Level". The tables below write "Pad N". The
editor shows the selected pad's controls under the short labels given in its part's name ("Level", "Pan"). The only
default that differs between pads is Choke: pads 42, 44 and 46 (the closed, pedal and open hats) start in group 1.
Automation's menus list a pad's parameters under the pad, for the pads that play a sound.

### Sound

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Pad N Start | 0 to 95 % | 0 % | Where in its sound the pad starts, from its end while reversed. |
| Pad N Reverse | Off, On | Off | Plays the sound backwards. |
| Pad N Attack | 0 to 200 ms | 0 ms | A fade in from silence. |
| Pad N Hold | 0 ms to 10 s | 10 s | How long it stays at full level after the attack. At its longest, 10 s, the whole sound plays. |
| Pad N Decay | 1 ms to 5 s | 200 ms | The time it takes to fall to silence (-60 dB) after the hold, or, gated, after the note's end. |
| Pad N Mode | Trigger, Gate | Trigger | Trigger plays on however short the note; Gate starts the decay at the note's end. |

### Pad

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Pad N Level | -48 to +12 dB | 0 dB | The pad's level. |
| Pad N Pan | Left to right | Center | The pad's place between left and right. |
| Pad N Velocity | 0 to 100 % | 100 % | How much a softer hit turns the pad down: at 0 % not at all, at 100 % as the velocity says. The editor's label is Pad Velocity. |
| Pad N Choke | Off, 1 to 8 | Off (1 for pads 42, 44 and 46) | Its choke group: a hit on a pad stops the other pads in its group. |
| Pad N Cut Itself | Off, On | Off | A new hit stops what the pad still plays of its earlier hits, fading it over 10 ms, as an MPC pad set to Mono or FL Studio's Cut Itself does: for an 808's boom, whose hits shouldn't pile up. Off, they ring on under each other, as a ride or a crash should. |
| Pad N Mute | Off, On | Off | A muted pad plays nothing, and fades out if it rings. The pad's key: a click. |
| Pad N Solo | Off, On | Off | While any pad is soloed, only the soloed pads play. The pad's key: a right-click. |

### Pitch

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Pad N Tune | -24 to +24 semitones | 0 semitones | The pad's tuning. |
| Pad N Fine | -50 to +50 cents | 0 cents | Fine tuning. |
| Pad N Sweep | -48 to +48 semitones | 0 semitones | How far above (or below) its pitch a hit starts, sweeping back to it as a synthesized kick or tom does. |
| Pad N Sweep Time | 1 ms to 2 s | 50 ms | How fast it sweeps back: the sweep's time constant. |

### Layers

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Pad N Layer Mode | Stack, Velocity, Round Robin, Random | Stack | How the pad's sounds share its hits: all at once; one by how hard it is hit, the softest hits the first's, the range split evenly; each in turn; or one at random, never the same twice in a row. |
| Pad N Layer 1 to 4 Level | -48 to +12 dB | 0 dB | Each layer's level against the others'. |

### Filter

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Pad N Filter On | Off, On | Off | Whether the pad goes through its filter; off, its sound passes as it is. The Filter part's switch. |
| Pad N Filter | Low Pass, High Pass, Band Pass | Low Pass | The pad's filter. The editor's label is Type. |
| Pad N Cutoff | 20 Hz to 20 kHz | 1 kHz | The filter's frequency. |
| Pad N Resonance | 0 to 100 % | 0 % | How much the filter rings at its cutoff. |
| Pad N Velocity to Cutoff | 0 to 48 semitones | 0 semitones | How far a hit at velocity 0 closes the filter; a harder hit closes it less. The editor's label is Filter Velocity. |

### Output

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Output | -24 to +6 dB | 0 dB | The level of everything the sampler plays on its own track. A pad on a track of its own doesn't go through it. |

## How it works

**A hit.** A note starts a voice for the pad's sound, or one for each of its sounds in Stack mode. The voice reads the
sound from Start, forwards or reversed, at the pad's tuning, through an envelope: the attack, a hold at full level,
then an exponential decay to -60 dB. In Gate mode the note's end starts the decay, even during the attack. Sweep bends
the pitch at the start and lets it fall back exponentially. Then comes the pad's filter, a 12 dB per octave
state-variable filter (Cytomic's form) whose band-pass is at full level at its centre, and the pad's level, its layer's
level, velocity and pan.

A pad's level, pan and filter follow their values as it rings, so automation and a turned knob are heard at once.
Everything else is set as the pad is hit.

**Reading the sound.** A pad that is untuned and whose sound is at the engine's sample rate plays its samples as they
are. Otherwise it reads between them with a Kaiser-windowed sinc of 16 zero crossings a side whose cutoff follows how
fast it is read (`src/devices/dsp/SincReader.h`), so that the top octave keeps its level and a pad tuned up doesn't
alias.

**Voices.** There are 32. A sound swapped while a pad plays fades out over 5 ms: a block takes the sound given last as
it begins, one given and replaced before a block took it is freed at once (so a sampler that plays nothing holds at most
the sound each layer plays and the newest), and one a block took is freed once a block has ended with no hit on it. A hit when all are busy takes the quietest of those dying away (decaying, or fading as a choke
or a cut stops them), or with none, the oldest, and what that voice played fades out over 5 ms from a copy of it, while
the new hit starts at once, as the synths take theirs. A choked, cut or muted voice fades out over 10 ms.

**Sounds.** Each pad has four layers. A layer plays a factory sound, kept in the project by its name, or a sound file,
which the project copies into its Audio folder and of which the pad plays the first 30 seconds. A sound dropped on a
pad, or tried with Swap and kept, plays over the pad's kit sound; Reset puts the kit's sound back, and Clear takes a
sound off another layer. The sampler swaps a sound in while it plays without the audio thread waiting or freeing
memory.

**Factory sounds.** Every factory sound is made the first time it is needed, with a fixed seed so that it comes out the
same every time (`src/devices/drums/FactoryDrums.h`). There is the default kit, and a kit of sixteen sounds for each of
the ten kit presets. A kit's sounds peak at -6 dB, and its preset balances them; the default kit's are balanced
themselves. The classic drum machines' voices are made as their circuits make them, after Werner, Abel and Smith's
analyses of the 808's bass drum and cymbal and the machines' service notes (`src/devices/drums/DrumMachines.h`). The
Acoustic and the Percussion kits are real drums, kept as measurements ("Drums made of measurements", below), and the
default, the House and the Lo-Fi kits are made of those and of the machines'. A kit's sounds are made together, on up to
eight threads: 0.04 s for the default kit on an eight-core PC, 0.08 s for the slowest. The largest, the Acoustic kit, takes
24 MB. [presets.md](../../presets.md) describes the kits and how they are named and leveled.

**How hard it is hit.** A real drum hit softer is duller, not only quieter, so a measured drum has up to four hits, from
soft to hard, all as loud as each other. A hit plays the one its velocity falls in, the range split evenly, and the pad's
Velocity turns it down as any sound's. They are one sound: the pad's layers stay the user's.

**A pad on a track of its own.** Own Track gives the selected pad a track right after the sampler's, named after what
the pad plays and in the sampler's track's colour, a thin row in the [playlist](../playlist.md) while it holds no
clips. The pad's sound then leaves the sampler's track and plays through its own track's effects, sends and fader, not
through the sampler's Output, and any device's [sidechain](../devices.md) can listen to it as to any track but the
sampler's own, whose sound it comes from. The engine has the sampler play that pad into a buffer of its own, which the
pad's track adds up (`src/engine/nodes/PartOutput.h`). The sampler's track's mute and solo cover its
pads on tracks of their own, and a pad's track has its own mute and solo too. Clicking Own Track again brings the pad
back and deletes its track. Each is one undo step. Removing or replacing the sampler, or deleting its track, deletes
its pads' tracks in the same step, as a Drum Rack's chains go with it in Ableton Live; a pad's track that holds clips
stays, a plain track. A track whose drum sampler has pads on tracks of their own can't be
frozen or bounced, since that would leave those pads out.

**In the piano roll,** a drum track's rows are the sampler's pads that play a sound, named after what they play, and
any other note its clips play (see [the piano roll](../piano-roll.md)).

### Drums made of measurements

A drum's hit is a skin's few ringing modes and a lot of noise. So a file of real drums (`resources/drums/`, compiled into
the program; `src/devices/drums/MeasuredHits.h` has its form) holds, for each hit:

- its modes, up to sixteen: each one's pitch, and its level and how far its phase has come at 39 times, the first two
  0.7 ms apart and each step 1.22 times as long as the last;
- what is left, the stick, the snares and all of a cymbal, as noise: its level in 36 bands at the same times, and its
  spectrum, a level every 16 Hz up to 18 kHz;
- what isn't in its middle, as noise in 18 bands.

Levels are in steps of 2 dB, phases in hundredths of a turn. A hit is some 4 kB. At another pitch it is the same drum
tuned, which rings as long: six toms are two, measured.

What it takes was found with one beat, played on a recorded kit and on what each way made of its numbers. A sound
classifier (AudioSet's labels) said how surely it heard a drum kit, and a model of listeners' ratings (Audiobox
Aesthetics) how much they would enjoy it (2026-12-25):

| The beat | A drum kit | Enjoyment, of 10 |
|---|---|---|
| The recorded kit | 0.76 | 6.7 |
| Noise in 72 bands | 0.26 | 6.1 |
| The same, with a skin's modes by their levels alone | 0.09 | 5.5 |
| The same, with their phases too | 0.27 | 6.4 |
| The file: with the noise's own spectrum too, in 36 bands | 0.75 | 6.6 |
| The default kit before it | 0.10 | 5.4 |

- **A mode's phase matters**, as a skin's pitch falls while it settles and its modes beat in pairs. Kept by their levels
  alone the kick and the toms were worse than noise.
- **A cymbal is hundreds of narrow lines.** Noise that is even within its bands hisses where it should shimmer, however
  many the bands; a level every 32 Hz was already enough.
- **Bands side by side need noises of their own.** On one noise they cancel where they meet, as their filters turn it
  opposite ways there: a snare's wires came out 8 dB too quiet.

Against its recording, a made hit's spectrum from one moment to the next is 3 to 4 dB off on average, as far as two takes
of one noise are from each other.

`tools/instruments/hits.py` makes the files from recordings that anyone may use
([its README](../../../tools/instruments/README.md)).

## Its editor

`src/ui/devices/DrumSamplerEditor.h`, on the frame every editor shares (see [Devices](../devices.md)): a **Main** view
with everything a pad needs to be set on one screen, and a **More** view, side by side where the dock has room for both
(1192 by 398 pixels does). Main shows whole, with no pages or tabs, at the default dock (552 by 260); a narrower dock
shows the pads on a page of their own and the pad's panel on another.

- **The kit's name** in the header, at its left over the pads: the factory kit most pads play ("808 Kit"), or "Kit"
  where the pads play no factory kit. It names the pads on every page and while More shows, and takes no row from them.
  At the header's right it would meet the track's name at the end of the Devices view's tab row and read as a part of it.
- **Pads**, pinned at the left of Main. Sixteen at a time, in four rows of four, the lowest at the bottom left; at first
  the default kit's sixteen from note 36. Beside them is a map of all 128, four across with the lowest at the bottom:
  pads that play a sound are filled and light as they play, the selected pad is outlined and the sixteen shown are
  framed. A click or a drag on the map, its up and down arrow keys, or the mouse wheel over the pads, show others a row
  at a time; Page Up and Page Down on the map move by sixteen.
- Each pad shows its note, what it plays (an empty pad shows, faintly, the drum General MIDI puts on its note), its
  choke group in its corner ("C1"), M while it is muted and S while it is soloed. A pad with more than one layer says
  how many more ("Snare +1"). Pads light as they play.
- **A pad's name is shown without the kit's shared word**: "Kick", "Snare 2", "Closed Hat" rather than "808 Kick". The
  shared word is the words every one of the kit's sixteen factory sounds begins with ("808" for the 808 kit's; the
  default kit's sounds share none), and only a factory sound of the kit the header names loses it. A name that is only
  the shared word, a kit with none, a sound file and another kit's sound show their whole name. This is how the name is
  shown, never what is saved: projects, presets and the piano roll's drum rows keep the whole name.
- Pressing a pad plays it at once, as a drum machine's pad sounds as it is hit: softly at its bottom edge (25 %), fully
  at its top; Enter on a pad that has the keys plays it at 80 %, and a right-click as the button goes up. Either selects
  it; the panel beside the pads and More show the selected pad. A sound dropped on a pad from the browser or the
  system's file manager plays there.
- **The pad's panel**: its note and name with Reverse, Swap and Reset, then its key, last in the row (where the name
  doesn't fit beside the buttons, a third of the dock, the name and the key over them). The key is the pad's mute and
  solo, as a track's: a click mutes the pad, a right-click solos it alone, Ctrl+right-click adds it to the pads soloed; a
  right-click on the pad's name shows Mute and Solo, each that parameter's menu (Automate, MIDI Learn,
  Modulate), as the key's own right-click solos. It is on the selected pad's row, not on each pad: the pads are small, a click and a right-click on one already play and
  select it, and each shows M and S in its corner; its sound drawn as it plays (reversed, from its
  end) with its envelope over it and a line where it is as it plays. Its start, and the ends of its attack, hold and
  decay, are handles dragged sideways, each drag one undo step. Under the drawing two rows: Start, Attack, Hold, Decay
  and Choke; then Tune, Fine, Level, Pan and the sample mode: Trigger over Gate in a knob's cell, unnamed (their words
  say what they are), as Ableton's Simpler stacks them, since across they would make the default dock page. Where the
  dock is a third as wide, the pads are a page and the panel another, its sound and its two rows under tabs, the name its sound's alone where
  the pad's note doesn't fit beside the buttons.
- **More**: the pad's **Filter**, the block the instruments share, its switch in its title (its controls faint while it
  is off), its Type the pictures of its three responses, as the [Synth](synth.md)'s filter Type shows them (three
  buttons where the part's row has the room to spare, else a list with the pictures, as in each dock), and Filter
  Velocity (its response isn't drawn, so the pad's Cutoff and Resonance are knobs alone, with no dot to drag, as the
  Sampler's); its **Sweep** (Sweep, Sweep Time); the **Kit Level**, the sampler's output that every pad goes through but
  one on a track of its own, a knob alone at the right end of the filter's column, or at the editor's right end while More
  shows beside Main, untitled as its name says what it is (a title over a single knob would say it twice); its **Layers**: Layer Mode, and for each layer its number and what it
  plays, or "Empty" as the pad's panel says of a pad with no sound (short enough to show whole at a third of the dock),
  with its level and a Clear button (a sound dropped on a layer replaces what it plays, as its tooltip says); and the
  **Pad**: Pad Velocity and Cut Itself, with **Own Track** under them, lit while the selected pad plays on a track of
  its own.

Swap tries sounds from the [browser](../browser.md) on the selected pad in place.

## Limits

- Velocity layers split the range evenly: a layer has no velocity range of its own and layers don't crossfade.
- A pad's sound has a start but no end marker and no loop, and nothing stretches it to the song's tempo.
- The pad's filter has three types at one slope and no envelope of its own.
- No effects or sends for a pad inside the sampler: a pad that needs its own goes on a track of its own.
- A pad is fixed to its note: pads can't be dragged to move or copy them.
- A track whose pads play on tracks of their own can't be frozen or bounced.
- No recording comes with it: its kits are synthesized, or made of measurements. A measured drum plays the same hit each
  time at the same velocity: it has no other takes to alternate with.
- Sounds read from floating-point files aren't checked for values that aren't numbers.
- A press anywhere on the sound's drawing takes the nearest envelope handle, however far it is (a drag then moves it
  from where it is, as far as the pointer goes). A right-click there shows the nearest handle's menu, and a double-click puts it
  back.
- Pads light as they play but have no level meters.

## Listening set

Ten minutes, on a drum track, with a snare sample of your own for the layers. Stage 6 changed the pads' press (S6.9).

| What to play | The setting | Listen for |
| --- | --- | --- |
| A beat of kick, snare and hats | A new Drum Sampler, its default kit | Each hit starts at once, its tail ends without a click, the kit even in level |
| The kick held long, then short notes | `Drum Sampler/Kits/808 Kit` | The kick's boom rings on its decay whatever the note's length (Trigger); its start is whole |
| The editor's pads, pressed near their bottom edge, then near their top | Any kit | Each pad sounds on the press, soft at the bottom, full at the top (S6.9; hand check E21) |
| A closed hat right after an open one, sixteenths | `Drum Sampler/Kits/909 Kit`; both hats in Choke group 1 | The closed hat cuts the open one at once, without a click (a 10 ms fade) |
| A snare up an octave and down an octave | Tune +12, then -12 semitones | Up, the crack stays bright without a whistle; down, a thicker snare, its tail longer (the sinc reader) |
| A kick with a pitch drop | Sweep +24 semitones, Sweep Time 40 ms | The drop sounds the same on every hit, and its click follows the Sweep Time |
| A snare roll that swells from soft to hard | Two snare sounds on one pad, Layers by velocity | Whether the step where the soft layer gives way to the hard one is heard: layers split the range evenly and don't crossfade, the Limits' weakest place |

## Verdict

- An untuned pad at the engine's rate plays its samples as they are; others read through the same sinc reader as the
  Sampler; 32 voices, a hit stolen by fading the quietest over 5 ms, and pads on tracks of their own (this page). No
  measure of the kits' sound against the machines they recreate is written down beyond the presets' leveling.
- Against a drum sampler of a plug-in maker: no velocity range or crossfade for each layer, no round robin, no end
  marker or loop on a pad, no filter envelope, no effects inside a pad, and no recorded kits (no backlog row).
- **Near it: layers with velocity ranges that crossfade, and a pad's end, loop and filter envelope** (by
  measurement; to be confirmed by ear).

## In the code

- DSP: `src/devices/drums/DrumSampler.h`, `src/devices/drums/DrumSampler.cpp`; the factory sounds,
  `src/devices/drums/FactoryDrums.h`, made by `src/devices/drums/MeasuredHits.h` (of `resources/drums/`),
  `src/devices/drums/DrumMachines.h` and `src/devices/drums/DrumSynthesis.h`. Shared: `src/devices/dsp/SincReader.h`.
- Engine: `src/engine/nodes/PartOutput.h` (a pad's sound on a mixer channel of its own).
- Model: `src/model/devices/internal/DrumKit.h` (what each pad's layers play, sounds put on pads, a pad on a track of
  its own), `src/model/devices/internal/DeviceFiles.h` (the project's copy of a sound file),
  `src/model/devices/SwapModel.h` (Swap).
- Editor: `src/ui/devices/DrumSamplerEditor.h`, `src/ui/devices/DrumSamplerEditor.cpp`; the piano roll's drum rows,
  `src/ui/pianoroll/DrumRows.h`.
- Presets: `resources/presets/Drum Sampler/Kits/`, described in [presets.md](../../presets.md).
- Tests: `tests/DrumSamplerTests.cpp`, `tests/DrumSamplerEditorTests.cpp`, `tests/DrumSynthesisTests.cpp`,
  `tests/MeasuredHitTests.cpp`, `tests/DrumRowTests.cpp`, `tests/AntialiasingTests.cpp`, `tests/SwapTests.cpp`,
  `tests/FactoryPresetTests.cpp`; the parameters in the test vector `tests/golden/format/devices.json`.
