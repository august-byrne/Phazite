---
title: Automation and modulation
description: Moving controls with automation lanes, modulators, macros and MIDI controllers.
sidebar:
  order: 7
---

**Automation** changes a control along the song. You draw it in a lane under the track. **Modulation** keeps a control moving around its value while the song plays. A control can have both.

## Automating a control

Right-click a knob, fader, switch or choice for its menu.

| Item | Does |
|---|---|
| **Type a Value...** | Sets an exact value |
| **Automate** | Shows the control's lane under its track |
| **Delete Automation** | Deletes the lane with its automation |
| **MIDI Learn** | Links a knob on your controller ([MIDI learn](#midi-learn)) |
| **Modulate** | Links a modulator or a macro ([Modulators and macros](#modulators-and-macros)) |

There are three ways to reach the controls in a plug-in's own window:

- Right-click the plug-in's slot in the mixer. Point at **Automate** and choose the control.
- Move the control in the plug-in's window and press **Ctrl+Shift+A** (**Automate Last Touched Parameter**).
- Click the control's name on an empty lane and choose another one.

## Lanes

Lanes show under their track in the playlist. The master's are in a Master row below the tracks. Every automated control keeps a lane in view. Collapse it to a thin row to make room.

| To | Do |
|---|---|
| Show or collapse the selected tracks' lanes | Press **A**. A track without lanes gets one for its volume |
| Collapse or expand one lane | Double-click its header |
| Change a lane's height | Drag the bottom edge of its header. Double-click the edge to reset it |
| Collapse a track with its lanes | Collapse the track |

Right-click a lane and choose **Delete Automation** to remove it (**Remove Lane** if it's empty).

## Drawing and shaping

| Tool | Gesture | Does |
|---|---|---|
| Smart | Click empty space | Adds a point |
| Smart | Drag the line | Pulls a new point from it |
| Smart | Drag the hollow handle in the middle of a line | Bends the line |
| Smart | Drag across empty space | Selects points |
| Smart, Draw | Drag a point | Moves all the selected points |
| Smart, Draw | Double-click a point | Deletes it |
| Smart, Draw | Double-click a line's handle | Straightens the line |
| Draw | Drag | Draws steps on the grid. **Alt** draws a free line |
| Paint | Drag | Repeats a shape at every step of the grid |
| Delete | Drag | Deletes points |
| Select | Drag | Selects points |

Right-click the lane to choose a **Shape for Paint**: a sine, a triangle, a square, a saw or a line. The line runs once across the whole drag.

While you drag, **Alt** ignores the grid and **Shift** makes fine steps. **Ctrl**+click adds a point to the selection or takes it out.

A straight line turns the knob evenly. On a filter's cutoff that sweeps evenly through the octaves.

### Selected points

| Key | Does |
|---|---|
| **Up**, **Down** | Raises or lowers them a little |
| **Shift+Up**, **Shift+Down** | Raises or lowers them more |
| **Left**, **Right** | Nudges them a step of the grid |
| **Ctrl+D** | Copies them right after themselves |
| **Delete** | Deletes them |

Right-click a point and choose **Type a Value...** to give all the selected points an exact value. The inspector has fields for their value and bend.

### Moving clips

Automation goes along when you move or copy clips on their track. A clip moved to another track leaves its automation behind.

## Write modes

You can also write automation by moving controls while the song plays. Each track has a mode in its lanes' headers and in the inspector. **Automation Mode** in the track's right-click menu sets it for all the selected tracks.

| Mode | While the song plays |
|---|---|
| **Read** | The lanes play. A control you move goes back at the lane's next change |
| **Touch** | A control writes while you hold it |
| **Latch** | A control writes from your first move until playback stops |
| **Write** | Every automated control is overwritten until you let go of it. The track then goes to Latch |

Controls in a plug-in's own window write too. **Escape** takes back the drag you're in.

## Modulators and macros

Every track, every folder and the master can have modulators. They move the controls of that track's devices and its volume, pan and sends.

| Kind | Follows |
|---|---|
| **LFO** | A repeating wave |
| **Envelope Follower** | The track's loudness |
| **Step Sequencer** | A row of steps |
| **Random** | Random values |
| **Breakpoint Envelope** | A repeating envelope you draw |
| **Note Follower** | The pitch or velocity of the track's notes |
| **Macro** (tracks only) | A knob you turn yourself |

They are chips under the track's devices in the Devices view ([The Devices view](mixer.md#the-devices-view)). **+ Modulator** adds one.

### Linking a knob

Drag a modulator by its grip onto a knob. The knobs it can move show a faint ring. You can also right-click the knob and point at **Modulate**. The menu has the track's modulators and a new one of each kind.

A linked knob keeps a ring. The ring shows how far the knob is moved. The dot on it shows where the knob is now. Drag the ring up or down to change how far it goes. **Shift** makes fine steps.

### Editing a modulator

Click a chip to open its editor. Drag across a step sequencer's steps to draw them. Drag a breakpoint envelope's points to move them and the handle in a line's middle to bend the line. Right-click a point to type its values.

You can edit those points from the keyboard as well. **Left** and **Right** choose a point. **Shift** with the arrow keys moves it. **Alt+Up** and **Alt+Down** bend the line before it.

Right-click a chip to unlink a control (**Stop Modulating**), to remove the modulator or to switch it **On** and off. A modulator that is off keeps its links.

### Macros

A macro moves every knob you link to it at once. Automate it like any other knob and they all follow. Containers have macros of their own ([Containers](mixer.md#containers)).

## MIDI learn

A knob or fader on your MIDI controller can turn a control in Phazite.

1. Right-click the control and choose **MIDI Learn**.
2. Move the knob on your controller. A notice says what it now turns.
3. Move it again to turn the control.

For a control in a plug-in's own window, move that control first. Then find **MIDI Learn** in the command search (**Ctrl+K**). It names the control you moved.

- Each knob turns one control. To turn several, link it to a macro.
- A linked knob no longer plays or records anything else.
- It writes automation in the same modes as the control does.

The links are saved in the project. **Remove MIDI Link** is in the control's menu. The Project view lists all of them under **MIDI Links**.

## Not yet

- Cut, Copy and Paste for automation points
- Automating or modulating a modulator's settings
- Modulation for each note
- Pick-up, ranges, relative encoders and 14-bit controllers in MIDI learn
