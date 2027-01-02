# Projects, saving and export

*Design section 18.*

A project is a folder that holds the song and everything it uses. This page says how a project is kept and saved, how
Phazite recovers one after a crash, and how a song leaves Phazite: as an export, as stems, as a bounce, or as a
DAWproject for another DAW. A project's history of versions is in [versions.md](versions.md).

## Status

| Feature | State | Note |
| --- | --- | --- |
| A project as a folder | Built | |
| A new project untitled until its first save | Built | |
| Save, Save Project As | Built | |
| Files written whole or not at all | Built | |
| Backups of the project file | Built | Kept by age, as the versions' automatic saves are |
| Auto Save | Built | On by default, for a project that has been saved once |
| Autosave for a crash, and restoring it | Built | |
| A project file that can't be read: its backup or its last version offered | Built | |
| View state saved without counting as a change | Built | |
| The format written down for other tools | Built | [project-format.md](../project-format.md) |
| Files from others taken as untrusted | Partly built | A song is made consistent as it opens; a preset's sounds are not yet limited to the library's folders |
| Format versions and upgrades of older projects | Planned | When compatibility starts; no roadmap step |
| Export Song to WAV, FLAC or MP3, with Normalize | Built | |
| Stems | Built | |
| A link to a page that plays the song, with its stems to switch on and off | Built | [sharing.md](sharing.md); shown once its server is online |
| A part of the song exported: its loop or a section, as the song has it or as a loop that repeats without a gap | Built | A range selected in the playlist isn't offered: it is looped first |
| Audio files opened: WAV, AIFF, FLAC, MP3, M4A, Ogg Vorbis and Opus, and Windows Media on Windows | Built | M4A files in HE-AAC or another rarer coding aren't ([below](#m4a-files-iphones-voice-memos-among-them)) |
| The song's notes as a MIDI file, whole or a part, and those of selected clips | Built | So far, Phazite's own import takes only a file's first track with notes (roadmap step S5.8) |
| Freeze Track | Built | |
| Bounce in Place | Built | |
| Paste Bounced Audio; a selection of clips bounced to a new track | Declined | 2026-12-04: Consolidate, Bounce in Place and resampling (S5.17) cover it |
| Clean Up Unused Audio | Built | |
| DAWproject export | Built | Not yet tried by a person in another DAW |
| DAWproject import | Partly built | A new project gets no plug-ins or sends from the file (after v1, item 8) |
| Archives that include the media | Planned | After v1; no roadmap step |

## The project folder

