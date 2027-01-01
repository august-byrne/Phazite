---
title: Audio clips
description: The audio clip editor - zooming in to the sample, snapping, trimming, fades, gain, pitch, reverse, following the tempo, warp markers, Quantize Audio - and consolidating clips.
sidebar:
  order: 5
---

An audio clip plays a part of an audio file. You can trim, fade and copy it in the [playlist](playlist.md), and edit
the rest in the audio clip editor: the clip editor's tab in the lower panel, called **Audio clip** while it shows one.
Select an audio clip, or double-click it, and press **F7** if the tab isn't showing. It edits the first audio clip
selected.

## In the playlist

- **Trim:** drag a clip's left or right edge.
- **Fade:** drag from a clip's top-left or top-right corner.
- **Crossfade:** drag where two audio clips touch; each plays over the other while one fades out and the other in.
- **Fade shapes:** **Linear Fades**, **Convex Fades**, **Concave Fades** and **S-Curve Fades**, in the clip's
  right-click menu under **Fade Shape**, set the shape of the selected clips' fades.
- **Gain** is in the inspector and in the audio clip editor.

## The audio clip editor

The editor opens a clip on its whole file, as wide as the editor. The part the clip plays is in its track's colour, and
what its edges trim off is shaded, so you can drag them back out. The ruler counts the song's bars where the audio plays,
so trims and fades line up with the song's grid. There are no tools to choose: everything is a handle on the audio, and
**Alt** places freely, as everywhere.

### Zooming and scrolling

It zooms and scrolls as the piano roll does:

