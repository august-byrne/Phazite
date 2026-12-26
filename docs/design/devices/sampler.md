# Sampler

*Design section 9.*

One sound played across the keys: held and looped as an instrument, played through as a one-shot, or cut into slices
that each sit on a key of their own; or, in its Instrument mode, an instrument of many recordings across the keys and
velocities, as an SFZ file describes one. A new sampler plays an 808 bass at C2 that Phazite synthesizes, so that it
plays a finished sound at once.

## Parameters

Parameter names are the ones automation and modulation list. The editor shortens some of its labels, as noted. Places
in the sound (the markers) are parts of its length, from 0 to 100 %.

### Sample

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Mode | Classic, One-Shot, Slice, Instrument | Classic | How the sound is played, or in Instrument an instrument: see "How it works". The editor shows it as buttons. |
| Start | 0 to 100 % | 0 % | Where what the sound plays begins. |
| Start Random | 0 to 100 % | 0 % | How far past Start a note may begin, drawn again at each note: at 100 %, anywhere in what it plays. The editor's label is Random. |
| End | 0 to 100 % | 100 % | Where what the sound plays ends. |
| Reverse | Off, On | Off | Plays the sound backwards. |
| Loop On | Off, On | Off | Classic: loops the sound between Loop Start and Loop End while a note is held. The editor's label is Loop. |
| Loop Start | 0 to 100 % | 67 % | Where the loop begins. |
| Loop End | 0 to 100 % | 100 % | Where the loop ends. |
| Crossfade | 0 to 50 % | 10 % | How much of the loop's length its seam crossfades over, with what comes before Loop Start. |
| Playback | Trigger, Gate | Trigger | One-Shot and Slice: Trigger plays to the end however short the note; Gate plays while the note is held. |
| Fade In | 0 ms to 1 s | 0 ms | One-Shot and Slice: a fade at the start. |
| Fade Out | 0 ms to 1 s | 10 ms | One-Shot and Slice: a fade before the end, and as a gated note is let go. |
| Slice By | Transients, Beats, Equal, Manual | Transients | Slice: where the sound is cut: at its hits, on a beat division, into equal parts, or only where slices were put by hand. |
| Sensitivity | 0 to 100 % | 50 % | Slicing by Transients: how many of the sound's hits slice it, from the strongest only to all of them. |
| Division | 1/32, 1/16T, 1/16, 1/16D, 1/8T, 1/8, 1/8D, 1/4T, 1/4, 1/4D, 1/2T, 1/2, 1/2D, 1 bar, 2 bars, 4 bars, 8 bars | 1/16 | Slicing by Beats: the note value of a slice. |
| Slices | 2 to 64 | 8 | Slicing by Equal: how many parts. |
| Play Through | Off, On | Off | Slice: a slice plays on past its end, to the end of the sound. The editor's label is Through. |
| Choke | Off, On | On | Slice: a slice cuts off the one playing. |

### Pitch

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Root | C-1 to G9 (notes 0 to 127) | C2 | The note that plays the sound at its own pitch. |
| Transpose | -48 to +48 semitones | 0 semitones | Moves every note's pitch. |
| Fine | -50 to +50 cents | 0 cents | Fine tuning. Loading a sound sets it to take back how far the sound is off its root note. |

### Voice

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Voices | Poly, Mono | Poly | Poly plays up to 16 notes (64 voices in Instrument); Mono plays one, legato. The editor's label is Mode. |
| Glide | 0 ms to 2 s | 0 ms | How long the pitch takes to move from the last note to the new one. |
| Bend Range | 0 to 24 semitones | 2 semitones | How far the pitch wheel bends the pitch. The editor's label is Bend. |
| Velocity | 0 to 100 % | 60 % | How much a softer note is turned down. |
| Level | -36 to +6 dB | -6 dB | The sampler's output level. |

### Amp

The amp envelope shapes Classic's notes. In One-Shot and Slice the fades shape a note instead, and the envelope doesn't
show.

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Attack | 0.5 ms to 10 s | 1 ms | The time the level takes to reach its peak. |
| Decay | 0 ms to 10 s | 300 ms | The time it then takes to fall to its sustain. |
| Sustain | 0 to 100 % | 100 % | Where it stays while the key is held. |
| Release | 0.5 ms to 10 s | 50 ms | The time it takes to fall silent after the key is let go. |
| Attack Curve | -100 to +100 % | -15 % | How the attack bends: 0 % is a straight line, below it fast at first and slowing into its target, above it slow at first. |
| Decay Curve | -100 to +100 % | -46 % | The same for the decay. |
| Release Curve | -100 to +100 % | -46 % | The same for the release. |
| Key Time | 0 to 100 % | 0 % | How much shorter the envelope's times are up the keys: at 100 %, half for each octave above the root and double for each below. |

### Filter

The filter is switched by the switch at its title (Filter On).

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Filter On | Off, On | Off | Switches the filter on or off. |
| Filter Type | Low Pass, High Pass, Band Pass, Notch, Comb +, Comb -, Vowel, Phaser, Sample & Hold | Low Pass | The filter's type, the same nine the [Synth](synth.md) and the [Filter](filter.md) have. |
| Cutoff | 20 Hz to 20 kHz | 3 kHz | The filter's frequency. |
| Resonance | 0 to 100 % | 15 % | How much the filter rings at its cutoff. |
| Filter Slope | 12 dB, 24 dB | 12 dB | The slope per octave. |
| Key Tracking | 0 to 100 % | 50 % | How much the cutoff follows the note. The editor's label is Key. |
| Filter Velocity | 0 to 100 % | 0 % | How far a softer note's cutoff falls: at 100 %, four octaves at velocity 0. |
| Filter Envelope | -48 to +48 semitones | +24 semitones | How far the filter's envelope opens the cutoff, or closes it below 0, while the envelope is on. |

### Filter Envelope

The envelope is switched by the switch at its title (Filter Envelope On).

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Filter Envelope On | Off, On | Off | Switches the filter's envelope on or off. |
| Filter Attack | 0 ms to 10 s | 1 ms | The envelope's attack. |
| Filter Decay | 0 ms to 10 s | 400 ms | Its decay. |
| Filter Sustain | 0 to 100 % | 20 % | Its sustain. |
| Filter Release | 0 ms to 10 s | 300 ms | Its release. |
| Filter Attack Curve | -100 to +100 % | -15 % | How the attack bends, as the amp's. |
| Filter Decay Curve | -100 to +100 % | -46 % | How the decay bends. |
| Filter Release Curve | -100 to +100 % | -46 % | How the release bends. |

### LFO

The LFO is switched by the switch at its title (LFO On).

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| LFO On | Off, On | Off | Switches the LFO on or off. |
| LFO Shape | Sine, Triangle, Saw Up, Saw Down, Square, Random | Sine | The LFO's wave. |
| LFO Target | Pitch, Cutoff, Level | Pitch | What it moves: the pitch (up to a semitone either way), the cutoff (up to two octaves either way) or the level (tremolo). |
| LFO Rate | 0.05 to 20 Hz | 5 Hz | Its speed. |
| LFO Depth | 0 to 100 % | 25 % | How far it moves its target. |

## How it works

**The three modes.**

- **Classic** plays the sound at the note's pitch against the root key, from Start to End, for as long as the note is
  held, through the amp envelope. With Loop on, a held note goes round between Loop Start and Loop End. The loop's seam
  crossfades at equal power with what comes before Loop Start, over Crossfade's part of the loop's length (at most
  half the loop, and no more than there is before Loop Start), so that it doesn't click.
- **One-Shot** plays the sound at the note's pitch from Start to End however short the note (Trigger), or while it is
  held (Gate), shaped by Fade In and Fade Out.
- **Slice** cuts what lies between Start and End into up to 64 slices, each on its own key from C2 (note 36) up, played
  at the sound's own pitch (Transpose, Fine and the pitch wheel still move it), triggered or gated, with the fades. With
  Choke a slice cuts off the one playing; with Play Through a slice plays on to the end of the sound.
