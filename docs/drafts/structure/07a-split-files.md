# Draft: Materials.cpp and Library.cpp, each split into files (branch structure/07a-split-files)

**Drafted, not built.** Nothing here was ever configured, compiled, linked or run, the tests included. What was run, by
script:

- `sh tools/format.sh --changed` and `sh tools/check-architecture.sh`, on each commit;
- the split tool's own proof on both splits, and a second comparison written apart from it, paragraph by paragraph: they
  name the same lines as new or changed;
- both splits made again on copies of the tree: from `6566d595` with the tool and its plans alone, and with the two old
  files put back over the split. Each time the tree came out as it is here, to the byte;
- each of the tree's 1,466 C++ files cut into its pieces and joined again: the same, to the byte;
- 31 plans and sources with a mistake in them: the tool refused each, and wrote nothing;
- both plans on the trees of the `ai/` branches, and on merges of this branch with them and with the other `structure/`
  branches, made in memory (`git merge-tree`).

The scripts of these trials aren't in the repository. The branch starts from `device-ux-2026-12-18` at `6566d595`.

## What is drafted

Commits 2 and 4 are moves alone, each made by running the tool with the plan of the commit before it, and nothing else.

1. **The tool**, `docs/drafts/structure/split_cpp.py`, which splits C++ files by a plan, and the plan for
   `Materials.cpp`, `materials.toml`. Its `--help` says how a plan is written, what a split forces, what stops the tool
   and what it can't see.
2. **The split of `src/ui/theme/Materials.cpp`.**
3. **The plan for `Library.cpp`**, `library.toml`. An edit of a plan may now change a comment in the split's own files.
4. **The split of `src/services/Library.cpp`.**
5. **The tool cuts a header with its `.cpp`, and takes from several sources**, for other `structure/` branches; and a
   plan that another one follows can let what it doesn't name stay (`rest = true`). The two splits here use none of it.
   It was tried on copies alone, with files of `src/model/transport/` and `src/model/mixer/`.
6. **This page**, and its line in `docs/README.md`.
7. **Three changes to the tool** that `structure/05-base` needed for its two splits: a `// clang-format on` goes with
   the piece that it ends; a function counts as shown where an include of the source only leads to the header that
   declares it; and the proof tells a line as often as it is new or gone.
8. **The review's changes**, to the tool and to this page alone: "Reviewed by reading" names them.

### Materials.cpp

| In `src/ui/theme/` | What it has | Lines |
| --- | --- | --- |
| `Materials.cpp` | What picks a look by the theme, and what is worked out alike in every look | 804 of its 3,159 |
| `MaterialsClassic.cpp` | Classic's drawings | 430 |
| `MaterialsPorcelain.cpp` | Porcelain's drawings | 635 |
| `MaterialsSlate.cpp` | Slate's drawings, and what leaves its glows out for a test | 581 |
| `MaterialsLooks.h` | The looks' drawings that another file calls, declared | 68 |
| `MaterialsShapes.*` | The shapes that the looks share, and what Porcelain and Slate keep between paints | 298 and 536 |

`Materials.h` is as it was. Of the old file's 2,671 lines that aren't blank, 2,623 are in these files unchanged.

### Library.cpp

| In `src/services/` | What it has | Lines |
| --- | --- | --- |
| `Library.cpp` | The walk, the folders' listings, the patches, search, the packs' records and the facts file | 3,540 of its 5,279 |
| `LibraryIndex.cpp` | The index as a value | 336 |
| `LibraryKeptIndex.cpp` | The kept index's format | 658 |
| `LibraryTags.cpp` | A sound's tags, key and types, and the search keys | 424 |
| `LibraryFavorites.cpp` | The favorites, the collections and the recent items | 408 |
| `LibraryParts.h` | What they and `Library.cpp` share | 41 |

`Library.h` is as it was. Of the old file's 4,200 lines that aren't blank, 4,195 are in these files unchanged.

### What the splits changed besides the file

`split_cpp.py --check` prints every such line.

