---
title: Delay
description: "Echoes: the picture, their time, their sound and ducking."
sidebar:
  order: 30
---

The Delay repeats a sound as echoes. Each echo is quieter, darker and thinner than the one before. A new Delay plays them a dotted eighth apart.

| To | Do |
|---|---|
| Change the rhythm of the echoes | Turn **Note** |
| Get one quick echo behind a voice | Load the preset **Slapback Echo** |
| Keep the echoes out of a singer's way | Raise **Duck**. The echoes come up when the singing stops |
| Share one delay between tracks | Click **+** beside a track's output in the mixer and choose it under **New Track with an Effect** ([Sends](../mixer.md#sends)) |

**Mix** starts at 25 %. On a track made with **New Track with an Effect** it starts at 100 %.

## The echoes

The first bar in the picture is the sound coming in. The bars after it are its echoes. With **Ping-Pong** on or **Link** off, the left side is above the line and the right side below.

| Gesture | Does |
|---|---|
| Drag an echo sideways | Changes the time |
| Drag it up or down | Changes the feedback |
| Drag an end of the band under the echoes | Moves **Low Cut** or **High Cut** |

## Time

| Control | Does | Range |
|---|---|---|
| **Note** | Sets the time as a note value. **T** is a triplet and **D** is dotted | 1/32 to 1 bar |
| **Time** | Sets the time in milliseconds. It takes the place of **Note** while **Sync** is off | 1 ms to 2 s |
| **Sync** | Keeps the echoes on the song's tempo | On or off |
| **Link** | Gives both sides the same time. Turn it off to set the right side by itself | On or off |
| **Note Right**, **Time Right** | Set the right side's time | As the left side's |

**Transition**, under **More**, sets what you hear when the time changes. **Repitch** bends the pitch as a tape does. **Fade** fades to the new time without a bend.

## Sound

| Control | Does | Range |
|---|---|---|
| **Tape** or **Clean** | **Tape** saturates every echo softly. **Clean** repeats it as it was | |
| **Feedback** | Sets how much of an echo comes back as the next one. Above 100 % the echoes grow | 0 to 110 % |
| **Ping-Pong** | Bounces the echoes between the left and the right | On or off |
| **Low Cut** | Thins out each echo a little more | 20 Hz to 2 kHz |
| **High Cut** | Darkens each echo a little more | 1 to 20 kHz |
| **Mod Rate** | Sets how fast the time wavers | 0.05 to 10 Hz |
| **Mod Depth** | Sets how far it wavers. Short times sound like a chorus | 0 to 100 % |
| **Duck** | Turns the echoes down while the sound plays | 0 to 100 % |
| **Freeze** | Repeats the echoes you hear until you turn it off. New sound doesn't join them | On or off |

## Limits

- An echo in time with the song is a bar long at most. No echo is longer than 5 seconds.
- It can't play echoes backwards.
