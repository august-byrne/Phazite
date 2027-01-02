---
title: Saturator
description: "Warmth, grit and distortion: the shapes, the controls and driving one band."
sidebar:
  order: 27
---

The Saturator drives a sound into a curve that rounds off or breaks up its peaks. That makes it warmer, fuller or rougher. A new Saturator already drives the sound a little.

| To | Do |
|---|---|
| Thicken a bass | Load the preset **Bass Warmth** |
| Hear an 808 on small speakers | Load the preset **808 Grit** |
| Make a vocal brighter | Load the preset **Vocal Air**. It drives only the highs |
| Make drums rough and digital | Load the preset **Bit Crush**. Raise **Drive** for fewer bits |

## Shapes

The shapes are the small pictures on the curve. In a narrow window they are a list.

| Shape | Sound |
|---|---|
| **Soft** | Rounds the peaks off smoothly |
| **Tape** | Rounds them off earlier and more gently |
| **Tube** | Rich. It rounds one side of the wave more than the other |
| **Hard** | Gritty. It clips the peaks off |
| **Fold** | Synthetic. It folds the peaks back down |
| **Crush** | Rough. It rounds the sound to fewer bits |

The lit part of the curve shows how far the sound reaches into it. Drag the curve up or down to turn **Drive**. The waves under it are the sound coming in, which is pale, and the sound going out.

## Controls

| Control | Does | Range |
|---|---|---|
| **Drive** | Sets how hard the sound is driven into the curve | -24 to +36 dB |
| **Color** | Leans the curve to one side for a warmer sound. It does nothing for **Crush** | 0 to 100 % |
| **Tone** | Makes the result darker below 0 % and brighter above | -100 to +100 % |
| **Output** | Sets the level after the curve | -24 to +12 dB |
| **Auto Gain** | Takes off the level that **Drive** adds | On or off |
| **Quality** (under **More**) | Makes loud high notes cleaner at a higher setting. It uses more CPU | **2x**, **4x** or **8x** |

## Driving one band

Turn on **Band** to drive only a part of the sound. The rest passes untouched. **Tone** and **Output** then change the band alone.

| Control | Does | Range |
|---|---|---|
| **Low Cut** | Sets the low end of the band | 20 Hz to 10 kHz |
| **High Cut** | Sets the high end. It stays at least an octave above **Low Cut** | 200 Hz to 20 kHz |
| **Listen** | Plays the band alone | On or off |

You can also drag the two edges of the band over the spectrum.

## Limits

- It drives one band at a time. The Multiband drives three.
- **Auto Gain** goes by the **Drive** knob. It doesn't measure how loud the result is.
