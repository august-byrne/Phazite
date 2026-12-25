#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Moves texts from one area of the strings table to another, with the code that shows them. An area is a source folder's
(resources/strings/README.md), so a text goes where the file that shows it went. It changes nothing else.

    python docs/drafts/structure/move_texts.py <plan> [--check] [--again]

Run it from the repository's root, with Python 3.11 or newer, after the files have moved. --check says all that it would do
and writes nothing. --again finishes a move that was made before, after a merge with a branch that was begun earlier: what
that branch added to the texts that went goes after them, with the code that shows it, and the plan's lines may be changed
already: it tells of a file where neither the old ones nor the new are there.

The plan is a TOML file. "new" and [[edits]] may be left out:

    new = ["player-mixer"]          # areas that the table doesn't have yet

    [[move]]
    from = "model-notes"            # an area: resources/strings/<language>/model-notes.json, phazite::text::model::notes
    to = "model-base"
    groups = ["scales", "lanes"]    # texts and groups of texts by their keys, each with its note (scales_note): at the top of
                                    # the area's file, or inside a group there, with dots between ("commands.track.arm")

    [[edits]]                       # lines changed by hand in a file that is neither the table's nor code: whole lines, there
    file = "CMakeLists.txt"         # once. An area that comes or goes changes the list of areas there
    old = '''The lines as they are.'''
    new = '''The lines in their place.'''

- In the table a text or a group goes as it is written, with its note, to the end of the other area's file, in every
  language. What goes out of a group goes to the end of the group of that name there, which is made, with its note, where
  there is none. A group left without texts goes, and so does an area.
- In the code, each alias (namespace words = ...) and each whole name (text::model::notes::scales) whose texts go takes them
  from the new area, and the includes follow. An alias that shows texts that go and others that stay is for someone to part
  first: it is named, and nothing is written. The same goes for a file whose texts can't be told: it has the area's header,
  but names no text of it, opens it with a using-directive, or takes the texts from a namespace above the area's.
- Then it proves that nothing else changed: read as JSON, each text is there once under the keys and with the value it had;
  each line of code that differs is an include, an alias or a text's whole name, and names what the table has; and
  CMakeLists.txt lists the areas that there are. What differs is printed.
"""

import argparse
import collections
import dataclasses
import json
import pathlib
import re
import subprocess
import sys
import tomllib

TABLE = pathlib.PurePosixPath("resources/strings")
LIST = "CMakeLists.txt"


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
# The table: an area as [key, a text or a group's own list of the same], in the order of its file


def read_area(path, text):
    tree = json.loads(text, object_pairs_hook=lambda pairs: [list(pair) for pair in pairs])

    if write_area(tree) != text:
        raise Stop(f"{path} isn't written as the table's files are (an object, two spaces to a level, a key a line).")

    return tree


def write_area(tree, indent=""):
    members = (f'{indent}  "{key}": ' + (json.dumps(value, ensure_ascii=False) if isinstance(value, str)
                                         else write_area(value, indent + "  ")) for key, value in tree)
    return "{\n" + ",\n".join(members) + f"\n{indent}}}" + ("" if indent else "\n")


def flatten(tree, path=()):
    """An area's texts and notes, each by its keys."""
    for key, value in tree:
        yield from [(path + (key,), value)] if isinstance(value, str) else flatten(value, path + (key,))


def take(tree, path):
    """Takes what the keys of a path lead to out of an area, with its note: a text, a plural's two forms or a group. It comes
    within the groups around it, with their notes, as an area of its own; or None if it isn't there."""
    key, inside = path[0], path[1:]
    names = (key, f"{key}_note") if inside else (key, f"{key}_note", f"{key}_one", f"{key}_other")
    found = [member for member in tree if member[0] in names]
    values = {name: value for name, value in found if name != f"{key}_note"}

    if not values:
        return None

    if inside:
        taken = take(values[key], inside) if isinstance(values[key], list) else None

        if taken is None:
            return None

    if not inside or not values[key]:  # it goes whole, or nothing is left in the group around it
        tree[:] = [member for member in tree if member[0] not in names]

    return [[name, taken if inside and name == key else value] for name, value in found]