- **Instrument** plays an instrument handed to the sampler (below) rather than its sound. With none it is silent.

**Instrument mode.** An instrument (`src/devices/sampler/SamplerInstrument.h`) is plain data, made off the audio
thread and never changed once made: its recordings (sources, `src/devices/core/SampleSource.h`, which give their samples
a run at a time, from memory or from a file as they play) and its regions, at most 16,384 regions and 4,096
recordings (more is refused). Each region is one recording on a range of keys and velocities, with how it plays there:

| Field | Unit and range | Default | What it holds |
| --- | --- | --- | --- |
| Keys | MIDI notes 0 to 127, both ends | 0 to 127 | The keys it plays on. |
| Velocities | 1 to 127, both ends | 1 to 127 | The velocities it plays at: a note's velocity from 0 to 1 is taken as round (127 v), at least 1. |
| Root | note 0 to 127 | 60 | The key that plays the recording at its own pitch. |
| Key tracking | cents a key, -1200 to 1200 | 100 | How far a key moves its pitch: 0 for an unpitched hit. |
| Tune | cents, -9600 to 9600 | 0 | Its tuning. |
| Volume | dB, -144 to +24 | 0 | Its level; -120 dB and under is silence. |
| Pan | -1 (left) to 1 (right) | 0 | Where it sits, as the mixer's pan: constant power, the middle at its level, a stereo recording's sides turned as a balance. |
| Start, End | samples of its recording; End not played | 0, the recording's end | What of the recording it plays (an SFZ end is End - 1). |
| Loop | none, continuous, while held | none | Round its loop for as long as it sounds, its release too; or only while its key or the pedal holds it, then on past the loop to End. |
| Loop start, Loop end | samples; Loop end not played | none | Within what it plays, at least 32 samples long, or no loop (an SFZ loop_end is Loop end - 1). |
| One-shot | on, off | off | Plays to End however short the note: no release and no loop. |
| Envelope | delay, attack, hold, decay, release: seconds, 0 to 100; sustain 0 to 1 | 0, 0, 0, 0, 0.001; 1 | Its amplitude envelope: the attack a straight line, the decay and release as an analog envelope's, each landing as its time is up. |
| Velocity amount | 0 to 1 | 1 | How much a softer note is turned down, along the square of its velocity (as the sampler's Velocity at 100 %). |
| Trigger | key down, key up | key down | Key up: a release sound, played as its key comes up, decibels a second quieter for as long as the key was held; not at all once that brings it to -120 dB or under, nor for a key that comes up without having gone down. |
| Decay a second | dB a second, 0 to 200 | 0 | That fall, for a release sound. |
| Round robin | its length 1 to 100, its place from 1 | 1, 1 | It plays at one key-down in so many on each key it is on, at its place among them (the key-downs of every velocity counted). |
| Chance | from 0 to 1, low to high | 0 to 1 | It plays where a number drawn for each key-down lies in [low, high) (a high of 1 takes 1 in): alternatives. |
| Group, off by | 0 (none) or 1 to 4294967295 | 0, 0 | Its group, and the group whose regions cut it off as they start (a closed hi-hat the open one), over 3 ms. A region doesn't cut one that starts with it. |
| Pedal | any, down, up | any | Whether it plays only while the sustain pedal is down, or up: where the pedal is as its key goes down, or for a release sound where it is as its key comes up (though the sound waits for the pedal to come up before it plays). |

A value outside its range is put at the nearest end, one that isn't a number at its default, ends given the wrong way
round are swapped, and a region of no sample, or of a recording that isn't one or two channels with some samples, is
left out.

How it plays. Each key has its own list of regions for its going down and its coming up, so a note looks through only
its own. At a key's going down, every region on it whose velocities, round-robin place, chance and pedal say so plays at
once (layers); first those of a group that others cut cut theirs. Round robin counts on each key apart, a step each
key-down; chance comes from a generator of a fixed seed, set again at every reset, so a render is the same every time
and after Stop. A note's pitch is its region's: (key - root) x key tracking + tune, plus the sampler's Transpose, Fine,
pitch bend and LFO. At its key's coming up, its voices let go (or the pedal holds them), and its release sounds play,
each with its key-down's velocity, round-robin place and chance, quieter by their decibels a second for the time the
key was held. A key struck again lets go of the voices it rang with, which ring out under the new note. Playback
stopping or jumping lets every note go and plays no release sound.

**The sustain pedal** (MIDI controller 64, down at 64 or more) reaches the sampler in every mode: from a clip's
controllers, which the engine also chases at a jump and a loop's start, and from a keyboard played live. While it is
down, a key that comes up leaves its voices ringing until the pedal comes up; a key struck again under it lets go of
its ringing voice and takes a new one, so that a key never holds two. In Instrument mode, release sounds wait under the
pedal and play as it comes up (as a piano's dampers fall only then), unless the key was struck again meanwhile; a
region asking for the pedal down or up plays by where the pedal is as its key goes down, and a release sound asking for
it by where it was as its key came up, not where it is when the sound plays.

**What applies in Instrument mode.** Level, Velocity, Transpose, Fine, Bend Range, Glide, Voices (Mono glides between
held keys, legato, the key's voices moving together), the filter with its envelope (Key Tracking centred on middle C,
as the regions have roots of their own) and the LFO play on top of what the instrument says. Root, the markers, Start
Random, Reverse, the loop's knobs, the fades, Playback, the slices, the amp envelope and Key Time belong to one sound and
do nothing. Instrument mode has 64 voices, the other modes keep 16, and a block goes over only the voices (and the places
that fade out taken voices) its mode may use. Most of what a voice holds is its filters' comb buffers, a twentieth of a
second each: the 16 voices and their 16 places have theirs as the sampler is prepared, 1 MiB at 48 kHz and 4 MiB at
192 kHz; the other 96 have theirs, 3 MiB more at 48 kHz and 12 MiB at 192 kHz, only once the sampler has been given an
instrument, made with it on the message thread and handed to the audio thread in the same block as the instrument, so
a sampler that never plays one holds no more than before. Once made, they stay until the sampler is prepared again with
no instrument.

**Slicing.** As a sound loads, the sampler finds where its hits begin by the spectral flux of its log magnitudes over
an adaptive threshold (Dixon, 2006), at least 40 ms apart, each placed just before its rise and on a zero crossing.
Transients slices at those hits, the strongest first as Sensitivity rises. Beats slices on a note value at the sound's
own tempo, where its loop data or its name say how many beats it lasts, and at the song's tempo otherwise. Equal cuts it
into equal parts. Manual keeps only the slices put in by hand. In every way of slicing, a slice put in by hand stays,
and a found slice that was moved or taken away stays away. Two slices closer than 64 samples are one.

**The sound.** A sampler plays one of the factory sounds or a sound file. The factory sounds are made the first time
each is needed, so Phazite ships no sound files: an 808 bass, "Wide Saw" (a saw ensemble made from its spectrum by
Paul Nasca's PADsynth algorithm, each harmonic a band of frequencies with random phases, as one seamless stereo loop;
`src/devices/dsp/SpectralLoop.h`), and every factory drum of the [Drum Sampler](drum-sampler.md). A sound file is
copied into the project's Audio folder and its first two minutes are read into memory once, however many samplers play
it. The project keeps a factory sound by its name and a file by its path.

Putting a sound on the sampler is one undo step, named after the sound ("Put Vox on the Sampler"). It keeps the mode
and every setting but those that belong to the sound: the root key and Fine, the markers (set to the whole sound), the
loop (the file's own, switched on, or off) and the slices changed by hand (none).

**The root key** comes from, in this order: the note the file's own data name (a WAV file's `smpl` chunk); a note in
its name ("808 Long F#"), in the octave its pitch is in; its pitch, found on its steady part past its attack by YIN (de
Cheveigné and Kawahara, 2002); or else middle C. Fine is set to the cents the sound is off that note, within half a
semitone, so that a sound tuned between notes plays in tune. Find Root Key does this again for the sound playing.

**Reading the sound.** A voice reads between the sound's samples with a Kaiser-windowed sinc of 16 zero crossings a
side whose cutoff follows how fast it is read (`src/devices/dsp/SincReader.h`), forward or reversed, so that a note
pitched up doesn't alias and the top octave keeps its level. A note an octave or more above the sound's pitch reads
from a copy of the sound at half, a quarter or an eighth of its rate, made as the sound loads, which costs less for the
same result. A seamless factory sound reads round from its end into its start. A start or an end in the middle of the
sound fades over 32 samples.

**Reading an instrument's recordings.** Instrument mode reads each region's recording from tables of Kaiser-windowed
sincs (`src/devices/dsp/PolyphaseReader.h`): 32 taps (16 zero crossings a side), beta 8 (about 80 dB down past the
band), 256 phases, a place between two of them taken as a straight line between their weights, so a sample's work is
two weighted sums of 32 and no sinc worked out. Thirteen tables, a semitone apart in cutoff from the recording's Nyquist
frequency down to an octave under it, made once for every sampler. A voice takes, at each control step, by its step
(how many of the recording's samples it moves a sample of the engine's: its pitch over the region's, times the
recording's rate over the engine's) and the engine's rate, the widest table whose fall ends where nothing it passes
folds back under 20 kHz; read faster than the narrowest allows, it stretches the table over twice or four times the
taps (64 or 128), which narrows its band and fall as much and costs as many times the work. So nothing folds back up to
a step of 6.6 at 44.1 kHz, 7 at 48 kHz and 9.5 at 96 kHz (the stretch doubling past a step of 1.6, 1.8 and 2.4, and
again past 3.3, 3.5 and 4.8); past that the highest of a recording folds back. The price of that guarantee at a step
over 1 is the top of the band: at 44.1 kHz from a 48 kHz recording three semitones up, the fall begins near 14 kHz and
turns a 17.8 kHz tone down 2.4 dB. Measured (`tests/SamplerInstrumentTests.cpp`: tones of 1, 9 and 15 kHz recorded at
44.1, 48 and 96 kHz, read at engines of each rate three semitones down, as they are, three up, an octave and two up),
the worst spur from 20 Hz to 20 kHz, under the recording's level:

| Step | 1 or less | to 2 | to 4 | to 8 |
| --- | --- | --- | --- | --- |
| A tone within the table's band | -91.1 dB | -93.1 dB | -94.8 dB | -96.3 dB |
| A tone on the table's fall (between its band and its cutoff) | none measured | -95.9 dB | -98.3 dB | -98.3 dB |

The test bounds every one at 80 dB, and checks apart that each table's rows, one for each place between two samples,
weigh each tap as the windowed sinc worked out at that place does (within 1e-6 on a row, 5e-5 between two). A recording
at 96 kHz holding 30 and 41 kHz plays them, as they are and three semitones up, at least 82 dB down at 48 kHz and 93 dB
down at 44.1 kHz. A recording at 88.2 or 96 kHz read at 44.1 or 48 kHz plays at a step of 1.5 to 2.6 within three semitones of
its root, so most of its notes read with 64 taps, twice the work of a recording at the engine's rate, and none folds
back. 64 stereo voices at 48 kHz in blocks of 128
samples take 17 % of a core (20 % with the filter) in `windows-profile` (`Benchmark: the sampler's Instrument mode`,
[performance.md](../../performance.md)). A voice asks its recording for no sample outside what its region plays (from
Start to End): what it reads between samples near either end weighs silence past it. It reads round its loop
seamlessly, the taps past the loop's end taken from its start; at a start inside the recording and at every end, 32
samples' fade. A source that hasn't the
samples a voice asks for at hand (a file read too late) gives nothing: the voice holds what it read last, fades out over
5 ms, ends and is counted (`Sampler::getMissedReads()`), and reads nothing more. The instrument is handed to the audio
thread as a sound is (below): `Sampler::setInstrument()`, the voices of the one before fading out over 3 ms, and it is
let go of once no block can be reading it. Instrument mode adds no latency; its tail is its regions' longest release,
and what plays to its end (a release sound, a region played once through) keeps the sampler awake until it has.

**Voices.** Poly mode has 16 voices (64 in Instrument mode). Every note takes a voice of its own, a key played again too, so that a release,
a one-shot or a slice that Choke leaves playing rings on under the new note. With all voices busy a new note takes
another's voice, which fades out over 3 ms. Mono mode plays one voice, legato: it glides between held keys without
starting the sound or its envelopes again. The piano roll's slide and portamento notes glide too. The sustain pedal
holds notes. Start Random draws its places from a fixed seed, so a render is the same every time.

After the sound come the filter (`src/devices/dsp/MultimodeFilter.h`, one for each side), the amp envelope or the
fades, and the level. Pitch, the filter and the LFO are updated every 16 samples, on the song's own grid while it plays
and on a running count while it is stopped, as the [Synth](synth.md)'s. The sampler swaps a sound in while it plays
without the audio thread waiting or freeing memory: a block takes the sound given last as it begins; one given and
replaced before a block took it is freed at once, so that a sampler that plays nothing (on a muted track) holds at most
the sound it plays and the newest. A voice still on the old sound fades out over 3 ms, however short the blocks, and the
old sound is freed once a block has ended with no voice on it, by the playback session's timer (30 times a second) or
the next sound given. A voice taken for another note fades out over 3 ms
from a copy of it in a place of its own (one for each voice, so a chord, or a slice that chokes several, fades each). A
sound file's samples that aren't numbers (a float file can hold them) are read as silence.

## Its editor

`src/ui/devices/SamplerEditor.h`, on the frame every editor shares (see [Devices](../devices.md)): a header, a **Main**
view and a **More** view, side by side where the dock has room for both (1192 by 398 pixels does), pages where it is
narrower. Main shows whole, with no pages or tabs, at the default dock (552 by 260) in every mode.

- **The header**: the four modes (Classic, One-Shot, Slice, Instrument), each with a tooltip of what it does;
  **Reverse**, a switch, in the three modes that play the sound (an instrument's recordings play as they are); and More,
  at the right.
- **Main**, in rows. First the sound drawn across the editor, with its length at its bottom right. At its bottom left: a
  button with the sound's name, which opens a menu of the factory sounds (the drums grouped by kit, the one playing
  ticked) and Load Sound File... (a right-click anywhere on the drawing opens the same menu, and plays and moves
  nothing); outside Slice mode the root key as a note chip ("C3"), which plays the sound as it is while pressed, and
  moves once it is dragged up or down (a press that moves a pixel or two plays and moves nothing), or is wheeled or
  stepped with the arrow keys a semitone at a time, each one undo step (a double-click puts back its default, a
  right-click shows its menu); and **Find Root Key**, which sets the root to the key the sound's pitch is nearest, as
  one undo step ("Find Root Key"). Where the corner is too narrow for all three in a row, the name narrows first, then
  the chip and Find Root Key go in a row under it (each in a row of its own at the narrowest); where the drawing is too
  low for those rows as well, the name doesn't show (the right-click opens its menu) and the chip and Find Root Key keep
  their row; the drawing is never made lower than they need. A sound dropped on the drawing from the browser or the
  system's file manager is put on the sampler.
- Under the drawing, one row of the mode's own controls, in groups, the **Level** last at its right (at the editor's right
  end while Main and More show side by side): Classic's Start,
  Random and End, then Loop, a button, with Loop Start, Loop End and Crossfade beside it, faint while the loop is off;
  One-Shot's Start, Random and End, then Playback, Fade In and Fade Out; Slice's Slice By with the knob of the way it
  slices, then Playback, Fade In and Fade Out. Then a row of what shapes a note: Classic's **Amp** (Attack, Decay,
  Sustain and Release); Slice's Choke and Through; and the **Filter**, its switch on its title and the part faint while
  it is off, with its Type, Cutoff and Resonance. A mode shows only the controls it uses; the others don't show at all.
