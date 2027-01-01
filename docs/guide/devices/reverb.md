---
title: Reverb
description: "Rooms, plates, halls and impulses: the controls, the map and reverbs made from a sound file."
sidebar:
  order: 31
---

The Reverb puts a space around a sound. Choose one of its four spaces at the top.

| Space | Sound |
|---|---|
| **Room** | Small and medium spaces |
| **Plate** | Dense and bright. It starts at once |
| **Hall** | Long tails that stay smooth |
| **Impulse** | A recording of a real space, a reverse swell or a gate |

| To | Do |
|---|---|
| Give a voice some shine | Load the preset **Vocal Plate** |
| Get the cut-off drums of the 1980s | Load the preset **Gated Drums** |
| Let one chord ring for a long time | Choose **Hall** and raise **Decay** |
| Share one reverb between tracks | Click **+** beside a track's output in the mixer and choose it under **New Track with an Effect** ([Sends](../mixer.md#sends)) |

**Mix** starts at 25 %. On a track made with **New Track with an Effect** it starts at 100 %.

## Controls

| Control | Does | Range |
|---|---|---|
| **Decay** | Sets how long the tail takes to fade away | 0.2 to 20 s |
| **Size** | Sets how large the space is | 0 to 100 % |
| **Width** | Sets how far apart the tail's two sides are. 0 % is mono | 0 to 100 % |
| **Pre-Delay** | Sets the gap before the tail starts. A longer gap keeps a voice clear | 0 to 250 ms |
| **Damping** | Makes the highs above it fade sooner | 1 to 20 kHz |
| **Diffusion** | Blurs the echoes into a smooth tail | 0 to 100 % |
| **Low Cut** | Takes the bass below it out of the tail | 20 Hz to 1 kHz |
| **High Cut** | Takes the treble above it out of the tail | 1 to 20 kHz |
| **Slope** | Sets how sharply **High Cut** works | **6** or **12** dB an octave |

## The map

The picture shows how the tail fades. Time runs from left to right and pitch from bottom to top.

| Gesture | Does |
|---|---|
| Drag the tail sideways | Changes the decay |
| Drag the gap at its start | Changes the pre-delay |
| Drag its slanted corner up or down | Changes the damping |
| Drag its floor or its ceiling | Moves **Low Cut** or **High Cut** |

## Impulse

**Impulse** plays the sound through one of three sources. Choose it under the picture.

- **Sound** uses a sound file. Drop a recording of a room on the picture or click **Choose Sound...**. Any other sound works too.
- **Reverse** swells up and stops.
- **Gate** holds the tail at one level and cuts it off.

**Decay** sets how long the source plays, up to 10 seconds. **Size** changes the speed of a recording. At 0 % it plays twice as fast and an octave higher. At 100 % it plays half as fast and an octave lower. You hear a new decay or size after a short moment. **Damping** and **Diffusion** do nothing here.

## Limits

- No recordings of rooms come with Phazite.
- **Pre-Delay** doesn't follow the song's tempo.
- **Plate** treats the left and the right as one sound.
