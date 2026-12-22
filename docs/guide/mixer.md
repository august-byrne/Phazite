---
title: The mixer and devices
description: Channels, faders and meters, sends and returns, folders as buses, the sidechain, the Devices view, containers, freezing and bouncing.
sidebar:
  order: 6
---

The mixer shows every channel of the song side by side: a strip for each track, folder and return, and the master on
the right. Press **F9** to show it in place of the playlist, and again to go back. The selected track's instrument and
effects show in the lower panel's **Devices** tab (**F6**).

## A strip, top to bottom

A strip reads in the order the sound goes:

1. **The name,** under the track's colour across the strip's top, and under it what feeds the channel: the tracks that
   send to a return or play into a track, or the input an armed track records. Beside the name are the track's switch
   for mute and solo and, while it records, its arm switch. A folder has its **Bus** switch here, lit while it is a bus.
2. **The instrument** (tracks only), in a slot of its own above the effects. A track with notes and no instrument says
   **Choose instrument**, tinted, so you can see why it makes no sound.
3. **The effects,** each one line: its name and its on/off switch. **+ Effect** adds one. Drag an effect's name up or
   down to move it in the chain.
4. **The sends:** a knob for every return the track or bus can send to, under the return's name, in one row across the mixer. **+ Send** makes a new return with a send to it.
5. **Out:** where the sound goes, "Out: Master", the bus the channel is in, or the track it plays into.
6. **Pan, the fader and the meter.**
7. **A CPU bar** along the bottom: how much of each block's time the strip's devices take, while the song plays.

| Gesture | Does |
|---|---|
| Click a strip | Selects its channel |
| Click a device's name | Shows the device in the Devices view |
| **Ctrl**+click or **Shift**+click a device's name | Selects devices together, to group them |
| Right-click a device's name | Opens its menu |
| Drag an effect's name up or down | Moves it in the chain |
| Drop a device or a preset from the browser | Adds it to the channel |

The selected channel's name is washed in its track's colour. Selecting a channel outlines the channels it feeds and those that feed it, through sends, buses and sidechains.

## Faders, pan and meters

- The fader shows and takes decibels, with a scale beside it. 0 dB is about three quarters of the way up, and the top
  is +6 dB.
- The meter beside the fader reads on the same scale: a sound at -12 dB lights it up to the scale's -12, wherever the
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

A playing track's key is lit green; a soloed track's is lit yellow and ringed; a track that other tracks' solos silence
shows its key out and its symbol faint. A solo never changes
the mute switches, soloing a folder solos its tracks, and returns stay audible while a track that sends to them is
soloed. A track that plays into another goes with it as a bus's track goes with its bus, and muting the one it plays
into silences both. Soloing a track keeps the tracks it plays into heard, but only as they carry its sound: solo Lead,
which plays into Fed, and you hear Lead alone through Fed's effects and fader, with Fed's own instrument and clips
silent (they play on underneath, so they are there again at once when the solo ends). The same goes for a track a
return plays into. Soloing a track hears everything that comes into it: solo Fed and you hear Fed with Lead, and a
return that plays into Fed with what sends to it. Neither mute nor solo is an undo step. **Mute Track** and **Solo Track** are in the track's right-click menu
too.

Mute silences a track's output only: its sends before the fader go on, those after it are silent, and its instrument
and effects play on underneath, as in other DAWs, so a note it holds, a reverb's tail and a delay's echoes are heard at
once when you unmute it. A track silenced by another's solo sends nothing, but to a soloed return. A muted track still
uses its CPU: **Freeze Track** frees it.

## Sends and returns

A return holds effects that several tracks share, such as a reverb.

- **+ Send** on a strip offers **With an Effect...** and **Empty**: it makes the return and the track's send to it in
  one step. The **+** at the end of the returns adds an empty return, and **Add > Add Return Track** does too.
- Turn a send's knob to send to that return. Once a send is made, its **Pre** / **Post** switch says whether it takes
  the sound before or after the fader. Like any knob, a send can be automated (a reverb throw on one word) and
  modulated ([Automation and modulation](automation.md)).
- A send gives the return a copy: the track still plays through its own output. To run several tracks' whole sound
  through one effect, put them in a bus instead.
