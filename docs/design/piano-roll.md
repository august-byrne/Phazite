# The piano roll

*Design section 7.*

The clip editor is the first tab of the lower panel. For MIDI clips it is the piano roll, where notes are drawn, moved
and transformed; for audio clips it is the audio clip editor, which shows one clip's audio with its edges, fades and
warp markers. The tab is named for what it shows and follows the selection ([window.md](window.md)).

## Status

| Feature | State | Note |
| --- | --- | --- |
| Notes drawn, moved, resized, copied, deleted by the mouse | Built | |
| Escape takes a drag back | Built | |
| Paint, Slice, Select, Mute, Delete and Zoom tools | Built | |
| Several clips edited at once | Built | |
| Clips that grow with their notes | Built | |
| Velocity lane, velocity shown on the notes | Built | |
| Controller lane: controllers, pitch bend, pressure and program changes shown, drawn and deleted | Built | One lane at a time, in the velocity lane's place; a note's pressure shown and deleted, not drawn |
| Per-note expression lanes (MPE) | Planned | After version 1 |
| Slide and portamento notes | Built | Phazite's own instruments play them |
| Pitch glides sent to plug-ins as MPE | Planned | After version 1 |
| Ghost notes | Built | All other tracks at once; no choice per track |
| A track's key, rows outside it shaded, Snap to Key | Built | |
| Tones of the chord lane's chord tinted | Built | |
| Chord stamps | Built | |
| Stamp the chord lane's current chord | Declined | A chord made once is copied as easily |
| Transforms with preview: quantize, legato, chop, transpose, strum, humanize, arpeggiate | Built | |
| Transforms: flam, velocity scaling, reverse, flip | Planned | No roadmap step |
| Tools that write notes: Euclidean rhythms, a melody in the scale | Planned | After version 1 ([roadmap](../roadmap.md#after-10)) |
| Drum mode | Built | |
| Overview strip as the horizontal scroll bar | Built | |
| Song time in place of clip time | Planned | No roadmap step |
| Articulations in a lane | Planned | After version 1 |
| Audio clip editor: trim, fades, slip, gain, pitch, reverse, follow tempo | Built | |
| Normalize | Built | |
| Warp markers and Quantize Audio | Built | |
| A choice of stretch algorithms, formants | Planned | No roadmap step |
| Zoom and scroll in the audio clip editor, to a sample; snapping to the clip's edges, its markers and its hits | Built | |

## What it shows

- **Which notes:** the MIDI clips selected in the playlist, several at once, each in its track's colour; or, when a
  track is selected, its clip at the playhead or the nearest one. A track without clips shows from the bar the
  playhead is in, and the first note drawn starts a clip there.
- **Time counts from the clip:** bar 1 is where the clip's content starts, and a clip opens there. The grid and
  snapping count from it too. With several clips it counts from the first. Its bars are in the song's time signature
  there, and in each after it from where that starts ([window.md](window.md#time-signatures-along-the-song)).
- **The tools, Snap, the grid and Follow Playback** are in the area's tab row ([window.md](window.md)), and after them
  the piano roll's settings: the track's **key** and the **chord stamp**, each a button that names what is chosen
  ("C minor" with "snap" after it while notes snap to it, "Maj7"; "Key" and "Chord", muted, while nothing is) and opens
  its menu, and the **Ghost notes** switch. While the track shown has no instrument, a **Choose instrument** button in
  the warning colour is the first of them, as its notes make no sound; with one, the Devices tab beside the piano
  roll's shows it.
- **The More button (…)** at the row's end holds **Next Note** (what a click adds: its length and velocity, and a
  submenu that chooses others), then the notes' menu (the transforms and the piano roll's switches), after whatever of
  the row doesn't fit. Shift+right-click on the notes opens the notes' menu too, and on a note selects it first.
- **The corner over the keys** says which clips show and the bar of the song where their bar 1 is ("Riff", "Bar 17"),
  whole in its tooltip. While nothing shows, the empty rows say what to select.
- **The playhead** shows when the clip plays. While an alias of a clip shown plays elsewhere in the song, the playhead
  shows, fainter, which of the notes are playing. The view does not turn pages while the song plays unless Follow
  Playback is turned on.
- **Zoom on opening:** a clip opens zoomed to show it with a quarter of its length after it, at least two bars of 4/4.
  A clip shown again opens as it was left, and an alias opens as the last of its links shown was left.
- **The overview** runs along the top of the ruler as the horizontal scroll bar: the notes in miniature, in their
  clips' colours, under the thumb of the part in view, which scrolls and zooms as the playlist's does
  ([playlist.md](playlist.md#grid-zoom-and-scrolling)). The rows' scroll bar lies over the notes' right edge. The
  ruler's loop strip works as the playlist's, and the hollow marker of where Stop goes back to shows there too.

## The mouse

| Gesture | Does |
| --- | --- |
| Click on empty grid | Adds a note with the length and velocity the More menu's Next Note says |
| Right-click a note | Deletes it |
| Right-click empty grid | Clears the selection |
| Drag a note's body | Moves it; Ctrl copies |
| Drag a note's edge | Resizes it |
| Ctrl+click, Shift+click a note | Adds it to the selection or takes it out |
| Alt during a drag | Leaves the grid |
| Escape during a drag | Takes the drag back, leaving nothing to undo or redo |
| Click a key | Plays it and selects its notes; Ctrl+click adds them |
| Drag along the keys | Selects the notes of a range of keys |
| Double-right-click a ghost note | Shows its clip in the piano roll |
| Wheel | Scrolls by as far as it turns; Shift+wheel sideways; Ctrl+wheel and a trackpad's pinch zoom around the pointer; Alt+wheel makes the rows taller or shorter |
| Wheel over a note's stem in the velocity lane | Raises or lowers the velocities there, a burst of the wheel one undo step; elsewhere in the lane it scrolls, and a scroll begun elsewhere goes on past the stems that slide under the pointer |
| Middle drag | Moves the view; never edits |

Rules:

- **The next note** takes the length and velocity of the note pressed last with a tool that places or edits notes
  (deleting or muting one does not choose it). The More menu's Next Note says them, and its submenu chooses others,
  or a step of the grid.
- **Edges:** both edges of a note have a 6-pixel zone inside it. A note too short for that is moved from inside and
  resized from 4 pixels outside its edges.
- **Escape,** when no drag is going on, closes a transform, then deselects the notes, then picks the Smart Tool.
- **A move keeps a note's offset from the grid:** with Snap on, a note moves by the grid's steps from where it was, so
  one off the grid stays as far off it, and a drag straight up or down changes no time. Alt moves freely and Quantize
  puts it on the grid. A resized edge snaps to the grid's lines.
- A drag that copies makes its copies only once it moves them; a drag that ends where it began is a click and makes no
  undo step. A drag of selected notes that moves nothing keeps the selection.
- **Clips grow with their notes, into empty space only:** a note drawn, moved, lengthened or duplicated past its
  clip's end makes the clip end at the end of that bar, but never past where the next clip on the track starts. A
  looped clip does not grow.
- **Only the notes the clip plays** are shown, selected and changed. What a split or a trim left outside the clip
  stays as it is, and no note is made where it would not play. A note that plays cannot be moved, nudged or quantized
  to where its clip does not play it.
- Notes and the velocity lane's stems are drawn on whole pixels, their outlines inside their edges.

## Tools

The playlist's tools on the same keys ([playlist.md](playlist.md#the-other-tools)): Paint, Slice, Select, Mute,
Delete and Zoom.

- **Paint:** a drag either way lays notes along the grid, in the key with Snap to Key and as chords with a chord
  stamp. The first painted replace the selection.
- The Smart Tool draws, so the Draw tool's key picks the Smart Tool here and its button is hidden. Slip does nothing:
  a note has nothing inside it.

## Velocity

- Quieter notes are paler, with a bar along each note's foot as long as its velocity's share of the most.
- The velocity lane under the notes shows a stem for each note.
- The lane under the notes, the velocities' or a controller's, is part of the same time line as the note grid: it paints
  on the editor's canvas, the ground of the grid's rows out of the key (the background colour), with the clips' wash and
  end lines and the grid's lines as the grid draws them, so that it reads apart from the panel's plate round it in every
  look. Its column under the keys, where its chooser is, is on the same ground, parted from the lane by
  a line where the keys' edge runs, so that the lane reads as one band from the keys' column to the right edge (the
  owner, 2026-12-17: "the velocity left area is still very close in colour to the background panel"); folded, its row is
  that ground all across. Its marks in a track's colour (stems and balls, a controller's steps, dots and stems, a program
  change's line) are that colour in the dark modes, and in the light ones that colour deepened until it reads 3:1 on the
  clip's wash, as a track's capsule's edge is; selected, in the accent.
- The line over the lane sizes it, folds it and opens it, as Ableton Live's lanes and FL Studio's event area are sized
  by the divider over them and a panel's edge dragged small folds it in VS Code: dragged below the lane's smallest
  height (32 pixels), nearer the 20-pixel row than that, the lane folds to the row as the pointer goes there; dragged up
  from the row, it opens at the pointer; a double-click opens it at its first height. Fold the Lane (`pianoRoll.foldLane`,
  last in the chooser's menu, ticked while folded) folds it and opens it again as tall as it was, and a lane chosen in
  the chooser's menu opens it. Until 2026-12-18 a chevron at the lane's top left folded it, a second arrow pointing down
  over the chooser's own (the owner: "why does the velocity section under the piano roll have two expansion arrows?"):
  the line already set the lane's size, so the fold became its smallest end, and the chooser's arrow is the column's
  only one.
- The chooser is drawn as every list to pick from is, its name at its left at the small size (never squeezed, cut short
  with "…" where the room is short and whole in its tooltip), its arrow at its right, and before the arrow a dot while
  the clips hold values the lane doesn't show. It sits on the lane's first row, across the column under the keys; folded,
  in the same place, wider where its name needs more.

| In the velocity lane | Does |
| --- | --- |
| Drag from a selected note's bar | Moves every selected note's velocity by as much, keeping their differences |
| Drag elsewhere | Sets the velocities under the pointer |
| Right drag | Draws a straight ramp |
| Drag the line between the lane and the notes | Makes the lane taller or shorter (32 pixels at least); further down, folds it to a thin row; up from the row, opens it |
| Double-click that line | Opens the lane at its first height |

The settings keep the lane's height and whether it is folded.

## Controller lanes

The lane under the notes shows one thing at a time, as FL Studio's event lane and Ableton Live's envelope do: the
velocities, or one controller's values on one MIDI channel. A lane is a kind of value on a channel: a controller by its
number ("Sustain Pedal (CC 64)", "Mod Wheel (CC 1)", "Brightness (CC 74)", or "CC 21" for one without a name), the
pitch bend, the channel's pressure, a note's pressure (every note's) or program changes, with ", Channel 2" after its
name on another channel than the first. Its height, its fold and the line that sizes it are the velocity lane's.

- **The chooser**, a list at the lane's top left (in the folded row too), shows the lane's name, cut where
  the room is short and whole in its tooltip. Its menu: Velocity; "In these clips", each lane the clips shown hold values
  of, by channel, then kind, then number; the usual ones they don't hold, on the first channel (Pitch Bend, Mod Wheel,
  Sustain Pedal, Expression, Volume, Pan, Channel Pressure, Program Change); Other Controller, the controllers 0 to 119;
  Channel, 1 to 16, which shows the same kind on that channel; Delete All of the lane's values that play in the
  clips shown (what a trim hides stays), one undo step; and Fold the Lane. The lane shown is ticked, and a lane chosen
  opens a folded lane.
- **Nothing plays unseen:** while the clips shown hold values the lane doesn't show, the chooser has a mark, and its
  tooltip names them ("These clips also hold Sustain Pedal (CC 64) and Pitch Bend").
- **Values are steps**, as MIDI has them: each holds until the next. The lane draws a stepped line with what is under it
  filled in the clip's colour (the pitch bend from its middle line, up and down), and a dot at each value's start where
  they are far enough apart to see. A program change is a line at its place with its number, counted from 1 as Ableton
  Live shows them (the song holds 0 to 127). A note's pressure is a stem for each value, as the velocities show, since
  the notes' values overlap. Nothing is interpolated on playback, and there are no curves or handles: a ramp is many
  values.
- **Where a value goes:** into the clip shown that plays at that beat (the first shown, where two do), and its aliases,
  as every note edit does. A clip doesn't grow for a value: nothing is drawn where no clip shown plays, and the lane shows
  that part as the note grid does. Only the values that play are shown and changed, as notes are.
- **No repeats, no crowding:** a value that repeats the one before it is left out as it is drawn, as a recording leaves it
  out, and values are no closer together than 1/64 of a beat.
- Which lane a clip shows is remembered with its view, for as long as the project is open, and shared by its aliases: a
  clip shown again opens on the lane it was left on, and one not seen before on Velocity. Several clips shown at once open
  on Velocity. Nothing of it is saved.

| In a controller lane | Does |
| --- | --- |
| Drag (any tool but Delete) | Draws: the values across what the pointer passed are replaced by those under it as it passed, one at the start of each step of the grid the pointer is in with Snap on, one at each pixel (no closer than 1/64 of a beat) with Snap off or Alt held, the steps as long as they were as the drag began. The last value drawn holds until the next value that was there. The pitch bend's middle row draws no bend |
| Click | Sets one value, in place of those in its step of the grid; a click on the value already there changes nothing and leaves no undo step |
| Right drag | A straight ramp from where the button went down to the pointer, shown as it is dragged and put in place of what is between its ends as the button comes up; its ends snap to the nearest line of the grid |
| Drag with the Delete tool | Deletes the values in the time it passes over, the stretch shown as it goes |
| Escape during any of them | Takes the drag back, leaving nothing to undo or redo |
| Wheel | Scrolls, as over the notes |

Each drag is one undo step: "Draw Sustain Pedal", "Draw Pitch Bend", "Delete Sustain Pedal"; one that leaves the values
as they were (drawn out and back) is none. The lane's values span it from its top row under the line that sizes it (the
highest) to its foot (none). The hint bar says what a drag would draw and where ("Sustain Pedal 127 at 3.2.1", the bend
from -100% to 100%, "Program 12"). The Select, Slice, Mute and Zoom tools draw, as they set velocities in the velocity
lane. A note's pressure can't be drawn yet: a draw or a ramp in its lane does nothing, and its hint says so; the Delete
tool and Delete All remove it.

## Slide and portamento notes

The notes' menu makes the selected notes slide notes (Slide Note) or portamento notes (Portamento), and plain again.

- A slide note plays nothing itself: the notes sounding as it starts glide to its pitch, evenly, over its length, then
  stay there. It shows a triangle at its start.
- A portamento note glides in from the note played before it, over the instrument's Glide time, or a tenth of a second
  while Glide is off. It shows a rising stroke.
- Phazite's own instruments play both. Plug-ins get portamento notes as plain notes and no slide notes.

## Key, chords and ghost notes

- **A key is a track's,** chosen with the Key button in the tab row and off until chosen. Without one the rows are a
  piano's, black keys darker. With one, the rows outside it are shaded and Snap to Key places new notes, and notes
  dragged up or down, only on it. A new track gets the key chosen last in the song. **Use This Key on Every Track**
  gives every track the key of the track shown.
- Transposing in steps of the key needs a key; without one it is in semitones.
- **Chord tones:** the rows of the chord on the chord lane at each place are tinted ([chords.md](chords.md)).
- **Chord stamps:** pick a chord type with the Chord button in the tab row and a click places the chord.
- **Ghost notes:** the notes of other tracks' clips show faintly behind the clip being edited. One switch (Ghost
  Notes) shows or hides them all.

## Transforms

Each transform opens a bar with its settings and shows what it would do before it is applied. Its settings stay
editable until Apply (Enter); Escape, or closing the bar, leaves the notes and the settings as they were.

| Transform | Settings |
| --- | --- |
| Quantize... (Ctrl+Shift+U) | Strength, swing, the ends too; to the grid as it shows, its swung lines counted from the clip's bar 1, and anew from each change of the time signature |
| Legato... | A gap |
| Chop... | Pieces a step of the grid long |
| Transpose... | In the key's steps or in semitones |
| Strum... | A step between a chord's notes, up or down |
| Humanize... | Timing and velocity; the same settings give the same result, so the preview is what Apply makes |
| Arpeggiate... | A step of the grid, a gate, and up, down or up and down |

Quantize (Ctrl+U) and Legato (Ctrl+L), without the bar, use what Quantize... and Legato... were given last, and their
names in menus say so ("Quantize (50%)"). FL Studio's keymap has Alt+S for Strum... and Alt+A for Arpeggiate....

| Key | Does |
| --- | --- |
| Up, Down | Transposes the selected notes a semitone |
| Shift+Up, Shift+Down | An octave |
| Shift+Right, Shift+Left | Lengthens or shortens them by a step of the grid |
| Left, Right | Nudges them a step of the grid |
| Ctrl+E | Chop |
| Ctrl+A | Select All Notes |
| 0 | Mutes or unmutes them |

## Drum mode

For a track with a drum sampler, the rows show the pads' names instead of piano keys, as the pads show them, without the
words a kit's sounds all start with ("Mid Tom", not "House Mid Tom", which the rows' column cut to the same letters as
"House Mid Tom 2"), and notes are drawn as hits without length. A drag on a row's name reorders the rows and a right-click hides a row or shows them all again; the
track keeps the order and the hidden rows. Drum mode comes on by itself with such tracks. The notes' menu and the
command search turn it on or off; it has no button.

## Capture

Capture (Ctrl+Shift+C) turns what was played in the last 30 seconds, recording or not, into a clip
([recording.md](recording.md)).

## The audio clip editor

While the selection is an audio clip, or a track that holds audio, the tab shows the audio clip editor and is called
"Audio clip". It edits one clip: the first audio clip selected.

- **It opens on the whole file, as wide as the editor,** with a little room either side for the edges' grips, and
  zooms and scrolls as the piano roll does: Ctrl+wheel and a trackpad's pinch zoom around the pointer, the wheel either
  way scrolls along time (it has no rows), the zoom commands act on it while it was used last, and the overview along
  its top shows the whole file, the clip's part and its warp markers in miniature, its part in view dragged to scroll
  and its ends to zoom. It zooms out no further than the whole file and in until a sample is 4 pixels wide where the
  clip plays its audio fastest, past the piano roll's deepest zoom, so that a hit in a four-minute file can be placed to
  the millisecond. Follow follows the playhead in it as in the piano roll. The view stays where it was put across edits,
  Undo, Redo and the clip's renders; another clip, or Zoom to Fit, shows the whole file again, and so does a change that
  leaves the view wholly outside the audio (the clip moved far in the song). While a drag on the audio goes on, the view
  holds as it was, the audio growing past it or shrinking in it.
- **The clip's part is in its track's colour** and the audio its edges trim off is shaded, so the clip can be trimmed
  back out to it. Gain shows in the waveform's height. The waveform is drawn backwards while the clip plays backwards.
  Zoomed in closer than its levels (fewer than 256 samples a pixel), it is drawn from the file's samples, read in the
  background for the stretch in view and as much either side: each pixel from the lowest sample under it to the
  highest, and, where a sample is wider than a pixel, a line through them, with a dot on each from 4 pixels apart. Until
  they are read it shows the levels, in steps. The playlist zoomed in far draws them so too.
- **Snapping:** with Snap on, what a drag places (an edge, a fade's end, the audio slipped under the clip, a warp
  marker or a hit dragged as one) goes onto the clip's start or end, a warp marker or a hit within 6 pixels of it,
  before the grid, with a line in the accent colour where it went while the mouse is down; a fade goes onto no grid.
  Alt frees it from both. A marker's drag goes onto nothing it stretches: not the hits between the markers either side
  of it, nor the clip's end where no marker comes after it. While a marker is dragged, the hint bar says where it is and
  how many times as long as it plays straight the audio is either side of it ("Warp marker at 5.2.3: ×1.25 before it,
  ×0.80 after it").
- **The ruler counts the song's bars** where the audio plays, so trims and fades line up with the song's grid. Its
  grid is the lower panel's, which the piano roll shares.
- **There are no tools to choose.** Alt places freely, as everywhere.

| On the audio | Does |
| --- | --- |
| Drag an edge (a bracket with a grip) | Trims the clip |
| Drag a round handle at a top corner | Fades the clip in or out |
| Double-click a fade's corner handle | Takes the fade away |
| Drag the hollow handle half way along a fade | Bends its curve |
| Double-click that handle | Straightens the fade |
| Right-click that handle | Switches the fade between a curve and an S-curve |
| Drag the clip's part | Slips the audio under it with the pointer, as the playlist's Slip tool does: the clip stays where it is in the song and plays another part of its audio |
| Right-click elsewhere on the clip | The four fade shapes |
| Double-click along the top | Pins the audio there with a warp marker |
| Drag a warp marker or a hit | Moves it, onto the clip's edge, a marker or a hit near it or else the grid, unless Alt is held; a hit becomes a marker |
| Double-click a warp marker | Removes it |
| Right-click along the top | Delete Warp Marker, Quantize Audio, Delete Warp Markers |

**A fade** is a curve or an S-curve bent from -1 to 1. A curve bent to 1 is convex (quick at first), to -1 concave; an
S-curve bent to 1 is slow at both ends, to -1 quick at both. The four fade shapes of the menus and the inspector set
the four ends of that range; the inspector's Shape list draws each beside its name, a fade in by that curve.

**How the clip plays its audio,** in the area's tab row after Snap and the grid, as fields to drag, scroll or type in,
each named by its unit ("-3.0 dB", "+2 st", "+10 ct", "120 BPM") and its tooltip, each change one undo step. One
that doesn't fit the row is an item of its More menu that says its value and opens a field to type another in. The
clip's name and its file's name, rate and length are written at the audio's foot.

- **Gain,** from -60 to +24 dB, with **Normalize** beside it, which sets the gain so that the loudest peak of the part
  of the file the clip plays is at -1 dB. Normalize is one undo step and writes no file. It reads the part as
  recorded, before pitch, stretch and fades. A silent clip keeps its gain. Nothing normalizes by itself.
- **Pitch,** up to 48 semitones up or down, and **Fine,** 50 cents either way. The clip keeps its length.
- **Reverse,** a switch with two arrowheads pointing back: the same part of the audio plays, backwards, where the
  clip is.
- **Follow Tempo,** a switch with the metronome a following clip shows in the playlist, with the clip's **Tempo:** following, the clip stretches with the song's tempo, keeping its pitch,
  from the tempo its file gives, or else the song's where the clip starts, so nothing changes until either tempo does.
  Setting the tempo the audio was played at puts it in time: the clip keeps its start and the audio in it, and gets
  shorter or longer.

Reverse, Follow Tempo and Normalize are commands too, for the selected audio clips, in a clip's right-click menu in
the playlist and in the command search.

**Warp markers:**

- A marker pins a time of the clip's audio to a beat. Between two markers the audio stretches to fit; before the first
  and after the last it plays straight; the clip's start keeps its audio.
- A clip with markers follows the tempo, and turning Follow Tempo off takes them away. Markers keep their beats when
  the clip's tempo changes. An alias shares its clip's markers.
- Along the top of the audio, the hits Phazite finds in it (once for each file, in the background) show as small
  ticks, and the markers as flags in the warning colour, each with a line down the audio.
- **Quantize Audio** moves each hit the clip plays to the nearest grid line, through a marker of its own; the clip's
  start holds, and so do markers no hit replaces. In the audio clip editor it is Quantize (Ctrl+U), to its grid; in
  the playlist, the clip menu's Quantize Audio, to the playlist's. One undo step.

**Commands that read much of a file work in the background.** An import's copy of a file into the project (and its
look at a file of the same name there), the copy of a sound put on a drum pad, the sampler or a wavetable, kept by
Swap or found for a missing file, Normalize's peaks and Quantize Audio's hits are read on a thread of their own, one
command after another, so that a long recording never stops the window's drawing and the audio. To the user they
behave as if they read at once: from the moment one starts, the window takes no clicks or keys (but those of the
few commands that change nothing, as while a mouse button is down: play and stop, the tools, the zoom), so nothing
done meanwhile lands before their step or is lost under it; a short one ends before anyone notices, and one that takes
longer than a second shows its progress with Cancel in the window a freeze shows (a render asked for meanwhile waits
its turn). The command's undo step is the next after the step before it, never inside a drag or a Swap's trial in
progress (a trial open as it starts is kept first, as an edit made at once keeps it). If something other than the user
changed the song meanwhile so that the result no longer fits (the clip or the track gone, the clip trimmed, at another
gain or playing another file, the project moved), nothing changes and a notice says why; opening another project
stops it at once. Cancel leaves the project as it was, and lets go of the window at once, even when the read is stuck
in the system (a network share gone), which is then let finish unseen, what it wrote deleted. A quit doesn't wait for
it, nor does another project; an unsaved project's folder is deleted once no such read may write there.

**Stretched, pitched and reversed audio is prepared in the background.** Phazite renders the whole file with Rubber
Band's R3 engine into the project's cache folder, and the clip plays the render. The clip is silent until the render
is ready, and the editor and the status bar say so meanwhile. Clips that play a file alike share a render, and undo
plays the earlier render at once.

## Decisions

- Time counts from the clip, not from the song: a pattern's bar 1 is where it starts, as in FL Studio and Ableton Live.
- FL Studio's mouse model: a click adds a note and a right-click deletes it, in every keymap.
- The piano roll does not turn pages while the song plays, so that the notes being edited stay in view.
- The Smart Tool draws notes, so the piano roll has no Draw tool.
- A key belongs to a track and is off until chosen.
- No "stamp the current chord": the chord lane's tones are tinted in the rows to draw by.
- Transforms stay editable until applied, so that a preview is never made permanent by selecting something else.
- The audio clip editor opens on the whole file, so that the clip cannot be lost in it, and zooms and scrolls within
  the file alone; it has handles and no tools.
- Normalize sets the clip's gain to -1 dB and writes no file, with no level to choose.
- One stretch algorithm, rendered in the background before it plays, rather than several played live.
- The piano roll's and the audio clip editor's settings are in the tab row, not in a column down their left, so that
  the notes and the audio take the editor's whole width (the owner, 2026-12-04). What a click adds is in the More
  menu: it follows the note touched last, and is seldom set by hand.
- One lane under the notes, which shows one thing at a time (the velocities or one controller on one channel), as FL
  Studio's event lane and Ableton Live's envelope do; no stack of lanes. Its chooser marks values the clips hold that it
  doesn't show, so that nothing plays unseen.
- A controller's values are steps, as MIDI has them, with no curves or handles: a ramp is many values, no closer than
  1/64 of a beat, and a value that repeats the one before it is left out.

## Not built

- Several controller lanes at once; curves and ramps as single shapes that stay editable; selecting, copying and moving
  a controller's values; values that move with their notes: Planned.
- Drawing a note's pressure (its lane shows and deletes it), per-note expression and MPE: Planned, after version 1.
- 14-bit controllers and NRPN as one lane (each of their controllers shows in a lane of its own): Planned. A lane for a
  plug-in's parameters is automation, in the playlist.
- A note's MIDI channel (1 to 16; a new note's is 1) shows and changes in the inspector; the piano roll shows no channel
  for notes (no colour by channel, no channel filter).
- Pitch glides between notes sent to plug-ins as MPE note expression: Planned, after version 1.
- A choice of ghost notes per track, and a single click on a ghost note to go to its track: Planned; today one switch
  shows every other track's notes, and a double-right-click on one shows its clip.
- Flam, velocity scaling, reverse and flip transforms: Planned.
- A key of its own for every transform: Planned; Quantize..., and in FL Studio's keymap Strum... and Arpeggiate...,
  have one.
- A switch from clip time to song time, to edit a whole track: Planned.
- Articulations in a lane under the notes: Planned, after version 1.
- "Stamp the current chord": Declined.
- In the audio clip editor: a choice of stretch algorithms (a mode for drum loops), formants, and gain changes inside a
  clip: Planned. Warp commands that detect the tempo (Warp From Here, Set 1.1.1 Here, Warp as a loop of so many bars),
  with a sensitivity for the hits: Planned, after version 1.
- A waveform zoom for the whole playlist: Planned.

## In the code

- `src/ui/pianoroll/PianoRoll.h`, with its parts in `PianoRollParts.h`: rows (`PianoRollRows.cpp`), the note grid
  (`PianoRollNotes.cpp`) and its tools (`PianoRollNoteTools.cpp`, a class for each kind of drag in `PianoRollDrags.*`),
  the keys, the velocity lane and the transform bar (`PianoRollLanes.cpp`), the controller lane and its chooser
  (`PianoRollControlLane.cpp`), and the transforms, menus and commands (`PianoRollCommands.cpp`).
- `src/ui/pianoroll/DrumRows.h`: which rows a drum track shows, and in what order.
- `src/model/notes/NotesModel.h` (the notes and the controllers' values by IDs), `src/model/base/NoteValues.h` (notes as
  plain values, the transforms, keys and scales, chord stamps, and the controller lanes, `ControlLane`).
- `src/ui/audioclip/AudioClipEditor.h`.
- `src/model/arrangement/AudioClipModel.h` (gain, pitch, reverse, tempo, warp markers, Quantize Audio),
  `PlaylistValues.h` (`FadeCurve`), `internal/Transients.h` (the hits), `internal/ClipRenders.h` (the renders).
- `src/devices/stretch/Stretch.h`: stretching, pitching and reversing with Rubber Band.
- `src/ui/timeline/TimelineEditor.h`: the time line, grid and tools both editors share with the playlist.
