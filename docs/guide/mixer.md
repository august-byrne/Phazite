---
title: The mixer and devices
description: Channels, faders and meters, sends, folders as buses, the sidechain, the Devices view, containers, freezing and bouncing.
sidebar:
  order: 6
---

The mixer shows every channel of the song side by side: a strip for each track and folder, and the master on the
right. Press **F9** to show it in place of the playlist, and again to go back; the track selected there is in view here.
Its instrument and effects show in the lower panel's **Devices** tab (**F6**).

## A strip, top to bottom

A strip reads as the sound goes, from what comes in at its top to where it goes at its foot:

1. **The name,** under the track's colour, with the track's switch for mute and solo and, while it is armed, its arm
   switch.
2. **What comes in:** the track's instrument, the input it records, or the tracks it takes in. Click it to choose an
   instrument, an audio input or another track, or to take away what is there; with nothing coming in, it says **+ Input**.
   A track with notes and nothing to play them says **+ Instrument**, tinted, so you can see why it makes no sound. Click a
   folder's **3 tracks** to fold them away. At the right is the highest peak since you started playing: click it to start
   again.
3. **The effects,** each with its switch. Click one to show it in the Devices view. A line under a compressor's name shows
   how far it turns the sound down, and an EQ or a filter shows its curve.
4. **Where the sound goes:** a row for each send, with how much of a copy goes there, and under them the output,
   **→ Master**, a bus or another track.
5. **The fader over its meter,** down the right side. All of them stand level with the master's, which has the numbers.
6. **The pan and the volume** along the foot. Click the number to type one.

The strip you select, and the one under the pointer, also show what you can add: **+ Effect**, **+** beside the output for a
send, and the arm switch of a track that can record.

| Gesture | Does |
|---|---|
| Click a strip | Selects its channel |
| Click an effect's name | Shows it in the Devices view |
| **Ctrl**+click or **Shift**+click an effect's name | Selects effects together, to group them |
| Right-click an effect's name, or the instrument's | Opens its menu |
| Drag an effect's name up or down | Moves it in the chain |
| Drag a send sideways | Sets how much goes there; click it to type a level |
| Right-click a send | Takes it before the fader, or removes it |
| Drop a device or a preset from the browser | Adds it to the channel |

The selected strip stands lighter than the others. Selecting a channel outlines the channels it feeds and those that feed
it, through sends, buses and sidechains.

## Faders, pan and meters

- The fader shows and takes decibels. 0 dB is about three quarters of the way up, and the top is +6 dB. While you hold
  one, a line runs from it to the numbers beside the master's.
- The meter under the fader reads on the same scale: a sound at -12 dB lights it up to the scale's -12, wherever the
  fader is.
- Pan keeps a sound's loudness wherever it is panned.
- Every fader and knob takes a typed value: right-click it and choose **Type a Value...**. A double-click puts it back
  where it started.
- The wheel over a fader or a knob turns it: a turn of several notches is one step to undo, which ends when the wheel
  rests for half a second, or when you press the mouse, move the pointer off the control, press a key on it or run a command.
  A turn of the wheel that began by scrolling the mixer goes on scrolling it: the knobs and faders that slide under the
  pointer stay as they are. To turn one, let the wheel rest or move the mouse, then turn the wheel over it.
- **Escape** while you drag a fader or a knob, a knob's modulation ring, or a handle in a device's picture puts it back
  where it was when you pressed, leaving nothing to undo.
