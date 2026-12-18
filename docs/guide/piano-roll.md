---
title: The piano roll
description: Drawing and editing notes, velocity, controllers, the grid, ghost notes, drum mode, the transforms, chord stamps and keys.
sidebar:
  order: 4
---

The piano roll edits the notes of MIDI clips. It is the clip editor's tab in the lower panel, called **Piano roll**
while it shows MIDI clips: select a MIDI clip in the playlist, or double-click one, and press **F7** if the tab isn't
showing.

## What it shows

- **Which notes:** the MIDI clips selected in the playlist, several at once, each in its track's colour. With a track
  selected, or one of its devices, it shows the track's clip at the playhead or the nearest one. On a track without
  clips, the first note you draw starts a clip. With clips of several tracks, the track it edits (its key, its
  instrument, and the Devices tab beside it) is the one of the clip new notes go into: the first, until you draw or
  click a note in another.
- **Time counts from the clip:** bar 1 is where the clip starts, and the grid counts from there.
- **The tools,** **Snap**, the grid and **Follow Playback** are in the tab row, and after them the piano roll's
  settings: the track's **Key**, the **Chord** stamp and the **Ghost notes** switch. On a track without an instrument,
  **Choose instrument** shows there first, as its notes make no sound.
- **The More button (…)** at the row's end has **Next Note** and the notes' menu, and whatever of the row doesn't fit
  the window. **Shift**+right-click on the notes opens the notes' menu too.
- **The corner over the keys** says which clip shows and the bar of the song where it starts.

Clips grow with their notes: a note drawn or moved past its clip's end makes the clip end at the end of that bar, but
never past the start of the next clip on the track.

## Drawing and editing notes

| Gesture | Does |
|---|---|
| Click on empty grid | Adds a note, with the length and velocity the next note's setting shows |
| Right-click a note | Deletes it |
| Right-click empty grid | Clears the selection |
| Drag a note | Moves it; **Ctrl** copies it |
| Drag a note's left or right edge | Changes where it starts or ends |
| **Ctrl**+click or **Shift**+click a note | Adds it to the selection, or takes it out |
| Hold **Alt** while dragging | Leaves the grid |
| **Escape** during a drag | Takes the drag back, leaving nothing to undo |
| Click a key at the left | Plays it and selects its notes; **Ctrl**+click adds them |
| Drag along the keys | Selects the notes of a range of keys |
| Wheel | Scrolls; **Shift**+wheel sideways, **Ctrl**+wheel or a trackpad's pinch zooms, **Alt**+wheel makes the rows taller or shorter |
| Middle-button drag | Moves the view |

A click and a right-click work this way in every keymap.

**The next note.** A new note takes the length and velocity of the note you touched last. **Next Note** in the More
menu (…) says them ("1/4 beat, velocity 100"); its submenu chooses another length (or a step of the grid) and
velocity.

With Snap on, a note moves by whole steps of the grid from where it was, so a note that is off the grid stays as far
off it; **Quantize** puts it on the grid.

## Tools

The playlist's tools work here on the same keys ([The playlist](playlist.md#the-other-tools)). The Smart Tool draws
notes, so there is no Draw tool: its key picks the Smart Tool. **Paint** lays notes along the grid as you drag (in the
key with Snap to Key, and as chords with a chord stamp). Slice, Select, Mute, Delete and Zoom work on notes as they do
on clips; Slip has nothing to do in the piano roll.

## Keys for selected notes

| Key | Does |
|---|---|
| **Up**, **Down** | Transposes them a semitone |
| **Shift+Up**, **Shift+Down** | Transposes them an octave |
| **Shift+Right**, **Shift+Left** | Lengthens or shortens them by a step of the grid |
| **Left**, **Right** | Nudges them a step of the grid |
| **Ctrl+D** | Duplicates them right after themselves |
| **0** | Mutes or unmutes them |
| **Ctrl+A** | Selects all the notes |
| **Escape** | Closes an open transform, then deselects the notes, then picks the Smart Tool |

These are the Phazite keymap's keys; the [keyboard reference](keyboard.md#notes) has the others.

## Velocity

Quieter notes are paler, with a bar along each note's foot as long as its velocity. The velocity lane under the notes
shows a stem for each note.

| In the velocity lane | Does |
|---|---|
| Drag from a selected note's stem | Changes every selected note's velocity by as much, keeping their differences |
| Drag elsewhere | Sets the velocities under the pointer |
| Right-drag | Draws a straight ramp |
| Wheel over a note's stem | Raises or lowers the velocities there, a burst of turns one undo step; elsewhere it scrolls, and a scroll you began goes on past the stems |
| Drag the line over the lane | Makes the lane taller or shorter; drag it all the way down to fold the lane to a thin row, and up from the row to open it |
| Double-click the line over the lane | Opens the lane at its first height |

**Fold the Lane**, last in the list at the lane's top left, folds it or opens it again as tall as it was.

## Controllers

The lane under the notes shows the velocities, or a controller's values: the sustain pedal, the mod wheel, any other
controller, the pitch bend, the keys' pressure or program changes, on one MIDI channel. Click the list at the lane's
top left (it reads **Velocity**) and pick one; on a folded lane, that opens it:

