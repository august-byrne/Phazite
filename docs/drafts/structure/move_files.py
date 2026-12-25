#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Moves files of this repository to other folders by a plan, with all that names them: #include lines, the lists in
CMakeLists.txt, the tables in the READMEs, and the paths in comments, docs and scripts. It changes nothing else.

    python docs/drafts/structure/move_files.py <plan> [--check] [--again]

Run it from the repository's root, with Python 3.11 or newer; it takes the files as they stand there. --check says all that
it would do and writes nothing. --again finishes a move that was made before, after a merge with a branch that was begun
earlier: git moves what that branch changed in the files that went, and --again changes what it added that still names an old
place, and moves what it added that the plan sends on. A file that is at its new place stays there.

Before it writes, it works out the whole new tree and stops at whatever is wrong: a file of the plan that is missing, a new
place that is taken, a file of a folder that the plan doesn't know, a row it can't move. Then it proves from the old tree and
the new one that nothing else changed: each line that differs is an include, an entry of CMakeLists.txt, a row of a README's
table or a path in text, and all of them are printed, in groups with counts. Last it lists the lines that may still name an
old place, for someone to read: those it leaves alone, as it does what is history (HISTORY below).

The plan is a TOML file. All but one of [files] and [[folders]] may be left out.

    leave = ["docs/plans/", "docs/old.md"]    # more files and folders whose text stays as it is
    lower_budgets = true                      # end with "sh tools/check-architecture.sh --update": a count below its
                                              # budget fails that check too

    [files]                                   # a file and its new place, from the root
    "src/a/One.h" = "src/b/One.h"

    [[folders]]                               # a folder's files, each to the same name in another folder
    from = "src/a/"
    to = "src/c/"
    go = ["Two.*", "internal/"]               # names from the folder: * is any part of a name, and a / at the end all
    stay = ["Three.h"]                        # of a folder
    unknown = "stop"                          # a file that neither names, nor [files]: "stop" (it is named, and nothing
                                              # is written), "go" or "stay"

    [[rows]]                                  # where a file's row goes in its README's table, else at the table's end
    file = "src/b/One.h"                      # by its new place
    after = "src/b/Zero.h"                    # after another file's row
    text = '''| `One.h` | What it holds. |'''  # the row, where the old one names a file that stays as well: an edit
                                              # says what stays of that one

    [[edits]]                                 # lines changed by hand in any file, a script's too: whole lines, there once
    file = "docs/a.md"                        # by its old place, if it goes
    old = '''The line as it is.'''
    new = '''The line in its place.'''        # with the paths as they are after the move

    [[new]]                                   # a file made: the README of a new layer, with a section and an empty table
    file = "src/c/README.md"                  # for each folder that rows go to; the section of a folder that moves whole
    text = '''...'''                          # comes by itself, to its end

How it writes what it changes:
- An include by a path from src/ stays one. A short one (a name beside the file, or internal/<name>) stays short while it
  leads to the file. Two files that the move brings together include each other in the short form, as the repository writes
  it; a header in internal/ has its neighbours by their path. A block of includes that was in clang-format's order is put in
  that order again.
- An entry of CMakeLists.txt stays in its list, and goes to its place by name among its new folder's files. A folder that the
  list doesn't have yet comes after the one before it by name, with its files in the order they had.
- A path in text stays the kind it was: from the root, from src/, or from the file's own area (internal/<name>); in a README,
  from the README's folder or its section's ("## <folder>/"). One that breaks after a slash, over two lines, stays broken.
"""

import argparse
import bisect
import collections
import dataclasses
import functools
import os
import posixpath
import re
import subprocess
import sys
import tomllib

HISTORY = ["docs/archive/", "docs/changelog.md", "docs/drafts/", "tests/golden/"]
BUDGETS = "tools/architecture-budget.txt"
EXTENSION = r"\.(?:c|cc|cpp|cxx|h|hh|hpp|hxx|inl|ipp|mm)"


remember = functools.lru_cache(maxsize=None)  # for what is asked of the same paths and texts again and again


class Stop(Exception):
    """What is wrong, each problem a text."""


def git(*arguments):
    return subprocess.run(["git", *arguments], capture_output=True, check=True).stdout.decode("utf-8")


@remember
def folder_of(path):
    return posixpath.dirname(path)


@remember
def name_of(path):
    return posixpath.basename(path)


@remember
def stem_of(path):
    """A path to the first dot of the file's name: what X.h and X.cpp share, and what X.* stands for."""
    return posixpath.join(folder_of(path), name_of(path).split(".")[0])


@remember
def join(folder, name):
    return posixpath.normpath(posixpath.join(folder, name))


def within(path, folder):
    """The path from a folder that it is under, or None."""
    return path[len(folder) + 1 :] if folder and path.startswith(folder + "/") else None


@remember
def area_of(path):
    """The folder that a file's comments name its neighbours from: its own, or the one that its internal/ is in."""
    folder = folder_of(path)
    return folder_of(folder) if name_of(folder) == "internal" else folder


@remember
def is_source(path):
    return re.search(EXTENSION + "$", path) is not None


@remember
def is_readme(path):
    """Whether it is a folder's README, whose names are from that folder."""
    return name_of(path) == "README.md" and folder_of(path) != ""


# ----------------------------------------------------------------------------------------------------------------------
# The plan and the tree


class Tree:
    """The files git tracks (git add -N is enough), as they stand in the working folder, without the submodules."""

    def __init__(self):
        listed = [entry.split("\t", 1) for entry in git("ls-files", "-s", "-z").split("\0") if entry]
        self.files = sorted({path for what, path in listed if what.startswith("100") and os.path.isfile(path)})
        self.known = set(self.files)
        self.text = {}

        for path in self.files:
            with open(path, "rb") as f:
                data = f.read()

            if b"\0" not in data:
                try:
                    self.text[path] = data.decode("utf-8")
                except UnicodeDecodeError:
                    pass


