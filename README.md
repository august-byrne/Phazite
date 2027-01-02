# <img src="resources/logo/phazite.svg" alt="" width="32" height="32"> Phazite

[![CI](https://github.com/august-byrne/Phazite/actions/workflows/ci.yml/badge.svg)](https://github.com/august-byrne/Phazite/actions/workflows/ci.yml)
[![License: AGPL-3.0-or-later](https://img.shields.io/badge/license-AGPL--3.0--or--later-blue)](LICENSE)
[![Status: pre-alpha](https://img.shields.io/badge/status-pre--alpha-orange)](#status)

Phazite is a free, open-source digital audio workstation (DAW) for making beats and finishing songs. It is written in C++20 on [JUCE](https://github.com/juce-framework/JUCE), with its own playback engine, Windows first.

**[Website](https://august-byrne.github.io/phazite-site/)** · [User guide](https://august-byrne.github.io/phazite-site/guide/getting-started/) · [Download](https://august-byrne.github.io/phazite-site/download/)

![Phazite with the House Groove example song: the browser on the left with Phazite's instruments, the whole song in the playlist with its sections, chord lane, a filter's automation and the playhead in the second drop, and the devices of the Organ track under it](docs/images/phazite.png)

- **Clean and quick:** an uncluttered window in a dark, light or high-contrast theme, one clear way to do each thing, and the shortcuts of Phazite, FL Studio or Ableton Live.
- **Help for newcomers:** a Genre Guide that shows how the songs of 33 genres usually go, song outlines, a chord lane with chord progressions, example songs and lessons in the app, with chord suggestions planned after version 1 ([the design](docs/design.md)).
- **Lean and fast:** low CPU and memory use, in the audio engine and the UI.
- **Plug-ins:** VST®3 now; CLAP, and Audio Units on macOS, later.
- **Open source:** [AGPL-3.0-or-later](LICENSE).

## Status

**Pre-alpha.** There are no downloads yet, so you [build it yourself](#try-it). Projects saved now may not open in later builds.

Everything listed here is built and passes its automated tests, and whole songs have been made with it. The "Tried by
hand" list after it says what no person has tried yet, and [the hand checks](docs/hand-checks.md) are what is still
asked of one, as steps you can follow.

What is built, on Windows:

- **Arrange:** a playlist of tracks, folders and clips, song sections and outlines, a chord lane with 118 progressions, a Genre Guide to look up how a genre's songs are built, a tempo lane whose tempo holds, jumps or ramps, time signatures along the song, automation lanes, and Cut, Copy, Paste and Undo throughout.
- **Write:** a piano roll with a drum mode, keys and scales, chord stamps and transforms, and a lane under the notes for their velocities or a controller, the pitch bend or program changes, drawn as steps and ramps; audio clips that follow the tempo, through its changes too, change pitch or play backwards, and whose notes and chords Phazite writes down when you ask.
- **Sound:** Phazite's own instruments (Synth, FM, Sampler, Drum Sampler) and effects (EQ, Filter, Compressor, Multiband, Limiter, Saturator (an exciter too, with its band), Amp (a capture of a real amp and a cabinet, both files you load), Age (a record or a tape), Delay, Reverb, Motion (a chorus, a flanger and a phaser), Time (half speed, stutter and tape stop), Vocoder, Stereo, Tuner), the Sampler playing twenty real instruments that come with it (a guitar, a piano, a harpsichord, an organ, strings, brass, winds, mallets and more) and SFZ instruments (Phazite Grand Piano and seven more free packs download from inside Phazite, as do 29 free plug-ins), and your VST3 plug-ins, each plug-in in a process of its own: one that crashes or hangs says so in its slot, with Reload, and Phazite plays on. The Sound Generator makes drum sounds from words ("punchy dark kick"), which you can hear in your beat before you keep one.
- **Mix:** a mixer with buses, sends, sidechains, containers of parallel chains (layers, frequency bands, mid and side, and instrument layers and key splits), modulators and macros, MIDI learn (a knob or fader of a MIDI controller linked to any control, the link kept in the project), freeze and bounce in place, a loudness meter, Check Mix, which lists the likely problems of a mix at their bars (clipping, loudness, what goes in mono, lows that cancel), and Render Ahead, which plays the tracks no one is playing a little ahead so that a busy song holds a short buffer.
- **Record:** MIDI from a keyboard or the computer keyboard, with the sustain pedal, the pitch bend, the other controllers and each note's MIDI channel, which a plug-in with several parts plays apart, audio from an interface (ASIO®), its level shown before you record, with count-in, pre-roll and punch-in, Record Again, a key that starts a take over, and Capture, which turns what you just played into a clip.
- **Finish:** export the song, or its stems, to WAV, FLAC or MP3, the song normalized to a loudness if you like.
- **Share:** the song as a DAWproject, the open format that Bitwig Studio, Studio One and Cubase read, with your VST3 plug-ins and their settings, and Phazite's own devices bounced beside their notes. File > Import DAWproject opens one as a new project, so far without its plug-ins and sends.
- **Keep versions:** save a version of the song with a name, see what changed since, track by track, go back to any version, branch to try an idea and merge it back, and hear an earlier version in place of the song, at the same beat and loudness; work not yet in a version is kept by automatic saves, listed in the same history, and its Undo History goes back or forth to any change since the project opened.
- **Organize:** the Project view, with the song's notes, its audio files (a missing one to locate, unused ones to clean up) its plug-ins (a crashed one to reload) and its MIDI links; Auto Save keeps it all saved.
- **AI, if you want it:** the AI Assistant in the left panel changes the song as you ask, with a model on your computer (Ollama, LM Studio) or from Claude, OpenAI or Google Gemini with your own API key; and AI Control lets an AI app you already use do the same (any MCP client). Both are off until you set them up, and every change goes on a branch of its own, which you keep or throw away.

The song plays, records, exports and freezes through Phazite's own engine, built on JUCE, and plug-ins run in Phazite's own helper processes.

There is also [an installer for Windows](docs/building.md#the-installer) and [an archive that installs Phazite on Linux](docs/building.md#the-linux-archive) (until the first release you build them yourself), an update check you can turn on, and every license shown in the app.

Tried by hand:

- **Tried by the owner:** making whole songs, automation, modulators and macros, containers and presets, the audio clip editor, the chord lane, the mixer's sends and sidechains, freeze, bounce and stems, the devices' sound against reference plug-ins, time-stretching, the presets by ear, plug-in windows, reopening with plug-ins off after a crash, a MIDI keyboard, and the installer.
- **Passed its tests only:** the device editors as laid out anew in December 2026, recording through an audio interface, a screen reader (Narrator) reading the window, a DAWproject opened in Bitwig Studio or Studio One, a wide set of third-party VST3 plug-ins, the update from a published release, and a first session by someone new to Phazite.

What is not there yet, among the things you may expect: MIDI output, a MIDI channel of a track's own, plug-ins with more than one stereo output, and take lanes and comping. A stretched or warped clip is silent until its render finishes.

A whole-project audit found about 300 problems. The bugs that could lose work or sound are fixed, and the tests that would have caught them are built (a fuzzer of every file Phazite reads, random songs, checks of every command's undo, of playback at several rates and block sizes, of every device and of the whole window); the rest are the plan. Next come the hand checks above, the decisions built (source control cut down to what producers use, automation along a control's travel), and the features a beat maker meets first, then a beta; a signed installer, the full user guide and projects that open in every later version come with 1.0. The [roadmap](docs/roadmap.md) has the plan stage by stage, and the [changelog](docs/changelog.md) what was built so far.

| Platform | Status |
|---|---|
| Windows 11 x64 | Builds and runs: Phazite is developed here. |
| Linux x64, as new as Ubuntu 24.04, and WSL2 | Builds, passes its tests, installs and starts in CI, on a virtual screen, and every release will have it; nobody has used it on a Linux desktop yet. |
| macOS | After version 1, with Audio Units. |

## Try it

You need Windows 11 x64 with about 15 GB free. Open PowerShell (not as administrator) and run:

```powershell
winget install --id Git.Git --exact --source winget --scope machine   # skip if "git --version" prints a version
# Close PowerShell and open a new window, then:
git clone https://github.com/august-byrne/Phazite.git C:\src\Phazite
cd C:\src\Phazite
tools\setup-windows.cmd   # installs the build tools: click Yes when Windows asks; if it says to restart, restart Windows and run it again
```

Then, in a new PowerShell window:

```powershell
cd C:\src\Phazite
git submodule update --init --recursive --depth 1
cmake --preset windows-profile
cmake --build --preset windows-profile
build\windows-profile\Phazite_artefacts\RelWithDebInfo\Phazite.exe
```

The setup takes a few minutes to an hour, and the build a few minutes. [Building Phazite](docs/building.md) explains each step, has the instructions for Linux and WSL2, and a table of fixes for when something goes wrong.

## First steps

- The **Welcome** window that opens at the first start sets you up: your old DAW's shortcuts, your audio output with a test sound, the free sound packs to download ([Phazite Sounds](https://github.com/august-byrne/phazite-sounds), 85 public-domain drums, loops and effects, and Phazite Grand Piano, a public-domain concert grand for the Sampler, which the Grand Piano preset also offers as you pick it; and behind **More sound packs...** a pack for each of many styles of music, and basses, drum kits and guitars) and a song or a lesson to start from. **Help > Welcome** brings it back.
- **Help > Example Songs** opens a finished song to play and take apart; **Help > Lessons** walks you through making a beat, recording, arranging, effects and chords.
- **Space** plays and stops. **M** (Ctrl+T with FL Studio's shortcuts) turns the computer keyboard into a piano (A S D F G H J K L ; for the white keys, W E T Y U O P for the black ones), and a MIDI keyboard plays as soon as it is plugged in.
- **Ctrl+K** finds any command by name, and the bar along the bottom says what the control under the pointer does.
- **Scan for Plug-ins**, in the menu of the gear at the bottom left, finds your VST3 plug-ins. If you hear nothing, choose your output in **Audio Settings**, in the same menu.
- **Ctrl+S** saves: the first time, Phazite asks for a name and suggests `Documents\Phazite\Projects`, and from then on Auto Save keeps the project saved. **File > Export Song** renders it to a file.
- **Versions**, the clock icon down the left, saves a version of the song with a name (**Ctrl+Alt+S**, or Ctrl+N with FL Studio's shortcuts), shows what changed since, track by track, and takes you back to any version.

## Get involved

Phazite is built in the open, and every kind of help counts:

- **Try it and say what tripped you up:** [open an issue](https://github.com/august-byrne/Phazite/issues) for a bug or an idea.
- **Help write it:** [CONTRIBUTING.md](CONTRIBUTING.md) covers setting up, how the code is laid out, its rules for the audio thread, the tests and the checks a change goes through.
- **See where it's going:** [the project board](https://github.com/users/august-byrne/projects/1) (the open steps, by month), [the roadmap](docs/roadmap.md) (the plan, step by step), [the design](docs/design.md) (what Phazite should be, and why) and [the known bugs](docs/known-bugs.md).

## License

Phazite is licensed under the [GNU Affero General Public License, version 3 or later](LICENSE). It builds on JUCE, Rubber Band Library and other open-source code: [docs/third-party.md](docs/third-party.md) lists each with its license, and **Help > About Phazite** shows them all in the app.

VST is a registered trademark of Steinberg Media Technologies GmbH. ASIO is a registered trademark of Steinberg Media Technologies GmbH.