def join(tree, members, clashes, path=()):
    """Puts texts and groups into an area, each at the end of its group, and says which are there already."""
    for key, value in members:
        there = next((member[1] for member in tree if member[0] == key), None)

        if there is None:
            tree.append([key, value])
        elif isinstance(there, list) and isinstance(value, list):
            join(there, value, clashes, path + (key,))
        elif there != value or not key.endswith("_note"):
            clashes.append(".".join(path + (key,)))


def move_groups(plan, texts, again, problems):
    """The table with the groups moved, in every language: each file as it is to be, or None for one that goes."""
    changed = {}

    for language in sorted({pathlib.PurePosixPath(path).parent.name for path in texts}):
        def find_path(area):
            return str(TABLE / language / f"{area}.json")

        areas = {}

        for area in dict.fromkeys(move[side] for move in plan["move"] for side in ("from", "to")):
            there, new = find_path(area) in texts, area in plan["new"]

            if there and new and not again:
                problems.append(f"{find_path(area)} is there already, and the plan calls it new.")
            elif not there and not new and not again:
                problems.append(f"{find_path(area)} isn't there.")

            areas[area] = read_area(find_path(area), texts[find_path(area)]) if there else []

        before = {path: value for area in areas for path, value in flatten([[area, areas[area]]])}

        for move in plan["move"]:
            for group in move["groups"]:
                taken, clashes = take(areas[move["from"]], group.split(".")), []

                if taken is not None:
                    join(areas[move["to"]], taken, clashes)
                    problems += [f"{find_path(move['to'])} has {clash} already, written otherwise or a text of its own." for clash in clashes]
                elif not again:
                    problems.append(f"{find_path(move['from'])} has no {group}.")

        def list_all(values):
            """The texts by their keys, whatever their area, and the notes once each: a group that is parted has its note twice."""
            notes = {(path[1:], value) for path, value in values if path[-1].endswith("_note")}
            return sorted((path[1:], value) for path, value in values if not path[-1].endswith("_note")), notes

        if not problems and list_all(list(before.items())) != list_all(list(flatten([[area, areas[area]] for area in areas]))):
            raise Stop(f"The proof failed: {language} doesn't have the texts it had.")

        for area, tree in areas.items():
            text = write_area(tree) if tree else None

            if text != texts.get(find_path(area)):
                changed[find_path(area)] = text

    return changed


# ----------------------------------------------------------------------------------------------------------------------
# The code


def get_namespace(area):
    return tuple(area.split("-"))


@dataclasses.dataclass
class Name:
    """A whole name of something in the table (text::model::notes::scales), used as it is or given an alias."""

    start: int  # where its first word after text:: stands
    path: tuple  # its words after text::
    alias: bool
    shown: list = dataclasses.field(default_factory=list)  # the names of the texts that are read through it


def find_names(text):
    """The whole names of the table in a file's code, each with the texts that it shows. A use of an alias is of the one of that
    name defined last before it, and an alias of an alias shows its texts through the first."""
    names, aliases = [], {}
    whole = r"(?:::)?(?:phazite::)?text::(?P<{}>\w+(?:::\w+)*)"
    token = re.compile(rf"\bnamespace (?P<alias>\w+) = (?:{whole.format('named')}|(?P<other>[\w:]+));"
                       rf"|(?<![\w:]){whole.format('used')}|(?<![\w:])(?P<root>\w+)::(?P<rest>\w+(?:::\w+)*)")

    for match in token.finditer(text):
        if match["named"]:
            names.append(Name(match.start("named"), tuple(match["named"].split("::")), True))
            aliases[match["alias"]] = (names[-1], names[-1].path)
        elif match["alias"]:
            root, *rest = match["other"].split("::")
            aliases[match["alias"]] = (aliases[root][0], aliases[root][1] + tuple(rest)) if aliases.get(root) else None
        elif match["used"]:
            path = tuple(match["used"].split("::"))
            names.append(Name(match.start("used"), path, False, [path]))
        elif aliases.get(match["root"]):
            name, path = aliases[match["root"]]
            name.shown.append(path + tuple(match["rest"].split("::")))

    return names