- What several files use has left the nameless namespace for `phazite::ui::materialsInternal` or
  `phazite::libraryInternal`, with the named namespaces it was in (`kept`, `classic`, `porcelain`, `slate`). What one
  file alone uses is in a nameless one still.
- The default arguments of `addSoftRect()`, `place()`, both `getVeil()`, `cut()` and `drawLitFace()` are in the headers
  alone. `softCornerReach` and the library's four tags are `inline` in theirs.
- clang-format wrapped lines anew in 14 functions and types of the materials and in one constant of the library.
- The comment over the kept index's constants no longer names `maxKeptBytes`, which stays with the walk under a comment
  of its own.
- The comments, docs, design tokens' descriptions and backlog rows that named one of the two files for something that
  moved name the file that has it now.

What is kept while the program runs is one object still, made when it was before: `Kept`, whose holder is an inline
static of the class, as it was; `glowsLeftOut` and the inks of `getFadedInk()` in `MaterialsSlate.cpp`; the fills of
`getSwitchLitFill()` in `Materials.cpp`; the word tables and the two `thread_local` caches in `LibraryTags.cpp`. No
constant that moved has a constructor to run before `main()`.

### The library's seven locks

`Library.h` declares them with what they guard, and neither changed. All that takes one is in `Library.cpp`, as before:

| Lock | What it guards | What takes it |
| --- | --- | --- |
| `packsLock` | `packs` | `getPacks()`, `setPacks()` |
| `Walks::lock` | The walks' state | `Indexer`, `startWalk()`, `startWantedWalk()`, `walkEnded()`, `reindex()`, `WalkCheck`, `Walks::endThread()`, `isWalkComingTo()`, `keepIndex()`, `notePresetSaved()`, `~Library()` |
| `Walks::factsFileLock` | The facts file, the kept index's file and `keptChecksum` | `Indexer`, `keepIndex()`, `~Library()` |
| `indexLock` | `index`, `facts`, `lookedFor`, `movedTo` | `Indexer`, `getWholeIndex()`, `getFacts()`, `patch()`, `patchFile()`, `takeMovedMembers()` |
| `deliveredLock` | `delivered` | `startSearch()`, `cancelSearch()`, `deliverSearch()` |
| `Listings::lock` | The listings' state | `Indexer`, `startListing()`, `listFolderOf()`, `takeRead()`, `runRead()`, `StuckCheck`, `knowFromIndex()`, `isListedFromIndex()`, `isReadingFolders()`, `isWalkComingTo()`, `notePresetSaved()`, the five setters for tests (`setBeforeListing()` and the like), `~Library()` |
| `patchLock` | `patches`, `filePatches` | `Indexer`, `patch()`, `patchFile()` |

- 75 lines take one of them, the same lines in the same functions as before. Two more take an eighth lock,
  `PackRecordsRead::lock`, which `Library.cpp` declares for itself and keeps.
- The five new files take none, and name neither a lock nor what one guards: `index`, `facts`, `listed` and `shown`
  there are parameters and locals.
- `LibraryFavorites.cpp` is the one new file that asks `Library.cpp` for the library's state, through functions that
  stay and take a lock themselves where one is needed: `getWholeIndex()`, `isIndexing()`, `reindex()`, `makeFileItem()`,
  `findRoot()` and `listDevices()`.
- `isStillThere()` and `readStart()`, which moved there, run on the index's thread too. Neither takes a lock.

To see it, 77 for `Library.cpp` and 0 for the others:

```
grep -cE "scoped_lock|lock_guard|unique_lock|ScopedLock" src/services/Library*.cpp src/services/LibraryParts.h
```

### To make a split again

With Python 3.11 or newer, from the repository's root. The tool formats with the clang-format that `tools/format.sh`
uses.

```
python docs/drafts/structure/split_cpp.py --check --from 6566d595 docs/drafts/structure/materials.toml
python docs/drafts/structure/split_cpp.py --check --from 6566d595 docs/drafts/structure/library.toml
```

