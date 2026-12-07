# src/gallery

`PhaziteGallery`: a program of its own that shows the design tokens (`resources/design/`), the base controls and the
window's pieces on pages, in each theme and at each scale, for a designer who changes them
([docs/designer-guide.md](../../docs/designer-guide.md)). It is built with Phazite (`cmake --build --preset
windows-debug --target PhaziteGallery`), never installed and not in the installer. It may use what `src/ui/` may,
and `src/ui/` (`src/services/`, `src/model/` but its `internal/` headers, `src/devices/`), but not `src/app/`, and no
layer includes it ([docs/architecture.md](../../docs/architecture.md)); `tools/check-architecture.sh` counts its files
as it counts the UI's (`ui-internal-includes`, `ui-design-literals` and `ui-undo-steps`).

| File | What it holds |
|---|---|
| `GalleryMain.cpp` | Startup: Phazite's look with Inter from the repository's `resources/fonts/Inter`, the gallery in its window; and `--smoke-test`, which paints every page in every theme once off screen, reads the repository's theme files and quits (ctest's `PhaziteGalleryStarts`). |
| `Gallery.*` | The window's content: the File menu (Open Tokens Folder..., Open the Repository's Tokens, Read the Theme Files Again), the theme and scale pickers, the list of pages and the page chosen, and the bar at the foot that says what is wrong in a theme file. |
| `ThemeWatcher.*` | Watches the three theme files of a tokens folder (the repository's `resources/design`, compiled in as `PHAZITE_DESIGN_TOKENS_SOURCE` for this target alone, or the folder chosen), reads one as it is saved (`ui::readThemeFile()`, `ui/theme/ThemeFile.h`) and puts its colours in place of the built ones (`ui::replaceThemeColours()`); a file with a mistake keeps the colours it gave last. |
| `Pages.*` | The pages: Colours (every colour token with its value and description, the device families, the changes, the contrasts `tests/DesignTokenTests.cpp` checks), Type (each text size in each weight and the numbers' font), Sizes (every size in pixels, drawn to scale), Icons (every icon at the sizes the tokens give), Controls (the base controls in their states, live, those focused by the keyboard marked to show its outline without it, `ui::setShownFocused()`; a page wider than the window scrolls sideways) and Window pieces (those that need no project). |

Colours show as a theme file is saved; sizes are compiled in, so a changed size shows after a build (the gallery says
so). The pages make what needs a song (a track's header, the mixer's strips, the editors, the browser, a device's
editor, a level meter) or the app's commands (the title bar, the transport) no more than the tests do without a
project: those are left out.
