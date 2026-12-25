# src/text: the text a user reads, as the code takes it

The bottom layer, the static library `phazite_text`: the support code of the strings table
(`resources/strings/README.md`), written by hand. It includes no JUCE and nothing of the other layers, and every layer may
include it, `src/devices/` too, with the headers the build makes of the table (`docs/architecture.md`), whose folder
comes with the library.

| File | What it holds |
|---|---|
| `Text.h`, `Text.cpp` | `Text`, a text of the table; `Built`, a text with its parts put in; `Part` and `Count`, what is put in; `fill()`, which the generated functions call; `getPluralForm()`, English's rule; `joinList()`, a list as a sentence says it; `joinParagraphs()`, whole texts as paragraphs. |

## How the code reads the table

`cmake/Strings.cmake` makes each area of the table, `resources/strings/en/<area>.json`, into a header in the build
folder, `PhaziteText/<area>.h`, as Phazite builds: again whenever the file changes, and only the files that include that
area's header compile again. The area's words are its namespaces: `devices-delay` is `phazite::text::devices::delay`, a
group of it a namespace inside, a text an `inline constexpr Text`.

```json
{
  "parameters": { "feedback": "Feedback", "mix": "Mix" },
  "couldntOpen": "Couldn't open {{file}}: {{reason}}",
  "notes_note": "The undo step's name of a paste of notes.",
  "notes_one": "Paste Note",
  "notes_other": "Paste {{count}} Notes"
}
```

becomes

```cpp
namespace phazite::text::devices::delay
{
inline constexpr ::phazite::text::Area area_ { "devices-delay", 5 };

// Couldn't open {{file}}: {{reason}}
inline constexpr ::phazite::text::Text couldntOpen_text { "Couldn't open {{file}}: {{reason}}", 34, &area_, 0 };
inline ::phazite::text::Built couldntOpen (::phazite::text::Part file, ::phazite::text::Part reason)
{
    return ::phazite::text::fill (couldntOpen_text, { { "file", file }, { "reason", reason } });
}

// The undo step's name of a paste of notes.
// Paste Note
inline constexpr ::phazite::text::Text notes_one { "Paste Note", 10, &area_, 1 };
// Paste {{count}} Notes
inline constexpr ::phazite::text::Text notes_other { "Paste {{count}} Notes", 21, &area_, 2 };
inline ::phazite::text::Built notes (::phazite::text::Count count)
{
    return ::phazite::text::fill (::phazite::text::getPluralForm (count) == ::phazite::text::PluralForm::one ? notes_one : notes_other,
                                  { { "count", count } });
}

namespace parameters
{
// Feedback
inline constexpr ::phazite::text::Text feedback { "Feedback", 8, &area_, 3 };
// Mix
inline constexpr ::phazite::text::Text mix { "Mix", 3, &area_, 4 };
} // namespace parameters
} // namespace phazite::text::devices::delay
```

(the keys numbered in their alphabetical order; a text beyond ASCII is written in octal escapes, so that the compiler
reads the same UTF-8 whatever its code page).

- **A plain text** is a `Text`: a `constexpr` value that is a `std::string_view` in a constant expression (the devices'
  `constexpr` tables of `ParameterInfo`, `DeviceInfo` and choices take it as it is) and a `juce::String` wherever one is
  taken, made with `juce::String::fromUTF8`, never `juce::String (const char*)`, which asserts on anything but ASCII. The
  layer names no JUCE: the conversion is a template for any string type with `fromUTF8 (const char*, int)`.
- **A text with parts**, `{{name}}`, is a function with a parameter for each part, named as in the text, in the order the
  text first names them: a part missing or misnamed doesn't compile. A part takes a `Text`, a `Built`, a `juce::String`,
  a `std::string_view` or a whole number (`"…"` as a `const char*` doesn't convert: write `std::string_view ("…")`, or
  better, a text of the table). A number with decimals or a unit is made text by its formatter first. The function
  returns a `Built`, which converts as a `Text` does; its pattern is the `Text` `<key>_text`.
- **A plural** is a function of a `Count` first, then of the other parts: it picks the form by `getPluralForm()` and puts
  the count in. Each form is a `Text` too, `<key>_one` and `<key>_other`. A form with nothing to put in (`"Move Track"`
  beside `"Move Tracks"`) returns the table's own text, copied nowhere, so that such an undo step's name costs what the
  literal did (`tests/PerformanceGateTests.cpp` counts a track's move).
- **A list** is `text::joinList (items)`, with the words of `lists.json`: `"A"`, `"A and B"`, `"A, B and C"`. It takes
  an initializer list of parts or any range of what a part takes, such as a `juce::StringArray`.
- **Paragraphs** are `text::joinParagraphs ({ why, question })`: whole texts, a blank line between, an empty one left
  out. A dialog's reason and its question are two texts joined so, never one text with the reason as a part, since the
  system's reason may end without a full stop.
- **A unit** comes from the `units` area (`units::decibels (value)`, `units::beats::whole (count)`), and typed text is
  read back with the same texts: `dropUnit()` and `isTypedWord()` (`src/model/base/UnitText.h`).
- **A `std::string_view` of UTF-8 that isn't a `Text`** (a description's name read through a `ParameterInfo`, a factory
  list's entry) becomes a `juce::String` through `phazite::toString()` (`src/model/base/Utf8.h`), never
  `juce::String (view.data(), view.size())`, which reads the bytes as ASCII (`tools/check-architecture.sh`:
  `utf8-views`).
- **A text's place**: each `Text` holds its area (`getArea()`, with the area's name and its count of texts) and its
  number there (`getEntry()`), stable within a build.

## Call sites

A `.cpp` file includes the headers of the areas it shows and names each with a namespace alias at the top of its own
namespace, so that a call site reads like the literal it replaces:

```cpp
#include <PhaziteText/model-arrangement.h>
#include <PhaziteText/model-commands.h>

namespace phazite
{
namespace words = ::phazite::text::model::arrangement;          // the file's own area
namespace categories = ::phazite::text::model::commands::categories; // the commands' categories

    command.name = words::commands::edit::cut::name;
    const UndoStep step (song, words::selection::cut::notes (count));
```

The rule: **`words` is the file's own area**, the one named after its folder (`model-arrangement` in
`src/model/arrangement/`, `devices-delay` in `src/devices/delay/`); another area a file shows gets an alias named for
what it holds (`categories`, `lists`), or its full name where it is used once. No `using namespace`: two areas' groups
have the same names (`commands`, `steps`). A header doesn't alias (an alias there would leak into every includer): it
writes `::phazite::text::<area>::...` in full, or the alias inside a function.

Which literal is user text, and which stays a literal (IDs, saved names, keys, logs), is in `CONTRIBUTING.md`, "Adding
text"; `tools/check-architecture.sh`'s `user-text` rule counts what is left.

## A second language

Nothing of it is built. It would add: the table's files for the language beside `en/` (`fr/<area>.json`, the same keys),
read at run time; a setting that picks the language; a lookup from a `Text`'s area and number to the language's text,
which `Text`'s conversions and `fill()` would go through (the call sites stay as they are); and the language's plural
rule in `getPluralForm()`, with its forms (`_few`, `_many`...) in `PluralForm` and the generator.
