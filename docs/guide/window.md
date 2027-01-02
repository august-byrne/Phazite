---
title: The window
description: The title bar, the transport bar, the left panel, the two areas of views, the inspector, the status bar, layouts, looks, modes and interface size.
sidebar:
  order: 2
---

Phazite works in one window. The whole song is in the centre, the part of it you selected shows in detail under it, a
panel of views is on the left, and the properties of what is selected are on the right.

| Part | Where | What it holds |
|---|---|---|
| Title bar | Top | The menus, Undo and Redo, the command search, the panels' switches |
| Transport bar | Under the title bar | Play, Record, Loop, the metronome, the tempo, where the playhead is |
| Activity bar and left panel | Left | The Browser, Project, Versions and AI Assistant views |
| Upper panel | Centre | The **Playlist** and the **Mixer** |
| Lower panel | Under the upper panel | The clip editor (the **Piano roll** or the **Audio clip** editor) and **Devices** |
| Inspector | Right | The properties of what is selected |
| Status bar | Bottom | Whether the project is saved, hints, the audio output, Low Latency, the CPU |

## The title bar

On the left are Phazite's logo, the menus (**File**, **Edit**, **Add**, **View** and **Help**) and the project's name,
with a dot after it while it has unsaved changes. In the middle are **Undo** and **Redo**, whose tooltips name the step
they take, and the command search. On the right are three switches, for the left panel, the lower panel and the
inspector, each lit while its panel shows, then the **Layout** menu and the window's buttons.

- **The command search** (**Ctrl+K**, or a click on **Search commands**) finds any command by name and runs it. Each
  row shows the command's keys. The arrow keys move through the list, **Enter** runs the command, **Escape** closes it.
- **F10** opens the menus, for the arrow keys to move through them.
- In a narrow window the menus fold into one button.
- The empty parts of the bar drag the window, and a double-click there maximizes it. On Linux a right-click there opens
  your desktop's menu for the window.
- Phazite's other windows (a dialog, a plug-in's window, a panel in its own window) have the same title bar. On Linux you
  can have your desktop's own on all of them instead: turn on **Use the System's Title Bars** in **Settings >
  Appearance**, and start Phazite again.

There is no Options menu: the settings are in the menu of the gear at the bottom of the activity bar (below).

## The transport bar

The transport bar holds what belongs to the song as a whole, in groups: playing and recording, the loop and the
metronome, the tempo, where the playhead is, and at the right the master and the computer keyboard.