- A handle in a device's picture (an EQ band's dot, a crossover, an envelope's point) works as a knob does: it moves as
  far as you drag it, from where it is set, even when a modulator moves it as it plays, and a fifth as far with
  **Shift**; a click on it changes nothing; a double-click puts back what it moves; a right-click shows each of its
  parameters' menus, with **Type a Value...**; and while the pointer is over it, the picture's corner says what it is
  set to. A picture with one handle (the Filter's dot, the Saturator's curve) is dragged from anywhere on it. Where the
  wheel turns something over a handle (an EQ band's Q), the hint bar says what ("Wheel: Band 4 Q").

## Mute and solo

Each track has one small switch, the power symbol on a key, for both mute and solo: in its playlist header, its mixer
strip and the inspector.

| Gesture | Does |
|---|---|
| Click | Mutes the track (its key goes out); again to hear it |
| Right-click | Solos the track alone; again to end the solo |
| **Ctrl**+right-click | Solos it along with the tracks soloed already |

A playing track's key is lit green; a soloed track's is lit yellow and ringed; a track that other tracks' solos
silence shows its key out and its symbol faint. A solo never changes the mute switches, and soloing a folder solos its
tracks. A track that plays into another goes with it as a bus's track goes with its bus, and muting the one it plays
into silences both.

Soloing a track keeps heard what its sound goes through, by its output or its sends, but only as it carries that sound:
solo Lead, which plays into Fed and sends to a reverb, and you hear Lead alone, through Fed's effects and fader and with
its reverb. Fed's own instrument and clips are silent (they play on underneath, so they are there again at once when the
solo ends). And soloing a track hears everything that comes into it: solo Fed and you hear Fed with Lead; solo the reverb
and you hear the reverb of every track that sends to it, without the tracks themselves. Neither mute nor solo is an undo
step. **Mute Track** and **Solo Track** are in the track's right-click menu too.

Mute silences a track's output only: its sends before the fader go on, those after it are silent, and its instrument
and effects play on underneath, as in other DAWs, so a note it holds, a reverb's tail and a delay's echoes are heard at
once when you unmute it. A track silenced by another's solo sends nothing, but to a soloed track. A muted track still
uses its CPU: **Freeze Track** frees it.

## Sends

A send gives another track a copy of a track's sound, at a level of its own: several tracks can share one reverb that
way. Any track or bus can send to any other; the one that takes it in is a track like the rest, which can have an
instrument and clips of its own too.

- **+** beside a strip's output offers **New Track**, **New Track with an Effect**, which names the track after the
  effect you choose, then every track and bus it can send to, those that are sent to already first. It is one step
  either way, and a new track goes last. You can make the same send from the other end: click **+ Input**, or what
  comes in, on the strip that takes it in, and choose the track under **Another Track**; on a bus, right-click its **3
  tracks**.
- Drag a send's row to set how much goes there. Right-click it and choose **Before the Fader** to take the sound before
  the fader rather than after it, or **Remove Send**. Like any knob, a send can be automated (a reverb throw on one word)
  and modulated ([Automation and modulation](automation.md)).
- The track still plays through its own output. To run several tracks' whole sound through one effect, put them in a bus
  instead; to hear a track through its sends alone, choose **No Output** in its output's menu.
- A track that only takes in others shows as a thin row in the playlist, with an arrow before its name, until you put a
  clip or an instrument on it.

## Folders and buses

- A folder is a bus: it mixes its tracks through its own effects, fader and meter.
- **Mix as a Bus**, in the folder's right-click menu and in the inspector, can make it a plain folder, which has no sound
  of its own and whose fader only scales its tracks' volumes. A plain folder becomes a bus again when it gets an effect.
  Either way its volume keeps its automation and modulation; a plain folder has no pan, so its pan's go.
- The output's row on a track's strip offers **Master**, the buses, then under **Tracks** every track, **New Bus from the
  Selected Tracks**, which puts the selected tracks into a new bus that they play into, and **No Output**, which plays the
  track only through its sends. Choosing a bus moves the track into that folder.

## Playing into another track

Choose a track under **Tracks** in the menu of a channel's output, and the channel's sound plays into that track, from where
the channel is in the playlist: a guitar into a track with an amp, several voices into one with a shared compressor.
The track adds what comes in to its own sound before its effects, so its effects, fader and sends take both, and its
strip says how many play into it ("From 2 tracks"), its tooltip which.

- A track whose sound already goes into the channel is greyed out, with why: sound can't come back to where it
  began. A change that would make it come back (a track moved into a bus) takes that output, or that send, away.
- Deleting the track sends what played into it back where it is. Duplicating a track keeps its output.
- A track others play into or send to can't be frozen or bounced in place: what comes into it would be frozen too. Send
  them elsewhere first.

