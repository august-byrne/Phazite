# Getting started and song outlines

*Design section 13.*

What a new user meets: a welcome window that sets Phazite up, an empty project, a guide in the hint bar, example
songs and lessons. Song outlines lay out a song's sections, and the Genre Guide says how the songs of a genre are usually
built, so that anyone can look up how they go. Nothing here needs an account or a sign-in.

## Status

| Feature | State | Note |
| --- | --- | --- |
| Welcome window: keymap, sound, Phazite Sounds, usage numbers, where to start | Built | The usage numbers' page shows once Phazite has its server's address |
| New Project window: tempo, time signature, key, outline | Built | |
| A new project starts empty and untitled | Built | |
| The guide: next steps in the hint bar | Built | |
| Example songs: Exodus, Lo-fi Beat, House Groove | Built | |
| Lessons | Built | [commands-keys-help.md](commands-keys-help.md) |
| Song outlines: 33 genres | Built | |
| The Genre Guide: how a genre's songs are usually built, and the chord progressions common in them | Built | |
| DJ-friendly variants of the outlines | Planned | No roadmap step |
| Outlines saved from a song's own sections | Planned | No roadmap step |
| Outlines that put chords or parts under their sections | Declined | They are for ideas; the user makes the song |

## First launch

The first time Phazite starts, the welcome window opens once, over the project. Every page is optional; **Back** and
**Next** move between pages, and **Not Now** (**Done** on the last page) closes it. **Help > Welcome** opens it
again.