- **In these clips** lists what the clips you are editing hold. While they hold values the lane doesn't show, the list
  has a dot before its arrow, and its tooltip names them: they play, whichever lane shows.
- Then the usual ones (**Pitch Bend**, **Mod Wheel**, **Sustain Pedal**, **Expression**, **Volume**, **Pan**,
  **Channel Pressure**, **Program Change**), **Other Controller** for any controller by its number, and **Channel** for
  the same kind on another channel.
- **Delete All** removes every value of the lane that plays in the clips, as one undo step (what a trim hides in a clip
  stays).

A value holds until the next, as MIDI plays it: the lane draws steps, filled under them in the clip's colour (the pitch
bend from its middle, up and down). A program change shows as a line with its number. Each clip opens on the lane you
left it on.

| In a controller lane | Does |
|---|---|
| Drag | Draws the values under the pointer: one at each step of the grid with Snap on, finer with Snap off or **Alt** |
| Click | Sets one value |
| Right-drag | Draws a straight ramp, put in place when you let go |
| Drag with the Delete tool | Deletes the values you pass over |
| **Escape** during a drag | Takes it back |

Values go into the clip that plays where you draw, never past it; a value that repeats the one before is left out. A
note's pressure (polyphonic aftertouch) is shown and can be deleted, not drawn yet.

## Slide and portamento notes

The notes' menu makes the selected notes **Slide Note** or **Portamento** notes, and plain notes again.

- A **slide note** plays nothing itself: the notes sounding as it starts glide to its pitch over its length, as an 808
  bass glides. It shows a triangle at its start.
- A **portamento** note glides in from the note played before it, over the instrument's Glide time. It shows a rising
  stroke.

Phazite's own instruments play both. Plug-ins get portamento notes as plain notes, and no slide notes.

## Keys and scales

A key belongs to a track. Click **Key** in the tab row (it reads **Key** until you choose one, then the key's name)
and pick a root and a scale.

- With a key, the rows outside it are shaded.
- **Snap to Key** places new notes, and notes you drag up or down, only on the key's notes.
- **Use This Key on Every Track** gives every track the key of the track shown.
- **Transpose...** can move notes in steps of the key rather than in semitones.

While the song has chords on its [chord lane](chords.md), the rows of the chord playing at each place are tinted, to
draw by.

## Chord stamps

Click **Chord** in the tab row (it reads **Chord** until you choose one, then the chord's name) and pick a chord: Major, Minor, 7, Maj7,
m7, Sus2, Sus4, Dim, Aug, 6, m6, 9, Maj9, Power, m7b5, Dim7 or m9. From then on a click places that chord, built up from
the note clicked. Choose **Off** for single notes again.

## Ghost notes

The **Ghost notes** switch shows the notes of the other tracks' clips faintly behind the clip you are editing. A
double-right-click on a ghost note shows its clip in the piano roll.

## Drum mode

On a track with a drum sampler, the piano roll starts in drum mode: the rows show the pads' names instead of piano
keys, and notes are drawn as hits.

- Drag a row's name up or down to reorder the rows.
- Right-click a row's name to hide that row (**Hide** and its name), or **Show All Rows** to bring them all back.
- **Drum Mode**, in the notes' menu, turns it on or off.

## Transforms

The notes' menu (the More button, or **Shift**+right-click) has the transforms in two groups.

**Show what it does first:** **Quantize...**, **Legato...**, **Chop...**, **Transpose...**, **Strum...**,
**Humanize...** and **Arpeggiate...** open a bar over the notes with the transform's settings, and show what it would
do before you apply it. Change the settings until it sounds right, then click **Apply** (or press **Enter**); **Cancel**
or **Escape** leaves the notes as they were.

| Transform | Settings |
|---|---|
| Quantize... (**Ctrl+Shift+U**) | Strength, swing, and **Ends too** to move the notes' ends as well |
| Legato... | The gap left before the next note |
| Chop... | Cuts the notes into pieces a step of the grid long |
| Transpose... | Semitones, or steps with **In key** |
| Strum... | The step between a chord's notes, and **From the top note down** |
| Humanize... | How much the timing and the velocity vary |
| Arpeggiate... | The gate, and the order: up, down, or up and down |

**Right away:** **Quantize** (**Ctrl+U**), **Legato** (**Ctrl+L**) and **Chop** (**Ctrl+E**) apply at once, with the
settings Quantize..., Legato... and Chop... were given last.

The menu also has **Cut**, **Copy**, **Paste**, **Duplicate**, **Delete** and **Mute**, **Select All Notes** and
**Deselect All Notes**, and the switches **Drum Mode**, **Ghost Notes** and **Snap to Key**.

## Capture

**Capture** (**Ctrl+Shift+C**) turns what you played in the last 30 seconds, recording or not, into a clip
([Recording](recording.md#capture)).

## Not yet

- Several controller lanes at once, curves, selecting and moving a controller's values, drawing a note's pressure and
  per-note expression: planned. A note's MIDI channel shows and changes in the inspector.
- Ghost notes chosen track by track: planned; the switch shows every other track's notes.
- Flam, velocity scaling, reverse and flip transforms: planned.
- Editing a whole track in song time rather than clip by clip: planned.
- Pitch glides sent to plug-ins (MPE): planned.
