# src/app

The app: it starts Phazite, makes the main window and the services, and connects them. Everything here but `Main.cpp`
is in the `phazite_app` static library, which the tests link too; the `Phazite` program is `Main.cpp`. The app may use
`src/ui/`, `src/services/`, `src/player/` and `src/model/` ([docs/architecture.md](../../docs/architecture.md)).

| File | What it holds |
|---|---|
| `Main.cpp` | Startup: the engine context, the services and the main window; and the `PhaziteRunning` inter-process lock (a mutex on Windows) that the installer's silent update waits on. |
| `MainWindow.*` | The main window, with its menus and dialogs; where it opens (`placeWindow()`: where it was closed, on a screen that still exists); the folders Scan for Plug-ins looks in, with the catalogue's plug-ins' folder put back each time (`keepScanFolder()`). |
| `ProjectSession.*` | The open project: it owns the `ProjectContext` and is the only code (with the tests) that changes which song it holds; it opens, saves, closes and imports projects, asking what it must, and waits for no plug-in. |
| `SessionState.*` | What the session is doing, in one place: the operations under way (opening, saving, saving a copy, closing, quitting, importing, a command waiting for the plug-ins' states), what each waits for, and the tickets their callbacks hold to tell whether they are still wanted; with the table of what several at once do. |
| `InputHold.*` | The window's one hold on its input while something waits (a command for the plug-ins' states, an audio file's work, a read of the versions), counted: a modal component of JUCE's that never shows, whose keys the main window's gate on input (`ui/input/InputGate.h`) lets through where they change nothing. |
| `AppServices.*` | The services the app owns and hands to what needs them: the engine as the UI reaches it, the settings, recent projects, the Phazite Sounds download, the library and the previewer. |
| `PluginWindow.*` | Devices' windows: a plug-in's own editor (shown once the plug-in has loaded and its helper has made the editor, nothing waiting for either), with the Plug-in menu's presets (listed as the window opens, the menu reading no disk) and its Send All Keys to the Plug-in switch (with the services the main window hands the windows: `PluginWindowServices`), and beside the menu, for a plug-in with a sidechain, its key's picker; and, when the user wants one, one of Phazite's own devices' editors out of the Devices view. Containers show in the Devices view only. |
| `SideWindow.*` | The windows that stand beside the song: the Genre Guide's and the Sound Generator's (`SideWindow<Panel>`). No dialog: one stays open over the main window while the user works on the song, takes the main window's keys, and is hidden rather than closed, so that it opens again as it was left. |
| `SandboxedEditor.*` | A plug-in's editor in its helper process as a plug-in's window shows it, asked of the helper without waiting (`SandboxedEditorRequest`): the helper's window inside it (in a socket window of Phazite's own, on Windows and, through an X display of its own, on Linux, taken out of Phazite's window as the editor closes, so that nothing waits for the helper), as large on the screen as the plug-in makes it at any Interface Size, with the keys Phazite takes over it. |
| `AppCommands.*` | The registration of the commands that work on the open song, in the order the app uses. |
| `CrashWriter.*` | Where Phazite stopped, written into a file as it crashes: ready before anything goes wrong, as a program that crashed can trust neither its memory nor its locks. On Windows a thread that waits for it writes; on Linux the signal's handler does, on a stack of its own. The next start does the rest (`src/services/CrashReports.h`). |
| `RunMarker.*` | Whether the last run closed properly. |
| `SecondStart.*` | On Linux, a second start of Phazite handed to the one that runs, with the project it was to open, over a socket of the user's own; JUCE does it on Windows and macOS. |
