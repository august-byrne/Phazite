# Architecture

Phazite's code is in layers, so that the UI can change without touching the rules of editing, every edit can be tested
without a window, and a part of the engine could be replaced later. This page is the map of the layers and the rules
that keep them apart. Each source folder's `README.md` lists its files; [design section 24](design.md) says why the
structure was chosen.

## The layers

An arrow means "may include". Tests (`tests/`) and tools (`tools/`) may include anything.

```mermaid
flowchart TD
    app["src/app<br/>the app"]
    ui["src/ui<br/>the window's components"]
    services["src/services<br/>what the app keeps outside a project"]
    player["src/player<br/>what plays the song"]
    model["src/model<br/>the song model"]
    engine["src/engine<br/>the playback engine"]
    sandbox["src/sandbox<br/>what Phazite shares with its helpers"]
    host["src/host<br/>the helper program, PhaziteHost"]
    gallery["src/gallery<br/>the design tokens' gallery, PhaziteGallery"]
    devices["src/devices<br/>the devices' DSP"]
    text["src/text<br/>the text a user reads"]

    app --> ui
    app --> services
    app --> player
    app --> model
    gallery --> ui
    gallery --> services
    gallery --> player
    gallery --> model
    ui --> services
    ui --> player
    ui --> model
    services --> player
    services --> model
    player --> model
    player --> engine
    player --> sandbox
    model --> engine
    model --> sandbox
    host --> sandbox
    engine --> devices
    sandbox --> devices
    model --> devices
    host --> devices
    devices --> text
```

Every layer may include `src/devices/`, and every layer `src/text/`, the bottom one; the diagram leaves out the arrows
from `src/app/`, `src/gallery/`, `src/ui/`, `src/services/` and `src/player/` to `src/devices/`, and from every other
layer to `src/text/`.

| Layer | May include | Built into |
|---|---|---|
| `src/app/` | `ui/`, `services/`, `player/`, `model/`, `devices/` | `phazite_app` (a library the tests link) and the `Phazite` program (`Main.cpp`) |
| `src/ui/` | `services/`, `player/` and `model/` (not their `internal/` headers), `devices/` | `phazite_ui` |
| `src/services/` | `player/`, `model/`, `devices/` | `phazite_services` |
| `src/player/` | `model/` (its `internal/` headers too), `engine/`, `sandbox/`, `devices/` | `phazite_player` |
| `src/model/` | `engine/`, `sandbox/`, `devices/` | `phazite_model` |
| `src/engine/` | `devices/` | `phazite_engine` |
| `src/sandbox/` | `devices/` | `phazite_sandbox` |
| `src/host/` | `sandbox/`, `devices/` | `phazite_host`, and the `PhaziteHost` program |
| `src/gallery/` | `ui/` and what it may: `services/`, `player/` and `model/` (not their `internal/` headers), `devices/` | the `PhaziteGallery` program, which is never installed |
| `src/devices/` | `text/` | `phazite_devices` |
| `src/text/` | nothing of the others, and no JUCE | `phazite_text` |