def is_in(path, area, groups):
    """Whether a name is one of a text in these groups of an area. A plural's form and a pattern are called as their text."""
    space = get_namespace(area)
    keys = path[len(space):]
    ways = (keys, keys[:-1] + (re.sub(r"_(one|other|text)$", "", keys[-1]),)) if keys else ()
    return path[:len(space)] == space and any(way[:len(group)] == group for group in groups for way in ways)


def put_includes(lines, areas_shown, areas):
    """Has each of these areas' headers where the file shows its texts, and nowhere else, with a block of includes that was in
    the formatter's order in that order again."""
    includes = {area: f"#include <PhaziteText/{area}.h>" for area in areas}
    extra = [includes[area] for area in areas if includes[area] in lines and area not in areas_shown]
    missing = [includes[area] for area in areas if includes[area] not in lines and area in areas_shown]

    if not extra and not missing:
        return

    at = next(i for i, line in enumerate(lines) if line in includes.values())
    first, end = at, at + 1

    while first and lines[first - 1].startswith("#include <"):
        first -= 1
    while end < len(lines) and lines[end].startswith("#include <"):
        end += 1

    block = lines[first:end]
    kept = [line for line in block if line not in extra]
    kept[at - first:at - first] = missing
    lines[first:end] = sorted(kept) if block == sorted(block) else kept


def change_code(path, text, move, problems):
    """A file with the names of what goes as they are in the new area; the same text if it shows nothing that goes."""
    old, new = move["from"], move["to"]
    space, groups = get_namespace(old), [tuple(group.split(".")) for group in move["groups"]]

    if f"PhaziteText/{old}.h" not in text and "::".join(space) not in text:
        return text

    names = [name for name in find_names(text) if any(shown[:len(space)] == space for shown in name.shown + [name.path])]
    where = f"{path} includes {old}'s header, but what it shows of it can't be read: "

    if f"#include <PhaziteText/{old}.h>" in text.split("\n"):
        if not any(name.shown for name in names):
            problems.append(where + "it names none of its texts. Take the include out, or name them.")
        elif re.search(r"\busing namespace (?:::)?(?:phazite::)?text::", text):
            problems.append(where + "it has a using-directive. Give the area an alias (namespace words = ...).")

    if not any(is_in(shown, old, groups) for name in names for shown in name.shown):
        return text

    if f"#include <PhaziteText/{old}.h>" not in text.split("\n"):
        problems.append(f"{path} shows texts of {old} that go, and doesn't include its header.")

    for name in reversed(names):
        going = [shown for shown in name.shown if is_in(shown, old, groups)]
        said = "::".join(("text",) + name.path)

        if not name.shown:
            problems.append(f"{path} has an alias of {said} that shows nothing: take it out.")
        elif going and name.path[:len(space)] != space:
            problems.append(f"{path} takes texts of {old} from {said}, above the area's own namespace: name the area.")
        elif going and len(going) < len(name.shown):
            stays = sorted({"::".join(shown[len(space):]) for shown in name.shown if shown not in going})
            problems.append(f"{path} shows through one alias of {said} texts that go to {new} and texts that stay in {old} "
                            f"({', '.join(stays[:6])}): give those that stay another name first.")
        elif going:
            text = text[:name.start] + "::".join(get_namespace(new)) + text[name.start + len("::".join(space)):]

    return text


def move_users(plan, texts, problems):
    """The code as it is to be, of the files that show texts which went to another area."""
    changed = {}

    for path, text in texts.items():
        now = text

        for move in plan["move"]:
            now = change_code(path, now, move, problems)

        if now != text and not problems:
            areas = list(dict.fromkeys(move[side] for move in plan["move"] for side in ("from", "to")))
            shown = [area for area in areas if any(is_in(use, area, [()]) for name in find_names(now) for use in name.shown)]
            lines = now.split("\n")
            put_includes(lines, shown, areas)
            changed[path] = "\n".join(lines)

    return changed


