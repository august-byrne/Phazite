# Reverb

*Design section 9.*

A space around the sound, of one of four kinds: a Room, for small and medium spaces, as its Size says; a Plate, the
studios' sheet of steel; a Hall, a longer and denser network for long tails, which stay smooth at the longest Decay
where the Room's ring; or an Impulse, a convolution reverb, which plays the sound through a recording of a space (a sound
file the user drops on it) or through one of two shapes it makes itself, Reverse and Gate (the devices the audit of 2026-11-17 left for
later, on the roadmap's list of them; built 2026-12-07). It puts out
the tail alone; its Mix blends the tail with the sound.

## Parameters

The tables group them as Space, Shape and Tone; the editor shows the Mode as its modes along its top, the Source under
its map in the Impulse space, and every other one beside its map ("Its editor").

### Space

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Decay | 0.2 to 20 s | 2 s | How long the tail takes to fade by 60 dB: the Room's and the Hall's bass, or the Plate's sound below 1.5 kHz. In the Impulse space, how long its response is (10 s at the most): a sound's ends there, faded out over the Decay's last quarter (a shorter sound plays whole), and Reverse and Gate last as long. Seconds in every space, by decision (below). |
| Size | 0 to 100 % | 50 % | How large the space is: the Room's lines from a quarter of their longest to all of it, the Hall's from 35 % of theirs, the Plate from 0.4 to 1.6 times its paper's lengths. A change glides. In the Impulse space, how fast its sound is read: from twice as fast at 0 % (a space half as large, an octave higher) to half as fast at 100 % (one twice as large, an octave lower), its energy kept; Reverse and Gate don't use it. |

### Shape

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Mode | Room, Plate, Hall, Impulse | Room | Which of the four spaces plays. A change fades the one playing out over 30 ms, then the other in, which starts empty. |
| Source | Sound, Reverse, Gate | Sound | The Impulse space's response: the sound file put on the reverb (none, and it is silent: its editor says "Drop a sound here"), Reverse (noise swelling by 60 dB over the Decay, then stopping), or Gate (noise at an even level for the Decay, then cut off in 5 ms). The other spaces don't use it. |
| Pre-Delay | 0 to 250 ms | 10 ms | The gap before the tail starts. A change glides. |

### Tone

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Low Cut | 20 Hz to 1 kHz | 100 Hz | A high-pass on the tail, 12 dB an octave, which keeps rumble out of it. |
| High Cut | 1 to 20 kHz | 20 kHz | A low-pass on the tail. At its top it is off. |
| Damping | 1 to 20 kHz | 6 kHz | The frequency past which the treble fades sooner than the bass, on each pass through the space. Not in the Impulse space, whose response holds its own. |
| Diffusion | 0 to 100 % | 50 % | How far the all-pass filters smear the sound: none at 0 %, the paper's gains at 50 %, the densest at 100 %. In the Hall, those in its lines' loops too. Not in the Impulse space. |
| Width | 0 to 100 % | 100 % | How far apart the tail's two sides are, from mono to wide stereo. |
| High Cut Slope | 6 dB, 12 dB | 12 dB | The High Cut's steepness, an octave. The editor calls it Slope. A change crossfades over 10 ms. |
| Mix | 0 to 100 % | 25 % | How much of what plays is the tail. The device's runner applies it, not the reverb; it is in the device's line in the Devices view ([Devices](../devices.md)). |

A track made with a reverb to send to sets its Mix to 100 %, since the sound itself reaches the master through its own
track ([Mixer](../mixer.md)).

**Decided (2026-12-07): the Decay is seconds in every space, a sound file's too**, not a share of the sound's length.
A sound longer than the Decay is faded out there, over the Decay's last quarter; a sound shorter than the Decay plays
whole, and a Decay past its end changes nothing. So one Decay means the same in every space, its automation and its
presets carry over from one space and one sound to another, and a Decay of 1.2 s is 1.2 s whatever was dropped. Putting
a sound on the reverb raises the Decay to what plays it whole (a third longer than the sound, its fade's quarter), never
lowers it. The editor doesn't pretend past the sound's end: the map's Decay handle stops where the response ends, the
strip over the map gives that length, and the hint and the Decay knob's tooltip say how long the sound is.

## How it works

**Room** is a feedback delay network. Each side is delayed by the Pre-Delay and smeared by four all-pass filters, with
the lengths of the input diffusers of Dattorro's plate (the right side's 7 % longer, so that the sides differ). Eight
delay lines, 44.3 to 89.5 ms long at the largest Size and sharing no common period, feed each other through a
Householder matrix, which keeps the sound's energy. Each line loses on every pass as much level as makes it fade by
60 dB over the Decay, and its treble through a one-pole low-pass at the Damping, as much on a pass as the line's length
is of the lines' mean (Jot and Chaigne, 1991), so that the tail keeps its colour as it fades. Each line's length sways
by 0.12 ms at a slow rate of its own (0.31 to 1.13 Hz), read between samples by 4-point Lagrange interpolation, so that
the tail doesn't ring like metal. The sways start from the same places every time, so a render comes out the same. The
two sides hear the lines through two orthogonal patterns of signs, which leaves them uncorrelated.

**Plate** is Jon Dattorro's plate as his paper draws it ("Effect Design, Part 1: Reverberator and Other Filters", J.
Audio Eng. Soc. 45 (9), 1997, figure 1 and table 2). Both sides go in as one, through the Pre-Delay and four all-pass
filters, into a tank of two halves that feed each other in a figure of eight: each half is an all-pass filter whose
length sways (0.385 ms at 0.6 Hz, the halves a quarter turn apart), a delay, the damping and the decay's gain, another
all-pass filter and a delay. Each side hears seven taps of the tank. The lengths are the paper's at the Size's middle,
scaled to the sample rate, and whole numbers of samples except while the Size glides. The tank's gain for a Decay comes
from a table measured on the plate, since its all-pass filters hold the sound longer than its loop alone would; a
Decay too short for the plate's Size or Diffusion holds them back, and the editor says by how much. Its two damping
low-passes sit two octaves under the Damping, so that the knob means about the same in both modes, and its level is
matched to the Room's.