These two write nothing, and say whether the tree has what the plans make of the old files. Run them first on a newer
tree too: where they name a new file, someone changed it since the split, and what follows writes over it. Then put the
newer `Materials.cpp` or `Library.cpp` there whole, with such a change made in it, and make its split over the one that
is there:

```
python docs/drafts/structure/split_cpp.py --again docs/drafts/structure/library.toml
```

A function that the plan doesn't know stops it, with the line to paste into the plan.

## What is missing

Nothing that was asked for is left out. That the golden renders and the pictures are unchanged, only a build can show.
What stays:

- `SongPlayer.cpp` and `DawProject.cpp` are another `structure/` branch's (07b), which splits them with this tool.
- No test is new, as nothing changed that a test can see. The tests, the golden files and the pictures are the check.
- The two rows of `docs/backlog.md` on the kept index's reading and on the index copied whole stay open. They name the
  new files now.

## Never compiled or run

All of it. The likeliest first errors:

- An include that a new file lacks. It shows only without precompiled headers.
- `porcelain::place()` in `Materials.cpp`. It is `kept::place()`, found through the `using namespace kept;` that
  `porcelain` has in `MaterialsLooks.h`.
- `JUCE_DECLARE_SINGLETON_SINGLETHREADED_INLINE` of `Kept`, which a header has now that five files include.
- `struct SoundFacts;` in `LibraryParts.h`, declared ahead. `Library.h` has it whole, and the two files that call
  `describeSound()` include that as well.
- A finding of clang-tidy's analyzer, which CI runs over the files a push changes. It reads one file at a time, so it no
  longer sees into a function that is in another one now, and can find what it didn't before.

As far as reading shows, nothing behaves otherwise. Small functions that every paint calls (`isLight()`, `place()`,
`fillOutline()`) are calls from one file into another now, which the compiler doesn't inline, as the build has no
link-time optimization. The benchmark of the looks' frames shows what that costs.

## Reviewed by reading

A second reader went through the draft on 2026-12-24. Nothing was built for it either.

- **The moves**, held against the two old files by another script than the tool: the 148 pieces of `Materials.cpp` and
  the 215 of `Library.cpp` are each in one file, once and in their order, changed by nothing but what "What the splits
  changed besides the file" names. Each line that is new or gone was looked at.
- **The 13 files as three compilers read them:** each name they use has an include that declares it. No call finds
  another function than it did, or finds two. The 52 functions that the three new headers declare have one definition
  each, of the same parameters. No name is unused, hides another, or meets another of its name in `phazite`, the tests
  or the gallery.
- **Statics and locks** are as the two parts above have them.
- **What a paint pays:** no function that is a call between files now runs in a loop over pixels or over many items, so
  none was made `inline`.
- **The docs, the tokens and the commands below** name what is there. The light mode of the devices' pictures was
  missing.
- **The tool**, on plans with mistakes and on newer trees: functions added, renamed or with another parameter,
  overloads, macros and `#if` between functions, raw strings, code in comments, CR LF, no newline at the end, and some
  800 changes made at random. Commit 8 mends what was wrong:
  - **A use that commit 7 hid.** A function that no header declares, used from another file, went through where its
    name was a word of any header that an include leads to. So did one whose header the other file doesn't see. What
    those headers declare counts now, by its full name and its parameters.
  - **What it let through in silence.** It stops now where a file doesn't open the namespace of what it uses, or
    defines what a header declares and doesn't include that; where another file uses a constant made with brackets
    (`const juce::String hint (words::x);`), which it took for a function; where a `clang-format off` parts from its
    `on`; where a source declares ahead what a header is to declare; where `above` names a piece of another file; and
    where a plan's name fits several pieces that are alike, of which it took the first.
  - **Definitions that it didn't know.** Where a header is cut, a file that defines what moved is to include the header
    that has it now. For 26 of the 3,529 functions and constants that the tree's headers declare, the tool would have
    left that out: the five `extern` constants, which wouldn't have linked then, two functions in an `#if` block, and 19
    whose parameters are written in two ways, such as `std::function<void (bool done)>` and
    `std::function<void (bool)>`. It knows them all now.
  - **What it said.** A plan with a field of the wrong kind, a file that isn't UTF-8 or that has CR LF, and a start
    from a shell that finds no `sh` ended in Python's own error or in a message about something else. Each has a
    message of its own now, and `--help` says what stops the tool.
