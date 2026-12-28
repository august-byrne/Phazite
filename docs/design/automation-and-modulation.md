# Automation and modulation

*Design section 10.*

Automation makes a parameter change along the song: a line drawn in a lane under the parameter's track. Modulation
moves a parameter around its value while the song plays, by a modulator (an LFO, an envelope follower and so on) or a
macro knob. Any knob or fader of Phazite's, and any parameter a plug-in lets be automated, can have both.

## Status

| Feature | State | Note |
| --- | --- | --- |
| Automate from a control's right-click menu | Built | |
| Automation lanes under each track, and under a Master row | Built | |
| Lanes never hide: they collapse to a thin row | Built | |
| Lane tools: add, move and delete points, bend lines, draw steps, paint shapes, select | Built | |
| Keys for the selected points | Built | |
| A point's value typed | Built | |
| Automate Last Touched Parameter | Built | |
| Plug-in parameters automated | Built | From the plug-in's slot, a lane's menu or Automate Last Touched |
| Write modes for each track: Read, Touch, Latch, Write | Built | |
| Automation moves with the clips above it | Built | |
| A straight line as an even move of the control | Built | Points are positions along the control's travel |
| Automation clips, placed freely as FL Studio's | Declined | Lanes are the one way to automate |
| Linked automation (aliases that share a curve) | Declined | Went with automation clips |
| Six modulators for each track, folder and the master | Built | |
| Macros on tracks | Built | Containers' macros: [devices.md](devices.md) |
| A macro's value automated, a track's or a container's | Built | Roadmap S7.4 |
| Assigning a modulator by menu or by dragging it onto a knob | Built | |
| The modulation ring on a knob, dragged to set the amount | Built | |
| A modulator's On switch | Built | |
| Automating or modulating a modulator's own parameters | Planned | No roadmap step |
| Modulation for each note (per voice) | Planned | No roadmap step |
| MIDI learn: a controller's knob or fader linked to a parameter, saved in the project | Built | Roadmap S5.4 |

## Automating a control

Right-click any of Phazite's knobs or faders (the mixer's, the inspector's, a device's in the Devices view). The menu
is headed by the parameter's name:

| Item | What it does |
| --- | --- |
| Type a Value... | Opens a field over the control to type its value |
| Automate | Shows the parameter's lane under its track, expanded |
| Delete Automation | Deletes the parameter's automation with its lane, as one undo step |
| Modulate | A submenu: the track's modulators, then a new one of each kind (see [Modulation](#modulation)) |

A plug-in's own window belongs to the plug-in, so its parameters are automated in one of three ways:

- right-click the plug-in's slot in the mixer, **Automate**, then the parameter;
- choose the parameter in a lane's parameter button (below);
- move the knob in the plug-in's window, then run **Automate Last Touched Parameter** (Ctrl+Shift+A), which works
  while a plug-in's window has the keys. The command shows the lane of the parameter last changed by hand, in a
  Phazite control or a plug-in's window, and is named after it ("Automate Cutoff").

## Lanes

A lane shows under its track in the playlist ([playlist.md](playlist.md)). The master's lanes show under a Master row
below the tracks while it has lanes.

