# Building Phazite

Phazite has no downloads yet, so you build it from source. This page explains each step of the short version in the [README](../README.md#try-it), the build on Linux and WSL2, and what to do when something goes wrong. To work on the code, read [CONTRIBUTING.md](../CONTRIBUTING.md) next.

- [Windows](#windows)
- [Running Phazite](#running-phazite)
- [The installer](#the-installer)
- [Troubleshooting](#troubleshooting)
- [Linux and WSL2](#linux-and-wsl2), with [the Linux archive](#the-linux-archive)

## Windows

Open PowerShell (press Start, type `PowerShell` and press Enter; don't choose "Run as administrator", because the setup script asks for administrator rights itself) and type the commands one line at a time.

### Requirements

| You need | Notes |
|---|---|
| Windows 11, 64-bit (x64) | The only tested system. Visual Studio 2026, which provides the compiler, doesn't support Windows 10. |
| winget | The Windows Package Manager, part of Microsoft's App Installer, which comes with Windows 11. |
| Administrator rights | For the installers. The setup script asks once, through one UAC (User Account Control) prompt. |
| Internet access | The Visual Studio Build Tools alone are about a 2 GB download. |
| About 15 GB of free disk space | The Build Tools and the Windows SDK take about 6 GB. A build folder takes from 1.5 GB (`windows-release`) to several GB (`windows-profile`, and `windows-debug` most, with their debug symbols). |
| A short folder path, not cloud-synced | Such as `C:\src\Phazite`, outside folders that OneDrive or a similar service syncs. |

**Why a short path?** Windows limits most paths to 260 characters, and the MSVC compiler and linker keep that limit even when long paths are turned on in Windows. The longest path a build creates inside the repository is 179 characters, so the repository folder's own path must stay under about 80 characters, or the build can fail with `fatal error C1081` (file name too long).

### 1. Get Git and the source

If `git --version` prints a version, skip the install. Otherwise install Git with winget (Windows may ask for administrator rights):

```powershell
winget install --id Git.Git --exact --source winget --scope machine
```

Then close PowerShell and open a new window, so that it finds `git`. Clone the repository into a short folder (git creates any missing parent folders), and run every later command from that folder, the repository root. Don't add `--recurse-submodules`: step 3 fetches the submodules once the setup script has turned on git's long paths.

```powershell
git clone https://github.com/august-byrne/Phazite.git C:\src\Phazite
cd C:\src\Phazite
```

Every file comes with LF line endings, on Windows as on Linux, whatever git's `core.autocrlf` says ([.gitattributes](../.gitattributes)); only the `.cmd` and `.bat` files have CRLF. Visual Studio, VS Code, MSVC, CMake, PowerShell and Inno Setup all read LF. A clone made before this rule keeps its files' CRLF endings until git writes them again (git shows nothing changed, and commits LF either way); to have LF everywhere at once, with nothing uncommitted: `git rm -r -q --cached .`, then `git reset -q --hard`.

### 2. Run the setup script

```powershell
tools\setup-windows.cmd
```

It runs [tools/setup-windows.ps1](../tools/setup-windows.ps1) without changing PowerShell's execution policy (you can also double-click it in File Explorer), and:

- installs or updates Git; CMake and Ninja, which generate and run the build; gitleaks, the secret scanner the git hooks run; Inno Setup, which builds [the installer](#the-installer); and Visual Studio 2026 Build Tools (the MSVC C++ compiler and the Windows 11 SDK, without the Visual Studio IDE);
- sets a global git option for your user account: `core.longpaths true`, which lets git handle paths over 260 characters;
- turns on this clone's git hooks, which stop a commit or push that would publish a secret or a private email address ([CONTRIBUTING.md](../CONTRIBUTING.md#the-git-hooks));
- turns on crash dumps for `Phazite.exe` (Windows keeps the last 3);
- installs or updates VS Code's C/C++ and CMake Tools extensions, if VS Code is installed (it never installs VS Code itself).

It asks for administrator rights once (click Yes), then runs the installers in a second window that closes by itself. Don't close either window; wait until the first one prints its `Result:` line. A full run takes a few minutes on a fast connection, and up to an hour on a slow one. It is safe to run again: it installs what is missing and updates the rest.

| Switch | Effect |
|---|---|
| `-CheckOnly` | Only reports what is installed and whether this clone's git hooks are on. Changes nothing and needs no administrator rights. |
| `-SkipUpdates` | Installs what is missing, but leaves installed tools as they are. |
| `-WithTestPlugin` | Also installs Surge XT, an open-source VST3 synth, to try plug-in scanning with. |
| `-WithLlvm` | Also installs LLVM (clangd, clang-tidy, clang-format). |
| `-SkipVSCodeExtensions` | Doesn't install or update the VS Code extensions. |

The last line states the result, such as `Result: exit code 0 (done)`:

| Exit code | Normal run | With `-CheckOnly` |
|---|---|---|
| 0 | Done | Everything is present |
| 3010 | Done, but restart Windows, then run it again | Visual Studio is waiting for a restart |
| 1 | A step failed: read the `FAILED` lines and the log named after `Full log:` | Something is missing, or not yet on this window's PATH |
| 2 | Could not start (no winget, administrator rights refused, ...) | Could not check (for example, from 32-bit PowerShell) |

**When it finishes:** if it asks you to restart (exit code 3010, or a message saying so), restart Windows and run it again. Then **open a new PowerShell window** and `cd C:\src\Phazite`: windows that were already open, including this one, can't find the new tools yet. Quit VS Code too if it is running (File > Exit) and start it again from the Start menu. You're ready when `tools\setup-windows.cmd -CheckOnly` ends with `Result: exit code 0 (everything present)`.

### 3. Fetch the submodules

The submodules are the other git repositories Phazite builds with, pinned at exact commits: JUCE, Rubber Band Library, r8brain-free-src, immer, NeuralAmpModelerCore, Eigen, doctest and WindowsToolchain, about 0.2 GB. Two bring some of their own, which Phazite doesn't build: immer two, for its Python bindings and its documentation, and NeuralAmpModelerCore its audio tools and two more copies of Eigen. `--depth 1` skips their history:

```powershell
git submodule update --init --recursive --depth 1
```

Run the same command after every pull or branch switch.

### 4. Configure and build

```powershell
cmake --preset windows-profile
cmake --build --preset windows-profile
```

Configuring finds the compiler and prepares a build folder, `build\<preset>`; building compiles and links Phazite. The first configure of a folder also builds JUCE's `juceaide` helper, so it takes a minute or two longer. A preset is a named set of build settings, in [CMakePresets.json](../CMakePresets.json) (`cmake --list-presets` lists them); use the same one in both commands:

| Preset | For |
|---|---|
| `windows-profile` | Playing and everyday testing: as fast as Release, with the debug symbols that make a crash dump readable. |
| `windows-release` | The optimized app alone, without debug symbols. |
| `windows-debug` | Stepping through code in a debugger, and the tests. It is several times slower but for JUCE and the devices ("Optimized in Debug builds too", below), so don't judge Phazite's speed by it. |
| `windows-asan` | A Debug build with MSVC's AddressSanitizer, which stops a program at its first memory error with where it happened: for the code only Windows builds (the plug-in helpers' shared memory and windows, WASAPI, ASIO). It needs Visual Studio's C++ AddressSanitizer component, which the setup script installs. The nightly workflow runs every test file with it. |

Configure has worked when its last line is `-- Build files have been written to: ...`, and the build when its last line is a `Linking CXX executable` line (or `ninja: no work to do.`). Otherwise the first line with `CMake Error` or `error` names the cause: see [Troubleshooting](#troubleshooting). There's no Developer PowerShell or vcvars to run first: [cmake/toolchains/windows-msvc.cmake](../cmake/toolchains/windows-msvc.cmake) finds MSVC by itself.

Each build also makes the folder next to the app what the sources have now (`fonts\`, `presets\`, `instruments\`, `licenses\`, `NOTICES.txt` and the plug-ins' helper, `PhaziteHost.exe`; [cmake/SyncAppFolder.cmake](../cmake/SyncAppFolder.cmake)): a preset deleted from `resources\presets` goes from there too, so the installer never packs one.

**The design tokens.** The window's colours and sizes are data, in `resources\design\*.tokens.json`: as it builds, the build makes them into C++ (`cmake\DesignTokens.cmake` writes `PhaziteDesignTokens.h` into the build folder's `design-tokens\`), only when a token file or the script changed, in a second or two. A mistake in a token file stops the build with a `CMake Error` that names the file, the token and what is wrong ([docs/designer-guide.md](designer-guide.md)).

**The strings table.** The text the window shows is data too, in `resources\strings\en\<area>.json`: the build makes each area into a header (`cmake\Strings.cmake` writes `PhaziteText\<area>.h` into the build folder's `text\`), only when the area's file or the script changed, so that a changed text compiles again only the files that show that area's text. A mistake in a strings file stops the build with a `CMake Error` that names the file, the key and what is wrong, and a file in `resources\strings\en` that `PHAZITE_TEXT_AREAS` in `CMakeLists.txt` doesn't list stops the configure ([resources/strings/README.md](../resources/strings/README.md)).

**The gallery.** `PhaziteGallery`, a program that shows the design tokens, the base controls and some of the window's pieces in each theme and at each scale, is built with the whole preset, or alone with `cmake --build --preset windows-debug --target PhaziteGallery`; start `build\windows-debug\PhaziteGallery_artefacts\Debug\PhaziteGallery.exe`. It reads the theme files from the repository's `resources\design` as they are saved. It is not installed, nor in the installer, and ctest starts it once in its smoke test (`PhaziteGallery --smoke-test`, `PhaziteGalleryStarts`).

**Precompiled headers.** JUCE's headers are read once for each of Phazite's libraries rather than again for every file (CMake's precompiled headers, the `PHAZITE_PRECOMPILED_HEADERS` option, on by default): a full `windows-debug` build compiles in about a fifth of the time. CI builds without them, which shows that every file includes what it uses; to check that yourself, configure a folder with `-DPHAZITE_PRECOMPILED_HEADERS=OFF`.

**Optimized in Debug builds too.** JUCE, the devices (`src/devices/`) and the library that plays the Amp's captures do nearly all of the work as Phazite plays, paints and makes its sounds, so a Debug build optimizes these three (`phazite_optimize_in_debug()` in `CMakeLists.txt`): the whole test run takes a little over half as long. Their assertions, and the standard library's checks, stay as in the rest. To step through one of them in the debugger, configure with `-DPHAZITE_OPTIMIZE_IN_DEBUG=OFF`.

## Running Phazite

| Preset | The app |
|---|---|
| `windows-profile` | `build\windows-profile\Phazite_artefacts\RelWithDebInfo\Phazite.exe` |
| `windows-release` | `build\windows-release\Phazite_artefacts\Release\Phazite.exe` |
| `windows-debug` | `build\windows-debug\Phazite_artefacts\Debug\Phazite.exe` |

Start it from File Explorer or PowerShell, or with F5 in [VS Code](../CONTRIBUTING.md#vs-code). The Welcome window opens at the first start, and the README's [First steps](../README.md#first-steps) say what to try. Your settings (audio and MIDI devices, the plug-in list, the theme and the shortcuts) are kept in `%APPDATA%\Phazite\Phazite.settings`, on Linux in `~/.config/Phazite/Phazite.settings`.

- **Sound:** Phazite opens your default audio output. With an audio interface, choose **ASIO**® under **Audio Settings** (in the menu of the gear at the bottom left) for the lowest delay; without an ASIO driver, [FlexASIO](https://github.com/dechamps/FlexASIO) (MIT) gives you one that plays through Windows' normal audio. Audio inputs are off until you turn them on there.
- **Plug-ins:** **Scan for Plug-ins** (in the gear's menu) scans the standard VST3 folders. The scan runs in Phazite's helper program (`PhaziteHost`, next to the app), a file at a time with a time limit for each, so a plug-in that crashes or hangs while being scanned doesn't take Phazite down; plug-ins play in helpers too. With no plug-ins installed, `tools\setup-windows.cmd -WithTestPlugin` installs Surge XT to try it with.
- **Crashes:** a crash leaves `Phazite.exe.<number>.dmp` in `%LOCALAPPDATA%\CrashDumps`. Only `windows-profile` and `windows-debug` builds have the symbols that make one readable. A dump holds Phazite's whole memory, so never attach one to a public issue: describe what you did instead. Every build also writes a crash report, a page of text that says where in the code it stopped: the next start puts it into the log, `%APPDATA%\Phazite\Phazite.log`, on Linux `~/.config/Phazite/Phazite.log` ([how to read one](releasing.md#reading-a-crash-report)).
- **Licenses:** the build puts Phazite's license and the notices of the code and fonts it is built with next to the app (`licenses\` and `NOTICES.txt`); **Help > About Phazite** shows them.

## The installer

Phazite's Windows installer is built with [Inno Setup](https://jrsoftware.org/isinfo.php) 6.6 or newer, which the setup script installs (`tools\setup-windows.cmd -CheckOnly` shows it on its `inno` line). Build it from the release preset:

```powershell
cmake --preset windows-release
cmake --build --preset windows-release --target installer
```

It builds the app first if it needs to, then writes three files into `build\windows-release\installer`:

| File | What it is |
|---|---|
| `Phazite-<version>-Setup.exe` | The installer. Run it to install Phazite for your Windows user (no administrator rights, in `%LOCALAPPDATA%\Programs\Phazite`), or with `/ALLUSERS` for every user (in Program Files). Its first page shows the licenses. It adds Phazite to the Start menu, opens projects (`.phazite`) with Phazite, and puts Phazite in the Open With menu of DAWproject files. Settings > Apps uninstalls it, leaving your projects and settings. |
| `Phazite-<version>-Setup.exe.sha256` | The installer's SHA-256, for checking a download: `(Get-FileHash Phazite-<version>-Setup.exe).Hash` must match it (case aside), or `sha256sum -c` on Linux. |
| `Phazite-<version>-places.gz` | Which function is where in that `Phazite.exe`, by which [its crash reports are read](releasing.md#reading-a-crash-report). |

A release carries all of them, and those of [the Linux archive](#the-linux-archive), as CI builds them from a version's tag: [releasing.md](releasing.md).

The installer isn't signed yet (roadmap step 4.3), so Windows' SmartScreen warns before it runs: **More info**, then **Run anyway**.

To check an installer without touching your own Phazite, `tools\test-installer.ps1` installs it silently for your user into a folder of its own, checks its files, file associations, shortcut and uninstaller, uninstalls it and checks that all of it went (CI runs it too):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\test-installer.ps1 build\windows-release\installer\Phazite-0.1.0-Setup.exe
```

It stops before installing if Phazite is open or already installed for your user, and ends with a `Result:` line (0: all as it should be).

## Troubleshooting

| Problem | Fix |
|---|---|
| `fatal: not a git repository`, `tools\setup-windows.cmd` "is not recognized", or CMake `Could not read presets` | This window isn't in the repository folder (new windows start in your user folder): run `cd C:\src\Phazite` and try again. |
| `winget` "is not recognized" | Install or update "App Installer" from the Microsoft Store, then open a new PowerShell window. |
| `git`, `cmake` or `ninja` "is not recognized" | The window is older than the install. Open a new one; for VS Code, quit it completely (File > Exit) and start it from the Start menu. Then run `tools\setup-windows.cmd -CheckOnly`: if it reports `MISSING`, run the full setup again; if a new window still can't find the tools, sign out of Windows and back in. |
| Configure finds no complete Visual Studio installation | Run `tools\setup-windows.cmd`, and restart Windows first if it said a restart is required. |
| Configure says a folder under `external` is empty or missing | The submodules aren't there: run [step 3](#3-fetch-the-submodules) (after step 2 on a new machine). |
| `fatal error C1081` (file name too long) | The repository path is too long: clone again into a short one such as `C:\src\Phazite`. |
| A test that seems to run the code as it was before the last build, or `LNK1140`, `LNK1163`, `LNK1201` or `LNK1236` on `phazite_tests.exe`, `Phazite.exe` or `PhaziteGallery.exe` | MSVC's incremental link went wrong: its program database grows with every link until the linker refuses it, a link was seen to leave out a library's changed file without saying so, and one refused as corrupt (`LNK1236`) a library whose files had just been made anew, though nothing was wrong with it. Delete the program's `.exe`, `.ilk` and `.pdb` in `build\<preset>\<target>_artefacts\<build type>` (and the `.obj` the linker names) and build again. |
| `LNK1104` on `Phazite.exe` | Phazite or a debug session is still running. Close it and build again. |
| The `installer` target says Inno Setup wasn't found | Run `tools\setup-windows.cmd` (it installs Inno Setup), then configure again: `cmake --preset windows-release`. |
| Errors after a Build Tools update (new MSVC) or a toolchain change | Run `cmake --preset <preset> --fresh` (the setup script prints this when MSVC changes). If it still fails, delete `build\<preset>` and configure again. |
| No sound | Choose an output in **Audio Settings**, in the menu of the gear at the bottom left. |
| A message from `pre-commit` or `pre-push` | See [the git hooks](../CONTRIBUTING.md#when-a-hook-stops-you) in CONTRIBUTING.md. |
| Anything else | The first line containing `error`, `fatal` or `FAILED` usually names the cause. If you're stuck, [open an issue](https://github.com/august-byrne/Phazite/issues) with that line and the command you ran. |

## Linux and WSL2

> **Partly tested.** CI builds the Linux presets on Ubuntu 24.04 with the packages below, runs their tests on a virtual screen, and installs and starts [the archive](#the-linux-archive). Nobody has used Phazite on a Linux desktop or set up WSL2 with these steps yet, so they may need fixes.

For WSL2, install Ubuntu 24.04 from a PowerShell opened with "Run as administrator", then restart Windows:

```powershell
wsl --install -d Ubuntu-24.04
```

After the restart, open Ubuntu with `wsl -d Ubuntu-24.04`; its first start asks you to create a Linux user name and password, which `sudo` asks for. Keep the clone in the Linux file system (such as `~/src`), not under `/mnt/c`. Install the packages before the first configure:

```bash
sudo apt update
sudo apt install -y build-essential git cmake ninja-build pkg-config \
    libasound2-dev libjack-jackd2-dev libcurl4-openssl-dev libfreetype-dev libfontconfig-dev \
    libx11-dev libxext-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev
sudo apt install -y gdb libasound2-plugins   # optional: VS Code debugging, sound under WSL2
sudo apt install -y xvfb xauth               # optional: the tests without a screen
git clone https://github.com/august-byrne/Phazite.git ~/src/Phazite
cd ~/src/Phazite
git submodule update --init --recursive --depth 1
cmake --preset linux-release
cmake --build --preset linux-release
build/linux-release/Phazite_artefacts/Release/Phazite
```

The presets use the system GCC (Ubuntu 24.04: g++ 13) and need CMake 3.28 or newer. To commit, also set up the git hooks as [CONTRIBUTING.md](../CONTRIBUTING.md#the-git-hooks) describes.

- **Plug-ins:** Phazite finds Linux VST3 plug-ins only, in `~/.vst3`, `/usr/local/lib/vst3` and `/usr/lib/vst3`, and in any folder listed in `VST3_PATH`.
- **Sound:** **Driver**, in the audio settings, is **ALSA** or **JACK**. ALSA's first output plays through the desktop's sound, PipeWire or PulseAudio. Where it doesn't, install ALSA's plug-in for the one you have: `pipewire-alsa`, which Ubuntu 24.04's desktop comes with, or `libasound2-plugins`. JACK connects Phazite to other music programs while a JACK server runs. PipeWire can stand in for one: install `pipewire-jack` and start Phazite with `pw-jack`.
- **The web:** Phazite Sounds, the update check and the AI Assistant's providers are reached over the system's libcurl, 7.68 or newer, which Phazite looks for as it first needs it (`src/services/CurlStream.h`). Where there is none, Phazite says so, and everything else works.
- **The tests:** on a machine without a screen, those that show a window end before they begin. `xvfb-run -a -s "-screen 0 1920x1080x24 -dpi 96" ctest --preset linux-debug` runs them all on a virtual one, as CI does.

| Preset | Build type | The app |
|---|---|---|
| `linux-release` | Release (optimized) | `build/linux-release/Phazite_artefacts/Release/Phazite` |
| `linux-debug` | Debug | `build/linux-debug/Phazite_artefacts/Debug/Phazite` |
| `linux-asan` | Debug with AddressSanitizer and UndefinedBehaviorSanitizer (memory errors, undefined behavior), linked with LLVM's lld (`sudo apt install -y lld`): its test program is too large for GNU ld | `build/linux-asan/Phazite_artefacts/Debug/Phazite` |
| `linux-tsan` | RelWithDebInfo with ThreadSanitizer (data races) | `build/linux-tsan/Phazite_artefacts/RelWithDebInfo/Phazite` |
| `linux-clang` | Debug with Clang (`clang` and `clang++` on the PATH; `sudo apt install -y clang clang-tidy`), without precompiled headers, for clang-tidy | `build/linux-clang/Phazite_artefacts/Debug/Phazite` |

**clang-tidy.** [.clang-tidy](../.clang-tidy) lists a small set of checks for real bugs, each explained there, which Phazite's own code passes; CI runs them over the files of `src/` and `tests/` that a push changed since `main`, in two jobs with half of the files each, and fails on any finding; the nightly workflow runs them over every file, which takes an hour or two, in two jobs as well. To run them yourself, build `linux-clang`, then:

```bash
CLANG_TIDY=clang-tidy sh tools/clang-tidy.sh build/linux-clang               # every file
CLANG_TIDY=clang-tidy sh tools/clang-tidy.sh build/linux-clang --since main  # what changed since main
```

`--since` picks each `.cpp` that changed, uncommitted changes too, and for a header that changed the `.cpp` files of its name; a file that only includes a changed header waits for the nightly run.

On Windows, the clang-tidy of VS Code's C/C++ extension reads an MSVC build's database, configured without precompiled headers (Git Bash, from the repository root; `phazite_data`, `phazite_drum_data`, `phazite_design_tokens`, `phazite_text_headers` and `phazite_test_text_headers` make the headers the build generates):

```bash
cmake --preset windows-debug -B build/windows-tidy -DPHAZITE_PRECOMPILED_HEADERS=OFF
cmake --build build/windows-tidy --target phazite_data phazite_drum_data phazite_design_tokens phazite_text_headers phazite_test_text_headers
CLANG_TIDY="$(ls -d ~/.vscode/extensions/ms-vscode.cpptools-*-win32-x64 | tail -n 1)/LLVM/bin/clang-tidy.exe" sh tools/clang-tidy.sh build/windows-tidy
```

Run the ThreadSanitizer build under `setarch -R`, which turns off address-space randomization for that one process (Ubuntu 24.04 and WSL2 kernels randomize more than the ThreadSanitizer in GCC 13 and 14 can start with). `TSAN_OPTIONS` passes it the suppressions the `linux-tsan` tests use ([tools/tsan-suppressions.txt](../tools/tsan-suppressions.txt), for known races in code Phazite can't change; none now):

```bash
TSAN_OPTIONS=suppressions=tools/tsan-suppressions.txt setarch $(uname -m) -R build/linux-tsan/Phazite_artefacts/RelWithDebInfo/Phazite
```

Under WSL2, the window appears on the Windows desktop through WSLg (WSL's built-in GUI support). JUCE has no PulseAudio backend, so for sound install `libasound2-plugins` and pick the ALSA device "Pulseaudio output" in **Audio Settings**. Expect no MIDI ports, and don't measure audio performance under WSL.

### The Linux archive

`cmake --build --preset linux-release --target archive` makes `build/linux-release/archive/Phazite-<version>-linux-x86_64.tar.xz` and its SHA-256 (`.sha256`). Unpack it and run its `install.sh`:

```bash
tar -xf Phazite-0.1.0-linux-x86_64.tar.xz
Phazite-0.1.0-linux-x86_64/install.sh
```

It installs Phazite for your user, without administrator rights, in `~/.local/lib/phazite`. Phazite is then in the applications menu, and its projects open in it. A newer archive's `install.sh` updates it, and `~/.local/lib/phazite/install.sh --uninstall` takes it away, leaving your projects, presets, sounds and settings. Phazite also runs from the unpacked folder without being installed (`bin/phazite`).

- It runs on systems as new as the one it was built on. One built on Ubuntu 24.04, as CI's is, needs glibc 2.38, the C++ library of GCC 13.2 (`libstdc++`) and ALSA 1.2.10: Ubuntu 24.04 and Debian 13 have them, Ubuntu 22.04 and Debian 12 don't. `install.sh` says so where something is missing.
- `tools/test-linux-archive.sh <archive>` tries all of this in a home folder of its own, as CI does. Phazite's window shows for a moment.
- To install it for every user, or into a package: `cmake --install build/linux-release --component phazite --prefix <prefix> --strip` ([cmake/LinuxInstall.cmake](../cmake/LinuxInstall.cmake)).
- CI keeps the archive of a branch's run for two weeks, and a release carries it ([releasing.md](releasing.md)).

ASIO is a registered trademark of Steinberg Media Technologies GmbH.
