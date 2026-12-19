# Hand checks

Every check that only a person at the PC can do: something to hear, to see on a real screen, or to try with hardware
or another program. Phazite's tests cover what each row describes, but a test cannot listen, plug in a keyboard or
read the screen aloud.

**How to use this page.** Do a row's steps in a build of the current `main` (`windows-profile`, as the
[README](../README.md#try-it) builds it). If it does what "Proves" says, write your name and the date in "Checked on".
If it does not, leave the cell empty and add the bug to [known-bugs.md](known-bugs.md) or open an issue. "Checked by
the owner" marks what the owner tried before this page existed, with no date recorded. A row is checked again when the
code under it changes much.

Stage 3 of the [roadmap](roadmap.md) is this page: the beta waits for every row here, and the Linux rows for stage 8.

In the steps, the **gear** is the icon at the bottom of the bar down the window's left edge; **Ctrl+K** opens the
command search, which runs any command by its name.

## Hardware (roadmap steps S3.1 and S3.2)

Needs an audio interface with an ASIO® driver, a microphone or a guitar, and a MIDI keyboard.

| # | Check | Proves | Checked on |
|---|---|---|---|
| H1 | Gear > Audio Settings: choose ASIO and the interface, 128 samples. Close and reopen Phazite | The interface opens, plays, and is still chosen after a restart | |
| H2 | Help > Example Songs > House Groove. Play it for its whole length at 128 samples | No crackle or dropout on a real interface; the status bar's CPU stays low | |
| H3 | New project. Add an audio track, click its arm switch and choose the input the microphone is on. Speak | The input is heard while the track is armed, and the track's meter moves | |
| H4 | With a drum loop on another track, turn on Count-In, press R, play or sing four bars, press Space | A bar of clicks, then a clip that grows with its waveform as it records; played back, it is in time with the loop | |
| H5 | Select a range of two bars in the playlist and press Ctrl+L to loop it, turn on Punch In (Record's menu), play from a bar before the loop and record | Only what was played inside the loop is kept, without a click at its edges | |
| H6 | Keep recording round the loop three times, then stop | One clip with three takes; its menu, or Previous Take and Next Take, choose between them | |
| H7 | Play a loud click from a speaker into the microphone while recording the metronome's beat; compare the recorded click with the grid, then set Recording Correction in the settings (Recording) | The recording lands on the beat once the correction is set | |
| H8 | Pull the interface's cable while the song plays, then plug it in again | Phazite does not crash; a card in the bottom right corner offers to switch to the device | |
| H9 | Plug in a MIDI keyboard with an instrument track selected, and play | Notes sound at once, with no setup; velocity is heard | |
| H10 | Press R, play eight bars on the keyboard with the sustain pedal, stop | The notes are in a clip, in time. (The pedal is not recorded yet: roadmap step S5.3) | |
| H11 | Without recording, play a phrase, then press Ctrl+Shift+C | Capture turns what was just played into a clip | |
| H12 | Turn on Low Latency in the status bar and play the keyboard through a track with a Limiter | The delay between key and sound gets shorter | |
| H13 | Press M and play A S D F on the computer keyboard; then click into a text field and type | The letters play notes, and typing in a field plays none | |

## Plug-ins (roadmap step S3.4)

Needs about twenty third-party VST®3 plug-ins: instruments and effects, free and commercial, among them the ones you
use most. Write the list tried, and what failed, under the table.

| # | Check | Proves | Checked on |
|---|---|---|---|
| P1 | Gear > Scan for Plug-ins | Every installed VST3 is found; one that hangs or crashes the scan is left out and the scan finishes | |
| P2 | For each plug-in: add it to a track, open its window, play notes or audio through it | It sounds right, and its window draws and resizes at Interface Size 100 % and 150 % | |
| P3 | For each: turn a knob in its window, save, close and reopen the project | The setting came back | |
| P4 | For each: move a knob in its window, press Ctrl+Shift+A, and draw a ramp in the lane that appears | The parameter touched last gets a lane, and the knob in the plug-in's window follows it | |
| P5 | For three of them: type a name into a text field of the plug-in's own, with and without Plug-in > Send All Keys to the Plug-in | Typing reaches the plug-in; Space still plays and stops without the switch | |
| P6 | For three effects with a sidechain input: pick a track under Sidechain in the plug-in's window | The plug-in reacts to the other track | |
| P7 | Save a preset from the Plug-in menu, change the sound, load the preset | The sound is back | |
| P8 | Freeze Track on a track with a heavy plug-in, then unfreeze it; export the song (Ctrl+Shift+R) | The frozen track and the exported file sound like live playback | |
| P9 | End a plug-in's `PhaziteHost` process in Task Manager while the song plays | The song plays on; the plug-in's slot says it crashed and offers Reload; Reload brings it back with its settings | |
| P10 | A plug-in's window over the main window: press Space, and play the computer keyboard | Play, Stop and the notes work while the plug-in's window has the keyboard | Checked by the owner |
| P11 | After a crash of Phazite itself, start it again and choose to open the project with its plug-ins off | The project opens, its plug-ins off until turned on | Checked by the owner |

## Screen reader and keyboard (roadmap step S3.2)

Needs Windows Narrator (Ctrl+Win+Enter). Put the mouse aside.

| # | Check | Proves | Checked on |
|---|---|---|---|
| A1 | Start Phazite with Narrator on. Tab through the title bar, the transport bar and the status bar | Every control is read with a name and a role; none is "button" alone | |
| A2 | Press F5, F9, F7 and F6 | Each view takes the keyboard, and Narrator says its name (the Devices view's with whose devices it shows) | |
| A3 | Ctrl+K, type "new project", Enter; fill in the window that opens and confirm it | A project can be made by ear | |
| A4 | With the keyboard alone: add an instrument track, record four bars from the computer keyboard, play them back | The first lesson's task can be done without the mouse | |
| A5 | In the mixer, Tab to a fader, change it with the arrow keys, type a value | Narrator reads the fader's name and its value in decibels as it changes | |
| A6 | Export the song (Ctrl+Shift+R) with the keyboard alone | The export window's fields are read and reachable | |
| A7 | Gear > Theme: the high-contrast theme. Look at every view | Nothing is unreadable or invisible | |
| A8 | Make the interface smaller with Ctrl+- down to 75 %, then larger with Ctrl+= up to 200 %, on a 1920 x 1080 screen | Nothing overlaps or is cut off at either size | |

## Other programs (roadmap step S3.3)

Needs Bitwig Studio or Studio One (a demo will do).

| # | Check | Proves | Checked on |
|---|---|---|---|
| D1 | Open Exodus (Help > Example Songs), add one third-party VST3 with a changed setting, save, then run Export as DAWproject... | A `.dawproject` file is written | |
| D2 | Open that file in Bitwig Studio or Studio One | The tracks, clips, notes, tempo changes and the audio of Phazite's own devices are there, in time; the VST3 loads with its setting | |
| D3 | In that DAW, change the VST3's setting and a few notes, export a DAWproject, and open it with File > Import DAWproject... | The notes and tempo come in as a new project. (Plug-ins and sends are not imported yet) | |

## Installing and updating

| # | Check | Proves | Checked on |
|---|---|---|---|
| I1 | Build the installer and run it; start Phazite from the Start menu; double-click a `.phazite` file; uninstall it | It installs without administrator rights, runs, opens its projects from Explorer, and leaves projects, presets and settings behind | Checked by the owner |
| I2 | Download the installer in a browser from a release and run it | Waits for roadmap step 4.3: without signing, Windows SmartScreen warns | |
| I3 | With an older release installed, Help > Check for Updates..., Download and Install, Install and Restart | Phazite closes, updates silently and opens again. Waits for a first release (step 4.5) | |

## The first hour (phases 0 and 1)

| # | Check | Proves | Checked on |
|---|---|---|---|
| F1 | On a PC that never ran Phazite, start it and follow the Welcome window | Sound within a minute, without help. Best done by someone new to Phazite | |
| F2 | The usability test of phase 1: a newcomer and an FL Studio user each make an 8-bar beat from a song outline, with drums, bass and chords, mix it with Phazite's devices and export it. Watch, and write down every hesitation | Where newcomers and FL Studio users trip | |
| F3 | Work in a project for a few minutes, then end `Phazite.exe` in Task Manager and start it again | Phazite offers the work as it was just before; accepting it loses nothing | |
| F4 | Leave Phazite open and stopped with a song loaded; watch its CPU in Task Manager for a minute | Near zero at rest | |
| F5 | From the browser, lay out a beat of one-shots and MIDI clips using the Smart Tool and the keys only: move, copy with Ctrl, trim, split, duplicate | The playlist's editing feels right at speed; each drag is one Undo | |
| F6 | New project with the Electronic outline; put clips in the first Drop; drag the Drop's section elsewhere | Seven sections; everything in the Drop moves with it | |
| F7 | In the piano roll write a bass line and chords; use a chord stamp, Quantize and Transpose; open a drum sampler's clip | Writing is quick; drum mode shows the pads by name | |
| F8 | Build a mix with a bus (a folder with an effect) and a reverb return with sends from two tracks | The mixer shows what the playlist has; the return is heard; the loudness meter reads | |
| F9 | Search the browser for "kick", move through results with the arrow keys, press Enter; preview a loop while the song plays | A kick is placed in seconds; the loop previews in time | |
| F10 | Export a song to WAV with Normalize at -14 LUFS; measure the file in another program | The file plays and reads -14 LUFS, under its true-peak ceiling | |
| F11 | Make a whole track from first idea to master, with automation, modulation and your own plug-ins (the check of phase 2 as a whole) | Nothing stops a finished song | |

## Editing and devices built in phase 4

| # | Check | Proves | Checked on |
|---|---|---|---|
| E1 | Sampler: drop a drum loop on it, choose Slice, play the keys from C2; run Slices to Clip | Each hit on its own key; the clip plays the loop in time | |
| E2 | Sampler: drop an 808, play it across the keys, hold one note and play another in mono | In tune on every key; the pitch glides; a held note loops without a click | |
| E3 | FM synth: play the sound a new one starts with; step through the eight algorithms; play a high note loudly | An electric piano; every algorithm about as loud; no harsh aliasing | |
| E4 | Tempo lane: Add Tempo Change twice, drag a ramp from 90 to 120 BPM over a bar, with a loop that follows the tempo under it | Every hit of the loop stays on its beat through the ramp; each edit is one Undo | |
| E5 | Audio clip editor: drag a warp marker on a drum hit; then Quantize Audio on a loosely played loop | The hit plays where it was dropped; the loop's hits land on the grid. (Heard only once the clip's render finishes: step S5.1) | |
| E6 | Select two clips on a track and press Ctrl+J; then a range across two tracks | One clip on each track, as one Undo; audio without the track's effects | |
| E7 | Group two effects (Ctrl+G), add a chain, split by frequency bands; mute and solo a chain | The bands add up to the sound; each chain's volume, mute and solo are heard | |
| E8 | Instrument container with two synths split by keys | Low keys play one, high keys the other; a held note ends on the instrument it began on | |
| E9 | Drum sampler: drop a General MIDI drum file on its track; give a snare two velocity layers; press Own Track on the kick and choose it as the Sidechain of a Compressor on the bass | Every drum on its note; soft and hard hits differ; the kick ducks the bass | |
| E10 | Browser: filter to kicks in one key; start Swap on a pad while the beat plays, move through sounds, Enter, then again and Esc | The list narrows; each sound is heard in place; Enter keeps, Esc puts back | |
| E11 | Switch between Phazite's, FL Studio's and Ableton Live's keymaps (gear) and try each one's keys for play, tools, split and duplicate; run each of Help > Lessons | The keys match what those DAWs' users expect; every lesson can be finished | |
| E12 | The presets added since phase 2 (the Sampler's, the FM synth's, the classic drum machines' kits, the Chorus's, the dark synthwave set, the Exciter's and the Vinyl's), each played alone | Each sounds like its name, at an even level | Checked by the owner |
| E13 | Phase 2's steps: automation lanes and write modes, modulators and macros, containers and presets, the Devices view and the inspector, the audio clip editor, the chord lane, the mixer's sends, Out menu and sidechains, freeze, bounce and stems, plug-in windows and presets, the wavetable synth, the filter types, Low Latency, time-stretching | Each step's "Done when" as it was written ([archive](archive/roadmap-2026-11-13.md)) | Checked by the owner |

## What stage 1 fixed (2026-11-14)

Each has its test; these rows are what a test can't hear, see on a real screen or try with another program.

| # | Check | Proves | Checked on |
|---|---|---|---|
| F1 | Play a held pad or a sine clip; press Stop in mid-note, click elsewhere in the ruler while it plays, and loop a part that cuts it | No click at the stop, at the jump or at the loop's end | |
| F2 | Put a plug-in with a long look-ahead on the master, turn the click on with a count-in, and record MIDI to it | The click is in time with the song, and the recorded notes land on their beats | |
| F3 | Hold a key on a MIDI keyboard and unplug it; hold a key and select another track while the song plays a long note on the first | The held note ends; the song's own note plays on | |
| F4 | With a real effect plug-in on a return (a limiter, a wet reverb), end its PhaziteHost.exe in Task Manager while the song plays, then reload it | It fades out without a click and comes back without one; nothing passes through dry | |
| F5 | Export a song that plays a sampler plug-in which streams from disk | No note is missing: the plug-in was told that it renders offline | |
| F6 | End Phazite.exe in Task Manager with plug-ins loaded | No PhaziteHost.exe is left | |
| F7 | Record or import a few gigabytes into a new project, then Save; press Cancel half-way, then Save again | A progress window shows; Cancel leaves no folder; the second save finishes | |
| F8 | With Auto Save on, open a project from a USB drive, change it, pull the drive out, then quit | The question offers Save As; saving elsewhere then quits | |
| F9 | Keep a project in a OneDrive or Dropbox folder and Save As to another drive | Every file of Audio and Versions is in the copy | |
| F10 | Save a Drum Sampler preset with samples of your own; copy the preset and its "Sounds" folder to another PC and load it | The pads play; the preset file holds no user name | |
| F11 | Double-click a `.phazite` file in Explorer while Phazite's Settings are open | It opens once Settings closes | |
| F12 | Make a reversed clip, then make the project's Cache folder read-only and change the clip; make it writable again | The clip shows a warning bar and the audio clip editor says the audio couldn't be prepared; then it renders by itself | |
| F13 | On a precision touchpad: pinch in the playlist and the piano roll; scroll with two fingers over a note's stem in the velocity lane, then press Ctrl+Z once | The view zooms about the pointer; the whole burst is undone by one Undo | |
| F14 | Drag a fader while the song plays with its track in Latch, and press Escape before letting go; the same with the loop's edge in the ruler and with a section | Each is back where it was, nothing is written and nothing is left to undo | |
| F15 | Drag an audio file over an instrument track, a folder and a return | The line shows where a new track will be made, and the hint bar says why | |
| F16 | Close Phazite maximized on a second monitor and open it again; unplug that monitor and open it again | It opens where it was; then on the main screen, whole | |
| F17 | Press Escape during a long stems export; then close the export's window during one | Escape asks first; closing stops it and a notice says so | |
| F18 | With the computer keyboard on, give the lower panel a window of its own and play A S D F in it; close that window with a key held | The notes play, and the held note ends | |
| F19 | Remove a drum sampler that has two pads on tracks of their own, one of them with a clip; press Ctrl+Z | The empty pad's track goes, the other stays as a plain track; Undo brings both back as pads | |
| F20 | Switch a bus with volume automation to a plain folder and back, while it plays | The automation plays throughout | |
| F22 | Open a project with several heavy VST3 plug-ins | The window answers at once; the Project view lists each plug-in as loading; each sounds as it arrives | |
| F23 | Press Ctrl+S while a plug-in is busy (a sampler loading a large library) | The window keeps answering, and the save finishes when the plug-in answers | |
| F24 | Open plug-in windows at 75 % and at 200 % Interface Size, a resizable one several times | Each window is its plug-in's own size, with nothing cropped and no black border | |
| F21 | After the first push: read CI's `linux-clang` job, the nightly `windows-asan` job and the real-time audit on Linux | Each ran, and what it found is fixed or in known-bugs.md | Claude, 2026-11-15 (CI run 43709371891 and nightly run 43709371062, on dab254bd) |

## What the known-bugs round fixed (from 2026-11-15)

Each has its test; these rows are what a test can't hear or see on a real screen. The number after G is the bug's in
the [changelog](changelog.md).

| # | Check | Proves | Checked on |
|---|---|---|---|
| G-scroll | Help > Example Songs > House Groove, in a `windows-profile` or release build. Play it, and while it plays drag the thumb of the overview along the time bar's top, slowly and fast; turn the wheel with Shift held; drag the rows' scroll bar at the lanes' right edge; hold the middle button on the lanes and move | The song glides under a slow drag of the thumb rather than stepping, keeps up with a fast one, and rests sharp when the hand stops; the thumb stays under the pointer; the rows and the pan follow the pointer without stutter | |
| G116 | Drag an EQ dot, a Multiband crossover and a reverb edge, each taken at the edge of its handle; click each once | No jump at the press; the handle follows the pointer's movement; a click changes nothing and adds nothing to Edit > Undo | |
| G140 | Press Escape in the middle of a drag in a device's graph, and of a knob's modulation ring | The value goes back to where it was, and Edit > Undo has nothing new | |
| G140b | On the Filter, turn the wheel, then at once drag the dot and press Escape | The dot goes back, and Edit > Undo shows "Change Drive" alone | |
| G140c | Put a track in Touch with a ramp on a synth's resonance, play, and hold the filter's dot still | The resonance stays where it was grabbed until the dot is let go | |
| G140d | Click a pad on the drum sampler, click its waveform, press Up | The pads move a row: the waveform took no keys | |
| G118 | Turn the wheel over an EQ dot, then away from the dots | Over a dot the Q changes, as one undo step; away from them the dock scrolls | |
| G120 | Play a sine panned hard left, then one out of phase between the channels, through the EQ | The analyzer shows each as loud as when it is in the middle | |
| G60 | Merge a branch with a conflict, save, quit, reopen. Then merge again, close with Don't Save, reopen. Then press Ctrl+Z right after a merge | First the merge and its conflict are still there, and Save Version makes the merge's version; then no merge waits; then the conflict list goes and Save Version is greyed | |
| G60b | Merge, save a version, then close with Don't Save and reopen | No notice about a merge, and Cancel Merge is greyed | |
| G93 | Arm a synth track and record from a MIDI keyboard: hold the sustain pedal over a short note, move the mod wheel and the pitch bend, stop with the foot still down; play the clip, then a later clip | The note rings until the pedal comes up, the vibrato and the bend sound as played, and the later clip's notes don't ring on | |
| G94 | Record onto a nearly full USB stick, or unplug the project's drive while recording | Recording stops with "Recording stopped" and where it ends; the clip plays to there. With little space, Record warns first | |
| G95 | Record audio through an interface, and change its sample rate, then its buffer size, in its control panel during a take | Recording stops with a notice each time, and the clip plays at the right speed | |
| G103 | On a Bluetooth or other late output, in Touch, move a fader on a drum hit while playing; play it back | The automation's change lands on the hit | |
| G38 | While recording, drag the top bar's position field, then click in the ruler | One jump where the field is let go, no stray short takes; after the click the sound from the first instant is in the new take | |
| G163 | Hold a fader while recording and press Stop, then Escape. And: loop on, a track in Write, count-in on, press Record and stop after two beats | The take's clip stays, and Undo removes it alone. The lane after where playback stopped is as it was | |
| G32 | Compressor in FET, then in Tube: turn Drive up slowly from 0 on a loud drum loop; then on a drum bus turning down about 6 dB with Drive at 0 | No step as Drive leaves 0 or as the compressor starts turning down; the colour at 6 dB sounds as it did before 2026-11-15 (against an older build) | |
| G32b | Compressor on a loud loop with Drive at 50 %: switch its character between Clean, FET, VCA, Opto and Tube while it plays; automate Drive from 0 to 60 % on a beat with Tube | No jump in level and no thump at a switch; the drive is there on the beat | |
| G34 | Vinyl with Bass Mono at 100 Hz on a bass line and a bright sound: Mix at 50 %, then turned from 0 % to 30 % and back, then Bass Mono switched on and off | Neither the bass around 100 Hz nor the highs hollow out against Mix at 100 %, and nothing clicks | |
| G74 | Multiband on a full mix: switch a band's saturation on and off while it plays | No click | |
| G110 | Help > Keyboard Shortcuts: type "undo"; turn on Record Keys and press Up; select Select Track Above, Add Key..., press Ctrl+Shift+K, Assign; restart Phazite | The rows narrow as you type; Up lists Select Track Above, Transpose Up and Raise Automation Points; the card says who else has the key; Up still selects tracks; the new key is still there after the restart | |
| G112a | Windows set to French (AZERTY), computer keyboard off: press `&`, Ctrl+`&`, `-`, Shift+6; turn the computer keyboard on (M) and play Q S D ... L, then M | Smart Tool, finer grid, zoom out, Mute Tool; the notes rise in the piano's shape; M turns the computer keyboard off | |
| G112b | German layout (QWERTZ): press `+`, Shift+0, Ctrl++, Alt++; AltGr with `+`; computer keyboard on: the key labelled Z, then Y | Zoom in twice, larger interface, taller tracks; AltGr types `~` and runs nothing; Z plays G#4, Y moves the octave down | |
| G112c | Czech layout with the Ableton Live keymap: Ctrl+Alt+3, then Ctrl+Alt+Shift+3; the `+` key; Shift with it. Spanish: Ctrl+Alt+4 | Ctrl+Alt+3 does nothing (a dead key), Ctrl+Alt+Shift+3 shows the piano roll; `+` zooms in; Shift with it is the Smart Tool. On Spanish Ctrl+Alt+4 does nothing and View > Instrument works | |
| G112d | Linux, X11: `setxkbmap us,de`, German active, computer keyboard on: the key labelled Z, then Y; number pad `*`. Then `setxkbmap us,cz` (or `us,ru`), switch to it, open Settings > MIDI and press the key right of L | Z plays G#4, Y moves the octave down, number pad `*` runs nothing; the help names that layout's letters and the key plays E5 | |
| G146 | Hover the EQ's Frequency knob, the Vinyl's Low Cut, the History header in the Versions view and the Project view's Notes header | The hint bar describes each, in words that fit (the owner may reword them: open question 56) | |
| G172 | Save a version of a project with large new recordings, then quit at once; open the project again | A window "Finishing the versions of ..." shows until the version is written, and the version is there | |
| G126 | In the Versions view, click an older version in a large project; with the Project view open on a project with several branches, edit freely | The window doesn't freeze, and the version's lines appear a moment later; nothing stutters, and the count of unused files still follows | |
| G61 | With the Project view open while a snapshot is being written, look at Clean Up | It stays in place, greyed, and its tooltip says why | |
| G70 | A Synth pad with a long release: hold 16 notes, then play an 8-note chord on top | The chord comes in without clicks | |
| G71 | Drum Sampler with the Trap Kit: roll the 808 pad (note 41); turn Cut Itself off and roll again. Then fast hats over long crashes until all 32 voices are busy | Each hit cuts the one before, with no pile-up and no click; with it off the hits overlap. The oldest crash fades out instead of clicking | |
| G72 | While a Sampler note holds, drop a new sound on it | The old note fades out with no click, and a new note plays the new sound | |
| G135 | Wavetable with Basic Shapes: sweep Osc 1's Warp Amount with Sync, Bend + and Pulse Width on a held low note, a scope on the master. Then a held chord on a new FM | The wave stays centred, with no thump as notes start or end; the FM shows no slow wobble around zero | |
| G127 | In a song of 200 tracks (or 40): drag a fader and turn the wheel to scroll the mixer sideways in mid-drag; Tab past the last strip in view; drag the mixer's scroll bar quickly end to end; with three returns, turn R2's send to R1 while R1 sends to R3 | The fader keeps following and Undo puts it back; the mixer scrolls to the next strip; no stall, strips may appear over a frame or two; R3's send knob to R2 goes | |
| G144 | In the same song: scroll the playlist down and up, and drag its scroll bar end to end; Tab through the headers' mute switches past the bottom; drag a header below the bottom; add notes in the piano roll; drag a clip from a muted red track to a blue one | Headers appear with no flicker or gap; the rows scroll with the focus; the tracks scroll and the header drops at the end; only that clip redraws; the clip turns blue and stops looking faded during the drag | |
| G165 | Open a few real VST3 windows (one docked), close them and close the project. Press Space and a note key with a plug-in's window focused | Each closes at once, and no plug-in crashes or leaves a window behind; Space plays and the note sounds | |
| G166 | Turn a knob in a VST3's window and press Ctrl+D on its track, or Save Version, at once; do the same with a plug-in that is busy (a sampler loading) | The copy or the version holds the turned value; with the busy plug-in the window holds still and a progress window shows after a second, whose Cancel changes nothing | |
| G168 | With unsaved changes and a plug-in's window open, start a Windows restart; then a sign-out; then cancel a shutdown at its "apps preventing shutdown" screen and save; then run the installer's update while Phazite runs | "Save changes?" shows before Windows ends Phazite, each time; after the cancelled shutdown the save asks the plug-ins again; the installer's request asks to save as Quit does | |
| G42 | Freeze a track with a very heavy plug-in | The bar reads "Waiting for <name> (N s)", and Cancel stops it at once | |
| G78 | Play a long pad with a reverb; mute the track in mid-chord, then unmute. Mute a track with a send before its fader to a reverb return. Bounce a synth track in place | The chord and its tail come back at once; the reverb of the muted track goes on while the dry track is silent; the bounced original shows muted and frozen, and Undo brings it back live | |
| G167 | While a loop plays: add a plug-in or a limiter with latency to one track, bypass it and switch it back; delete a track, take a send off, move a track into a bus | A short dip and no click for the latency; for the other edits the other tracks play on without any dip or click | |
| G36 | With an audio clip of several minutes, click far ahead in the ruler while it plays | The clip comes in within a few milliseconds, faded, with no click | |
| G171 | Put an LFO on the EQ of a silent track and open the EQ | The band's dot and the knob's ring move | |
| G122 | In a clip of a few thousand notes (and in several clips of one alias group): drag 500 selected notes, hover over notes and empty rows, draw a selection rectangle across the clip, Select All, then Transpose, Quantize, Duplicate and Delete, each with its Undo | Each answers at once, and the right notes move, in every alias | |
| G20 | In the piano roll, with a clip right before another, select notes that run to its end and press Ctrl+D | Only the copies that fit are made, the hint bar says how many weren't for about six seconds, and Edit > Undo names the step for the copies made | |
| G174 | Set a track to Write, hold its pan knob, press Space, move the knob, press Escape while still holding | The knob goes to the lane's value and that is what plays | |
| G169 | Make a new project, save a few versions, press Save; open the Versions view while it saves | The progress window shows and Cancel works; the button reads "Saving the project...", Merge is greyed, and a bounce under way starts again once the save is done | |
| G123a | Drop a ten-minute recording on the playlist and, at once, press Ctrl+Z, click and drag; then press Ctrl+S while its window shows | Nothing happens until the clip lands, selected; after a second "Importing ..." shows with Cancel (Cancel leaves nothing); Space still plays and stops; the save's wait appears only after the import ends | |
| G123b | Normalize and Quantize Audio on that clip; delete the clip in the first second of one | Each shows its progress after a second and is one undo step; deleting the clip meanwhile gives a notice that nothing was normalized | |
| G123c | Drop a long WAV on a drum pad, on the sampler and on a wavetable; quit during an import | The window holds still, then the device gets the sound; Phazite quits without waiting for the import | |
| G128 | Add a folder of tens of thousands of sounds and type in the browser's search; type a broad word, then a folder's name | Keys never stutter and results follow a moment later; a broad word ends the list with "The first 200 of N"; a folder's name lists its sounds, with the folder itself | |
| G85a | On a big song at a 128-sample buffer: press Play, and jump around the ruler while it plays | No click and no spike of the CPU meter at the start or at a jump | |
| G85b | In a 48 kHz project, jump into the middle of 44.1 kHz audio clips while playing | The sound comes in a few milliseconds late, without a crackle | |
| G173 | Hold a chord on a plug-in synth with the mod wheel on its filter and up in the clip, and jump back into the clip while it plays; start inside a bent note; play aftertouch into a plug-in that uses it, record it and play it back | The filter is where the clip has it at once; the note starts bent; the pressure is heard live and from the take | |
| G176 | Record audio, hold a fader, press Stop, then record again further on | Both recordings show, each with its own waveform, until the mouse goes up | |
| G126b | In a big project with two branches, switch to the other and press Space at once; then again, and press Escape at once | Play and stop work, edits don't; after a second a window says "Reading branch '...'" and its Cancel leaves the song and the branch as they were; Escape at once changes nothing and no window appears | |
| G126c | Start Normalize on a long audio clip, then a branch switch; quit while a switch or an import is reading | The two progress windows show one after the other, never on top of each other; Phazite closes without waiting, and after Cancel at the save question the Versions view says "Stopped, as Phazite was closing" | |
| G126d | Import a large .dawproject (File > Import, and as a branch), once to the end and once with Cancel | The progress bar moves; Cancel leaves the open project as it was, no new branch and no unpacked audio in the project's folder; the notice comes only when the import is done | |
| G126e | Name a track "CON" and record on it; save a project as "NUL"; drop a track named "COM1" into the browser | Each saves: "CON_ Take 1.wav", a folder "NUL_", a preset "COM1_" | |
| G184 | In a project with a version saved, close Phazite, replace the .phazite file's text with garbage and open it again | "Phazite couldn't read the project" offers the backup and the last version; Open the Last Version opens the saved song, shown as changed; with a long history the window takes no input while it reads and shows "Reading the copies of ..." after a second, whose Cancel offers the backup alone or says the error | |
| G183 | Drop a drum-kit preset saved with its sounds outside the project onto a track; then swap kit presets and click a knob on another device | The window holds still, a big kit shows "Loading ..." with Cancel after a second (Cancel leaves nothing), then the kit appears and its pads play; the tried kit stays, and shortly after Undo shows "Copy Sounds into the Project" | |
| G-save | Make a new project, add a short sound, Save; then the same with the sound held open by another program that locks it | It saves as before, with no progress window, the title showing the new name within a moment; with the file locked the save fails naming that file, and nothing is left in the projects folder | |
| G-chips | In a big sound library, click the Type chip, then type in the search and click Key | Each menu opens at once with counts for what shows | |
| G177 | With a plug-in's window focused, switch the keyboard layout (to AZERTY, say), then press Space, the & key and a Shift shortcut | Play and stop and the shortcuts run, and the plug-in gets the other keys | |
| G166a | Open a big, slow plug-in's window; click its button again while it opens, then once more | After 5 s the button says it is still opening; the second click stops waiting; the third opens it | |
| G166b | Type a value into a plug-in's knob while its helper is busy; then type one while recording, and with a track in Write | After a second a window says Phazite is waiting for the plug-in, and Esc or its Cancel shows the old value; while recording or writing the typed value lands | |
| G181 | Scan a shell plug-in file (Waves' WaveShell) | All its plug-ins are listed | |
| G165L | Linux: open a plug-in's window and close it | It closes at once, the plug-in keeps running, and it opens again | |
| G-folder | Add a folder of 20,000 or more sounds as a browser folder, wait for indexing, open it and its subfolders; with it open, add a WAV to it in Explorer and switch back to Phazite within 2 s; delete a sample in Explorer and open its folder again | The folders open at once and the window never stalls; the new sound shows in place without reopening, the selected row and open subfolders stay, the search finds it and the Type filter counts it; the deleted one's row goes | |
| G-drive | With a user folder on a network drive that is asleep or unplugged, open it; open other folders, search and press Down in the search field; press Enter on the slow folder, then click another row; quit with nested folders open inside it and start again | After about 3 s its line says "This drive isn't answering..."; everything else works at once, and the folder fills in when the drive answers; the Enter is dropped; the same folders are open again once the drive answers | |

## What stage 4 built (from 2026-11-17)

| # | Check | Proves | Checked on |
|---|---|---|---|
| D1 | In the Versions view, click the play mark of a version that has a bounce; look at Hear It on one without | The first plays in place of the song at once (the transport bar says Hearing); the second is greyed, "No bounce: Open Version plays it live" | |
| D2 | Merge Branch... from a branch that changed two tracks; click a line, then Merge | The list shows both lines with their letters and no tick boxes; a click changes nothing; Merge takes both | |
| D3 | Create a branch, rename it "Half time chorus", and reopen the project | The picker and the branch button show "Half time chorus", spaces and all | |
| D4 | Read the Versions view from top to bottom: its menu, the field, the button, the sections, a version's right-click menu, a line's tooltip | Every word is one a producer would use: Save Version, History, Switch Branch, Restore This Version; nothing says commit, checkout or staged | |
| D5 | Turn a Filter's Cutoff knob slowly from left to right | Even octave steps all the way: the middle reads about 632 Hz, a quarter about 112 Hz, and the bottom of the knob is no longer a dead stretch | |
| D6 | Automate a Filter's Cutoff from the bottom of its lane to the top over 4 bars and play | An even sweep, with no rush at the end; the line drawn is the line heard, and the lane's middle reads about 632 Hz | |
| D7 | Select a cutoff's point and press Up; then right-click it, Type a Value..., and type "2 kHz" | Up moves it a hundredth of the knob's travel, not 200 Hz; the typed point sits at 2.00 kHz, and the knob shows 2.00 kHz there while playing | |
| D8 | Put an LFO at a fifth of its depth on a cutoff set to 200 Hz, then the same on one set to 5 kHz | The same number of octaves either way | |
| D9 | Help > Example Songs: listen to House Groove's chord filter, Lo-fi Beat's Muffle macro turned fully, and the filter sweeps of Exodus' intro | Each sounds right for its song; the house chords' filter LFO was fitted again and reaches up to half an octave elsewhere at one end than before | |
| D10 | Automate an effect's Mix and a Filter's Cutoff, and play at an audio buffer of 441 or another odd size, then at 512 | The same sound at both | |
| D11 | Save a project many times over a few days of work, then look into its Backups folder | Backups from the last two hours, one an hour for the last day and one a day before that; saves that changed nothing left no copy; a file put there by hand is still there | |
| D12 | Send a track to a reverb return and draw the send's lane from the bottom up to 0 dB over a bar, then play; in Touch, hold the send's knob while it plays; put an LFO on the send; stop | The reverb swells in with the line and the knob turns with it; in Touch the reverb follows the hand and the lane takes over on letting go; the LFO makes the reverb pulse; after Stop the knob stays where the song stopped, and shows the lane's value at the playhead once the playhead is put somewhere by a click in the ruler | |
| D13 | While a send with a lane at its bottom plays into a reverb, delete the lane | The reverb comes up to the knob's level smoothly, without a click | |
| D14 | Export as DAWproject a song with a volume fade from 0 to -24 dB, a bent pan line and a send ramp, and open it in Bitwig Studio or Studio One | Halfway through, the fade reads about -8.6 dB, as Phazite's fader does; the pan's bend keeps its shape, and the send's lane is there | |
| D15 | Bounce in Place a track that has a send before the fader to a reverb; then Undo | The reverb is as loud as before the bounce, not louder; the send is on the new track; Undo puts it back on the original | |
| D16 | Delete a branch that has a version and changes left on it, then open the Versions view's menu > Recover Lost Versions...; pick its row and switch to the branch it makes | The row says the branch was deleted just now, with the changes left on it; the song on "<name> (recovered)" is as it was left | |
| D17 | Delete an audio file that a version plays, then run Verify History; run it on a big project and choose Stop Verifying History, or save a version while it runs | Progress shows, then the version is named with the file that is missing; stopped, it says so and never says the history is whole | |
| D18 | Open a project whose versions an earlier build saved | Its branches are listed and their versions can't be read (known bug 197); the song opens, Save Version works, and nothing in its `Versions` folder was deleted | |
| D19 | In a big project, save a version, then edit: move clips, drag notes in a long clip, turn knobs; watch the Versions badge and the changes list | They follow a moment after each edit, and the window never stalls; a drag shows as one change when it ends | |
| D20 | Copy the project file, save a version, close, put the copy back over the file and open it | The Versions view says the branch has 1 newer version; Save Version is greyed with its reason; Take the Newer Versions brings it in, and Ctrl+Z takes it back | |
| D21 | With the project in a synced folder, save a version on each of two computers before the sync catches up, then open it on one | The view says the other computer's version went its own way and offers to merge it; after the merge and Save Version both computers' work is in, each item once | |
| D22 | Save a version, change a volume, press Ctrl+Z, type a name and press Save Version at once | Nothing is saved; the view says "Nothing changed since the last version." and the typed name is still in the field | |

## What stage 6 built (from 2026-11-18)

| # | Check | Proves | Checked on |
|---|---|---|---|
| E1 | On a wide pad or a drum loop, add Stereo. Turn Balance fully right, then double-click it. Switch Mono on and off, then Swap, while it plays. Load its preset Checks > DC Filter after a Saturator set to Tube | Balance: the left goes silent, the right is no louder, and a double-click reads Center. Mono: the image collapses to the middle, the bar under the picture reads +1, no click. Swap: left and right trade places, no click. DC Filter: switching it clicks nothing. The editor shows whole in the dock: Width over Bass, Sides over Output | |
| E2 | Add Motion to a track playing chords. Click its Chorus, Flanger and Phaser tabs while it plays. Open Presets > Swap and try a Chorus, an Ensemble, a Flanger (Jet Sweep) and a Phaser (Classic Phase) preset in place. In Flanger or Phaser, turn Mix to 50 %, then 100 %. In Chorus, turn Feedback below 0 | Each tab switches without a click or a dip, and its picture moves with the sound. Each preset sounds as its old device did. At 50 % the flanger or phaser is whole (sound and copy half and half); at 100 % only the copy plays (a phaser without feedback is then flat, and its picture shows it flat), and one chorus voice is a vibrato. Feedback below 0 rings as loud, hollower | |
| E3 | Saturator on a bass, Drive +12 dB: turn Colour from 0 to 100 %. Choose Crush and sweep the Drive from bottom to top. Switch the Quality while it plays; on a bright synth driven into Fold compare 2x with 8x | Colour: warmer, the curve leans, no click, and turned up fast from 0 no swell in the lows. Crush: coarser the harder it is driven, the curve in steps. Quality: no click, and 8x has less grit than 2x. A click between shapes on a bass through Tube makes no thump | |
| E4 | Saturator on a vocal or a full mix: switch Band on, Low Cut 3 kHz, Drive up, Output +6 dB; drag both edges in the picture, and press Escape during a drag; switch Listen on, then show another device. Load the presets under Saturator > Exciter on a vocal, a snare and a mix; play Exodus and listen to its supersaw | Brighter highs with new harmonics, the lows untouched; the edges drag and Escape takes a drag back; Listen plays the band alone and the whole sound is back within half a second of the editor hiding. The presets sound as the Exciter's did (Vocal Air, Snare Crack, Top End Restore) | |
| E5 | In the Wavetable: slot 1 LFO 1 on Pitch at 4 % with LFO 1's Fade In at 1 s, and hold notes. Glide 150 ms with Glide Mode on Legato: play detached, then overlapping notes. Slot 1 Mod Wheel on Mod 2 Amount at 50 %, slot 2 LFO 1 on Pitch at 0 %: move the wheel. A slot from Drift to Cutoff at 2 % on a resonant low-pass: play a chord. Play Basic Shapes' saw above A6 | The vibrato grows over a second, anew with each note. Detached notes jump, overlapping ones glide. The wheel brings the vibrato in. Each note's tone wanders on its own. The high saw is clean, with no whistle under it. In the Matrix, a slot's own amount is greyed in its target list | |
| E6 | A pad with a Compressor whose Attack was changed: choose Sidechain > Kick on its Compress page. On a drum loop: the curve's menu > Shapes > Gate under -40 dB, Attack 0.1 ms, Release 0.5 ms, then Hold at 0 and at 60 ms; or the preset Gate > Drum Gate. On a snare: Attack 1 ms, Look-Ahead at 0 and at 5 ms, dragging the knob while it plays | The mode stays Compress, the pad dips with each kick by what the curve says, the history shows the kick's line, and Listen plays the kick. The gate: at 0 a tom's tail chatters, at 60 ms it opens once and closes cleanly, and each hit's start comes through whole. Look-Ahead: at 0 each hit's first click gets through, at 5 ms it is already turned down; the drag doesn't click | |
| E7 | Compressor's Transient tab on a drum loop: Punch to +100 % and -100 %, Sustain both ways, then a held pad; switch the three tabs while it plays. On the Compress tab: right-click a point > Type Values... > "-24, -20"; Tab to the curve, Right to choose a point, Ctrl+Right and Shift+Up, then Ctrl+Z; the same in a Multiband's band | Punch snaps the hits or softens them, Sustain lengthens or tightens the tails, the pad's level doesn't move, and no tab's switch clicks or jumps in level. The point goes where typed and the corner reads it with its line's ratio; the arrows move it by a tenth and by a whole decibel, and one Undo takes the whole run back | |
| E8 | Age's presets under Tapes: Clean Reel on a mix, Warm Cassette on keys, Worn Cassette, Chewed Tape, Tape Saturation on a drum bus and on a bass. On a held chord, click each part's switch off and on (Wobble, Noise, Drive, Stereo, Band) and switch the Record and Tape tabs. Under a deep Wow, turn the Rate up fast | Clean Reel: a little warmth, faint bright hiss. The cassettes: pitch drift, a rounded top, dips that lose their highs first, more of each as they wear. Tape Saturation: thicker, rounded highs, no wobble or noise, and a bass stays saturated, not louder. Each switch and the tabs: no click, no jump of the pitch; a part shows faint while off. The Rate: the pitch bends a little, never a swoop. The tape's picture (for your eye): the reels turn faster with the Rate, and the tape's line breaks at the head as a dip comes | |
| E9 | Delay's presets Clean > Wide Slap on a mono vocal, Ambient > Ducked Throw on a vocal, Creative > Dub Swell on a snare (turn its Feedback past 100 % for a few bars, then back). Feedback 50 %: play a phrase, press Freeze, play other notes, release. A held synth line: switch Note between 1/8D and 1/4 with Transition on Fade, then on Repitch. Turn Mod Rate while a Wobbly Tape echo plays | Wide Slap: two slaps, left then right, no wobble. Ducked Throw: the echoes stay low under the singing and rise in the gaps. Dub Swell: the echoes swell, hold without running away and fall again, and die away by themselves at its own setting. Freeze: the last echoes repeat as they sounded, unchanged for as long as it is on, the new notes not added; no click either way. Fade: the time changes with no bend and no click; Repitch: a tape's swoop. Mod Rate: the wobble speeds up, with no warble | |
| E10 | EQ > Dynamic > De-Ess on a vocal. Mid-Side > Wider Top on a stereo pad, then Stereo's Mono after it. A bell on Mid, +6 dB at 3 kHz, on a mix. Give a band a Dynamic (right-click its dot > Make Dynamic) and drag the hollow handle; press Escape during a drag. Set a band to Mid, another to Left, and change a placement while it plays | De-Ess: each "s" comes down, the band's mark and the curve dip with it and are back before the next vowel, no lisp and no click. Wider Top: a wider top that in mono sounds as without the EQ. The Mid bell: the middle brighter, hard-panned parts as they were, the dot reads its number and M. The handle: the Dynamic's knob follows, Escape puts it back, and a handle close to its dot can still be taken. Two curves show for Mid and Side (and two more for Left and Right), named at the top right; a placement changes without a click | |
| E11 | The two synths side by side, before the old one goes: build commit 4bcb99e5 (`git worktree add ../Phazite-two-synths 4bcb99e5`, then configure and build there), and on one track load a preset from Synth, on another its copy of the same name from Wavetable; play the same notes. Start with DCO Bass, Duo Lead, Warm Pad, Drone, Soft E-Piano with the mod wheel up, and Square Pluck. Then play House Groove and Lo-fi Beat | Each copy sounds as its original: the level, the tone, how it opens and closes, its glide and its vibrato. The pads drift a little differently from note to note, as they do on the old Synth from one playing to the next. Soft E-Piano's tremolo at full wheel and Pulse Organ's sweep at full wheel are the two known to differ. The songs sound as they did | |
| E12 | Reverb > Halls > Large Hall on a snare loop, then on a vocal. Halls > Endless: one clap, and let it die. The same clap into the Reverb's Room with Decay at 20 s. Halls > Chamber on a snare. Change Mode between Room, Plate and Hall while a tail rings | Large Hall: a smooth, wide tail, no flutter and no metal. Endless: the clap fades for 20 s without a pitch, a beat or a flutter in it. The Room at 20 s rings like a pipe: that is what the Hall is for. Chamber: is it a small bright space, or too large for its name? (its lines are longer than the Room's.) A change of Mode fades without a click | |
| E13 | Filter > Driven > Acid Squelch on a bass line of sixteenths: sweep the Cutoff, then turn the Drive up. Driven > Self-Oscillating Sine on an empty track with the song stopped: wait, then turn its Cutoff, down to 50 Hz too. Driven > Screaming Sweep on a loud saw, then Character to Clean on the same settings. Switch Character while a pad plays. A bright saw at Drive 24 dB: Quality 2x against 8x | Acid Squelch squelches at the cutoff and gets louder and thicker as it is driven, never quieter. The sine starts by itself within a few seconds at any Cutoff and stays in tune as the Cutoff moves. Screaming Sweep is louder than the same band-pass in Clean and screams at the cutoff. A change of Character fades without a click. 8x has less grit that doesn't follow the note than 2x | |
| E14 | Synth, Basic Shapes: LFO 1 at 25 Hz in a slot on Volume at full amount, and hold a note; then on Position; then on Pitch. A mono patch, legato between two keys | No buzz under the note in any of them (before stage 6 a fast LFO stepped 3,000 times a second and buzzed). The legato change of pitch is clean | |
| E17 | Synth: LFO 1 at 25 Hz on the Cutoff of a low-pass with the Resonance near 80 %, and hold a note. Osc 1 Warp on Sync with Envelope 2 on its amount, C6 held, at Quality 1x, 2x and 4x. Hold a chord and switch the Quality | No buzz under the note. The sync sweep whistles less at each Quality (the whistles that move against the sweep are aliases). The chord stops cleanly, without a click, and a key pressed just after plays | |
| E18 | Turn the wheel several notches on any knob, then Ctrl+Z once. The wheel on the Compressor's Look-Ahead while a drum loop plays. Right-click a device's switch (the Compressor's Auto Makeup, a part's title switch) and choose Automate; then let the lane flip it with the editor open | The knob goes back to where the burst started, in one step. One short gap after the burst, not one for each notch. The switch's lane shows and the switch did not flip at the right-click; as the song plays, the switch flips on screen with its lane | |
| E19 | Filter, a low-pass at 1 kHz: turn the Mix down. Compressor > Compress: put a point at -30 dB and drag it; open Shapes > Gate. A snare through the Limiter. During silence, select another device and come back. EQ: a band on Side under a wide pad. Multiband > Monitor: click to pause during a loud part, click again in a quiet one | The cut fills in on the picture as it does in the sound (about -6 dB left at 50 %). The point sits well inside the graph and is easy to take; the gate's step shows near the bottom left. Each hit's reduction shows in the history, however short. Back on the device, its history and meters are empty, not full of what played before. Two spectra, the middle's and the side's, in their curves' colours. The Monitor goes on from where it stopped, without a wide band of one level | |
| E20 | Synth > Bass > Acid Line: play a line and turn the Resonance up until it sings; hold a note and switch the filter's Character between Clean and Driven. Lead > Singing Filter played as a melody. Turn Osc 1's Warp amount with Sync, Bend, Pulse Width and Mirror chosen, then put Envelope 2 on it and hold a note. A slot from LFO 1 to the Cutoff, with one of Phazite's LFOs on the Cutoff too | The squelch turns into a scream without a click or a jump of level; the switch of Character has no dip and no ping. The filter's pitch is right on every key, its vibrato fades in, its glide is smooth. The wavetable's picture repeats, bends, narrows and mirrors with the knob, and sweeps while the note plays. The Cutoff's knob shows a dashed ring inside the solid one, and a dot that stays inside the dashed ring on high and low keys | |
| E21 | Click beside the Filter's dot, then drag from there. Shift-drag an EQ dot, pressing and letting go of Shift on the way. Drag a Delay's first echo, then double-click it. Right-click a synth envelope's point > Type a Value..., 50 ms. The wheel over an EQ dot, then over empty graph. A drum pad pressed near its bottom, then near its top | Nothing moves at the click; the dot follows from where it was. A fifth as far with Shift, no jump as Shift changes. Time and feedback back at their defaults (Source Control shows no change against a new Delay). The attack is 50 ms. The hint names the Q and it turns; elsewhere nothing turns. The pad sounds on the press, soft then full | |
| E22 | Drag the Devices view narrow on the Synth until its pages don't fit; choose a page from the More tab; click a page tab and press Space. Make the view short on the Saturator until Band is under a tab, and click its switch there. Look at the parts' titles | The tabs stay whole and a More tab lists the others, the one shown ticked and named on the tab. Space still plays the song. The Band switches from its tab, whose name dims while it is off, without changing the part shown. Titles in Title Case, faint while a part is off | |
| E23 | Synth presets: Keys > Soft E-Piano soft then hard; Keys > Pulse Organ with the mod wheel; Pad > Choir Pad with the wheel to full; Lead > Scream Lead and Bass > Ladder Bass; Lead > Sync Lead high with the wheel up. Compressor > Transient > More Punch on a drum loop. EQ > Dynamic > Boom Control on a bass. Delay > Creative > Stutter Hold: Freeze on at a phrase's end. Motion > Subtle Chorus | A bell at the start, a bark when hit hard. A steady tone; the wheel brings a slow sweep. Vowels, never a whistle. Bite and thickness at the loudness they had. A clean sync sweep. Sharper attacks, tails as they were (it peaks 4 dB over the loop: is that too much?). Only the boomy notes tamed. The last sixteenth repeats. Is Subtle Chorus subtle enough? | |
| E15 | EQ, Phase on Linear. A kick through a 48 dB low cut at 100 Hz, Linear against Minimum. A snare on two tracks (or a copy of one), one of them through a Linear EQ with a low cut and a bell, then the same in Minimum. EQ > Linear Phase > Master Air on a whole song. Switch Phase while the song plays. A bell's Gain swept by a lane in Linear | Linear: a faint swell just before each kick, none in Minimum, the low end thinned alike. The two snares add up full in Linear and thin or hollow in Minimum. Master Air: the rumble goes, a little air comes, the punch and the image stay; the editor shows the latency (85 ms at 48 kHz) and every track stays in time. The switch of Phase makes a short gap (the device is made anew) and no click after it. The swept bell moves in time with its lane, without steps or clicks | |
| E16 | A Filter on a track with no sound: Clean, Resonance at 100 %, and a lane on its Character that switches to Driven a few seconds in. Play; then export the same bars. A Delay at 2 s, Repitch: change its time while a click plays, then Freeze | The filter starts to sing at the lane's switch, live as in the export. The delay's echoes land on the new time, and the frozen loop is as long as the time shown | |

## What the owner's round after stage 6 built (from 2026-11-19)

| # | Check | Proves | Checked on |
|---|---|---|---|
| X1 | Right-click the master volume, a mixer fader, an EQ dot, a knob and a view's tab | Each menu opens at the pointer | |
| X2 | Right-click an effect's name in a mixer strip and point at Replace; pick one. The same on an instrument | The list opens without a click, and the pick replaces the device | |
| X3 | A mixer strip with a Compressor, an EQ and an effect with a long name | The green switches are in one column | |
| X4 | Drag the piano roll's velocity lane's edge up and down | "Velocity" is drawn once, never left behind | |
| X5 | Look at the inspector's title beside the browser's | Same inset, height and size | |
| X6 | Look along the transport bar; click Low Latency beside the CPU in the status bar, and press its key | Even gaps in groups; Low Latency lights while on; A/B shows once there is a version to compare with | |
| X7 | Look at the playlist's area: its tabs and its tools | The tabs read as tabs, the shown one joined to its view; a thin line stands before the tools | |
| X8 | Compressor, and a Multiband's band: right-click a hollow handle; drag it up and down; look at the default curve's corner readout | The line goes straight with the handle on its middle; it bows toward the pointer, never past its points or the edges; the corner reads 4.0:1 | |
| X9 | Right-click a point of the curve | Its menu opens at the pointer | |
| X10 | Compressor in Duck under a kick at 120 and at 174 BPM, in the dock and in a wide window | Smooth dips with their attack, hold and release, no stairs, no notches to silence between kicks | |
| X11 | Load Compressor > Noise Gate, Drum Bus Glue and Gentle Master, and Multiband > Upward Squash, on what they are for | They sound as they did; the gates open and close where they did | |
| X12 | Browser: Instruments, click Synth's chevron; click its name; press Enter on it | Its kinds of sound and your own presets in one list, no "Phazite" heading; the name only selects; Enter adds a default Synth | |
| X13 | Save a preset from an EQ's Presets menu; drag a track into the browser; save a container of effects as a preset | The browser opens Effects > EQ at the new preset; Track Presets opens at the track; Container appears at the top of Effects | |
| X14 | A Synth's Presets > Swap, then Down several times | One list, each preset tried in turn | |
| X15 | Without Phazite Sounds installed, open Sounds; install them | A row that downloads them; then Drums, Loops and the rest, nothing named "Phazite" | |
| X16 | Put a preset file at the top of Documents/Phazite/Presets; with presets saved for a plug-in, run the app with that plug-in not scanned, then scan | Other Presets shows after Track Presets and holds them; after the scan the plug-in's folder is under its row, with no restart | |
| X17 | Save a preset from a plug-in's own window while its row is open under Effects | It appears in the row at once; what was open and selected stays | |
| X18 | Play the song with unsaved changes and double-click an older version; press Back to Now; press N several times while playing | It changes at once on the beat with no bounce, "Looking at …" in the view and the transport bar, the title's star as it was; Back to Now gives the song, Undo and Redo as before; N switches with no gap | |
| X19 | With a version open: click a knob, scroll one at its end, press Escape in the middle of a drag; then drag a knob | Nothing happens for the first three ("Looking at …" stays); the drag shows "this is now the branch idea-N", Undo once returns to the version and is then greyed, Back to main gives the song | |
| X20 | With a version open: press Ctrl+S; close and open the project | The bar goes; the project is your song, never the old version | |
| X21 | With a version open: arm a track and record; drop a sound file on the playlist | The branch notice shows as recording starts and the take survives Ctrl+S; the clip lands on a new branch and the window still takes clicks | |
| X22 | A track in Latch, play, move a knob, press N; select a time range by hand, open a version, Back to Now; start a Swap on an open version | A/B is greyed, "Stop first", and after Stop the lane holds the move; the same range is selected; Back to Now reads "Finish swapping first" | |
| X23 | Settings: type "save" in the search; click Recording in the contents; scroll the list with the wheel across Recording Correction | Only the matching settings show, with counts in the contents; the list scrolls there and the marked group follows; the wheel scrolls past the field without changing it | |
| X24 | Settings, Audio, on real hardware: change the output device, the sample rate and the buffer while a song plays; Test Sound; with an ASIO interface, Driver Control Panel; plug a USB interface in and out with the window open; pick a device another program holds | Sound carries on at each change; a tone; the driver's window opens and the buffer shows after; the lists follow; the row says why and what played plays on, and Phazite starts with sound next time | |
| X25 | Settings: switch Theme to Light in its row, then back from the gear menu; change a setting and Reset Setting from its row's menu; Tab through the page | The window and the menu's tick follow each other; the thin line shows and goes; search, contents, then each row's control | |
| X26 | With any plug-in (best: one named as one of Phazite's devices, such as a VST3 called "Reverb"): save a preset from its window; look under the plug-in's row and under Phazite's device of that name in the browser, and in Swap on Phazite's device | The preset is in `Documents/Phazite/Presets/Plug-ins/<name>`, shows under the plug-in alone, and Phazite's device lists its own presets alone | |
| X27 | A song plays a sound file from its `Audio` folder, once plainly and once in a clip that is reversed or has a tempo of its own: write over that file with another sound from another program, wait a second, add a note anywhere | Both clips play the new sound (the reversed or stretched one after it shows "preparing" for a moment), and their waveforms show it | |

## What the owner's round of 2026-11-20 built

| # | Check | Proves | Checked on |
|---|---|---|---|
| Y1 | A sustained sound into a Reverb, then a Filter whose cutoff's lane goes from open at bar 1 to nearly closed at bar 3: play from bar 1 and press Space at bar 3; then click the ruler at bar 1; then play | The tail dies away dark, with no bright blip; the click moves the cutoff's knob to open; Play starts open | |
| Y2 | A kick on one track and a bass on another, Duck Under (bass under kick); set the kick's EQ Phase to Linear and play; switch Phase back and forth while it plays | The duck lands on each kick, with no late or clicky pumping; each switch is one short dip, no click, and the duck stays on the kick | |
| Y3 | While a song plays, choose a sidechain on a Compressor (its key's track with no latency), and take it away; delete the key's track | The Compressor's track plays on without a gap or a click each time | |
| Y4 | Press Ctrl+, : look at the whole window; resize the window; double-click the card's header; click Maximize | The window dims, its title bar and window buttons too; a centred card with the gear, "Settings", Maximize and Close, the keys in the search, which reads "Search settings"; the card follows the window; the header and the button make it as large as the window less a margin, and back | |
| Y5 | With the settings open: click the dimmed area; open them again and press Escape in the list, in a search with text, in the empty search | The click closes them and nothing behind reacts (no track selected, nothing muted); Escape closes from the list, clears the text and stays, and does nothing in the empty search | |
| Y6 | With the settings open: press Space and letters; Ctrl+S; F11; Ctrl+=; Alt+F4 | Nothing plays and no note sounds; the song saves; full screen; the interface grows; Phazite quits, asking about unsaved changes over the card | |
| Y7 | Open the Driver or Theme drop-down in the card; drag the line beside the contents, double-click it, close and open the settings; click the funnel and Modified; Tab from the search | The list opens over the card and picks; the width is kept, the double-click puts it back; only changed settings show, with their count; Tab lands on Clear or the funnel, the arrows move between them | |
| Y8 | Make the window narrower than about 880 px with the settings open | The contents hide and a button at the search's left lists the groups and Shortcuts | |
| Y9 | Put the settings beside VS Code's (Ctrl+, there) in the dark and the light theme; play a song and open the settings over it; with Narrator, open them | Same header, search, contents, titles, rows, tick boxes and drop-downs, but for the row of tabs (User, Workspace), which Phazite leaves out, and the icons; the playhead moves on behind, dimmed, and scrolling the settings stays smooth; Narrator says a dialog named Settings | |

## What One history built (2026-11-20)

| # | Check | Proves | Checked on |
|---|---|---|---|
| Z1 | Open a project with a few versions, work for half an hour with changes, and open the Versions view | No list called Local History; grey rows with a clock between the versions, each above the versions saved before it; the versions still read first | |
| Z2 | Click a row that says "N automatic saves"; click it again; press Return on it | It unfolds to a row for each, newest first, and folds again; the lines of the branches run through them unbroken | |
| Z3 | Point at an automatic save and click its arrow; press Ctrl+Z | The song is as it was then; Undo ("Restore the Automatic Save of ...") brings it back | |
| Z4 | The view's ... menu: untick Show Automatic Saves; look in Settings under Versions; tick it again there | The grey rows go and come back, and the menu and the setting follow each other | |
| Z5 | Switch to another branch, change something, discard it, and switch back | That automatic save's ring is in the other branch's column, and its row says "on" that branch | |

## What stage 5 built (from 2026-11-20)

| # | Check | Proves | Checked on |
|---|---|---|---|
| W1 | Load a plug-in with several parts (a sampler with instruments on channels 1 and 2) on a track, draw two notes, select one and set the inspector's Channel to 2; play | Each note plays its own part; the field shows 2 for that note, and Undo ("Change Channel") puts it back | |
| W2 | Set a MIDI keyboard to send on channel 3 and record a phrase with the sustain pedal into a plug-in with a part on channel 3; select the recorded notes | The part on channel 3 is heard while playing and from the take; the inspector shows Channel 3 | |
| W3 | Move the keyboard's pitch-bend wheel into a plug-in synth while holding a note; record it and play the take | The note bends as the wheel moves, and again from the take | |
| W4 | Import a MIDI file that holds program changes onto a plug-in with programs (or press a program button on the keyboard while recording), and play from the start, from after the change, and round a loop after it | The plug-in changes its program where the file says; starting after the change it is on that program at once; the loop does not load the program again each round; the title bar shows no unsaved change from playing | |
| W5 | Export that song twice | Both files are the same, and the program changes where the song says | |
| W6 | Record a part with the sustain pedal from a MIDI keyboard and open its clip; look at the list under the lane's chevron (beside it while the lane is folded), point at it, and choose Sustain Pedal (CC 64) from it; play; choose Delete All Sustain Pedal Values and play | The list reads Velocity with a dot before its arrow, and its tooltip names the pedal; the lane shows steps where the pedal went down and up; the notes ring as played; after Delete All the lane is empty and the notes end with their keys; Undo brings the pedal back | |
| W7 | Choose Pitch Bend; drag across the lane with Snap on, then with Alt held; right-drag from the middle line up to a corner; drag along the middle line; press Escape in the middle of a drag | One step for each grid line, then a fine line; a straight ramp shown while dragged; the bend back at none on the middle line (the hint reads 0%), at any height of the lane; Escape leaves the lane as it was, with nothing to undo | |
| W8 | Pick the Delete tool and drag across part of the lane; drag the line above the lane to make it taller; fold it with its chevron; select another clip and come back | The values passed over go, the stretch shown while dragged; the lane sizes and folds as the velocity lane did, its button still showing; the clip opens on the lane it was left on, a clip not seen before on Velocity | |
| W9 | Import a MIDI file with controllers on several channels and program changes; open the lane's menu | "In these clips" lists each with its channel; Program Change shows numbered marks; Channel and Other Controller choose others | |
| W10 | With a MIDI controller that has knobs: right-click a synth's knob and choose MIDI Learn; turn a hardware knob; turn it again; stop, then press Ctrl+Z | A notice says to move a knob and names the control; the first move links ("CC 21 on channel 1 now turns ..."), the next turns the knob on screen and the sound; Undo takes the whole sweep back, as "Change" and the control's name | |
| W11 | Save, close and open the project; turn the hardware knob; open the Project view (the bar down the left) and its MIDI Links; click the row, then its cross | The knob still turns the control; the row names the controller and what it turns, a click shows the device, the cross removes the link, and the knob then does nothing to it | |
| W12 | Link a knob to a mixer fader and one to a macro; put a track in Touch, play, and turn its linked knob; link the mod wheel to something and play notes while moving it | The fader and the macro move; a curve is written while the knob moves, and the lane takes over when it rests; the mod wheel no longer reaches the instrument, the notes still play | |
| W13 | Turn a knob in a plug-in's own window, press Ctrl+K and run MIDI Learn Last Touched Parameter, and turn a hardware knob twice; start MIDI Learn on a control and press its notice's Cancel | The plug-in's knob follows the hardware knob; Cancel ends learning and the next knob moved links nothing | |

## What the audit of the threads fixed (2026-11-20)

| # | Check | Proves | Checked on |
|---|---|---|---|
| T1 | A song with several Delays and Reverbs, the buffer at 64 samples: press Play; drag the playhead along the ruler while it plays | No dropout as it starts, nor at each place the playhead lands | |
| T2 | A drum sampler with a long sound file on one pad, ringing as the song plays: drop another file on a different pad, then add a note | The ringing pad isn't cut off | |
| T3 | A drum pad, or a one-shot in the Sampler, whose sound has a gap of silence in it, tuned or transposed two octaves down: play it | The part after the gap is heard, as in an export | |
| T4 | A large sampler plug-in (one that reads a library as a preset loads): switch its preset while the song plays, several times, quick presets and slow ones | Its sound drops out while a slow preset loads and comes back after; a quick one makes no gap; no note hangs; its slot never reads "Crashed" | |
| T5 | A compressor plug-in that tells its gain reduction as a parameter, in a saved song: play through it | The title bar shows no unsaved change, and the Versions view lists none | |
| T6 | Set a long audio clip to +12 semitones and choose Export Song at once; then again, and click Cancel while the bar is in its first half | The window answers all along and the bar moves; Cancel stops it at once, and no file is left in the project's Cache folder | |
| T7 | Export a large project as a DAWproject and click Cancel in its last stretch; export it again whole, open the file in 7-Zip and in Explorer, and in another DAW that reads DAWproject | The window closes within a moment and no `.dawproject` or temporary file is left in Renders; the whole one opens in all three, its audio beside `project.xml` | |
| T8 | Export a long song while music plays in another program | The other program's sound doesn't crackle, and Phazite's window answers while it exports | |
| T9 | Add a browser folder on a network share, disconnect the share, then remove that folder | The window answers at once, and the other folders' sounds are found as before | |
| T10 | Clean Up with many unused files: Delete; again with other files, and Cancel | A window with its progress after a second; Cancel stops between two files; the note says how many went | |
| T11 | With the Project view open, delete one of the song's audio files in Explorer and come back to Phazite | The file shows as missing within a moment | |
| T12 | Open a project whose audio is on a network share or in a synced folder; duplicate an audio clip; open a short one-shot in the audio clip editor | The window paints at once and the waveforms come a moment later; the copy's waveform is there at once; the one-shot's waveform is drawn in steps a level wide (known bug 224: say whether that will do) | |
| T13 | With the inspector closed, drag a rubber band over notes, then open the inspector; with the Devices view's tab behind another, hold Down in the playlist, then click its tab | It shows "N notes" for the last selection; the last track's instrument, scrolled to it | |
| T14 | Edit with the browser in the left panel, then open Versions | The changes are listed, and the bar's badge counted all along | |

## The icons' sizes and lines (2026-11-30)

Each icon is drawn by its design frame, its lines one weight at every size ([design/window.md](design/window.md)).

| # | Check | Proves | Checked on |
|---|---|---|---|
| IC1 | Look over the window at 100 % and at 150 %: the activity bar, the tools' rows, the browser's chevrons, the lower panel's corner buttons | Every icon's lines look as heavy as the next one's; the chevrons, the plus and the crosses are smaller than the folders and tools beside them, and none is too small to see | |
| IC2 | The arrow on the grid's button in an editor's tools; a clip's tags (the link on an alias, the metronome on a clip that follows the tempo) | The arrow is easy to see, and the tags' marks read, their lines not run together | |
| IC3 | The window's own buttons (Minimize, Maximize or Restore, Close) and the cross on a set filter chip in the browser | Each glyph is as big as it was, and as heavy as the others | |

## What the layer audit's pieces changed (2026-12-01)

Changes under the window that are meant to show nowhere, but for these ([layer-audit-checklist.md](layer-audit-checklist.md)).

| # | Check | Proves | Checked on |
|---|---|---|---|
| LA1 | With a plug-in's window open and focused, open the settings (Ctrl+,), click the plug-in's window and press Space, then a letter of the computer keyboard | The song doesn't start and no note plays while the settings show; once they close, both work again | |
| LA2 | Save a project while a slow plug-in's state is still awaited, with the settings open and the focus on a group in their list; press Space during the wait, then Esc | The song doesn't start; Esc stops the wait; the settings stay open | |
| LA3 | During a wait (an import of a long sound, or a save that waits on a plug-in), press Ctrl+, | The settings don't open; after the wait they do | |
| LA4 | Load a plug-in, then end its helper from the Task Manager (`PhaziteHost.exe`) | Phazite says at once that the plug-in stopped, and the song plays on without it; Reload brings it back | |
| LA5 | Start two exports of the same range one after the other, so that the second waits; cancel the first | The second starts in the same window; neither is taken for the other | |
| LA6 | Open a project with audio clips, some stretched, one reversed, one along a tempo ramp; zoom and scroll the playlist, and open a clip in the audio clip editor | The waveforms look as they did and fill in as the files are read | |
| LA7 | Type a value into a plug-in's parameter in the inspector and press Enter while the plug-in is slow to answer | After a second a window says it waits for the plug-in to read the value; the value then shows | |
| LA8 | With a few thousand sounds in the library, close and start Phazite, and type into the browser's search at once | Results come at once, before "Still looking through your sounds..." goes; their order doesn't jump when it does | |
| LA9 | Save a preset from a device's menu, then type its name into the browser's search | It is found at once, with its device and tags | |
| LA10 | Phazite Sounds on Windows: remove the pack and download it again; then have Phazite look for a newer version (the settings, Updates) | The download shows its progress and installs; the check answers as before | |
| LA11 | In the Compressor's editor, rest the pointer on Attack, then on the value under it, on the Compress page and on the Duck page; the same for Release; then on the Synth's Phase and the Saturator's High Cut | Each tooltip (and the hint bar) says what the control does before its range: Compress's Attack "how fast the gain goes down...", Duck's Release "the time the sound takes to come back...", Phase "Reset starts every oscillator...", High Cut "it plays an octave above the Low Cut at least..."; the value under a knob says the same as its knob | |
| LA12 | Open each device's editor once (all sixteen, the Synth's, the FM synth's and the Sampler's filter, envelope and LFO parts in particular), turn a knob, flip a switch and pick a choice in each | Every control moves the parameter its label names, and the three synths' parts look as they did | |
| LA13 | In the playlist: drag a section in its strip to another place, rename one, recolour one; drag a chord's edge in the chord lane; select a time range, then click a section; drag the loop on the ruler, toggle it from the top bar and by its key while the song plays with Follow on; change the tempo and the time signature (and Undo each) | Each shows where it went in the frame the drag ends, with no flash of the old place; the loop shows at once on every editor's ruler, also one that was hidden meanwhile; the grid lines, the ruler and the tempo lane follow the tempo and its Undo | |
| LA14 | In an automation lane: add a point, click another point, Undo; delete a point, select another, Undo; drag a rectangle over points; drag a lane's lower edge with a point selected | The point drawn as selected is the one Delete deletes, after each Undo too; points inside the rectangle light as it passes them; the drag stays smooth | |
| LA15 | In the piano roll, with ghost notes on and the Sustain lane showing: edit notes and sustain values in the clip shown, and in another clip (in the playlist, and with Undo); recolour and mute another track; draw a note past the clip's end | The notes, the ghosts' colours and the lane's values are always the song's; the clip's tint reaches the new note in the frame it is drawn | |
| LA16 | Zoom and scroll a song of many clips; change the tempo with audio clips that follow it and some that don't; add an effect to a track | Clips look as they did (waveforms too) and nothing blinks; scrolling is as smooth as before | |
| LA17 | In each device's graph (the EQ, the Multiband's bands, the Saturator, Stereo, the Vocoder, the Filter, Motion, Age, the Delay, the Reverb, the drum sampler's waveform, the Sampler, the Compressor's and the Limiter's history and curve, the synths' envelopes, LFOs and wavetables): move the pointer over its handles, drag one, press Escape in the middle of a drag, double-click and right-click a handle, turn the wheel over it | The handle under the pointer lights (one at a time) and its values show in the corner; each drag takes the handle it took before; Escape puts it back; after an Undo the handle under the pointer is the lit one without a move. In Motion's Chorus, switch Sync and rest on the picture again: the tooltip and the menu name Division, as the wheel turns it | |
| LA18 | Open the settings and read the rows of Hover Help, Auto Save, Bounce Each Version and Show Automatic Saves, then find the same four in the command palette and the shortcuts editor; search the settings for a word of each description; flip Computer Keyboard there and with its key | Each row says what its command says (Auto Save's no longer names another program); the search finds each; the Computer Keyboard's switch and its command follow each other | |
| LA19 | With the settings open: switch the keyboard's layout (Win+Space), plug a MIDI keyboard in and out, select another track of notes, switch Low Latency by its command's key | The settings follow each within a second, and show nothing stale when opened again; the window stays idle meanwhile (no fan, no stutter) | |
| LA20 | Preview a loop in the browser, then move the left panel into a window of its own (View) and back; the same with a preset swap open on a device; close the left panel while a loop previews; add a file to an open folder in Explorer with the left panel closed, then open it | The preview plays on and the swap stays open through the move; closing the panel stops the preview at once; the new file shows as the panel opens | |
| LA21 | Drag each divider (left panel, inspector, the editor dock's) to both ends and past them, and back in the same drag | Each stops, snaps shut and comes back where it did before | |
| LA22 | In the mixer and the inspector: add a send to a new return, turn its level in the strip and in the inspector, switch Pre/Post in both, remove it by the strip's right-click and by the inspector's ×; read what a track, a bus, a plain folder, a return with senders and a new return say under their names in the strip, in the inspector's Kind row and in the Devices view | The two send controls do the same and say the same in their tooltips; the kinds read "Bus: mixes its tracks", "Folder: scales its tracks", "Return: shares its effects", whole, in all three places; a return nothing sends to still says "Return: nothing sends to it yet" on its strip | |
| LA23 | In a channel's strip, in the Devices view's column and in a container's chain: drag an effect to another place, add one before it, remove one before it; drop an effect between two others; open a kept effect's menu and flip its switch | The list shows the new order at once with no flicker, the line shows where a drop will land as before, and each menu and switch acts on its own device; a compressor's slot shows its gain-reduction meter once the song has played | |
| LA24 | In the Versions view: with no project, a new project, a first version, changes since it, a branch, a merge with a clash, a version open and a version compared, read every text and button; save a version and unfold it; leave the view open for some minutes; switch the theme with it open | Every text, button and row is as before; the times ("now", "5 min") move on by themselves; the name field's prompt takes the new theme's grey | |
| LA25 | Use every way of arranging the window: each panel's button and key, a view dragged to another area and placed beside another, a panel maximised and put back, the left panel in a window of its own and back, the layouts for beats, mixing and the full window, Reset; quit and start again | Each does what it did, and the window comes back as it was left; the notices for a branch switched, a version opened and MIDI Learn read as before, with their buttons | |
| LA26 | In each time-line editor, do every drag once and once more with Escape in the middle: the playlist (move, copy with Ctrl, resize both ends, fade, crossfade, slip, Paint, Slice, a time range, Zoom, a marquee), the piano roll (move, resize, draw, paint, erase, mute, a marquee, the velocity lane's shift and ramp, a controller lane's draw), an automation lane and the tempo lane (move a point, bend a curve, draw, erase, a marquee), the audio clip editor (fades, slip, a warp marker), a chord stretched by its end, a section dragged, the loop and the playhead dragged on the ruler; drag past each edge so that the view scrolls | Each does what it did, with one step in Edit > Undo History; Escape puts everything back and leaves nothing to redo; the view scrolls while a drag is past an edge | |
| LA27 | In the browser: open several folders deep, select a row, scroll; then type a search and clear it, set a filter and clear it, start a Swap on a device and leave it, switch between Sounds, Presets and Plug-ins, and close and open the left panel; press a letter or an arrow at once after opening a big folder | After each, the same folders are open, the same row is selected and the list is scrolled where it was; the key pressed early acts once the rows are there | |
| LA28 | In the playlist: drag a clip past the right edge and past the bottom so that the view scrolls; drag a clip of a frozen track a step; click a clip, a track's header and an empty place in a lane; then press Down until the selected track is out of view; with the last track in view selected, click the Add Track button | The clip stays under the pointer in every frame while the view scrolls; the frozen track plays live again with no frame of its clip moved and still frosted; a click scrolls nothing; the key and the Add Track button bring the selected track into view | |
| LA29 | While a song with automation and a modulator plays: watch a channel strip's fader and pan follow, the master's loudness, the inspector, the Devices view, an automation lane's value, the title bar's Undo and Redo after an edit, the top bar and the status bar's readouts, the hint bar under the pointer and during a drag, a modulator's scope, the Progressions panel's play button; export a song and watch its progress; minimise the window for a while as it plays and restore it; stop, and leave the window alone | Each shows what it did, as often as before (the strips about eight times a second, the bars about four); after a restore everything is current within a moment; at rest with nothing turned, nothing repaints | |

## What the backlog's sweep changed (from 2026-12-02)

| # | Check | Proves | Checked on |
|---|---|---|---|
| BS1 | With two MIDI keyboards (or one and the computer keyboard), hold a key on each on the live track, then unplug the first keyboard | Only the first keyboard's note stops; the other sounds until its key is let go. If both hold the same key, it sounds until the second lets go | |
| BS2 | Put a Limiter on a loud master, open it and play | Its history shows each dip and release as a smooth line, as fine as the Compressor's | |
| BS3 | In the Compressor, point at the curve's bottom left point; then load "Gate under -40 dB" and point at its floor; then right-click a middle point, Type Values, enter `-30, -60` | The first reads "Out -60.0 dB"; the gate's floor reads "silence"; the typed point reads back -60.0 dB | |
| BS4 | In the Reverb's picture, press beside the pre-delay line and beside the corner point; in the Multiband's, beside a crossover line; right-click a line and choose Type a Value | A line is taken only close to it, a point from a little farther; the field opens on the line or the point it sets | |
| BS5 | Narrow the dock under a Saturator until its parts go onto pages | The curve narrows beside Drive and Colour first; the six shapes' names stay whole at every width | |
| BS6 | Bounce in Place a track several minutes long, and press Cancel as the bar nears its end | The window closes at once, and no `Bounced` file is left in the project's Cache folder | |
| BS7 | Select many points of a dense automation lane and type a value for them in the inspector | All take the value at once, as one undo step | |
| BS8 | Make a loop follow a slower tempo, so that it plays from a render; delete that `phaziteClip_*.wav` from the project's Cache folder in Explorer, then change something in the song | The clip is rendered again and sounds | |
| BS9 | Put a VST3 with programs on a track and a program change in its clip; play past it, pick another program in the plug-in's own window, then click the time bar after the program change. Click there once more | The plug-in is back on the song's program after the first click; the second changes nothing | |
| BS10 | Select a plug-in that has an on/off or a two-way parameter (a bypass, Mono/Stereo) among its first eight, and look at the Devices view | That parameter is a button that says the plug-in's own word for its value, and a click flips it as one undo step | |
| BS11 | Open a project with many or slow plug-ins and watch the status bar | It says "Loading N plug-ins" until they are in; pointing at it says that each is silent meanwhile | |
| BS12 | With no project open, open the settings and look at Recording, Count-In; then open a project | Count-In is greyed and takes no click with no project, and works with one. Any other switch still shows its tick in the frame of the click | |
| BS13 | With a pen or a finger, press and hold (a right-click) on a knob after having clicked elsewhere with the mouse | The menu opens under the pen, not where the mouse last clicked | |
| BS14 | Save a preset of an EQ into a folder named as one of Phazite's (Mixing), then open the Devices view's Presets menu | One list: the folders by name, yours beside Phazite's in Mixing, no "Your Presets" heading | |
| BS15 | Open a plug-in's window; save a preset for that plug-in from the Devices view; open the window's Plug-in menu, Load Preset, twice | The new preset is listed (at the second opening at the latest), and the window never stalls as the menu opens | |
| BS16 | In the mixer, press a pan knob and drag up past the top of the screen and on, then let go; again, pressing Esc before letting go; drag the tempo field down past the screen's bottom; drag a knob far past its end and turn back a little | The pointer hides while dragging, the value goes on past the edge, and the pointer comes back where it was pressed; with Esc the value is back too; the value moves at once on turning back | |
| BS17 | Drag a knob slowly, press Shift halfway and go on, then let go of Shift | No jump as Shift goes down or up; finer while it is held | |
| BS18 | Windows Settings, Accessibility, Visual effects: Animation effects off; start Phazite; scroll the playlist with the wheel, move the pointer onto and off the playlist, start a lesson | The view jumps where it glided, the scroll bar shows and goes without fading, the lesson's ring stands still, and the playhead still moves | |
| BS19 | In a project with a large Audio folder, File, Save As, to a new place; again, pressing Cancel in the progress window | A "Saving" window with Cancel shows after a second and the project opens from the copy when it is done; after Cancel nothing is left at the new place and the project is where it was | |
| BS20 | Add a VST3 installed for you alone (under your user folder), save, and open the `.phazite` file in a text editor | The plug-in's file reads `~/...`, and your user name appears nowhere in the file | |
| BS21 | Drag a clip to the playlist's right edge with the mouse moved quickly and hold it there; the same with a note in the piano roll and with an automation point in a lane; press Esc during the point's drag | The view scrolls evenly and what is dragged stays under the pointer; after Esc the point is back where it was and the view stays where it scrolled | |
| BS22 | Close Phazite, delete `Library index.bin` and `Library facts.txt` from its settings folder, start it with a large library and open the Loop, Tempo or Key filter at once; close it in the middle and start it again | The menu ends with "Still looking through your sounds..." until the reading is done, and the second start is done sooner than the first | |
| BS23 | Select a sound inside a folder under Favorites, then star another sound; scroll down in a large open folder, start a drum pad's Swap and press Esc | The first sound stays selected and doesn't play; after Esc the browser is scrolled where it was | |
| BS24 | Save a preset of a Drum Sampler with your own samples, then right-click it in the browser: Rename..., then Delete Preset; look in the Recycle Bin and restore it | The renamed preset loads its sounds; the deleted one and its folder of sounds are in the Recycle Bin, and after Restore it shows in the browser again and loads | |
| BS25 | Put one WAV on an audio clip, a Sampler and a Drum Sampler pad; change it in an audio editor and save it over itself; click back into Phazite and play | All three play the new sound, the clip's waveform is drawn anew, and the project doesn't show as unsaved | |
| BS26 | With a MIDI keyboard plugged in: Settings, click its switch under MIDI off, and unplug it at once | No crash; its row goes; plugged in again, it comes back switched off | |
| BS27 | Switch between the dark, the light and the high-contrast theme and look at the piano roll's keys, the clips' fades, the menus' shadows and the icons | All as before the sweep: nothing drawn in a colour of the wrong theme | |
| BS28 | Put a Multiband on a drum loop and an Age on a pad (a record, then a tape); play, turn every band's Threshold, Attack and Release while it plays, solo a band, switch Listen on; in Age turn Wow, Bass Mono and the band on and off | Both sound and show as before the sweep: no click as a setting moves, the meters and Age's turn and pitch readings follow | |
| BS29 | Freeze a track, export the song, save while a plug-in loads: watch the progress window; then rename one of your presets in the browser and delete another | The progress window shows and its Cancel works as before; the renamed preset's row shows its new name at once, the deleted one's row goes at once | |
| BS30 | Look at the activity bar's foot; then add a folder of more than 50,000 and fewer than 200,000 sounds to the browser and search for a name that only its last sounds have | The gear is alone at the foot (no round user icon above it); the sound is found, and no "Search covers the first" line shows | |
| BS31 | In another DAW that writes DAWproject files, give a song a time-signature change (7/8 from bar 5), export it, and import it with File > Import DAWproject | The new project's bars and grid follow the change from bar 5 on; a signature Phazite can't hold (5/32) is named in the notice of what was left out | |

## What the lower panel's round changed (2026-12-04)

| # | Check | Proves | Checked on |
|---|---|---|---|
| LP1 | Select a track with an instrument, three effects and a modulator, and press F6 | One Devices tab. Its column: the instrument first, with an instrument's icon where the effects have their switch, then the effects, + Effect, a line, "Modulators" and the chips. No track name or kind atop the column, and no headings that fold. With more effects than fit, the column scrolls | |
| LP2 | Click an effect's name in that column; click a device's name in the mixer on another track; click one of the master's | Each time the track whose devices show stays lit in the playlist and the mixer, less than a selected track (the master's strip for the master), though the device is what is selected | |
| LP3 | Open a MIDI clip at the first window size (1280 by 800, every panel showing) and look at the tab row; then maximize the window | The notes start right of the keys, with no column left of them. In the row after the tools: Key, Chord and the ghost. At the first size Select and Zoom are in More (…); maximized, every tool shows | |
| LP4 | Click Key and pick C minor, then Snap to Key in the same menu; click Chord and pick Maj7; click the ghost | The buttons read "C minor" with "snap" after it, and "Maj7"; the ghost is lit while the other tracks' notes show; the rows outside the key are shaded, and a click places the chord | |
| LP5 | Open More (…) at the row's end, Next Note, and choose a length and a velocity; click empty grid | Next Note says the length and velocity, and the note the click adds has them | |
| LP6 | Draw notes on a track without an instrument; then choose a synth from the button | "Choose instrument" shows first of the row's settings, in the warning colour; with the synth, it goes | |
| LP7 | Select an audio clip; drag the gain, click Normalize, Reverse and Follow tempo, set the tempo; then narrow the window and open More (…) | The audio is as wide as the editor, the clip's name and its file's name, rate and length at its foot. The fields read by their units (dB, st, ct, BPM), and each control does what it did down the left. Narrow, what left the row is in More: a field's item says its value and opens a field to type another in | |
| LP8 | With the piano roll showing a track's notes, select a bus, then a return, then click one of the master's devices in the mixer, then the track again | The Piano roll tab goes each time (F7 does nothing meanwhile) and the devices show; back on the track, the tab is back and the notes show again | |
| LP9 | Click a track's header, then one of its clips, then Ctrl-click another header, then press Up and Down; hide the lower panel and click a header | Devices, then the piano roll, then no change, then no change; the hidden panel stays hidden | |
| LP13 | Click a clip in the playlist and press Delete; undo; drag a clip to another bar; with the piano roll showing, press Down through the tracks past a folder and back up | Delete deletes the clip (the keys stay in the playlist though the piano roll shows); the drag moves the clip and changes no tab; the arrow keys go on selecting tracks as the Piano roll tab goes and comes back. With the lower panel in a window of its own, that window doesn't come to the front meanwhile | |
| LP10 | Move the Piano roll tab's neighbour away (drag Devices up beside Playlist), then select a bus | The lower panel stays where it is and says that a folder, a return and the master hold no clips; nothing in the window jumps. Reset View Places puts the tabs back | |
| LP11 | With Narrator on, press F6 on a few tracks | It says "Devices" and whose devices they are | |
| LP12 | Look at the ghost in the piano roll's row and the Reverse switch in the audio clip editor's, in the dark, the light and the high-contrast theme, at 100 % and 150 % | Both read as what they are, as sharp as the icons beside them | |

## What the round of 2026-12-07 built

| # | Check | Proves | Checked on |
|---|---|---|---|
| R7-1 | In Source Control on an example song: save a version, edit a note, undo; then Restore This Version of the first version; then close and open the project | The Changes list shows the edit, then goes empty; after the restore no changes are left; none after opening | |
| R7-2 | On a project of about 100 tracks with a version saved, edit a clip, turn a plug-in's knob in its own window, rename a track | The badge and the Changes list follow each within a moment, with no stall in the window | |
| DT1 | Build `PhaziteGallery` (`cmake --build --preset windows-debug --target PhaziteGallery`) and start `build\windows-debug\PhaziteGallery_artefacts\Debug\PhaziteGallery.exe`; click through every page in Dark, Light and High contrast, at 100 % and 200 % | Every page shows, nothing is cut off or overlaps, and the text is sharp at 200 % | |
| DT2 | With the gallery open, change `palette.accent` in `resources/design/dark.tokens.json` and save | The new accent shows in the gallery within a second, without a build | |
| DT3 | Break that file (delete a comma, then put a `hex` that doesn't match its components) and save each time | A red bar at the foot names the file, the line and what is wrong; the colours stay as they were; putting it right takes the bar away | |
| DT4 | File > Open Tokens Folder..., choose a copy of `resources/design` with one colour changed; then File > Open the Repository's Tokens | The copy's colour shows, then the repository's again | |
| DT5 | On the Controls page, turn the live knob and faders, type into the number field, press Tab through the controls; on Pieces of the window, open the menu and the modal card and close it with Escape | The controls work as in the app; focus rings show one at a time, and the column "Focused by the keyboard" shows each kind with its ring; the card opens over the gallery and closes | |
| DT6 | Change `ListRow.height` in `base.tokens.json` from 22 to 24, build Phazite (`cmake --build --preset windows-debug`) and start it; then put it back and build again | Lists in the app have taller rows. The build first makes the tokens' header (under two seconds), then compiles every part of the window again, because every UI file reads the sizes: about a minute and a half for Phazite and under a minute for the gallery on an 8-core PC | |
| DT7 | Start Phazite without changing any token, in each theme; Tab through a few controls | The window looks exactly as before in every theme, the focus rings too | |
| TT1 | Put a Tuner on an audio input's track; play a guitar's open strings, then a bass's low E | Each string is named in the right octave as it rings and decays; once tuned, the marker is steady | |
| TT2 | Play a chord on the guitar, then noise, into the Tuner | A dash, never a wrong note | |
| TT3 | Turn the Tuner's Mute on and off while playing | Silence goes out while the dial keeps reading; turning Mute off fades the sound back without a click | |
| TT4 | Type 432 in the Reference and play a 432 Hz tone; with Narrator on, focus the dial | "A4, in tune"; Narrator reads the note and the cents | |
| TT5 | Put Time on a drum loop: load `Time/Half Speed/Half-Time Bars`, switch Engage on and off on the beat, then turn it on halfway through a bar | Each bar's first half plays over the whole bar, an octave down, with no click; turned on mid-bar, the bar plays from its start | |
| TT6 | Load `Time/Stutter/Sixteenth Repeat`, then `Bar Starts`, then `Falling Repeats` on a synth line | Each beat's first sixteenth repeats; each bar's first beat repeats; each half bar's repeats fall an octave, gated | |
| TT7 | On a whole mix, load `Time/Tape Stop/Tape Stop` and switch Engage on, then off; then try `Slow Power Down` and `Quick Spin Down` | The tape winds down to silence, then catches up in time with no echo or doubling; the slow one holds its speed, then drops | |
| TT8 | Open Time's editor in the default dock; click each tab and drag the dot | Everything fits with no scrolling; Engage is large; each drag is one undo step | |
| TT9 | Put Time (Half Speed, then Stutter with Every, then Tape Stop) on a vocal with a 2 s gap; play it, then export it; also turn Engage on or off inside the gap. Then put a compressor with Look-Ahead before Time on a held sound and turn Look-Ahead off while it plays | Live and the export sound the same after the gap; with Look-Ahead turned off the sound goes on, never a second of silence | |
| RT1 | Put a Compressor on a bass, group it (Ctrl+G), choose the kick under Sidechain in its editor | The bass ducks under the kick; the container's slot in the mixer has the kick's colour stripe and says so in its tooltip | |
| RT2 | Ungroup it, group it again, duplicate the chain; then try to choose the bass's own track or its bus | The sidechain stays each time; the bass's own track and its bus are greyed, with why | |
| RT3 | Right-click a track's macro knob and choose Automate; draw a ramp in the lane and play | A lane "Modulators: Macro 1" shows; Modulate is greyed for the macro; what the macro moves follows the ramp while the knob turns | |
| RT4 | The same with a container's macro; then in Touch, turn the macro while it plays and let go | Its lane is named after the container; the hand takes over and is written, and the curve takes over again on release | |
| RT5 | Freeze the track, then add a point to a macro's lane | The track unfreezes | |
| RT6 | Put a linear-phase EQ before a filter that a macro turns; draw a sharp step on the macro's lane at a bar line where a drum hits | The filter's step lands on the hit as heard, not before it | |
| RT7 | On a bus's strip, turn up the send to a reverb return | The whole bus is heard in the reverb, once; Undo takes the send away | |
| RT8 | Choose another track, Fed, in Lead's Out menu; put a distortion on Fed. Then try to choose Lead in Fed's Out menu | Lead is heard through Fed's distortion and fader, in time with Fed's own notes; Lead is greyed in Fed's menu, with why | |
| RT9 | Solo Lead, then solo Fed instead, then solo a third track while a return plays into Fed | Lead soloed: Lead alone through Fed's effects, Fed's own clips silent, Fed's strip neither ringed nor faint. Fed soloed: both are heard. The third soloed: Fed's own sound is silent, the return is still heard. No click at any solo click while it plays | |
| RT10 | Bounce in Place a track that plays into another | It sounds the same as before; the new track's Out is the original's | |
| RT11 | Select a track that has an Out and choose New Bus from the Selected Tracks | It plays into the new bus; Undo brings its Out back | |
| RT12 | Export stems of a song where Lead plays into Fed and Fed is in a bus | The bus's stem holds Fed, Lead through Fed's effects and the bus's other tracks; Lead and Fed have no stems of their own; the stems together sound as the mix | |
| R7-3 | In Source Control: open a version and go Back to Now; Restore This Version, then Undo and Redo; restore one track from a version; switch branches and back, once while the song plays | Each time the song is the version's, its plug-ins keep their sounds, the master keeps its devices, modulators and view, Undo and Redo work, and each feels as quick as before | |
| R7-4 | Close the project, delete one file from the `Versions` folder beside it, open it and restore that version | The song keeps what the missing piece held and says what couldn't be read | |
| S1-1 | Switch a Sampler to Instrument mode and play | It is silent (nothing loads an instrument yet); the other modes play as before | |
| S1-2 | Once an SFZ piano loads: hold a chord under the pedal, let go of the keys, then the pedal | Notes ring until the pedal comes up, then the damper sounds play; no clicks | |
| S2-1 | Once the window can put an SFZ instrument on a sampler: put a large one on, press Undo, and put two others on before it has loaded | Memory falls back to what the last one needs (Task Manager), and the last one plays as soon as it is in; the window never stops | |
| S2-2 | Edit the SFZ file in a text editor (change a region's tuning), save it, and put it on a second sampler | Both samplers play the edited instrument | |
| S2-3 | In Source Control, export an old version whose instrument the song no longer uses | Its sampler is heard in the export | |
| S2-4 | Browse to a folder with an SFZ instrument; click its row, then double-click it | It shows with the instrument icon and plays nothing when clicked; the double-click gives a new track named after it, whose Sampler shows "N of M files read", then a map of its regions and a line of its size; notes play | |
| S2-5 | In that Sampler's editor click the line that says what was left out; press Copy, then Escape | A card lists what Phazite didn't read; the list pastes into a text editor; Escape closes the card | |
| S2-6 | Drag the `.sfz` from the browser over an audio track, a folder and a return in the playlist, then over an EQ's line and a Sampler's line in the Devices view, watching the hint bar; press Escape during one drag | Over the audio track, folder and return it says it goes on a new track and why; over the EQ's line that an SFZ instrument goes on a Sampler; over the Sampler's line nothing of the kind; after a drop or Escape the hint is gone | |
| S2-7 | Close Phazite, rename the instrument's folder, open the project; in the Project view use Locate... on the missing instrument, then Undo | The instrument shows as missing and its track is silent; Locate brings it back for every Sampler that named it; Undo puts the old path back | |
| S2-8 | Make the dock as narrow as it goes with a Sampler in Instrument mode showing | The instrument's menu, map and lines stay whole and reachable on its pages | |
| S3-1 | Put a large piano SFZ (hundreds of MB) on a Sampler and play pedalled chords and fast runs for a minute | No dropouts or clicks after the first half second; the memory Phazite takes stays far below the instrument's size | |
| S3-2 | While it plays, rename the instrument's folder in Explorer | Notes play their start and fade; one notice says its recordings couldn't be read | |
| S3-3 | Rename the folder back and choose Reload in the instrument's menu | Notes play whole again | |
| GP-1 | With the pack not installed (its release is out since 2026-12-08), double-click `Sampler/Keys/Grand Piano` in the browser; press Download | A small card asks whether to download Phazite Grand Piano, says its size and shows its progress; when it is in, the piano is on a new track and plays; one Undo takes it off | |
| GP-2 | Remove the pack's folder; drop the preset on a track, a mixer strip and the master, and pick it in a Sampler's Presets menu and in Swap; press Cancel or Escape each time, once in the middle of a download | The card each time; Cancel adds nothing, stops the download, and the preset isn't among the recent ones | |
| GP-3 | Look at the card in both themes, in a small and a large window | It is as big as what it asks, centred, with no Maximize; nothing is cut off | |
| GP-4 | Open a project that uses the piano on a PC without the pack | One notice; the track is silent; the Project view's row says the pack isn't installed and offers the download; after it, the piano plays without reopening | |
| GP-5 | Play a dense passage with the pedal, then single notes from the softest to the hardest | No dropouts, and the instrument's view counts no notes cut short; soft notes are quiet and dull, hard ones loud and bright, with no jump between neighbouring velocities | |
| GP-6 | Beside `FM/Keys/E-Piano` at the same fader | Single notes about 3 LU quieter, full chords peak near -3 dBFS | |
| GP-7 | The Welcome window's row of the piano while it downloads, and with the network off | Progress and Cancel; then that it couldn't be downloaded, with Try Again and the pack's page | |
| GP-8 | Under Sounds in the browser, open the pack's folder; search for a word of a recording's file name | The pack shows as a folder with its instrument; none of its 226 recordings is listed or found | |
| D2-1 | Drop a room's recording (any WAV of a clap in a room) on the Reverb's picture and play a dry sound through it | Mode shows Impulse and the file's name; it sounds like that room, about as loud as the Room space at the same Mix; nothing sounds before the dry sound; the readout and the hint say how long the sound is and the Decay handle stops at its end | |
| D2-2 | `Reverb/Shapes/Reverse Swell` on a vocal | A swell rises behind each phrase and stops cleanly | |
| D2-3 | `Reverb/Shapes/Gated Drums`, then `Short Gate`, on a snare loop | A dense room held, then cut; no click at the cut | |
| D2-4 | In Impulse, turn Size and Decay while it plays; then draw a lane on Decay | Each change is heard after a moment and glides in; no click, no dropout | |

### Free plug-ins (Get More Plug-ins and Sound Packs...), 2026-12-07

These need an internet connection.

| # | Check | Proves | Checked on |
|---|---|---|---|
| GP1 | Open **Get More Plug-ins and Sound Packs...** from the end of Effects in the browser, then from the gear's menu and from the command search; type "reverb" in its filter, click a license, and click **Open Its Page** on a linked row | The page lists the plug-ins by category with maker, license, size and notes; the filter narrows them; the license's text and the maker's page open in the web browser | |
| GP2 | Click **Install** on a small effect (gate12, say), then on another and **Cancel** halfway | The first shows "Cancel (n%)", then **Remove**, and is under Effects at once with no scan, and plays on a track. The cancelled one shows **Install** again with no error, and `Documents/Phazite/Plug-ins (work)` is empty | |
| GP3 | Put the installed effect on a track, click **Remove**; close the project and click **Remove** again | The first is refused ("Phazite or another program has one of its files open...") and the plug-in still plays; the second sends the folder to the recycle bin, the effect leaves Effects, and `Plug-ins (work)` is empty | |
| GP4 | Open the installed plug-in's folder in File Explorer, click **Remove**; close the Explorer window and click **Remove** again | The same refusal while the window is open (on some PCs Explorer holds nothing and Remove goes through: note which); then it is removed | |
| GP5 | Edit `installed.json` in an installed plug-in's folder so that its version differs from the list's, restart Phazite and click **Update** | The row says **Update**; afterwards the plug-in is in its folder once and the old one is in the recycle bin | |
| GP6 | On a PC whose Documents folder OneDrive backs up: install a plug-in and wait for OneDrive to sync; **Update** it, **Remove** it, install it again, choose "Free up space" on its folder in Explorer, and **Remove** it | No row ever says its folder "is a link to another place"; Update and Remove work; `Documents/Phazite/Plug-ins (work)` is empty at the end | |
| GP7 | Quit Phazite during a download, and again just after the download reaches 100 % | Phazite closes at once both times; on the next start the row reads **Install** (or **Remove**, if it was placed whole), and `Plug-ins (work)` is empty soon after | |
| GP8 | With the network off, click **Install** | The row says why it couldn't, and nothing is left in `Plug-ins` or `Plug-ins (work)` | |
| GP9 | Scan for Plug-ins: `Documents/Phazite/Plug-ins` is among the folders; remove it there and open the scan again | It is back: Phazite's own folder can't be lost by accident | |
| GP10 | Optional (it puts a folder in your recycle bin): run `phazite_tests.exe --test-suite=catalogue-recycle --no-skip` from a `windows-debug` build | It passes, and a folder of the test's is in the recycle bin | |

### Sound packs from the catalogue, 2026-12-08

These need an internet connection.

| # | Check | Proves | Checked on |
|---|---|---|---|
| SP1 | Open **Get More Sound Packs...** under Sounds, then **More sound packs...** on the Welcome window's Phazite Sounds page, then **Get More Plug-ins and Sound Packs...** from the command search; click each button over the list | The page shows its Sound Packs (Phazite's own two first), then each part alone; the Welcome window closes as the page opens | |
| SP2 | Install Spanish Classical Guitar (4.7 MB); play its program from Instruments | The row says Cancel (n%) then Remove; Sounds lists a "Spanish Classical Guitar" folder with the program alone; the guitar plays across the keys | |
| SP3 | Install Growlybass (160 MB) and Cancel halfway through the download, then again while it unpacks (**Cancel (Installing...)** on the page's row), and once more from the pack's card after asking for one of its presets; then quit Phazite while it unpacks | Nothing is left in `Documents/Phazite/Packs` or `Packs (work)`; Phazite quits at once | |
| SP4 | Search the browser for "release" or a note name with Emilyguitar installed | None of the pack's recordings is found; its programs are | |
| SP5 | Save a project that plays Ganjo, Remove the pack (the project closed), open the project | The Project view lists the program missing with Download; Download shows the pack's card and the program plays once it is in | |
| SP6 | Remove a pack while the open project plays it | The row says Phazite didn't remove it because the open project plays it, and nothing changes; after closing the project, Remove sends it to the recycle bin | |
| SP7 | Download a pack's zip in the web browser, make its Install fail (network off), then **Install from a File...** with that zip | The pack installs from the file | |
| SP8 | With a pack folder left by an earlier build (`Documents/Phazite/Packs/Phazite Sounds` without `installed.json`), open Help > Phazite Sounds | The row offers Download; after it the old folder is in the recycle bin and the new one in place | |
| SP9 | Ask for the Grand Piano preset, start its download, press Ctrl+comma, then close the settings | The pack's card shows again with its download still going; once installed, the preset is put | |
| SP10 | With a library folder added that holds `Documents\Phazite`, start an update of a pack and search for one of its files while it unpacks | Nothing from `Packs (work)` shows, and that folder isn't listed | |

### One word for one thing in the window's texts, 2026-12-08

| # | Check | Proves | Checked on |
|---|---|---|---|
| TM1 | Right-click a warp marker in an audio clip, a key change in the chord lane and the tempo lane; delete a slice in the Sampler and open the Edit menu | Each menu says **Delete** (Delete Warp Marker, Delete Key Change Here, Delete Tempo Changes) and does what Remove did; Undo is named "Undo Delete Slice" | |
| TM2 | Open the Stereo device, the synth's modulation targets, a track header's menu and the Saturator | "Output" (Stereo), "Level" (the synth's target), "Track Color" and "Color...", and no "Colour" or "Centre" anywhere in them | |
| TM3 | Open a modulator's rate list and the Time device's, and a drum pad's mode | Both lists read "4 bars", "1 bar", "1/2T", "1/4D" alike; the pad's mode is "One-Shot" | |
| TM4 | Rest the mouse on a knob whose value has a range, and tab to it with a screen reader on | One sentence that reads right from its first word ("From 20 Hz to 20 kHz, 1 kHz at first. Drag up or down...") | |
| TM5 | Change a track's volume, add a device named with a comma ("Drums, Left and Right") and two notes; open Source Control; select the line, then Restore it | The line reads as a list ("volume, + Drums, Left and Right and 2 notes"), selects whole, and Restore puts all of it back | |
| TM6 | Open the settings and search for "audio"; make the window narrow and open **Contents**; plug a MIDI device in and out with the settings open | Each row's heading names its group ("Audio: ..."); the Contents menu counts the rows found ("Audio (3)"); the MIDI inputs' rows come and go with the device, and the line for no inputs shows only with none | |
| TM7 | Start Swap on a drum pad and on a device (right-click, Swap) | The bar's title reads "Swap" and the pad's or the device's name as you wrote it, bold, not in capitals | |
| TM8 | Go through the lessons Make a Beat, Write Chords and Arrange a Song | Every step starts with a capital ("Press ...", "Search for ..."), names its command as the menus do, and a menu's path reads "Add > Song Outline" | |
| TM9 | With a Bluetooth output chosen, rest the mouse on the output and on the delay in the status bar; open the update window with an update waiting | Bluetooth's delay is "150 to 250 ms" in each place; the delay's tip names **Low Latency**; the update's sentence names the button under it | |
| TM10 | Change a project, end Phazite from the Task Manager, start it again; then save a project to a folder that refuses the write and close it | The question's buttons read **Restore Changes**, **Discard Changes** and **Open Last Saved Version**, and each does that; the failed save's message is two paragraphs, what went wrong first ("... The reason: ..."), then the question | |
| TM11 | A new project with no tracks: read the mixer's and the playlist's empty texts | They name the menus as they are ("Add > Add Track", "Help > Example Songs"): say if "Add > Add Track" reads badly | |

### Render Ahead (S7.11), 2026-12-09

Render Ahead is in Settings, Audio, and on at first. Each row is done with it on, and again with it off where the row
says so.

| # | Check | Proves | Checked on |
|---|---|---|---|
| RA1 | Open a busy song (many tracks of synths and effects), set the buffer to 128 samples and play it with Render Ahead on, then off | On, it plays without dropouts or crackles where off it drops out (or the CPU meter in the status bar reads far lower on) | |
| RA2 | Play from the start, from the middle, and again right after opening the project | No click and nothing missing at the start; it sounds as with Render Ahead off | |
| RA3 | While it plays, click in the ruler to jump, several times, into the middle of held notes and of a reverb's tail | What plays right after each jump is that place's sound, as with Render Ahead off | |
| RA4 | Set a loop of two bars over a busy part and let it go round several times | The wrap is seamless, every time | |
| RA5 | Change the tempo while it plays (type a new one; drag a tempo point in the tempo lane) | The song follows at once without a glitch; a held note may start again, softly | |
| RA6 | Hold a chord on the computer keyboard or a MIDI keyboard and press Stop, then do the same on a track playing a clip's long notes | The notes end as they do with Render Ahead off | |
| RA7 | Select a track nobody is playing and turn a knob of its synth or of an effect on it, once, then several times, while the song plays | The first turn is heard a moment late (under 0.07 s at a buffer of 256), the next turns at once; two seconds after the last, nothing changes in the sound | |
| RA8 | Play notes on the computer keyboard (or a MIDI keyboard) on the selected instrument track; then select another track while holding a note | No delay added to what you play; the held note ends at once when you let go, on the track it was played on | |
| RA9 | Arm a track with an audio input and monitor it; sing or play into it | What comes in is heard at once, with no added delay | |
| RA10 | Put a container with two chains on a track nobody plays and drag one chain's volume while the song plays | The first move may come a moment late; the rest of the drag follows the mouse at once | |
| RA11 | In RA1's busy song, put a compressor plug-in that shows its gain reduction on many of the tracks and play at 128 samples; then turn a knob in one compressor's window | No dropouts, as in RA1 (a plug-in's meter moving doesn't make its track play live, which would bring the dropouts back); the turn is heard as RA7 says | |

### The Compressor, the Saturator and the Synth made cheaper (S7.2), 2026-12-09

Each plays as it did before, within the golden renders' 0.05 dB (the Saturator and the Synth to the bit); these check
that no step of theirs went missing where a control moves.

| # | Check | Proves | Checked on |
|---|---|---|---|
| CS1 | On a drum loop, a Compressor in Compress mode: try each Character (Clean, VCA, FET, Opto, Tube) with Drive at 0 and above 0, and drag Threshold, Attack, Release and Output while it plays | It grips and lets go as before; the drags are smooth, with no zipper noise or clicks; Drive above 0 colours, at 0 it doesn't | |
| CS2 | The same Compressor in Duck mode with a kick as its sidechain, then in Transient mode with Punch and Sustain turned while it plays | The duck follows the kick as before; Punch and Sustain change the hits smoothly | |
| CS3 | A Saturator on a bass: each Shape (Soft, Tape, Tube, Hard, Fold, Crush), Drive and Color dragged while it plays, then Band on from 1 to 8 kHz, and each Quality | Each shape sounds as before; the drags are smooth; changing Quality or turning Band on and off makes no click | |
| CS4 | A Synth: hold a chord and sweep the cutoff with a 24 dB filter and some resonance, bend the pitch, move Pan, and play with glide on | The sweep and the bend are smooth (no steps or zipper), the pan moves evenly, the glide slides as before | |

## What the known bugs' round of 2026-12-09 fixed

| # | Check | Proves | Checked on |
|---|---|---|---|
| KB1 | Make a new project and change it, then Close, answer Save and choose a folder; press Cancel (or Escape) while the copy runs | The project stays open and unsaved, and Close asks again | |
| KB2 | With a plug-in that takes a while to give its state (a large sampler), choose Close and then quit at once | One "Save changes?" question; Save saves the project it names | |
| KB3 | Open a project kept on a network share (`\\server\share\...`) and play it | Its audio clips play their whole length | |
| KB4 | In that project, Save Preset of a drum sampler that has a pad sound of the project's own | The preset's folder holds the sound, and the preset plays it in another project | |
| KB5 | On a PC whose Documents folder is on a network share, download Phazite Grand Piano and load the Grand Piano preset | It plays the piano | |
| KB6 | Make a folder link to a project's folder (`mklink /J Link <project folder>` in a command prompt) and open the project through it | Its title and Open Recent name the folder it leads to; Save, Save Version and Clean Up work | |
| KB7 | Make a VST3 fail to load (one that times out as it opens, or refuses its layout) and open a project that uses it | Its slot says it didn't load and why; the Project view lists it as didn't load, not missing; Reload brings it back once the cause is gone | |
| KB8 | Turn a knob in a plug-in's own window, then delete the device at once and Undo; then the same with Ungroup on a container that holds a plug-in | The plug-in comes back with the knob where it was left | |
| KB9 | Open a project with several heavy instances of one plug-in (large states, such as a sampler with big libraries) | They all load; none is ended as hung | |
| KB10 | With the audio device at 44.1 kHz, export a song with a plug-in synth at 96 kHz, and change the device's rate or buffer during the export | The export sounds right to its end, and live playback afterwards plays at the device's rate | |
| KB11 | Import a DAWproject (from another DAW) in which one track holds both MIDI clips and audio clips | Two tracks come in, "X" with the notes and "X (audio)" right below it with the audio, in the same colour; both play | |
| KB12 | Arm an empty track and record audio; during the take, draw a MIDI clip on that track with the pencil, click the ruler to jump, record a little more and press Stop | One "X (audio)" track appears right below the track, in its colour, holding both takes; the track's arm switch stays lit until clicked off; one Undo takes the last take away | |
| KB13 | Dock an instrument with a Sampler and make the dock a third as wide; go through every mode and every page, Pitch and Voice under tabs | Every control shows whole, the sample's drawing small but there; at the full dock the editor looks as before | |
| KB14 | At the default dock, open a Drum Sampler's Pad page and click Solo; open the Synth at a narrow dock and look at its Envelope and LFO tabs | Solo shows whole and clicks; each envelope and LFO keeps its picture | |
| KB15 | In a project, change the sample of a clip whose audio was stretched (so its render is made again) and export at once | The export plays the clip, never a silence where it is | |
| KB16 | Change the settings of several VST3 plug-ins you use (instruments and effects, from several makers), save, close and open the project again | Each comes back with its settings | |

## The window's polish of 2026-12-10

| # | Check | Proves | Checked on |
|---|---|---|---|
| UP1 | Switch on Snap, Loop, the metronome and the computer keyboard, and Low Latency in the status bar, in the dark, the light and the high-contrast theme; then pick a tool in the playlist's row | Each switch that is on is washed in blue in a thin blue edge, its icon blue (in high contrast a faint yellow wash in a yellow edge, its icon yellow), and reads from across the room; the chosen tool is still filled solid, so a switch and a choice look different | |
| UP2 | Hover and press a switch that is on (Snap) in each theme; then press Tab until the keyboard's focus is on it | Its icon stays as clear under the pointer and while pressed; with the focus it shows the focus outline, a gap, then its own edge, in the high-contrast and the light theme too | |
| UP3 | Click a track's header, then click a clip on another track; try it on a sky-blue and a blue track side by side | The clicked track's header has a thick outline; after the clip's click its own track's header has a thin one (its devices show below) and the first has none; which track's devices show below is plain without reading names | |
| UP4 | Make eight tracks, one of each colour, in the dark and the light theme | Every header's colour is told apart from its neighbours at a glance, sky blue from blue too | |
| UP5 | Look at a track's arm switch next to a muted track's light | Off, the arm switch is a ring with a dot in it, not the muted light's hollow ring; armed, a red dot | |
| UP6 | In the mixer, look at a bus's strip and at a strip's sends to a return named "Reverb" | The bus strip has its Bus switch and no "Bus: mixes its tracks" under its name; the send reads "Reverb" on one line, without an arrow | |
| UP7 | Make aliases of a clip (Ctrl+Shift+drag) on a blue track | The link mark at each clip's top right is quiet, on the clip's own see-through colour, not a bright badge | |
| UP8 | Look at the top bar's right end in the light theme, with the song stopped | A speaker before the master's meter; the silent meter shows its outline | |
| UP9 | Look at Collapse All beside the playlist's Track button, collapse and expand | Two chevrons folding onto a line, and unfolding from it; neither reads as a close button | |

## Three looks, the first step: one structure (2026-12-12)

| # | Check | Proves | Checked on |
|---|---|---|---|
| TH1 | Look at the activity bar, the upper panel's tabs and a device editor's page tabs (the Synth at a narrow dock) in the dark, the light and the high-contrast theme; click into the piano roll, then the playlist | Every tab is a bare name or icon; the one that shows is bright with a line facing its content (at the activity bar's right edge, under a row's names); the playlist's or the piano roll's line turns the accent as you use it, the other's the text colour | |
| TH2 | Open the Compressor, Motion and Time; switch modes; then the Compressor's Character and a Multiband band's mode | Modes and choices are one framed control each, the option in effect on a chip inside the frame; nothing about them looks like a tab | |
| TH3 | Open an EQ; switch a band off and on, click band tabs, and drag a dot in the graph | One row of eight numbered dots matching the graph's; a band that is off is a ring; the selected band has a line in its colour under its dot | |
| TH4 | Open the Synth; add a matrix route from LFO 1 to the Cutoff; give a track a modulator on the Synth's Cutoff too; look at a 22-pixel matrix Amount knob and a send's knob | The matrix's ring is inside the knob's arcs, the modulator's outside them; every Synth knob's pointer is the same length with or without a route; the small knobs' pointers still read as lines; a drag on the outer ring changes the modulator's amount | |
| TH5 | Press Tab through a device's knobs | The focus lights a thin groove inside the arcs, never over a ring | |
| TH6 | Look at the transport bar; drag the tempo, open the time signature, type a place; narrow the window | The tempo, the signature, the place and the time are one box with faint lines between them, in larger digits that don't jitter; the time goes first as the window narrows, and nothing overlaps | |
| TH7 | Start an empty song; look at text across the window, the view titles and a settings group | The empty song's title is in a serif; text sizes step clearly (small, body, title, heading), with no size between them | |
| TH8 | Look at the activity bar's Versions icon and the status bar on a branch with changes; pick another branch from the Versions view and from the command search (Ctrl+K, "branch") | A clock turning back; the status bar names no branch; both ways pick a branch | |

## Three looks, the second step: the look apart from its mode (2026-12-12)

| # | Check | Proves | Checked on |
|---|---|---|---|
| TH9 | Choose each look in the gear's menu (Look) and in Settings > Appearance, in dark and light; then Mode: High Contrast, then back to Dark; restart Phazite | Both places show the same look; Porcelain and Slate draw as Classic; in high contrast the looks are greyed with the chosen one still ticked, and it comes back after; the look and the mode survive the restart | |
| TH10 | Give eight tracks, a section and a branch each colour; switch between dark and light; save, close and reopen the song | Every colour is told apart from its neighbours; switching recolours tracks, clips, headers, sections and branches at once; reopened, each has the colour it had | |
| TH11 | Import a DAWproject with coloured tracks and markers from another DAW; export one and open it there | Each colour comes in as the nearest of the eight; the exported tracks keep their colours in the other DAW | |
| TH12 | Look at Settings' tick boxes, the welcome's radio list and a device's tick box (the Delay's), in dark, light and high contrast; hover one, Tab to one, and look at a disabled one | One edge everywhere, a chosen radio only by its dot; the edge brightens under the pointer and takes the focus colour with the keyboard; a disabled one is the same control, fainter | |
| TH13 | On tracks of every colour, look at the record sign of an unarmed track and a muted track's ring, in the header, then in the mixer with the strip selected; switch an effect off and look at its power switch | Each off mark reads clearly on every colour and on the selected strip; the record sign and the muted ring are the same weight | |
| TH14 | Open the Compressor, the Multiband and the EQ at the default dock and a narrow one; open the Drum Sampler with long pad names | No label overlaps another or is cut but the Compressor's Look-Ahead; the EQ shows 100, 1k and 10k; a long pad name wraps to two lines and ends in an ellipsis | |

## Three looks, the third step: Porcelain (2026-12-13)

| # | Check | Proves | Checked on |
|---|---|---|---|
| TH15 | Choose Look: Porcelain in dark, then light; look across the window: the transport, the browser, the playlist, the mixer, a device, Settings | Plates on a grey table; buttons as thin tiles, tools as etched marks; every switch, chosen tool and option reads as on or off at a glance; no edge or shadow is cut at a panel's side | |
| TH16 | In Porcelain light, drag the dividers between the panels and resize the window; play a song with meters moving | The panels' shadows follow the cards at once, with no trail and no stutter; meters move as smoothly as in Classic | |
| TH17 | In Porcelain, turn knobs of every size (a device's, the mixer's pan), at Interface Size 100 %, 125 % and 150 %; in Classic dark, turn on Snap and set a browser filter | A knob's body stays clear of its ring and looks sharp at every size; Classic's switch and filter chip that are on show a clear blue edge | |
| TH18 | Choose Look: Slate in dark, then light; look across the window: the transport, the browser, the playlist, the mixer, a device, Settings | Square-cut slate panels parted by fine lines; buttons that change the music as stone keys, tools as engraved marks; the tempo and position in amber on a warm display; what is on lit amber (ochre in light) and on or off at a glance; the lamps in fern | |
| TH19 | In Slate dark, turn on Snap, an effect's power, a track's arm and Low Latency, and choose a tool; look at each lit key and lamp at Interface Size 100 %, 125 % and 150 %; drag a divider beside a lit key | Every glow stays inside its control and fades out before its edge, nothing cut square; each on state reads as on even where its glow is faint; the glow follows the drag with no stutter | |
| TH20 | In Slate, dark and light, zoom the playlist and the piano roll from whole bars to the finest grid | Bar, beat and step lines step down evenly in strength at every zoom, and the finest lines still show | |
| TH21 | In Slate, open the mixer of a song with many tracks and point at a + Effect and a + Send; then open an empty song; turn knobs of every size | The add slots are quiet at rest, as in Classic, and turn fern under the pointer; the empty song's + Track is still easy to find; knobs look sharp, each pointer in its arc's colour | |
| TH22 | Open the gallery (PhaziteGallery); choose each of the seven themes; look at the Controls page and the Window pieces page, at 100 % and 200 %; then in Phazite, in each look, press Tab until a track's arm, its mute and solo, the Add track row under the last track and the status bar's Low Latency (once off, once on) have the keyboard focus; then click in the lanes, and click the Add track row and a lamp | Every key, lamp, slot, chip, display and plate is drawn as the window draws it in that look (each button by its intent), none overlapping or cut; a focused lamp shows the focus outline round its holder, its light untouched, the focused Add track row the outline on its edge with its dashes inside it, and Low Latency the outline as a key has (on, its lit pill inside it), as in the gallery's Focused column and status row; a click gives neither the Add track row nor a lamp the outline | |

## The UI round of 2026-12-16 and 17

The owner's notes after the three looks and a design audit's shortlist ([changelog](changelog.md)).

| # | Check | Proves | Checked on |
|---|---|---|---|
| UR1 | At Interface Size 125 %, in Porcelain dark and light, resize the window a few times; look at the panels' rounded corners | No line of a panel's straight edge shows past its curve at any size; in light, the panel's shadow runs on round its corners | |
| UR2 | Open a song with many tracks in the mixer; roll the wheel over the strips without moving the mouse | The mixer keeps scrolling past pans, sends and faders, none of them changes and there is nothing to undo; rest half a second or move the mouse, then roll over a pan: it turns, one undo step | |
| UR3 | Roll the wheel on a knob in the mixer until it reaches its end | The mixer doesn't start scrolling | |
| UR4 | Scroll the Devices view and a device window with the wheel past an EQ's dots, the Filter's graph, the drum pads and the Multiband's monitor speed; double-click the monitor speed | Nothing changes as they pass and the view keeps scrolling; the double-click puts the speed back | |
| UR5 | In Settings and in the inspector, give a number field the keyboard focus, then scroll the list past it | Its value stays | |
| UR6 | In the piano roll, in each look and mode, look at the velocity lane and a controller lane; change the grid's step | Both lanes look like the grid above (its row colour, the clip's tint, the bar and beat lines), not like the panel; their lines follow the step at once | |
| UR7 | Select a long audio clip; Ctrl+wheel over a drum hit many times, then out | It zooms about the pointer with the hit staying under it, until single samples show as a line with dots; zooming out stops at the whole file | |
| UR8 | In the audio clip editor, roll the wheel up, down and sideways; drag the overview's lighter part and its ends | It scrolls along time and stops at the file's ends; the overview shows the file, the clip's part and its markers | |
| UR9 | Zoom in, change the gain, Undo, resize the lower panel; then select another audio clip; then View > Zoom to Fit | The view stays put through the first three; another clip opens whole; Zoom to Fit shows the whole file | |
| UR10 | With Snap on, drag a clip edge, a fade, a warp marker near a hit or the clip's end, and the audio so that a hit nears the clip's start; then the same holding Alt | Each jumps onto the hit or edge with a thin accent line while it holds; with Alt they go where the mouse puts them | |
| UR11 | Turn on Follow in the audio clip editor's tab row and play, with Scroll Continuously on and then off | The view follows the playhead within the file | |
| UR12 | In the playlist, zoom in as far as it goes on an audio clip and scroll along it | After a moment the waveform shows the samples' shape, not flat steps; scrolling never stutters while it reads | |
| UR13 | In the playlist, the piano roll and the audio clip editor, zoom from whole bars to the deepest; scroll so that a bar's start is just out of view; add a 7/8 bar and look across it | Beats are labelled (5.2), then sixteenths (5.2.3); the bar under the ruler's left edge keeps its number there until the next bar's number pushes it aside; labels never overlap, and a bar whose beats are too narrow has none | |
| UR14 | Drag a warp marker; drag the audio inside a clip | The hint bar says where the marker is and the stretch either side (×1.50 before it, ×1.00 after it); the audio moves with the pointer, as the playlist's Slip does | |
| UR15 | In Porcelain dark, look at the transport's and a device's buttons and the mixer's fader thumbs | No dark band under them; a faint light along a button's top edge | |
| UR16 | Arm a track; look at its arm and play switches, then mute and solo it, in each look and mode | Arm and play are the same size; lit, a solid disc with no black or white edge (in light a thin rim of its own colour); muted a ring, soloed a ring outside the light | |
| UR17 | In the mixer, look at a strip's arm, mute and solo and a device's power switch | They look like one family of round switches | |
| UR18 | Press Tab until the Add track row under the last track has the focus, in each look | A focus outline two pixels wide, the dashes inside it | |
| UR19 | In high contrast, turn on Snap, Loop and the metronome, and set a browser filter | Each is solid yellow with black text and icons | |
| UR20 | In Porcelain dark and light, open Settings, at Interface Size 100 % and 125 % | The card has Porcelain's round corners, its header on the card over a hairline that reaches both sides, a soft shadow in light only; the corners are clean at 125 % | |
| UR21 | Point at, press and Tab to the title bar's panel switches and the activity bar's settings icon, in Porcelain | A wash under the pointer and while pressed, and a focus outline when tabbed to | |
| UR22 | In Porcelain, look at a fader's track, a tick box and a radio list (Settings), dark and light | The fader's track is a groove; tick boxes and radios read as small fields with one thin border | |
| UR23 | In Slate, open the Drum Sampler, the EQ, the FM synth and a meter | Pads, graph wells, operator boxes and meters have squarer corners than in Classic | |
| UR24 | Look at the playlist's track headers in each look and mode | Neutral headers, each with a slim capsule of its track's colour and gaps between them; in light a thin darker rim, so yellow, orange and sky blue read clearly | |
| UR25 | Click a header; then select one of that track's effects in the Devices view and another track's header | The selected header shows a soft wash of its colour with no outline; the one whose devices show below keeps half the wash | |
| UR26 | Put tracks in a folder, and show a track's automation lane | The folder's rail runs unbroken from its header to its last track (and lane); a track's capsule runs down its lanes with no rim across the joins | |
| UR27 | Point at a header's left edge and click | The capsule lightens; the click opens the colour menu | |
| UR28 | Look at the lower panel's tab row while it shows the Devices view; rename the track; select the master | A capsule and the track's name after the tabs, which follows the rename; the master shows “Master” with no capsule; the Devices view has no colour bar | |
| UR29 | Open the piano roll on a track with no clip | Its corner says “No clip” | |
| UR30 | Look at the mixer's strips and the inspector's title, selected and not, in each look | A capsule across each strip's top, centred, and one beside the inspector's title, every one clearly visible | |
| UR31 | Start Phazite with no saved settings (or after deleting its settings file); open Settings, Look; choose Light | It opens in Porcelain, dark; the Look reads “Porcelain”; Light gives Porcelain light | |
| UR32 | Put a folder in a folder, with tracks in both, in the playlist; show a track's lanes | No row's line crosses a folder's rail; under each folder's last track the line runs under its rail and closes it | |
| UR33 | Play a song in Porcelain at 100 % and 125 %; watch the level strips on the track headers; let one clip | Their ends are round, the level's top moves smoothly, the clip light shows at the top | |
| UR34 | In Porcelain and Slate, dark and light, at 100 % and 125 %, look at the mixer and a device: keys, faders' thumbs, fields and the “+ Track”, “+ Effect”, “+ Send” slots; scroll them and switch looks | Each looks as before, the slots' dashes crisp and even; nothing flickers | |
| UR35 | In Porcelain, dark and light: with Devices showing, point at “Piano roll”; with Mixer showing, point at “Playlist”; press Tab until a view tab has the focus | The wash's and the focus ring's top-left corner run parallel with the panel's corner, an even band between them | |
| UR36 | In Porcelain, with Versions showing: point at the activity bar's Browser icon and the gear, the lower panel's X, the inspector's X and the Versions view's “…” | Each wash follows the corner of the panel it sits in | |
| UR37 | In Classic and Slate, do UR35 and UR36 | Everything exactly as before | |
| UR38 | In each look, open the piano roll; look at the velocity lane and the column under the keys beside it; choose a controller lane | The lane and its column are the editor's canvas (darker than the panel in the dark modes, whiter in the light), apart from the panel, with a thin line under the keys' edge | |
| UR39 | In each look, with the lane open, look at the chooser; add a controller value to the clip; choose Sustain Pedal; fold the lane | The chevron is alone on top and “Velocity ∨” a list across the column under it; a dot appears before the arrow, clear of it; the pedal's name ends in “…” and shows whole in its tooltip; folded, the list sits beside the chevron with its whole name | |
| UR40 | In Porcelain, narrow the window until the playlist's last tool reaches the panel's top-right corner; point at it | Its wash is rounder and follows the corner; the other tools are unchanged | |
| UR41 | In each look, fold the lane and point at its chevron in the panel's bottom-left corner; press Tab to it | No box or wash, the icon only brightens; the focus ring shows with the keyboard | |
| UR42 | In the light modes, give tracks yellow, orange, sky blue and grey, and look at their velocity stems and controller lines | Each reads clearly on the lane, the pale ones in a deeper shade of their colour, the others in their own; the dark modes unchanged | |
| UR43 | In Porcelain and Slate, open a Vocoder or a Compressor with a sidechain | Its sidechain list looks like the device's other lists; Classic unchanged | |
| UR44 | Move the lower panel and the inspector into windows of their own; point at a tab and the X | Their washes have a control's plain corners there | |
| UR45 | In the playlist, click a MIDI clip on track A; in the mixer, click the name of an effect on track B | The Piano roll and Devices tabs both show B, and the tab row names B under either tab | |
| UR46 | Click an empty spot of A's mixer strip | Both tabs show A, the piano roll A's clip | |
| UR47 | Click the master's limiter in the mixer; click an empty place in the playlist; click a track | Only the Devices tab, named “Master”; it stays so; the Piano roll tab comes back with the track | |
| UR48 | Select MIDI clips on two tracks; press a note in the second track's clip and hold, then press Escape; draw a note in the second clip | The tab row's name, the Devices tab and the Key button follow the second track and stay on one track after Escape | |
| UR49 | Drag a selected clip to another track | The Devices view, the tab row's name and the lit header follow it | |
| UR50 | Add a track, press Undo, then Redo; delete the clip the piano roll shows | Both tabs name one track after each; after the Redo the new track again; after the delete the piano roll shows what the track still holds | |
| UR51 | Look at the mixer in each look, dark and light | The colour mark runs across each strip's top, centred; in Porcelain the strips and the master are plates with 10 px corners nested in the card's, in Slate 2 px, Classic as before | |

## The device editors' round of 2026-12-18

The device editors on one frame, and the words they use ([changelog](changelog.md)).

| # | Check | Proves | Checked on |
|---|---|---|---|
| DUX1 | Add an EQ and look at it in the dock; click the tab of band 5 | The band tabs show each band's shape and number, off bands faint, the selected band underlined; the row under the graph shows band 5 | |
| DUX2 | In the EQ set band 3 to Low Cut, click its Dynamic switch and turn the knob in the Gain's place, then press Ctrl+Z; set it to Notch, then drag its Gain, roll the wheel on it, double-click it, click its value and rest the pointer on it; right-click it | For a cut the Dynamic switch is faint and doesn't turn on, and the knob is the Slope (12 to 48 dB/oct), one undo step; on a notch the Gain is faint and nothing changes it, its tooltip shows, and its menu opens | |
| DUX3 | In the EQ click Dynamic, then Ctrl+Z; click Dynamic again, set Amount to -9 dB and click Dynamic; right-click Dynamic | Amount and Threshold show in a row of their own and go with the Undo; off again, Amount is back at 0 and the undo step is "Band 3 Not Dynamic"; the right-click opens the menu to automate it and changes nothing | |
| DUX4 | Look at the EQ's right edge in Min, then click Lin; make the lower panel's Devices view a third as wide | Output, Min/Lin and the latency stand beside the graph, the latency in ms in Lin; at a third they move under the graph and nothing is cut | |
| DUX5 | Open the EQ in its own window | The band row in one line under a wide graph | |
| DUX6 | In the Delay switch Sync on and off; switch Link on; drag the left Time while another hand clicks Link (or Undo a Link change mid-drag) | Note and Time take turns in the same place; with Link on the right side's Time is faint and still; a control being dragged keeps showing until the mouse is up | |
| DUX7 | Look at the Reverb's High Cut Slope and rest the pointer on its 12 | Two buttons, 6 and 12; the tooltip says "High Cut Slope: 12 dB" | |
| DUX8 | On the Compressor: Compress, Duck and Transient | Compress shows Input and Output; Duck its Release Curve | |
| DUX9 | On the Multiband, look at the master band and under the bands' graph; open the Traces menu and the automation list | Input, Width, Drive, Ceiling, Hold, Slow Release, Release Curve, Output and a "Hears Mid" button; Look-Ahead and Band Mix under the graph; "Input/Output Gains" in the menu; "Master Output" and "Low Hold" in the list | |
| DUX10 | On the FM: the Tone tab (set an operator's Start Phase to 320°), the Scaling tab, page 2 | "Start Phase" strips whose name and value don't touch; "Key Scale"; a tab named "Pitch Envelope" | |
| DUX11 | Look at the Drum Sampler, the Saturator's band, Age, Motion's Stereo and Bass tab and the Vocoder | Sample Mode, Pad Velocity, Layer Mode and Filter Velocity; Low Cut and High Cut; Drive; Width; the Vocoder's Band Width, Width and Brightness | |
| DUX12 | Look at the corners of Time's picture | "Smooth 20%", "Gate 100%  Pitch 0 st", "Stop 400 ms  Curve 0%", "Start 150 ms", as the knobs write them | |
| DUX13 | Delete Phazite's settings and start it; un-maximize the window | It opens maximized; un-maximized it is 1280 x 800, centred | |
| DUX14 | Maximized, move the window to a second screen (Win+Shift+Right) and close it; start Phazite and un-maximize | It opens maximized on that screen, and un-maximized stays on it | |
| DUX15 | Add a Compressor at the default window and click Compress, Duck and Transient; in each, click More; drag Output and Auto Makeup in Duck, then right-click them | Each mode shows whole with no pages; Character's buttons show only in Compress and the Sidechain picker only in Duck; More shows Drive and the sidechain in Compress, the cuts and Listen in Duck; in Duck, Output and Auto Makeup are faint, a drag changes nothing and the menu opens | |
| DUX16 | Make the lower panel's Devices view a third as wide and look at the Compressor's three modes and the Filter; choose another mode and another filter type from their lists | The header takes a second row rather than cutting anything; the modes, Character and the Filter's types show as lists; a choice from a list changes the mode or type, one undo step | |
| DUX17 | Add a Filter and click each type's picture while a song plays through it; on a comb or vowel type look at Slope and Character; set Clean with Drive at 0 dB; roll the wheel on the Drive handle | Each picture lights and the sound changes; Slope and Character go faint on types they don't shape; Quality is faint while nothing is driven; the readout names Drive while the wheel turns | |
| DUX18 | Add a Synth at the default window and open Sound: on its first page click Sub and Noise twice at the same spot, then Osc 1; click Basic Shapes and pick another table; open the Filter page | Sound has two pages, "Osc 1 · Osc 2" and "Filter"; the tabs don't move as they are clicked, the second click stays on Sub and Noise; the table's name is beside the tabs while Osc 1 shows and changes with the pick; on the Filter page the Level stands beside the Filter's controls, with no tabs | |
| DUX19 | In the Synth open Envelopes & LFOs and click Envelope 3; in Matrix & Voice set a slot to LFO 1 to Pitch, then press Ctrl+Z; turn an LFO's Sync on and off | Envelope 3 says "not used" after the tabs, and an unused tab's name is faint, its tooltip saying why; LFO 1's tab brightens with the slot and fades again with the Undo; with Sync on the Rate knob is the Note, a division | |
| DUX20 | Maximize the window on a 1920 x 1080 screen with the Synth shown, then click Matrix & Voice; look at the FM synth's and the Sampler's filter, envelope and LFO | Sound shows whole beside Envelopes & LFOs, then Matrix & Voice beside Envelopes & LFOs; the FM and the Sampler read Type, Slope, Cutoff...; Attack Curve, Decay Curve, Release Curve; Shape, Rate, Depth, Target | |
| DUX21 | Add a Delay at the default window while a song plays; click Freeze; turn Sync on, then click Link; click More; maximize on a 1920 x 1080 screen | Everything shows without pages; the echoes hold while Freeze is lit; with Sync on the corner says only the time in ms; with Link on Note Right is faint and nothing moves as Link flips; More shows Transition; maximized, Main and More sit side by side with no More button | |
| DUX22 | Add a Reverb and click Room, Plate, Hall and Impulse; in Plate set a short Decay; in Impulse choose a sound shorter than the Decay, then click Reverse | Every mode shows its map, its seven knobs and Width at the end of the Decay and Size row; in Plate the strip over the map names the held-back Diffusion and Size; in Impulse Source and Choose Sound show under the map, Damping and Diffusion are faint, the strip names the sound and says "Sound x s, played whole"; with Reverse, Size goes faint | |

## Performance on other machines

Numbers and how to run the benchmarks are in [performance.md](performance.md).

| # | Check | Proves | Checked on |
|---|---|---|---|
| M1 | Run the benchmarks on a mid-range laptop, on battery and on power | The targets hold away from the development PC | |
| M2 | Time a cold start with a stopwatch: from the double-click to the window answering | The whole start, which the benchmark times only from inside | |

## Linux (roadmap step S8.3)

Needs a Linux desktop (Ubuntu 24.04 is what CI builds on). The app has never been run on Linux; only its tests have.

| # | Check | Proves | Checked on |
|---|---|---|---|
| L1 | Build `linux-release` and start the app | A window opens, in Inter, with menus and popups in the right place | |
| L2 | Choose an audio output and play an example song | Sound, without dropouts | |
| L3 | Scan for plug-ins and load a Linux VST3 | It plays in its helper process, and its window shows inside Phazite's | |
| L4 | Help > Phazite Sounds: download the pack | A Linux build can't download over HTTPS yet ([building.md](building.md)): the button opens the release's page in a browser; a pack unzipped by hand shows in the browser | |

ASIO is a registered trademark of Steinberg Media Technologies GmbH. VST is a registered trademark of Steinberg Media
Technologies GmbH.
