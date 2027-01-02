---
title: Motion
description: "Chorus, flanger and phaser: the picture, the controls they share and those of each."
sidebar:
  order: 32
---

Motion makes a sound move by sweeping it back and forth. Choose one of its three modes at the top. A new Motion is a chorus.

| Mode | Sound |
|---|---|
| **Chorus** | Several copies that waver in pitch, like players who aren't quite in tune |
| **Flanger** | A whoosh like a passing jet |
| **Phaser** | A softer swirl that moves up and down through the sound |

| To | Do |
|---|---|
| Get the sound of an old string machine | Load the preset **String Ensemble** |
| Widen a bass and keep its lows solid | Load the preset **Solid Bass Chorus** |
| Send a jet through a guitar | Load the preset **Jet Sweep** |
| Swirl a pad slowly | Load the preset **Slow Swirl** |
| Play an organ through a rotating speaker | Load the preset **Rotary Slow** or **Rotary Fast** |

**Mix** starts at 50 %. The flanger and the phaser are strongest there. At 100 % you only hear the moving copy.

## The picture

The curve shows which parts of the sound are raised and cut right now. The strip under it shows the sweep. The two buttons at its left choose the shape. **Sine** slows down at each end and **Triangle** moves at one speed.

| Gesture | Chorus | Flanger | Phaser |
|---|---|---|---|
| Drag sideways | Delay | Delay | Frequency |
| Drag up or down | Depth | Feedback | Feedback |
| Turn the wheel | Rate | Depth | Depth |

A double-click resets the two values that a drag moves.

## In every mode

| Control | Does | Range |
|---|---|---|
| **Rate** | Sets how fast it sweeps | 0.05 to 20 Hz |
| **Note** | Sets the length of a sweep. It takes the place of **Rate** while **Sync** is on | 1/32 to 8 bars |
| **Sync** | Keeps the sweep in time with the song | On or off |
| **Depth** | Sets how far it sweeps | 0 to 100 % |
| **Delay** (Chorus and Flanger) | Sets how far the copy is behind the sound | 0.2 to 25 ms |
| **Frequency** (Phaser) | Sets the middle of the sweep | 50 Hz to 10 kHz |
| **Feedback** | Makes the effect ring more, above 0 % or below. The two directions sound different | -100 to +100 % |

**More** has two controls for every mode:

| Control | Does | Range |
|---|---|---|
| **Width** | Moves the two sides apart. At 100 % one goes up while the other goes down | 0 to 100 % |
| **Safe Bass** | Leaves everything below it untouched. At its lowest it's off | 20 Hz to 1 kHz |

## Chorus

| Control | Does | Range |
|---|---|---|
| **Voices** | Sets how many copies each side has | 1 to 8 |
| **Shimmer** | Adds a second, faster waver | 0 to 100 % |
| **High Cut** | Darkens the copies. At its highest it's off | 1 to 20 kHz |
| **Voice Phase** (under **More**) | Spreads the voices over the sweep, so they don't all move together | 0 to 100 % |
| **Spread** (under **More**) | Gives each voice a part of the sweep to itself | 0 to 100 % |

**Voice Phase** and **Spread** need two or more voices.

## Phaser

| Control | Does | Range |
|---|---|---|
| **Notches** | Sets how many cuts move through the sound | 1 to 6 |
| **Spacing** | Moves the cuts closer together or further apart | 0 to 100 % |

## Limits

- The flanger has no through-zero sweep.
- The sweep doesn't follow how loud the sound is. Link **Delay** or **Frequency** to an envelope follower for that ([Modulators and macros](../automation.md#modulators-and-macros)).