## Sidechain

A device with a sidechain input (Phazite's Compressor, Multiband and Vocoder, or a plug-in that has one) can listen to
another track instead of the sound passing through it. You choose what it listens to inside the device: under
**Sidechain** in the editor of one of Phazite's devices (in the Compressor's header while it ducks, and in its **More**
while it compresses, in the Multiband's **More**, and in the Vocoder's header, after its carrier's buttons, where
picking a track makes **Track** its carrier), or at the right end of a plug-in window's header.

- Its menu lists **None** and the other tracks and buses, each with its colour. One whose sound comes from the
  device's own track would make a loop, so it is greyed out, with why.
- Choosing a source turns the sidechain on. A muted source still feeds the sidechain, so a kick you never hear can
  still duck a bass.
- When the source comes later than the device's own track (a kick through a linear-phase EQ), the device's track
  waits for it, so a duck stays on its kick whatever is on the kick's track.
- In the mixer, a device that listens to a track has a stripe of that track's colour down its left.
- A device inside a container has a sidechain too, chosen the same way. It keeps what it listens to when you group it,
  ungroup it, move it to another chain or duplicate its chain, and its container's slot in the mixer shows the stripe.

**Duck Under**, in a track's right-click menu, does "duck the bass under the kick" in one step: choose the track to
duck under, and Phazite adds its Compressor after the track's effects, listening to it.

## The master

The master's strip has its effects and its fader where a track's are, with the numbers every fader is read by, and at its
foot the loudness: the whole song's in LUFS, large, then the last three seconds' and this moment's, and the true peak. A
click on them starts the whole song's and the true peak again.

## The Devices view

The lower panel's **Devices** tab (**F6**) shows the selected track's devices, or those of the track whose clip the clip
editor shows: the lower panel shows one track in both its tabs. The panel's tab row names the track at its right end,
with its colour; the track is lit in the playlist and the mixer too, also while you have one of its devices or clips selected
instead.

- **A column down the left** holds the track's whole chain. First its instrument, or **+ Instrument** (**Choose
  instrument** while the track's notes make no sound); a folder and the master have none. Then the effects
  one under another, in the order the sound goes through them, each with its name, its **Mix** and its switch, then
  **+ Effect**.
- **Beside the column** the device you clicked takes the rest of the panel: one of Phazite's own devices shows its
  editor, with its modes, views and main settings in the panel's tab row above it; a plug-in shows knobs for its main
  parameters, and its own interface opens in its window. Its **Presets**
  button and its window's button are under its line in the column.
