---
title: Exporting
description: Exporting the song or its stems, and moving songs between DAWs as DAWproject files.
sidebar:
  order: 11
---

## Export Song

**File > Export Song** (**Ctrl+Shift+R**) opens the Export window.

| Setting | Choices |
|---|---|
| **Export** | **The song** or **Stems: a file for each channel** |
| **Format** | **WAV**, **FLAC (lossless, smaller)** or **MP3 (small, for sharing)** |
| **Sample rate** | 44.1, 48, 88.2 or 96 kHz, for an MP3 44.1 or 48 kHz |
| **Bit depth** | WAV and FLAC: **16-bit, dithered**, **24-bit** or **32-bit float** (WAV only) |
| **Bit rate** | MP3: **320 kbps (best sound)**, **256 kbps**, **192 kbps** or **128 kbps (smallest)** |
| **Loudness** | **Normalize** brings the song to a **Target** and keeps its true peak under a **Ceiling** |

Phazite remembers your choices for the next export.

The export runs from the song's start to the end of its last bar. Echoes and reverb tails then ring out for up to 10 seconds. Muted tracks stay silent.

The file goes into the project's `Renders` folder. If the project isn't saved yet, it goes into `Documents\Phazite\Exports`. **Change...** chooses another place. Phazite asks before it replaces a file.

### MP3

An MP3 is small and plays almost everywhere, so it's good for sending a song to someone. A song of 3:30 takes about 8 MB at 320 kbps and 3 MB at 128 kbps. As a 24-bit WAV it takes 56 MB.

To get that small, an MP3 leaves out what you'd hardly hear. Export a WAV or FLAC for a distributor, for mastering or to keep.

If you drop an exported MP3 into a song, it starts right on the beat. Phazite skips the short silence that every MP3 starts with.

Phazite makes MP3s with [LAME](https://lame.sourceforge.io).

### Normalize

**Normalize** turns the whole song up or down until it reaches the target. The target can be -30 to -5 LUFS and the ceiling -6 to 0 dBTP.

It never limits the peaks. A song with high peaks can end up quieter than the target. The window tells you by how much. A limiter on the master makes the song louder.

An MP3's peaks come out a little higher than the song's. If that takes it over the ceiling, Phazite turns the MP3 down until it fits.

## Stems

You get a file for each channel that reaches the master. That's every track outside a bus, every bus with its tracks and every track that others send to. Together they sound like the mix without the master's effects.

- Each stem goes through its channel's effects, fader and pan.
- What a track sends is in the stem of the track it goes to.
- A track that plays into another track is in that track's stem.
- A muted channel has no stem. Neither has one that a solo silences or a track without an output.
- All stems start at the song's start.
- **Normalize** doesn't apply to stems.

The stems go into a folder named after the project in `Renders`. Their names are numbered in the mixer's order. If you export them again, Phazite asks before it replaces the folder. The old one goes to the recycle bin.

## DAWproject

DAWproject is an open format for moving songs between DAWs.

### Export

**File > Export as DAWproject...** writes the song into the `Renders` folder. The file holds:

- Tracks, folders, sends and outputs
- Volume, pan, mute and solo
- MIDI notes and audio clips with their fades
- Tempo and time signatures with their changes
- Sections as markers
- VST®3 plug-ins with their settings
- Automation of volume, pan, sends and plug-ins

Some things only play in Phazite:

- Its own devices and containers
- Modulation
- Frozen tracks
- Audio clips that follow the tempo or have takes
- Audio clips with a changed gain, pitch or direction

A track with any of these is bounced to an audio track beside it. The original stays in the file with its notes and clips but is muted. Phazite's own devices on a bus or the master are left out.

The file's comment lists everything that was left out.

### Import

**File > Import DAWproject...** opens a file as a new project. You get its tracks, notes, audio, volume, pan, tempo and time signatures. The rest isn't imported [yet](#not-yet). A notice lists what was left out.

A track that holds both notes and audio becomes two tracks.

If the file was exported from a version of the open project, it comes back as a branch from that version ([Versions](versions.md)).

## Not yet

- Exporting a range or some of the sections
- Plug-ins, sends, automation, folders and outputs from DAWproject files
- Warp markers in DAWproject files
- An archive of a project with all its files

VST is a registered trademark of Steinberg Media Technologies GmbH.
