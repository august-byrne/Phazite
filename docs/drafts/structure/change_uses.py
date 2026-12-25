#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Changes how something is called, in all the code that calls it, by a plan, with the includes that this needs and those that nothing
needs any more. For a change that is the same in many files: what is particular to one is changed by hand.

    python docs/drafts/structure/change_uses.py <plan> [--check] [--again]

Run it from the repository's root, with Python 3.11 or newer, beside split_cpp.py and move_files.py, whose readers of C++ and of
includes it uses, then sh tools/format.sh: a changed line may be broken otherwise than the formatter breaks it. --check says all that
it would do and writes nothing. --again finishes a change that was made before, after a merge with a branch that was begun earlier: it
changes what that branch's code still calls the old way.

THE PLAN
  A TOML file with these fields:
    files           the files it is for, as patterns from the root: "src/model/**", "tests/*Tests.cpp"
    not_files       those of them it leaves
    song_only       true: it leaves those of src/model that tools/check-architecture.sh calls the player's, while it lists any
    [[words]]       code in the place of other code: old, new; include, a header that the new needs. Spaces and lines don't matter in
                    old; the first of the plan's rules that fits a place takes it
    [[members]]     a call of a member that becomes a call of a function with the object first, object.member (a) to
                    function (object, a), and its template arguments with it: member, function; include; files and not_files, if it
                    is for some of the plan's files alone; of, the objects as they are written, if others have such a member too;
                    templated, true for calls with template arguments alone and false for those without
    [[includes]]    a header for the files that name one of some names, but for members: names, include, and instead_of, includes that
                    go for it
    [[drops]]       an include that goes from the files changed where nothing uses it any more: include; names, a pattern of what it
                    gives; also_by, others that bring it; instead, an include in its place where the file has no other that starts as
                    `unless` says
    gone            names that no code of these files may have left
    [[edits]]       whole lines changed by hand, there once: file, old, new. In a C++ file they change comments alone

WHAT STOPS IT, before it has written anything
  A rule that finds nothing; a name of `gone` that is left, each place told; an object before a member that the rule doesn't name; a
  dropped include that another file still needs, as it had it through one of these files; an edit whose lines aren't there once.
  With --again a rule may find nothing, and an edit may be made already: it tells of one whose lines are there neither old nor new. A
  header that the files' later move took to another layer (model/devices/PlayedDevice.h to player/) is found there.
"""

import argparse
import collections
import os
import re
import sys
import tomllib

sys.dont_write_bytecode = True  # no __pycache__ among the drafts' files
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import move_files as mover
import split_cpp as cpp

FOLDERS = ("src/", "tests/", "tools/")
CHECK = "tools/check-architecture.sh"


class Stop(Exception):
    """What is wrong, each problem a text."""


# ----------------------------------------------------------------------------------------------------------------------
# The plan and the files it is for

FIELDS = {
    "words": {"old", "new", "include"},
    "members": {"member", "function", "include", "files", "not_files", "of", "templated"},
    "includes": {"names", "include", "instead_of"},
    "drops": {"include", "names", "instead", "unless", "also_by"},
    "edits": {"file", "old", "new"},
}


def read_plan(path):
    with open(path, "rb") as f:
        plan = tomllib.load(f)

    if unknown := set(plan) - set(FIELDS) - {"files", "not_files", "song_only", "gone"}:
        raise Stop(f"The plan has fields I don't know: {', '.join(sorted(unknown))}")

    for field, keys in FIELDS.items():
        for row in plan.get(field, []):
            if unknown := set(row) - keys:
                raise Stop(f"[[{field}]] has fields I don't know: {', '.join(sorted(unknown))}")

    return plan


def match(path, patterns):
    """** stands for any folders, * for a name's part."""
    for pattern in patterns:
        written = re.escape(pattern).replace(r"\*\*/", "(?:.*/)?").replace(r"\*\*", ".*").replace(r"\*", "[^/]*")

        if re.fullmatch(written, path):
            return True

    return False


def find_player(tree):
    """Whether a file of src/model is the player's by the check's lists (player_files, not_player_files), which name files by their
    paths there without internal/ and their ending, and folders with a / at the end."""
    text, lists = tree.text[CHECK], {}

    for name in ("player_files", "not_player_files"):
        found = re.search(rf"^{name}='([^']*)'", text, re.M)
        lists[name] = found[1].split() if found else []

    def holds(names, unit):
        return any(unit == name or name.endswith("/") and unit.startswith(name) for name in names)

    def is_player(path):
        within = mover.within(path, "src/model")

        if within is None:
            return False

        unit = re.sub(r"\.\w+$", "", within.replace("internal/", ""))
        return holds(lists["player_files"], unit) and not holds(lists["not_player_files"], unit)

    return is_player


