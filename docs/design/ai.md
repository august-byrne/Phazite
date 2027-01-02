# AI and generative features

*Design section 16.*

Phazite's generative features are to be suggestions made from what the project holds (its key, tempo, chords,
melody and sections), which the user hears, accepts and then owns. The [sound generator](sound-generator.md) is the
first; chord suggestions are planned for after v1.

What is built lets a model the user chooses read and change the song through Phazite's commands, in two ways, both off
until the user sets them up:

- the **AI Assistant** (2026-12-24): a conversation in the left panel with a model on the user's computer, or with a
  provider's, on the user's own API key;
- **AI Control** (2026-12-23): a server on the computer's own address that the user's own AI app connects to.

Every change either makes lands on a branch of its own, which the user keeps or throws away with the versions. Phazite
has no model of its own.

**Models that hear** are apart from both. They are other people's trained models,
each for one feature, that Phazite downloads when the user asks and runs itself on the user's computer. Nobody talks to them,
and they change nothing by themselves. The first is Basic Pitch, which hears notes: for Convert to MIDI and Detect Chords.

## Status

| Feature | State | Note |
| --- | --- | --- |
| Chord suggestions: next chord, fill a section, replace, fit my melody | Planned | After v1 ([roadmap](../roadmap.md#after-10), "Chord suggestions") |
| Sound generator | Built | [sound-generator.md](sound-generator.md) |
| A record in the project of what each generative feature made | Built | For the sound generator: each sound's recipe is in its own file, so it goes wherever the file is copied |
| AI Assistant: a conversation inside Phazite with a model of the user's choice, which runs Phazite's commands | Built | The left panel; Settings > AI Assistant; off until a provider is chosen |
| API keys kept in the system's store for passwords | Built | [privacy-licences.md](privacy-licences.md) |
| AI Control: the user's own AI app runs Phazite's commands through MCP | Built | Settings > AI Control; off until turned on |
| An AI's changes on a branch of their own, with who made each version | Built | [versions.md](versions.md) |
| Commands with parameters and results, the AI's tools | Built | [commands-keys-help.md](commands-keys-help.md) |
| Models that hear: downloaded when asked, run by Phazite on this computer | Built | [Models that hear](#models-that-hear) |
| Audio-to-MIDI: Convert to MIDI | Built | [Audio to MIDI](#audio-to-midi) |
| Detect Chords in an audio clip | Built | [Audio to MIDI](#audio-to-midi) |
| Automatic tags and "find similar" for the user's samples | Planned | After v1 (item 10; [browser.md](browser.md)) |
| Sound generation by a trained model of Phazite's own | Planned | After v1 (item 9) |
| A reference track's structure shown against the song's outline | Planned | No roadmap step |
| Text-to-song generation | Declined | Phazite assists; it doesn't write the song |
| Stem separation | Declined | Many tools already do it |

## Principles

1. **Useful because it is in a project.** Each feature reads the project's context: key, tempo, chords, melody,
   sections and outline style, the sounds already used, and the user's past choices.
2. **Assistive.** The user gets suggestions to hear and accept, owns the result and can edit it.
3. **Local first and opt-in.** Everything runs on the user's machine. Nothing leaves it unless the user chooses a
   cloud model themselves ([privacy-licences.md](privacy-licences.md)).
4. **Licence-clean.** Only models and data whose licences fit the AGPL.
5. **Transparent.** A suggestion says why it was made. The project records which generative feature made what
   (generator, version, seed), so that results can be reproduced and users can label their work accurately.

The first engines are algorithmic: the chord engine built on music theory, the sound generator on synthesis and
evolution. Trained models can come later, behind the same interface.

## Chord suggestions, as intended

**What it suggests:**

- **Next chord:** after any chord on the chord lane, four to six suggestions grouped as safe, colourful or
  surprising.
- **Fill a section:** three to five whole progressions for the selected section, suited to its role (verse, chorus,
  drop) and the outline's style.
- **Replace:** other chords for a selected one: substitutions, borrowed chords, and inversions for a smoother bass
  line.
- **Fit my melody:** chords that hold the melody's notes on strong beats, for a selected MIDI clip.

**How it presents them:**

- A slider from safe to adventurous sets how far suggestions stray.
- Every suggestion says why it was made: "contains your melody's C and E on beats 1 and 3", "borrowed from the
  parallel minor".
- A suggestion is heard in place, applied with one click, and is one undo step.

**The engine** scores candidate chords by how well they fit the melody, smooth voice leading, harmonic function and
cadences, the section's role, and weights for each outline's style. It is instant, explains itself, works offline
and needs no training data. It also learns the user's taste, on their machine, from the suggestions they accept.

**What exists that it would build on:** the chord lane, its numerals and keys, and the list of chords a key offers
at a place (`getChordChoices()`), which is the key's own chords and common ones from outside it, in a fixed order,
not a suggestion ([chords.md](chords.md)); and sections with their roles, from the outlines
([getting-started.md](getting-started.md)).

## AI Assistant

A conversation about the open song, in the left panel beside the browser, the project and the versions (the activity
bar's speech bubble, View > AI Assistant). The user writes what they want; the model answers and calls Phazite's
commands, each shown as a line of the conversation with its command's name, and why it failed where it did.

**Whose model.** Settings > AI Assistant, which the panel's own gear and **Choose a Model...** open:

| Provider | Where it runs | Needs |
| --- | --- | --- |
| None | | Nothing: the assistant is off, and this is what a new user has |
| Ollama, LM Studio | This computer | The program running, with a model downloaded there |
| Claude, OpenAI, Google Gemini | The provider's servers | The user's own API key; **Get a Key** opens the provider's page |
| Another server | Its address | An address that takes OpenAI's chat completions; a key if it asks for one; the model's name, typed, if it doesn't list its models |

The models come from the provider's own list, asked for as the provider or its key is given and as the setting's row
comes into view, never merely because Settings opened. The panel, as it comes into view, asks only Ollama or LM Studio,
whose models come and go, or where no model is chosen yet. The first list also shows whether the key is good.

**What Leaves This Computer** says it in words for the choice made: nothing (Ollama's own models); nothing from Phazite,
but perhaps from the program on this computer that it talks to (LM Studio or a server of the user's own can use a model
on another computer, and Phazite can't tell); or to whom the messages and what the model reads of the song go. The
panel's model button says the same under the pointer.

**The key** is kept in Windows' Credential Manager, or in a file only the user's account can read on Linux, each
provider's apart; it is never shown again, and goes to that provider alone
([privacy-licences.md](privacy-licences.md)). Another server's goes with its address: a new address drops it, and while
the address in the settings is one Phazite can't take, no key is saved, since the server before it is still in use.

**An answer** is read as it is written, on a thread of its own, and shown at most every 50 ms, however fast its pieces
come. Its calls run one after another on the message thread by the rules below. The results go back to the model until it
calls nothing more, at most 60 times for one message, so that a model going in circles ends. A provider's model gets the
full set of tools, one on the user's computer or on another server the small one. **Stop** ends the answer: nothing more
is asked or changed, and what was changed is saved as a version on the assistant's branch. Turning the assistant off,
choosing another provider or server, and removing or replacing the key end it the same way, so that nothing more goes
where the user no longer wants it; so does choosing one of Ollama's models on this computer while one on its maker's
servers answers. Any other model of the same provider answers from the next message on. A failure says what went wrong
and what to do, with **Try Again** where trying helps.

**The conversation** is about the open project and is kept in memory alone: another project, New Conversation or closing
Phazite forgets it. Not kept in the project, as projects are shared and a conversation is private.

**The keys.** Showing the panel gives its message field no focus, so Space still plays, as with every view; a click in
the field does. Enter sends, Shift+Enter starts a line.

**With Claude,** whichever of its models is chosen, Phazite turns on the API's own fallback: where the model's safety
check declines a request, the API answers it with another Claude model rather than leave the user with a refusal.

## AI Control

An AI app the user chooses controls Phazite through the Model Context Protocol: LM Studio with a local model, Claude
Code, or any client that connects to an MCP server over HTTP. Phazite serves its commands to it as tools; the app's
model decides what to call. The user's guide says how to connect one ([AI Control](../guide/ai-control.md)).

**Turning it on.** Settings > AI Control has the switch (off until the user turns it on), the tool set, the port
(4830) and how it stands, with Copy Setup (the client's configuration: the address and the token) and New Token. The
token is kept in a file of its own in the app's data folder, never in the settings.

**The server.** Streamable HTTP (MCP revisions 2025-11-25, 2025-06-18 and 2025-03-26) on 127.0.0.1 alone, Phazite's own
on JUCE's sockets, with no library of HTTP or JSON. It refuses a request without the token, and any whose Host or Origin
isn't 127.0.0.1 at its port, so no web page reaches it, nor a program that took `::1` (`localhost`). Each refusal closes
its connection; a head not whole within 5 seconds is closed however its bytes trickle; at most 8 connections, the
oldest unchecked one closed to make room; a new port makes a new token, so a program that held the old port while
Phazite was off caught nothing that opens it. Why so strict: it is the first time Phazite listens on a port, and any
program on the computer, and any page in its browser, can reach a port on 127.0.0.1
([privacy-licences.md](privacy-licences.md)).

## What an AI can do, and where it goes

The same for the AI Assistant's model and for an app through AI Control.

**Two tool sets.** Local models choose worse from long lists of tools, so the small set has 37 and the full one 57. The
small set reads the song (its tracks, devices, parameters, presets, clips, notes, a drum sampler's pads, sections,
chords and what the user has selected), makes the everyday changes (tracks, devices, presets, clips, notes, sections,
the tempo and the key), plays and stops, makes drum sounds ([sound-generator.md](sound-generator.md)), and undoes the
AI's own steps. The full set adds what a larger model can plan with: solo, moving, copying and grouping tracks,
containers, splitting, trimming and renaming clips, how an audio clip plays, sections moved, copied and laid out, the
loop, and the two that check the mix (below). AI Control's setting chooses; changing it ends every session, so clients
list the tools again.

**By ID, never by selection.** Every tool names what it acts on, as whole numbers, and none reads or moves the user's
selection but the one that reports it. The commands people run act on what is selected; an AI using those would have to
select first, two calls for one, and would take the selection from under the user's hands.

**What the tools say.** Times in beats from the song's start (notes' from their clip's start); volumes in decibels and
pans from -1 to 1. Each tool's parameters are a JSON Schema with their ranges, and a call outside them is refused with
the argument's path (`notes[3].pitch`) and why, which a model can act on. A command's refusal is the tool's error, never
the protocol's.

**Checking the mix.** `mix_start_check` starts [Check Mix](mixer.md#check-mix) and answers at once, and `mix_get_check`
reads its progress and then its results: each problem's kind, its words, tracks by ID, bars, why it might matter and
whether the user dismissed it. Two tools rather than one, as the check of a long song takes longer than a call waits for
its answer. Neither changes the song, so neither needs a branch, and both are in the full set alone. An app is told that
`mix_get_check` only reads, but not that `mix_start_check` does, as a check shows its progress over the window and holds
it. A check is refused after the user's **Stop**, while the song plays, as it would stop it under the user, while it
records or renders, and while the user is in the middle of an edit.

**One undo step each.** Every change the AI makes is one undo step named for its command, which Undo takes back as it
takes back the user's; muting and solo are none, as they never are in Phazite. The AI takes back its own latest steps
with `ai_undo`, and never one of the user's: where the user changed the song after it, it can't. A change asked while
the user drags (a gesture) or tries something (a trial) is tried again every 50 ms until it ends, up to 30 seconds,
rather than join the user's step and go with its Escape; so is one that meets the plug-ins' states awaited or a version
being saved. Nothing else is tried again: a refusal goes back at once, in words the model can act on. An AI's calls run
in order, its reads behind a change it is waiting on; one that has waited 90 seconds in all is refused rather than run
late (the server gives up on its answer at 2 minutes), and a close or a quit begun refuses every call waiting.

**On a branch of its own.** The owner's rule: an AI never writes to the branch the user was on. Reading, playing and
making drum sounds make no branch. Its first change saves a version of the song on the current branch if the song has
changes (so that the user's own work is a version of its own, which names no AI), then makes a branch named for the AI
and the time ("LM Studio 14:32") and goes on there. The window isn't held while that version is written, so what the
user changes meanwhile is saved again on their branch, and a drag they began is waited for, before the branch is made:
nothing of the user's goes onto the AI's branch, and the user isn't stopped for the AI. The test is the history's own
count of every change, values set by hand and a plug-in's own settings included; a song that keeps changing for 30
seconds refuses the AI's change rather than fill the user's branch with versions. While the user is merging branches,
the AI's first change is refused at once: saving the merge is the user's, and a version saved for the AI would save it.
The project must be saved, as its versions hold the branch, and saving asks where, which an AI can't answer. Edits the
user makes on the AI's branch meanwhile go there too, as on any branch.

**An edit belongs to the AI and its branch, not to a connection.** Apps connect again as they please, some for every
chat, so an app is known by its name, and the assistant by its provider and model. Its edit *rests* once the assistant's
answer ends, the app ends its session or asks nothing for 5 minutes, or the user stops it: a version of its changes is
saved on its branch, its note listing their steps. Its next change goes on there while the song is still on that branch,
and begins another branch where the user has gone elsewhere. In the middle of its work the user's switch to another
branch refuses its changes, and the AI never moves the user back; if its branch was deleted, or merged into the one the
user is on, it begins another. One AI edits at a time, since the song is on one branch at a time.

**The transport bar** says which AI is editing, with **Stop**, where Phazite already says the song isn't the user's own
Now (a version open, A/B), in sight in every view.

**Stop,** there or as Stop AI Editing, rests the edit after the change it has under way, and holds every AI app: none
changes or plays the song, or makes sounds, even one that connects again or in another project, until the user presses
**Continue**, which stands in Stop's place meanwhile. Reading still works, so the app can say what happened. A held app
can't undo the user's decision by connecting again, which is why Stop is of the apps and not of a session. The
assistant's model is stopped for that answer alone, as its next one comes only when the user writes again.

The user then has what the versions already offer: the changes by track, A/B against the version before, any version
open live, Merge Branch to keep it and Delete Branch to throw it away.

**Who made what** (principle 5): a version the AI's changes made names the AI and its version as it introduced itself
("Made by LM Studio 0.3.31"; for the assistant, its model), in its record (`madeBy`,
[versions-format.md](../versions-format.md)) and its tooltip in the history. What a client calls itself comes from the
network, so its name and its version are each made one line of at most 100 characters, without control or format
characters, as a typed branch name is.

**Nothing on the audio thread.** Every call runs on the message thread as a command, as a menu's does; the server's and
the assistant's threads only read and write the network.

## Models that hear

Not to be taken for the model that the AI Assistant or an AI app talks to, which is the user's to choose and to run.

- **None ships with Phazite.** Each is a download the user asks for, from a window that first shows its size, its licence
  with the whole text, and what it was trained on; Settings > Models lists them all and removes one. So nobody carries a
  model they don't use, and a model whose licence doesn't fit the AGPL can still be offered: it needs the user's Accept
  first. So does Basic Pitch, for what it was trained on ([below](#audio-to-midi)).
- **Byte for byte the file Phazite was built to expect:** its address is pinned to a commit, and its size and SHA-256 are
  checked as it arrives and each time it is used, since a model comes from outside.
- **By Phazite's own code.** A model's network is written out in C++, and its file gives only the numbers it learned. No
  library that runs models ships with Phazite ([Decisions](#decisions) says why).
- **On the processor, in the background:** one low-priority thread does one piece of work at a time, so that the song keeps
  playing, and the network refuses to run on Phazite's own audio threads. No graphics card is needed, or used, as that would
  ask for a library per maker.

## Audio to MIDI

Both are commands for one selected audio clip, in its right-click menu. They listen to the clip as it plays in the song
(stretched, pitched, reversed), before its gain and fades, which change how loud the notes are and not which.

- **Convert to MIDI...** asks three things: **Sensitivity**, the **Shortest note** and **Pitch bends**. The notes go into
  a MIDI clip on a new track under the clip's, in the same place, selected, as one undo step. The audio stays: the two are
  for comparing, so the track has a Synth, and the notes can be heard at once.
- **Sensitivity is one control,** though Basic Pitch has two thresholds, how sure a note's start must be and how sure its
  sound. One question ("more notes, or fewer wrong ones?") can be answered by ear, and two that move the same thing can't.
  50 % is Basic Pitch's own pair.
- **Pitch bends are off at first.** The model hears pitch in thirds of a semitone, so a steady note wavers. On, they are
  written as the clip's pitch bend, two semitones either way, for notes that sound alone: a MIDI channel bends all its
  notes at once. What is lost: bends beyond that, and every bend within a chord.
- **Detect Chords** asks nothing. It names a chord for each bar, or for its halves or beats where those are clearly other
  chords, from how long and how loudly each note sounds and which is lowest, by plain rules (`ChordDetection.cpp` gives
  each number's why). The chords go into the chord lane over the clip, in place of those there, as one undo step, written
  in the lane's key, which it doesn't change.
- **The model's window comes first where the model isn't downloaded,** and the work goes on by itself once it is.
- **While it listens the window is held,** as for Normalize: a progress window after a second, with Cancel, which leaves
  the song as it was. If the clip changed meanwhile, nothing is written and Phazite says so.
- **Neither is a tool an AI can call yet,** the AI Assistant's model or an app's: each may need a download only
  the user can agree to.

**What Basic Pitch was trained on.** Its code and model file are Apache-2.0. Its paper
([arXiv 2203.09893](https://arxiv.org/abs/2203.09893)) names five public collections and says nothing of their terms,
which were looked up on 2026-12-24:

| Collection | Terms |
| --- | --- |
| GuitarSet | CC BY 4.0 |
| Slakh2100 | CC BY 4.0 |
| MAESTRO | CC BY-NC-SA 4.0: no commercial use |
| MedleyDB (its pitch part) | Research, no commercial use |
| iKala | Not found: its site is gone |

Spotify's README says the released model was improved beyond the paper, so the file may have learned from other data too.
The model's own licence fits the AGPL, but the terms of part of its data don't. **So Basic Pitch is an optional download
that each user accepts first, in a window that says what it was trained on, and it is never bundled** (the owner, 2026-12-24).

## Decisions

- **Assistance, not generation of whole songs.** Text-to-song is out of scope.
- **No stem separation:** other tools do it, and the model looked at for it, Demucs, comes without a clear licence
  (declined by the owner, 2026-12-24): its author writes that the trained model's isn't clear and that they can't grant one
  ([its README](https://github.com/adefossez/demucs#license)). A model with a clear licence would reopen it.
- **Algorithmic engines first.** A trained model is used only if the model, or the data to train one, has a licence
  that fits the AGPL. None suitable was found for drum sounds, and no chord dataset both large enough and suitably
  licensed; the candidates looked at are in the archived design document. A model under a licence that doesn't fit
  could at most be an optional download that each user accepts separately, never bundled. Basic Pitch is such a
  download, because of its data ([above](#audio-to-midi)).
- **Other people's models, downloaded when the user asks** and run on this computer (the owner, 2026-12-25), for features
  about sound that rules can't do, as hearing notes. Phazite still ships none, and a chat model stays the user's own.
- **Phazite runs Basic Pitch itself, without ONNX Runtime** (the owner, 2026-12-24).
  The network is small, some 36,000 numbers, and a few hundred lines of C++ work it out. Microsoft's library, which the
  first draft used, would have put a file of 20 MB beside the app, reported its use to Microsoft unless told not to, failed
  on Windows PCs without the Visual C++ runtime, and brought in parts under licences that aren't on Phazite's list. Whether it
  comes back for a later feature, with a model too large to write out, is open; Phazite would then build it itself, without
  the reporting.
- **Local and opt-in:** no feature sends anything off the machine by itself.
- **What was generated is recorded in the project.**
- **After v1,** not in it; but AI Control and the AI Assistant, which the owner asked for on 2026-12-23 and 2026-12-24,
  and the sound generator, audio-to-MIDI and a check of the mix, on 2026-12-25 ([decisions.md](decisions.md)).
- **The user's model, not Phazite's.** Phazite ships no model, has no servers of its own and takes no payment: the user
  picks the model, on their computer or a provider's with their own key, and Phazite talks to that provider directly.
- **Both ways in.** AI Control alone asked the user for a second app before anything worked. The assistant needs none
  (the owner, 2026-12-24), and AI Control stays for people who already work in an AI app.
- **Stop holds until the user says Continue,** rather than end one connection, which an app gets round by connecting
  again.
- **Tools act by ID,** never on the user's selection.
- **An AI's changes go on a branch of their own,** never the user's, and the AI never moves the user: the versions
  already compare, hear, keep and throw away a branch.

## Not built

Everything on this page but the AI Assistant, AI Control, and the models that hear with what they do: the sound generator
is Planned before v1, the rest after it, but text-to-song generation and stem separation, which are Declined. Of what an
AI can do: writing the chord lane, automation, sends, modulation, tempo changes along the song and time signatures;
exporting; and hearing the song (its loudness, its spectrum). Of the assistant: pictures and files in a message, and
conversations kept. Of AI Control: MCP's revision of 2026-07-28 and its notifications of a changed tool list.

## In the code

- `src/model/commands/CommandValue.h`: the values commands take and give back, and JSON read within limits and
  written; `CommandRegistry.h`: `invoke()` with arguments, `invokeNow()`, `checkArguments()`, and each command's
  parameters and tool set (`Command::assistant`).
- `src/model/scripting/`: the script's commands (`ScriptCommands.h`), its reads and changes (`internal/`), and the AI's
  edits on a branch of their own (`AssistantEdits.h`, with its client and state as plain values in `AssistantClient.h`;
  Stop AI Editing, `ai.stopEditing`, and Let AI Apps Continue, `ai.letContinue`).
- `src/services/HttpServer.h`, `McpServer.h`, `AiTools.h`, `AiControl.h`: the server, MCP, the tools made from the
  commands, and AI Control as the app owns it, following its settings (`Settings.h`).
- `src/services/AssistantChat.h`, `ChatSetup.h`, `ChatFormats.h`, `ChatExchange.h`, `SecretStore.h`: the assistant's
  conversation, the model and the key it uses, each provider's requests and answers as pure functions, the one place
  that sends them (over a plain socket on a Linux without libcurl, its answers read by `HttpAnswerReader.h`), and where
  the keys are kept.
- `src/ui/shell/AssistantView.h` (the panel), `AssistantSettings.h` (its settings' rows), `SettingsPanel.cpp` (both
  groups), `TopBar.h` (the AI editing, Stop and Continue); `src/app/Main.cpp` wires AI Control's calls to the AI's
  edits.
- The models that hear: `src/services/ModelStore.h` (the models, their downloads), `ModelRunner.h` (the thread their work is
  done on), `src/ui/shell/ModelPanel.h` (a model's window; its row in the settings is `SettingsPanel.cpp`'s). Tests:
  `tests/ModelStoreTests.cpp`, `ModelRunnerTests.cpp`.
- Audio to MIDI: `src/services/AudioToMidi.h` (Convert to MIDI and Detect Chords), `BasicPitch.h` (runs the model over a
  sound), `BasicPitchNetwork.h` (works its network out), `BasicPitchNotes.h` (makes notes of what it hears);
  `src/model/arrangement/ClipAudio.h` (what a clip plays, for any model), `HeardNotes.h` (the notes and chords put into the
  song), `src/model/chords/ChordDetection.h`; `src/ui/shell/AudioToMidiPanel.h`. Tests: `tests/AudioToMidiTests.cpp`,
  `BasicPitchNetworkTests.cpp`, `BasicPitchNotesTests.cpp`, `ChordDetectionTests.cpp`, `ClipAudioTests.cpp`,
  `HeardNotesTests.cpp`.
- Tests: `tests/CommandValueTests.cpp`, `ScriptCommandTests.cpp`, `HttpServerTests.cpp`, `McpServerTests.cpp`,
  `ScriptEditTests.cpp`, `AiToolsTests.cpp`, `AiControlTests.cpp`, `AssistantEditsTests.cpp`, `ChatFormatsTests.cpp`,
  `HttpAnswerTests.cpp`, `ChatSetupTests.cpp`, `AssistantChatTests.cpp`, `AssistantViewTests.cpp` (against a model server
  of the tests' own, `ChatServer.h`), the fuzzer's cases in `FuzzTests.cpp`, and the tool lists' goldens in
  `tests/golden/ai/`.
