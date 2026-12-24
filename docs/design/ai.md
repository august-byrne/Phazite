# AI and generative features

*Design section 16.*

Phazite's generative features are to be suggestions made from what the project holds (its key, tempo, chords,
melody and sections), which the user hears, accepts and then owns. None of them is built: the first two, chord
suggestions and the [sound generator](sound-generator.md), are planned for after v1.

What is built is **AI Control** (2026-12-23): the user's own AI app (a local model in LM Studio, or any MCP client)
reads and changes the song through Phazite's commands, over a server on the computer's own address that is off until
the user turns it on, and every change it makes lands on a branch of its own, which the user keeps or throws away with
the versions. Phazite has no model of its own and sends nothing anywhere.

## Status

| Feature | State | Note |
| --- | --- | --- |
| Chord suggestions: next chord, fill a section, replace, fit my melody | Planned | After v1 ([roadmap](../roadmap.md#after-10), "Chord suggestions") |
| Sound generator | Planned | After v1 ([sound-generator.md](sound-generator.md)) |
| A record in the project of what each generative feature made | Planned | With the first of them |
| AI Control: the user's own AI app runs Phazite's commands through MCP | Built | Settings > AI Control; off until turned on |
| An AI's changes on a branch of their own, with who made each version | Built | [versions.md](versions.md) |
| Commands with parameters and results, the AI's tools | Built | [commands-keys-help.md](commands-keys-help.md) |
| A chat panel inside Phazite | Planned | Not now (the owner, 2026-12-23) |
| Cloud keys kept by Phazite | Planned | Not now (the owner, 2026-12-23): the user's AI app keeps its own |
| Audio-to-MIDI | Planned | After v1 (item 10) |
| Automatic tags and "find similar" for the user's samples | Planned | After v1 (item 10; [browser.md](browser.md)) |
| Sound generation by a trained model of Phazite's own | Planned | After v1 (item 9) |
| A reference track's structure shown against the song's outline | Planned | No roadmap step |
| Text-to-song generation | Declined | Phazite assists; it doesn't write the song |
| Stem separation | Declined | Many tools already do it |

## Principles

1. **Useful because it is in a project.** Each feature reads the project's context: key, tempo, chords, melody,
   sections and outline style, the sounds already used, and the user's past choices.
2. **Assistive.** The user gets suggestions to hear and accept, owns the result and can edit it.
3. **Local first and opt-in.** Everything runs on the user's machine. Nothing leaves it unless the user later adds a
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

**Two tool sets.** Local models choose worse from long lists of tools, so the small set has 21 (the full one 56): reading the song, its
tracks, devices and parameters, clips, notes, sections, chords and the selection, and the first changes (tracks added,
renamed, muted, deleted and mixed; a device added and its parameters set; notes written; the tempo, the key, a section
added). The full set adds setting the selection and the commands people run that act on it (delete, duplicate, split,
fades, solo, grouping, the outlines, play and stop...), for a larger model. Commands that act on a selected time range
or selected notes are in neither yet: an AI can't select those, and a tool it can't use only lengthens the list.
Changing the set ends every session, so clients list the tools again.

**What the tools say.** Items by their IDs, as whole numbers; times in beats from the song's start (notes' from their
clip's start); volumes in decibels and pans from -1 to 1. Each tool's parameters are a JSON Schema with their ranges,
and a call outside them is refused with the argument's path (`notes[3].pitch`) and why, which a model can act on. A
command's refusal is the tool's error, never the protocol's.

**One undo step each.** Every change the AI makes is one undo step named for its command, which Undo takes back as it
takes back the user's; muting is none, as it never is in Phazite. A change asked while the user drags (a gesture) or
tries something (a trial) is tried again every 50 ms until it ends, up to 30 seconds, rather than join the user's step
and go with its Escape; so is one that meets the plug-ins' states awaited or a version being saved. Nothing else is
tried again: a refusal goes back to the app at once, in words its model can act on. A session's calls run in order,
its reads behind a change it is waiting on; one that has waited 90 seconds in all is refused rather than run late
(the server gives up on its answer at 2 minutes), and a close or a quit begun refuses every call waiting.

**On a branch of its own.** The owner's rule: an AI never writes to the branch the user was on. Its first change saves a
version of the song on the current branch if the song has changes (so that the user's own work is a version of its own,
which names no AI), then makes a branch named for the app and the time ("LM Studio 14:32") and goes on there. The
window isn't held while that version is written, so what the user changes meanwhile is saved again on their branch,
and a drag they began is waited for, before the branch is made: nothing of the user's goes onto the AI's branch, and
the user isn't stopped for the AI. The test is the history's own count of every change, values set by hand and a
plug-in's own settings included; a song that keeps changing for 30 seconds refuses the AI's change rather than fill
the user's branch with versions. While the user is merging branches, the AI's first change is refused at once: saving
the merge is the user's, and a version saved for the AI would save it. The transport bar says that
the app is editing, with Stop, where Phazite already says the song isn't the user's own Now (a version open, A/B), in
sight in every view. Its later changes run only while the song is on that branch: if the user switches away, they are
refused, and the AI never moves the user back. One AI edits at a time, since the song is on one branch at a time. The
project must be saved, as its versions hold the branch, and saving asks where, which an AI can't answer. Edits the
user makes on the AI's branch meanwhile go there too, as on any branch.

**Stop**, the transport bar's button or Stop AI Editing, refuses that session's changes from then on and saves a
version of the AI's changes on its branch, its note listing their steps: after the change it has under way, and, where
the user has gone to another branch, once the song is back on the AI's, as that version is never given up on while the
project is open. A new session edits on a new branch. A session
that ends (the client's own end, or AI Control turned off) does the same. The user then has what the versions already
offer: the changes by track, A/B against the version before, any version open live, Merge Branch to keep it and Delete
Branch to throw it away.

**Who made what** (principle 5): a version the AI's changes made names the app and its version as it introduced itself
("Made by LM Studio 0.3.31"), in its record (`madeBy`, [versions-format.md](../versions-format.md)) and its tooltip in
the history. What a client calls itself comes from the network, so its name and its version are each made one line of
at most 100 characters, without control or format characters, as a typed branch name is.

**Nothing on the audio thread.** Every call runs on the message thread as a command, as a menu's does; the server's
threads only read and write the network and wait for the message thread.

## Decisions

- **Assistance, not generation of whole songs.** Text-to-song is out of scope.
- **No stem separation:** other tools do it.
- **Algorithmic engines first.** A trained model is used only if the model, or the data to train one, has a licence
  that fits the AGPL. None suitable was found for drum sounds, and no chord dataset both large enough and suitably
  licensed; the candidates looked at are in the archived design document. A model under a licence that doesn't fit
  could at most be an optional download that each user accepts separately, never bundled.
- **Local and opt-in:** no feature sends anything off the machine by itself.
- **What was generated is recorded in the project.**
- **After v1,** not in it; but AI Control, which the owner asked for on 2026-12-23.
- **The user's AI, not Phazite's.** AI Control serves the user's own AI app through an open protocol rather than build a
  model or keep cloud keys in Phazite: the user picks the model, local or not, and Phazite sends nothing anywhere.
- **An AI's changes go on a branch of their own,** never the user's, and the AI never moves the user: the versions
  already compare, hear, keep and throw away a branch.

## Not built

Everything on this page but AI Control is Planned, after v1, but text-to-song generation and stem separation, which are
Declined. Of AI Control: a chat panel inside Phazite and cloud keys kept by Phazite (not now, the owner, 2026-12-23);
selecting a time range or notes, so that Insert Time, Remove Time and the transposes can be tools; and MCP's
notifications of a changed tool list.

## In the code

- `src/model/commands/CommandValue.h`: the values commands take and give back, and JSON read within limits and
  written; `CommandRegistry.h`: `invoke()` with arguments, `invokeNow()`, `checkArguments()`, and each command's
  parameters and tool set (`Command::assistant`).
- `src/model/scripting/`: the script's commands (`ScriptCommands.h`), its reads and changes (`internal/`), and the AI's
  edits on a branch of their own (`AssistantEdits.h`, with its client and state as plain values in `AssistantClient.h`,
  and Stop AI Editing, `ai.stopEditing`).
- `src/services/HttpServer.h`, `McpServer.h`, `AiTools.h`, `AiControl.h`: the server, MCP, the tools made from the
  commands, and AI Control as the app owns it, following its settings (`Settings.h`).
- `src/ui/shell/SettingsPanel.cpp` (the AI Control group), `TopBar.h` (the AI editing, and Stop); `src/app/Main.cpp`
  wires AI Control's calls to the AI's edits.
- Tests: `tests/CommandValueTests.cpp`, `ScriptCommandTests.cpp`, `HttpServerTests.cpp`, `McpServerTests.cpp`,
  `AiToolsTests.cpp`, `AiControlTests.cpp`, `AssistantEditsTests.cpp`, the fuzzer's cases in `FuzzTests.cpp`, and the
  tool lists' goldens in `tests/golden/ai/`.
