---
title: Troubleshooting
description: Help with missing sound, delay, dropouts, plug-ins, recordings and saving.
sidebar:
  order: 16
---

**Audio Settings** and **Scan for Plug-ins** are in the menu of the gear at the bottom left.

## No sound

Choose your output in **Audio Settings** and play the test sound there.

If you hear the song but not your keyboard, select a track with an instrument. The status bar shows which track your keyboard plays.

On Linux, the first output in the list plays through your desktop's sound. If it stays silent, install the package `pipewire-alsa`.

## Notes come out late

- Bluetooth headphones and speakers add about 150 to 250 ms. Plug in wired ones to play in time.
- Choose your audio interface's ASIO® driver in **Audio Settings**.
- Turn on **Low latency** in the status bar while you play. Turn it off again to mix.

## Clicks and dropouts

- Choose a larger buffer in **Audio Settings**. Notes you play then come out a little later.
- Keep **Render Ahead** on in **Audio Settings**. It plays the tracks you aren't playing slightly early. The first turn of a knob on one of them can be heard up to an eighth of a second late. Turn it off on stage.
- Freeze the tracks that work the CPU hardest ([Freezing](mixer.md#freezing-and-bouncing)). Point at **CPU** in the status bar to see which they are.

## A plug-in is missing

Choose **Scan for Plug-ins** after you install one. Phazite plays VST®3 plug-ins. One that only comes as VST2 doesn't show up.

## A plug-in crashed

The song plays on without it. Its slot in the mixer says **Crashed**. Click the slot to reload the plug-in as it was.

A slot that says **Didn't Load** works the same way. Point at it to see why. The Project view lists every plug-in that needs reloading.

## An export doesn't finish

**Waiting for** a plug-in on the progress bar means the plug-in is taking its time. Give it a moment or click **Cancel**. Freezing and bouncing wait the same way.

If a plug-in crashes during an export, nothing is written. Reload the plug-in and export again.

If Phazite says that playback is busy, the audio device has stopped answering. Try again once the song plays.

## A recording stopped by itself

Phazite stops recording when the drive is full or the audio device restarts. Everything up to then is kept. A change of the buffer size or the sample rate restarts the device.

## Part of a recording is silent

The drive was too slow for more than 8 seconds. A message names the track and the place. Record that part again with [Punch In](recording.md#punching-in). A fast internal drive avoids this.

## "Phazite didn't close properly"

Phazite asks what to do with the project that was open:

- **Open** opens it.
- **Open with Plug-ins Off** opens it with its plug-ins silent. Choose this if one of them may be the cause. They come back with their settings the next time you open the project.
- **Start a New Project** leaves it alone.

Phazite may also have kept changes you hadn't saved. **Restore Changes** brings them back.

A recording that was cut off comes back by itself, and a message names its tracks. If a message says that a recording may be missing, close the program that uses its files and open the project again (save a new song first). If Phazite stops three times in a row right after it put a recording back, it leaves the recording out. The message then names the folder its sound is in, and you can drag the file into the playlist.

## "Send a crash report?"

Phazite asks this when it opens after a crash. The report says where in the code Phazite stopped, and nothing about your song. Read it first if you like, then click **Send** or **Don't Send**. Each one that arrives helps to find the cause. If Phazite's server can't be reached, the report goes by itself the next time Phazite opens. [Privacy](privacy.md) says what is in it and where it goes. The question comes once Phazite's server is online.

## A project can't be opened or saved

If a project's file can't be read, Phazite offers its newest backup or its last version.

If the project can't be saved, Phazite says why. The drive may be full or unplugged. **File > Save Project As** saves it somewhere else.

## Report a bug

[Open an issue on GitHub](https://github.com/august-byrne/Phazite/issues). Say what you did, what you expected and what happened instead. **Copy Version** in **Help > About Phazite** copies your version of Phazite and your system for the report.

If Phazite crashed, add the crash report too. It's near the end of `%APPDATA%\Phazite\Phazite.log`, after "Phazite crashed the last time it ran." On Linux the file is `~/.config/Phazite/Phazite.log`.

VST is a registered trademark of Steinberg Media Technologies GmbH. ASIO is a registered trademark of Steinberg Media Technologies GmbH.
