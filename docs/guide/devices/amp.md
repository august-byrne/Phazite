---
title: Amp
description: "A guitar or a bass through a real amp's sound: captures, cabinets, the gate, the tone and playing live."
sidebar:
  order: 28
---

The Amp plays a guitar or a bass through two files of yours.

- A **capture** (`.nam`) holds the sound of one real amp or pedal at one setting. [Neural Amp Modeler](https://www.neuralampmodeler.com) makes them.
- A **cabinet** is a sound file with the impulse response of a speaker.

Players share both online. None come with Phazite.

1. Arm the track of your guitar ([Recording](../recording.md#arm-a-track)) and add an Amp to it.
2. Drop a capture on the Amp or click **Choose...** under **Capture**.
3. Add a cabinet in the same way. Leave it out if the capture holds a whole rig with its speaker.
4. Turn **Gain** until the amp breaks up as much as you like.
5. Turn on **Gate**. Set **Threshold** above the hum and below your quietest note.

Under a capture's name you see who made it, the tone it has and the sample rate it was made at.

## Controls

| Control | Does | Range |
|---|---|---|
| **Gain** | Sets how hard the guitar drives the amp | -24 to +24 dB |
| **Gate** | Silences the hum between the notes | On or off |
| **Threshold** | Sets the level that opens the gate. The bar above it shows how loud the guitar comes in | -90 to 0 dB |
| **Release** | Sets how long the gate takes to close | 10 ms to 1 s |
| **Bass**, **Middle** and **Treble** | Turn that part of the amp's sound up or down | -12 to +12 dB |
| **Cabinet** | Plays the sound through the cabinet's file | On or off |
| **Output** | Sets the level after all of it | -36 to +24 dB |

## Playing live

A capture made at another sample rate than your audio device's adds a few milliseconds. The Amp shows how many. **Low latency** in the status bar bypasses such an Amp.

To play through it live, set **Sample Rate** in **Audio Settings** to the capture's. That is nearly always 48 kHz.

## Limits

- A capture plays in mono.
- The first 1.5 seconds of a cabinet's file play.
- Captures don't show in the browser. Drag them in from your file explorer.
- Captures of the older ConvNet kind don't play.
