# resources/strings: the strings table

The text a user reads, in English: names, labels, menu items, descriptions, messages, the commands' texts, the undo
steps' names, the devices' and their parameters' names. The code shows it from here, never from a literal of its own
(`src/text/README.md` says how the code reads it; `CONTRIBUTING.md`, "Adding text", how to add some).

`en/` holds one file an area: a folder of `src/`, or a part of one worked on together, small enough to read at a glance.

| Files | Whose text |
|---|---|
| `devices-<device>.json` | A device of Phazite's own (`src/devices/`): its name, its parameters' names, its choices. `devices-dsp` holds what several devices share (filter modes, note values), `devices-modulators` the modulators', `devices-drums`, `devices-samples` and `devices-wavetables` the factory's drums, sounds and wavetables. |
| `model-<folder>.json` | A folder of `src/model/`: its commands (`commands`, by their IDs), its undo steps' names (`steps`) and the sentences it builds. `model-commands` holds the commands' categories (`categories`). |
| `player-<folder>.json` | A folder of `src/player/`: its commands, its undo steps' names and the sentences it builds. |
| `ui-<folder>.json` | A folder of `src/ui/`: its commands and its texts. |
| `app.json` | `src/app/`: the main window's commands and texts. |
| `lists.json` | The words that join a list: "Bass and Drums", "Bass, Drums and Keys". |

Every area is listed in `PHAZITE_TEXT_AREAS` in `CMakeLists.txt`; a file there that isn't listed stops the configure.

## The format

i18next's JSON format, version 4 (https://www.i18next.com/misc/json-format), so that writers' and translators' tools read
it, and nothing of it but these:

- **A text** is a string under a key: `"feedback": "Feedback"`. Keys are C++ names in camelCase: a small letter, then
  letters and digits (`pingPong`, `db12`, `bars2`), never one of C++'s words (`delete`, `new`, `default`: write
  `deleteCommand`).
- **A group** is an object of texts: `"parameters": { "mix": "Mix" }`. The code reaches the text as `parameters::mix`.
- **A part put in** is `{{name}}`, named in camelCase too, and not as a text of its group or of the groups around it:
  `"couldntOpen": "Couldn't open {{file}}: {{reason}}"`. Put the parts where the sentence wants them; the code passes
  them by name, so their order is yours.
- **A plural** is two keys, `_one` and `_other`, with `{{count}}`: `"notes_one": "Cut Note"`, `"notes_other": "Cut
  {{count}} Notes"`. The one form has no part the other lacks, and may leave out any of the other's (`{{count}}`, or a
  part that says nothing of one thing: "its header"). The verb agrees inside each form: `"tracksDropped_one": "The track
  was dropped"`, `"tracksDropped_other": "The {{count}} tracks were dropped"`.
- **A note** for whoever writes or translates a text is a string under the same key with `_note` at its end: what the
  text is, where it shows, what a part holds, how long it may be. A note may stand beside a text, a group or a plural
  (`"notes_note"` for `notes_one` and `notes_other`). Tools that don't know it ignore it; the build writes it above the
  text in C++.
- **A command** is a group under `commands`, by its ID (`edit.cut` is `commands.edit.cut`), with its `name`, its
  `description` (one sentence) and its `synonyms`: other words the command palette's search matches, one text with a
  comma after each (`"clipboard, move, take out"`). A command without synonyms has no `synonyms` key.

UTF-8, two spaces to indent, one entry a line, so that a change is one line of a diff. Keep a group's texts in the order
a reader meets them (a device's parameters as its editor shows them, a command's name before its description); the
build reads the keys in their alphabetical order, whatever the file's.

