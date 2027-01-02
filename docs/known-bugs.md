# Known bugs

Bugs that were found and aren't fixed yet: how each shows, why it happens, and how to fix it. Fix them before v1 unless
the owner says otherwise. Add a bug here when it can't be fixed in the change that found it, and take it out in the
commit that fixes it. Races and allocations on the audio thread in code Phazite can't change (JUCE's) are in
[realtime-audit.md](realtime-audit.md) instead.

The entries keep the numbers they were given, so that the changelog, the tests and the commits that name them stay
right: 19 to 43 were seen while the quality audit's priorities were fixed, 44 to 133 came from the audit itself, 134
to 170 from the tests of stage 2 and the rest of stage 1, those from 171 to 190 were found while the known bugs were
fixed (2026-11-15 and 16), and those from 191 on since. Each fix has a line in the [changelog](changelog.md), under
"The known bugs". Rounds on 2026-11-19 and 2026-12-09 fixed what mattered to a user and could be fixed without the
owner; the second fixed 191, 212, 220, 221, 223, 235, 254, 255, 265, 266, 268, 272 to 274 and 276 to 279, and found
that 280 was not a bug. What stays, each entry saying why:

- **Waits for the owner:** 137, 197, 238, 249 and 250 for an answer or a rule; 196 is decided (2026-11-20:
  nothing is deleted by itself, and Free Up Space, roadmap step S4.4, frees the room by hand) and not built.
- **The written reason of a test's exception:** 136.
- **Seen once and not again in the runs made to find it:** 259, 275 and 310; 290, seen once on CI, not yet looked for.
- **A test that crashed twice, here and on CI, its cause not found:** 298.
- **Raised only by many test files in one process, which ctest never runs:** 287.
- **Found by reading, not seen or measured, and rare in use:** 218, 219 and 222 (what the audit of the threads,
  2026-11-20, left; what it only suspects is in the [backlog](backlog.md)), 230 (waits to be seen with a plug-in
  that shows it), 237, 239 (what is left of it waits for the other keyed elements' areas), 215, 253, 256, 260, 270,
  271, 284, 285, 288, 289, 302, 303, 304, 307, 308, 315 to 317 and 322.
- **Found as exports of a part were made, 2027-01-01, each small:** 320 (a click that a loop around a section often has)
  and 321 (a faint tick, measured in a test).
- **What the round of 2026-12-09 left, each more than a fix:** 211 (a fix was reviewed three times and
  not joined, each review finding a history it got wrong; the entry says what was learned), 282 (a layout of its own
  for each of three editors at a third of the dock) and 283 (older than the round, found by a review of its fixes:
  where a take goes when its track was removed is a choice of design).
- **What the device editors' round of 2026-12-18 left, more than a fix:** 286 (three parts each want joining to their
  neighbours, which moves them at every width).
- **Found by reading, only past the length a song can have:** 296.
- **Found as others were fixed, seen in a test, and older than them** (2026-12-25): 297, 300 and 301.
- **Found by a review, seen in a test, and rare in use** (2026-12-30): 309.
- **In JUCE's decoder of MP3s:** 305, too small to hear, and 306, only in files that few encoders make.
- **Seen as something else was tried, and harmless** (2026-12-31): 313 and 314.
- **Found by reading as new features were reviewed, seen in a test, and older than them** (2027-01-01): 318 and 319.

What is open and is not a bug (quality gaps, design changes, missing features, tests and structure) is in
[backlog.md](backlog.md).

## Plug-ins

- **230. A controller, the pitch bend or the channel's pressure may move the first parameter of a VST3 that has no
  MIDI mapping** (2026-11-20, found by reading JUCE while roadmap step S5.2 was reviewed; not reproduced, since both
  of the tests' VST3s are built with JUCE, which always has the mapping). Played live or from a clip into such a
  plug-in, the mod wheel, the pedal or the bend would set the parameter whose VST3 ID is 0 (often the plug-in's first)
  to the controller's value, and Phazite's copy of it. Why: JUCE's VST3 host looks each controller up in a table of the
  plug-in's MIDI mapping (`StoredMidiMapping`, `juce_VST3Common.h`), which starts with every entry at parameter ID 0
  and is filled only for a plug-in that has the mapping's interface (`updateMidiMappings()`,
  `juce_VST3PluginFormatImpl.h`); for one without it, "no parameter" is never stored, so every controller is sent on as
  a change of parameter 0. It was so before S5.2, for the controllers and the bend that already reached plug-ins. To
  fix: first see it, with a VST3 built without the interface (not with JUCE) among the plug-ins of roadmap step S3.4;
  then the helper leaves controllers, the bend and the channel's pressure out of what it hands a plug-in that has no
  mapping (the helper can ask the plug-in's own interfaces through `juce::ExtensionsVisitor`), as JUCE workaround, and
  the fault reported to JUCE.

- **218. Slow plug-ins make the whole song late: each has a block's length from its own hand-over.** Two plug-in
  effects in series that each take most of a block, at a small buffer, overrun the device's callback, and everything
  crackles, not those two alone. Why: `SandboxedProcessor::collect()` waits for a block's own length (a millisecond at
  least) from when that plug-in was handed its block, not from when the callback began; plug-ins in series, one handed
  its block late in the callback, and each stretch of a block cut at the loop's end get that time each. One that hangs
  costs one such wait and is skipped after it, so "never the song's" ([realtime-audit.md](realtime-audit.md), finding
  9) holds for a hang, not for slowness. To fix: the callback's own deadline (its start and its length, less a margin
  for the rest of the song) handed down in `devices::ProcessContext`, each plug-in waited for until the earlier of the
  two. It trades a late song for plug-ins that fall silent when what comes before them is slow, as a plug-in that runs
  inside a DAW never does: the owner's to decide.
