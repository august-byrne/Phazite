---
title: Multiband
description: "A compressor for the lows, the mids and the highs: the split, the bands, the master band and the sidechain."
sidebar:
  order: 25
---

The Multiband splits a sound into its lows, mids and highs. Each band has a compressor, saturation and width of its own. A master band then works on all three together.

A new Multiband changes nothing until a band goes over 0 dB.

| To | Do |
|---|---|
| Make a mix denser | Load the preset **Gentle Master** on the master |
| Soften the "s" in a vocal | Load the preset **De-esser Split Band** |
| Bring up the quiet parts of a drum loop | Load the preset **Upward Squash** |
| Duck only the lows of a bass under a kick | Load the preset **Low Duck** on the bass. Click **More** and choose the kick's track under **Sidechain** |

## The split

The values at the top set where the bands meet.

| Control | Does | Range |
|---|---|---|
| **Low Cut** | Takes away everything below it | 10 to 500 Hz |
| **Low/Mid** | Sets where the lows end and the mids begin | 20 Hz to 2 kHz |
| **Mid/High** | Sets where the mids end and the highs begin | 500 Hz to 20 kHz |

The bands' picture shows the same split over the spectrum. It's under **More**, or at the right in a wide window.

| Gesture | Does |
|---|---|
| Drag the line between two bands | Moves the split |
| Drag a band up or down | Sets its output |
| Click a band | Selects it |
| Double-click a line or a band | Resets it |
| Click **12** or **24** in a top corner | Sets how sharply the bands are split, in dB an octave |

## A band

Click a band's name to select it. The curve and the Monitor then show that band. The switch in its row mutes it. Right-click the switch to solo it.

**Mode** sets what the band does:

- **Compress** turns it down or up as its curve says.
- **No Compression** turns off the compressor only.
- **Bypass** passes the mid or the master band as it comes in. A low or high band on Bypass joins the mid band and gets its settings, so choose **No Compression** to leave one of them alone.

The curve works as the Compressor's does ([The curve](compressor.md#the-curve)). You can copy a curve from one device and paste it into the other.

The Monitor shows the band's last few seconds. **Traces** chooses what it draws and **Speed** how fast it moves. Click it to pause it.

| Control | Does | Range |
|---|---|---|
| **Input** | Sets the level going into the compressor | -24 to +24 dB |
| **Attack** | Sets how fast the band is turned down | 0 to 500 ms |
| **Release** | Brings it back slowly at first and then faster | 0 to 2000 ms |
| **Output** | Sets the band's level | -24 to +24 dB |

**More** has the selected band's other controls.

| Control | Does | Range |
|---|---|---|
| **Width** | Makes the band mono at -100 % and twice as wide at +100 % | -100 to +100 % |
| **Detection** | **Peak** reacts to each peak. **RMS** reacts to the average and lets short hits pass | |
| **Hold** | Holds on to a peak for this long, or averages over this long with **RMS** | 0 to 1000 ms |
| **Slow Release** | Brings the band back fast at first and then more slowly | 0 to 2000 ms |
| **Curve** | Rounds off the attack and the slow release | 1 to 8 |
| **Release Curve** | Makes **Release** wait longer before it speeds up | 1 to 8 |
| **Drive** | Saturates the band, softly below 0 % and more firmly above | -100 to +100 % |
| **Ceiling** | Sets the most the saturation lets out | -24 to +6 dB |

## The master band

The master band works on the three bands together and has the same controls. Two more belong to the whole device:

| Control | Does | Range |
|---|---|---|
| **Band Mix** | Blends the three bands with the sound coming in, before the master band | 0 to 100 % |
| **Look-Ahead** | Lets the low, mid and high bands hear a hit this long before it plays. It's under **More** while **Master** is selected | 0 to 5 ms |

## Sidechain

Any band can listen to another track.

1. Click **More** and choose the track under **Sidechain**.
2. Select a band and turn on its **Sidechain** button.

If every control is still where it started, Phazite does the second step for you. It sets the low band to duck, as the preset **Low Duck** does.

| Control | Does | Range |
|---|---|---|
| **Low Cut** | Takes the bass out of what the bands listen to | 20 to 500 Hz |
| **High Cut** | Takes the treble out of it | 100 Hz to 20 kHz |
| **Listen** | Plays what the bands listen to | On or off |
| **Hears Mid** | Makes the master's compressor listen to the mid band. The low and high bands then don't compress | On or off |

## Limits

- There are always three bands.
- Short peaks can pass 0 dB. Use a Limiter where nothing may go over.
- It has no Mix beside its name. Use **Band Mix**.
- It delays the sound by 10 ms, and Phazite delays the other tracks to match. **Low latency** in the status bar bypasses it.