def choose_files(plan, tree):
    is_player = find_player(tree) if plan.get("song_only") else lambda path: False
    files = [
        path
        for path in tree.text
        if mover.is_source(path) and match(path, plan["files"]) and not match(path, plan.get("not_files", [])) and not is_player(path)
    ]

    if not files:
        raise Stop("No file is as the plan's files say.")

    return files


# ----------------------------------------------------------------------------------------------------------------------
# The changes


def find_words(code, old):
    """Where some code stands in a file's: the first token's place and that after the last."""
    texts = [token.text for token in code]

    for i in range(len(code) - len(old) + 1):
        if texts[i] == old[0] and texts[i : i + len(old)] == old:
            yield i, i + len(old)


def find_object(code, dot):
    """Where the expression before a . or a -> begins: names, calls and indices joined by ., -> and ::."""
    i = dot - 1

    while True:
        while code[i].text in (")", "]"):
            depth = 0

            while True:
                depth += (code[i].text in cpp.CLOSING) - (code[i].text in cpp.OPENING)

                if depth == 0:
                    break

                i -= 1

            i -= 1

        if code[i].kind != "word":
            return i + 1

        if i == 0 or code[i - 1].text not in (".", "->", "::"):
            return i

        i -= 2


def change_text(plan, path, text, told, problems):
    """A file's text with the plan's changes, and the headers they need."""
    code, taken, changes, headers = cpp.read_code(text), set(), [], set()

    def say(rule, at, old, new):
        told[rule].append((path, text.count("\n", 0, at) + 1, cpp.in_one_line(old), new))

    for number, row in enumerate(plan.get("words", [])):
        old = [token.text for token in cpp.read_code(row["old"])]

        for first, end in find_words(code, old):
            if taken.isdisjoint(range(first, end)):
                taken.update(range(first, end))
                changes.append((code[first].at, code[end - 1].end, row["new"]))
                say(("words", number), code[first].at, text[code[first].at : code[end - 1].end], row["new"])

                if "include" in row:
                    headers.add(row["include"])

    for number, row in enumerate(plan.get("members", [])):
        if not match(path, row.get("files", ["**"])) or match(path, row.get("not_files", [])):
            continue

        for k, token in enumerate(code):
            if token.text != row["member"] or k == 0 or code[k - 1].text not in (".", "->") or k in taken:
                continue

            templated = code[k + 1].text == "<"

            if row.get("templated", templated) != templated:
                continue

            opening = cpp.after_angles(code, k + 1) if templated else k + 1

            if code[opening].text != "(":
                problems.append(f"{path}:{text.count(chr(10), 0, token.at) + 1}: {row['member']} isn't called there.")
                continue

            first = find_object(code, k - 1)
            thing = text[code[first].at : code[k - 1].at].rstrip()

            if "of" in row and (named := cpp.in_one_line(thing)) not in row["of"]:
                problems.append(f"{path}:{text.count(chr(10), 0, token.at) + 1}: {named} isn't an object that the plan names.")
                continue

            thing = f"*{thing}" if code[k - 1].text == "->" else thing
            closing = cpp.after_brackets(code, opening) - 1
            arguments = text[token.end : code[opening].at].rstrip()
            made = f"{row['function']}{arguments} ({thing}{', ' if closing > opening + 1 else ''}"
            rest = text[code[opening].end : code[closing].end]
            taken.update(range(first, opening + 1))
            changes.append((code[first].at, code[opening].end, made))
            say(("members", number), code[first].at, text[code[first].at : code[closing].end], made + rest)

            if "include" in row:
                headers.add(row["include"])

    for at, end, new in sorted(changes, reverse=True):
        text = text[:at] + new + text[end:]

    return text, headers


def uses_one_of(text, names):
    return any(token.kind == "word" and re.fullmatch(names, token.text) for token in cpp.read_code(text))


def read_names(text):
    """The names in some code, in whatever namespace it says they are, but for members after a . or a ->."""
    code = cpp.read_code(text)
    return {token.text for k, token in enumerate(code) if token.kind == "word" and (k == 0 or code[k - 1].text not in (".", "->"))}


def find_header(header, texts):
    """Where a header of the plan is, by its path from the root: there, or in its area's folder of another layer, by a later move."""
    if header in texts or header.count("/") < 2:
        return header

    area = "/" + header.split("/", 2)[2]
    others = [path for path in texts if path.startswith("src/") and path.endswith(area) and path.count("/") == header.count("/")]
    return others[0] if len(others) == 1 else header