**Hall** is the Room's network made longer and denser, for long tails (roadmap step S6.5). Each side goes through the
Pre-Delay and six all-pass filters (the Room's four and two shorter ones, 2.37 and 6.13 ms, the right side's 7 % longer),
into sixteen lines with signs that alternate. The lines' lengths at the largest Size are primes in samples at 48 kHz,
spread evenly on a logarithmic scale from 66 to 264 ms, and add up to 2.31 s, against the Room's 0.53: about 2.3 modes a
hertz, where a tail of 10 s needs 1.5 not to ring (Schroeder: about 0.15 a hertz for each second of decay). At the
smallest Size they are 35 % of that. A Hadamard matrix of order 16 (the fast Walsh-Hadamard transform, scaled by a quarter)
shares each line's sound out to every line alike. Each line loses on every pass what makes it fade by 60 dB over the
Decay, as the Room's do, and its treble through the Damping's one-pole; but where the Room matches its lines' dampings at
the Nyquist frequency, the Hall's take as much a second as each other below the Damping (a one-pole's loss there is nearly
proportional to 2 (1 - c) / c², which each line's takes in proportion to its length), since its lines, four times as long
as each other at the most, came sixty times apart a second at 300 Hz under a Damping of 1 kHz, and the short lines rang on.
In each line's loop, after what the sides hear of it, an all-pass filter a fifth of the line's length at the largest Size
(a third at half of it; it keeps its length as the Size moves, so that a Size turned doesn't click) smears every pass after
the first, at a gain of 0.5 at the Diffusion's middle (none at 0 %, never over 0.6, which it reaches at a Diffusion of 70 %, and less for a Decay too short for it,
as the Plate's all-pass filters). It holds the sound longer than its length on average as the tail fades, which each
line's loss gives back: for energy fading as e^(-st), an all-pass of gain g and length M keeps as much as a delay of
g² + (1 - g²)² e^(sM) / (1 - g² e^(sM)) would. Each line's length sways by 0.25 ms at a rate of its own from 0.3 to 0.9 Hz, along straight lines between
points of its sine 32 samples apart, read by the Room's 4-point Lagrange interpolation; the sways start from the same places
every time, and run on with the song's samples over a sleep, so that what it plays after one is what a render plays. The
losses, dampings and gains glide over a block when a value changes. The two sides hear the lines through two orthogonal
patterns of signs, and its level is matched to the Room's.

What the Hall is for, measured beside the Room at the same settings (`tests/ReverbTests.cpp`; the decays and the ringing
at 24 kHz, Damping open, Low Cut at 20 Hz):

| Measure | Hall | Room | Target |
| --- | --- | --- | --- |
| Decay in the octaves at 250 Hz to 1 kHz, 1 to 20 s, Size 0, 50 and 100 % | 0.98 to 1.02 of it | 0.95 to 1.02 | within 5 % |
| Decay in the octave at 2 kHz, the same | 0.94 to 1.01 (0.94 at 20 s, Size 0) | 0.80 to 0.99 | within 5 % (not met at 20 s, Size 0: Limits) |
| Ringing at 10 and 20 s, Size 50 and 100 % (the largest peak of the spectrum of the tail from 1 to 5 s over its third-octave envelope) | 11.2 to 12.5 dB | 15.9 to 17.5 dB | within 4 dB of what decaying noise itself measures (10.1 to 10.5 dB; the Room is 6 to 7 dB over it) |
| Echo density 0.9 (Abel and Huang) after the Pre-Delay, Size 100 % / 50 % | 95 / 74 ms | 111 / 89 ms | 150 / 80 ms |
| Correlation of the sides from 200 ms, Width 100 % | under 0.02 | under 0.03 | within 0.2 |
| Level in 50 ms frames from 300 ms, from a straight line | 0.5 dB at 2 s, 1.5 dB at 10 s | 0.4 / 1.6 dB | within 2 dB |
| Cost, against the Room's (Debug build) | 1.9 to 2.1 times | 1 | 2.2 times at most |
| Level of the tail from pink noise at the defaults | -0.14 dB | 0 | within 0.5 dB |

**Impulse** is a convolution reverb (the audit of 2026-11-17 left it for later; built 2026-12-07): each side, after the Pre-Delay, is played through a response.

- *Its response.* A sound file (`src/devices/reverb/ImpulseResponse.h`) is taken in once for the engine's rate, off the
  audio thread: read between its samples to that rate (`dsp/SincReader.h`, an octave down first, by its half-band filter,
  while it would step over more than 8 of its samples, the most its kernel takes the aliasing away at: a file at 384 kHz
  into 44.1 kHz keeps what would fold back 60 dB and more under its sound), its silence at the start trimmed (up to its
  first sample within 60 dB of its loudest), its first 10 s kept (a longer one fades out over its last half second), and
  its level made even: its sides' energy (the sum of their squares) made the same target, by a gain of 40 dB at the most,
  so that a loud and a quiet recording play about as loud. A mono file plays the same on both sides; a stereo one its
  left to the left and its right to the right. The Size then reads it slower or faster (`getSizeSpeed()`, its energy
  kept), and the Decay ends it, fading it out over the Decay's last quarter along a raised cosine. Reverse is noise that
  rises by 60 dB over the Decay and stops (its last 2 ms faded); Gate is noise at an even level for the Decay, then cut
  off in 5 ms: the gated drums of the 1980s. Each side's noise comes from a seed of its own, so the sides are
  uncorrelated and every render is the same, and its energy is the same target. The target is what the Room's network
  gives white noise at its defaults, so that an Impulse plays as loud as the Room at the same Mix (Reverse and Gate at
  0.5, 2 and 6 s measure 0.04 dB under it, through the default cuts).
- *Its convolution, at no latency* (`src/devices/dsp/StagedConvolution.h`, after William G. Gardner, "Efficient
  Convolution without Input-Output Delay", J. Audio Eng. Soc. 43 (3), 1995): the first 128 taps are played directly, in
  the time domain, and the rest in partitions that double the further into the response they lie, from 64 samples up,
  each stage of them uniformly partitioned and overlap-save in the frequency domain (stage s, of partitions of
  P = 64 × 2^s, plays the taps from 2P to 4P; the last, of the largest, everything from twice its size on: at 48 kHz,
  partitions of 64 to 8,192 samples, 57 of the largest). Both sides go through one complex transform, the left as its
  real part and the right as its imaginary part. A stage's work for a partition (its transform in, the products with each
  of the response's partitions, its transform out) is spread evenly over the P samples before it is due, in parts of at
  most 1,024 points (the large transforms done in parts, `dsp/SplitFft.h`), so no block carries a large transform. What
  it plays doesn't depend on how the samples are cut into blocks, to the bit. Its memory is for the longest response, 10
  s, at the rate: about 10 MB at 48 kHz, made only once the reverb plays the Impulse space (a reverb that never does, or
  one whose Sound source has no file, holds none of it).
- *A new response* (`src/devices/reverb/ImpulseSpace.h`). Live, the audio thread says what it wants (Source, Decay in
  steps of 1 %, Size in steps of half a percent: steps too fine to hear), the message thread, 30 times a second, wakes a
  thread of the reverb's own, which makes the response and hands it over whole; one made while another waits replaces
  it (the last value wins). The audio thread takes it as a block begins, unless it still glides to the one before: each
  stage works out both responses from the spectra of what came in that it holds, so the new one hears what came in before
  it, and once every stage has it (at the largest partition's second line after it was taken, under 0.35 s) the two are
  crossfaded in a straight line over 20 ms. What the audio thread lets go of goes into a queue the message thread frees
  from. Turning Size or Decay while it plays so makes a response every few tenths of a second, which glides in without a
  click; what that costs is the making (a response of 4 s, 12 to 15 ms on that thread in `windows-profile`, `docs/performance.md`) and, while a glide lasts, a second
  response's products in each stage. The reverb's thread gives a build up between two parts of its work (a few thousand
  samples read or made, or a partition transformed) once the reverb goes or is prepared again, so neither waits for it. A
  render makes its responses itself, on its own thread, as it starts and where the
  largest partitions' lines fall (if what it wants has changed and nothing glides), so that it is the same whatever its
  blocks, and every time. Under automation too: Phazite's engine hands every device its values in stretches of 32 samples
  that end on the song's control points, each at its lanes' values there, whatever the blocks (`engine/nodes/DeviceRunner.cpp`),
  as the Reverb's other spaces get them; so a line reads the Decay and the Size of the stretch it falls in, and a render
  whose lanes move them makes the same responses at the same samples in blocks of 64, 333, 512 or 1,000, and plays the same
  to the bit (`tests/ReverbImpulseTests.cpp`). Live, what is made when is the reverb's thread's, as above.
- *Its tail* is its response's length plus the Pre-Delay. A reset clears what the convolution heard.

All four modes end the same way: the Width through mid and side, the Low Cut, and the High Cut at its slope (12 dB an
octave, or a one-pole 6 dB, which is what the plate's own input bandwidth filter comes to). The reverb reports the
Decay plus the Pre-Delay as its tail (the Impulse space its response's length plus the Pre-Delay) and has no latency.

## Its editor

A map of the tail, in the manner of FabFilter's Pro-R: time across and pitch up (50 Hz to 16 kHz), each pitch lit
until it has faded by 60 dB, so the wedge is long in the bass and shorter past the Damping, starts after the
Pre-Delay's gap, and shows nothing below the Low Cut or above the High Cut. It is drawn from the reverb's own decay
formula: for the room, each line's loss and damping at the pitch and how long a pass through it takes there, and how the
energy flows between the lines as the room plays it, which comes within a tenth of how long the room is measured to ring
in a third-octave band (at two dampings and both ends of Size, 300 Hz to 3 kHz). The flow is worked out without stepping
through the tail: what is yet to come out is solved for, and where its curve passes each 5 dB from 5 to 25 dB down is
found by halves, through one step's flow squared again and again, so one pitch costs about the same at any Decay and
Size (under a twentieth of a millisecond in a Debug build). For the hall, where every line feeds every line alike, the
flow has a closed form: the energy going into the lines fades as e^(-st) for the s at which the mean over the lines of what
each keeps on a pass (its loss and its damping at the pitch), times e^(s × its pass) and its all-pass's holding, is 1 (a
renewal equation), found by halves in at most 768 line updates, 0.01 to 0.03 ms a pitch in a Debug build; it comes within a tenth of the hall's measured third-octave decays (at two dampings and both ends of Size, 300 Hz to
3 kHz). The map works its 43 pitches out once when a value changes, not for each paint. Hits coming in drift into the map
and fade: the loudest of what came in at each refresh, kept with its moment and drawn across the time it covers; shown
again after it was hidden, the map has none from meanwhile. A strip of its own over it, which none of its edges crosses and
which keeps its height when it is empty, says only what no control says: for a plate, what a short Decay holds back
("Diffusion 58%  Size 40%"), and in the Impulse space the sound's name and its length where it ends before the Decay.
The Decay and the Pre-Delay are their knobs', the mode's name its tab's.

The map's edges drag, each as one undo step: the wedge's end (or a drag anywhere in the tail) for the Decay, the gap
for the Pre-Delay, the slant's corner for the Damping, the floor for the Low Cut and the ceiling for the High Cut, each
as far as the pointer moves from where it is set (a press changes nothing; Escape takes a drag back). The edge a press
would take lights up, the pointer shows which way it moves, and the hint bar says what it does.

Room, Plate, Hall and Impulse are the modes along the editor's top, each tab saying what its space is. Every mode shows the
map first, taking the width, untitled, and beside it every value its handles move, untitled too: Decay and Size as large
knobs, with the Width, what the reverb puts out, compact at their row's right end, at the editor's right in every mode;
then Pre-Delay, Damping and Diffusion, then Low Cut, High Cut and its Slope (6 or 12, two buttons) beside it. The editor
has no corner: a column as tall as the view for one knob would leave the rest of it empty, and the map takes that width
instead. Each mode fits the default dock whole, with no pages or tabs; wider, the map takes the width. Narrower than
that row (a third of the dock), the Width goes under the Decay and the Size, still at the right.

In the Impulse space the map is the response instead, as a sound's drawing is: its level across its time after the
Pre-Delay's gap, out from a middle line; a sound's read at its Size (its peaks over blocks of 64 samples, worked out
once for each sound, from where its silence at the start is trimmed), with the Decay's fade drawn over it; Reverse's
swell and Gate's even level as the reverb makes them. Its end (or a drag anywhere in it) drags for the Decay and its gap
for the Pre-Delay, as the map's do. A sound's end stops where the sound ends at its Size, however much longer the Decay
is: the strip then gives the sound's length ("Sound 6.0 s, played whole"), and the hint and the Decay knob's tooltip say
"The sound is 6.0 s long at this Size".

Under the map, in the Impulse mode alone, are the Source's buttons (Sound, Reverse, Gate) and **Choose Sound...** beside
them, or under them where the dock is too narrow for both. The map takes a sound file dropped on it, from the browser or
Explorer, and Choose Sound opens one; either puts it on the reverb as one undo step ("Put Stairwell on the Reverb"), which
also sets the Mode to Impulse, the Source to Sound and the Decay long enough for the sound to play whole. With the Source
a sound and none to play, the map says "Drop a sound here"; its strip names the file. What the Impulse space doesn't use shows faint and still, its
menu still opening: the Diffusion and the Damping, and the Size for a shape. It fits the default dock as the other modes
do.

## Limits

- Three algorithms and a convolution, against the dozen or more of Valhalla VintageVerb: no chamber, spring or
  non-linear algorithm (Gate is a convolution's shape, not a gated algorithm).
- The Impulse space's convolution is two channels in, two out: each side of a stereo response plays its own side, so a
  sound panned left reverberates only through the left response. True stereo (four responses, each side into each side)
  isn't there.
- A response plays at most 10 s; a longer recording is cut there, fading out over its last half second.
- No recorded space comes with Phazite: the Impulse space plays a user's sound file, or its two shapes. A recorded
  room, hall or plate would come as a pack of its own (the owner's to decide).
- Its Size reads a recording faster or slower, which also moves its pitch (an octave either way at its ends), as a tape
  would; it doesn't stretch a room's time alone.
- Live, a new response for a new Decay, Size or Source is heard after it is made (on the reverb's own thread, a few
  tenths of a second for a long one) and once every stage has it (up to two of the largest partitions, 0.34 s at 48
  kHz), then crossfaded in 20 ms: a Decay swept by a lane is heard in steps of about half a second, without a click.
- The Room's eight lines add up to 531 ms at the largest Size (332 ms at the default): thin for the long end of its
  Decay, where it rings (its tail's spectrum peaks 16 to 17.5 dB over its envelope at 10 and 20 s, against noise's 10 to
  10.5): the Hall is for those. No mode's sway has a control.
- The Hall's treble in the octave at 2 kHz fades a little sooner than its Decay at the longest Decays, the more the
  smaller it is (0.94 of 20 s at Size 0 and 0.95 at 50 %, measured at 24 kHz; 0.90 at Size 0 at 48 kHz): the Damping at its top is a one-pole at 20
  kHz, which still takes a little of 2 kHz on each pass (0.025 dB at 48 kHz), and a small hall's tail of 20 s goes round
  400 times. The Room's comes to 0.80 there. A Damping whose top is off would end it.
- The Room's and the Plate's sways stop while the device sleeps on silence, so what they play after a sleep differs a
  little from a render (as heard, the same); the Hall's run on.
- No early reflections apart from the tail, no bass decay multiplier, no freeze, shimmer, gate or ducking, and the
  Pre-Delay doesn't follow the song's tempo.
- The Plate takes both sides in as one, as the paper does, so a sound panned left reverberates the same as one panned
  right.
- Its sound is checked by measurement (decay times, level between the modes), not by listening tests against other
  reverbs ([dsp-audit.md](../../archive/dsp-audit.md)).

## Listening set

Ten minutes, on a snare loop, a vocal and one clap. Hand check E12 goes further.

| What to play | The setting | Listen for |
| --- | --- | --- |
| A snare loop, then a vocal | A new Reverb (Room, Decay 2 s, Mix 25 %) | A natural space behind the sound; the tail fades without a flutter or a metallic ring |
| A snare loop, then a vocal | `Reverb/Plates/Vocal Plate`, then `Reverb/Plates/Snare Plate` | A dense, bright plate that blooms quickly; the same tail whether the sound is panned left or right (the Limits) |
| A snare loop, then a vocal | `Reverb/Halls/Large Hall` | A smooth, wide tail, no flutter and no metal |
| One clap, then silence: the test of its ringing | `Reverb/Halls/Endless` (20 s) | The clap fades for 20 s without a pitch, a beat or a flutter in it (its peak 12.5 dB over its envelope, as decaying noise's 10.5, `tests/ReverbTests.cpp`) |
| The same clap | Room, Decay 20 s | It rings like a pipe (17 dB over its envelope): the Limits' weakest place, which the Hall is for; whether a Room this long is ever wanted |
| A snare | `Reverb/Halls/Chamber` | Whether it is a small bright space, or too large for its name (its lines are longer than the Room's) |
| A tail ringing | Change Mode between Room, Plate and Hall | A fade without a click (30 ms out, then in) |
| A vocal | `Reverb/Rooms/Drum Ambience`, then a Room at Size 0 % and Decay 0.4 s | Whether the voice sits in a room: there are no early reflections apart from the tail |
| A snare, then a vocal | `Reverb/Shapes/Reverse Swell` | A swell rising behind each hit for 1.5 s and stopping, as a reverse reverb does; no click as it stops |
| A snare loop | `Reverb/Shapes/Gated Drums`, then `Short Gate` | A dense, bright room held and cut off at once, the 1980s' gated snare; no click at the cut |
| A vocal | A recording of a room dropped on the reverb's picture | The room around the voice, as loud as the Room at the same Mix, give or take a few dB; nothing before the voice (no latency) |
| A tail ringing through a recording | Turn Size, then Decay, while it plays | Each change heard after a moment, gliding in without a click |

## Verdict

- Its Hall holds its decay within 2 % from 250 Hz to 1 kHz at 1 to 20 s, rings 11.2 to 12.5 dB over its envelope where
  decaying noise measures 10.1 to 10.5, keeps its sides' correlation under 0.02 and its level within 0.14 dB of the
  Room's, at about twice the Room's cost (the page's table, `tests/ReverbTests.cpp`).
- Its Hall's 2 kHz octave decays 6 % short at 20 s and the smallest Size, and the Room and Plate play a little
  differently after a sleep (backlog: "Reverb, after its Hall...").
- Against a flagship algorithmic reverb: three algorithms where it has a dozen or more, no early reflections, no bass
  decay multiplier, no freeze, shimmer or duck, a Pre-Delay that doesn't follow the tempo, no control of the sways (no
  backlog row).
- Its Impulse space plays a response exactly (within 10^-5 of the convolution written out) from the sample that comes
  in, at no latency, whatever the blocks; a new response glides in without a click. Against a flagship convolution
  reverb: no true stereo, no response of its own from a recorded room in the box, no stretch of a room's time apart from
  its pitch, no early and late parts set apart, and a new response heard a few tenths of a second after a knob moves.
- **Near it: early reflections, a bass decay multiplier and more algorithms; recorded spaces of its own and true stereo
  for its convolution** (by measurement; to be confirmed by ear).

## In the code

- DSP: `src/devices/reverb/Reverb.h`, `src/devices/reverb/Reverb.cpp`; the delay line and its interpolation,
  `src/devices/dsp/DelayLine.h`; the cuts, `src/devices/dsp/Filters.h`. The Impulse space:
  `src/devices/reverb/ImpulseResponse.h` (its responses), `src/devices/reverb/ImpulseSpace.h` (made off the audio thread,
  handed over, glided to), `src/devices/dsp/StagedConvolution.h` (the convolution at no latency).
- Its sound in a project: `src/model/devices/internal/ReverbSound.h`, saved as the Sampler's is, under the device's
  `SOUNDS` as `sampleFile`.
- Editor: `src/ui/devices/ReverbEditor.h`, `src/ui/devices/ReverbEditor.cpp`.
- Tests: `tests/ReverbTests.cpp` (the Room and the Plate beside a copy of their code before the Hall came, and the Hall's
  measures beside the Room's), `tests/ReverbImpulseTests.cpp` (the Impulse space, its responses, its handover and its
  sound in a project), `tests/ConvolutionTests.cpp` (the staged convolution against the convolution written out),
  `tests/ReverbEditorTests.cpp`, `tests/DragPointerTests.cpp` (the map's edges), `tests/RealtimeAuditTests.cpp`,
  `tests/DeviceConformanceTests.cpp` (as a Room, as a Hall and in the Impulse space), `tests/FactoryPresetTests.cpp`,
  `tests/GoldenMixerTests.cpp` (a Reverse swell's golden render), `tests/Benchmarks.cpp`.
- Presets: `resources/presets/Reverb/` ([presets.md](../../presets.md)).