class Plan:
    """The plan's own words; find_moves() works its moves out with the tree."""

    KEYS = {
        "folders": {"from", "to", "go", "stay", "unknown"},
        "rows": {"file", "after", "text"},
        "edits": {"file", "old", "new"},
        "new": {"file", "text"},
    }

    def __init__(self, path):
        try:
            with open(path, "rb") as f:
                data = tomllib.load(f)
        except (OSError, tomllib.TOMLDecodeError) as error:
            raise Stop(f"{path}: {error}") from error

        unknown = data.keys() - self.KEYS.keys() - {"leave", "lower_budgets", "files"}
        unknown |= {f"{key}.{word}" for key, words in self.KEYS.items() for item in data.get(key, []) for word in item.keys() - words}

        if unknown:
            raise Stop(f"{path}: I don't know {', '.join(sorted(unknown))}.")

        self.files, self.folders = data.get("files", {}), data.get("folders", [])
        self.leave = HISTORY + data.get("leave", [])
        self.lower_budgets = data.get("lower_budgets", False)
        self.rows = {row["file"]: row for row in data.get("rows", [])}
        self.new = {item["file"]: item["text"].strip("\n") + "\n" for item in data.get("new", [])}
        self.edits = collections.defaultdict(list)

        for item in data.get("edits", []):
            self.edits[item["file"]].append((item["old"].strip("\n").split("\n"), item["new"].strip("\n").split("\n")))

    def leaves(self, path):
        return any(path == name or (name.endswith("/") and path.startswith(name)) for name in self.leave)

    def keep_what_is_left(self, tree, moves):
        """Takes out what an earlier run has done: the rows of files that went, the files made, and the edits. And puts in what a
        merge left: a file that went is listed in CMakeLists.txt at one place."""
        went = {old: new for old, new in moves.items() if old not in tree.known}
        self.rows = {path: row for path, row in self.rows.items() if path not in went.values()}
        self.new = {path: text for path, text in self.new.items() if path not in tree.known}
        edits, notes = collections.defaultdict(list), []

        for file, pairs in self.edits.items():
            file = went.get(file, file)
            text = "\n" + tree.text.get(file, "") + "\n"

            for was, now in pairs:
                if "\n%s\n" % "\n".join(was) in text:
                    edits[file].append((was, now))
                elif "\n%s\n" % "\n".join(now) not in text:
                    notes.append(f"[[edits]] {file}: neither the old lines nor the new are there: read what is.\n      " + "\n      ".join(now))

        entries = {match[1]: line for line in tree.text["CMakeLists.txt"].split("\n") for match in [ENTRY.fullmatch(line)] if match}
        twice = [old for old, new in went.items() if old in entries and new in entries and ")" not in entries[old]]
        edits["CMakeLists.txt"] += [([entries[old]], []) for old in twice]
        notes += ["CMakeLists.txt listed these at their new places too: " + ", ".join(twice)] if twice else []
        self.edits = edits
        return notes


def find_moves(plan, tree, again=False):
    """Every file that goes: its old path -> its new one. With `again`, those that went before are among them: their old
    paths aren't in the tree."""
    moves, problems = dict(plan.files), []

    for folder in plan.folders:
        old, new, unknown, chosen = folder["from"], folder["to"], folder.get("unknown"), {}
        inside = [f[len(old) :] for f in tree.files if f.startswith(old)]
        there = [f[len(new) :] for f in tree.files if f.startswith(new)] if again else []

        if not (old.endswith("/") and new.endswith("/")) or unknown not in ("stop", "go", "stay"):
            problems.append(f'[[folders]] {old}: "from" and "to" end with /, and "unknown" is stop, go or stay.')
            continue

        for word in ("go", "stay"):
            for name in folder.get(word, []):
                pattern = re.escape(name).replace(r"\*", "[^/]*") + (".*" if name.endswith("/") else "")
                found = [f for f in inside if re.fullmatch(pattern, f)]
                before = [f for f in there if word == "go" and re.fullmatch(pattern, f)]
                problems += [] if found or before else [f"{old}{name}, which is to {word}, isn't there."]
                problems += [f"{old}{f} is both to go and to stay." for f in found if chosen.get(f, word) != word]
                chosen.update(dict.fromkeys(found, word))
                moves.update({old + f: new + f for f in before})

        for name in inside:
            word = chosen.get(name, unknown)

            if word == "stop" and old + name not in plan.files:
                problems.append(f"{old}{name} isn't in the plan: say whether it goes or stays.")
            elif word == "go" and old + name not in plan.files:
                moves[old + name] = new + name

        if unknown == "go":
            moves.update({old + f: new + f for f in there if old + f not in tree.known and old + f not in moves})

    went = {old for old, new in moves.items() if old not in tree.known and new in tree.known}

    if moves and len(went) == len(moves) and not again:
        raise Stop("Every file of the plan is at its new place already: it has been run here. (--again: after a merge.)")

    there = {f.lower(): f for f in tree.files}
    places = collections.Counter(new.lower() for new in moves.values())

    for old, new in moves.items():
        if again and old in went:
            continue
        if old not in tree.known:
            problems.append(f"{old} isn't there." + (f" (Its new place, {new}, is taken.)" if new in tree.known else ""))
        elif there.get(new.lower(), old) not in moves:
            problems.append(f"{old} can't go to {new}: {there[new.lower()]} is there.")
        if places[new.lower()] > 1:
            problems.append(f"{old} goes to {new}, and so does another file.")
        if join("", new) != new or new.startswith("../") or posixpath.splitext(old)[1] != posixpath.splitext(new)[1]:
            problems.append(f"{old} can't be {new}.")

    if not again:
        problems += [f"{path}, which the plan makes, is there already." for path in plan.new if path in tree.known]
        problems += [f"{path}, which the plan edits, isn't there." for path in plan.edits if path not in tree.text]

    problems += [f"[[rows]] {path}: no file goes there." for path in plan.rows if path not in moves.values()]
    problems += [] if moves else ["The plan moves nothing."]

    if problems:
        raise Stop(*problems)

    return moves


# ----------------------------------------------------------------------------------------------------------------------
# Paths in text


