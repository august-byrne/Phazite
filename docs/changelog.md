# Changelog

What was built, newest first, one line a step: its number, its title and what it gave the user. Phazite has no release
yet, so the entries are grouped by the phase or track of the plan they belong to, not by version; a date is the day
the step's last commit was made. From the first release on, a heading `## Phazite <version> (<date>)` stands above the
entries that are new in that version, and the text under it, up to the next heading, opens the version's page on GitHub
([releasing.md](releasing.md)).

"Built" here means that the step's tests pass. What a person is still asked to try is in the
[hand checks](hand-checks.md); the numbers named here are in the [list they were cut from](archive/hand-checks-2026-12-21.md).
The full text of every step, as it was written when it was built, is in the
[archived roadmap](archive/roadmap-2026-11-13.md); what comes next is in the [roadmap](roadmap.md).

## Exports of a part or of the notes, and voice memos opened, 2027-01-01

Worked on away from the owner's PC, and asked for by the owner.

- **The loop or one section exported alone** (**Part** in the Export window; roadmap step S5.8), the song's sound or its
  stems, in every format. It sounds as it does in the song, with what rings on into it from before and nothing of what
  comes after. Or as a loop: exactly as long as it is, its end's echoes in its start, so that it repeats without a gap
  ([projects-saving-export.md](design/projects-saving-export.md#a-part-of-the-song)).
- **The song's notes as a MIDI file** (**MIDI** in the Export window; roadmap step S5.8), whole or a part of it: a track
  for each that plays notes, with their controllers, the tempo, the time signatures and the sections, for other music
  programs. **Export as MIDI File** in a clip's right-click menu writes the selected clips' notes alone, which come back
  the same when they are imported ([projects-saving-export.md](design/projects-saving-export.md#midi)).
- **An export says what it was made without.** Where a plug-in isn't installed, didn't load or is off since a crash, the
  Export window names it and its track, for a share link too. Until now the file was without it and nothing said so.
- **Canceling an export, or beginning another right after it, leaves its plug-ins whole.** One that was busy as a
  canceled export began, with a large preset for instance, was taken for hung and ended, and was silent until it was
  reloaded. And one that was still busy at an export's end was prepared anew in the middle of the next. Cancel also
  answers at once now: with a plug-in that was busy, Phazite stood still for a second or two
  ([plugin-hosting.md](design/plugin-hosting.md#renders)).
- **M4A files open on Windows and Linux,** an iPhone's voice memos among them: dropped into the song, in the browser, in
  a sampler, a reverb and an amp's cabinet. In AAC and Apple Lossless, from where the recording begins, by two decoders
  of Phazite's own ([projects-saving-export.md](design/projects-saving-export.md#m4a-files-iphones-voice-memos-among-them)).
- **A dropped file with nothing to play says why:** it is damaged, protected against copying, in a coding that Phazite
  can't read, or empty. Until now it left an empty track, and nothing said so.
- **The hits of a recording that begins silent are found:** the ticks along an audio clip and what Quantize Audio moves.
  In a WAV or AIFF file with more than a second of silence at its start Phazite found none.
- **F8 finds an effect by the name it has elsewhere:** chorus, flanger, de-esser, gate, bitcrusher, tape stop and more,
  each added as the device of Phazite's that does it, set that way; and words such as echo or equalizer for the devices
  themselves ([browser.md](design/browser.md#the-plug-in-picker)).
- **An effect picked while a clip is selected goes onto the clip's track,** from F8 or with Enter in the browser. With no
  track selected it went onto the master, and nothing said so ([browser.md](design/browser.md#the-plug-in-picker)).
- **Tests that failed in some runs,** wrong in the test alone: the fuzzer's expected a pack for an instrument of
  Phazite's own (known bug 311); the count of Select All's work took in the look at the clip renders' folder, where that
  ended late (312); two of a recording that a crash cuts off found in what the crash left the autosave that a slow
  machine has the time to write; and two of plug-ins in their helpers left out that a helper may be done late, and that
  the version made of a project as it opens asks the plug-ins for their settings too.

## Features with AI, from 2027-01-01

Asked for by the owner: four of the features drafted on 2026-12-24.

- **The Amp** (2027-01-01): a guitar or a bass played through a capture of a real amp, a `.nam` file that
  [Neural Amp Modeler](https://www.neuralampmodeler.com) made, with a gate, a tone and a cabinet, the impulse response
  of a speaker. You load both files, and the project keeps its own copy of them.
- **Convert to MIDI and Detect Chords** (2027-01-01), in an audio clip's right-click menu. The first writes the notes
  Phazite hears in the clip into a MIDI clip on a new track, which a Synth plays; the second names its chords in the
  chord lane. A model called Basic Pitch does the hearing, on your computer. Phazite downloads it when you first use
  either, after you have read what it was trained on and accepted its license.
- **The Sound Generator** (2027-01-01), **Add > Sound Generator**: drum sounds made a set at a time, from words such as
  "punchy dark kick". You hear each by itself or in your beat, keep the ones you like, and ask for more like one of them.
  An AI you let into Phazite can make them too.
- **Check Mix** (2027-01-01), **File > Check Mix**: Phazite listens through the song and lists the likely problems of its
  mix in the left panel, each with its tracks and its bars: clipping, loudness against where the song is headed, what
  goes in mono, a kick and a bass that cancel each other, parts that crowd each other. **Show Me** goes to the place.
  Since 2027-01-02 it judges each track as the mix has it, past its buses, and its limits are set on the example songs as
  they sound.

## The nightly run, 2027-01-02

- **Its clang-tidy is two jobs,** each with half of the files. In one it was cut off at its limit of 150 minutes, on a
  slow runner.
- **Its fuzzer allows for an assertion of JUCE's JSON reader** in the case that damages a recording's journal too. Debug
  builds raise it for a value without a name, and it harms nothing.

## Tests that failed by chance, 2027-01-02

- **Known bug 290, a folder's read a test holds:** three of the browser's tests could begin to hold the reads of a folder
  while one that a click had started was still under way. The next listing joined that read, which nothing held, and the
  row the test waits for, "Reading this folder...", never showed. Every browser test that holds a folder's reads now
  waits for those under way first (`tests/HeldReads.h`).

## The song's folder, 2027-01-01

- **The song's layer is `src/song/`,** no longer `src/model/`, with its library, `phazite_song`, its texts
  (`resources/strings/en/song-*.json`) and the architecture check's rules. The name says what it holds: the song and what
  edits it, beside `src/player/`, what plays it.

## Stems on a share link, 2027-01-01

Worked on away from the owner's PC, and asked for by the owner. It shows in Phazite once the sharing server is online,
as the share link does ([the sharing page](design/sharing.md#its-stems)).

- **A song's stems can go along with it** (**Include Stems** in the Export window). Its listeners then switch each of
  them off and on, or hear it alone, as the song plays. They go only where the user ticks the box, as whoever has the
  link can save them; for the next mix it is ticked already where the link's listeners have some now.
- **Together they sound like the song,** rather than like an export's stems, which are without the master's effects:
  each has its part of what the master does to all of them.
- **A note written while one stem is heard alone** says which, "Bar 17 · Bass", and a click on it in the song selects
  that stem's track and shows its clip at that bar in the clip editor.

Two small things on the way, which don't wait for the server:

- **The clip editor shows the clip that starts at the playhead** when a track is selected, no longer the one before it
  that ends there or fades into it.
- **A jump puts the playhead where it went at once.** While the block of sound that took the jump still played, it read
  as where it had been before. Its line could show there for a moment, and a jump past the end of the song could stop
  it.

## Phazite for Linux in every release, 2027-01-01

Asked for by the owner.

- **A release carries Phazite for Linux** beside the installer for Windows (roadmap steps 4.5 and S8.3). A version's tag makes
  a draft with both, their SHA-256s and lists of functions, and one update file that names both. Its page says how to
  install Phazite on each system and how to check a download ([releasing.md](releasing.md)). The website's Download page
  offers both too, and the form for a bug report takes a version that was downloaded.
- **The archive for Linux was tried on four more systems:** Debian 13, Ubuntu 26.04, Fedora 45 and Arch Linux. On one that is
  too old it says what is missing and installs nothing.
- **Phazite's settings on Linux are in `~/.config/Phazite`,** with the rest of what it keeps there. They were in a folder
  called Phazite in the home folder itself, among the user's own.

## The Genre Guide, 2026-12-31

- **The Genre Guide** (**Add > Genre Guide**): a window that stays open beside the song and says how the songs of 33 genres
  usually go: their tempo, beat, bass, chords and sounds, a usual song's sections drawn along it with a tip each, and the
  chord progressions common in the genre, to hear in the song's key and tempo. It is for ideas: nothing goes into the song
  unless one of its two buttons is pressed ([getting-started.md](design/getting-started.md#the-genre-guide)).
- **Seventeen more song outlines,** 33 in all, in alphabetical order: Afrobeats, blues, bossa nova, country, drill, folk,
  funk, gospel, house, indie rock, jazz, metal, neo soul, punk, reggae, soul and trap. House and trap have their own now,
  where they shared EDM's and hip-hop's.
- **Three more chord progressions,** 118 in all: the quick-change, the 8-bar and the minor blues.

## Outlines and chords for more genres, 2026-12-31

- **Eight more song outlines,** sixteen in all: UK garage, dubstep, trance, future bass, synthwave, reggaeton, salsa and
  cinematic, each with its sections, their usual lengths in bars, how intense each is and a tip for it
  ([getting-started.md](design/getting-started.md#song-outlines)). The new-project window writes an outline's sections
  on as many lines as they need, rather than squeezed onto one.
- **Twenty-two more chord progressions,** 62 in all, for UK garage, future bass, dubstep, drum and bass, techno and
  synthwave: each of the six now has from seven to thirteen to choose from, with those already there that suit it. The
  Chord Progressions window lists moods and genres in alphabetical order, and what it says at its top goes on a second
  line rather than being squeezed onto one; and as it plays one, a bass that steps past C2, down or up, keeps stepping,
  where it leaped a seventh ([chords.md](design/chords.md#chord-progressions)).
- **Fifty-three more chord progressions,** 115 in all: trance now has 17 to choose from, trap 22, hip-hop 23 and Latin
  music 29. House, drill, R&B, neo soul, gospel, reggae and funk have more too, and reggaeton, salsa, bossa nova and
  afrobeats are genres of their own in the list. Many of those already there are now also listed under the other genres
  that use them.

## The sounds, gone over (from 2026-12-25)

Asked for by the owner: a pass over the free sounds, the drum sampler's kits and every preset, to drop what is useless,
add what is missing and mend what is weak. How each preset is made is on [the presets' page](presets.md).

- **Nine real instruments, with no download** (2026-12-25): a nylon guitar, a piano, an upright bass, a harp, a
  vibraphone, a marimba, a xylophone, a glockenspiel and a kalimba, which the Sampler plays. Each is measured from
  recordings of a real one and kept as numbers, 0.57 MB for all nine. The FM synth's Nylon Pluck, Vibraphone, Marimba and
  Kalimba are gone.
- **Real drums in the kits** (2026-12-25): a new Acoustic Kit, and real drums and percussion in the default, House, Lo-Fi,
  Percussion and Trap kits, kept as numbers in the same way, 0.26 MB for all of them. A softer hit sounds softer, not only
  quieter. The Punchy, Tight and Wide kits are gone, and a kit loads in under a tenth of a second.
- **Strings, brass and winds** (2026-12-25): ten more real instruments, measured in the same way, that hold a note for as
  long as its key is down: a string section, a flute, a clarinet, an oboe, a tenor saxophone, a trumpet, a French horn, a
  trombone, a brass section and a pipe organ. And a harpsichord. 0.75 MB for the eleven. The FM synth's String Section, Warm
  Strings, Flute, Brass and Harpsichord are gone.
- **House Groove and Lo-fi Beat, made anew** (2026-12-25): soulful house at 122 BPM in G minor, and a lo-fi beat at 78 BPM
  with a tune plucked on the nylon guitar and answered on the vibraphone.
- **The genres' sounds** (2026-12-31): 76 presets for what house, UK garage, drum and bass, dubstep, techno, trance, future
  bass, trap, hip-hop, R&B, synthwave, Latin and African styles, bands and film music are made with and Phazite lacked: 23
  basses, 16 leads, chords on one key, keys, winds, plucks, bells and effects, 57 for the Synth, 18 for the FM and one for
  the Sampler ([presets.md](presets.md#the-genres-sounds)). None of the earlier presets changed.
- **The synths' classic sounds, gone through** (2027-01-01): 31 of the Synth's and the FM synth's older presets made anew
  where they were weak, the Reese, Growl, Riddim and Neuro basses, the Hoover, the brass and the gated pad among them;
  three added (Slap House Bass, Sweep Pad, and a Distorted 808 in place of the Sampler's); and 37 gone, which were doubles,
  first drafts, or drums that a kit plays better. The mod wheel now opens the filter on most of the Synth's older basses,
  plucks and chords ([presets.md](presets.md#the-classic-sounds)). None of the genres' 76 changed.
- **The effects' presets, gone through** (2027-01-01): each played on the sounds it is for and measured against what went
  in. 29 added, among them a rotary speaker, a distorted 808, a fuzz, presets for a guitar, a piano, a kick and a snare,
  a voice at the front of a mix, and a synth that sings the words; 29 mended, most of them because they came out far
  louder or quieter than the sound went in; and 8 gone, which were doubles ([presets.md](presets.md#the-effects)).
- **The Vocoder's Formant makes a voice larger or smaller,** with the Voice as its carrier, and each note stays as loud
  as it was sung. Before, it hardly moved the voice's formants, and its highs came out 4 to 6 dB too loud.
- **A synth's chord comes in through the Vocoder without a crack.** After a rest, its first 2 ms played up to 24 dB too
  loud if someone sang, and a voice's first consonant up to 11 dB, if the song began with it. Another carrier comes in
  without one too: the change fades out and in, where the Voice cracked after a silent track.
- **Motion's flanger keeps more of its level as Feedback is turned up.** Music falls by 4 to 5 dB at full, where it fell
  by 12 to 13.
- **A bass's lows are back before the next kick.** Choosing a kick's track under a new Multiband's Sidechain ducks them
  by 11 dB for 0.2 to 0.3 s, as the preset Low Duck does, and a snare on that track leaves them alone. Before, they went
  18 to 21 dB down, and under an 808 they stayed 12 dB down.
- **Two more guitars and an electric bass, with no download** (2027-01-02): an acoustic guitar with steel strings, a
  clean electric guitar and an electric bass, measured and kept as numbers like the other real instruments, 0.4 MB for
  the three. Twenty-three instruments come with Phazite now. And the Harp's B4 to D5 no longer drop by 6 dB for a
  harder key.
- **The Sampler's older presets, gone through** (2027-01-02): Reverse Crash is a real cymbal now, 2 s long. Ride Chops and
  Rising Toms are gone: one was silent on most keys, and the other was a single tom.
- **Chord Stab, made anew** (2027-01-02): bright at the hit, and as loud as the other plucks. It was dull, and 7 dB quieter.

## Replies to listeners' notes, and notes that show at once, 2026-12-31

Worked on away from the owner's PC, and asked for by the owner. They show in Phazite once the sharing server is online,
as the share link does ([the sharing page](design/sharing.md#replies)).

- **A listener's note can be answered in the song,** with Reply beside the open one. Everyone with the link sees the
  reply on the page, marked as the creator's, and can write back there, which shows in the song too. The user's own can
  be changed, and any deleted. What was begun and not sent is kept, also where its note goes meanwhile.
- **Notes and replies show moments after they were written,** in the song and on the page, rather than at the next look
  every ten minutes. A notice tells what came, and Show goes there. A dot marks what the user hasn't read, and a note
  that is done comes back for a reply until it was read.

## Recording again, a pre-roll and an input meter, 2026-12-31

Worked on away from the owner's PC, and asked for by the owner. With the next section, roadmap step S5.5 ([the recording
page](design/recording.md)).

- **Record Again** (Alt+R, and in the menu beside Record) drops the take being recorded and records it again from where
  it began, count-in and all. Nothing of the dropped one stays, not even its sound file.
- **Pre-Roll,** in the same menu and in the settings, plays the song from two bars before where recording begins, so
  that one comes in with the music. What is played meanwhile isn't in the clip, whose left edge can be drawn out over
  it.
- **An armed track's header shows how loud its input comes in,** beside the input's name, whatever the track's volume
  is. A red light stays on once the input clipped, until a click on it or until the song starts playing. While a track
  records, its header says "Rec In 1", as "Recording In 1" left no room.
- **A pedal held on one track no longer counts for the next take on another:** where live MIDI had moved on and the
  playhead jumped, the new take began with it held down.
- **A jump and a new take asked for together** can't begin the take a block late any more.
- **A level meter that shows again** (the mixer opened anew, a track armed again) starts from what plays then. It showed
  the loudest that had played while nobody looked, and fell from there.

## Recordings that survive a crash, 2026-12-31

Worked on away from the owner's PC, and asked for by the owner. Part of roadmap step S5.5 ([the recording
page](design/recording.md#a-crash-or-a-power-cut)).

- **A recording that a crash or a power cut cuts off comes back** as the project opens again: its sound and its notes,
  on the tracks they were recorded on, where Stop would have put them. A notice names the tracks, and Undo takes it out
  again. A crash of Phazite loses its last moment, a power cut its last few seconds.
- **What isn't saved yet is saved as a recording begins,** or autosaved, so that a track made just before it is there
  too.
- **Changes autosaved right after a project opened or a version was saved are offered after a crash too.** Phazite writes
  the version's name into the project's file then, which could leave the file newer than the autosave, and the changes
  were passed over.
- **The song that is open, opened again without saving it,** is as last saved. Phazite said that it hadn't closed
  properly, and asked whether to restore the changes just let go of. It still asks where a crash left some that weren't
  restored.
- **What a crash leaves of a recording plays in any program:** its file says how much it holds as it grows, not only
  once it is closed.
- **A recording on a track whose name begins with "~" lands in the project's folder** on Linux too.

## One title bar for every window, 2026-12-31

Worked on away from the owner's PC. The owner asked for the first; Linux's came of their asking whether it could have the same.

- **Every window of Phazite's has the main window's title bar:** a dialog, a device's or a plug-in's window, a panel in its
  own window, in the theme's colours with the logo and the same buttons. Each had the system's. What asks something ("Save
  changes?") has one of Phazite's icons, and an edge, and the plug-ins' list its headings in the theme's colours.
- **The welcome window shows all that it says of each example song.** Exodus's text was cut after two lines.
- **Phazite's title bar on Linux,** for the main window and every other. The desktop still moves them with its snapping,
  sizes, maximizes and minimizes them. A setting, Use the System's Title Bars, brings the desktop's own back from the next
  start. Phazite's windows have its icon there too, in the taskbar and the window switcher, where they had none; Full Screen
  (F11) works from a maximized window; and the window can be sized while the settings show.
- **How the window's buttons will be on macOS is planned** ([the window](design/window.md#the-title-bar-on-macos)): Apple's
  own, with Phazite's title bar beside them.

## Usage numbers and crash reports, 2026-12-30

Worked on away from the owner's PC, and asked for by the owner. Phazite asks for them once the sharing server is online, as
they go there too ([the privacy page](design/privacy-licences.md#usage-numbers)).

- **Phazite asks whether to send a crash report,** the next time it opens after a crash, in a window that shows the whole of it.
  It says where in the code Phazite stopped, and nothing about the song. The question waits until Phazite is in front and
  nothing is being typed. Phazite's log has the report as well, sent or not.
- **A crash report can be read** (roadmap step S8.1): a list made with the installer and the Linux archive, which a release
  carries, names the function at each of its places.
- **Phazite asks whether it may send usage numbers:** on a page of the Welcome window, with two equal buttons and nothing
  chosen beforehand. Once a day it then sends how long each part of the window was used, how often each command ran and
  whether Phazite crashed, with its version and the system: no name, no ID, and nothing of a song, a file or a plug-in.
  Settings > Privacy shows what was sent last, word for word, and switches them off, and everyone can see the totals.
- **A key held down on Linux is one press on a busy computer too.** Its command could run again and again, and a note held
  on the computer keyboard could begin anew.
- **A dialog hears the keys as soon as it opens.** Tab leads to its first control, which took a click in it before; Escape
  stops a wait in the progress window; and Enter in New Project makes the project, which on Linux it didn't always.
- **News on Linux waits until Phazite is in front again,** as on Windows: where one of Phazite's windows had closed just as
  another program took over, it went by itself unseen.
- **A notice shows all it says:** its last words could be missing, above all where it named a file or a folder by a long
  path. So could the last words in a lesson's card and in the Shared Songs window.

## Listener notes, and a shared song's next mix, 2026-12-30

Worked on away from the owner's PC, and asked for by the owner. They show in Phazite once the sharing server is online, as
the share link does ([the sharing page](design/sharing.md)).

- **What listeners wrote shows in the song:** on a strip above the tracks, each note at the bar it is about. A click goes
  there and opens it whole, with who wrote it and about which mix; Done ticks it off, which its writer sees too. The Project
  view lists all of them. Phazite looks for new ones by itself while a song that was shared is open, unless View > Listener
  Notes is off, and keeps them on this computer, also once the link has ended, never in the project.
- **A note opens the song as its writer heard it:** Open Version, beside the open note, puts the song in its place as it was
  in that mix, at the note's bar, and Back to Now brings it back as it is; A/B Compare goes between the two. For that the
  project keeps the version of the song that is shared, saved for it where the song has changes since the last one.
- **The next mix goes to the same link:** the Export window's share link starts at the one the song was sent to last, and
  suggests the next version's name. Its listeners hear the new mix first and switch to the ones before, up to five, with
  their notes on all of them. Each mix is there for 30 days and the link as long as its newest, and a new mix takes none of
  the 25 places.
- **A project never holds its links:** they stay on the computer that shared the song, found again when the project was
  moved or renamed, so a project can be passed on without them.
- **A mix that was canceled goes for certain:** where the server can't take it down at once, as the connection broke or
  Phazite was closed, Phazite remembers it and asks again.

## A song shared by a link, 2026-12-29

Worked on away from the owner's PC, and asked for by the owner. It shows in Phazite once the sharing server is online
([the sharing page](design/sharing.md)).

- **A link that plays the song to anyone:** Export Song offers a share link beside the song and its stems. Phazite sends the
  song as Opus at 256 kbps, copies the link and keeps no file. Whoever has the link hears the song in a browser, on a phone
  too, with its bars and its sections, and leaves notes at exact times.
- **25 songs at a time, for 30 days each,** and File > Shared Songs... shows them: how many they are, when each ends, how many
  notes it has, its link to copy or to open, and Stop Sharing.
- **On Linux a window of Phazite's stays above the main one:** a click beside the Export window, or any other that File, Edit or
  Help opens, put it behind the main window, which then took no click and no key.

## Dragging things in, 2026-12-28

Worked on away from the owner's PC, and asked for by the owner.

- **What is dragged scrolls at an edge:** a file from the file explorer or an item of the browser's, held at the
  playlist's edge, scrolls the tracks and the song, so that the room below the last track is in reach. An effect, a
  modulator, a device or a preset does the same in the mixer, the Devices view, a container's chains and the inspector,
  as far as there is something that takes it ([the window's page](design/window.md#design-language)).
- **A track dropped on the browser's list is saved as a preset,** as one dropped beside the list was. The list took the
  drop and did nothing with it.
- **A row of the browser's stays under the mouse while it is pressed or dragged:** what is found meanwhile is listed
  once it is let go. A list made anew under it, in the first minutes after a start or with a filter set above all,
  ended the drag with nothing dropped and could crash Phazite; and where a file came in above it (added in the file
  explorer just before the press that brought Phazite to the front), another one than was pressed was dragged.
- **An effect dragged by its name goes from the Devices view to its strip in the mixer too,** and back, to another place
  in the same chain. The drop did nothing there.
- **On Linux the hint bar says what a drop would do** while an item of the browser's is held over the playlist or a
  device, as on Windows.

## MP3, 2026-12-28

Worked on away from the owner's PC. The owner asked for the best free encoder there is.

- **S5.16 The song or its stems as MP3:** Export Song offers it beside WAV and FLAC, at 320, 256, 192 or 128 kbps, for a
  song sent to someone: 3:30 takes about 8 MB at 320. LAME writes it, chosen by measuring
  ([the export's page](design/projects-saving-export.md#mp3)). Normalize and its ceiling hold in the MP3 itself.
- **An MP3 dropped into a song starts with its sound,** and is as long as it, where the file tells of the silence its
  encoder put around it, as LAME's and FFmpeg's do. It came in about 25 ms late, so that a loop didn't come round in
  time. One at 24 kHz or lower was twice as long as its sound, in the browser's waveform too.
- **An MP3 plays in time from wherever playback starts.** It could be 26 or 52 ms off after a jump, and one at 24 kHz or
  lower played another place altogether. What is damaged in a file's sound is silent, and the rest stays in its place.

## Releases, Linux and the guide, 2026-12-26

Worked on away from the owner's PC, on parts that nothing under way there touches.

- **4.5 A release from a tag:** pushing a version's tag has GitHub build Phazite, test it and put the installer on a draft
  page, with what the changelog says is new. The owner publishes it, for everyone or as a pre-release, which the update
  check and the website pass over ([releasing.md](releasing.md)). A run on a branch keeps its installer for two weeks, to
  try it without building it.
- **4.4 A guide page for each device:** the Synth, the FM and the 14 effects have a page each in the guide, with a page over
  them that lists them all. The Sampler's and the Drum Sampler's wait for the work under way on both. The Versions page is
  about half as long. The Multiband's band names say in their tooltips what a click does: it shows the band, and opens
  nothing.
- **Phazite runs on Linux:** built and started on Ubuntu 24.04 for the first time, on a virtual screen: the window, its
  menus and an example song look right. How it sounds waits for a computer with a sound card. A second build in the same
  folder failed there with CMake 3.28, and no longer does.
- **185 A plug-in's window on Linux** stays whole when the window it is in is made again or closed with it. It went blank.
- **213 A plug-in that loads as another takes their shared helper down** opens in a fresh one. It could be kept off as the
  one that had crashed, or be said to take too long to load. Seen on Linux, and possible on Windows.
- **The tests of plug-ins' windows run on Linux too,** and CI's Linux jobs run every test on a virtual screen and start
  Phazite itself. Only Windows did before.
- **S8.3 The Linux beta's parts,** built and tried without a Linux desktop:
  - Phazite plays through JACK as well as ALSA, and so through PipeWire, the sound of most desktops, by either. The audio
    settings list a device plugged in since Phazite started.
  - An output that stops, its interface unplugged or its sound server ended, shows as no output within two seconds, and
    plays again once it is chosen. Exports work meanwhile. Phazite went on showing its delay, and an export failed. This is
    so on every system.
  - Phazite Sounds, the other downloads, the update check and the AI Assistant's providers work there, over the system's
    libcurl. Stop, and closing Phazite, end a request at once.
  - An archive installs Phazite for one user, with its place in the applications menu and its projects opening in it. CI
    makes and tries it at every push ([building.md](building.md#the-linux-archive)). A release carries it once somebody has
    used Phazite on a Linux desktop.
  - A project opened in the file manager while Phazite runs opens in it. Nothing happened before.
  - Phazite finds its fonts, presets and instruments however it is started. By its name in a terminal, it didn't.
- **The welcome window no longer leaves Phazite silent.** A click in its list of outputs could switch the last one off, and
  none opened after that, whichever was chosen. ASIO chosen there without an ASIO driver left every later start without
  sound: the next one now plays through the computer's output. A microphone chosen in the audio settings while the chosen
  interface is switched off no longer has Phazite forget the interface.

## What the structure's changes left, 2026-12-25

The owner asked for all of it as recommended. Each fix but the nightly run's has a test. A number is the bug's in
[known-bugs.md](known-bugs.md).

- **293 A plug-in updated while the project is open** plays its new version once it crashes and is reloaded, and its knobs,
  curves and modulators find their parameters by the plug-in's own IDs. They went by the old version's places before.
- **A plug-in that comes back from a crash has what the song gave it meanwhile:** a value set by hand, a preset, an Undo, a
  program. Automation being written in Latch no longer takes down the values it comes back with, and a knob that automation
  moves keeps the value set by hand.
- **A plug-in's preset sets every knob,** those that automation and modulation move too, also while the plug-in loads or has
  crashed. Its Undo gives back what was set by hand before, whatever was saved since. A knob turned right after it keeps its
  value. In Latch and Write it no longer begins automation of every knob it sets. The plug-in loads it once, where it was
  given it two or three times.
- **A plug-in's knob that a program change in the song set** is saved as it is. It opened at the value set by hand before.
- **A plug-in's knob turned, or its program chosen, right after a program change** stays. The plug-in's word of the older
  program took it back in Phazite, and the project was saved so.
- **A track frozen with a program change in its clips** stays frozen as the project is saved. The save took what the program
  change had set for an edit, and the track played live again.
- **Back to Now** gives each plug-in the settings and the program the song has. A plug-in could get a value from long
  before instead, or stay on a program that the version's notes chose.
- **Versions opened one after another** each sound as they were saved. A knob turned in a plug-in's window while one was
  open went into the next, and so did a program that its notes chose.
- **A version opened as the song plays, and Back to Now,** play the programs, the controllers and the bend that their notes
  have there at once. They came at the next jump. A pedal or a bend that only the other's notes hold goes back to rest.
- **A pedal or a bend whose lane is deleted as the song plays** goes back to rest when the loop next goes round, and at
  once when no notes are left on the track. It stayed as it was, and a pedal held every note after it.
- **A saved project stays saved** through a version that holds other settings of a plug-in. What the plug-in told as it took
  Now's again marked the project as changed.
- **A track copied after a program change in the song** has that program's settings in its plug-in, where it had those from
  before it.
- **"Plug-in settings not saved"** names only plug-ins that didn't answer in time or crashed. It also named one turned while
  the project was saved, after it had answered.
- **A knob whose automation is taken away** goes back to its value set by hand in the plug-in too while its track is frozen,
  while no sound device is open, while the plug-in is down and where the plug-in misses the block that says so.
- **A plug-in's knobs in the Devices view** come as it finishes loading while it is shown, and are its new version's after a
  reload.
- **294 The song's own level after Hear It:** a song turned down to a quieter version is at its own level again once it is
  edited, a version is saved or the branch changes.
- **Stop while a version is heard** fades it out rather than cuts it.
- **An audio file at another rate than the sound device's** fades in where playback finds it not read yet, rather than come
  in with a click.
- **Quantize Clips takes the automation under the clips along,** as moving them does. A clip nudged by less than its length
  leaves no needless points on the lines around it.
- **A lane with one point keeps it** when a clip is moved, duplicated or quantized over it, or time is deleted. The lane was
  left empty, and its knob went back to the value set by hand.
- **292 One sound in two folders of a DAWproject:** the clips of both play in the project made from it.
- **A DAWproject's colours** are read as `#rrggbb`, or with an opaque alpha at either end, and any other form gives none,
  where it gave a wrong one.
- **240 A tempo change with no room between two others** stays on its beat and takes the new tempo. It landed on the later
  one or past it before, and one of the two was lost as the project was opened again.
- **The nightly run's clang-tidy** no longer builds Phazite first, only the headers it makes: it had run out of its time
  whenever the compiler's cache was cold.
- **The nightly run's fuzzer** comes to its end again. What JUCE's JSON reader left behind at each exception filled
  AddressSanitizer's store of the functions' frames, and every call after that searched through all of it.
- **295 The test of a project closed while a plug-in loads** waits for the load to begin. It could close the project before
  that and fail, as it did in a run of `main`'s own on CI.

## The structure, after its audit, 2026-12-25

An audit of how the code is put together (2026-12-24), and the ten changes it asked for. Nothing was meant to look or
sound different, and the golden files are as they were.

- **What plays the song is a layer of its own**, `src/player/`, above the song in `src/song/`: the playback session, the
  plug-ins, recording, renders, freezing and bounces. A song is opened, edited, undone and saved with no player
  (`tests/SongAloneTests.cpp`), and what it leaves for the main thread to do goes through one function that the app gives
  it, no longer to JUCE's message manager.
- **Each layer is a library of its own**, which links only what it may use: JUCE's own code, the texts, the devices, the
  engine, the sandbox, the song, the player and the services, where one library held them all. `phazite_engine_tests` tests
  the engine with nothing above it and `phazite_song_tests` the song with no player, so a call upward from either doesn't
  link.
- **The song's foundation**, `src/song/base/`, includes nothing of the model's other folders, and editing asks what plays
  the song for what it needs through small interfaces, which have an answer where nothing plays.
- **The longest files are split**, each along what it does: `SongPlayer.cpp`, `DawProject.cpp`, the browser's `Library.cpp`
  and the looks' `Materials.cpp`. What a plan's compile cleared by hand is made for each compile.
- **The model names no `juce::Colour`**, and a plug-in in its helper process is a class of Phazite's own, no longer one of
  JUCE's.
- **Four editing rules left the window for the model**, each with tests that need no window: slicing a note, Quantize
  Clips, how near tempo changes come to each other and how far a ramp bends, and where a DAWproject's audio goes.
- **The checks hold more**: which of JUCE's modules each layer includes, the order of the UI's folders and what the song's
  foundation includes; and on Linux the real-time audit fails where an audio thread takes a lock or waits without being
  allowed to by name.
- **Known bug 291:** an unsaved project's folder could be deleted under a read of its versions that still wrote there (a
  switch of branch or a merge just before the project was closed). It goes once every job on it has ended.

## Shorter guide pages, and crashes that say where, 2026-12-25

- **Seven pages of the guide** are written anew in short sentences, a third shorter: automation, exporting, keyboard
  shortcuts, the mixer, the piano roll, recording and troubleshooting. What they said wrongly is put right: recording round
  a loop makes takes of audio alone, while the notes of every time round go into one clip; not every effect has a Mix; and
  the Ableton Live keymap's Ctrl+Alt+4 is Devices, which is in no menu.
- **Known bug 299, two threads in one file's path:** on Windows, two loads of one SFZ instrument that began together could
  let go of the same memory twice. So could two threads of the browser's library, for a moment at every start. A file that
  threads share is asked about through a copy now, in the jobs of the sound packs, the plug-ins' installer, the update
  check and the versions too.
- **A test that crashes says where**, for the crash of known bug 298: the stack of the thread that crashed, and on Windows
  its registers and what the other threads were doing. Where a damaged heap keeps the functions' names from being found,
  the report has their places in the program's file, which `tools/name-places.py` names, as CI does after a failed test.

## AI Control and the AI Assistant (2026-12-23 and 24)

Asked for by the owner, ahead of 1.0. Whether a person has tried them is in the [hand checks](hand-checks.md), AC1 to
AC6.

- **The AI Assistant** (2026-12-24): a conversation about the song in the left panel, with a model on this computer
  (Ollama, LM Studio) or a provider's (Claude, OpenAI, Google Gemini, or another server) on the user's own API key,
  chosen in Settings > AI Assistant, which says what leaves the computer with each. The model changes the song with
  Phazite's commands, on a branch of its own, a version saved as each answer ends. The key is kept in Windows'
  Credential Manager. Off until a provider is chosen.
- **An AI's edit belongs to its branch, and Stop holds** (2026-12-24): an AI app that connects again goes on with its
  edit rather than begin another branch, reading and playing make no branch, and Stop keeps every AI app from changing
  or playing the song until Continue, in Stop's place.
- **More tools for an AI, all by ID** (2026-12-24): the small set has 36 and the full one 54. New: presets, a drum
  sampler's pads, notes changed and deleted, clips moved, copied and deleted, devices removed and switched, and undoing
  its own steps; in the full set, tracks, clips, containers and sections edited by ID in place of the commands that act
  on the user's selection.
- **AI Control** (2026-12-23): an AI app you choose (a local model in LM Studio, Claude Code, any MCP client) reads and
  changes the song through Phazite's commands, over the Model Context Protocol, on the computer's own address with a
  token, off until turned on in Settings > AI Control, with a small set of 21 tools for local models and a full one.
  Every change it makes is one undo step, on a branch of its own named for the app and the time, made after a version of
  your song; your branch never changes, the transport bar says the app is editing, with Stop, and its versions say which
  app made them. Commands can now take arguments and give back results, the start of scripting.

## Fewer controls over the time line, 2026-12-24

- **The Zoom Tool's button** is in the tab row only while the tool is in use, by its key. The ends of the overview's part in
  view, which zoom as they are dragged, have grips. The Select Tool keeps its button.
- **One button adds a track**, over the track headers. The row after the last track went: a double-click there still adds one
  at the end, under the headers too, and a right-click offers a folder.
- **Shrink Other Tracks** is Focus Mode's new name, and a switch beside Collapse All. The rows no longer change under a held
  mouse, which took a clip dragged along its track to another; and the tracks chosen last stay tall while a note or an
  automation point is selected.

## From section to section, and clip to clip, 2026-12-23

- **Page Down and Page Up** take the playhead to the next section's start and to the previous one's. The playlist's page turns to
  where they put it, and to where Home and End do, which left the view behind while the song was stopped.
- **Clips catch other clips' starts and ends** as they are moved, trimmed or dropped with Snap on, as they catch the grid's
  lines, with a line down the tracks where one was caught.
- **Known bug 214, song positions compared wrongly in some builds:** CI's newer Windows compiler, which makes the installer, now
  and then read 0 for the lesser or the greater of two places in the song; places and lengths have a `min()` and a `max()` of
  their own now, and the standard library's no longer compile for them.

## Time signatures along the song, 2026-12-23

- **S7.8 Time signatures along the song:** a song goes to another time signature from any bar on. A right-click on a ruler
  adds one there, and the transport bar, which shows the one where the playhead is, from the playhead's bar on; the bar
  lines, the grid, the metronome and the count-in follow. Each has a flag after its bar's number in every ruler, only while
  the song has more than one: a click changes it, completes a short bar before it or deletes it, and a drag moves it to
  another bar.
- **Changes stay with the music:** when what is before one changes, it stays on its beat with the clips there, the bar
  before it is cut short, and Complete Bar fills it up. A section moved or copied takes its time signatures along.
- **Everything counted in bars** follows the bars it lies over: lengths ("2 bars"), new clips, nudges by a bar, chord
  progressions, captured takes, slices, the piano roll's bars from its clip's start, and a grid with a step that suits each
  time signature. A bar that is cut short ends on a line of the grid, which things near its end snapped past.
- **From other programs:** a MIDI file's time signature changes come into an empty song as its tempo changes do, and a
  DAWproject's stand where the file has them, no longer moved to the nearest bar.
- **What a recording lost** is said by the time signature's beats, as the ruler counts them, in 6/8 too.

## The mixer, the inspector and the time line, 2026-12-22

- **The mixer's strips** read as the sound goes: what comes in under the name, the effects with their switches, and where the
  sound goes as one list, the sends in use over the output, beside one slim fader over its meter. All faders stand level with
  the master's, which has the numbers and is as narrow as they are; what can be added shows on the strip in use.
- **Selected is lighter:** a selected track's header and strip stand on a lighter surface, in place of a wash of its colour,
  and a click on the master's strip selects it as on any other. A track selected in the playlist, or with the arrow keys,
  comes into view in the mixer, as one selected in the mixer does in the playlist.
- **The inspector** has every setting of what is selected, in two columns, under a title that is typed over for another name
  and whose mark changes the colour; a track's rows are its strip's own, with their values written out. The master and
  several tracks together have pages, an audio clip's fades and a note's glide are set there, and a clip says how many
  others play what it plays.
- **Mix as a Bus** is a command of its own, in a folder's right-click menu too, and the status bar's CPU names the three
  tracks that take the most of it, in place of a bar on every strip.
- **A strip's highest peak** is of all that played since the song started, whether the mixer showed meanwhile or not: the
  engine's meters keep it.
- **Text selected in a field** reads on its highlight in every theme, where it was 2.4 to 1 in the dark one and 2.2 in the light.
- **Sends to any track or bus, an output that can be none, and one kind of track:** a send goes from any track or bus to any
  other and is made in one step from either end; a track's output can be nowhere, to be heard only through its sends; and a
  return is a track like the rest, with a thin row in the playlist while it only takes in others. One rule says what a solo
  leaves heard, by outputs and by sends.
- **Rows as tall as what they show:** in the playlist an open folder is a thin row with its name, as its tracks are right
  under it, and so is a drum pad's own track, as a reverb's was; neither a pad's nor a reverb's offers to record until it has
  an input. A collapsed folder still sums up its tracks' clips. A track's switch and its arm's light are one size, small, in
  every row and every view. A second double-click in the same place on a header opens again the row the first one folded.
- **A volume in the playlist:** the track in use, the selected one or the one under the pointer, has its volume under its
  name. Only a drag along it is the volume's; clicks, double-clicks, a drag up or down and the wheel do what they do on the
  rest of the header. An arm switch that is off shows on that track too, no longer on every row.
- **Tracks name themselves:** one you haven't named is called by its instrument's preset, else by the instrument, in place
  of "Track 3", and follows it as it is swapped; a name you type stays. The song remembers which preset each device was
  given.
- **The time line shows what it knows** (its audit, 2026-12-23): a hollow marker where Stop goes back to while the
  playhead is elsewhere, an outline of a loop that is off, which a click or a drag loops again, the sections along the
  overview's top, and bar numbers the playhead doesn't cover. A loop drawn, or made of a selection or a section, while the
  song is stopped is played from its start. The hint bar says where a loop, a time range, a section, a chord or a tempo
  change is while it is dragged.
- **The time line's mouse and keys:** Ctrl+drag on empty space selects clips in a rectangle with the normal tool; a chord
  drags to another place, and with Ctrl copies; Ctrl+wheel zooms on the overview too; Punch In is in the rulers' menu; W, F
  and X zoom to the whole song, to the selection and back, and Zoom Back knows the Zoom tool's zooms. In FL Studio's keymap
  a time range is selected along the ruler, as in FL Studio; Escape in the middle of that puts the loop back as it was, and a
  project opened while one is selected keeps its own, as it does with the mouse down on a ruler.
- **A double-click in a lane** adds one tempo change on an empty spot, and one point on an automation lane's line, where it
  added each and deleted it again, two undo steps for nothing.
- **A value typed over a control** can be read: in the Porcelain and Slate looks the knob or the fader under the field showed
  through it, as a row's name did under the browser's.
- **Clips in a collapsed folder** move with the rest of a selection that is dragged along the song. They stayed behind, and
  went to the first track when the rest was dragged down a row; now a drag to another track says why it can't take them.
- **One notation:** places in the inspector read as the rulers count them ("13.1.1"), and lengths as the grid names them
  ("1/4 beat").
- **Menus:** every menu's items line up with its headings, and a track in one has its colour's dot, with its tick beside it
  where it is chosen, which a sidechain's menu didn't show.
- **Values of a hundred and more** read with three digits ("700 Hz", where it was "700.052 Hz"), and the room their decimals
  took went to the devices' pictures.
- **The Synth's wavetable pictures** keep at least 40 pixels for the wave in any window's dock; a laptop's squeezed them to
  15.

## The device editors' round of 2026-12-18

Every device's editor laid out on one frame, in the words producers use. Whether a person has tried each is in the
hand checks DUX1 to DUX110.

- **The device editors' shared frame:** cells a knob and a gap wide with the name and value in full under the knob; a
  choice shows by its count (buttons, a stepped knob or a list); a switch is a button that says its name; Main and More,
  or named views, in a header row, side by side where the editor is wide enough; the output's controls in a corner at
  the right; a control that does nothing as the device is set shows faint and still, with its tooltip and its menu; in
  the dock no name or value is cut.
- **The EQ on the frame:** band tabs with their shapes over a graph as wide as the editor, the Output and Phase beside
  it, and the selected band's row in one line under both, where a cut's Slope takes the Gain's place.
- **The Compressor:** its modes, Character and Duck's sidechain in the header; in Compress the curve beside the
  history, with Drive and the sidechain under More; Output and Auto Makeup in a corner every mode shares, faint where a
  mode doesn't use them.
- **The Filter:** its types as picture buttons in the header, drawn as the EQ draws its shapes; its response as wide
  as the editor; Slope, Character and Quality faint where they do nothing; the readout names Drive while the wheel
  turns over it.
- **A header too narrow for its items** takes another row, and a choice whose buttons don't fit, or views whose tabs
  don't, show as a list.
- **The Synth** in three views, Sound, Envelopes & LFOs, and Matrix & Voice, side by side where the editor is wide
  enough: an oscillator's table chosen beside its tabs, Octave as two buttons, the Level beside the Filter; an envelope
  or LFO no slot uses says "not used"; an LFO's Rate turns into its Note while Sync is on.
- **The instruments' shared blocks:** the Synth, the FM synth and the Sampler lay out their Filter, Envelope, LFO and
  Voice in one order, Slope beside Type and faint for the types without one, the curves named in full.
- **The Delay:** Character, Ping-Pong and a wide Freeze in the header; Time and Feedback large beside the echoes; the
  right side's time faint while Link is on; the band's Low Cut and High Cut at its ends; Transition under More; the
  readout says only the synced time in ms.
- **The Reverb:** Room, Plate, Hall and Impulse as tabs, each showing its map and every value its handles move; Width
  beside Decay and Size; Source and Choose Sound under the map in Impulse alone; the strip over the map says only the
  sound's name, the plate's held-back values or a sound shorter than the Decay.
- **The Sampler:** its modes and Reverse in the header; its sound drawn across Main with its name, its root key as a
  note chip that plays it and Find Root Key in its corner, then only the mode's own controls, the Amp, the Filter and
  the Level; Pitch, the Voice, the shapes, the Filter Envelope and the LFO under More.
- **The Drum Sampler:** its kit named in the header; the pads beside one pad's panel, its sound with the envelope's
  handles and every control a hit needs; the Filter, Sweep, Kit Level, Layers and the pad's own settings under More; a
  pad shows its sound's name without the kit's shared word ("Kick", not "808 Kick").
- **The Multiband:** its crossovers' picture over a table of its bands, a row each of Solo, Mode, Input, Attack,
  Release and Output as value strips, a new size of the frame's controls for dense tables, and the Master's row under
  it; a band's name opens the rest of that band in More; narrower than the table, a band at a time under tabs. Hears
  Mid turns the low and high bands' compressors off only while the master's compressor hears the mid band.
- **The Saturator:** its shapes drawn in the header; the curve and the wave in and out first, Drive large, Color and
  Tone under it, and the Band whole on the first screen with Output and Auto Gain; Quality under More.
- **Motion:** its modes and the LFO's Shape in the header; each mode's picture beside Rate (its Note while synced),
  Depth, Delay or Frequency and Sync, the mode's own controls under them, every value its dot moves on that screen.
- **The modulators' pop-out on the frame:** its pictures first, its choices by their count and each value under its
  control; a Rate reads as a count of Rate Type's length ("×1.00") unless Rate Type is Hertz; a breakpoint envelope's
  points edited in its picture alone, by mouse, typed value or keyboard; a random source's Type, which did nothing, is
  gone.
- **The FM synth** in three views, Operators, Voice & Pitch Envelope, and Filter & LFO: the algorithm beside a table of
  the four operators' Level, Ratio and Fine, and the selected operator's envelope, tone, pitch, scaling and curves,
  faint and still while it is off; a switch for the filter's envelope; nothing cut at a third of the dock.
- **The Limiter:** Gain and Ceiling large with Release beside them under the meters; the meters named in full (Input,
  Reduction, Output), each with its peak held a second, reset by a click or Return and read by screen readers; the
  history as wide as the editor, its numbers inside it and apart, as in the Compressor's history.
- **Age:** its parts in the order the sound goes through them, Wobble, Drive, Noise, Stereo and Tone (the band's switch,
  with Low Cut and High Cut); the pitch a strip under the record where room is short and beside it where wide; the
  band's own picture gone.
- **Time:** Engage in the header, as wide as a large knob; with the Tape Stop's Sync on, the Stop's cell shows its Note.
- **The Vocoder:** its carrier as four buttons in the header with the track picker beside them, faint unless Track; the
  bands' picture first, then Pitch (faint but for the Buzz), Formant, Unvoiced and Output, one part that stays whole on
  a page of its own in a narrow dock; Range and Response under More, beside Main from 1192 pixels wide; the picture
  says of the carrier only what the header doesn't.
- **Stereo:** its five switches as one row of named buttons in the header, the image taking the width, and the bar
  under it named Phase, from -1 to +1.
- **The Tuner:** the dial is the whole editor, its note as large as its height allows; the Reference is a field in the
  header that takes a frequency or a note, beside Mute.
- **The gallery** shows the value strips, one way and both ways, plain and named, in the knob's states.
- **The EQ's Dynamic switch** is faint and still on a cut or a notch, its menu still there.
- **One word for each idea** across the editors (Input, Output, Drive, Width, Low Cut and High Cut, Hold, Look-Ahead),
  the Multiband's labels made plain (Band Mix, Slow Release, Release Curve, Hears Mid), the FM's Pitch Envelope, Start
  Phase and Key Scale, the Drum Sampler's Sample Mode, Layer Mode, Pad Velocity and Filter Velocity, and the Vocoder's
  Band Width and Brightness; Time's picture writes each value as its control does, and a count's tooltip says it whole
  ("From 2 to 64").
- **Names for what shows alone:** a part on a tab or a page is named by a word for what it holds, never its first
  knob's name, and a page that holds tabs by a word for all of them, never one of its tabs' names, down to the dock's
  least height (Motion's Controls page over its Sweep and Tone tabs); no two parts of one mode share a name for a screen
  reader. Motion's own knobs stand each under one of its sweep's, and the Phaser's picture draws its reach above its
  frequencies' numbers.
- **The Drum Sampler's empty layers** say "Empty", whole at every width and to a screen reader, with how to fill one in
  their tooltip.
- **Every value set by hand is a named undo step:** one set outside a step asserts instead of falling into the step made
  last; a plug-in's own grab while the song plays is a "Record Automation" step of its own, playback starting's
  punch-ins share one, and a control that joined another's gesture goes on in a step of its own once that one ends (the
  wheel on a knob past a curve's run of arrow presses).
- **Phazite opens maximized** the first time it starts, and a window closed maximized on another screen opens there.
- **Fewer tabs, and none used as a switch:** More is a button lit while it shows, with a fold's chevron; a part's
  on/off switch stands at the end of its tabs' row, never in a tab; the pages bar's overflow is a "…" button, the page
  shown always a lit tab; the views' tabs go where every view shows; a column too tall for its room shows its parts side
  by side or in rows before it shows tabs, and on a page a column takes pages of its own instead of tabs, so that from
  the dock up no editor shows more than two rows of tabs; the Level stands beside the Synth's Filter's last row, its
  response taking the height.
- **The Synth's oscillators:** each as wide as its one row of controls (Position, Pitch over Fine, Warp over its
  amount, Level), its table drawn larger as a surface of slices on the graphs' dark inlay, the depth its position, each
  slice the wave it plays there and the one it plays lit; the table's name centred in a strip inside the drawing, with
  arrows at its ends that step through the factory tables; the FM's algorithm arrows the same button.
- **The Synth's Sub and Noise:** Sub's shape as four wave pictures beside its Octave, the two levels in one column;
  Noise gets Color, from dark (a low-pass down to 300 Hz) through white (exactly the noise before) to bright (a
  high-pass up to 4 kHz), half the level it takes made up and as loud at every Quality, and a target of the matrix.
- **The on/off switch as the power symbol on a key:** every on/off switch, a track's mute and solo too, is a small key
  with the power symbol, filled in the playing green while on, deep enough to read 3:1 from it off in brightness, and
  soloed in the solo colour with a ring round it; on a track as large as the arm's light beside it, `Space::xs` clear of
  what is round it everywhere, while the whole switch takes clicks.
- **One rule for switches and choices:** the power key switches a thing that sounds in or out (a stage, or a source with
  its own controls), and an option is a named lit button: the EQ's band and a drum pad's filter take keys, a drum pad's
  and a Multiband band's Mute and Solo one key each (click mutes, right-click solos), a clip's or notes' Muted a key in
  the inspector's title, the Saturator's Band a button over Listen, Export's Loudness a Normalize tick box. A choice
  whose options each have a fixed picture of their sound shows the pictures, as buttons where they fit (the LFOs' shapes
  in the dock, the EQ's types in a wider dock) and else as a list that draws each picture before
  its name (the instruments' filter types, the modulator's waves, a clip's fade shapes); a scale of four or more steps
  is a stepped knob (the LFO's Note, Time's Loop, Speed, Slice and Every, the Vocoder's Bands, the Sampler's slice
  Division); the Drum Sampler's Sample Mode is Trigger and Gate.
- **The owner's notes on the pictures** (2026-12-21): a choice of pictures without names sits on the display it changes,
  not in the header (the Filter's types on its response, the Saturator's shapes on its curve, Motion's waves at its LFO
  strip's left end); the Saturator's curve stays over its wave at every size and the Band's spectrum takes the width;
  the Multiband's Main is the band's compression curve and Monitor, square at the left in the default dock with the band
  tabs, that band's row and Monitor beside it, its crossovers in More, and a band's name selects it where it is; every
  filter graph's dot sits on its curve at the cutoff, Sample & Hold draws the hold's response up to its cutoff and the
  band above it that folds back, and the Filter's spectra are named In and Out; the Vocoder draws its bands at rest; the
  Synth's wavetable name floats over its drawing, which the filter's response lines up with.
- **Both axes on every frequency graph** (2026-12-21): the EQ, the Filter, the synths' filter, Motion, the Multiband's
  bands, the Saturator's band and the Vocoder number their frequencies (50 to 10k in the 1-2-5 series, "Hz" at the end)
  and their levels (0 first, every 6 dB on the EQ and 12 dB elsewhere, "dB" after the top number), one scale each; the
  Vocoder's bands at rest stand on its lights' scale, its columns above the numbers.
- **The synths' filter shows its readout under the pointer** (2026-12-21), at its top right, while the pointer is over
  it or its dot is dragged, the numbers it meets giving way meanwhile; where a level number wouldn't fit between two
  lines, the lines and numbers come every second step.
- **Every on/off switch at its row's right end** (2026-12-21), after the name, a list's switches in one column: the
  Devices view's effects (an instrument's icon in that place), a container's devices and chain cards, a modulator's
  title, an EQ band's, a drum pad's name row, the Multiband's bands, the FM's operators and the inspector's track row.
- **The device's controls in the lower panel's tab row** (2026-12-21): in the Devices view the shown device's modes,
  views, settings and More sit in the tab row, right of a line that carries the chain column's edge up through it, with
  a mark on it beside the device shown, and its editor takes the row the header had; the track's name stands at the
  row's right end; a narrow row turns its views and choices into lists before anything goes into "…", and nothing is
  drawn cut.
- **The screens made to agree** (2026-12-21), after a review of them side by side: every graph's numbers on a patch of its
  ground, over its fills, where they read at 1.8:1; the piano roll's drum rows named as the pads are; a return's send
  knobs in one row across the mixer, over the Out buttons; a selected strip's name washed in its track's colour, as its
  header is, with no outline; the Multiband's Mode says Compress in place of On, and beside its table More picks no band
  and shows no Mode a second time; an instrument's Level at the editor's right end while its views show side by side
  and leave it room, and one line under the tabs of the views that show; the EQ's and the Multiband's bands' controls in
  their bands' colours; a chord too narrow for its name a plain block; and no row of the browser saying again what the row
  over it says.

## The UI round of 2026-12-16 to 18

The owner's notes after the three looks, and a design audit's shortlist. Whether a person has tried each is in the
hand checks UR1 to UR51.

- **The velocity lane folds by its edge** (2026-12-18): its fold chevron, a second arrow over the lane chooser's, is
  gone. The line over the lane sizes it, folds it to the thin row when dragged below its smallest height and opens it
  when dragged up from the row; Fold the Lane, last in the chooser's menu and in the command palette, folds and opens it
  too, and a lane chosen from a folded row opens it. The chooser sits on the lane's top row, so an open lane's smallest
  height is 32 pixels again, from 40.
- **S5.12 The audio clip editor zooms and scrolls** (2026-12-17): Ctrl and the wheel zoom about the pointer from the
  whole file down to single samples, the wheel and the overview scroll, Follow follows the playhead, and the view stays
  where it was put across edits; with Snap on, drags snap to the clip's edges, warp markers and hits, and a warp
  marker's drag says where it is and how the audio either side is stretched. Zoomed in closer than its levels, a
  waveform shows the file's samples, read in the background, in the playlist too (known bug 224). Every editor's ruler
  says where it is at every zoom (beats, then sixteenths, and the bar under its left edge kept there), and zooming
  about the pointer no longer drifts over many notches.
- **Rounded corners at 125 %:** a panel's rounded corners meet what it holds on whole pixels, with no line of its
  straight edge past them, in a window whose size isn't a multiple of 1.25 too; the light Porcelain panels' shadow
  shows in their corners.
- **The wheel stays with what it began moving:** scrolling the mixer, the Devices view or a list past a knob, a fader,
  a number field, a graph's handle or the drum pads no longer turns them and stops the scroll; a turn begun on a
  control still turns it.
- **The piano roll's lanes** (velocity and controllers) are on the note grid's ground, with the clips' shading and the
  bar lines, instead of the panel's colour.
- **Porcelain's last Classic parts:** its own settings card, title bar panel switches, settings icon, fader groove,
  tick boxes and radios; its dark buttons lose the hard dark band at their foot; Slate cuts the device editors' own
  shapes squarer.
- **The arm and track switches as one family:** one size, a ring while off and a solid disc while lit, with no black or
  white edge.
- **Contrast:** the Add track row's keyboard focus, high contrast's switches that are on (solid yellow with black ink)
  and Classic light's focused filter chip all read at 3:1.
- **A track's colour is one mark:** neutral headers with a slim capsule of the track's colour, folder rails as
  capsules, the selected track a soft wash of its colour with no outline, the lower panel's tab row naming its track
  instead of the Devices view's colour bar, and capsules in the mixer and the inspector.
- **Porcelain is the default look:** a first start, and settings with no look saved, open in Porcelain, dark by
  default; high contrast stays drawn the Classic way.
- **Porcelain and Slate cost what Classic does to draw:** their whole window costs 1.00 to 1.09 times Classic's (1.13
  to 1.28 before): keys, tiles, fields and thumbs are rounded rectangles Direct2D draws as they are, the light panels'
  shadows plain images, and the keys' feet and crowns and the empty slots' dashes pictures kept on the window's
  pixels at every scale; Porcelain's keys' corners are quarter circles, within a tenth of a pixel of the continuous
  ones.
- **A track's header paints less while the song plays:** its level strip paints its own ground, so a level's repaint
  is the strip alone, and its colour marks are rounded rectangles rather than paths; under a folder's tracks the
  row's line no longer crosses its rail, and closes it under its last track.
- **Corners in a panel's corner:** in Porcelain a tab's wash and focus ring, and a key or a field, in a panel's corner
  run parallel with its rounded corner (the card's corner less the gap); Classic and Slate are as they were.
- **The piano roll's lanes on the editor's canvas:** the velocity and controller lanes and the column under the keys
  beside them are the editor's canvas, apart from the panel; the lane's chooser is a list with its own arrow under a
  bare fold chevron, its name never squeezed; in the light modes the lanes' marks in a pale track colour are deepened
  to read 3:1. The devices' sidechain list is drawn as every list is.
- **The lower panel shows one track:** the piano roll's (or the audio clip editor's) track and the Devices view's
  channel are always one, which the tab row names: a device, a strip or a header of another track selected moves the
  clip editor too, and an Undo, a Redo, a clip moved or deleted and a project opened leave them on one track.
- **Mixer strips nest in the panel:** a strip's colour runs across its top, centred, and in Porcelain and Slate its
  corners, and the master's, are the panel's less the gap between them.

## Three looks, the fifth step: the gallery by look and a gate on frame times (2026-12-13)

The last step of the three looks. Whether a person has seen the gallery by look is in the hand check TH22.

- **The gallery by look:** every control on the gallery's Controls page says what it is for, as the window's do, so each
  look draws it as the window does; the lamps, the add slots, the browser's filters, the status bar's lit switch, the
  transport's display and the panels' plates are there too, drawn by the window's own code, and the gallery's own check
  fails when a control says nothing.
- **Focus on lamps, slots and the status bar:** a track's arm, mute and solo lights, the empty slots where things are
  added and the status bar's switches show the keyboard's focus in every look, as every other control does; a
  click on them doesn't take it.
- **A gate on frame times:** a nightly check that a frame of the window in Porcelain or Slate costs no more than twice
  what it measured against Classic's (scrolling as much as Classic, the whole window 14 to 32 % more).
- **Merging:** a merge from a computer whose song file had its master track's ID damaged no longer puts the master
  among the tracks; a track there holding the master's ID gets one of its own. Putting back a track's line from a
  version whose master had that track's ID no longer touches the master.

## Three looks, the fourth step: Slate (2026-12-13)

Look: Slate now draws its own. Whether a person has seen it is in the hand checks TH18 to TH21.

- **Slate:** panels of matte slate cut square and parted by fine lines, stone keys for what changes the music,
  engraved marks for the workspace's tools, and fern for what plays and where to add; in dark and light.
- **Light from within:** what is on is lit amber (ochre in light), its face tinted and rimmed; in dark a lit key
  blooms and a lamp glows, always inside the control and fading out before its edge, and every on state reads at 3:1
  without it, measured by a test.
- **The grid:** in Slate the playlist's lines step down evenly in strength from bar to beat to step.
- **Quitting:** Phazite no longer crashes, now and then, as it quits while the library is still being read.

## Three looks, the third step: Porcelain (2026-12-13)

Look: Porcelain now draws its own. Whether a person has seen it is in the hand checks TH15 to TH17.

- **Porcelain:** a grey table with matte plates on it, thin flat tiles for what changes the music, etched marks for
  the workspace's tools, a dashed slot for an add, a glaze with a rim for on, fields in the shade of what they sit
  on, and knobs with a solid body; in dark and light. Drawn from outlines and pictures kept between paints, so that
  a paint builds nothing new.
- **On reads at 3:1:** every switch, chosen option, filter chip and lamp that is on differs from itself off by at least
  3:1 in Classic and Porcelain, dark and light, measured by a test; Classic's dark switches and set chips got a brighter
  blue edge. High contrast's switches fall short and wait for a decision (the backlog).
- **Fixes from CI:** the material settings build on GCC, and a test of the Limiter's key line no longer depends on how
  a line's edge blends.

## Three looks, the second step: the look apart from its mode (2026-12-12)

Nothing looked new yet: Porcelain and Slate draw as Classic until their own steps. Whether a person has seen each part
is in the hand checks TH9 to TH14.

- **A look and a mode:** Look (Classic, Porcelain, Slate) and Mode (dark, light, high contrast, Follow System) are two
  settings, in the settings' Appearance group and the gear's menu. High contrast always draws the Classic way, and the
  chosen look comes back when it goes.
- **Surfaces by material, buttons by intent:** every surface asks one function for its material (a panel's plate, a
  key, what is lit and its ink, a field, a lamp, a slot, a knob's body), and every button says what a click does (act,
  toggle, pick, open, add), so that the next two looks change one place each, not the window's components.
- **Track colours by key:** a track's, a section's and a branch's colour is one of eight, saved by its name, and each
  look draws it in its own hue; a DAWproject's colours take the nearest of the eight, and an export writes Classic's.
- **One border for every mark:** tick boxes and radios share one edge and fill, a chosen radio shows by its dot; the
  record sign, a muted track's ring and a device's power switch read at least 3:1 on every track colour.
- **Labels that fit:** a device graph's labels never meet or leave the graph (the Compressor's and the Multiband's
  curves, the EQ's frequencies and gains), "LMH Delay" shows whole, a drum pad's name wraps, and every text is one of
  the four sizes.
- **Fixes from CI:** a JSON file (a preset, a theme file) with a minus sign that no digit follows is refused before
  JUCE's reader can read past its end (JUCE workaround W74); two tests that failed on loaded runners wait for what they
  check.

## Three looks, the first step: one structure in the Classic look (2026-12-12)

The owner asked for three looks on one structure: Classic (today's colours, corners and outlines), Porcelain and Slate.
This step is the structure, in Classic; whether a person has seen each part is in the hand checks TH1 to TH8.

- **What a click changes says how its control looks:** every tab is one drawing, its name bare and the one in front
  bright with a line on the side that faces what it shows (the accent's on the editor the keys act on); every choice
  is one control, its options touching in one frame with the one in effect on a chip; a device's modes are a choice.
  The EQ's bands are one row of numbered dots; a list where one is chosen has round marks.
- **Knobs keep their marks in lanes:** the Synth's own modulation is a solid ring inside a knob's arcs, Phazite's
  modulators' ring outside them, so where a ring is says whose it is; small knobs (a send's) keep a pointer that reads.
- **Four text sizes and one display:** text is 12, 14, 17 or 24 pixels; the tempo, the time signature and the
  playhead's place and time are one box of readouts at the title size; the empty song's title is in a serif,
  Newsreader, Phazite's voice.
- **The history's icon, no branch in the status bar:** the Versions view's icon is a clock turning back, and branches
  are picked in the Versions view or the command search.

## The window's polish of 2026-12-10

The owner asked for the fixes of an audit of the window's design, the device editors left for a redesign of their own.
Whether a person has seen each is in the hand checks UP1 to UP9.

- **Switches and choices look different:** a switch that is on (Snap, Loop, the metronome, the computer keyboard, Low
  Latency, a mixer's Bus) is washed in blue in a thin blue edge with a blue icon, as VS Code's Modern themes draw a
  toggled option; the chosen tool and the main buttons stay filled.
- **Whose devices show below tells at a glance:** a selected track's header is outlined, and the one the lower panel
  shows more thinly; the headers' tint is stronger, so that the eight track colours stay apart there, sky blue and
  blue too.
- **The arm switch is the record sign while off,** no longer the same hollow ring as a muted track's light.
- **The mixer says nothing twice:** a bus's strip lost its "Bus: mixes its tracks" line beside its Bus switch, and a
  send says the return's name on one line, without an arrow; a button one line tall keeps its text on one line.
- **Quieter clip marks, a labelled master, a clearer Collapse All:** a clip's link and tempo marks sit on its own
  fill; a speaker comes before the master's meter, which has an outline in the light theme; Collapse All folds onto a
  line rather than looking like a close button.

## The known bugs' round of 2026-12-09

The owner asked for the known bugs that matter to a user and need no answer of theirs to be fixed. Each has a test
that failed before its fix; a line names the bug's number in [known-bugs.md](known-bugs.md).

- **191 A plug-in's load under AddressSanitizer on Linux:** no run of CI's `linux-asan` has shown it since Phazite
  started its helpers itself with `posix_spawn` (2026-12-01), so its entry is closed.
- **212 A plug-in that didn't load says why, and reloads:** a plug-in that is installed but whose load failed (it timed
  out, crashed or refused) is no longer shown as missing; its slot and the Project view say it didn't load and why,
  and Reload tries it again.
- **220 Plug-ins given large states together aren't ended as hung:** a helper given several states at once has its
  full minute for each, from when it starts on that one, so a project with many heavy instances of one plug-in opens
  whole.
- **221 An export keeps its own rate while live playback changes:** a plug-in an export plays stays at the export's
  rate and block size to its end even if the audio device changes meanwhile, and plays live at the device's rate once
  the last render lets go of it (a count of the renders that hold it, `SandboxedInstance::prepareToRender()`).
- **265 A plug-in removed right after a change comes back with it:** an answer a plug-in gave before its last change is
  asked again rather than stored, and removing, replacing, ungrouping or moving a plug-in into a chain waits for the
  plug-ins' states first, as Delete does, so Undo brings it back as it played.
- **274 A test's plug-in left a change for the next test:** the tests' stand-in plug-in delivers the plug-in list's
  change before it goes, so a later test no longer sees a change to devices it didn't make.
- **254 A cancelled first save's copy left the close waiting:** Cancel, Escape or a quit during the copy of an untitled
  project's first save ends the save as not saved, so the close that asked for it ends as at Cancel and the project
  stays open; a quit as Windows ends its session goes on ending it.
- **255 A second close of the same project asked again:** a close asked for while another close of that project is
  under way, or one that went on to the project open now, joins it: one question, and its answer goes to both.
- **276 Paths spelled with short 8.3 names, or through a link, were taken for other places:** every path that comes in
  (the temporary folder, the app's folders, a dialog's answer, a drop, a project as it opens, the home folder) is
  spelled as the file system spells it, once, where it comes in (`getRealPath()`, `src/song/base/RealPath.h`); a path
  of 260 characters or more keeps Windows' long form, which opens it.
- **277 A project on a network share lost its audio's length, and its presets their sounds:** paths within the
  project's or the home folder are read wherever that folder is, a pack's instrument keeps its pack's form, and Save
  Preset takes the project's own sounds. A full path to a share in a file is still refused.
- **279 A JUCE assertion in the library's walk:** a root's real path comes from the file system, never from
  `juce::File::getLinkedTarget()`'s fallback through COM on the walk's thread.
- **266 XML from outside is checked before JUCE reads it:** every reader of XML that comes from outside (a plug-in's
  state, in the app and in its helper; a keymap; a scan's answers; the settings' texts; a dragged description) goes
  through one function that refuses a text with a character reference left open or a document type, which JUCE's
  reader read past the end of (`devices::parseOutsideXml()`); the helper gives a VST3 a state only as JUCE's writer
  writes it, each of its two parts where it has it; the architecture check counts JUCE's readers named anywhere else
  (`juce-xml-reads`).
- **268 Texts that aren't UTF-8 are read as they are held:** what writes or compares a text's bytes takes them as the
  text holds them, never by the count its characters would need, which is larger for bytes that aren't UTF-8 and read
  past the text.
- **223 A clip's render is never absent as a newer one replaces it:** a render made a second time takes its place in
  one step, and an export waits for a render the background threads are already making instead of making it again.
- **272 Clean Up and the links in the Audio folder:** Clean Up looks through the Audio and Generated folders without
  going through a link in them, and compares real paths both ways, so a sound the song plays is never offered under
  another name.
- **235 Notes and audio on one track:** a DAWproject's track that holds both comes in as two tracks, its notes on one
  and its audio on one beside it named `<name> (audio)`, with the same colour, fader, pan and mute; a clip goes on a
  track only where the track can hold it; a take whose track was given notes while it recorded goes on a new
  `<name> (audio)` track below it, in the track's colour and in the Record step, and the takes after a jump join it;
  a track armed and then given notes keeps its arm switch until it is turned off; and Consolidate keeps both kinds on
  a track that holds both.
- **278 A track named "(bounce)":** where a DAWproject kept the ids Phazite's export gave, each track's id tells
  whether it is a bounce, renamed or not, so a track of the user's named "X (bounce)" comes back; the names decide
  only for a track whose id another DAW gave.
- **273 The Sampler's editor at a third of the dock:** every control shows whole in every mode: a part's controls
  narrow, lists first, and wrap into more rows where their knobs don't fit side by side, and a column whose parts then
  don't fit shows them under tabs. A grid wraps only where its part makes room for the rows
  (`ParameterControls::wrapWhereNarrow()`), and a test now checks every built-in editor's pages and tabs at the
  default dock (it found the Drum Sampler's Solo cut there, now whole) and lists what is still cut at a third (known
  bug 282).
- **280 closed, not a bug:** the song it described can't be made: a sidechain that would close a loop is refused by
  the picker, taken away by the routing change that would close it and dropped as a file opens, and a freeze stops
  before the first device that listens to a sidechain (a test built the case through the model: the sidechain never
  stayed, and the frozen track's sound reached its output).

## The round of 2026-12-07

The owner's round of roadmap steps and of what the model still held of JUCE's trees.

- **S7.11: Render Ahead, on by default** (2026-12-09): the tracks nobody is playing are played a little ahead of the
  audio device on the worker threads, so that a busy song plays at a short buffer without dropouts; a switch in the
  Audio settings turns it off, for the stage. A track plays at once by itself while live MIDI or the computer keyboard
  goes to it (the selected instrument track), while it holds a note played live, while it is armed, monitored or has
  a live input, and for 2 seconds after a value of it was set by hand (a knob, a typed value, MIDI learn, automation
  written by touch, an undo, a container's or a chain's control, a plug-in's knob turned in its window); only the first
  turn of a knob on a track nobody plays comes late, by about 70 ms at most at a buffer of 256 samples. Faders, pans,
  mutes, solos and sends always answer at once. On the song of 100 tracks with a synth played live, at 128 samples on
  four threads, no block of 7,500 ran over its length with it on, against 5 to 9 with it off. Known bug 281 fixed.
- **S7.11 (part A): render-ahead in the engine, off** (2026-12-09): with `Engine::setRenderAhead()` on, the worker
  threads play the devices of the tracks nobody plays live between the audio device's blocks, up to about 40 ms ahead,
  and a block takes what they made; faders, pans, mutes, solos and sends stay at the block's time. The sound is the
  same to the bit on and off but for what the design names (a free LFO's phase, a track started again with a crossfade
  where a tempo change or a loop lands on what was made). On the song of 100 tracks at 128 samples on four threads,
  blocks asked for at their times took 4 % of their length on average instead of 57 %, and none of 7,500 ran over
  (off: 6 to 8); back to back, as an export plays, it costs about 4 points more, so renders play with it off, where it
  costs nothing. What a user gets: nothing yet; part B gives the setting and makes a played track live by itself.
- **S7.2 (part): the Saturator 38 % cheaper, and the Synth's control step half as dear** (2026-12-09): the Saturator
  plays one shape alone in passes over runs of samples, and copies its controls through a stretch where nothing moves;
  the Synth's control step keeps what it worked out (the cutoff, the filter's coefficients, the pitch, the pan) where
  nothing it comes from moved, and a 24 dB filter's two sections share one tangent. Both play the same to the bit. What
  a user gets: more of them before a block runs late; in the song of 100 tracks the Saturator costs about a third less,
  the Synth, whose patches there move what a step works out, about 2 % less.
- **S7.2 (part): the plan's strips placed by depth** (2026-12-09): the engine's threads take the strips that take
  nothing in first, then those that take in only those, the master last; each strip adds up what it takes in in the
  order it did, so the sound is the same to the bit. No change measured on the song of 100 tracks, whose returns
  already came after every track. A depth's longest strips first, and a floor of Phazite's own for the FM synth, were
  built, measured and not kept. What a user gets: nothing changes yet; it is the order a later scheduler starts from.
- **S7.2 (part): the Compressor 38 % cheaper** (2026-12-09): the device that took 23 % of the song of 100 tracks'
  time works out its filters' and followers' coefficients only when what they come from moves, plays its samples in
  passes over stretches of 64, and skips the drive's steps where there is no drive; its conversions between gains and
  decibels use fast maths of Phazite's own (`src/devices/dsp/FastMath.h`), within 1.2e-5 dB. What a user gets: more
  compressors before a block runs late; the sound is the same within the golden renders' 0.05 dB.
- **S7.2 (part): the scheduler measured** (2026-12-08): a benchmark plays the engine's blocks as an audio device asks
  for them, each at its time on a thread at the workers' priority, and counts the blocks that ran over (the song of
  100 tracks, and a key track that 40 others duck to). A scheduler that takes a strip only once what it takes in is
  done was built and measured against the engine's on a quiet PC, and left out: 4 to 12 % slower, with twice the
  blocks over their length on four threads ([performance.md](performance.md)). What a user gets: nothing changes.
  The Reverb's Impulse space, measured on the quiet PC too, takes 4.1 to 4.3 % of a core for a 4 s response. The
  owner set the step's check: 100 busy tracks at 128 samples on eight threads and at 512 on four, with no block over
  its length; not met yet. A benchmark shows where the 100 tracks' time goes: 97 % in the devices.
- **One word for one thing, in the shell, the browser, the project view and the app** (2026-12-08): the rest of
  the strings table says a thing one way too. What a user reads changed: "Minimize", "Maximize", "license"
  and "canceled" in American spelling; the question after a crash answers with **Restore Changes**, **Discard
  Changes** and **Open Last Saved Version**; a command or a menu named in a sentence is the command's own name
  ("Low Latency", "Scan for Plug-ins", "Add > Add Track"), so a renamed command renames it there; Bluetooth's
  delay is "150 to 250 ms" in every place; a file Phazite couldn't write says the reason last, after
  its own sentence; the Swap bar's title is no longer in capitals (a user's own names were put in capitals with
  it); the settings' sizes read "125%". An error and the question after it are two paragraphs
  (`text::joinParagraphs()`). The window no longer reads a shown text back in these folders: the settings'
  groups are values of their own (a MIDI input named "MIDI Inputs" was hidden by the comparison), the lessons
  take the form of a step's first words from the text, and the browser's model reports that no plug-ins were
  found as a fact. The catalogue's reader's problems, which no window shows, are literals in one marked block.
- **One word for one thing, in the devices, the mixer, the time line and the versions** (2026-12-08): the strings
  table says a thing one way there now, by rules written down (`resources/strings/README.md`, "Terms"). What a
  user reads changed: American spelling throughout ("Color", "Center", "gray"); **Delete** for what is
  selected on a lane and deleted (a warp marker, a key change, a slice, the tempo changes), **Remove** for what
  comes off its holder; the Stereo device's "Gain" is "Output", the synth's modulation target "Volume" is
  "Level", the Note Follower's "Spread" is "Range"; "One-Shot", "Follow Tempo", "1 bar" and "1/2T"
  spelled one way; lists read "A, B and C" and counts "1 track"; plug-ins without a maker's name are under
  "Other", last. What is saved keeps its names. Units live in one place, a text said twice has one entry, and
  the window asks the model for a fact where it compared or cut a shown text (an automatic save, a mixer's own
  control, a kit's name). Found on the way and fixed: Source Control's list of changes split a line at every
  comma, so a device named "Drums, Left and Right" was three changes.
- **A4: no text a user reads is left in C++ outside the strings table** (2026-12-08): the last of it, the services'
  (the browser's places, messages and details, the library's sound types, the plug-ins' and the packs' installs)
  and the main window's (its menus' titles, its title, its notices), is in `services.json` and `app.json`, and the
  rule that counts such literals (`user-text`) is at 0 with every other budget. What a user reads changed in one
  family: what the unpacker says of an archive it refuses was a fragment after "Phazite didn't install X:", and is
  a sentence of its own now ("Phazite didn't install X. The archive can't be read."). The window
  asks the library whether a sound is a loop and for its tempo, where it read the words "Loop" and "BPM" off the
  sound's tags; a place's key in the browser is an ID of its own, the same as was saved, and its name a text.
- **Sound packs from the catalogue** (2026-12-08): seven free packs in the public domain (an upright piano, a
  classical guitar, an electric guitar, two basses, a double bass, bowed strings as a synth, a guitar banjo) on
  **Get More Plug-ins and Sound Packs...**, each installed, updated and removed from its row as Phazite's own packs
  are: pinned by size and SHA-256, unpacked by the unpacker that trusts nothing, moved into `Packs/<name>` with
  Phazite's own record, cancellable while it downloads or unpacks from every row and the card; Remove refused while
  the open project plays the pack; an update whose old version the recycle bin refuses keeps it whole in
  `Packs (work)`, which the browser never lists or finds; what a stopped run left there is tidied at start. The
  page's Sound Packs filter opens from **Get More Sound Packs...** under Sounds and **More sound packs...** on the
  Welcome window; a pack's programs are listed and its recordings never; the Project view offers a missing one. A
  pack's card comes back, with its download and the presets that wait for it, after another card took its place. A
  pack downloads wherever it has a way to (the tests' packs have a stand-in for the web, which the builds that
  can't use the web refused: the piano's tests failed on Linux for it). A pack folder without Phazite's record,
  as an earlier build left Phazite Sounds, shows as not installed, and Download replaces it.
- **A4 (part): the project session's, the plug-in window's and the update check's text in the table**
  (2026-12-08): the questions and notices of opening, saving, restoring and backing up a project, the plug-in
  window's menu and titles, and what the update check says are in the strings table (`app.json`, `services.json`;
  `user-text` 428 to 275). Sentences the code glued from pieces are one text each, with plurals where a count
  chose the words. Nothing a user reads changed. Left of A4: the rest of the services' texts and the
  main window's.
- **A4 (part): the shell's, the browser's and the project view's text in the table** (2026-12-08): every text a
  user reads in `src/ui/shell`, `src/ui/browser` and `src/ui/project` is in the strings table (`ui-shell.json`,
  `ui-browser.json`, `ui-project.json`), and the rule counts none left there (`user-text` 1425 to 428). What a
  user reads changed in three lists, which are joined with "and" now as every other list is: the devices that
  delay the song (in the settings and the status bar, cut after three with "and N more"), the stems an export
  names, and a new project's outline. The browser's "Get More Plug-ins..." row and the activity bar's Settings
  item take their names from the commands they run, and a lesson's steps are checked to name commands that exist.
- **A4 (part): the model's, the engine's, the sandbox's and the helper's text in the table** (2026-12-08): every text
  a user reads in `src/song`, `src/engine`, `src/sandbox` and `src/host` is in the strings table (the `song-*`
  areas, `sandbox.json`, `host.json`), and the rule counts none left there (`user-text` 2759 to 1425). Two things a
  user reads changed: a bounce that fails is titled by a text of its own, where the old title was made by replacing
  a word inside the bounce's title and so also changed a version's name that held the word; and a DAWproject from
  another program keeps a track whose name ends in " (bounce)", which the import dropped whoever wrote the file.
  The model now tells the window three things it compared shown texts for (a mixer's control, an automatic save,
  the short reason a branch can't be switched to), and a new chain's number is found without reading the names'
  digits, the same numbers as before.
- **4.10: the Grand Piano and its pack** (2026-12-08): the Grand Piano preset plays Phazite Grand Piano (226
  public-domain recordings and a CC0 SFZ, 77 MB), a pack that picking the preset from the browser, a strip, the
  playlist, Swap or a device's Presets menu offers to download on a card the size of its question. Once the pack is
  in, the preset goes where it was picked as one undo step, and only then counts as used. A project whose pack is
  missing says so once, and the Project view offers the pack. Packs list as folders under Sounds, their instruments'
  recordings never among the sounds. The instrument's view shows what it keeps in memory and what its files take on
  disk, the notes cut short and the recordings that couldn't be read. The pack is released in the sounds' repository
  (`grand-piano-v1`, with the recipe that makes it from its source), so the download works, and step 4.10 is done.
- **The model keeps no `juce::ValueTree`** (2026-12-08): the last of JUCE's trees are out of the model, the engine,
  the sandbox and the devices, and a rule of the architecture check keeps them out (`song-juce-trees`, at none).
  The elements a merge and a clash still work on are the model's own tree, the versions' records are written by a
  plain writer of the same bytes, and the tests keep their trees in one place (`tests/TreeForm.h`). Nothing a user
  sees changed: the golden files are as they were, and a merge's and an apply's random cases are pinned in
  `tests/golden/versions/`.
- **The versions' differences worked out of the songs' values** (2026-12-07): the changes list, the badge and a
  version's own message compare the song's state with its version's, the parts no edit touched passed over unread,
  no tree made of either song: the whole song's comparison takes 1.5 ms where it took 65 ms as trees, and 0.2 ms
  against the state its version was saved from.
- **A version's pieces cut from the song's values** (2026-12-07): a version's pieces are cut from the song's values as
  its writers write them, with no tree between, a clip unchanged since the history's last split given its pieces again
  unwritten, and a version's own record written and read as values. The pieces are byte for byte what they were (the
  first writer is kept in the tests to compare with at every split). A song of 100 tracks is cut in 25 ms where a tree
  written and cut took 58 ms, and in 3.7 ms after one note added where it took 53 ms.
- **The versions keep no `juce::ValueTree`** (2026-12-08): a version read is a state, or its Document where it is read
  in part; the baselines and Compare are states; a merge's clashes, its choosers and the merge waiting work on the
  model's own tree; the differences of two trees moved to the tests as a reference, and the tests' trees reach the
  model through `tests/TreeForm.h`. A merge, its list and a merge waiting read again now refuse a version whose song
  is no song, where they went on with whatever element it was.
- **A merge takes three songs' values and gives the merged song's values** (2026-12-07): `mergeSongs()` writes the
  three songs through the song's own writers into the model's own tree (`ElementTree`, no `juce::ValueTree`), merges
  them as before and reads the result with the song's readers; the list of what clashes is worked out without
  reading a song (`findMergeClashes()`), each side written once, off the message thread. Every merge in the tests is
  compared with the tree merge it replaces, kept frozen in the tests, and the raw merged tree is checked before
  anything reads it; a difference fails its test case in every build type, a version applied likewise. What a merge
  does is unchanged. Listing a merge costs more until the versions keep no trees
  ([performance.md](performance.md)); the clashes, the choosers and the merge waiting still hold trees.
- **A version applied to the open song as values** (2026-12-07): a version restored, a track's line restored, Discard
  All Changes, Take the Newer Versions, a branch switched to, a version opened and an automatic save brought back make
  the song like the version's state, read on the history's thread, with what couldn't be read of a damaged version kept
  beside it as stand-ins; no tree of either song. A whole song restored beside two full drum samplers makes 2,910
  allocations where it made 22,928. In the tests every apply is compared with the tree form it replaced, area by area,
  with its Undo and Redo, and a damaged version's against the tree the store joins.
- **Free plug-ins installed from inside Phazite** (2026-12-07): **Get More Plug-ins...**, at the end of Instruments and
  Effects in the browser, in the gear's menu and in the command search, lists 29 free plug-ins under open licences by
  category, each with what it is, its maker, its licence (click to read it), its size and what to know. Phazite installs
  18 of them itself: downloaded from the maker's release on GitHub only when Install is pressed, checked byte for byte
  against the size and SHA-256 the list pins, unpacked by a reader that trusts nothing in the zip and takes only the
  plug-ins and the licence, put in `Documents/Phazite/Plug-ins/<id>` whole or not at all, and listed at once without a
  scan by hand; no installer is run. The other 11 open their maker's page. Cancel stops a download, Update replaces in
  one action, Remove sends the folder to the recycle bin; a plug-in whose files are open, a folder that is a link to
  another place and a quit in the middle change nothing. Sound packs in the catalogue are left.
- **The Reverb's fourth space, Impulse: a convolution reverb at no latency** (2026-12-07): a sound file dropped on the
  Reverb (a room's recording, or anything) becomes its space, trimmed, cut at 10 s, made as loud as the Room, read at
  a Size and ended at a Decay in seconds; or the Reverb makes a Reverse swell or a Gate itself (three Shapes presets:
  Reverse Swell, Gated Drums, Short Gate). The convolution is Gardner's staged partitions with each stage's work
  spread over the samples before it is due, so nothing sounds late and no block carries the whole cost; a new
  response is made on the reverb's own thread and glided to in 20 ms without a click, a render makes the same
  responses at the same samples at any block size, and a dropped file is decoded once, off the message thread. The
  last of the devices the audit of 2026-11-17 left for later.
- **S7.4 (part): sidechains inside containers** (2026-12-07): a device inside a container keeps its sidechain through
  grouping, ungrouping, moves, chain copies and presets; the loop rules and the delay compensation hold at any depth,
  and the container's slot in the mixer shows the stripe of the track its device listens to.
- **S7.4 (part): macros automated** (2026-12-07): a macro's value, a track's or a container's, is automated as a
  device's parameter is: Automate, its lane, Touch, Latch and Write, the knob showing the value played; what the macro
  turns reads its curve as late as its own automation, so a curve on a macro lines up with the same curve drawn on what
  it turns, whatever latency lies before it.
- **S7.4: buses send to returns, and a channel plays into any track or bus** (2026-12-07): a bus's strip has the send
  knobs a track's has; a channel's Out names the master, a bus or any track, a return's too, saved with the song, and
  what plays into a track comes in ahead of its effects, lined up to the sample whatever latency either side has. No
  choice closes a loop: the Out menu greys such a channel and says why, and a loop that a move, an opened file, a merge
  or a restored version would make loses the Out, or the return's send, that closes it, in the same undo step. A solo
  hears what carries a soloed channel as it plays what comes in, without its own sound (solo Lead, which plays into
  Fed: Lead alone through Fed's effects), and soloing a channel keeps all that flows into it; a solo click compiles no
  plan. Bounce in Place and a drum pad's own track keep the Out, New Bus from the Selected Tracks drops the Outs of
  what it groups, and a stem holds all that plays into its channel. With the sidechains inside containers and the
  macros automated, the step is done: each of the four has model tests and plays in a golden render.
- **4.10 (part): the Sampler's Instrument mode** (2026-12-07): a fourth mode that plays an instrument of many
  recordings: regions by key and velocity in layers, round robin, chance, groups that cut each other, release sounds,
  the sustain pedal, loops, each region's own envelope and tuning, 64 voices, read through a polyphase sinc whose spurs
  stay more than 80 dB down at every step. Nothing loads an instrument from the window yet; the other modes play as
  they did.
- **4.10 (part): the reader of SFZ files** (2026-12-07): an instrument's text, with its includes and variables, read
  into its regions and sound files, with the regions left out by why and a list of what Phazite doesn't read;
  controllers read once at their starting values; paths kept inside the instrument's folder; bounded in size and
  linear in time whatever the text holds. Nothing reaches the window yet.
- **4.10 (part): a sampler names an SFZ instrument, loaded in the background** (2026-12-07): the song saves the
  instrument's file by name (inside the project's folder relative to it), and its recordings load on a background
  job while the window stays free: one load for every sampler, song and project that names the same real file, read
  anew when the SFZ or its includes change on disk or on Reload, stopped when nothing names it any more, with the last
  two let go kept for an Undo within 512 MiB. A render that no session plays (an old version's export) loads its own
  and begins when they are in; a render says which instrument failed and why instead of playing it silent. Save As
  names an instrument outside the copied folders whole, and Clean Up never offers the recordings an instrument
  names. The model's functions are there; the window's side comes next.
- **4.10 (part): an SFZ instrument in the window** (2026-12-08): the browser lists `.sfz` files as instruments, under
  the Instruments filter too (Enter, a double-click or a drag puts one on a new track, on a track that can hold it or
  on a Sampler; a folder, a return and a track of audio get a new track beside them, and the hint bar says why while
  it is dragged). The Sampler's editor in Instrument mode has the instrument's menu (Choose an SFZ File, Reload, Show
  in Explorer, Remove), the load's progress, a map of its regions by key and velocity, what Phazite left out of it
  and why a load failed; a sound dropped there goes back to the mode before. The Project view lists the instruments
  the song plays, with Locate for a missing one. A drop's readout now reaches the hint bar during any drag from the
  browser, which it never did.
- **A4 (part): the time line's editors' and the versions' views' text in the table** (2026-12-08): every text a user
  reads in `src/ui/playlist`, `src/ui/pianoroll`, `src/ui/audioclip`, `src/ui/timeline` and `src/ui/versions` is in
  the strings table (`ui-playlist.json`, `ui-pianoroll.json`, `ui-audioclip.json`, `ui-timeline.json`,
  `ui-versions.json`), and the rule counts none left there (`user-text` 3446 to 2784). Nothing a user reads changed.
  A typed automation value's field is named after its parameter by asking the model, not by cutting the lane's
  title; the tempo lane's numbers come from the number's own format.
- **A4 (part): the device editors', the mixer's and the controls' text in the table** (2026-12-08): every text a user
  reads in `src/ui/devices`, `src/ui/mixer`, `src/ui/components`, `src/ui/theme` and `src/ui/input` is in the strings
  table (`ui-devices.json`, `ui-mixer.json`, `ui-components.json`, `ui-theme.json`, `ui-input.json`), and the rule
  counts none left there (`user-text` 5165 to 3446). Nothing a user reads changed. What was typed back by comparing
  with a shown word reads it from the table now: the compressor curve's levels and "silence", a clip's length in bars
  in the inspector, the tempo the inspector shows. The master strip's loudness readout builds its text only when a
  reading changed.
- **4.10 (part): an instrument's long recordings play from disk** (2026-12-08): a Sampler's instrument keeps only the
  start of each long recording in memory (0.4 s of it, at the highest it is played) and reads the rest from disk as it
  plays, 2 s ahead of each voice, with at most 64 files open. A render reads what it lacks and waits, the same to the
  bit as from memory. A note the disk was late for fades out and is counted, never a click; a recording whose file
  goes away plays its start, then silence, and is told once.
- **A4 (part): the strings table, with the devices' and the commands' text in it** (2026-12-08): the text a user
  reads is data, `resources/strings/en/<area>.json` (i18next's JSON conventions: nested keys, `{{parts}}`, plural
  forms), made into a header an area at build time (`cmake/Strings.cmake`) and read through a new bottom layer,
  `src/text/` (a text, a sentence with its parts by name, plurals, lists; no JUCE). Moved into it: every device's
  text, every command's name, category, description and synonyms, the model's undo step names, the units (one area,
  which the typed values are read through too) and the texts of the pieces that joined meanwhile; nothing a user
  reads changed. A name both shown and saved is two things now: a parameter's choices have their saved IDs beside
  their shown names, and a device's presets folder is its own literal. `tools/check-architecture.sh` counts what is
  left in C++ (`user-text`) and a UTF-8 text read as ASCII (`utf8-views`, 0).
- **A4, the rest: the design tokens in files a designer edits, a gallery and a guide** (2026-12-07): every colour, size,
  spacing, corner, text size, line weight and time of the window is in `resources/design/*.tokens.json` (the Design
  Tokens Community Group's format, 2025.10), which the build makes into C++ and refuses with the file, the token and the
  reason when something is wrong; the window looks the same. `PhaziteGallery` shows every token, the base controls in
  their states and pieces of the window, in each theme and scale, with a theme file's saved colours at once; the
  [designer's guide](designer-guide.md) says how to change them.
- **Tuner** (2026-12-07): a device that names the note coming in and how far off it is, to a cent from 25 Hz to 5 kHz,
  against a Reference of 415 to 466 Hz. It passes the sound untouched, or silences it with Mute.
- **Time** (2026-12-07): Half Speed, Stutter and Tape Stop in one effect, on the song's grid, with an Engage switch
  that a lane can move. Eight presets.

## The lower panel's tabs (2026-12-04)

The owner's round on the lower panel: what its tabs said twice, and the room their columns took.

- **One Devices tab, and the track it shows lit** (2026-12-04): a track's instrument and effects are one column in one
  tab (F6), the instrument first, in place of an Instrument and an Effects tab that each named the channel atop a
  column with folding headings. The track whose devices show is lit in the playlist and the mixer, also while one of
  its devices is selected in its place.
- **The editors' settings in the tab row** (2026-12-04): the piano roll's key, chord stamp and ghost notes, and the
  audio clip editor's gain, pitch, Reverse and tempo, sit after the tools in the tab row, so that the notes and the
  audio take the editor's whole width (a quarter more in the first window size). What doesn't fit a narrow window is in
  the row's More menu; Next Note is there always.
- **Tabs and clicks that follow the selection** (2026-12-04): the clip editor's tab shows only while what is selected
  could have clips (not for a folder, a return or the master), and comes back showing if it showed before; a click on
  a track's header shows its devices, and one on a clip its editor, where the lower panel shows already.

## The backlog's sweep (from 2026-12-02)

The small rows of the [backlog](backlog.md) that belonged to no stage, built in pieces, each read by a reviewer.
Before it every row was checked against the code: finished rows went, and the rest say what is left.

- **The engine's and the sound files' edges** (2026-12-03): a MIDI keyboard that is unplugged ends only the notes and
  the pedal it held, and a note another keyboard still holds plays on; a sound file whose header says a rate above
  768 kHz, or none, is refused wherever a file is read, through the one function that makes a reader; a render lets go
  of the Ogg Vorbis files it has played, as of WAV, AIFF and FLAC, now that a place read again is shown to give the
  same samples; an export, a freeze or a bounce started while the audio device's callback hangs says "Playback is
  busy. Try again in a moment." after five seconds, where it waited without end; an audio file's chunks are let go of
  in an order the language guarantees; and the audio thread's last lists that could grow are fixed lists.
- **Clip renders, a bounce's copy and many points at once** (2026-12-03): the list of a project's renders asks the
  disk nothing on the message thread (it knows which renders are made from its jobs and from one look at the cache
  folder in the background), and a file's hits are asked for the same way; a clip whose render failed is marked at
  once when it is duplicated or pasted, and loses the mark at once when its settings change; Cancel on a bounce
  answers while its frozen copy is made, which is copied a megabyte at a time; and a value typed for many selected
  automation points is one edit of their curve (1,000 points of a curve of 10,000 read it once, where they read it
  1,000 times). The nightly's benchmark of the 200-track song says what is true again: a song with automation is
  read twice as it opens, once by the loader's check.
- **The device editors** (2026-12-03): the Limiter's history is drawn from readings every half millisecond, as the
  Compressor's, so a short dip shows; the Compressor's curve reads "-60.0 dB" at its bottom where that is what plays,
  and "silence" only where the curve lies along the floor, and a typed -60 stays -60; a graph's handles are taken
  alike (a dot within the shared grab distance, a line within half of it: the Reverb's and the Multiband's lines had
  numbers of their own) and a typed value opens on the handle it sets; the Saturator's curve narrows with the dock as
  far as its shapes' names stay whole; a device says its family in its own description, which colours its editor;
  every tab is painted by one painter; and the Synth's Phase has its help in its description.
- **Plug-ins** (2026-12-03): a plug-in's program picked in its own window, by a preset or by Undo is set to the
  song's again where playback next jumps, and a jump with nothing changed sends nothing; a plug-in's two-way
  parameter is a switch in the Devices view that says the plug-in's own word for the value it has; the status bar
  says "Loading N plug-ins" while a project's plug-ins load; and a plug-in opened again with a program and a state
  takes both within one minute, not one each. Fixed with them: a render's block asked the helper for its program
  twice, and the second answer could put back a program over one picked by hand.
- **The settings, the menus and the presets' lists** (2026-12-03): the Settings card refreshes once for all that
  changed in a turn (a device change made seven), and a setting whose command can't run now is greyed (Count-In with
  no song open); a menu opened by a press opens where that press was, a pen's and a finger's too; the Devices view's
  Presets menu is one list, yours and Phazite's by name, as Swap shows them; and a plug-in window's Load Preset is
  built from what the library knows, checked again in the background at each use, so the window never waits for the
  disk as the menu opens.
- **The controls, the mixer and the inspector** (2026-12-03): Shift pressed or let go in the middle of a drag changes
  the speed from where the value is, with no jump; a knob's or a number's drag goes on past the screen's edge, the
  pointer hidden and put back where it was pressed, and turns back at once from an end of its range; with Windows'
  animation effects off, a scroll's glide and the scroll bars' fade are instant and the lesson's ring stands still;
  another track selected points the inspector's page at it, where the page was made anew (no component made between
  two plain tracks); a send's control is kept while other returns come and go; and the inspector's "+ Send" says what
  the strip's says. Fixed with them: a send's row added while the inspector showed stayed unplaced, and its label kept
  a renamed return's old name.
- **Saving, and no user's name in a project** (2026-12-03): Save As copies the project's folders in the background,
  in the progress window with Cancel, and goes on in the copy only once it is whole; an automatic save's backup is
  made on the writer's thread, so it never holds the window; a file under the user's home folder is written from
  there (`~/...`) in a project and its versions, a plug-in's file too, so that a project passed on doesn't name its
  maker. And every path a file brings is judged by where it leads before any file is made of it: a path that climbs
  out of its folder, its home or its drive, or that names a network share by any spelling, names no file, in a
  project, a preset and a version's record alike (a full path that climbed past its drive reached a share before).
- **The time line** (2026-12-03): a drag held at the view's edge scrolls once a frame, the thing dragged under the
  pointer in every frame, however often the mouse reports; an automation lane's drags scroll the view at its edges as
  the playlist's do, and keep their place through a zoom; clips dragged together to the very end of the time line
  stop together, as far apart as they were; the points of an LFO's or a macro's curve count as selected like any
  other's, found by one look-up where every ID of the song was listed; and the overview's and a track header's drags
  are drags of the editors' one interface (a header's move starts at 4 pixels, as every other drag).
- **The browser and its library** (2026-12-03): on a first start the sounds of the folders the browser shows have
  their loop, tempo and key read first, the rest after, and the Loop, Tempo and Key filters say that Phazite is still
  looking through the sounds until all are read (what was read is kept every two seconds, so a start cut short
  doesn't read it again); a place listed again, and the places rebuilt, keep the row selected, the folders open and
  the scroll; the scroll put back after a Swap waits for its rows; a folder opened while a start's walk is still to
  come to it starts no second walk; and a folder is known to the walk by its volume and what the file system knows it
  by there, so a linked folder on another drive is no longer taken for a loop, and a loop is found however its links
  are written.
- **Files from others read by Phazite's own reader of XML** (2026-12-03): a DAWproject's `project.xml` and
  `metadata.xml`, and the versions' own records (a branch's, the working copy's, the messages, the files' hashes, a
  piece's references), with limits of size and depth stated where each is read; a record of the versions that can't
  be read is kept aside, never written over. Where a version and the song number their items differently, the
  changes list says so in one line, where it listed every track as removed and added.
- **Tests that were missing, and the model's edits without an allocation each** (2026-12-03): the model's fuzz takes
  the fuzzer's rounds (a song of edits for every 2,000; one round alone by its number), which found two bugs older
  than it (known bugs 262 and 263); the long run plays a second song, of audio clips at two rates, a stretched loop
  along a tempo ramp, a plug-in in its helper and a container of two chains; a golden song plays the drum pads'
  filters; the drum machines' rims, claves and noise voices are pinned by pitch, band and length; a merge's refusal
  of a value a clip can't hold is reached by a test; and the recursive functions on an edit's and a version's path
  are lambdas handed themselves. The nightly's fuzzer has a job of its own: after the long run in one job it had been
  cancelled at the job's limit every night since 2026-11-21.
- **The user's own presets** (2026-12-03): Rename and Delete Preset in their rows' right-click menus in the browser
  (a renamed preset keeps its sounds, its star and its collections; a deleted one goes to the recycle bin with its
  folder of sounds, after Phazite asks); a preset's folder of sounds is swept of the copies the preset no longer
  names as it is saved again; a plug-in a preset holds that isn't installed stays in its place with its settings,
  and the load names it; a save names the sounds it couldn't take; and a preset is read and written from the
  devices' values by Phazite's own reader and writer, with six presets' texts as golden files.
- **A sample changed in another program** (2026-12-03) is heard and seen as Phazite's window comes back to the
  front: the files the song plays are looked at again in the background, and a clip, a sampler, a drum pad or a
  wavetable whose file was written again plays it as it is now, with no undo step and no unsaved change. What is
  known of files is forgotten as the app closes a project. The tests' check of a plan against a whole compile sees
  one state of the disk, which fixes a test that failed in some runs (known bug 264).
- **A device's parameter is a type** (2026-12-03), `devices::DeviceParameter`, made from a device's enum of its
  parameters: a band's or an operator's field, or a plain number, passed where a parameter is wanted no longer
  builds; and the editors and the model read a switch and a choice through the devices' two readers
  (`devices::isOn`, `devices::choice`), where about sixty places compared with 0.5 or cast by hand.
- **No literal colour or corner is left in the UI** (2026-12-03): the last 32 became design tokens, nothing changed
  by a pixel, and the architecture check's budget for them is 0, as every other. The mixer strip's pan, Pre/Post and
  arm, the settings' MIDI inputs (through a stand-in for the machine's MIDI devices) and the progress window's Cancel
  and Go On have tests with the mouse; the first of them found a crash, fixed: the Settings card open while a MIDI
  device whose switch was just clicked is unplugged.
- **A save never takes a plug-in's older answer for its newest state** (2026-12-03): a save, a close, Auto Save or a
  command that waits for the plug-ins' states no longer goes on with a plug-in's state from before its last change
  when the answer to an earlier ask lands as it asks; the plug-in is asked again, by one rule shared by the wait's
  first look and its timer. Found by making the plug-ins' tests wait for what they check, where 55 places counted
  turns of the message loop: each "this has not happened" is now checked after an event that bounds it, which three
  breaks made on purpose showed they can fail. (It was known bug 261; what it left is 265.)
- **A preset renamed or deleted shows so at once on every system** (2026-12-03): the browser listed the preset's
  folder again from the disk while the library's index took the change on its own thread, and where the index was
  first, nothing told the rows; they are listed again once the index has the change. CI's Linux met it every time.
- **Age's and the Multiband's processing as named steps, and the Multiband a third faster** (2026-12-03):
  `Age::process()` and `Multiband::process()` went from nearly 500 lines each to about 50, a sequence of steps named
  by what they do to the sound, playing the same to the bit (78 hashed cases and the golden renders). The Multiband's
  compressor worked out its attack's and its release's coefficients for every band at every sample; it does so once
  a block now: 1.44 to 0.99 % of a core with sound in, 1.30 to 0.78 with silence in. Age resets filters that are off
  once, not at every sample, and measures as before.
- **The progress window's names say what they hold** (2026-12-03): its host is `ProgressHost` with `runProgress()` and
  `progressFinished()`, its panel `ui::ProgressPanel`, and `ProgressItem` with its host has a header of its own
  (`src/song/base/Progress.h`), out of the mixer's.
- **The file readers' fuzz test fits its time again** (2026-12-03): a seed of three megabytes, changed and zipped
  whole for a round, had made one case four minutes of the file's six and a half (past ten under AddressSanitizer on
  CI); the case takes ten seconds with the seed read once, not fed to the rounds.
- **The owner's answers to the backlog's decisions** (2026-12-04), each row staged, moved after 1.0 or declined
  ([roadmap](roadmap.md), [decisions](design/decisions.md)), and the four small ones built: the Account button, which
  only said that accounts aren't built, is out of the activity bar until an account does something; the browser's
  library takes 200,000 sounds, where its search stopped at 50,000; a DAWproject's time-signature changes are taken
  into the song, each on a bar's start and at most 1,000, where they were dropped without a word, and a signature
  Phazite can't hold is named; and a test shows that a version holds what a plug-in was set to as it was saved, the
  plug-in switched off, missing, still loading or crashed.

## Stage 5. Wide: what a beat maker meets in the first week (from 2026-11-20)

- **The layer audit's sections 7 and 8** ([layer-audit-checklist.md](layer-audit-checklist.md)): the devices and the
  window's code put in order, most of it showing nowhere (2026-12-01). What a user can meet: a sound dropped on a drum
  pad while a hit plays can no longer be freed under it; a device's graph lights one handle at a time and finds the one
  under the pointer again after an Undo; the value under a knob says the same as its knob, and the Synth's Phase and the
  Saturator's To say what they do; the loop shows on every ruler at once; the playlist's Add Track button brings the new
  track into view, as its key does; four settings' words are their commands' words. Underneath: every device's
  parameters are one table checked as it compiles, the glides and the voice pools are shared, a device says after each
  block whether it may rest, and the three longest functions are named steps at the speed they had; the time line's
  editors paint from copies they keep and read only what a change names, each kind of drag is a class, a view shows
  its own drag's edit in the frame it made it, the browser's tree is a value, the Versions view draws what the model
  describes, the window's layout has a class of its own, and everything that follows values looks on one ticker. The
  instruments were profiled ([performance.md](performance.md), "Where the instruments' time goes"): in everyday use
  none is near a limit; the Synth's heaviest patch at 4x is past one core, which opens a backlog row and a decision
  on vector code for the owner.
- **The layer audit's sections 1 to 6** ([layer-audit-checklist.md](layer-audit-checklist.md)): the folders beside the
  model put in order, most of it showing nowhere. What a user can meet: a crashed plug-in is noticed at once; a key a
  plug-in's window hands back no longer plays or starts the song behind the settings, nor Space during a save that
  waits with them open (known bugs 216, 217); the browser finds sounds a fraction of a second after a start, from an
  index kept between runs, and a saved preset at once; two things in progress of one name are told apart in the
  progress window; Phazite Sounds' download follows redirects to HTTPS alone. Underneath: the helper's messages as
  structs that write and read themselves, Phazite starting a helper's process itself, the engine's file split by job
  with its fades in a class of their own, the plan's parts kept by the values they were made from, clip waveforms
  painted in the UI, the session's opening, saving and closing held as one state, and views told which tracks,
  curves and sections changed. 2026-12-01.

- **Known bug 252, the song's values' memory on several threads:** a value's nodes come from the heap and go back to
  it, where immer kept a list of free ones that threads shared without a lock and that could hand one node to two of
  them (immer's issue 182; seen as ThreadSanitizer's report in CI, never as a fault). `tests/LockFreeTests.cpp` builds
  and drops values on three threads at once, which the sanitizer reports with the list on. The allocation counts of
  the performance gates are now the same in every run, whatever ran before. 2026-12-01.

- **The song's undo history is Phazite's own.** Named steps, each the changes it made, one for each area a step
  changed, in place of JUCE's undo manager: Undo, Redo, drags, trials and the versions' held steps as they were, with
  one workaround of JUCE gone and nothing of JUCE holding a song's history. 2026-11-28.

- **The project file read and written from the song's values.** A project's text is read by Phazite's own reader of
  XML straight into the elements the loader makes consistent and the song's values are read from, and a save writes
  the text from the values as it is made, with no tree between. The format is the same byte for byte; a file that isn't
  XML (an end tag that closes another element, an entity XML hasn't, something after the song) is refused with the
  reason. 2026-11-28.

- **S5.20 The song as an immutable value.** The song is values in Phazite's own types (immer), an area for each part of
  it, made from S5.19's description, in its one undo history: an Undo puts back each area its step changed, and what is
  written outside the history (mute and solo, a plug-in's own settings, view state) lives in keyed areas or values of its
  own. What plays it, its views, the versions and the unsaved check hear each area's changes from one listener; the song
  whole is a state any thread may read, so an autosave, a version and the changes' worker build their trees off the
  message thread. A file is the same format, its root's children now written in their description's order, and an
  empty MIDILINKS or SECTIONS is none; what Phazite doesn't know in a file goes as it opens. Found on the way and fixed:
  known bugs 245 to 248, beats past their range, and a container's macro the closing check didn't compare. 2026-11-24.
- **Known bug 234, a line put back and an alias group** (found in S5.20's review): Put Back of a track's line, Take from
  This Version and a line restored from a version give the clips of an alias group on other tracks what they restore, in
  the same undo step: a MIDI group's notes, and what an audio group shares (its file, tempo, pitch, direction and warp
  markers), a track deleted since and put back included; so the group's clips hold the same, as a merge already gave
  them. 2026-11-21.
- **S5.19 The song's schema as data.** Every element and property a project file holds is described once in code
  (`src/song/base/internal/Schema.h`): its type, the elements it is on, its range or its words, its default and its
  kind. A saved name cannot exist without its description. The loader, the consistency check and the rules of what
  counts as a change read the description where each kept tables of its own, so a range is written in one place;
  `tests/golden/format/song-schema.json` is the description as a test vector for other tools. Nothing a project
  holds or how it loads changed. What the song's move to immutable values (S5.20) is made from. Found on the way: the
  check never looked at MIDI links, and now does. 2026-11-21.
- **S5.2 Wider notes: MIDI channels and program changes.** Every note and controller keeps its MIDI channel, from the
  keyboard that played it, a MIDI file, a take, Capture or a DAWproject, through the song to a plug-in, which gets each
  on its channel, so a plug-in with several parts plays each part; Phazite's own instruments take every channel as one.
  The inspector shows and sets the selected notes' channel. A program change, played on a keyboard or from a clip,
  selects a plug-in's program, and is chased where playback starts or jumps only where the program differs from the
  one set last, in a render from the block it lies in; a song that plays one stays without unsaved changes.
- **S5.3 Controller lanes in the piano roll.** The lane under the notes shows the velocities or, picked by the chooser
  beside its chevron, one controller, the pitch bend, the channel's pressure, a note's pressure or the program changes
  of one channel, as steps in the clip's colour; the chooser marks what the clips hold that the lane doesn't show, so
  that nothing plays unseen. A drag draws values on the grid (off it with Alt), a right drag a straight ramp, the
  Delete tool removes what it passes and Delete All the lane's values, each one undo step that Escape takes back; a
  clip opens on the lane it was left on. A sustain pedal recorded with a part shows there, plays and can be deleted.
- **S5.4 MIDI learn.** MIDI Learn in any control's menu (a device's knob, a fader, a pan, a send, a macro) links the
  next knob or fader moved on a MIDI controller to it, and MIDI Learn Last Touched Parameter does the same for a knob
  turned in a plug-in's own window. The link is the project's, saved with it, one controller for one parameter, made
  and removed as undo steps and listed in the Project view's MIDI Links. A linked controller turns its parameter as
  the control does, a sweep of it one undo step, written as automation while its track writes, and no longer reaches
  the instrument or a take.

## The audit of the threads and the message thread (2026-11-20)

An audit read how the audio threads, the message thread and the renders work, with the plug-ins' helpers and the
window; its findings of small and medium size were fixed at once, each confirmed in the code first and with a test
that fails without the fix where one can see it, and a reviewer read each part. What is left is in
[known-bugs.md](known-bugs.md) (218 to 224) and the [backlog](backlog.md).

- **The reset at Play, measured:** a start, and every jump while the song plays, reset every device in one block, each
  delay line cleared whole, which the audit took for a dropout. It isn't: a Delay's reset takes 0.35 % of a block of
  128 samples and a Reverb's 0.6 %. A reset that wrote nothing of a line was built, measured (a compare at every read:
  the Reverb 40 % dearer, the Delay 16 %) and taken back; the linear-phase EQ's, which costs nothing for each sample,
  stays.
- **An export's threads at the normal priority:** a render's workers played flat out in the audio device's task for as
  long as an export took, ahead of the window and other programs' sound.
- **A plug-in given a state that takes long to set** (a sampler reading its library) plays silence meanwhile instead
  of being ended as hung, and its notes and values go with the next block it plays; a quick one makes no gap. A
  plug-in's meters told as parameters no longer mark the song changed; preparing a plug-in waits for no render; a
  helper's instances stop at once; the helper keeps full speed without a window of its own.
- **Renders make the clips' renders they need on their own thread,** under Cancel and with progress (an export, a
  freeze, a bounce, Consolidate and a DAWproject export stretched clips on the message thread before they began); a
  render lets go of the WAV, AIFF and FLAC sound it has played, where it kept every file whole in memory; a
  DAWproject's archive is written a part at a time and stops at Cancel; Bounce in Place copies its frozen file off
  the message thread.
- **A drum pad's sound set by hand** isn't read again, with every other pad's, by the next plan, which cut the pads
  that rang; a pad's and a wavetable's file are read once while anything holds them.
- **The samplers stay awake** through silence inside a sound played lower, where a hit tuned down could fall asleep in
  the middle and differ from its export.
- **Plans given while no audio device plays are freed at once,** where each edit's was kept until blocks played again.
- **The window waits for no drive:** the browser's index walk is left to end by itself when its folders change or
  Phazite quits, and one stuck on a drive that doesn't answer keeps no other folder from being read; Clean Up's Delete
  works in the background behind a progress window, and refuses while a sound file is being imported; the Project view
  asks the disk which files are missing only in the background, and only when something changed; a clip's waveform
  opens its file in the background, never in a paint, lets it go once its levels are read, and draws at once from
  levels read before (close in, it is drawn in steps now: known bug 224).
- **Views that can't be seen build nothing:** the inspector, the Devices view and the Versions view catch up as they
  show, and the time lines ask for the song's extent only after it changed.
- **Small ones:** the sampler takes a loop shorter than its step round in one go, and refuses a sound file that says
  its rate is beyond 768 kHz; a plug-in scan cancelled while its helper starts ends that helper at once (it waited 20
  seconds); values set on more of a plug-in's parameters than a block takes go with the next block; a helper's pipe is
  written to by one thread at a time; the transients' thread asks the disk outside its lock and wakes only for work;
  the Undo Steps and Recording Correction fields no longer write the settings file at each step of a drag.

## The owner's round of 2026-11-20

- **Stop leaves what rings on as it was:** a Stop that sends the playhead back keeps every automated control, and the
  song's place the devices are given, where the song stopped, until it plays again or the playhead is put somewhere by
  hand, so a reverb's tail through a filter its lane had closed no longer blips open.
- **A sidechain's key that comes late is waited for:** a device whose key comes later than its own sound (a kick through
  a linear-phase EQ keying a compressor on a bass) has its track held back to meet it, so the duck stays on its kick;
  choosing or removing a sidechain while the song plays leaves the track's sound as it was.
- **The settings as VS Code's settings modal:** a card inside the window, which dims behind it, title bar included, with
  a themed header, Maximize and Close, sized as VS Code sizes its modal and following the window, the keys and clicks
  kept in it and nothing behind repainted as it changes; the search's count, Clear and Filter (`@modified`), "Group:
  Name" titles, a sash that sizes the contents, the narrow layout with a Contents button, the settings' own control
  colours and the Modern themes' heading and modified-line colours; Alt+F4 quits over it.
- **A search field says what to type while it has the keys:** the hint of every search field (the settings', the command
  search's, the browser's) stays until something is typed.

## One history (2026-11-20)

- **The automatic saves in the History:** what was the Local History list, under the history and under another name, is
  now in the History itself: the song as it was at times while it had changes, in grey between the versions, by when
  each was taken, those between two versions folded into one row ("6 automatic saves") that a click unfolds, each with
  its Restore under the pointer. **Show Automatic Saves** (the view's menu and the settings)
  hides them. The words Local History are gone from the window ("Restore the Automatic Save of 14:02"). Undo History
  stays at the view's foot, folded.
- **Decided, not built:** the versions' store deletes nothing by itself; Free Up Space (S4.4) will free its room by
  hand ([decisions.md](design/decisions.md)).

## The owner's round after stage 6 (from 2026-11-19)

- **The window's small things:** a right-click's menu opens at the pointer, Replace is a submenu, the effects'
  switches stand in one column, the velocity lane leaves nothing behind as it is sized, the inspector's title matches
  the side panels', the transport bar is in evenly spaced groups with Low Latency in the status bar and A/B only when
  it can be used, and the areas' tabs look like tabs, with a line before the tools.
- **The dynamics curves on decibel axes:** the Compressor's and the Multiband's curves show what they play (a straight
  line a ratio, a bent one inside its points), their presets converted to play as they did, a point's menu at the
  pointer, and the Compressor's history a reading every half millisecond, drawn as a line, not stairs.
- **The browser without Phazite Sounds and Phazite Presets:** Sounds lists the downloaded sounds' folders, each
  instrument's and effect's row opens by its chevron to Phazite's and your presets as one list, containers' presets
  show under Container and Instrument Container, tracks' under Track Presets, your presets of no device listed under
  Other Presets, and a device's Swap tries that same list.
- **A version opens live:** a double-click on a version, or A/B, makes the song that version in place with no bounce, and
  Back to Now brings the song back exactly, undo and redo with it; an edit there makes a branch when it ends with
  changes, recording as it starts; nothing writes an old version as the song; bounces became an extra. Redo never offers
  a step that was thrown away (also after Escape in a drag and a swap put back).
- **The Settings window as VS Code's Settings editor:** one page with a search, the groups' contents and a row for every
  preference Phazite keeps (the audio device in Phazite's own rows, MIDI, recording, the look, editing, saving, versions,
  startup and updates), each with its modified line and Reset Setting, and Shortcuts a page of its own.
- **No new audio, video or picture files in the repository:** the pre-commit hook refuses them.

## Stage 6. Deep: every device to the standard of the best plug-ins (from 2026-11-18)

- **S6.1 A listening set and a verdict for each device:** each of the sixteen devices' pages ends with what to play
  through it, the setting and what to listen for, so that a person can judge it in ten minutes, and a verdict by what
  was measured: what it does well, with the figure, what it lacks against the plug-ins producers own, and its
  standing (one device at the bar, eleven near it, four short of it), each to be confirmed by ear; the standings and
  each device's largest gap are a table at the end of the devices' page.
- **S6.3 The Compressor:** Compress hears a sidechain, looks ahead up to 10 ms, makes its gain up by itself and holds
  its detector, so that a gate drawn on its curve opens in a tenth of a millisecond and doesn't chatter (two more gate
  shapes, three gate presets); a third mode, Transient, turns each hit's attack and what follows it up or down
  whatever the level (Punch, Sustain, Speed; two presets); the curve's points, the Multiband's too, are read, typed
  and moved by number; a change of mode turns what is on its way by the mode it was meant for; a drag of a knob
  that a device's latency follows remakes the device once, as the drag ends; however often the mode changes, each
  sample is turned by the mode it came in under and the gain never steps; and the compressor's tail keeps it awake
  until its gain has come back, so that a long release sounds live as it renders.
- **S6.4 The EQ, part A:** each band plays on the whole sound, its middle, its side, its left or its right, and each
  bell or shelf can be dynamic, its gain moving with the level of the sound in its band (a de-esser): it holds the
  loudest of the last 25 ms, rises in 3 ms and falls in 60. The editor gains Placement, Dynamic and Threshold, a
  handle for the Dynamic with a mark where the gain is now, and the middle's and the side's curves (or the left's
  and the right's) drawn as they play; six presets under Dynamic and Mid-Side. A dynamic band keeps the EQ awake
  until its level has fallen, so that live plays as a render.
- **S6.4 The EQ, part B:** a Phase, Minimum (as it played) or Linear, in which every band's curve plays with every
  frequency as late as every other, at a latency of 4096 samples (85 ms at 48 kHz): for a master, for one of
  several microphones of a source, and so that a Mix of 50 % is an EQ of half the depth. Its bands are symmetric
  kernels (a 2 x 2 matrix of them for the placements) played by a partitioned convolution on an FFT of Phazite's
  own, designed while it plays by a count of work and glided between on a grid of half the latency, so that
  automation stays in time; a dynamic band's moving part plays after them. From 200 Hz up it plays within 0.01 dB
  of its curve; a narrow bell or a steep cut below 100 Hz is up to 5 dB off (one kernel length). Two presets under
  Linear Phase. This ends S6.4.
- **S6.2 Two device bugs:** a Filter asleep on a silent track wakes when a lane makes it Driven, so that it sings live
  as in a render (the engine wakes a sleeping device that asks for it when its values change and it would sound for
  them; a modulated Clean filter still sleeps), and the Delay's Repitch glide ends exactly at the time set (its time
  is read in a double: a float stopped it 37 samples short at 2 s and 96 kHz). Known bugs 203 and 202.
- **A device after latency is given the place of its sound:** the song's place a device counts from (a synced LFO, a
  grid of control steps, Age's crackle) is the song's less the latency of what stands before it, as its automation
  already was, so that a latency added before a device no longer moves what it plays against its sound.
- **S6.9 The wheel as one burst, and menus on every control:** a burst of the wheel on a knob, a fader or a graph's
  handle is one undo step and one new plan, where each notch was one (known bug 201: the Compressor's Look-Ahead was
  remade at every notch), and a right-click on a switch, a list, a choice's button or tab or a part's switch offers
  Automate, Delete Automation and Modulate, as a knob's does.
- **S6.9 The editors draw what is heard:** the Filter's and the EQ's curves at their Mix (they drew the whole cut
  under 100 %), Motion's flanger teeth only as deep as the notches heard, Stereo's fan with Mono, Balance and Swap
  Sides; the dynamics curve even in decibels from -60 to +12 dB (-18 dB sat a tenth of the way up); the histories
  draw every reading across its time, and a display starts afresh when its editor is shown again; the EQ shows a
  spectrum for each of its middle and side, or left and right, curves.
- **S6.9 One grammar for every graph:** every picture in the device editors answers the mouse as a knob does: a drag
  (Shift fine), a double-click for the defaults, a right-click for each parameter's menu with Type a Value..., the
  wheel named in the hint, the values in the corner; the Filter's and Motion's dots no longer jump to a click, and
  the drum pads sound on the press, harder the higher.
- **S6.9 The editors' frame:** the pages' bar keeps its tabs whole and puts the rest in a More tab's menu; a part
  that can be off keeps its switch in its tab; section titles are written in Title Case, faint while their part is
  off; and the rules for where an editor puts things are written down and checked against every editor (Stereo's
  Bass Mono is its part's switch; four editors' outputs moved last in their parts). This ends S6.9.
- **S6.8 The presets on the finished devices:** Soft E-Piano gains its bell and its bark, Pulse Organ holds steady and
  Choir Pad stays among the vowels; five Synth presets named for a driven filter play the Driven character and four
  whose sound is a warp play at Quality 2x; Supersaw Lead, a double of Hypersaw Lead, goes; Mallets is a kind of the
  Synth's; the Delay gains Stutter Hold; every changed effect's presets were measured against their names.
- **S6.5 The Reverb's Hall:** a third mode beside the Room and the Plate: sixteen lines (2.3 s at the largest Size)
  through a Hadamard matrix, an all-pass in each loop and sways that run on over a sleep, so that a tail of 20 s
  doesn't ring (its largest peak 12.5 dB over its envelope, where decaying noise measures 10.5 and the Room 17); the
  Room and the Plate play as before; Concert Hall, Cathedral, Endless and Chamber among its presets.
- **S6.6 The Delay:** a time for each side (Link), a Clean loop beside the Tape one and a Feedback to 110 % whose
  echoes swell until the loop holds them, modulation of the times, a duck that lets the tail come back, a freeze that
  holds exactly what was heard, and a Transition that glides (Repitch) or fades at equal power without bending the pitch by more than 10 cents
  (Fade); at its defaults
  it plays as before, sample for sample, and seven presets join its six.
- **S6.6 The Filter:** a Character, Clean (as it played) or Driven, whose drive sits in the filter's loop: the
  resonance saturates, the top of the Resonance sings in tune at the Cutoff, and a driven sound comes out louder and
  thicker, through a ceiling that leaves a sound under -6 dBFS alone; a Quality of 2x, 4x or 8x for the drive and the
  Driven filter, at one latency; a Driven filter never sleeps, so a lane that raises its Resonance makes it sing
  live as in a render; four presets under Driven. The instruments' filters share its code and still play Clean.
  This ends S6.6.
- **S6.6 The Saturator takes the Exciter in:** the Saturator gains a Colour (the curve's working point, for even
  harmonics from any shape), a Crush shape (fewer bits the harder it is driven), a Quality of 2x, 4x or 8x the rate,
  and a Band with Listen: only the band between From and To goes into the curve, and what the curve adds under the
  band is kept out. The Exciter goes, its eight presets converted to the Band and measured against it. Every
  Quality takes one latency, 7 samples, so that automation moves the Quality anywhere; a new shape is heard whole in
  35 ms without a thump under it, and Colour leaving 0 no longer swings the lows.
- **S6.7 The Synth's modulation glides:** pitch, levels, table position, the warps, volume and pan go in straight
  lines across each 16-sample control step instead of stepping, so a fast LFO no longer buzzes under the note (the
  buzz of a 25 Hz LFO on Volume falls from 47 to 87 dB under the note); a note with nothing moving plays bit for bit
  as before.
- **S6.7 The Synth's filter glides, and a Quality:** the cutoff and the resonance of its low-pass, high-pass,
  band-pass and notch, and its sub's pitch, go in straight lines across each control step too (a 25 Hz LFO on a
  resonant filter's cutoff: its buzz from 70 to 106 dB under the note). A Quality of 1x, 2x or 4x plays the whole
  synth at that multiple of the rate, down through half-band filters, every Quality 5 samples late: a swept sync at
  C5 is 39, 60 and 74 dB under the note, a bent wave 42, 62 and 77. A change of Quality cuts the notes sounding, with
  a 3 ms fade.
- **S6.7 The Synth's filter drives:** a Character for its filter, Clean or Driven, the Filter device's loop on every
  voice at the Quality's rate: the resonance saturates, the top of the Resonance sings in tune (within a fifth of a
  cent from C2 to C7), a change of Character hands the filter's ring over without a dip, and its ceiling works at a
  voice's level, so that Driven at no Drive leaves a patch's shape alone. Its editor draws the wavetable through its
  Warp, and shows its own matrix on the knobs it moves as a dashed ring inside Phazite's solid one. Three presets:
  Sync Sweep, Acid Line, Singing Filter. This ends S6.7.
- **S6.7 One synth, part A:** the Wavetable gains what only the Synth had, so that the two can become one: each
  LFO's Fade In, Glide Mode, a Drift source, slots that move other slots' amounts (the mod wheel brings a vibrato in),
  a Sync that modulation takes to 16 times, and tables that keep 16 samples a cycle, so that its basic waves alias
  as little as the Synth's.
- **S6.7 One synth:** the Synth and the Wavetable are one synth, the Synth, on the Wavetable's engine. The
  subtractive synth, its editor and its tests are gone, its test cases moved over where the new synth's didn't hold
  them, and its fifty presets live on as their measured copies among the Synth's 88. Phazite has four instruments:
  Synth, FM, Sampler and Drum Sampler.
- **S6.7 One synth, part B, phase 1:** the Synth's fifty presets have copies on the Wavetable's engine, converted by
  formulas and measured phrase by phrase against the Synth (35 alike in every measure, the others named with their
  causes), which the example songs now play; the Wavetable's Basic Shapes are the Synth's own waves, its 12 dB
  resonance reaches the Synth's Q, its Phase lets oscillators run free, and its Drift wanders on its own for each
  slot.
- **S6.10 Motion:** the Chorus, the Flanger and the Phaser become the three modes of one device, Motion, under three
  tabs: one Mix that means the effect alone in every mode (half and half at 50 %), a 10 ms fade between modes, their
  24 presets converted to play as they did, so that Swap tries a chorus, a flanger and a phaser on a sound in place,
  and the chorus's Feedback below 0. Its level holds through a change of mode, and the flanger's and the phaser's
  pictures draw what plays at the Mix set.
- **S6.11 Age:** the Vinyl becomes Age, one device for what a physical medium does to a sound: its record plays as
  before, and a tape sits beside it (a wow that drifts and a quicker flutter, a saturation that takes the highs first,
  a head bump, a hiss of its own that is alike at every sample rate, and dropouts that fall where the song is); each
  of its five parts has a switch; its editor has two tabs, the tape shown as two turning reels; five tape presets. The
  Rate turned up fast under a deep wow no longer swings the pitch, on the record either.
- **S6.12 Stereo:** the Stereo Expander becomes Stereo, the one device for a channel's two sides, adding Balance, a
  Mono switch, Swap Sides and a DC filter to its width, spread, bass in mono, polarity flips and gain, each switched
  without a click; its presets gain Swap Sides and DC Filter under Checks.

## Stage 4. Decided: the owner's decisions, built (from 2026-11-17)

- **S4.1 The design note of the cut to versions:** [design/versions-cut.md](design/versions-cut.md) says what the
  versions keep, what goes, the plain words the view takes and how a history cannot lose work; the owner approved
  it with both of its recommendations (plain words; each computer's own records stay).
- **S4.2 Versions cut down to what producers use:** staging, a version checked out on its own and a merge's ticked
  lines are gone (a version records the whole song, a double-click hears a version, bouncing it first if it has no
  bounce, and a merge takes every line), and the view is called Versions and speaks in plain words: Save Version,
  History, Switch Branch, Restore This Version. A branch is named as typed.
- **S4.3 A history that cannot lose work:** a version that leaves every branch (undone, its branch deleted, reset) is
  listed by Recover Lost Versions... for 30 days with when and why it left, and comes back as a branch, a deleted
  branch with the changes left on it; the logs say why each branch moved, on every computer.
- **S4.4 Housekeeping, the part that is sound:** Verify History checks every version's audio files (missing, another
  size, changed) and every kept song, with progress, and stops for a save; Clean Up Unused Audio keeps what any
  version the store holds plays and offers nothing while a pack can't be read; a computer's packs are joined by size,
  each piece copied from a copy that reads, so their count stays small; every time the store writes is later than
  the one before, whatever the clock does. The store lets go of nothing yet (known bug 196), and a history written
  by an earlier build is not read (known bug 197).
- **S4.5 The song tied to its version:** the project file says which branch the song is on and which version it grew
  from, and the changes are worked out against that version, on the history's thread, for the tracks that changed
  alone (an edit costs the window a fraction of a millisecond on a 100-track song, and a drag is compared once, as it
  ends). Newer versions on the branch, from another computer or after a project file was put back from a backup, are
  offered by Take the Newer Versions or Merge the Newer Versions rather than shown as removals and taken out by the
  next save; a version saved beside another computer's goes its own way and is offered to merge; a song whose branch
  hasn't reached the folder waits with its saves. Save Version writes nothing where nothing changed, and keeps what
  was typed. A merge of another computer's merge of the same version brings no item twice.
- **A number's text read by the bytes it holds:** a project file whose number ended in half a character (bytes that
  aren't UTF-8) made the loader read a byte past the text's end; found by the fuzzer under AddressSanitizer in CI. The
  loader, the comparison of saved values and the writer of a plug-in's class ID take a text's bytes as they are.
- **S4.7 Automation along the control's travel:** automation is kept and played as the control's position, and
  every knob in hertz travels logarithmically, so a straight line in a lane is an even sweep through the octaves
  (632 Hz halfway from 20 Hz to 20 kHz, 1 kHz halfway from 100 Hz to 10 kHz); keys nudge by a part of the travel,
  typed values stay in the parameter's own units, and the example songs' sweeps and modulation depths were fitted
  again. With it, the Filter and every effect's automated mix play the same at every block size.
- **S4.6 Backups kept by age:** a save backs the project file up only when it differs from the newest backup, and
  Backups/ keeps what Local History keeps (every one of the last two hours, the newest of each hour for a day, the
  newest of each day for 30 days), each backup dated by when its version was saved, and the newest older than that
  too, so a day's work leaves backups from an hour, a day and a week before. Only files named as the project's
  backups are thinned or offered; anything else in the folder stays.
- **Known bug 192, sends' automation and modulation** (found in S4.7's review): a send's level follows its lane and its
  track's modulators and macros along the fader's travel, on the song's control points as a fader does. It plays live at
  any rate and block size and in renders, freezes and bounces, stays in time with the sound it sends through delay
  compensation, is written by Touch, Latch and Write, and its knob shows it. A send that leaves its lane eases to the
  level set by hand over 15 ms.
- **Known bug 193, DAWproject automation:** an exported lane plays in another DAW as in Phazite: points are added along
  each line, bent ones too, until DAWproject's straight lines stay within 0.1 dB (a thousandth of the range on a pan or
  a plug-in's parameter), and sends' lanes are exported as well.
- **Known bug 194, Bounce in Place and sends:** a track's sends move to the bounce's new track with their automation and
  modulation, so a send before the fader no longer plays the bounced sound into its return twice from the muted
  original; Undo gives them back.
- **Known bug 195, instruments rest as a project opens:** a stopped song's instruments rest as a project opens after one
  closed while it played: the stop that reaches them, an all-notes-off, no longer counts as something heard, so the FM
  synth, the drum sampler and other instruments with long tails no longer work through those tails. It showed as a
  performance gate that failed after other test files in one process.

## After the known bugs' first push (2026-11-17)

CI built the round's 36 commits for the first time and failed on every preset. What it found, and two tests that
failed in some runs here, fixed on a branch that CI built before `main` moved; the rules that came of it are in
CLAUDE.md ("Checks by stage", "Agents").

- **A new project's folder deleted from under it:** a project not saved yet keeps its folder in `Unsaved Projects`,
  named after the second it was made in, and a folder's deletion is put off while its project's history still writes
  there. A deletion put off deleted whatever was at its path when its turn came: a project made at the same path within
  that second lost its folder. No new project is given a path whose deletion is still to come, and the names for one
  second are told apart by a number looked for among those too.
- **A history that went as its first read began left that read waiting for itself** (known bug 190): the read waits
  for what earlier histories of its folder still write, on the threads kept for them, and its own thread was among
  them once its history had gone. It never ended, and neither did whatever waited for the histories that went: a
  test's folder as it goes (`AppTests` ran into ctest's ten minutes in some runs on CI's Linux builds, where a stalled
  test now writes its stack, which named the wait), and Phazite as it quits, if a project closed in the instant its
  history began to read. A history's jobs wait only for the histories that had gone when the
  job was given, so that none waits for its own thread, nor two histories of one folder for each other (which the
  fix's review found); and the jobs assert that none of them waits for all of them (`BackgroundJobs::isOnOwnThread()`).
- **A plug-in that joins the song is taken in when the changes are asked for,** not only at the history's next tick:
  the badge's count just after a project's plug-ins loaded is right, and no tick later compares every track again
  (known bug 187, which a performance gate showed in two runs of three).
- **Tests that failed on CI and not here:** the rows' scrolling frames may differ by 16 pixels each with the platform's
  renderer, which without a graphics card rounds a header's switch a little otherwise as it passes one line of the
  window (each frame is still compared with a playlist made afresh, and the software renderer to the pixel); a held
  unsaved folder is held inside one Phazite too, where Linux gives a process its own lock again; the golden project is
  saved as the app saves, once its plug-ins have given their states (known bug 188); a take is written as far as its
  first click before its drive fills; and the lines that GCC refuses and MSVC and Clang don't (an enumerator
  shadowing a member, an int added to a size_t through `?:`, `linux` as a name, a constant used in a lambda inside a
  lambda, a `long` given to a `juce::var`).
- **189 An import cancelled once its branch is made:** two tests of it failed in some runs of a release build, the
  import done before the cancel; they hold the history's read of the switch where it starts (a seam that lets a count
  of reads start first).
- **CI's clang-tidy runs over what a push changed:** over every file it took 36 minutes of each run, more than any
  other job, with nothing kept from run to run. CI's Clang job checks the files changed since `main`
  (`tools/clang-tidy.sh --since`), and the nightly workflow every file.

## The known bugs (from 2026-11-15)

The owner asked for every entry of [known-bugs.md](known-bugs.md) to be fixed before the hand checks of stage 3. Each
bug has a test that failed before its fix, and a reviewer read each area's changes; what the reviews found is fixed
too. A line names the bug's number in that list.

- **231 A note placed through two clips of its alias group:** a drag of a note selected in two clips of its group
  places it once, where it was first named to go, kept where every clip it was named through plays it, where the clip
  named last won before (roadmap step S5.20: each edit names a note of a group once).
- **232 A note made longer through two clips of its alias group:** every clip it was named through grows to hold it,
  and no other, where only the clip named first grew; a nudge and a placed note grow each clip they were named through
  alike.
- **233 Quantize of a note selected in two clips of its alias group:** `replaceNotes()` takes each note of a group
  once, through the first clip a replacement names it through, so that Quantize and the transform bar's Apply move
  it once, where the group held it twice.
- **186 Versions from before a song's IDs were given anew:** a song whose IDs the loader gave anew (a file from
  another program, with IDs too large to count on from) is stamped with its numbering, and its versions and Local
  History snapshots hold the stamp their song had. A line's Restore, a line's Discard Changes and Merge refuse a
  version numbered otherwise, saying why and what to do, where they matched its tracks wrongly before; a merge's
  list refuses a song that became another numbering's since the list was made. Opening such a version, switching
  to it and restoring it whole take it as it was numbered.
- **205 The versions' changes, asked for too early:** the changes since the last version count as worked out only
  once the history has read the project's versions; before, a test that asked just after a project opened again got
  an empty list, on any machine fast or slow enough. The plug-in update's test holds the read to make that order.
- **191 A load just after a helper crashed:** a plug-in asked for in the fifth of a second before Phazite noticed
  that its helper had crashed went to the dead helper, failed, and was kept off as one that crashed as it loaded; it
  opens in a fresh helper now. A plug-in whose load ends without it says why, to the tests for now. The failures on
  CI themselves have another cause, not proved yet (the entry says which is likely).
- **209 A plug-in's presets apart from Phazite's devices':** a plug-in's presets are kept in a folder of its own in
  `Plug-ins`, so a plug-in named as one of Phazite's devices ("Reverb") no longer shares that device's presets in the
  browser, Swap or the presets menus, and Other Presets shows the folders of plug-ins not scanned by their names.
  Presets a plug-in saved in the old place aren't moved (no backward compatibility yet).
- **198 A sound file written again in its place:** it plays as it is now from the first plan a second on. The player
  asks the disk about each file it plays at most once a second, and at once after a DAWproject import unpacked
  files; a stretched, pitched or reversed clip gets a render of the new file (a render is named for its source's
  size and time, not its path alone); every track that plays the file is made again in the same plan; an export
  makes the renders each of its jobs plays as the job's turn comes; and the clip's waveform shows the new file,
  without a paint ever asking the disk. A name made safe for a file that was only dots and spaces names no folder
  above.
- **199 A merge that made two items one:** a line merged back into the line that merged it, two lines that each merged
  the same version with other IDs, and a note in a clip a merge gave a new ID, keep every item once with its own
  content, and what names an item names it still. A merge takes the other line's song to the IDs the version both
  lines have gives them, then to this line's, one step each, the other line's own items given IDs of their own first;
  it records what it took by the IDs the merged song holds; and it refuses a merge that would still put two items
  under one ID, changing nothing. Left, as known bug 211: the other line's merge of a later version than the parting.
- **204 Consolidate over part of a clip, in CI's Windows release build:** the joined clip had no notes there, and
  nowhere else. A test that takes the join's steps one at a time named the step on CI: the part of the clip in the
  range, made as `BeatRange (std::max (...), std::min (...))` of what the two ranges' getters return, came out empty
  (its end the range's start) with that compiler. The join asks the range for its intersection now, and the five
  other places that made a range so ask it for its union.
- **208 The switch read before a tick:** the right-click menu's test read a part's switch before the displays' ticker
  had shown it a click made on another control of its parameter; a release build runs the whole case within one
  frame, so CI's linux-release job failed it in every run. The test ticks the displays first. Nothing was wrong with
  the value as it plays, which the entry suspected.
- **207 The speed gate's count without its plan:** the gate that compares what a note added allocates in a small and
  a big song makes the note's plan inside the count, without the message loop, and requires one: a wait for the
  plan there took in whatever else the loop delivered meanwhile, so the same song counted differently from run to run.
- **206 The menus compared at rest:** the test that compares every menu item with its command builds the menus once
  the versions' history is at rest after the last message delivered, with nothing delivered in between.
- **200, 210 A folder two threads made:** the first save's test made `Versions/local` while the history's thread
  made its own folder inside it; JUCE's `createDirectory()` tells the thread that came second that it failed. The
  test asks whether the folder is there.
- **The Versions view's button, read too early:** the test of Take the Newer Versions waits until the song was
  compared with the version it grew from; until then the button says Merge, as CI's Clang job caught once.

- **140 Escape in the devices' graphs:** Escape takes a drag back in every device's graph and on a knob's modulation
  ring, leaving nothing to undo or redo. Every graph takes its handles the same way now (`graph::HandleDrag`): a
  press grabs the parameter for Touch and Latch without changing it, a turn of the wheel just before a drag stays a
  step of its own, and the graphs are no stops for the keyboard's focus.
- **116 Handles that jumped to the pointer:** a handle in a device's graph moves as far as the pointer goes from
  where it was, and a click on it changes nothing; a drag along one axis leaves the other's value as it was, to the
  bit. The delay's first echo and the stereo expander's fan move from where they are set.
- **117 Drags under modulation:** a drag in a device's graph moves the value set by hand by the drag alone, whatever
  its modulation plays.
- **118 The EQ's wheel:** the wheel over an EQ band's dot turns its Q as one undo step until it rests, and elsewhere
  scrolls the view.
- **120 Analyzers and their taps:** the analyzers show each channel at its level (the louder of the two at each
  frequency), so a sound panned hard or out of phase reads as loud as one in the middle; the taps hold a quarter of
  a second at 192 kHz.
- **130 Curves worked out at every repaint:** the EQ's curves and the reverb's tail are worked out once for each
  change (a repaint of the EQ 0.92 to 0.55 ms, of the reverb 1.41 to 0.41 ms); the sampler's picture already kept
  its peaks and stays as it was.
- **22 A damaged commit restored:** a commit with an unreadable piece restores what can be read and puts no stand-in
  into the song; restoring one line takes nothing where its place in the commit can't be read, and says which piece.
- **23, 161 What a merge leaves behind:** restores, discards and merges let go of a sidechain that the result made
  into a loop, and a conflict answered for the other branch leaves out what that answer names and this branch deleted.
- **24 Moved here, deleted there:** a clip moved on one branch and deleted on the other stays where it was moved,
  with a note in the merge's list.
- **58 IDs across merges:** a branch merged again after it made an item with an ID an earlier merge gave one of its
  own keeps both items, each with its own ID; and where two computers merged the same commit with other IDs, the
  later merge's record wins by the graph, so later merges find each item once.
- **60 A merge waiting for its commit** is part of the song (a `MERGING` element, in
  [project-format.md](project-format.md) and [versions-format.md](versions-format.md)): Undo takes it back, Redo
  brings it back, it waits still in the saved project or its restored autosave, and none waits in a project closed
  without saving. No merge starts while another waits; Abort Merge keeps the song in Local History first, and takes
  out a merge record that waits for nothing; a merge the Versions folder can't write takes nothing and says why;
  Delete Branch is refused while a waiting merge took in a commit only that branch holds.
- **26 `getTracksInFolder()`** did count an empty folder inside a folder, as its callers need: only its comment read
  otherwise, and says so now.
- **38 The playhead moved while recording:** the take after a jump is made, its files open, before the jump is asked
  for, and starts where the playhead lands, to the sample; a drag of the top bar's place or time while recording
  moves the playhead once, where it is let go.
- **92 A note played early:** a note played up to a tenth of a second before a take starts, such as a downbeat played
  early after the count-in, starts on the take's first beat.
- **93 Controllers recorded:** MIDI recording and Capture keep the sustain pedal, the mod wheel, the other controllers
  and the pitch bend beside the notes, as a MIDI file's import does. Only notes clear what a take records over;
  controllers moved without notes go into the clips there, or a clip of their own where there are none; with Overdub
  a controller recorded replaces that controller's earlier values across its moves; a pedal still down at a clip's end
  is let go of there, but never between a looped take's parts; a take keeps the pedal held as it started however
  long it runs. A ten-second pitch bend finishes its take in a hundredth of a second.
- **94 A write that fails while recording** (a full drive) stops recording, keeps what was written and says so, and
  Record warns when the drive has room for less than ten minutes.
- **95 The audio device restarting during a take** (another rate, or another buffer) ends the take there, kept at the
  rate it was recorded at, with a notice.
- **103 Automation written where it was heard:** points land where the song was heard, allowing for the output's
  latency and the delay compensation; a jump while writing ends the pass there; the loop's times round are counted
  by the engine where it goes round.
- **163 Escape in Write** takes back the drag alone: what the pass wrote as the loop went round, as playback stopped,
  or as a take ended by itself, is a step of its own made once the drag has ended (`Gesture::whenEnded()`); a
  control grabbed before playback starts writes from where playback starts.
- **Recording kept when a project goes:** closing a project, quitting, Save As and an untitled project's first save
  stop recording first, as Stop does, and keep the take; a take's audio and notes are placed by the take's own tempo.
- **32 The compressor's Drive:** its curve fades in from a straight line over the first tenth of Drive's travel, and
  FET's and Tube's colour over the first 3 dB of reduction (whole from there, as before), so neither the first touch
  of Drive nor a colour taking hold makes the sound jump (2 dB before; 0.02 dB now). A change of character while the
  drive is heard cross-fades from one curve to the other, and the colour follows the reduction sample by sample, so
  it plays the same however the samples are cut into blocks.
- **33 Duck switched to Compress:** a compressor made for Duck that automation switches to Compress keeps its dry copy
  in phase with its driven sound at any Mix (12 dB down at 18 kHz before), and nothing is lost or played twice at
  the switch.
- **43 The compressor's latency:** its driven sound comes exactly as late as the latency it reports, 6 samples, made
  up by an all-pass (`dsp::AlignedShaper`); it was 5.137 against 5.
- **34 The Vinyl's Mix:** the copy for the mix takes the record's own linear path (its oversampling, its delay, and
  Bass Mono's all-pass while Bass Mono is on), so a Mix below 100 % keeps its bass and its top octave: it lost 17 dB
  at Bass Mono's frequency and up to 18 dB in the top octave. At 0 % only the phase is turned.
- **74 A Multiband band's saturation** turned on or off fades over 1.5 ms against the plain delay, after the saturation
  has settled, instead of dropping samples (an error as loud as the sound before; 66 dB under it now).
- **75 The delay's echo and the reverb room's lines** are exactly as long as set (one sample long before: 2 % at
  1 ms), and the room fades over its decay time, damped or not; the reverb editor's decay map follows each line's own
  damping, within a tenth of the measured decay, and costs a fiftieth of what it did at long decays.
- **134 The effects' control steps** (the Phaser, the Flanger, the Chorus and the EQ; the Synth's are still open) go
  by the song's own grid (`dsp::ControlGrid`), so what they play no longer depends on how the samples are cut into
  blocks, and a loop's second pass, a start anywhere and a wake from sleep play what an export plays.
- **110 The Shortcuts tab is Phazite's own,** after VS Code's Keyboard Shortcuts editor: search by a command's name or
  by a key pressed (Record Keys), a row for each key with its source, and a key given to a command stays with every
  other command that has it: the card says who else has the key, which of them runs when, and what a key the
  dispatcher matches another way would take from whom.
- **112 Other keyboard layouts:** the computer keyboard plays by the keys' places on any layout (the key that turns it
  off stays that command's); a key means what is printed on it first, then its digit where it sits at a digit's
  place (AZERTY's `&` is 1), then the character it types (keys that type = or + zoom; Ctrl++ and Alt++ added); a
  character typed with AltGr runs no Alt shortcut. On six layouts every command of the three keymaps has a key (one
  of Live's on Spanish excepted, and said in the guide), and what every key press of the US layout runs is a golden
  file (`tests/golden/keys/`).
- **146 Every control explains itself in the hint bar:** the EQ's band controls, the Vinyl's and the Delay's band
  ends, and the Project and Source Control panes' headers have their tooltips, and the walk of every control now
  fails on any that has none.
- **25 Another tool's numbers:** a song file another tool wrote, equal to its last commit, opens with no changes and
  no "As opened" snapshot: ranged numbers and devices' values are kept as Phazite writes them.
- **59 A branch whose last commit can't be read** says so and offers the newest commit that reads, from any
  computer's log of the branch or from the packs (Reset Branch to Last Readable Commit); nothing is committed on top
  without a word, and Commit is greyed meanwhile.
- **61 Clean Up Unused Audio** keeps the files that Local History, every computer's kept songs, commits that can be
  recovered, the staged song and a waiting merge's earlier song still play; it offers nothing while any of them
  can't be read whole (a version still syncing), and looks in the background.
- **62 A damaged piece** is read from another pack and written again by the next commit that holds it, and a branch
  isn't renamed while a commit writes its record.
- **172 A commit as the project closes:** a commit or a snapshot still being written as the project closes is
  finished in the background, the close waiting for neither; quitting says what it is finishing.
- **126, 129 The versions off the message thread:** the Source Control badge compares nothing while nothing changed
  and only the track that changed after an edit; opening a commit reads it in the background; the Project view
  finds the unused audio in the background, reading each kept song once. (Switching branches and starting a merge
  still read there: what is left of 126.)
- **35 Sounds with what isn't a number:** a sampler's, a drum pad's or a wavetable's sound file whose float samples
  hold what isn't a number plays those samples as silence, rather than silencing the whole mix while it plays.
- **70 A chord that takes several busy voices at once** in the Synth, the Wavetable, the FM or the Sampler fades out
  every voice it takes over 3 ms (16 places to fade in), where all but one were cut dead.
- **71 The Drum Sampler's voices:** a voice taken for a new hit fades out over 5 ms, the quietest dying one first,
  and a pad can cut its own earlier hits (a new switch for each pad, Cut Itself: on for the 808 Kit's kick and the
  Trap Kit's 808); a pad whose sound is swapped while it plays fades out.
- **72 Sounds and tables swapped while they play** are freed only once nothing can still read them, without waiting
  for the next one given, and never pile up on a track that isn't played; the sampler's old notes fade out over 3 ms
  however short the blocks.
- **73 Alike at every sample rate and in any blocks:** the synths' sustain glide, drift, noise and drive fade take the
  same time and level at any rate (noise is as loud per hertz, with 48 kHz, where the presets are leveled, as it
  was).
- **134 The synths' control steps** go by the song's grid too (the Synth, the Wavetable, the FM and the Sampler): the
  Synth plays the same samples however blocks and automation cut them (35 dB under its sound before), and a count-in,
  a loop's second pass and a wake from sleep play what an export plays.
- **135 Offsets under held notes:** Osc 2 Sync on the Synth and Sync, Bend and Pulse Width on the Wavetable leave no
  constant offset (up to 0.65 and 0.78 of the notes' level before; 0.0003 and 0.003 now), taken out where they
  arise; where a drive, Ring Mod or an FM warp makes one, a blocker takes it out, and only there, so clean patches
  play bit for bit as they did.
- **136 The FM's blocker** is 12 dB at 5 Hz: a new FM's electric piano leaves 0.0085 of its level under held notes,
  where it left 0.08. What a modulator a few hertz off a whole ratio leaves stays (it is what FM does), as the entry
  now says.
- **178 The live notes' timing tests** measure each note by the engine's clock and the blocks played, so a busy
  machine no longer fails them, and a note taken late or played off its place still does.
- **153 An assertion on the audio thread** fails its test by its place without the tests' net locking or allocating
  there, and the real-time audit says that an assertion fired instead of counting JUCE's message as playback's.
- **149 A damaged zip's dates** stay an assertion the DAWproject fuzz case expects, around its reading alone (JUCE
  workaround T8): a Release build makes nothing undefined of them.
- **150 Full Screen** is switched in a test, in a real window on Windows, and the main window's tests are compiled
  and run on Linux as well.
- **127 The mixer in large songs:** strips are made only for the channels in view, and a device's change brings only
  its channel's strip up to date (a change of where sound can go, every strip's send knobs): a mixer of 200 tracks
  opens in 17 ms instead of 546, and its ticks take 1.5 ms instead of 43. A send that would make a loop is never
  made, whatever offers it.
- **144 The playlist in large songs:** track headers and automation lanes have components only for the rows in view,
  and a note added or a clip dragged reads and repaints only the clips it changed: 3 ms instead of 300 in a song of
  4,800 clips. The song's changes name the clips, tracks and channels they touched (`SongChanges`). A jump of the
  mixer or the playlist makes what comes into view over the next turns of the message loop, never stalling a frame.
- **165 Plug-in windows close at once:** closing a plug-in's window no longer keeps Phazite waiting two seconds, nor
  as long as a hung helper lives (2.0 s and 4.9 s before; about 20 ms now): the helper's window sits in a window of
  Phazite's own, which leaves Phazite's window first; keys a plug-in's window doesn't use still reach Phazite.
- **166 Plug-ins' states without waiting, and never stale:** copies, commits, snapshots, presets and closed plug-in
  windows no longer wait for the plug-ins; what reads their states asks first, in one place: a command says whether
  it reads them (always, or by what is selected), and commit, Source Control's restores and merges, presets saved
  and loaded, Save As, DAWproject export, Duplicate and Delete of tracks with plug-ins, a chain's Duplicate and the
  Stage "+" run once the plug-ins that changed have answered, the window holding its input meanwhile and a progress
  window after a second (Go On Without Them, or Cancel). A plug-in that keeps telling changes is asked a second
  after its first; a commit records the count of a plug-in's changes as of the state it holds, so an answer that
  comes later shows as a change. A sample-rate or block change prepares plug-ins in the background, silent
  meanwhile. Left: plug-ins added later, Reload, a window opening and parameter texts still wait (known bug 166).
- **166 Reload:** a plug-in that crashes again within five seconds of a reload opens from what the project holds,
  says so, and its own last settings are kept for the next try.
- **168 The save question at shutdown:** Windows shutting down or signing out is heard by a window of Phazite's own
  (JUCE workaround W49); a close that waits for a plug-in's settings then goes on without them at once, so the save
  question shows; a shutdown cancelled, or an installer asking Phazite to close, is an ordinary close.
- **42 Slow plug-ins in renders:** an export, a freeze or a bounce waits for a slow plug-in as long as it takes, its
  progress bar naming the plug-in after 5 seconds, and Cancel stops it at once; a plug-in that can't be prepared
  for the render's rate fails the render instead of leaving silence in it.
- **78, S4.8 Mute and solo silence the output only:** a muted track's or chain's instrument and effects play on
  underneath, so a note held, a reverb's tail and a delay's echoes are heard at once when it is heard again; its
  sends before the fader go on, those after it are silent with it; a track silenced by another's solo sends
  nothing but to a soloed return. A muted track costs what it costs heard: Freeze is what saves CPU, Bounce in
  Place freezes the original it mutes, and renders leave out what they can't hear (a stems export of the benchmark
  song: 28 s to 14 s).
- **167 Delay compensation that changes while the song plays:** every path into a sum keeps a ring of what came
  into it (one for all the paths from one point of a strip), so a plug-in with latency that joins, leaves or is
  bypassed never silences a track: the mix dips for two 3 ms fades and plays on. An everyday edit (a track deleted
  or moved into a bus, a send added, removed or switched before or after its fader) fades only the paths it ends or
  starts; every other track plays through it sample for sample.
- **162 A Stop during a jump's fade** waits for the fade to end and stops where the jump lands, without a step.
- **36, 39 A jump into audio not read yet:** the landing is asked for first and the reading thread woken, so the
  silence lasts only as long as the read (0.1 ms after the jump, where it was up to 20 ms); A/B's bounce is read
  ahead at the loop's start and where playback starts.
- **171 A device asleep on silence** still shows its modulation on its knobs and its graph's handles.
- **Audio files with what isn't a number:** a clip of a float file plays silence where the file holds NaN or
  infinity, stretched or not, and the rest of the song plays on (the whole mix went silent before).
- **122 Notes, clips and tracks found by their IDs:** the song keeps an index of them (`phazite::SongIndex`), kept
  exact by the song's own changes and checked against the song at every answer, and the piano roll finds what is
  under the mouse among the notes it paints: a step of a drag of 500 notes in a clip of 5,000 takes 4.5 ms where it
  took 22; Select All 3 ms where it took 341; Transpose, Quantize, Duplicate and Delete of 5,000 notes take tens of
  milliseconds where they took seconds; a view's read of the clips of 200 tracks 6 ms where it took 253.
- **20 Duplicate and Paste of notes** name their undo step for the notes made, and the hint bar says how many didn't
  fit before the next clip.
- **160 A new project whose first save fails** takes its folder away, so the name can be tried again.
- **169 A first save and the project's versions:** the cause of the rare "couldn't copy a file of the Versions
  folder" was a commit written into the old folder while the rest was being copied. The versions are now copied by
  their history's own thread, after its writes, with progress and Cancel; commits, merges and branch changes wait
  meanwhile (Source Control says "Saving the project..."), and every write into the versions asserts in a Debug
  build if the folder is held.
- **164 A sidechain that would hear its own track's sound round a loop** is cleared as a project opens.
- **174 Escape on a control held as Play was pressed in Write** takes back the drag alone, the value going back to
  what the pass writes; an Undo or Redo while a pass writes keeps what plays and what is written alike, and one
  during loop recording no longer drops a round of automation.
- **106 A DAWproject that would reach 4 GB or 65,535 files** is refused before anything is rendered, saying what to do
  (JUCE workaround W41).
- **148 Numbers that are not finite:** numbers from plug-ins, files, devices and typed text become whole numbers and
  floats without undefined conversions (`src/song/base/Numbers.h`); a value typed that is no finite number changes
  nothing; a MIDI file's far-off events import within a song's beats; a step sequencer's steps and a sound's slices
  are kept within their ranges as a project opens.
- **170 A number whose exponent JUCE's reader would overflow** is read as the number it is, in projects, the
  versions' pieces, presets, settings and DAWprojects (JUCE workaround W38).
- **179 Switches and IDs another tool wrote in other forms** ("true", "12.0") are written as Phazite writes them as a
  project opens, so an unchanged file shows no changes; a project Phazite saved is the same, byte for byte, once
  opened and saved again, which the fuzzer now checks at every round.
- **S4.9 Files from others are untrusted** is built with 106 and 148.
- **123 Audio is read and copied in the background.** An import, Normalize, Quantize Audio, a sound put on a pad, the
  sampler or a wavetable, Swap's Keep and Locate Audio File read and copy their audio on a thread of the song's work
  while the window holds its input (play and stop still work), show a progress window with Cancel after a second,
  and make their undo step once the audio is read, changing nothing and saying why if the clip, the track or the
  project changed meanwhile; a render asked for meanwhile waits its turn. The window's hold is one for these and for
  the wait for plug-ins' states. Quantize Audio's warped clips no longer cost a tenth of a second at each plan to
  name their render. Left: a preset's sounds are still copied at once (known bug 183).
- **128 The browser's search runs in the background** through search keys made with the index, each key cancelling
  the search before it; it finds folders, and sounds by their folders' names, says where its list is cut ("The first
  200 of N"), keeps equal matches in the index's order, and Enter or Down acts on the newest text's results.
- **An unsaved project discarded while its folder couldn't be deleted** is marked and deleted at the next start, and
  the look for unused audio skips empty and temporary files.
- **85 The loop's wrap and a jump without a burst.** Each track's notes and controllers have an index made with the
  plan, each resampled clip keeps a spare resampler made ready ahead for the loop's start, a jump among resampled
  clips that aren't ready waits up to 20 ms of whole silent blocks for them, and a new plan never waits for a file
  being read. The wrap's own work on 200 tracks and 40 resampled clips went from about 80 % of a 128-sample block to
  3.6 %.
- **Play and a jump reset the delay rings in place**, without writing to them (400 rings: 0.1 % of a block, where
  clearing them took 32.5 %): Play on a big song no longer starts with a burst.
- **Controllers, bend and pressure are chased.** Where playback starts, jumps or goes round the loop, each track's
  controllers, bend and pressure take their values at that place before its notes start, as Cubase and Ableton Live
  chase them; a track without controllers gets none, and a controller that changes exactly there is sent once.
- **173 Aftertouch and channel pressure** are heard live and played back by plug-ins, kept by takes, Capture and MIDI
  imports, thinned to one value a millisecond for each controller and each note, and taken without harm by Phazite's
  own instruments.
- **175 A pedal across a jump's seam.** A take after a jump that lands where the take before ended carries the pedal,
  the bend and the pressure on; a jump during a drag places the take before once the drag ends, in a step of its
  own.
- **176 A take stopped during a drag** stays in the playlist with its waveform until its clip replaces it; a take
  waiting for a drag's end and the take recording after it on the same track each show their own waveform.
- **126 The versions read off the message thread.** Checking out a branch or a commit, Back to Branch, a merge's
  list and Merge, the restores, Compare, Create Branch from a commit, Undo Last Commit, Reset Branch and Import
  DAWproject as a branch read and write whole songs on the versions' own thread. The window holds its input
  meanwhile with the one hold it has (Space still plays and stops), shows what it reads after a second with Cancel,
  Escape cancels from the start, and a quit stops the read and says so. A switch, merge or restore that can't finish
  says why in Source Control; Delete Branch asks when what was left on a branch can't be read. Left: known bug 184.
- **Songs read from the versions pass the loader's checks.** A history another computer or tool wrote can't put
  impossible values, an ID twice or a reference to nothing into the song; a merge or a restore of a commit that held
  an ID twice is refused with a word; a restore from a damaged commit leaves the song as its file would open.
- **Import DAWproject unpacks its audio in the background**, into a new project or as a branch, with progress and
  Cancel; a cancelled or failed import leaves the open project as it was and deletes what it unpacked.
- **Names Windows keeps for devices** (CON, NUL, COM1...) are no longer given to files named from what the user
  typed: projects, recordings, presets, stems, freezes, bounces, exports and the versions' files get "_" added.
- **An unsaved project closed right after a commit** no longer has its folder deleted under that commit's last
  write.
- **182 The test program can't crash as it exits.** On Windows it ends as soon as its static objects have gone, with
  its result and every leak still checked, so that a thread the graphics driver starts during the runtime's teardown
  can no longer crash it after all tests passed (reproduced in 2 of 34 loaded runs before, none after).
- **180 Tests no longer measure against the wall clock**, but for the plug-in tests: Phazite's timeouts, the CPU
  meters and the engine's timing read a clock that tests hold still (`devices::Clock`) and that never goes back once
  let go; the engine is handed the song by message delivery rather than a settle; and every wait for a condition
  keeps only the hang limit.
- **145 A plan compiles again only what an edit changed.** A device's values are read again once something of its
  devices changes (not for its channel's height, a mute or a plug-in's stored state), and each parameter's name is
  made once: an edit in a song of 100 tracks takes about 2 to 3 ms of the message thread where it took 45 to 90.
- **124 A plan keeps what it knows.** A track's audio clips are placed again only once they or the tempo change, with
  one tempo map; the disk is asked about a file only for a track whose clips changed; each automation curve is kept
  until it changes; and view state makes no plan. A device's sounds that came back whole with a song applied (a
  branch switch, a merge) played the old ones: they are loaded again.
- **125 An export of stems compiles each stem as its turn comes** and lets go of the one before: 17 ms before the
  first starts where it was 127, and a quarter of the memory.
- **S5.7 The plan rebuilt only for what changed, notes and clips found by an index** is built with 122, 124 and 145.
- **184 A damaged project's copies are read in the background.** A project whose file can't be read no longer reads
  its backups and its branch's last commit on the message thread before it offers them: the window holds, a progress
  window shows after a second, its Cancel offers what was read by then, and a quit stops the read.
- **183 A preset's sounds are copied in the background.** A preset whose sounds are outside the project (a kit's, a
  sampler's, a wavetable's) has them copied as an import's are and goes in once they are, with Cancel; Swap's trial
  copies nothing, and a trial kept by another change has its sounds copied in afterwards, as a step of its own
  ("Copy Sounds into the Project"). A copy made for a change whose device or track went meanwhile is deleted.
- **A drag or a paste of many notes** finds where its clip can grow once for a command instead of walking the
  track's clips once for each note (2,701 elements looked at instead of 103,501 for a step of 500 notes on a track of
  200 clips).
- **The browser's filter menus count what they offer on the library's thread**, as the search does, the newest
  words' counts alone, and a pad's Swap picks its type from counts the index keeps.
- **A new project's first save always copies in the background**, however small: the window no longer waits for a
  commit being written, a file another program holds for a moment is tried again, and the progress window shows only
  after a second.
- **166 Nothing waits for a plug-in.** Plug-ins added, reloaded or brought back by an undo load in the background;
  their windows stay open while a plug-in comes back, wait for an editor as long as its helper lives, and stop
  waiting at a second click; their states, their values' texts and the values typed into them are asked without
  waiting. A typed value is read by the plug-in alone, never guessed: the window is held with its one hold for work,
  says so after a second, Escape gives it up, and it is dropped after an undo but not because the song records. A
  reload sends the plug-in what the song changed meanwhile.
- **177 Shortcuts over a plug-in's window work on any keyboard layout**, matched by the key's place.
- **181 What a helper tells is checked as it comes in**: numbers, texts and sizes; a scan's list (a shell file's
  thousands of plug-ins are all found, and what is left out is said); the helper's process ID; floods of values and
  gestures, each gesture paired; and parameter IDs, made unique by their order among twins.
- **180 The plug-in tests no longer measure against the wall clock** either: the plug-ins' time limits read the clock
  tests hold, a promise that something doesn't wait is checked by what a wait would have changed, and only the tests
  of hangs set short hang limits.
- **A plug-in's window closed opens again** for a plug-in that makes its own editor (the helper told it that its
  editor went).
- **With a filter set, the browser lists the places it leaves on the library's thread**, the newest filters' alone:
  the tree keeps the places it showed until they are in, and a key pressed meanwhile acts on them once they arrive
  (0.02 ms of the message thread instead of 18 ms in a library of 50,000 sounds).
- **Opening a folder in the browser no longer waits for the disk, and shows what the folder holds now.** A folder of
  an indexed place opens at once from the index and is read again on a listing thread, its rows brought up to date
  in place: a file added, removed or changed outside Phazite shows, and the search and the filters find it. Open
  folders in view are read again whenever Phazite comes to the front. A drive that stops answering, on a folder or a
  file, holds up only its own folder: its root moves on after three seconds, spare threads take reads while every
  thread is stuck, and the folder says "This drive isn't answering..."; a key pressed on a folder being read waits
  only a moment and gives way to whatever the user does next (10 to 17 ms of the message thread instead of 420 to
  440 ms for a folder of 20,000 sounds).
- A stopped song's devices that have heard nothing since they were reset rest after a quarter of a second rather than
  ring out a tail from silence: 20 tracks of a synth, an EQ, a compressor and a reverb cost 1.1 % of a core stopped,
  not 7.5 % (as in `main`: each reverb played two seconds of tail as the song opened). While the song plays nothing
  changes. The Vinyl rests while the song is stopped and silent, and wakes with its noise as the song plays. A
  performance gate counts that no device works a block once its sound has ended, and the conformance suite checks that
  a device given nothing plays nothing while stopped and after a reset, which the rule leans on.
- The live-note benchmark holds the engine's clock and checks its delays: 101 samples for each limiter the note goes
  through or is lined up with, none for one switched off (the 45 samples the quiet run showed were the wall clock's).
- The check for unsaved changes after a notification compares only what notified, and values without writing them as
  text: 0.01 ms instead of 22 ms on a song of 16,384 notes (the cost was older than the round: every track compared,
  every value written as text, at each notification). Found on the way and fixed: a plug-in's state that Save a Copy
  As, or an autosave after a failed one, stored into the song made the project unsaved only by chance, at the next
  edit; it does now as it is stored.
- A project opens with its checks done without the copies and lookups they made for every element and number: half
  the time for the checks of a song of 100,000 notes. The loader counts IDs as the song does, one function for both.
- Each icon is parsed from its SVG once and copied for every button that shows it.
- The playlist-and-mouse benchmark reports the window's own paint apart from the image read back from the graphics
  card, which the mouse never changed.
- A Save whose write fails compares the plug-ins' states it stored, as Save a Copy As and an autosave do: with a
  plug-in that changed its state without saying so, a later edit undone said "saved" and closing lost the state.
- A file from another program with an ID just below 2^62 left no IDs to count on from, and each opening dropped the
  sends, lanes and modulations of what was made since. A song whose IDs reach 3 * 2^60 now gets new IDs once, from
  2^61 up, names following; every other song keeps its IDs as they are. A track given a new ID as its song loads is
  no longer frozen, as its frozen file is found by its ID. The versions refuse a commit such a song is in for Merge
  and Restore. An ID past 2^61 inside an element Phazite doesn't know, which stays as it is, counts nowhere. One edge
  is accepted and written at `renumberMark` (`Schema.h`): a file with an ID within a session's count below the mark
  is given anew at its next opening, with what that session made; what the versions do wrong after it is entered as
  known bug 186.

## Stage 2, the last step: the first push (2026-11-15)

- **S2.15 CI and the nightly workflow run for the first time:** the Linux builds (GCC, Clang, AddressSanitizer with
  UBSan, ThreadSanitizer), AddressSanitizer on Windows, the hour-long run and the fuzzer's 20,000 rounds each ran for
  the first time, and what they found is fixed. CI is green on every preset, and a whole nightly run passed on the
  same commit (dab254bd). In Phazite itself they found: copied automation that was empty in a GCC build, so Paste put
  none back; a stray "id" in a damaged project that was counted as the song's largest ID; a path with no drive from
  another computer's project that made JUCE assert on Windows (W37); a pack's empty piece that left every piece after
  it unread; a DAWproject's notes and audio a hair past a song's ranges; a number too long for JUCE's JSON parser to
  count, in a preset, a keymap or a download (every JSON text is now read through `parseJson()`, W38); and the status
  bar going through every device of the song four times a second, in silence too. The rest were the tests' own:
  what GCC and Clang refuse that MSVC takes, stand-in plug-ins the sanitizers reported, and tests that raced on a busy
  machine. For the next such finding: a test case that takes too long says where it is
  (`PHAZITE_TEST_STALL_SECONDS`), and the nightly workflow started by hand can run one job alone. Left: known bugs
  169 (a first save that, seldom, can't copy a file of the Versions folder) and 170 (an exponent of ten digits in a
  project file's number).

## Stage 1. Safe: the bugs that lose work or sound (2026-11-14)

Built on Windows. Each bug has a test that failed before its fix; a reviewer then read each part's changes, and what
the reviews found is fixed too. The numbers in brackets are those the bugs had in [known-bugs.md](known-bugs.md).

- **S1.1 Playback:** the click and the count-in come as late as the song's sound does; an audio clip moved or slipped
  under the playhead plays from its new place; the transport is state the engine reads, not a queue that could fill
  and lose a Stop; notes and the transport asked for during a render are kept; the engine's workers flush denormals;
  one output channel plays both sides; plans are freed only once a block that stalled has ended; notes held live end
  when live MIDI moves to another track or its input goes, and the song's own notes play on; an instrument holding a
  note never sleeps (37, 76, 77, 79 to 84).
- **S1.2 Fades:** 3 ms at Stop (the audio clips that were playing), at the loop's end (the clips it cuts) and at a
  jump (the whole mix, out and in). A render without a loop is bit for bit as it was.
- **S1.3 Plug-ins:** a block's deadline is a millisecond at least; a late, busy or crashed effect fades to silence
  in time with the song and fades back in, where it passed its input through dry; plug-ins are told that a render
  plays them offline, and that they play live again after it; a render waits for a late live block, fails at once
  naming a plug-in that had crashed, and never waits on a cancel; a crashed plug-in reloads at the engine's rate;
  only the channels handed over are read back; a VST3's switch is described as a switch (27 to 31, 64, 66, 141, 152).
- **S1.4 Plug-ins off the message thread:** as a project opens its plug-ins load in the background, beside each
  other, and the song plays and can be edited meanwhile, each plug-in silent in its place until it arrives and then
  fading in; a save asks every
  plug-in for its settings at once and never keeps the window waiting, and names a plug-in that didn't answer; Auto
  Save asks only the plug-ins that changed; closing waits for no helper (69, 89). Closing a plug-in's window, and a
  commit or a preset saved after a plug-in changed, can still wait (165, 166).
- **S1.5 Plug-in editors:** as large as the plug-in at any Interface Size (68).
- **S1.6 No helper left behind:** the helpers end with Phazite however it ends (a job on Windows, which leaves out
  what a plug-in starts; a watch of the parent on Linux and macOS), and POSIX shared memory is unlinked once the
  helper has opened it.
- **S1.7 Saving:** an autosave that can't be read gives way to the project's own file; a save that fails while
  closing offers Save As, Don't Save and Cancel; a backup that can't be made is told; the library's facts and the run
  marker are written whole (40, 41, 87, 88).
- **S1.8 Selection and undo:** selected automation points are held by their elements in the song, so points added
  before them, Undo and Redo leave the same points selected; the undo history keeps 1000 steps, set by
  `phaziteUndoSteps`, where a size budget left about 30 (53).
- **S1.9 The first save:** a new project's folders are copied beside the destination and renamed when whole, in the
  background with progress and Cancel when they are large; a failed copy says why and leaves nothing; a copy left by
  a crash is removed at the next save beside it (90).
- **S1.10 Renders and drags:** a clip render that fails stops, the clip says so, and it is tried again when its
  source or the Cache folder changes; a note dragged past its clip's end and back leaves the clip as it was (44, 86).
- **S1.11 The small bugs:** only tracks hold clips, and a paste that runs out of tracks adds them; a clip can't land
  on a track of the other kind; keys are spelled as their chords are; Spread uses the chord's own notes; Chop and
  Arpeggiate keep their remainder; Quantize takes the nearest swung line; typed lengths can be as short as dragged
  ones; Bounce in Place no longer collapses the original track; a Shift or Ctrl click on a distant track no longer
  scrolls back; the small ones in the lanes' gestures; the first lesson's second step; a preview stops when the left
  panel hides; a panel's own window plays the computer keyboard; a branch that can't be made renames nothing; Escape
  asks before it stops an export; the Stereo Expander's scope, the compressor's history and the random LFO are drawn
  as they sound (46 to 52, 54, 56, 57, 63, 108, 109, 111, 115, 119, 121, 138). The shortcuts editor that takes away
  shared keys (110) is left: it needs an editor of Phazite's own.
- **S1.12 References follow their targets:** what leaves the song takes what names it along in the same undo step
  (a removed device's modulations, the sends to a deleted return, a removed drum sampler's pad tracks); a folder
  switched between a bus and a plain folder keeps its volume's automation and modulation; bent automation keeps its
  shape through clip moves, Paste and the time edits; the automation of plug-ins that aren't loaded moves with the
  rest; a preset loaded while a track writes automation writes no lanes; a device on a drum sampler's track can't
  listen to its own pads (96 to 102, 104, 143).
- **S1.13 Escape:** takes back a drag of the ruler's loop and playhead, a section, a chord's edge and every control
  linked to a parameter, with nothing left to undo. The devices' graphs and a knob's modulation ring are left (140).
- **S1.14 The wheel and pinch:** the wheel acts by its distance everywhere; a burst over the velocity lane is one
  undo step, and where no note is it scrolls; pinch zooms the playlist and the piano roll about the pointer (55).
- **S1.15 The window:** opens where it was closed, maximized if it was, on a screen that still exists.
- **S1.16 Files and the library:** a project double-clicked while a dialog is open opens after it; the library's
  indexer skips folders that lead back into themselves; a preset keeps its sounds in a folder beside it, holds no
  path of the computer it was saved on, and says which sounds it couldn't take; Clean Up Unused Audio counts what the
  saved file, the autosave and the backups play; a DAWproject's files are unpacked once, Bitwig's clips in clips are
  read, and the import says what it left out (91, 107, 113, 114, 151).
- **S1.17 Build:** the folder beside the app is made the same as its sources at every build; line endings are LF by
  the repository's rules; a pushed tag must be the project's version (132, 133).
- **Guide notes aren't recorded:** a click in the piano roll, or a preset tried in the browser, no longer lands in
  Capture and in takes (147).

## Stage 2, the rest: the build (2026-11-14)

- **S2.13 Precompiled headers, AddressSanitizer on Windows, Clang:** JUCE's module headers are precompiled
  (`PHAZITE_PRECOMPILED_HEADERS`), which took a full Debug build on the owner's PC from about 28 minutes to about 6;
  CI builds without them, so every push also shows that each file includes what it uses. A `windows-asan` preset for
  the nightly run, and a `linux-clang` preset and CI job with clang-tidy; neither could be run where they were
  written, and both ran first with S2.15.
- **S2.5 The allocation guard:** counts what the engine's worker threads allocate too, and has a Linux half.
- **The nets' gaps closed:** the event queue, the handover, the playhead's stamps and the transport raced on real
  threads; saves that fail and first saves that fail part way; Cut, Copy and Paste of linked clips, audio, ranges and
  what Undo makes of them; the drum machines' pitches, decays and bands; the effect graphs' axes; the command palette
  and files dropped on a track; waits in the tests wait for a condition, with a limit only a hang reaches. Two tests
  that failed when every test file ran in one process pass (154).

## Stage 2. Caught: the tests that would have found the audit's bugs, and the docs (2026-11-14)

Built on Windows; the Linux builds, CI's new jobs and the nightly workflow first ran with S2.15, above. Each net was shown to hold
by breaking the code it guards and seeing its test fail.

- **S2.14 The docs as pages that say what is** (commit f997722): the design as a page for each area and each device,
  with a table of decisions and the open questions; the roadmap cut to its status and stages; this changelog; the hand
  checks; the audit's open findings in the known bugs and the backlog; one map of the layers; the performance numbers
  on one page; the old documents kept in `archive/`.
- **S2.2, S2.3, S2.4, S2.12 Playback, undo and the devices** (commit f997722): every command's Undo and Redo checked
  to the property; the golden project holds every saved name; playback checked at five pairs of rate, block size and
  tempo; every golden song also played live against its render; fingerprints that see spectrum and pitch; every device
  through one conformance suite. A note in a stretch's last half sample no longer plays a sample early, and an export's
  first block has the effects' mix right.
- **S2.1, S2.5, S2.7, S2.8, S2.12 A real VST3, assertions that fail, editors driven by the mouse** (commit 3e7def0): two
  VST3s built for the tests and loaded as a user's are; a JUCE assertion fails its test; the real-time audit counts
  every block while the song is edited; every tool of the playlist and the piano roll is driven by the mouse, with the
  song changed in the middle of a drag; the app is started by ctest. A mono plug-in plays to both sides, a plug-in's
  program no longer overrides its state, no key changes the song while a mouse button is down, and Escape takes a drag
  back in the playlist, its lanes and the audio clip editor.
- **S2.6, S2.9, S2.10, S2.11, and most of S4.9: files from others, speed, the whole window** (commit 255297d): every file reader is
  fuzzed in every test run; songs made by seeded random edits read back, join from their pieces and merge into songs
  that hold together; counts of work that don't depend on the machine fail a change that does more per edit; a nightly
  workflow runs an hour of music under the sanitizers and the benchmark gates; the real main window is built in a test,
  every view is painted in every theme, and the walks of every control run in three themes at three sizes; the
  architecture check counts literal colours and sizes in the UI. A project from anyone opens as a song that holds
  together, its numbers within their ranges and no sound looked for on a network path; a preset's sound on a network path, or
  one that isn't audio, is refused; a DAWproject unpacks no more than an archive of its size can hold; moving the
  playhead compiles no plan; a second theme switch no longer leaves text in the first's colour.

## The quality audit's 16 priorities (2026-11-13, commit 3b70986)

A whole-project audit listed about 300 findings. Its 16 worst were fixed, each with a test that failed before:

- **Saving:** a file is written whole or not at all, so a full disk no longer leaves a project file cut short; a
  project restored from an autosave or a backup counts as unsaved until it is saved.
- **Undo:** adding or removing an automation lane no longer makes a later Undo take the wrong clip or send.
- **Source control:** a folder taken away by a merge or a restore leaves its tracks; no ID is used twice after a
  restore; a clip moved between tracks, or a device grouped into a container, is taken as a move.
- **Plug-ins:** a plug-in that crashes reloads with its settings; a render fails, naming the plug-in, in place of
  waiting without end; no note is left sounding.
- **Engine:** moving the playhead while recording keeps the take and starts another; loops no longer repeat or drop a
  note or a click; a device stays awake for its tail; what is not sound never reaches the outputs.
- **Devices:** two crashes fixed (the wavetable synth's unison, the dynamics curve); the compressor's drive no longer
  dulls the treble; a Mix below 100 % no longer combs the highs in the Saturator, the Filter and the Compressor.
- **Editing and the mixer:** with Snap on, a move keeps an item's offset from the grid; a drag that copies and ends
  where it began leaves nothing; the piano roll shows and changes only the notes its clip plays; a soloed return hears
  its sends; Bounce in Place takes the fader's automation along.

## After phase 4's features: rounds of fixes and audits (2026-11-10 to 2026-11-13)

- **A sidechain's bus and solo** (2026-11-13): a bus that is a sidechain's source keeps feeding it while another track
  is soloed or the bus is muted.
- **The analyzer's lows** (2026-11-13): below 150 Hz the EQ's analyzer shows a bass note as a narrow peak.
- **Typed points** (2026-11-13): an automation point's value and a tempo change's tempo can be typed over the point;
  linked clips share the piano roll's view.
- **The window, after an audit against other DAWs** (2026-11-13): each editor's tools in its tab row, the playhead's
  place and time in the transport bar, notices in cards in place of dialogs, an Undo History, a drag's readout in the
  hint bar.
- **Typing, meters, Duck** (2026-11-12): typing in a field plays no notes; a meter reads on its fader's scale; Duck
  looks ahead; a bus can be a sidechain's source; a commit can be checked out or heard against the song.
- **Scrolling without flicker** (2026-11-11): the time line scrolls on whole pixels inside its own windows, so nothing
  beside it flickers.
- **JUCE workarounds** (2026-11-11): every place Phazite works around JUCE is listed and marked in the code.
- **Source control as people use it** (2026-11-11): Undo Last Commit, Edit Commit Message, a commit opened to show what
  it changed, Merge Branch, Delete Branch and Local History.
- **Duck, and sidechains inside devices** (2026-11-11): the Compressor's Duck mode with its own history; a device's
  sidechain picked inside the device; Exodus played on presets made after its sounds.
- **Audio device notices** (2026-11-10): a card offers to switch to an audio device that was plugged in.
- **Typed values** (2026-11-10): every knob and fader takes a value typed over it; a knob double-clicked back to where
  it started is no change.
- **A bug pass** (2026-11-10): a container no longer writes past its buffer when the device's blocks grow, with the
  other bugs the pass found; grid lines and clip edges no longer wiggle as the song scrolls.

## Phase 4: toward a release

- **4.4 Documentation, begun** (2026-11-09): the guide's first pages (Getting started, Source control,
  Troubleshooting, Questions, Privacy), published by Phazite's website. Still open.
- **4.13 The sounds of dark synthwave** (2026-11-10): the Exciter and the Vinyl, a plate in the Reverb, a chorus of
  many voices, natural drum synthesis with the Dark Synthwave Kit, sounds made from their spectra, the wavetable's
  Stack and Drift, every note on a voice of its own, and the example song Exodus played on the presets made from it.
- **4.12 The drum sampler** (2026-11-09): a pad on each of 128 notes, each with an envelope, a filter, up to four
  layers, and optionally a mixer channel of its own.
- **4.11 Chains, splits and instrument containers** (2026-11-09): containers of parallel chains that layer a sound or
  split it by frequency, mid and side or left and right, and instrument containers split by keys or velocity.
- **The format audit** (2026-11-09): the project file and the versions' store made sturdier and written down for
  other tools, with test vectors and an independent reader in CI.
- **4.9 Recording, warping and consolidating** (2026-11-08): recordings that grow in the playlist as they come in,
  arming on every track, Consolidate, warp markers on the hits in a clip's audio, and Quantize Audio.
- **4.8 Tempo changes along the song** (2026-11-08): a tempo lane whose tempo holds, jumps or ramps; samples follow it;
  tempo maps come in from MIDI files and go both ways in DAWprojects.
- **The preset pass and the Chorus** (2026-11-08): presets after the classic synths and drum machines, named by their
  sound and leveled alike; the Chorus effect.
- **4.7 FM synth** (2026-11-07, its editor rebuilt 2026-11-08): four operators in eight algorithms, each with
  feedback, shown side by side.
- **4.6 Sampler** (2026-11-07): one sound played across the keys in three modes (Classic, One-Shot, Slice), with its
  root key found as it loads and Slices to Clip.
- **The browser's filters, keys, Swap and collections** (2026-11-07; the first part of issue #24): filters under the
  search, keys read from names and loop data, sounds and presets tried in place as the song plays.
- **Clips and the playhead** (2026-11-07): clip tags, the chord lane as a guide shown while the song has chords,
  Normalize, and a playhead that glides with the display's frames.
- **4.2 Licences and notices** (2026-11-07): every third-party notice next to the app, in the installer and in the
  About window; no ASIO® or VST® logos.
- **4.1 Installer** (2026-11-07): a Windows installer and uninstaller with file associations, and an update check
  that is off until turned on and verifies what it downloads.
- **The DSP audit** (2026-11-07): true peaks by ITU-R BS.1770, band-limited oscillators, drive that does not alias,
  matched EQ bands, and files at another rate resampled by r8brain-free-src.

## The window's look (2026-11-05 to 2026-11-06)

- **The look:** dark and light themes after VS Code's, cards, frosted glass behind menus and pickers, Phazite's logo
  and a startup sound.
- **The left panel:** an activity bar with the Browser, the Project view and Source Control.
- **The Devices view:** effects stacked down a column, the one clicked beside them; the whole time line in miniature
  as the editors' scroll bar.
- **The piano roll:** changes from a comparison with what users praise and dislike in other DAWs' piano rolls.
- **JUCE 9.0.5,** for its hardened file readers.

## Source control (2026-11-04 to 2026-11-05)

- **Git's words** (2026-11-05): the view as Source Control, with Commit, branches switched in place, and staging.
- **D1, D2 DAWproject** (2026-11-04): the song, or a commit of it, exported as a DAWproject, and one imported.
- **Clean Up Unused Audio** (2026-11-04): removes the audio files that no version of the song plays.
- **V3, V5 Bounces** (2026-11-04): a commit rendered in the background and heard in place of the song.
- **V4 Branches and merging** (2026-11-04): a three-way merge by IDs, with its clashes shown.
- **V2 Going back** (2026-11-04): the song, or one line of what changed, restored from a commit.
- **V1 Commits** (2026-11-04): the song saved in pieces, read again and compared with the song, track by track.

## Architecture track

- **A6 Phazite's own engine** (2026-10-30 to 2026-11-04), in seven parts:
  - **T6** (2026-11-04): the build on JUCE alone; audio and MIDI files, settings and every ID Phazite's own.
  - **T4** (2026-11-04): the audio device and MIDI inputs opened and remembered by Phazite.
  - **T5** (2026-11-03): previews, export, stems, freeze and bounce rendered by Phazite's engine.
  - **T3** (2026-11-02): every plug-in in a helper process; one that crashes or hangs says so, with Reload.
  - **T2** (2026-11-02): the playback engine, its strips on several cores, and recording to the sample.
  - **T1** (2026-10-30): the song model: the project file is the song alone, and undo is the song's own history.
  - **T0** (2026-10-30): golden renders of everything that plays, and tests that build songs as the UI does.
- **A5 Parts of the engine replaced** (2026-10-30): presets in Phazite's own format, the selection by IDs, waveforms
  and sections of Phazite's own, and modulation computed inside each block.
- **A3 Phazite's types at the UI boundary** (2026-10-16): the UI reaches the model by IDs and plain values only.
- **A2 One path for every edit** (2026-10-15): the UI starts no undo step; a drag is one step.
- **A1 The model untangled** (2026-10-15): folders by area, no window code in the model, one settings list.
- **A0 Safety net** (2026-10-14): the golden tests and `tools/check-architecture.sh`.

## Phase 3: polish

- **3.6 Accessibility pass** (2026-11-04): a name and a role for every control, keys that reach every view, contrast
  tested against WCAG 2.2.
- **3.5 Performance pass** (2026-11-04): every target measured, the gaps written down.
- **Feedback rounds** (2026-10-30 to 2026-11-03): one switch for mute and solo, lessons in a card, views that move
  between the two areas, empty new projects with example songs, envelope curves, compressor characters, one
  Multiband, slide notes, continuous scrolling.
- **3.3 Stability** (2026-11-02, as T3): plug-ins in helper processes, a scan with a time limit, a plug-in that
  crashed as it loaded kept off.
- **3.7 Keymaps and help** (2026-10-29): Cut, Copy and Paste, FL Studio's keymap completed, an Ableton Live keymap,
  help for every command and control, five lessons.
- **3.4 Audio recording** (2026-10-29): arming, monitoring, punch-in, takes round a loop, a recording correction.

## Phase 2: finish a track

- **2.17 Devices and the window** (2026-10-29): a picture for every device, Instrument and Effects tabs, the Phaser,
  the Flanger, the Vocoder and the Stereo Expander, sidechains chosen in one place, the title bar and the status bar.
- **2.18 Time-stretching** (2026-10-28): clips stretched and pitched by Rubber Band's R3 engine, every drum hit once
  and on its beat.
- **2.16 Performance** (2026-10-21): benchmarks, a Low Latency switch, the latency shown, devices that sleep on
  silence, a playlist that makes components only for the clips in view.
- **2.15 More filter types** (2026-10-18): notch, a 24 dB slope, vowel, phaser and sample-and-hold in every filter.
- **2.14 Comb filters** (2026-10-18): a comb in the synths and the Filter.
- **2.13 Wavetable synth** (2026-10-18): two wavetable oscillators with warps, unison and the user's own tables.
- **2.12 Plug-in windows and presets** (2026-10-18): windows that remember their place, plug-in presets, Send All
  Keys to the Plug-in.
- **2.11 Freeze, bounce in place and stems** (2026-10-18).
- **2.10 More devices** (2026-10-18): Filter, Saturator, Delay, multiband dynamics, and unison for the Synth.
- **2.9 Mixer depth** (2026-10-18): a send knob for every return, an Out menu, a sidechain picker, CPU for each track.
- **2.7 Chord lane and progressions** (2026-10-18): chords as Roman numerals in a key, and 40 progressions.
- **2.6 Audio clip editor** (2026-10-17): a clip's edges, fades, gain, pitch, reverse and tempo.
- **2.5 The window** (2026-10-17): the playlist or the mixer in the centre, the Devices view, an inspector of what is
  selected.
- **2.2 Automation that goes with the music** (2026-10-17): automation moves and copies with its clips.
- **2.4 Containers and presets** (2026-10-16): devices grouped with macros; device, container and track presets.
- **2.3 Modulators and macros** (2026-10-16): six modulators dragged onto any knob, with a ring that shows the amount.
- **2.1 Automation lanes** (2026-10-16): any parameter automated in two clicks, with touch, latch and write.

## Phase 1: make a beat

- **1.9 First launch** (2026-10-15): the welcome window, the guide in the hint bar, the new-project window.
- **1.8 Export** (2026-10-15): WAV and FLAC, normalized to a loudness under a true-peak ceiling.
- **1.7 Transport, MIDI recording and Capture** (2026-10-15): metronome, count-in, tempo and time signature,
  recording with overdub, and Capture of what was just played.
- **1.6 First devices** (2026-10-15): drum sampler, Synth, EQ with an analyzer, Compressor with a sidechain, Reverb
  and Limiter.
- **Feedback rounds** (2026-10-13): the loop as FL Studio's song mode, the mixer redesigned, mute and solo as one
  control, and tests that drive the window with the mouse.
- **1.5 Browser:** places, search, tags, favorites, previews in time, the plug-in picker, Phazite Sounds.
- **1.4 Mixer:** strips, sends and returns, folder buses, a master with a loudness meter.
- **1.3 Piano roll:** FL Studio's mouse, the velocity lane, ghost notes, scales, chord stamps, drum mode, transforms.
- **1.2 Sections and song outlines:** sections that move everything in them, and outlines to start a song from.
- **1.1 Playlist:** the time line, tracks and folders, clips, the Smart Tool and the single-key tools.

## Phase 0: foundations

- **0.7 Audio, MIDI and the computer keyboard:** the audio and MIDI settings, and the computer keyboard as a piano.
- **0.6 The window and the design system:** panels, themes, design tokens, Inter, base controls, the hint bar.
- **0.5 Commands, keymaps and undo:** every action a command, the command palette, named undo steps.
- **0.4 Projects, saving and autosave:** the project folder, autosave, backups, recent projects.
- **0.3 Real-time audit:** a test that counts what the audio thread allocates.
- **0.2 Engine setup:** no personal data in a saved project.
- **0.1 Code structure and tests:** `app`, `model` and `ui`, a test runner in CI on Windows and Linux.
- **Before the plan:** the build, the Windows setup script, CI, the git hooks, and a smoke-test app.

ASIO is a registered trademark of Steinberg Media Technologies GmbH. VST is a registered trademark of Steinberg Media
Technologies GmbH.
