# Contributing to Phazite

Thank you for helping. Bug reports, testing and ideas are as welcome as code: for those, [open an issue](https://github.com/august-byrne/Phazite/issues). This guide is for working on the code.

- [Before you start](#before-you-start)
- [Setting up](#setting-up)
- [How the code is organized](#how-the-code-is-organized)
- [Tests](#tests)
- [Sending a change](#sending-a-change)
- [The git hooks](#the-git-hooks)
- [Dependencies and submodules](#dependencies-and-submodules)
- [Working with Claude Code](#working-with-claude-code)

## Before you start

- **Read the plans.** [docs/design.md](docs/design.md) says what Phazite should be and why, with the owner's decisions and the open questions; [docs/roadmap.md](docs/roadmap.md) is the step-by-step plan, each step with a "Done when" check; [docs/known-bugs.md](docs/known-bugs.md) lists the bugs found and not fixed yet, each with how to fix it.
- **Talk first about bigger changes.** For a new feature or a change to how something works, open an issue before writing code: the design may already have an answer, or a reason against it.
- **Pre-alpha means no backward compatibility.** Projects, presets and settings saved by an earlier build needn't open: there are no format versions or migrations until the owner says compatibility starts.
- **[CLAUDE.md](CLAUDE.md) holds the full rules.** It is written for Claude Code, but its sections on the architecture, the real-time rules, the code conventions and the submodules apply to everyone. This guide summarizes them.

## Setting up

Build Phazite first, as [docs/building.md](docs/building.md) describes: on Windows, `tools\setup-windows.cmd` installs everything and turns on the git hooks. For development, use `windows-debug` to step through code and `windows-profile` to play and measure.

### VS Code

1. Open the repository folder (File > Open Folder) and trust it when VS Code asks: the C/C++ and CMake Tools extensions stay disabled until you do. Install the recommended extensions when VS Code offers them (C/C++, CMake Tools and Claude Code, and WSL if you use it). Saving a C/C++ file formats it in the project's style.
2. Pick a preset with **CMake: Select Configure Preset** from the Command Palette (Ctrl+Shift+P).
3. Run **CMake: Configure** once, even for a build folder you made in a terminal: CMake Tools takes IntelliSense data and launch targets only from folders it configured itself.
4. Choose a launch configuration in the Run and Debug view and press F5:

| Configuration | What it does |
|---|---|
| Phazite (Windows) | Builds the active preset (stops if the build fails), then starts Phazite under the debugger. |
| Attach to Phazite (Windows) | Attaches the debugger to a running Phazite. |
| Open crash dump (Windows, Debug build) | Asks for a `.dmp` file from `%LOCALAPPDATA%\CrashDumps` and opens it with the `windows-debug` build's symbols. |
| Phazite (Linux / WSL, gdb) | Like the first, with gdb (untested). |

### The command line

- Run every command from the repository root: the presets are the only entry point. Configure with `cmake --preset <preset>`, build with `cmake --build --preset <preset>`, and test with `ctest --preset <preset>`.
- Don't build one preset from VS Code and a terminal at the same time: two builds in one folder break each other.
- After a Build Tools update or a toolchain change, reconfigure with `cmake --preset <preset> --fresh`; if that still fails, delete `build/<preset>` and configure again.
- Put personal presets in `CMakeUserPresets.json`, which git ignores. Each build folder gets a `compile_commands.json` for clangd and similar tools.

## How the code is organized

| Path | Contents |
|---|---|
| `src/app/` | The app: startup, the main window with its menus and dialogs, the open project, and the services it owns |
| `src/ui/` | What you see and touch, by area: the theme and design tokens, base controls, keys and keymaps, device editors, the time line the editors share, and one folder per view (playlist, piano roll, audio clip editor, mixer, browser, project, versions, and the window's shell) |
| `src/services/` | What the app keeps outside a project: settings, recent projects, the browser's library, the Phazite Sounds download and the update check |
| `src/player/` | What plays the song, by area (playback, transport, project, mixer, modulation, devices, engine, plugins): the song compiled into what the engine plays, recording, exports, freezes and bounces, the audio devices, and the plug-ins hosted in helpers, without window code |
| `src/model/` | The song model, by area (base, commands, devices, engine, project, transport, arrangement, notes, chords, midi, mixer, plugins, presets, automation, modulation, versions), without window code: the song, what edits it, saving and the versions, none of which needs what plays the song |
| `src/engine/` | Phazite's own playback engine, which plays what the player compiles from the song, live and in renders |
| `src/sandbox/` | What Phazite shares with the helper processes that host plug-ins, so that one that crashes can't take Phazite with it: shared memory, the channel a plug-in's blocks go through, the control channel's messages |
| `src/host/` | The helper program that hosts plug-ins for Phazite (`PhaziteHost`, next to the app) |
| `src/gallery/` | The gallery (`PhaziteGallery`): the design tokens, the base controls and some of the window's pieces in each theme and at each scale, for designers; never installed |
| `src/devices/` | The DSP of Phazite's own instruments and effects, using JUCE's core and DSP modules only, so that a device could run on another engine |
| `resources/` | The design tokens, keymaps, song outlines, chord progressions, presets, icons and the Inter font |
| `tests/` | The unit, golden and real-time tests, and the benchmarks (`phazite_tests`, with doctest), the engine tested with nothing above it (`phazite_engine_tests`), and the song with no player (`phazite_song_tests`) |
| `docs/` | The design, the plans, the references and the user guide ([docs/README.md](docs/README.md) lists them) |
| `tools/` | Machine setup, `format.sh`, `check-architecture.sh`, and `soundkit/`, which makes [Phazite Sounds](https://github.com/august-byrne/phazite-sounds) |
| `external/` | The submodules: JUCE, Rubber Band Library, r8brain-free-src, immer, NeuralAmpModelerCore, Eigen, doctest and WindowsToolchain; and the MP3 encoder LAME, as plain files. Read-only |
| `.githooks/`, `.github/` | The git hooks, and the continuous integration (CI) on GitHub Actions |

Each folder under `src/`, and `tests/`, `tools/` and `resources/`, has a `README.md` that lists its files and what each holds.

### The layers

The code is layered so that the UI can change without touching the rules of editing, every edit can be tested without a window, and parts of the engine could be replaced later. [docs/architecture.md](docs/architecture.md) draws the layers, says which may include which and how the song becomes sound, and explains why each rule exists. In short:

- **Dependencies point down**, as the map in [docs/architecture.md](docs/architecture.md#the-layers) shows, and never the other way round: what plays the song (`src/player/`) knows the song (`src/model/`), which can be made, edited and saved with nothing that plays it.
- **No window code below the UI**, and **the insides of the model and the player stay inside them**: the UI calls functions of theirs that take and return Phazite's own types (IDs and plain values), and includes none of their `internal/` headers.
- **The UI decides nothing about the project:** it runs a command or calls such a function, and every change to a project is one named undo step.
- **Every user action is a command**, with a stable id such as `edit.undo`, a name and a description; default shortcuts go in the keymaps in `resources/keymaps/`, not in code.
- **Colors, sizes and fonts come from the design tokens**, never literals: the tokens are data in `resources/design/`, which the build makes into C++ for `src/ui/theme/DesignTokens.h`, and [docs/designer-guide.md](docs/designer-guide.md) says how to change them and see them in the gallery (`PhaziteGallery`).
- **The text a user reads is in the strings table**, never a literal in C++ ("Adding text", below).
- **Whatever listens to a song listens to its values** (`SongValues::Listener`), never to one of its elements.

`sh tools/check-architecture.sh` counts what these rules forbid and compares each count with its budget in `tools/architecture-budget.txt`, where every budget is 0 (`ui-design-literals` among them: the UI writes no colour, font size or corner radius as a literal, but takes each from the design tokens). CI and the pre-commit hook run it. Every count must equal its budget: when your change removes matches, run it with `--update` and commit the new budget with the change; when it adds matches, change the code instead.

### The audio thread

The audio thread is the audio callback and everything it calls: Phazite's engine playing a block, with its devices and the plug-ins' round trips to their helpers. It must deliver every block of audio on time, so code there must not:

- allocate or free memory (`new`/`delete`, growing containers, creating strings, allocating `std::function` captures): allocate up front when preparing;
- take locks or wait for other threads (`std::mutex`, `juce::CriticalSection`, `MessageManagerLock`, ...);
- post to the message thread (`triggerAsyncUpdate`, `sendChangeMessage`, `callAsync`): set an atomic flag and poll it from a `juce::Timer` instead;
- do file or network I/O, log, throw exceptions or run unbounded loops.

Threads share data only through lock-free FIFOs and `std::atomic` values. Phazite's own devices follow these rules, and plug-ins play in helper processes, so that one that breaks them holds up only its own sound. After a change that touches playback, run the real-time audit (`phazite_tests --test-suite=realtime-audit`), which counts allocations on the audio thread and, on Linux, the locks it takes and its waits for another thread; [docs/realtime-audit.md](docs/realtime-audit.md) lists what is known.

### Adding text

Every text a user reads (a label, a title, a tooltip, a menu item, a message, a command's name, description and
synonyms, an undo step's name, a device's, a parameter's or a choice's name, a unit's word) is in the strings table,
`resources/strings/en/<area>.json`, never a literal in C++ (`sh tools/check-architecture.sh --list user-text` lists
one that is, and its budget is 0). [resources/strings/README.md](resources/strings/README.md)
gives the format (i18next's JSON: nested keys in camelCase, `{{name}}` for a part, `_one` and `_other` for a plural,
`_note` for a note to the writer) and what the build refuses; [src/text/README.md](src/text/README.md) how the code reads
it. Its "Terms" section says which word and which spelling a thing takes. To add one:

1. Put it in the area of the folder that shows it, with a note where its use isn't plain from the words:
   `"couldntMakeFolder": "Phazite couldn't make the folder {{path}}."`. A sentence is one text, whole, with its parts
   where the sentence puts them, never pieces joined by `+`; a count is a plural, the verb agreeing in each form; a list
   is `text::joinList()`.
2. Include the area's header and name the area at the top of the file's namespace, `words` for the file's own area:

   ```cpp
   #include <PhaziteText/model-project.h>

   namespace words = ::phazite::text::model::project;

   reportProblem (context, words::couldntMakeFolder (folder.getFullPathName()));
   ```

   A plain text converts to a `juce::String` where one is taken, and is a `std::string_view` in a `constexpr` table; a
   text with parts is a function of them, by name; a plural a function of its count first.

What stays a literal: names saved in files (`Schema.h`, a choice saved by its name, a factory item's name in a project),
IDs (commands', parameters', devices', components'), settings' keys, file names and extensions, protocol words, thread
names, logs and assertions, and the tests' own strings (a test that finds a control by its title writes the title, so
that a changed text shows). A word that is shown and saved is two things: a text where it shows, and a literal beside it
where it is saved (`.choices` and `.choiceIDs`), which `tests/SavedNamesTests.cpp` pins. `sh tools/check-architecture.sh
--list user-text` lists the literals the rule takes for user text; one that isn't and that no form of the rule covers
says so: `// not user text: <why>` on its line or alone above it, or, for a block of such words (the catalogue's
problems, which no window shows: `src/services/Catalogue.cpp`), `// not user text in the block below: <why>` alone
above the block, whose brace opens on the next line or the one after it (otherwise the marker marks nothing).

### Code style

- Every C/C++ file starts with `// SPDX-License-Identifier: AGPL-3.0-or-later`.
- C++20. Include JUCE's module headers directly (`<juce_gui_basics/juce_gui_basics.h>`), not `JuceHeader.h`, and qualify `juce::`.
- **Formatting** follows [.clang-format](.clang-format), JUCE's coding standards: braces on their own lines, `foo (x)` but `foo()`, `if (! ready)`, `Type* p`, 4-space indents, lines up to 140 characters. VS Code formats a file when you save it, `sh tools/format.sh` formats every changed file from a shell (Git Bash on Windows), and the pre-commit hook refuses unformatted files. On Linux, install clang-format 23 with pipx (`pipx install "clang-format==23.*"`) or from apt.llvm.org (`clang-format-23`): Ubuntu's own is too old.
- Keep the build free of warnings (`/W4` on MSVC; CI also builds with GCC, which warns about more). Don't silence a warning without saying why in a comment.

## Tests

`ctest --preset <preset>` runs the test programs, `phazite_tests` and the small `phazite_engine_tests` and `phazite_song_tests`, written with [doctest](https://github.com/doctest/doctest), once for each of their test files (named after it), 4 at once; it has passed when it prints `100% tests passed`. `-R <name>` runs some files only, and `-j <n>` runs more at once. To run some tests only, call the executable directly, for example `build\windows-debug\phazite_tests_artefacts\Debug\phazite_tests.exe --test-case="*save*"`.

- **Every change comes with tests**, and a UI bug is reproduced in a test before it is fixed: `tests/UiTestHelpers.h` gives a window that isn't on any screen, with a mouse and keys that reach components the way JUCE delivers real events. A test that builds a song does it through the model, with `tests/TestSong.h`. Add each new test file to `target_sources(phazite_tests ...)` in `CMakeLists.txt`.
- **A test never waits for a time**, so that a busy machine slows it rather than fails it: it waits for the condition it needs, with `hangTimeout` (`tests/TestBasics.h`, two minutes) as the only limit; a real-time test waits for blocks played (`tests/RealTimePlayback.h`); and a test of a timeout Phazite reads from the clock (a Listen key, Auto Save's wait, a meter's peak hold) holds that clock still with `phazite::test::HeldClock` and moves it on itself (`src/devices/core/Clock.h`).
- **The golden tests** (`--test-suite=golden`) compare what Phazite saves, plays and registers as commands with committed files in `tests/golden/`. A refactoring must leave them as they are. When a change is meant to alter them, run that suite with the environment variable `PHAZITE_UPDATE_GOLDEN=1`, read `git diff tests/golden` in full, and say in the commit message why they changed.
- **The benchmarks** (`--test-suite=benchmark --no-skip`, from a `windows-profile` build) time the devices, playback, saving and the UI; ctest skips them. For performance work, run them before and after, and update [docs/archive/performance-audit.md](docs/archive/performance-audit.md).

## Sending a change

1. Fork the repository and make a branch for your change. Keep each commit to one change that builds and passes the tests.
2. Before you commit: `sh tools/format.sh`, `sh tools/check-architecture.sh`, a `windows-debug` build without warnings, and `ctest --preset windows-debug`.
3. Check what you're about to publish: read `git diff --cached` in full (see [No secrets](#no-secrets)).
4. Open a pull request against `main`, saying what changed, why, and how you tested it. For a change to the UI or the sound, say what to click and listen for.

Every push and pull request runs [CI](.github/workflows/ci.yml) on GitHub's machines: a secret scan of the whole history, formatting with clang-format 23, whitespace, the architecture budgets, and builds of the three Windows presets (Visual Studio 2026) and all four Linux presets (Ubuntu 24.04, two with sanitizers), with warnings as errors and the tests run. A push to a branch other than `main` builds only the presets your own `windows-debug` build doesn't check (`windows-release`, `linux-release`, `linux-asan`, `linux-tsan` and the Clang build); pull requests build them all. The results are on the [Actions tab](https://github.com/august-byrne/Phazite/actions), with compiler messages as annotations.

### Licenses

Phazite is AGPL-3.0-or-later. Only add code under licenses compatible with it: GPL-3.0, AGPL-3.0, LGPL-2.1-or-later, LGPL-3.0, MIT, BSD-2-Clause, BSD-3-Clause, Apache-2.0, ISC, Zlib, BSL-1.0 (the Boost Software License) or MPL-2.0 (the Mozilla Public License, but for files marked "Incompatible With Secondary Licenses"); not the 4-clause BSD license. Fonts may also be under the SIL Open Font License 1.1. Never compile in code that is under a proprietary license alone. No sounds or samples go in this repository: they belong in [phazite-sounds](https://github.com/august-byrne/phazite-sounds), under CC0. Add every new dependency to [docs/third-party.md](docs/third-party.md), and one that ships (compiled in, or a font next to the app) to [resources/licenses/notices.json](resources/licenses/notices.json) too, with the files its notice is made of: the build puts the notices next to the app, and **Help > About Phazite** and the installer show them.

### No secrets

Nothing confidential may reach the public repository: no API keys or access tokens, passwords, private keys, signing certificates, `.env` files, crash dumps, or personal data such as email addresses or local paths that contain your user name. A secret that reaches a commit stays in the history even after you delete the file; if one slips through, revoke it and make a new one. Keep secrets in environment variables or in files git ignores (`.env`, `CMakeUserPresets.json`, `.claude/settings.local.json`), never in tracked files such as `.vscode/launch.json` or `CMakePresets.json`.

### Your email address

Every commit records git's `user.name` and `user.email`, and pushing to a public repository publishes them for good. Before your first commit, turn on **Keep my email addresses private** under GitHub's Settings > Emails, and use the noreply address shown there: `git config --global user.email "<id>+<username>@users.noreply.github.com"`. A new address applies only to new commits, so check yours before you push with `git log --format="%h %ae %ce"`. The hooks refuse any other address.

## The git hooks

Three hooks in [.githooks/](.githooks) check your work before it is committed or pushed. On Windows, `tools\setup-windows.cmd` installs what they need and turns them on in its clone; in another clone, run `git config core.hooksPath .githooks` there.

- **`pre-commit`** runs before `git commit` (also `--amend`, and finishing a merge or cherry-pick after a conflict). It checks that the author and committer email is a GitHub noreply address; that the pinned dependencies (`external/`, `.gitmodules`) don't change; that no staged file is larger than 5 MiB and that none adds an audio, video or picture file (the icons' and the logo's SVGs aside); that there is no trailing whitespace or leftover conflict marker; that [gitleaks](https://github.com/gitleaks/gitleaks) finds nothing that looks like a secret; that C/C++ files follow `.clang-format`; and that the code keeps to the architecture budgets.
- **`pre-merge-commit`** runs the same checks for `git merge` and `git pull`.
- **`pre-push`** checks the emails and secrets of every commit the remote doesn't have yet, their messages and any tag you push, that every commit that raises an architecture budget says why, and that none raises one that only goes down. It catches what the others can't see, such as commits made by `git rebase` or with `--no-verify`.

**On Linux and WSL**, install gitleaks 8.19 or newer from its GitHub releases (Ubuntu's own package is too old), then turn the hooks on once in each clone:

```bash
cd /tmp
curl -fsSLO https://github.com/gitleaks/gitleaks/releases/download/v8.30.1/gitleaks_8.30.1_linux_x64.tar.gz
curl -fsSLO https://github.com/gitleaks/gitleaks/releases/download/v8.30.1/gitleaks_8.30.1_checksums.txt
sha256sum --check --ignore-missing gitleaks_8.30.1_checksums.txt   # must print: OK
sudo tar -xzf gitleaks_8.30.1_linux_x64.tar.gz -C /usr/local/bin gitleaks
cd ~/src/Phazite
git config core.hooksPath .githooks
```

The hooks don't replace reading the diff: gitleaks can't recognize personal data or every kind of key, and can't see inside binary files. Git runs the hooks from your working tree, so before you check out someone else's branch, look at its changes to `.githooks/`.

### When a hook stops you

| Message | Fix |
|---|---|
| `gitleaks is not installed` (or `... is too old`) | Run `tools\setup-windows.cmd` on Windows, or install gitleaks as above. |
| `this commit would publish the ... email address ...` | Set your GitHub noreply address ([Your email address](#your-email-address)), then commit again. |
| `pre-push: ... has commits or a tag with these email addresses ...` | Fix those commits as the message says (`git commit --amend --reset-author`), then push again. |
| `-CheckOnly` prints `hooks ... OFF` | The hooks are off in this clone: run `git config core.hooksPath .githooks` there. |
| `these staged C/C++ files don't follow .clang-format` | Run `sh tools/format.sh` (or save each file in VS Code), stage the files again and commit. |
| `the staged C/C++ files couldn't be checked against .clang-format` | No clang-format 22 or newer was found: install VS Code's C/C++ extension, or run `tools\setup-windows.cmd -WithLlvm`. |
| `this commit changes the pinned dependencies` | A submodule pointer moved by accident (for example through `git commit -a`): follow the message to unstage it. |
| `these staged files are larger than 5 MiB` | Unstage them (`git restore --staged <file>`): audio files, builds and dumps don't belong in git. |
| `this commit adds audio, video or picture files` | Unstage them: sounds live in the phazite-sounds repository, the site's pictures in phazite-site, and an icon is an SVG in `resources/icons/`. |
| `the staged changes have trailing whitespace or a leftover conflict marker` | Fix the lines it lists, stage the files again and commit. |
| `the staged code doesn't keep to the architecture budgets` | If a count went down, run `sh tools/check-architecture.sh --update` and stage `tools/architecture-budget.txt`; if one went up, change the code as the message for that rule says, or in a merge set the budget that it names. |
| `this commit raises architecture budgets` | Budgets only go down. A deliberate move between layers needs the `Architecture-Budget-Raise:` line it prints in the message, and `git -c phazite.allowBudgetIncrease=true commit`; ask in your pull request first. |
| `pre-push: ... has commits that raise an architecture budget that only goes down` | Take the new includes out of the commits it lists and put the budget back there (`git rebase -i`, `edit`): no line in the message lets such a raise through. |
| gitleaks flags something that isn't a secret | Add the comment `gitleaks:allow` to that line, or, in a file that can't hold comments, add the `Fingerprint` line it printed to `.gitleaksignore`. |

## Dependencies and submodules

| Submodule | Pinned at |
|---|---|
| `external/JUCE` | `d60b7a78` (JUCE 9.0.5) |
| `external/doctest` | `ae7a1353` (doctest 2.4.11) |
| `external/rubberband` | `1d95888b` (Rubber Band Library 4.0) |
| `external/r8brain-free-src` | `cb2abb99` (r8brain-free-src 7.6) |
| `external/immer` | `160f0d70` (immer 0.9.1) |
| `external/NeuralAmpModelerCore` | `98e68362` (NeuralAmpModelerCore 0.7.0, which has no tag) |
| `external/eigen` | `bc3b3987` (Eigen 5.0.1) |
| `external/WindowsToolchain` | `1373361e` (v0.14.0 plus 11 commits) |

- Run `git submodule update --init --recursive --depth 1` after every pull or branch switch. Never run `git submodule update --remote`: it would move the dependencies off the commits Phazite pins.
- Everything under `external/` is read-only: don't edit, reformat or "fix" it, and never add a second copy of JUCE. Don't commit a moved submodule pointer (`git status` shows "(new commits)") unless the change is a deliberate dependency bump, which [CLAUDE.md](CLAUDE.md#submodules-and-third-party-code) describes.

## Working with Claude Code

- [CLAUDE.md](CLAUDE.md) holds the project instructions that Claude Code loads by itself, and [.claude/settings.json](.claude/settings.json) the shared configuration: it pre-approves the build commands, read-only git commands and the format and architecture checks.
- Put personal notes in `CLAUDE.local.md` and personal settings in `.claude/settings.local.json`; git ignores both.
