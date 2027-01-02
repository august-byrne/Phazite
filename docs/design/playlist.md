# The playlist

*Design section 6.*

The playlist shows the whole song: its tracks down the left, their clips along a time line, the song's sections over
the bar numbers and the automation lanes under their tracks. Clips are arranged, cut and copied here; what is inside a
clip is edited in the lower panel ([piano-roll.md](piano-roll.md)).

## Status

| Feature | State | Note |
| --- | --- | --- |
| Smart Tool (trim, fade, select time, move, crossfade by where a drag starts) | Built | |
| Draw, Paint, Slice, Slip, Mute, Delete, Select and Zoom tools | Built | |
| Time range selected across tracks | Built | |
| Split, duplicate, alias, make unique, delete, close gap, insert and remove time | Built | |
| Nudge and quantize clips | Built | |
| Reverse, normalize, clip gain, fades with four shapes, crossfades | Built | Audio clips |
| Consolidate, Bounce in Place | Built | |
| Overlapping clips shown one under another, all playing | Built | |
| Clip tags and marks in place of name strips | Built | |
| Track headers: add, move, colour, rename, collapse, pin, resize | Built | |
| Shrink Other Tracks | Built | |
| Level strip on each track header | Built | |
| CPU readout on each track header | Planned | No roadmap step; the status bar's CPU names the tracks that take the most |
| Folders and buses as rows without clips; a thin row for what has nothing of its own to show | Built | |
| Sections in the time bar | Built | |
| Loop strip in the rulers, Loop Selection, Loop Section | Built | |
| Time signatures along the song, as flags in the rulers | Built | |
| Follow Playback, Scroll Continuously | Built | |
| Adaptive grid, triplets, snap, to other clips' starts and ends too | Built | |
| Page Down and Page Up from section to section | Built | |
| Overview strip as the horizontal scroll bar | Built | |
| Zoom to Selection, Zoom Back | Built | |
| Clip picker (a searchable list of every clip) | Planned | No roadmap step |
| Linked tracks: a folder's tracks edited as one | Planned | Roadmap step S7.10 |
| Dropped files with nothing to play | Built | No track is made for one and no copy stays in the project; a notice names it and says why ([which files play](projects-saving-export.md#m4a-files-iphones-voice-memos-among-them)) |
| Audio and MIDI clips kept on separate tracks | Built | Dropped files go to a track of their kind, or a new one below, which the lanes show and the hint bar says; a clip dragged or drawn onto a track of the other kind (or a folder, the master) stays where it can go, and the hint bar says why |

## What it shows

From the top: the overview strip, the time bar (the sections over the bar numbers, with the button that adds a track,
Shrink Other Tracks and Collapse All beside it), what listeners wrote about the song while there is some of it to deal
with ([sharing.md](sharing.md#what-listeners-wrote-in-the-song)), the tempo lane while the song has tempo changes
([window.md](window.md#tempo-changes-along-the-song)), the chord lane while the song has chords
([chords.md](chords.md)), then the tracks, with the sections drawn faintly behind them.
Its tools, Snap, the grid and Follow Playback are in its area's tab row ([window.md](window.md#tools-in-the-tab-row)).

While the song has no tracks, the lanes say how to start: drag an instrument or a sound there from the browser,
double-click for an empty track, or open an example song from the Help menu.

## The Smart Tool

The Smart Tool is the default pointer. Over a clip, where the drag starts decides what it does:

| Where on a clip | Dragging does |
| --- | --- |
| Left or right edge | Trims the clip |
| Top-left or top-right corner of an audio clip | Draws a fade-in or a fade-out |
| Upper half | Selects a time range (a clip on a short track has no upper half: all of it moves) |
| Lower half | Moves the clip; Ctrl copies it, Ctrl+Shift makes an alias |
| The boundary between two touching audio clips | Draws a crossfade, as long as twice the distance dragged from the boundary |

On empty space:

| Gesture | Does |
| --- | --- |
| Drag | Selects a time range across tracks; with Ctrl, the clips a rectangle touches, added to the clips selected |
| Click | Selects the track, and Ctrl+click adds it to the selection (Phazite's and Ableton Live's keymaps); places the clip used last (FL Studio's keymap, where a plain drag moves the new clip and a time range is selected on the ruler, or from a clip's upper half) |
| Double-click on a track with an instrument | Makes an empty MIDI clip a bar long |
| Double-click under the last track | Adds a track |
| Click a clip | Selects it, and shows its editor in the lower panel where that panel shows ([window.md](window.md)) |
| Double-click a clip | Shows it in its editor, opening the lower panel if it is hidden |
| Middle drag | Moves the view, sideways and up and down; never edits |
| Right-click | Opens the menu; in FL Studio's keymap it deletes clips, and Shift+right-click opens the menu |
| Wheel | Scrolls; Shift+wheel sideways; Ctrl+wheel and a trackpad's pinch zoom around the pointer; Alt+wheel makes every track taller or shorter |

Right-click deleting, click placing and whether a selected time range loops are settings of a keymap (`rightClickDeletes`,
`clickPlacesClips`, `selectionLoops`).

While something is dragged, the hint bar says where it is: a clip's start or end with its length, a time range's and a
loop's start, end and length, where a section or a chord would go, and a tempo change's tempo and place.

Dragging anything (clips, edges, ranges, tracks, sections, automation points, the playhead) near or past an edge of the view
scrolls it along, faster the further out the pointer is, once a frame of the display, what is dragged staying under the
pointer in each frame. What is dragged in, a file or an item of the browser's, scrolls it from inside its edges
([window.md](window.md#design-language)): up and down to any track, and, for what goes in at a beat (a sound, a MIDI
file), along the song, past its end too. A device or a preset goes on a track, so it scrolls the tracks alone, as
anything held over the headers does; over the pinned tracks, which stay in view, the song alone scrolls.

**A move keeps an item's offset from the grid.** With Snap on, a clip moves by the grid's steps from where it was, so
one that is off the grid stays as far off it, and a drag straight up or down changes no time. Alt moves freely, and
Quantize puts a clip on the grid. Edges (a trim) snap to the grid's lines. **Other clips' starts and ends** in view
catch a clip as the grid's lines do, by its own start or end as it moves, and by the edge trimmed; and a file as it is
dropped. The nearest to the pointer's place counts, a clip's edge only from 6 pixels, so that a grid line beside one
can still be had, and one less than a pixel from the grid's line is that line. None catches until the pointer is
further than that from the press, so that a click that slips takes a clip nowhere. A thin line in the accent colour
down the tracks says that an edge was caught. Clips that move together don't catch each other, a clip catches the copy
dragged off it, and those a collapsed folder's row draws catch nothing. A drag that copies makes its copies only once
it moves them; a drag that ends where it began is a click and makes no undo step.

## The other tools

| Key | Digit | Tool | Does |
| --- | --- | --- | --- |
| Esc | 1 | Smart | As above |
| P | 2 | Draw | A click places a copy of the clip used last |
| B | 3 | Paint | A drag places copies of it, one after another |
| C | 4 | Slice | A click splits a clip |
| S | 5 | Slip | A drag moves what is inside a clip; the clip stays where it is |
| T | 6 | Mute | A click mutes or unmutes a clip |
| D | 7 | Delete | A click deletes a clip, and so does dragging over clips |
| E | 8 | Select | A drag selects the clips a rectangle touches; Ctrl adds to the clips selected |
| Z | 9 | Zoom | A click zooms in, Alt+click out, a drag zooms to the range dragged; Zoom Back takes each back. Its button shows only while it is in use |

- The letters are FL Studio's. The digits never play notes, so they work while the computer keyboard does.
- A tap of a tool's key switches to the tool. Holding the key while using the mouse keeps the tool only until the key
  is let go, or until a drag still going on then ends.
- A held key repeats only the commands that take a step (nudging, zooming, moving through tracks, undo).
- The tool in use shows in the tab row and in the hint bar.
- Zooming needs no tool: Ctrl and the wheel, the grips at the ends of the overview's part in view and the keys zoom with
  any.

## Editing commands

| Command | Key | Does |
| --- | --- | --- |
| Split | Ctrl+E | Splits the clips in the selected time range at its edges, or the selected clips at the playhead; a clip only where both halves are long enough for a clip (a MIDI clip's 1/64 of a beat or more, an audio clip's more than a millisecond) |
| Duplicate | Ctrl+D | Copies the selection right after it; selected tracks are copied below themselves |
| Duplicate as Alias | | Copies the selected clips or sections as aliases |
| Make Unique | | Turns the selected aliases into separate clips |
| Delete | Delete | Deletes the selection; what a time range would leave of a clip that is too short for one goes with it |
| Delete and Close Gap | | Deletes the time range or clips and moves what comes after back |
| Insert Time | Ctrl+I | Inserts empty time as long as the selected range, on every track |
| Remove Time | Ctrl+Shift+Delete | Removes the selected range from every track |
| Cut, Copy, Paste | Ctrl+X, C, V | Notes, a time range or clips, with the automation under the clips; Paste puts them at the playhead |
| Mute | 0 | Mutes or unmutes the selected clips |
| Nudge Left, Nudge Right | Left, Right | Moves the selection a step of the grid |
| Quantize | Ctrl+U | Moves the starts of the selected clips to the nearest grid line |
| Reverse, Follow Tempo, Normalize, Quantize Audio | | For the selected audio clips ([piano-roll.md](piano-roll.md#the-audio-clip-editor)) |
| Linear, Convex, Concave, S-Curve Fades | | The fade shape of the selected audio clips |
| Consolidate | Ctrl+J | Joins the selected clips on each track, or what lies in the selected time range, into one clip |
| Bounce in Place | | Renders the selected track through its devices onto a new audio track under it, and mutes the original |

- **Duplicate with a time range selected** copies what lies in it, on its tracks, right after it, cut at the range's
  edges (the originals are not cut). Each piece replaces what it lands on, and the range moves to the copy, so
  Duplicate again repeats it. Undo puts the range back.
- **Consolidate** makes a MIDI clip of the notes as they play, or one audio file rendered from the audio clips before
  the track's devices, as one undo step.
- A clip's gain is set in the inspector and in the audio clip editor.

## Clips

**An alias** is a linked copy of a clip: editing the notes of one edits them all. Make Unique breaks the link.

**Clips that overlap all play,** mixed together, so a sample's tail rings on under the next copy of it. The playlist
shows them one under another in the track's row:

- Clips that overlap, directly or through others, share the row out into as many sub-rows as they need. A clip that
  overlaps none has the whole row.
- The clip made first takes the highest free sub-row. Dragging a newer clip over it never moves it.
- Two audio clips that overlap only where one fades out and the other fades in (a crossfade) share a sub-row, and the
  crossfade is drawn where they meet.
- It is view only: nothing is saved, there is no undo step, and playback does not change.

**How a clip looks:**

- It fills its row down to the line under the row. It is see-through, its track's colour at half strength inside an
  opaque edge of that colour, so that the grid and the sections' lines show through it. Its contents are drawn in
  black or white, whichever reads on the colour. It is drawn a pixel short of its end, so that two clips side by side
  have a line between them.
- A clip always has its track's colour.
- There is no strip for its name. A **tag** at its top left shows its name only where that says more than its track's
  header: a name of its own, a sample's file name that is unlike its track's, or the take it plays of how many were
  recorded round a loop. A name like its track's shows no tag: the same words apart from capitals and separators, and
  apart from a tempo or a key that only one of the two names gives ("Shaker 82 BPM" over a track called "Shaker").
  "Shaker 2", another tempo or another key still shows.
- The tag stays at the playlist's left edge while its clip scrolls past it.
- At the top right, a **link** marks an alias and a **metronome** a sample that follows the tempo, quieter than the name:
  on the clip's own fill, not a tag of its full colour, which stood out over every linked clip.
- A clip without a name of its own is called after its track: renaming the track renames it, a clip moved to another
  track takes that track's name, and the project saves no name for it. The inspector's **Name** gives it one (and
  names an alias's copies with it); emptied, the clip is called after its track again.
- A **muted** clip is drawn faint, and so is every clip of a track that is not heard, muted or silenced by other
  tracks' solos. A selected clip keeps its outline.
- Tags and marks stay when the pointer leaves the playlist.

## Tracks

A track's header shows its colour mark, its name, its one switch for mute and solo ([mixer.md](mixer.md#mute-and-solo)),
and down its right edge how loud it plays now. The row in use, the selected one or the one under the pointer or with the
keyboard's focus, also shows what can be done with it there, as a strip in the mixer does: the arm switch of a track
that records, and the track's volume in the line under its name, which a thin row hasn't. At rest a header shows an arm
switch only while it is on. An armed track's line begins with what it records, and with how loud its input comes in
([recording.md](recording.md#what-records)). Pan is in the mixer and the inspector. The header is on the panel's own
surface, as a folder's is, and its colour is one mark (the owner, 2026-12-17: eight blocks of colour down the playlist
were the loudest thing in the window, louder than the clips; most DAWs keep the header neutral and show the colour as a
bar or a mark): a capsule 5 px wide down its left, 3 px in from its top and its foot, so that two tracks' marks never
touch, with its ends round in Porcelain, cut in Slate and square with a small corner in Classic. Its fill is the track's
own colour, as its clips are; in the light mode every mark has a 1 px edge inside it in its hue deepened, as a lit
light's, so that the paler hues (yellow, orange, sky blue) read 3:1 on the near-white surface; in the dark mode only a
mark short of 3:1 alone has one, paler. A selected track's header stands lighter than the others, as its mixer strip
does ([mixer.md](mixer.md#the-selected-strip-and-what-it-is-linked-to)), inset from the column's edges with the look's
corners; the track whose devices the lower panel shows, when it isn't selected, half as far out. Neither is outlined but
by the edge a light theme needs: an outline means the keyboard's focus. The name and every mark on the header read
against what is under them. The arm switch is the record sign while off, a ring with a dot inside, and a red dot while
armed; the switch for mute and solo beside it is the power symbol on a key, the two a pair on one line, apart, both one
size at every height of the row ([window.md](window.md), "One on/off switch").

| Gesture or command | Does |
| --- | --- |
| The Track button over the headers; Add Track (Ctrl+T) | Adds a track below the selected one |
| Double-click under the last track, on the lanes or under the headers | Adds a track at the end; a right-click there offers a track or a folder |
| Click a header | Selects the track, and shows its devices in the lower panel where that panel shows ([window.md](window.md)); Ctrl and Shift add, and show nothing else |
| Drag a header, from anywhere on it | Moves the selected tracks together |
| Click the colour mark | Opens the colour menu |
| Drag along the volume | Sets the track's volume, with Shift in fine steps; Esc takes the drag back. A right-click has the volume's menu, as every fader's |
| Rename (F2 or Ctrl+R) | Renames the track |
| Double-click a header; Collapse Track (U); drag the bottom edge up past the smallest height | Collapses the track to a thin row with its name, or opens it again |
| Collapse All (the last button over the headers, two chevrons folding onto a line; Alt+U) | Makes every track, folder and automation lane a thin row; when all are, opens them all |
| Drag a header's bottom edge; Taller Tracks (Alt+=), Shorter Tracks (Alt+-) | Sets the track's height |
| Pin Track | Keeps the selected tracks in a band at the top while the others scroll |
| Shrink Other Tracks (the switch beside Collapse All, a tall row between two thin ones) | Makes every track small but the selected ones and the folders they are in, while it is on |
| Group into Folder (Ctrl+G), Ungroup Folder (Ctrl+Shift+G) | Puts the selected tracks into a new folder, or takes them out |
| Up, Down | Selects the track above or below |
| Drag the header column's right edge | Sets the headers' width, from 150 to 360 pixels; a double-click puts back 200 |

Rules:

- **A track without a name of its own is called by what plays on it** (the owner, 2026-12-22): the preset its instrument
  was given last, or a sampler's instrument or sample ("Warm Pad"), else the instrument ("Synth"), and without one its
  number ("Track 3"). An instrument container that was given no name is called by the first instrument in it. The name is
  worked out and never saved, so it follows the instrument as it is swapped or given another preset, until one is typed;
  emptied, it comes back. Where two tracks would be called alike, the one made later has a number ("Synth 2"), wherever it
  is moved. An effect names no track. A track made from a dropped file has the file's name as its own.
- **Shrink Other Tracks follows the selection:** the tracks selected, those of the selected clips and a selected device's
  keep their height. While the selection names none (a note, an automation point), those chosen before keep theirs;
  switched on with none chosen, it leaves the track the lower panel shows. An automation lane shown on a small track opens
  that track too. The rows change once the mouse is up, as they would move under it, and after a click once a second one
  can't make it a double-click; what is in view keeps its place. A double-click on a small header folds nothing (a
  folder shows or hides its tracks), and its foot drags no height.
- **Colour:** a new track is coloured by what its name says it is (drums, bass, vocals, effects, strings, synths), or
  takes the palette's next colour after its neighbour's. The row behind the clips is not tinted.
- **Moving tracks:** where they would go is decided by the half of a row the pointer is in, and shows as a line in the
  accent colour that starts at the depth in folders they would go to. On a folder, its middle puts them into it (the
  folder outlined), its top quarter before it, and its bottom quarter first in it while its tracks show. A folder
  cannot go into itself. Dragged past the playlist's left edge, a track goes into the browser as a preset.
- **A row is as tall as what it has to show** (the owner, 2026-12-22). A track starts 48 pixels tall, and a collapsed
  folder, which sums up its tracks' clips, 40. A row with nothing of its own to show is thin, 24, its name alone: a
  collapsed track's; a folder's while its tracks show right under it, or while none of them holds clips; and that of a
  track that only takes in others, until it is given a height of its own.
- **A collapsed folder** hides its tracks. A folder has a height to set only while it sums them up, so Taller Tracks
  leaves an open one thin.
- **A second double-click in the same place** on a header is for the same row, which it opens again, though the first
  one made that row shorter and left the pointer over what follows it: the next header, a lane's, or the space under the
  last. A button there (an arm switch, an empty lane's parameter) takes its own clicks.
- **The volume takes a drag along it alone,** from 4 pixels on, as it comes under a pointer that is on the header for
  something else. A click there selects the track, a double-click folds the row, a drag up or down moves the tracks and
  the wheel scrolls them, as anywhere else on the header, and the arrow keys stay the tracks'. So a double-click doesn't
  put it back to 0 dB as it does every other fader, and its level doesn't pop up under a pointer that passes: it shows
  during a drag and in the hint bar.
- **The level strip** is 4 pixels wide down the header's right edge, as tall as the colour mark, its ends in the look's
  corners as the mark's, in the track's colour: the louder channel's peak
  after the fader and mute, from -48 to 0 dB, as a height in a brighter shade over a faint one. It rises at once and
  falls without holding a peak; a peak over 0 dB lights its top in the danger colour for two seconds. It takes no
  clicks. A plain folder and the master's row show none. In silence nothing repaints.
- **Targets:** the colour mark takes clicks 16 pixels into the header and lightens under the pointer; each switch takes
  clicks 24 pixels wide and as tall as a thin row.

### Folders, buses and tracks that take in others

- A folder's row holds no clips. Collapsed, it shows what its tracks play: each of their clips as a bar in its track's
  colour, faint where muted, on a thin lane for each track, but for those that only take in others, so that it still
  shows its part of the song. Open, it is a thin row with its name, as its tracks show their clips right under it.
- A folder icon before its name marks it, open while its tracks show. Its tracks are indented, and the folder's mark
  runs on from its header down their left as a rail, one capsule to the foot of its last track, with no tinted column
  behind it; a folder in a folder adds a rail of its own.
- A track's own mark runs on down its automation lanes' headers as one capsule, to the foot of its last lane. The lanes'
  headers are on the panel's surface too.
- A channel that plays into a track by its output ([mixer.md](mixer.md#into-a-track-or-nowhere)) stays where it is:
  its row is under its folder, wherever its sound goes, and it dims as a muted track does while the track it plays
  into is muted, as a bus's track does with its bus.
- **Every track has a row,** in the song's order, a reverb several tracks send to as well. A track that only plays
  what comes in from others (they play into it or send to it, or a drum sampler's track plays a pad into it, and it
  holds no clips, no instrument and no audio input) has nothing to show there: it is a thin row, with the returning
  arrow before its name and no arm switch. It is a track like any other all the same: its first clip or instrument, or
  an input chosen for it in the mixer or the inspector, makes it an ordinary row by itself, a clip dropped or recorded
  on it goes on it, and an Undo makes it thin again. A clip dragged off it, its last, leaves the row as tall until the
  mouse is up, so that no row moves under the pointer. What it is is worked out from the song, never saved.

## Sections

Sections are a thin band in the time bar, above the bar numbers: each a block of its colour over its time, with its
name. Behind the tracks they show as a faint wash of each one's colour with a line where it starts.

| Gesture | Does |
| --- | --- |
| Drag a section | Moves it with everything in it, on every track; Ctrl copies it, Ctrl+Shift copies it as aliases |
| Drag its right edge | Makes it longer or shorter; the rest of the song moves along |
| Double-click | Adds a section there, or renames the one clicked |
| Right-click a section | Rename, Color..., Loop Section, Duplicate, Duplicate as Alias, Delete |
| Right-click the band or the bar numbers | Add Section Here, Add Chord Here, Add Tempo Change Here, Add Time Signature Here, Song Outline, Genre Guide, and the loop's commands with Punch In |

The Add menu has Add Section, the song outlines and the Genre Guide too ([getting-started.md](getting-started.md)). Deleting
a section deletes what is in it.

**Go to Next Section** (Page Down) and **Go to Previous Section** (Page Up) take the playhead to a section's start, as Home and
End go to the song's ends: back to the start of the one it is in first, and while the song plays, a start less than a second
ago counts as there, so that a key pressed twice goes back two. With FL Studio's keymap, whose Page Up and Page Down zoom,
they are its markers' keys (Alt and the number pad's / and *), and with Ableton Live's its locators' (Ctrl and the arrows) as
well. The playlist's page turns to where any of these puts the playhead, where that is out of view.

## The loop, the playhead and playback

- **The song loops** from its start to the end of the bar where its last clip ends, so the loop grows as clips go
  later. Sections do not count. That is also where Go to End (End) goes. A song without clips loops its first bar.
- **Loop Selection** (Ctrl+L) loops the time range selected in the playlist, or the whole song when none is selected.
  **Loop Section** loops the selected sections. **Loop the Song** goes back to following the song. With FL Studio's
  keymap a selected time range loops while it is selected, and Ctrl+drag along the playlist's ruler selects one on every
  track, as FL Studio's timeline selection does.
- **A loop made by hand is played from its start:** drawn on a ruler, or made of a selection or a section while the song
  is stopped, it takes the place where Play starts along to its start, and so does one moved with that place on its
  start. Not while Record punches into it (Punch In), when the bars before it are heard first, nor while the song plays.
- **Loop** (L) in the transport bar turns looping on or off. Playback that does not loop stops at the song's end and
  goes back to where it started.
- **Switched off, a loop made by hand stays in the rulers as an outline,** which a click loops again. The song's own
  leaves none.
- Where the loop is is not an undo step.

The top strip of the playlist's and the piano roll's rulers is for the loop; lower down, the ruler moves the playhead.

| In the ruler | Does |
| --- | --- |
| Drag along the loop strip | Loops that part of the song; Ctrl+drag starts a new loop anywhere |
| Drag the loop's ends or middle, or its outline's while it is off | Changes or moves it, and loops it |
| Click the loop strip | Turns looping off and on |
| Double-click the loop strip | Loops the whole song |
| Press below the loop strip | Takes the playhead there |
| Drag below the loop strip | Takes the playhead along, on the grid (Alt places it freely), scrolling at the view's edges |
| Click or drag a time signature's flag | Opens its menu, or moves it to another bar ([window.md](window.md#time-signatures-along-the-song)) |

- While the song plays, a drag of the playhead silences it from the press and it plays on from where the playhead is
  let go. A recording is not paused.
- The playhead is in the focus colour: a marker at the foot of the ruler with its line over the tracks. The bars'
  numbers stand clear of it.
- **Where Stop goes back to,** and Play starts next, shows as the same marker, hollow, while the playhead is elsewhere:
  as the song plays, and paused on its way.
- The rulers show a tick and a number for the numbered bars and short, faint ticks for the other bars and the beats
  where there is room. Zoomed in, so that a ruler always says where it is: each beat is labelled with its bar and beat
  ("5.2") once a beat is wide enough for it, then each sixteenth ("5.2.3"), in the muted text colour; and while the
  start of the bar under a ruler's left edge is scrolled out of view, that bar's number stays at the ruler's left, as a
  clip's name stays in view, pushed aside by the next bar's number as it comes. Every editor's ruler does this. While the
  song has more than one time signature, each has a flag after its first bar's number.
- **Follow Playback** (Ctrl+Shift+F; on in the playlist, off in the piano roll): the view turns the page when the
  playhead reaches its right edge. Scrolling sideways while the song plays pauses following until playback starts
  again, the playhead is moved or the view is centred on it; holding the mouse down keeps the page from turning under
  a drag.
- **View > Scroll Continuously** (off at first) holds the playhead in the middle instead and scrolls the song under
  it, in every editor that follows playback.
- The playhead shows the beat that is heard: where the engine is, less the delay compensation and the output's
  latency. It is drawn between pixels, so that it glides at any zoom.
- **Starting from silence:** when playback starts, or jumps while it plays, every device is reset, Phazite's own and
  the plug-ins, so that nothing rings on from before. Tails ring on after Stop and through the loop's end.

## Grid, zoom and scrolling

- The grid adapts to the zoom (Adaptive Grid) or keeps one size; Triplet Grid divides beats into three. Snap is on by
  default; Alt leaves the grid during a drag. In a song of several time signatures each has the step that suits it at the
  zoom, whichever the view starts in, and starts with a line.
- **Scrolling by hand** (the overview's thumb, the wheel, the rows' scroll bar, the middle button's pan) moves the
  view at the display's frames, once for all the mouse reported since the last, not at each report. Sideways, the
  overview and the wheel glide the view there over a few frames, by parts of a pixel, and it rests on a whole one;
  the overview's thumb stays under the pointer meanwhile. The rows, and a pan, go straight where they were taken.
- **The overview** is a strip along the top of the time bar: the whole time line in miniature, the sections a band along
  its top in their colours, under it each track that holds clips a thin row with its clips in its colour, faint where
  muted, and the part in view a see-through thumb over them. It is the playlist's horizontal scroll bar. Dragging the
  thumb scrolls, dragging either of its ends, where it has a grip, zooms, a press elsewhere centres that part and drags on
  from there, and the wheel scrolls, or with Ctrl zooms around the place under the pointer.
- **The tracks' scroll bar** lies over the right edge of the lanes ([window.md](window.md#design-language)).
- The time line reaches to the end of everything on it, sections and chords included, with room after.
- **A big song costs what is in view.** Only the clips in view, and the headers and automation lanes of the tracks in
  view (and one more at either end, which the Tab key goes on to and scrolls into view), have components, made as they
  scroll into view; a header or a lane stays while it is in use (its name typed, the tracks dragged by it, a point
  dragged). A jump (a scroll bar's thumb dragged far) makes what part of a frame can bear, and the rest over the next
  turns of the message loop. A change of a few clips (a note
  added, a step of a drag) reads those clips' tracks again and repaints those clips alone, and the overview only if
  what it shows of them moved. A screen reader hears the headers in view, and from the headers' column how many tracks
  there are.

| Command | Key | Does |
| --- | --- | --- |
| Zoom In, Zoom Out | =, - | Zooms the time line |
| Zoom to Fit | W | Shows the whole song |
| Zoom to Selection | F; Z in Ableton Live's keymap | Fits the selected time range or clips, with a twentieth of room each side |
| Zoom Back | X | Returns to the zoom before the last Zoom to Selection, Zoom to Fit or use of the Zoom tool |
| Center on Playhead | | Scrolls so that the playhead is in the middle |
| Snap to Grid | Ctrl+4 | Turns snapping on or off |
| Adaptive Grid | Ctrl+5 | |
| Finer Grid, Coarser Grid | Ctrl+1, Ctrl+2 | |
| Triplet Grid | Ctrl+3 | |

Each editor keeps its own zoom steps for Zoom Back, and forgets them when another project opens. The time line's
commands act on the editor used last.

## Decisions

- While a mouse button is down, no key runs a command that changes the song, Undo and Redo included, and Escape takes
  the drag back, leaving nothing to undo or redo: a command in the middle of a drag left the undo history wrong. A tool
  chosen in the middle of a drag takes over when the mouse goes up.

- The Smart Tool is the default: one pointer does the everyday edits by where it is on a clip.
- A clip's upper half selects time, so a clip is not dragged by a name strip, and clips have none; a name shows only
  where it adds something.
- In Phazite's keymap a click on empty space selects, so that a click never adds a clip by accident; FL Studio's
  keymap keeps FL Studio's click and right-click.
- Overlapping clips all play, as in FL Studio and REAPER, rather than the later one cutting the earlier, so that a
  repeated sample's tail is not cut off. They stack inside one track rather than on rows of their own.
- A clip cannot have another colour than its track's.
- Duplicate on a track keeps its clips' links as they are: the copy of a clip in an alias group joins that group, and
  the copy of a clip in none has notes of its own. Duplicating a track links nothing new; Duplicate as Alias is the way
  to link (the owner, 2026-12-04, as built).
- Tracks move by their whole header; there is no drag handle and no collapse arrow.
- A header has the track's volume, on the row in use alone (the owner, 2026-12-22). It is what people ask of a header:
  of those who wrote about it on FL Studio's and Cubase's forums 36 want it and one doesn't, most to change a level
  without opening the mixer. On every row the sliders were louder than the names. Fewer ask for the pan, 13, and it is
  set less often: it stays in the mixer and the inspector.
- A track is called by its instrument only while it has no name of its own: people who ask for it want the instrument's
  name, or the preset's, in place of "Track 3", and the complaints are about names they typed being overwritten (FL
  Studio's). Nobody asks for an effect's.
- Folders and buses hold no clips. There is one kind of track: what one does follows from what is put on it and sent to it
  (the owner, 2026-12-22), so none is hidden, and a track that takes in others only is thin rather than away.
- A row is as tall as what it has to show: an open folder repeated the clips of the tracks right under it, and a drum
  pad's own track looked like an empty one waiting for clips. A collapsed folder keeps its summary, all that shows of
  it: Cubase's users ask for theirs back where it is gone, as Ableton Live's ask for smaller group rows.
- Sections are a band in the time bar and a wash behind the tracks, not a row of their own.
- The song loops by default, to the end of its last clip's bar; the loop is not an undo step.
- What the time line knows it shows (the audit of the time line, 2026-12-23): where Stop goes back to, which Ableton Live
  and Bitwig mark too, and a loop that is off, which a click brought back from out of sight. A loop drawn takes the place
  Play starts at along, as 8 of the 9 who took a side in a thread on Bitwig's forum want; the ninth punches into theirs,
  which here leaves it. The overview shows the sections, as the strip one travels the song by didn't say which part is
  which.
- Ctrl and a drag on empty space select clips in a rectangle with every keymap, as in the piano roll and FL Studio: the
  plain drag is the time range's.
- Page turning is the default way to follow playback, with continuous scrolling as a setting.
- Devices are reset when playback starts, so that a song always starts from silence.
- The overview replaces the horizontal scroll bar.

## Not built

- A clip picker, a searchable list of every clip to drag from or to choose what the Draw tool places: Planned.
- A CPU readout on each track header: Planned.
- Audio and MIDI clips meant to share one track: Declined for version 1.

## In the code

- `src/ui/playlist/Playlist.h`, with its parts in `PlaylistParts.h`: rows and clips (`PlaylistRows.cpp`), tools
  (`PlaylistTools.cpp`, a class for each kind of drag in `PlaylistDrags.*`), drops (`PlaylistDrops.cpp`), automation
  lanes (`PlaylistAutomation.cpp`), track headers and the playlist's commands (`PlaylistTracks.cpp`), recording
  (`PlaylistRecording.cpp`).
- `src/ui/playlist/TrackHeader.h`, `ClipComponent.h`, `ClipWaveform.h`, `SectionsStrip.h`, `TempoLane.h`,
  `ChordLane.h`, `TrackHeights.h`.
- `src/ui/timeline/TimelineEditor.h` (the time line, grid, tools, rulers and their commands), `SmartTool.h`,
  `TimelineView.h`, `TimelineGesture.h`, `TimelineOverview.cpp`, `SongPlaceText.h`.
- `src/ui/components/PeakBar.h`, `TrackSwitch.h`, `ArmButton.h`, `InputMeter.h`.
- `src/model/arrangement/PlaylistModel.h` (the playlist by IDs; `getClipSubRows()`, `getTimelineEnd()`),
  `PlaylistValues.h`, `SongRange.h`; `src/model/base/TrackColours.h`.
- `src/model/arrangement/internal/Tracks.h`, `Clips.h`, `AudioClips.h`, `Sections.h`, `Consolidate.h`, `Clipboard.h`.
- `src/model/transport/internal/Loop.h`, `Playhead.h`: the loop, and the song's end and playhead.
- `src/ui/input/Keymap.h`, `resources/keymaps/`: the keymaps and their settings.
- `tests/golden/commands/app-catalogue.txt`: every command with its keys.
