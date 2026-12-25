# src/gallery

`PhaziteGallery`: a program of its own that shows the design tokens (`resources/design/`), the base controls and the
window's pieces on pages, in each theme and at each scale, for a designer who changes them
([docs/designer-guide.md](../../docs/designer-guide.md)). It is built with Phazite (`cmake --build --preset
windows-debug --target PhaziteGallery`), never installed and not in the installer. It may use what `src/ui/` may,
and `src/ui/` (`src/services/`, `src/player/` and `src/model/` but their `internal/` headers, `src/devices/`), but not
`src/app/`, and no layer includes it ([docs/architecture.md](../../docs/architecture.md)); `tools/check-architecture.sh`
counts its files as it counts the UI's (`ui-internal-includes`, `ui-design-literals` and `ui-undo-steps`).

| File | What it holds |
|---|---|
| `GalleryMain.cpp` | Startup: Phazite's look with Inter from the repository's `resources/fonts/Inter`, the gallery in its window; and `--smoke-test`, which paints every page in every theme once off screen, reads the repository's theme files, checks that every button on a page declares its intent (`ui::setButtonIntent()`, which the looks draw its key by), naming each that doesn't by the walk the tests use (`ui::findButtonsWithoutIntent()`), and quits (ctest's `PhaziteGalleryStarts`). |
| `Gallery.*` | The window's content: the File menu (Open Tokens Folder..., Open the Repository's Tokens, Read the Theme Files Again), the theme and scale pickers, the list of pages and the page chosen, and the bar at the foot that says what is wrong in a theme file. |
| `ThemeWatcher.*` | Watches the seven theme files of a tokens folder (the repository's `resources/design`, compiled in as `PHAZITE_DESIGN_TOKENS_SOURCE` for this target alone, or the folder chosen), reads one as it is saved (`ui::readThemeFile()`, `ui/theme/ThemeFile.h`) and puts its colours in place of the built ones (`ui::replaceThemeColours()`); a file with a mistake keeps the colours it gave last. |
| `Pages.*` | The pages: Colours (every colour token with its value and description, the device families, the changes, the contrasts `tests/DesignTokenTests.cpp` checks), Type (each text size in each weight and the numbers' font), Sizes (every size in pixels, drawn to scale), Icons (every icon at the sizes the tokens give), Controls (the base controls in their states, live, those focused by the keyboard marked to show its outline without it, `ui::setShownFocused()`; a page wider than the window scrolls sideways: each kind of button with the intent and the words (from the strings table) of a window's button of its kind, a row for each intent on each face whose key it changes, a value strip (`ui::ValueStrip`, a dense table's cell) going one way, plain, and one going both ways, named and filled from its middle, each in the knob's states, the playlist's Add track row on the editor's surface, and a track's lamps, arm and mute and solo in each state, on a track's header and on a mixer strip) and Window pieces (those that need no project, and the browser's filters, the status bar's switch, the transport's display and the plates: the window's frame, panels' cards, a ground, a column and a modal card). |
| `StandIns.*` | Stand-ins for what the gallery can't make without a project, the engine or the app's commands, each drawn by the window's own code, with the window's words: a track's lamps and the Add track row by the window's painters (`ui::paintArmLamp()`, `ui::paintMuteSoloLight()`, `ui::paintAddTrackRow()`), a status bar's switch of the bar's own items (`ui::StatusItem`), the transport's display of the top bar's own readouts on the box it paints (`ui/shell/TransportDisplay.h`), and the plates through the material function (`ui/theme/Materials.h`) the window calls; and the grounds a control sits on, a track's header's tint, a mixer strip and the editor's surface. |

Colours show as a theme file is saved; sizes are compiled in, so a changed size shows after a build (the gallery says
so). The pages make what needs a song whole (the editors, the mixer, the browser's tree, a device's editor, a level
meter) or the app's commands (the title bar) no more than the tests do without a project: those are left out, but
where such a piece draws a material the pages show nowhere else, a stand-in (`StandIns.*`) draws it with the window's
own code.
