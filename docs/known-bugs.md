# Known bugs

Bugs that were found and aren't fixed yet: how each shows, why it happens, and how to fix it. Fix them before v1 unless
the owner says otherwise. Add a bug here when it can't be fixed in the change that found it, and take it out in the
commit that fixes it. Races and allocations on the audio thread in code Phazite can't change (JUCE's) are in
[realtime-audit.md](realtime-audit.md) instead.

The entries keep the numbers they were given, so that the changelog, the tests and the commits that name them stay
right: 19 to 43 were seen while the quality audit's priorities were fixed, 44 to 133 came from the audit itself, 134
to 170 from the tests of stage 2 and the rest of stage 1, those from 171 to 190 were found while the known bugs were
fixed (2026-11-15 and 16), and those from 191 on since. Each fix has a line in the [changelog](changelog.md), under
"The known bugs". A round on 2026-11-19 fixed what could be fixed without the owner (186, 198, 199, 200, 204 to 210)
and entered what it and its reviews found (211 to 214). What stays, each entry saying why: 136 is the written reason of a
test's exception; 137 and 197 wait for the owner's answer; 185, 191 and 213 can only be built and tried on Linux;
196 is decided (2026-11-20: nothing is deleted by itself, and Free Up Space, roadmap step S4.4, frees the room by hand), and not built; 211
and 212 are new; and 214 is a fault of the compiler on CI, which waits for the owner's choice of what to do about it.
215 to 217 are the settings' card's, from its review (2026-11-20). 218 to 224 are what the audit of the threads and the
message thread (2026-11-20) and the reviews of its fixes left: the audit's other findings were fixed at once
([changelog](changelog.md)); these were found by reading the code and none was measured, and what the audit only
suspects, or would make faster, is in the [backlog](backlog.md). 230 was found by reading JUCE while
roadmap step S5.2 was reviewed (2026-11-20), and waits to be seen with a plug-in that shows it. 235 was found by reading while
the clips' writers were reviewed (2026-11-21), as 237 was. 238 was
found by reading while the automation's curves were made values (2026-11-22), and waits for the owner. 239 was found by
the review of the tempo map's listener (roadmap step S5.20, 2026-11-22), and is fixed for the tempo map but where the
side before can't be read; what is left of it waits for the other keyed elements' areas. 240 was found by the review of
the tempo map's switch (the same step, 2026-11-22), and waits for the owner's decision of what a tempo change moved
onto another's beat does. 249 and 250 were found by the review of Phazite's own reader of a song's text (2026-11-28): 249
waits for the owner's choice of what the user is told, 250 for the owner's choice of the rule. 259 was
seen once, in the whole test run of the backlog's sweep on this PC (2026-12-03), and not again in the runs made to
find it. 260 was found by reading (the backlog's sweep, 2026-12-03), and 265 by the review of the fix of the bug that was 261
(a close that took a plug-in's older answer for its own). 266 was found by the nightly's fuzzer once it ran to its end
(2026-12-03), and 267 was seen once in CI's `linux-clang` run on the sweep's last commit. 268 was found by the nightly's fuzzer in its own harness (2026-12-04), and its places in `src/` by reading.

What is open and is not a bug (quality gaps, design changes, missing features, tests and structure) is in
[backlog.md](backlog.md).

## Plug-ins

- **185. Linux: a plug-in's window shows blank after JUCE destroys or remakes the native window it is in.** The
  editor's area stays empty until the window is closed and opened again. Why: X destroys every child of a destroyed
  window, and the editor hears of the change (`componentPeerChanged()`) only after JUCE has destroyed its old window,
  so the socket and the helper's window in it are gone before Phazite can take them out (JUCE workaround W52). This
  happens when a peer is remade (`setAlwaysOnTop()` on Linux, `setUsingNativeTitleBar()`, a change of style flags) or
  the window is deleted with the editor still in it; no plug-in window of Phazite's does any of these while an editor
  is in it today. Fix: Phazite notices that the helper's window has gone and asks the helper for its editor again in
  the new socket (as a reload remakes editors), with a Linux CI test that remakes the peer under an open editor; or
  JUCE tells a component before its peer is destroyed. Found by the review of known bug 165's Linux side
  (2026-11-16); never seen, and the Linux code is not yet compiled by CI.

- **212. A plug-in whose load ended without it, for another reason than not being installed, shows as missing**
  (2026-11-19, found while 191 was looked into). Where the plug-in host didn't start, the load took too long, or the
  host stopped as it started, the device's status is `missing` (`finishOpening()`, `src/model/plugins/PluginInstances.cpp`):
  the project's notes list it among the plug-ins not installed on this computer, though it is; its slot looks as
  any device's and is silent; Reload refuses it; and nothing asks for the load again until the project opens again
  (the retry after a scan takes only plug-ins that weren't known). The reason is kept now
  (`PluginInstances::getError()`), and nothing shows it. To fix: a status of its own, shown in the slot with its
  reason, which a click reloads as it does a crashed plug-in, and which `getPluginsMissing()` leaves out.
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
- **220. States given to several instances in one helper each have a minute from when they were sent, though the helper
  sets them one after another.** A change that gives new states to four instances of a slow sampler at once (an undo,
  a version opened), each taking 20 seconds to set, has the helper ended about 70 seconds in, on its third, and every
  instance of that plug-in's file shows as crashed. Why: a state's request holds the heartbeat's hang off for
  `SandboxedInstance`'s setting limit (60 s) counted from its send (`Helper::Reply::stopHoldingOffHangAfter()`), and
  the helper's message thread takes the requests in turn. To fix: a reply's time starts when the reply before it in
  that helper is answered, or the limit is counted from the helper's last answer.
- **221. A plug-in prepared for live playback while a render plays it at another rate is prepared at the live rate for
  the rest of the render.** An export at 96 kHz of a song that plays at 48 kHz, during which the live plan is made
  again (a plug-in changes its latency as it is switched to rendering): the plug-in plays the rest of the export
  prepared for 48 kHz, at the wrong pitch and speed. Why: `SandboxedInstance::preparedRate` is one value for both, and
  the render's next `finishPreparing()` prepares the channel for whatever it holds. To fix: the rate a render wants
  kept apart from the live one, the live prepare waiting until the render gives the plug-in back. Found by the fix of
  the message thread's wait there (2026-11-20); older than it.
- **222. A meter that a plug-in tells as a parameter from its own window's timer still counts as a value set by
  hand.** Phazite drops a change of a parameter that can't be automated when the plug-in tells it on its audio thread
  (JUCE workaround W58), which is where VST3's output parameters come from; one pushed from the plug-in's editor (its
  `performEdit` on the helper's message thread) can't be told from a knob turned there, and marks the song changed
  each time. To fix: needs the parameter's read-only flag, which JUCE's VST3 host doesn't hand on; or a parameter that
  changes many times a second with no gesture begun taken for a meter.
- **238. A plug-in's own move of a parameter whose curve has one point moves the point in the last undo step, not in a
  step of its own** (2026-11-22, found by reading while the automation's first piece of roadmap step S5.20 was built;
  not seen). A parameter automated by one point plays that point's value everywhere, so a value set by hand moves the
  point (`moveOnlyPoint()`, `src/model/automation/Automation.cpp`). A control's change does it in the control's own
  step; a value the plug-in sets itself (its own window's knob, its own preset) comes from its helper
  (`PluginInstances::listen()`, `onParameterChanged`, `src/model/plugins/PluginInstances.cpp`), which stores the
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

## Projects

- **249. Folders in folders can make a song's file deeper than Phazite's reader opens.** Each folder in a folder adds a
  level to the file (`TRACK` in `TRACK`), and nothing in the model limits how many (`moveTrackIntoFolder()`,
  `insertFolder()`, `src/model/arrangement/Tracks.cpp`, refuse only a folder moved into itself). A song's file holds
  `PHAZITE`, `TRACKS` and a top track (3 levels), then one level for each folder it is in, then at most 4 for what a
  track holds (`CONTAINER`, `CHAIN`, `DEVICE` and its `VALUES` or `SOUNDS`; a clip and its notes are 2; a lane, a
  modulator and its modulations 2). Containers don't nest (`canGroupIntoContainer()` takes no container), so 2 + 2
  levels is the most a track's devices add. With 250 folders in folders the deepest element is at level 257, which the
  reader refuses ("nested more than 256 deep": `src/model/base/internal/XmlReader.h`, `Limits::mostDepth`), so a song
  saved so can't be opened again. No one builds 250 folders by hand, but a script or a paste of a folder into its copy
  can. To fix: the model refuses an edit that would put a track 250 or more folders deep (`moveTrackIntoFolder()`,
  `insertFolder()`, a paste and a duplicate of a folder), and the user is told "Folders can't be nested more than 249 deep";
  with a test of the deepest folder that saves and opens again, and one past it that is refused.
- **250. Clean Up counts no audio of a backup or an autosave the reader refuses, so its audio is offered as unused.**
  `src/model/project/UnusedAudio.cpp` reads each
  saved file for the sound files it names; a file the reader refuses names none, and the audio only it used is listed as
  unused, and can be deleted. It was so before for what JUCE's reader refused; Phazite's reader refuses more (a file cut
  short, a malformed tag: `docs/project-format.md`, section 2). To fix, as for a version that can't be read whole:
  nothing is offered while a saved file can't be read, and the file is named ("Backup 3 can't be read: keep or remove
  it first"); or the user says that file doesn't count. The owner's choice.
- **254. A close answered Save for an untitled project never goes on, or says it was cancelled, if that first save's
  copy is cancelled** (its Cancel, Escape, or a quit): `askWhetherToSave()` hands the close's callback to the save, the
  save to `Project::moveTo()`'s copy, and a copy that is cancelled drops its callback without calling it. So the quit,
  Open, New or Import that asked "Save changes?" silently does nothing more; and where the close came from the
  computer's session ending, `setSessionEnding (false)` is never reached, so later saves don't wait for the plug-ins'
  states. To fix: a cancelled copy calls back as cancelled, and the close calls back false
  (`tests/SessionStateTests.cpp` expects today's outcome and names this entry).
- **255. Two closes that wait for the plug-ins' states at once each ask "Save changes?"** (Open Recent's close waiting
  on a slow plug-in, then the window's Close: the quit doesn't ask whether a close is under way). Two questions stack
  up, and the second one's answer acts on whatever project is open by then: if the first answer let another project
  open, Save on the second saves that one, though the question named the first. Read from the code, not reproduced. To
  fix: a close that finds another close of the same project under way joins it (one question, both callbacks), in
  `ProjectSession::closeThen()`, which the session's state (`src/app/SessionState.h`) now lets it ask.

- **266. JUCE's reader of XML reads past the end of a text that ends inside a hexadecimal character reference**
  (2026-12-03, found by the nightly's fuzzer in its own harness, under AddressSanitizer: a heap-buffer-overflow in
  `juce::XmlDocument::readChildElements()`). `XmlDocument::readEntity()` (JUCE 9.0.5, `juce_XmlDocument.cpp`) reads
  the digits of `&#x41;` until a `;`, stops at a character that is no digit, and then steps over that character
  without looking at it: where it is the text's end (`...&#x41` and nothing after), the reader goes on reading the
  memory after the text until it meets a `<`, an `&` or a zero, and may take what it read there for text. Phazite's
  own reader of XML (`XmlReader.h`), which reads projects, versions and DAWprojects, refuses such a text. JUCE's
  still reads these from outside the program: a VST3 preset's state (`src/sandbox/core/Vst3State.cpp`), a keymap
  (`src/ui/input/KeymapStore.cpp`), what the settings file holds of the audio device, the known plug-ins and the
  browser's open rows (`src/app/AppServices.cpp`, `src/ui/browser/Browser.cpp`), a helper's description of a
  plug-in (`src/model/engine/PluginScanner.cpp`, `src/host/core/Host.cpp`) and a dragged plug-in's text
  (`src/ui/input/LibraryDrag.cpp`). A file made to end so is needed, and what is read is not sent anywhere; a crash
  is the likely worst. To fix: each of those reads the text with Phazite's reader first, or through one function
  that refuses a text holding a reference without its end before JUCE sees it (as the tests' `parseXmlWithJuce()`
  does, `tests/Fuzzer.cpp`), with that text as a seed of each reader's fuzz case; and report it to JUCE. The rows of
  the backlog on what still holds JUCE's XML take these readers off it for good.

- **268. A text that isn't UTF-8, written or compared by the count of bytes its characters need, can be read past its
  end** (2026-12-04, found by the nightly's fuzzer in its own harness, under AddressSanitizer; the harness fixed). A
  `juce::String` made of a file's bytes with their count (`String::fromUTF8 (bytes, size)`, `MemoryBlock::toString()`)
  holds them as they are, and `getNumBytesAsUTF8()` counts what its characters would need: three for each byte, or
  start of a character cut short, that is no character (JUCE 9 reads U+FFFD there), so often more than the text
  holds, and `text.toRawUTF8()` with that count reads past the text. The places in `src/` that read by that count:
  `Held::equalsText()` for a tree's text (`src/model/base/Held.cpp`; past the text only where the count comes out
  the compared word's length), the tag and the attributes of the elements a DAWproject is written from
  (`DawProject.cpp`: `WrittenView`, made of the song), a DAWproject's entries' paths as it is written (`writePath()`),
  and the library's kept index as it is written (`src/services/Library.cpp`: `writeText`). Not found, whether a text
  that isn't UTF-8 reaches any of them in the app: the loader's numbers go by the bytes held (since 2026-11-18,
  `SongText.cpp`), an imported DAWproject's XML is refused unless it is UTF-8 (`isValidString()`), the names a folder's
  walk gives are made UTF-8 by JUCE (a byte that is none becomes U+FFFD), and a preset's and the run marker's texts
  are Phazite's own; what is left is a tree's or the song's text that came from a file as bytes, and the library's
  roots, which come from the settings. A user would meet it, at worst, as a few bytes of other memory written into a
  file, or a crash. To fix: one function for a text's bytes as it holds them (`std::string_view (text.toRawUTF8())`,
  as the tests' `getBytes()` in `tests/Fuzzer.cpp`) in `src/model/base/`, used at each of those places.
- **278. A track of the user's own named "X (bounce)" beside a track named "X" is left out when a DAWproject from
  Phazite's export is imported** (2026-12-08): as a new song its notes, its audio and its channel don't arrive, and
  as a branch from its version the song's track stays as it was, without what the other DAW changed of it; nothing
  says so. Why: the export marks a bounce only by its name (`bounceSuffix`) and its id
  ("t12b" beside "t12"), and the import (`ReadTracks::isBounce()`, `src/model/project/DawProject.cpp`) can't take an
  id that pairs with none as a sign that a track is the song's, as another DAW that saved the file again may have
  made ids of its own; so in a file from the export (by its application's name, or its comment naming a version)
  the name decides. A file from anywhere else keeps every track. To fix: where the file kept the export's ids (every
  track's is "t" and a number, or that and "b"), let the id decide both ways, so that a track with a plain id is
  never a bounce, and let the names decide only where another DAW gave ids of its own; or give a bounce a mark of
  its own in the file (the comment listing the bounces' ids, say), written by `writeTrack()` and read by
  `isBounce()`. No test has the id rule decide alone yet (a file whose ids are kept and whose bounce is renamed).

## Versions

- **196. Nothing frees the room of the versions' store yet: a project's `Versions` folder only grows.** Decided on
  2026-11-20 (the owner): the store deletes nothing by itself, ever; the room is freed by hand, by a command, Free Up
  Space (roadmap step S4.4), which lists what it would remove and works only in a history one computer has written.
  What follows is the state of the code, and why the sweep's own letting go stays off. An undone version, a
  deleted branch's versions and the song left on it, the snapshots Local History no longer lists, and their bounces and
  edited messages keep their room for ever. Recover Lost Versions stops offering them after 30 days, and the room the
  Project view shows never falls but by Delete Bounce. The weekly sweep runs (it walks what is named, says when it can't
  be sure, and joins this computer's packs by size, so their count stays small), but its letting go is off in the
  product (`sweepLetsGo` in `src/model/versions/internal/StoreSweep.h`; the tests turn it on with `SweepLetsGo`). Why:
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
  `findRenumbering()` (`src/model/versions/VersionHistory.cpp`) keeps a merge's records only if the other head
  follows the merged-in version; a merge of a version after the parting on a third line is dropped, though its
  `from` IDs are the parting's wherever the item was in the parting. To fix: for the other line's records only
  (`theirMerges`, `theirMergesAtParting`), also keep a merge whose merged-in version follows the parting; a `from`
  the parting doesn't hold (an item added after it) crosses to `from`, and the merge's own renumbering of what it
  adds deals with a collision. With tests: the P and P' history through the model, the same with a note in a clip P'
  added, and a criss-cross with two candidate partings. It changes which records every merge reads, so it needs its
  own review. Also then: the merge's check that each ID is held once (`holdsEachIDOnce()` in `VersionHistory.cpp`)
  and the loader's (`SongPieces.cpp`) made one function, which looks at a channel's fader and VCA IDs and skips
  elements of kinds it doesn't know, as the loader's does.
- **237. A merge's choice for where an audio clip's part of its file starts can move where it ends, and the end's own
  clash still shows the choice made before.** Both lines moved the start and the end of one audio clip's part of its
  file, differently; the start chosen first, past the end the song holds, takes the end along (a clip's part never
  ends before it starts), and the clash on the end still shows its old choice, which chosen again is then refused.
  Choosing the end first, or the other value for the end after, works. Why: a choice on a clip's property sets the
  clip's whole value (`chooseClash()`, `src/model/versions/VersionsModel.cpp`), and a value keeps the part in order.
  Found by reading (2026-11-21); needs both clashes on one clip. To fix: a choice that would move another property
  of the clip that has a clash of its own sets both clashes' choices to what the song then holds (or to none), with a
  test in `tests/VersionsMergeWaitingTests.cpp`.
- **239. A merge's clash on a property of an element both lines added, chosen as "what was before", takes the property
  away and leaves the element.** For a tempo: both lines add a tempo change at one beat, with different BPMs; Take What
  Was Before on the clash leaves a tempo change at that beat without a bpm, which reads and plays as 120 BPM and is
  saved so. Why: the merge keys a TEMPO by its beat, so the two are one element; the clash is on its `bpm`, with no
  value before (the line they parted from had no such element), and `chooseClash()`
  (`src/model/versions/VersionsModel.cpp`) removes a property whose chosen value is none. Fixed for the tempo map
  (roadmap step S5.20, the tempo map's switch, 2026-11-22): a clash in it is chosen through its value, and what was
  before takes away an entry the parting's song held none of at the clash's step (and a later choice puts it back as
  that side holds it). What is left of it for the tempo map: where the side before can't be read (its song isn't a
  `PHAZITE` element: `canRead` false in `chooseTempoMapClash()`), what was before still takes the bpm away, which
  reads as 120. Fixed for modulation too (roadmap step S5.20, modulation's third piece, 2026-11-22): a modulation both
  lines made of one parameter from one modulator, chosen as what was before, is taken away where the parting's song can
  be read (`chooseModulationClash()`, `src/model/modulation/Modulation.cpp`), with a test in
  `tests/ModulationWritersTests.cpp`. Fixed for a plug-in's value set by hand too (roadmap step S5.20, the devices'
  versions pass, 2026-11-23): both lines set a parameter the parting's song held no value of, and what was before left
  a VALUE without a value, which every reader read as 0, now and at every load; a clash on one is chosen through the
  store's functions (`chooseDeviceStoreClash()`, `src/model/mixer/DeviceClashes.cpp`), and what was before takes the
  value away, so that the plug-in plays what its state holds, with a test in `tests/DevicesVersionsTests.cpp` (the
  store's switch was to fix it, decision L.2 of the devices' design; its chooser made it one line here), which passes
  unchanged on the store's area since its switch (2026-11-23): the choice takes the song's entry of the value away from
  the keyed store (`DeviceStoreValue.h`: `withEntriesOf()`), where no element is left behind to read as 0. A property of
  a device, a container or a chain, of a device's VALUES or of its SOUNDS taken away means its default, which is
  right. Any other keyed element both lines added with a clashing property is likely the
  same (a chord, a chord lane's key, a MIDI link). A section's property can be so only in a damaged commit's song:
  sections merge by their IDs, and the merge renumbers what both lines added under one ID, or joins it (`renumberAdditions()`,
  `src/model/versions/SongMerge.cpp`); and there a void length chosen is refused (`chooseSectionClash()`,
  `src/model/arrangement/Sections.cpp`). Found by the
  review of roadmap step S5.20's tempo map listener (2026-11-22). To fix: where the parting had no element at the
  clash's path, what was before removes the element: the merge reports such a clash as one on the whole element, or
  `chooseClash()` is told that the parting held none; the tempo map does it through its value (`chooseTempoMapClash()`),
  and each other area can as it becomes a value (roadmap step S5.20). `tests/VersionsMergeWaitingTests.cpp` checks the
  tempo map's (the case of a conflict on a tempo's bpm, ramp and a tempo both branches added, "chosen each way").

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

- **223. A clip's render is absent for a moment as a newer copy takes its place, and a plan made then plays the clip
  silent.** An export (which now makes the renders it needs on its own thread) and the background threads may make the
  same render at once; each writes a part file and moves it over the render (`renderClipAudio()`,
  `src/model/arrangement/ClipRenders.cpp`), and JUCE's `moveFileTo()` deletes the target before it moves. A compile in
  that instant finds no file. To fix: replace the file in one step (`writeWholeFile()`'s way, or a move that replaces),
  and an export that leaves to the background threads the renders they are already making.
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
  (`src/model/devices/ReverbSound.cpp`, `setImpulseFile()`): a file another program rewrites between the decode and
  the copy leaves the earlier sound playing under the later copy until the project is opened again. To fix: take the
  source's size and time as the decode begins and keep the decoded sound only if they are the same when the copy is
  made; otherwise let the engine read the copy.
- **272. Clean Up offers a sound file under a link's name inside the Audio folder** (2026-12-07, found in the review of
  the sampler's instrument loading; read, not reproduced; older than that piece, and the same for a clip's file).
  Clean Up lists the Audio folder following the links inside it (`src/model/project/UnusedAudio.cpp`, the
  `RangedDirectoryIterator`), while what the song names is shielded under one spelling: with `Audio/Link` a junction
  to `Audio/Samples`, a recording an SFZ names as `Link/C4.wav`, or a clip's file used as `Samples/C4.wav`, is offered
  as `Audio/Link/C4.wav`, and deleting it deletes the recording in use. Only a link someone made by hand inside the
  project's Audio folder shows it. To fix: list without following links (a link is then left alone), or compare the
  real paths of both sides.
- **273. The Sampler's editor cuts controls at a third of the dock** (2026-12-08, found by the test of the editor's
  widths as the instrument's view was built; older than it). At 184 px, a third of the default dock, Classic mode's
  Loop Start, Loop End and Crossfade, every mode's Level and Key Tracking and one untitled control are cut by their
  parts (`src/ui/devices/SamplerEditor.cpp`); the instrument's own part fits. The test allows there exactly what
  Classic mode cuts (`tests/SamplerInstrumentEditorTests.cpp`). To fix: a narrower layout for the Pitch, Voice and
  Filter columns, or one more page at that width, as the other editors have (`DeviceLayout.h`), then drop the
  allowance.
- **280. A frozen track can drop out of the track it plays into when a device it no longer plays listens to that track**
  (2026-12-09, found in the review of the plan's order by depth; read, not reproduced; older than it). A plan finds
  loops from what each channel needs (`SongPlayer::getChannels()`, `src/model/playback/SongPlayer.cpp`), and every
  device's sidechain is a need, those before a frozen track's freeze point too, which its frozen file plays in their
  place (`addDevices()` skips them). So with track A frozen and playing into track Z, and a compressor before A's
  freeze point keyed from Z, the two look like a loop, and when A comes first in the tracks' order Z refuses A: A's
  sound is missing from Z, live and in an export. To fix: count as needs only the sidechains the plan plays (not a
  frozen device's, nor one inside a container that is off), as `addDevices()` and `addContainer()` decide.
- **281. Render-ahead: a worker on the plan before can play a track's modulators while its fader reads them** (2026-12-09,
  found by render-ahead's builder in its second fix round and confirmed by the review; read, not reproduced; render-ahead
  is off, and nothing in the app turns it on before roadmap step S7.11's part B). An edit that gives track T's fader, pan or
  a send's level a route from one of T's modulators makes T live (`mayPlayAhead` false), but a plan switch doesn't raise
  the prediction's number, and the empty prediction is published only at the end of the part that takes the new plan. So
  a worker still holding the prediction before can take T's claim the moment the block lets go of it
  (`src/engine/core/EngineAhead.cpp`, `tryClaim (AheadSound::Claim::worker)`) and play T's modulators
  (`ModulatorNode::play()`, `keepPlayed()`) while the block's `getFaderModulation()` (`EngineStrips.cpp`) reads their
  values outside the claim: a data race, and for a block or two the fader reads points ahead of where it plays. To fix: an
  atomic flag on `StripState`, set under the block's claim while the plan it plays has `! mayPlayAhead` for the track and
  cleared when the track may play ahead again; a worker checks it right after `tryClaim`, with `isPrepared()`, and lets go
  if it is set. Fix before part B.

## Notes and clips

- **240. Two tempo changes can sit on one beat, and only the first comes back when the project is opened again.** A
  tempo change dragged onto another's beat on the tempo lane (`moveTempoChange()`, `src/model/transport/Tempo.cpp`:
  the grid makes that easy), or one that is not the first moved to the song's start, leaves two at one beat; the song
  plays them as the last of them says. The file's rule is one `TEMPO` for a beat (a tempo's key is its beat: the
  merge's key, and the check's `key` rule, `tests/SongCheck.cpp`), and as a song opens the loader keeps the first of
  each key (`makeDocumentConsistent()`; `docs/project-format.md`, "References"), so the tempo that played is the one that is
  lost on the next opening. Older than the tempo map's move to a value (the tree did the same). Found by the review of
  the tempo map's switch (roadmap step S5.20, 2026-11-22). To fix: what a tempo change moved onto another's beat does
  is the owner's to decide; this entry recommends that the move takes the place of the one there when the drag ends
  (not while it passes over it), as adding a tempo change at a beat that has one changes that one, with a test of a
  drag across a neighbour and one that ends on it in `tests/TempoTests.cpp`; then `checkSong()`'s `key` rule holds for
  every song the model makes, and the case "A tempo moved onto another's beat..." there checks the whole song, not
  its values alone.

- **235. A DAWproject import can put MIDI clips and audio clips on one track.** Audio and notes don't share a track
  in Phazite (a model function that puts a clip on a track asks `canTrackHold()`), and the import's reader
  (`src/model/project/DawProject.cpp`, where it adds a track's clips) puts whatever the file's track holds on one
  track without asking. Such a track then plays both, and the edits that ask `canTrackHold()` refuse on it what the
  import did. Found by reading, while the clips' writers were reviewed (2026-11-21); not seen with a real file. To
  fix: the import gives a track's audio clips a track of their own beside it (as the file's track is named, with
  " (audio)"), with a test in `tests/DawProjectTests.cpp` on a file whose track holds both; then the clips' own
  `addClip()` can ask `canTrackHold()` itself.

## The window

- **219. The browser opens a sound's file three or four times on the message thread at each step through its list.**
  At each arrow key the preview checks the file and opens it, a loop that plays in time opens it again and makes its
  whole stretched buffer, and the details open it for its levels and once more for what they say of it
  (`Previewer::play()` in `src/model/engine/Preview.cpp`, `SoundView::show()` in `src/ui/browser/SoundView.cpp`).
  Milliseconds on a local drive; in a OneDrive folder whose files aren't on the disk, or on a share, each step waits
  for the file. To fix: the length and the format from what the library's listing knows; the readers made on a job, as
  the clips' waveforms' are; the preview and the details started once the selection has rested a moment.
- **224. A waveform zoomed in far is drawn in steps, from its levels of 256 samples.** Where a pixel is fewer than 256
  samples (a short hit fitted in the audio clip editor, a playlist zoomed in far), a waveform shows as steps a level
  wide once its levels are read, where it showed the samples themselves. Why: a waveform lets its file go once its
  levels are read (JUCE workaround W59: it kept every clip's file open otherwise), and JUCE's thumbnail, with no reader,
  draws from the levels alone; before, it read the file's samples for what it drew, on the thread that paints
  (`CachedWindow::refillCache()`), which waited for a slow drive inside the paint. To fix: the fine levels of the
  stretch in view read on a job and kept while it shows. How fine a waveform must look close in is the owner's to say.
- **215. While the settings show, the system's own Close of the window does nothing** (the taskbar's Close and the
  window's menu on Windows, the window manager's close button on Linux), a click on its taskbar button or Win+Down
  doesn't minimize it, and its sides and bottom don't resize it: each only brings the window forward; Alt+F4 quits,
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

## Tests

- **191. `SandboxedPluginTests`: under AddressSanitizer on CI, a plug-in's load now and then ends without the
  plug-in** (2026-11-17, twice on `main`'s runs; 2026-11-19 on `b3d34c37`, in "A save asks slow plug-ins for their
  states at once...": after 20.5 s, "no parameter 60"). Probably again on 2026-11-22 (`693cb6b6`, in "A close and a
  save that wait on a slow plug-in...": the progress window of a save that should wait never came in two minutes,
  which a plug-in without parameters explains; the test says why the load ended since then). And on 2026-11-24
  with a real VST3 (`72a89aaa`, `Vst3PluginTests`, "A VST3 instrument bends for a pitch bend...": 20.6 s, then
  every tone silent; the same job run again passed), and on 2026-11-28 in the same case (`cef8f77f`: every tone
  silent; run again, it passed). The plug-in is no longer loading and has no parameters, so
  the next thing the test asks of it fails. Not the first lead (a load that meets a helper on its way out): there is
  one helper for each plug-in file, and the helpers crashed or ended by the cases before were other files'; that a
  load could go to a helper that had crashed a moment before was true, and is fixed, but none of the three failures
  was that. What fits: the 20.5 s is the helper's limit to start (`startMilliseconds`, `src/model/plugins/PluginHost.cpp`,
  kept by `Helper.cpp`'s watching thread) and no other limit. The likely cause, not proved (it needs Linux and the
  sanitizer): JUCE's `ChildProcess` allocates between `fork()` and `exec` (`juce_SharedCode_posix.h`, the `argv`
  array), and under GCC 13's AddressSanitizer a child forked while another thread held the allocator's lock waits
  on it for ever, never becomes the helper, and is ended at the limit. Since the fix round a failed test says the
  plug-in's status and why its load ended (`PluginInstances::getError()`, `TestSong::describePlugin()`): "Phazite's
  plug-in host didn't start." after about 20 s confirms the start. To tell a child that never became the helper
  from a helper slow to start: at a start that timed out on Linux, read `/proc/<child>/exe` (still the program
  that started it: it never did `exec`). To fix then: start the helper on Linux with `posix_spawn`, which allocates
  nothing in the child, as a JUCE workaround. Since 2026-12-01 Phazite starts a helper on Linux itself, with `posix_spawn` (`sandbox::HelperProcess`), which is the fix this entry names: remove the entry once CI's `linux-asan` has stayed clean of it.
- **213. Linux: a plug-in asked for just after its helper's process was ended can still be kept off as one that
  crashed as it loaded** (2026-11-19, CI's Clang job on `e5a255c3`, the first run of the test of known bug 191's
  fix there: `SandboxedPluginTests`, "A plug-in asked for just after its helper crashed opens in a fresh helper...",
  round 8 of 24, after eight rounds that passed). The test ends a helper with SIGKILL, waits until `/proc` shows it a
  zombie or gone, and asks for the plug-in again: the answer was "It crashed as it loaded, and stays off until it is
  reloaded." On Windows the same test passes every round, and it isn't run on Linux until this is found. Either
  `Helper::hasProcessEnded()` said the first helper still ran (JUCE's `ChildProcess::isRunning()` on Linux is
  `waitpid()` with `WNOHANG`, which the watching thread calls too: one of the two reaps the child, and the other
  gets no child), or the fresh helper's load failed as the first helper was taken down beside it (its pipe closed,
  its `Running` deleted on the endings' thread, a signal sent to a process number: `Helper::kill()`). To find it:
  run the test on Linux with the plug-in's status and error said at each step (`TestSong::describePlugin()` shows
  how), and which of the two helpers the failed load was sent to (`getHelper()`'s second try in
  `src/model/plugins/PluginHost.cpp`). Since 2026-12-01 one place alone reaps a helper's process, once, under a lock that every signal to it takes too (`src/sandbox/client/HelperProcess_linux.cpp`), so the first of the two explanations can't happen any more; the second stands, and the test is still not run on Linux.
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
  `_CRTDBG_CHECK_ALWAYS_DF` in `tests/TestMain.cpp` for one run), beside a build. CI's `windows-asan` job, started by hand on
  `fb9818b7`, ran the whole suite and reported nothing (2026-12-03).

- **265. A plug-in removed, ungrouped or moved right after a change in its own window can keep the state from before
  the change** (2026-12-03, found by the review of the fix for a close and a save that took an older answer).
  `PluginInstances::store()`, which `Song::storeDeviceStates()` runs before a device leaves or is copied, writes what
  the plug-in gave last and takes a later answer when it comes; but with an ask still out from before the change it
  asks nothing new, and the answer that then lands is that older one. The commands that wait for the plug-ins'
  states first (a save, a close, Duplicate, Delete, a version, a preset saved or loaded, Group, an export) are not
  met by it; those that don't wait are: Remove Device, Ungroup, a device moved between chains, a plain folder made,
  a plug-in's window closed. Seen by reading, not reproduced: a knob turned in the plug-in's window, Remove at once,
  Undo: the plug-in comes back as it was before the turn, and nothing asks again, as its instance went with it. To
  fix: `store()` counts an answer as the state only if it was asked at the plug-in's present count of changes
  (`hasGivenStateSince()`, the rule `askAgainIfOlder()` holds for the waits), and asks again otherwise; for a
  removal, which can't wait, the instance is kept until that answer is in, or the command waits as Delete does. A
  change a plug-in never reports while its window is open is missed either way (it moves no count).

- **274. `ProjectContextTests`, "Views hear what changed in the song...", hears a second notification where a
  preset's test with a plug-in ran before it in the same process** (2026-12-08; ctest runs each file alone and never
  shows it: seen running `--source-file=*\PresetTests.cpp,*ProjectContextTests*`, every time, with the program of
  2026-12-07 too). After `PresetTests`' "A device's preset loads into a device of its kind..." (the tests' plug-in
  in a helper), the later case's new song tells "tracks devices" and then, a message later, "devices" once more,
  with the song a version on, though it only renamed a track and added a Reverb; the case says what each
  notification held since then. Not found: what writes the new song's devices a message after the device was added
  (something the earlier case left in what the tests' songs share, the engine context or the plug-ins' hosting). To
  fix: find the write (a breakpoint on the devices' setter in the second turn), then either it is a real second
  write a user's song gets too after any plug-in was used, which is one change too many for every view, or the
  earlier case leaves something it should take down.

- **275. `FuzzTests` ended once with the heap found damaged (exit code 0xc0000374)** (2026-12-08; once, in a whole
  ctest of the Debug build with four test files at a time, right after "Fuzz: presets of every kind load into a
  song..." ended; not again in 20 runs of that case and the next and 8 of the whole file, four at once, nor in 40
  more under the C runtime's debug heap checking itself every 512 allocations, nor in the instruments' and the
  recordings' files under it). That exit code is Windows' own heap's, not the Debug runtime's guard bytes (which
  show a box): a write to memory already freed, or well past a block's end, by Phazite, JUCE or a driver's code in
  the process. The run was the first with the Sampler's recordings read from disk in it; reading that code found
  no such write, and the preset cases load no instrument. To find it: the tests take `PHAZITE_TEST_HEAP_CHECK=<n>`
  (and `PHAZITE_TEST_HEAP_KEEP_FREED=1`) in a Debug build on Windows (`tests/TestMain.cpp`), which names the test
  case and the stack of the first damage the debug heap finds; a run under page heap (`gflags`, which needs
  administrator rights) or CI's `windows-asan` nightly would name the write itself. If a test file ends with that
  code again, keep its output and run that file alone with the check on.

- **276. Folders are compared by how their paths are spelled, so a temporary folder with a short (8.3) name
  misleads Phazite** (2026-12-08; seen only in tests run with `TEMP` spelled short, as Windows spells it for some
  user names: `ActivityBarTests`, "Save Version saves the project...", finds no first version, and
  `ProjectViewTests` run whole ends on an empty optional after "A project opened while its versions are read shows
  its own count of unused files..."; and `AppShellTests`' walk of every control finds one without a hint under
  Versions > Changes there; all pass with `TEMP` spelled long, under ctest and in CI). One cause is
  `ProjectSession::isUntitled()` (`src/app/ProjectSession.cpp`): `isAChildOf` of the project's file and the folder
  untitled projects are made in, one spelled short and the other long, says a new project is not untitled. The
  same kind of comparison is in some forty places (`isAChildOf` and `==` on `juce::File` in `src/model/base/
  WholeFile.cpp`, `src/model/project/`, `src/services/Library.cpp`, `BrowserModel.cpp`...), each right only while
  both paths came from one spelling; a junction or a mapped drive would mislead them the same way. To fix: spell a
  path as the file system does once, where it comes in from outside (the temporary folder, a file dialog, a drop,
  a setting, a project's own folder as it opens), with one function of the model's (the Sampler's instruments have
  one for their files: `SamplerInstruments.cpp`, by `std::filesystem::weakly_canonical`), and run the tests once in
  CI's Windows job from a short-named temporary folder so that a new comparison by spelling shows.
- **277. With the temporary folder on a network path, 31 golden cases fail** (2026-12-08; seen only in tests run with
  `TEMP` set to a share's path, `\\localhost\C$\...`: the commands' goldens, renders, and an audio clip that gets
  the default length, `fileEnd` 0.5, where its file is 0.66 s long). Not looked into: it reads as a sound file not read
  through a path that starts with two backslashes, so the clip falls back to a length it assumes; a project kept on a
  network share may show the same. To fix: reproduce with one audio clip on such a path (`tests/ApplyAlikeTests.cpp`'s
  first song with an audio clip does it), find which reader refuses the path, and add the case to the tests.

- **279. A JUCE assertion in the library's walk when a folder it starts from can't be opened at that moment** (2026-12-08;
  Debug builds only; seen in 2 of 168 runs of `tests/CataloguePageTests.cpp` with twelve copies running at once, never
  in ctest or CI). The walk asks JUCE where a root folder leads (`describeWalkedFolder()`, `src/services/Library.cpp`:
  `juce::File::getLinkedTarget()`, JUCE workaround W67). Where Windows won't open the folder just then (a pack's folder
  as its install or its Remove moves it), JUCE falls back to reading it as a shortcut file through COM, which the walk's
  thread hasn't started, and asserts (`juce_ComSmartPtr_windows.h:142`); it then answers with the folder itself, which
  is right, so a Release build shows nothing. In a test the assertion net fails the test. To fix: resolve a root's path
  without JUCE's fallback (`std::filesystem::canonical` with an error code, as the sampler's instruments do for their
  files, and the folder itself where that fails), keeping the walk's loop tests as they are; not a wider allowance of
  the assertion in `tests/TestMain.cpp`, which would hide a call that really needs COM.

## The build

- **214. The compiler of CI's Windows jobs (MSVC 19.52) gets some sums of beats wrong in optimized builds**
  (2026-11-19, found through known bug 204; MSVC 19.51 on the owner's PC, GCC and Clang get them right). Seen, each in
  a CI run: `BeatRange (std::max (a.getStart(), b.getStart()), std::min (a.getEnd(), b.getEnd()))` ending at its
  start (windows-release and windows-profile: Consolidate over part of a clip lost its notes, 204); a test of such
  sums crashing (windows-release); and, in a probe of single sums (windows-profile), `std::max (std::max (a, b),
  std::min (c, d))` of four named `BeatPosition`s giving 0, and a `std::min` of two kept in a local giving 0: no
  temporary in either, so it isn't the code's fault. The same sums with a plain class of one double, with doubles
  and with strings came out right, and so did every one of them in the next run, after more probes were added to
  the same file: which sum goes wrong depends on what is compiled around it. So the installer CI builds
  (windows-release) may hold such a sum anywhere `BeatPosition`s or `BeatDuration`s are compared through `std::min`
  and `std::max`, and the tests show only those a test happens to reach. What was done: the six places that made a
  range of `std::min` and `std::max` of getters ask the range for its union or intersection, and
  `tests/CompilerProbeTests.cpp` runs the sums one at a time, guarded, and says what it finds as a warning (ctest
  shows a test's output only when it fails: to read it, make its last line a `CHECK` on a branch of its own). To
  settle it, one of: CI's Windows jobs pinned to the MSVC the owner's PC has, if the runner's image holds it
  (`cmake/toolchains/windows-msvc.cmake` takes the newest); the fault reported to Microsoft with a case cut from the
  probe; or `BeatPosition` and `BeatDuration` given `min` and `max` of their own that compare the doubles, and
  every `std::min` and `std::max` of them in `src/` moved to those, with a count in `tools/check-architecture.sh`.
  Until then a release for others should be built with a compiler the tests passed on without this entry's cases.