- On the drawing: what plays lies between the Start and End markers; Classic's loop is a band between its own two
  markers; One-Shot's fades are ramps; Slice's slices are lines, those put in by hand in the accent colour. Each voice's
  place in the sound shows as it plays.
- Every marker drags, as one undo step, snapping to the zero crossing within 10 ms of the pointer; Alt places it
  anywhere, Shift moves it in fine steps, a double-click puts it back, and a right-click shows its menu (Type a
  Value..., Automate, Delete Automation, Modulate) and plays and moves nothing. The loop's band drags the loop whole, and
  its right-click shows the loop start's and end's menus. While a marker is under the pointer or dragged, the drawing's top
  says where it is.
- In Slice mode a click on the strip under the drawing adds a slice there, a drag moves a slice and a double-click
  takes it away, each one undo step. **Slices to Clip** writes each slice's note, as long as its slice, into a new MIDI
  clip on the track at the play start (after the track's last clip where one is in the way), as one undo step, so that
  the clip plays the sound in time with the song at any tempo.
- A press on the sound plays it at its root, or in Slice mode the slice under the pointer, while the button is held.
- **More**: **Pitch** (Transpose, Fine); **Voice**, the block the Synth and the FM synth share (Mode and Glide, Bend,
  then Velocity; in Slice mode Bend and Velocity alone, as a slice plays at its own pitch, as a voice of its own, so the
  voices' Mode and Glide do nothing there); Classic's **Amp Shape** (Attack Curve, Decay Curve, Release Curve and Key
  Time); **Filter Shape** (Slope, faint for a type it doesn't shape, Key and Velocity, faint while the filter is off);
  the **Filter Envelope**, drawn, with its switch on its title and its Amount with its stages; and the **LFO** with its
  wave drawn. The envelopes and the LFO are the shared blocks, their controls in one order: an envelope's Attack, Decay,
  Sustain and Release, then its curves named in full; the LFO's Shape (each shape's wave drawn, as the Synth's: six picture buttons where the part has the room, as on More's LFO page in the dock, else a list), Rate and Depth, then its Target. The Filter's Type
  is a list with each type's response drawn, as the Synth's; the filter's own response isn't drawn, so its Cutoff and
  Resonance are knobs alone, with no dot to drag (the Synth's and the FM synth's draw theirs).
- **In Instrument mode** (`src/ui/devices/SamplerInstrumentView.h`), the instrument takes the drawing's and the mode
  row's place, with the Filter and the Level in the row under it, and once one is chosen, a button over it that names it
  (Instrument Choice) and opens its menu: **Choose an SFZ File...** (a file chooser of `.sfz` files), **Reload**, **Show
  in Explorer** (Finder, the file manager) and **Remove** (one undo step).
  An SFZ file dropped anywhere on the Sampler's part, from the browser or the system's file manager, counts as Choose,
  in any mode: it switches to Instrument mode; any other file dropped is the sound, as before. A sound dropped in
  Instrument mode switches it back to the mode it was in before Instrument (Classic where the editor didn't see one: it
  was opened in Instrument mode), with that sound, as one undo step ("Put Vox on the Sampler"), the instrument still
  named for Instrument again. While a file is held over the instrument's part, an outline goes round it, over the map
  too, with "Drop it to play this instrument", or for a sound "Drop it to play this sound in place of the instrument".
  Counts past a thousand are written with their thousands apart ("4,096 regions"), as the browser and the settings
  write them.
  - With none: "Choose an SFZ file, or drag one here", and a button that chooses.
  - Loading: "Loading "Grand"...", a bar of its files read of how many in all (its text first, then each recording),
    which a screen reader reads as "12 of 96 files read". The rest of the editor works meanwhile.
  - Failed: why, as a sentence with its file and line ("Broken" couldn't be read: it includes "parts/a.sfz", which
    isn't there (Broken.sfz, line 2).), with Reload and Choose beside it.
  - Loaded: a map of its regions over a keyboard, from the C at or below its lowest key to the B at or above its
    highest: the keys across, the velocities up, each region a see-through block (where they overlap, they darken one
    another), and what plays as a key comes up, or only with the sustain pedal down or up, in a thin band along the top.
    A screen reader gets "412 regions on 88 keys in 8 velocity layers, 61 release sounds". The map is drawn into a
    picture kept until its regions, its size or the theme change. Under it, how large it is ("412 regions, 96
    recordings, 310 MB"; once it reads recordings from disk, what it keeps in memory and what the files it reads from
    disk take there, their sizes as it loaded them: "428 regions, 226 recordings, 42 MB in memory, 73 MB on disk")
    and, where anything was left out, a counted line
    ("3 settings not read, 12 regions left out, 2 files not found") that opens a card over the map listing it by group
    in plain words (the settings not read, by name; the settings read once as they start; the regions left out, by why;
    the files not found, the first 100 and how many more). The notes the disk cut short and the recordings that couldn't
    be read as it played join that line once there are any ("2 notes cut short, 1 recording unreadable"), each a group
    of the card with what to do about it. The card's text can be selected and copied (Copy); Escape or Close closes it.
    No setting's name shows outside the card.
  - Not shown in Instrument mode, as "What applies in Instrument mode" says: Root, Reverse, the Amp envelope and its
    shape with Key Time, the markers, the loop, the fades and the slices. The voices' Mode and Glide show (they play in
    Instrument mode).
  - What it shows is asked of the player only when a load moved on somewhere or the Sampler names another file, and the
    two counts that move as it plays (the notes cut short, the recordings unreadable) alone at each tick of the
    displays, shown only once one changed, so at rest nothing is worked out or repainted.

## Limits

- An instrument's map shows where its regions play; it doesn't light the keys held, and nothing of an instrument can be
  edited in Phazite (its SFZ file is the instrument).
- Swap isn't offered for an instrument's SFZ file in the browser (backlog).
- An instrument keeps the start of each region in memory and reads the rest from disk as it plays (see
  "Instruments"): a disk too slow for what plays cuts notes short (counted), and nothing reads further ahead of a key
  before it is pressed. How much it keeps is fixed (0.4 s of each region's start), not a setting.
- An instrument named anew (another Sampler, another project, the project opened again) is read again where its SFZ
  file or a file it includes changed on the disk; its recordings aren't checked (hundreds of files): one changed plays
  as it is only after Reload.
- Round robin counts the key-downs on each key apart, of every velocity. SFZ players keep a count for each region,
  across every key it is on. For a region on one key the two are the same (`tests/SamplerInstrumentTests.cpp` plays a
  layered pair alike); a region over a range of keys goes round on each key of it here, where an SFZ player goes round
  over the key-downs of the whole range (two different keys in turn play the same region twice here, two regions
  there).
- Instrument mode holds no ping-pong or reversed loop, no filter or pitch envelope for each region, no crossfades
  between layers by key or velocity, and no controllers but the pedal choosing regions.
- No time-stretching: a loop or a slice plays at the speed its pitch gives it and doesn't follow the song's tempo.
  Slices to Clip is the way to play a sliced loop in time.
- Loops run forward only: no ping-pong loop, and no choice of what the loop does at a note's release.
- No pitch envelope.
- Slices share every setting: no level, pitch, reverse or envelope for each slice.
- Swap tries presets on the sampler, not sounds.
- A sound file's first two minutes are read, into memory: longer sounds are cut, and nothing streams from disk.
- No recording comes with it: every factory sound is synthesized, and the real instruments are measurements.
- One LFO for the whole sampler, free-running, with one target: no tempo sync, no restart at each note, and at most a
  semitone of pitch.
- Expression is the pitch wheel and the sustain pedal: the mod wheel does nothing, and there is no aftertouch, MPE or
  modulation matrix inside the sampler. The track's [modulators](../automation-and-modulation.md) reach every
  parameter, but not per voice.
- Pitch and the cutoff are set once every 16 samples and not smoothed between.
- The filter is linear: it doesn't self-oscillate and has no drive.
- The drawing can't be zoomed or scrolled, so markers on a long sound are placed to the nearest pixel of the whole
  sound; a reversed sound is drawn forwards, marked "Reversed".
- A right-click on the drawing plays the sound as a left click does, and a double-click removes a slice where it resets
  a marker.

## Listening set

Ten minutes, on a track of its own, with a sung or played note and a drum loop of your own. Stage 6 changed nothing
in the Sampler, so this set judges it as it stands.

| What to play | The setting | Listen for |
| --- | --- | --- |
| A single sung or played note, dropped on a new Sampler; play its own pitch, then a melody over an octave | Classic, at the defaults (the root key found by itself) | The note at its own key is in tune with the song; the melody in tune throughout |
| The same sound, a held note | Loop on, Loop Start and Loop End around its steady part, Crossfade 30 % | The held note goes round the loop without a click or a thump at the seam |
| A chord from C5 up to C8: the test of its reading | `Sampler/Pad/Wide Saw Pad` | The top notes stay bright and level, with no tone that falls as the melody rises (the sinc reader and the octave copies) |
| A bass line with overlapping notes | `Sampler/Bass/808 Glide` | Overlapping notes slide without the sound starting again; each new note's attack is whole |
| Short notes | `Sampler/FX/Reverse Crash` | Each plays to its end however short the note (One-Shot, Trigger) |
| A drum loop of your own, its slices from C2 up | Slice, Slice By Transients; raise Sensitivity, then Choke on | Each hit on its own key, each cut cleanly at its start, no click at its end; with Choke a slice cuts the one before |
| The same loop after Slices to Clip, at a song tempo 15 % faster than the loop's | As above | The slices land in time, each at its own length: the gaps or overlaps between them are the Limits' weakest place (no time-stretching); whether they matter for your loops |

## Verdict

- It reads its sound through a Kaiser-windowed sinc of 16 zero crossings a side, from copies at half, a quarter and
  an eighth of the rate for high notes, and finds a sound's root key and its cents by itself (this page). No measure
  of its aliasing is written down.
- Its Instrument mode plays an instrument of many recordings, as an SFZ player does: regions on keys and velocities
  in layers, round robin, chance, groups that cut each other off, release sounds, the pedal, 64 voices; it reads them
  from tables of sincs with no spur within 94 dB of a tone read three semitones off (measured), at 15 % of a core
  for 64 stereo voices. A song names an instrument and loads it in the background; the browser lists SFZ files as
  instruments, and the editor chooses one, shows its load, its regions' map and what it left out.
- Against a studio sampler, in its other modes it plays one sound in one zone; no slices that stretch with the tempo,
  no ping-pong loop, no pitch envelope and no settings for each slice (no backlog row).
- Its pitch and cutoff move in steps of 16 samples, as the FM synth's (no backlog row); one free LFO, a mod wheel that
  does nothing, no aftertouch (backlog: "Modulation and expression in the Synth, the FM synth and the Sampler"); a
  Clean filter only (backlog: "The Filter's Driven character for the FM synth's and the Sampler's filters").
- **Short of it: slices that follow the tempo, and a pitch envelope**
  (by measurement; to be confirmed by ear).

## Instruments

A song's Sampler names an instrument's file, an SFZ file or one of Phazite's own (its `instrument`,
`docs/project-format.md`), and plays it in Instrument mode (named in `src/model/devices/internal/InstrumentPaths.h`,
loaded in `src/player/devices/internal/SamplerInstruments.h`). The instrument is named where it is, never copied:
instruments are hundreds of megabytes that many songs share, so nothing of one goes into the project's folder, a preset's
folder of sounds or a version, and Clean Up never offers its recordings
(those its text names, and for an instrument in a folder of its own its tree; one put straight into the Audio folder
shields only what it names). Save As names an instrument kept in the project's folder, outside the folders the copy takes
along, by its whole path, as the copy doesn't hold it.

- **Naming one.** Putting an instrument on a Sampler is one undo step ("Put Grand Piano on the Sampler"): it names
  the file and sets Mode to Instrument; the sample stays named, so that another mode plays it again. Taking it off is
  one step too ("Take the Instrument off the Sampler"). An instrument added from the browser makes a Sampler in
  Instrument mode as an instrument's preset does, on the track or on a new track named after the instrument ("Add
  Grand Piano"). The project names it from its own folder where it is in it ("Instruments/Grand/Grand.sfz"), else from
  the home folder ("~/...") or whole, as it names an audio file; a path that leads elsewhere (a network share, out of
  the project's folder by "..") or isn't an instrument's file is taken off as the project opens.
- **In a sound pack.** An instrument in Phazite's sound packs (`Documents/Phazite/Packs`: Phazite Grand Piano's
  Grand Piano, which the Grand Piano preset plays) is named by its pack, `pack:Phazite Grand Piano/Grand Piano.sfz`
  (`docs/project-format.md`), so that a project or a preset that plays it finds it in another computer's packs. The app
  tells the model where the packs are as it starts (`setPacksFolder()`, `src/model/devices/SamplerInstrumentModel.h`).
  A project opened where the pack isn't installed keeps the name and plays the track silent; its notice says so once
  ("An instrument's sound pack isn't installed": "Grand Piano" needs the Phazite Grand Piano pack...), and the Project
  view's row for the missing instrument offers the pack's download in place of Locate.... Once a pack is installed,
  however it was downloaded, the open project's Samplers that name its instruments read them again
  (`reloadPackInstruments()`, `src/player/devices/InstrumentLoads.h`), and a pack they name isn't removed while the
  project is open (`usesPack()`), whether its recordings are read whole or from disk. Picking a preset that needs a
  pack not installed offers the pack first (`docs/design/browser.md`, "Sound packs").
- **Phazite's own instruments** come with the app, in `instruments/` beside it (`resources/instruments/`), and are
  named as a pack's are, their pack "Phazite": `pack:Phazite/Nylon Guitar.phaziteinstrument`. Each is a file of
  numbers, not of recordings: a real instrument's notes measured one by one (see "Instruments made of measurements",
  below), of which the load makes its notes in memory. They play the presets of guitars, keyboards, basses, mallets,
  strings, brass and winds without a download, and as they come with every Phazite the Project view doesn't list them
  among the project's files. A file of 1 MB or more, or one that would take more memory than any instrument may, is
  refused, as a project or a preset can name one from anywhere.
- **Loading it.** In the background, never waited for: its text read, then each sound file it names found, its own
  root key and loop read (a WAV's `smpl` data), and the start of each region that plays it read into memory (its first
  two channels), then the instrument made. A sound file is found relative to the SFZ file's folder, by its name as written, else by the one name in each
  folder that matches it in another case (an instrument made on Windows names `Samples\C4.WAV` for `samples/c4.wav`);
  two names that differ only in case leave the region out. A file is opened only where it is a regular file inside the
  instrument's tree (its folder and the two above it), by the reader's own rule: a link or a junction on the way is read,
  never followed, and its target checked by its name to lie inside the tree before anything is asked of it (a link to a
  network share is never contacted); a folder is listed only there.
- **Kept and read as it plays.** A recording keeps in memory, for as long as its instrument lives, the start of what
  each of its regions plays (its head): 0.4 s of the recording at the fastest its region plays it (the highest key of
  the region above its root, with its key tracking and tune, and 3.5 semitones for the Sampler's own Fine, bend and
  LFO; at most four times its own speed), rounded up to whole chunks of 8,192 samples: at 48 kHz, a region played up to
  3 semitones above its root keeps 32,768 samples from its start, 256 KB in stereo. A note sounds from there at once;
  the engine's reading thread reads the rest as the voice plays, 2 s of the recording ahead of every voice that reads
  it (the chunk past the head a voice began in first, and a looping voice's loop start and the stretch around its loop's
  end too, so that it plays on as its key lets go), and lets go of it once no voice reads it, back to the heads. So a
  voice holds its place's 2 s and the 2 chunks behind it, and a looping voice three such stretches (its place, its
  loop's start and its loop's end): for recordings at 44.1 kHz in stereo, 14 chunks of 64 KB, about 0.9 MB a voice and
  2.8 MB a looping one; 64 voices at most about 59 MB, or 176 MB were every one looping across a long loop. The head covers the reading thread's worst
  wait on a spinning disk for a chord of 10 keys in two layers (`src/engine/audio/RecordingFile.h` gives the sum: 320
  ms, against a head that lasts 400 ms at the fastest its region plays it). A voice that reaches what isn't read yet
  (the disk was late) fades out over 5 ms without a click and ends, and is counted ("notes cut short").
  Past their heads, the voices are fed by the disk alone: the reading thread reads one chunk of each file at a time, in
  turn, so a spinning disk (about 15 ms a chunk, some 66 a second) keeps up with about ten voices at a time at their own
  pitch; a chord of 20 played a little up needs about 130 a second, and its notes are cut short from their second chunk
  or so on, counted as above. A solid-state disk (well under a millisecond a chunk) has room for many times that.
  A Sampler that goes while its notes play (its track deleted, every device made anew) ends their reading as it goes.
