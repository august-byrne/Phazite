# Draft: four more rules in the architecture check (branch structure/01-checks)

**Drafted, not built.** Nothing was configured, compiled or tested with a build. No file in `src/` or `tests/` changed:
the draft is `tools/check-architecture.sh`, its budgets, two hooks and docs. The script needs no build, so it was run on
Windows, with Git's sh and dash and with gawk (also as `--posix` and `--traditional`):

- the self-test, the check, `--update`, `--count`, and `--list` of each new rule;
- the four counts beside those of a second counter, written apart from it in Python: the same includes on this tree and on
  30 random ones, and the same numbers on each `ai/` branch;
- 42 mistakes put into the script, one at a time: the self-test fails with each;
- what the hooks refuse and what they let through, in a small repository with the real script and hooks: 69 cases.

The counter and the scripts of these trials aren't in the repository.

## What is drafted

1. **The JUCE modules of a layer, and the order of the window's folders.** The rules `layer-juce-modules` and
   `ui-folder-order`, both at 0, as the code already is. They go by two settings at the top of the script, `juce_modules`
   and `ui_folders`.
2. **What `base/` includes above it, and what editing includes of the player.** The rules `model-base-upward`, at 13 in 12
   files, and `model-editing-to-player`, at 85 in 33 files. The second goes by `player_files` and `not_player_files`,
   which make 63 files the player's. Neither budget can be raised (`only_down`). `--count <commit>` prints every rule's
   count in a commit or a branch.
3. **This page**, and its line in `docs/README.md`.

The 85 are in `project/` (29), `mixer/` (19), `devices/` (13), `versions/` (9), `arrangement/` (5), `presets/` (4),
`automation/` (2), and `midi/`, `modulation/`, `notes/` and `transport/` (1 each). 45 of them are of three headers:
`PlaybackSession.h` (20), `Playback.h` (14) and `PluginInstances.h` (11).

### Merges

| The commits that a merge joins | What a budget that only goes down may be |
|---|---|
| Each has a budget for the rule | At most the highest of them, as for every rule |
| One has none, so its code was never held to the rule | The merged code's count, though it is higher than the others' |

The pre-commit hook asks the budget files of `HEAD` and `MERGE_HEAD`. `--range`, which `git push` and CI run, asks each
parent's, and has the merge's own script count the merged code, about 16 seconds for each merge that sets a budget higher.
In the middle of a merge the check prints the number to write.

If this branch is rebased on newer code instead, the two numbers are written anew in the commit that adds the rules: a later
commit can't raise them.

## What is missing

- `docs/roadmap.md` says among its risks that every budget is at 0. That row changes when this is built.
- `src/model/README.md` doesn't name the two rules inside the model, as nothing in `src/` was to change. It says already
  that `base/` is below the other folders.

## Never run

- The script with mawk and on Linux, as CI runs it (`AWK=mawk dash tools/check-architecture.sh --ci`): this PC has
  neither. The self-test comes before every count and names each example that comes out otherwise, so the first errors
  would show there.
- The hooks on Linux and macOS.
- CI's annotations: only their text was read.

## Open choices

