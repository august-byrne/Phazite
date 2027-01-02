---
title: Questions
description: Answers about Phazite's price and license, the computers and plug-ins it works with, and moving from another DAW.
sidebar:
  order: 17
---

## Is Phazite free?

Yes. It's also open source. The code is on [GitHub](https://github.com/august-byrne/Phazite) under the GNU Affero General Public License, version 3 or later (AGPL-3.0-or-later).

## Can I sell music I make with it?

Yes. Your songs are yours. The sound packs Phazite offers are free to use in anything you release. Exodus, one of the example songs, is by XCALIBUR. Credit XCALIBUR if you release something built on it. The project's notes have the details.

## What does pre-alpha mean?

Phazite works but still changes from build to build. Projects, presets and settings you save now may not open in later builds. Export anything you want to keep as audio.

## What's not there yet?

Planned before version 1.0:

- MIDI output to hardware synths and other programs
- Take lanes and comping
- Separate outputs for plug-ins that have several

Planned after version 1.0:

- A clip launcher for live performance
- CLAP plug-ins

Pages of this guide list what's still missing under **Not yet**. [The roadmap](https://github.com/august-byrne/Phazite/blob/main/docs/roadmap.md) has the full plan.

## Will it run on my computer?

Phazite runs on a 64-bit (x64) PC with Windows 11 or Linux.

On Windows it plays through any audio output Windows offers. An audio interface with an ASIO® driver gives the lowest latency.

Your Linux has to be as new as Ubuntu 24.04 or Debian 13. Phazite plays through ALSA or JACK there.

## Which plug-ins does it play?

VST®3 instruments and effects. **Get More Plug-ins and Sound Packs...** in the browser lists free ones and installs many of them for you. On Linux, Phazite plays the ones made for Linux.

## Does it run on macOS or Linux?

It runs on Linux. It's new there and hardly anyone has tried it yet, so [tell us](https://github.com/august-byrne/Phazite/issues) what doesn't work. A macOS version with Audio Units comes after version 1.0.

## Do I need an account? Does Phazite go online?

You don't need an account. Phazite goes online when you ask it to, to look for your listeners' notes on a song you've shared by a link, and, only if you agreed to it, to send usage numbers once a day. It sends a crash report only when you click **Send**. [Privacy](privacy.md) lists each case.

## Where are my projects?

They're in `Documents\Phazite\Projects` unless you save them elsewhere. Presets are in `Documents\Phazite\Presets` and sound packs in `Documents\Phazite\Packs`.

## I'm coming from another DAW. What's different?

Each track is one row in the playlist, one chain of devices and one mixer channel. They always stay together. The song is laid out on a single timeline.

Phazite's shortcuts follow what most music software shares. It also has a set for FL Studio and one for Ableton Live. You choose one in the Welcome window or later under **Keymap** in the menu of the gear at the bottom left. **Help > Keyboard Shortcuts** changes any key.

If you know Ableton Live's racks, containers do the same job here.

## Can I open songs from other DAWs?

Yes, as DAWproject files. Bitwig Studio, Studio One and Cubase can save them. **File > Import DAWproject...** opens one as a new project with its tracks, clips, notes, audio and tempo. Plug-ins, sends, automation, folders and outputs aren't imported yet. A notice lists what was left out.

Phazite saves DAWproject files too. Your VST3 plug-ins keep their settings. Phazite's own devices are bounced to audio so the song sounds the same.

You can drag MIDI and audio files straight into the playlist, voice memos from an iPhone too.

## How can I help?

[Open an issue](https://github.com/august-byrne/Phazite/issues) when something trips you up or you have an idea. [CONTRIBUTING.md](../../CONTRIBUTING.md) covers working on the code. [Phazite Sounds](https://github.com/august-byrne/phazite-sounds) takes new sounds.

VST is a registered trademark of Steinberg Media Technologies GmbH. ASIO is a registered trademark of Steinberg Media Technologies GmbH. FL Studio, Ableton Live, Bitwig Studio, Studio One and Cubase are trademarks of their owners, named only to say what Phazite works with.
