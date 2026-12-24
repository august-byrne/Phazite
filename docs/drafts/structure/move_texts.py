#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Moves groups of texts from one area of the strings table to another, with the code that shows them. An area is a source
folder's (resources/strings/README.md), so a text goes where the file that shows it went. It changes nothing else.

    python docs/drafts/structure/move_texts.py <plan> [--check]

Run it from the repository's root, with Python 3.11 or newer, after the files have moved. --check says all that it would do
and writes nothing.

The plan is a TOML file:

    [[move]]
    from = "model-notes"            # an area: resources/strings/<language>/model-notes.json, phazite::text::model::notes
    to = "model-base"
    groups = ["scales", "lanes"]    # keys at the top of the area's file, each with its note (scales_note)

- In the table a group goes as it is written, with its note, to the end of the other area's file, in every language.
- In the code, a file whose texts of the old area are all of groups that go takes them from the new one: its include and its
  alias (namespace words = ...) change. One that shows other texts of the old area too needs both, which is for someone to
  write first: it is named, and nothing is written. The same goes for one that has the old area's header, but names its texts
  neither whole nor through an alias of the area.
- Then it proves that nothing else changed: read as JSON, each text is there once with the value it had; and each line of code
  that differs is an include, an alias or a text's whole name. All of them are printed.
"""

import argparse
import collections
import json
import pathlib
import re
import subprocess
import sys
import tomllib

TABLE = pathlib.PurePosixPath("resources/strings")


class Stop(Exception):
    """What is wrong, each problem a text."""


def read(path):
    with open(path, encoding="utf-8", newline="") as f:
        return f.read()


def list_files(*patterns):
    """The files git tracks (git add -N is enough) that are there."""
    listed = subprocess.run(["git", "ls-files", "-z", "--", *patterns], capture_output=True, check=True).stdout.decode("utf-8")
    return [path for path in listed.split("\0") if path and pathlib.Path(path).is_file()]


# ----------------------------------------------------------------------------------------------------------------------
# The table


def cut_members(path, text):
    """What an area's file holds at its top: (key, its lines without the comma that ends them), in their order."""
    lines, members = text.split("\n"), []

    for line in lines[1:-2]:
        if match := re.match(r'  "(\w+)": ', line):
            members.append((match[1], []))
        elif not members:
            break

        members[-1][1].append(line)

    members = [(key, "\n".join(own).removesuffix(",")) for key, own in members]

    if join_members(members) != text:
        raise Stop(f"{path} isn't written as the table's files are (an object, two spaces to a level, a key a line).")

    return members


def join_members(members):
    return "{\n" + ",\n".join(own for _, own in members) + "\n}\n"


def flatten(value, path=()):
    """An area's texts, read as JSON: (their keys, the text), in their order."""
    if isinstance(value, str):
        return [(path, value)]

    return [item for key, inside in value for item in flatten(inside, path + (key,))]


def move_groups(moves, texts, problems):
    """The areas' files with the groups moved, in every language."""
    changed = {}

    for language in sorted({pathlib.PurePosixPath(path).parent.name for path in texts}):
        areas = {}

        for move in moves:
            for area in (move["from"], move["to"]):
                path = str(TABLE / language / f"{area}.json")

                if path not in texts:
                    problems.append(f"{path} isn't there.")
                elif path not in areas:
                    areas[path] = cut_members(path, texts[path])

        if problems:
            continue

        for move in moves:
            old, new = (str(TABLE / language / f"{move[side]}.json") for side in ("from", "to"))

            for group in move["groups"]:
                keys = [key for key, _ in areas[old]]

                if group not in keys:
                    problems.append(f"{old} has no {group}.")
                elif group in (key for key, _ in areas[new]):
                    problems.append(f"{new} has a {group} already.")
                else:
                    areas[new] += [member for member in areas[old] if member[0] in (group, group + "_note")]
                    areas[old] = [member for member in areas[old] if member[0] not in (group, group + "_note")]

            problems += [] if areas[old] else [f"{old} would be left without texts: take the area out as well."]

        for path, members in areas.items():
            changed[path] = join_members(members)

        def read_all(files):
            """Each text of these areas by its keys, wherever it is: a text goes to another area under the keys it had."""
            return sorted(item for path in areas for item in flatten(json.loads(files[path], object_pairs_hook=list)))

        if not problems and read_all(texts) != read_all(changed):
            raise Stop(f"The proof failed: {language} doesn't have the texts it had.")

    return changed


# ----------------------------------------------------------------------------------------------------------------------
# The code


def get_namespace(area):
    return "text::" + area.replace("-", "::")


def find_shown(text, area):
    """The keys at the top of an area that a file's code names, through its own aliases or whole."""
    namespace = re.escape(get_namespace(area))
    aliases = re.findall(rf"\bnamespace (\w+) = (?:::)?(?:phazite::)?{namespace};", text)
    whole = re.findall(rf"\b{namespace}::(\w+)", text)
    return set(whole + [key for alias in aliases for key in re.findall(rf"(?<![\w:]){alias}::(\w+)", text)])


def is_unread(text, area):
    """Whether a file has an area's header and find_shown() can't tell all that it shows: it names none of the area's texts,
    or opens the area with a using-directive."""
    opened = re.search(rf"\busing namespace (?:::)?(?:phazite::)?{re.escape(get_namespace(area))};", text)
    return f"#include <PhaziteText/{area}.h>" in text.split("\n") and (opened is not None or not find_shown(text, area))


