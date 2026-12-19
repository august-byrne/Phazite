# Tuner

*Design section 9.*

A tuner for one voice at a time, a string or a voice or a synth's note, as other programs' tuner devices are: it shows
the note that comes in and how far off it is, to a cent, and passes the sound untouched, or nothing while Mute is on, so
that an instrument can be tuned in silence.

## Parameters

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Reference | 415 to 466 Hz | 440.0 Hz | The A above middle C that the notes are named against: 440 Hz, 442 for some orchestras, 432 or 415 for older pitches. Shown to a tenth of a hertz. |
| Mute | Off, On | Off | Silences what goes out, fading over 5 ms, so that an instrument can be tuned without being heard. |

It has no Mix and no sidechain: all of what it puts out plays, and that is what came in.

## How it works

The device itself does nothing to the sound: with Mute off it hands each block on as it came, bit for bit, with no
latency, and with Mute on it fades to silence over 5 ms (and back the same). It has no tail. What it hears reaches its
editor through the scope every effect has (`devices::DeviceScope`), whose tap of what comes in fills only while an
editor listens: the audio thread does no more for the Tuner than it does for any open editor, a copy of the block into a
lock-free queue.

The editor finds the pitch on the message thread, at each refresh of the displays (30 a second), from the newest 4096
samples of the left and the right mixed to one, by the McLeod Pitch Method (P. McLeod and G. Wyvill, "A Smarter Way to
Find Pitch", ICMC 2005), in `src/devices/tuner/PitchDetector.h`:

1. The sound is filtered (an 8th-order Butterworth low-pass at 0.42 of the rate it is read at) and taken down by a power
   of two to between 20 and 40 kHz, so that a frame of 4096 holds 0.19 s at 44.1 kHz and its multiples and 0.17 s at
   48 kHz and its multiples (read at 22.05 or 24 kHz): four periods and more of 25 Hz.
2. Its normalized square difference (the autocorrelation over the energy of the two stretches each lag compares, by FFT)
   is 1 at a lag the sound repeats at, however loud.
3. In each stretch where it is above 0, its highest lag is a key maximum; the first whose peak (between lags, by a
   parabola) comes to 0.9 of the highest is the period, if it comes to 0.8 at least (its clarity).
4. Where the sound repeats at two or three times that period too, and a partial lies at the frequency that gives (at most
   30 dB under the loudest of the pitch's first eight, read by a Blackman-Harris-windowed DFT), the period was a
   partial's: the fundamental is weak, and the pitch an octave or a twelfth down. So a tone whose fundamental is 20 dB
   under its second partial still reads as its note, never an octave up.
5. A pitch only where its first or its second partial is there (30 dB under the loudest at most): a chord's notes
   repeat together far below them all, where no partial of theirs is. And only where the frame's older half and its newer
   half repeat alike at the period's half, third and quarter: a frame in which one note gave way to another (a string
   plucked again at another note, a synth's line) repeats as a whole only where both notes' periods meet, as a chord's
   do, but each half at its own note's.
6. The period read again by a parabola at twice, four times and more as many periods, as far as the frame allows, so that
   the parabola's error, a part of a lag, is shared among them all.

Nothing is read below -60 dBFS (the frame's peak), for noise (no lag repeats it to 0.8), for a chord, for a change of note
within the frame, or from a frame that
the sound began within (its oldest eighth silent, or 30 dB under its peak): a frame only partly filled holds too few of a
chord's periods to tell its notes' common root from a note, so a pitch shows once the sound fills a frame.

## Its editor

A dial of the pitch: the note's name large in its middle, with its octave after it (sharps as the piano roll writes
them: A#4), under it a scale from 50 cents flat to 50 sharp with a tick every 10, the 3 cents either side of the middle
shaded, and a marker that glides to how far the note is off, taking the colour of what is on (`playing`) within 3 cents;
a flat arrow at the left and a sharp one at the right, lit while the note is under or over; and the frequency and the
cents as numbers. A dash where there is no pitch. The marker glides a little under half of the way at each refresh and
stays where it is within a quarter of a cent of what is measured, so that a steady tone draws nothing new: the dial
repaints only when what it draws moved. A screen reader reads the note and the cents as the dial's value ("A4, 3 cents
sharp", "A4, in tune", "No pitch"), told again as it changes. The dial is the whole editor under its header, and its
note as large as the dial's height allows, in whole steps of the heading's size, never smaller than its own size
(`TunerTint.noteSize`), the octave a third as large. The header holds the Reference, a field of its own ("440.0 Hz",
named where there is room) which takes a typed frequency or a note ("A4"), dragged, stepped or typed as one undo step
with the parameter's menu, and Mute, a switch.

## Limits

- One voice: a chord reads as no pitch, and the notes of a chord aren't named one by one.
- No strobe: the marker shows how far off the note is, not which way it drifts within a cent.
- What the display shows is the newest frame of 4096 samples at the rate it is read at (0.19 s at 44.1 kHz, 0.17 s at
  48 kHz, read at 24 kHz). A new note, after a silence or another note, reads only once it fills the frame's oldest
  eighth: its first right reading comes within 0.17 s of its onset (at the editor's 30 refreshes a second), the dial
  showing a dash or the note before until then, never a wrong note; a note shorter than that never reads. That suits
  tuning, not following a fast line.
- A frame is read only where it is one sound: a note whose tone colour changes quickly (a fast filter sweep, a hard
  tremolo) can show a dash for a frame although its pitch is steady.

## Listening set

Five minutes, with a guitar or a bass through an audio input, a voice, and a synth.

| What to play | The setting | Listen for |
| --- | --- | --- |
| A guitar's open strings, then the bass's low E (41.2 Hz) | A new Tuner on the input's track | Each string named in the right octave as it rings and decays; the marker steady once tuned |
| A synth's sawtooth from C1 to C7 | A new Tuner | Each note named, in tune, the marker on the middle |
| A voice holding a note, then sliding | A new Tuner | The marker follows the slide smoothly; a dash between phrases |
| A guitar's chord, then noise | A new Tuner | A dash, never a wrong note |
| A guitar tuned with Mute on | Mute on | Silence out, the dial still reading; Mute off fades the sound back without a click |
| A tone at 432 Hz | Reference 432 Hz | A4, in tune |

## Verdict

- Against the tuners producers use in a DAW (Ableton Live's Tuner, a guitar pedal's or a clip-on's), it does their
  main job as well: a steady tone reads to a cent from 25 Hz to 5 kHz at 44.1 to 192 kHz, a plucked string's decaying,
  slightly stretched tone to two cents from the moment it rings (0.3 s) to 1.6 s, a fundamental 20 dB under its second
  partial without an octave's error, and no pitch at all, in any refresh, for three seconds of white or dark noise, a
  chord, silence or a tone under -60 dBFS; a new note read within 0.17 s of its onset, with no wrong note before it, after a
  silence, a string plucked again at another note or a synth's line (`tests/TunerTests.cpp`); with a reference pitch and
  Mute as they have.
- Its largest gap: it shows only the newest reading. Live's Tuner also has a strobe view, which shows a drift within a
  cent as movement, and a histogram of the pitch over the last seconds, which shows how a held or sung note wandered;
  Phazite's has neither (Limits), so a singer's or a fretless player's intonation over a phrase can't be read from it.
- Its analysis costs the message thread 0.42 to 0.49 ms a refresh on average, 0.86 ms at worst, at 48 and 192 kHz on a
  low note and a high one (Release, `Benchmark: the Tuner's refresh...`, `tests/Benchmarks.cpp`); the audio thread
  nothing beyond an open editor's copy of the block.
