# Plug-in hosting and stability

*Design section 19.*

Phazite hosts third-party plug-ins in helper processes, never in its own. A plug-in that crashes or hangs takes its
helper with it, and Phazite, the song and the other plug-ins go on.

## Status

| Feature | State | Note |
| --- | --- | --- |
| VST3 plug-ins, instruments and effects | Built | Windows and Linux |
| Every plug-in in a helper process | Built | The only way Phazite hosts plug-ins |
| Scanning in a helper, a file at a time, with a time limit | Built | |
| A crashed or hung plug-in shown as "Crashed", and reloaded | Built | |
| A plug-in that crashes as it loads kept off | Built | |
| Open with Plug-ins Off, after a crash of Phazite's | Built | |
| A plug-in's own window inside Phazite's | Built | |
| Parameters named by the plug-in's own IDs | Built | |
| A plug-in's state kept as its `.vstpreset` | Built | Not yet tried by a person with a preset going to another DAW and back |
| Notes ended on Stop, whatever the plug-in takes | Built | On every MIDI channel it was given a note on |
| Each MIDI message on its channel; a program change sets the plug-in's program as the song's | Built | |
| A plug-in that fails during an export, freeze or bounce fails it | Built | |
| Plug-ins opened, added, reloaded, saved and closed without the window waiting for them | Built | |
| Stores, preparing, plug-in windows opened and closed, and values' texts without the window waiting | Built | Linux's window closing not yet tried on a Linux desktop |
| What a plug-in tells checked where it comes in: no value that is no number, no text of any length | Built | |
| A slow plug-in waited for in a render, named after 5 seconds, with Cancel | Built | |
| A plug-in's window as large as the plug-in at any Interface Size | Built | |
| A choice of how plug-ins share helpers | Declined | One helper for each plug-in file measured cheap enough |
| Containing a hostile plug-in | Declined | The sandbox is for crashes and hangs |
| The files a plug-in loads by itself kept with the project | Declined | Nothing outside the plug-in knows them |
| Audio Units on macOS | Planned | After v1, item 11 |
| CLAP | Planned | After v1, item 1 |
| LV2 on Linux | Planned | No roadmap step |

## Formats

- Phazite hosts VST3 plug-ins, on Windows and Linux.
- Audio Units come with macOS.
- CLAP comes after v1. JUCE doesn't host CLAP, so the helper program needs a plug-in format of its own for it, built
  on the MIT-licensed CLAP SDK.
- The device list offers Phazite's own devices and the plug-ins that scanning found ([devices.md](devices.md)).

## Scanning

**Scan for Plug-ins** (`options.scanPlugins`, in the settings' menu at the activity bar's foot) finds the plug-ins.

- Plug-ins are scanned in the helper program, a file at a time. The helper loads the plug-in's code to find what the
  file holds, so one that crashes or hangs as it is scanned takes only the helper with it. Phazite's own process
  loads no plug-in.
- Each file has 60 seconds. One that takes longer is left out, its helper ended, and later scans skip it.
- A crash is tried once more with a fresh helper, in case the plug-in scanned before it was to blame.
- A scan that is cancelled ends the helper at once and blocks nothing.
- The settings keep the list of plug-ins found.

## Helpers

- The helper program is `PhaziteHost`, next to the app.
- **One helper for each plug-in file.** Every instance of a plug-in is in that plug-in's helper, each with an audio
  thread of its own. The helper starts as the plug-in's first instance opens and quits as its last goes; nothing waits
  for it to quit: it is asked to, on a thread of Phazite's beside the others that go, and ended a second later if it
  hasn't.
- Phazite starts a helper with the name of a pipe of its own, and checks that the helper speaks the same version of
  their protocol. Each request to it is answered within a time limit or not at all.
- **A block is one round trip through shared memory.** Phazite's engine hands the helper the block: its audio, its
  sidechain, its MIDI, its parameters' changes at their samples, and where the song is. The helper's thread plays it
  in place and answers. Both sides are real-time safe.