def prove_code(plan, before, after, table):
    """That the code changed in its includes, its aliases and its whole names alone, and names what the table has."""
    areas = list(dict.fromkeys(move[side] for move in plan["move"] for side in ("from", "to")))
    header = re.compile(r"#include <PhaziteText/([\w-]+)\.h>")
    spaces = "|".join(sorted(("::".join(get_namespace(area)) for area in areas), key=len, reverse=True))

    def read_plain(text):
        """The lines without what may change: the includes of these areas' headers, and which area a whole name is of."""
        lines = [line for line in text.split("\n") if not ((match := header.fullmatch(line)) and match[1] in areas)]
        return [re.sub(rf"(?<=\btext::)(?:{spaces})(?=::|;)", "*", line) for line in lines]

    keys = {}

    for area in areas:
        file = str(TABLE / "en" / f"{area}.json")
        tree = read_area(file, table[file]) if file in table else []
        keys[area] = {path[:end] for path, _ in flatten(tree) for end in range(1, len(path) + 1)}

    for path, text in after.items():
        if "text::" not in text and "PhaziteText/" not in text:
            continue

        includes = [match[1] for line in text.split("\n") if (match := header.fullmatch(line))]

        if path in before and read_plain(before[path]) != read_plain(text):
            raise Stop(f"The proof failed: {path} would change in more than its includes, its aliases and its whole names.")

        if len(includes) != len(set(includes)):
            raise Stop(f"The proof failed: {path} would have an area's header twice.")

        for name in find_names(text):
            for shown in name.shown:
                area = next((area for area in areas if shown[:len(get_namespace(area))] == get_namespace(area)), None)

                if area is None:
                    continue

                key = shown[len(get_namespace(area)):]
                plain = key[:-1] + (re.sub(r"_text$", "", key[-1]),)

                if not {key, plain, plain[:-1] + (plain[-1] + "_other",)} & keys[area]:
                    raise Stop(f"The proof failed: {path} would show {'::'.join(shown)}, which the table doesn't have.")

                if area not in includes and path.endswith(".cpp"):
                    raise Stop(f"The proof failed: {path} would show {'::'.join(shown)} without the header of {area}.")


# ----------------------------------------------------------------------------------------------------------------------
# The other files


def edit(plan, again, problems):
    """The files that the plan's [[edits]] change, and what there is to say of the lines that a merge has otherwise."""
    changed, notes = {}, []

    for item in plan["edits"]:
        path, old, new = item["file"], item["old"].strip("\n"), item["new"].strip("\n")

        try:
            text = changed.get(path) or read(path)
        except OSError:
            problems.append(f"{path} isn't there.")
            continue

        def count(lines):
            return ("\n" + text).count("\n" + lines + "\n")

        # The longer of the two is looked for first, as the other may be a part of it.
        there = next((lines for lines in sorted((old, new), key=len, reverse=True) if count(lines)), None)

        if again and there is None:
            notes.append(f"[[edits]] {path}: neither the old lines nor the new are there: read what is.")
        elif again and there == new:
            continue
        elif count(old) == 1:
            changed[path] = ("\n" + text).replace("\n" + old + "\n", "\n" + new + "\n")[1:]
        else:
            problems.append(f"{path} has these lines {count(old)} times, not once:\n{old}")

    return changed, notes


def check_list(text, table, problems):
    """That CMakeLists.txt lists the areas that there are, each once."""
    match = re.search(r"\nset\(PHAZITE_TEXT_AREAS\n([^)]*)\)", text)
    listed = match[1].split() if match else []

    for language in sorted({pathlib.PurePosixPath(path).parent.name for path in table}):
        there = [pathlib.PurePosixPath(path).stem for path in table if pathlib.PurePosixPath(path).parent.name == language]
        odd = collections.Counter(there) - collections.Counter(listed), collections.Counter(listed) - collections.Counter(there)

        for area in odd[0]:
            problems.append(f"PHAZITE_TEXT_AREAS in {LIST} doesn't list {area}, which {language} would have: an edit says where.")
        for area in odd[1]:
            problems.append(f"PHAZITE_TEXT_AREAS in {LIST} lists {area} more often than {language} would have it: an edit takes it out.")


