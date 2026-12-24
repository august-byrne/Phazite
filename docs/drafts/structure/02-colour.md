# Draft: a colour of Phazite's own in the model (branch structure/02-colour)

**Drafted, not built.** Nothing here was ever configured, compiled, linked or run, the tests included. What was run, by
script:

- `sh tools/format.sh --changed` and `sh tools/check-architecture.sh`, on each commit;
- a walk along the include lines of every file in `src/`, `tests/` and `tools/`, before and after, for what each names
  of the JUCE modules it no longer reaches;
- JUCE's reader of a colour's text and the new one, both written again in Python: they gave the same for 400,000 random
  texts, and JUCE's gave what the new test expects for each row of its table.

The last two scripts aren't in the repository. The branch starts from `device-ux-2026-12-18` at `6566d595`.

## What is drafted

1. **The type and what uses it.**
   - `src/model/base/RgbColour.h` and `.cpp`: `phazite::RgbColour`, red, green and blue with no alpha, and its text as a
     DAWproject has it, `toColourText()` and `readColourText()`.
   - `src/model/arrangement/TrackColours.*`: a track colour's exchange colour is one, and `getExchangeColour()` and
     `getNearestTrackColour()` give and take it. The sums are the same. The palette's table is `constexpr`.
   - `src/model/project/DawProject.cpp`: writes and reads its colours through the two functions.
   - `src/ui/theme/DesignTokens.*`: `ui::toColour()` makes a `juce::Colour` of one.
   - Tests: `tests/RgbColourTests.cpp`, new; a case in `tests/DawProjectTests.cpp` for tracks and markers with no colour
     or one that can't be read; `tests/TrackTests.cpp` and `tests/DesignTokenTests.cpp` with the new type.
2. **No `juce_graphics` below the window.** The core library's precompiled headers are without it;
   `model-window-includes` in `tools/check-architecture.sh` counts it in the model, the services, the engine, the
   sandbox and the devices; and `CLAUDE.md` and `docs/architecture.md` say so.
3. **This page**, and its line in `docs/README.md`.

What the window draws, what a song saves and what a DAWproject gets and gives stay as they were, so no golden file
changes. Nothing was moved or split, so there is no script to run again.

135 files no longer reach `juce_graphics`, and 24 of those no longer `juce_events` either, as both came to them through
`TrackColours.h` alone. None of them names anything of the two, so no other file needed an include. The 336 files that
name something of `juce_graphics` have it, by an include of their own or a header's, from `juce_gui_basics` (324), from
`juce_graphics` itself (`DesignTokens.*`, `KeptText.*`, `ThemeFile.cpp`, `SmartTool.*` and `tests/ClipTests.cpp`),
from `juce_audio_processors` (`src/host/core/Editor.*` and `tests/host/TestPlugins.cpp`) or from `juce_audio_utils`
(`src/ui/browser/SoundView.h`).

## What is missing

Nothing that was asked for. What stays:

- `juce_graphics` still comes into the model on the way, with `juce_audio_devices` (in `AudioDevices.h`,
  `AudioDeviceWatch.h`, `EngineContext.h`, `AudioIO.h` and `PlaybackHost.h`) and with `juce_audio_processors` (in
  `PluginScanner.h`, `DeviceType.h`, `PluginFiles.cpp`, `PluginHost.h` and `SandboxedInstance.h`). Of the 281 `.cpp`
  files in the five layers, 78 reach it so; 140 reached it before. The check counts include lines alone.
- What it does to build times isn't measured. With precompiled headers, those 78 files now read `juce_graphics` each for
  itself.

## Never compiled or run

All of it. The likeliest first errors:

- A file that had something of `juce_graphics` or `juce_events` through `TrackColours.h` alone, by a name the walk
  doesn't know. In `src/ui/`, `src/app/`, `src/gallery/` and `tests/` it shows only without precompiled headers.
- `tests/DawProjectTests.cpp`, the case "A DAWproject's track or marker with no colour...": its project.xml is written
  by hand, and the colours it expects of tracks that get none from the file lean on the import adding them in the
  file's order, each in the palette's colour after the one above it.
- `tests/RgbColourTests.cpp`: a `std::optional<RgbColour>` compared with an `RgbColour` in a `CHECK`.

## Reviewed by reading

A second reader went through the draft on 2026-12-24. Nothing was built for it either.

- **Read:** each part that changed and what calls it; `juce::Colour::fromString()` with the functions it reads by,
  beside the new reader; JUCE's constructors and `String` functions that the new code calls; how doctest compares and
  prints a value; the new import test, step by step through the import.