def put_include(lines, path, header, texts):
    """An include among those in quotes of the file, written as its neighbours are."""
    header = find_header(header, texts)
    near = mover.within(header, mover.folder_of(path))
    is_short = near is not None and near.count("/") <= 1 and ("/" not in near or near.startswith("internal/"))
    is_short = is_short and mover.name_of(mover.folder_of(path)) != "internal"
    line = f'#include "{near if is_short else header.removeprefix("src/")}"'

    if line in lines:
        return

    if not header.startswith(FOLDERS) or not mover.is_source(header) or header not in texts:
        raise Stop(f"{header}, which {path} is to include, isn't there.")

    others = sorted(mover.find_includes("\n".join(lines)))
    quoted = [i for i in others if '"' in lines[i]]

    if quoted:
        lines.insert(quoted[-1] + 1, line)
    elif others:
        lines[others[0] : others[0]] = [line, ""]
    else:
        raise Stop(f"{path} includes nothing: I don't know where {header} goes.")


def tidy_includes(text, path):
    """Each group of includes in clang-format's order, each once."""
    lines, includes, i, is_first = text.split("\n"), mover.find_includes(text), 0, True

    while i < len(lines):
        end = i

        while end in includes:
            end += 1

        if end > i:
            block = list(dict.fromkeys(lines[i:end]))

            if all(map(mover.INCLUDE.fullmatch, block)):
                lines[i:end] = mover.sort_includes(block, path, is_first) + [None] * (end - i - len(block))

            is_first = False

        i = end + 1

    return "\n".join(line for line in lines if line is not None)


def change_includes(plan, path, text, headers, tree, told):
    """The includes the changes need put in, and those that nothing needs any more taken out."""
    lines, before = text.split("\n"), text

    for header in sorted(headers):
        put_include(lines, path, "src/" + header, tree.text)

    used = read_names(text) if plan.get("includes") else set()

    for number, row in enumerate(plan.get("includes", [])):
        if not used.isdisjoint(row["names"]) and not path.endswith("/" + row["include"]):
            goes = {f"#include {include}" for include in row.get("instead_of", [])}
            line = f'#include "{row["include"]}"'
            there = [i for i, each in enumerate(lines) if each in goes]

            if line in lines:
                lines = [each for each in lines if each not in goes]
            elif there:
                lines[there[0]] = line
                lines = [each for i, each in enumerate(lines) if i not in there[1:]]
            else:
                quoted = [i for i in sorted(mover.find_includes("\n".join(lines))) if '"' in lines[i]]

                if not quoted:
                    raise Stop(f"{path} includes nothing in quotes: I don't know where {row['include']} goes.")

                lines.insert(quoted[-1] + 1, line)

            if "\n".join(lines) != text:
                told["includes", number].append((path, 0, "", line))

    for number, row in enumerate(plan.get("drops", []) if "\n".join(lines) != tree.text[path] else []):
        line = f"#include {row['include']}"

        if line in lines and not uses_one_of("\n".join(lines), row["names"]):
            others = [each for each in lines if each != line and each.startswith("#include " + row.get("unless", "\0"))]
            made = f"#include {row['instead']}" if "instead" in row and not others else None
            i = lines.index(line)
            lines[i : i + 1] = [made] if made else []

            # A block that is gone leaves no two empty lines.
            if made is None and 0 < i < len(lines) and lines[i - 1] == "" and lines[i] == "":
                del lines[i]

            told["drops", number].append((path, i + 1, row["include"], row.get("instead", "") if made else ""))

    made = "\n".join(lines)
    return tidy_includes(made, path) if made != before else made


def make_edits(plan, texts, again):
    """The plan's edits by hand. Returns the files they are in, and what there is to say of those it left."""
    by_file, notes = collections.defaultdict(list), []

    for row in plan.get("edits", []):
        old, new = (row[key].strip("\n").split("\n") if row[key].strip("\n") else [] for key in ("old", "new"))
        text = "\n" + texts.get(row["file"], "") + "\n"

        # The longer of the two is looked for first, as the other may be a part of it.
        there = next((lines for lines in sorted((old, new), key=len, reverse=True) if "\n%s\n" % "\n".join(lines) in text), None)

        if not again or there == old:
            by_file[row["file"]].append([old, new])
        elif there is None:
            notes.append(f"[[edits]] {row['file']}: neither the old lines nor the new are there: read what is.")

    for path, edits in by_file.items():
        if path not in texts:
            raise Stop(f"[[edits]] {path} isn't there.")

        old = texts[path]
        texts[path], _ = mover.edit(path, old, edits)

        if mover.is_source(path) and [t.text for t in cpp.read_code(texts[path])] != [t.text for t in cpp.read_code(old)]:
            raise Stop(f"[[edits]] {path}: an edit changes more than comments.")

    return sorted(by_file), notes


# ----------------------------------------------------------------------------------------------------------------------
# What is left