- **Each block has a deadline of its own length in real time,** a millisecond at least (a part of a block the engine
  cuts short at a loop's end has a round trip's time), so a plug-in that is slow makes its own blocks late and never
  the song's. A block the helper has not answered in time is silent: an effect's sound fades out over 5 milliseconds
  (its input, as late as the plug-in would have played it), an instrument's stops, and the plug-in's sound fades in
  again as it plays again. An effect is not passed through dry: a limiter or a fully wet reverb passed dry is worse
  than a gap. The notes of a block that could not be handed over go with the next that is, so that no note that ended
  sounds on.
- **A block that comes while the plug-in is being set** (given a state or a program, or switched to or from playing
  offline, on the helper's message thread, under the plug-in's lock) waits for it half the block's length at most, which a
  quick preset is set within (so that auditioning presets as the song plays doesn't cut the sound), and is then answered as
  one it didn't play, rather than kept until that is done: silent as a late block is, its notes and the values its parameters' changes left them at going
  with the next block it plays, and no hang counted. A sampler that reads its library as it is given a state plays again once it has. A render's block waits for it.
- Phazite reads back only what it handed over (the block's channels and samples), never what the helper's side of the
  shared memory says: a block that says otherwise is as one the helper did not play.
- A plug-in's switch is a switch: a parameter of two steps, as JUCE's VST3 host tells a VST3's switch, with the
  plug-in's own texts for its two values. Phazite describes it as its own switches are (on or off), so that the Devices
  view's key controls show it as a switch that says the plug-in's word for its value now, and its lane steps between
  the two; its texts stay the plug-in's, and the song holds its value from 0 to 1, as any of a plug-in's.
- The helper plays a block in pieces between its parameters' changes, so automation and modulation land on their
  samples, and gives the plug-in a playhead with the song's place, time signature and bar.

## Crashes and hangs

- **A crash:** a thread of Phazite's waits on each helper's process, which Phazite starts and holds itself. The moment
  the helper goes, its plug-in's instances are crashed, and nothing else is.
- **A hang:** a helper whose message thread has not answered its heartbeat for 10 seconds, or whose audio thread has
  kept a block for 5 seconds, is ended, and its instances are crashed as a crashed helper's are. Nothing of Phazite's
  waits for it. While a plug-in is given a state or a program, its helper's message thread isn't taken for hung for not
  answering, for up to a minute (as long as a plug-in may take to load) from when the helper starts on that state: the
  helper sets what it is given in turn, so states given at once to several plug-ins in one helper each have their minute;
  past that, the heartbeat's 10 seconds later, it is.
- **What shows:** the plug-in's slot reads "*name* - Crashed" in the danger colour. It plays nothing: an effect's
  sound fades out, as for a late block.
- **Reloading:** a click on the slot, or **Reload** in its menu, opens the plug-in again in a new helper with the
  state the song holds for it: the state it was last given or last asked for. It reloads in the background, as a
  project's plug-ins load: its slot reads "*name* - Loading" meanwhile, it stays silent, and one that doesn't reload says
  why once it is done. Its window makes its editor again. Where another version of it was installed while the project was
  open, that version opens, with its parameters found by their own IDs, as when the project is opened again.
- **A plug-in that crashes its helper as it loads stays off,** at the next start too, until it is reloaded by hand,
  so that it can't take time from every project that holds it. The settings keep that list.
- **A missing plug-in** (not installed on this computer) stays in the song as it was saved, silent, until scanning
  finds it.
- **A plug-in that didn't load** for another reason (its helper didn't start, or it took longer than its time limit)
  isn't missing: its slot reads "*name* - Didn't Load" in the danger colour, as a crashed one's does, with why in its
  hint, and a click or **Reload** loads it again from the song, as for a crashed one. The Project view lists it to reload,
  never among the plug-ins not installed.
- **Nothing is left behind by a crash of Phazite's own:** on Windows the helpers are in a job of Phazite's, from
  before they run, that ends them as Phazite ends, however it ends (what a plug-in starts, such as a browser for its manual or a licence manager,
  is left out of the job and lives on, as it would beside a plug-in in any host); on Linux and macOS each helper watches for
  Phazite to go and ends a second after, if the pipe's loss hasn't quit it by then (its message thread may be a plug-in's
  hostage). A channel's shared memory goes with its last user: Windows keeps a mapping only while a process has it, and
  on Linux and macOS Phazite unlinks its name as soon as the helper has opened it.
- **A crash of Phazite's own:** if Phazite did not close properly, the next start asks before it opens the project
  that was open: **Open**, **Open with Plug-ins Off**, or **Start a New Project**. With its plug-ins off, the
  project's plug-ins stay as they were saved, unloaded and silent; opening the project again turns them on.
- Autosave and Auto Save keep the song itself ([projects-saving-export.md](projects-saving-export.md)).

## Opening, saving and closing

Phazite's window never waits for a plug-in as a project opens, saves or closes, as a plug-in is added, reloaded or its
window opens, or as its values' texts are written and read, as most DAWs' windows do.

- **Opening:** the plug-ins of a project that opens load in the background, one at a time in each helper and the
  helpers beside each other, each plug-in's time limit counted from when its own load begins; one whose state leaves
  another program than the song's is then set to the song's program and given its state again, the two within one
  minute together, not a minute each. The song is there at once, and plays and edits meanwhile; each plug-in comes in
  as it is ready, its sound fading in over 5 milliseconds. The Project view lists each as "loading" until it has, and
  its slot reads "*name* - Loading". A plug-in added, one the song gets back (an undo, a redo), one scanning finds and
  one reloaded load in the background in the same way, whenever they come; what the song gives it meanwhile (a preset's
  state, an undo's) is what it comes in with. One that a closed project or an undo no longer holds is abandoned before
  it opens, or closed as soon as it has.
- **What is heard while a project loads:** a plug-in still loading is silent in its place, as a late or crashed one is:
  an instrument plays nothing, and an effect silences what passes through it (an effect that can't play is silent, never
  dry), so the strip it is on is silent until it has loaded (on the master, the whole song: right for a limiter). A
  plug-in that isn't installed on this computer is left out, as it always is.
- **A helper that crashes as a plug-in loads** marks that plug-in as one that crashes as it loads; another plug-in that
  was in the same helper, or loading in it, is tried once more in a fresh helper first.
- **Renders:** an export, a freeze or a bounce started while plug-ins still load fails at its start, naming them ("*name*
  is still loading. Render again once the project's plug-ins have loaded."), one the song got a moment before included. A
  render of a song no session plays (an older version's bounce, a DAWproject of an old version) opens its own plug-ins in
  the background the same way, and begins once they are in.
- **Saving:** a save asks every plug-in for its state at once, and writes once all have answered, or once a plug-in has
  taken 10 seconds; one that hasn't answered keeps the state it last gave, and a notice names it, as it does one that
  crashed before it gave its latest settings. The save is never lost over one plug-in. A save or a close that waits more
  than a second shows the progress window, "Waiting for the settings of *name*", whose Cancel goes on without the
  plug-ins still to answer, as if their time were up; a close's save takes the states its wait gathered rather than
  asking again. Auto Save and the autosave ask only the plug-ins whose state may have changed since they last gave it: a
  value or a program set, by Phazite, in the plug-in's window or by MIDI, its settings said to have changed (a VST3's
  `setDirty()`), or its window open since (a plug-in needn't say what its window changes, a sample loaded say); and they
  ask again one that didn't answer the last time.
- **Commands that read the plug-ins' states** (Save Version, a branch switched to, discard, restore, merge
  and cancel merge, a snapshot restored, Save As, DAWproject export; Delete and Duplicate of tracks that hold a plug-in
  or a drum sampler's pad tracks, grouping devices among which one is and ungrouping a container or a folder that
  holds one, but not of notes, clips or a time range) run
  once the plug-ins that said they changed have given their states, as a save does. So do the other ways in to the same
  (`ProjectContext::withPluginStates()`, the one gate the registry's commands go through too): a preset loaded into a
  device or saved, from the browser's menus, a plug-in's window or a track dropped into the browser; a chain duplicated
  in a container; a plug-in removed or replaced from its slot's menu, an instrument plug-in replaced from the instruments'
  menu or put into an instrument container, a chain that holds a plug-in removed, a plug-in moved into another chain; a line's Discard Changes in the Versions view; a branch merged from the branch picker; a DAWproject imported as a
  branch. A wait of more than a second shows the progress window, "Waiting for the settings of *name*", with **Go On
  Without Them** (the command runs with what each plug-in gave last) and **Cancel** (the command is dropped, changing
  nothing; Escape is Cancel). Meanwhile no other command that changes the song runs, and the window takes no input (a
  modal component of the session's own, never shown, until the wait is over or the progress window takes over), so no
  drag changes the song under it; a key let go meanwhile is told to the window as the wait ends, so that neither a
  shortcut nor a note of the computer keyboard is taken for still held. A command says so with `needsPluginStates`, or
  `readsPluginStates` for one that asks what is selected as it runs; a macro asks once before it starts. A preset's
  Swap in the browser needs none: it swaps only Phazite's own devices.
- **Other stores** (a drag that copies, a device's own buttons, Auto Save's snapshot, a plug-in's window closed) wait for
  no plug-in: each writes the state a plug-in gave last, and asks those that said they changed, whose answers are
  written in as they come (into the device an undo brings back, if it was taken away, unless the instance playing it
  now changed since it opened); an answer to an ask from before the plug-in's last change (one still out as it stored)
  isn't taken for its state, and the plug-in is asked again; the versions count a plug-in's reports only as far as the
  state they hold has them, so a late answer shows as a change since the last version. So that what a plug-in gave last is its own, one that says it changed is
  asked for its state once it has been quiet for a quarter of a second, or a second after its first change at the
  latest as changes go on, and no sooner after the last ask than ten times as long as that answer took (a 20 MB state
  measured 48 ms an answer, 7 ms of it the message thread's copy).
- **A state the song gives a plug-in** (a preset, its Undo, a version) sets every value by hand, those that automation
  or modulation moves too. A state and the values set by hand over it are the plug-in's settings together: the song's
  values go in the step that gives the state, and its Undo brings back the state from before with exactly the values it
  had, whatever a save stored of them since. The plug-in is given it once, a preset's program with it. The helper tells
  the values the state set: of what the engine moves, whatever the plug-in tells, since JUCE's VST3 host tells no value
  that automation has the plug-in at already. The states, the programs and the values set by hand that a helper is given
  have one count, and each value and each program it tells says how far the count was. A value told before the one set
  by hand last is older and isn't taken, nor is a program told before the one given last. The helper also says which of
  what it tells the plug-in told as it took a state or a program: that is no change of the plug-in's own, nor an unsaved
  one where a version opened or Back to Now gave it. What a state or a program sets begins no automation, in Latch or
  Write either; automation being written of the parameter already takes it in.
- **A plug-in reloaded after a crash** opens from the state it gave last, the user's latest settings. Then it gets what
  the song set of it since it crashed: a value set by hand, a preset, an undo's values and program. What automation or
  modulation moves keeps the song's value set by hand, as the plug-in's state has it where it was moved to, unless a
  state the song gave it since the crash sets that too. If it crashes again within 5 seconds of a reload, the next
  reload opens it from what the project holds, and says so, keeping its own state aside: the reload after that tries its
  own again, and a reload that fails keeps it as it was.
- **A sample rate or a block size changed:** a plug-in's channel for it is asked of its helper without waiting; the
  engine skips the plug-in (silent) until it has come, and a render waits for it, failing if the helper refused it.
- **Closing:** a project's plug-ins are let go of at once; each helper quits on its own, without anything waiting for it.
  Windows ending its session (a shutdown or a sign-out) while a close waits for the plug-ins' settings goes on without
  those still to answer, so that the save question comes before Windows ends Phazite; while a command waits for them,
  the close starts once the command has run or been dropped. A program that asks Phazite to close (the installer's
  update, through Windows' Restart Manager) ends no session: Phazite quits as it would from its own menu, and a close
  the user cancels leaves it as it was.

## The MIDI a plug-in gets

- **Each message on its MIDI channel,** as the song or the MIDI input has it: notes, controllers, the bend, a note's
  and the channel's pressure, and program changes (Phazite's slide notes are left out, and a portamento note is a
  plain note). Phazite's own instruments take every channel as one: their runner hands one a note's end only where no
  other channel still holds the pitch. A plug-in with several parts plays each channel's on its part.
- **What a VST3 gets of it,** through JUCE's VST3 host: notes as note events; a controller, the bend and the channel's
  pressure only as changes of the parameters the plug-in maps them to (its MIDI mapping), one it doesn't map not at all;
  a program change as a legacy MIDI event, which few plug-ins read. A VST3 built with JUCE maps every controller, the
  bend and the pressure to parameters of its own by default, and turns them and a legacy program change back into MIDI
  messages, so it gets a program change twice: as the message, and as its program, which the helper sets to the same.
- **A program change selects a plug-in's program.** The plug-in gets the message on its channel, and its helper also
  sets its program to that number if it has programs (more than one) and the number is one of them, whatever the
  message's channel: a VST3's programs are a parameter of its own. The helper's audio thread leaves the program asked
  for (the latest wins), and its message thread sets it at its next tick; in a render (an export, a freeze, a bounce), a
  block that holds a program change waits for its message thread to have set it, so that the program plays from the
  start of that block, the same in every render. A program set so is the song's own choice, as one Phazite sets is:
  Phazite is told the program (`programPlayed`) with the values the plug-in says its parameters took as it was set,
  which Phazite takes in as the song's own (what its controls show and what plays), and neither is an unsaved change, an
  undo step or a touch of a parameter. The state it gave last is older then, and it is asked for it again once it is
  quiet, as after a change of its own, so that a copy of its track or a preset saved then has the program's settings.
  The song's program (`pluginProgram`) stays as it was until the next save stores the one the plug-in is on, which the
  versions then show as changed, and so do the song's values set by hand, which the save stores as the program left
  them. A freeze stores both as it ends, so that the save doesn't take them for a change of the frozen track. While the
  plug-in loads a program the song set, it is silent, as when Phazite sets its program. An Undo that sets the device's
  stored program or state back puts the plug-in on the stored program, whatever the song had set. Program changes are
  chased where playback starts or jumps, and where a version opened, or Now again, takes the playing song's place, but
  only where they differ from the program sent last to that instrument on their channel ([engine.md](engine.md));
  another instrument in its place, or a plug-in loaded again after a crash, has been sent none, nor has one whose
  program changed otherwise since (in its own window, by a preset, Undo or Redo, a state given), which the next chase
  puts back on the song's program for that place. The program the song played, which the helper tells back as the song's
  (`programPlayed`), is no such change: told apart from a change of the plug-in's own by its message, it makes nothing
  be sent again.
- What the plug-in tells of its parameters later, of its own accord (a JUCE plug-in's restart a moment after its
  program changed), is told as its own change, as it is for a program set by hand.

## Stop ends every note

The helper keeps which notes it gave a plug-in that have not ended, on each MIDI channel. Where every note is to end
(as playback stops or jumps, and on a reset), Phazite sends "all notes off" on the first channel and on each channel
it gave the plug-in a note on, and the helper ends each note it gave there with a note-off of its own. A plug-in need
not take the "all notes off" and "all sound off" controllers, and a note-off it always takes. A clip's own "all notes
off" on a channel ends that channel's notes alone.

## Renders

An export, a freeze or a bounce waits for a plug-in instead of skipping its block (a block of live playback the
plug-in is still on too), so the file holds what the plug-in plays. Plug-ins are told that they play offline (JUCE's
`setNonRealtime()`, a VST3's process mode) before the render's first block, so that one that streams from disk or
loads in the background has what it plays in time. As the render gives them back, finished or cancelled, they are told
that they play live again, so that the first live block doesn't wait for the switch. One that is still on a cancelled
render's block is told only once it has given that back, as it plays the block offline to its end. A helper answers
that it is done only once it has told what the plug-in changed of its own until then, which ends the loan of a frozen
track's plug-in that an export of a part played again
([projects-saving-export.md](projects-saving-export.md#a-part-of-the-song)). The next render begins when every plug-in
has come back from the one before. Otherwise it would play one as that left it, and one told in its middle that it
plays live would be prepared anew there. A render waits for a plug-in that keeps a block for as long as it takes, as
REAPER and Bitwig do, since it may only be slow: once it has waited as long as a hang takes live (5 seconds), or as
long to begin, its window's progress bar names the plug-in ("Waiting for *name* (12 s)"), and its Cancel is the user's
answer. The render never keeps Phazite's window: it waits on a thread of its own, a little at a time, and Cancel or
closing the project ends the wait at once. A plug-in whose helper goes while the song renders fails the render, which
names the plug-in ("*name* crashed while Phazite rendered. Reload the plug-in, then render again."); one that had
crashed before fails it at its start ("*name* has crashed. Reload the plug-in, then render again."), unless it is
switched off, as it isn't heard then. Nothing is written. Cancelling a render does not wait for a plug-in, not even
one to be prepared for the engine's rate again while it keeps the render's block: its channel waits for the block (the
engine skips its blocks meanwhile), and a plug-in that keeps it as long as a hang takes is ended. Where the block waits
for settings that the helper still gives, to this plug-in or to another one in it, that time begins once they are
given. A render prepares a plug-in for its own rate, kept apart from the rate it plays at live: one prepared for live
playback while renders hold it keeps their rate to the end of the last, and is prepared for the live rate as the last
of them lets go of it. A crashed plug-in keeps the rate it plays at live, never a render's, which its reload opens it
at.

While the open song renders, the render has the song's plug-ins, and playback stops. A song rendered beside the open
one (an older version's bounce) gets plug-in instances of its own.

## Parameters and state

- **Stable parameter identity:** the song names every plug-in parameter it refers to (its automation, what
  modulates it, its value set by hand, its automation lane) by the plug-in's own ID for it, never by its index. A
  plug-in update that reorders its parameters can't move saved automation onto another. The helper finds each
  parameter by that ID.
- **Automation and modulation** move a plug-in's parameters on Phazite's engine as they move its own devices': the
  block goes to the helper with their values on each control point
  ([automation-and-modulation.md](automation-and-modulation.md)).
- **A plug-in's own state** (its settings, program and channel layout) is stored into the song before the song is
  saved or copied. It is outside the undo history, and a change made in the plug-in's window counts as an unsaved
  change. A VST3's state is kept as the format's own preset file, a `.vstpreset`.
- **A meter a plug-in has as a parameter** (a gain-reduction meter: a parameter that can't be automated, which the plug-in
  tells as it plays) changes nothing of the song: it isn't a value set by hand, nor an unsaved change.
- **Latency** that a plug-in reports goes into the song's delay compensation ([engine.md](engine.md)).
- **A value's text and a value typed** are asked of the helper without waiting: a value's text the plug-in wrote before
  shows at once, else the value as a number until the answer comes (never another value's text), one value of a parameter
  asked at a time, the newest asked for meanwhile next. A value typed is read by the plug-in while the window takes no
  input (the window's one hold, as for work that waits: play and stop still pass), for as long as that takes while its
  helper lives, the field showing what was typed meanwhile; after a second a progress window says Phazite waits for the
  plug-in, and Escape or its Cancel stops waiting (the value dropped, the old text shown again, a late answer
  dropped too). Phazite never sets a number the plug-in didn't give. The value is set only if the song's history
  hasn't moved meanwhile (an undo, a redo, another step) and the parameter is still there, and dropped otherwise, or if
  its plug-in or its helper has gone; what changes the song as it plays (automation written, a take recorded) leaves it
  alone.
- **What a plug-in tells is checked where it comes in:** a value that is no number (NaN, an infinity) is no change, a
  value past either end is at that end, every text (a name, a label, a program's name, a value's text) is 256 characters
  at most (an ID 128, each once: the first of IDs then the same keeps it, a later one is named by its order among them,
  "gain#2", as are one with none, "#1", and one named as the engine's mix, "mix#2"), an editor's side 16,384 pixels at
  most, a program one of its programs, a message that doesn't read whole dropped (never read as zeros), a count never
  more than its message holds (a scan's 8,192 plug-ins from a file at most, what is past that said
  in the plug-in list's window), the values and gestures a helper tells between two turns of the message loop the last
  of each parameter (a gesture begun and ended meanwhile begins and ends, each begin paired with its end), its editor's
  keys a thousand at most. Its process is known by what Phazite started, never by what the helper tells. A plug-in may
  tell nonsense; nothing past the helper's messages sees it.

## Plug-in windows

A plug-in's editor is a window of its helper's, shown inside a window of Phazite's, which the helper places over it
again as it moves or is resized. It is as large on the screen as the plug-in makes it, whatever the Interface Size, and
fitted again as that changes. Phazite never calls into the helper's window, so a helper that hangs can't hang
Phazite's window. The window opens once the helper has made the editor, which it is asked for without waiting (and once
the plug-in has loaded, if it still loads), for as long as the helper lives (a big editor may take long; after 30 seconds a
helper whose message thread doesn't answer is taken for hung); meanwhile the device's window button shows it opening, and
says so after a few seconds; a second click stops waiting (an editor that comes then is dropped, and the next click asks
again), and closing it or deleting the device drops it. An editor
made for an instance the song no longer has (an undo replaced it meanwhile) is dropped, and the instance there now asked.
An open window whose device comes back as another instance (a version brought back, Discard, a branch switched to in
place) stays, saying the plug-in loads, and shows its editor once it is in. The helper's window sits in a window of Phazite's own (a
socket) and tells Phazite's window nothing of what happens in it; as the plug-in's window closes, the socket is taken
out of Phazite's window, hidden, and the helper is asked to close its editor without anything waiting, the socket going
once the helper's window has left it. A window destroyed with a child of another process's in it waits for that
process's thread on Windows, which kept Phazite 2 seconds at every close, and as long as a hung helper lived; on Linux
the close waited up to 2 seconds for the helper to take its window out, which Linux's socket, an X window of Phazite's
own, makes needless: it is taken out of Phazite's window as soon as the editor stops showing, and goes only once the
helper's window has left it or the helper has gone (without a display to make one with, the close waits as before). The
keys Phazite takes over a plug-in window (play, stop, Record Again, the computer keyboard) are handed back by the helper,
unless **Send All Keys to the Plug-in** is on for that plug-in ([commands-keys-help.md](commands-keys-help.md)): the helper
is told each in every form a key of the layout in use comes in that Phazite's own window matches it by (AZERTY's & key for a
shortcut on 1), again as another layout is switched to, and on Windows by its place (its scan code) too, Shift forms
included: the helper matches a key that has a place by its place alone and hands it back by it, whatever its own
thread's layout, so that a key it took always means to Phazite what Phazite asked for.

## Decisions

- Every plug-in runs in a helper, always. One plug-in must not be able to close Phazite and lose the song, and a
  round trip to a helper measured cheap enough to make it the only way ([../performance.md](../performance.md)).
- One helper for each plug-in file, rather than one for all or one for each instance: a crash takes one plug-in's
  instances, and memory stays reasonable. There is no setting for it.
- The sandbox exists to survive crashes and hangs. It does not contain a hostile plug-in: a helper runs with the
  user's rights, and a plug-in the user installs is trusted as any program they install is.
- A hung helper is ended rather than waited for, after 10 seconds without an answer or 5 seconds on one block, while
  it plays live. A render waits on, naming the plug-in, until the user cancels it: no limit of a render's, nor a
  setting, can tell a slow plug-in from a hung one (2026-11-15, known bug 42).
- A plug-in that crashed as it loaded stays off until the user reloads it, rather than being tried at every start.
- A render fails, naming the plug-in, rather than writing a file with a silent part.
- A late, busy or crashed effect fades to silence rather than passing its input through dry (the owner, 2026-11-14).
- The helper ends notes with note-offs of its own, because plug-ins need not obey "all notes off".
- Parameters are named by the plug-in's IDs, not their order.
- Scanning has a time limit for each file, so that one plug-in can't stall the scan.

## Not built

- Audio Units on macOS: Planned, after v1.
- CLAP: Planned, after v1.
- LV2 on Linux: Planned.
- A choice of how plug-ins share helpers (all together, by vendor, one each): Declined.
- A sandbox that limits what a plug-in may do on the computer: Declined.
- The files a plug-in loads by itself (its own samples and presets) kept with the project: Declined, as nothing
  outside the plug-in knows them.

## In the code

- `src/player/plugins/internal/PluginHost.h`: the host that starts a helper for each plug-in file, the reload, the
  plug-ins kept off, `setLoadsPlugins()`.
- `src/player/plugins/internal/PluginInstances.h`: a song's plug-ins, each by its device's ID, and their status;
  `src/model/plugins/internal/LoadedPlugins.h`: what editing asks of them, with an answer for a song that nobody plays.
- `src/player/plugins/internal/HostedPlugin.h`, `SandboxedProcessor.h`: an instance, and what the engine plays
  of it, with its deadline and its failure in a render.
- `src/player/engine/internal/PluginScanner.h`: the scan (`pluginScanSecondsEach`).
- `src/sandbox/core/`: `SharedMemory.h`, `BlockChannel.h`, `Messages.h`, `Protocol.h` (each message's fields, listed
  once), `PluginInfo.h`, `Vst3State.h`.
- `src/sandbox/client/Helper.h` (a helper process, its time limits and the hang limits), `RemoteInstance.h`.
- `src/host/core/Host.h`, `Instance.h`, `Editor.h`; `src/host/app/`: the helper program's `main` and its formats.
- `src/app/PluginWindow.h`, `src/app/SandboxedEditor.h`: a plug-in's window.
- `src/model/devices/internal/Parameters.h`, `src/model/base/ParameterRef.h`: parameters by reference.
- Tests: `tests/SandboxTests.cpp`, `tests/SandboxedPluginTests.cpp`, `tests/PluginParametersTests.cpp`,
  `tests/PluginWindowTests.cpp`, `tests/Vst3StateTests.cpp`, `tests/Vst3PluginTests.cpp` (the tests' real VST3s: MIDI
  channels, the bend, programs); the stand-in plug-ins are in `tests/host/`.
- [../juce-workarounds.md](../juce-workarounds.md) lists where the hosting works around JUCE.

VST is a registered trademark of Steinberg Media Technologies GmbH.