| Control | Does |
|---|---|
| Play | Plays, or stops (**Space**). Stop goes back to where playback started, so you can hear a part again while you change it; what rings on after Stop (a reverb's tail, a delay's echoes) rings on as it was where the song stopped, and automated controls move to the playhead when you play or move it. **Shift+Space** stops where the playhead is, and plays on from there next time |
| Record, and its arrow | Records onto the armed tracks (**R**). The arrow, or a right-click, opens Record Again and Record's options ([Recording](recording.md)) |
| Capture | Turns what you played in the last 30 seconds into a clip (**Ctrl+Shift+C**) |
| Loop | Turns looping on or off (**L**) ([The playlist](playlist.md#the-loop-and-the-playhead)) |
| Metronome, and its arrow | Clicks on every beat (**O**). The arrow, or a right-click, has the count-in |
| Tempo | Drag it, scroll it or type in it |
| Time signature | A menu: another one, or one from the playhead's bar on ([Time signature changes](playlist.md#time-signature-changes)) |
| Place and time | Where the playhead is, in bars, beats and sixteenths ("17.3.2") and in minutes and seconds ("1:23.4"). Drag, scroll or type in either to move the playhead ("17.3", "1:05") |
| A/B | Opens the last version in place of the song, live, and goes back to Now at the next press (**N**) ([Versions](versions.md)). It shows once the song has a version to compare with; beside it, the bar says which version is open |
| An AI's name, with Stop | While an AI edits the song ([AI Assistant](ai-assistant.md#where-its-changes-go), [AI Control](ai-control.md#where-its-changes-go)) |
| Master volume and level | The master's volume and how loud it plays |
| Computer keyboard | Turns the typing keyboard into a piano (**M**) ([Keyboard shortcuts](keyboard.md#the-computer-keyboard-plays-notes)) |

The tempo and the time signature are those where the playhead is. As soon as you change the tempo, a panel under it says
how many of the song's samples follow the tempo and whether its patterns do, with a switch for each: **Samples Follow
Tempo** and **Patterns Follow Tempo**. A sample that follows the tempo plays faster or slower with it, keeping its pitch;
patterns (MIDI clips) follow by default, their notes staying on their beats. To change the tempo along the song, use the
tempo lane ([The playlist](playlist.md#tempo-changes)).

## The left panel

The icons down the window's left edge (the activity bar) pick the left panel's view. A click on the icon of the view
that shows hides the panel.

- **Browser:** instruments, effects, plug-ins, presets and sounds ([The browser](browser.md)).
- **Project:** what the song holds, in three panes that fold.
  - **Notes:** your notes about the song, typed in place and saved with it.
  - **Audio Files:** each audio file the song plays, with the tracks that play it. A missing file shows in the
    warning colour with **Locate...** (or double-click it): the file you choose takes its place everywhere it played.
    While the project's folder holds audio files that nothing plays, **Clean Up...** offers to delete them. Files a
    version or an automatic save still plays are kept, so a file a version once held stays (Recover Lost Versions and the
    automatic saves can still bring it back). While a version can't be read whole (another computer's files still syncing),
    Clean Up waits and says why.
  - **Plug-ins:** each plug-in in the song. One that crashed or didn't load has **Reload**. A click shows the plug-in in the Devices view.
- **Versions:** the song's versions ([Versions](versions.md)).
- **AI Assistant:** a conversation with a model of your choice, which changes the song as you ask
  ([AI Assistant](ai-assistant.md)).
- **Mix Check:** the likely problems of the mix ([Checking the mix](mixer.md#checking-the-mix)).

**The gear** at the bottom of the activity bar opens a menu with **Search Commands**, **Settings**, **Audio Settings**,
**MIDI Settings**, **Keyboard Shortcuts**, **Scan for Plug-ins**, **Look**, **Mode**, **Keymap**, **Startup Sound** and **Check
for Updates...**.

**Settings** opens in a card over the window, which dims behind it. It is one page of every preference Phazite keeps,
grouped: **Audio** (the driver, the output and input devices, their channels, the sample rate, the buffer size with the
delay it makes, a test sound, and **Render Ahead**), **MIDI** (each MIDI input, and the computer keyboard), **Recording**, **Appearance** (the
look, the mode and the interface's size), **Help**, **Editing** (how far Undo goes back, scrolling while the song plays), **Files**
(Auto Save), **Versions**, **Updates**, **Privacy** (once Phazite's server is online, whether Phazite may send usage numbers, and those it
sent last: [Privacy](privacy.md)), **Models** (those Phazite downloads and runs itself, for **Convert to MIDI...** and
**Detect Chords**: [Audio clips](audio-clips.md#converting-to-midi)),
**AI Assistant** (whose model answers in the left panel: [AI Assistant](ai-assistant.md))
and **AI Control** (an AI app of your choice working on the song: [AI Control](ai-control.md)). Type in the search at the top to see only the settings with those words; the
list at the left counts what each group has left, and a click there scrolls to a group. Drag the line beside that list
to widen it; a double-click puts it back. The funnel at the search's end has **Modified**, which shows only the settings
changed from their defaults. A setting changed from its default has a thin line at its left; its gear, a right-click, or
Shift+F9 has **Reset Setting**. **Shortcuts**, at the foot of that list, shows the keymap and every command's keys. Audio
Settings, MIDI Settings and Keyboard Shortcuts open it at their group. The settings that a menu also switches (Overdub,
Auto Save, the look...) show the same in both places. A setting that needs an open song, such as Count-In, is greyed
while none is open.

Close the settings with the X in the card's corner, a click on the dimmed window around it, or Escape in the list (in the
search, Escape clears what you typed and stays there). The button beside the X, or a double-click on the card's title,
makes the card fill the window. In a small window the list of groups hides; the button at the search's left lists them
instead, with Shortcuts. While the settings show, Space plays nothing and the computer keyboard plays no notes; Save, Full
Screen, the interface's size and Alt+F4 still work.

## The upper and lower panels

The centre has two rows of tabs. By default the upper panel shows the song as the **Playlist** or the **Mixer**, and
the lower panel shows what is selected: the clip editor, and the track's instrument and effects in the **Devices** tab.
The lower panel shows one track, the same in both tabs: its tab row names it at the right end, and it is lit in the
playlist and the mixer.

The clip editor follows the selection. Its tab is called **Piano roll** while it shows MIDI clips and **Audio clip**
while it shows an audio clip; a double-click on a clip in the playlist shows it there. A track selected, or one of its
devices (in the mixer, the Devices view or the inspector), shows that track's clips in the clip editor and its devices
in the Devices tab. While a folder or the master is selected, which hold no clips, the clip editor has no tab;
it comes back with the next track or clip. Notes selected, or nothing, leave the panel as it is.

A click on a track's header shows its devices in the lower panel, and a click on a clip shows its editor, while the
lower panel shows. **Ctrl**- and **Shift**-clicks and the arrow keys select without changing the tab. Automation has no tab: you edit
it in lanes under its track in the playlist ([Automation](automation.md)).

| Key | Shows |
|---|---|
| **F5** | The playlist |
| **F9** | The mixer, or the playlist again |
| **F7** | The clip editor |
| **F6** | The Devices tab |

In the lower panel, **F6**, **F7** and **F9** hide the panel when it already shows what they show.

**Moving views.** Drag a tab onto the other panel's tabs to move the view there, onto an area's left or right quarter
to put it beside that area, or along its own row to change its place. A right-click on a tab offers **Move to the
Lower Panel** (or **Move to the Upper Panel**) and **Reset View Places**, which puts every view back where it started.
**View > Reset View Places** does the same. Phazite remembers where each view is.

**Each editor's tools** are in its tab row, right of the tabs after a thin line: the tools, **Snap**, the grid and
**Follow Playback**. In the **Devices** tab the row holds the shown device's own controls instead: its modes, its views
and its main settings, each over the part of the device it changes. The line down the right of the device list runs up
through the row, between the tabs and those controls, with a short mark on it beside the device that shows. Where the
row is too narrow, the track's name goes first, then a device's views and choices show as lists, and then the controls
needed least go into a More menu (…) at its end, where each still does what it did. The tab that shows has its name bright with a line under it, in
the accent colour on the tab of the editor you used last: the zoom, grid and tool commands act on that editor.

## The inspector

The inspector on the right has every setting of what is selected, a name and a value on each row.

At its top is the name. Click it to type another: **Enter** keeps it, **Escape** leaves the old one. Click the colour
before a track's or a section's name to choose another colour. The power key after the name says whether it plays, as on
the track's header: click it to mute, and right-click a track's to solo it. The line under the name says what you have
selected and where it is.

| Selected | Shows |
|---|---|
| Nothing | The song's tempo, time signatures, key, and length in bars and minutes |
| A track | What comes in, its effects, volume and pan, where its sound goes, and its automation: its mixer strip's rows, with their values written out |
| A folder | **Mix as a Bus**, then the same rows |
| Several tracks | Their volume, pan and automation mode, changed together |
| Clips | Start and length; for audio clips gain, pitch and fades; for aliases, how many others play the same, and **Make Unique** |
| Notes | Start, length, pitch, velocity, glide and MIDI channel |
| Automation points | Position, value and curve |
| A section | Start, length, energy and tip |

Values are fields: drag, scroll or type in them. A place reads as the rulers count, in bars, beats and sixteenths
("13.1.1"), and a length as the grid names it ("2 bars", "1/4 beat"; "1/16" typed is a sixteenth note). With several tracks, notes, clips or points selected, a value that differs
among them shows its range ("64 to 100"). Dragged or scrolled, each changes by as much, as far as the first to reach its
end; typed, each takes the value you typed.

A note's **Channel**, 1 to 16, is the MIDI channel it plays on: a plug-in with several parts (a multitimbral sampler, a
General MIDI player) plays each channel's notes with its part, and Phazite's own instruments play every channel alike. A
note you draw is on channel 1; one you record keeps the channel your keyboard played it on.

## The status bar

| Item | Shows | A click |
|---|---|---|
| Save state | "Saved", "Unsaved changes", "Not saved yet", or "Autosave failed" in the warning colour | Saves |
| Selection | What is selected: "Bass", "3 clips", "16 notes" | |
| MIDI | Which track live MIDI plays: "MIDI → Bass" | Opens the MIDI settings |
| Hint bar | What clicking, dragging and the modifier keys do under the pointer | |
| Plug-ins loading | "Loading 2 plug-ins", while a project's plug-ins load: each is silent until it has loaded | |
| Audio output | Its sample rate and delay ("48 kHz · 10 ms") | Opens the audio settings |
| Low latency | Lit while it is on. While on, what you play has no delay: devices that look ahead are bypassed, delay compensation is off and the buffer shrinks. Turn it on to play or record, off to mix | Turns it on or off |
| CPU | How busy the engine is, in the warning colour near its limit. Rest the pointer on it to see which tracks take the most | |

**The hint bar,** in the middle, always says what the control under the pointer does and how to work it. While you
drag something it says where it is now, such as "Starts at 17.3.1". **Hover Help**, in the Help menu, shows the same in
a tooltip when the pointer rests on a control.

**Notices.** What Phazite tells you without asking anything (a song exported, a problem saving) shows in a card at the
bottom right of the centre, with a button for what to do next. Nothing stops meanwhile. News goes by itself after 15
seconds while Phazite is in front; a problem stays until you close it.

## Panels and layouts

- **Show and hide.** The title bar's switches, the View menu and the Layout menu show and hide the left panel, the
  upper panel, the lower panel and the inspector (**Ctrl+Alt+B**, **Ctrl+Alt+L** and **Ctrl+Alt+I** for the left
  panel, the lower panel and the inspector). The lower panel's top right corner has **Maximize**, **Its own window**
  and **Hide**; the inspector has the same **Hide**.
- **Resize.** Drag the line between two panels. Dragged far enough, a panel closes; a closed panel opens later at the
  size it had. A double-click on the line puts the panel back at its first size.
- **Maximize.** A panel can fill the window between the transport bar and the status bar. **Maximize the Panel in
  Use** (**Shift+F11**) maximizes the panel you are working in, and again brings the others back.
- **Its own window.** The left panel, the lower panel and the inspector can each move to a window of their own, on a
  second monitor for example (**View > Panels**). Closing that window docks the panel again.
- **Layouts.** **Beat Layout** (the playlist, the piano roll and the browser), **Mix Layout** (the mixer, the selected
  track's devices and the inspector) and **Full Layout** (every panel) arrange the panels in one step. They are in the
  Layout menu and **View > Panels**.
- **Full Screen** (**F11**) fills the screen with the window.

Phazite keeps the panels' sizes and opens with them as you left them. The first time, the window opens maximized;
after that it opens where you closed it, at its size, maximized if it was, unless the screen it was on is gone: then it
opens on the main screen.

## Looks, modes and interface size

**Look**, in the gear's menu and in the settings' Appearance group, has **Classic**, **Porcelain** and **Slate**: what
the window's surfaces are made of. **Porcelain**, the look Phazite starts in, is a softer look: panels as plates on a
grey table, buttons as thin tiles, tools as marks etched in it, and what is on glazed in its colour. **Slate** is cut
stone: square panels parted by fine lines, buttons as honed keys, tools engraved, what is on lit amber from within
(ochre in light), and fern green for what plays and where to add; the playlist's grid lines step down evenly from bar
to beat to step. **Mode** has **Dark**, **Light**, **High Contrast** and **Follow System**, which takes dark or light
as your operating system is set and changes with it. High contrast always draws the Classic way: while it is on, the
looks are greyed, and the look you chose comes back when you leave it.

A track's colour is one of eight, named (orange, sky blue, bluish green, yellow, blue, vermilion, reddish purple,
grey), and each look draws them in its own shades; colours from another DAW's project take the nearest of the eight.

**View > Interface Size** makes everything larger or smaller, from three quarters of the normal size to twice it:
**Larger Interface** (**Ctrl+=**), **Smaller Interface** (**Ctrl+-**) and **Normal Interface Size** (**Ctrl+0**).

**Startup Sound,** in the gear's menu, turns off the short sound Phazite plays once it has opened.

## Not yet

- Layouts of your own: planned.
- Tap tempo, and finding a tempo from audio: planned.
