---
title: Limiter
description: Making a song louder and keeping its peaks under a ceiling.
sidebar:
  order: 26
---

The Limiter makes a sound louder and keeps its peaks under a ceiling. It's made to be the last device on the master.

| To | Do |
|---|---|
| Make a finished song louder | Raise **Gain**. Stop before the drums sound flat |
| Only catch stray peaks | Load the preset **Safety Limiter** |
| Shave the tips off a drum bus | Load the preset **Drum Bus Shaver** |

## Controls

| Control | Does | Range |
|---|---|---|
| **Gain** | Raises the sound before it's limited | 0 to +24 dB |
| **Ceiling** | Sets the level that nothing goes over | -12 to 0 dB |
| **Release** | Sets how fast the level comes back after a peak. A very short release can distort the bass | 1 to 1000 ms |

The ceiling holds for true peaks too. Those are peaks between the samples that show up only when the song is played back.

## The history

The moving picture shows the last two bars. The pale shape is the sound coming in, after **Gain**. The coloured shape is the sound going out. The red at the top shows how far the sound is turned down.

Drag the line across the history to move the ceiling.

The meters show the peaks coming in, the reduction and the peaks going out. Click the numbers under them to reset them.

## Limits

- It has no Mix. Blending in the original sound would let peaks past the ceiling.
- The left and right sides are always turned down together.
- It delays the sound by about 2 ms, and Phazite delays the other tracks to match. **Low latency** in the status bar bypasses it.
- It doesn't measure loudness. The master's strip in the mixer does ([The master](../mixer.md#the-master)).