- **In doubt:** no more than "Never compiled or run" names.

## Open choices

| Choice | The draft takes | What else there is |
| --- | --- | --- |
| The headers of the materials' parts | Two: what the looks draw, and the shapes they share | One for all, or one for each look |
| Where the comment of a shared function is | Over its definition. The three new headers list bare declarations | In the header, as `Materials.h` and `Library.h` have theirs |
| The namespaces' names | `materialsInternal`, `libraryInternal` | Any other: `internal` in each plan |
| `isSameArea()`, `isLight()`, `isFilledWhenOn()`, `fillExact()`, `fillExactEdge()` | In `MaterialsShapes.*`, as two files or more use each, `fillExact()` but for its pair | A file of their own |
| The order in a file | As in the old one, so a file has several nameless namespaces | One at its top, and its functions in a new order |
| `LibraryItem::getKey()`, `getItems()` by keys, `findItem()` and the recent items | With the favorites: all of them know an item by its key | In `Library.cpp` |
| `isListedBefore()` | With the index | With the listings, which sort by it too |
| The four tags in `LibraryParts.h` | Together, under their one comment, though `Library.cpp` alone uses three | Those three in `Library.cpp`, with a comment of their own |
| Search (`Query`) and the facts file | In `Library.cpp`, as neither was asked for | A file each |
| `maxKeptBytes` | In `Library.cpp`, with the read of the file that it limits | In `LibraryParts.h`. That needs `Library.h` for `maxIndexed`, which the architecture check counts as an include loop |
| `takeMovedMembers()` | In `Library.cpp`, as it takes `indexLock` | With the favorites, whose members it changes |
| Where `LibraryParts.h` is | Beside the files, in `src/services/` | In an `internal/` folder, as the model has them |
| The tool, once these branches are merged | Goes with its pages | In `tools/`, for later splits |

## With the ai/ branches

Read through git on 2026-12-24: `ai/control` at `b0a22a93`, `ai/models` at `fefbc53a`, `ai/stems` at `f6cc8ca2`,
`ai/sounds` at `e83fa252`, `ai/mix-check` at `d666e2cc`, `ai/amp` at `713444d8` and `ai/control-on-device-ux` at
`e5ad789b`; and `device-ux-2026-12-18` at `e716fe70`.

- **The split files.** None of them changes `Library.cpp`, `Library.h` or `Materials.cpp`, so a merge takes this
  branch's files, and no split has to be made again. In each merge, solved as below, both plans' `--check` found the
  tree as they make it. Where a branch changes one of the two files later, take its whole file and make the split over
  it.
- **`CMakeLists.txt`** conflicts with all but `ai/amp` and `device-ux-2026-12-18`: five `Library*` entries from here
  where they have `McpServer.*`, and `ModelRunner.*` and `ModelStore.*` on `ai/models` and `ai/stems`. Keep both, the
  `Library*` ones first.
- **`docs/README.md`** conflicts with `ai/models`, `ai/stems` and `ai/mix-check`, which have other words for the line on
  `drafts/`. Keep one. This branch has `ai/amp`'s, word for word and in its place; `ai/sounds` has the same words higher
  up, so that merge gives them twice without a conflict.
- The other conflicts of these merges are there without this branch.
- **The plans on the branches' own trees.** `library.toml` runs as it is on all seven, `materials.toml` on `ai/amp` and
  `ai/control-on-device-ux`. On the five that started from `main` it stops, as `main`'s `Materials.cpp` lacks the
  switch's drawings that the plan names (`drawSwitchKey()` and more).

## With the other structure/ branches

As they stood on 2026-12-24:

