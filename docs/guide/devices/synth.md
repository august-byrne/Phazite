---
title: Synth
description: "Basses, leads, pads and plucks from wavetables: the oscillators, unison, the filter, the envelopes and LFOs, and the matrix."
sidebar:
  order: 20
---

The Synth makes basses, leads, pads, plucks and effects from waves. It plays up to 16 notes at once. A new Synth plays a saw that opens and closes with each note.

| To | Do |
|---|---|
| Start from a finished sound | Open **Presets**. They are sorted by kind |
| Make a wide lead | Raise **Voices** and **Detune** under Unison |
| Make a bass slide between notes | Set **Mode** to **Mono**, raise **Glide** and set **Glide Mode** to **Legato** |
| Add vibrato | In the matrix, choose **LFO 1** and **Pitch** and set the amount to about 2 % |

Its controls are in three views: **Sound**, **Envelopes & LFOs** and **Matrix & Voice**. A wide window shows several at once.

## Oscillators

The Synth has two oscillators. The switch in an oscillator's title turns it on. Osc 2 starts turned off.

Each one plays a wavetable, which is a row of waves. **Position** chooses the wave. Move it while a note plays to change the sound from one wave to the next.

- Click the table's name to choose another one. The arrows beside it step through all 13.
- **Basic Shapes** has a sine, a triangle, a saw and a square. **Pulse Width** has pulses from wide to thin.
- Drop a sound file on the drawing to make a table of it or choose **Load Wavetable File...** in the menu.
- Drag across the drawing to move the position.

| Control | Does | Range |
|---|---|---|
| **Position** | Chooses the wave in the table | 0 to 100 % |
| **Pitch** | Moves the oscillator away from the note | -36 to +36 semitones |
| **Fine** | Tunes it finely | -100 to +100 cents |
| **Warp** | Sets how far the warp chosen above it bends the wave | 0 to 100 % |
| **Level** | Sets how loud it is | 0 to 100 % |

| Warp | Sound |
|---|---|
| **Sync** | A bright scream that rises with the amount |
| **Bend +**, **Bend -** | Squeezes one end of the wave and stretches the other |
| **Pulse Width** | Makes the wave thinner |
| **Mirror** | Plays the wave forwards and then backwards |
| **FM** | The other oscillator bends this one. It sounds metallic |
| **Ring Mod** | Multiplies the two oscillators. It sounds like a bell |

**FM** and **Ring Mod** need the other oscillator turned on. Turn its **Level** down if you don't want to hear it.

## Sub and Noise

| Control | Does | Range |
|---|---|---|
| **Sub** | Adds a deep tone under the note | 0 to 100 % |
| **Octave** | Sets how far below the note it plays | **-1** or **-2** octaves |
| **Shape** | Chooses its wave | Sine, Triangle, Saw or Square |
| **Noise** | Adds noise | 0 to 100 % |
| **Color** | Makes the noise darker below 0 % and brighter above | -100 to +100 % |

## Unison

Unison plays several copies of both oscillators at once.

| Control | Does | Range |
|---|---|---|
| **Voices** | Sets how many copies play | 1 to 8 |
| **Detune** | Tunes the copies apart | 0 to 100 cents |
| **Spread** | Spreads them from left to right | 0 to 100 % |
| **Stack** | Moves some copies up | **Octave**, **Two Octaves**, **Fifth** or **Power Chord** |
| **Drift** | Lets each copy's pitch wander | 0 to 50 cents |
| **Position** | Spreads the copies over the wavetable | 0 to 100 % |

## Filter

The filter has the same types, and the same **Clean** and **Driven**, as the [Filter device](filter.md#types). Drag the dot in its picture to move the cutoff and the resonance.

| Control | Does | Range |
|---|---|---|
| **Cutoff** | Sets the filter's frequency | 20 Hz to 20 kHz |
| **Resonance** | Makes the sound at the cutoff stand out | 0 to 100 % |
| **Slope** | Sets how sharply it cuts | **12** or **24** dB an octave |
| **Key** | Opens the filter for higher notes. At 100 % the cutoff follows the keys exactly | 0 to 100 % |
| **Drive** | Saturates the sound | 0 to 24 dB |

**Level** beside the filter sets how loud the Synth is (-36 to +6 dB).

## Envelopes and LFOs

**Amp** shapes the loudness of each note. **Envelope 2**, **Envelope 3**, **LFO 1** and **LFO 2** move whatever you choose in the matrix. Until then they say "not used".

| Envelope control | Does | Range |
|---|---|---|
| **Attack** | Sets how long the note takes to rise | Up to 10 s |
| **Decay** | Sets how long it takes to fall to the sustain level | Up to 10 s |
| **Sustain** | Sets the level while you hold the key | 0 to 100 % |
| **Release** | Sets how long it fades after you let go | Up to 10 s |
| **Attack Curve**, **Decay Curve**, **Release Curve** | Bend each stage. It's fast at first below 0 % and slow at first above | -100 to +100 % |

You can also drag the points in an envelope's picture. The hollow handles bend the lines.

| LFO control | Does | Range |
|---|---|---|
| **Shape** | Chooses the wave. **Random** jumps to a new value each time round | Six shapes |
| **Rate** | Sets the speed | 0.05 to 20 Hz |
| **Note** | Sets the length of a cycle. It takes the place of **Rate** while **Sync** is on | 1/32 to 8 bars |
| **Sync** | Keeps the LFO in time with the song | On or off |
| **Retrigger** | Starts the LFO again with each note | On or off |
| **Fade In** | Brings the LFO in slowly after a note starts | 0 to 10 s |

## Matrix

The matrix has eight slots. Each one links a source to a target. The amount sets how far the target moves, up or down (-100 to +100 %).

- **Sources** are the two envelopes, the two LFOs, **Velocity**, **Note**, **Mod Wheel**, **Random** and **Drift**. **Note** follows the keys. **Random** picks a new value for each note. **Drift** wanders slowly, as an old analog synth does.
- **Targets** are most controls of the oscillators, the noise and the filter, along with **Level**, **Pan** and **Unison Detune**. A slot can also change another slot's amount.

The first slot is already in use. It lets **Envelope 2** open the filter's cutoff.

To bring vibrato in with the mod wheel:

1. In the second slot, choose **LFO 1** and **Pitch**. Leave the amount at 0 %.
2. In the third slot, choose **Mod Wheel** and **Mod 2 Amount**. Set the amount to about 2 %.

A ring on a knob shows how far the matrix can move it. The matrix moves each note on its own. A track's modulators move a knob for all the notes together ([Modulators and macros](../automation.md#modulators-and-macros)).

## Voice

| Control | Does | Range |
|---|---|---|
| **Mode** | **Poly** plays chords. **Mono** plays one note at a time | |
| **Glide** | Slides from one note to the next | 0 to 2 s |
| **Glide Mode** | **Always** slides every note. **Legato** only slides notes that overlap | |
| **Bend** | Sets how far the pitch wheel bends | 0 to 24 semitones |
| **Velocity** | Sets how much louder harder notes are | 0 to 100 % |
| **Phase** | **Reset** starts every note the same way. **Free** varies it, as an analog synth does | |
| **Quality** | Makes high notes with a warp cleaner. It uses more CPU | **1x**, **2x** or **4x** |

## Limits

- You can't draw a wavetable or an LFO.
- Both oscillators share one unison and one filter.
- It doesn't use aftertouch or MPE.
- Changing **Quality** cuts off the notes that are playing.
