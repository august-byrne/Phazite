---
title: Questions
description: What people ask before they switch to Phazite, from its price and license to the plug-ins it plays and what isn't there yet.
sidebar:
  order: 17
---

## Is Phazite free?

Yes, for any use. There's no subscription, no paid tier and no account. Phazite is open source, under the GNU Affero General Public License, version 3 or later (AGPL-3.0-or-later), and all of its code is on [GitHub](https://github.com/august-byrne/Phazite).

## Can I sell music I make with it?

Yes. The license covers Phazite itself, not the songs you make with it. Phazite Sounds, Phazite Grand Piano and the other packs it offers are in the public domain, yours to use in anything. The example songs are other people's music under Creative Commons licenses: if you build a song on one, credit its author as its notes say.

## What does pre-alpha mean?

Phazite works, but it's still being built: it changes from one build to the next, and projects, presets and settings saved now may not open in later builds. Export anything you want to keep as audio.

## What's not there yet?

The main things a musician might look for and not find yet:

- **MIDI output,** to play hardware synths or other programs from a track: planned.
- **Take lanes and comping,** to build one take from the best parts of several: planned.
- **Time-signature changes** you can add along the song: planned. A DAWproject that has them keeps them.
- **MP3 export:** planned before version 1.0. WAV and FLAC are there now.
- **Plug-ins with several outputs** play their main stereo output only.
- **CLAP plug-ins,** and Audio Units with the macOS version: planned.
- **A clip launcher** for live performance: after version 1. Phazite is built around the arrangement.
- **Releases for Linux and macOS:** a Linux beta comes with the first releases, macOS after version 1.

Each page of this guide ends with what is still missing in its area, and [the roadmap](https://github.com/august-byrne/Phazite/blob/main/docs/roadmap.md) has the plan.

## Will it run on my computer?

Phazite runs on Windows 11 on a 64-bit (x64) PC. It plays through any audio output Windows offers, and through an audio interface with an ASIO® driver for the lowest latency. It's light on CPU and memory, and plays big songs at a short buffer: Render Ahead, in the audio settings, works ahead on the tracks you aren't playing.

## Which plug-ins does it play?

VST®3 instruments and effects. Each plug-in runs on its own, so one that crashes or freezes says so in its slot, with a Reload button, while the song plays on. **Get More Plug-ins and Sound Packs...**, in the browser, lists free plug-ins and installs most of them for you. CLAP comes later, and Audio Units with the macOS version.

## Does it run on macOS or Linux?

Windows 11 x64 now. Linux builds and passes its tests, and a beta comes with the first releases. macOS comes after version 1.

## Do I need an account? Does Phazite go online?

No account. Phazite goes online only when you ask it to: to download a sound pack (Phazite Sounds, Phazite Grand Piano, or one from **Get More Sound Packs...**), to install or update a plug-in from **Get More Plug-ins and Sound Packs...**, to check for a newer version, or to talk to a provider's model in the [AI Assistant](ai-assistant.md). [Privacy](privacy.md) has the details.

## Where are my projects?

In `Documents\Phazite\Projects`, unless you save them elsewhere. Your presets are in `Documents\Phazite\Presets`, and the sound packs in `Documents\Phazite\Packs`.

## I'm coming from FL Studio. What's different?

Phazite keeps the playlist, the piano roll and the mixer, and makes each track one row in the playlist, one chain of instruments and effects and one mixer channel, so there's no channel rack to keep in step. Choose FL Studio's shortcuts in the Welcome window, or later under **Keymap**, in the menu of the gear at the bottom left.

## I'm coming from Ableton Live. What's different?

Phazite is built around the arrangement: the playlist is the song, and there's no session view for launching clips yet. Instruments and effects sit in a chain under the track, as in Live, and racks are containers here, with parallel chains, key splits and macros. Choose Live's shortcuts in the Welcome window, or later under **Keymap**.

## Can I open songs from other DAWs?

Yes, through DAWproject, the open format that Bitwig Studio, Studio One and Cubase share. **File > Import DAWproject...** opens one as a new project, with its tracks, clips, notes, audio and tempo; its plug-ins, sends and automation don't come across yet, and a notice lists what was left out. Phazite saves DAWprojects too, with your VST3 plug-ins and their settings, and its own devices bounced to audio beside their notes, so the song sounds the same in the other DAW. MIDI files and audio files drag straight into the playlist.

## How can I help?

Try it, and [open an issue](https://github.com/august-byrne/Phazite/issues) for what tripped you up or an idea. [CONTRIBUTING.md](../../CONTRIBUTING.md) covers working on the code. Sounds for Phazite Sounds go to [its own repository](https://github.com/august-byrne/phazite-sounds), in the public domain only.

VST is a registered trademark of Steinberg Media Technologies GmbH. ASIO is a registered trademark of Steinberg Media Technologies GmbH. FL Studio, Ableton Live, Bitwig Studio, Studio One and Cubase are trademarks of their owners, named only to say what Phazite works with.
