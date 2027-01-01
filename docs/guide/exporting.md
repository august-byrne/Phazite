---
title: Exporting
description: Exporting the song or its stems, sharing it by a link, and moving songs between DAWs as DAWproject files.
sidebar:
  order: 11
---

## Export Song

**File > Export Song** (**Ctrl+Shift+R**) opens the Export window.

| Setting | Choices |
|---|---|
| **Export** | **The song**, **Stems: a file for each channel** or [**Share link: a page that plays it**](#share-link) |
| **Format** | **WAV**, **FLAC (lossless, smaller)** or **MP3 (small, for sharing)** |
| **Sample rate** | 44.1, 48, 88.2 or 96 kHz, for an MP3 44.1 or 48 kHz |
| **Bit depth** | WAV and FLAC: **16-bit, dithered**, **24-bit** or **32-bit float** (WAV only) |
| **Bit rate** | MP3: **320 kbps (best sound)**, **256 kbps**, **192 kbps** or **128 kbps (smallest)** |
| **Loudness** | **Normalize** brings the song to a **Target** and keeps its true peak under a **Ceiling** |

Phazite remembers your choices for the next export.

**File > Check Mix** finds the likely problems of the mix before you export it ([Checking the mix](mixer.md#checking-the-mix)).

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

## Share link

Phazite's sharing server isn't online yet. Until it is, Phazite doesn't show what this part describes.

A share link opens a page that plays your song in any web browser, on a phone too. Your listeners can leave notes at exact times, and everyone with the link sees them.

1. Open the Export window and choose **Share link: a page that plays it** under **Export**.
2. Check the title and the version, such as "Louder drums". Phazite fills in the project's name, and the name you gave the version you're on, or "Mix".
3. To let your listeners hear parts of the song on their own, tick [**Include Stems**](#let-your-listeners-switch-the-stems).
4. Click **Share**. Phazite makes the sound, sends it and copies the link.

Then paste the link where your listeners get it.

- Anyone who has the link can listen. There's no passcode yet.
- Only the sound goes, with the title, the version, the bars and the sections, and the stems if you include them. Nothing else of the project is sent.
- The project keeps the [version](versions.md) of the song you shared. If you've changed the song since its last version, Phazite saves a new one, named as the mix is. That's how you get back to it from [a listener's note](#your-listeners-notes-in-the-song).
- A link ends 30 days after you last sent something to it. Its notes go from the page with it.
- You can share 25 songs at a time, each up to 45 minutes long.

### Let your listeners switch the stems

With **Include Stems** ticked, the page has a **Stems** button. There your listeners switch each stem off and on, or hear it alone, in time with the song: to check the bass, say, or to sing along without the voice. While all of them are on, they hear the finished mix.

- There's one for each track or bus, as in [an export of stems](#stems). On the page they also have the sound of the master's effects, so together they sound like the song.
- Anyone who has the link can save the stems too. So Phazite only sends them if you tick the box.
- Sending takes longer, as the stems together are larger than the song.
- Only the newest mix on a link has stems. If your listeners have some now, Phazite ticks the box for the next mix.
- A song needs at least two stems and can have up to 32. Together they can play for about two hours, such as 30 stems of four minutes. If a song has more, put some tracks into a bus.
- They play in Chrome and Edge, in Firefox on a computer, and in Safari from version 26 (on an iPhone, from iOS 26). Other browsers play the song without them.

### Your listeners' notes in the song

What your listeners write shows in the song too, on a strip above the tracks, at the bar it's about. While the project is open, a new note shows up moments after someone writes it, and a notice tells you.

- **Click a note** to go there and read all of it, with who wrote it and about which mix. Notes close together share one mark. Click it again to get to the next. A dot marks what you haven't read yet.
- **A note about one stem** says which: your listener heard that one alone when they wrote it. Clicking the note also selects its track, and the clip editor in the lower panel shows that track's clip at the bar.
- **Reply** answers it. Press **Enter** to send, or **Shift+Enter** for a new line. Everyone with the link sees your reply under the note, marked as the creator's, and can write back. If you type your name, the next reply starts with it.
- To change or delete your reply, click the **...** beside it. You can delete anyone's reply there.
- **Open Version** brings back the song as that listener heard it, at the note's bar. The button is then **Back to Now**, which returns to your song as it is. **A/B** (**N**) switches between the two. If the version can't be opened, hold the pointer over the button to see why.
- Tick **Done** when you've dealt with it. It leaves the strip, and the page shows it ticked off. If someone replies to it later, it comes back until you've read the reply.
- **Delete...** removes a note and its replies for everyone who has the link.
- The **Project** view in the left panel lists all the notes, with those that are done.
- **File > Listener Notes** goes to the next or the previous one, replies to one, marks all of them as done and looks for new ones. You can give these commands [keys of your own](keyboard.md).

A reply says **Not sent yet** until the server has it. You can go on working: while the project is open, Phazite sends it as soon as it can.

Turn **View > Listener Notes** off to hide the strip. Phazite then no longer checks for new notes by itself.

The notes aren't in the project, so whoever gets it from you doesn't get them. Phazite keeps them on this computer, also after the link has ended. If you've moved parts of the song since, a note stays at the number of its bar.

### Send the next mix

When you've changed the song, share it again. **Send to** starts at the link the song already has, so your listeners find the new mix on the page they know. They hear it first, can switch to the ones before, and see their notes on all of them.

- To give the new mix to other people, choose **A new link** under **Send to**.
- Phazite suggests the next name, such as "Mix 2". Type over it to say what changed.
- A link holds your five newest mixes. If one has to go to make room, the window says which.
- Each mix is there for 30 days, and the link lasts as long as its newest one. A new mix doesn't count as another song.

Phazite remembers on this computer which link a song has. The project doesn't hold it, so you can pass the project on without giving the link away.

### The songs you share

**File > Shared Songs...** lists them, the newest first. It shows how many of the 25 you share. For each song you see when you shared it, how many mixes, stems and notes it has and in how many days it ends.

- **Copy Link** copies the chosen song's link again.
- **Open Page** opens its page. A double-click does the same.
- **Stop Sharing...** ends its link at once and makes room for another song. Its page goes, with the mixes and the notes on it. The notes Phazite has read stay in the song.

The Export window's **Shared Songs...** button shows the same list. **Back** returns to the song you're about to share.

You don't need an account. Phazite knows your songs by a key it keeps on this computer. That's why the list doesn't show what you shared from another one.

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