- **Ctrl+wheel** (or a trackpad's pinch) zooms in or out around the pointer. It zooms out as far as the whole file, and
  in until a single sample of the audio is a few pixels wide, so that a hit can be placed to the sample. Close in, the
  waveform shows the samples themselves: a line through them, with a dot on each.
- **The wheel**, up and down or sideways, scrolls along the audio.
- **The overview** along the top shows the whole file in miniature, with the clip's part and its warp markers: drag the
  lighter part in view to scroll, or its ends to zoom.
- **Zoom In**, **Zoom Out** and **Zoom to Fit** (in the View menu, or their keys) act on the editor while it was the
  editor used last. Zoom to Fit shows the whole file again.
- **Follow** in the tab row scrolls the view along with the playhead while the song plays, as in the piano roll.

The view stays where you put it while you edit, undo and redo. Another clip opens on its whole file.

### Snapping

With **Snap** on, what you drag in the editor (an edge, a fade, the audio under the clip, a warp marker or a hit) goes
onto the clip's start or end, a warp marker or a hit when you bring it near one, and otherwise onto the grid (fades
don't go onto the grid). A line in the accent colour shows what it snapped to while you drag. **Alt** places freely.
While you drag a warp marker, the hint bar at the window's foot says where it is and how stretched the audio is on
either side of it (×1.00 plays at its own speed).

| On the audio | Does |
|---|---|
| Drag an edge (a bracket with a grip) | Trims the clip |
| Drag a round handle at a top corner | Fades the clip in or out |
| Double-click a fade's corner handle | Takes the fade away |
| Drag the hollow handle half way along a fade | Bends its curve |
| Double-click that handle | Straightens the fade |
| Right-click that handle | Switches the fade between **Curve** and **S-Curve** |
| Right-click elsewhere on the clip | The four fade shapes |
| Drag the clip's part | Slips the audio under the clip, with the pointer: the clip stays where it is in the song and plays another part of the audio |

## Gain, pitch and reverse

In the tab row, after Snap and the grid, as fields to drag, scroll or type in, each named by its unit and its tooltip.
In a narrow window, what doesn't fit is in the More menu (…) at the row's end.

| Control | Does |
|---|---|
| Gain ("0.0 dB") | From -60 to +24 dB. The button beside it, **Normalize**, sets the gain so that the loudest peak of the part the clip plays is at -1 dB. It changes no file |
| Pitch ("0 st") | Up to 48 semitones up or down. The clip keeps its length |
| Fine ("0 ct") | Up to 50 cents up or down |
| Reverse (two arrowheads pointing back) | Plays the same part of the audio backwards. The waveform is drawn backwards too |

The clip's name and its file's name, sample rate and length are written at the foot of the audio.

**Reverse** and **Normalize** are commands too, for every selected audio clip, in a clip's right-click menu in the
playlist.

## Following the tempo

With **Follow Tempo** on (the metronome switch in the tab row), the clip stretches with the song's tempo and keeps its
pitch. The tempo field beside it ("120 BPM") is the tempo the audio was played at: it comes from the file when the file says, or else is the song's tempo where the clip
starts, so nothing changes until either tempo does. Set it to the audio's real tempo to put the audio in time with the
song.

**Follow Tempo** is also in a clip's right-click menu in the playlist, for every selected clip. **Samples Follow
Tempo**, under the transport bar's tempo field, switches it for every sample in the song at once
([The window](window.md#the-transport-bar)). A clip that follows the tempo shows a metronome mark at its top right.

Stretched, pitched and reversed audio is prepared in the background. Meanwhile the clip is silent, the editor says
"Preparing the audio. The clip is silent until it is ready." and the status bar shows **Stretching**.

## Warp markers

A warp marker pins a moment of the audio to a beat of the song. Between two markers the audio stretches to fit; before
the first and after the last it plays straight.

Along the top of the audio, the hits Phazite finds in it (drum hits, notes starting) show as small ticks, and the
markers as flags with a line down the audio.

| Along the top | Does |
|---|---|
| Double-click | Pins the audio there with a marker; on a hit, pins the hit |
| Drag a marker or a hit | Moves it, onto a marker, a hit or the clip's edge nearby or else the grid, unless **Alt** is held. A hit dragged becomes a marker |
| Double-click a marker | Removes it |
| Right-click | **Delete Warp Marker** (over a marker), **Quantize Audio** and **Delete Warp Markers** |

A clip with markers follows the tempo; turning **Follow Tempo** off takes its markers away.

## Quantize Audio

**Quantize Audio** moves each hit the clip plays to the nearest grid line, with a marker of its own, so that a loose
drum loop plays on the beat. The clip's start stays where it is. In the audio clip editor it is **Quantize**
(**Ctrl+U**), to the editor's grid; in the playlist, **Quantize Audio** in a clip's right-click menu works on every
selected audio clip, to the playlist's grid.

Normalize and Quantize Audio read the clip's audio first. For a long recording that takes a moment: the window holds
still meanwhile (it takes no clicks or keys but play and stop), and after a second a small window shows how far it
is, with **Cancel**, which leaves the clip as it was.

## Converting to MIDI

**Convert to MIDI...**, in an audio clip's right-click menu in the playlist, writes the notes Phazite hears in the clip
into a MIDI clip on a new track below it. It works best on one instrument at a time. It isn't made for drums.

| Option | Does |
|---|---|
| Sensitivity | Higher finds quieter notes, and more that aren't there |
| Shortest note | Leaves out anything shorter |
| Pitch bends | Writes the slides and vibrato of notes that play alone, up to two semitones either way |

A Synth plays the new track, and your audio stays as it is. Solo one or the other to compare them.

**Detect Chords**, in the same menu, writes the clip's chords into the [chord lane](chords.md) instead, in place of any
over the clip.

Both work on one clip at a time, up to half an hour long, and use a model called Basic Pitch. The first time, Phazite
shows its size, its license and what it was trained on: accept the license, then download it. It runs on your computer,
and your audio stays there.

## Consolidating

**Consolidate** (**Ctrl+J**) joins the selected clips on each track, or what lies in the selected range of time, into
one clip. Audio clips become one new audio file of what they play, before the track's effects; MIDI clips become one
MIDI clip of their notes.

## Not yet

- A choice of stretch modes (one for drum loops, say), and formant control: planned.
- Warping from a tempo detected in the audio, and a sensitivity for the hits: planned.
- Gain changes inside a clip: planned.
