#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Renames the song's layer, src/model/ to src/song/, with every name that follows the folder's:

- the folder, and each path through it: in the code's includes and comments, CMakeLists.txt, the docs, the tools and
  the resources' notes;
- its library, phazite_model to phazite_song;
- its texts, resources/strings/en/model-<folder>.json to song-<folder>.json, with their headers and namespaces;
- the rules of tools/check-architecture.sh that are named for it (model-undo-steps to song-undo-steps), with the
  layer's name in that script's lists.

"The model", short for the song model, stays in sentences, and so it does in a type's or a file's own name
(MixerModel.h is what the window may use of the mixer). docs/archive/ is frozen, docs/drafts/ has the older moves'
plans, and external/ is others': none of them changes.

From the repository's root, on a tree without changes, with Python 3.11 or newer (Ubuntu calls it python3):

    python docs/drafts/structure/rename_model.py
    sh tools/format.sh                              the includes' order
    sh tools/check-architecture.sh
    git commit -a

Commit it as the script and the formatter leave it. What needs a hand goes into the next commit: the row on it in
docs/design/decisions.md and the one in docs/backlog.md, the changelog, the layer's node in docs/architecture.md's
picture, and whatever the build asks for. In the rename's own commit, the "-s ours" below would take it back, with no
conflict to tell of it. A build folder from before keeps the texts' old headers: delete build/<preset>/text.

A branch that was begun before that commit joins in this order (tried on copies of two branches, 2026-12-25: no
conflict by the rename). Each step only once the one before it has succeeded:

    git merge <the commit before the rename>        as any merge
    python docs/drafts/structure/rename_model.py
    sh tools/format.sh
    git commit -a
    git ls-files src/model                          prints nothing, or stop here
    git merge -s ours <the rename's commit>         the branch has all of it already
    git diff --stat <the rename's commit>           the branch's own changes alone
    git merge <main>                                what came after it

With the rename made on both sides and merged at once, some fifty files conflict: each where one side changed a line
beside a renamed one.

It changes what still has the old name and nothing else, so it can run again. It stops, with nothing changed, where a
file would go where another is already.

    --list    changes nothing: prints each line that it would change, and how many