class Units:
    """What a text can name, with its path after the move: each file, each X that stands for all of X.*, and each folder.
    An X or a folder whose files part isn't here."""

    def __init__(self, tree, moves):
        self.files = {**{f: f for f in tree.files}, **moves}
        stems, folders = collections.defaultdict(set), collections.defaultdict(set)

        for old, new in self.files.items():
            stems[stem_of(old)].add(stem_of(new))
            folder = folder_of(old)

            while folder:
                name = within(old, folder)
                folders[folder + "/"].add(new[: -len(name)] if new.endswith("/" + name) else None)
                folder = folder_of(folder)

        self.stems = {old: next(iter(new)) for old, new in stems.items() if len(new) == 1 and old not in self.files}
        self.folders = {old: next(iter(new)) for old, new in folders.items() if len(new) == 1 and None not in new}
        self.all = {**self.files, **self.stems, **self.folders}
        self.moved = {old: new for old, new in self.all.items() if old != new}

    def new_folder(self, folder):
        return self.folders.get(folder + "/", folder + "/")[:-1]


@dataclasses.dataclass(frozen=True)
class Place:
    """Where a text stands: in a file and, in a README, in the section of a folder."""

    file: str
    section: str = ""

    def name(self, kind, path):
        """What a path is called here, from the root, from src/, from the file's area or from the section's folder; or None."""
        if kind == "root":
            return path
        if kind == "src":
            return within(path, "src")
        if kind == "section":
            return within(path, self.section) if is_readme(self.file) else None

        name = within(path, area_of(self.file))
        return name if name is None or is_readme(self.file) or "/" in name.rstrip("/") else None  # else it says no folder


@remember
def find_new_names(units, before, after):
    """What a text at `before` calls things that it must call otherwise at `after`: name -> new name; and their pattern."""
    names, taken = {}, set()

    for old, new in (units.moved if before == after else units.all).items():
        for kind in ("section", "folder", "src", "root"):
            name = before.name(kind, old)
            rest = ".*" if old in units.stems and "/" not in (name or "/") else ""  # X alone is a word: X.* is the files

            if name is None or name + rest in taken:
                continue  # what is nearer has the name

            taken.add(name + rest)
            ways = {"section": ["section", "folder"], "folder": ["folder"], "src": ["src"], "root": []}[kind]
            ways += ["src"] if kind in ("section", "folder") and not is_readme(after.file) else []
            new_name = next((n for n in (after.name(way, new) for way in ways) if n is not None), new)

            if new_name != name:
                names[name + rest] = new_name + rest

    return names, make_pattern(names)


BREAK = re.compile(r"\n[ \t]*(?://+|#+|\*)?[ \t]*")  # where a path breaks after a slash, with the comment's next mark


def make_pattern(names):
    """What finds these names in a text, the longest first."""

    def pattern(name):
        start = "" if "/" in name else "(?<=`)"  # a file's name alone counts only as code, which READMEs write it as
        end = "" if name.endswith("/") else r"(?![\w-])" if "." in name_of(name) else r"(?![\w/-])"
        return start + re.escape(name[:-1]).replace("/", "/(?:%s)?" % BREAK.pattern) + re.escape(name[-1]) + end

    longest_first = sorted(names, key=lambda name: (-len(name), name))
    return re.compile(r"(?<![\w./\\-])(?:%s)" % "|".join(map(pattern, longest_first)))


def rename(text, names, pattern, stays=lambda position: False):
    """A text with these names in their new words, but for those at positions that stay."""

    def new_words(match):
        if stays(match.start()):
            return match.group()

        broken = BREAK.search(match.group())

        if broken is None:
            return names[match.group()]

        first, second = match.group()[: broken.start()], match.group()[broken.end() :]
        new = names[first + second]
        cut = len(new) - len(second) if new.endswith("/" + second) else len(first) if new.startswith(first) else 0
        cut = cut or new.rstrip("/").rfind("/") + 1
        return new[:cut] + broken.group() + new[cut:]

    return pattern.sub(new_words, text) if names else text


def rename_links(text, units, before, after):
    """A text with its names that begin with ../ in their new words."""

    def new_words(match):
        path = join(folder_of(before.file), match[0]) + ("/" if match[0].endswith("/") else "")
        new = units.all.get(path)

        if new is None or join(folder_of(after.file), match[0]) == join("", new):
            return match[0]

        return posixpath.relpath(new, folder_of(after.file)) + ("/" if new.endswith("/") else "")

    return re.sub(r"(?<![\w./\\-])(?:\.\./)+(?:[\w-]+|\.(?=\w)|/)+", new_words, text)


# ----------------------------------------------------------------------------------------------------------------------
# Includes

INCLUDE = re.compile(r'([ \t]*#[ \t]*(?:include|import)[ \t]*)(["<])([^">\n]+)([">])(.*)')
CODE = re.compile(
    r"""(?P<include>^[ \t]*\#[ \t]*(?:include|import)\b[^\n]*)
      | //[^\n]* | /\*.*?\*/
      | (?<!\w)(?:u8|[uUL])?R"(?P<tag>[^()\s\\]{0,16})\(.*?\)(?P=tag)"
      | "(?:\\.|[^"\\\n])*" | (?<!\w)'(?:\\.|[^'\\\n])*'""",
    re.S | re.M | re.X,
)


@remember
def find_includes(text):
    """The numbers, from 0, of the lines with an include that a compiler reads: none in a comment or in a raw string."""
    if "/*" not in text and 'R"' not in text:  # then no line is inside anything
        return {i for i, line in enumerate(text.split("\n")) if re.match(r"[ \t]*#[ \t]*(?:include|import)\b", line)}

    found, number, at = set(), 0, 0

    for match in CODE.finditer(text):
        if match["include"] is not None:
            number += text.count("\n", at, match.start())
            at = match.start()
            found.add(number)

    return found


def find_target(files, includer, mark, name):
    """The file that an include leads to: one beside the includer first, if it is in quotes, then one from src/."""
    near, far = join(folder_of(includer), name), join("src", name)
    return near if mark == '"' and near in files else far if far in files else None


def write_include(name, includer, target, new_includer, new_target):
    """What an include of a file calls it, once both are at their new places."""
    here = folder_of(new_includer)
    was_short = join(folder_of(includer), name) == target

    if was_short and join(here, name) == new_target:
        return name

    were_near = folder_of(target) in (folder_of(includer), folder_of(includer) + "/internal")
    are_near = folder_of(new_target) in (here, here + "/internal") and name_of(here) != "internal"

    if new_target.startswith("src/") and not (are_near and (was_short or not were_near)):
        return within(new_target, "src")

    return posixpath.relpath(new_target, here)