- **Transpose and the head.** The head allows for the Sampler's own Fine, a Bend Range of 2 semitones and the LFO's
  pitch (3.5 semitones together), not for Transpose, nor a wider Bend Range: those are each Sampler's, and allowing
  for their ends would keep four times the memory for every region. A Transpose up plays the head faster, so that it
  lasts less: on a solid-state disk (well under a millisecond a chunk) the margin holds up to about two octaves; on a
  spinning disk, up to about 3 semitones for that worst chord, about 7 with Fine, the bend and the LFO's pitch left
  alone, and further for fewer notes at once. Past that, on a slow disk, a note's start plays and the note fades out
  where its head ends: it shows as notes cut short, never as a click.
  A recording its heads would keep half of or more, or one in a format that doesn't give the same samples when read
  again from a place (MP3), is read whole into memory, as before. A file a recording is read from is open only while it
  reads, at most 64 at once (the one read least lately closed); the heads are read as the instrument loads, each file
  opened and closed in turn. A render reads what it plays as it plays it, waiting for each read, so that it plays
  every sample (the same to the bit as from memory) and lets go of what it no longer plays between two of its parts.
- **Its file failing.** A recording whose file can't be read as it plays (moved, deleted, written again shorter, its
  drive gone) plays its head and fades out at its end from then on, never reading past what the file holds, and is told
  once a load ("An instrument's recordings couldn't be read"); Reload reads it anew. One written again with other
  sound of the same length, rate and channels plays its heads as they were and the rest as the file is now, without a
  word, until Reload reads it anew.
