# Draft: a hosted plug-in's instance is a class of Phazite's own (branch structure/10-plugin-class)

**Drafted, not built.** Nothing here was ever compiled, linked or run, the tests included. What was run on the tree of
each commit is `sh tools/format.sh --changed` and `sh tools/check-architecture.sh`, where every count equals its budget.
The branch starts at `6566d595`.

## What is drafted

`SandboxedInstance` (`src/model/plugins/internal/SandboxedInstance.h`) is a plug-in hosted in a helper, as the song has it.
It was a `juce::AudioPluginInstance`, though Phazite's engine plays the plug-in's channel itself (`SandboxedProcessor`).
It is a class of its own now, with what its users ask of it. `juce::PluginDescription` stays, which the scanner and the
presets use too. The helper (`src/host/`) hosts the plug-ins themselves, as JUCE's class, and is as it was.

| Commit | What it does |
| --- | --- |
| A hosted plug-in's parameters are values of Phazite's own, not parameters of JUCE's | `SandboxedInstance::Parameter` is a private struct of atomics: the value now, and one kept for the next block. |
| The test of a helper that goes under a block plays it as a render does, not through JUCE's processBlock() | The one caller of `processBlock()`, a test, plays its block through `SandboxedProcessor`. It checks what it did, and that the render is told it failed. |
| SandboxedInstance is a class of Phazite's own, no longer a juce::AudioPluginInstance | The base goes, with what was there for it alone. |
| A render waits for a plug-in's block with no limit to pass, as nothing else waits for one so now | `waitForAnswer()` had a limit for `processBlock()`. |
| A hosted plug-in's programs and state are asked for in Phazite's own terms, not in those of JUCE's class | `getPrograms()`, `getProgram()`, `setProgram()`, `setState()`. |

Nothing is only moved, so there are no scripts.

What stands for each part of JUCE's class:

| JUCE's | Who used it | Now |
| --- | --- | --- |
| A parameter's value | The instance itself, one test | `getParameterValue()`, `setParameterValue()` |
| A parameter's ID, name, label, steps, default and texts | One test (`isBoolean()`) | `getParameterInfos()`, `describeValue()`, `readValue()`, which the model used already |
| The listeners of the processor and of its parameters | None | `onParameterChanged` and the functions after it, which the model used already |
| `processBlock()`, with the buses and the play head it read | One test | `SandboxedProcessor` |
| `prepareToPlay()` | `SandboxedProcessor` | The same name, a function of the class |
| `getLatencySamples()` | Two tests | `getRemote().getLatencySamples()`, which the engine read already |
| `getTailLengthSeconds()` | `SandboxedProcessor` | `getRemote().getInfo().tailSeconds` |
| `getNumPrograms()`, `getProgramName()`, `getCurrentProgram()`, `setCurrentProgram()` | `PluginInstances`, tests | `getPrograms()`, `getProgram()`, `setProgram()` |
| `setStateInformation()` | `PluginInstances`, tests | `setState()` |
| `getStateInformation()`, which waited for the plug-in | Tests | `askState()` and `takeAskedState()`, `getLastState()`, or `getRemote().getState()` |
| The editor, the callback lock, `getName()`, `fillInPluginDescription()`, `acceptsMidi()` | None | Gone |

These were followed one by one in the old code and in this, and stay as they were:

- when a change is told and on which thread: values, gestures, latency, state, programs, a helper lost;
- what counts as an unsaved change, and the states asked for without waiting;
- a helper that goes, and a reload while the song plays;
- the channel's rates, live and in a render;
- what the thread that plays reads of the instance: atomics alone, with no lock and nothing allocated.

These differ:

- As an instance goes, its parameters go before the helper's instance, where JUCE's base let them go after it. The listener
  is taken off before both, so nothing reads them by then.
- In a Debug build JUCE asserted that no gesture is open as a processor goes. Nothing does now. Its other check, that no
  parameter's ID comes twice, is an assertion in the constructor.
- A plug-in without programs has none, where JUCE's class had to say one. The song stores no program for either.

## What `src/model/plugins/` still uses of `juce_audio_processors`

JUCE 9's `juce_audio_processors_headless` depends on `juce_audio_basics` and `juce_events` alone. `phazite_core` links it
already, as `juce_audio_processors` depends on it. No include is changed here.

| Use | Where | In the headless module |
| --- | --- | --- |
| `PluginDescription` | `SandboxedInstance`, `PluginInstances`, `PluginHost`, `PluginFiles.cpp` | Yes |
| `AudioPluginFormatManager` | `PluginHost` (`getFormats()`, and `doesPluginStillExist()` as one fails to open), `PluginFiles.cpp` | Yes |
| `AudioPluginFormat` | `PluginFiles.cpp`: the format named "VST3", which the scanner is given | Yes |
| `addDefaultFormatsToManager()` | `PluginHost`'s constructor | No, but it has `addHeadlessDefaultFormatsToManager()`. Its VST3 format has the same name and finds, describes and checks files the same: JUCE's other one derives from it and changes only how an instance is made, which Phazite's own process never does. |
| `KnownPluginList`, with its `CustomScanner` | `PluginHost` (`getKnownPlugins()`, and as its change listener), `PluginFiles.cpp` | No. Its header names `PopupMenu`, and its module depends on `juce_gui_extra`. |

So `SandboxedInstance.h` and `PluginInstances` need the headless module alone, and `KnownPluginList` is what keeps the
whole one in this folder. Outside it, `src/model/engine/PluginScanner.cpp` and `src/model/mixer/Mixer.cpp` use the list
too, and so does the app: its window of plug-ins is JUCE's `PluginListComponent`, which takes the list and the formats
(`src/app/MainWindow.cpp`). `src/model/mixer/DeviceType.h` includes the module for `PluginDescription` alone.

