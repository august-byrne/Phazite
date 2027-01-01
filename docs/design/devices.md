# Devices, containers and presets

*Design section 9.*

A device is an instrument, which turns a track's notes into sound, or an effect, which changes the sound that comes
into it. Phazite has nineteen devices of its own and hosts plug-ins as devices beside them. A container groups devices
into one device with parallel chains and eight macros, and a preset keeps a device, a container or a whole track in a
file that any project can take in.

## Status

| Feature | State | Note |
| --- | --- | --- |
| Phazite's own devices: 4 instruments, 15 effects | Built | Each has a page of its own, below |
| Many recordings across the keys (pianos, strings), in the Sampler | Built | Roadmap step 4.10: the SFZ reader, Instrument mode, a song's instrument loaded in the background with its long recordings read from disk, the instrument in the window, and the Grand Piano with its pack ([sampler.md](devices/sampler.md), "Instruments"). No Multisampler of its own |
| Sixteen devices in place of twenty: one synth; Motion; the Exciter in the Saturator; Stereo; Age | Built | Roadmap stage 6 (S6.6, S6.7, S6.10 to S6.12), after the audit of 2026-11-17 |
| Time (Half Speed, Stutter, Tape Stop) and the Tuner | Built | |
| The Amp: captures of real amps and a cabinet | Built | |
| An instrument first, then any number of effects, on every track | Built | No limit |
| Effects moved by dragging | Built | Within a channel or a container; not from one channel to another |
| A switch and a Mix for every effect, plug-ins included | Built | The Limiter, the Multiband, the Amp, Stereo and the Tuner have no Mix |
| A/B comparison of a device's settings | Planned | |
| The Devices view: a track's instrument and effects in one column | Built | |
| One of Phazite's devices in a window of its own | Built | Containers show in the Devices view only |
| Every built-in editor whole in the default dock, without scrolling | Built | A test checks each device |
| A picture in every editor, with handles to drag | Built | |
| Containers: grouping, eight macros | Built | |
| Chains, splits and instrument containers | Built | |
| A wired graph of devices | Declined | Chains and splits do it without wires |
| Sidechain for the Compressor, the Multiband, the Vocoder and plug-ins | Built | In containers too |
| Presets of devices, containers and tracks | Built | |
| A preset loaded into a device, and Swap | Built | Swap is for Phazite's own devices |
| The presets that come with Phazite | Built | [presets.md](../presets.md) |
| A preset dropped on a device; renaming presets in the browser | Planned | |
| A device that shifts a sound's pitch as it plays | Declined | The notes, the instruments and an audio clip's Pitch do it |
| Plug-ins from others built into Phazite | Declined | They may be offered as optional downloads |

## What a device is

Each of Phazite's own devices is DSP that knows nothing of the song or of the engine that plays it (`src/devices/`).
It describes itself in a `DeviceInfo` (`src/devices/core/DeviceInfo.h`): a type ID, a name, whether it is an
instrument or an effect, whether it listens to a sidechain, its parameters, each with an ID, a name, a range, a
default and a unit, and how it is played where that never changes (its traits: an effect that delays its own copy
for the Mix says so there; a plug-in takes its blocks whole). The type ID and the parameter IDs are what projects and presets save; a choice is saved by its
name. The test vector `tests/golden/format/devices.json` lists every device's parameters.

Phazite's engine plays a device through its runner (`src/engine/nodes/DeviceRunner.h`), which hands it the audio, the
notes and its parameters' values, and does four things for every device alike:

- it applies an effect's Mix (below);
- it plays a mono channel in stereo;
- it reports the device's latency, which the engine makes up for on the other tracks ([engine.md](engine.md));
- it lets the device sleep once what comes in and what it plays have been silent for a quarter of a second, for
  longer than its latency and for as long as the tail it reports (while the song is stopped, not the tail of one that has
  heard nothing since it was reset; Age only while it is stopped: [engine.md](engine.md)). A render never sleeps. The
  device says after each block whether it may rest, its tail then and what else wakes it (`devices::Played`, what
  `process()` returns: a device without a tail returns `restsOnceQuiet`), and the runner decides from that.

Parameters move smoothly, so that turning a knob does not click. Automation, modulators and macros move a device's
parameters ([automation-and-modulation.md](automation-and-modulation.md)). Each device has a guarded scenario in the
real-time audit ([realtime-audit.md](../realtime-audit.md)): steady playback through it must neither allocate nor lock.

While Low Latency is on, a device that is on and delays its sound by more than 1 ms is left out of what plays, and the
sound passes as it comes: the Limiter, the Multiband, Age, a Compressor set to Duck, one set to
Compress with a Look-Ahead that, with its drive's 6 samples, makes it more than 1 ms late, an EQ in Linear phase, and an
Amp whose capture was made at another rate than the audio output's.

## Phazite's own devices

Menus list them in this order: the instruments, then the effects by what they do.

| Device | Kind | What it is |
| --- | --- | --- |
| [Synth](devices/synth.md) | Instrument | Two wavetable oscillators (a subtractive synth's waves at first), with warps, a sub and noise, unison, a filter, three envelopes, two LFOs and eight modulation slots |
| [FM](devices/fm.md) | Instrument | Four operators in eight algorithms, for electric pianos, bells, basses and brass |
| [Sampler](devices/sampler.md) | Instrument | One sound across the keys: held and looped, played through as a one-shot, or cut into slices |
| [Drum Sampler](devices/drum-sampler.md) | Instrument | A pad on every note, 128 in all, each with up to four layers, an envelope, a filter and a choke group |
| [EQ](devices/eq.md) | Effect | Eight bands over a spectrum of what comes in and what goes out, each on the whole sound, its middle, its sides, its left or its right, and each bell or shelf dynamic if wanted (a de-esser); in minimum phase, or in linear phase at a latency of 85 ms (for a master, or one of several microphones of a source) |
| [Filter](devices/filter.md) | Effect | A resonant filter of nine types, with drive; Clean, or Driven, its resonance saturating and singing |
| [Compressor](devices/compressor.md) | Effect | Three modes: Compress, by a drawn curve, keyed or not; Duck, under a sidechain; and Transient, each hit's attack and tail |
| [Multiband](devices/multiband.md) | Effect | Three bands of dynamics and saturation, then a master band |
| [Limiter](devices/limiter.md) | Effect | A look-ahead limiter that keeps true peaks under a ceiling |
| [Saturator](devices/saturator.md) | Effect | Drive into one of six curves, Crush among them, with a colour, a tone tilt and a band, which makes it an exciter too |
| [Amp](devices/amp.md) | Effect | A guitar or a bass through a capture of a real amp that you load, after a gate, then a tone and a cabinet |
| [Age](devices/age.md) | Effect | What a medium does to a sound, a record or a tape, each of its parts switched on or off |
| [Delay](devices/delay.md) | Effect | Echoes on a note value or a time for each side, with ping-pong, cuts and a Tape or Clean character in the loop, feedback to 110 %, modulation, ducking, a freeze, and a change of time that glides or fades |
| [Reverb](devices/reverb.md) | Effect | A room, a plate, a hall for long tails that don't ring, or an impulse: a sound file of a space, a reverse swell or a gate, by convolution at no latency |
| [Motion](devices/motion.md) | Effect | Three modes swept by an LFO: Chorus, copies of the sound, one to eight voices; Flanger, a swept comb; Phaser, swept notches |
| [Time](devices/time.md) | Effect | Three modes that play the sound's time otherwise while Engage is on: Half Speed, loops on the song's grid at a fraction of their speed; Stutter, a slice repeated, gated and pitched; Tape Stop, a tape slowing to a stop and catching up |
| [Vocoder](devices/vocoder.md) | Effect | Makes a carrier speak with the voice on its track |
| [Stereo](devices/stereo.md) | Effect | A channel's two sides: width, bass in mono, balance, mono, swap, polarity, a DC filter and gain |
| [Tuner](devices/tuner.md) | Effect | The pitch of what comes in, to a cent, as a note and how far off it is; the sound passes untouched, or muted |

The synths and the Filter share one set of filter types, described on the [Filter](devices/filter.md)'s page.
Motion's three modes share an LFO that follows the song's place, so that a sweep is the same each time a part plays.
Time's loops and slices lie on the song's grid too while it plays.

## Devices on tracks and the master

- A track has one instrument, then its effects in the order the sound goes through them. A folder that is a bus has
  effects only, and so has the master. A plain folder has none ([mixer.md](mixer.md)).
- A track holds as many effects as it needs.
- **Adding:** the **+ Instrument** and **+ Effect** buttons, in the Devices view and the mixer's strips, open menus of
  Phazite's devices and then the plug-ins found by scanning, by maker. Add Instrument or Effect (F8) opens the plug-in
  picker, and the browser's devices drag onto tracks ([browser.md](browser.md)). An instrument chosen for a track that
  has one replaces it. Each is one undo step ("Add Reverb", "Replace Instrument with Synth").
- **A device's menu** (right-click its name, at the pointer): Replace, a submenu of what can take its place (the effects,
  or the instruments with an instrument container first), as Automate is a submenu of its parameters; Move Up and Move
  Down (Move Left and Move Right where devices show in a row), Move to Chain for a device in a container, Group into
  Container or Ungroup Container, Save Device Preset... and Remove. The piano roll's instrument button has Replace
  Instrument as the same submenu.
