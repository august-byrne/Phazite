# The window

*Design section 4.*

Phazite works in one window: the whole song in the centre, the selection in detail below it, a panel of views on the
left and the properties of what is selected on the right. This page says what each part shows, how the panels are
arranged, and the look they share.

```
+--------------------------------------------------------------------------------+
| logo File Edit Add View  My Song •   [<-][->][ Search commands ]  [|][_][|][#] - o x |
+--------------------------------------------------------------------------------+
| Play Rec Loop Metronome   140 BPM  4/4   17.3.2  1:23.4     master level  keyboard |
+---+----------+--------------------------------------------+-------------------+
| B | Browser  | [Playlist] [Mixer]   tools, Snap, grid      | Inspector         |
| P | Project  |  + Track   Intro    Build    Drop   (bars)  | (the properties   |
| S | Source   |  v Drums   (a folder is a bus)              |  of what is       |
|   | Control  |      Kick    [] [] [] [] [] [] [] []        |  selected)        |
|   |          |  v Synths                                   |                   |
|   |          |      Lead    [riff ] [riff ] [riff ]        |                   |
|   |          +--------------------------------------------+                   |
|   |          | [Piano roll] [Devices]   tools, key, chord  |                   |
+---+----------+--------------------------------------------+-------------------+
| Saved | Bass | hint: what the mouse and the keys do here | 48 kHz · 10 ms | CPU |
+--------------------------------------------------------------------------------+
```

## Status