## What is missing

- The includes of the headless module, left to the branch that links each layer to its own modules.
- Nothing in `src/` reads these of what the helper tells any more, only tests: `PluginInfo::isInstrument` and
  `numInputChannels`, and `ParameterInfo::label`. Three more had no reader there before either: `PluginInfo::name` and
  `numOutputChannels`, and the list of parameters in the `ParametersChanged` notice. To take them out is to change the
  helper's messages.

## Where the first errors are likeliest

- `parameters (remote->getInfo().parameters.size())`, in the constructor: a `std::vector` of structs that hold atomics,
  which can be neither copied nor moved. It is made with its count and never resized, as `tests/LockFreeTests.cpp` makes
  vectors of atomics.
- `~SandboxedInstance() override`: it overrides the destructors of three private bases.
- A use of a JUCE member that the searches missed. The second table says what stands for it.
- Two tests that check in a new way: "A render's block notices at once that the helper playing it has gone, rather than
  wait on for its answer" plays the block on a thread of its own, and expects it to end within half of the tests' hang
  limit, with `hasFailedInRender()`; if it doesn't, look at `SandboxedInstance::helperLost()` first, which ends the wait.
  "A plug-in that crashes in its helper leaves Phazite playing..." expects a crashed instance to have no answer to wait
  for (`takeAskedState()`).

No golden file should change: nothing saved, played or registered does.

## Open choices

| Choice | The draft takes | Else |
| --- | --- | --- |
| The class's name and its file's | As they were | A name for what it is to the song, such as `HostedPlugin` |
| A parameter | A private value. The rest of it is asked for by its place. | A public class of a parameter, handed out as JUCE's was |
| A value set by hand on another thread than the message thread | Kept for the next block, as it was, though a test alone sets one so | The message thread alone, with an assertion |
| `prepareToPlay()` | The name kept, beside `prepareToRender()` | `prepareToPlayLive()` |
| The programs | Names of Phazite's own | JUCE's names, which leaves more lines of the tests as they were |
| A state read by a test | From the helper's instance, or the state it last had | A read that waits kept in the class for the tests |
| `RemoteInstance::getState (int)` | Kept, though the tests alone call it | Moved to the tests' helpers |
| `waitForAnswer()` | No limit, and a render's flag by reference | The limit and its `hung` answer kept, with no user |
| A gesture open as an instance goes | Not asserted | An assertion in the destructor |

## How it meets the `ai/` branches

Read at `ai/control` 4f1c79bd; `ai/models` fefbc53a, `ai/stems` 57f424a4, `ai/sounds` e83fa252 and `ai/mix-check` d666e2cc,
which are built on it; and `ai/amp` 7bb6fb56.

- None changes `src/model/plugins/`, `src/sandbox/`, `src/host/` or a test changed here, and none adds a use of what went.
  `src/model/scripting/ScriptReads.cpp`, on all but `ai/amp`, asks an instance for `getParameterInfos()`, which stays.
- `src/model/README.md`: each changes other rows than the one changed here, so git should merge them by itself.
- `docs/README.md`: the lines about this folder are `ai/amp`'s, word for word. `ai/models`, `ai/stems` and `ai/mix-check`
  have others at the same place, and `ai/sounds` at another. Keep one.

## To begin with

From the repository's root, on Windows. The tests of the change first:

```
git submodule update --init --recursive --depth 1
cmake --preset windows-debug
cmake --build --preset windows-debug --target phazite_tests
ctest --preset windows-debug -R "SandboxedPluginTests|Vst3PluginTests|DeviceStatesTests|SongValuesDeviceStoreTests"
```

Then the others that play plug-ins in helpers, the real-time audit and the golden tests:

```
ctest --preset windows-debug -R "SandboxTests|PluginParametersTests|PluginWindowTests|PlaybackTests|RenderAheadTests"
build\windows-debug\phazite_tests_artefacts\Debug\phazite_tests.exe --test-suite=realtime-audit
build\windows-debug\phazite_tests_artefacts\Debug\phazite_tests.exe --test-suite=golden
```

Then everything:

```
cmake --build --preset windows-debug
ctest --preset windows-debug
```

## Reviewed by reading

One reviewer read the whole difference on 2026-12-24, commit by commit, with every use of an instance in `src/`, `tests/`
and `tools/`, against JUCE 9.0.5's sources. It is still drafted, not built. Fixed:

- The test of a helper that goes under a render's block played it on the tests' own thread, where the wait has no limit. A
  wait that missed the helper's going, which the test is there to catch, would have hung the test program. The block plays
  on a thread of its own now, and one that lasts too long is cancelled and fails the test.
- The header and a test said that a render sets a plug-in's values on its own thread. It sets them on the message thread,
  as everything in `src/` does.

Found and left, as the base has it too: after a crash, a reload opens the plug-in's file as it is on disk by then. Where an
update changed its parameters, the instance takes the new list but keeps the places of the first (`replaceRemote()`), so a
control can show or set another parameter, or read past the list's end (`src/model/devices/Parameters.cpp`).

Nothing else was found: in what JUCE's class did unasked, in the values, the programs and the states, in a crash and a
reload, in what the thread that plays reads, in the order things are made and go, in the includes, or in the other tests.
Merged with each `ai/` branch by `git merge-tree`, which writes no branch (`ai/stems` at f6cc8ca2), this one adds a
conflict in `docs/README.md` alone.

What only a build can tell: whether it compiles with each compiler, each commit as well as the last, and whether the two
tests named above end as they should.