- **Moving:** an effect's name dragged up or down the Devices view's column, along a mixer strip's slots, or from the
  one to the other, moves it there as one undo step ("Move Device"), with a line where it would go. Held at the end of
  a list longer than its room, it scrolls the list.
- **On and off:** every effect has a switch. An instrument has none: its track's mute silences it. The switch is the
  last thing on a device's line, at its right end, as on every element ([window.md](window.md)), so in a list of devices
  the switches stand in one column whatever the names' lengths; a mixer slot's reduction meter goes between the name and
  the switch.
- **Selecting:** a click on a device's name shows it; Ctrl-click or Shift-click selects devices together, to group
  them. Devices are selected on their own: selecting one deselects tracks and clips, and the other way round.
- A device on a frozen track shows faint, with its controls off, until the track is unfrozen.

## The Devices view

The lower panel's **Devices** tab (F6) shows one channel's devices ([window.md](window.md)). The channel is the
selected track's, or the selected device's or clip's; with nothing selected, the track live MIDI plays. A click on a
device's name in the mixer shows that device's channel, the master's too. The view does not name the channel: its
header in the playlist and its strip in the mixer are lit, and the column's edge is in its colour.

### The column

Down the left, a narrow column holds the channel's whole chain, then its modulators and macros, and scrolls when it
holds more than fits. It is never narrower than the panel's tabs, which stand over it: its right edge's line runs on
up through the tab row to the top of the panel, with the shown device's header right of it
([window.md](window.md), "Tools and settings in the tab row"). Beside the line of the device that shows, on the
column's edge, a 2-pixel mark in the text colour faces the editor.

- **The instrument** first, on a track: one line, its name and, where an effect's switch is, its icon. A track without
  one has a button there that chooses one, in the warning colour while its notes make no sound. A folder and
  the master hold none, and their column starts with their effects.
- **The effects** under it, one under another, in the order the sound goes through them. Each is one line: its
  name, its Mix and its switch. **+ Effect** comes after them.
- A click on a name shows that device beside the column and lights its line, with its Presets and its window's
  button under it.
- A container is one line, as an effect is.
- **Modulators,** under a line with their name: the modulators and macros as chips, each a grip to drag onto a knob,
  a name, and a meter of the modulator's output or a macro's knob. A click on a chip pops its editor out over the
  window, beside it, so that the knobs it moves stay in view; it is built on the editors' frame, its pictures first
  and its parameters in cells as a device's are ([automation-and-modulation.md](automation-and-modulation.md)).

Which device shows is remembered for each channel while Phazite runs. Until one is chosen there, a track shows its
instrument, and a channel without one its first effect that isn't a plug-in. An effect just added shows, and so does
a device shown from the mixer; when the device that showed is removed, the instrument or the first effect shows
again.

### Beside the column

The device that shows takes the whole rest of the panel:

- one of Phazite's own devices shows its editor, whole;
- a plug-in shows up to eight knobs for its key parameters, its own interface being in its window
  ([plugin-hosting.md](plugin-hosting.md));
- a container shows its macros beside its chains (below).

### A device's own window

Any of Phazite's own devices can also show in a window of its own: its window's button opens one named after the device
and its channel ("EQ - Bass"), above the main window. The window opens as wide as the editor's views side by side, where
that is at most 1376 pixels (`DeviceEditorBase::maximumSideBySideWidth`), else as its widest view, at most 1096; made
narrower, the editor wraps its parts into rows. Every shortcut and the computer keyboard work in it as in the main
window. Meanwhile the Devices view says where the editor is, its button lit, so that one editor shows the device at a
time; closing the window puts the editor back. A container has no window.

### Fitting the panel

At the default window size (1280 by 800), every built-in device shows whole in the panel, with no scroll bar
(`tests/DevicesViewTests.cpp` checks each one). The editors share a layout that makes this hold
(`src/ui/devices/DeviceLayout.h`):

