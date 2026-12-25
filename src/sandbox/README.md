# src/sandbox

What Phazite shares with the helper processes that host plug-ins, engine-neutral like `src/engine/`, in the library
`phazite_sandbox`. It uses JUCE's `juce_core`, `juce_events` and `juce_audio_basics` and `src/devices/`, and nothing of
the layers above. The player (`src/player/plugins/`) and the helper program (`src/host/`) both include it
([docs/architecture.md](../../docs/architecture.md)). The model includes its plain values alone: what a plug-in says of
its parameters and buses (`core/PluginInfo.h`), and a VST3's state in a file (`core/Vst3State.h`).

## core/

What both sides use.

| File | What it holds |
|---|---|
| `SharedMemory.h` | Memory two processes share by name, and the bells between them: a counter one side moves on and the other waits on, woken by the operating system only when it sleeps, or by its own process (a thread told to stop). |
| `BlockChannel.h` | The channel a plug-in instance's blocks go through: one round trip a block, with a deadline; the helper's answer says whether the plug-in played it. |
| `Messages.h` | The control channel's message types, and how each kind of field is written and read, never past the message's end. |
| `Protocol.h` | Each control message as a struct whose one `fields()` lists its fields for writing and reading both, each request with its answer's struct, and the helper's refusal of one it can't read whole; a plug-in's state written from where its sender keeps it; lists with their greatest counts; a message read whole or refused; the list of them all, and the helper's notices as Phazite reads them. |
| `PluginInfo.h` | What a helper tells of a plug-in it hosts: its parameters by their own IDs, and its programs; and the checks of what a helper tells, where it comes in (a value that is no number, a text of any length, a size). |
| `Vst3State.h` | A VST3's state as its format's own preset file, a `.vstpreset`, as the song keeps it, and as JUCE's host of VST3s takes it: what the helper gives it is written again by JUCE's writer, or nothing where its XML would be read past its end (`getVst3StateToGive()`; JUCE workaround W71). |

## client/

Phazite's side.

| File | What it holds |
|---|---|
| `Helper.h` | A helper process, started with the name of a pipe of Phazite's, its requests answered within a time limit (or sent without waiting, their answers taken as they come), watched by a thread of its own, which is told of its end the moment it comes. |
| `HelperProcess.h` | A helper's process as Phazite starts and holds it: started with its arguments, its output going nowhere, held by its handle (Windows) or a pidfd (Linux) so that a wait ends as it ends or as another thread wakes it, ended, and reaped once; on Windows in a job that ends it as Phazite ends, before it runs. One file for each operating system (`HelperProcess_windows.cpp`, `HelperProcess_linux.cpp`). |
| `RemoteInstance.h` | A plug-in instance in a helper: what Phazite asks of it, each asked without waiting and read from its answer as it comes. |