def put_include(lines, i, include):
    """Writes another include over one, and keeps their block in the formatter's order if it was in it."""
    first, end = i, i + 1

    while first and lines[first - 1].startswith("#include <"):
        first -= 1
    while end < len(lines) and lines[end].startswith("#include <"):
        end += 1

    was_sorted = lines[first:end] == sorted(lines[first:end])
    lines[i] = include
    lines[first:end] = sorted(lines[first:end]) if was_sorted else lines[first:end]


def change_code(path, text, old, new):
    """A file that shows the old area's texts, showing the new one's; and the lines that differ, as pairs."""
    lines, names, changes = text.split("\n"), (get_namespace(old), get_namespace(new)), []
    includes = tuple(f"#include <PhaziteText/{area}.h>" for area in (old, new))

    if lines.count(includes[0]) != 1:
        raise Stop(f"{path} shows texts of {old}, and includes its header {lines.count(includes[0])} times, not once.")

    for i, line in enumerate(lines):
        lines[i] = re.sub(rf"\b{re.escape(names[0])}\b(?=::|;)", names[1], line)
        changes += [(line, lines[i])] if lines[i] != line else []

    if includes[1] in lines:
        lines.remove(includes[0])
        changes.append((includes[0], None))
    else:
        put_include(lines, lines.index(includes[0]), includes[1])
        changes.append(includes)

    was = collections.Counter(text.split("\n")) - collections.Counter(line for line, _ in changes)
    now = collections.Counter(lines) - collections.Counter(line for _, line in changes)

    if was != now:
        raise Stop(f"The proof failed: {path} would change in more than its includes and its aliases.")

    return "\n".join(lines), changes


def move_users(moves, texts, problems):
    """The files whose texts went to another area, and the lines that differ in each."""
    changed, told = {}, {}

    for path, text in texts.items():
        for move in moves:
            shown = find_shown(text, move["from"])
            going = shown & set(move["groups"])

            if is_unread(text, move["from"]):
                problems.append(f"{path} includes {move['from']}'s header, but what it shows of it can't be read: name each text "
                                f"whole or through an alias of the area (namespace words = ::phazite::{get_namespace(move['from'])};), "
                                "or take the include out.")
            elif going and shown - going:
                problems.append(f"{path} shows {', '.join(sorted(going))}, which go to {move['to']}, and "
                                f"{', '.join(sorted(shown - going))}, which stay in {move['from']}: give it both areas first.")
            elif going:
                text, changes = change_code(path, text, move["from"], move["to"])
                changed[path] = text
                told.setdefault(path, []).extend(changes)

    return changed, told


# ----------------------------------------------------------------------------------------------------------------------


def read_plan(path):
    try:
        with open(path, "rb") as f:
            plan = tomllib.load(f)
    except (OSError, tomllib.TOMLDecodeError) as error:
        raise Stop(f"{path}: {error}") from error

    if plan.keys() != {"move"} or any(move.keys() != {"from", "to", "groups"} for move in plan["move"]):
        raise Stop(f'{path}: a plan is one or more [[move]], each with "from", "to" and "groups".')

    return plan["move"]


def main():
    parser = argparse.ArgumentParser(description="Moves texts to another area of the strings table. The top of this file says how.")
    parser.add_argument("plan")
    parser.add_argument("--check", action="store_true", help="say what it would do, and write nothing")
    arguments = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")

    try:
        moves, problems = read_plan(arguments.plan), []
        table = {path: read(path) for path in list_files(f"{TABLE}/*.json")}
        code = {path: read(path) for path in list_files("src/*.cpp", "src/*.h", "tests/*.cpp", "tests/*.h", "tools/*.cpp", "tools/*.h")}
        areas = move_groups(moves, table, problems)
        files, told = move_users(moves, code, problems)

        if problems:
            raise Stop(*problems)

        for move in moves:
            print(f"{move['from']} -> {move['to']}: {', '.join(move['groups'])}")

        print(f"\nThe table: {len(areas)} files, which hold {sum(len(cut_members(path, areas[path])) for path in areas)} "
              "members at their tops, notes included; each text has its keys and its value")

        for path, changes in told.items():
            print(f"\n{path}")
            print("\n".join(f"  - {old.strip()}\n  + {(new or '(it is there already)').strip()}" for old, new in changes))

        groups = "|".join(group for move in moves for group in move["groups"])
        named = re.compile(rf"\b(?:{'|'.join(move['from'] for move in moves)})\b.*\b(?:{groups})\b")

        for path in list_files("*.md", "*.cmake", "CMakeLists.txt", "*.sh"):
            for number, line in enumerate(read(path).split("\n"), 1):
                if named.search(line) and not path.startswith(("docs/archive/", "docs/drafts/")):
                    print(f"\nTo read, as it is left: {path}:{number}: {line.strip()[:200]}")

        if arguments.check:
            print("\nNothing is written (--check).")
            return 0

        for path, text in {**areas, **files}.items():
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(text)

        print("\nMoved. Now run sh tools/check-architecture.sh and sh tools/format.sh --changed.")
        return 0
    except Stop as stop:
        print("\n".join(["Stopped, with nothing written:"] + [f"  {problem}" for problem in stop.args]))
        return 1


if __name__ == "__main__":
    sys.exit(main())
