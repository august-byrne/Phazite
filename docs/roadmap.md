# Phazite roadmap

Where Phazite is, and what comes next, in order. What is finished is listed in the [changelog](changelog.md), one line
a step; what a person is still asked to try is in the [hand checks](hand-checks.md); the bugs found and not fixed are in
[known-bugs.md](known-bugs.md), and what is wanted but not planned in the [backlog](backlog.md). The plan this page
replaced, with the full text of every finished step, is kept in the
[archive](archive/roadmap-2026-11-13.md).

- **Order:** the stages come one after another. Inside a stage the steps are in no fixed order.
- **Sizes:** S under a day, M one to three days, L about a week, XL several weeks. They order the work; they are not
  dates.
- **Numbers:** a step that had a number before keeps it (4.3, 4.4, 4.5, 4.10, A4), because its GitHub issue's title
  starts with that number, in its phase's milestone and on the
  [project board](https://github.com/users/august-byrne/projects/1). The steps that are new in this plan are numbered
  `S<stage>.<n>` and have no GitHub issue: a stage's open steps get theirs when work on the stage begins, after the
  stages before it are done (the owner, 2026-12-05), as a step's scope still moves until then. Stage 3's hand checks
  are followed in issue #7 until then, and the steps built ahead of their stage had none. S4.3 is stage 4's third step;
  4.3 is code signing.

## How a step is done

1. **Plan:** confirm the step's scope. If a decision changes, update the [design](design.md).
2. **Build:** follow `CLAUDE.md`: the architecture rules, the real-time rules, formatting, SPDX headers, licences.
3. **Test:** unit tests for the model, DSP tests for devices, and a test that fails before a fix and passes after it;
   `sh tools/check-architecture.sh` passes; the golden tests pass, or their files change on purpose and the commit says
   why; `windows-debug` builds without warnings (`windows-profile` too for performance work); CI is green on Windows
   and Linux.
4. **Try:** what neither a test nor making a song would show goes into the [hand checks](hand-checks.md), in a row
   already there where it fits, so that the page's first part stays an hour. A step is built when its tests pass, and
   checked when a person has done that row.
5. **Review and commit:** read the whole diff (no secrets, no personal data), pass the git hooks, one commit for each
   step or logical part of one, with `Closes #<n>` where the step has an issue. Add its line to the
   [changelog](changelog.md) and update the table below.

## Where we are

Phazite is pre-alpha. Its first plan (phases 0 to 4, the architecture track and source control) is built except for the
steps named here. A whole-project audit then found about 300 problems; the bugs that lose work or sound are fixed, the tests that
would have found them are built, and the eight stages below are the plan for the rest.

| Phase or track | State |
|---|---|
| Phase 0. Foundations | Built: the code's layers, projects with autosave and backups, commands, keymaps and undo, the window, audio and MIDI settings. Crash recovery and Narrator are not checked by a person. |
| Phase 1. Make a beat | Built: the playlist, sections and outlines, the piano roll, the mixer, the browser, the first devices, MIDI recording and Capture, export, the first launch. Its usability test, with a newcomer and an experienced producer, has not been held. |
| Phase 2. Finish a track | Built, and every step checked by hand by the owner: automation, modulators and macros, containers and presets, the audio clip editor, the chord lane, freeze and stems, more devices, the wavetable synth, time-stretching. |
| Phase 3. Polish | Built: every plug-in in a helper process, audio recording, the performance and accessibility passes, three keymaps, help and lessons. Recording through an audio interface and a session with a screen reader are not checked. Chord suggestions, the sound generator and the usability rounds moved after 1.0. |
| Phase 4. Release | Half built: the Windows installer, the update check, the notices, the Sampler, the FM synth, the tempo lane, warping and Consolidate, containers' chains, the 128-pad drum sampler, the Exciter and the Vinyl. The Sampler's instruments of many recordings (4.10) are built too, with the Grand Piano's pack released (2026-12-08). Open: 4.3 (code signing), 4.4 (the guide: the Sampler's and the Drum Sampler's pages and its pictures are left) and 4.5 (the release process: built, its first tag is left), now in stages 5 and 8. |
| Versions | Built: versions saved, what changed by track, branches, merge, hearing a version against the song, the automatic saves in the history, DAWproject export and import. Stage 4 cut it down to what producers use and gave it plain words, made removed versions recoverable and tied the song to the version it grew from; freeing the store's room by hand is open (S4.4). |
| Architecture track | A0 to A3, A5's decided parts and A6 are built: the layers with their check, one path for every edit, the UI on IDs and plain values, and Phazite's own song model, engine and plug-in hosting on JUCE alone ([architecture.md](architecture.md)). Since 2026-12-25 what plays the song is a layer of its own above it, and each layer a library. A4 is built too (2026-12-08): the design tokens are data with a gallery and a guide, and every text a user reads is in the strings table. |
| The plan below | Stages 1 and 2 built (2026-11-15): on Windows, and by CI on Linux with GCC, Clang and the sanitizers, with a nightly run that passes. Then the known bugs were fixed before stage 3's hand checks (2026-11-15 and 16; in `main` since 2026-11-17): every entry but four that say why they stay ([known-bugs.md](known-bugs.md)), each fix with its test and its line in the [changelog](changelog.md), and what the fixes' reviews found fixed with them. Built with them: stage 4's untrusted files (S4.9) and mute that silences the output only (S4.8), and stage 5's plan rebuilt only for what changed (S5.7). Stage 4 is built but for one part (2026-11-17 and 18): the versions' design note approved (S4.1), the cut and the plain words (S4.2), versions that left every branch recoverable for 30 days (S4.3), Verify History, Clean Up and the packs' joining (S4.4), the song tied to the version it grew from with its changes worked out in the background (S4.5), backups kept by age (S4.6), and automation along the control's travel with logarithmic frequency knobs (S4.7). Open: the store letting go of what nothing names (S4.4's last part, known bug 196). Stage 6 is built (2026-11-19), and of stage 5 its MIDI steps, S5.2 to S5.4 (2026-11-20), the song's schema as data (S5.19, 2026-11-21), the song as an immutable value (S5.20, 2026-11-24), the audio clip editor's zoom and scroll (S5.12, 2026-12-17) and MP3 export (S5.16, 2026-12-28). Of stage 7, routing (S7.4, 2026-12-07) and render-ahead (S7.11, 2026-12-09) are built ahead of their stage. Stages 3 and 8, and the rest of stages 5 and 7, are not started. |