Not here: names saved in files (a choice a device saves by name, a factory drum's name in a project, the folder a
device's presets are kept in, `DeviceInfo::presetFolder`: the code keeps those as literals beside the text shown, and
`tests/SavedNamesTests.cpp` pins them), IDs, settings' keys, file names, logs, and the text that already lives in other
resource files (outlines, progressions, keymaps, notices, presets' names). A preset file's own `name` (written by
`src/model/presets/Presets.cpp` as the device's name when it is saved) is only shown and grouped by (the browser's tags,
the library's groups): nothing finds a preset or its folder by it, so it may stay the English name it was saved with.

The units (`units.json`: "dB", "kHz", "ms", "%", the pan's sides, "On" and "Off", beats and bars) are one area that every
layer's values use: `{{value}}` is the number as the formatter writes it. A unit typed back into a field is read from the
same texts (`src/model/base/UnitText.h`): its shown unit, in any case, and the endings of its `...Typed` list (lower case,
a comma after each), which are read and never shown.

## Changing a text

Edit its string and build. Only the files that show that area's text compile again. Tests that look a control up by its
title, or compare a message, write the text out, so a changed text fails them where it shows: change the test with the
text. The golden files record what the commands, the devices and the editors say: a change of text is a change of
behaviour, so run the golden suite with `PHAZITE_UPDATE_GOLDEN=1` and read `git diff tests/golden` before committing.

## Adding a text

Add the key to the area of the file that shows it (a new area: a new file, and its name in `PHAZITE_TEXT_AREAS`), with a
note if a writer can't tell from the text alone where it shows or what a part holds. The code then names it
(`src/text/README.md`).

## Terms

One thing has one word, spelled one way, everywhere the window says it.

- **Spelling:** American English in every text a user reads ("color", "center", "gray", "normalize", "license"). A saved
  name, a parameter's ID or a key keeps its own spelling (the Saturator's `colour`); a search synonym may name the other
  ("colour").
- **Case:** a command's, a menu item's, a button's or a parameter's name in title case ("Follow Tempo", "Delete Key
  Change Here"); a sentence, a tooltip or a field's title in sentence case ("Fine tuning"). A name that opens a card or
  asks for more before it acts ends in "..." ("Quantize...", "Type a Value...").
- **Delete and Remove:** Delete takes away an item the user selected on a lane or the time line (a note, a clip, a warp
  marker, a key change, a tempo change, a slice); Remove takes something off what holds it (a device off its chain, a
  send, a modulation, a fade off its clip, a MIDI link, a lane off the view).
- **The parameters' five words**, one meaning each: Mix the dry and wet balance; Gain a boost before the device's work;
  Output the level after it; Level a voice's, an oscillator's or a pad's; Volume a track's fader alone. **Width** is a
  stereo image's width; **Spread** spreads voices or copies across it; Range is how far a value reaches (the Note
  Follower's).
- **Counts and lists:** a count is a plural (`_one`, `_other`), never "1 tracks"; a list of names is `text::joinList()`
  ("A, B and C"), never a separator of the area's own. Pieces whose number is fixed are one text with its parts, a text
  for each mix of them where some may be missing (`model-versions` `changes.message`, the piano roll's Quantize name).
  Only whole pieces of any number are joined otherwise: sentences with a space, and clauses that hold commas themselves
  with "; " (what a DAWproject left out, the recordings a take lost, the versions or files a check found unreadable, the
  knobs a version moved in each device). Whole texts shown as paragraphs (a dialog's reason, then its question) are
  joined by `text::joinParagraphs()` alone, which puts the blank line between them: neither text says the other, and
  neither has to end in a full stop for the other to read right.
- **Units** live only in `units.json` (a unit, a sign, a ratio, a range, sizes in bytes, the dash of no value), read
  through `units::` and `src/model/base/UnitText.h`; an area keeps none of its own.
- **One entry for a text said twice:** it lives in the area of the lowest folder that says it (the model's below the
  player's, and both below the window's; in `src/ui/`: theme, components, input, devices, timeline, playlist, pianoroll,
  audioclip, mixer, browser, project, versions, shell), and the folders above read it from there; texts a folder's own
  views share are in its area's `shared` block. The words of buttons and choices (OK, Cancel, Close, Done, Delete, None)
  are `ui-components` `buttons`. The same words for different things stay apart, each noted (a wavetable's "Comb" and the
  filter's "Comb +"; the Delete command, the Delete tool and a Delete button).
- **A shown text is never read back:** code doesn't compare, cut, join with punctuation or change the case of a text
  from this table. It asks the model or the device's description for the fact (an automatic save, a mixer's own
  control, a kit's name, a line's automation), or shows a whole text of its own for each case (a sentence's first word a
  capital: its own text). Two uses stay on purpose: what a user types is read against the words the table shows them
  (a unit typed into a field, `src/model/base/UnitText.h` and `src/ui/components/ValueText.cpp`; a choice typed by its
  name, `src/model/devices/ParameterHandle.cpp`), and the changes list marks a device added or taken away with "+ " or
  "- " before its name. Still open: `src/ui/input/CommandUI.cpp` capitalizes the names JUCE gives keys, and
  `describeKey()` in `src/model/base/NoteValues.cpp` writes a scale's name in lower case after its root.
- **A command or a menu named in a sentence** is a part, filled from where the name lives: a command's name from the
  registry (`getCommandName()`, `src/ui/input/CommandUI.h`), a menu's place from `ui-input` `menuPath` with the `menus`
  and `submenus` names ("Help > Lessons"); never its words written into the sentence, which a renamed command or a
  translation would leave behind. Still open: the device menus' `ui-devices` `deviceMenus.noInstrumentPlugins` and
  `noEffectPlugins` (Scan for Plug-ins: the menus are made without the commands at hand), and the model's texts that
  name Back to Now or Export Song (`model-commands` `edit.undo` and `edit.redo` `backToNowFirst`; `model-project`
  `cleanUp.notWhileVersionOpen`, `dawProject.tooLarge` and `tooManyFiles`; `model-versions` `editBranch.busyRecording`,
  `history.versionOpen`, `refusals.openedWhileRead` and `renderHasVersion`, and the descriptions of `version.open` and
  `version.bounce`): the model has no command's name at hand below the window.
- **Files' names are not texts:** the name a new project's file and folder have until its first save ("Untitled") and
  a copy's ("Song copy") are names saved on the disk, literals in the code as every name saved is, the same in every
  language.

## What the build refuses

`cmake/Strings.cmake` makes each area into a header as Phazite builds. It stops the build, naming the file, the key and
what is wrong, for:

- a file that isn't JSON: a comment, a comma after a last member, a key twice in one object;
- a key that is no C++ name in camelCase, is one of C++'s words or a system header's macro (`near`, `small`, `major`),
  or ends in something other than `_one`, `_other` or `_note`; two keys that make one name in C++ (`moved` beside
  `moved_one`);
- a value that is neither a text nor a group (a number, a list);
- an empty text, or one with a control character (a line break, a tab);
- a `{{` or `}}` that isn't a part's, a part's name that is no C++ name or is one of C++'s words, a part named as a text
  of its group or around it, and i18next's other forms: `$t()` (a text inside a text) and a format after a comma
  (`{{value, number}}`);
- a plural with one form missing, or a part in its one form that its other form lacks;
- a note without its text.

A file may begin with a UTF-8 byte order mark, as some editors save one. An area's name is small letters and digits in
words joined by hyphens, and no area's name is the start of another's (`devices` beside `devices-delay`).
