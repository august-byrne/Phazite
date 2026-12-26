---
title: FM
description: "Electric pianos, bells, basses and organs: the operators and their algorithms, the pitch envelope, the filter and the LFO."
sidebar:
  order: 21
---

FM makes sounds by letting one wave bend another. It's good at electric pianos, bells, basses, organs and drums. It plays up to 16 notes at once. A new FM plays a soft electric piano.

| To | Do |
|---|---|
| Start from a finished sound | Open **Presets**. They are sorted by kind |
| Make a sound brighter or duller | Turn **Timbre** |
| Try another character | Click the arrows beside the algorithm's name |
| Make a bell or a metal sound | Raise **Fine** on an operator that bends another |

Its controls are in three views: **Operators**, **Voice & Pitch Envelope** and **Filter & LFO**.

## Operators and algorithms

FM has four operators. Each is a wave with an envelope of its own. You hear some of them. The others bend the waves of the ones you hear, which makes the sound brighter.

The algorithm sets which operator does what. In its picture, the operators on the bottom line are the ones you hear. The ones above bend those below. Click the picture to see all eight.

| Algorithm | Good for |
|---|---|
| **Stack** | Basses, leads and growls |
| **Two Into Stack** | Deep basses |
| **Chain And One** | Mallets, plucks and clavs |
| **Three Into One** | Rich basses and brass |
| **Two Pairs** | Electric pianos and bells |
| **Stack And One** | A growl over a clean sub |
| **One Into Three** | Brass, strings and organs |
| **Four Carriers** | Organs |

**Timbre** turns all the bending up or down at once (0 to 200 %).

## An operator's controls

The table in the middle shows each operator's level and pitch. **Heard** marks the ones you hear. An arrow shows which operator another one bends. Click a row to see the rest of that operator's controls.

| Control | Does | Range |
|---|---|---|
| **Level** | Sets how loud it is, or how strongly it bends another operator | 0 to 100 % |
| **Ratio** | Sets its pitch against the note. 1 is the note itself and 2 is an octave up | 0.5 to 32 |
| **Fine** | Moves the ratio between its steps | 0 to 0.49 |
| **Fixed** | Plays the same pitch on every key. **Ratio** then becomes a frequency | 1 Hz to 10 kHz |
| **Detune** | Pulls it slightly out of tune, so that two operators beat | -50 to +50 cents |
| **Feedback** | Bends the operator with its own wave, up to a rough noise. Below 0 % it sounds hollow | -100 to +100 % |
| **Start Phase** | Sets where in its wave each note starts | 0 to 360° |
| **Velocity** | Makes harder notes louder, or brighter on an operator that bends another | 0 to 100 % |
| **Key Scale** | Turns it down for high notes. Below 0 % it turns it down for low notes | -100 to +100 % |

You can also choose its wave: a sine, a triangle, a saw or a square.

The envelope has **Attack**, **Decay**, **Sustain** and **Release**, and a curve to bend each stage. They work as the Synth's do ([Envelopes and LFOs](synth.md#envelopes-and-lfos)). On an operator that bends another, the envelope shapes how the brightness changes.

## Voice and pitch envelope

| Control | Does | Range |
|---|---|---|
| **Amount** | Starts each note this far above or below its pitch | -48 to +48 semitones |
| **Decay** | Sets how fast it falls back to the note | 1 ms to 2 s |
| **Mode** | **Poly** plays chords. **Mono** plays one note at a time | |
| **Glide** | Slides from one note to the next | 0 to 2 s |
| **Bend** | Sets how far the pitch wheel bends | 0 to 24 semitones |
| **Key Time** | Makes the envelopes shorter for higher notes | 0 to 100 % |
| **Phase** | **Reset** starts every note the same way. **Free** varies it | |
| **Spread** | Plays each note twice, tuned apart on the left and the right. It uses twice the CPU | 0 to 50 cents |
| **Level** | Sets how loud FM is | -36 to +6 dB |

## Filter and LFO

The filter and the LFO start turned off. Their switches are in their titles.

The filter has the types of the [Filter device](filter.md#types). **Cutoff**, **Resonance**, **Slope** and **Key** work as the Synth's do ([Filter](synth.md#filter)).

| Control | Does | Range |
|---|---|---|
| **Velocity** | Makes softer notes darker | 0 to 100 % |
| **Amount** (Filter Envelope) | Sets how far the filter's own envelope moves the cutoff | -48 to +48 semitones |
| **Target** (LFO) | Chooses what the LFO moves | **Pitch**, **Timbre**, **Level** or **Cutoff** |
| **Rate** (LFO) | Sets its speed | 0.05 to 20 Hz |
| **Depth** (LFO) | Sets how far it moves the target. The mod wheel adds to it | 0 to 100 % |

## Limits

- It can't load patches from other FM synths.
- The LFO doesn't follow the song's tempo.
- It doesn't use aftertouch or MPE.