- **The files that reach less now**, looked for another way: an index of what each JUCE module's headers declare, and a
  walk in the order a compiler reads, which asks of each `juce::` name and each of JUCE's macros whether a module that
  declares it was read before that line. None is missing, whether a header is read alone or in its `.cpp` files, nor in
  any `ai/` branch merged with this one in memory. The headers of the two modules bring no standard header that
  `juce_core`'s don't.
- **What still names a class of `juce_graphics` below the window:** nothing in the five layers. The helper program
  does, for a plug-in's window (`src/host/core/Editor.*`: `juce::Rectangle`, `juce::Graphics`, `juce::Colours`); the
  rule doesn't count that layer.
- **The check:** its self-test passes, and fails with `juce_graphics` taken out of the rule.
- **Found and fixed:** what the check tells whoever breaks `model-window-includes` named `juce_data_structures` among the
  modules the model uses, which `model-juce-trees` counts there. It names the seven that the model includes.
- **Left:** `tests/SectionsValueTests.cpp` includes `juce_graphics` and names nothing of it, as it did before this
  branch.
- **In doubt:** no more than "Never compiled or run" names.

## Open choices

| Choice | The draft takes | What else there is |
| --- | --- | --- |
| A text that is neither `#rrggbb` nor `#aarrggbb`, but has enough hexadecimal digits for a colour: five, seven or more than eight of them, an alpha at the end (`#rrggbbaa`), `rgb(255, 0, 0)`, `cadetblue` | The colour it gave until now, which is a wrong one | No colour for any text but those two forms: the track then gets a new track's colour, and the section its role's |
| What the two text functions take and give | `juce::String`, as the DAWproject's writer and reader hold their text | `std::string_view` and `std::string`, so that the header needs nothing of JUCE |
| Where `ui::toColour()` is | `DesignTokens.h`, beside `getTrackHue()`, the one function of the window that calls it | A header of its own in `src/ui/theme/` |
| What the check counts below the window | Includes of `juce_graphics` | `juce::Colour` and its other classes by name too, in `model-window-references`: that would find one reached on the way. No file there names one now |
| A colour written in the UI as `toColour ({ 0x12, 0x34, 0x56 })`, which `ui-design-literals` doesn't see | Left so: nothing writes one | The new names in that rule's pattern |
| `CLAUDE.md`'s long line on what the script counts | As it was: its "JUCE window modules" are those of the rule above it, `juce_graphics` among them | The module named there too; `structure/01-checks` changes the same line |

## With the ai/ branches

Read through git on 2026-12-24: `ai/control` at `4f1c79bd`, `ai/models` at `fefbc53a`, `ai/stems` at `f6cc8ca2`,
`ai/sounds` at `e83fa252`, `ai/amp` at `7bb6fb56` and `ai/mix-check` at `d666e2cc`.

- None changes the palette, `DawProject.cpp`, `DesignTokens.*`, the architecture check or the tests changed here, none
  includes `juce_graphics`, and none has a file that needs an include now. `ai/stems` includes `TrackColours.h` in
  `StemsModel.cpp`, for the keys alone.
- All six change `CMakeLists.txt`, `src/model/README.md` and `src/ui/README.md` too, and `ai/amp` `CLAUDE.md` and
  `docs/architecture.md`, each in other places.
- `docs/README.md`: all but `ai/control` have a line for `drafts/` of their own. Keep one. This branch has `ai/amp`'s,
  word for word and in its place; `ai/sounds` has the same words higher up, so that merge gives two without a conflict.
- Merges tried in memory (`git merge-tree`) conflict in no other file where `6566d595` alone doesn't.

`structure/01-checks` changes the same script. A merge of its draft as it stood that day with this one had no conflict,
and the merged script passed its self-test.

## To begin with

From the repository's root, after `CLAUDE.md`'s check that no other build runs. The files of the change first:

```
git submodule update --init --recursive --depth 1
cmake --preset windows-debug
cmake --build --preset windows-debug --target phazite_tests
ctest --preset windows-debug -R "RgbColourTests|TrackTests|DesignTokenTests|DawProjectTests"
```

Then what reads the palette or a DAWproject beside them, and the golden files, which this change leaves as they are:

```
ctest --preset windows-debug -R "TrackReadersTests|TracksValueTests|SectionsValueTests|SchemaTests|FuzzTests|Golden"
```

Then every file without precompiled headers and with warnings as errors, as CI builds, which shows a missing include:

```
cmake --preset windows-debug -B build/windows-no-pch -DPHAZITE_PRECOMPILED_HEADERS=OFF -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build/windows-no-pch
```

And the whole, once:

```
cmake --build --preset windows-debug
ctest --preset windows-debug
sh tools/check-architecture.sh
```