def sort_includes(lines, file, is_first):
    """A block of includes as clang-format orders it: the header of the file's own name, those in quotes, those in <>."""
    seeks_own = is_first and re.search(r"\.(?:c|cc|cpp|cxx|mm)$", file) is not None
    keys = []

    for line in lines:
        _, mark, name, end, _ = INCLUDE.fullmatch(line).groups()
        rank = 3 if mark == "<" or re.match("(gtest|gmock|isl|json)/", name) else 1

        if seeks_own and mark == '"' and re.match(re.escape(name_of(name).rsplit(".", 1)[0]) + r"(Test)?\.", name_of(file), re.I):
            rank, seeks_own = 0, False

        keys.append((rank, mark + name + end))

    return [line for _, line in sorted(zip(keys, lines), key=lambda item: item[0])]


def change_includes(text, old_file, new_file, files, moves, notes):
    lines, includes, i, is_first = text.split("\n"), find_includes(text), 0, True

    def change(line):
        match = INCLUDE.fullmatch(line)
        target = match and find_target(files, old_file, match[2], match[3])

        if target is None or (target not in moves and old_file == new_file):
            return line

        name = write_include(match[3], old_file, target, new_file, moves.get(target, target))
        return match[1] + match[2] + name + match[4] + match[5]

    while i < len(lines):
        end = i

        while end in includes:
            end += 1

        old = lines[i:end]
        new = [change(line) for line in old]

        if new != old and all(map(INCLUDE.fullmatch, old)) and sort_includes(old, old_file, is_first) == old:
            new = sort_includes(new, new_file, is_first)
        elif new != old:
            notes.append(f"{new_file}:{i + 1}: these includes weren't in clang-format's order: they stay in the one they had.")

        lines[i:end] = new
        is_first = is_first and not old
        i = end + 1

    return "\n".join(lines)


# ----------------------------------------------------------------------------------------------------------------------
# CMakeLists.txt

ENTRY = re.compile(r'[ \t]+([^\s()#"$]+%s)\)?[ \t]*' % EXTENSION)


def find_lists(lines):
    """The lists of target_sources() with a file a line: the numbers of the first line of each and of the one after it."""
    found, start = [], None

    for i, line in enumerate(lines):
        if start is None and re.match(r"\s*target_sources\s*\([^)#]*$", line):
            start = i + 1
        elif start is not None and ")" in line.split("#")[0]:
            found.append((start, i + 1))
            start = None

    return found


def move_entries(text, moves):
    lines = text.split("\n")

    for start, end in find_lists(lines):
        block = [(match and match[1], line.rstrip()) for line in lines[start:end] for match in [ENTRY.fullmatch(line)]]
        going = {path: line for path, line in block if path in moves}

        if not going:
            continue
        if not block[-1][1].endswith(")"):
            raise Stop(f"CMakeLists.txt:{end}: I can't read how this list ends.")

        block[-1] = (block[-1][0], block[-1][1][:-1])  # without the list's own bracket
        items = [item for item in block if item[0] not in moves]
        had = {folder_of(path) for path, _ in items if path}

        for path in going:
            place = find_entry_place([p for p, _ in items], moves[path], had)
            items.insert(place, (moves[path], going[path].rstrip(")").replace(path, moves[path])))

        lines[start:end] = [line for _, line in items[:-1]] + [items[-1][1] + ")"]

    return "\n".join(lines)


def find_entry_place(paths, path, had):
    """Where a file goes among a list's paths, of which None is a comment. `had` are the folders that the list had."""
    folder = folder_of(path)
    beside = [i for i, p in enumerate(paths) if p and folder_of(p) == folder]

    if beside and folder in had:
        before = [i for i in beside if paths[i].lower() < path.lower()]
        return max(before, key=lambda i: paths[i].lower()) + 1 if before else beside[0]
    if beside:
        return beside[-1] + 1

    # A folder that is new here: among those beside it by name, an internal/ after the files of its own area.
    while folder:
        name, folder = name_of(folder).lower(), folder_of(folder)
        siblings = collections.defaultdict(list)

        for i, p in enumerate(paths):
            if p and within(p, folder):
                siblings[folder_of(within(p, folder).lower()).split("/")[0]].append(i)

        if siblings:
            before = [sibling for sibling in siblings if sibling < name]
            return siblings[max(before)][-1] + 1 if before else siblings[min(siblings)][0]

    raise Stop(f"CMakeLists.txt: I don't know where {path} goes in its list.")


# ----------------------------------------------------------------------------------------------------------------------
# The READMEs


def find_sections(file, lines, files):
    """A README's sections: the folder that the names in each are from, and the numbers of its first line and of the one
    after it. "## <folder>/" is the heading of a folder's; any other's names are from the README's own folder."""
    starts = [0] + [i for i, line in enumerate(lines) if i and re.match("#{1,6} ", line)]

    for start, end in zip(starts, starts[1:] + [len(lines)]):
        match = re.fullmatch(r"## ([\w./-]+)/", lines[start])
        folder = join(folder_of(file), match[1]) if match else ""
        yield folder if folder and any(within(f, folder) for f in files) else folder_of(file), start, end


def find_row_files(line, folder, files):
    """The files that a table's row is about: those that its first cell names."""
    names = re.findall("`([^`]+)`", line.split("|")[1]) if line.startswith("| `") else []
    paths = [join(folder, name) for name in names]
    return {f for path in paths for f in files if f == path or (path.endswith(".*") and f.startswith(path[:-1]))}


def find_readme(path, files):
    """The README nearest to a file, which its row is in."""
    folder = folder_of(path)

    while folder and folder + "/README.md" not in files:
        folder = folder_of(folder)

    return folder and folder + "/README.md"


class Pages:
    """The READMEs, as they become: the lines of each, each with the folder that its names are from."""

    def __init__(self, files):
        self.files, self.lines = files, {}

    def find_table(self, file, folder):
        """The numbers of the lines that are a README's table about a folder."""
        return [i for i, (section, line) in enumerate(self.lines[file]) if section == folder and line.startswith("|")]

    def find_home(self, path):
        """The README and the folder in whose table a file's row goes, or None."""
        file, folder = find_readme(path, self.files), folder_of(path)

        while file and within(folder + "/", folder_of(file)) is not None:
            if self.find_table(file, folder):
                return file, folder

            folder = folder_of(folder)

        return None