- `structure/02-colour`: one conflict, in `src/ui/README.md`. Keep the two rows of `Materials*` files from here and the
  row of `DesignTokens.*` from there.
- `structure/05-base`, `structure/06-player-listens` and `structure/07b-split-model`: the same one, as they have
  `structure/02-colour` in them; and `docs/drafts/structure/split_cpp.py`, as long as theirs isn't the one of commit 8.
  Take this branch's.
- `structure/01-checks`: none.
- `structure/03-version-writes`, `structure/04-lock-test` and `structure/10-plugin-class`: none.
- Merged with `structure/01-checks`, and with `structure/06-player-listens` or `structure/07b-split-model` solved so,
  every count of the architecture check, its four new rules among them, is at its budget.
- `structure/05-base`, `structure/07b-split-model` and 09 split files with this tool, which is to be the same file on
  every branch: the one of commit 8. With it the two splits of `structure/05-base` and the eight of
  `structure/07b-split-model` come out as those branches have them, to the byte.

## To begin with

From the repository's root, after `CLAUDE.md`'s check that no other build runs. The files of the two splits first:

```
git submodule update --init --recursive --depth 1
cmake --preset windows-debug
cmake --build --preset windows-debug --target phazite_tests
ctest --preset windows-debug -R "MaterialsTests|SwitchPlacementTests|ControlsTests|DesignTokenTests|ButtonIntentTests|TitleBarTests|MixerViewTests|PlaylistTests|PianoRollControlLaneTests|ScrollingFrameTests|PerformanceGateTests"
ctest --preset windows-debug -R "LibraryTests|BrowserTests|BrowserFilterTests|BrowserModelTests|SoundKeyTests|CataloguePackTests|PackOfferTests|FuzzTests|AppShellTests|ContainerUiTests|PluginWindowTests"
ctest --preset windows-debug -R Golden
```

Then every file without precompiled headers and with warnings as errors, as CI builds, which shows a missing include:

```
cmake --preset windows-debug -B build/windows-no-pch -DPHAZITE_PRECOMPILED_HEADERS=OFF -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build/windows-no-pch
```

Then the pictures, which need a build of the code before the splits beside this one. In the folder that this makes, run
the first three commands above:

```
git worktree add ../Phazite-before 6566d595
```

In each of the two, in PowerShell, with an empty folder made for it:

```
$env:PHAZITE_SWITCH_PICTURES = "<folder>"
build\windows-debug\phazite_tests_artefacts\Debug\phazite_tests.exe --test-suite=switch-pictures --no-skip
build\windows-debug\phazite_tests_artefacts\Debug\phazite_tests.exe --test-suite=readme-picture --no-skip
```

The first paints the switch wherever it shows, in each look and mode at 100 % and 200 %; the second the whole window,
over `docs/images/phazite.png`, which `git restore` puts back later. Where two folders or two pictures are the same,
this prints nothing:

```
git diff --no-index --stat <folder before> <folder after>
git diff --no-index --stat ../Phazite-before/docs/images/phazite.png docs/images/phazite.png
```

`--test-suite=site-pictures` (`PHAZITE_SITE_PICTURES` names the folder, `PHAZITE_SITE_PICTURES_LOOK` the look:
`classic`, `porcelain` or `slate`) paints the window's parts, and `--test-suite=device-pictures`
(`PHAZITE_DEVICE_PICTURES` names the folder, the same variable the look) every device's editor, in the dark mode, or in
the light one with `PHAZITE_DEVICE_PICTURES_MODE` set to `light`. The mixer and the devices are painted there as a song
plays, so paint those twice with the old build first, to see what differs from run to run anyway.

And the whole, once:

```
cmake --build --preset windows-debug
ctest --preset windows-debug
sh tools/check-architecture.sh
```

The cost of a frame in each look, before and after, on a quiet machine, from `windows-profile`:

```
build\windows-profile\phazite_tests_artefacts\RelWithDebInfo\phazite_tests.exe --test-suite=benchmark --no-skip --test-case="*a frame of the window in each look and mode*"
```