Each layer's library links those it may use and no other (`CMakeLists.txt`, "What each layer links"), and a program those
whose headers its own files include. `phazite_juce`, which is no layer's, compiles JUCE once for every program: only it
links JUCE's module targets. The libraries share `src/` and JUCE's one folder of modules, so an include that breaks the
table still compiles: the script below finds it ([The rules](#the-rules)). A call that breaks it doesn't link in the
programs that link the lower layers whole, every file of theirs, and nothing above them: `phazite_engine_tests` the
text, the devices and the engine, `phazite_song_tests` the model, and the tests' helper, `phazite_test_host`, the
sandbox and the host.

## What each layer is for

- **`src/app/`** creates everything and connects it: startup, the main window with its menus and dialogs, and the open
  project. It owns the services and hands them to what needs them.
- **`src/ui/`** is what the user sees and touches: the theme and its design tokens, the base controls, keys and keymaps,
  the device editors, and a folder for each view. It decides nothing about the project: it runs commands and calls model
  functions, by IDs.
- **`src/services/`** holds what the app keeps outside any project: the settings, recent projects, the browser's
  library, the Phazite Sounds download and the update check.
- **`src/player/`** is what plays the song, one folder per area: the song compiled into what the engine plays, the
  transport, recording, exports, freezes and bounces, the audio devices, live MIDI and the plug-ins' hosting. It hears
  the song change and answers what editing asks of playback. It has no window code, and an `internal/` folder in each
  area, as the model has.
- **`src/model/`** is the song model, one folder per area: the song and its rules, the commands with undo, saving and the
  versions. It has no window code, and each area keeps its insides in an `internal/` folder that the UI never includes. It
  knows nothing of what plays the song: a program that only opens, edits, saves or compares songs needs no more than the
  model and what is below it.
- **`src/engine/`** is Phazite's own playback engine. It plays what the player compiles from the song, live on the audio
  device and offline in renders, and knows nothing of the song model.
- **`src/sandbox/`** is what Phazite shares with the helper processes that host plug-ins: shared memory, the channel a
  plug-in's blocks go through, and the control channel's messages.
- **`src/host/`** is the helper program, `PhaziteHost`, which hosts plug-ins in processes of their own, so that a
  plug-in that crashes can't take Phazite with it. Nothing includes it.
- **`src/gallery/`** is the gallery, `PhaziteGallery`: a program for a designer that shows the design tokens, the base
  controls and some of the window's pieces in each theme and at each scale, and reads the theme files as they are saved
  (`docs/designer-guide.md`). It may include what `src/ui/` may, and `src/ui/` (not the app, nor the `internal/` headers
  of the model and the player), and nothing includes it.
- **`src/devices/`** is the DSP of Phazite's own instruments and effects, the modulators and the stretcher, written so
  that it could run on another engine.
- **`src/text/`** is the support code of the strings table, the text a user reads (`resources/strings/`): a text of
  the table as a constant, a sentence with its parts put in, a plural, a list joined. The build makes each area of the
  table into a header beside it (`PhaziteText/<area>.h`), which every layer may include.

## How the song becomes sound

The song lives in the model (`src/model/base/Song.h`) as immutable values, an area for each part of it
(`src/model/base/internal/SongValues.h`); a project file is the song's form, written from a state of it and read into one,
and a version's pieces are cut from a state as the same writers write it (`src/model/versions/internal/SongPieces.h`),
read back into a state, and the song made like that state area by area through each area's own code
(`src/model/versions/internal/ApplySong.h`). A merge of two lines takes three states and gives one
(`src/model/versions/internal/SongMerge.h`), going through the songs written into the file's form as a tree of the
model's own (`src/model/base/internal/ElementTree.h`) by the schema's descriptions alone, and reading the merged song back
into a state by the song's readers.
An open song is played by its playback session (`src/player/playback/internal/PlaybackSession.h`), which hears each
area's changes through the song's one listener (`SongValues::Listener`), marks what changed and compiles the song's
values into a plan (`src/engine/core/Plan.h`) through `SongPlayer` (`src/player/playback/internal/SongPlayer.h`), giving
the engine a new plan at most once a turn of the message loop; values set by hand reach what plays at once, without a
new plan. A plan is built on the message thread and handed to the audio thread whole (`src/engine/core/Handover.h`);
what sounds on from one plan to the next, such as a reverb's tail or a fader, is kept by the song's IDs, so that a new
plan doesn't reset it.

What editing asks of what plays the song, or tells it beyond the song's own changes, goes through a few small interfaces
of the model's, which the player answers:

- `Playing` (`src/model/base/internal/Playing.h`), which the session sets on its song (`Song::getPlaying()`): whether it
  plays or records, where its playhead is, what a parameter played last, and its plug-ins as they are loaded
  (`LoadedPlugins`, `src/model/plugins/internal/LoadedPlugins.h`); and what editing has it do, such as play the notes
  just drawn;
- `AutomationPasses` (`src/model/base/internal/AutomationPasses.h`), which the session's automation writer sets on the
  song (`Song::getAutomationPasses()`): the automation being written by hand;
- `ProjectPlayer` (`src/model/project/internal/ProjectPlayer.h`), what plays the song open in a project's context: it
  makes the session of each song opened, knows the plug-ins found by scanning and renders the versions' bounces. The
  context has a `PlayerMaker` make it (`src/model/project/PlayerMaker.h`), which in the app is the engine context.

A song that nothing plays has none of them. It is opened, edited, saved and compared the same: it is stopped, its
playhead where playback starts, and each parameter has the value set by hand (`tests/SongAloneTests.cpp`).

What changes the files the song plays where nothing of the song changes (a clip's render made, the project moved) tells the
song (`Song::tellPlayedFilesChanged()`), whose session gives the engine a new plan before the call returns.
The engine (`src/engine/core/Engine.h`) plays each block from the audio device's callback, with worker threads for the
tracks' strips, and plays each device through a `DeviceRunner` (`src/engine/nodes/DeviceRunner.h`), which hands it the
audio, the notes and its parameters' values; the device answers each block with whether it may rest
(`devices::Played`), and reads nothing of the engine. What never changes for a kind of device (that it takes its blocks
whole, as a plug-in does) is a field of its description (`devices::DeviceInfo`), which the runner and the engine read.
Phazite's own devices run there as their DSP from `src/devices/`. A
plug-in runs in a helper process: its runner hands each block whole through the plug-in's channel in shared memory
(`src/sandbox/core/BlockChannel.h`), one round trip with a deadline, and the helper (`src/host/core/Instance.h`) plays
it on a thread of its own and answers in the same place, so that a plug-in that hangs makes only its own blocks late.
Exports, freezes and bounces compile the song the same way and play it offline, on an engine of their own
(`src/player/playback/internal/OfflineRender.h`).

## The rules

`CLAUDE.md`, "Architecture rules", states them in full. In short, with why each exists:

- **Dependencies point down**, as the table above says. Code that reaches up a layer ties the lower layer to the upper
  one, so that neither can change or be tested alone.
- **No window code below the UI.** The services, the player, the model, the engine, the sandbox and the devices include
  no JUCE window module, `juce_graphics` among them, and name no window class (a colour in the model is a
  `phazite::RgbColour`, of which the window makes a `juce::Colour`), so that every edit and everything that plays can run
  without a window: in tests, on a headless CI machine, in a render.
- **Each folder of `src/ui/` includes only those before it**, in this order: `theme/`, `components/`, `input/`,
  `devices/`, `timeline/`, `playlist/`, `pianoroll/`, `audioclip/`, `mixer/`, `browser/`, `project/`, `versions/`,
  `shell/`. Then what every view builds on knows no view, and a change to one reaches only the folders after it.
- **What edits the song includes nothing that plays it.** The player hears the song change through its listener, and what
  editing asks or tells it besides goes through the song or its project's context ("How the song becomes sound"), which
  have an answer where nothing plays. Then what edits a song needs no sound device or plug-in to run or to be tested, a
  program that only opens, changes or compares songs needs no player, and a change to the player reaches none of it. No
  header of the model's declares what the player defines, so that the calls point down as the includes do.
- **In the model, `base/` includes no other folder.** All that `base/`'s headers declare is defined in `base/` too, so
  that none of its calls leads up.
- **What edits the song asks the program for its main thread**, the one that makes and changes songs: which thread that
  is, and to run a job there later (`src/model/base/MainThread.h`). It never names JUCE's message manager, so each program
  says in one place, as it starts, which thread its songs are on. The app, the gallery and the tests give JUCE's message
  thread. Timers and coalesced updates are JUCE's classes still, and run in its message loop.
- **The engine, the sandbox, the devices and the helper are engine-neutral.** They know nothing of the song model, so
  that a part of the engine could be replaced without rewriting the rest. The devices use JUCE's `juce_core`,
  `juce_audio_basics` and `juce_dsp` only; the engine those and r8brain-free-src; the sandbox `juce_core`,
  `juce_events` and `juce_audio_basics`. Three libraries the devices use besides, none of which knows a song or an
  engine: Rubber Band (`src/devices/stretch/`), r8brain-free-src (`src/devices/amp/RateMatch.cpp`) and
  NeuralAmpModelerCore with Eigen, which `src/devices/amp/NamCapture.cpp` alone includes.
- **The song's values stay in the model.** The immer library, which holds the song's areas as immutable values
  (`src/model/base/internal/ValueArea.h`), is included in `src/model/` alone (and the tests): what the window and the
  services get of the song is Phazite's own types, so that how the model holds it can change without them. The player
  reads the values as the model holds them, and its song player names immer for it, through the model's `Immer.h`. A list
  of theirs is a `ValueList` (`src/model/base/internal/ValueList.h`), never immer's own, whose comparison says that some
  unlike lists are alike.
- **The UI decides nothing about the project.** It runs a command or calls a function of the model's or the player's, and
  a control changes a parameter through a `ParameterHandle`. Then the rules of editing are in one place, and a redesigned
  UI keeps them.
- **The model's insides stay in the model, and the player's in the player.** The UI (and the gallery) includes no
  `internal/` header and passes Phazite's own types (IDs, plain values, handles) across, so that either can change its
  insides without breaking the UI.
- **Every change to a project is one named undo step with one owner**: a command, or a function of the model's or the
  player's that is a change of its own. Then Undo always takes back exactly what the user did, by a name the user
  recognizes.
- **Each part of the song is changed by its own code alone** (the tracks' by `Tracks.h`, the clips' by `Clips.h`...),
  which works out the next value and sets it once, so that every edit of a part is in one place. What is never an undo
  step (mute and solo, view state, a plug-in's own settings) lives in a value written outside the history, never in one
  an Undo puts back whole.
- **View state is saved without an undo step** and doesn't count as an unsaved change: scrolling or folding a track is
  not an edit.
- **Every name saved in a project is defined once**, in `src/model/base/internal/Schema.h`, and Phazite saves its own
  values, never a library's enum numbers, so that a library's update can't change what a saved project means.
- **The text a user reads is in the strings table**, `resources/strings/en/<area>.json` (i18next's JSON format), which
  the build makes into a header an area (`cmake/Strings.cmake`), so that a writer changes a text in one place, a sentence
  is whole for a translator, and a second language could be laid over the English later without a call site changing.
  Names saved in files, IDs, keys and logs stay literals: a word both shown and saved is two things, a text where it
  shows and a literal where it is saved. `tools/check-architecture.sh`'s `user-text` rule counts a text left as a literal: none.
- **Settings go through `phazite::Settings`**, which lists every key once, with its default.
- **Colours, sizes, corner radii and fonts come from the design tokens**, so that a theme, or a designer, can change
  them in one place. The tokens are data (`resources/design/*.tokens.json`, in the Design Tokens Community Group's
  format), which the build makes into C++ (`cmake/DesignTokens.cmake` writes `PhaziteDesignTokens.h` into the build
  folder, which `src/ui/theme/DesignTokens.h` includes); the app reads no token file as it runs, and only the gallery
  puts a theme file's colours in place of the built ones (`ui::replaceThemeColours()`).
- **Values that change many times a second are polled**, never stored in the project or sent as change messages, and a
  display repaints only when what it draws moved, so that a quiet song costs nothing to show.
- **Whatever listens to a song listens to its values** (`SongValues::Listener`): a function for each area, told once for
  each change of its value, which only marks what changed and reads the song at a later moment, as during an Undo the
  step's other areas may not be back yet.
- **The time line's editors paint from what they keep** (the playlist, the piano roll and the audio clip editor, with their
  rulers, lanes and strips). Each keeps copies of what it shows of the song: the tracks' rows and clips, the sections, the
  chords and keys, the automation lanes' points, the clips' waveforms' stretches, the song's tempo map as a value
  (`SongTempoMap.h`) and the loop with punch (`SongChanges::loop`). It reads them again as it is told of a change
  (`ProjectContext::Listener::songChanged()`, by the groups and IDs that change what it shows) and as another project opens,
  and copies of the selection as the selection tells of a change; and after an edit it makes itself with the mouse or a key
  (a drag, a click, a field) it reads at once what that edit changed of them, so that the frame it made the edit in shows
  it, before the change is told. (The tracks selected show in the rows, the headers and the clips together, as the
  selection tells of them; a menu's item runs as a message of its own, and its change is told by the next.) While the
  mouse is down in a press or a drag of its own, it asks the project before each frame of the display for the song's
  changes not yet told (`ProjectContext::tellChangesNow()`, from `TimelineEditor::showFrame()`), which then tells every
  view at once rather than at the turn's end, each change once: the drag's own step (one past an edge, which scrolls the
  view and then moves what it drags) shows in that frame, with what the song's writers write after it (the freeze
  keeper's unfreeze, `Song::writePending()`), written first. Only then: the selection and the range tell of their changes
  by messages of their own, and the automation writer writes at the next turn, so outside a drag the changes come by the
  posted message, back to back with the selection's. A change of the selection says who made it (`SelectionOrigin`: the
  pointer, where the view's mouse code marks its changes with `SongSelection::ByPointer`, or a key or a command), which
  the playlist reads to bring only a key's or a command's selection into view. Its `paint()` reads those copies. What it
  reads lazily instead, kept by the song's version (the piano roll's notes, its ghost notes, its controller lane's
  values and the lanes its clips hold, which its tools find their own edits among before it hears of them), is read
  again where it is used next once the version differs, and held over changes that alter nothing it shows by one rule
  (`KeptSong::keepIfReadSince()`, `src/ui/timeline/KeptSong.h`, with the version the changes ended at,
  `SongChanges::version`). A change of the loop alone moves no version: nothing kept by it depends on the loop.

`tools/check-architecture.sh` counts what breaks these rules, and more: includes that point up a layer, JUCE modules
that the model and the layers below it may not include, a folder of `src/ui/` that includes a later one, includes in
`src/model/base/` of the model's other folders, JUCE's message manager named in the model, window modules and classes
below the UI, undo steps begun or the song's history moved outside the undo code, undo steps begun or the song's history
named in the UI, include loops in the model, the player and the services, `internal/` headers included in the UI and the
gallery, source files outside an area's folder, includes and CMake source paths that name no file exactly,
Tracktion Engine, threads ended by force, immer's headers included outside the model, immer's lists named outside
`ValueList.h`, `juce::UndoManager` or
`juce::UndoableAction` named in `src/` (the song's undo history is Phazite's own, `SongHistory`), JUCE's reader of XML
(`juce::parseXML`, `juce::parseXMLIfTagMatches`, `juce::XmlDocument`, `getXmlFromBinary`, `ValueTree::fromXml`) named in `src/` outside `devices::parseOutsideXml()` (`src/devices/core/OutsideXml.h`,
which keeps from it a text it would read past the end of), and colours, font
sizes and corner radii written as literals in the UI (`src/ui/`, `src/app/` and `src/gallery/`) rather than taken from
the design tokens. It compares each count with its budget in `tools/architecture-budget.txt`, where every budget is 0;
every count must equal its budget. CI and the pre-commit hook run it; run `sh tools/check-architecture.sh` after changing
`src/`, `tests/` or `CMakeLists.txt`. A budget goes up only when a planned step moves code between layers on purpose, and
the commit that raises it says why in an `Architecture-Budget-Raise:` line, which CI and the pre-push hook check. The
budget of `model-base-upward` never goes up, whatever the message says, but in a merge with a commit that has no budget
for the rule: its code was never held to one, so the merge sets the budget to the merged code's count.

The script doesn't count everything: a function that a lower layer or `src/model/base/` declares and what is above it
defines, the undo steps' names and owners, view state, the schema's names and the sizes the design tokens should hold
beyond fonts and corners are kept by review and by the tests (the golden files among them).
