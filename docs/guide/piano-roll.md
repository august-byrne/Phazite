---
title: The piano roll
description: Drawing and editing notes, velocities and controllers, keys, chords, drum mode and transforms.
sidebar:
  order: 4
---

The piano roll edits the notes of MIDI clips. Double-click a MIDI clip in the playlist to open it. **F7** shows and hides the piano roll.

## What it shows

You see the MIDI clips selected in the playlist. Select several to edit them together. Each has its track's colour. New notes go into the clip whose notes you drew or clicked last.

Select a track instead to see its clip at the playhead or the nearest one. On a track without clips, the first note you draw makes one.

Bar 1 is where the clip starts. The corner over the keys names the clip and its place in the song. A clip grows to the end of the bar when you draw past its end.

The tab row holds the tools, the grid, the track's **Key**, the **Chord** stamp and **Ghost notes**. **More** (…) at its end opens the notes' menu. **Shift**+right-click on the notes opens it too.

## Drawing and editing notes

| Gesture | Does |
|---|---|
| Click the grid | Adds a note |
| Right-click a note | Deletes it |
| Drag a note | Moves it. **Ctrl** copies it |
| Drag a note's left or right edge | Changes its start or end |
| **Ctrl**+click or **Shift**+click a note | Adds it to the selection or takes it out |
| **Ctrl**+drag on the grid | Selects the notes in a rectangle |
| Right-click the grid | Clears the selection |
| Hold **Alt** while dragging | Ignores the grid |
| **Escape** while dragging | Cancels the drag |
| Click a key at the left | Plays it and selects its notes |
| Drag along the keys | Selects the notes of all those keys |
| Turn the wheel | Scrolls. **Shift** scrolls sideways, **Ctrl** zooms and **Alt** changes the rows' height |
| Drag with the middle button | Moves the view |

A new note gets the length and velocity of the note you touched last. **Next Note** in the More menu sets them by hand.

With **Snap** on, notes move by whole steps of the grid. A note that is off the grid stays off it by the same amount. **Quantize** puts it on the grid.

## Tools

The playlist's tools work here with the same keys ([The other tools](playlist.md#the-other-tools)). The Smart Tool draws notes itself. The Draw Tool's key picks it too. **Paint** lays notes along the grid as you drag.

## Keys for selected notes

| Key | Does |
|---|---|
| **Up**, **Down** | Transposes them a semitone |
| **Shift+Up**, **Shift+Down** | Transposes them an octave |
| **Left**, **Right** | Nudges them a step of the grid |
| **Shift+Right**, **Shift+Left** | Lengthens or shortens them by a step |
| **Ctrl+D** | Duplicates them right after themselves |
| **0** | Mutes or unmutes them |
| **Ctrl+A** | Selects all the notes |
| **Escape** | Deselects them |

[Keyboard shortcuts](keyboard.md#notes) has the keys of the other keymaps.

## Velocity

Quieter notes look paler. The lane under the notes has a stem for each note's velocity.

| In the lane | Does |
|---|---|
| Drag a selected note's stem | Changes all the selected notes by the same amount |
| Drag anywhere else | Sets the velocities under the pointer |
| Right-drag | Draws a straight ramp |
| Turn the wheel over a stem | Raises or lowers the velocities there |
| Drag the line over the lane | Changes the lane's height. Drag it all the way down to fold the lane |
| Double-click that line | Goes back to the first height |

## Controllers

The same lane also shows pitch bend, the sustain pedal, program changes and any MIDI controller. Click the list at its top left to choose:

- **In these clips** lists what the clips already hold. A dot on the list means they hold something the lane isn't showing.
- **Pitch Bend**, **Mod Wheel**, **Sustain Pedal** and the other common ones follow.
- **Other Controller** has the rest by number.
- **Channel** switches to another MIDI channel.
- **Delete All ... Values** empties the lane.
- **Fold the Lane** folds it and opens it again.

Each value holds until the next one.

| In a controller lane | Does |
|---|---|
| Click | Sets one value |
| Drag | Draws a value at each step of the grid. **Alt** draws finer |
| Right-drag | Draws a straight ramp |
| Drag with the Delete Tool | Deletes values |

## Slide and portamento notes

**Slide Note** and **Portamento** in the notes' menu change the selected notes.

- A **slide note** makes no sound of its own. The notes already sounding glide to its pitch over its length. It has a triangle at its start.
- A **portamento note** glides in from the note before it. The instrument's **Glide** sets how long that takes. It has a rising stroke at its start.

Phazite's own instruments play both. Plug-ins play portamento notes as plain notes and leave slide notes out.

## Keys and scales

Click **Key** in the tab row and choose a root and a scale. Each track has its own key. The rows outside it are shaded.

- **Snap to Key** keeps the notes you draw and drag in the key.
- **Use This Key on Every Track** copies the key to all the other tracks.
- **Transpose...** can move notes by steps of the key.

If the song has a [chord lane](chords.md), the rows of the current chord are tinted.

## Chord stamps

Click **Chord** in the tab row and choose a chord. A click on the grid now places the whole chord from that note up. **Off** goes back to single notes.

## Ghost notes

**Ghost notes** in the tab row shows the other tracks' notes faintly behind yours. Double-right-click one to edit its clip.

## Drum mode

A track with a drum sampler opens in drum mode. The rows have the names of its pads.

- Drag a row's name to move the row.
- Right-click a row's name to hide the row. **Show All Rows** brings them all back.
- **Drum Mode** in the notes' menu turns it on or off.

## Transforms

The notes' menu has these transforms. Each shows what it would do to the selected notes. Change its settings until you like the result and click **Apply** (**Enter**). **Escape** closes it without changing the notes.

| Transform | What it does | Settings |
|---|---|---|
| **Quantize...** (**Ctrl+Shift+U**) | Moves notes to the grid | Strength, swing and **Ends too** |
| **Legato...** | Makes each note last until the next | The gap between them |
| **Chop...** | Cuts notes into pieces a grid step long | |
| **Transpose...** | Moves notes up or down | Semitones or steps of the key |
| **Strum...** | Starts a chord's notes one after another | The step and **From the top note down** |
| **Humanize...** | Varies the notes a little | Timing and velocity |
| **Arpeggiate...** | Plays a chord one note at a time | The gate and the order |

**Quantize** (**Ctrl+U**), **Legato** (**Ctrl+L**) and **Chop** (**Ctrl+E**) apply at once with the settings you used last.

## Not yet

- Several controller lanes at once
- Curves in a controller lane
- Selecting and moving a controller's values
- Drawing a note's pressure and per-note expression
- Choosing which tracks' ghost notes show
- Flam, velocity scaling, reverse and flip
- Editing a whole track in song time
- Pitch glides for plug-ins (MPE)
