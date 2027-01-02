# resources

The data files Phazite is built with. Most are compiled into the program as `PhaziteData` (`juce_add_binary_data` in
`CMakeLists.txt`); the fonts, the presets, the instruments and the catalogue are copied next to the app after each build.

| Path | What it holds | How it ships |
|---|---|---|
| `keymaps/` | The keymaps: Phazite's own, FL Studio's and Ableton Live's default shortcuts, as JUCE key descriptions. | Compiled in |
| `outlines/*.outline.json` | Song outlines, one a genre: how fast its songs are, what their beat, bass, chords and sounds are, which chord progressions are common in it (their genres, and the IDs of the most typical ones), and a song's sections with their usual lengths, an energy level and a tip each. Every file named so here is one, listed in `CMakeLists.txt`. | Compiled in |
| `progressions/progressions.json` | The chord progressions, each with its genres in the order of how typical it is of them. | Compiled in |
| `songs/*.mid` | The example songs' notes, a track for each part; those of a song that someone else made and shared with its notice beside it (`songs/<name>.txt`). | Compiled in |
| `models/*.txt` | The licences and notices of the models Phazite downloads when asked (`src/services/ModelStore.cpp`), shown before the download and put beside the model. The models themselves are never here. | Compiled in |
| `icons/lucide/` | Lucide's icons, with their licence (`LICENSE`). | Compiled in |
| `logo/phazite.svg` | Phazite's logo, its own drawing, from which CMake also makes the app's icon as it configures. | Compiled in |
| `licenses/notices.json` | The one list of the notices of the code and fonts from others that Phazite is built with; compiled in for the About box too. | Compiled in |
| `licenses/*.txt` | The notices' texts that no submodule holds. `cmake/PhaziteNotices.cmake` puts each entry's text into `licenses/` next to the app, with Phazite's own, and writes `NOTICES.txt`. | Next to the app |
| `design/*.tokens.json` | The design tokens: every colour, size, spacing, corner, text size, line weight and time of the window, in the Design Tokens Community Group's format, one file for what no theme changes and one for each theme's colours ([design/README.md](design/README.md), [docs/designer-guide.md](../docs/designer-guide.md)). `cmake/DesignTokens.cmake` makes them into C++ as Phazite builds; the gallery (`PhaziteGallery`) reads the theme files as they are saved. | Compiled in |
| `strings/en/*.json` | The strings table: the text a user reads, in English, one file an area, in i18next's JSON format ([strings/README.md](strings/README.md)). `cmake/Strings.cmake` makes each area into a C++ header as Phazite builds (`src/text/README.md`). | Compiled in |
| `fonts/Inter/` | The UI font, Inter, with its OFL text. | Copied next to the app into `fonts/` |
| `fonts/Newsreader/` | The serif, Newsreader (its 16 pt optical size in Medium), for where Phazite speaks to you rather than shows a control (an empty song's title), with its OFL text. | Copied next to the app into `fonts/` |
| `presets/<device>/` | The presets that come with Phazite, one folder per device ([docs/presets.md](../docs/presets.md)), which the browser and the devices' Presets menus list. | Copied next to the app into `presets/` |
| `instruments/*.phaziteinstrument` | Phazite's own instruments, which the sampler plays: measurements of real ones, no recordings ([docs/design/devices/sampler.md](../docs/design/devices/sampler.md), "Instruments made of measurements"). `tools/instruments` makes them. | Copied next to the app into `instruments/` |
| `drums/*.json` | Real drums and percussion, which the drum sampler's kits are made of: measurements, no recordings ([docs/design/devices/drum-sampler.md](../docs/design/devices/drum-sampler.md), "Drums made of measurements"). `tools/instruments` makes them. | Compiled in (`phazite_drum_data`), read by `src/devices/drums/MeasuredHits.h` |
| `catalogue/catalogue.json` | The catalogue of free plug-ins and sound packs Get More Plug-ins and Sound Packs offers ([docs/design/catalogue.md](../docs/design/catalogue.md)): each entry's maker, licence, pages and archives, every archive pinned by its address on GitHub, its size and its SHA-256. Data only: the plug-ins are other people's and the packs Phazite's own or other people's, each downloaded only when the user asks. | Copied next to the app into `catalogue/` |
