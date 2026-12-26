---
title: Filter
description: "Opening and closing a sound: the graph, the types, resonance and drive."
sidebar:
  order: 23
---

The Filter takes away part of a sound. Move its cutoff to open or close the sound. A new Filter is open all the way and changes almost nothing.

| To | Do |
|---|---|
| Open a sound over eight bars | Right-click **Cutoff**, choose **Automate** and draw a rising line ([Automation](../automation.md#automating-a-control)) |
| Make a bass squelch | Load the preset **Acid Squelch** and move **Cutoff** |
| Make a pad speak | Load the preset **Vowel Talk** and move **Cutoff** |
| Make a sound rough and digital | Load the preset **Lo-Fi Downsample** |

## The graph

The curve shows what the filter lets through. Behind it are the spectrum of the sound going out and a fainter one of the sound coming in.

| Gesture | Does |
|---|---|
| Drag sideways, anywhere on the graph | Moves the cutoff |
| Drag up or down | Changes the resonance |
| Turn the wheel | Changes the drive |
| Double-click | Resets the cutoff and the resonance |

## Types

Click a picture at the top left of the graph to choose a type. In a narrow graph they are a list.

| Type | Does |
|---|---|
| **Low Pass** | Keeps what is below the cutoff |
| **High Pass** | Keeps what is above the cutoff |
| **Band Pass** | Keeps what is around the cutoff |
| **Notch** | Takes away what is around the cutoff |
| **Comb +** | Rings at the pitch of the cutoff |
| **Comb -** | Rings at the same pitch and sounds hollow |
| **Vowel** | Sounds like a sung vowel. The cutoff moves it from U through O, A and E to I |
| **Phaser** | Cuts three notches that move with the cutoff |
| **Sample & Hold** | Lowers the sample rate. What is above the cutoff folds back below it |

The Synth, FM and the Sampler have the same types.

## Controls

| Control | Does | Range |
|---|---|---|
| **Cutoff** | Sets the filter's frequency | 20 Hz to 20 kHz |
| **Resonance** | Makes the sound at the cutoff stand out. A comb rings for longer | 0 to 100 % |
| **Slope** | Sets how sharply the first four types cut | **12** or **24** dB an octave |
| **Clean** or **Driven** | Chooses how the drive works | |
| **Drive** | Sets how hard the sound is driven | 0 to 24 dB |
| **Quality** | Makes the drive cleaner at a higher setting. It uses more CPU | **2x**, **4x** or **8x** |

**Clean** saturates the sound before it reaches the filter and keeps quiet sounds at their level.

**Driven** saturates the resonance itself. The sound gets louder and thicker as you raise **Drive**. With **Resonance** near 100 % the filter sings at the pitch of the cutoff, even when nothing comes in. The first four types can be driven.

## Limits

- The filter has no LFO of its own. Link **Cutoff** to one of the track's modulators to keep it moving ([Modulators and macros](../automation.md#modulators-and-macros)).
- It can't filter the left and the right differently.