def move_rows(readmes, plan, tree, moves, units):
    """The READMEs' new texts, from their texts and the numbers of the lines that the plan gave: the rows of files that go
    in their new folders' tables, the section of a folder that moves whole in its new README, and all names in their new
    words."""
    files = {moves.get(f, f) for f in tree.files} | set(plan.new)
    pages, rows, sections, problems = Pages(files), [], [], []

    def rewrite(lines, before, after):
        text = rename("\n".join(lines), *find_new_names(units, before, after))
        return rename_links(text, units, before, after).split("\n")

    for file, (text, given) in readmes.items():
        new_file, lines = moves.get(file, file), text.split("\n")
        page = pages.lines[new_file] = []

        for folder, start, end in find_sections(file, lines, tree.known | files):
            new_folder = units.new_folder(folder)

            if folder not in (new_folder, folder_of(file)) and not plan.leaves(file):
                sections.append((lines[start:end], Place(file, folder), new_folder))
                continue

            before, after, run = Place(file, folder), Place(new_file, new_folder), []

            for i in range(start, end + 1):
                about = find_row_files(lines[i], folder, tree.known) if i < end else set()
                gone = about & moves.keys() if not plan.leaves(file) else set()

                if run and (i == end or gone or i in given):
                    page += [(new_folder, line) for line in rewrite(run, before, after)]
                    run = []
                if i == end:
                    break
                if gone and (gone != about or len({area_of(moves[f]) for f in gone}) > 1):
                    problems.append(f"{file}: this row names files that part ({', '.join(sorted(gone))}): give each its row, "
                                    f"with [[edits]] and [[rows]].\n      {lines[i]}")
                elif gone:
                    rows.append(({moves[f] for f in gone}, None if i in given else before, lines[i]))
                elif i in given or plan.leaves(file):
                    page.append((new_folder, lines[i]))
                else:
                    run.append(lines[i])

    for lines, before, folder in sections:
        file = find_readme(folder + "/x", files)

        if not file or any(section == folder for section, _ in pages.lines[file]):
            problems.append(f"{before.file}: the section of {before.section}/ goes whole, and {file or 'no README'} can't take it.")
            continue

        page, after = pages.lines[file], Place(file, folder)
        heading = f"## {within(folder, folder_of(file))}/"
        lines = [heading] + rewrite([line for line in lines[1:]], before, after)

        while lines[-1] == "":
            lines.pop()

        page[-1:] = [(folder_of(file), "")] + [(folder, line) for line in lines] + [(folder, "")]

    # The plan's rows first, in its order, as one may go after another; the others to the ends of their tables.
    rows += [({path}, None, row["text"]) for path, row in plan.rows.items() if "text" in row]
    order = {path: i for i, path in enumerate(plan.rows)}
    rows.sort(key=lambda row: min(order.get(f, len(order)) for f in row[0]))

    for about, before, line in rows:
        path = min(about, key=lambda f: order.get(f, len(order)))
        home = pages.find_home(path)

        if home is None:
            problems.append(f"{path}: no README has a table for its row. Make one, with [[edits]] or [[new]].\n      {line}")
            continue

        file, folder = home
        table, after = pages.find_table(file, folder), plan.rows.get(path, {}).get("after")
        place = table[-1]

        if after is not None:
            found = [i for i in table if after in find_row_files(pages.lines[file][i][1], folder, files)]
            problems += [] if found else [f"[[rows]] {path}: {file} has no row of {after} in the table of {folder}/."]
            place = (found or table)[0]

        line = rewrite([line], before, Place(file, folder))[0] if before else line
        pages.lines[file].insert(place + 1, (folder, line))

    count = collections.Counter(f for about, _, _ in rows for f in about)
    problems += [f"[[rows]] {path}: {count[path]} rows are about it, not one." for path in plan.rows if count[path] != 1]

    if problems:
        raise Stop(*problems)

    notes = [f"{file}: no row is left in the table of {folder}/."
             for file, page in pages.lines.items() for folder in dict.fromkeys(section for section, _ in page)
             if len(pages.find_table(file, folder)) == 2]
    return {file: "\n".join(line for _, line in page) for file, page in pages.lines.items()}, notes


# ----------------------------------------------------------------------------------------------------------------------
# The new tree


def edit(file, text, edits):
    """A text with the plan's lines in the place of its own, and the numbers of those."""
    lines, given = text.split("\n"), set()

    for old, new in edits:
        found = [i for i in range(len(lines)) if lines[i : i + len(old)] == old]

        if len(found) != 1:
            raise Stop(f"[[edits]] {file}: these lines are there {len(found)} times, not once:\n      " + "\n      ".join(old))

        i = found[0]
        lines[i : i + len(old)] = new
        given = {n + len(new) - len(old) if n > i else n for n in given} | set(range(i, i + len(new)))

    return "\n".join(lines), given


def make_new_tree(plan, tree, moves):
    """The text of each file after the move, by its new path, and what there is to say about them."""
    units, texts, readmes, notes = Units(tree, moves), {}, {}, []
    names_any = re.compile("|".join({re.escape(name_of(old.rstrip("/"))) for old in units.moved}))

    for old, text in tree.text.items():
        new = moves.get(old, old)
        text, given = edit(old, text, plan.edits.get(old, []))

        if is_readme(old):
            readmes[old] = (text, given)
        elif plan.leaves(old) or (old == new and not names_any.search(text)):
            texts[new] = text
        else:
            lines, before, after = text.split("\n"), Place(old), Place(new)
            kept = given | (find_includes(text) if is_source(old) else set())  # the numbers of lines without paths in text

            if old == "CMakeLists.txt":
                kept |= {i for start, end in find_lists(lines) for i in range(start, end) if ENTRY.fullmatch(lines[i])}

            # The files of an area call things the same, so what changes is worked out once for each.
            names, pattern = find_new_names(units, Place(area_of(old) + "/x"), Place(area_of(new) + "/x"))
            ends = [match.start() for match in re.finditer("\n", text)]
            text = rename(text, names, pattern, lambda position: bisect.bisect_left(ends, position) in kept)

            if is_source(old):
                text = change_includes(text, old, new, units.files, moves, notes)
            else:
                text = rename_links(text, units, before, after)

            texts[new] = move_entries(text, moves) if old == "CMakeLists.txt" else text

    readmes.update({path: (text, set()) for path, text in plan.new.items() if is_readme(path)})
    texts.update({path: text for path, text in plan.new.items() if not is_readme(path)})
    pages, more = move_rows(readmes, plan, tree, moves, units)
    texts.update(pages)
    old_text = {moves.get(path, path): text for path, text in tree.text.items()}
    windows = [path for path, text in texts.items() if "\r" in text and text != old_text.get(path)]

    if windows:
        raise Stop(*(f"{path} has lines that end in CR LF: give it LF first." for path in windows))

    return texts, notes + more