| Item | Contents |
| --- | --- |
| `<name>.phazite` | The project file: the song alone |
| `Audio/` | Recordings, and imported audio copied in on import |
| `Generated/` | Sounds made by Phazite's generators |
| `Renders/` | Exports: the song, its stems and DAWproject files; and the ID that a song shared by a link has ([sharing.md](sharing.md#the-next-mix-on-the-same-link)) |
| `Backups/` | Earlier saves of the project file, kept by age ([Backups](#backups)), the autosave, and what takes being recorded write down for a crash ([recording.md](recording.md#a-crash-or-a-power-cut)) |
| `Cache/` | What Phazite can make again: frozen tracks' sound and stretched audio clips' renders |
| `Versions/` | The project's history ([versions.md](versions.md)) |

- The song names its files by paths relative to the project's folder, so a project moves as its folder. A file it
  couldn't copy in keeps its full path, but one under the user's home folder is written from there (`~/Music/Kick.wav`),
  and so is a plug-in's file there, so that a project posted in public names no user.
- Closing a project deletes what nothing in it uses any more from `Cache/`.
- The project file holds no personal data ([privacy-licences.md](privacy-licences.md)).

## The project file

- The project file is the song alone, Phazite's own document, as XML: its tracks and clips with their notes, its
  devices, automation and modulation, its sections, the tempo map, the chord lane, and its view state.
- Every name in it is defined once, in `src/model/base/internal/Schema.h`. Phazite saves its own values, names or its
  own enums, never a library's enum numbers.
- Each value is written in one way, the same in the project file and in the versions' pieces. A choice is saved by
  its name, not its number. Each property is on a line of its own, in the order of their names, so that a tool that
  compares text shows a change as the lines it changed.
- A VST3's state is kept as the format's own preset file, a `.vstpreset`.
- The format is written down for other tools in [project-format.md](../project-format.md), and the history's in
  [versions-format.md](../versions-format.md), with test vectors in `tests/golden/format/` that a reader written from
  the text alone checks in CI.
- `.phazite` is Phazite's own format. DAWproject is for going to and from other DAWs.

## Compatibility

- Phazite is pre-alpha and keeps no backward compatibility. A project, preset or settings file saved by an earlier
  build need not open, or keep what it held.
- So nothing in Phazite reads an old format: a project carries no format version, nothing converts it as it opens,
  and there are no migrations. Names and IDs that projects save may change when that makes the code clearer.
- A beta comes before 1.0. The beta does not promise that its projects open in later versions.
- 1.0 is for music professionals in general, with production first. Format versions, upgrades of older projects and
  the handling of a newer Phazite's projects start when compatibility starts.

## Files from others

Projects, presets and DAWprojects come from other people, so every file Phazite reads is untrusted input: whatever it
says, it can't crash Phazite or make it do anything but open a song.

- **A project is made consistent as it opens** (`makeDocumentConsistent()`, on what Phazite's own reader of XML read:
  `src/model/project/internal/SongLoader.h`), whoever wrote it, and the same for its autosave,
  a backup and a version's song. An element Phazite knows, where it doesn't belong, is left out, and one of a type it doesn't know stays untouched; every
  number is brought within its range, and one that is no number at all takes its default; IDs held twice or missing
  are given anew; what names something the song hasn't (a lane, a curve, a modulation, a sidechain, a pad's track) is
  dropped or cleared; and a sound file named on a network path, or by a path that climbs out of the project's folder, is looked for in its
  `Audio` folder by its name, listed as missing in the Project view until it is located; a full path within its root stays,
  and one from the user's home folder within it (`~/...`) too, each judged by where its `..` steps lead. A file Phazite
  wrote comes through unchanged.
  [project-format.md](../project-format.md), section 7, lists the rules.
- **A preset** keeps its volumes within a fader's range (-100 to +6 dB, as everywhere a volume is set), and a sound it
  names on a network path, or one that isn't an audio file, is refused without being opened.
- **A DAWproject's** `project.xml` and `metadata.xml` are read only up to 256 MB each, and what it unpacks only up to
  what an archive of its size can hold, so a small archive can't fill the memory or the disk. Its audio is unpacked off the
  message thread, before the file is taken in (a new project's import in the progress window, an import back as a branch
  on the history's thread), with progress and Cancel; what a cancelled import unpacked, and what nothing plays, is
  deleted again.
- **The helper of a plug-in** is read with its lists capped by its message's length, and a plug-in's latency, tail and
  channel counts clamped.
- **The settings file** gives its default for a number that isn't a finite one.
- **The readers are fuzzed** in every test run: project files, a version's pieces and records, presets, DAWprojects, a
  VST3's state, the helper's messages, the settings, keymaps, audio files' headers and what takes write down for a
  crash (`tests/FuzzTests.cpp`).

A preset takes its sounds from its own folder only (a full path in one is not followed), and only the channels handed
to a helper are read back from shared memory. A DAWproject that would hold 4 GB or more, or more than 65,534 files, is
refused before its bounces are rendered, its bounces counted as large as they can render: Phazite's zip writer, as JUCE's,
keeps sizes and places in 32 bits and has no ZIP64, and readers take 0xFFFF files for ZIP64's marker
(`checkDawProjectFits()`, `src/model/project/internal/DawProject.h`; JUCE workaround W41). It copies each file into the
archive a part at a time, never holding it whole, and a cancel stops it between two parts, leaving no archive.

## Saving

### A new project

- A new project is untitled until its first save. The first save (Save, Save Project As, or Save in the question
  when closing) asks, with the system's save dialog, what to call it and where it goes, starting in
  `Documents/Phazite/Projects`. Phazite makes the project's folder of that name there. Later saves don't ask.
- Until then the project lives in a folder of its own in the user's application data (`Unsaved Projects` in
  Phazite's folder there), so that recordings, imported audio and the autosave have a place from the start.
- The first save copies its folders across and goes on there with its undo history. The untitled folder is deleted
  when the project closes, saved or not, once nothing writes into it any more. The folders are copied into
  "*name* (saving)" beside, which takes the project's name only once it is whole; until then the project stays where it
  was. The copy always runs in the background, however small, the window taking no input meanwhile: after a second a
  progress window shows it, with Cancel, which leaves nothing behind (Escape cancels it before then), so a small
  project's save looks done at once.
  The copy takes no link inside the folders (a symbolic link or a junction), nor what it leads to, and copies what
  OneDrive or Dropbox keep. A file another program holds a moment (an antivirus, the indexer, a backup tool) is tried
  again for a second or so. It leaves behind a clip's render in `Cache` that goes or changes while it copies, as
  Phazite renders it again; any other file it can't copy, a frozen track's among them, fails the save, which says which
  file. A "(saving)" folder holds a marker of Phazite's; one that
  a crash left goes to the system's trash, in the background, at the next first save into that folder. A folder of that
  name without the marker, or with a project file in it, is never touched.
- The `Versions` folder is copied last, by the history's own thread after what it was writing: meanwhile nothing is
  written into it (a version saved, a merge taken or a branch's change waits, and the Versions view says the project
  is being saved), and a bounce of a version under way starts again once the copy is over, in the project's new folder.
  A project that closes during the copy starts nothing more in the folder it leaves.
- An untitled project is not in Open Recent, and Export Song offers `Documents/Phazite/Exports` for it.
- A lock keeps a second Phazite running at the same time away from the folders the first one uses.
- What a new project starts with (its tempo, key and outline) is part of its first save. It is not an undo step and
  not an unsaved change.

### Save

- **Save Project** (`project.save`, Ctrl+S) writes the project file. A copy of the previous file goes into
  `Backups/` first ([Backups](#backups)). A backup that can't be made is reported, once until one is made again, and
  the save goes on without it.
- **Save Project As** (`project.saveAs`, Ctrl+Shift+S) saves the project, unsaved changes included, as a new folder
  with copies of its `Audio`, `Generated`, `Renders` and `Cache` folders and its `Versions`, and goes on in the copy.
  The project it came from keeps its last saved version. The folders are copied as a first save copies them: in the
  background, into "*name* (saving)" until the copy is whole, the window taking no input meanwhile, with a progress
  window after a second whose Cancel (or Escape before it shows) leaves nothing behind; the `Versions` folder last, after
  what the history was writing. The project goes on in the copy only once it is whole; a copy that fails or is cancelled
  leaves the project where it was, and a failure says why. Save As from closing's question copies the same way, and the
  project closes once the copy is whole.
- Before a save, the song takes in what its plug-ins hold of their own (`Song::storeDeviceStates()`).

### Backups

`Backups/` keeps the project file as it was saved at earlier times, for a save made over good work and for a file
that can't be read.

- **What goes in:** the project file as it was, before a save replaces it, unless the newest backup holds the same:
  saves that change nothing make no backup. Auto Save backs up at most every 10 minutes.
- **Where it is made:** on the thread that writes the project file in the background, before the write that replaces
  the file. Auto Save's backup never holds the window: it comes before Auto Save's own write there. A save by hand waits
  for its backup, made on that thread (a file another program holds a moment is tried again for a second or so), then
  writes the file. A copy is whole or not there; a close waits for a backup under way as for the write after it.
- **By when it was saved:** each backup is named and dated by when its version was saved ("*project*
  2026-11-17 14-02-00", with "_2" and on for more of one second). Only files so named are the project's backups:
  anything else in `Backups/` is left alone, and never offered in the project's place.
- **How long:** as the automatic saves ([versions.md](versions.md#automatic-saves)): every backup of the last two hours, then
  the newest of each hour for a day, then the newest of each day for 30 days. So a day's work leaves backups from an
  hour, a day and a week before.
- **And the one before that:** the newest backup older than 30 days is kept too. A backup's age is its version's, so
  a project opened after a month away backs up a file already older than that, and keeps it: the project it opened
  as stays one to go back to. The file each session opened is otherwise the last save before it, the newest of its
  hour and its day, which the schedule keeps.
- The autosave is not a backup, and stays until a save or closing deletes it.
- Phazite offers the newest backup that reads when the project file can't be read ([After a crash](#after-a-crash)),
  and Clean Up Unused Audio keeps what any backup plays.

### Written whole or not at all

Every file that holds the user's work is written whole or not at all: the project file, the autosave and the
history's files (`writeWholeFile()` in `src/model/base/WholeFile.h`).

- The new contents go into a temporary file beside the old one and are flushed to the disk.
- The temporary file takes the old file's place only once every write worked.
- A write that fails, on a full disk or a drive that went away, leaves the old file as it was, leaves no temporary
  file behind, and is reported as a failure with the operating system's reason.

### Auto Save

**Auto Save** (File > Auto Save, `project.autoSave`) is on by default, and the settings keep it.

- A project with a file of its own saves itself one second after its last change. The song is copied on the message
  thread and written in the background, so the window and what plays don't wait for it.
- While the song plays, it saves at most every 10 seconds.
- It never saves while the song records, halfway through a drag, or while something is being tried in place (Swap). It
  saves at once as a recording begins, so that the file holds the tracks it records onto, and as it ends.
- The previous file goes into `Backups/` at most every 10 minutes (the first time at once), so the backups keep the
  project as it was then, not every second of it.
- Closing the project saves it without asking. If that save fails (a drive gone, a folder that can't be written),
  closing asks instead: **Save As...** (a copy where the user chooses), **Don't Save**, or **Cancel**.
- An untitled project is not auto-saved into a file the user never chose. It is autosaved for a crash instead.

### Autosave for a crash

An untitled project, and any project while Auto Save is off, is autosaved into a separate file in `Backups/`.

- It is written in the background 15 seconds after the first change, then once changes have waited two minutes, and at
  once when a recording begins and when it ends. It is never written during a recording.
- While the song plays, it waits for the song to stop, for 10 minutes at most.
- It waits for a version's name that is being written into the project file, which would leave that the newer of the two.
- The status bar says how long ago the changes were autosaved: "Unsaved changes · autosaved 2 min ago". A save
  deletes the autosave, and the status bar says "Saved". An untitled project reads "Not saved yet".
- Three autosaves or auto saves that fail in a row are reported once, and the status bar says so until one works.

### After a crash

- Phazite keeps a marker while it runs. If the marker is still there at the next start, Phazite did not close
  properly, and it asks before it opens the project that was open then: **Open**, **Open with Plug-ins Off**, or
  **Start a New Project** ([plugin-hosting.md](plugin-hosting.md)).
- A project with an autosave newer than its file offers the autosaved changes: **Restore**, or **Open the last
  saved version**. An autosave that can't be read gives way to the project file, with a message that says so. The
  open project opened again offers nothing of its own autosave, whose changes were just let go of; but what a crash
  left, and wasn't restored, is offered once more, as long as no autosave of its own has taken its place.
- An untitled project with changes saved automatically is offered first, before anything else: **Restore** or
  **Discard them**. A sound file recorded after the last autosave that nothing in the song plays comes back on a track
  of its own. Untitled folders with nothing to restore are deleted.
- What was being recorded, or was recorded and not saved, comes back in the project that opens, whichever of its files
  it was, with a notice and no question ([recording.md](recording.md#a-crash-or-a-power-cut)).
- A project file that can't be read offers the newest backup that reads (**Open the Backup**) or the song of its
  branch's last version (**Open the Last Version**), opened in its place. Both are read in the background before the
  question shows, the window held as for any work (a progress window after a second; its Cancel, or Escape, offers
  the backup if it was read by then; a quit stops it). Without either, it leaves Open Recent with an error that says
  so.
- **A restored project is unsaved until it is saved.** A project opened from an autosave, a backup or a version does
  not match its project file, so it shows as changed whatever else happens, and closing it saves it (with Auto Save)
  or asks (without it, or for an untitled project).

### Unsaved changes

- Unsaved changes are what the project holds that it did not hold when it was opened or last saved. They show as
  the `*` in the title bar, in the status bar and in the question when closing, and are what the autosave writes.
- Notifications that change nothing don't count: opening or making a project never shows a `*`. Phazite keeps a
  copy of the song as opened or last saved and compares against it.
- A change a plug-in makes in its own window counts as an unsaved change.
- Before it asks to save, closing asks the plug-ins for their settings and compares the whole song, because many
  plug-ins say that their settings changed when nothing did.

### What is saved without being a change

- **View state** is saved with the project, so it reopens as it was left: track heights, collapsed and pinned
  tracks, drum mode and drum rows, the editors' grid settings, and where a device's window was. Changing it is not
  an undo step and not an unsaved change.
- **How the song plays** is saved too: whether the loop is on, whether it loops the song or a range, where the loop
  is, where playback starts, the metronome's switch and Punch In. Changing these is not an unsaved change either:
  they are about playing the song, not the song.

## Export

**Export Song** (File > Export Song, `project.export`, Ctrl+Shift+R) opens the Export window, whose first choice is
what it exports: the song, its stems, its notes as a MIDI file, or a link that plays the song to anyone
([sharing.md](sharing.md)).

### The song

- It renders the song through the master's devices, from its start to its end, which is the end of the bar its last
  clip ends in. Muted tracks stay silent.
- **Tails** play until they are over: until the sound has been under -70 dB for as long as the longest tail the
  song's devices report, so that a delay's echoes are not cut at the silence between them. They last 10 seconds at
  most.
- **Format:** WAV or FLAC, at 44.1, 48, 88.2 or 96 kHz, in 16 bits (dithered) or 24 bits, or 32-bit float for WAV; or
  [MP3](#mp3).
- **Normalize** turns the whole song up or down to an integrated loudness (EBU R 128), from -30 to -5 LUFS, never
  taking its true peak over a ceiling, from -6 to 0 dBTP. It is one gain and does not limit, so a mix with high
  peaks can end up under the target; the report then says by how much.
- **The file** goes into the project's `Renders` folder, named after the project. It is written next to that name
  and replaces a file there only once it is complete, so a cancelled or failed export leaves the old one.
- **It runs in the background,** with a progress bar and Cancel. Playback stops for it. Stretched, pitched or reversed clips whose
  renders aren't made yet are rendered first, in the background too: the progress bar moves through them, and Cancel
  stops them. Escape asks before it stops
  the export ("Stop the export?"), and the window closed while it exports stops it and says so in a notice, so a
  stray key never throws a long export away without a word.
- **A plug-in that fails, fails the export.** A plug-in that crashes while the song renders fails the render, which
  names the plug-in. Nothing is written without it. One that is only slow is waited for, and named after 5 seconds, until
  the user cancels ([plugin-hosting.md](plugin-hosting.md#renders)). Cancelling does not wait for a plug-in either.
- **What the song plays without is said.** A plug-in that isn't installed, didn't load, or is off since a crash leaves
  its instrument silent or its effect out, in an export as in playback. Once the export is done the window names each
  with its track, in the colour of a warning, where the export would have heard it: not one that is switched off or
  whose track is frozen, not one where nothing plays, and not on a channel that isn't heard (a muted one is, where it
  sends before its fader). The master's are named only for the song and a share link, as stems are taken before it.
- The settings keep the format, sample rate, bit depth, bit rate and loudness choices.

### A part of the song

The window's **Part** list has the whole song, the loop where some bars are looped (whether or not looping is on), and
each section, with the bars it is in. It opens with the whole song each time: a part is this song's, not a choice for
the next. The song, its stems and its notes can be of a part, in every format; a share link takes the whole song.

- **As the song has it:** the song is played from its start, unwritten, up to the part. So what rings on into it is
  there, and a long note, an LFO and a delay line are where they are in the song. Where it ends, everything in the
  song stops: notes end, pedals come up, and automation and the tempo stay as they are there. An audio clip that plays
  up to there or past it fades out over the 3 ms before, so that nothing of a hit on the next bar is heard. What rings
  on then does so as after the song's end, for 10 seconds at most. In 32-bit float the part is, sample for sample,
  what the song's export has there, but for that fade, for the last 32 samples where automation moves across its end,
  and for the last milliseconds of what looks ahead, such as a limiter. A part that reaches past the song's end is as
  long as the song goes on.
- **As a loop** (the tick box beside the list, which is ticked for the loop): exactly as long as the part is, with no
  tail. The engine's own loop plays it round, unwritten, for as many whole rounds as 10 seconds take, one at the
  least, and then once more into the file. So the file's start has what rings on past its end, and it repeats without
  a gap. An audio clip that was split at one of its ends, as inserting or moving a section splits what crosses it,
  fades there as one in one piece does. One that begins or ends there by itself, such as a drum loop, plays from its
  first sample to its last.
- **Frozen tracks play through their devices again,** as a track's frozen file has in its echoes what the song plays
  after the part. A track plays its file all the same where one of those devices can't play now (a plug-in is missing,
  off or crashes, or a sound isn't there), or where its notes change a plug-in's program. Its echoes then stop where
  the part does. The plug-ins are lent to the export: what their notes make them change of their own, a control or a
  program, is no change of the song's, and they are as the song has them again when it is done, before the next export
  begins. What is random in a device is another take each time. Only a part at the song's end plays the files, whose
  tails are the song's.
- Its loudness, its true peak and Normalize are of the part alone.
- Its file is named after the song and it, "*project* (Chorus).wav", each part's its own ("Chorus 2" for the second of
  that name), and another as a loop, "*project* (Chorus Loop).wav". A name chosen for one stays with it while another
  is chosen. Making the same one again into its file doesn't ask; another into that file does.
- Its stems are those of the channels that play there, or may ring on into it, in "*project* (Chorus) Stems". A
  channel whose last clip ended 10 seconds before the part or longer has none, however long its echoes are. Muted
  clips don't count.
- As an MP3, a loop repeats without a gap only in a program that skips the silence an MP3 begins with, as Phazite
  does. The guide says to save one as a WAV or FLAC.

### Stems

Stems are a file for each channel that reaches the master: each track outside a bus, each bus with the tracks in it,
each track with what plays into it or is sent to it ([mixer.md](mixer.md#into-a-track-or-nowhere)), a reverb several
tracks send to as well. Together they add up to the mix without the master's devices.

- Each stem goes through its channel's devices, fader and pan. Its sends are in the stems of the channels they go to.
  A channel without an output has no stem: its sound is in those of the channels it reaches the master through.
- The tracks that feed a channel through a sidechain or a send play silently while it renders, so it sounds as it
  does in the mix.
- A channel that is muted, or that a solo leaves silent, has no stem.
- All stems start at the song's start, so they line up wherever they are imported, and run to its end with their own
  tails.
- Their format, sample rate and bit depth or bit rate are the song's. Normalize does not apply, so they keep their
  levels.
- They go into a folder named "*project* Stems" in the `Renders` folder, each file named after its channel and
  numbered in the mixer's order ("01 Kick.wav"). The folder is written beside the old one and swapped in only when
  every stem is complete. Exporting again replaces the folder, after asking, and the old one goes to the recycle bin.

A share link can have them too, with the master's sound in each ([sharing.md](sharing.md#its-stems)).

### MP3

For a song sent to someone or put online: 3:30 takes about 8 MB at 320 kbps, where a 24-bit WAV takes 56 MB.

- **One bit rate throughout:** 320 kbps unless 256, 192 or 128 is chosen, at 44.1 or 48 kHz, the highest rates MP3 has.
  Where a higher one is chosen for the other formats, an MP3 has half of it.
- **Its level is the song's.** LAME turns the sound down by itself at 128 and 192 kbps (0.45 and 0.26 dB), which Phazite
  undoes: on the music below, an MP3's loudness is within 0.1 LU of the WAV's at every bit rate. Samples over full scale
  are kept.
- **The ceiling holds in the file.** What an MP3 leaves out changes its peaks: on that music its true peak came out up to
  0.8 dB over the WAV's at 128 kbps and 0.1 dB at the others, and on masters limited hard up to 0.9 dB at 128 and 0.4 dB
  at the others. So a normalized MP3 is measured itself, and written again, lower by what it was over the ceiling and a
  little more, until it is under.
- **Its first note is where the song's is.** An MP3 begins with a silence that its coder and its decoder make, 25 ms
  here, and a tag in its first frame says how long the coder's is. Phazite writes the tag, and heeds it in every MP3 it
  opens: one imported starts with its sound, and is as long as it. Playback gives each sample at its place, the same
  however it gets there, and what is damaged in a file's sound is silent and moves nothing. JUCE's own reader does none
  of this (`src/model/engine/Mp3File.h`, JUCE workaround W97).

**The encoder is LAME's,** its release 4.0 at its quality setting 4. It was chosen on 2026-12-28, by measuring free
encoders on 16 stretches of music, of 6 to 8 seconds: three of House Groove's mix and four of its stems, two singers,
six from released songs, and sharp clicks. The table has the noise the coding adds, against the most that the music
hides (in dB, lower is better), and the share of moments in which some of it may be heard. The numbers are a model's of
the ear; nobody compared the files by listening. Two programs that predict listeners' scores, Zimtohrli and ViSQOL, put
the encoders in the same order.

| kbps | LAME 4.0, quality 4 | LAME 4.1 | LAME 3.100 | Shine, as FFmpeg comes with it |
| --- | --- | --- | --- | --- |
| 128 | -9.9 dB, 7.5 % | -9.2 dB, 8.2 % | -10.0 dB, 9.0 % | 0.3 dB, 95 % |
| 192 | -15.4 dB, 1.6 % | -13.9 dB, 2.2 % | -15.6 dB, 1.8 % | -3.6 dB, 49 % |
| 256 | -20.4 dB, 0.4 % | -18.6 dB, 0.7 % | -20.5 dB, 0.7 % | -7.4 dB, 15 % |
| 320 | -24.4 dB, 0.3 % | -21.3 dB, 0.3 % | -24.4 dB, 0.3 % | -10.4 dB, 9 % |

- **LAME 4.1** (December 9, 2026) is the newest, and at a constant bit rate it leaves 11 to 16 % of the room in each file
  empty, where 4.0 leaves 5 %.
- **LAME 3.100** (2017), which many programs still use, is as good as 4.0 and takes three times as long.
- **LAME's slower settings** (0 to 3) measured no better, and smear hi-hats at constant bit rates, which
  [its makers know of](https://sourceforge.net/p/lame/bugs/516/) and advise 4 against.
- **Shine** is made for small processors. Its newest source says that it has drawn level with LAME, which was not measured.
- **Helix** is under RealNetworks' licence, which can't be joined with Phazite's.

Phazite's own files measure as 4.0's in the table. A song of 3:30 takes about 2 seconds to encode.

### MIDI

**MIDI: the notes of each track** in the window's first list writes a Standard MIDI File of the song or a part of it.
**Export as MIDI File** in a clip's right-click menu (`clip.exportMidi`) writes the notes of the selected clips alone.

- **In it** is a track for each of the song's that is heard and has notes there, in the song's order, under its name.
  Its notes are as the song plays them: cut to their clips, each pitch of a channel once at a time. With them are the
  controllers, the pitch bend, the pressures and the program changes recorded with them, each on its channel. A track
  before these has the tempo, the time signatures and the named sections, as markers.
- **Not in it** is any sound: no instruments, effects, audio clips or automation. A slide note is left out and a
  portamento note is a plain one, as MIDI has neither; the window says how many, in the colour of a warning.
- **Time:** 960 ticks to a quarter note. A tempo that holds is one event. A ramp is as many as it takes for every note
  to be within about a quarter of a millisecond of where the song has it, each from a 64th of a beat to a whole note
  long.
- **A part** begins with what sounds and is set there: a note that sounds on into it starts with it, after the last
  value of each controller, the bend, the pressures and the program from before, and of each parameter that two
  controllers choose, a bend's range among them. At its end notes end and pedals come up. It is never a loop.
- Nothing plays for it, so the song plays on, and the window hides what is a sound's: format, sample rate and
  loudness. As with a share link, the next export doesn't start with this choice.
- **The selected clips alone:** from the first one's start to the last one's end, with a track for each of theirs,
  muted or not, as they were chosen by hand. The file is named after the clip, after their track where several share
  it, or after the project, and goes into the `Renders` folder beside what is there, never in its place. A notice
  names it.
- Imported again, a clip written so holds the same notes and controllers.

## M4A files, iPhones' voice memos among them

An iPhone records its voice memos as M4A files: sound in an MP4 file, coded in AAC, or in Apple Lossless where that is
chosen in its settings. Many shops and programs write such files too. Windows and Linux bring nothing that JUCE reads
them with, so Phazite does it itself (`src/model/engine/M4aFile.h`).

- **What it reads:** `.m4a` files and `.qta` ones, the QuickTime recordings that newer iPhones make, in AAC-LC or in
  Apple Lossless, in up to 5.1 channels. They go wherever a sound can: the song, the browser, a sampler, a reverb, an
  amp's cabinet.
- **The sound starts where it starts in the file:** the silence that a coder puts before it, a few hundredths of a
  second, is left out, as the file tells of it. Each sample is at its place, the same to the last bit however playback
  gets there. A Mac plays such a file as Windows and Linux do, as its own reader comes after Phazite's.
- **Edited and joined files:** of a file with a list of edits, what the list has is heard, without the silence it may
  have between two. In a file that a program joined of several without coding them anew, sounds in Apple Lossless
  follow on each other without a gap. Those in AAC have what each one's coder put around it, as in other programs:
  nothing in the file says what of it is silence. A list of more than 1000 edits isn't followed, and the whole sound
  is heard.
- **Of several tracks of sound** it plays the first that it can read, those last that the file has switched off. By
  what people found who took such files apart, an iPhone's spatial recording, in Apple's own APAC, has a copy in AAC
  beside it: that copy plays.
- **Not read,** and told as such: HE-AAC and the rarer forms of AAC, other codings, and files protected against
  copying. Phazite doesn't take the `.mp4` and `.mov` files of videos at all, and says nothing of them: an import
  copies the file into the project, and a video is large for its sound.
- **A damaged file** plays what can be made out of it, and the rest is silent. No number in the file is believed
  further than the file goes, so it costs no more memory or time than it is long. And a file of any kind that says it
  is longer than a day in stereo, and than its bytes could be of any sound, isn't read: the waveforms take memory by
  what it says.

**The decoders are Phazite's own,** written for these two codings alone (2027-01-01). The free ones that exist didn't
fit: FFmpeg's and libxaac are far larger; FDK-AAC's licence can't be joined with the GPL by the Free Software
Foundation's list; FAAD2 has a row of memory faults on made files behind it (CVE-2018-19502 among them). The
systems' own differ from one another, and Linux has none. Phazite's were checked against the standard's formulas and
against FFmpeg, on files of two encoders (FFmpeg's and Fraunhofer's) and on thousands of made packets with each part
of the coding in them (`tests/M4aFileTests.cpp` keeps the first of these checks). No recording of a real iPhone was
there to try, so that is a [hand check](../hand-checks.md).

**A file with nothing to play,** of any kind, makes no track when it is dropped into the song, and no copy of it stays
in the project. A notice names it and says why: it can't be opened, is damaged or protected, is in a coding that Phazite
can't read, or has no sound or no notes in it.

## Freeze

**Freeze Track** (`track.freeze`, in a track's menu) renders the track's notes or audio through its instrument and
devices, up to its fader, and plays that file instead, so that its devices take no CPU.

- The fader, pan, mute, solo, the sends and the devices after the frozen part keep working. A send, before the fader
  or after it, takes the sound after the devices, the frozen file's included.
- The frozen part stops before a device that listens to a sidechain, so that it keeps hearing the other track live.
- **A frozen track shows it:** a mark in its header, which unfreezes it at a click, and its frozen devices greyed,
  their controls off and their plug-in windows closed.
- **What plays is what is shown:** changing what a frozen track froze (its clips or notes, or a frozen device, also
  by undo or redo) unfreezes it, so its sound follows the change.
- **Freezing and unfreezing are not undo steps.** A track keeps one frozen file, so undo could otherwise bring back
  a frozen state whose file a later freeze had replaced.
- It renders in the background, with a progress window and Cancel, its clips' renders made first and its tail ended as
  an export's are.
- The frozen sound is kept in the project's `Cache` folder, so a frozen track opens frozen. Without its file, the
  track opens unfrozen.
- Buses and folders are not frozen, nor a track others play into or send to (what comes in would be frozen into it): it
  says which, to be sent elsewhere first. A track that comes to have something come in unfreezes.

## Bounce in Place

**Bounce in Place** (`track.bounceInPlace`, in a track's menu) renders a track through its instrument and devices,
before its fader, from the song's start to the end of its last clip and its tail, into a file in the project's
`Audio` folder.

- The file plays on a new audio track right under the original, named after it with "(Bounce)", in its colour, with
  its fader, pan and output, and the automation and modulation of its fader, copied. Its sends move to the new track,
  with their automation and modulation: the original is muted, and a muted track's sends before its fader go on, so a
  copy left on it played the sound twice where it goes. Undo gives them back to the original.
- The original is muted, and shown as it was (its rows are view state, which no undo step holds, so the bounce leaves
  them alone and Undo gives back exactly what was): nothing is lost, and nothing hidden plays. A muted track plays on
  underneath, its instrument and effects too ([mixer.md](mixer.md#mute-and-solo)), so the original is also frozen,
  the bounce its frozen file, where all its devices can be (none listens to a sidechain): it then costs a file's read
  at most.
- It is one undo step, "Bounce in Place", which takes back the mute and the freeze with the new track.
- A device that listens to a sidechain hears its source while bouncing.
- Folders and buses are not bounced: their sound is their tracks', and stems export it. Nor is a track others
  play into or send to, for the same reason.

Consolidate, which joins clips into one, is in [playlist.md](playlist.md).

## Clean Up Unused Audio

**Clean Up Unused Audio...** (File menu, `project.cleanUpAudio`) lists the files in the project's `Audio` and
`Generated` folders that neither the song, nor its file as saved, its autosave or a backup, nor any version or branch
of its history plays, and deletes the ticked ones. It looks in the background; its Delete works in the background too,
the window held meanwhile as for any work it waits for (a progress window after a second, whose Cancel and Escape stop
it between two files), and keeps any file that the song, a saved file or a version plays as it deletes. Neither its
look nor its Delete runs while an audio file's work is under way (an import's copy is in the `Audio` folder before a
clip plays it), as while it records, while a version is open, or while the versions are read or written; it says why. It
looks through those folders without going through a link in them (a junction or a symbolic link), which leads out of
them or to another of their folders: a link is never offered, nor anything reached only through it, and a file found
by its own path counts as played where the song, a saved file or a version plays it by any path that leads to it,
through a link or not, so a sound the song plays is never offered, under its own name or another. A folder the cloud keeps (OneDrive's) is looked through as a folder.

## DAWproject

DAWproject is an open exchange format that other DAWs open. Phazite writes version 1.0 of it: a zip of
`project.xml`, `metadata.xml` and the files they name.

### Export

**Export as DAWproject...** (File menu and the Versions view, `version.exportDawProject`) writes the song as it
is, or the version selected in the history, into the project's `Renders` folder ("*project* - *version*.dawproject").

- **What goes in:** the tracks, folders (a bus as a submix), the sends, and the master; each channel's volume, pan,
  mute, solo and output (the bus or the track it plays into, as its destination; none for one without an output), a
  track that only takes in others (but not a drum pad's own) as an effect channel; MIDI clips' notes; audio clips'
  files with their fades; the tempo and time signature with their changes; sections, as markers; the faders' volume
  and pan automation and the sends' level automation; and VST3 plug-ins, each with its state as its `.vstpreset` and
  its automation.
- **Automation plays as in Phazite:** DAWproject joins a lane's points with straight lines in the lane's unit (a
  linear gain for a volume or a send, from 0 to 1 for a pan or a plug-in's parameter), or holds a point to the next.
  Phazite draws its lines along the control's travel, and bends them, so the export adds points along each line until
  those straight lines stay within 0.1 dB of what Phazite plays (a thousandth of the range on a pan or a plug-in's
  parameter; a level below -80 dB counts as -80 dB), halving a line at most twelve times. A straight line on a pan or a
  plug-in's parameter needs none; one on a send from silence to 0 dB takes about forty points. A line bent all the way is
  written as a hold and a jump. Import doesn't read automation (below), so nothing reads these points back.
- **What another DAW can't play is bounced:** Phazite's own devices and containers, a plug-in of another format,
  modulation, an audio clip's gain, stretch, pitch, reverse or takes, and a frozen track. The track's
  sound, before its fader, goes onto an audio track of its own beside it, and the track itself is muted with its
  notes and clips kept.
- **What is left out:** a bus's or the master's devices that can't be played, and what DAWproject has no place for
  (a note's mute, slide and glide, a clip's controller events, a fade's shape). The file's comment says what was
  left out.

### Import

**Import DAWproject...** (File menu, `project.importDawProject`) opens a DAWproject file as a new project.

- A file that was exported from a version of the open project comes back as a branch from that version, showing only
  what the other DAW changed. It takes notes, faders, mutes and tracks added or taken away. Its devices, automation
  and audio clips stay the version's. What DAWproject can't hold stays as the version had it, instead of counting as
  removed.
- A new project made from a file gets no plug-ins or sends from it. It takes notes, faders, mutes, audio clips (an
  audio file once, however many clips play it; Bitwig Studio's clips stretched by their warps follow the tempo at the
  tempo the warps give them), the tempo and the time signature with their changes, and the markers. A time-signature
  change starts a bar where the file has it, the bar before it cut short where it falls inside one, as Phazite's own
  changes stay with the music; one a hair from a bar line, as another program's rounding writes it, goes onto the line,
  and at most 1,000 are taken, more than any song has use for. A MIDI file's are taken the same. What it couldn't bring
  in is told by track when it opens: devices and plug-ins by name, sends, an output into another track or none,
  automation, groups, and audio it couldn't take; and, for the song, a time signature Phazite can't hold (it takes 1 to
  32 beats of a half, quarter, eighth or sixteenth note) by name, and changes past the 1,000.
- A track of the file's that holds both notes and audio comes in as two, as audio and notes don't share a track in
  Phazite: its notes on one, its audio on one beside it named `<name> (audio)`, with the same colour, fader, pan and
  mute, playing where the first plays.
- The bounces an export added come back as nothing: they are what Phazite plays itself. Each track's id tells where it
  is as the export gives it: a bounce's ("t12b") beside its track's ("t12") is a bounce, renamed or not, and a track's
  own ("t12") never is, so a track of the user's named "Bass (bounce)" is the user's. A track with an id of another
  DAW's (one it added, or every track where it gave them ids of its own) is told by its name: a track named after the
  one beside it with " (bounce)" after is a bounce.
- A `.dawproject` file offers Phazite in its Open With menu, without taking the file type from another DAW.

## Decisions

- A project is a folder, not a single file, so that recordings and renders have a place and the song stays small.
- A new project is untitled until its first save asks where it goes, so that starting a song asks nothing.
- Auto Save is on by default, and a project keeps versions from its start, so that work is neither lost nor needs
  remembering. Backups are made at most every 10 minutes under Auto Save, and kept by age on the automatic saves' schedule,
  so that they reach back a month and there is one rule to learn; a count of ten turned over in under two hours.
- Files are written whole or not at all, with a flush to the disk, because a failed write must never leave a cut
  file where a whole one was, nor pass for one that worked.
- View state and how the song plays are saved but are not changes, so that scrolling or looping never asks to save.
- MP3 beside WAV and FLAC (the owner, 2026-11-17; it was declined before), for the drafts producers send, written by the
  best free encoder there is (the owner, 2026-12-28). It was chosen by measuring, which is why it isn't the newest LAME.
- Normalize is one gain and never limits; a mix that can't reach its target is reported, not squashed.
- Tails end by silence measured against the devices' own tail lengths, with a cap, rather than a fixed length.
- A plug-in that crashes or hangs fails the render rather than leaving a silent part in the file. One that was missing
  before it began doesn't, as the song plays without it then too, but the window says so.
- A part is exported as the song has it, not started cold at its first bar: a section without the reverb it starts in
  isn't that section. A loop is another thing, and has its own tick box. The list has what is marked in the playlist
  already, the loop and the sections, in place of fields for a start and an end.
- MIDI is one of the things the window exports, not a format beside WAV: it has no rate, depth or loudness to choose.
  A song's file leaves out what is silent, as its sound does; a clip's has it, as choosing a clip says enough.
- Freeze is before the fader and is not an undo step; Bounce in Place is an undo step and keeps the original, muted
  and frozen.
- A render leaves out what it can't hear: a strip that is silenced and feeds nothing heard (no send that sends, no
  sidechain that is heard, no pad's track) costs an export, a stem, a freeze or a bounce nothing, as nothing can
  unmute during it; a stem plays only what reaches its channel.
- `.phazite` stays Phazite's own format. DAWproject can't hold modulators, the chord lane, containers' macros or
  Phazite's devices, so it is for exchange, with a bounce beside what another DAW can't play.
- No backward compatibility before the owner says it starts, so the format can still be made clearer.

## Not built

- Format versions, upgrades of older projects and the handling of a newer Phazite's projects: Planned, when
  compatibility starts.
- A DAWproject's plug-ins, sends, automation and groups as folders, and clips with more than two warps, imported into
  a new project: Planned, after v1.
- Warp markers in DAWproject files: Planned, in roadmap step S5.8.
- More bouncing (Paste Bounced Audio, a selection of clips bounced to a new track): Declined (the owner, 2026-12-04).
  Consolidate, Bounce in Place and resampling (roadmap step S5.17) cover it.
- Archives of a project that include its media: Planned, after v1.
- The window layout saved with the project: Planned; the settings keep it for the app.

## In the code

- `src/model/project/internal/Project.h`: the project folder, `Project::create()`, `open()`, `save()`, the autosave,
  Auto Save (`AutosaveTimer`), backups, `openWithSong()`, `readNewestBackup()`; `src/model/project/internal/SongLoader.h`:
  the loader (`readSongText()`, `makeDocumentConsistent()`, `loadSong()`).
- `src/model/base/WholeFile.h`: `writeWholeFile()`; `src/model/base/KeptByAge.h`: what the backups and Local History
  keep as they grow old.
- `src/model/project/internal/UnsavedProjects.h`: untitled projects' folders and what a crash left in them.
- `src/model/project/ProjectContext.h`: the open project as commands and views find it.
- `src/app/ProjectSession.h`: opening, saving, closing and their questions; `src/app/SessionState.h`: what the session
  is doing, and what it does when asked for something while it waits; `src/app/RunMarker.h`: whether the last run
  closed properly.
- `src/model/base/Song.h`, `src/model/base/internal/Schema.h`, `src/model/base/internal/SongText.h`: the song, its
  names, and how it is written as text.
- `src/player/project/Export.h`, `internal/Export.h`: Export Song and stems; `ExportPart.h`, `internal/ExportScope.h`:
  what of the song it takes, and the parts there are; `internal/LeftOutPlugins.h`: what it says it played without;
  `src/ui/shell/ExportPanel.h`.
- `src/player/project/internal/Mp3Writer.h`: an MP3 written with LAME (`external/lame/`); `src/model/engine/Mp3File.h`: an
  MP3 read in place.
- `src/model/project/internal/MidiFileWriter.h`: the song's notes, or the selected clips', as a MIDI file.
- `src/player/playback/internal/OfflineRender.h`: the song or a part of it played offline, its tails and its plug-ins'
  failures; `src/engine/core/PlanEnd.h`: what it plays made to end where a part ends, or to go round it.
- `src/player/mixer/Freezing.h`: Freeze Track and Bounce in Place; `src/model/mixer/FreezeModel.h`, `internal/Freeze.h`:
  the tracks that are frozen; `src/model/base/Progress.h`, `src/ui/shell/ProgressPanel.h`: the progress window that the
  renders and the project's waits show in.
- `src/model/project/UnusedAudio.h`, `src/ui/shell/CleanUpPanel.h`: Clean Up Unused Audio.
- `src/model/project/internal/DawProject.h`, `src/player/project/internal/DawProjectExport.h`: DAWproject export and
  import.
- Tests: `tests/ProjectTests.cpp`, `tests/WholeFileTests.cpp`, `tests/ExportTests.cpp`, `tests/ExportPartTests.cpp`,
  `tests/ExportPartWindowTests.cpp`, `tests/LeftOutPluginsTests.cpp`, `tests/Mp3FileTests.cpp`,
  `tests/MidiFileWriterTests.cpp`, `tests/MidiExportTests.cpp`, `tests/FreezeTests.cpp`, `tests/CleanUpTests.cpp`,
  `tests/DawProjectTests.cpp`, `tests/GoldenFormatTests.cpp`; for files from others,
  `tests/InconsistentProjectTests.cpp`, `tests/FuzzTests.cpp` and `tests/SongCheck.h`.