- **Header:** the track's colour down its left, the parameter's name ("Volume", or "Synth: Cutoff" for a device's),
  and the track's write mode. In a lane without automation the name is a button, as wide as its text, that shows
  another of the track's parameters in the lane instead: the track's volume, pan and sends, then each device's
  parameters in a submenu (a drum sampler's by pad).
- **Curve:** drawn as the engine plays it, in the track's colour, the control's travel from the lane's bottom to its
  top, evenly: a cutoff's lane has its knob's middle (632 Hz) halfway up, as its knob has it halfway round.
- **Height:** 48 pixels at first, from 32 to 320, changed by dragging the header's bottom edge; a double-click on
  that edge resets it.
- **View state:** which lanes show, their heights and whether they are collapsed are saved with the track, but
  showing, collapsing or resizing a lane is not an undo step and not an unsaved change.

**Automation never hides.** Every parameter with automation has a lane, even automation recorded while no lane
showed, so nothing plays from a place that isn't seen. To make room, a lane collapses to a thin row that still draws
its line:

| Gesture | What it does |
| --- | --- |
| Double-click a lane's header | Collapses or expands the lane |
| Drag the header's bottom edge up past halfway to a thin row | Collapses the lane |
| Collapse the track | Its lanes become thin rows too |
| Double-click a thin lane | Expands it |
| A (Show Automation) | Expands the selected tracks' lanes, or collapses them all while one shows expanded; a track without lanes gets one for its volume |

A lane goes only with its automation. Its right-click menu has **Collapse Lane** (or **Expand Lane**), **Delete
Automation** (**Remove Lane**, for a lane without automation), **Shape for Paint**, **Mode**, Delete and Duplicate.
Delete Automation is one undo step, and an undo brings the lane back with the automation. Shrink Other Tracks is the one
view that leaves lanes out: those of the tracks it makes small.

## Editing a lane

The time line's tools ([playlist.md](playlist.md)) work in a lane as follows.

| Tool | Gesture | What it does |
| --- | --- | --- |
| Smart | Click empty space | Adds a point, on the grid |
| Smart | Press on the line | Puts a point on the line, at the line's value there, so nothing sounds different until it is dragged |
| Smart, Draw | Drag a point | Moves it, with the other selected points |
| Smart | Drag the hollow handle in the middle of the line under the pointer | Bends the line, up or down, no further than where it still runs from point to point |
| Smart, Draw | Double-click a point | Deletes it |
| Smart, Draw | Double-click a bent line's handle | Straightens the line |
| Smart | Drag on empty space | Selects the points in a rectangle |
| Draw | Drag | Draws a step for each grid cell it passes; with Alt, a free line |
| Paint | Drag | Draws a shape between where the drag starts and ends, a cycle a grid step long, as high and low as it drags |
| Delete | Drag | Deletes the points it passes |
| Select | Drag | Selects points |

Paint's shape is Sine, Triangle, Square, Saw Up, Saw Down or Line, chosen in the lane menu's **Shape for Paint** for
every lane.

Keys only refine a gesture, with the meanings they have everywhere in Phazite:

| Key | While dragging or clicking |
| --- | --- |
| Alt | Places off the grid |
| Shift | Moves a value in fine steps, a fifth as far |
| Ctrl | Adds a point to the selection, or takes it out |

Selected points show larger, in the text colour with an accent ring. Each edit is one undo step, a drag one step from
its start to its end.

**Right-click.** A right-click on a point selects it and shows the lane's menu with **Type a Value...** first; on
empty space it shows the lane's menu. With FL Studio's keymap a right-click on a point deletes it, and the points the
drag passes, as it deletes clips; Shift+right-click shows the menu there.

**Keys for the selected points** (Phazite's keymap; the commands take the arrow keys only while points are selected,
as the notes' commands do):

| Key | Command | What it does |
| --- | --- | --- |
| Up, Down | Raise, Lower Automation Points | Moves them by a hundredth of the control's travel |
| Shift+Up, Shift+Down | Raise, Lower Automation Points More | Moves them by a tenth of the travel |
| Left, Right | Nudge | Moves them a grid step |
| Delete | Delete | Deletes them |
| Ctrl+D | Duplicate | Copies them right after themselves |

Automate Last Touched Parameter is Ctrl+Shift+A, not Shift+A, because Shift and a letter run the letter's own
shortcut while the computer keyboard plays notes ([commands-keys-help.md](commands-keys-help.md)).

**A point's value typed.** Type a Value... (`automation.typeValue`; no key of its own, so the command search and a
key the user gives it reach it) opens a field over the point with its value in the parameter's units, all of it
selected ("-6.0 dB", "L20", "2.50 kHz"). Enter sets every selected point in the lane to what the field says, as one
undo step ("Set Automation Value"); Esc leaves them. The field reads text as a knob's field does. The inspector
shows the selected points' value and bend as fields too; dragging or scrolling its value field moves the points along
the control's travel, a hundredth of it a step, as the lane does.

## Points, lines and time

- A point has a place in beats, a position along its parameter's control's travel, and the bend of the line to the
  next point. Before the first point and after the last, the position stays at theirs. Two points at one beat are a
  jump.
- **A straight line is an even turn of the knob,** as in Ableton Live, Bitwig, Logic and FL Studio. A point's
  position runs from 0 (the control all the way down or left) to 1, as the knob or fader moves along its scale. The
  line between two points (with its bend) is worked out in positions and turned into the parameter's own units where
  it plays, at each control point.
- **A frequency's knob is logarithmic,** as Live's filters' and FabFilter's are: every parameter in hertz whose range
  starts above 0 (cutoffs, EQ bands, crossovers, rates in hertz) goes through as many octaves in each part of its
  travel, value = minimum × (maximum / minimum)^position. A cutoff from 20 Hz to 20 kHz is at 112 Hz a quarter of the
  way, 632 Hz halfway and 3.56 kHz three quarters of the way; a straight line from 100 Hz to 10 kHz passes 1 kHz
  halfway. Times, ratios and other skewed parameters keep a knob skewed around a midpoint
  (`devices::ParameterInfo::midpoint`).
- Values are shown and typed in the parameter's own units ("2.50 kHz", "-6.0 dB"), as its control shows them; what
  moves points by an amount (dragging, the keys, the inspector's field) moves them along the travel, so a skewed
  parameter's points keep their shape.
- A fader's volume was a position already (a fader's travel), and a plug-in's parameters are from 0 to 1, as
  plug-ins take them: their automation plays as before. A send's level is on a fader's travel too, as its knob shows
  it. A pan's position is its knob's: 0 left, 0.5 centre, 1 right. A choice or a switch steps as before: its travel
  goes evenly through its choices. The tempo lane is not a control's travel: its line stays straight in BPM
  ([playlist.md](playlist.md)).
- Modulation adds along the same travel: a frequency's modulation is so many octaves either way, wherever the knob is.
- The song keeps automation in beats, as it keeps clips, so it stays on its beats when the tempo or the time
  signature changes.
- What automation plays changes nothing in the song: playing a lane is not an edit.

## Write modes

Each track has a write mode, shown in its lanes' headers and the inspector, Read by default. Changing it is not an
undo step, as mute and solo aren't. A mode that writes shows in red. The commands Read, Touch, Latch and Write
Automation set the selected tracks' mode.

| Mode | While the song plays |
| --- | --- |
| Read | The lanes play. A control moved by hand goes back to its lane at the lane's next change |
| Touch | A control writes while it is held; the lane takes over again when it is let go |
| Latch | A control writes from its first move until playback stops |
| Write | Every automated parameter of the track is overwritten from the moment playback starts until its control is let go; then the track is in Latch |

A pass writes the value where it started, each move after, and where it ended, in place of the points in between,
thinned to the moves that change the line. Each move is written where it was heard as it was made: earlier than the
engine's playhead by the output's latency and the song's delay compensation, so that it plays back where the music
was. Around a loop, a pass ends at the loop's end and another starts at its start; at a jump of the playhead, a pass
ends where the song was heard and another starts where the playhead lands. What a control's pass writes joins its
drag's undo step; what is still being written when playback stops, or at a jump, is one step, "Record Automation". A
parameter moved in a plug-in's own window writes the same way.

Escape during a control's drag takes back only what the drag did: Touch as if the control was never grabbed, Latch
and Write going on from the value before the grab. What a pass wrote as the loop went round, or at a jump, during
the drag waits for the drag's end: kept, up to the grab, in a step of its own; so does what is written as playback
stops during a drag (Stop works while the mouse is down), and what another parameter wrote meanwhile (a plug-in's own
window let go of). A control grabbed before playback starts writes from where it starts, as one grabbed then would.
The loop going round is known from the engine's count of its times round, counted where it goes round, not guessed
from the playhead going back (nor from a count-in's end or a tempo that slows).

## Automation goes with the music

Moving or copying clips along their track (dragging, Ctrl+drag, nudging, Quantize, Duplicate) takes the automation of
the track's parameters under them along, in the same undo step, in place of what is where it lands. So do:

- deleting clips with Delete and Close Gap, which takes their time out of the track;
- deleting or duplicating a time range selected across tracks (and their folders);
- Cut, Copy and Paste of clips or a range, when they go back onto their own tracks.

Rules:

- Each stretch keeps its shape at its edges wherever it goes; where a moved stretch was, the line runs straight
  across.
- Clips quantized together each take theirs as far as they go themselves. Where two land on one another, the later
  one's plays.
- A clip moved to another track leaves its automation: that track's devices are others.
- A clip deleted without closing its gap leaves its automation.
- A drag moves the automation once, when the drag ends.
- Automation on a folder or the master doesn't follow the clips of the tracks inside; a time range selected across
  the folder carries it.

## Modulation

### Modulators and macros

Each track, each folder and the master has modulators of its own, and tracks have macros. They modulate
the parameters of that track's own devices and its volume, pan and sends, never another track's, a modulator's own
parameters or a macro.

| Modulator | What it follows |
| --- | --- |
| LFO | A wave, repeating |
| Envelope Follower | How loud the track is |
| Step Sequencer | A sequence of steps |
| Random | Random values |
| Breakpoint Envelope | An envelope drawn as points, repeating |
| Note Follower | The pitch or velocity of the notes the track plays |
| Macro | A knob that moves several parameters at once |

They show as chips in the Devices view's column ([devices.md](devices.md)): a grip, the name, and a meter of the
output (a macro's chip has its knob instead). A button adds one.

### Assigning one

- **By menu:** right-click a knob, **Modulate**, then one of the track's modulators (ticked while it modulates the
  knob; choosing it again stops that), or **New LFO** to **New Macro**, which adds one already modulating the knob,
  as one undo step.
- **By dragging:** drag a modulator by its grip onto a knob of one of its track's devices. The grip is in the
  modulation colour and lights under the pointer. Once dragged, a chip with the modulator's name follows the pointer,
  the chip it comes from is outlined, and every knob it can modulate shows a faint ring, in every window; the knob
  under the pointer shows a full ring over a wash. Held at an edge of the device shown, it scrolls to the knobs out of
  view.

A modulation starts at a quarter of the parameter's range. It moves the parameter around where its knob is set: both
ways for a bipolar modulator (LFOs, random sources and breakpoint envelopes as their Polarity says, a step sequencer
always; new LFOs and random sources start bipolar), and the other way for a negative amount. An amount runs from -1
to 1, at most the whole of the range.

### The ring

A modulated knob shows a ring in the modulation colour: the range its modulations can move it over, and a dot where
it is now. The knob itself shows its own value, or its automation's. Dragging the ring (the knob's outer edge) up or
down changes its first modulation's amount, with Shift in fine steps, as one undo step ("Change Modulation"); the
rest of the knob turns it as before.

### Editors

A click on a modulator's chip pops its editor out over the window, beside it, as it opens when the modulator is
added; a click elsewhere, Escape or a click on the chip closes it. It is built on the device editors' frame (their
layout and grid of controls, `src/ui/devices/DeviceLayout.h`, `ParameterControls.h`), not on a device's editor: a
modulator has no header, modes or views, and its call-out keeps one size. It holds:

- the modulator's name and its On switch (a macro's name under its one knob instead, as a device's knob has its name);
- its pictures, first, taking the width: its output over the last two seconds; a step sequencer's steps, drawn with the
  mouse, one undo step per drag; a breakpoint envelope's points (below);
- its parameters as a device's are, in its kind's order (how it moves, then how fast, then how far), each by what it is:
  a choice whose buttons fit three cells as buttons (Polarity, a note follower's Follows and Mode), a wider one as a
  list (Sync, Rate Type, and an LFO's Wave, whose list draws each of its eleven waves before its name), an amount as a
  knob, a switch as a button; each with its name whole and its value under it. A follower's filter's frequency is named
  Frequency beside its switch, which names the filter, and shows faint while that filter is off; a note follower's Root
  and Range show faint while it follows absolutely, and a random source's Smooth while its Shape is 0, where it holds
  each value unsmoothed. The Rate is a frequency while Rate Type is Hertz, and otherwise how many cycles go in Rate
  Type's length, in every Sync setting: it reads in hertz then and as a count ("×1.00") otherwise. So it always plays,
  and stays beside Rate Type rather than swapping with a note value as a device's does.

A breakpoint envelope's points are its picture's alone, with no knobs for them: a point drags (the start up and down,
the others along too, between their neighbours), the hollow handle in a line's middle drags up or down to bend it, a
double-click on a line straightens it, Shift drags finely, and a right-click on a point or a handle types each of its
values (Type a Value...). Under the pointer or dragged, the picture's corner names what it moves with its values. From
the keyboard (Tab reaches the picture), Left and Right choose a point, ringed; with Shift the arrows move it by 5 % of
the picture (with Ctrl by 1 %), and with Alt Up and Down bend the line that ends at it; a screen reader reads the chosen
point's values. Each drag, and each run of presses on one point, is one undo step.

A macro's chip is its knob, which is automated as a device's knob is: its right-click's **Automate** shows its lane
under the track (a container's macro under the container's track), named "Container: Macro 1" ("Modulators: Macro 1"
for a track's own), Touch, Latch and Write record its turns, and the lane's parameter button and Automate Last Touched
Parameter offer it. As the song plays, everything it modulates follows its curve as each follows a curve of its own:
read as late as the sound comes into it (a device behind 1,000 samples of latency reads it 1,000 samples back, as it
reads its own automation; a fader, a send or a chain as late as their sound), so that a curve drawn on a macro that
turns a parameter fully moves it exactly as the same curve drawn on the parameter. The knob shows one value, the
curve's at the song's place, as a parameter's knob does. Turned by hand while its track writes, the hand takes over,
and what it moves follows the hand at once. Its
curve goes with the macro: removed with it, copied with its container or track. A macro is not modulated itself, so
its menu's Modulate is greyed. A modulator's right-click menu has **Open Editor**, **Modulates** (with **Stop
Modulating** for each parameter), **On**, and **Remove**, which removes it with what it modulates.

### On and off

Each modulator has an On switch, in its editor and its right-click menu, to hear a sound with and without it without
taking it apart. Off, it moves nothing and keeps what it modulates and by how much; its meter goes faint, and so do
the rings of knobs that only switched-off modulators modulate (showing where they would move them, with no dot).
Switching is one undo step ("Turn Modulator Off"), saved with the project. Presets load modulators on. A macro has
no switch: it is a knob, turned down to do nothing.

## MIDI learn

A knob or fader of a MIDI controller can turn any control that turns a parameter the song saves: a device's parameter
(Phazite's or a plug-in's), a track's volume and pan, a send's level, a container's chain's, a modulator's and a macro.

- **Learning.** A control's right-click menu has MIDI Learn (after Delete Automation). While it learns, a notice says
  "Move a knob or fader on your MIDI controller to link it to Cutoff.", with Cancel; the next controller moved on any
  MIDI input (a control change, 0 to 119, on any channel) is linked, as one undo step, "Link MIDI Controller", and the
  notice says what was linked ("CC 21 on channel 1 now turns Cutoff."). The move that links the controller doesn't turn
  the parameter; its next one does. Notes, the bend and pressure play on meanwhile. Learning ends then, when cancelled
  (the menu's Cancel MIDI Learn, the notice's Cancel or its close; Escape doesn't cancel it), when its parameter goes, or
  when another project opens. The notice stays while it learns, however many others come. MIDI Learn Last Touched
  Parameter (a command, with no key by default) learns the parameter changed last, in a plug-in's own window too, and
  cancels while one learns.
- **One controller, one parameter.** A controller is linked by its channel and number to one parameter, and a parameter
  has one link: learning a controller that is linked moves its link ("..., instead of Volume."), and learning for a
  parameter that has one replaces it, in the one step. A knob for several parameters is a macro's job.
- **The link is the project's,** saved in the song, as Ableton Live, FL Studio, Bitwig and Reaper keep theirs; making
  and removing one are undo steps and unsaved changes. The menu's Remove MIDI Link (CC 21, Channel 1) and the Project
  view's MIDI Links pane remove one. What leaves the song takes its links along in its step; a copied device or track
  gets none, and a preset holds none. A merge takes a link whole: a controller both lines linked to different parameters
  keeps this line's link, and of two links of one parameter, one from each line, this line's stays.
- **The value is the control's position:** 0 to 127 along the control's travel, as an automation point's position is,
  a switch on from 64 and a choice's steps sharing the travel evenly. The parameter jumps to the knob's position at its
  first move, as Live does by default (no pick-up).
- **Turning the knob is turning the control by hand:** the parameter touched last, heard by a plug-in, and, while the
  song plays and its track writes automation, written as a control's drag is. A burst of a knob's moves is one undo step
  named as the control's change is ("Change Cutoff", "Change Master Volume") from its first value until the knob has
  rested for half a second, or until another step, a gesture, an undo or a redo begins, which keeps it first; two knobs
  turned at once are one step. A burst that set every value as it was (a switch that is on, turned within its top half)
  is no step. A knob turned during a control's drag is part of the drag's step, so the drag's Escape takes it back too, a
  link learned meanwhile included: one step for what happens inside a gesture.
- **Where it turns:** under a card or a dialog (the settings, a file chooser) a knob turns its parameter, as a hardware
  control does. While the window is held for work (a branch being switched to, a file being read), when no command that
  changes the project runs, a knob changes nothing and learning waits for a controller moved after the hold.
- **A linked controller is the link's alone:** from any input, it turns its parameter and goes nowhere else (not to the
  instrument, not into a take or Capture); every other message plays as before. The inputs' threads hand what MIDI learn
  takes to the message thread through a lock-free queue (`MidiTap`), which wakes it, so that a knob is heard within a
  turn of the message loop; nothing of it runs on the audio thread.

## How automation and modulation combine

- The lane sets the base value, and modulators move the parameter around it.
- Each control shows both: its automated value, and the modulation range as the ring.
- What modulation plays is not an unsaved change.

## How the engine plays them

- Automation and modulation move what they move on the song's control points, one every 32 samples from the song's
  start, not once an audio block. So fast modulation keeps its edges on time and a song plays the same at any buffer
  size.
- An automated parameter is at its curve's position on each control point, turned into its own units by its
  control's range (`engine::Curve::getValueAt()`): a binary search and a power, no allocation.
- A parameter moves from the value its automation leaves; modulation is added in the parameter's range as its control
  spans it, one sum for the whole device: along the same travel as its automation.
- Plug-ins' parameters are moved on the same points, each change handed to the plug-in at its sample, and so are the
  faders' volume and pan and the sends' levels: an LFO moves a plug-in, a device, a fader and a send in step.
- A fader's and a send's automation follow the song as late as the sound they turn comes to them (the song's delay
  compensation), so that a fade stays on the sound it fades.
- Steady playback of automation and modulation allocates nothing on the audio thread; a guarded scenario of the
  [real-time audit](../realtime-audit.md) checks it.

## Decisions

- **Lanes, not automation clips.** Automation stays with its parameter, in lanes under the parameter's track. Free
  clips fit a playlist whose rows aren't tied to an instrument; Phazite's rows are tracks, and a clip moved anywhere
  that still set another track's parameter hid the track's own clips and broke the rule that everything in a row
  belongs to its track.
- **Automation never hides.** A lane with automation can only collapse, so nothing plays from an unseen place.
- **Automation moves with clips by default,** which gives what automation clips do well (going along when parts are
  rearranged) without them.
- **Write modes are each track's,** Read by default, rather than one global arm button.
- **Modulators belong to a track** and modulate only that track's devices and mixer controls.
- **A straight line is an even move of the knob.** Automation is stored and played along the control's travel, as
  Ableton Live, Bitwig, Logic and FL Studio play it, so that a straight line on a cutoff is an even sweep (built
  2026-11-17, roadmap S4.7), along a logarithmic knob for every frequency. Plug-ins' parameters were positions
  already; choices and switches step as before; the tempo lane stays in BPM.
- **Ctrl+Shift+A, not Shift+A,** for Automate Last Touched Parameter, so that Shift and a letter stay free for the
  letter's shortcut while the computer keyboard plays notes.

## Not built

- MIDI learn's pick-up (a knob that takes over only once it passes the value), a range for a link, relative encoders,
  14-bit controllers and NRPN, notes and pads as switches, the bend or pressure as sources, links kept for every
  project (in the app's settings), control-surface scripts, MIDI clock and feedback to the controller: not built.
- Automating or modulating a modulator's own parameters: Planned.
- Modulation for each note, an instrument moving a parameter for each voice (the note follower's each note's pitch
  and velocity, envelopes started by each note): Planned.
- Copying automation points with Cut, Copy and Paste (Duplicate copies them): Planned.
- Automation clips and linked automation: Declined.

## In the code

- `src/model/automation/AutomationModel.h`, `AutomationValues.h`: lanes, points, shapes, write modes and the
  automation commands, by IDs, and a point's position turned into the parameter's units and back
  (`toControlPosition()`, `fromControlPosition()`); `internal/Automation.h`: the song's curves, the lanes a track
  keeps, and automation that goes with clips.
- `src/player/playback/internal/AutomationWriter.h`: what Touch, Latch and Write record while the engine plays;
  `src/model/base/internal/AutomationPasses.h`: what a control's change tells it and asks of it, through the song.
- `src/engine/automation/Curve.h`: a curve as the engine plays it, in positions turned into the parameter's units by its
  control's range (`getControlTravel()`, `src/model/devices/internal/Parameters.h`), and the control points' spacing.
- `src/ui/playlist/PlaylistAutomation.cpp`: the lanes, their headers, tools and menus.
- `src/ui/components/Controls.h`: `ui::ParameterAttachment`, whose menu has Automate and Modulate, and the knob's
  ring; `ModulatorDrag.h`: what a dragged modulator carries.
- `src/model/modulation/ModulationModel.h`, `ModulationValues.h`: modulators, macros and what they modulate, by IDs;
  `internal/Modulation.h`: the song's side; `src/player/modulation/PlayedModulators.h`: what they put out as they play.
- `src/engine/modulation/ModulatorNode.h`, `src/devices/modulation/Modulators.h`, `Modulation.h`: modulators as the
  engine plays them, and how modulation moves a parameter.
- `src/ui/mixer/ModulatorSlots.h`, `src/ui/devices/ModulatorEditor.h`: the chips and the editors.
- `src/model/midi/MidiLinkModel.h`: MIDI learn and the links, by handles; `internal/MidiLinks.h`: the song's links and
  what learns and turns them (`MidiLinker`, which the project context holds); `src/player/engine/internal/MidiTap.h`:
  what the MIDI inputs send that MIDI learn takes, before it is played live.
- Tests: `tests/AutomationModelTests.cpp`, `AutomationLaneTests.cpp`, `AutomationFollowsClipsTests.cpp`,
  `ModulationModelTests.cpp`, `ModulationUiTests.cpp`, `GoldenModulationTests.cpp`, `MidiLinkTests.cpp`.