# ----------------------------------------------------------------------------------------------------------------------
# The proof. It reads both trees and compares what their lines mean, in which a path, whatever words it is in, is the file it
# leads to, by its place in the end.


class Side:
    """One of the two trees, as the proof reads it. end(path) is where a file of it is in the end."""

    def __init__(self, files, end):
        self.files = {f: end(f) for f in files}
        self.short = {}  # a folder, or a file's path to the first dot of its name -> the same in the end
        places, still = collections.defaultdict(set), set()

        for old, new in self.files.items():
            a, b = old.split("/"), new.split("/")
            places[stem_of(old)].add(stem_of(new))
            still.add(stem_of(new))

            for n in range(1, max(len(a), len(b))):
                still.add("/".join(b[:-n]) + "/")

                if n < len(a):
                    places["/".join(a[:-n]) + "/"].add("/".join(b[:-n]) + "/" if a[-n:] == b[-n:] else None)

        for name, there in places.items():
            self.short[name] = name if name in still else next(iter(there)) if len(there) == 1 else None
        for name in still.union(self.files.values()):  # a text may name a new place before anything is there
            self.short.setdefault(name, name)

        self.find = remember(self.find)

    def find(self, word, rest, bases):
        """A word of a text with the file or folder that it names, or that the longest part of it does, as <path>."""
        for end in sorted({match.end() for match in re.finditer(r"[\w-]+|[./]", word)}, reverse=True):
            name = word[:end]

            if "/" not in name.rstrip("/") and "." not in name and not (word[end:] + rest).startswith(".*") or not name.strip("./"):
                continue  # a word alone names no file, nor does ../

            for base in bases:
                path = join(base, name) + ("/" if name.endswith("/") else "")
                found = self.files.get(path) or self.short.get(path)

                if found:
                    return f"<{found}>{word[end:]}"

        return word

    def read(self, text, bases):
        """What a text means: each path in it, and each file's name that is code alone, as the file it leads to."""
        return re.sub(r"(?<![\w.-])[\w.-]+/[\w./-]*|(?<=`)[\w-]+\.[\w.-]*",
                      lambda match: self.find(match[0], text[match.end() : match.end() + 2], bases), text)


@dataclasses.dataclass
class Line:
    file: str  # by its place in the end
    number: int
    text: str
    means: str
    goes: bool = False  # whether it is an entry or a row of a file that goes, so that its place may be another


def read_file(side, file, text, given=(), given_side=None):
    """The lines of a text by the part that each can't leave, in their order: (part, line). The parts are a block of includes,
    a list of CMakeLists.txt, the rows of all READMEs, a README's section, and the rest of a file. The lines that the plan
    gave are read as the new tree's in either tree."""
    own, end = folder_of(file), side.files.get(file, file)
    includes = find_includes(text) if is_source(file) else ()
    lines, section, lists, in_list, others, i = text.split("\n"), own, 0, False, 0, 0

    while i < len(lines):
        number, line, whole = i + 1, lines[i], lines[i]
        i += 1

        reader, place = (given_side, end) if line in given else (side, file)

        if number - 1 in includes:
            match = INCLUDE.fullmatch(line)
            target = match and find_target(reader.files, place, match[2], match[3])
            means = f"{match[2]}{reader.files[target]}{match[4]}{match[5]}" if target else line
            yield ("includes", end, others), Line(end, number, line, means)
            continue

        if file == "CMakeLists.txt":
            entry, was_in_list = ENTRY.fullmatch(line) if in_list else None, in_list
            in_list = in_list and ")" not in line.split("#")[0]

            if entry:
                in_the_end = side.files.get(entry[1], entry[1])
                yield ("list", lists), Line(end, number, line.strip(" )"), in_the_end, in_the_end != entry[1])

                if was_in_list == in_list:
                    continue

                line = whole = ")"
            elif re.match(r"\s*target_sources\s*\([^)#]*$", line):
                lists, in_list = lists + 1, True

        # A path that breaks after a slash is one path: its two lines are read as one.
        match = re.match(r"[ \t]*(?://+|#+|\*)?[ \t]*(?=[\w-]+[./]\w)", lines[i]) if i < len(lines) and i not in includes else None

        if match and re.search(r"[\w-]/$", line):
            line, whole, i = line + "\n" + lines[i], line + lines[i][match.end() :], i + 1

        others += 1

        if not is_readme(file):
            yield ("text", end), Line(end, number, line, reader.read(whole, (area_of(place), "", "src")))
            continue
        if re.match("#{1,6} ", line):
            section = own + "/" + line[3:-1] if re.fullmatch(r"## [\w./-]+/", line) else own

        folder = (side.short.get(section + "/") or section + "/")[:-1]
        bases = (section, own) if reader is side else (folder, folder_of(end))
        means = reader.read(whole, bases + ("", "src"))

        if line.startswith("| `"):
            goes = reader is side and any(f != side.files[f] for f in find_row_files(line, section, side.files))
            yield ("rows",), Line(end, number, line, means, goes)
        elif line:
            yield ("section", folder), Line(end, number, line, means)