- **222. A meter that a plug-in tells as a parameter from its own window's timer still counts as a value set by
  hand.** Phazite drops a change of a parameter that can't be automated when the plug-in tells it on its audio thread
  (JUCE workaround W58), which is where VST3's output parameters come from; one pushed from the plug-in's editor (its
  `performEdit` on the helper's message thread) can't be told from a knob turned there, and marks the song changed
  each time. To fix: needs the parameter's read-only flag, which JUCE's VST3 host doesn't hand on; or a parameter that
  changes many times a second with no gesture begun taken for a meter.
- **238. A plug-in's own move of a parameter whose curve has one point moves the point in the last undo step, not in a
  step of its own** (2026-11-22, found by reading while the automation's first piece of roadmap step S5.20 was built;
  not seen). A parameter automated by one point plays that point's value everywhere, so a value set by hand moves the
  point (`moveOnlyPoint()`, `src/song/automation/Automation.cpp`). A control's change does it in the control's own
  step; a value the plug-in sets itself (its own window's knob, its own preset) comes from its helper
  (`PluginInstances::listen()`, `onParameterChanged`, `src/player/plugins/PluginInstances.cpp`), which stores the
  plug-in's value outside the history and tells the song (`tellValueSetByHand (..., true)`), and the automation's
  watcher then moves the point (`AutomationWatcher::valueSetByHand()`) through the song's undo history but with no
  step of its own. The song's history puts such a change into its open step, the step done last, unless a new one was
  begun (`SongHistory::record()`). So the point's move joins whatever step was last, named for something else; an
  Undo of that step takes the point back while the plug-in keeps its value (its lane and its sound then disagree until
  the next move); and after an Undo, which leaves no step open, the move becomes a new step with no name, and the Redo
  is lost (a new step drops the steps to redo). To fix: move the point outside the history as the
  plug-in's value is stored (both are the plug-in's own, which the next save stores), or in a step of its own named
  for the parameter, begun only when the point moves; then a test that turns a test plug-in's own parameter
  (`tests/TestPlugin.h`: `setGain()`) after an Undo and checks the Redo and the steps' names.
- **300. Right after a preset, Phazite goes by a plug-in's values from before it, until the plug-in has told the new
  ones** (2026-12-25, found by reading and in a test as what a preset sets of a plug-in was mended; older than that). A
  plug-in tells what a state set once it has taken it: a few hundredths of a second later for most, a second or more for a
  heavy one, and once it is reloaded for one that has crashed. What is done of a parameter meanwhile goes wrong in five
  ways:
  - Set by hand, by a knob or by `device.setParameters` right after `preset.load`, its Undo gives back the value from
    before the preset, not the preset's.
  - Set by hand to just the value it had before, it isn't set, and has the preset's.
  - Automated, and the automation undone again, it is given the value from before the preset.
  - Automated, it has the value from before the preset stored over the preset's by an Auto Save, a copy of its track or
    another preset (which its Undo then gives back).
  - Moved by automation, it is stored where it was moved to as if set by hand so, if a save asks the plug-in for its state
    before it has told (a script that loads a preset and saves), until the next save.

  Why: Phazite's own copy of each value (`HostedPlugin::getParameterValue()`) is from before the state until the plug-in
  tells it, and only those that the engine moved as the state was given count as still to come (`comesWithState`,
  `knowsValueSetByHand()`: `src/player/plugins/internal/HostedPlugin.h`). To fix: the helper's answer that the plug-in took
  a state or a program (`src/host/core/Host.cpp`) brings every parameter's value as it left them, and until it is in, each
  not set by hand since counts as still to come: nothing stores it or gives it back, and a value set by hand is set whatever
  it is (`setValueSetByHand()`, `src/song/devices/Parameters.cpp`, which asks `LoadedPlugin`). `SetState::moved` then goes,
  and with it the mark that a damaged state, which sets nothing, leaves on until a value is set. The Undo of the first needs
  one thing more: the preset's value, once told, in place of the one kept in the history's step. The plug-in can't be asked
  as the step is undone, and giving it the preset's state again would throw away what was changed in its own window since.
- **301. A plug-in's knob in Phazite shows the value set by hand after a program change in the song has set another, until
  the song is saved** (2026-12-25, seen in a test as what a save stores of such a value was mended; older than that). Turned
  then, it starts from the value it shows, and set to just that value it isn't set: the plug-in keeps the program's. A
  parameter never set by hand shows the program's value at once. Why: a control reads the song's value where the song sets
  the parameter (`getValueSetByHand()`, `src/song/devices/Parameters.cpp`), and a program that is played changes nothing of
  the song until a save stores it, so that playing makes no unsaved change. To fix: a parameter that such a program has set
  since is read from the plug-in (`HostedPlugin::parameterSetByProgram()` marks it, a value or a state given unmarks it),
  and a value set by hand over it first stores the program's outside the undo history, for its Undo to come back to.
- **302. A program change that the song played just before a plug-in is given settings can be set over them**
  (2026-12-25, found by reading as Back to Now was mended; older than that). The plug-in is on that program then, with
  its settings, and the next save stores them. Why: the helper's audio thread leaves a program change for its message
  thread, which sets it at its next tick, up to 33 ms later (`programPlayed`, `src/host/core/Instance.h`). A state or a
  program that Phazite gives the plug-in meanwhile (a preset, an Undo, a version opened, Back to Now) is set first, and the
  older program after it. A version opened as the song plays, or Now again, puts it right where its own notes hold a
  program there, which is sent after both. Dropping the program left as a state comes in isn't the fix: a state that waits
  in the helper behind another plug-in's would take away a program change played after it was given. To fix: each block
  says how many states, programs and values the plug-in had been given as it was handed over (`BlockInfo`, from
  `RemoteInstance::countGiven()`), a program change kept from a block that wasn't played keeping that block's count. The
  helper sets a program once it has what was given before it, and not where a state or a program given later is in. With
  tests in `tests/SandboxTests.cpp` of both orders.
- **303. What a plug-in's own window changes without a word is missed by versions, copies and presets** (2026-12-25,
  found by reading as Back to Now was mended; older than that). Many plug-ins don't say that their window changed their
  settings, a sample loaded into a sampler say. A save asks every plug-in for its settings, and Auto Save those whose
  window is open or was. The other commands that read them (a version opened, a track or a device copied, a preset
  saved) ask only the plug-ins that said they changed, and Back to Now asks none. Until a save has asked, such a change
  - made before a version opens that holds the plug-in differently is lost at Back to Now;
  - made while a version is open stays in the plug-in at Back to Now where both hold it alike, and the next save writes it
    over Now's settings;
  - isn't in a copy of the track or the device, nor in a preset saved.

  To fix, two things together: (a) the commands' wait (`ProjectSession::withPluginStates()`) asks those that may have
  changed too (`HostedPlugin::mayHaveChangedState()`), but not one that didn't answer when last asked. That is a kind of
  its own in `HostedPlugin::Ask`, as a store goes on asking only those that said so. (b) `HostedPlugin::getStrayed()` counts
  a window open, or opened or closed since `keepAsSong()`, as a change of the plug-in's own. Without (a), (b) would lose
  such a change at every version opened. The price is that a plug-in whose window is open is asked before each of these
  commands, and is given its settings again at each version opened. With tests in `tests/VersionsOpenTests.cpp` of a
  stand-in that changes without a word, before a version opens and while one is open, and of its track copied.

## Projects

- **249. Folders in folders can make a song's file deeper than Phazite's reader opens.** Each folder in a folder adds a
  level to the file (`TRACK` in `TRACK`), and nothing in the model limits how many (`moveTrackIntoFolder()`,
  `insertFolder()`, `src/song/arrangement/Tracks.cpp`, refuse only a folder moved into itself). A song's file holds
  `PHAZITE`, `TRACKS` and a top track (3 levels), then one level for each folder it is in, then at most 4 for what a
  track holds (`CONTAINER`, `CHAIN`, `DEVICE` and its `VALUES` or `SOUNDS`; a clip and its notes are 2; a lane, a
  modulator and its modulations 2). Containers don't nest (`canGroupIntoContainer()` takes no container), so 2 + 2
  levels is the most a track's devices add. With 250 folders in folders the deepest element is at level 257, which the
  reader refuses ("nested more than 256 deep": `src/song/base/internal/XmlReader.h`, `Limits::mostDepth`), so a song
  saved so can't be opened again. No one builds 250 folders by hand, but a script or a paste of a folder into its copy
  can. To fix: the model refuses an edit that would put a track 250 or more folders deep (`moveTrackIntoFolder()`,
  `insertFolder()`, a paste and a duplicate of a folder), and the user is told "Folders can't be nested more than 249 deep";
  with a test of the deepest folder that saves and opens again, and one past it that is refused.
- **250. Clean Up counts no audio of a backup or an autosave the reader refuses, so its audio is offered as unused.**
  `src/song/project/UnusedAudio.cpp` reads each
  saved file for the sound files it names; a file the reader refuses names none, and the audio only it used is listed as
  unused, and can be deleted. It was so before for what JUCE's reader refused; Phazite's reader refuses more (a file cut
  short, a malformed tag: `docs/project-format.md`, section 2). To fix, as for a version that can't be read whole:
  nothing is offered while a saved file can't be read, and the file is named ("Backup 3 can't be read: keep or remove
  it first"); or the user says that file doesn't count. The owner's choice.



- **288. A DAWproject read back can take a track for another where neither has a name of its own** (2026-12-23, found by
  reading). Where the other program gave the tracks ids of its own, `Reader::take()` (`src/song/project/DawProjectReader.cpp`)
  matches them by name. A track without a name is called by its instrument's preset, so a preset loaded since the export
  leaves the file's track unmatched ("Acid Bass", now "Warm Pad"): the song's track goes, with its devices, and the
  file's comes in as a new one; and of two called "Synth" and "Synth 2", a change to one can match the other's. A track
  renamed since the export always did the same. An Undo puts all of it back, and an import against the version it was
  exported from is safe. To fix it: match what a name leaves by the tracks' order and what they hold, or write a name of
  each track's own that both files keep.
- **315. A project file renamed to begin with "~" has its autosave and backups written elsewhere on Linux and macOS**
  (2026-12-31, found by reading). There `juce::File::getChildFile()` takes a name that begins with "~" for the path of a
  user's home folder, whatever folder it is asked of. Phazite gives no file such a name (`makeUsableFileName()`,
  `src/song/base/WholeFile.h`), but a user can rename `Song.phazite` to `~Song.phazite`. Its autosave
  (`Project::getAutosaveFile()`), its backups and what its takes write down for a crash
  (`Project::getNewTakeJournalFile()`, all in `src/song/project/Project.cpp`) then go into the folder Phazite was
  started in, not into the project's `Backups`, where another project of that name finds them too. To fix it: make a
  file of a folder and a name in one function of the model's, which joins the two as text, and use it wherever the name
  comes from a file's; with a test of a project renamed so.

## Versions