| The choice | What the draft takes | What else there is |
|---|---|---|
| Which rule holds JUCE in `src/text/` | `layer-juce-modules`, with an empty list; `upward-includes` no longer counts it | `upward-includes`, as before, and no list for `src/text/` |
| Which layers have a list of modules | The four that CLAUDE.md gives one: the devices, the engine, the sandbox and `src/text/` | Lists for the model and the services too, once theirs are settled |
| Window modules and `juce_data_structures` in those layers | The rules that count them already keep them (`model-window-includes`, `model-juce-trees`), so that no include is in two counts | Counted by the new rule, and taken out of the old ones there |
| A folder of `src/ui/` that `ui_folders` doesn't name | No other folder may include it, so it gets its place when one does | The check fails until every folder has a place |
| A player's file included in `base/` | Counts in `model-base-upward` alone (there is none now) | In both |
| A name in `player_files` or `not_player_files` that no file has | The check fails and says so: a renamed file would lower the count without a word | Nothing said. With `player_files` empty, nothing is said now either, and the count is 0 |
| `git revert` of a commit that lowered one of these budgets | Its push is refused, as any raise. The way out is to take the commit off the branch, or the rule off `only_down` until the raise has reached `main` | A line in the message that lets a revert through |
| Amending a commit that lowered one | Compared with the commit it replaces, so raising it again is refused. The check says how: `git reset --soft HEAD^`, then commit | Nothing better was found: git doesn't tell the hook that it amends |
| Counting a merge | By the merge's own script, whose lists its budgets were set by | By the script in the working tree, whose lists may have changed since |
| A rule taken out and added again with a higher budget | Raises nothing, as for every rule | Looked up in the older commits |

## With the `ai/` branches

None of them changes the script, the budgets or the hooks. What the rules count on each branch's own code, on 2026-12-24:

| Branch | `layer-juce-modules` and `ui-folder-order` | `model-base-upward` | `model-editing-to-player` |
|---|---|---|---|
| `ai/amp` (`713444d8`) | 0 | 13 | 85 |
| `ai/control` (`4f1c79bd`) and `ai/control-on-device-ux` (`e5ad789b`) | 0 | 13 | 90: five new |
| `ai/models` (`fefbc53a`), `ai/sounds` (`e83fa252`) and `ai/stems` (`f6cc8ca2`) | 0 | 13 | 90: the same five, from `ai/control` |
| `ai/mix-check` (`d666e2cc`) | 0 | 13 | 96: the same five and six more |

The new includes, all in `src/model/`:

- the five: `scripting/ScriptReads.cpp` of `PluginInstances.h`, `SandboxedInstance.h` and `Playback.h`, and
  `scripting/AssistantEdits.cpp` of `PlaybackSession.h` and `Recording.h`;
- the six of `ai/mix-check`: `mixer/MixCheck.cpp` of `OfflineRender.h`, `PlaybackHost.h`, `PlaybackSession.h`, `Playback.h`
  and `Recording.h`, and `mixer/MixCheckCommands.cpp` of `Playback.h`.

What to do:

- Merge each with a merge commit, which writes the count that the check prints for `model-editing-to-player`, with no line in
  its message: 90 or 96, as in the table, if this branch is as it is now. The next one merged does the same, as it has no
  budget for the rule either.
- Don't squash or rebase them: such a commit has one parent, which has the rule, so its raise is refused.
- Both sides change `docs/README.md` and `docs/design/decisions.md`, and `ai/amp` also `CLAUDE.md`, `CONTRIBUTING.md` and
  `docs/architecture.md`. In trial merges only `docs/README.md` had a conflict of this draft's making, with `ai/models` and
  `ai/mix-check`, which have other words for the line on `drafts/`: keep one of the two.

## With the other `structure/` branches

- `structure/02-colour` changes the same script. A trial merge had no conflict, and its self-test and check passed.
- `structure/04-lock-test` changes the row below this draft's in `docs/design/decisions.md`: keep both.
- A branch that moves the player's files out of `src/model/` can leave `player_files` empty in the commit that moves them,
  until the commit that takes the rule out.

## To begin with

From the repository's root, with Git's sh on Windows:

```
sh tools/check-architecture.sh --self-test
sh tools/check-architecture.sh
sh tools/check-architecture.sh --list model-base-upward
sh tools/check-architecture.sh --list model-editing-to-player
```

On Linux, what CI's Checks job runs:

```
dash -n tools/check-architecture.sh
AWK=mawk dash tools/check-architecture.sh --self-test
AWK=mawk dash tools/check-architecture.sh --ci
```

Then the build and the tests, which this draft changes nothing of:

```
cmake --preset windows-debug
cmake --build --preset windows-debug
ctest --preset windows-debug
```