def prove(plan, tree, texts, moves):
    """The lines that differ, as pairs of an old and a new one, by the kind of part they are in. It stops at one that has no
    other, or whose other means something else."""
    old_side = Side(tree.known | moves.keys(), lambda path: moves.get(path, path))
    new_side = Side(set(old_side.files.values()) | set(plan.new), lambda path: path)
    old_texts = {old_side.files[f]: (old_side, f, text) for f, text in tree.text.items()}
    old_texts.update({f: (new_side, f, text) for f, text in plan.new.items()})
    before, after, problems = collections.defaultdict(list), collections.defaultdict(list), []

    if old_texts.keys() != texts.keys():
        raise Stop("The proof failed: the new tree doesn't have the files of the old one.")

    for new, new_text in texts.items():
        side, old, text = old_texts[new]

        if text == new_text and old == new and not is_readme(new):
            for match in INCLUDE.finditer(text) if is_source(new) else ():
                target = find_target(old_side.files, old, match[2], match[3])

                if target and old_side.files[target] != find_target(new_side.files, new, match[2], match[3]):
                    problems.append(f"{new}: {match[0].strip()} leads elsewhere now.")

            continue

        for was, now in plan.edits.get(old, []):
            text = ("\n" + text + "\n").replace("\n".join(["", *was, ""]), "\n".join(["", *now, ""]), 1)[1:-1]

        given = {line for _, now in plan.edits.get(old, []) for line in now if line}

        for part, line in read_file(side, old, text, given, new_side):
            before[part].append(line)
        for part, line in read_file(new_side, new, new_text, given, new_side):
            after[part].append(line)

    for file in filter(is_readme, texts):  # a row of a file that goes is in its area's table, where its README has one
        lines, files = texts[file].split("\n"), new_side.files.keys()
        sections = list(find_sections(file, lines, files))
        folders = {folder for folder, _, _ in sections}

        for folder, i in ((folder, i) for folder, start, end in sections for i in range(start, end)):
            about = {f for base in {folder, folder_of(file)} for f in find_row_files(lines[i], base, files)}
            areas = {area_of(f) for f in about if f in moves.values()} & folders - {folder}
            problems += [f"{file}:{i + 1}: this row belongs in the table of {area}/:\n      {lines[i]}" for area in areas]

    for path, row in plan.rows.items():
        found = [line for line in after["rows",] if line.text == row.get("text")]

        if "text" in row and len(found) != 1:
            problems.append(f"[[rows]] {path}: its text is there {len(found)} times, not once.")
        elif "text" in row:
            after["rows",].remove(found[0])

    changes = collections.defaultdict(list)

    for part in sorted(before.keys() | after.keys(), key=str):
        old, new, in_order = before[part], after[part], part[0] in ("text", "section")
        lost = collections.Counter(line.means for line in old) - collections.Counter(line.means for line in new)
        made = collections.Counter(line.means for line in new) - collections.Counter(line.means for line in old)

        if lost or made:
            problems += [f"{line.file}:{line.number}: this line is lost, or means something else now:\n      {line.text}" for line in old if line.means in lost]
            problems += [f"{line.file}:{line.number}: this line is new, or meant something else:\n      {line.text}" for line in new if line.means in made]
            continue

        going = {line.means for line in old if line.goes}

        # A README's section keeps its order in whatever file it is; lists and rows keep theirs file by file.
        for file in [None] if in_order else {line.file for line in old} if part[0] != "includes" else ():
            stay = [[line.means for line in lines if file in (None, line.file) and line.means not in going] for lines in (old, new)]
            problems += [f"{new[0].file}: lines that stay don't have the order they had."] if stay[0] != stay[1] else []

        if not in_order:
            changes["blocks"] += [new[0]] if part[0] == "includes" and [line.means for line in old] != [line.means for line in new] else []
            old, new = (sorted(lines, key=lambda line: line.means) for lines in (old, new))

        changes[part[0]] += [(a, b) for a, b in zip(old, new) if a.text != b.text or a.goes]

    if problems:
        raise Stop("The proof failed: this tool would change more than it may.", *problems)

    return changes


# ----------------------------------------------------------------------------------------------------------------------
# What it says


def wrap(names, indent):
    line = ""

    for name in names:
        if line and len(line) + len(name) > 110:
            print(indent + line)
            line = ""

        line += ("" if not line else " ") + name

    print(indent + line)


def show(plan, tree, moves, changes, notes):
    going = {old: new for old, new in moves.items() if old in tree.known}
    print(f"Files: {len(going)}" + (f" ({len(moves) - len(going)} went before)" if len(going) < len(moves) else ""))

    for old, new in going.items():
        print(f"  {old} -> {new}")

    kinds = collections.defaultdict(list)

    for old, new in changes["includes"]:
        kinds[old.text.strip(), new.text.strip()].append(new.file)

    print(f"\nIncludes: {len(changes['includes'])} lines of {len({new.file for _, new in changes['includes']})} files")

    for (old, new), files in sorted(kinds.items(), key=lambda item: (-len(item[1]), item[0])):
        print(f"  {len(files)}: {old} -> {new}")
        wrap(files, "      ")

    if changes["blocks"]:
        print(f"  {len(changes['blocks'])} blocks of includes are in clang-format's order again, from:")
        wrap([f"{line.file}:{line.number}" for line in changes["blocks"]], "      ")

    print(f"\nEntries of CMakeLists.txt: {len(changes['list'])}")

    for old, new in changes["list"]:
        print(f"  {old.number}: {old.text} -> {new.number}: {new.text}")

    print(f"\nRows of the READMEs' tables: {len(changes['rows'])}")

    for old, new in changes["rows"]:
        print(f"  {old.file}:{old.number} -> {new.file}:{new.number}\n    {old.text}")
        print(f"    {new.text}" if new.text != old.text else "    (the same text)")

    words = changes["text"] + changes["section"]
    print(f"\nPaths in text: {len(words)} lines of {len({new.file for _, new in words})} files")

    for old, new in sorted(words, key=lambda pair: (pair[1].file, pair[1].number)):
        print(f"  {new.file}:{new.number}")
        print("\n".join(f"    - {line.strip()}" for line in old.text.split("\n")))
        print("\n".join(f"    + {line.strip()}" for line in new.text.split("\n")))

    given = [(file, was, now) for file, edits in plan.edits.items() for was, now in edits]
    given += [(row["file"], [], [row["text"]]) for row in plan.rows.values() if "text" in row]
    given += [(file, [], text.rstrip("\n").split("\n")) for file, text in plan.new.items()]
    print(f"\nLines that the plan gives: {sum(len(was) + len(now) for _, was, now in given)}")

    for file, was, now in given:
        print("\n".join([f"  {file}"] + [f"    - {line}" for line in was] + [f"    + {line}" for line in now]))
    for note in notes:
        print(f"\nTo know: {note}")


