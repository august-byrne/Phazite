---
title: The mixer and devices
description: Channels, sends, buses and sidechains, checking the mix, the Devices view, containers, freezing and bouncing.
sidebar:
  order: 6
---

The mixer has a strip for every track and folder. The master is on the right. **F9** switches between the mixer and the playlist.

## A strip, top to bottom

A strip follows the sound from its input to its output.

1. **Name and power switch.** An armed track also shows its arm switch.
2. **Input.** Click it to choose an instrument, an audio input or another track. **+ Instrument** means that the track has notes and nothing to play them. The number at the right is the highest peak since playback started. Click it to start again.
3. **Effects.** Each has a switch. A line under a compressor shows how far it turns the sound down. An EQ or a filter shows its curve.
4. **Sends and output.** The output is **Master**, a bus or another track.
5. **Fader and meter.** They share one scale. Its numbers are beside the master's fader.
6. **Pan and volume.** Click the volume to type it.

Point at a strip to see what you can add. **+ Effect** is under the effects. The **+** beside the output adds a send.

| Gesture | Does |
|---|---|
| Click a strip | Selects its track. The strips it sends sound to or gets sound from are outlined |
| Click an effect | Shows it in the Devices view |
| **Ctrl**+click or **Shift**+click effects | Selects several so you can group them |
| Drag an effect up or down | Moves it in the chain |
| Drag a send sideways | Sets its level. Click it to type one |
| Click a folder's input | Folds its tracks away |
| Drop a device or a preset from the browser | Adds it to the track |

## Faders and knobs

- Drag a fader or a knob to turn it. **Shift** makes fine steps. **Escape** puts it back while you drag.
- Double-click it to reset it.
- Right-click it and choose **Type a Value...** to set it exactly.
- The wheel turns the one under the pointer. After scrolling the mixer, let the wheel rest for a moment first.

## Mute and solo

The power switch does both. The playlist, the mixer and the inspector all have it.

| Gesture | Does |
|---|---|
| Click | Mutes the track or brings it back |
| Right-click | Solos the track alone or ends the solo |
| **Ctrl**+right-click | Solos it along with the ones soloed already |

A green switch means the track plays. A yellow one means it's soloed. An unlit switch with a faint symbol means that another track's solo silences it.

You hear a soloed track through the buses, tracks and reverbs it plays into. Soloing one of those plays everything that comes into it.

Muting silences a track's output but not its sends before the fader. Its instrument and effects keep running. [Freeze the track](#freezing-and-bouncing) to free the CPU. Undo doesn't change mute and solo.

## Sends

A send gives another track a copy of a track's sound. Several tracks can share one reverb this way.

- **+** beside a strip's output lists every track and bus you can send to. **New Track with an Effect** adds a track with the effect you choose.
- You can also start at the other end. Click **+ Input** on the track that should get the sound and choose a track under **Another Track**.
- Right-click a send for **Before the Fader** and **Remove Send**. A send before the fader keeps its level when you move the fader.
- Sends can be automated and modulated ([Automation and modulation](automation.md)).

To hear a track only through its sends, choose **No Output** in its output's menu.

## Folders and buses

A folder is a bus. Its tracks play through its effects, its fader and its meter. Choose a bus in the menu of a track's output to move the track into that folder. **New Bus from the Selected Tracks** in the same menu makes a new one.

A plain folder has no sound of its own. Its fader only scales its tracks' volumes. To make a folder plain, remove its effects and turn off **Mix as a Bus** in its right-click menu. It becomes a bus again when you add an effect.

## Playing into another track

A track can play into another track instead of a bus. Choose one under **Tracks** in the menu of its output. The other track adds the sound to its own before its effects.

A track is greyed out in the menu if the sound would come back to where it began.

## Sidechain

A device with a sidechain listens to another track. Phazite's Compressor, Multiband and Vocoder have one. Some plug-ins do too.

Choose the track under **Sidechain** in the device's editor. If you don't see it, look under **More**. If you've already changed a Multiband's settings, also turn on **Sidechain** for one of its bands. A plug-in has it at the right end of its window's header. The device's name in the mixer then gets a stripe in that track's colour.

A muted track still feeds the sidechain. That lets a kick you never hear duck a bass.