- A bus sends to returns as a track does, and **+ Send** on a bus makes a return for it.
- A return has an **Out** too: the master, a bus, or a track.

## Folders and buses

- A folder is a bus: it mixes its tracks through its own effects, fader and meter.
- Its **Bus** switch can make it a plain folder, which has no sound of its own and whose fader only scales its tracks'
  volumes. A plain folder becomes a bus again when it gets an effect. Either way its volume keeps its automation and
  modulation; a plain folder has no pan, so its pan's go.
- **Out** on a track's strip offers **Master**, the buses, then under **Tracks** every track, and **New Bus from the
  Selected Tracks**, which puts the selected tracks into a new bus that they play into. Choosing a bus moves the track
  into that folder.

## Playing into another track

Choose a track under **Tracks** in a channel's **Out** menu, and the channel's sound plays into that track, from where
the channel is in the playlist: a guitar into a track with an amp, several voices into one with a shared compressor.
The track adds what comes in to its own sound before its effects, so its effects, fader and sends take both, and its
strip says what plays into it ("Track, from Lead, Pad").

- A track whose sound already goes into the channel is greyed out, with why: sound can't come back to where it
  began. A change that would make it come back (a track moved into a bus) takes that Out away.
- Deleting the track sends what played into it back where it is. Duplicating a track keeps its Out.
- A track others play into can't be frozen or bounced in place: what comes into it would be frozen too. Send them
  elsewhere first.

## Sidechain

A device with a sidechain input (Phazite's Compressor, Multiband and Vocoder, or a plug-in that has one) can listen to
another track instead of the sound passing through it. You choose what it listens to inside the device: under
**Sidechain** in the editor of one of Phazite's devices (in the Compressor's header while it ducks, and in its **More**
while it compresses, in the Multiband's **More**, and in the Vocoder's header, after its carrier's buttons, where
picking a track makes **Track** its carrier), or at the right end of a plug-in window's header.

- Its menu lists **None** and the other tracks, returns and buses, each with its colour. One whose sound comes from the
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

The master strip has its effects, fader and meter, and a loudness meter: momentary, short-term and integrated loudness
in LUFS, and the true peak. **Reset** starts the integrated loudness and the true peak again.

## The Devices view

The lower panel's **Devices** tab (**F6**) shows the selected track's devices, or those of the track whose clip the clip
editor shows: the lower panel shows one track in both its tabs. The panel's tab row names the track at its right end,
with its colour; the track is lit in the playlist and the mixer too, also while you have one of its devices or clips selected
instead.

- **A column down the left** holds the track's whole chain. First its instrument, or **+ Instrument** (**Choose
  instrument** while the track's notes make no sound); a folder, a return and the master have none. Then the effects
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

**SFZ instruments.** The Sampler's **Instrument** mode plays an SFZ file: an instrument of many recordings, mapped to
keys and velocities. Drag one from the browser onto a track, onto the Sampler's slot, or into its editor, or choose one
with **Choose an SFZ File...** in its Main view; then the button over the instrument names it, and its menu has **Choose
an SFZ File...**, **Reload**, **Show in Explorer** and **Remove** ([The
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
  its instrument and effects take no CPU. A snowflake in its header shows it; click it, or run **Freeze Track** again,
  to play the track live again. Changing what it froze (its clips or a frozen device) unfreezes it. Freezing is not an
  undo step.
- **Bounce in Place** (in the track's right-click menu) renders the track through its instrument and effects onto a
  new audio track under it, and mutes the original. The new track gets the fader's settings, and the sends move to it
  with their automation, so the returns hear the sound once. A muted track goes on playing underneath, so the original is
  frozen too where it can be (unless a device of it listens to another track's sidechain), and costs no CPU. It is one
  undo step: Undo plays the original live again.
- **Consolidate** joins clips into one ([Audio clips](audio-clips.md#consolidating)).

## Not yet

- A routing view with cables: not planned. Routing is set on the strips.
- An output to several channels at once: not planned; sends do it.
- Moving or copying a device to another track: not planned yet. A preset, or a copy of the whole track, does it.
- A/B comparison of a device's settings: planned.