## The plan from here

Eight stages. A **beta** follows stage 5: it makes no promise that its projects open in later versions. **1.0** follows
stage 8: from it on, a project opens in every later version.

Added on 2026-11-17, after a comparison with another free DAW that people can already download: MP3 export
(S5.16, the owner's decision), resampling (S5.17), presets heard in the browser (S5.18), linked tracks (S7.10), and
what S5.5 and S7.6 gained. The release process (4.5) moved from stage 8 to stage 5, so that the beta is a release
anyone can download. What the comparison left for later is under [After 1.0](#after-10) and in the
[backlog](backlog.md).

An **alpha** with a program to download comes before the beta, at a point the owner has still to set. For it, crash
reports (S8.1, which keeps its number) moved from stage 8 to stage 5 (the owner, 2026-12-21): without them, a tester's
crash leaves nothing to find its cause by.

Added on 2026-11-20 and 2026-11-21 (the owner's decisions, so that the model under Phazite is robust before the
beta): the song's schema as data (S5.19) and the song as an immutable value (S5.20), which was weighed and left at
first and taken once it was measured ([decisions.md](design/decisions.md), "Engineering"). Both are built, before the
stage's other steps that add to the model, which write through them.

Added on 2026-12-25 (the owner's decision): four features that were drafted on 2026-12-24, which had been left for after
1.0. They are the Amp, which plays captures of real amps, audio to MIDI with the chords of a sound, the Sound Generator,
which makes drum sounds, and Check Mix, which lists the likely problems of a mix. All four are built, each in the
[changelog](changelog.md).

### Stage 1. Safe: the bugs that lose work or sound

Built on Windows (2026-11-14): every step, S1.1 to S1.17, each in the [changelog](changelog.md), each bug with a test
that failed before its fix, and each part's changes read by a reviewer whose findings are fixed too. What the steps
left, and the numbered bugs of the audit and of the stages' own tests, were fixed in the round that followed
(2026-11-15 and 16); the entries still in [known-bugs.md](known-bugs.md) say why they stay.

### Stage 2. Caught: the tests that would have found those bugs, and the docs

Built (2026-11-15), each in the [changelog](changelog.md): S2.1 to S2.15, with the gaps the nets had left. The last
step, S2.15, was the first push: the Linux builds with their sanitizers, the Clang build, AddressSanitizer on
Windows, what the steps added to CI (UBSan's reports, the helper's sanitizer reports, the real VST3s' targets,
`windows-profile`, the app started by ctest) and the nightly workflow (`.github/workflows/nightly.yml`) ran for the
first time, and what they found is fixed: CI is green on every preset, and a whole nightly run passed on the same
commit. The owner's PC still has no Linux, no Clang and no x64 ASan component (the setup script installs the last),
so what those find is reproduced in CI: the nightly workflow started by hand runs one job alone
([performance.md](performance.md#the-long-run)). The nets these steps built are listed in
[tests/README.md](../tests/README.md), "The nets"; the smaller test gaps left are in the [backlog](backlog.md), "Tests".

### Stage 3. Checked: a person tries what only tests have tried

The steps are the tables of the [hand checks](hand-checks.md), cut on 2026-12-21 from 662 rows to an hour at the PC and
what needs equipment or another PC: the owner has made whole songs in Phazite, which covers most of the rest. Each is
done when its rows have a name and a date, and what they found is fixed or in known-bugs.md.

| Step | Size | What |
|---|---|---|
| S3.1 | M | Recording through an ASIO® interface, and recording from a MIDI keyboard with its pedal and wheels (the owner has played one) |
| S3.2 | M | A session with Narrator and the keyboard alone, and its fixes |
| S3.3 | S | A DAWproject from Phazite opened in Bitwig Studio or Studio One, and one of theirs opened in Phazite |
| S3.4 | M | About twenty third-party VST3 plug-ins loaded, played, saved, reopened and automated |
| S3.5 | S | The hour at the PC, and the rows for other PCs |
| S3.6 | S | Two people watched as they use Phazite: a newcomer, and a producer with years in another DAW. The beta waits for both (the owner, 2026-12-21) |

### Stage 4. Decided: the owner's decisions, built

| Step | Size | What | Done when |
|---|---|---|---|
| S4.4 | M | Housekeeping, what is left of it: Free Up Space, a command that lists what the store holds that nothing on a branch names (deleted branches by name and date, automatic saves older than 30 days, bounces), each with its size, and removes what is ticked, in a history one computer alone has written ([known bug 196](known-bugs.md)). Nothing is deleted by itself (the owner, 2026-11-20). With it: what the store still holds stays offered (Recover Lost Versions past 30 days, one automatic save a month past 30 days). Built: packs joined by size, Verify History checking audio and every kept song, Clean Up following | Free Up Space shrinks a history's folder by what it listed, and a review finds no way for it to lose work that a branch, the song or a second computer still names |

### Stage 5. Wide: what a beat maker meets in the first week

Built, each in the [changelog](changelog.md): S5.7 (the plan rebuilt only for what changed, with the known bugs), S5.2
(MIDI channels and program changes), S5.3 (controller lanes in the piano roll) and S5.4 (MIDI learn), the last three on
2026-11-20, S5.19 (the song's schema as data) on 2026-11-21, S5.20 (the song as an immutable value) on 2026-11-24, and
S5.12 (the audio clip editor zooms and scrolls, to a sample, with snapping) on 2026-12-17, and S5.5 (recording: a note
played just before the take starts is kept, takes survive a full disk, a crash and a power cut, an input meter, a
pre-roll and Record Again) on 2026-12-31. What they left is in the [backlog](backlog.md): a track's own channel, which
waits for S7.3, several lanes at once, and pick-up, ranges and relative encoders for a link; and the recursive
`std::function`s on an edit's path. After S5.20, on 2026-11-28 (the owner: the model's logic should not lean on JUCE):
the song's undo history is Phazite's own, and a project's file is read and written straight from the song's values. The
MIDI steps' [hand checks](hand-checks.md) need a MIDI keyboard with knobs.

S5.20, as built: the song is values (immer, in `external/`), an area for each part of it, each a value type in Phazite's
own types made from S5.19's description, in the song's one undo history, which holds one change for each area a step
changed (a keyed area, undone by entry, where something writes it outside the history too; a value outside the history
for view state); one listener with a function for each area tells what changed; the song whole is a state any thread
may read (`SongState`), and a file's tree is its form alone, written from a state and read into one. Its "Done when":
the song holds no tree (the compiler keeps one out of `Song`, so the `check-architecture.sh` rule it planned was not
built, and the rule that counted listeners on a song's elements went with its subject); a value read as another type does
not build; the golden projects are as they were, and `tests/golden/format/song.txt` and `song.pack` changed
on purpose in three pieces, each named in its commit (the clips, the devices, and the song without its tree), and
`song-schema.json` as each area described its names; Undo, the copy a save takes and a merge are measured
in [performance.md](performance.md); and the speed gates pass.

| Step | Size | What | Done when |
|---|---|---|---|
| S5.1 | L | Stretched, pitched and reversed clips heard at once; then stretch modes and a formant switch | A warp marker dragged is heard on the next play, before any render finishes |
| S5.6 | M | Arming never reopens the audio device; automation written where it is heard (held live notes end when the track changes: built in S1.1) | Arming a track during playback makes no gap in the sound |
| S5.8 | M | MIDI import of every track of a file; project templates; warp markers written into and read from DAWproject files (the loop's and a section's export, and MIDI export: built, 2027-01-01) | A song exported as a MIDI file and imported again has a track for each, with the same notes (a clip does: built, 2027-01-01) |
| S5.9 | M | Devices moved, copied, duplicated and deleted between tracks, by commands and by dragging | A device dragged to another strip keeps its automation and modulation |
| S5.10 | M | The strip: trim, polarity, mono, pan law, track delay | Each is a parameter with a control, automation and a test |
| S5.11 | S | Presets carry their own samples: built in S1.16 (a folder of sounds beside the preset); left: that folder swept of what the preset no longer names, and a preset and its sounds moved as one file | A drum kit preset loads on another PC |
| S5.13 | L | The mixer: undo for the wheel, a decimal comma, several strips edited at once, menus from the keyboard, keyboards other than US | Each has a test through `TestWindow` |
| S5.14 | L | Secondary windows that do not block; one Settings window; browser search on a large library | Search answers within a frame's time on 100,000 sounds |
| S5.15 | S | Each layer a library of its own and the solo rule in one place: built (2026-12-25 and 22); left: file sizes counted | `check-architecture.sh` counts files over the limit |
| S5.17 | M | Resampling: an audio track records what another track, a bus or the master plays | A track armed with the master as its input records what is heard, placed to the sample |
| S5.18 | M | Presets heard in the browser before they go into the song: an instrument's plays a phrase, an effect's a loop | A preset selected in the browser is heard, and the song is unchanged |
| 4.5 | S | The release process: built (2026-12-26, [releasing.md](releasing.md)): a version's tag makes a draft release of what CI built and tested, its page opened by the changelog's text for that version; left: the first tag, which is the owner's to push | A tag produces a release with the installer, the Linux archive, their SHA-256s and `phazite-update.json` |
| S8.1 | S | Crash reports the user can send: built (2026-12-30, [privacy-licences.md](design/privacy-licences.md#crash-reports)): Phazite writes where it stopped and asks at the next start, and the list beside each release names the places; left: Phazite's server online, where they go | A crash in a release build gives a readable stack |

**Beta.** The steps above are done, stage 3's rows are checked, and the beta is a release made by 4.5 that anyone can
download. Its installer is not signed yet (4.3 is in stage 8), which the release has to say.

### Stage 6. Deep: every device and editor to the standard of the best plug-ins

An audit of the device list came first (2026-11-17): twenty devices become sixteen, each generic and whole, by the
merges in S6.6, S6.7 and S6.10, and S6.11 and S6.12 widen two more ([decisions.md](design/decisions.md), "Sound and
devices"). The steps that change the list come first, since the listening sets, the presets and the editors follow it.
Built, each in the [changelog](changelog.md): S6.3 (the Compressor), S6.4 (the EQ), S6.5 (the Reverb's Hall), S6.2 (the devices' bugs), S6.6 (the Saturator, the Delay and the Filter), S6.9 (the editors), S6.7 (the Synth),
S6.10 (Motion), S6.11 (Age), S6.12 (Stereo), S6.1 (a listening set and a verdict in each device's page, their
standings in [design/devices.md](design/devices.md)) and S6.8 (the presets on the finished devices).

Every step of the stage is built (2026-11-19). What waits for the owner: the devices' rows of the
[hand checks](hand-checks.md) and each device's listening set, by ear; and the benchmarks of
the release build on a quiet machine, before `main` moves ([performance.md](performance.md)).

### Stage 7. Professional: what bands, vocalists and keyboard players need

Built, in the [changelog](changelog.md): S7.4 (routing: sidechains inside containers, macros automated, buses that
send to returns, and any track or bus as a channel's output) on 2026-12-07; S7.11 (render-ahead: the tracks nobody is
playing made a little ahead on the worker threads, on by default, with a Render Ahead switch in the Audio settings) on
2026-12-09; S7.8 (time signatures along the song, as flags in the rulers) on 2026-12-23, ahead of its stage.

| Step | Size | What | Done when |
|---|---|---|---|
| S7.1 | XL | Mono tracks, more than one output pair, a cue mix, and the click's output chosen among those pairs | A performer hears a mix of their own on a second output pair |
| S7.2 | XL | Scale (read-ahead before a jump is built). The 100-track benchmark is built, with one that plays its blocks as an audio device asks for them and one that shows where the song's time goes, by device and by step; their numbers are in [performance.md](performance.md). A scheduler that does not spin (a task taken only once what it takes in is done) was built and measured on 2026-12-08 and not taken: 4 to 12 % slower than tasks taken in the plan's order. On 2026-12-08 not met: on eight threads at 128 samples one block of 22,500 ran over, and on four at 512 samples 18 of 1,875 in one run of three. The devices take 97 % of the song's time, so the Compressor (40 % cheaper), the Saturator (35 %) and the Synth (12 to 18 %) were made cheaper on 2026-12-09, and Render Ahead (S7.11) makes the tracks nobody plays ahead of the block. Met on 2026-12-09 on the PC that [performance.md](performance.md) names, nine runs each with Render Ahead on (its default): no block over its length at 128 or 512 samples on four or eight threads; with it off, one block of 7,500 over in two of the nine runs at 128 samples on eight threads, none at 512 on four ([performance.md](performance.md)). The step is done once the benchmarks run on a laptop, when one is at hand (the owner, 2026-12-08) | 100 busy tracks play at 128 samples on eight threads, and at 512 samples on four, with no block over its length as an audio device asks for them |
| S7.3 | L | Multi-out plug-ins and MIDI channels | A multi-out drum plug-in plays each output on a strip of its own |
| S7.5 | L | Note effects, and MIDI from plug-ins | An arpeggiator before an instrument plays in time, live and rendered |
| S7.6 | L | MIDI output, clock out, a MIDI input for each track, which can be another track's notes, and several MIDI tracks armed at once | A hardware synth plays a track's notes in time with the song, and a second instrument track plays the notes of the first |
| S7.7 | L | Take lanes and comping | A vocal is put together from three takes, each edit one undo step |
| S7.9 | L | Clips, notes and automation points reachable by a screen reader | Narrator reads the note under the keyboard's cursor |
| S7.10 | L | Linked tracks: the tracks of a folder edited as one, so that a move, a trim, a split or a deletion of one track's clip is made to the others' at the same place | A split on one of four linked drum tracks splits all four, as one undo step |

### Stage 8. Release

| Step | Size | What | Done when |
|---|---|---|---|
| 4.3 | M | Code signing: the installer and its updates signed, and an update checked for the same signature | Windows shows the publisher and no SmartScreen warning |
| 4.4 | L | The guide: a page for each view and each device, with pictures painted by tests | Every view and device has a page in [guide](guide/getting-started.md), and a keyboard reference |
| S8.2 | M | The compatibility promise: a format version in the file, a golden project for each release, newer files refused with a reason | The 1.0 golden project opens in every later build's tests |
| S8.3 | L | Linux as a beta: its parts are built (2026-12-26): JACK, and so PipeWire, beside ALSA; HTTPS for the downloads; and an archive that installs Phazite for one user ([building.md](building.md#the-linux-archive)), which CI makes and tries and every release carries (2027-01-01). Left: the app used by a person on a Linux desktop | The Linux rows of the hand checks are checked |
| S8.4 | S | The installer's silent update tested | CI updates an installed older build and starts it |

**1.0.** Every stage is done, and the hand checks have no open row.

### After 1.0

Not in 1.0, in no fixed order. More, with reasons, is in the [backlog](backlog.md).

- **From the first plan:** more usability rounds with new people (was 3.8); the browser's analysis of the user's own sounds,
  with Show Similar (the second part of issue #24); chord suggestions (was 3.1); a drum synth device (was in 3.2, with
  the sound generator); the AI assistant (its first parts built on 2026-12-23 and 24, as the owner asked: AI Control, the
  user's own AI app running Phazite's commands through MCP, and the AI Assistant, a conversation inside Phazite with a
  model of the user's choice, the changes of both on a branch of their own); articulations in the piano roll; guitars,
  and a synthesized organ, electric piano and plucked strings; a DAWproject's plug-ins and sends imported; neural sound
  generation; MPE; Linux screen readers.
- **Out of 1.0 by the plan:** video, notation, a clip launcher, scripting, CLAP, ARA, macOS with Audio Units,
  translations, Ableton Link and control surfaces.
- **From the comparison with another DAW (2026-11-17):** sound packs installed from inside Phazite as the catalogue's
  free plug-ins are (built 2026-12-07: 18 plug-ins installed and 11 linked, each pinned by its size and SHA-256, never
  an installer that runs; and 2026-12-08: 7 CC0 sound packs, each listed only with the programs the Sampler plays
  right; [design/catalogue.md](design/catalogue.md)); vocal
  pitch correction, at the standard stage 6 sets for a device; tools that write notes in the piano roll (Euclidean
  rhythms, a seeded melody in the clip's scale, stacked chords).
- **Devices the audit of 2026-11-17 left for later:** none left: the Tuner, Time (half speed, stutter and tape stop)
  and a convolution reverb, the Reverb's Impulse space, are built (2026-12-07).
- **From the backlog (the owner, 2026-12-04):** the Delay's reverse, diffusion, width and a bucket-brigade character;
  a linear-phase Multiband, its crossovers as kernels through the EQ's partitioned convolution; warp commands that need
  tempo detection (Warp From Here, Set 1.1.1 Here, Warp as a loop of so many bars), with a sensitivity for the hits
  found; what a DAWproject's import reports as left out but its time-signature changes (its automation, groups as
  folders, clips with more than two warps; its plug-ins and sends are above); audio files of more than two channels
  played whole.
- **The versions, from the backlog (the owner, 2026-12-04):** another computer's newer versions noticed while the
  project is open; the history backed up to another folder, then to the cloud; a version's changes marked on the song
  in the playlist; exports tied to the versions they were made from.

## Decisions still needed from the owner

One line each; the rows, with what is built today, are in [open-questions.md](open-questions.md).

| Decision | Needed before |
|---|---|
| What the activity bar holds beyond its five views | S5.14 |
| A certificate, or an open-source signing program | 4.3 |
| The limit on a source file's size | S5.15 |
| Which milestones move before or after the beta, and at which of them an alpha comes with a program to download: the owner will move them (2026-12-21) | The alpha |
| The choices made on the owner's behalf and never reviewed | 1.0 |

## Risks

| Risk | What is done about it |
|---|---|
| The scope grows. It is not fixed: phase 4 took eight feature steps while its release steps waited, and the audit added most of the stages above | 1.0 is the eight stages and nothing else. A new idea goes to the backlog unless it replaces a step here |
| Built is taken for working: the owner has made whole songs, but what those songs didn't use has only passed its tests | Stage 3, before any more features; the README says which is which |
| One PC, one user: no audio interface, screen reader, other DAW or Linux desktop has met Phazite, and every measurement is from one machine | Stage 3, the Linux rows in stage 8, and usability rounds with new people |
| Projects saved now may not open later, so nobody can keep real work in Phazite | Said in the README; compatibility starts at 1.0 (S8.2) |
| Built-in devices fall short of the plug-ins people own | Stage 6: a listening set and a verdict for each device, with DSP tests |
| The audio thread breaks the real-time rules | The real-time audit after every change to playback; its guarded scenarios fail if steady playback allocates or, on Linux, locks where that isn't allowed |
| A fix or a restructuring changes behaviour by accident | The golden tests of saved projects, renders and commands, and stage 2's nets |
| The layers erode, and files grow | `tools/check-architecture.sh` in CI and before every commit, every budget at 0; file size is not counted yet (S5.15) |
| The UI is the largest part of the work | One view at a time, on the model's functions, each with tests through `TestWindow` |
| An unsigned installer is warned about by Windows | 4.3 |

ASIO is a registered trademark of Steinberg Media Technologies GmbH. VST is a registered trademark of Steinberg Media
Technologies GmbH.