**Duck Under** in a track's right-click menu sets this up in one step. Choose the track to duck under. Phazite adds a Compressor that listens to it.

## The master

The master's strip shows how loud the song is. The large number is the whole song's loudness in LUFS. Below it are the last three seconds, this moment and the true peak. Click them to start again.

## Checking the mix

**File > Check Mix** listens through the song and lists its likely problems in the left panel, each with its tracks, its bars and a line on why it might matter. It changes nothing in the song.

It looks for:

- clipping, true peaks and a loudness away from your target
- a loudness range that is very wide or almost none
- what goes in mono, a kick and a bass that cancel each other, wide bass
- two tracks that crowd the same lows or mids
- harshness
- a track nobody hears

**Show Me** selects the tracks and the bars and puts the playhead at their start. **Dismiss** hides a problem until you close the project and **Bring Back** shows it again.

The list at the top sets the target: **Streaming** (-14 LUFS), **Broadcast** (-23 LUFS), **Loud release or club** (-9 LUFS) or **No loudness target**.

## The Devices view

The **Devices** tab in the lower panel (**F6**) shows the selected track's devices.

The column at the left has the track's instrument, effects, [modulators and macros](automation.md#modulators-and-macros). Click a device to see it beside the column. A plug-in shows knobs for its main controls and opens in its own window.

A handle in a device's picture works like a knob. Drag it, double-click it to reset it or right-click it for its menu.

### Adding devices

**+ Instrument** and **+ Effect** list [Phazite's devices](devices/index.md) and your plug-ins. **F8** finds one by name. You can also drag devices and presets in from [the browser](browser.md#putting-things-into-the-song). A new instrument replaces the one the track has.

### Mix, menu and presets

**Mix** blends an effect with the sound that comes in. At 0 % you only hear the sound coming in. At 100 % you only hear the effect. This knob can't be automated yet.

Right-click a device, here or in the mixer, to replace it, move it, group it, save it as a preset or remove it.

**Presets** lists the device's presets. For Phazite's own devices, **Swap: Try Them in Place** tries them one by one while the song plays ([Swap](browser.md#swap)).

### The Sampler's instruments

The Sampler's **Instrument** mode plays a whole instrument. Twenty-three come with Phazite as presets, among them a piano, guitars, basses, strings, brass, winds and mallets.

It also plays SFZ files, which are instruments made of many recordings. Drag one from the browser onto a track or choose **Choose an SFZ File...** in the Sampler.

The Sampler draws the keys and velocities of each sound. If it leaves something out of an SFZ file, a line under them says what. Click that line for the whole list. If the file can't be read, the Sampler says why. **Reload** tries again.

## Containers

A container holds several devices as one. It has eight macro knobs and chains that play side by side.

- **Group into Container** (**Ctrl+G**) puts the selected devices into one. **Ungroup Container** (**Ctrl+Shift+G**) takes them out again while it has a single chain.
- **Container** at the top of the **+ Instrument** and **+ Effect** menus adds an empty one.
- **+ Chain** adds a chain. Its switch mutes and solos it as a track's does. Right-click its name to rename, duplicate, move or remove it.
- Drag a macro's grip onto a knob in the container to link them. The knob moves once you turn the macro.

**Split** sets what each chain of effects gets:

| Split | Each chain gets |
|---|---|
| **Layers** | The whole sound |
| **Frequency Bands** | One band of it |
| **Mid and Side** | Its middle or its sides |
| **Left and Right** | Its left or its right |

In an instrument container, each chain plays an instrument of its own. Drag the ends of its **Keys** and **Velocity** bars to choose the notes it plays.

## Freezing and bouncing

- **Freeze Track** plays a track from a file so that its instrument and effects use no CPU. The fader, the pan and the sends still work. Click the snowflake to unfreeze it. Changing its clips or its frozen devices unfreezes it too.
- **Bounce in Place** renders a track onto a new audio track below it and mutes the original.
- **Consolidate** joins clips into one ([Audio clips](audio-clips.md#consolidating)).

The first two are in the track's right-click menu. They don't work on folders or on tracks that others play into or send to. Point at **CPU** in the status bar to see which tracks are worth freezing.

## Not yet

- Comparing two settings of a device (A/B)
- Moving a device to another track. Save it as a preset and load it there instead
