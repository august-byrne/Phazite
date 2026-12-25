# Third-party code

Phazite is licensed under the GNU Affero General Public License, version 3 or (at your option) any later version (AGPL-3.0-or-later): see [LICENSE](../LICENSE). Each of its source files says so in its first line: `// SPDX-License-Identifier: AGPL-3.0-or-later`. It is built with this code from others:

| Component | License | Role |
|---|---|---|
| [JUCE](https://github.com/juce-framework/JUCE) 9.0.5 (`external/JUCE`, at `d60b7a78`) | AGPL-3.0, or commercial | App, audio-device, audio-file, DSP and plug-in-hosting framework, compiled into the app and its helper program (`PhaziteHost`) |
| VST 3 SDK 3.8.0 (bundled with JUCE) | MIT | VST3 plug-in hosting, compiled in |
| [Rubber Band Library](https://breakfastquay.com/rubberband/) 4.0 | GPL-2.0-or-later, or commercial | Stretches and pitches audio clips and the browser's previews (its R3 engine), compiled in; the license ships next to the app (`licenses/RubberBand.txt`) |
| [r8brain-free-src](https://github.com/avaneev/r8brain-free-src) 7.6 (`external/r8brain-free-src`, at `cb2abb99`), with its bundled Ooura FFT | MIT (the Ooura FFT: free for any use, with credit) | Resamples audio files at another rate than the engine's as they play (`src/engine/audio/Resampler.cpp`), header-only, compiled in; the licenses ship next to the app (`licenses/r8brain-free-src.txt`, `licenses/Ooura-FFT.txt`). Sample rate converter designed by Aleksey Vaneev of Voxengo |
| [immer](https://github.com/arximboldi/immer) 0.9.1 (`external/immer`, at `160f0d70`) | BSL-1.0 (the Boost Software License) | Immutable data structures: the song's areas held as values (`src/model/base/internal/ValueArea.h`; roadmap step S5.20), header-only, compiled in, and included in `src/model/` alone (`tools/check-architecture.sh`: `immer-outside-model`); the license ships next to the app (`licenses/immer.txt`). Its own build, tests and extras aren't used |
| ASIO® SDK 2.3.4 headers (bundled with JUCE) | GPL-3.0-only (Steinberg's GPLv3 option) | ASIO driver support on Windows, compiled in; its license, with the GPL's text (`resources/licenses/GPL-3.0.txt`), ships next to the app (`licenses/ASIO-SDK.txt`) |
| [WindowsToolchain](https://github.com/MarkSchofield/WindowsToolchain) | MIT | Finds MSVC at build time on Windows; nothing compiled in |
| [Inno Setup](https://jrsoftware.org/isinfo.php) 6.6 or newer | Inno Setup License (zlib-style; its authors ask commercial users to buy a license, which Phazite, not being one, needn't) | Builds the Windows installer from `packaging/windows/Phazite.iss` (CMake's `installer` target); its setup and uninstall programs go into the installer, with their own copyright notice in their About boxes. Not compiled into Phazite |
| [doctest](https://github.com/doctest/doctest) 2.4.11 (`external/doctest`) | MIT | Unit-test framework; compiled into the tests only, not the app |
| [Inter](https://github.com/rsms/inter) 4.1 (in `resources/fonts/Inter`) | SIL Open Font License 1.1 | The UI font; shipped as separate files with its license text and copyright notice (`OFL.txt`, also `licenses/Inter.txt`), not compiled in |
| [Newsreader](https://github.com/productiontype/Newsreader) 1.003 (in `resources/fonts/Newsreader`; its 16 pt optical size in Medium, `fonts/static/ttf/Newsreader16pt-Medium.ttf` in its repository at commit `cfcb4f7a`, unmodified) | SIL Open Font License 1.1 (no Reserved Font Name; "Newsreader" is a registered trademark of Production Systems SAS, its `trademarks.md` says) | The serif, for where Phazite speaks to you rather than shows a control: an empty song's title (`ui::LookAndFeel::getVoiceTitleFont()`); shipped as separate files with its license text and copyright notice (`OFL.txt`, also `licenses/Newsreader.txt`), not compiled in |
| [Lucide](https://lucide.dev) 1.55.0 icons (in `resources/icons/lucide`) | ISC; the parts that come from Feather: MIT | The icons, compiled in; the license ships next to the app (`licenses/Lucide.txt`) |
| [libebur128](https://github.com/jiixyj/libebur128) | MIT | The loudness meter (`src/engine/nodes/LoudnessMeter.cpp`, compiled in) follows its K-weighting filters' analogue parameters and its gating histogram of 0.1 LU bins; its notice ships next to the app (`licenses/libebur128.txt`, from `resources/licenses/`) |
| [Visual Studio Code](https://github.com/microsoft/vscode) (Code - OSS): its 2026 Dark and 2026 Light themes and its Modern UI | MIT | The dark and light themes' colours and the window's sizes, corners and spacings (the text sizes are Phazite's own since 2026-12-12; `src/ui/theme/DesignTokens.h`; where each comes from: [vscode-look.md](vscode-look.md)), taken as values, no code; its notice ships next to the app (`licenses/VSCode.txt`, from `resources/licenses/`; the app names it "Code - OSS", keeping VS Code's name out of it) |
| [Phazite Sounds](https://github.com/august-byrne/phazite-sounds): drums, 808s, loops, effects and foley, from VCSL, Virtuosity Drums, Big Rusty Drums, body_percussion, FreePats, Sonic Pi, EatMe and Kenney, and Phazite's own synthesis | CC0 1.0 (public domain) | The browser's free sounds, usable in any song without credit. Not part of Phazite: a separate download from their own repository, which Phazite fetches only when asked. Their `sources.json` says where each came from |
| Phazite's own instruments (`resources/instruments`), measured from the [University of Iowa's Musical Instrument Samples](https://theremin.music.uiowa.edu/MIS.html) and from [FreePats](https://freepats.zenvoid.org/)' Concert Harp (made with the Versilian Community Sample Library) and Kalimba | The university's recordings may be used in any project, without restrictions; FreePats' are CC0 1.0 | No recording ships: each file is numbers measured from them ([the sampler's page](design/devices/sampler.md#instruments-made-of-measurements)), which `tools/instruments` makes and says the source of |
| Phazite's own drums and percussion (`resources/drums`), measured from [Virtuosity Drums](https://github.com/sfzinstruments/virtuosity_drums) by Versilian Studios | CC0 1.0 | No recording ships, as for the instruments ([the drum sampler's page](design/devices/drum-sampler.md#drums-made-of-measurements)) |
| [Exodus](https://lmms.io/lsp/?action=show&file=12900) by XCALIBUR ([its recording](https://soundcloud.com/xc4libur/exodus)): its notes, in `resources/songs/Exodus.mid` | CC BY 4.0 (the LMMS Sharing Platform names no version; 4.0 was the current one when it was shared, in 2018) | The Exodus example song's notes, written from its LMMS project by `tools/lmms-to-midi.ps1` and played on Phazite's own instruments, compiled in; credited in the song's description, its project's notes and the About box (`licenses/Exodus.txt`, with the license's text from `resources/licenses/CC-BY-4.0.txt`) |

Phazite's files include immer's headers through one header of the model's, `src/model/base/internal/Immer.h`, never `<immer/...>` themselves. Its folder is marked as a system's (`SYSTEM` in `CMakeLists.txt`), which quiets the warnings a compiler raises as it reads immer's headers, but not MSVC's C4702 ("unreachable code"), which its optimizer raises in immer's `detail/rbts/operations.hpp` as it generates a release build's code for a transient vector's concatenation; CI's release build, with warnings as errors, stops on it. `Immer.h` turns that one warning off around immer's headers, for MSVC alone, so that every warning a build prints stays Phazite's own. The build turns immer's list of free nodes off (`IMMER_NO_FREE_LIST=1`, a definition of `phazite_model`'s that every target that links it gets), so that a value's nodes come from the heap: threads share that list without a lock, and it can hand one node to two of them (immer's issue 182), and Phazite builds values on more than one thread. And the song's values hold their lists as a `ValueList` (`src/model/base/internal/ValueList.h`), immer's `flex_vector` with a comparison of Phazite's own: immer's says that some unlike lists are alike (two short lists that differ only at their front, the first of them come to by edits and the second made whole: `equals()` in immer's `detail/rbts/rrbtree.hpp`), so that a change could be missed. Nothing else in `src/` names immer's lists (`tools/check-architecture.sh`: `immer-lists`). After a new immer, `tests/ValueListTests.cpp` says whether its own comparison is right at last.

JUCE is also available under a commercial license; Phazite uses its open-source license, the AGPL-3.0. JUCE bundles further open-source code, listed with its versions, licenses and locations in its software bill of materials, `external/JUCE/JUCE.spdx.json`. Of it, Phazite compiles in: zlib (Zlib), HarfBuzz (MIT), SheenBidi (Apache-2.0), LunaSVG and PlutoVG (MIT; JUCE's SVG reader since JUCE 9), libpng (libpng-2.0), the Independent JPEG Group's libjpeg (IJG: this software is based in part on the work of the Independent JPEG Group), libwebp, FLAC, libogg, libvorbis, Opus, opusfile and libopusenc (BSD-3-Clause), and the PreSonus Plug-In Extensions to VST 3 (public domain); not JUCE's other modules' code (LV2, Box2D, QuickJS, the plug-in wrappers' SDKs), whose modules Phazite doesn't build.

AI Control's HTTP server and its Model Context Protocol (`src/services/HttpServer.h`, `McpServer.h`) are Phazite's own, on JUCE's sockets (`juce::StreamingSocket`), with no library of HTTP or JSON: what it reads is read by Phazite's own readers, which bound everything they read ([design/privacy-licences.md](design/privacy-licences.md)). The AI Assistant's requests (`src/services/ChatExchange.h`) go through the system's own HTTP and HTTPS on Windows, and on Linux through Phazite's own HTTP on the same sockets.

## What ships with Phazite

[resources/licenses/notices.json](../resources/licenses/notices.json) is the one list of everything from others compiled into the app and its helper, with each one's version, license, copyright, what Phazite uses it for, and the files its notice is made of. As CMake configures, [cmake/PhaziteNotices.cmake](../cmake/PhaziteNotices.cmake) puts each one's notice into `licenses/` next to the app, with Phazite's own license (`licenses/Phazite.txt`), and writes `NOTICES.txt` beside it, with Phazite's notice, every entry and the trademarks. **Help > About Phazite** lists them all, Phazite's first, with the text of the one chosen; the installer shows `NOTICES.txt` on its first page and installs both. `tests/AboutPanelTests.cpp` checks that every entry has its text there, and that nothing else is.

A new dependency that ships goes into that list, with its notice; one compiled into one platform's builds only says so (`"platforms": [ "windows" ]`, as the ASIO SDK does).

An example song that someone else made ships as its notes alone (`resources/songs/`), under CC0 or CC BY: people take an example song apart and save it as their own, and those licenses ask nothing more of what they make from it than credit, which the song's project notes carry with it. Its notice goes into the list too.

## Offered, not shipped

**Get More Plug-ins and Sound Packs...** lists free plug-ins that other people make, under licences Phazite's may sit
beside, and sound packs they released in the public domain, and installs those the user picks from their makers' releases
on GitHub ([design/catalogue.md](design/catalogue.md)). They are not
part of Phazite: none of their code is in it, nothing of theirs goes into the installer or into
`resources/licenses/notices.json`, and Phazite downloads one only when the user asks, checked byte for byte against the
list. Each stays under its own licence, which its row names and links to, and whose text, where its archive holds one, is
installed beside it. The list itself, `resources/catalogue/catalogue.json`, is Phazite's own data: names, addresses,
sizes and hashes.

The sound packs it lists, each under CC0 1.0 by the licence's text in its zip and by its maker's repository, so that
what a user makes with them owes nothing to anyone (the row says "CC0 1.0", and the licence's text is installed with
the pack):

| Pack | Maker | Its repository |
|---|---|---|
| Upright Piano KW | FreePats | https://github.com/freepats/upright-piano-KW |
| Spanish Classical Guitar | FreePats | https://github.com/freepats/spanish-classical-guitar |
| Emilyguitar | Karoryfer Samples | https://github.com/sfzinstruments/karoryfer.emilyguitar |
| Growlybass | Karoryfer Samples | https://github.com/sfzinstruments/karoryfer.growlybass |
| D. Smolken Double Bass | D. Smolken | https://github.com/sfzinstruments/dsmolken.double-bass |
| String Cyborgs | Karoryfer Samples | https://github.com/sfzinstruments/karoryfer.string-cyborgs |
| Ganjo | itsclipping | https://github.com/sfzinstruments/ganjo |

Phazite's own packs, Phazite Sounds and Phazite Grand Piano, are CC0 1.0 too, and released from their own repository.

VST is a registered trademark of Steinberg Media Technologies GmbH. ASIO is a registered trademark of Steinberg Media Technologies GmbH. Phazite shows neither's logo ([design section 22](design.md#22-privacy-licences-and-trademarks)). Visual Studio Code is a trademark of Microsoft Corporation; Phazite isn't affiliated with or endorsed by Microsoft, and its themes don't carry VS Code's name.
