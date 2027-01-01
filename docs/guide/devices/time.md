---
title: Time
description: Half speed, stutters and tape stops.
sidebar:
  order: 33
---

Time slows a sound down, repeats a slice of it or stops it like a tape. Choose one of its three modes at the top.

| Mode | Does |
|---|---|
| **Half Speed** | Plays the sound in loops at a slower speed and a lower pitch |
| **Stutter** | Repeats a short slice |
| **Tape Stop** | Slows the sound down to a stop and brings it back |

**Engage** at the top turns the effect on and off. A new Time starts in Half Speed with **Engage** on.

| To | Do |
|---|---|
| Halve the speed of a drum break | Load the preset **Half-Time Bars** |
| Stutter the end of a phrase | Choose **Stutter**. Right-click **Engage**, choose **Automate** and turn it on where the stutter should start |
| Stop the whole song like a tape | Put Time on the master and choose **Tape Stop**. Automate **Engage** to go on at the stop and off where the music comes back |

In Half Speed, the loops start on the grid of the song while it plays. You can turn **Engage** on in the middle of a bar and still be in time. Stutter and Tape Stop start the moment **Engage** goes on.

## Half Speed

| Control | Does | Range |
|---|---|---|
| **Loop** | Sets how long each loop is | 1/32 to 4 bars |
| **Speed** | Sets how fast it plays. **1/2** is an octave lower | **1/4**, **1/2**, **2/3** or **3/4** |
| **Smooth** | Fades from one loop into the next, over up to 50 ms | 0 to 100 % |

## Stutter

| Control | Does | Range |
|---|---|---|
| **Slice** | Sets how long the slice is | 1/32 to 1 bar |
| **Every** | Takes a new slice this often. With **Off** the first one repeats until **Engage** goes off | **Off**, **1/4**, **1/2**, **1 bar** or **2 bars** |
| **Gate** | Sets how much of each repeat you hear | 5 to 100 % |
| **Pitch** | Makes the repeats climb or fall step by step | -12 to +12 semitones |
| **Smooth** | Fades the ends of each repeat | 0 to 100 % |

## Tape Stop

| Control | Does | Range |
|---|---|---|
| **Stop** | Sets how long the tape takes to stop | 10 ms to 4 s |
| **Sync** | Sets the stop as a note value with **Note** | 1/32 to 4 bars |
| **Start** | Sets how long the tape takes to come back up to speed. It catches up with the song | 0 to 4 s |
| **Curve** | Sets how it slows down. Below 0 % it slows quickly at first. Above 0 % it holds its speed and then drops | -100 to +100 % |

## The picture

Drag anywhere on the picture to move its dot.

| Mode | Sideways | Up or down |
|---|---|---|
| **Half Speed** | **Smooth** | **Speed** |
| **Stutter** | **Gate** | **Pitch** |
| **Tape Stop** | **Stop** | **Curve** |

## Limits

- It can't play a sound backwards.
- The repeats of a stutter are all the same length.
- A Half Speed loop starts again after 8 seconds. That cuts loops of 4 bars in songs slower than 120 BPM.
