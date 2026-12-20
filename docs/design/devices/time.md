# Time

*Design section 9.*

The effects that play the sound's time otherwise, as one device in three modes, each heard while Engage is on: Half
Speed, loops of the sound played slower, as the half-time effects producers reach for (Cableguys' HalfTime, Gross
Beat's half-speed presets); Stutter, a slice of the sound repeated, as Ableton Live's Beat Repeat and the stutter edits
of electronic music do; and Tape Stop, the sound slowing to a stop as a tape or a record does when its motor is cut, and
catching up again. Engage is the device's own performance switch, which a lane or a modulator can move; the device's
switch in its row stays a bypass, as every effect's is.

## Parameters

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Mode | Half Speed, Stutter, Tape Stop | Half Speed | What it does to time. A change of mode crossfades over 5 ms. |
| Engage | Off, On | On | On, it plays its effect; off, the sound passes as it comes. Each change takes effect at the next sample, crossfaded over Smooth's fade (Half Speed, Stutter; turned on again before the fade ends, the effect rises again from where it was, Half Speed's loop playing on, Stutter's new slice faded in); Tape Stop's Engage starts the stop, and its release the start. |
| Loop | 1/32 to 4 bars | 1/2 | Half Speed: how long each loop is. |
| Speed | 1/4, 1/2, 2/3, 3/4 | 1/2 | Half Speed: how fast each loop plays, lower in pitch as much (1/2: an octave down; 2/3: a fifth). |
| Smooth | 0 to 100 % | 20 % | The crossfade at each loop's start (Half Speed), and the fades at each repeat's ends, within it (Stutter), as a part of the loop or the slice, from 1 ms to 50 ms at most, and at most half of it. |
| Slice | 1/32 to 1 bar | 1/8 | Stutter: how long the slice is that repeats. |
| Every | Off, 1/4, 1/2, 1 bar, 2 bars | Off | Stutter: how often it takes a new slice. Off, the first repeats for as long as it is engaged. |
| Gate | 5 to 100 % | 100 % | Stutter: how much of each repeat sounds, with Smooth's fades at both ends: at 100 % a repeat lasts its whole slot but for the fades Smooth sets, so the sound dips for twice Smooth's fade at each repeat's start rather than run on seamlessly (a repeat keeps to the grid and reads its slice alone). |
| Pitch | -12 to +12 semitones | 0 | Stutter: how far the repeats climb or fall in pitch by the stretch's last repeat (with Every), or by the 16th (without), evenly in semitones from one to the next. |
| Sync | Off, On | Off | Tape Stop: the stop's length as a note value at the song's tempo, rather than a time. |
| Note | 1/32 to 4 bars | 1/4 | Tape Stop: the stop's length while Sync is on, as long as what it reads fits a take: at most 10 s at a Curve of +100 %, 16 s at 0 and 40 s at -100 % (4 bars are cut below 96 bpm at +100 %, below 60 bpm at 0). |
| Stop | 10 ms to 4 s | 400 ms | Tape Stop: how long the tape takes to stop. |
| Start | 0 to 4 s | 150 ms | Tape Stop: how long it takes to come back up to speed once Engage is off, catching up with the song. At 0 the sound comes back at once, crossfaded over 5 ms. |
| Curve | -100 to +100 % | 0 % | Tape Stop: how the tape slows. Below 0, quickly at first, then gently into the stop; above 0, holding its speed, then falling at the end; at 0, evenly. |
| Mix | 0 to 100 % | 100 % | Its runner's, as every effect's. |

Saved choices are saved by their names; the note values are the shared list's (`src/devices/dsp/NoteValues.h`).

## How it works

What comes in is recorded into two takes of 8 seconds each, each from a start of its own (a loop's, a slice's, the
tape's), one recorded while the other is still heard fading out; voices read them between samples by a windowed sinc
(`dsp::SincReader`: 16 zero crossings, Kaiser-windowed, its band narrowed for a voice read faster than the take's rate,
after J. O. Smith's bandlimited interpolation); a voice at a whole sample, read no faster than the sound, plays that sample as
it came in, and one within the sinc's reach of the newest sample reads straight between two samples, so that a voice read
at the sound's own speed plays exactly what came in. Crossfades are linear and start together, so that two voices
crossfaded are never louder than the louder of them: an Engage turned on again within its fade, a change of mode, a
jump, a loop's start or a slice's. It has no latency in any mode.

The grid: while the song plays, loops and Every's slices start where the song's beats (or bars, for a note value of bars)
reach a whole number of the length, as Motion's LFO counts them, so a loop of a bar starts on each bar. While it is
stopped, they count from where Engage went on, at the tempo. A jump (playback starting or stopping, the playhead moved,
a loop going round) starts the loop, the slice or the tape's curve anew there, crossfaded.

A rest: Phazite's engine stops calling a device once what comes in and what it plays have been silent for its tail (a
render never does). Time says any change of its values wakes it (Engage above all, which a lane may turn in a silence),
and woken while the song plays it takes the time it rested as the silence a render played it: the loops and the slices
went on along the grid, recording silence, so it plays on from the last line's loop or slice, which holds silence up to
now, as far into it as the grid has it. Live it plays what an export plays, sample for sample. It finds the last line in
the song's beats and counts the samples since along the tempo as it went from the last block it played to the one it
wakes in, straight in beats as the song's ramps are: exact for one ramp through the whole rest; where a ramp began or
ended inside the rest, the line it finds is off by as much as that bend moves it (half a millisecond at most for a ramp
from 120 to 150 bpm over 8 bars begun 2.6 beats before the wake), and live plays that much apart from an export. It takes the song further on than it
was as a rest only where its engine could have let it rest, by the engine's own rule (silence in and out for at least a
quarter of a second and its tail, `devices::Played`); elsewhere, as when the latency before it falls while the song
plays (a compressor's look-ahead turned off, a linear-phase EQ removed), it is a jump.

- **Half Speed.** While the song plays it records all the time, a take for each loop, so that Engage turned on in the
  middle of a loop plays it as the grid has it: from the loop's start, as far into it as its speed has read by now. Each
  loop reads its take from its start at the Speed, crossfaded with the loop before over Smooth's fade. A loop longer
  than 8 seconds (4 bars under 120 bpm) starts again after 8 seconds.
- **Stutter.** Engaged, it takes the slice from that moment, recording the slice alone, its first pass the sound as it
  comes; each later pass starts a Slice later and reads the slice from its start at its own speed (2 to the power of its
  share of the Pitch over 12). Each pass is faded in at its start and out by its end, within its own Slice, so that no
  pass reads past the slice; one faster than the sound reaches the slice's end before its own and starts the slice again
  there, crossfaded over Smooth's fade (at most half a time through the slice). With Every, a new slice is taken at each
  Every on the grid, and each stretch fills with repeats of its own slice. It is never let rest while a slice that holds
  sound repeats.
- **Tape Stop.** Engaged, the tape reads what comes in at a speed falling from 1 to 0 over the Stop, along
  (1 - u)^a below 0 or 1 - u^a above (a = 1 + 3 |Curve|), its level falling with the speed, and stays silent. Released,
  it reads what comes in from the release on at a speed rising from where it was along v0 + (1 - v0) (6u - 9u^2 + 4u^3):
  past the sound's speed (at most a quarter faster) and back, so that it has read the Start's whole length at its end,
  catching up exactly, nothing after the release lost or read twice, and behind the sound by at most a tenth of the
  Start, too little to hear as an echo; then the sound plays as it comes. Released in the middle of the stop, the stop
  crossfades into a start from the speed it had; engaged again in the middle of a start, it stops from where it is. A
  stop is no longer than reads what a take holds (the Note's row above), from where it starts.

Its tail is what it still plays: a loop and its fade (Half Speed, and while the song plays, engaged or not, as it records
all the while: so the loop it wakes in began in silence), a stretch or a slice and its fade (Stutter), the stop or the
start (Tape Stop); a reset empties the takes. Nothing is allocated, locked or waited for as it plays. Its editor
reads how far through the loop, the stretch or the stop it is, its speed and how much of what it plays is its effect
from three lock-free values (`devices::LiveValue`).

## Its editor

The three modes as a choice along its top, with Engage beside them in the header, a switch as wide as a large knob's
cell, to hit while the song plays. Each page is an untitled picture, which takes the width there is, and the mode's own
controls only, untitled, whole at the default dock (552 by 260) and at 1192 by 398, with no pages or tabs:

- **Half Speed:** a loop across, how far into its sound it has read up: the sound as it comes a faint diagonal, the
  loop read at its Speed a line under it, Smooth's fade shaded at its start. A dot at the fade's end, as high as the
  Speed: sideways for Smooth, up or down for the Speed (to the nearest of its four). Then Loop and Speed, stepped knobs
  as every scale of four steps or more is, and Smooth.
- **Stutter:** one repeat across, the share of it the Gate sounds lit with its fades, and the repeats of a stretch as
  steps up or down to the Pitch. A dot at the Gate's end, as high as the Pitch. Then Slice and Every, stepped knobs,
  Gate, Pitch and Smooth.
- **Tape Stop:** the speed falling along the Curve over the Stop, and the start rising past the sound's speed and back.
  A dot half way through the stop: sideways for the Stop (the note value while Sync is on), up or down for the Curve.
  Then the Stop, whose cell shows the Note in its place while Sync is on (as the Delay's Time and Note), and Sync
  beside it; under them Start and Curve.

The picture's corners read the mode's values by their names, each as its control shows it ("Smooth 20%", "Stop
400 ms", "Gate 100%  Pitch 0 st"). While it plays a line marks where it is; the picture repaints only when what it
draws moved. A drag of the dot is one undo step.

## Limits

- No reverse, and no scratching that follows the mouse.
- Stutter's repeats in a stretch are all one length: no rolls that shorten toward the stretch's end.
- A take holds 8 seconds: a Half Speed loop restarts after 8 seconds, a stop in time with a slow song is cut to what fits
  (the Note's row above), and a start of 4 seconds reads within it.
- Its memory: two takes of two channels and 8 seconds, made as it is prepared, in every mode: 6.1 MB at 48 kHz, 24.6 MB
  at 192 kHz. A mode or a tempo that needs less can't give the rest back, as a change of either comes on the audio
  thread, which allocates nothing.
- A rest while the song is stopped stops its count from Engage there (nothing tells it how long it rested), and one through
  which the song's loop went round wakes as a jump, starting anew where it wakes. A tempo ramp that begins or ends inside
  a rest moves the loop or the slice it wakes in a little off the export's (above).
- Stutter at a Gate of 100 % still fades each repeat out and the next in within their own slots: the sound dips for twice
  Smooth's fade at each repeat, rather than repeating seamlessly.
- What came in before a jump isn't played after it.
- At a Mix of 0 the engine can rest Time while its loop, its repeats or its stop still hold sound (what goes out is
  silent); it then wakes as from a jump. Raising Mix within that loop plays silence to its end, where an export plays
  the loop ([known bug 270](../../known-bugs.md)).

## Listening set

Ten minutes, on a drum loop, a vocal phrase and a whole mix, the song playing at 120 bpm.

| What to play | The setting | Listen for |
| --- | --- | --- |
| A drum loop | `Time/Half Speed/Half-Time Bars`, Engage on and off on the beat | Each bar's first half over the whole bar, an octave down; no click at the loop's start or at Engage |
| A drum loop | Engage turned on half way through a bar | The bar plays from its start as the grid has it, not from where Engage went on |
| A vocal phrase | `Time/Half Speed/Slow Triplets` | A fifth down, clean: no grit from reading between samples |
| A drum loop | `Time/Stutter/Sixteenth Repeat`, then `Bar Starts` | Each beat's first sixteenth repeated; each bar's first beat repeated |
| A synth line | `Time/Stutter/Falling Repeats` | Each half bar's repeats falling an octave by its end, gated |
| A whole mix | `Time/Tape Stop/Tape Stop`, Engage on then off | A tape winding down to silence, then catching up and in time with the song at once, no echo, nothing doubled |
| A whole mix | `Time/Tape Stop/Slow Power Down`, `Quick Spin Down` | A bar's slow power-down holding its speed then dropping; a quick spin-down |

## Verdict

- Near it: Half Speed's loops read to within a thousandth of the sound's level of where the grid has them, at every
  speed, from the loop's start or from the middle of one; Stutter's repeats are the slice again to 1e-5, its Pitch exact
  at the stretch's end; Tape Stop follows its curve to 2e-3 and catches up exactly, the sound after the start bit for
  bit what came in; all of it the same in blocks of 1, 37, 480 or 1024 samples, never louder than what comes in, and
  silent within its tail. Engage turned on again within its fade, a change of mode and a jump never step or double the
  sound; Stutter's repeats read their slice alone, at every Pitch; a stop in time with a slow song stays within what it
  holds; live, after its runner let it rest on silence, it plays what an export plays, sample for sample, in every
  mode, with Engage changed in the silence or not, and through a tempo ramp; and the song further on without a rest
  (the latency before it falling as the song plays, in Phazite's engine too) restarts it crossfaded, never silent
  (`tests/TimeTests.cpp`).
- Its largest gaps: no reverse, and repeats of one length a stretch.
