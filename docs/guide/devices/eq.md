---
title: EQ
description: "Raising and lowering parts of a sound: the graph, the eight bands, dynamic bands and phase."
sidebar:
  order: 22
---

The EQ raises and lowers parts of a sound, from the bass to the treble. It has eight bands. A new EQ changes nothing.

| To | Do |
|---|---|
| Take the rumble out of a voice or a guitar | Load the preset **Low Cut Cleanup**. Drag the first dot to move the cut |
| Find a harsh spot | Drag a dot up and move it sideways until it sounds worst. Then drag it down |
| Soften the "s" in a vocal | Load the preset **De-Ess** |
| Keep the bass in the middle | Load the preset **Mono Bass Cleanup** |

## The graph

Low frequencies are at the left and high ones at the right. The curve shows how much each is raised or lowered. The spectrum of the sound going out is behind it. A fainter one shows the sound coming in.

| Gesture | Does |
|---|---|
| Drag a dot | Moves the band's frequency and gain. **Shift** makes fine steps |
| Turn the wheel over a dot | Changes its Q |
| Double-click a dot | Resets its frequency, gain and Q |
| Right-click a dot | Has its type, its placement, **Make Dynamic** and **Turn Off** |

## The bands

Click a numbered tab over the graph to see that band's controls in the row under it. The switch beside the band's name turns it on and off. Bands 1 and 8 are cuts and start turned off.

| Control | Does | Range |
|---|---|---|
| **Type** | Chooses the band's shape | Six shapes |
| **Placement** | Chooses which part of the sound the band changes | **Stereo**, **Mid**, **Side**, **Left** or **Right** |
| **Frequency** | Sets where the band is | 20 Hz to 20 kHz |
| **Gain** | Raises or lowers the band | -24 to +24 dB |
| **Slope** | Sets how steep a cut is. It takes the place of **Gain** | 12 to 48 dB/oct |
| **Q** | Sets how narrow the band is. On a cut, more than 0.71 adds a bump at its edge | 0.1 to 18 |
| **Dynamic** | Lets the sound move the band's gain ([Dynamic bands](#dynamic-bands)) | On or off |

| Type | Changes |
|---|---|
| **Low Cut** | Takes away what is below its frequency |
| **Low Shelf** | Raises or lowers everything below its frequency |
| **Bell** | Raises or lowers what is around its frequency |
| **Notch** | Takes away a narrow part |
| **High Shelf** | Raises or lowers everything above its frequency |
| **High Cut** | Takes away what is above its frequency |

**Mid** is what the left and the right have in common. **Side** is what is different between them. With a band on either one, the graph draws a curve for the middle and a dashed one for the sides.

## Dynamic bands

A dynamic band moves its gain while the sound in that band is loud. A de-esser works this way. Only shelves and bells can be dynamic.

Turn on **Dynamic** in the band's row. Two more controls appear.

| Control | Does | Range |
|---|---|---|
| **Amount** | Sets how far the gain moves. Below 0 it goes down | -24 to +24 dB |
| **Threshold** | Sets how loud the band has to be before it moves | -60 to 0 dB |

The gain has moved the whole way once the band is 12 dB over the threshold. In the graph, a line from the dot shows how far it can go. A mark on the line shows where it is now. Drag the hollow handle at the end of the line to change the amount.

## Output and phase

**Output** sets the level after the bands (-24 to +24 dB).

**Phase** has two settings:

- **Min** has no delay. Use it for most sounds.
- **Lin** keeps all frequencies in time with each other. Use it on a master or on one of several microphones on the same source. It delays the sound by about 85 ms, and Phazite delays the other tracks to match. You may hear a faint sound just before a kick or another sharp hit.

## Limits

- You can't listen to one band alone.
- A dynamic band has no attack or release controls and can't listen to another track.
- With **Lin**, narrow bells and steep cuts below about 100 Hz are less exact than the curve shows.
- **Low latency** in the status bar bypasses an EQ set to **Lin**.