def find_left(plan, texts, files, problems):
    gone = set(plan.get("gone", []))

    for path in files if gone else []:
        for token in cpp.read_code(texts[path]):
            if token.kind == "word" and token.text in gone:
                line = texts[path].count("\n", 0, token.at) + 1
                problems.append(f"{path}:{line}: {token.text} is left: {texts[path].split(chr(10))[line - 1].strip()}")


def reach(texts, path, wanted, seen):
    """Whether a file comes to an include as it is written, by itself or through the repository's own files."""
    if path in seen:
        return seen[path]

    seen[path] = False
    lines = texts[path].split("\n")

    for i in sorted(mover.find_includes(texts[path])):
        found = mover.INCLUDE.fullmatch(lines[i])

        if found and found[2] + found[3] + found[4] in wanted:
            seen[path] = True
            break

        target = found and mover.find_target(texts, path, found[2], found[3])

        if target and target != path and reach(texts, target, wanted, seen):
            seen[path] = True
            break

    return seen[path]


def find_losers(plan, tree, texts, problems):
    """Files that had a dropped include through another file, still use what it gives, and don't come to it any more."""
    for row in plan.get("drops", []):
        wanted, before, after = {row["include"], *row.get("also_by", [])}, {}, {}
        sys.setrecursionlimit(10000)

        for path, text in texts.items():
            if not mover.is_source(path) or path.startswith("docs/"):
                continue

            if reach(tree.text, path, wanted, before) and not reach(texts, path, wanted, after) and uses_one_of(text, row["names"]):
                names = sorted({t.text for t in cpp.read_code(text) if t.kind == "word" and re.fullmatch(row["names"], t.text)})
                problems.append(f"{path} had {row['include']} through another file and uses {', '.join(names)}.")


# ----------------------------------------------------------------------------------------------------------------------


def show(plan, told, files, changed, edited, notes):
    for field in ("words", "members", "includes", "drops"):
        for number, row in enumerate(plan.get(field, [])):
            places = told[field, number]
            title = {
                "words": lambda: f"{cpp.in_one_line(row['old'])} -> {row['new']}",
                "members": lambda: f"object.{row['member']} (...) -> {row['function']} (object, ...)",
                "includes": lambda: f"{row['include']} for {', '.join(row['names'])}",
                "drops": lambda: f"{row['include']} gone where nothing uses it",
            }[field]()
            print(f"\n{title}: {len(places)} in {len({path for path, *_ in places})} files")

            if field == "members":
                for path, line, old, new in places:
                    print(f"  {path}:{line}: {old} -> {cpp.in_one_line(new)}")
            elif field == "drops":
                for path, _, _, instead in places:
                    print(f"  {path}{': ' + instead + ' in its place' if instead else ''}")
            else:
                for path, count in collections.Counter(path for path, *_ in places).items():
                    print(f"  {path}{': ' + str(count) if count > 1 else ''}")

    print(f"\nEdits by the plan: {', '.join(edited) or 'none'}")

    for note in notes:
        print(f"To know: {note}")

    print(f"\n{len(changed)} files change, of the {len(files)} it is for and those edited.")


def main():
    parser = argparse.ArgumentParser(description="Changes how something is called, by a plan. The top of this file says how.")
    parser.add_argument("plan")
    parser.add_argument("--check", action="store_true", help="say what it would do, and write nothing")
    parser.add_argument("--again", action="store_true", help="finish a change made before, after a merge with a branch begun earlier")
    arguments = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")

    try:
        if mover.git("rev-parse", "--show-prefix").strip():
            raise Stop("Run it from the repository's root.")

        plan, tree = read_plan(arguments.plan), mover.Tree()
        files, texts, told, problems = choose_files(plan, tree), dict(tree.text), collections.defaultdict(list), []

        for path in files:
            text, headers = change_text(plan, path, texts[path], told, problems)
            texts[path] = change_includes(plan, path, text, headers, tree, told)

        for field in ("words", "members", "includes", "drops") if not arguments.again else ():
            for number, row in enumerate(plan.get(field, [])):
                if not told[field, number]:
                    problems.append(f"[[{field}]] {row.get('old') or row.get('member') or row.get('include')}: there is none in these files.")

        find_left(plan, texts, files, problems)
        find_losers(plan, tree, texts, problems)

        if problems:
            raise Stop(*problems)

        edited, notes = make_edits(plan, texts, arguments.again)
        changed = [path for path, text in texts.items() if text != tree.text[path]]
        show(plan, told, files, changed, edited, notes)

        if arguments.check:
            print("\nNothing is written (--check).")
            return 0

        for path in changed:
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(texts[path])

        print("\nChanged. Now run sh tools/format.sh, then sh tools/check-architecture.sh.")
        return 0
    except (Stop, mover.Stop, cpp.Stop) as stop:
        print("\n".join(["Stopped:"] + [f"  {problem}" for problem in stop.args]))
        return 1


if __name__ == "__main__":
    sys.exit(main())
