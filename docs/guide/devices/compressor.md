---
title: Compressor
description: "Steadier levels, ducking and drum hits: the curve, the characters, the sidechain, Duck and Transient."
sidebar:
  order: 24
---

The Compressor turns loud parts down so that a sound keeps a steadier level. It can also gate a sound, duck it under another track or shape the hits of a drum.

Choose one of its three modes at the top.

| Mode | Does |
|---|---|
| **Compress** | Turns each level down or up as a curve says |
| **Duck** | Turns the sound down while another track plays |
| **Transient** | Turns the start and the tail of each hit up or down |

Some places to start:

| To | Do |
|---|---|
| Even out a vocal | Load the preset **Vocal Leveler**. Raise **Input** to compress more |
| Bring a vocal to the front | Load the preset **Upfront Vocal** |
| Pump a bass under a kick | Choose the kick's track under **Sidechain** ([Duck](#duck)) |
| Cut the noise between drum hits | Load the preset **Drum Gate** |
| Give a snare more attack | Click **Transient** and raise **Punch** |

## The history

The moving picture shows the last two bars. The pale shape is the sound coming in. The coloured shape over it is the sound going out. The red at the top shows how far the sound is turned down.

With a sidechain, a line in the other track's colour takes the place of the red. In Transient, a line around the middle shows how far each hit is turned up or down.

## Compress

A new Compressor leaves everything under -18 dB alone and turns what is louder down 4:1.

### The curve

The level coming in runs from left to right. The level going out runs from bottom to top. A straight diagonal changes nothing. A flatter line compresses.

| Gesture | Does |
|---|---|
| Drag a point | Moves it. **Shift** keeps its height. **Ctrl** keeps its place across |
| Right-click empty space | Adds a point. A curve has up to eight |
| Right-click a point | Has **Type Values...**, the shapes for the line before it and **Delete Point** |
| **Alt**+click a point | Deletes it |
| Drag the hollow handle on a line | Bends the line. **Ctrl** makes fine steps |
| Right-click that handle | Straightens the line |

Point at a point to read its levels and the ratio of the line after it.

Under the curve are its menu, **Freeze** and **Snap**. The menu's **Shapes** are curves to start from. They include compression, a limiter, gates and an expander. **Freeze** locks the curve. **Snap** puts points on the grid's lines.

### Characters

| Character | Reacts to | Sound |
|---|---|---|
| **Clean** | Each peak | Adds no colour |
| **VCA** | The average level | Punchy. Short peaks pass through |
| **FET** | Each peak | Aggressive. It distorts more as it turns down more |
| **Opto** | The average level | Smooth. It lets go fast at first and then slowly |
| **Tube** | The average level | Warm. It adds more colour as it turns down more |

### Controls

| Control | Does | Range |
|---|---|---|
| **Input** | Sets the level going into the curve | -24 to +24 dB |
| **Attack** | Sets how fast the sound is turned down | 0.1 to 200 ms |
| **Release** | Sets how fast it comes back | 0.1 to 2000 ms |
| **Hold** | Holds on to a peak for this long. It stops a gate from chattering | 0 to 500 ms |
| **Look-Ahead** | Hears the sound this long before it plays, to catch the start of a hit | 0 to 10 ms |
| **Output** | Sets the level after the curve | -12 to +24 dB |
| **Auto** | Turns the sound up by half of what the curve takes off at 0 dB | On or off |

**More** has **Drive** (0 to 100 %), which saturates the result in the character's colour.

A gate closes at the speed of **Attack** and opens at the speed of **Release**.

### Listening to another track

**More** also has the **Sidechain** part. Choose a track there and the curve follows that track's level. Set the curve first: a Compressor you haven't changed yet switches to **Duck** when you choose a track.

| Control | Does | Range |
|---|---|---|
| **Low Cut** | Takes the bass out of what the Compressor listens to | 20 to 500 Hz |
| **High Cut** | Takes the treble out of it | 100 Hz to 20 kHz |
| **Listen** | Plays what the Compressor listens to | On or off |

The two cuts work without a sidechain too. The sound you hear keeps its bass and treble.

## Duck

1. Add a Compressor to the track that should duck.
2. Click **Duck**.
3. Choose the other track under **Sidechain**.

If every other control is still where it started, Phazite sets them to pump under a kick. **Duck Under** in a track's right-click menu does all of this in one step ([Sidechain](../mixer.md#sidechain)).

| Control | Does | Range |
|---|---|---|
| **Threshold** | Sets how loud the other track has to be. You can also drag its line in the history | -60 to 0 dB |
| **Depth** | Sets how far the sound goes down | 0 to 60 dB |
| **Attack** | Sets how long it takes to go down | 0.1 to 200 ms |
| **Hold** | Keeps it down for at least this long | 0 to 1000 ms |
| **Release** | Sets how long it takes to come back | 0.1 to 2000 ms |
| **Release Curve** | Bends the way back. It's slow at first above 0 and quick at first below | -100 to +100 % |

**More** has the same **Low Cut**, **High Cut** and **Listen** as Compress.

## Transient

Transient goes by the shape of each hit. Quiet hits change as much as loud ones.

| Control | Does | Range |
|---|---|---|
| **Punch** | Turns the start of each hit up or down by up to 15 dB | -100 to +100 % |
| **Sustain** | Turns the rest of it up or down by up to 18 dB | -100 to +100 % |
| **Speed** | Sets how long the start lasts. Use less for hats and more for kicks | 1 to 50 ms |
| **Low Cut** | Takes the bass out of what it listens to | 20 to 500 Hz |
| **Output** | Sets the level after it | -12 to +24 dB |

## Limits

- You draw the threshold, the ratio and the knee on the curve. You can't type a ratio.
- The left and right sides are always turned down together.
- Transient can't listen to another track.
- **Low latency** in the status bar bypasses Duck. It also bypasses Compress once **Look-Ahead** is about 1 ms or more.