- an editor is columns of titled parts, in the order the sound goes through them; a title is written in Title Case
  ("Sub and Noise", "LFO 1") and drawn as given, semibold in the text colour, as the look's section titles are
  ([vscode-look.md](../vscode-look.md)). A part may have no title, and then no title's row (a picture whose part says
  what it is, the EQ's graph with its band's row, the corner). Where it shows alone, on its tab and on its page's (a
  third of the dock), it is named by a word a producer knows for what it holds, which the editor gives it for that
  (`DeviceLayout::Part::withName()`: Motion's Graph, Sweep and Tone, the Drum Sampler's Envelope and Playback), never a
  word one of its controls shows beside it; without one, by its content's title, a grid's first control's name. A page
  is named by its column's own name where it has one (`DeviceLayout::setColumnName()`: the Drum Sampler's Pad, Motion's
  Controls), else by the part it opens on. Every column of parts that can show under tabs on a page, at a third of the
  dock or in the dock, down to the least height either allows, has a name of its own, a word for all it holds that none
  of its tabs or controls says (the Saturator's Options over its Band and its Gain on a shorter dock), so that no page
  is named as a tab shown under it. A part whose content follows a choice of the editor's takes another title as that
  changes (`DeviceLayout::setPartTitle()`: the FM's selected operator's "Op 2 Envelope"), over it, on its tab and on its
  page's, and shows its title and tab faint while what it shows does nothing, as a part switched off does
  (`DeviceLayout::setPartFaint()`: the FM's selected operator's parts while it is off);
- its parts are its Main view, and where it has more than fits the dock, a More view: the More button at the right of
  the header row shows More in Main's place, and Main again. It is a switch, drawn as a device's switches are and lit
  while More shows, its word followed by a fold's chevron, pointing right while Main shows and down while More does, as
  a folded row's: a tab would say there are two pages, and the button says there is more of the same. Space and Enter
  press it, and a screen reader hears a toggle button, on while More shows. A device with views of its own (named, a
  synth's) has their tabs in the header instead. Where the width holds them at their own widths, views show side by
  side with a line between: Main and More both, the More button then hidden, or as many named views as fit from the one
  chosen, a click on a tab showing the group that holds it, and no views' tabs while every view shows. The tabs of views
  that show together share one line, from the first's name to the last's: a line under each read as two tabs chosen at
  once. A device with
  modes has each mode's Main and More;
- the header row, along the top of the device's own window and in the Devices view in the panel's tab row instead, over
  the editor, which then gives its parts that height ([window.md](window.md)), is a tab's height and a gap: the modes'
  choice or the views' tabs, then what the whole device is set by (`addHeaderChoice()`, `addHeaderSwitch()`: a switch as wide as its name, or as a width given, the
  Delay's Freeze a large knob's, to be hit while the song plays; or a component of the editor's own, `addToHeader()`),
  in every mode's header or in one mode's alone (the Compressor's characters in Compress's, its picker
  in Duck's), the More button at its right. Where those items don't fit beside the modes, each at its least width, the
  header takes a row more under the first (and a third if need be), and a choice whose buttons don't fit a row by
  themselves shows as a list of its options' names (the Compressor's characters at a third of the
  dock). The first item beside the More button's room, with nothing before it, shows as a list there where its buttons
  don't fit there and the list does, and takes a row of its own only where the list doesn't fit either. The modes' tabs and the views' tabs that don't all fit beside the More button's
  room, each whole, show as one list of their names in their place (the Synth's and the FM's views at a third of the
  dock), titled View for the views; a choice there shows the view as its tab's click does. A click on any of the
  header's lists leaves the keys where they were, as a tab's click does (Space still plays). An editor with none of these
  has no header, nor one whose views' tabs or More button alone it would hold while what they choose among all shows
  side by side. In the tab row the header is always one row, and narrows in the order [window.md](window.md) gives: the
  views' tabs become their View list, a choice with a list (`addHeaderChoice()`) its list and a value's strip its least;
  then the least needed of the other items go into the row's More menu (…) one at a time, a choice as its options with
  the one chosen ticked, a switch as an item ticked while on, a picker as its menu, a value (the Multiband's crossovers,
  the Tuner's Reference) as its name, which opens the value as a strip beside the menu, the More button as an item
  ticked while More shows; then the modes become their list, and only where even the lists can't be whole do the views
  and the modes go into the menu too, as submenus. Nothing is drawn cut. The arrow keys move along its tabs, as along the pages' bar;
- a choice whose options are pictures without names (the Filter's types, the Saturator's shapes, Motion's Sine and
  Triangle) sits on the
  display that draws what it changes, not in the header, where nothing would say what it changes (`GraphChoice`; the
  owner, 2026-12-20): inside the display's frame, at its top left (at the left end of a strip, Motion's LFO), `Space::xs`
  from its edges, as the Multiband's slopes sit in its graph, its options the chips a header's choice shows, each named
  in its tooltip. The display draws clear of them and names the option chosen beside them where it has room (the
  Saturator's curve: the drive instead while the pointer is over it). Where the display is too narrow for every picture
  whole, it is a list of the options' names, each with its picture. A choice of pictures that changes nothing a display
  draws is named, as any control is;
- what the device puts out (its output's level, its latency) may be its corner: a column at the right, under the
  header, beside every view and mode, on every page, untitled, a line between, its width set aside first (the EQ keeps
  its Output and Phase at the right of its graph instead, as tall as it, so that the band's row has the whole width). An
  instrument's Level, last in a view of its own, and the drum sampler's Kit Level (`DeviceLayout::Part::isOutput`) stand
  in such a corner while views show side by side, where in their view's place they would be in the editor's middle, if
  the width holds as many views so, whichever is chosen (at 1192 the Synth's and the FM's just fit: their Level stays in
  its view there, and goes to the right end in a wider dock);
- a part with a picture takes the width its view has to spare, shared among such columns; with none, the parts keep
  their own widths, at the left, and so do views side by side;
- a view may lay its columns out in rows instead (the Sampler's Main: its sound drawn over a row of its mode's groups
  and a row of its amp's and filter's), each row's columns side by side and the rows one under another, an untitled
  group level with a titled one beside it; where the height doesn't take its rows, it shows them in pages;
- a column may lead every page (a multiband's band), or do so only where the others fit beside it at their least
  widths and else take a page of its own (the Drum Sampler's pads at a third of the dock);
- it is as wide at any height, and every part shows where the room takes it whole, before any goes under a tab: first
  each column as it is designed; a column too tall for the height shows its parts side by side in the width the others
  leave to spare, each under its title, the leftmost such column first; where one would still need tabs, every part in
  rows in reading order across the width, each at its own width under its title, a row as tall as its tallest part, one
  that grows taking the height left over; then that column's parts side by side again, narrowed, their controls in more
  rows, never narrower than their widest control, where every name still shows whole; only where none of that holds
  every part does a column show its parts one at a time, under tabs of their titles. The layout chosen for a size is the same every time, so that nothing flickers as
  the editor is drawn again. A part that can be switched off keeps its switch under tabs too, at the right end of the
  tabs' row, the shown part's alone, where a click switches it (one undo step, with its right-click menu as in its
  title); no switch stands in a tab, where a click on it and a click beside it would do two things. A part that is off
  has its title, or its tab's name, faint;
- in a narrower space its graphs narrow first; narrower still, the columns wrap into rows where the height allows, then
  the parts in rows of reading order, or else show in pages, as many columns on each as fit, under a bar of the pages'
  names. A page never shows a column under tabs: a column that would becomes pages of its own, all of its parts on one
  in rows where they fit so, else as many of its parts side by side on each as fit, named by the column's name where it
  is whole, else by its parts' names (the Synth's Sound at the dock's width: Source 1, Source 2 and the Tone's pages),
  so that the editor has two rows of tabs at most: the header's and one more. The one exception is a column with a part
  that doesn't fit a page even alone, at a third of the dock: it keeps its tabs on its page rather than squeeze that
  part. In the dock and wider no name, no
  value and no control's words are cut or squeezed (`tests/DeviceFrameTests.cpp` checks every editor, view, page and
  tab at the default dock and at a 1920 by 1080 window's, but for what other editors still squeeze there, which it
  lists). A part of controls narrower than its own width wraps them into more rows, each column at its controls' own
  widths, where its height takes them; a column of such parts, without a picture, shows them under tabs where its
  stack can't take them whole and a tab can. Where neither does, a part's controls narrow with its column, the widest
  columns first, each at least a knob wide, a list, buttons or a switch drawn as narrow and the words squeezed, the
  last resort. In a column narrower than their knobs side by side (a third of the dock), a
  part that makes room for them (a part of knobs, a picture over its knobs, a row of the Sampler's) wraps them into
  more rows, and a column whose parts then no longer fit shows them under tabs; other parts narrow their controls only.
  The bar shows whole the tabs that fit, never one cut short; the others are in the menu of a More button at its right
  end (three dots, as a view's tools overflow into More), which lists them by name. The page shown always has its tab,
  lit: where it is one of those, its tab takes the place of the last before the button. The arrow keys move along the
  bar, and Enter or Space chooses a tab or opens the menu;
- a tab or a page chosen stays chosen, and comes back as the width brings its tabs back;
- a device with modes (the Compressor's Compress, Duck and Transient, Motion's Chorus, Flanger and Phaser, Time's Half Speed, Stutter and Tape Stop) has its
  modes as a choice in its header, each a page of parts, and keeps its size from mode to mode.

### What the editors share

- **Controls in cells** (`src/ui/devices/ParameterControls.h`). A knob is compact (36 px, `compactKnobSize`) or large
  for a device's main controls (56, `knobSize`), with its name and its value under it, a line each (`labelLineHeight`,
  14); a cell is the knob and a gap wide (48 compact) and the knob and its two lines tall (64), or as wide as its name
  and the widest value it shows need. A grid of no knobs is in short rows, a control and its name's line. Each control
  is shown by what its parameter is: a choice of two to six options whose buttons fit side by side in three cells is
  its options as buttons across (`ChoiceButtons`), a control's height tall, its name under them and no value, a number's
  unit left off each ("24" for "24 dB/oct"; their titles keep it); a choice of more options, each a number, is a knob
  that steps through them; any other choice is a list as wide as its longest option; a switch is a button with its
  name on it, lit while it is on (`ParameterSwitch`), with no name's line. An editor may ask for another way
  (`ParameterEntry::showAs()`), such as a choice's buttons each as wide as its words (`Shown::buttonsByText`, the
  Multiband's four modes), where buttons of one width would take twice the room. The grid reads a device's
  parameters through its handle, or a modulator's (its editor's) through their descriptions and handles
  (`ParameterSource`). A grid under another of as many columns may stand each of its controls under one of that one's
  (`ParameterControls::alignColumnsWith()`: Motion's mode's own knobs under its sweep's, the Feedback under the Rate in
  every mode), where both show all their columns in a row.
- **Value strips for a dense table** (`ParameterControls::Size::strip` and `namedStrip`, the control `ui::ValueStrip` in
  `src/ui/components/Controls.h`). Where rows of like things compare at a glance (the Multiband's bands), a number is a
  strip 24 px tall (`valueStripHeight`) with its value written on it and filled from its start (or its middle, where it
  goes both ways) to its value, its modulation's range along its foot. It is a knob in all but its look: it drags up or
  right for more, takes a number typed and the arrow keys, has the knob's menu, tooltip, automation and modulation, and
  each gesture is one undo step. In a table (`strip`) each column is named once above its first row and each row's head
  (its band's name) is at its left (`ParameterControls::setRowHeads()`); a choice there is a list and a switch its
  button, a row tall. A strip that stands alone or in a row of unlike things (`namedStrip`: the Multiband's Master row
  and its header's crossovers) has its name on it, at its left, the value at its right. A cell is as wide as its strip's
  widest value and its name need, so that nothing is squeezed, and a table wider than that keeps its columns at those
  widths, at its left. A strip shows modulation along its foot, where its range and where it plays now are drawn, and
  the device's own modulation (the Synth's matrix on its oscillators' Pitch and Warp) along its top, which no press
  drags. A table narrower than its least shows a row at a time (`ParameterControls::showRowAlone()`): its controls each
  named (a strip's name on it, a list's at its left) and wrapping into as many lines as they need, as tall as its part's
  height takes (`getRowAloneHeightForWidth()`), the editor picking the row (the Multiband's tabs over it); where the
  height doesn't take those lines, more controls to a line, a list's name left out first, and a strip's name, which is
  never cut short, left out where it would be squeezed below 80 % (`ValueStrip::leastTextScale`). An entry may leave its
  control unnamed (`ParameterEntry::withoutName()`) where its words say what it is (the Multiband's Mode buttons). Where
  two parameters share a cell of a table (the FM's overview: an operator's ratio, or its frequency while it is fixed),
  the column keeps its first row's name whichever shows there.
- **A control that does nothing as the device is set shows faint and still** (`ParameterEntry::doingSomethingWhile()`:
  a test of the device's values): its name and value faint too, it takes no drag, click, wheel or key (nor a click on
  its value, which would type one), its right-click menu (Automate, Modulate) still opens and its tooltip still shows; it
  changes only as the answer does. An editor that reads the device's values once a tick for its pictures (the
  Compressor, the Filter) shows the same values in every grid of its controls that shows
  (`DeviceEditorBase::refreshControls()`), which then read none for themselves; the EQ refreshes its own grids so. Two parameters may share one cell, the one that applies showing
  (`ParameterEntry::swapsWith()`: a delay's note value or its milliseconds, by its Sync). A control the mouse holds keeps
  how it shows until it is let go, so that what a drag turns stays in view when an undo or automation changes the answer.
- **A picture of what the device does,** drawn as the sound plays, in the device's colour, which its knobs' arcs take
  too, and its values in the panel's tab row; what edits one band of the EQ or the Multiband is in that band's colour,
  as its curve and its tab's line are (`applyPartTint()`: deepened in the light mode until it reads 3:1). The colour is by kind: each device's description says its family (`devices::DeviceFamily`,
  `src/devices/core/DeviceInfo.h`), whose colours are design tokens (`src/ui/theme/DesignTokens.h`): dynamics; tone
  (the EQ and the Filter); drive (the Saturator, the Amp and Age); space (the Delay and the Reverb); motion (Motion and Time); the utilities' (Stereo and the Tuner); the Vocoder's. Instruments take the accent.
- **Pictures are controls.** A handle on a picture is a second grip on a parameter that also has a knob, so that
  everything also works from the keyboard and for screen readers. A drag is one undo step. Every picture takes a
  handle the same way (`graph::HandleDrag`, `src/ui/devices/DeviceGraph.h`), as Ableton Live's and FabFilter's do: a
  press changes no value (it grabs the parameter, as a knob's press does, for Touch and Latch), the drag moves the
  handle from its value set by hand (not from where its modulation plays it now) as far as the pointer goes, so that a
  handle taken at its edge doesn't jump to the pointer; an axis the pointer hasn't moved along keeps its value exactly,
  and a move under a pixel writes nothing. Escape takes the drag back, leaving nothing to redo; it reaches the drag
  through the window's keys while the mouse is down, so that a picture is no stop for the keyboard's focus and a click
  on one leaves the keys where they were. Envelopes drag by their points, and each stage bends by a handle in its
  middle. The wheel bends no line: over a picture it scrolls the view the picture is in, except where a device's page
  says it turns something (the EQ's Q, over a band's dot only), each turn from the value set by hand and one undo step
  for a burst of it, as a knob's wheel is (below); a press on the picture ends that step, and the wheel turns nothing
  during a drag.
- **A graph's gestures are a knob's** (roadmap step S6.9), the same in every picture, built once in `graph::HandleDrag`
  (`src/ui/devices/DeviceGraph.h`), to which each picture declares its handles (what each moves, where it is, how near the
  pointer must be, which wins where they overlap, what the pointer shows over it), and which finds, lights and describes
  the one under the pointer:
  1. **A drag** on a handle moves its parameters, as one undo step, which Escape takes back. A picture with one handle
     (the Filter's dot, Motion's, the instruments' filter pictures, the Saturator's curve, Stereo's fan, the Vocoder's
     bands, an LFO's wave) is dragged from anywhere on it, relative to where the handle is: a press beside the dot
     doesn't move it there; so is a picture whose handles are one control (a band's two ends, a drum pad's sound), by
     the nearest. A picture with several takes the handle under the pointer, or the nearest within reach (a dot or a
     point within 12 pixels of its centre, a line within 6: `GraphTint::grabDistance`); of two as near, the one drawn on
     top (the later), and where two ends of one band meet, the end that can still move, so that they never lock. Empty
     space does nothing unless the picture adds something there (the dynamics curve's right-click, the Sampler's slice
     strip).
  2. **Shift** while dragging moves it a fifth as far, the knobs' own factor (`fineDragFactor`), on every handle, pressed
     or let go in the middle of a drag without a jump. The dynamics curve keeps its own: Shift keeps a point's level,
     Ctrl its place across, and Ctrl is a line handle's fine drag (its tooltip says so).
  3. **A double-click** on a handle puts back the defaults of the parameters a drag of it moves, exactly, as one undo
     step named as the drag is (in a one-handle picture, anywhere on it). The EQ's dot puts back its band's Frequency,
     Gain and Q and leaves the band on (on and off are in its menu and on its switch). The dynamics curve's points and
     the Sampler's slices are things, not values: a double-click does nothing to a point and takes a slice away.
  4. **A right-click** on a handle shows, for each parameter it moves (and the one the wheel turns there), the menu a
     knob shows (`ui::makeParameterMenu()`): its name, Type a Value..., Automate, Delete Automation and Modulate; then the
     picture's own items (the EQ's shapes, slopes, placements and on or off; a dynamic band's Threshold). Type a Value...
     opens the knob's field over the handle, and what is typed is set as one undo step. A right-click never acts as a
     left click.
  5. **The wheel** turns one parameter over a handle, where a picture has one (the EQ's Q over a dot, the Filter's
     drive, Motion's rate or depth, Age's wow rate over the record, Stereo's width, an LFO's rate), a fifth as far with
     Shift; the pointer's tooltip and the hint bar name it ("Wheel: Band 4 Q"). Elsewhere it is passed on, so that the
     view around the picture scrolls.
  6. **Numbers while a handle is under the pointer or moves:** the picture's corner readout shows each parameter it moves,
     by name and value as its knob writes it ("Band 4  Frequency 800 Hz  Gain +3.0 dB  Q 0.71"); a picture with its own
     readout (the Filter's, the Delay's, the Reverb's, the Multiband's) keeps it.
  7. **The pointer** over a handle shows which way it moves, and the handle lights up.

  A drum pad sounds as it is pressed, as a drum machine's does, harder the higher on the pad (from 25 % at its bottom
  edge to full at its top), and at 80 % from the keyboard (Space or Enter on a pad that has the keys).
- **Every control of a parameter works alike** (`src/ui/components/Controls.h`). A burst of the wheel on a knob, a fader
  or a picture's handle is one undo step, named as a drag of it is, and one change to what plays, so that a value a
  device's latency follows (the Compressor's Look-Ahead, the EQ's Phase) makes the device anew once, as the burst ends
  (`WheelBurst`): it ends when the wheel has rested for half a second, at once at a press anywhere, the pointer leaving
  the control, a key reaching it or a shortcut run, its losing the keyboard focus, its being hidden, or a turn of the
  wheel on another control. A turn of the wheel stays with what its first notch moved (`WheelLatch`), as a browser keeps
  a scroll with what it began scrolling: a turn begun over a scrolling view (the mixer, the Devices view, the inspector,
  the settings, a device's window) goes on scrolling past every knob, fader, number field and handle that slides under
  the pointer, even where the view can go no further, and one begun on a control turns it to the end, never handing over
  to the view. A turn ends when the wheel rests for half a second, at a press, a key, the pointer leaving the control
  that took it, or a move of the pointer a tenth of a second after the last notch (a hand that nudges the mouse while it
  rolls the wheel keeps the turn); a trackpad's momentum never begins a control's turn. A key's step (the arrow keys) is
  a step of its own for each press. A right-click on any of them, a knob, a switch, a list, a choice's buttons or tabs
  and a part's switch, offers the parameter's menu: its name, Type a Value... (on a knob or a fader), Automate, Delete
  Automation while it has automation, and Modulate; a left click does what it did. A switch or a choice that a lane or a
  modulator moves shows the value as it plays, as a knob does.
- **Analyzers show both channels as one trace,** as Pro-Q's and Ableton's Spectrum's (L+R) do, but each channel
  analyzed apart and each level the louder of the two, so that a sound in the middle reads as before, and one panned
  hard or out of phase between the channels reads at its level (an average read it 6 dB low, or cancelled it). What
  the device plays reaches them through taps that hold a quarter of a second at 192 kHz (`src/devices/core/SampleTap.h`).
  Where an EQ draws a curve for the middle and the side, or the left and the right, its output's spectrum is a trace
  for each, in its curve's colour, worked out from the same tap. Every analyzer's levels go from -90 to +6 dB, as a
  sound can be over full scale inside a chain.
- **Pictures draw what is heard,** the Mix among it where the device's runner mixes what came in back in (the Filter's
  and the EQ's curves, Motion's flanger and phaser), and every parameter that changes the picture (Stereo's Mono,
  Balance and Swap Sides as well as its Width).
- **A graph of frequency against level numbers both its axes** (`graph::placeAxisLabels()`,
  `src/ui/devices/DeviceGraph.h`): the EQ's, the Filter's, the synths' filter, Motion's three pictures, the Multiband's
  bands, the Saturator's band and the Vocoder's bands. Along the bottom, right of their lines, the 1-2-5 series written
  bare, 50, 100, 200, 500, 1k, 2k, 5k and 10k, those inside the axis (20 and 20k are its edges), and "Hz" once at the
  row's right end; up the left, just above their lines (each on its line or nowhere, rising at most its gap from the
  line to clear the frequencies' row), the levels every 6 dB on the EQ and every 12 dB on the others (every second step,
  its lines with it, where a step is shorter than a number with its gaps, as a line through a number reads as that
  line's), a gain with its plus ("+12"), 0 bare, and "dB" once, after the top one on its row ("+12 dB"), so that on a
  short graph it takes no row of its own from a number. Where they don't all fit, "Hz" goes first with the first
  frequency that fits (dropped where none does), then 0, the decades 100, 1k and 10k (10k moving back inside rather than
  give way), the levels (the multiples of twice the lines' step first, nearer 0 first), "dB" (nowhere without a level's
  number), then 50, 500 and 5k, then 200 and 2k; none meets another, nor sits in the readout's row or under the graph's
  controls along its top, so a 0 whose line is within a number's height of that row isn't written (the Saturator's band,
  whose 0 is 6 dB under its top). The synths' filter keeps no such row: its readout shows only under the pointer, at its
  top right, and a number it would meet gives way to it meanwhile. A graph has one scale: where a response is drawn over
  spectra, the numbers are the response's; the Vocoder's are its lights', -60 to 0 dB, on which its bands at rest stand
  with their foot at -30 dB, half-way down. A spectrum's numbers (the Saturator's band) read true at 1 kHz, the
  analyzer's levels tilted 4.5 dB an octave around it. Every such graph draws one grid: a line at each step of each
  decade, the decades brighter so that the numbered lines read, and one at each numbered level, 0 brighter (on the
  Filter's response and Motion's pictures drawn over the spectra, as the level their response is measured from). A
  graph's numbers, a dynamics curve's and a history's too, stand each on a patch of the graph's ground over what the
  graph fills there (`graph::paintLabels()`): under a fill they took its colour and read at 1.8:1, where a word needs
  4.5:1. A curve and its handles are drawn over them; a history's lines, which run through every level, under them. Why:
  1-2-5 cuts a decade into nearly even steps on a log axis and is the series analyzers number theirs with, its stops
  where mixing talk lives (50 and 100 for kick and bass, 200 to 500 for mud, 1k to 2k for presence, 5k for bite, 10k for
  air); an EQ's moves are small, so its gains read in 6 dB steps, while filter slopes come in 12, 24 and 48 dB an
  octave, so a response reads in 12s; 0 first, as it is where the sound passes unchanged; and two ladders on one graph
  would make every number ambiguous.
- **Histories take every reading, and nothing stale shows.** A device's meters give the most since they were last read,
  so a history takes each refresh's reading with the time it covers and draws it across that time (the Compressor's,
  the Limiter's, the Multiband's Monitor, the Delay's and the Reverb's peaks): a short peak between two refreshes shows,
  and a late refresh draws as wide as it lasted. An editor shown again after it was hidden (another tab, page or device,
  or a closed window) starts its displays afresh: its taps and meters drained, its histories empty, its spectra at rest
  (`DisplayTicker::Display::shownAgain()`).
- **Mix and the switch are not in the editor:** they are the device's line's in the column, so that a window of its
  own shows the editor and the line keeps them. An instrument has neither.
- **What a sidechain listens to is chosen in the editor** (below).
- **Displays cost nothing while hidden.** One timer refreshes every editor that shows, 30 times a second, with the
  level meters (`src/ui/components/DisplayTicker.h`), and a picture repaints only when what it draws moved. What goes
  in and out of a device reaches its editor through a lock-free scope that costs nothing while no editor listens
  (`src/devices/core/DeviceScope.h`).
- **The instruments share their blocks** (`src/ui/devices/SynthParts.h`), each made once, its controls in one order in
  the Synth, the FM synth and the Sampler, the device's own after them: **Filter**, its switch in its title, its picture,
  then Type (a list), Slope (two buttons, faint for a type it doesn't shape: only low-pass, high-pass, band-pass and notch
  have one), Cutoff, Resonance and Key; **Envelope**, its picture, then Attack, Decay, Sustain and Release, then its
  curves named in full (Attack Curve, Decay Curve, Release Curve); **LFO**, its wave, then Shape, Rate and its note
  sharing one cell where it has Sync (Sync choosing which shows), Sync, and Depth where it has one; **Voice**: Mode
  (Poly or Mono), Glide, Glide Mode as buttons, Bend. A part's control that picks what it shows (the Multiband's band
  tabs) is in its title row, and under tabs in the tabs' row after them where they fit whole beside it
  (`DeviceLayout::Part::titleControl`); such tabs keep their names' widths whichever part shows, so that they don't move as
  they are clicked. A column of such blocks may spread (`DeviceLayout::setSpreads()`): side by side where they fit, else
  the first beside the others under tabs, else one over another where they fit so, else all under tabs; a block that stands
  at the end (`Part::standsAtEnd`, the Synth's Level) sits at the others' foot, beside a picture's controls; one over
  another, in front of the block before it, beside its last row of controls under the column of the row above, where that
  row leaves it the room (`Part::freeAtEnd`), the block before taking the column's height, its picture growing, and its
  switch off leaving it whole; else at the right end under it;
  alone in its row, at its top. A block in a column that takes notes (`DeviceLayout::setTakesNotes()`) may say a word after its
  title, faint, such as the Synth's "not used" (`DeviceLayout::setPartNote()`); under tabs, its tab's name faint and the
  word in the tabs' row after them while it shows, where there is room, the tabs at their names' widths from the start.
- **The Devices view makes nothing while it can't be seen** (its tab not chosen, the editor dock hidden): the selected
  track's devices and the editor beside them are made as it shows again (`src/ui/components/SightWatcher.h`), so that Up
  or Down held in the playlist makes no editor at each track it passes.

### Where an editor puts things

Every editor is held to these rules, as FabFilter's and Ableton Live's devices keep theirs; what breaks one is a bug of
the editor's, or a redesign waiting in the backlog.

1. **One place for each parameter.** No parameter has two knobs, nor a handle in a picture and a knob elsewhere. A
   picture's handle and one knob beside the picture is the rule for what the picture draws.
2. **The picture first:** at the left, or at the top where parts stack, with beside it only the knobs for what it draws.
3. **The output last:** its level, then its mix where the editor has one (the device's Mix is its line's, above), at
   the bottom right: the last controls of the last part, Mix last.
4. **A modulated value is shown by a ring in the modulation colour, never by another colour on the knob:** Phazite's
   modulators' ring outermost, past the value's arc, and the Synth's own slots' solid on the inner disc's rim, so that
   where a ring is says whose it is; a compact knob (under 32 px: the matrix's Amount knobs) has room for one ring,
   which both share. Only the knobs of a device that has its own modulation (the Synth) keep the inner lane, every
   knob of it, marked once by its editor whether a slot moves it or not, so that a knob looks the same when a route is
   added and a page's pointers are all one length; every other device's knobs have none, and their pointers reach
   nearer the rim.
5. **A part that can be off has its switch in its title, or under tabs at the end of their row, and nowhere else**
   (`DeviceLayout::Part::titleSwitch`).
   Its tooltip is its parameter's help where that says what the switch does (the FM's Filter Envelope On), else that it
   switches the part.
6. **A choice shows by what it is**, by the questions in [window.md](window.md), "One on/off switch": a scale is
   marked in its description (`ParameterInfo::choicesAreAScale`), and the frame picks its control by its count
   (`ParameterEntry::Shown::byCount`, `ChoiceButtons`, a stepped `Knob` or a list); pictures are the editor's to give, as
   window.md says. A mode that changes the whole page is a choice in the header (`DeviceEditorBase::setModes()`), and
   what the whole device is set by is in the header too.

Each device's page says what its own editor shows and what can be dragged there.

### Words the editors use

Every device uses the same word for the same idea, the word other DAWs and plug-ins use for it, and none borrows
another product's labels. A control's name is read under its part's title, so it says only what the title doesn't:
under Filter, "Cutoff", not "Filter Cutoff"; where two controls of one editor would share a name, each says which it
is (the Drum Sampler's Pad Velocity and Filter Velocity). A name is shown, never saved: projects and presets keep the
parameters' IDs.

| Idea | Word | What it replaced |
| --- | --- | --- |
| Gain into a device | Input | In (Compressor), Pre (Multiband); the Limiter's Gain stays Gain, the word limiters use |
| Gain out of an effect | Output | Out (Compressor), Post (Multiband) |
| An instrument's volume | Level | |
| Gain into saturation | Drive | Distortion (Age), Sat (Multiband) |
| Stereo width | Width | Stereo (Motion, Vocoder, the Multiband's bands); Spread stays where it spreads voices or makes stereo from mono |
| A band's edges | Low Cut, High Cut | From, To (the Saturator's band) |
| How long a detector holds | Hold | Sustain (Multiband) |
| How far ahead a detector hears | Look-Ahead | LMH Delay (Multiband) |
| A rate | Rate, under the motion it is the rate of where the part leaves it unclear | Mod Rate (Delay) and Wow Rate (Age) keep their motion's name |
| A voicing choice | Character | (no device calls one Mode or Style) |

The Multiband's other names say what they do: Band Mix (LMH Mix), Slow Release (Release 2, the release that slows into
the gain), Release Curve (Rel Curve, as the Compressor's) and Hears Mid (Mid Drives: the master's compressor hears the
mid band). The FM's Pitch part is Pitch Envelope, an operator's Phase its Start Phase and its Key its Key Scale; the
Drum Sampler's Layer Mode says which mode it is (its sample mode needs no name: Trigger and Gate say it); the Vocoder's band width is Band Width and its Bright Brightness.
A shortened word is written in full where its cell has room at the dock's size (the Multiband's crossovers are Low/Mid
and Mid/High, after the bands they part); the Limiter's meters are named Input, Reduction and Output in full; the filters' Key (the Synth's, the Sampler's and the FM's) waits for the
cells that fit their names, as do the envelopes' A, D and R Curves.

## Mix

Every effect has a Mix, from 0 % (only the sound coming in) to 100 % (only the effect's), for Phazite's own effects, a
plug-in and a container alike. The engine applies it, not the device: a linear crossfade of the sound coming in and
the effect's, with the sound coming in delayed as much as the effect delays its own and turned as the effect turns its
phase, and a change ramped so that a fast move does not click.

- Most effects start at 100 %. The Delay and the Reverb start at 25 % and Motion at 50 %; a double-click on the
  knob goes back to the device's own default.
- A track made with an effect to send to has the effect at 100 %: the dry sound goes on through the sending track's
  own output.
- The Limiter, the Multiband, the Amp, Stereo and the Tuner have no Mix: a limiter mixed with what came in would let
  peaks past its ceiling, the Multiband has a blend of its own before its master band, a guitar is heard through its amp,
  not beside it (a container blends the two where that is wanted), Stereo changes nothing until a control is turned, and
  the Tuner passes the sound untouched.
- A drag of the knob is one undo step ("Change Mix").

## Sidechain

A device with a sidechain can listen to another track in place of the sound passing through it. Of Phazite's own
devices, three have one:

- the [Compressor](devices/compressor.md) compresses by the track chosen (a keyed compressor) or ducks under it;
- the [Multiband](devices/multiband.md) has its bands' compressors hear it, band by band;
- the [Vocoder](devices/vocoder.md) plays it as its carrier.

A plug-in has one if it has inputs for one. What a device listens to is chosen inside the device: in the editor of
one of Phazite's own, or in a plug-in's window. The picker, what it offers and what turns a sidechain off are in
[mixer.md](mixer.md#sidechain). In short:

- the source is a track or a bus, but never one whose sound comes from the device's own track, which would make a
  loop;
- choosing a source is one undo step, and deleting the source turns the sidechain off in the same step as the delete;
- a muted source still feeds the sidechain, so that a kick that is never heard can duck a bass, and a solo elsewhere
  leaves it feeding too;
- a device in a container has a sidechain as one on its channel has, picked the same way, with the same loops
  refused: it stays on the same channel, so grouping, ungrouping, moving it to another chain and duplicating its chain
  keep what it listens to (a container's preset leaves it out, as a device's does). Its key is lined up with its own
  sound to the sample, however late its chain is against its container's others; the mixer's slot of its container
  shows the stripe in the key's colour and names the key in its tooltip.

## Containers

A container is devices of one channel grouped into one device. It plays them in chains side by side, and it has eight
macros, knobs that modulate the parameters of its devices and chains. A container of one chain is a plain group: its
devices one after another, under one Mix and eight macros.

### Making one

- **Group into Container** (Ctrl+G, or a selected device's right-click) puts the selected effects of one channel into
  a container in the first one's place, in their order, with their settings, their automation and what the track's
  modulators do to them. A device right-clicked without being selected is grouped alone.
- **Ungroup Container** (Ctrl+Shift+G) puts the devices of a container of one chain back on the channel. A container
  of several chains cannot be ungrouped, since chains side by side would sound otherwise in a row.
- **Container** is the first item of every effects' menu: an empty container after the channel's effects ("Add
  Container"), with one chain. An empty container passes the sound as it came.
- Each is one undo step.

### Chains

- A chain's devices play one after another. A container's chains play side by side, each through its own volume, pan
  and switch for mute and solo, each delayed to line up with the latest, and they add up. The container's Mix blends
  that with what came in.
- **+ Chain** adds one, up to 16. A chain's menu offers Rename, Duplicate, Move Left, Move Right and Remove; a
  container's only chain cannot be removed.
- A chain's switch works as a track's: a click mutes it, a right-click solos it alone, Ctrl+right-click along with
  others. These are not undo steps.
- An effect moves among its chain's devices, or into another chain of its container, by its name dragged there or by
  Move to Chain.
- A chain's volume, its pan and its crossover are parameters, as a device's are: macros and the track's modulators
  move them, and automation lanes show them under the track.

### Splits

A container of effects says what part of the sound coming in each chain plays:

| Split | Chains | What each plays |
| --- | --- | --- |
| Layers | Up to 16 | All of it. Two empty chains are twice as loud; a dry chain beside a compressor is parallel compression |
| Frequency Bands | Up to 16 | A band, low to high in the chains' order, each from its chain's crossover |
| Mid and Side | Two | The first what the sides share, the second what they do not |
| Left and Right | Two | The first the left side, the second the right |

But for layers, the parts add up to the sound, so that empty chains pass it as it came. The bands are split by
Linkwitz-Riley crossovers of the fourth order, the lower bands kept in phase with the higher. Two bands start at
250 Hz; three at 120 Hz and 2.5 kHz; four at 120 Hz, 800 Hz and 5 kHz; a chain added gets a band above the last. A
crossover cannot pass its neighbours', and the chains of a container split into bands stay in their bands' order.

### Instrument containers

An instrument container is a track's instrument. Each chain plays an instrument of its own, then its effects, on the
notes in its keys and its velocities.

- It is made from **Container**, the first item of the instruments' menu (the instrument the track had goes into its
  first chain), or by grouping the instrument with effects.
- A chain's **+ Instrument** chooses its instrument.
- A chain's Keys and Velocities are two bars dragged by their ends, each drag one undo step. Every chain plays every
  note at first, which layers them; keys apart make a split; velocities apart, a soft and a hard sound.
- A note ends in the chain it started in, whatever that chain's keys are by then.
- An instrument container has no split, and cannot go into another's chain.

### Macros

- Eight, always there: "Macro 1" to "Macro 8", each at 0 when made, so that a parameter it modulates does not move
  until the macro is turned.
- A macro's grip is dragged onto a knob of one of the container's devices or chains, or the knob's right-click offers
  Modulate. A macro moves only its own container's devices and chains.
- A macro is automated as a device's parameter is: its right-click's Automate shows its lane under the track, Touch,
  Latch and Write record its turns, and as the song plays it follows its curve, and so does everything it modulates
  ([automation-and-modulation.md](automation-and-modulation.md)). A macro is not modulated itself.
- The track's modulators reach the devices in its containers too.

### In the Devices view

A container clicked in the column shows its name over its macros, and beside them its chains side by side. Each chain
is a card, as a mixer strip is: its name, menu's button and switch; what part of the sound it plays; its crossover (a
band's), volume and pan; an instrument container's chain's keys and velocities; then its devices one under another,
each with its name, Mix and switch, and its own + Effect. The split and + Chain are along the top. The chains scroll
when the panel is smaller than they are; the macros stay.

A device clicked in a chain shows in the chains' place, beside the macros, under a line that says where it is: the
container, the chain, then the device, with its Presets and its window's button. The container's name and the
chain's each lead back to the chains.

### Rules

- A container cannot go in a container.
- A container's devices are devices: they switch on and off, move, save presets, are automated in lanes under the
  track and are modulated as any device is.
- A duplicated track's containers are copies, which the copy's own modulators and macros modulate.

## Presets

### Files

A preset is one file, `.phazitepreset`: JSON that names one of Phazite's devices by its type and every parameter by
its ID, a plug-in by what identifies it with its own state, and containers, modulators and macros as Phazite names
them. The model makes the song's parts from it as it loads, with new IDs, so that a change in how the song keeps a
device cannot break a saved preset. Presets carry no format version.

- The user's presets are in the `Phazite/Presets` folder of the user's documents: a folder for each of Phazite's devices
  ("EQ"), one for each plug-in in `Plug-ins` ("Plug-ins/Reverb": a plug-in named as one of Phazite's devices keeps its
  own), `Containers` and `Tracks` (`getPresetFolderName()`, `src/model/presets/PresetModel.h`).
- The presets that come with Phazite are in a `presets` folder next to the app, by device and kind of sound. Nothing
  writes to them.
- The browser shows the two as one, under what each is for: a device's under its row in Instruments or Effects, a
  container's under **Container** or **Instrument Container** there, a track's under **Track Presets**, and the user's
  kept where none of those lists them (at the top of the folder, or a plug-in's not scanned) under **Other Presets**;
  search finds both ([browser.md](browser.md)).

### Saving

- **Save Device Preset...** (a device's or a container's right-click) and **Save Track Preset...** (a track's) open a
  save dialog in the preset's folder, named after what is saved.
- A device's **Presets** button, and a plug-in's window's Plug-in menu, have **Save Preset...** too.
- A track dragged from the playlist into the browser is saved at once in `Tracks`, named after it.

### What a preset holds

| Preset | Holds | Leaves out |
| --- | --- | --- |
| Device | Its settings and its Mix: every parameter of one of Phazite's own, a plug-in's whole state | Its automation, what modulates it from outside, its sidechain's source, whether it is on |
| Container | Its name and Mix, its chains with their devices, settings and ranges, its split and its kind, and its macros with what they modulate in it | The same |
| Track | Its name, colour, volume and pan, its instrument, effects and containers, and its modulators and macros with what they modulate on it | Its clips, automation and sends, and where its sound goes |

The sound files a device plays (a Drum Sampler's pads', a Sampler's sound, a Synth's tables) go with a preset: they
are copied into a folder beside it named after it ("Kit Sounds"), and the preset names each by its path from its own
folder ("Kit Sounds/Boom.wav"), as a sampler's patch keeps its samples beside it. Copied with that folder, a preset
works on any computer, and it holds no path of the computer it was saved on. A sound that can't be copied there (a
full disk, a file where the folder goes) fails the save, which says which sound and leaves nothing behind. Saved again
over itself, once it is written, a preset's folder keeps only the sounds it names now: the others there go to the
recycle bin (only sound files at the folder's top, where Phazite copies them; a file of another kind, or in a folder
within it, stays; and so does one of the name of a sound the device names but the save couldn't take, a
sound the project lost, say, which the save names as a load does). A project
that takes the preset copies them into its own folder; the sounds it can't take (on a network share, not there, or not
beside the preset: named by a full path, or out of its folder by "..") are told by name. The sounds and tables that
come with Phazite go by their names.

### Loading

- **Into the song:** a preset dragged from the browser onto a track or a mixer channel, or Enter or a double-click on
  it for the selected track, goes where a device would. An effect's or a container's goes after the channel's
  effects, or on the master when dropped below the tracks. An instrument's takes the place of the track's, or makes a
  new track. A track's makes a new track after the one it is dropped on, or at the end. Each is one undo step, "Add"
  and the preset's name, with new IDs throughout, so that a container's macros modulate the devices that came with
  them. A plug-in the preset holds that isn't installed here stays in its place with its settings, as a project's does,
  playing nothing until a scan finds it, so that the preset saved again, or opened where the plug-in is, is whole; the
  load names it ("Shimmer isn't installed on this computer") in the message that names the sounds it couldn't take. One
  that is an instrument where none can go (in a container of effects, or after a chain's first device) is left out,
  and the message says so.
- **Into a device:** a device's **Presets** button lists its presets as Swap shows them in the browser: Phazite's
  and the user's as one list, the folders first (Phazite's by kind of sound, a user's folder of the same name with
  them), then the presets by name. The one chosen replaces the device's settings and Mix as one undo step ("Load
  Preset Warm Pad"). Every parameter the preset does not name goes to its default, so that a preset is the same
  starting point whatever the device was set to. A plug-in's window's **Load Preset** does the same for the plug-in. A
  preset of another device, of a container or of a track is refused.

### Swap

**Swap: Try Them in Place**, first in the Presets menu of one of Phazite's own devices, tries presets in the device
itself. The browser lists the device's presets alone, as the device's row lists them, and each one it moves to is put
in place and heard at once: in the beat while the song plays, through the track's devices; while it is stopped, an
instrument plays a short note. Enter or Keep keeps the one tried as one undo step; Escape or Put Back puts the old settings back, leaving nothing to redo. Anything
else that changes the song meanwhile keeps what is tried, as a step of its own, and ends the swap.

A Drum Sampler's pad swaps its sound the same way ([drum-sampler.md](devices/drum-sampler.md),
[browser.md](browser.md)).

### The presets that come with Phazite

Every device has presets: the instruments across kinds of sound, the effects the settings producers reach for. Each
names every parameter of its device. [presets.md](../presets.md) says what they cover, how they are named (by their
sound, never by a trademark), how they are leveled and how they are checked; `tests/FactoryPresetTests.cpp` loads and
plays each one.

## Modulators

A track's modulators and macros, the ring a modulated knob shows, and what Modulate offers are in
[automation-and-modulation.md](automation-and-modulation.md). This page covers only where they sit in the Devices
view and a container's macros.

## Plug-ins

A plug-in is a device as Phazite's own are: it sits in the same slots, has a switch and a Mix, goes into containers,
is automated and modulated, and saves presets. How plug-ins are found, hosted in helper processes and recovered after
a crash, and their windows with the keys that work over them, are in [plugin-hosting.md](plugin-hosting.md).

## Decisions

- No device from others is built into Phazite, however good or freely licensed, so that its own devices keep one
  design language.
- A track's devices show in one place, the Devices view, and a window is something the user asks for: no editor
  floats by default.
- Effects stack in a column and one shows at a time in the rest of the panel, so that adding effects never leaves the
  open one less room.
- The instrument is the first line of that column, not a tab of its own, and the column has no headings that fold
  (the owner, 2026-12-04): a tab each for the instrument and the effects, the channel's name and kind atop the column
  and a heading over each list said what the tracks and the lines show already.
- Modulators' editors pop out over the window rather than open in line, so that they do not squeeze the devices and
  the knobs they move stay in view.
- Every built-in editor fits the default panel, with two rows of tabs at most: the header's modes or views, and one row of a
  column's tabs or of pages.
- Every part of an editor that works in its own way has a title.
- The engine applies Mix, to Phazite's own effects and to plug-ins alike, as a linear crossfade.
- Lines in pictures bend by handles, not by the wheel, which scrolls the view under it.
- Containers have chains and splits, and no wired graph: a graph would be a second way to route sound, beside the
  mixer's.
- Layers add up without being turned down, so that a dry chain beside an effect is parallel processing.
- Eight macros, always there, starting at 0.
- A preset is written in Phazite's own names rather than as a piece of the song, so that the song's format can change
  without breaking presets.
- A preset loaded into a device sets every parameter, so that it sounds the same whatever was there before.
- A preset does not hold automation, a sidechain's source or whether the device is on: those belong to the song it
  was saved from.
- A track holds any number of devices.

## Not built

- **Instruments of many recordings** (pianos, guitars, strings) from SFZ files: Planned, as a part of the
  [Sampler](devices/sampler.md), roadmap step 4.10.
- **Note effects** (an arpeggiator, a chord or scale device before the instrument): not built; no plan yet. A device is
  an instrument or an effect.
- **A/B comparison of a device's settings:** Planned.
- **Moving, copying or duplicating a device to another track:** not built; no plan yet. A preset, or a copy of the
  whole track, does it.
- **Containers in containers, a chain picked by a control, fades between key or velocity ranges, and a container's
  split as a parameter:** not built; no plan yet.
- **A wired graph of devices:** Declined.
- **A preset dropped on a device of its kind, to replace its settings:** Planned.
- **Renaming presets in the browser:** Planned.
- **Swap for a plug-in's presets:** not built; a plug-in's window lists and loads them.
- **A preset's sounds kept beside it:** not built. A user's preset names sound files by their paths, so a preset whose
  files have moved loads without them.
- **An equal-loudness Mix** for reverbs and delays: not built; no plan yet.
- **Recorded spaces that come with Phazite** (responses of real rooms, halls and plates for the Reverb's Impulse space):
  not built; the repository holds no audio, so they would come as a pack of their own, as Phazite Sounds do: the
  owner's to decide.
- **True-stereo convolution** (four responses, each side into each side): not built; no plan yet.

## In the code

- `src/devices/`: each device's DSP, one folder per area; `core/DeviceInfo.h` (how a device and its parameters are
  described), `core/Processor.h` (what a device does with a block), `core/DeviceScope.h` (what its editor sees).
- `src/engine/nodes/DeviceRunner.h`, `DeviceNode.h`: a device as the engine plays and keeps it; `Container.h`: a
  container's chains, split and mix.
- `src/model/base/internal/Devices.h`: the list of Phazite's devices. `src/model/devices/DeviceHandle.h`,
  `ParameterHandle.h`: a device and a parameter as editors reach them; `src/player/devices/PlayedDevice.h`: a device as it
  plays, for what editors draw. `src/model/devices/SwapModel.h`: Swap.
- `src/model/mixer/MixerModel.h`: devices in slots, adding, moving, replacing and removing them, Mix (`MixHandle.h`),
  sidechains. `src/model/mixer/internal/Mixer.h`, `Sidechain.h`: the song's side.
- `src/model/mixer/ContainerModel.h`, `internal/Containers.h`, `src/model/base/ContainerValues.h`: containers, chains,
  splits and macros.
- `src/model/presets/PresetModel.h`: saving and loading presets. `resources/presets/`: the presets that come with
  Phazite.
- `src/ui/mixer/DevicesView.h`: the Devices view; `ContainerEditor.h`: a container's macros and chains;
  `DeviceSlots.h`: a strip's slots and a device's menu; `ModulatorSlots.h`: the chips.
- `src/ui/devices/`: `DeviceEditors.h` (which editor a device gets), `DeviceEditorBase.h`, `DeviceLayout.h`,
  `ParameterControls.h`, `DeviceGraph.h`, `GraphDot.h`, `DeviceTint.h` (the shared frame), `DeviceMenus.h` (the menus
  that add devices), `SidechainMenus.h` (the sidechain's picker), `DeviceWindowContent.h` (an editor in a window), and
  an editor for each device.
- `src/app/PluginWindow.h`: devices' windows, a plug-in's and one of Phazite's own.
- `src/ui/browser/Browser.h`: the Presets menu, the save dialogs and Swap's strip.
- Tests: `tests/DeviceInfoTests.cpp`, `tests/EffectDeviceTests.cpp`, `tests/DeviceEditorTests.cpp`,
  `tests/DevicesViewTests.cpp`, `tests/ContainerTests.cpp`, `tests/ContainerChainTests.cpp`,
  `tests/ContainerUiTests.cpp`, `tests/SidechainTests.cpp`, `tests/PresetTests.cpp`, `tests/FactoryPresetTests.cpp`,
  `tests/SwapTests.cpp`, and the golden list of every device's parameters, `tests/golden/format/devices.json`.

## Where each device stands

The verdict of roadmap step S6.1, against the plug-ins producers own ([decisions.md](decisions.md), "Sound and
devices"): by what stage 6 measured, each to be confirmed by ear with its page's listening set. Each page's "Verdict"
gives the figures and the backlog rows.

| Device | Standing | Its largest gap |
| --- | --- | --- |
| [Synth](devices/synth.md) | Near it | No table to draw or edit and no warp in the spectrum; no aftertouch or MPE |
| [FM](devices/fm.md) | Short of it | Four operators in eight fixed algorithms, where an FM synth has six and a matrix; modulation in steps |
| [Sampler](devices/sampler.md) | Short of it | One sound in one zone: no layers across keys and velocities, no slices that follow the tempo |
| [Drum Sampler](devices/drum-sampler.md) | Near it | Layers split evenly by velocity, without ranges or crossfades |
| [EQ](devices/eq.md) | Near it | No band solo; a dynamic band has no sidechain or times of its own |
| [Filter](devices/filter.md) | Near it | No LFO or envelope follower of its own, and no stereo offset |
| [Compressor](devices/compressor.md) | Near it | Channels always linked: no unlinked or mid/side detection, no automatic release |
| [Multiband](devices/multiband.md) | Near it | Three fixed bands, minimum-phase crossovers |
| [Limiter](devices/limiter.md) | Short of it | One release and one style, a fixed 2 ms look-ahead, the gain not oversampled |
| [Saturator](devices/saturator.md) | Near it | One band, six fixed curves; its default 2x aliases 15 dB under a high tone driven into Fold |
| [Age](devices/age.md) | Near it | No wear control, no record rumble or hum; the tape a sound, not a model |
| [Delay](devices/delay.md) | Near it | No reverse or diffusion; Tape's loop not anti-aliased |
| [Reverb](devices/reverb.md) | Near it | No early reflections in its algorithms; its convolution has no true stereo and no recorded space of its own |
| [Motion](devices/motion.md) | Near it | No through-zero flanging or bucket-brigade character |
| [Time](devices/time.md) | Near it | No reverse, no tempo-free scratching; Stutter's repeats take one length a stretch |
| [Vocoder](devices/vocoder.md) | Short of it | Its own carrier takes no notes, so it plays no chords |
| [Stereo](devices/stereo.md) | At the bar | Width by band is an imager's, not a utility's |
| [Tuner](devices/tuner.md) | At the bar | One voice: no strobe, no reading of a chord's notes |
