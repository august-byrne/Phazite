# resources/design: the design tokens

Every colour, size, spacing, corner, text size, line weight and time of Phazite's window, as data a designer edits.
`docs/designer-guide.md` explains how to change them, see the change in the gallery (`PhaziteGallery`) and send it.

| File | What it holds |
|---|---|
| `base.tokens.json` | What no theme changes: sizes, spacings, corners, text sizes, line weights, times, alphas, and the colours that are the same in every theme. |
| `dark.tokens.json` | The dark theme's colours: VS Code's 2026 Dark (`docs/vscode-look.md`). |
| `light.tokens.json` | The light theme's colours: VS Code's 2026 Light. |
| `high-contrast.tokens.json` | The high contrast theme's colours, Phazite's own. |
| `porcelain-dark.tokens.json`, `porcelain-light.tokens.json` | The Porcelain look's dark and light themes' colours (`ui::Look`): black porcelain and white, cool neutral, a cobalt glaze, the track colours as glazes; how its surfaces are made of them (the table, the glaze, the tiles, the shadows, its corners) is the `Porcelain` group of `base.tokens.json`. |
| `slate-dark.tokens.json`, `slate-light.tokens.json` | The Slate look's dark and light themes' colours: cool blue-grey slate, amber for what is on, chosen and the display's digits (ochre in the light), fern for what plays and the empty slots, the device families and the track colours in living materials' hues; how its surfaces are made of them (the stone keys, the lit faces, the blooms and glows, the beds, the grid's fade) is the `Slate` group of `base.tokens.json`. |

Classic, the look of the first three, Porcelain and Slate are the window's looks (the Look setting); dark, light and high
contrast its modes, high contrast Classic's alone. The seven theme files hold the same names: four groups, `palette` (the
colours every component takes, `ui::Palette`), `family` (the device families' colours), `change` (the colours of what was
added, changed and taken away, in the Versions view) and `track` (the hue each look draws a track colour in: eight colours
named by the palette's keys' words, `orange` to `gray`, `phazite::TrackColourKey`; a song saves the key, and each look
draws it in its own hue, which `ui::getTrackHue()` reads; Classic's hues equal the keys' exchange colours, Okabe and
Ito's, which a test keeps so).

## The format

The files follow the Design Tokens Community Group's format, **2025.10** (the Final Community Group Report of 28
October 2025): the Format Module, https://www.designtokens.org/TR/2025.10/format/, and its Color Module,
https://www.designtokens.org/TR/2025.10/color/. In short:

- A token is an object with its `$value`, its `$type` (here `color`, `dimension`, `number` or `duration`, or the type
  of the group around it) and its `$description`. A group is an object of tokens; its `$type` is its tokens'.
- A colour is written in the Color Module's object form, in sRGB: `{ "colorSpace": "srgb", "components": [r, g, b],
  "alpha": a, "hex": "#rrggbb" }`, each component and the alpha from 0 to 1, the alpha left out where the colour is
  opaque. The hex is the same colour, for reading; leave it out, or change it with the components.
- A size is a `dimension`: `{ "value": 8, "unit": "px" }`. A time is a `duration`: `{ "value": 300, "unit": "ms" }`,
  or `"s"`, in the unit its C++ name holds (below). A number (an alpha, a share, a count) is a plain number.
- An alias names another token of the same file and type in braces: `"{Space.s}"`. It takes that token's value.

Phazite's own facts about a token go under `$extensions`, in its `phazite` key:

- `cpp`: the C++ type a size, a time or a number has in the code: `int`, `float` or `double`. An `int` takes whole
  numbers only.
- `unit` (a time's): the unit its C++ name holds, `ms` or `s` (`ScrollTint::fadeInMs` holds milliseconds,
  `PeakBarTint::clipSeconds` seconds). The code reads the number as it is, so the time is written in that unit: the
  build refuses `0.3 s` for a token that holds `ms`, naming the unit it holds, and an alias of a time that holds
  another.
- `array`: a group whose tokens are named `0`, `1`, `2`... is an array in C++ (`partColours`, `FaderScaleTint.marks`).
- `vscode` (in the dark and light files): the names of VS Code's theme colours a colour is taken from, and
  `vscodeNote` where Phazite's differs from VS Code's (`docs/vscode-look.md` explains how they are matched).

## How they become C++

`cmake/DesignTokens.cmake` reads the eight files as Phazite builds (`cmake -P`, with CMake's own JSON reader: nothing to
install) and writes `PhaziteDesignTokens.h` into the build folder, which `src/ui/theme/DesignTokens.h` includes: a group
at the top is a C++ namespace, a token an `inline constexpr` value (`Space.s` is `ui::Space::s`), the themes' colours
the tables that `ui::getPalette()`, `ui::getFamilyColour()` and `ui::getChangeColour()` read. It runs only when a token
file or the script changed, in under two seconds, and writes the header again only where its text changed. It stops the
build, naming the file, the token and what is wrong, for a file that isn't JSON, a token without a type, a colour that
isn't one, a value its C++ type can't hold, a time in another unit than its name holds, a name C++ can't use (one of its
words, such as `default`, or one it keeps for itself: `_` and a capital first, or `__` in it), an alias that names
nothing, names another type or goes round, and a colour one theme has and another lacks. A file may begin with a UTF-8
byte order mark, as some editors save one. `tests/golden/design/tokens.txt` records every value the build makes of them.

The build is the judge of a file. The gallery reads the theme files with JUCE's JSON reader, which takes more than JSON
allows; it refuses what the build would (single quotes, a comma after a last member, comments) and a file over 1 MiB,
but a file the gallery shows can still fail the build: build to be sure.

A token's name that is also a name `DesignTokens.h` declares by hand, in the same namespace (a computed token, say), makes
the compiler stop with a redefinition of that name: the name is taken in the code, so give the token another.

The tokens worked out from others by arithmetic (`iconLineWeight`, `Shell::transportBarHeight`...) are code, in
`DesignTokens.h`; the gallery's Sizes page shows them too.