# ----------------------------------------------------------------------------------------------------------------------


def read_plan(path):
    try:
        with open(path, "rb") as f:
            plan = {"new": [], "edits": []} | tomllib.load(f)
    except (OSError, tomllib.TOMLDecodeError) as error:
        raise Stop(f"{path}: {error}") from error

    if (plan.keys() != {"new", "move", "edits"} or any(move.keys() != {"from", "to", "groups"} for move in plan["move"])
            or any(item.keys() != {"file", "old", "new"} for item in plan["edits"])):
        raise Stop(f'{path}: a plan is one or more [[move]], each with "from", "to" and "groups", with "new" before them if areas '
                   'come, and [[edits]], each with "file", "old" and "new".')

    return plan


def main():
    parser = argparse.ArgumentParser(description="Moves texts to another area of the strings table. The top of this file says how.")
    parser.add_argument("plan")
    parser.add_argument("--check", action="store_true", help="say what it would do, and write nothing")
    parser.add_argument("--again", action="store_true", help="finish a move made before, after a merge with a branch begun earlier")
    arguments = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")

    try:
        plan, problems = read_plan(arguments.plan), []
        table = {path: read(path) for path in list_files(f"{TABLE}/*.json")}
        code = {path: read(path) for path in list_files("src/*.cpp", "src/*.h", "tests/*.cpp", "tests/*.h", "tools/*.cpp", "tools/*.h")}
        areas = move_groups(plan, table, arguments.again, problems)
        files = move_users(plan, code, problems)
        others, notes = edit(plan, arguments.again, problems)
        new_table = {path: text for path, text in {**table, **areas}.items() if text is not None}
        check_list(others.get(LIST) or read(LIST), new_table, problems)

        if problems:
            raise Stop(*dict.fromkeys(problems))

        prove_code(plan, code, {**code, **files}, {path: text for path, text in new_table.items() if path.startswith(f"{TABLE}/en/")})

        for move in plan["move"]:
            print(f"{move['from']} -> {move['to']}: {', '.join(move['groups'])}")

        print(f"\nThe table: {len(areas)} files change; each text has its keys and its value")

        for path, text in areas.items():
            print(f"  {path}: {'goes' if text is None else 'new' if path not in table else 'changed'}")

        for path, text in files.items():
            was, now = collections.Counter(code[path].split("\n")), collections.Counter(text.split("\n"))
            print(f"\n{path}")
            print("\n".join([f"  - {line.strip()}" for line in (was - now).elements()] + [f"  + {line.strip()}" for line in (now - was).elements()]))

        for path in others:
            print(f"\n{path}: the plan's lines")
        for note in notes:
            print(f"\nTo know: {note}")

        groups = "|".join(re.escape(group.split(".")[-1]) for move in plan["move"] for group in move["groups"])
        named = re.compile(rf"\b(?:{'|'.join(move['from'] for move in plan['move'])})\b.*\b(?:{groups})\b")

        for path in list_files("*.md", "*.cmake", LIST, "*.sh"):
            for number, line in enumerate((others.get(path) or read(path)).split("\n"), 1):
                if named.search(line) and not path.startswith(("docs/archive/", "docs/drafts/")):
                    print(f"\nTo read, as it is left: {path}:{number}: {line.strip()[:200]}")

        if arguments.check:
            print("\nNothing is written (--check).")
            return 0

        for path, text in {**areas, **files, **others}.items():
            if text is None:
                pathlib.Path(path).unlink()
                continue

            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(text)

        if new := [path for path in areas if path not in table]:
            subprocess.run(["git", "add", "-N", "--", *new], check=True)

        print("\nMoved. Now run sh tools/check-architecture.sh and sh tools/format.sh --changed.")
        return 0
    except Stop as stop:
        print("\n".join(["Stopped, with nothing written:"] + [f"  {problem}" for problem in stop.args]))
        return 1


if __name__ == "__main__":
    sys.exit(main())
