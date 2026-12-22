# The designer's guide

How to change Phazite's look: its colours, sizes, spacings, corners, text sizes and line weights. You edit text files,
see your change in a small program, the gallery, and send it as a pull request. You don't need to know C++, and you
don't need to read Phazite's code.

## What a design token is

A design token is one named decision of the look: "the space between two controls is 8 pixels", "text in the dark
theme is #bfbfbf". Every colour and size in Phazite's window comes from a token; none is written into the code (a
check stops the code from doing that). So changing a token changes every place that uses it, and nothing else.

Tokens are named by what they are for, not by what they look like: `palette.text`, not `lightGrey`; `Space.s`, not
`eight`. Most are in groups named for a part of the window (`Shell` for the window's frame, `SideBar`, `Popup` for
menus and tooltips, `TrackTint` for the playlist's tracks...). A name has two parts, the group and the token: `Space.s`
is the token `s` in the group `Space`. The code reads the same token as `Space::s`.

## The files

The tokens are in `resources/design/`, in eight files ([its README](../resources/design/README.md) has the details):

| File | What it holds |
|---|---|
| `base.tokens.json` | Everything no theme changes: sizes, spacings, corners, text sizes, line weights, times, and the few colours that are the same in every theme. |
| `dark.tokens.json`, `light.tokens.json` | The Classic look's dark and light colours. |
| `high-contrast.tokens.json` | The high contrast colours, which every look shares: high contrast always draws the Classic way. |
| `porcelain-dark.tokens.json`, `porcelain-light.tokens.json` | The Porcelain look's dark and light colours. |
| `slate-dark.tokens.json`, `slate-light.tokens.json` | The Slate look's dark and light colours: slate, amber (a darker ochre in light) and fern. |

A look (Classic, Porcelain, Slate) and a mode (dark, light, high contrast) are two settings, Porcelain and dark by
default; each pair but high contrast has a theme file of its own. The seven theme files hold the same names, in four
groups: `palette` (the colours of text, backgrounds, borders, buttons, selection and so on), `family` (the colours of
the kinds of device: dynamics, tone, drive...), `change` (the colours of what was added, changed and taken away, in
the Versions view) and `track` (the hue a look draws each of the eight track colours in: a song saves which of the
eight a track has, by its word, `orange` to `gray`, never the hue, so that each look gives them hues of its own;
Classic's are Okabe and Ito's colour-blind-safe palette, which a test keeps equal to the colours an export writes).

How a look draws its controls, beyond its colours (a panel's plate, a key, what is lit, a field, a lamp), is in the
code, one function per material (`src/ui/theme/Materials.h`), not in the tokens: a contributor who writes C++ changes
it there, in one place for the whole window. The numbers a material uses are tokens all the same: Porcelain's (its
corners, how far its table is mixed toward the text, its glazes' strengths, its tiles' whites, the shades at their foot
and under a press, its slot, its two shadows, its knob's and its fader thumb's values) are in `base.tokens.json`'s
`Porcelain` group, which `Materials.cpp`'s `porcelain` part reads; change one there and the gallery shows it. Porcelain
light's `change.added` is darker than the trial's, so that it reads 4.5:1 on that theme's surface. Slate's (its bed,
its stone key's face, edge, foot and press, its lit tint, bloom and glows, its slot at rest and under the pointer, its
display's warmth and dividers, its knob's and its fader thumb's values, its corners and `gridFade`, the ratio its grid
lines fade by from bar to beat to step) are in the `Slate` group, which the `slate` part reads. A Slate glow stays
inside its control and every on state reads 3:1 without it, which `tests/MaterialsTests.cpp` measures; a change to a
glow's reach or a lit face's tint is checked there.

They are JSON in the Design Tokens Community Group's format, version 2025.10
(https://www.designtokens.org/TR/2025.10/format/), which design tools such as Figma's token plug-ins and Style
Dictionary read and write. A token looks like this:

```json
"s": { "$value": { "value": 8, "unit": "px" }, "$description": "Between controls in a row" }
```

`$value` is the value, `$description` says what the token is for (read it before you change one), and `$type` (here
given by the group around it) says what kind of value it is: `color`, `dimension` (a size in pixels), `duration` (a
time) or `number`. `$extensions` holds Phazite's own notes, such as the C++ type a size has and the VS Code colour a
colour was taken from.

Use any text editor. VS Code is a good one: it shows a mistake in the JSON as you type.

## Changing a token: three examples

### A colour in one theme

Say the muted text of the light theme should be a little darker. In `light.tokens.json`, find `textMuted` in the
`palette` group:

```json
"textMuted": { "$value": { "colorSpace": "srgb", "components": [0.3765, 0.3765, 0.3765], "hex": "#606060" }, ... }
```

A colour has three components, red, green and blue, each from 0 to 1 (a byte from 0 to 255 divided by 255), and
optionally an `alpha` from 0 (clear) to 1 (opaque). `hex` is the same colour written the usual way: change it with the
components, or delete it. For #555555:

```json
"textMuted": { "$value": { "colorSpace": "srgb", "components": [0.3333, 0.3333, 0.3333], "hex": "#555555" }, ... }
```

Save the file. The gallery, if it is open, shows the new colour at once.

### A size

Say the rows of lists should be 24 pixels tall instead of 22. In `base.tokens.json`, find the `ListRow` group and its
`height`:

```json
"height": { "$type": "dimension", "$value": { "value": 22, "unit": "px" }, "$extensions": { "phazite": { "cpp": "int" } }, ... }
```

Change 22 to 24 and save. A size is compiled into Phazite, so it shows after a build (below). Its `cpp` says the code
holds it as a whole number (`int`): 24 is fine, 24.5 is refused. Other tokens that name it, such as
`SettingsTint.tocRowHeight`, whose value is `"{ListRow.height}"` (an alias), follow it.

### A new token

Say the Versions view needs a colour for a change that was moved. Add it to the `change` group of every theme file
(the build refuses a colour one theme has and another lacks):

```json
"moved": { "$value": { "colorSpace": "srgb", "components": [0.5, 0.6, 0.9] }, "$description": "What moved" }
```

A new token is new to the code too, so it needs a contributor who writes C++: the build makes it into the code
(`PhaziteDesignTokens.h`, in the build folder, which `src/ui/theme/DesignTokens.h` includes), and the code must say
where it is used. A new token in `base.tokens.json`, such as `"gap": { "$type": "dimension", ... }` in the `Shell`
group, becomes `ui::Shell::gap`, which the code can then read by that name. A new colour in a theme's `palette` is a
new field of `ui::Palette`, which must be added to `Palette` in `src/ui/theme/DesignTokens.h` by hand (the build stops
until it is). Open an issue or a pull request with the token, and say where it should be used.

## Building Phazite and starting the gallery

The gallery, `PhaziteGallery`, shows every token: the colours with their contrasts, the text sizes, the sizes drawn to
scale, the icons, the controls in each of their states, and pieces of the window with every material a look draws, in
each theme and at each scale.

The first time, set up the tools as [building.md](building.md) describes: on Windows, run `tools\setup-windows.cmd`
(it installs Visual Studio's build tools, CMake and the rest; it takes a while). Then, in a terminal in the repository's
folder (in VS Code: Terminal > New Terminal), two commands build and start the gallery:

```
cmake --preset windows-debug
cmake --build --preset windows-debug --target PhaziteGallery
```

The first takes a minute or two, the second several minutes the first time. Then start
`build\windows-debug\PhaziteGallery_artefacts\Debug\PhaziteGallery.exe` (double-click it in the Explorer, or type the
path in the terminal).

The gallery shows each material as the window draws it, by look: choose one of the look's themes in its theme list
(Porcelain dark or light, say) and open two pages. Controls has every kind of button with the intent the window's
buttons of that kind declare (what a click does: act, toggle, pick, open or add), which a look draws its key by, each
in every state it has, with the window's words; the playlist's Add track row on the editor's surface; and a track's
lamps, its arm and its mute and solo in each state, on a track's header and on a mixer strip. Window pieces has the
browser's filter chips, the status bar's lit switch, the transport's display and the plates (the window's frame,
panels' cards, a ground, a column and a modal card). Those the window makes with a project are drawn by the window's
own code, so they show what it shows.

To see a changed size, close the gallery, run the second command again and start it again. Every part of the window
reads the sizes, so that build compiles all of it again: about a minute on an 8-core PC (44 seconds for the gallery
on the one this was measured on, 2026-12-07; a minute and a half for Phazite itself).

## What shows at once and what needs a build

- **Colours show at once.** The gallery watches the seven theme files in the repository's `resources/design/` and,
  as one is saved, reads it and shows its colours. To try colours from another folder (a copy, say), choose File >
  Open Tokens Folder; File > Open the Repository's Tokens goes back.
- **Everything in `base.tokens.json` needs a build**: sizes, spacings, corners, text sizes, line weights, times, and
  the colours no theme changes. The gallery says so where it shows them.
- **Phazite itself** takes every token, colours included, from the build: build it (`cmake --build --preset
  windows-debug`) and start `build\windows-debug\Phazite_artefacts\Debug\Phazite.exe` to see a change in the real
  window.

## When something is wrong

A mistake in a theme file shows in a red bar at the foot of the gallery, with the file, the line and what is wrong; the
gallery keeps the colours the file had last until the mistake is put right:

```
light.tokens.json, line 18: palette.textMuted: its hex, #555556, isn't the colour its components give, #555555: change both, or leave hex out.
```

The build reads every file and stops at the first mistake, naming the file, the token and what is wrong. After the
command that failed, it prints (with your clone's folder at the start of the path, and the script's lines it went
through after it):

```
CMake Error at C:/.../Phazite/cmake/DesignTokens.cmake:39 (message):
  Phazite's design tokens: base.tokens.json: knobSize: its C++ type is int,
  which holds whole numbers, not 56.5.
```

The build is the judge. The gallery reads the theme files with a more forgiving reader than the build's; it refuses what
the build would (single quotes, a comma after the last member, comments) and a file over 1 MiB, but before you send a
change, build it.

It refuses:

- a file that isn't JSON (a missing comma or quote: the message gives the place);
- a token with no `$type`, or a type other than `color`, `dimension`, `duration` or `number`;
- a colour that isn't one: not `srgb`, not three components, a component or an alpha outside 0 to 1, a `hex` that
  isn't the same colour;
- a size whose unit isn't `px`, a value its C++ type can't hold (64.5 for an `int`);
- a time not in the unit its C++ name holds: each time says it beside its C++ type (`"unit": "ms"` or `"s"`, in
  `$extensions`, `phazite`), as the code reads the number as it is; write `300` `ms` for a token that holds
  milliseconds, never `0.3` `s`;
- a name that can't be a name in C++: it starts with a letter, and holds letters, digits and `_`; it isn't one of C++'s
  words (`default`, `new`, `and`...); and it doesn't start with `_` and a capital or hold `__`, which C++ keeps for
  itself;
- an alias that names no token, names a token of another type, or goes round back to itself;
- a colour one theme has and another lacks.

## The rules a change must keep

- **Contrast.** Text must stay readable and controls visible, in every theme: text at least 4.5:1 against what it is
  drawn on, and the parts of controls (the accent, a knob's ring, a tick box's edge...) at least 3:1, as WCAG 2.2 asks.
  The gallery's Colours page shows each pair the tests check, with its ratio, and marks one that falls short in red;
  the tests (`tests/DesignTokenTests.cpp`) fail on it.
- **The high contrast theme** is for people who need the strongest contrast: keep it black and white with bright,
  pure accents, and keep every pair well above the minimum.
- **The device families' colours** tell the kinds of device apart at a glance (dynamics warm, tone cyan, drive red, space
  blue, motion green, stereo teal, voice pink): keep each one's meaning, keep them far enough apart from each other and from the
  modulation colour (the tests check that too), and keep each readable on the panels. An instrument has no family
  colour: it takes the accent.
- **The dark and light themes follow VS Code's** 2026 Dark and Light themes: each colour names the VS Code colour it
  was taken from (`$extensions`, `vscode`), and [vscode-look.md](vscode-look.md) explains how they were matched. A
  change that leaves VS Code's look should say why.
- **Four text sizes.** `TextSize` holds small (12), body (14), title (17) and heading (24); every other text size is an
  alias of one of them (`"{TextSize.small}"`), and a test refuses a size that is none of the four. To make text larger,
  change a step there, not a size in a group: a size says what kind of text it is, and a fifth one blurs that. The
  serif's title (`Serif.titleSize`) is the one exception, a set ratio of the heading, which the test checks too.
- **What a click changes says how its control looks.** Every tab is drawn by one painter (`TabTint`: a bare name, the
  one in front with a line), every choice by another (`ChoiceTint`: one frame, a chip for the option in effect), and a
  knob's marks in lanes (`KnobLane`), so a change to one of those groups reaches every tab, choice or knob. A tab never
  takes a switch's colours (`switchedOn`): the look is what tells a page from a value.
- **Four text sizes.** Text is small, body, title or heading (`TextSize` in `base.tokens.json`), and nothing between: a text
  sized by its box takes the largest of them that fits and is cut with an ellipsis rather than shrunk
  (`LookAndFeel::getTextSizeFor()`), and a graph leaves out a label that doesn't fit rather than shrink it. The Tuner's
  note, a display, is at least its own size (`TunerTint.noteSize`) and grows with its dial in whole steps of the heading's.
- **One edge for every mark.** A tick box and a radio share their edge (`checkboxBorder`, `ButtonTint.markEdge`) and
  fill (`checkbox`); a lamp's mark while off (a muted track's ring, the record sign) is drawn in the ink of what it sits
  on at `TrackTint.markInk`, so that it reads at least 3:1 on a header's surface, selected or not, which a test checks.
- **A track's colour is one mark.** A header, a strip and a panel show a track's colour as a capsule (`TrackStrip`,
  `drawTrackMark()`), never as a block of colour behind them, its fill the track's colour and, where it needs one to read
  3:1 on what it sits on (every mark in the light mode), an edge in its own hue.
- **Selected is lighter.** A selected header and a selected strip stand on their surface lifted toward the text colour or
  white, with everything on them (`LiftTint`, `getLiftedPalette()`), never on a wash of the track's colour.
- **Name by purpose**, and give every new token a `$description` that says where it is used.

## Sending your change

1. Check it: in the gallery, look at every page in each of the seven themes, and at 100 % and 200 % (a change to a
   look's numbers shows on the Controls and Window pieces pages, which have every material it draws). Build Phazite
   and look at the window too. The tests check the contrasts and record every value (`ctest --preset windows-debug`
   runs them; a contributor can run them for you).
2. Make a pull request on GitHub, as [CONTRIBUTING.md](../CONTRIBUTING.md) describes ("Sending a change"): fork the
   repository, commit your changed files on a branch, and open the pull request against `main`. Say what you changed
   and why, and add a picture of the gallery or the window before and after (in the pull request, not in the
   repository: the repository keeps no pictures).
3. One test will fail on purpose: `tests/golden/design/tokens.txt` records every token's value, so that every change
   to a value is seen in review. A contributor updates it with your change (`PHAZITE_UPDATE_GOLDEN=1`, as
   [CONTRIBUTING.md](../CONTRIBUTING.md) says under "Tests"), or you can, if you run the tests yourself.