| Page | What it asks or offers |
| --- | --- |
| Coming from another music app? | **FL Studio** (FL Studio's keymap and its playlist's mouse), **Ableton Live** (Live's keymap), **Logic Pro or another app**, or **None: I'm new to making music** (both Phazite's keymap). A choice takes effect at once |
| Hear Phazite | The audio output, with the sample rate and buffer size behind a button, and **Play a Test Sound**, a beep for a second through the output chosen. It warns while the output is Bluetooth |
| Phazite Sounds | The free sounds ([browser.md](browser.md)): a button that downloads them and shows its progress, or **Install from a File...** |
| Help make Phazite better | Whether Phazite may send usage numbers ([privacy-licences.md](privacy-licences.md#usage-numbers)): what they hold, and two buttons of the same size and look, neither chosen beforehand. The answer stays to be seen and changed; **Next** goes on, answered or not. Only where there is a server to send them to |
| Where to start | The example songs, each with what it shows, and the lessons; each is a button that opens it and closes the window |

On Windows the sound page explains that with an audio interface, choosing ASIO® as the device type and then its
driver gives less delay, and that some such drivers play one app at a time. **Help > Phazite Sounds** opens the
window at its third page. The keymap can be changed later in the gear's **Keymap** menu
([commands-keys-help.md](commands-keys-help.md)).

Starting Phazite opens the project that was open last, or the file it was started with.

## A new project

**File > New** (Ctrl+N in Phazite's and Ableton Live's keymaps) opens a window with:

- the tempo;
- the time signature;
- the key: none, or a root with a scale;
- an optional song outline.

**Create** makes the project. It starts with no tracks; the key goes on the tracks added later. It is untitled until
its first save asks what to call it and where it goes ([projects-saving-export.md](projects-saving-export.md)). What
a new project starts with (its tempo, time signature, key and outline) is part of its first save: it is neither an
undo step nor an unsaved change.

## The guide

While the pointer rests on nothing with a tip of its own, the hint bar suggests the next step, with the keys of the
keymap in use:

1. Put an instrument or a sound into the song (from the browser or the plug-in picker), or open an example song.
2. Play notes on the computer keyboard.
3. Play the song.
4. Record, or capture, what is played.
5. Export the song.

A step goes once it is done, in any way (a key, a button, a menu or the command search), and stays done in later
sessions. Recording counts as playing notes. **Help > Getting Started Tips** turns the guide off and on. While a
lesson runs, the guide waits.

## Example songs

**Help > Example Songs**, and the welcome window's last page, open one as a new untitled project, so its first save
asks where it goes and nothing can overwrite the example. As it opens, its lead track is selected, so the computer
keyboard plays it.

| Song | What it shows |
| --- | --- |
| Exodus | Dark synthwave at 114 BPM, by XCALIBUR (CC BY 4.0), played on Phazite's presets: its tempo speeding up and slowing down in the tempo lane, an arpeggio in layers over a bass and a sub, two buses that pump under the kick through sidechains, each drum on a track of its own, plate reverbs, and the master's filters sweeping in automation lanes |
| Lo-fi Beat | 78 BPM: a nylon guitar and a vibraphone, two of Phazite's own instruments, take turns over an e-piano on worn tape (a container with macros) and a swung kit with a late snare; vinyl and rain as samples; sidechains, sends to a plate and a delay, a filter on the master, and a tape stop at the end |
| House Groove | 122 BPM, with a breakdown and two drops: a 909 and hand percussion in a bus, crashes as samples in the playlist, a bass, an organ and strings that pump under the kick through sidechains, a lead's riff and an e-piano's slow tune, automation, risers, and sends to a reverb and a delay |

How they are made:

- Each is built in code through the model's functions, by IDs, as the window builds a song, so that it keeps working
  however the model holds the song. None is a saved project file. Its notes are a MIDI file (`resources/songs/`), a track
  for each part, laid in clips of two, four or eight bars, of which one that comes again is an alias.
- Each uses Phazite's own devices and presets, each preset as it comes (a device stays at its defaults where a
  preset is missing), and samples that Phazite synthesizes as the song is made. Phazite ships no sound files.
- A song someone else made ships as its notes alone (`resources/songs/Exodus.mid`, written from the author's LMMS
  project by `tools/lmms-to-midi.ps1`), under CC0 or CC BY only: people take an example song apart and
  save it as their own, and those licences ask nothing more of what they make than credit. The credit is in the
  song's description, its project's notes (so that it goes with what is made from it) and the About box.
- Presets are never tuned for a song: a song uses them as they come and only mixes them
  ([presets.md](../presets.md)).

## Song outlines

An outline is a template that lays out a song's sections. Applying one (**Add > Song Outline**, the New Project
window, or the command search: "Apply Outline: Pop"):

- replaces the sections there are with the outline's, from the song's start, in bars of the song's time signature;
  what is on the tracks stays where it is;
- gives each section a name, a colour by its role, and a typical length;
- gives each section an **energy**, how intense it is, which the inspector shows as a percentage;
- gives each section a one-line **tip**, which the inspector shows: for a pre-chorus, "Build toward the chorus:
  rising chords or melody, and fewer drums just before it hits."

It is one undo step, and the outline's command is ticked while the song has that outline's sections. Sections stay
fully editable afterwards ([playlist.md](playlist.md)).

The outlines, with their sections' lengths in bars:

| Genre | Sections (bars) |
| --- | --- |
| Afrobeats | Intro 8, Verse 16, Pre-chorus 8, Hook 16, Verse 16, Hook 16, Bridge 8, Hook 16, Outro 8 |
| Blues | Intro 4, Verse 12, Verse 12, Solo 12, Verse 12, Solo 24, Verse 12, Ending 4 |
| Bossa nova | Intro 8, A part 8, A part 8, B part 16, A part 8, Solo 16, B part 16, A part 8, Ending 8 |
| Cinematic | Opening 8, Build-up 16, Break 4, Build-up 16, Climax 24, Ending 4 |
| Country | Intro 4, Verse 16, Chorus 16, Turnaround 4, Verse 16, Chorus 16, Solo 16, Chorus 16, Ending 4 |
| Drill | Intro 8, Hook 16, Verse 32, Hook 16, Verse 16, Bridge 8, Hook 16, Outro 8 |
| Drum and bass | Intro 32, Build-up 8, Drop 32, Breakdown 24, Build-up 8, Drop 32, Outro 24 |
| Dubstep | Intro 16, Build-up 8, Drop 32, Breakdown 16, Build-up 8, Drop 32, Outro 16 |
| EDM | Intro 16, Build-up 8, Drop 16, Breakdown 16, Build-up 8, Drop 16, Outro 16 |
| Folk | Intro 8, Verse 16, Verse 16, Instrumental 8, Verse 16, Chorus 16, Verse 16, Outro 4 |
| Funk | Intro 8, Vamp 16, Vamp 16, Bridge 8, Vamp 16, Drum break 8, Build-up 8, Vamp 16 |
| Future bass | Intro 8, Verse 16, Build-up 8, Drop 16, Breakdown 16, Build-up 8, Drop 32, Outro 8 |
| Gospel | Intro 4, Verse 16, Chorus 8, Verse 16, Chorus 16, Vamp 32, Ending 8 |
| Hip-hop | Intro 4, Verse 16, Hook 8, Verse 16, Hook 8, Break 8, Hook 8, Outro 4 |
| House | Intro 32, Groove 32, Breakdown 16, Drop 32, Variation 16, Breakdown 32, Drop 32, Outro 32 |
| Indie rock | Intro 8, Verse 16, Chorus 8, Verse 16, Chorus 8, Middle 16, Chorus 16, Outro 8 |
| Jazz | Intro 8, Head 32, Solo 32, Solo 32, Trading fours 32, Head 32, Ending 8 |
| Lo-fi beat | Intro 4, Loop A 8, Loop B 8, Loop A 8, Break 4, Loop B 8, Outro 8 |
| Metal | Intro 16, Verse 16, Pre-chorus 8, Chorus 8, Riff 8, Verse 16, Pre-chorus 8, Chorus 8, Middle 8, Solo 24, Chorus 16, Outro 8 |
| Neo soul | Intro 4, Verse 16, Chorus 8, Verse 16, Chorus 8, Bridge 8, Vamp 32, Outro 8 |
| Pop | Intro 4, Verse 8, Pre-chorus 4, Chorus 8, Verse 8, Pre-chorus 4, Chorus 8, Bridge 8, Chorus 16, Outro 4 |
| Punk | Intro 4, Verse 16, Chorus 8, Verse 16, Chorus 8, Bridge 8, Chorus 16, Ending 2 |
| R&B | Intro 4, Verse 16, Pre-chorus 4, Chorus 8, Verse 16, Pre-chorus 4, Chorus 8, Bridge 8, Chorus 8, Outro 4 |
| Reggae | Intro 4, Verse 16, Chorus 8, Verse 16, Chorus 8, Solo 8, Chorus 16, Dub 16 |
| Reggaeton | Intro 8, Verse 8, Pre-chorus 8, Chorus 8, Verse 8, Pre-chorus 8, Chorus 8, Bridge 8, Chorus 16, Outro 4 |
| Rock | Intro 8, Verse 16, Chorus 8, Verse 16, Chorus 8, Solo 8, Bridge 8, Chorus 16, Outro 8 |
| Salsa | Intro 8, Verse 16, Verse 16, Montuno 16, Mambo 8, Solo 16, Montuno 16, Outro 4 |
| Soul | Intro 4, Verse 16, Chorus 8, Verse 16, Chorus 8, Bridge 8, Break 4, Chorus 24, Outro 8 |
| Synthwave | Intro 8, Verse 16, Pre-chorus 8, Chorus 16, Verse 16, Chorus 16, Break 8, Chorus 16, Outro 8 |
| Techno | Intro 32, Groove 32, Build-up 16, Breakdown 16, Peak 32, Outro 32 |
| Trance | Intro 32, Groove 32, Breakdown 32, Build-up 16, Climax 48, Outro 32 |
| Trap | Intro 8, Hook 16, Verse 32, Hook 16, Verse 16, Hook 16, Outro 8 |
| UK garage | Intro 16, Build-up 8, Drop 32, Breakdown 16, Drop 32, Bridge 8, Drop 16, Outro 16 |

Bars are counted as the song shows them at the outline's usual tempo. A salsa's are counted at about 94 BPM, with the clave
in one bar; a song counted twice as fast needs them twice as long. Trap and drill are counted at 140 BPM and more, where a
rapper counts half as many: a verse of 16 bars is 32 here.

Outlines are data files (`resources/outlines/*.outline.json`). Each has:

- an id, a name and a description, a sentence;
- the genre's tempo: the usual one, the slowest and the fastest;
- a sentence each for its beat, its bass, its chords and its sounds;
- the genres whose chord progressions are common in it, as the progressions name them, and the IDs of the four or five most
  typical ones, which are listed first ([chords.md](chords.md));
- for each section its name, role, bars, energy and tip.

Adding a genre needs its file and its line in `CMakeLists.txt`, and no other code.

## The Genre Guide

A window to look up how the songs of a genre are usually built, beside the song being made: **Add > Genre Guide**, the same
in the right-click menu of the sections' band, or the command search. It is for ideas. Nothing in the song changes until
one of its two buttons is pressed.

- **Genres** are in a list down its left, one for each outline, in alphabetical order. It opens at the genre whose outline
  the song has, or at the first one.
- **What it says of a genre:** what its songs are like, their tempo, and what their beat, bass, chords and sounds are.
- **Song structure** draws the outline's sections along the song, each as wide as it is long and as tall as its energy, in
  its role's color, over the bars they start at. The list under it has each section's length and tip; the one selected in
  either is selected in both.
- **Common chord progressions** are the library's for that genre, the most typical first and the same chords once (the
  library has some both in major and in minor), each with its numerals, its chords in the song's key and how it feels.
  **Play**, a double-click or Return plays the selected one as the Chord Progressions window does
  ([chords.md](chords.md#chord-progressions)); another one selected plays on in its place.
- **Use These Sections** lays the outline out in the song, as **Add > Song Outline** does.
- **Use These Chords...** opens the Chord Progressions window at that genre, with the progression selected, where the user
  says where in the song it goes.

It is no dialog: it stays open over the main window while the user works on the song, and when another project opens. Every
shortcut works in it. The arrow keys go through a list and from one list to the next, and Escape stops what it plays,
then closes it. Opened again, it is where it was, at the genre looked at last.

## Decisions

- **No account and no sign-in,** ever, to start making music.
- **A new project starts empty,** with no tracks; the example songs and the lessons show what Phazite does instead
  of a starter project.
- **The project is named at its first save,** not when it is made.
- **Example songs open as new untitled projects,** so an example can't be overwritten.
- **Example songs are made in code,** not saved as project files, so they don't have to follow every change of the
  project format.
- **Someone else's song ships as notes only, under CC0 or CC BY only,** so that what people make from it is theirs.
- **Presets stand on their own;** songs use them as they come.
- **Outlines replace the sections, never what is on the tracks.**
- **Outlines and the Genre Guide are for ideas** (the owner, 2026-12-31): they show how a genre's songs usually go and which
  chords are common in them, and nothing goes into the song but what the user puts there. An outline lays out names and
  lengths, with no chords and no parts under them.
- **Phazite Sounds are offered, not bundled.**

## Not built

- DJ-friendly variants of the outlines, with 32-bar intros and outros: Planned.
- Outlines saved from a song's own sections: Planned.
- Outlines that put a chord progression or parts under each section: Declined. The Genre Guide shows and plays the
  progressions common in a genre instead, and the user chooses.

## In the code

- `src/ui/shell/Welcome.h`: the welcome window and its pages.
- `src/ui/shell/NewProjectPanel.h`, `src/model/project/NewProject.h`: the New Project window and what a new project
  starts with.
- `src/ui/shell/Guide.h`: the guide's steps; `src/ui/shell/Lessons.h`, `LessonCard.h`: the lessons.
- `src/model/project/ExampleSongs.h`: the example songs; `resources/songs/`: the notes of songs others made, each
  with its notice.
- `src/model/arrangement/Outlines.h`, `internal/Outlines.h`: outlines and applying one;
  `resources/outlines/*.outline.json`.
- `src/ui/shell/GenreGuidePanel.h`, `OutlineStrip.h`: the Genre Guide and its picture of a song's sections;
  `src/app/GenreGuideWindow.h`: its window; `findCommonProgressions()` (`src/model/chords/Progressions.h`): a genre's
  progressions.
- Tests: `tests/WelcomeTests.cpp`, `NewProjectTests.cpp` (outlines too), `SectionTests.cpp` (the outlines and applying
  them), `GenreGuideTests.cpp`, `MainWindowTests.cpp` (the Genre Guide's window), `GuideTests.cpp`, `LessonsTests.cpp`,
  `ExampleSongTests.cpp`.

ASIO is a registered trademark of Steinberg Media Technologies GmbH.