"""

import argparse
import pathlib
import re
import subprocess
import sys

OLD, NEW = "model", "song"
TEXTS = "resources/strings/en/"
CHECK = "tools/check-architecture.sh"
LEFT_ALONE = ("docs/archive/", "docs/drafts/", "external/")

# The check's rules that are named for the layer.
RULES = (
    "window-includes",
    "window-references",
    "undo-steps",
    "include-loops",
    "base-upward",
    "message-manager",
    "juce-trees",
)


def git(*args: str) -> str:
    done = subprocess.run(["git", *args], capture_output=True, encoding="utf-8")

    if done.returncode != 0:
        sys.exit(f"git {' '.join(args[:3])}: {done.stderr.strip()}")

    return done.stdout


def tracked(*paths: str) -> list[str]:
    return [path for path in git("ls-files", "-z", "--", *paths).split("\0") if path]


def find_moves() -> list[tuple[str, str]]:
    """Each file that has the old name in its path, with where it goes."""
    moves = [(path, f"src/{NEW}/" + path.removeprefix(f"src/{OLD}/")) for path in tracked(f"src/{OLD}")]
    moves += [
        (path, f"{TEXTS}{NEW}-" + path.removeprefix(f"{TEXTS}{OLD}-"))
        for path in tracked(TEXTS)
        if path.startswith(f"{TEXTS}{OLD}-")
    ]
    return moves


def make_changes() -> list[tuple[re.Pattern[str], str]]:
    """What is written anew in every file. A path is one only where nothing of a name stands before it."""
    folders = {path.split("/")[2] for path in tracked(f"src/{OLD}", f"src/{NEW}") if path.count("/") > 2}
    areas = {
        re.sub(rf"^({OLD}|{NEW})-|\.json$", "", path.removeprefix(TEXTS))
        for path in tracked(TEXTS)
        if re.match(rf"({OLD}|{NEW})-", path.removeprefix(TEXTS))
    }
    one_of = lambda names: "(" + "|".join(sorted(names, key=lambda name: (-len(name), name))) + ")"
    whole = r"(?![\w-])"
    pad = " " * (len(OLD) - len(NEW))
    return [
        (re.compile(rf"\bsrc/{OLD}{whole}"), f"src/{NEW}"),
        (re.compile(rf"(?<![\w/.-]){OLD}/(?={one_of(folders)}{whole})"), f"{NEW}/"),  # an include, or a path from src/
        (re.compile(rf"(?<=`){OLD}/(?=`)"), f"{NEW}/"),  # the folder's own name, in the docs' lists of layers
        (re.compile(rf"\bphazite_{OLD}\b"), f"phazite_{NEW}"),
        # An area of texts, not a finding of an audit's ("model-project 3").
        (re.compile(rf"(?<![\w-]){OLD}-{one_of(areas)}{whole}(?! \d)"), rf"{NEW}-\1"),
        (re.compile(rf"(?<![\w-]){OLD}-(?=<folder>|\*)"), f"{NEW}-"),
        (re.compile(rf"\btext::{OLD}::"), f"text::{NEW}::"),
        # A rule's name, with the column after it kept where it was in a table.
        (re.compile(rf"(?<![\w-]){OLD}-{one_of(RULES)}(?=  )"), rf"{NEW}-\1" + pad),
        (re.compile(rf"(?<![\w-]){OLD}-{one_of(RULES)}{whole}"), rf"{NEW}-\1"),
        (re.compile(rf"\bimmer-outside-{OLD}(?=  )"), f"immer-outside-{NEW}" + pad),
        (re.compile(rf"\bimmer-outside-{OLD}{whole}"), f"immer-outside-{NEW}"),
    ]


# In the check's own script the layer's name stands alone in lists, patterns and comparisons, and its examples have
# folders of their own. "The model", "a model function" and "the model files" are sentences. And a file's path in the
# folder is what comes after the folder's length.
CHECK_CHANGES = [
    (re.compile(rf"(?<=[\"</]){OLD}/"), f"{NEW}/"),
    (
        re.compile(rf'(?<=index\(f, "src/{NEW}/"\) == 1\) rest = substr\(f, ){len(f"src/{OLD}/") + 1}(?=\))'),
        str(len(f"src/{NEW}/") + 1),
    ),
    (re.compile(rf"(?<![\w/.-])(?<![Tt]he )(?<!\ba ){OLD}(?![\w/.-])"), NEW),
]


def main() -> None:
    arguments = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    arguments.add_argument("--list", action="store_true", help="print each line that would change, and change nothing")
    only_list = arguments.parse_args().list

    if not pathlib.Path("src").is_dir() or not pathlib.Path(TEXTS).is_dir():
        sys.exit("Run it from the repository's root.")

    if not only_list and git("status", "--porcelain", "--untracked-files=no", "--ignore-submodules=all").strip():
        sys.exit("The tree has changes: commit them first, so that the rename can be told apart from them.")

    moves = find_moves()
    taken = [new for _, new in moves if pathlib.Path(new).exists()]

    if taken:
        sys.exit("These are there already, and each has a file with the old name too:\n  " + "\n  ".join(taken))

    changes = make_changes()
    num_lines = num_files = 0

    for path in tracked():
        if path.startswith(LEFT_ALONE) or not pathlib.Path(path).is_file():
            continue

        was = pathlib.Path(path).read_bytes()

        if OLD.encode() not in was or b"\0" in was:
            continue

        try:
            text = was.decode("utf-8")
        except UnicodeDecodeError:
            print(f"Left as it is, not UTF-8: {path}")
            continue

        lines = text.split("\n")

        for number, line in enumerate(lines):
            changed = line

            for pattern, new in changes + (CHECK_CHANGES if path == CHECK else []):
                changed = pattern.sub(new, changed)

            if changed != line:
                num_lines += 1
                lines[number] = changed

                if only_list:
                    print(f"{path}:{number + 1}: {changed.strip()}")

        now = "\n".join(lines).encode("utf-8")

        if now != was:
            num_files += 1

            if not only_list:
                pathlib.Path(path).write_bytes(now)

    if not only_list:
        for old, new in moves:
            pathlib.Path(new).parent.mkdir(parents=True, exist_ok=True)
            git("mv", old, new)

        git("add", "--update")

        # Git leaves the folders it has emptied: they go, but one with a file that isn't git's.
        folders = [path for path in pathlib.Path(f"src/{OLD}").rglob("*") if path.is_dir()]

        for folder in sorted(folders, key=lambda path: -len(path.parts)) + [pathlib.Path(f"src/{OLD}")]:
            if folder.is_dir() and not any(folder.iterdir()):
                folder.rmdir()

    print(f"{len(moves)} files renamed, {num_lines} lines in {num_files} files changed")


main()