def show_doubts(plan, tree, texts, moves):
    """Lists the lines that someone should read: those that may still name an old place, which this tool can't tell, and those
    that are long now."""
    there = {moves.get(f, f) for f in tree.files}
    there |= {stem_of(f) for f in there}
    old_paths = {moves.get(f, f): f for f in tree.files}
    left = collections.defaultdict(set)  # a moved file's name without its extension -> the folders it left
    doubts = collections.defaultdict(dict)

    for old in moves:
        left[name_of(stem_of(old))].add(folder_of(old))

    names = "|".join(sorted(map(re.escape, left), key=len, reverse=True))
    paths = re.compile(rf"(?<![\w./\\-])((?:[\w.-]+[/\\]+)+)({names})(?![\w-])((?:\.\w+)?)")
    alone = re.compile(rf"(?<![\w./\\-])({names})\.(?:h|cpp)\b")

    for file, text in texts.items():
        old, lines = old_paths.get(file, file), text.split("\n")
        was = tree.text.get(old, "").split("\n")

        if plan.leaves(old) or (text == tree.text.get(old) and not re.search(names, text)):
            continue

        def doubt(kind, i):
            doubts[kind][f"{file}:{i + 1}: {lines[i].strip()[:200]}"] = None

        def find(names):
            """Each of these names, with the number of its line, from 0, and its line after the one before."""
            for match in names.finditer(text):
                i = text.count("\n", 0, match.start())

                if not is_source(file) or i not in find_includes(text):
                    yield match, i, " ".join(lines[i - 1 : i + 1] if i and not lines[i].startswith("|") else lines[i : i + 1])

        for match, i, near in find(paths):
            name = re.sub(r"[/\\]+", "/", match[1]) + match[2]
            folders = ["", "src", "/".join(file.split("/")[:2]), area_of(file)] + [folder_of(new) for new in moves.values() if is_readme(file)]
            folders += [join(base, folder) for folder in re.findall(r"[\w./-]+/", near) for base in ("", "src")]  # what it goes on from
            folders += [area_of(folder + "/x") for folder in folders]

            if name_of(folder_of(name)) in map(name_of, left[match[2]]) and not any(
                    join(folder, name + end) in there for folder in folders for end in ("", match[3])):
                doubt("A path that leads nowhere", i)

        for match, i, near in find(alone):
            if any(re.search(rf"(?<![\w.-]){re.escape(within(folder, 'src') or folder)}\b", near) for folder in left[match[1]]):
                doubt("A moved file's name alone, after the path of the folder that it left", i)

        if text != tree.text.get(old):
            longest = max([140 if is_source(file) else 120, *map(len, was)])

            for i in (i for i, line in enumerate(lines) if len(line) > longest and not line.startswith("|")):
                doubt("A line longer than its file's others", i)

    print(f"\nTo read: {sum(map(len, doubts.values()))} lines, which are left as they are")

    for title, lines in doubts.items():
        print("\n".join([f"  {title}: {len(lines)}"] + [f"    {line}" for line in lines]))


# ----------------------------------------------------------------------------------------------------------------------


def write(plan, tree, texts, moves):
    for old, new in moves.items():
        if old in tree.known:
            os.makedirs(folder_of(new) or ".", exist_ok=True)
            git("mv", old, new)

    old_texts = {moves.get(path, path): text for path, text in tree.text.items()}

    for path, text in texts.items():
        if text != old_texts.get(path):
            os.makedirs(folder_of(path) or ".", exist_ok=True)

            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(text)

    if plan.new:
        git("add", "-N", *plan.new)
    if Tree().text != texts:
        raise Stop("The files as they are now aren't what was worked out: see git status and git diff.")


def lower_budgets():
    def read():
        with open(BUDGETS, encoding="utf-8", newline="") as f:
            return f.read().split("\n")

    before = read()
    check = subprocess.run(["sh", "tools/check-architecture.sh", "--update"], capture_output=True, encoding="utf-8")
    after = read()

    if check.returncode != 0 or len(before) != len(after):
        raise Stop("The files are moved, but the architecture check isn't content:\n" + check.stdout + check.stderr)

    print("\nBudgets lowered:" + (" none" if before == after else ""))

    for old, new in zip(before, after):
        if old != new:
            (rule, was), (same, now) = old.split()[:2], new.split()[:2]

            if rule != same or int(now) >= int(was):
                raise Stop(f"{BUDGETS}: this isn't a lower budget: {new}")

            print(f"  {rule} {was} -> {now}")


def main():
    parser = argparse.ArgumentParser(description="Moves files by a plan, with all that names them. The top of this file says how.")
    parser.add_argument("plan")
    parser.add_argument("--check", action="store_true", help="say what it would do, and write nothing")
    parser.add_argument("--again", action="store_true", help="after a merge: take what still names the old places of files that went before")
    arguments = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")

    try:
        if git("rev-parse", "--show-prefix").strip():
            raise Stop("Run it from the repository's root.")

        plan, tree = Plan(arguments.plan), Tree()
        moves = find_moves(plan, tree, arguments.again)
        done = plan.keep_what_is_left(tree, moves) if arguments.again else []
        texts, notes = make_new_tree(plan, tree, moves)
        show(plan, tree, moves, prove(plan, tree, texts, moves), done + notes)
        show_doubts(plan, tree, texts, moves)

        if arguments.check:
            print("\nNothing is written (--check).")
            return 0

        write(plan, tree, texts, moves)

        if plan.lower_budgets and not arguments.again:
            lower_budgets()

        print("\nMoved. Now run sh tools/check-architecture.sh and sh tools/format.sh --changed.")
        return 0
    except Stop as stop:
        print("\n".join(["Stopped:"] + [f"  {problem}" for problem in stop.args]))
        return 1


if __name__ == "__main__":
    sys.exit(main())