- **196. Nothing frees the room of the versions' store yet: a project's `Versions` folder only grows.** Decided on
  2026-11-20 (the owner): the store deletes nothing by itself, ever; the room is freed by hand, by a command, Free Up
  Space (roadmap step S4.4), which lists what it would remove and works only in a history one computer has written.
  What follows is the state of the code, and why the sweep's own letting go stays off. An undone version, a
  deleted branch's versions and the song left on it, the snapshots Local History no longer lists, and their bounces and
  edited messages keep their room for ever. Recover Lost Versions stops offering them after 30 days, and the room the
  Project view shows never falls but by Delete Bounce. The weekly sweep runs (it walks what is named, says when it can't
  be sure, and joins this computer's packs by size, so their count stays small), but its letting go is off in the
  product (`sweepLetsGo` in `src/song/versions/internal/StoreSweep.h`; the tests turn it on with `SweepLetsGo`). Why:
  three reviews of S4.4 each found a way for the letting go to lose work that two computers sharing a folder need, and
  the copying that should stop it isn't sound yet:
  - a song recovered from another computer's log, named only in this computer's records, was never copied into this
    computer's packs, so the other computer's sweep could take it (the copy now takes the songs the branches name and
    the merges whole songs hold, but nothing proves the list of what a computer names is complete);
  - two computers: before either may delete a piece of its own, every version and song the other's history names must
    be in the other's own packs, and that must hold for every command that starts naming one, on both computers,
    whatever has arrived through the sync;
  - one computer id on two machines (a settings folder carried by a roaming profile or a restored backup) makes the two
    one writer, so one's sweep deletes what the other needs; binding the id to the machine gave every existing install
    a new id at its first run (and again after a CPU swap on Windows, or a BIOS update on Linux), which hides the songs
    left on branches and Local History filed under the old one;
  - the first copy is the size of a whole history: it must never make a save or Save As wait behind it on the message
    thread;
  - a clock once set ahead keeps this computer's stamps ahead until real time passes them (the stamps' floor is never
    lowered, so that a clock set back can't make new work look old): new versions show as saved "now" for as long, and
    Local History isn't thinned meanwhile; the letting go, which goes by the stamps, must decide how far it trusts a
    stamp ahead of the clock (a version's shown time is its stamp);
  - what a project's file, its autosave and its backups name as the version the song grew from
    (`findVersionsNamedByProject()`) is not yet among what the sweep's walk takes as named.

  To fix, the plan (Free Up Space, by hand): let go only in a history that one computer alone has ever written to (every pack's writer, every
  branch record, log and `local/` folder is this computer's), which takes the two-computer cases out by construction
  and covers most projects; a history two computers share is not swept until collaboration is designed. That still
  needs the list of what a computer's records name taken from one place that the walk uses, with a test for each
  command that starts naming a version or a song; the rule for stamps ahead of the clock; what the project's file
  names among the roots; and its own review. Found by the reviews of S4.3 and S4.4 (2026-11-17).
- **197. A history written by a build before S4.4 is not read.** The packs' layout changed (an entry holds when its piece
  was written, a pack who wrote it, and a pack's name takes its writer in): a project whose `Versions` folder an earlier
  build wrote lists its branches, but their versions and its Local History can't be read, and Clean Up Unused Audio
  offers nothing while such a pack is in the folder. Nothing of the old history is deleted or written over, and the
  song opens and saves versions as ever. Phazite keeps no backward compatibility yet, so this is as decided; it is
  entered so that it is not a surprise. To fix, if the owner wants the old histories: a reader of the old layout that
  writes each old pack again in the new one, once, as a history opens.
- **211. A merge can make two items one where the other line merged a later version of a line than the one this line
  grew from** (found by the reviews of known bug 199's fix, 2026-11-19; older than it). idea-2 keeps P (Pad at n), then
  P' (Rhodes added at n+1). C, counting from the same place, made Keys at n and merges P': its merge gives Pad a new
  ID (recorded, n to n+2). D was made from P, adds Bass at n+1 and merges C; the parting is P. C's record is never
  read, so C's Keys at n is taken for the parting's Pad (Keys and Pad become one item, with clashes where D edited
  Pad) and C's Pad comes in again at n+2. Both songs hold each ID once, so the check that refuses a merge which would
  put two items under one ID (199's fix) doesn't see it. Likewise where merges crossed and two versions could be the
  parting: the newest is chosen, and the records of merges that only the other one follows go unread. Why:
  `findRenumbering()` (`src/song/versions/VersionHistory.cpp`) keeps a merge's records only if the other head
  follows the merged-in version; a merge of a version after the parting on a third line is dropped.
  A fix was built and reviewed three times in the round of 2026-12-09 and not joined, as each review found a history
  it got wrong. It read such a later merge's records along the way from the parting to the merged-in version, a
  merge on the way through its second parent where its first doesn't follow the parting. That fixes the history
  above, but a merge on the way can hold the parting's items under its first parent's IDs, by a translation it worked
  out from its first parent's merges and didn't record (a merge's record keeps only its crossings and the IDs it gave
  anew): the later merge's record is then read against the wrong IDs, and two items become one with no clash, in a
  history that today's code merges right (idea-2: Pad added in Y0, then P; X merges Y0, giving Pad a new ID, then
  merges P; C makes Organ and merges X; D grows from P and merges C). The way's walk also cost about the later
  merges times the way's length times the versions, three times over, on the message thread (`startMerge()`). And a
  criss-cross where the parting that isn't chosen holds the item stays wrong before and after (P holds Pad and W
  Organ, both at n; D and X each grow from P and merge W, giving Organ new IDs; C makes Keys and Strings, at n and at
  X's Organ ID, and merges X; D merges C).
  To fix, either: work out once how each version from the parting to the merged-in one numbers the parting's items
  (the versions that follow the parting, each merge taking its first parent's numbering, with the translation from
  its first parent's merges at its own parting where its record says nothing), and call `findRenumbering()` once with
  the result; or have each merge record its whole translation, so that nothing has to be worked out again (a change of
  the versions' format, allowed while Phazite is pre-alpha). With tests in `tests/VersionsMergeWaitingTests.cpp` of
  every history above, of a note in a clip that a merge on the way renumbers, and of the criss-cross. Also then: the
  merge's check that each ID is held once (`holdsEachIDOnce()` in `VersionHistory.cpp`) and the loader's
  (`SongPieces.cpp`) made one function, which looks at a channel's fader and VCA IDs and skips elements of kinds it
  doesn't know, as the loader's does.
- **237. A merge's choice for where an audio clip's part of its file starts can move where it ends, and the end's own
  clash still shows the choice made before.** Both lines moved the start and the end of one audio clip's part of its
  file, differently; the start chosen first, past the end the song holds, takes the end along (a clip's part never
  ends before it starts), and the clash on the end still shows its old choice, which chosen again is then refused.
  Choosing the end first, or the other value for the end after, works. Why: a choice on a clip's property sets the
  clip's whole value (`chooseClash()`, `src/song/versions/VersionsModel.cpp`), and a value keeps the part in order.
  Found by reading (2026-11-21); needs both clashes on one clip. To fix: a choice that would move another property
  of the clip that has a clash of its own sets both clashes' choices to what the song then holds (or to none), with a
  test in `tests/VersionsMergeWaitingTests.cpp`.
- **239. A merge's clash on a property of an element both lines added, chosen as "what was before", takes the property
  away and leaves the element.** For a tempo: both lines add a tempo change at one beat, with different BPMs; Take What
  Was Before on the clash leaves a tempo change at that beat without a bpm, which reads and plays as 120 BPM and is
  saved so. Why: the merge keys a TEMPO by its beat, so the two are one element; the clash is on its `bpm`, with no
  value before (the line they parted from had no such element), and `chooseClash()`
  (`src/song/versions/VersionsModel.cpp`) removes a property whose chosen value is none. Fixed for the tempo map
  (roadmap step S5.20, the tempo map's switch, 2026-11-22): a clash in it is chosen through its value, and what was
  before takes away an entry the parting's song held none of at the clash's step (and a later choice puts it back as
  that side holds it). What is left of it for the tempo map: where the side before can't be read (its song isn't a
  `PHAZITE` element: `canRead` false in `chooseTempoMapClash()`), what was before still takes the bpm away, which
  reads as 120. Fixed for modulation too (roadmap step S5.20, modulation's third piece, 2026-11-22): a modulation both
  lines made of one parameter from one modulator, chosen as what was before, is taken away where the parting's song can
  be read (`chooseModulationClash()`, `src/song/modulation/Modulation.cpp`), with a test in
  `tests/ModulationWritersTests.cpp`. Fixed for a plug-in's value set by hand too (roadmap step S5.20, the devices'
  versions pass, 2026-11-23): both lines set a parameter the parting's song held no value of, and what was before left
  a VALUE without a value, which every reader read as 0, now and at every load; a clash on one is chosen through the
  store's functions (`chooseDeviceStoreClash()`, `src/song/mixer/DeviceClashes.cpp`), and what was before takes the
  value away, so that the plug-in plays what its state holds, with a test in `tests/DevicesVersionsTests.cpp` (the
  store's switch was to fix it, decision L.2 of the devices' design; its chooser made it one line here), which passes
  unchanged on the store's area since its switch (2026-11-23): the choice takes the song's entry of the value away from
  the keyed store (`DeviceStoreValue.h`: `withEntriesOf()`), where no element is left behind to read as 0. A property of
  a device, a container or a chain, of a device's VALUES or of its SOUNDS taken away means its default, which is
  right. Any other keyed element both lines added with a clashing property is likely the
  same (a chord, a chord lane's key, a MIDI link). A section's property can be so only in a damaged commit's song:
  sections merge by their IDs, and the merge renumbers what both lines added under one ID, or joins it (`renumberAdditions()`,
  `src/song/versions/SongMerge.cpp`); and there a void length chosen is refused (`chooseSectionClash()`,
  `src/song/arrangement/Sections.cpp`). Found by the
  review of roadmap step S5.20's tempo map listener (2026-11-22). To fix: where the parting had no element at the
  clash's path, what was before removes the element: the merge reports such a clash as one on the whole element, or
  `chooseClash()` is told that the parting held none; the tempo map does it through its value (`chooseTempoMapClash()`),
  and each other area can as it becomes a value (roadmap step S5.20). `tests/VersionsMergeWaitingTests.cpp` checks the
  tempo map's (the case of a conflict on a tempo's bpm, ramp and a tempo both branches added, "chosen each way").

- **285. A merge's clash in a track inside a folder the other branch added shows on the folder's line, not the
  track's.** When the other branch adds a folder with a new track in it, the merge walks into the inner track with the
  folder's line (`Merger::takeOurs()`, `src/song/versions/SongMerge.cpp`: a track inside isn't matched as an item of
  its own line), so a clash in that track names the folder's line and ID. Effect: in the merge's list, the folder's line
  is marked as conflicting and the inner track's isn't; choosing the clash still writes the right place, as a choice
  goes by its path. Example: the other branch moves a clip of the base onto the inner track and renames the clip, and
  this branch renames it too. Found by the review of the merge's master fix (2026-12-13), which made it consistent (a
  folder given a new ID marked no line at all before) but not right; not seen in use. To fix: where the child is a
  track, walk into it with a merger for that track's own line, in the model and in `tests/ReferenceMerge.cpp` alike,
  with a test in `tests/VersionsMergeTests.cpp`.

- **297. Hearing a version while the song plays leaves a moment of silence, and the version heard before it ends in a
  click** (2026-12-25, measured as known bug 294 was fixed; older than it). A bounce longer than 30 seconds is read only
  around where it plays, so nothing of it is read where the song is as it is first heard. The song fades out at once all
  the same, and nothing sounds until the bounce is read: seven blocks of 256 samples in a test that plays faster than
  real time, some hundredths of a second live. Going from one version to another, or deleting the bounce that is heard,
  also takes the one heard away in one sample (a step of 0.4 between two sounds that peak at 0.35):
  `SongPlayer::setComparison()` (`src/player/playback/SongPlayerAudio.cpp`) makes another `ComparisonState`, whose gains
  start from the song, or none, and the next plan no longer has the bounce that was heard. A jump, and each time the
  loop goes round, cuts the version heard in one sample too: `Engine::playSpan()` (`src/engine/core/Engine.cpp`) fades
  the song around a jump before the comparison takes its place, and the bounce, found again at the new beat, has no such
  fade (found by reading, 2026-12-25). To fix it: the engine goes on with what was heard until the bounce asked for is
  read where the song plays (`ComparisonState::process()`), which `hearBounce()` has read first, as a jump does
  (`AudioRegion::want()`). The bounce that goes stays in the next plan for a block, to fade out, its gain kept from plan
  to plan, and its file is let go of after that, as a deleted one's goes only then. The fade around a jump comes after
  the comparison, over whichever of the two is heard. With tests in `tests/VersionsHearingTests.cpp` of the largest step
  and the quietest block across each.
- **304. A version saved while another is open can hold the other's knob values** (2026-12-25, found by reading as Back
  to Now was mended; older than that). Save Version goes back to Now first, which gives each plug-in Now's settings. The
  plug-in tells what they set its knobs to some hundredths of a second later, and until then Phazite's copies are the
  open version's. The version saved can take those (`VersionHistory::readPluginParameters()`) beside Now's settings. It
  sounds right, but its line in the History names knobs that weren't turned, and so does the list of changes after it
  until the next version. The project's save before it asks each plug-in for its settings, but the helper answers at
  once and tells the values at its next tick, 33 ms at most later (`src/host/core/Host.cpp`). To fix: the helper tells
  what waits for its tick before it answers for a plug-in's settings. With a test in `tests/VersionsOpenTests.cpp` that
  saves a version while one that holds a plug-in differently is open, and reads the knobs it holds. A/B pressed twice
  within a third of a second leaves the open version's knobs in the list of changes in the same way, until the next Back
  to Now.
- **307. A Local History entry whose time is past the year 3000 ends Phazite on Windows** (2026-12-29, found by reading
  JUCE's dates; not seen, and only a damaged `history` file can hold such a time). Restoring the entry, or looking at it,
  names its time (`describeSnapshotTime()`, `src/song/versions/VersionsModel.cpp`), and Windows' calendar has no day for
  it ([juce-workarounds.md](juce-workarounds.md), W103). To fix: `VersionStore::readSnapshotsIn()` passes over a time later
  than ten years past the clock, as `settleStampFloor()` does. With a test in `tests/VersionStoreTests.cpp` that reads a
  history with such a line.
- **318. A sound swapped onto a pad goes on being named outside the project when a version is opened before the swap is
  kept** (2027-01-01, found by reading, then seen in a test). Swap a sound of the browser's folders onto a drum pad, leave
  the swap open, and open a version from the command search (the Versions view closes the swap first). The sound stays on
  the pad and its copy comes into the project's `Audio` folder, but after Back to Now the pad still names the file outside
  the project: on another computer, or once that file goes, the pad is silent, its copy unused beside it. Why:
  `Swap::Impl::keepForAnother()` (`src/song/devices/Swap.cpp`) has the copy made in the background, and the change that
  names it runs once it is there (`src/song/arrangement/AudioWork.cpp`), on the version shown in the song's place by then,
  where it changes nothing. To fix: opening a version keeps the swap as its Keep button does, and waits for the copy
  (`Swap::keep()`) before it takes the song. With a test in `tests/VersionsOpenTests.cpp` that opens a version with such a
  swap open and reads what the pad names after Back to Now.

## Devices and playback

- **136. The FM leaves a little under its held notes where a modulator sits a few hertz from a whole multiple of its
  carrier** (Fine or Detune a little off): frequency modulation then puts a sideband a few hertz above 0 Hz (0.083 of
  the notes' level at one drawn setting), which no blocker takes away without the lowest notes too. At its defaults
  the offset is gone (0.08 before, 0.0085 with its 12 dB blocker at 5 Hz). It is what FM synthesis does, heard as
  nothing; the conformance suite keeps it as an exception with an allowance of 0.10 and this reason. Not a fault to
  fix: kept here so that the exception has its entry.
- **137. A Free LFO, step sequencer or breakpoint envelope runs on while the song is stopped and isn't started again by
  Play,** so a song with one never plays live as it exports, where it starts afresh. The golden songs with one say so
  (`runsFree` in `tests/GoldenModulationTests.cpp`) and aren't compared live against their render. Whether Play starts
  Free modulators again is the owner's to decide ([open-questions.md](open-questions.md)).

- **270. Time at a Mix of 0 can wake from a rest as from a jump** (2026-12-07, found in its review). The engine rests
  a device whose output has been silent a quarter of a second; at Mix 0 Time's output is its input, so it rests when
  its input is silent although its loop, its repeats or its stop still hold sound. Time takes a gap in the song's place
  as a rest only when it was quiet itself (`couldRest`), so this wake is a jump: its take starts anew. Heard only if
  Mix is raised within the loop or the stop that was playing as it rested: that loop then holds silence where the
  export, which never rests, plays its sound. To fix: the runner tells a device how many samples it rested (a row of
  the [backlog](backlog.md)), and Time passes exactly those as silence.
- **271. A sound file rewritten in the moment it is dropped on the Reverb plays as it was before** (2026-12-07, found
  in the Impulse space's review; read, not reproduced). A drop decodes the file in the background, then copies it
  into the project and keeps the decoded sound under the copy's name, size and time
  (`src/song/devices/ReverbSound.cpp`, `setImpulseFile()`): a file another program rewrites between the decode and
  the copy leaves the earlier sound playing under the later copy until the project is opened again. To fix: take the
  source's size and time as the decode begins and keep the decoded sound only if they are the same when the copy is
  made; otherwise let the engine read the copy.
- **282. Three devices' editors cut controls at a third of the dock** (2026-12-09, found by the test of every editor's
  pages and tabs as known bug 273 was fixed; older than it). At 184 px, a third of the default dock: the Compressor's
  Look-Ahead in Compress and two of Duck's values (its header's second row takes their room); the EQ's Dynamic switch,
  which gets no width beside the band's knobs (a row of its own there would fix it); and the Multiband's More, whose
  band grid squeezes its names and puts its second row (Release Curve, Drive, Ceiling) past the foot of the band's tab
  at 184 by 272. Their grids only narrow there: a grid wraps into more rows only where its part makes room for them
  (`ParameterControls::wrapWhereNarrow()`, `src/ui/devices/ParameterControls.h`), and the frame doesn't page a part by
  its height. `tests/DevicesViewTests.cpp` lists the Compressor's as the most it may cut (`cutAtAThird`); a control
  given no width at all, as the EQ's Dynamic switch is, or placed past its part's foot, as the Multiband's are, isn't
  counted there yet. To fix, editor by editor: let the part make room for the wrapped rows (the Multiband's band through
  `DeviceLayout::Part::heightsAt`), a page more at that width, as the Sampler's rows do (`DeviceLayout::setRows()`), or
  a table of value strips shown a row at a time, as the Multiband's Main is (`ParameterControls::showRowAlone()`); then
  take the editor out of the table, and count what lies past a part's foot.
- **286. Three parts that show alone only on the shortest dock are named by a second word for the control they hold**
  (2026-12-19, found by the third read of the change that named every part that shows alone). Dragged as short as it
  goes, at a third of its width, the dock puts these parts under tabs: the Saturator's "Amount" (its Drive) beside
  "Timbre" (its Colour and Tone), the Filter's "Roll-Off" (its Slope) beside "Sweep" (its Cutoff and Resonance, where
  Motion and the Drum Sampler say Sweep for a frequency that moves), and Stereo's "Trim" (its Output) beside "Pan" (its
  Balance). Each part holds one control or a pair split off its neighbour, so its tab either repeats that control's name,
  which the frame's names check refuses, or is a second word for it, which "one word for each idea" refuses. No word
  fixes it. To fix: join each pair into one part, so that the column never goes under tabs and its page keeps its name
  (the device UX plan's S6, a lone knob joins its neighbours' group): the Saturator's `makeHeroPart ({ Drive },
  { Colour, Tone })` named Saturation, the Filter's `makeHeroPart ({ Cutoff, Resonance }, { Slope as buttons })` named
  Shape, Stereo's Balance and Output one part named Gain; then check the least height at 184 and the 552 and 1192
  pictures, where the hero parts may move the small controls beside the large ones.
- **305. An MP3 loses a little treble in a few of its frames** (2026-12-28, found as the export of MP3s was compared
  with other decoders). Where a sharp attack is coded in three short blocks and the third reaches higher than the other
  two, what lies above them is left out: in 3 of the 4770 frames of a two-minute song at 128 kbps, by at most 0.02 of
  full scale in a sample, and in 11 of them at 320 kbps, by at most 0.013. Every program that reads MP3s with JUCE does
  it. Why: `MP3Stream::layer3DequantizeSample()` (`juce_audio_formats/codecs/juce_MP3AudioFormat.cpp`) takes the highest
  of the blocks' ends from `max[0]`, `max[1]` and `max[3]`, where it means `max[2]`; with that one word changed, in a
  copy of the file made to try it, every frame came out as mpg123 gives it. To fix: report it to JUCE, and take the
  JUCE that has it fixed.
- **306. An MP3 coded as intensity stereo has its sharpest hits partly on the wrong side** (2026-12-28, found by reading
  JUCE's decoder as the fuzzer met [T17](juce-workarounds.md)). Some encoders, at low bit rates, code a sound's upper
  bands once for both channels, with a direction for each band (LAME never does, so nor does an export). In short
  blocks, which code sharp attacks, the directions go to other places in the spectrum than the bands they are for. In a
  drum loop made to have all of its sound on the right, the left was 17 dB below the right where it should be silent.
  Why: `Layer3SideInfo::Info::doIStereo()` (`juce_audio_formats/codecs/juce_MP3AudioFormat.cpp`) begins a band of a short
  block at the band's width (`bi.shortDiff[sfb]`) and not at its place (`bi.shortIndex[sfb]`), and the last band too; with
  both put right, in a copy of the file made to try it, every frame came out as FFmpeg gives it. To fix: report it to
  JUCE with 305, and take the JUCE that has both fixed.
- **316. Automation written with the loop on can be held over the rest of the loop, after a jump made right as the loop
  went round** (2027-01-01, found by reading, in the review of where the playhead is after a jump). While a control
  writes automation, a jump within the moment after the loop went round in which the output isn't heard yet (20 ms,
  say), or whose fade out (3 ms) reaches past the loop's end, is taken for another time round: at the control's next
  move the value it held is written from where the playhead landed to the loop's end, and from the loop's start to where
  it is, over what the lane had there. Undo brings that back. Why: `AutomationWriter::playheadJumped()`
  (`src/player/playback/AutomationWriter.cpp`) goes on from the landing with the round of the loop that was heard as it
  jumped, and the landing is on the engine's, which is one further by then (`PlayheadStamps::Place::round`), so that
  `goRound()` finds a round between them. To fix: the engine counts its rounds from 0 again where a jump lands
  (`Engine::takeJump()`), a place says which jump it is after (`PlayheadStamps::Stamp::run`), and a pass counts from
  there with a new one.
- **319. A plain folder's volume turns some of what is in it twice, and some of it not at all** (2027-01-01, found by
  reading, then measured). With a folder whose Mix as a Bus is off at -6 dB, a track in it plays 6 dB quieter, as it
  should; a track in a bus in it, 12 dB quieter; and a track in it whose own volume is automated, as if the folder were at
  0 dB. A plain folder's own volume can be automated, and its lane does nothing. Why: such a folder has no strip in the engine, so
  `SongPlayer::setChannelFrom()` (`src/player/playback/SongPlayerFaders.cpp`) adds its volume to every strip under it, a
  bus's and that of each track playing into the bus. A track's automation then takes the place of its strip's volume, the
  folder's part with it, and `addFaderAutomation()` (`SongPlayerCurves.cpp`) looks for curves of a strip's own fader
  alone, as the modulation does (`SongPlayer.cpp`; by reading). To fix: a strip gets a gain of its own for the plain
  folders above it, with their curves and their modulation, beside its volume in the engine's channel, and only for the
  folders that no channel its sound goes on into (`findOutput()`) is in too. With tests in `tests/EnginePlaybackTests.cpp`
  of each case here.

- **320. Looping clicks where an audio clip is split at the loop's start or end** (2027-01-01, found by reading, as
  exports of a part were made, whose loops did the same). Inserting, moving or duplicating a section splits every clip
  that crosses its edges, so a loop set around a section often has such a split at its ends. Each time round the sound
  jumps there from one place in the recording to another, within one sample, where a clip that isn't split fades out
  over 3 ms and in over 40 samples. Why: the engine cuts only what goes on past the loop's end and fades in only what it
  comes into the middle of (`src/engine/audio/AudioRegion.cpp`, `play()`; `EngineStrips.cpp`, `playStrips()`), and the
  half that ends at the loop's end plays to its last sample, as the one that begins at its start plays from its first.
  To fix: as exports do it, lengthen the one and begin the other a sample earlier where the same recording goes on
  (`engine::loopPlan()`, `src/engine/core/PlanEnd.cpp`), in each plan that the player hands the engine with the loop on
  (`PlaybackSession`, where it sets the plan's loop), so that turning the loop on, off or elsewhere compiles one.
- **321. A clip split in two ticks faintly at the split where its recording is at another rate than the song plays at**
  (2027-01-01, measured as the exports of a part were tested). With a tone recorded at 44.1 kHz and the song at 48 kHz,
  the 120 samples after the split (2.5 ms) are off by up to 4 % of its height; at the recording's own rate a split
  changes nothing, to the last bit. It is so in playback and in exports, and wherever a clip begins in the middle of a
  recording. Why: the second half's resampler starts with its first sample, as if silence had been before it
  (`RegionState::Conversion::restart()` and `warm()`, `src/engine/audio/AudioRegion.cpp`), where the recording goes on.
  To fix: start it earlier in the recording, by as many samples as its filter reaches back and as come to a whole number
  of the engine's (147 of a file at 44.1 kHz are 160 at 48 kHz), and drop what it gives before the clip begins. What a
  block may take to warm one up (`AudioRegion::prepare()`) grows by that.
- **322. A track just frozen can play live again at the next save, where its notes change a plug-in's program near its
  end** (2027-01-01, found by reading, as the same was mended for exports of a part). Why: a plug-in's helper tells what
  the plug-in changed of its own thirty times a second, in which time a render plays several seconds of the song.
  `RenderOfTrack::finish()` (`src/player/mixer/Freezing.cpp`) takes the file as soon as the render has gone, and
  `freezeFromFile()` (`src/song/mixer/Freeze.cpp`) stores the program that Phazite was told last. The one that the last
  notes chose comes a moment later, the next save stores it, and what keeps the frozen tracks takes it for a change made
  since. To fix: as an export waits before it takes its plug-ins back, let `finish()` go on only once each of the
  track's plug-ins has told all that it did in the render (`HostedPlugin::hasToldRender()`), and test it with a plug-in
  that changes its program on the track's last note.

## Notes and clips

- **283. A take on a track removed while it records is deleted at Stop, so undoing the removal doesn't bring it back**
  (2026-12-09, found in the review of known bug 235's fix; read, not reproduced; older than it). Record audio onto a
  track, delete the track before pressing Stop, then Stop and Undo: the track comes back without what was recorded.
  Why: `placeTake()` (`src/player/transport/AudioRecorder.cpp`) finds the track gone (`hasInputs()`) and deletes the
  take's file. To fix: keep the take where the track can't take it (a new track in its place, as a take whose track
  was given notes gets one), or keep the file and offer it in the Project view; with a test that removes the track
  mid-take.
- **296. Starts typed past a million beats pile up** (2026-12-25, found by reading as pitches typed for several notes were
  made to go together). A bar past the song's last beat typed in the inspector for several notes or clips (bar 300000 in
  4/4) moves each to where it may go alone, the last beat, so that all of them start on it. A drag of clips can't: it goes
  only as far as the last of them may (`keepDistanceDescribed()`, `src/song/base/internal/SongText.h`). A drag of notes
  can. To fix: limit the distance the same way in `nudgeNotes()` (`src/song/notes/Notes.cpp`), in the notes' drag
  (`src/ui/pianoroll/PianoRollDrags.cpp`), and in `changeClips()` and `setClipsTo()`
  (`src/song/arrangement/AudioClipModel.cpp`). Rare: a song of a million beats lasts 139 hours at 120 BPM.

## The window

- **219. The browser opens a sound's file three or four times on the message thread at each step through its list.**
  At each arrow key the preview checks the file and opens it, a loop that plays in time opens it again and makes its
  whole stretched buffer, and the details open it for its levels and once more for what they say of it
  (`Previewer::play()` in `src/player/engine/Preview.cpp`, `SoundView::show()` in `src/ui/browser/SoundView.cpp`).
  Milliseconds on a local drive; in a OneDrive folder whose files aren't on the disk, or on a share, each step waits
  for the file. To fix: the length and the format from what the library's listing knows; the readers made on a job, as
  the clips' waveforms' are; the preview and the details started once the selection has rested a moment.
- **215. While the settings show, the system's own Close of the window does nothing** (the taskbar's Close and the
  window's menu on Windows, on Linux the taskbar's and the system's title bar's), a click on its taskbar button or Win+Down
  doesn't minimize it, and on Windows its sides and bottom don't resize it: each only brings the window forward; Alt+F4 quits,
  and macOS's close button does. JUCE ignores a close request for a window that holds a modal component (`WM_CLOSE` and `WM_DELETE_WINDOW` call nothing; `SC_CLOSE` calls `inputAttemptWhenModal()`, which
  a click on another window calls too), and its resize border takes no input under a modal component. To fix: take the close request in
  the window's own message handling while a card shows (a JUCE workaround), or show the card without JUCE's modal
  state. The second was built and taken out again (2026-12-01): such a card has to put every child of every window (the
  content, a `DocumentWindow`'s menu bar or a plug-in window's header, panels added straight to the window) under one
  cover, with the card alone above it, and keep it so as children come and go, which JUCE's modal state does by itself.
  Two reviewed attempts each let a click through something outside the covered area: a plug-in window's header
  (`setMenuBarComponent()` puts it beside the content), and the tempo-stretch panel, which
  `TopBar::showTempoStretch()` adds to the main window itself, in front of the card's backdrop. A press on Phazite's own
  caption or its buttons closes the card, as they are under its backdrop (`AppShell::getWindowControlAt()`).
- **253. A press during a hold commits a half-typed value**: with a value being typed into a field (a `TypedField` over a
  knob), a hold begins before Enter (a save or a command waiting for plug-ins' states, an audio file's work), and a click
  anywhere in Phazite then takes the keys from the field, which commits what was typed so far; the hold promises that
  the field keeps its edit. JUCE hands a blocked press to the desktop's mouse listeners, `TextFieldRelease::mouseDown()`
  hears it, and its check of the modal component passes only a field inside that component, which the hold's speck
  never holds. To fix: `TextFieldRelease` does nothing for a blocked press while the modal component is the input's
  hold (a predicate the app gives it, as `InputHold` is the app's), with a test beside "The window's hold takes the
  keys but not from a field being typed in" in `tests/AudioWorkTests.cpp`.
- **256. A side panel dragged to its widest is stored wider than it can show.** Drag the left panel's divider (or the
  inspector's) as far as it goes with both side panels showing: the other side panel narrows a little, and the width
  saved for the dragged one is more than it shows. The drag's room is measured against the whole window's width, the
  activity bar and the margins included (`DividerRoom::windowWidth`, filled from the shell's width in
  `ShellLayout::dragDivider()`), so `PanelLayout::getSideWidths()` then trims both side panels to keep the centre at its
  least. To fix: give `PanelLayout::withDividerDragged()` the width `AppShell::resized()` leaves for the side panels
  and the centre (after the activity bar, the margins and the cards' gaps), with a test that a panel dragged to its
  limit leaves the other side panel's width as it was.

- **309. Settings that can't be saved are lost without a word** (2026-12-30, found by the review of the usage numbers).
  What is changed in Settings while their file can't be written (a full disk, a folder on a network drive that is away)
  is as before at the next start, unless the file can be written as Phazite closes, and nobody is told. It matters the
  most for a "no": usage numbers that were on and are switched off would be on again, and be sent. The same goes for
  what was done with a listener's note while the sharing server can't be reached: `ListenerNotes::write()`
  (`src/services/ListenerNotes.cpp`) keeps it in a file of its own, and without that it is gone once the project closes.
  Why: `Settings::saveNow()` (`src/services/Settings.cpp`) drops what JUCE's `PropertiesFile::saveIfNeeded()` answers,
  and JUCE tries once more only as the file's object goes. To fix: `saveNow()` tells the settings' listeners that it
  couldn't, and the window says so in a notice with the folder's name and **Try Again**, once until it worked, with a
  test whose settings' folder is a file; and the notes' file says so the same way.
- **260. Closing a project waits for a waveform's file being opened on a drive that doesn't answer.** The window stands
  still as a project closes or another opens, for as long as the drive takes. Why: when the last clip's waveform goes,
  `ClipWaveforms::Levels` is destroyed on the message thread (`src/ui/playlist/ClipWaveform.cpp`): its cache's thread
  is stopped with `stopThread (-1)`, which waits for the slice being read through an open reader (up to 65,536
  samples), and its `openings` jobs (two threads) are waited for, each a hash, an open and a header's read of a file.
  To fix: hand the last reference of `Levels` to a job that nothing waits for (`BackgroundJobs.h`, a thread left
  behind), after `openings.dropWaiting()`, never a forced stop; check first that JUCE's `AudioThumbnailCache` may go
  off the message thread, and what the leak detector says at a quit while a drive never answers; test it with
  `ClipWaveforms::setBeforeFileOpens()` holding an open while the last waveform goes. Found by reading (the backlog's
  sweep, 2026-12-03), not measured.

- **284. A walk or a folder's read of the browser's library stuck on a drive that doesn't answer can run on past the
  program's end as Phazite quits.** As the library goes (`Library::~Library()`, `src/services/Library.cpp`), it waits
  for its walks under way, the read of the index kept from the last start and its listings' reads (a folder's listing,
  the record of the pack it is in and the headers it reads, each a call of its own, taken only while the library is
  there) to end, each at its next step, but not for one inside a call that hasn't returned for `stuckMilliseconds`
  (three seconds): on a share that went or a disk spinning up, it is left to end by itself, as no thread is ended by
  force; while none is, it waits for the listing threads' jobs to their ends too. Should a stuck call return while the
  program's static objects go, after `main()` has returned (the threads left are ended with the process only once they
  have), it takes its next step with what is gone: a preset's names, or a pack record's, are pooled in JUCE's
  `StringPool` as they are parsed, and the walk, or the stuck read, lets go of the listings' audio formats, whose leak
  detector has gone too; beside a stuck read, the listing threads' jobs are left behind with it, and at the end those
  formats and the jobs' threads (`juce::Thread`s) are reported as leaks in a Debug build. Effect: a crash or a reported
  leak as Phazite quits, whenever a walk or a read is still inside a call that hung, and only if that call returns in
  the moment the static objects take to go. One that takes no step for three seconds without being stuck is left so
  too: a step of a very large library's walk in a Debug build, the parse of a large preset (one that holds a plug-in's
  state), a thread the system didn't run for that long. What this can't close is the thread inside the call that hung,
  which nothing can end or wait for to its end. Found while the smoke test's crash as Phazite quit (`PhaziteStarts`,
  2026-12-13), which a walk that wasn't stuck made, was fixed; not seen. To fix: when a walk or a read is still left
  behind (`Library::getWalksUnderWay()`, `Library::endListingsLeftBehind()`) once JUCE's shutdown is done, the app ends
  the process without the static objects' destructors (`std::quick_exit()`, after the log is written), as nothing of
  the user's is left to write then; or the steps after a call that may hang use nothing that lasts only as long as the
  program. Done so far: a folder's read takes its pack's record in a call of its own, only while the library is there,
  and the pack records read, a walk's and a listing's, are kept in a static never destroyed (`getPackRecordsRead()`), as
  the listings' jobs left behind are (`getListingsLeftBehind()`).

- **289. A tool's key does nothing until the next click after the Delete Tool takes an automation lane's last point**
  (2026-12-24, found by reading, in the review of Shrink Other Tracks). A lane that shows for its automation alone
  goes with its last point, while the mouse is still down on it, so the release never reaches the editor
  (`TimelineEditor::UseListener`) and `ToolChoice` takes the mouse to be down still: a tool picked then waits for a
  release that has come already, and the next click deletes too. To fix it: where `ToolChoice` says so in
  `TimelineEditor::setTool()` and neither the editor nor its tool row has the mouse down (`isMouseButtonDown (true)`,
  as `scrollHeldDrag()` asks), tell it first that the mouse went up; with a test that deletes a recorded lane's last
  point and picks a tool.
- **308. On Linux, keys over a plug-in's window: a held Space can start and stop the song at each of its repeats, and the
  computer keyboard plays nothing** (2026-12-30, found by reading, as held keys were mended). The plug-in's helper has the
  window, so it hears the keys and hands them back (`SandboxedEditor::runKey()`, `src/app/SandboxedEditor.cpp`), and
  Phazite then asks JUCE whether they are down. On Linux JUCE knows only of the keys its own process heard, so none is:
  each repeat counts as a new press (`KeyDispatcher::keyStateChanged()`), and no note begins (`KeysymLayout::isDown()`).
  Only where the helper's own parts have the keyboard, not the plug-in's. To fix: what the helper hands back says itself
  which keys are down. With a test in `tests/PluginKeysTests.cpp` that holds a key the way the helper tells it.
- **310. On Linux a question opened with the keyboard, but none of its buttons had it, once** (2026-12-30, "Stop the
  export?", in 263 openings of it by a script in the real app, on a virtual screen with openbox). Tab did nothing until it
  was closed; Escape worked. A question is JUCE's own window (`juce::AlertWindow`), whose first button gets the keyboard
  once the window manager has given it to the window. Its cause isn't found. One way there, by reading: JUCE counts the
  window as having the keyboard from the event that says so (`XWindowSystem::handleFocusInEvent()`), but takes it once more
  and asks the X server before it gives it to a button (`Component::takeKeyboardFocus()`); were it elsewhere just then, no
  button would get it, nor later. Taking it away for about a millisecond, at a moment up to 6 ms after it came, didn't do
  that in 60 openings of the About window. To find it: log both, and what has the keyboard, in a loop that opens the
  question while a song is exported.
- **313. Ctrl+K pressed twice opens the command search twice,** one over the other (2026-12-31, seen as the window's title bar
  was tried on Linux; the code is every system's). Escape closes one, then the other. The search's own keys don't hold the
  shortcut back, and `CommandPalette::show()` (`src/ui/shell/CommandPalette.cpp`) opens a box without looking for one that is
  open. To fix: with one open, `show()` gives it the keys, its text selected, and opens no other. With a test in
  `tests/CommandPaletteTests.cpp`.
- **314. On Linux a scan for plug-ins shows its progress before it begins** (2026-12-31, seen as the window's title bar was
  tried): "Scanning for plug-ins..." shows while the box that asks which folders to scan still waits for its answer. It is
  under that box with most window managers, over it with GNOME's, and on sway the box that asks is behind the window of the
  plug-ins; Return still answers it. Until the scan begins, the progress has no icon in the taskbar, and on labwc and sway it
  has their title bar. Both boxes are JUCE's (`juce_PluginListComponent.cpp`), made at once. Why: JUCE makes a box's window
  anew once the box knows what it belongs to, and brings it to the front (`TopLevelWindow::recreateDesktopWindow()`), which on
  Linux shows a window that was hidden (`LinuxComponentPeer::toFront()`, `juce_Windowing_linux.cpp`). To fix: as a scan is
  asked for, from the command and from the list's own menu, `PluginList` (`src/app/MainWindow.cpp`) hides the window of each
  box that JUCE itself takes for hidden (a JUCE workaround); or a scan has boxes of Phazite's own.
- **317. Quit asked while Clean Up deletes files stops the deletion and doesn't quit** (2027-01-01, found by reading, by
  the review of Convert to MIDI). It has to be asked again. Only once the deletion's progress shows, a second after it
  began. Why: `systemRequestedQuit()` (`src/app/Main.cpp`) cancels the work that holds the window, and takes a window
  that is still open for a question to answer first; Clean Up lets go of its hold, and so of its progress window, only as
  its thread says that it has stopped, after the file it is at (`UnusedAudioFinder::deleteUnused()`,
  `src/song/project/UnusedAudio.cpp`). To fix: a quit that finds cancelled work still holding the window goes on once
  the hold has gone, as one asked during a wait for the plug-ins' settings does (`afterPluginStatesGate()`), with a test
  that quits in the middle of a deletion.
- **323. A list's field lights up only while the mouse is over its arrow, and can stay lit after the mouse has left**
  (2027-01-02, seen in the Export window on Linux; the code is every system's). Over its text the field stays as it
  was; moved from the arrow over the text and off the field, the mouse leaves it lit until something paints it again.
  Why: JUCE paints a list anew as the mouse comes and goes (`juce::ComboBox`, `setRepaintsOnMouseActivity()`), but its
  text is a label of its own, which takes the mouse there, so that the list hears of the arrow's part alone, while
  `LookAndFeel::drawComboBox()` (`src/ui/theme/LookAndFeel.cpp`) asks whether the mouse is over any of it
  (`isMouseOver (true)`). To fix: a label whose text isn't typed into passes the mouse on (`setInterceptsMouseClicks
  (false, false)` in `LookAndFeel::positionComboBoxText()`), or the list is painted anew as the mouse enters and
  leaves the label. With a test that moves the mouse over a list's text and away.

## Tests

- **259. `FuzzTests` on Windows ended with a damaged heap, once** (2026-12-03, the whole `ctest` of `windows-debug`
  on this PC, with the first pieces of the backlog's sweep applied: exit code 0xc0000374 after 133 s, four test files
  running at once). The last case that had printed its time was "Fuzz: a device's preset loads into it within its
  parameters' ranges, or not at all"; the program's output is cut off after it, so the case it ended in is that one's
  successor, "Fuzz: a DAWproject is taken into a song that holds together, or refused", or one after it. Not seen
  again: the file alone passed once, the DAWproject case 12 times and the audio files' headers' case 8 times in a row,
  and the file as `ctest` runs it 5 times, beside three builds. Windows left no dump, as `ctest` turns its error
  reports off. Read and found sound: who owns the stream in the one function that makes a sound file's reader
  (`makeAudioReader()`), the threads of the clip renders' look at their folder and of the transients (the identities'
  table is read and written on the message thread alone), and the engine's fixed lists (a full one drops). Not ruled
  out: a race that needs the machine as loaded as the whole run makes it, in the sweep's pieces or older. How to find
  it: CI's `linux-asan` and `linux-tsan` run the same file and name the place if it happens there; here, run the file
  under `windows-asan`, or with the debug heap checked at every allocation (`_CrtSetDbgFlag` with
  `_CRTDBG_CHECK_ALWAYS_DF` in `tests/TestRunner.cpp` for one run), beside a build. CI's `windows-asan` job, started by hand on
  `fb9818b7`, ran the whole suite and reported nothing (2026-12-03).

- **275. `FuzzTests` ended once with the heap found damaged (exit code 0xc0000374)** (2026-12-08; once, in a whole
  ctest of the Debug build with four test files at a time, right after "Fuzz: presets of every kind load into a
  song..." ended; not again in 20 runs of that case and the next and 8 of the whole file, four at once, nor in 40
  more under the C runtime's debug heap checking itself every 512 allocations, nor in the instruments' and the
  recordings' files under it). That exit code is Windows' own heap's, not the Debug runtime's guard bytes (which
  show a box): a write to memory already freed, or well past a block's end, by Phazite, JUCE or a driver's code in
  the process. The run was the first with the Sampler's recordings read from disk in it; reading that code found
  no such write, and the preset cases load no instrument. To find it: the tests take `PHAZITE_TEST_HEAP_CHECK=<n>`
  (and `PHAZITE_TEST_HEAP_KEEP_FREED=1`) in a Debug build on Windows (`tests/TestRunner.cpp`), which names the test
  case and the stack of the first damage the debug heap finds; a run under page heap (`gflags`, which needs
  administrator rights) or CI's `windows-asan` nightly would name the write itself. If a test file ends with that
  code again, its output says where Windows found the damage, since 2026-12-25 (`tests/CrashReport.h`): keep it, and run
  that file alone with the check on. `PackOfferTests` did on 2026-12-21: 298.

- **287. The test of the project's change messages hears one too many after other test files** (2026-12-23; as known
  bug 274 was, closed on 2026-12-09). Run in one process after a certain mix of files, `ProjectContextTests`' "Views hear what
  changed in the song, in groups" is told a second time, "devices at version 4", that nothing in it did: something an
  earlier file left pending, told of the devices as a plug-in's helper or an instrument's load is. ctest never runs it so
  (each file has a process of its own), and it passed 25 times alone. To raise it each time: `phazite_tests.exe
  -sf="*TrackNamesTests*,*TracksValueTests*,*RandomSongTests*,*SamplerInstrumentModelTests*,*DevicesValueTests*,
  *DeviceWritersTests*,*MidiLinkTests*,*MergeAlike*,*ProjectViewTests*,*PluginWindow*,*ProjectContext*"`. To fix it: find
  who tells it (a breakpoint in `ProjectContext`'s `add (pending.devices)` on the second), and have the file that left it
  wait for it.

- **290. A Swap ended while its folder is read didn't show "Reading this folder..." once** (2026-12-24, CI's
  `windows-release` on `555a6139`, the AI Control branch, which changes nothing of the browser or the library:
  `BrowserFilterTests`, "A Swap ended while a folder is still being read scrolls the browser back...", its second pass,
  the wheel turned meanwhile; the first pass had passed; the job run again passed). The test holds the pack's listing in the library's
  `setBeforeListing()` hook, lists from the disk (`setListsFromIndex (false)`), presses Escape to end the Swap, and waits
  for the tree to show "Reading this folder..." (line 1280): it never did, in the two minutes a wait allows. So ending the
  Swap didn't list the pack again through the held hook. Either the tree kept the pack's rows from a listing that ended
  between `waitForRows()` and the hook being set, or a walk of the library already under way gave the rows. Each pass
  makes a fresh song, library and browser, but the second may find the first's folder walk or index state. To find it:
  run that case alone, 20 or more copies at once, from a `windows-release` build (whose timing meets what a debug build
  doesn't), with the library's listings logged as they start and end, and see which listing the tree's rows came from
  after Escape. (The commit that entered it, 4f1c79bd, calls it 286, a number `main` had given to another.)

- **298. `PackOfferTests` has crashed twice in one case, its cause not found** (2026-12-21, in a whole ctest of the
  Debug build on this PC; 2026-12-25, on CI's `windows-debug`, run 51743359792 on `d6757b43`). Each time it was a
  SIGSEGV 0.2 s into the eleventh case, "A preset whose pack isn't installed, dropped on the playlist...", after the
  ten before it had passed. Here it came before the case's first check. The program then ended with 275's exit code,
  which says nothing: doctest ended a crashed program with `exit()`, and its static objects' destructors crashed again
  after a null pointer written to on purpose too. On CI it came after the 34th of its 49 checks (the program had made
  439, and the first ten cases make 405 every time), as the test deleted the pack's files (`removePiano()`), which a
  sampler may still have been loading. Two places in one case look like damage done earlier, or on another thread. The
  Debug build of 2026-12-25 didn't crash again, on a loaded machine: the case alone ran 1,097 times, with the one before
  it 64 times, and all eleven 125 times. The heap checked every 512 allocations showed nothing in 40 minutes
  (2026-12-21). Known bug 299, fixed on 2026-12-25, could do it only in the sixth case, the one that starts three loads
  of an instrument at once. To find it: read the crash report the test program writes since that day
  (`tests/CrashReport.h`: the stack of the thread that crashed, its registers, and where the other threads were). CI's
  `windows-debug` crashed so in 1 of its 21 runs before, so one before long should name the place.

- **324. Check Mix's own test finds problems in the example songs as they come** (2027-01-02: the nightly's step
  "Check Mix on the example songs" failed on `9e7aa867`, run 53240688095, and so does the suite, `mix-check-songs` in
  `tests/ExampleSongTests.cpp`, in a release build on Linux). It wants nothing found in them, as their mixes were
  approved by ear, and then only what it spoils. Both find the same, as they come: in Exodus that it is louder than the
  target (-9.3 LUFS) and a wide bass (Sub), in Lo-fi Beat that Keys and Pad crowd the same mids (bars 29 to 31), in
  House Groove that Strings and Keys do (bars 49 to 52). Spoiled, Exodus shows neither of the two crowded pairs it is
  spoiled with, and both Exodus and House Groove almost no loudness range (2.0 LU), which isn't expected of them. Why
  isn't known. Check Mix was drafted on 2026-12-24, and House Groove and Lo-fi Beat were made anew a day later
  (`0bcff8ec`), so its limits may be tuned on songs that have changed since. To fix: listen to those bars, and tune
  either the limits (`mixLimits`, `src/player/mixer/internal/MixCheck.h`) or the songs, until the suite passes from
  `windows-profile` (three minutes).