- **Limits.** 1 GiB of samples kept in memory an instrument (the heads, and the recordings read whole): a region whose
  recording would pass it is left out, as one whose file isn't there, isn't a sound (or says a rate beyond any
  sound's), lies outside the tree or starts past its end. A recording's length is not limited.
- **Sharing.** One load serves every Sampler that names the same file, in any open project, by the file's real path
  (its links resolved, its name compared as the file system compares names: in any case on Windows and macOS), which
  the load works out on its own thread. A new naming of an instrument loaded already checks the sizes and times of its
  SFZ file and every file it included: unchanged, it shares what is loaded; changed, the instrument is read anew for
  everyone who names it. Only sizes and times are compared, as the file system keeps them: an edit that keeps a file's
  size within a coarse time (FAT's two seconds, some network shares') isn't seen until Reload. One whose load failed
  is read anew for a new naming (an Undo or a Redo back to it shows the failure kept). A load nothing names any more
  stops between two files it reads (its includes too) or two pieces of one, and frees what it read; closing a project
  waits for none, and quitting Phazite for a piece of each load still running at most. An Undo and a Redo don't read
  an instrument again: the two let go of last are kept, newest first, within 512 MiB together (one past that alone
  isn't kept at all, and stops loading); what a Reload replaces is held, however large, until the Reload's load lands.
  The Sampler plays nothing until its instrument arrives, then takes it without a new plan.
- **What it says.** The window reads what a Sampler's instrument is and how far its load is (`getInstrumentInfo()`,
  `src/player/devices/InstrumentLoads.h`): loading (files done of all), loaded or failed (the reader's problem,
  its line and file); its regions and recordings; the bytes it keeps in memory, the recordings it reads from disk and
  their size there, and the bytes read ahead of its voices now; how many notes were cut short because the disk was
  late, and how many recordings couldn't be read as they played; what the reader didn't read; the regions left out, by why; and
  the first 100 sound files not found. One notice tells a load that couldn't read its text, or left recordings out,
  once for each instrument while Phazite runs. A render started while an instrument loads says so and doesn't start,
  as for a plug-in loading; one whose instrument couldn't be read renders it silent, as a sound file that isn't there,
  and an export says which and why ("Grand couldn't be read: the file isn't there."). A render of a song no session
  plays (an old version's) loads its instruments in the background first, as it loads its plug-ins.
- **Presets.** A Sampler's preset names its instrument from the preset's folder where it is in it, else whole, and
  copies nothing; a preset whose instrument isn't there loads, and the load tells the notice.
- **Reload.** Nothing watches the files: Reload reads them again as they are now, the recordings too, for every
  Sampler in any open project that names them. It is no undo step, and each Sampler plays what it had until the new load
  arrives. Reload pressed again while one runs lets that one go.

### Instruments made of measurements

**A note that is struck or plucked** is a few dozen partials, each at a pitch that stays and at a level that falls in a way of
its own, and what is left beside them: the finger, the pick, the mallet, the wood. So a file of an instrument
(`src/model/devices/MeasuredInstrumentFile.h` has its form) holds, for a note every few keys in one to three layers of
velocity:

- each partial's pitch over the note's, where in its turn it starts, and its level at some 20 to 30 times, 3 ms after the
  start and then each step 1.27 times as long as the last, in steps of 2 dB;
- the level of what is left in 18 bands from 60 Hz to 15 kHz, at 31 times over its first 2.2 s.

`src/devices/sampler/MeasuredInstrument.h` makes the notes of it as the instrument loads: the partials added up, their
levels in straight lines of decibels between the times, and noise in the bands under them. Each note is made at the lowest of
16, 24 and 48 kHz that holds all of it that is heard, until it is 60 dB under its start or for 10 s; one that still rings
then fades out over the last 3 of them. The guitar's 45 notes are a file of 111 kB and 32 MB in memory; the piano's 66,
155 kB and 50 MB, where all of it at 48 kHz would take 112.

What the ear needs of it was found by taking recorded guitar notes apart and leaving one thing out at a time, each version
judged against the recordings by a sound classifier (AudioSet's labels) and two models of how alike two sounds are, all
under the same faint noise (2026-12-25):

- The partials must be told apart cleanly. Each is read through a window two periods of the note long, whose zeros fall on
  its neighbours; a shorter one let them leak into each other, and the guitar was heard as a piano.
- The start matters most: a level every few milliseconds there, and one a second later on, is enough.
- What is left must be measured after the partials are taken out, in narrow bands. In 9 bands it was heard as a keyboard's
  knock; in 18 the guitar was as good as the recording (likeness 0.99 of 1, where another recording of it has 0.98).
- A soft note's start must be looked for near its loudest. Found where the recording first makes a sound, a key going down
  or a chair, it left nine of the piano's softest notes 40 dB too loud.
- A note every three or four keys is enough, and random phases do no harm but to low notes. A double bass's partials meet
  once in each swing of its string, which is slow enough to hear, so their phases are kept.

**A note that is bowed or blown** holds for as long as its key is down, and is heard by what never stays still in it.
Its partials are whole multiples of its pitch, locked together, so a file holds of each its level at 15 times over the
first 0.95 s, the last of them the one it holds, and where in its turn it starts; how far the pitch slides as the note
starts (at most 20 cents, and gone by 0.2 s), at the same times; the noise between the partials in the 18 bands, at 14
times; and for the whole instrument how it is held: how many players, how far they are out of tune with each other, the
vibrato's rate and depth, how far each partial's level goes with the vibrato, and how far the pitch and the level
wander. `src/devices/sampler/HeldNote.h` makes a note's first second as it was measured and, after it, a round that
repeats: 2.7 s at 48 kHz, 5.5 s at 24 and 4.1 s at 16. Each player reads one wave, whose shape goes from one measured
time to the next, and everything that moves turns a whole number of times in a round, so that its end meets its start;
what that takes off the pitch, up to some cents on the lowest notes, the region's tuning gives back. A section's
players have waves, vibratos, pitches and places of their own, in stereo.

What the ear needs of a held note, found the same way (2026-12-25):

- The first 150 ms tell a trumpet from a clarinet: each partial's level and its phase through a window two periods long,
  turned with the pitch as it slides in. With random phases and a rough start, a trumpet was heard as a clarinet; a section's
  players can have phases of their own.
- The noise is what lies between the partials, not what is left once they are taken out: they never stand still, and what
  they leave behind reads 5 to 10 dB too loud.
- Both microphones of a stereo recording are measured and their powers averaged: one alone misses the partials that the room
  takes away where it stands, some by 9 dB.
- A player's notes swell and sink, and a section can take half a second to come in, which would drag behind the beat. So a
  note is evened as it is measured: within 6 dB of what it holds after 45 ms (a string section's 90), and never far from it
  later on.
- Five players are a section. With eight or twelve, the strings were heard as a violin only half as surely.
- A chord shows what a melody hides. A brass section's was heard as an organ until its players were 3 cents apart, not 6,
  and a key let go took 0.3 s, not 0.18: the room's end of a note belongs to the instrument.
- Which random numbers the players are drawn with matters as much as any setting: from one draw to another the strings are
  heard as a violin from 0.30 to 0.61. So the draw is chosen, not left to chance.

The string section's 38 notes are a file of 95 kB and 46 MB in memory; the flute's ten, 17 kB and 7 MB.

`tools/instruments` makes the files from recordings that anyone may use, and says from which
([its README](../../../tools/instruments/README.md)).

## SFZ files: what Phazite reads

The reader makes an SFZ file's text a description of an instrument, which the load makes the Sampler's (see
"Instruments").
Where the format leaves a choice open, the reader does what sfizz does (sfizz's source, read for it), unless this section
says otherwise.

An SFZ file is text: headers (`<region>`, `<group>`...) and opcodes (`name=value`). The reader takes the main file's
text and the files it includes and gives the instrument's regions, the sound files they name, the regions it left out
and why, and what it didn't read. It opens no sound file.

**The text.** UTF-8, with or without a byte-order mark; a file that isn't valid UTF-8 is read, whole, as Windows-1252, as
old Windows files name their samples so (its curly quotes and dashes too; its five undefined bytes stay control
characters, which no path takes); a NUL byte means it isn't text. `//` to the line's end and `/* ... */` are comments; a
line ends at LF, CRLF or a CR alone. A value runs to the line's end, to the next header's `<`, to a comment, or to the
white space before the next `name=` on the same line, so `sample=My Piano C4.wav lokey=60` reads a path with spaces. A
path that itself holds a space followed by `word=` can't be told from a next opcode, and is cut there. Names are matched
in any case; a number must be a number and nothing else (`tune=12cents` is dropped and counted). A name must have its
`=` right after it: a word without it (`lokey =60`, `lokey = 60`) is counted as not read and the rest of its line is
skipped, as sfizz does; so is a directive Phazite doesn't know (`#pragma`).

**The levels.** `<control>`, `<global>`, `<master>`, `<group>` and `<region>`. An opcode at a level holds for the levels
under it until that level begins again: a new `<group>` forgets the group before, a new `<master>` the master and its
group, a new `<global>` everything. A new `<control>` forgets `default_path`; the controllers' starting values and the
note offsets hold until a `<control>` sets them again (sfizz's way). A region begun in an included file goes on after it,
to the next header. Opcodes before any header are counted as not read. `<curve>`, `<effect>`, `<midi>`, `<sample>` and
any other header are skipped whole and counted by name (`<curve>`).

**`#define` and `#include`.** `#define $NAME value` sets a variable, put in wherever `$NAME` comes later: in values, in
opcodes' names (`ampeg_release_oncc$CC`) and in include paths; the longest name that matches wins, and a value is put in
once, as it was when it was defined (a variable in it is put in then). A value is the rest of its line, spaces and all:
`#define $X a b` puts in `a b`, where sfizz puts in `a`. `#include "path"` reads that file there: the path is taken from
the main file's folder, then from the including file's, where it differs; a file may be included many times, never
inside itself. A loop is known by the path: one file named two ways (another case of its letters, a link) isn't caught
as one, and ends at the depth or the size of what is read.

**What a region holds**, by the opcodes that fill it (aliases in brackets). The last column says what the copy into the
Sampler must do where the device's range is narrower (the next piece):

| Field | Opcodes | Unit, range, default | Into the Sampler |
| --- | --- | --- | --- |
| Sound file | `sample`, after `<control>`'s `default_path` | A path from the main file's folder; `\` and `/` both separate folders | |
| Keys | `lokey`, `hikey`, `key` (both ends and the root) | MIDI notes 0 to 127, both ends played; a number or a name (`c4` = 60, `c#4`, `db4`); `<control>`'s `note_offset` and 12 for each `octave_offset` added to a range the text gave (not to 0 to 127), each end kept within the keys | |
| Velocities | `lovel`, `hivel` | 1 to 127, both ends played; 0 is read as 1 | |
| Root | `pitch_keycenter` (and `key`) | A key, default 60, moved by the offsets; `sample` means the sound file's own | |
| Key tracking | `pitch_keytrack` | Cents a key, -1200 to 1200, default 100 | |
| Tune | `tune`, `transpose` | Cents, the semitones as 100 each, -12800 to 12800 | The device's tune is -9,600 to 9,600 cents: the copy keeps it within that |
| Volume | `volume`, ARIA's `global_volume`, `master_volume`, `group_volume`, added | dB, -144 to 24 | |
| Pan | `pan` | -100 to 100, as -1 to 1 | |
| Velocity's amount | `amp_veltrack` | 0 to 100 %, default 100; a negative value (velocity upside down) is 0 and counted | |
| Start and end | `offset`, `end` | Samples; `end` is the last sample played, kept as one past it; none for the file's end; `end=0` and `end=-1` turn the region off (sfizz) | |
| Loop | `loop_mode` [`loopmode`]: `no_loop`, `one_shot`, `loop_continuous`, `loop_sustain`; `loop_start` [`loopstart`], `loop_end` [`loopend`] | Samples, the end kept as one past the loop's last; each absent means what the file says | |
| Envelope | `ampeg_delay`, `ampeg_attack`, `ampeg_hold`, `ampeg_decay`, `ampeg_sustain`, `ampeg_release` | Seconds, 0 to 100; the sustain in percent; SFZ's defaults: release 0.001 s, sustain 100 %, the rest 0 | |
| Trigger | `trigger`: `attack`, `release` (`release_key` read as it); `rt_decay` | dB a second, 0 to 200 | |
| Alternatives | `seq_length`, `seq_position`; `lorand`, `hirand` | 1 to 100, the position from 1; 0 to 1 | |
| Groups | `group`, `off_by` | Whole numbers of 32 bits, as written; none where the text gives none (an explicit `group=0` is told apart) | The device's group 0 means none and it has no negative groups: the copy numbers the groups it meets 1 to n, which keeps `group=0`, `off_by=0` and negative groups meaning what they did |
| Pedal | `locc64`, `hicc64` | A range wholly at or above 64: only while the pedal is down; wholly below: only while it is up | |

A value past its range is kept within it. `sw_lokey`, `sw_hikey` and `sw_default` are read too. Not read, and listed so:
among others, the crossfades (`xfin_*`, `xfout_*`), so layers a player crossfades will sound together, doubled, once the
Sampler plays them.

**Controllers, read once.** No controller moves an instrument but the sustain pedal, so controllers are read at their
starting values: `<control>`'s `set_ccN` (0 to 127) and `set_hdccN` (0 to 1), over the defaults (controller 7 at 100 of
127, 10 at one half exactly, 11 at 127, every other at 0). An amount on a field the region holds (`<opcode>_onccN`,
`<opcode>_ccN`, and SFZ 1's `ampeg_<stage>ccN`, on the volume, pan, tune, velocity's amount, start and the envelope) is
added once, at its controller's starting value through its curve (`<opcode>_curveccN`: 0, the default, as it is; 1,
bipolar, as twice the value less one, so that `pan_oncc10=100 pan_curvecc10=1` sits in the middle), and listed apart, as
read at their starting values only: a piano that sets its release as `ampeg_release_oncc72=2` at `set_hdcc72=0.35`
releases in 0.7 s. An amount on any other curve (another number, or a `<curve>` of the file's own) isn't applied, and
both opcodes are listed as not read (an amount met at a level above its curve's stays listed as read where it was met). A
region holds at most 64 amounts and curves with its levels', and 64 controller ranges: past them, an opcode is not read.
A region's controller ranges (`loccN`, `hiccN`, `lohdccN`, `hihdccN`, but the pedal's) are judged once at the starting
values. A region on a keyswitch (`sw_last`, `sw_down`, `sw_up`, `sw_previous`) plays only where it is the default's key:
`sw_default`'s, or where none was given, the first `sw_last` met (then `sw_last` is listed as read at its starting value:
one articulation was taken). The keyswitches move with the note offsets, `sw_default` by those in force when it is read.

Each region is judged as it ends, with the starting values, `sw_default` and the note offsets given so far: one given
later in the file doesn't reach the regions before it, where players judge them as they play.

**Regions left out**, counted by why: no `sample`; a sound the player makes itself (`*sine`); a path refused; a trigger
Phazite doesn't play (`first`, `legato`, a controller's `on_loccN`, no key); nothing that plays it (`end=0` or `-1`, an
end at its start, an empty range of keys, velocities or random numbers, a sequence place past its length); a keyswitch
that isn't the default; a controller range that doesn't hold at the starting values; past the most sound files. Once the
most regions are made, every region after them is counted as past the limits whatever else it is, and read no further.

**Paths.** A sound file's path and an include's are relative: folders' names and a file's. Refused: a leading `/` or `\`
(a network share among them), a drive letter or any `:`, a leading `~`, a control character, a name of dots and spaces
alone or ending in a dot or a space, a name Windows keeps for a device (`CON`, `PRN`, `AUX`, `NUL`, `CONIN$`, `CONOUT$`,
`COM0` to `COM9`, `LPT0` to `LPT9`, in any case, with any extension: `nul.wav`), a path that names a folder, and one that
climbs more than two levels above the main file's folder (libraries keep `Programs/x.sfz` beside `Samples/`); each names
another file than the text says on some system. A sample's path that is absolute is refused before `default_path` goes
before it. Reading from disk, an included file is opened only where it is a regular file (not a folder, a FIFO or a
device) whose path, its links and junctions resolved, lies inside the main file's folder two levels up; otherwise it is
taken as missing. What loads the sound files checks the same of each before it opens it.

**Limits.** The main file's text 8 MiB; 32 MiB read in all: the main text, everything it includes (each time it is
included), and what the read adds itself, which counts against it as text read would: what a text read as Windows-1252
grows by (up to three bytes a byte), each variable's value put in, and each sound file's path as joined to
`default_path` (once for each sample's text under each `default_path`) and each include's path joined to the including
file's folder. So a text whose variables or paths would make it grow without end stops, and the reader's work stays
within a constant times the bytes read, derived from the limits: at most 12 steps a byte for scanning, expanding,
joining and counting names, and for an opcode that adds to a level's list of controllers' amounts or ranges, its list
copied from the levels above, searched, moved and summed again, at most 3 × 64 + 10 steps over its 8 bytes: 38 a byte
in all. The worst text found takes 16.7: groups without end, each copying the global's full lists and adding an entry at
their front (`tests/SfzReaderTests.cpp`).
Includes 16 deep; 4,096 variables, of names up to 128 characters; a value or a name 4,096 bytes once its variables are
put in (past it, the opcode is dropped and counted); 16,384 regions; 4,096 sound files; 4,096 names in each list of what
wasn't read, of 100,000 bytes in all, each a name of `a` to `z`, digits and `_` up to 64 bytes (any other is counted
among the others). A text past its sizes or its depth, or that includes a file that isn't there or itself, gives no
instrument, with the line where it stopped and the path it was about, made fit to show (`sfz::makeShowable()`: no
control characters, bidirectional controls or invisible characters, at most 256 bytes). The sound files' paths keep
such characters, by design, to name the file on disk: what shows one (a missing sound file's name) passes it through
`sfz::makeShowable()` first.

## In the code

- DSP: `src/devices/sampler/Sampler.h`, `src/devices/sampler/Sampler.cpp`; an instrument,
  `src/devices/sampler/SamplerInstrument.h`, its recordings read through `src/devices/core/SampleSource.h` by
  `src/devices/dsp/PolyphaseReader.h`; one made of measurements, `src/devices/sampler/MeasuredInstrument.h`; what is found
  in a sound as it loads, `src/devices/sampler/SampleAnalysis.h`; the factory sounds,
  `src/devices/sampler/FactorySamples.h`. Shared:
  `src/devices/dsp/SincReader.h`, `src/devices/dsp/SpectralLoop.h`, `src/devices/dsp/MultimodeFilter.h`,
  `src/devices/dsp/Envelopes.h`.
- Model: `src/model/devices/internal/SamplerSound.h` (choosing and loading the sound, the root key, the slices changed
  by hand, Slices to Clip), `src/model/devices/internal/DeviceFiles.h` (the project's copy of a sound file),
  `src/model/devices/Sfz.h` (the reader of SFZ files), `src/model/devices/MeasuredInstrumentFile.h` (the reader of
  Phazite's own instruments).
- Editor: `src/ui/devices/SamplerEditor.h`, `src/ui/devices/SamplerEditor.cpp`, with the envelope, filter and LFO views
  of `src/ui/devices/SynthParts.h`.
- Presets: `resources/presets/Sampler/`, described in [presets.md](../../presets.md).
- Tests: `tests/SamplerTests.cpp`, `tests/SamplerInstrumentTests.cpp` (Instrument mode, with the instruments of
  `tests/TestInstruments.h`, which the conformance suite's "Sampler (Instrument)", the real-time audit and the
  benchmark play too), `tests/MeasuredInstrumentTests.cpp` and `tests/HeldNoteTests.cpp` (Phazite's own instruments),
  `tests/SamplerModelTests.cpp`, `tests/SamplerEditorTests.cpp`, `tests/SpectralLoopTests.cpp`,
  `tests/FactoryPresetTests.cpp`, `tests/SfzReaderTests.cpp` (the SFZ reader); the parameters in the test vector
  `tests/golden/format/devices.json`.