- **Modulators and macros** are chips under the devices, under a line with their name, with **+ Modulator** to add one
  ([Automation](automation.md#modulators-and-macros)). The column scrolls when it holds more than fits.

**Adding devices.** **+ Instrument** and **+ Effect** list Phazite's devices, then the plug-ins found by scanning.
**Add Instrument or Effect** (**F8**) finds one by name ([The browser](browser.md#the-plug-in-picker)), and devices and
presets drag in from the browser. An instrument chosen for a track that has one replaces it.

**Instruments.** The Sampler's **Instrument** mode plays a whole instrument, a sound for every few keys and strengths.
Phazite's own are presets: Nylon Guitar, Piano, Upright Bass, Harp, Vibraphone, Marimba, Xylophone, Glockenspiel and
Kalimba. It plays SFZ files too, instruments of many recordings: drag one from the browser onto a track, onto the
Sampler's slot, or into its editor, or choose one with **Choose an SFZ File...** in its Main view; then the button over
the instrument names it, and its menu has **Choose an SFZ File...**, **Reload**, **Show in Explorer** and **Remove** ([The
browser](browser.md#putting-things-into-the-song)). While it loads, the editor shows how many of its files are read;
then its regions drawn over a keyboard, each from its lowest key to its highest and from its softest velocity to its
loudest, with the sounds a key's release or the sustain pedal starts along the top, its size (for a large instrument,
what it keeps in memory and what it reads from the disk as it plays), and a line of what it left out (settings Phazite
doesn't read, regions it can't play, recordings not found, and notes the disk was too slow for or recordings that
couldn't be read as it played), which opens the whole list to read or copy. An instrument that can't be read says why,
with the file and line, and offers **Reload**. Transpose, Fine, the Voice, Filter and LFO parts play on it as on any
sound; Root, Reverse and the Amp envelope, which the instrument's regions set themselves, don't show in Instrument mode.

**Mix.** Every effect has a **Mix**, from 0 % (only the sound coming in) to 100 % (only the effect's), for Phazite's
effects, plug-ins and containers alike.

**A device's menu** (right-click its name) has, as they apply: **Reload** (for a plug-in that crashed or didn't load), **Open
Window**, **On**, **Automate**, **Replace** (point at it for what can take the device's place, and click one),
**Move Up** and **Move Down**, **Move to Chain**, **Group into Container** or **Ungroup Container**, **Save Device
Preset...** and **Remove**.

**Presets.** A device's **Presets** button lists its presets as the browser does: those that come with Phazite and
yours together, the folders first (Phazite's by kind of sound), then the presets by name; and it has **Save
Preset...**. For Phazite's own devices its first item, **Swap: Try Them in Place**, tries presets in the song as it
plays ([The browser](browser.md#swap)).

## Containers

A container groups devices of one channel into one device, with eight macro knobs (**Macro 1** to **Macro 8**) that
turn several of their knobs at once, and chains that play side by side.

- **Group into Container** (**Ctrl+G**, or a device's right-click menu) puts the selected devices into a container, in
  their order, with their settings and automation. **Ungroup Container** (**Ctrl+Shift+G**) puts them back, for a
  container of one chain.
- **Container** is the first item of the **+ Effect** and **+ Instrument** menus: an empty container. An instrument
  container takes the track's instrument into its first chain.
- **+ Chain** adds a chain, up to 16. A chain's menu has **Rename**, **Duplicate**, **Move Left**, **Move Right** and
  **Remove**. A chain's switch works as a track's: click to mute, right-click to solo.
- **The split** says what part of the sound each chain of an effects container plays: **Layers** (all of it, so a dry
  chain beside a compressor is parallel compression), **Frequency Bands** (a band each, from its crossover), **Mid and
  Side**, or **Left and Right**.
- **An instrument container** plays a different instrument in each chain. Each chain's **Keys** and **Velocity** bars,
  dragged by their ends, set which notes it plays: apart for a split keyboard, or soft and hard sounds.
- **Macros:** drag a macro's grip onto a knob of one of the container's devices, or right-click the knob, **Modulate**,
  then the macro. Each starts at 0, so nothing moves until you turn it.

In the Devices view a container shows its macros beside its chains, each chain a card with its devices one under
another. Click a device in a chain to show it; the line over it leads back to the container.

## Freezing and bouncing

- **Freeze Track** (in the track's right-click menu) plays the track from a file of its sound up to its fader, so that
  its instrument and effects take no CPU. A snowflake shows it, in its header, on its strip and in the inspector; click
  it, or run **Freeze Track** again, to play the track live again. To see which tracks are worth freezing, rest the pointer
  on **CPU** in the status bar. Changing what it froze (its clips or a frozen device) unfreezes it. Freezing is not an
  undo step.
- **Bounce in Place** (in the track's right-click menu) renders the track through its instrument and effects onto a
  new audio track under it, and mutes the original. The new track gets the fader's settings, and the sends move to it
  with their automation, so what they go to hears the sound once. A muted track goes on playing underneath, so the
  original is frozen too where it can be (unless a device of it listens to another track's sidechain), and costs no
  CPU. It is one undo step: Undo plays the original live again.
- **Consolidate** joins clips into one ([Audio clips](audio-clips.md#consolidating)).

## Not yet

- A routing view with cables: not planned. Routing is set on the strips.
- An output to several channels at once: not planned; sends do it.
- Moving or copying a device to another track: not planned yet. A preset, or a copy of the whole track, does it.
- A/B comparison of a device's settings: planned.