| Feature | State | Note |
| --- | --- | --- |
| Title bar with menus, Undo and Redo, command search, panel switches | Built | The window's own title bar on Windows and Linux; on Linux a setting brings the system's back |
| The same title bar on every other window: dialogs, devices' and plug-ins' windows, a panel in its own | Built | On Windows and Linux |
| Phazite's title bar beside macOS's own window buttons | Planned | With macOS, after version 1 ([below](#the-title-bar-on-macos)) |
| Transport bar | Built | |
| Playhead's place and time as fields | Built | |
| What a tempo change stretches | Built | |
| Tempo changes along the song (the tempo lane) | Built | |
| Tap tempo, tempo detection from audio | Planned | After version 1 |
| Activity bar with the Browser, Project, Versions, AI Assistant and Mix Check views | Built | |
| Upper and lower panel with views that move between them | Built | |
| Each editor's tools in its tab row | Built | |
| Inspector | Built | |
| Status bar with the hint bar | Built | |
| Notices in place of dialogs | Built | |
| The settings in a card over the window, as VS Code's modal | Built | Not dragged or resized by hand |
| Panels hidden, maximized, in a window of their own | Built | The upper panel always stays in the main window |
| The window opens where it was closed | Built | Only on a screen that still exists |
| Layouts: Beat, Mix, Full | Built | |
| Layouts of the user's own | Planned | No roadmap step |
| Dark, light and high-contrast modes, Follow System | Built | |
| Three looks on one structure: Classic, Porcelain, Slate | Built | The look is a setting apart from the mode, and every surface is drawn by its material; Porcelain and Slate draw their own, the gallery shows each look as the window draws it, and a nightly gate keeps their frames within twice what they cost against Classic (2026-12-13) |
| Frosted popups | Built | Solid in the high-contrast theme and where the system reduces transparency |
| Interface size, 75 % to 200 % | Built | |
| Inter with fixed-width digits | Built | |
| One on/off switch everywhere | Built | |
| Overlay scroll bars that fade | Built | |
| Logo and startup sound | Built | |
| The system's reduced-motion setting | Built | Windows' "Animation effects": Phazite's glides, fades and the lesson's ring show their end at once (JUCE's drag-and-drop picture still glides); not read on Linux yet |
| Design tokens in files a designer edits, and a gallery app | Built | Colours show in the gallery as a theme file is saved; sizes after a build |
| The text the user reads in a strings table (roadmap A4) | Started | The table, its build and its check are built, with the devices', the commands' and the undo steps' text in it; the rest moves area by area (`sh tools/check-architecture.sh --list user-text` lists what is left). English only: no second language yet |

## Title bar

On the left, Phazite's logo, the menus and the project's name, with a dot after it while it has unsaved changes. In the
middle, Undo and Redo, whose tooltips name the step they take, beside the command search (Ctrl+K). On the right, a
switch for the left panel, the lower panel and the inspector, each lit while its panel shows; the Layout menu (the
layouts, each panel, Maximize the Panel in Use, Full Screen); then the window's minimize, maximize and close buttons.

- The bar's empty parts and the project's name drag the window, and a double-click on them maximizes it. Windows 11's
  snap layouts open from the maximize button. A restored window resizes from a band along its sides.
- In a narrow window the menus fold into one button, then the project's name goes, then the search narrows.
- F10 opens the menus.
- In full screen the bar stays, without the logo and the window's buttons.
- On Windows and Linux it is the window's title bar. On macOS the system's title bar stays above it for now
  ([below](#the-title-bar-on-macos)), and the menus are in the menu bar at the top of the screen; the logo does not show
  there.
- Every other window of Phazite's wears it too: a dialog, a device's or a plug-in's window, the Genre Guide's, a panel in
  its own window. It is as tall, in the same colours in every theme, with the logo, the window's name and the same buttons,
  only those the window has a use for (a dialog that stays as it is has Close alone), faint while the window is inactive. It
  takes nothing of the room its contents ask for. A question ("Save changes?") is a box of its own with no title bar, in
  the theme's colours with an icon of Phazite's.

### The title bar on Linux

Phazite draws the bar, and the desktop still does the rest. As a press on the bar's empty parts becomes a drag, Phazite
hands the window to the window manager, which moves it with its own snapping at the screen's edges; the edges size it, a
double-click and the maximize button maximize it, F11 fills the screen, and a right-click opens the desktop's own menu
for the window, each by asking the window manager (EWMH, and GNOME's `_GTK_SHOW_WINDOW_MENU` for the menu). What a
window manager does not say it can do, Phazite does itself, or leaves out (the menu). A line of one pixel goes round every
window, as not every desktop draws a shadow round one without its own title bar.

- **Use the System's Title Bars**, in the settings' Appearance group and only on Linux, gives every window the desktop's
  own title bar from the next start, with Phazite's bar under it in the main window. It is for those who prefer their
  desktop's look, or its buttons at the left, and a way out where a window manager does something nobody tried.
- Phazite itself was tried on X11 with the window managers of KDE, GNOME, Xfce, MATE and Cinnamon, and with Metacity,
  Openbox and Fluxbox; and in the Wayland sessions of KDE, GNOME and labwc, where its windows go through XWayland, as every
  JUCE window does (2026-12-31): its window moved, sized, maximized and put back, minimized, full screen and closed. A
  tiling desktop (i3, sway) places its windows itself, title bar or not; sway moves, sizes and closes a floating one so too,
  and has no maximized or minimized windows of any program's.

### The title bar on macOS

Planned with macOS itself, after version 1; nothing of it is built, and it needs a Mac to build and try.

- **The window's buttons stay Apple's own,** at the left, in every window. Phazite draws none there: Apple's
  [guidelines](https://developer.apple.com/design/human-interface-guidelines/windows) ask an app not to make its own, and
  the system's do what people there count on (the green one's menu, full screen).
- **Phazite's bar moves up beside them,** as VS Code's does: the window's contents reach under its title bar
  (`NSWindowStyleMaskFullSizeContentView`), which is transparent and shows no name. The bar keeps its 35 px, the buttons sit
  in the middle of its height, and it leaves them about 78 px at its left, and none in full screen, where the system hides
  them. The menus stay in the menu bar at the top of the screen, so the project's name comes first.
- **The bar's empty parts** drag the window through AppKit, as the system's own title bar does, and a double-click does
  what the system's setting for it says.
- **Every other window** keeps the system's title bar with its buttons, transparent over the theme's surface, so that it
  is in Phazite's colours. The system draws both light or dark by Phazite's theme (`NSWindow.appearance`), not by its own
  setting.
- JUCE has none of this, and sets the window's style anew as it leaves full screen, so it is a small file of Phazite's
  own in Objective-C++, which sets it again then. `LookAndFeel::drawsTitleBars()`, which every window asks, stays false
  there.
- To look at first on the Mac: macOS 26 could still draw a transparent title bar's background, which Apple
  [says](https://developer.apple.com/forums/thread/801623) 26.1 mends.

## Transport bar

A row under the title bar, for what belongs to the song as a whole, in groups: the controls of a group a small gap apart,
the groups a larger one, every button with an icon as wide.

- Play, Record and Capture. Record has an arrow joined to its right, one control with it (lit together under the
  pointer), which opens its options (the recording's commands), as a right-click on the button does. Stop goes back to
  where playback started; what rings on after it rings on as it was where the song stopped, and automated controls
  move to the playhead when the song plays or the playhead is moved ([engine.md](engine.md)).
- Loop and the metronome, whose arrow opens its count-in in the same way.
- The display: one box with a faint line between its readouts, which draw no box of their own, in Inter Medium at the
  title size with fixed-width digits: the readouts are values to read at a glance, and one box says they are one
  instrument, as a hardware unit's display is, where a box each made four controls of what is one (2026-12-12).
  - The tempo and the time signature, each the one where the playhead is. The tempo field is dragged, scrolled or typed
    in; the time signature is a menu ([below](#time-signatures-along-the-song)).
  - The playhead's place in bars, beats and sixteenths ("17.3.2", each counted from 1) and its time ("1:23.4"). Each is
    a field that moves the playhead when dragged, scrolled or typed in ("17.3", "1:05"). While the song plays they
    follow the playhead at the display's frames. A narrow window hides the time first, then the place.
- A/B, which plays the last version's bounce in place of the song and the song again, with what is heard beside it
  ([../versions.md](versions.md)). It shows only while there is a version to compare with: the bar holds nothing that
  can't be used.
- While an AI edits the song, its name with Stop, and Continue once AI apps are stopped ([ai.md](ai.md)).
- At the right, the master level and volume, after a speaker that says they are what is heard; then the computer
  keyboard's switch.

A key belongs to a track, so the piano roll shows it and the transport bar does not. Low Latency is a state of the
audio engine that is set once and left, so it is in the status bar, beside how busy the engine is, as Logic keeps it
out of its default control bar.

### What a tempo change stretches

As soon as the tempo field is dragged, scrolled or typed in, a panel under it says how many of the song's samples
follow the tempo and whether its patterns do, with a switch for each (the commands Samples Follow Tempo and Patterns
Follow Tempo). It goes a few seconds after the tempo stops changing, or at a press anywhere else.

- A sample that follows the tempo plays faster or slower with it, from a render Phazite makes
  ([piano-roll.md](piano-roll.md#the-audio-clip-editor)), and shows a metronome mark on its clip.
- Patterns (MIDI clips) follow by default, their notes staying on their beats.
- What is not stretched keeps its speed. Every clip still starts on the same beat.
- Samples Follow Tempo switches every sample's own Follow Tempo at once.

### Tempo changes along the song

The tempo field shows the tempo where the playhead is, and changing it changes the tempo in effect there. A song with
one tempo therefore works as if there were no tempo changes at all, and there is no override mode.

- **Add > Add Tempo Change** adds a change at the playhead; a right-click on the time bar offers Add Tempo Change Here.
- From then on a tempo lane shows under the time bar, above the chord lane, until **Delete All Tempo Changes** leaves the
  first tempo all the way through.
- The lane draws the tempo as the engine plays it, with a point where each tempo starts and its value beside it.

| In the tempo lane | Does |
| --- | --- |
| Click | Adds a tempo change at the tempo clicked |
| Press on the line | Pulls a new point from it |
| Drag a point | Moves it on the grid; Alt places it freely, Shift moves it in fine steps; the first point moves up and down only |
| Right-click a line | Makes it ramp to the next tempo, or hold and jump |
| Drag the handle in a ramp's middle | Bends the ramp |
| Double-click | Deletes a point, or straightens a ramp; on an empty spot or the line it adds a tempo change, as a click does |
| Right-click a point, Type a Value... | Opens a field over the point that takes "128" or "92.5 bpm"; one undo step |

Rules:

- Each tempo holds until the next and jumps to it, or ramps to it, straight or bent as an automation lane's line bends.
  The engine plays a straight ramp exactly and a bent one in short straight pieces.
- A tempo change that is moved stays between those beside it, no nearer to either than a 64th of a beat, and a ramp bends
  only so far that it still runs from one tempo to the next. The model keeps both (`TempoChange`,
  `src/model/base/TempoValues.h`). A file may hold a ramp bent further, which plays as the file has it, or tempo changes so
  near each other that one between them has no such room: that one stays on its beat, and only its tempo moves (the owner,
  2026-12-25).
- Samples that follow the tempo stretch along its changes, ramps included, each beat of their audio on a beat of the
  song.
- Patterns keep their beats along the changes. Patterns Follow Tempo, off, keeps their speed only while the song has
  one tempo.
- A MIDI file whose tempo changes brings them into a song that has neither clips nor tempo changes yet. A DAWproject
  carries them both ways, a bent ramp as straight pieces.
- With nothing selected, the inspector shows how far the tempo goes ("50 to 260 BPM").

### Time signatures along the song

A song can go to another time signature at any bar. The bar lines, the grid, the metronome, the count-in, the devices'
rates in bars and a plug-in's playhead follow it.

- **A flag in every ruler,** after the number of the bar a time signature starts, and only while the song has more than
  one: a song in one shows nothing new. There is no lane of their own, as a time signature is one word at a bar line, and a
  lane would take height from every track.
- The flag of the one at a ruler's left edge stays there while its start is out of view, with the number of the bar, so
  that a ruler always says which bars it counts. Numbers beside a flag give way to it; where two changes are so near
  that a flag has no room, a mark stands for it until the view is zoomed in.
- A flag is neutral, not in the accent: nothing about it is on, selected or playing. It lights under the pointer, as it
  opens a menu and drags.

| On a flag | Does |
| --- | --- |
| Click, or right-click | Opens its menu: eight time signatures with the one in effect ticked, **Other...** to type one (1 to 32 beats of a half, quarter, eighth or sixteenth note), **Complete Bar** while the bar before it is short, and deleting it, or every change |
| Drag | Moves it from bar line to bar line, with a line where it would start; the song changes as the mouse goes up, as the bar lines would otherwise move under the pointer. Escape takes it back. The song's first stays at its start |

| To add one | Where it starts |
| --- | --- |
| Right-click a ruler, **Add Time Signature Here** | The bar under the pointer |
| The transport bar's time signature, **From Bar 9 On** | The bar the playhead is in |
| **Add > Add Time Signature Change...**, or the command palette | The same: its list opens at the transport bar |

The transport bar shows the time signature where the playhead is, and its menu changes that one up to the next change, as
the tempo field changes the tempo there. A song in one time signature works as if there were no changes at all.

Rules:

- **A change starts a bar.** Added or dragged, it goes to a bar line.
- **It stays with the music.** When what is before it changes (another time signature, time inserted or removed), it stays
  on its beat with the clips there, and the bar before it ends where it starts, however short. Its flag's hint says how
  much of that bar is missing, and Complete Bar inserts that time, moving the change and all after it later.
- **One that changes nothing goes:** the same time signature from where a bar starts anyway is no change, so deleting the
  bridge's 3/4 takes the 4/4 after it along.
- **A section moved or copied takes its time signatures along,** and what it leaves and what it goes between keep theirs.
- **Lengths in bars follow the bars they lie over:** a clip two bars long reads "2 bars" across a change, a new clip is
  as long as the bar it starts in, a nudge by a bar goes to the same place in the next, and a progression's chords start
  their bars.
- **The grid has a step for each time signature,** the one that fits the zoom there, and starts anew at each: beats of 6/8
  are half as wide as 4/4's.
- **The piano roll's bars** count from its clip's start, in the time signature there, and follow the song's changes from
  there on; its ruler shows their flags too.
- A MIDI file whose time signature changes brings them into a song that has neither clips nor changes yet. A DAWproject
  carries them both ways ([projects-saving-export.md](projects-saving-export.md)).
- With nothing selected, the inspector names each time signature the song has ("4/4 and 3/4").

## Left panel

The activity bar down the window's left edge picks the left panel's view; a click on the icon of the view that shows
hides the panel.

- **Browser:** instruments, effects, plug-ins, presets, sounds and projects ([browser.md](browser.md)).
- **Project:** what the song holds, in four panes that fold, with a fifth under the notes for a song that was shared by a
  link: *Listener Notes*, what its listeners wrote ([sharing.md](sharing.md#what-listeners-wrote-in-the-song)).
  - *Notes*, kept in the song and saved with it. They are typed in place; each burst of typing is one undo step,
    "Change Notes". Showing the view does not give the notes the keys, so shortcuts go on working until the notes are
    clicked.
  - *Audio Files:* each audio file the song plays (its audio clips' and its devices' sound files, and its amps' captures)
    with the tracks that play it; the header counts them and the missing ones. A missing file shows in the warning
    colour with Locate... (also a double-click): the file chosen, a sound for a sound and a capture for a capture, is
    copied into the project and takes the missing one's place everywhere, as one undo step, "Locate Audio File". Under
    the list, while the project's folder holds audio files that nothing plays, their count with **Clean Up...**, which
    runs Clean Up Unused Audio. Which files are missing and which are unused are asked of the disk in the background,
    never on the window's thread, and only once something could have changed them: the view showing, the song or its
    versions changing, Phazite coming to the front again, Clean Up deleting files, or Clean Up becoming able to look
    after it couldn't (the versions being read or written, an import under way); the view shows what it knew meanwhile,
    never another project's count.
  - *Plug-ins:* each plug-in the song holds, on its track or the master; the header says how many crashed, are not
    installed or are off. A crashed one has Reload. A click selects the plug-in and shows it in the Devices view.
  - *MIDI Links:* each knob or fader of a MIDI controller linked to a parameter (MIDI learn,
    [automation-and-modulation.md](automation-and-modulation.md)), "CC 21, Channel 1", and what it turns ("Lead: Synth:
    Filter Cutoff"); a click selects its device and shows it (or else its track), and its cross, under the pointer or on
    the row selected, removes the link, as one undo step, "Remove MIDI Link". With none, it says how to make one.
- **Versions:** the project's versions and branches ([versions.md](versions.md)).
- **AI Assistant:** a conversation with a model of the user's choice, which changes the song on a branch of its own
  ([ai.md](ai.md)). After those three, which are about what the project holds and work with nothing set up.
- **Mix Check:** what Check Mix found ([mixer.md](mixer.md#check-mix)). A check that begins shows this view, whoever began
  it, since its results will be there.

## Centre: the song above, the selection below

The centre has two rows of tabbed areas, the **Upper Panel** and the **Lower Panel**. By default:

- the upper panel shows the whole song, as the **Playlist** ([playlist.md](playlist.md)) or the **Mixer**
  ([mixer.md](mixer.md));
- the lower panel shows the selection in detail: the **selected clip's editor**, whose tab is named for what it shows,
  the piano roll for MIDI clips and the audio clip editor for audio clips ([piano-roll.md](piano-roll.md)); and
  **Devices**, the selected track's instrument and effects ([devices.md](devices.md)).

The lower panel's views don't name the track they show: its tab row does, once (below), and it is lit where the tracks
are. A selected track's header and mixer strip stand lighter than the others; while a device or a clip is selected instead,
or nothing is, the track whose devices show stands half as far out, in the playlist and the mixer alike (the master's strip
for the master's).

The clip editor follows the selection: MIDI clips selected show in the piano roll, audio clips in the audio clip
editor, a selected track in the editor for what it holds, and a double-click on a clip shows it there. Automation has
no tab: it is edited in lanes under its tracks in the playlist
([automation-and-modulation.md](automation-and-modulation.md)).

### The lower panel shows one track

The clip editor's track and the Devices view's channel are always the same one, which the tab row names once and the
tracks light (the owner, 2026-12-17: the piano roll showed one track while the Devices tab showed an effect on another).

- **What is selected chooses it.** A clip selected or double-clicked shows its track in both. A track's header, its
  strip, or one of its devices selected anywhere (the mixer, the Devices view, the inspector) shows that track in the
  clip editor as a selected track does, and in the Devices view. A folder or the master shows in the Devices
  view, and takes the clip editor's tab away. Sends, modulators and macros are not selected: a click on one changes
  nothing of what the panel shows (the modulators and macros the Devices view shows are its track's already).
- **Clips of several tracks:** MIDI clips of several tracks selected show together in the piano roll, and the panel
  shows the track of the one new notes go into: the first, top to bottom, until a note is drawn or pressed in another (a
  click of the Zoom or Slice tool on one too), which new notes go into from then on, while those clips are selected
  (Escape after a press, or Select All naming them again, keeps it).
- **Notes selected, or nothing, keep it,** the tabs with it: after the master's limiter, nothing selected leaves the
  master's devices and no clip editor's tab. A selected clip or device moved to another track takes the panel with it.
  The clip the clip editor shows deleted, it shows what the track holds, as for a track selected. The track the panel
  shows gone (its adding undone), the panel and the clip editor show the track the computer keyboard plays, or else the
  first that holds clips; redone, it shows again where it is selected still.
- **As a project opens,** with nothing chosen yet, the panel shows that track too, in the clip editor and the Devices
  view alike. In a song of folders alone the first of them shows, without the clip editor's tab. In a song
  without any, the master's devices show, and the clip editor's tab waits, empty, for the first track, which then shows
  in both.

### Tabs and clicks follow what is selected

- **A view has a tab only while it applies.** A folder and the master hold no clips, so while one of them is
  the lower panel's track (it, or one of its devices, is selected, or was last and nothing is now), the clip editor has
  no tab and its command (F7) does nothing; the Devices tab shows. Every channel holds devices, so the Devices tab
  always shows.
- **A tab that comes back shows again** if it was the one that showed, or the one chosen last, in its area: from a
  track's notes to a bus and back, the notes show again.
- **An area whose only view doesn't apply stays,** with a line that says why, in place of its tabs: the window is not
  laid out again at each selection.
- **A plain click shows what was clicked in detail,** as Ableton Live does: on a track's header, its devices; on a
  clip, its editor. Only where that view's panel shows already: a single click opens no panel (a double-click on a
  clip still does), and never puts the view clicked in out of sight (the devices moved beside the playlist's tab).
  Ctrl- and Shift-clicks, which add to the selection, and the arrow keys' selections leave the tab that shows. A press
  that becomes a drag shows nothing.
- **A tab that shows by itself leaves the keys where they are:** after a click on a clip, Delete deletes the clip, and
  the arrow keys go on through the tracks as the tabs come and go. Where the tab that had the keys goes, the view that
  shows in its place takes them, never a control along its top, which the next key would change. A tab clicked, or shown
  by its key, takes the keys.

### Views move between the areas

There are four views, each with a tab: the playlist, the mixer, the clip editor and the devices.

| Gesture | Does |
| --- | --- |
| Drag a tab onto another area's tabs or middle | Moves the view there; the area tints and a line shows where the tab goes |
| Drag a tab onto an area's left or right quarter | Puts the view in an area of its own beside it, while that row has one area |
| Drag a tab onto an area's edge toward an empty row | Moves the view into that row |
| Drag a tab along its own area | Changes its place among the tabs |
| Right-click a tab | Offers the same moves, and Reset View Places |
| Drag the line between two areas side by side | Shares the row out; each area keeps at least 240 pixels |

- Each row holds one area or two side by side, so the centre holds at most four areas, two by two.
- An area left without views hides, and so does a row; the other row then fills the centre. (An area whose views have
  no tab for what is selected is not without views: it stays.) The row's switch (Show the
  Lower Panel, say) brings its own views back to it.
- The settings keep where each view is and where the line between two areas is. **View > Reset View Places** puts the
  views back.
- A tab drags only within the main window. The lower panel in a window of its own moves its views from their menus.

### Tools and settings in the tab row

The playlist, the piano roll and the audio clip editor have no toolbar and no column of settings of their own. Their
tools, Snap, the grid (a button that names the grid's size, such as "1/4 auto", and opens its menu) and Follow
Playback sit in the tab row of the area that shows the editor, right of its tabs, after a gap with a thin line in its
middle that sets the tools apart from the tabs. An editor's own settings come after them: the piano roll's key, chord
stamp and ghost notes, and the audio clip editor's gain, pitch, Reverse and tempo ([piano-roll.md](piano-roll.md)).
Where the row is too narrow, the least needed go into a More menu (…) at its end, each as an item that does what its
control does. At the first window size with every panel showing, the playlist's row shows whole, and the piano roll's
leaves the More menu the Select Tool, which Ctrl+drag does too. The Zoom Tool has its button only while it is in use
([playlist.md](playlist.md#the-other-tools)), and the tool in use is the last to leave a row that narrows.

At the row's right end, just before the corner's buttons, an area that shows one track's content (the clip editor's
track, the Devices view's channel) names it: the track's colour mark, as tall as the text, as its header has it, and
its name in the muted text (the owner, 2026-12-17: a bar of the colour down the Devices view's column was the only sign
of whose devices showed; 2026-12-21: right after the tabs it seemed to own the tools after it). The name is cut short
with "…" where the row is narrow and goes before any tool does; nothing shows while no track's content does, and the
master has its name without a mark. The piano roll's corner names the clips and their bar, and with no clip "No clip":
the tab row names the track once.

In the Devices view the tab row holds the shown device's header ([devices.md](devices.md), "Fitting the panel"):
its modes, its views' tabs, what the whole device is set by and its More button, drawn as in the editor, which then has
no header row of its own and gives its parts that height. The chain column's line runs on up through the row to the
top of the panel's card, one line from top to foot: the tabs stand left of it, over the column, which is never
narrower than they are, and the header's controls right of it, from the editor's content's left edge, each over the
editor it changes (the owner chose this, 2026-12-21; macOS draws a toolbar's sections over a split view's panes the
same way). No hairline follows the tabs there. On the line, beside the device's line in the column whose editor shows,
a 2-pixel mark as tall as that line's card faces the editor, in the text colour, as a list of tabs down a column marks
the one in front; it goes while no device shows. A device with no header (the EQ, the Filter, the Limiter, a plug-in)
leaves the row empty after the line. Where the row is narrow, in this one order: the track's name goes first; then the
views' tabs become their View list; then a choice's buttons become its list and a value's strip narrows to its least;
then the least needed of the controls go into the row's More menu (…) one at a time, each as items that do what it does
(a value as its name, which opens it beside the menu to drag or type, since a number in the row without its name says
nothing); then the modes become their list; and only where even the lists can't be whole do the views and then the
modes go into the menu as well, as a submenu each, rather than be drawn cut. The tabs of views that show side by side share one line, from the first's name to
the last's. Room left over goes back to what narrowed,
the last first, a list becoming its buttons again only where they fit whole; the drum kit's name takes what is left.
Nothing is ever drawn cut short or without width, and the header never takes a second row. As the header widens or
narrows (another mode chosen), the row is laid out again, so the track's name gives way before anything leaves. Tab
goes to the header's controls before the editor's.

The tabs are names, bare, so that they don't look like the tools: the tab that shows has its name bright with a line
under it, the others quieter. The line is in the accent colour on the tab of the editor used last, which the time
line's commands act on: one line says where you are, the accent says where your keys go. Every tab in the window is
drawn this way ("Tabs, choices and knobs", below).

## Inspector

The right panel shows every setting of what is selected, in words and numbers. The mixer and the playlist show the same
things of every track at a glance, and an editor or the Devices view the inside of one; the inspector is where a value is
read exactly, typed, and found by its name.

**At its top,** and there as the rest scrolls:

- the thing's name, laid out as the left panel's views' titles are: as tall and in the same text, the panel's X where their
  actions are. A click on it types over it: Enter keeps the new name, Escape leaves the old one. What has no name of its own
  (notes, points) says how many there are;
- before it, the colour, as the mark a track has everywhere; a click on a track's or a section's offers others, as on a
  header's in the playlist;
- after it, the power key that says whether it plays, as on a header and a strip: a track's mutes and solos, a clip's and a
  note's mutes;
- under it, what it is and where: "MIDI clip on Beat", "Notes in Beat", "Filter: Cutoff on Keys", "Bus of 3 tracks"; and of a
  track, what its key shows where it doesn't simply play ("Track · Muted") or that it is frozen.

**Under that, its rows,** in two columns: the setting's name at the left, its control beside it. Where the panel is too narrow
for both, each name goes over its control.

| Selected | Rows |
| --- | --- |
| A track | What comes in, its effects, its volume and pan, where its sound goes (its sends in use, then its output), its automation mode and its lanes: in the order the sound runs, as its mixer strip has them |
| A folder | Whether it mixes its tracks as a bus, then a track's rows, its input what comes in beside its own tracks; a plain folder has its volume and automation alone |
| The master | Its effects, volume and automation |
| Several tracks | Volume, pan and automation mode |
| Clips | Start and length; for audio clips gain, pitch, fades and their shape; and how many others play the same, if they are aliases, with Make Unique |
| Notes | Start, length, pitch, velocity, whether they glide (Slide, Portamento) and MIDI channel (1 to 16: which part of a plug-in with several parts plays them) |
| Automation points | Position, value, curve |
| A section | Start, length, energy and tip |
| Nothing | The song's tempo (or its range), time signature (or each it has), key, and length in bars and in minutes |

- **A row that can't apply isn't there:** a folder has no greyed instrument, a clip that is no alias says nothing of aliases,
  and a send shows once it is used.
- **The same thing looks and works the same as elsewhere.** A track's rows are its strip's own parts
  ([mixer.md](mixer.md#a-strip-top-to-bottom)): the effects with their switches, the pan filled from its middle, the sends
  and the output with their arrows. What a strip has no room for, the volume's and the pan's values in words, is written
  beside them. Places read as the rulers and the transport bar count them ("13.1.1"; a note off the grid has the hundredths
  of a sixteenth after it, "1.2.3.25") and lengths in bars and beats, a part of a beat as the grid names it ("1/4 beat").
- Values are fields to drag, scroll, step or type in. A drag is one undo step, and so is a turn of the wheel.
- What is only read stands without a box: a section's place and length, which a drag in the playlist changes with all that
  is in it, and the song's tempo and time signature, which the transport bar has.
- Several tracks, notes, clips or points show together. A value shows the range of theirs while they differ ("64 to 100").
  Dragged, scrolled or stepped, each changes by as much, and all of them only as far as the first to reach its end, so that
  what is between them stays (a track that is silent, its fader all the way down, stays so and holds none back). Typed, each
  length, velocity, channel, gain, fade, volume, pan and value, and each clip's pitch, becomes what was typed; the earliest
  start and the notes' lowest pitch go there, the others with them, as far as all of them can.
- No key combinations change how a value applies to several items.
- A sound in the browser is not in the song, so the inspector does not show it; the browser does.
- While its panel is hidden it makes nothing, and shows what is selected as the panel shows again. While it shows, a
  page takes more of its kind (a rubber band's notes, clips or points) rather than being made anew.

## Status bar

| Place | Shows | Click |
| --- | --- | --- |
| Left | Whether the project is saved: "Saved", "Unsaved changes", "Not saved yet", or "Autosave failed" in the warning colour | Saves |
| Left | What is selected: "Bass", "3 clips", "16 notes", "Bars 5 to 8" | |
| Left | Where played notes go: "MIDI → Bass" | Opens the MIDI settings |
| Middle | The hint bar | |
| Right | "Loading 2 plug-ins", while the project's plug-ins load (each silent until it has) | |
| Right | "Stretching 2 clips" with a progress bar, while clips are rendered in the background | |
| Right | The song's delay compensation, while it has some | Opens the audio settings |
| Right | The audio output's sample rate and delay ("48 kHz · 10 ms"; a Bluetooth output's in the warning colour) | Opens the audio settings |
| Right | Low Latency, washed in blue while it is on, as a switch that is on is | Turns it on or off |
| Right | How busy the engine is (CPU), in the warning colour near its limit; under the pointer, the three tracks that take the most of it | |

Each item says more under the pointer. In a narrow window the items leave the hints room, what is selected going
first and the plug-ins loading last.

**The hint bar** says what clicking, dragging and the modifier keys do under the pointer, shows the guide's next step,
and shows alerts such as no audio output. For six seconds after a command made less than its name says (Duplicate or
Paste of notes, some of which would land past a clip that the next clip keeps from growing), it says so ("2 notes of 3
weren't made..."), the undo step named for what was made ("Duplicate Note"). While a drag moves something it says where
that is now: a clip's start ("Starts at 17.3.1", and its track once it moves to another), a trimmed edge with the clip's
length ("Ends at 19.1.1, 2 bars long"), and a section's and a chord's alike; a loop's and a time range's start, end and
length ("Loops 9.1.1 to 17.1.1, 8 bars long"); a note's pitch and place ("E4 at 3.2.1", counted from its clip); and an
automation point's or a tempo change's value and place ("-6.0 dB at 9.1.1").

## Notices

What Phazite tells without asking anything (a song exported, a freeze or a bounce done, a problem saving, opening or
updating) shows in a card over the centre's bottom right corner, with a button for what to do next (Show in Folder),
and nothing stops meanwhile.

- News goes by itself once it has shown for 15 seconds while Phazite is in front and the pointer is not over it.
- A problem stays until it is closed.
- At most three show, the oldest news going first. The audio devices' notices show under them.
- A question that cannot wait, such as "Save changes?", is still a dialog.

## Settings

The settings open in a card over the window, as VS Code opens its Settings in its modal editor
([vscode-look.md](../vscode-look.md), "Settings"), not in a window of their own: **Options > Settings** (Ctrl+,), the
activity bar's gear, or the commands that open them at Audio, MIDI or Shortcuts.

- The whole window, its title bar and window buttons included, is dimmed behind the card (black at 50 %). The card is
  80 % of the window's width and of its height under the title bar, at most 1400 by 900, centred, and follows the window
  as it is resized; **Maximize** in its header, or a double-click on the header, makes it the window less a margin.
- A press on the dimmed window, **Close** (X), or Escape in the list or the table of contents closes it. Escape in the
  search clears the search and stays there; in an empty search it does nothing. An open drop-down or a value being typed
  takes Escape first.
- While it shows, the keys stay in it: Tab goes round its controls, and of the window's commands only these run from their
  keys: the commands that open the settings at a group, Full Screen, the interface's size, Save and Quit; Alt+F4 quits, as
  it does without the card. Space plays nothing and the computer keyboard plays no note. As it opens the keys go to its
  search, and as it closes back to where they were. A click on another of Phazite's windows meanwhile, or Phazite started
  again, brings the main window forward with the keys where they were in the card.
- Narrower than the table of contents and the list need, the table of contents hides, and **Contents** at the search's
  left lists the groups and Shortcuts in a menu (Phazite's own: VS Code hides them with nothing in their place).
- The card can't be dragged or resized by hand; neither is kept between openings. Screen readers find it as a dialog named
  Settings, and nothing behind it while it shows.
- The other dialogs (Welcome, Export, the plug-in list, About...) stay windows of their own. The Genre Guide's window is no
  dialog: it stays open beside the song, as a device's does ([getting-started.md](getting-started.md#the-genre-guide)).

## Panels and layouts

The panels are the left panel, the upper panel, the lower panel and the inspector.

- **Hide and show.** Each panel has a command whose name says what it does now ("Hide the Lower Panel", "Show the Lower
  Panel"), in the View menu, the Layout menu and the command search, and a switch in the title bar (the left panel's is
  also its activity bar icon). The lower panel's top right corner has Maximize, its own window and an X that hides it;
  the inspector has the same X at the right end of its title.
- **The centre always shows something.** Hiding the row that shows shows the other, and the upper panel stays while the
  lower one is in a window of its own.
- **Dividers.** A divider resizes the panels beside it. Dragged past half the least its panel shrinks to, it closes the
  panel; dragged back before the drag ends, the panel opens again. A closed panel opens later at the size it had. A
  double-click on a divider puts the panel beside it back at the size it starts at.
- **Maximized,** a panel fills the window between the transport bar and the status bar, one at a time. Its button, its
  command again or **Maximize the Panel in Use** (the panel with the keyboard focus) brings back the others as they
  were. Asking to see another panel (F5, F6, F7, F9, a double-click on a clip, Ctrl+F) restores them first.
- **A window of its own.** The left panel, the lower panel and the inspector can each move to their own window, on
  another monitor if there is one. Closing that window docks the panel again. A panel in its own window cannot be
  maximized, and comes back docked when Phazite opens.
- **Sizes are kept.** A panel hidden and shown again comes back at its size, and the window opens with its panels as
  they were left.
- **The window opens maximized the first time,** so that the devices' editors have the room of the whole screen (at
  1920 by 1080, room for a device's main controls and the rest side by side); un-maximized, it is 1280 by 800, centred
  on the main screen. After that it opens where it was closed, at its size, maximized if it was, as long as a screen
  there still exists; one moved to another screen while maximized opens maximized there, and goes back to a place on
  that screen. One that would open off every screen opens at 1280 by 800 on the main screen, and one larger than
  its screen, or partly off it, is fitted to it.
- **Nothing plays out of sight.** A sound the browser previews stops as the browser hides.
- **Full Screen** fills the screen with the window.
- **Layouts** arrange the panels in one step. Three ship, and they are layouts, not modes: *Beat* (the playlist, the
  piano roll and the browser), *Mix* (the mixer, the selected track's devices and the inspector) and *Full* (every panel).
- **Interface size.** Larger Interface and Smaller Interface scale everything from three quarters to twice the normal
  size.

| Key (Phazite's keymap) | Does |
| --- | --- |
| F5 | Shows the playlist |
| F9 | Shows the mixer |
| F7 | Shows the clip editor, while what is selected could have clips |
| F6 | Shows the devices |
| F8 | Opens the plug-in picker |
| Ctrl+K | Command search |
| Ctrl+F | Searches the browser |
| F10 | Opens the menus |
| Ctrl+Alt+B | Shows or hides the left panel |
| Ctrl+Alt+L | Shows or hides the lower panel |
| Ctrl+Alt+I | Shows or hides the inspector |
| Shift+F11 | Maximize the Panel in Use |
| F11 | Full Screen |
| Ctrl+=, Ctrl+-, Ctrl+0 | Larger, smaller, normal interface |

F5, F6, F7 and F9 show a view wherever it is. In the lower panel, F6, F7 and F9 hide the panel when it already shows
what they show. FL Studio's keymap shows and hides the left panel with Alt+F8 and maximizes the upper panel with F12.

## Design language

- **Typeface: Inter,** shipped as font files next to the app with its licence (SIL Open Font License 1.1), so that text
  takes the same room on every platform. Tempo, time, levels and meter readouts use its fixed-width digits, so values
  do not jitter as they change. Three weights (regular, medium, semibold) and four sizes, each a step a reader tells
  from the next (2026-12-12): small 12 (labels, page tabs, badges), body 14 (text, view tabs, buttons that fit it),
  title 17 (view titles, the display) and heading 24 (a settings group); every other size in the tokens is one of
  these, so that a size says what kind of text it is. A text sized by its box takes the largest of the four that fits
  and never goes under small, cut with an ellipsis rather than shrunk; a graph's labels are placed so that none meets
  another or leaves the graph, and one that doesn't fit is left out (the EQ's decades and gains go first). The Tuner's
  note is a display of its own: at least 72 px (`TunerTint.noteSize`), as large as its dial allows in whole steps of the
  heading's size, its octave a third as large. If the font files are missing, Phazite uses the system font.
- **Phazite's voice: Newsreader,** a serif (SIL Open Font License 1.1, its Medium at 16 pt optical size, shipped beside
  Inter), only where Phazite speaks to you rather than shows a control: the empty song's title in the playlist. One
  face for controls and one for speech keeps the two apart without a box or a colour; where its file is missing, the
  title is Inter semibold at the heading size.
- **Colour:** every colour is a named token read from the theme, never a literal in a component. The tokens are data,
  in the Design Tokens Community Group's format (`resources/design/`), made into C++ as Phazite builds; a designer
  changes them and sees each theme's colours at once in the gallery, `PhaziteGallery`
  ([../designer-guide.md](../designer-guide.md)). The **look** (Classic, Porcelain, Slate) and the **mode** (dark,
  light, high contrast) are two settings, in the settings' Appearance group and the gear's menu, Porcelain and dark at a
  first start (the owner, 2026-12-17: the look the owner liked best); each pair has a theme file of its own, but
  high contrast, which always draws the Classic way (its look's choices grey, and the chosen look comes back when it
  goes). **Mode: Follow System** takes dark or light as the operating system is set and changes
  with it. A track's, a section's and a version branch's colour is one of eight keys (orange, sky blue, bluish green,
  yellow, blue, vermilion, reddish purple, grey), saved by its word; each look draws a key in a hue of its own, from
  its theme file's `track` group, Classic's being Okabe and Ito's palette, which colour-blind users can tell apart.
  Colours from outside (a DAWproject) take the nearest key, measured in OKLab, and an export writes Classic's. A
  track's header marks its colour (a capsule down its left) and every clip on it is in its colour; the eight marks stay
  at least 10 apart in CIELAB.
- **Materials:** every surface asks one function for its material (`src/ui/theme/Materials.h`): the plate a panel
  stands on, a key, what is lit and the ink on it, a field, a lamp, a slot and a knob's body. A look changes how a
  material is drawn in that one place, never in a component, so that the three looks keep one structure. Every button
  declares what a click on it does (act, toggle, pick, open, add: `ButtonRole.h`), so that a look can draw an opener
  apart from a switch; a test walks the window for a button that declares nothing.
- **Porcelain** (2026-12-13) draws the window on a grey table (the surface mixed 7 % toward the text colour), its
  panels matte plates with corners of 12 px, shadowed in the light mode only. What changes the music is a thin flat
  tile: in the light mode a shade at its foot, in the dark none (a pixel of black there read as a hard lip under every
  key, the owner, 2026-12-16), tone alone parting it from its plate, with a crown of light along the inside of its
  upper half; a fader's thumb the same. The workspace's quiet and toolbar buttons are etched marks with no body until
  they are on, the title bar's panel switches too (their state in their picture alone, as three lit keys in the title
  bar would shout); an add is a dashed empty slot. On is a glaze in the control's colour with a rim, never a frost. A
  field takes the shade of what it sits on, or where a value is typed over a control, the panel's, so that the control
  doesn't show through it, and shows its edge only while it has the keyboard; a fader's groove the
  same shade, deeper in the light, its value part in its colour as a knob's arc; a tick box and a radio are small
  fields in the one border every look gives them; a knob has a solid body with a round cap, inside the lane its arcs
  leave. The settings' modal card is one of its plates raised over the window, its corners the plates', the panels'
  shadow round it in the light mode and tone alone in the dark, its header on the plate over a hairline. A mixer's
  strip, the master's too, is a plate within the mixer's card, in the raised surface, its corners nested in the
  card's as Apple nests corners: the card's 12 px less the strip's 2 px from the card's edge, 10 px (Slate's the same
  rule on its own cut corners, 2 px; Classic's a control's 4 px; the owner, 2026-12-17). Lamps draw as Classic's, and
  so do the shapes inside device editors. A wash, a focus ring, a key or a field in a corner of a plate
  is concentric with the plate's corner, as Apple's concentric rule has it (the owner, 2026-12-17: a tab's 4-pixel wash a
  few pixels inside the 12-pixel corner "clashes"): its corner is the plate's less its gap from the plate's edges, the
  larger gap where the two differ, so that the curves run parallel: 8 pixels for a view area's tabs, 6 for the activity
  bar's icons, 8 for the lower panel's corner buttons and 7 for a side panel's title actions and the inspector's X, every
  pill of a row the same; and the control at the end of a view area's tools, where a narrow window brings it within a few
  pixels of the card's corner, alone, as each tool is a button of its own. A panel in a window of its own is no card, and
  its pills keep their own corners. Classic's cards and Slate's cut panels, less the same gaps, come to no more than a
  control's corner, which their pills keep. Its numbers are tokens in `base.tokens.json`'s `Porcelain` group, its colours
  in its two theme files.
- **Marks:** a tick box and a radio share one edge (1 px, `checkboxBorder`; the text colour under the pointer, the
  focus colour with the keyboard's focus) and one fill; a chosen radio shows by its dot, a ticked box by its tick, and a
  disabled one is the whole control at half its alpha. The lamp is a track's arm, a round light as large as the key of
  the track's switch beside it, so that the two read as a pair (the owner, 2026-12-16, as they looked unrelated beside
  each other, and 2026-12-22). Off, a ring 1 px with the record sign's dot inside, in the ink
  of what it sits on, at 70 %: the header's ink on a track's header, else the text colour, so that it reads at least 3:1
  on a header's surface and on a selected header and strip, where a fixed grey read 1.7:1. Armed, a red disc as
  large, never on an edge of another colour (it sat on a black or white edge before). In the dark mode the disc has no
  edge at all (the owner, 2026-12-17: no border on a lit light); in the light mode it keeps an edge a pixel inside in
  its own hue, deeper, which holds its outline on the near-white of a selected header and a selected strip.
- **Words:** the text the window shows goes in the strings table (`resources/strings/`, in i18next's JSON format; moved
  area by area, as the status above says), one file an area, made into C++ as Phazite builds, so that a writer changes a
  text in one place and a sentence stays whole for a translator. Only English is written; the table is built so that
  another language could be laid over it later.
- **The dark and light themes' look** is taken from VS Code's 2026 Dark and Light themes and its Modern UI layout: each
  panel a card with rounded corners, the activity bar joined to the left panel, and its title bar, status bar, buttons,
  fields, lists, menus, command search and tooltips (the tabs and the choices are Phazite's own since 2026-12-12, below).
  VS Code's name, logo and icons are not used. What was taken and where Phazite differs:
  [../vscode-look.md](../vscode-look.md). The high-contrast theme is Phazite's own.
- **Popups on frosted glass:** menus, tooltips and the lists that drop down (the command search, the pickers) open
  inside the main window and blur what is behind them under their own colour at 80 %. They are solid in the
  high-contrast theme, where the system is set to reduce transparency, and in Phazite's other windows. An editor in a
  call-out (a modulator's) stays opaque.
- **Menus where they are asked for:** a right-click's menu opens at the pointer (JUCE moves it where it would not fit),
  on a knob, a fader, a graph's handle, a tab or a device's name alike; a menu a button drops (a menu button, More, a
  picker, Record's arrow) hangs from its button. A choice that leads to more choices is a submenu that opens under the
  pointer, as Automate and Replace are in a device's menu, never an item that opens a second menu.
- **Every on/off switch at its element's right end** (the owner, 2026-12-21): the switch (a track's, a device's, a
  chain's, a part's, a band's, a drum pad's, an FM operator's, a modulator's) is the last thing in its element's title,
  line or row head, after the name and whatever else is there; in a list the switches stand in one column at that end,
  whatever the names' lengths (a mixer slot's reduction meter goes between its name and its switch). Where a row
  narrows, the name gives way, cut short with dots, never the switch. Why the right end: the switches seen most (a
  track's, a mixer slot's, every part's title's) were there already, and a name reads first and its state after it.
- **Tabs, choices and knobs: what a click changes says how its control looks** (2026-12-12), so that a control's look
  tells what a click will do before it is clicked:
  - A **tab** changes what you see, and switches nothing on. Every tab is one drawing in three sizes (the activity
    bar's icons, a view area's tabs, a device editor's pages and parts and the other page tabs): its name or icon
    bare, with no pill or box; the one in front bright, with a 2-pixel line on the side that faces what it shows (under
    a row's names, at the activity bar's right edge and at the right of a list down a column), in the text colour, a
    band's own colour, or the accent for the editor the time line's commands act on; the others muted. The EQ's bands
    are a row of tabs, each its number on the graph's dot for it, a ring while the band is off.
  - A **choice** changes a value, so what picks one value of several is one control: its options touch in one hairline
    frame, the one in effect on a chip inset inside it, lit as a switch that is on (or in the device's colour). A
    device's modes are a choice, not tabs, though each shows a page of its own: a mode is a value of the sound, saved
    and automated. A list of options of which one is chosen (the welcome's "coming from") has round marks with a dot,
    as a square box says "any number of these".
  - A **knob's** marks each have a lane, which never touches another: from the middle out, its pointer; the device's
    own modulation (the Synth's matrix) solid on the inner disc's rim; the groove the keyboard's focus lights; the
    track and value arcs; a gap; Phazite's modulators' ring outermost, where a drag takes it. Where a ring is says
    whose it is. Only a device that has its own modulation keeps the inner lane, on every knob of it, so that a page's
    pointers are one length; a knob smaller than 32 pixels has one ring lane, which both share, and a pointer from its
    centre, so that it still reads at zero.
- **Switches:** a button that switches something on (Snap, Loop, the metronome, the computer keyboard, a mixer's Bus)
  is washed in blue in a thin blue edge while it is on, its icon and text blue (all of it yellow in the high-contrast
  theme), as VS Code's Modern themes draw a toggled option; the one chosen of the editors' tools is filled in the
  accent, as the main button is. With the keyboard's focus, a switch that is on keeps its edge inside the focus
  outline. A button's text stays on one line where the button is one line tall: squeezed a little, else cut short
  with an ellipsis.
- **Spacing:** a 4-pixel grid, standard control heights and consistent padding.
- **One on/off switch:** whatever switches on and off has the track's switch, the power symbol on a small key (the
  owner, 2026-12-20): a key, as every other toggle in each look, says it can be clicked, and the power symbol says on and
  off, as Logic's and Cubase's device switches do. On, the key is filled in the playing green made deep enough to read
  3:1 from it off and from what it sits on, a track's wash too, its symbol white in the light themes and dark in the
  dark; a track's soloed key is filled in the solo colour at its full saturation, never desaturated, with the darker of
  black and white that reads 4.5:1 on it. Off, the look's key at rest with the symbol in the surface's ink: an effect, a
  modulator, an EQ band, a part of an instrument (which dims while it is off). The key is 15 pixels where its switch is
  24 and 13 in a smaller one, its corners scaled with it, so that it stays a rounded square: a track's, in its header at
  every height of the row, its strip and the inspector (the owner, 2026-12-22: it changed size from one row to the
  next), a part's in its title row, a mixer slot's and an FM operator's. It stands `Space::xs` clear of what is round
  it, while the whole switch takes clicks. It switches a thing, a stage or a source with controls of its own, in or out
  of the sound; a mode, or what has no controls of its own, is an option: a button that says its name in a device, a
  tick box in a form, a lit icon in a toolbar (the owner, 2026-12-20). A right-click solos only among what plays side by
  side: tracks, a container's chains, drum pads and the Multiband's bands, never oscillators, operators or EQ bands; a
  clip's or a note's key, in the inspector's title, has no solo. A choice between modes stays a choice, and Off stays in
  one where it is the choice's zero. How a choice shows is the first of four questions answered yes: two options, one of
  them off, is a switch; options that each have a fixed picture of their sound are pictures, which the editor gives each
  such choice it shows, not the parameter's description (picture buttons where they fit, else a list with the pictures:
  `showAsPicturesWhereRoom()`; or that list alone: `showAsPictureList()`); a scale is buttons for two or three steps
  where they fit, else a stepped knob; any other words are buttons where they fit, else a list.
- **Scroll bars over what they scroll:** the playlist's and the piano roll's rows have a thin, see-through scroll bar
  over their right edge, shown only while there is more than fits and while the pointer is over the editor; it fades
  out 1.5 seconds after the pointer leaves. An editor that scrolls itself does not show it. Faded out, it still takes
  clicks. Time lines scroll by their overviews ([playlist.md](playlist.md#grid-zoom-and-scrolling)).
- **What is held at an edge scrolls:** something dragged to be dropped (a file from the file explorer, the browser's
  items, an effect by its name, a modulator by its grip) and held within 32 pixels of the edge of a view that scrolls
  (a sixth of a small view at most) scrolls it: the playlist, the mixer's channels and a strip's devices, the Devices
  view's column and the device it shows, a container's chains, the inspector, and a device's window. It starts slowly,
  so that what only passes over an edge on its way in moves nothing, reaches its speed in half a second, and goes the
  faster the nearer the edge: at the edge itself a view and a half a second (240 to 1500 pixels), by the display's
  frames. A view scrolls only the ways its scroll bars do, only toward something that takes what is held, and no
  further: a modulator doesn't scroll toward knobs it can't modulate, nor an effect of one strip the mixer past that
  strip. What is under the pointer after a scroll shows at once that it takes the item, and takes it as the button goes
  up. Views in views scroll from the inside out.
- **Icons:** Lucide's line icons (ISC licence), drawn in the theme's colours, with Phazite's own drawn to match. Only
  the icons in use are copied in. Each is drawn by the frame its designer drew it in, so that a small shape, a chevron,
  stays small beside a full one, and its lines are 1.45 px thick at whatever size it is drawn
  (`ui::drawIconWithin()`). The window's own buttons and a filter chip's cross, which size a glyph themselves, fill
  their boxes instead.
- **Logo:** Phazite's own drawing, a hexagonal frame shaded as three faces of a cube around a smaller cube. It keeps
  its colours in every theme. It is the app's icon, the helper program's icon, and sits at the title bar's left end.
- **Startup sound:** a short synthesized blip with echoes, about a second and a half, made as it plays (no sound files
  ship). It plays once the project has opened, at the browser's preview volume, and only through an audio output that
  opened. **Startup Sound** in the settings menu and the command search turns it off; it is on at first.
- **Motion:** none in places that redraw constantly. Where the system shows less motion, what moves by itself (a scroll
  by hand's glide, the overlay scroll bars' fade, a lesson's ring) shows where it ends at once; what follows the song
  moves as it does. JUCE's own 120 ms glide or fade of a drag-and-drop's picture as the drag ends stays: JUCE has no
  switch for it ([accessibility.md](accessibility.md)).

## Decisions

- The whole song in the centre and the selection below: the lower part of the window is for the selection in every DAW
  compared, and a view of the selected track's devices in line is what users of the newer ones praise.
- One Devices tab for a track's whole chain, not a tab each for its instrument and its effects, and no name of the
  track in it (the owner, 2026-12-04): the column lists the instrument, then the effects, and the track is lit where
  the tracks are, also while one of its devices is selected in its place.
- The mixer is a view of the upper panel by default, beside the playlist: both show every track.
- Views move between the two rows by their tabs, so that nobody is held to the default places.
- Editors' tools sit in their area's tab row, not in the transport bar: the transport bar is the song's, and the tools
  act on one editor of two that can show at once.
- The lower panel's tabs and the tab a click shows follow what is selected (the owner, 2026-12-04): a tab for a view
  with nothing to show, as a piano roll for a bus, said less than its absence, and Ableton Live's users know a click on
  a track for its devices and one on a clip for its notes. A click never opens a panel, and keys never switch tabs, so
  that neither surprises.
- The lower panel shows one track (the owner, 2026-12-17): the clip editor's and the Devices view's are always the
  same, which the tab row names once, so that the panel never edits one track's notes beside another's devices.
- An editor's settings sit in that row too, not in a column down its left (the owner, 2026-12-04): the column took a
  quarter of the notes' width, or the audio's, in the first window size, and the row had room once the devices had
  one tab.
- Automation has no tab: it is edited where it plays, under its track.
- The inspector is where one thing's settings are read and typed, a track's among them, in the mixer strip's own parts
  (2026-12-22): drawn its own way, it showed the same send, pan, output and effect differently from the strip beside it. Its
  names stand beside their controls rather than over them, as in most inspectors: a name over each field is quickest for
  filling a form in from top to bottom, but here the eye looks for one row, and the panel is half as long.
- What follows the tempo is a setting shown where the tempo changes, not a dialog at each change; a tempo lane shows
  only while the song has tempo changes.
- Notices replace dialogs for anything that asks nothing.
- The dark and light themes copy VS Code's values under its MIT notice; its name, icons and Segoe UI are not taken.
  Its tabs and its toggled options are no longer copied where they said less than Phazite's rule of tabs, choices and
  knobs (2026-12-12): a tab joined to its view on a box of its own and a button chosen in a row looked alike.
- Three looks on this one structure (the owner, 2026-12-12): Classic, today's colours, corners and outlines;
  Porcelain; and Slate. The structure (what is a tab, a choice, a knob's lanes, the four text sizes, one display) is
  shared, and a look changes only materials: colours, corners, edges and light. The look and the mode are two
  settings, so that each look has its dark and its light; high contrast is Classic's alone, as the most contrast is
  one drawing, not a style.
- Slate (the owner, 2026-12-13) is the frame and panels as slate: cool, matte, cut square (corners of 4 px), parted by
  scored lines, with no shadows; the shapes a device's editor paints itself (a graph's well and its ranges, a pad, a
  meter, a badge) cut squarer than Classic rounds them, their corners half its (`Slate::shapeCut`). What changes the
  music is a stone key; the workspace's tools are engraved marks; an add is a slot in fern dashes, at the weight of
  Classic's slot outline and full fern under the pointer, as fifteen slots at full strength were the loudest thing in
  the mixer. What is on is lit from within: its face tinted and rimmed in amber (a darker ochre in light, where ochre on
  its tint read 2.6:1), its legend in amber's ink. In dark only, a lit face blooms and a lamp glows, each inside its
  control's bounds and fading out before its edge, never the only sign: the trial's glow was cut square at its control's
  edge, and some lit items were too flat to read as chosen. The transport bar's display is a warmed bed with amber
  digits; fern marks what plays (the lamps). The playlist's grid lines fade by one ratio (0.76) from bar to beat to
  step, as a fern's leaflets do; no fern is drawn. A chosen radio shows by its dot alone, as in every look.
- Every control that is on differs from itself off by at least 3:1 on painted pixels, in Classic, Porcelain and Slate,
  dark and light (2026-12-13; WCAG 2.2's 1.4.11, measured by `tests/MaterialsTests.cpp`). Classic's dark switches and
  set filter chips fell short with an edge in the accent, and take the focus colour, the blue a switch's wash is made
  of, as Dark Modern edges a toggled option in its wash's blue. High contrast fills what is on in its yellow with black
  ink (a switch, a chosen option, a set filter chip), as its chosen tool is filled, where a wash of yellow edged in
  yellow read 1.4:1 from white. A focus line that would lie where a control's own line is at rest is 2 px wide (an
  empty slot's, a set filter chip's edge inside the outline), so that every focus reads 3:1 too. Porcelain draws no
  frost and no round lamps: the approved trial pictures show neither, and its glaze with a rim reaches 3:1 alone.
  Slate's lit face reaches 3:1 by its rim, with its glows left out of the test.
- A track's colour is saved as one of eight keys, not as a colour: a user picks one of eight, and each look owns its
  hues, so a song opened in another look keeps which colour each track is.
- Popups open inside the main window, so that they can blur what is behind them.

## Not built

- Phazite's title bar beside macOS's window buttons: Planned ([above](#the-title-bar-on-macos)).
- Tap tempo and tempo detection from audio: Planned, after version 1.
- Layouts saved by the user: Planned.
- Reading the system's reduced-motion setting on Linux: Planned.
- A declarative layout tool for dialogs: Declined unless dialogs become a bottleneck.
- An account's icon at the activity bar's foot, above the gear: Planned, with the first thing an account does (the
  online platform, after version 1); until then the gear is alone there.

## In the code

- `src/ui/shell/AppShell.h`: the window's content, its views and its bars; `ShellLayout.h`: its panels laid out, which
  show and where each view is, kept in the settings, and the commands that change them.
- `src/ui/shell/TitleBar.h`, `TopBar.h`, `StatusBar.h`, `HintBar.h`, `ActivityBar.h`.
- `src/ui/theme/LookAndFeelWindows.cpp`, `WindowButton.h`: the other windows' title bar and the questions' boxes, drawn;
  `src/ui/components/WindowFrame.h`: what a window's frame does where; `LinuxWindow.h`: what a window asks of a window
  manager, and `src/ui/theme/WindowHints.h` what it tells it.
- `src/ui/shell/Panels.h`: the two rows of areas and the views that move between them.
- `src/ui/shell/PanelLayout.h`: which panels show, their sizes, the dividers and the lower panel's buttons.
- `src/ui/shell/TempoStretchPanel.h`, `src/ui/playlist/TempoLane.h`, `src/model/transport/TempoModel.h`,
  `src/engine/core/TempoMap.h`: the tempo.
- `src/ui/shell/Notices.h` (with `ProjectNotices`, what the open project tells in them), `NoticeCard.h`, `DeviceNotices.h`.
- `src/ui/project/ProjectView.h`, `src/ui/versions/VersionsView.h`, `src/ui/browser/Browser.h`: the left panel's views.
- `src/ui/mixer/Inspector.h`, `InspectorPage.h`, `InspectorTrackPage.h`, `InspectorPages.h`.
- `src/ui/components/ToolRow.h`, `PowerSwitch.h`, `ScrollBarFade.h`, `EdgeHold.h` (how what is held at an edge scrolls);
  `src/ui/input/DropScroll.h` (that, in every view that scrolls; the playlist scrolls itself).
- `resources/design/*.tokens.json` (the tokens), `cmake/DesignTokens.cmake` (made into C++), `src/ui/theme/DesignTokens.h`,
  `ThemeFile.h`, `LookAndFeel.h`, `Materials.h` (the materials), `ButtonRole.h` (a button's role and intent), `TrackHue.h`
  (a track colour's hue in a look), `Popups.h`, `Icons.h`; `src/model/base/TrackColours.h` (the eight keys);
  `src/gallery/` (the gallery); `resources/logo/phazite.svg`;
  `src/player/engine/StartupSound.h`.
- `resources/strings/en/*.json` (the strings table), `cmake/Strings.cmake` (made into C++), `src/text/Text.h`.
- `src/services/Settings.h`: the keys that keep the theme, the panels' layout and the views' places.
- `src/ui/shell/SettingsPanel.h`: the Settings, every preference on one page as VS Code's Settings editor lays out its own
  (a search with its count, Clear and Filter's @modified, the groups' contents beside a sash, a row for each setting with
  its modified line and Reset Setting; Shortcuts a page of its own), each bound to what the menus switch so that both show
  the same ([vscode-look.md](../vscode-look.md)). Settings that are window state, remembered folders or lists (the
  browser's, the export window's last choices) have no row.
- `src/ui/components/ModalCard.h`, `AppShell::showModal()`: the card over the window the settings show in;
  `src/ui/input/InputGate.h`: the commands whose keys run over it.
