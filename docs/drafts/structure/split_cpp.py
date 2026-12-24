#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Splits a C++ file of this repository into several by a plan. It moves code and changes nothing else.

From the repository's root, in Git Bash, with Python 3.11 or newer:

  python docs/drafts/structure/split_cpp.py --pieces src/ui/theme/Materials.cpp            what a file is made of, and who uses it
  python docs/drafts/structure/split_cpp.py --dry-run docs/drafts/structure/materials.toml  the checks and the proof alone
  python docs/drafts/structure/split_cpp.py docs/drafts/structure/materials.toml            the split

THE PIECES
  A file is cut into whole lines: its head (from the licence's line to the last include), then each function, type, constant,
  variable, using, macro and #if block in its namespaces, each with the comment right above it. A class is one piece with the
  bodies in it, and so is all from an #if to its #endif. Joined, the pieces are the file again, to the byte (--join).
  A plan calls a piece by its name, after the named namespaces it is in but for the file's first one: kept::place. Where several
  share a name, its parameters tell them apart, as the file writes them: getShapeCorner (Look look, float corner). A comment over
  a namespace is a piece too: "namespace kept", or "namespace of isSameArea", its first piece, over one without a name.

THE PLAN
  A TOML file with these fields:
    source      the file to split
    internal    a new namespace for what several files share, in the one that the source's nameless namespaces are in
    cmake       "CMakeLists.txt" where it isn't named; "" for none
    [stays]     what stays in the source: its pieces; opening, lines to put after its first namespace's brace; the includes it
                drops, adds and keeps (one of a newer tree that is in none of them is told of)
    [[file]]    a new file: its path; its head, from the licence's line to the last include; its opening; its pieces; what it
                declares, in a header: the pieces that another file defines; and where they are needed own, names of pieces that
                mean something else in this file; above, a table of comments to write over pieces here; namespace, its first one,
                where that isn't the one that all of its pieces are in
    [[edit]]    a line of the docs, or a comment, that names what moved: path, old (there once), new. In a C++ file, one of the
                split's own too, it changes comments alone
  The order of the names in a plan means nothing: every file has its pieces in the source's order.

WHAT IT WRITES
  The new files, the source without what left it, the files' entries in CMakeLists.txt and the edits; all of it once every check
  and the proof have passed, or nothing. What the split forces, and the proof tells line by line:
    - what a header shows leaves the nameless namespace for the internal one, with the named one it is in (kept). What one new
      file alone uses stays in a nameless one there;
    - a declaration has the default arguments and its definition loses them; neither is static; a constant or a function that is
      whole in a header is inline; a variable that a header declares is extern there;
    - clang-format wraps some lines anew, as code comes nearer to the edge or moves from it.

WHAT STOPS IT
  A name of the plan that isn't there, or is there twice; a piece that the plan doesn't place, told with the line to paste into
  the plan; a piece used in a file that no header shows it to; an include that isn't there; a new file, or the internal
  namespace's name, that is there already; a variable that can change and would be whole in a header; an edit whose old text
  isn't there once, or that changes C++ code; a line that is new or gone and that nothing above forces.

WHAT IT CAN'T SEE
  It compiles nothing. Who uses what it tells by names and by the formatter's spaces, so a local or a member with a piece's name
  can fool it, and what a macro makes is hidden from it. It checks that a file includes the split's own headers, not the others.
  Whether an order of construction changes is for a reader: a constant with a constructor of its own, one that reads another's.

ON A NEWER TREE
  Give the source the newer text (take the other branch's whole file where a merge stops at it), then run the plan with --again:
  what the earlier run wrote is written over, and the entries and edits already made are left. What is new in the source stops
  the run by name until the plan places it. --from REVISION reads the source from a revision and needs no such step. --check
  --from REVISION writes nothing and says whether the tree has what the plan makes of that revision's source.

FOR SongPlayer.cpp AND DawProject.cpp
  - DawProject.cpp's classes (Writer, ArchiveWriter, DawProjectExport, WrittenView, ReadTracks, Reader) are one piece each, up to
    672 lines. No body can be taken out of its class: that rewrites it. One or two functions use each, so place those with it
    (describeDawProject with Writer, takeDawProject with Reader), and no header needs the class. One that two files need goes
    whole into a header, among its pieces.
  - A header that takes the song goes in src/model/<area>/internal/ (CLAUDE.md). A plan's quoted includes are looked for beside
    the file and under src/.
  - "namespace words = ..." is a piece, and it stays in one file: give each other file its own in opening.
  - SongPlayer.cpp's counters (devicesRead, curvesRead...) are one declaration that changes. Place it in one .cpp, and name it in
    the header's declares where another file counts too.
  - SongPlayer::HeldTracks is a type that the header only names, and SongPlayer::forEachAudioClip a template: each has to be whole
    where it is used.
  - A mark "// not user text: ..." goes with its piece, and covers its own line and the one below: where the formatter wraps a
    marked line anew, tools/check-architecture.sh tells whether it still does.
  - tools/check-architecture.sh counts X.h and X.cpp as one in its include loops (src/model, src/services): a header that X.cpp
    includes may not include X.h, nor have a .cpp of its name that does.
"""

import argparse
import collections
import dataclasses
import difflib
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tomllib


class Stop(Exception):
    """What stops the tool before it writes anything, and why."""


# ----------------------------------------------------------------------------------------------------------------------
# Reading C++

Token = collections.namedtuple("Token", "kind text at end")

TOKENS = re.compile(
    r"""(?P<space>\s+)
      | (?P<comment>//[^\n]*|/\*.*?\*/)
      | (?P<text>(?:u8|[uUL])?R"(?P<tag>[^()\\\s]{0,16})\(.*?\)(?P=tag)"
                |(?:u8|[uUL])?"(?:[^"\\\n]|\\.)*"
                |(?:u8|[uUL])?'(?:[^'\\\n]|\\.)+')
      | (?P<number>\.?[0-9](?:[eEpP][+-]|'[0-9A-Za-z]|[0-9A-Za-z_.])*)
      | (?P<word>[A-Za-z_][A-Za-z0-9_]*)
      | (?P<mark>::|->|<<|\.\.\.|.)
    """,
    re.X | re.S,
)
DIRECTIVE = re.compile(r"#(?:[^\\\n]|\\\n|\\.)*")
OPENING, CLOSING = "([{", ")]}"


def read_tokens(text):
    """The text's tokens, which joined are the text again. A directive is one token, with the comment on its line."""
    tokens, at, starts_line = [], 0, True

    while at < len(text):
        if starts_line and text[at] == "#":
            found, kind = DIRECTIVE.match(text, at), "directive"
        else:
            found = TOKENS.match(text, at)
            kind = found.lastgroup

        tokens.append(Token(kind, found.group(), at, found.end()))
        at = found.end()
        starts_line = kind == "space" and (starts_line or "\n" in found.group())

    return tokens


def read_code(text):
    """The tokens that are code: no spaces, no comments, no directives."""
    return [t for t in read_tokens(text) if t.kind not in ("space", "comment", "directive")]


def after_brackets(tokens, i):
    """The index after the bracket that closes the one at i."""
    depth = 0

    for k in range(i, len(tokens)):
        if tokens[k].kind == "mark":
            depth += (tokens[k].text in OPENING) - (tokens[k].text in CLOSING)

            if depth == 0:
                return k + 1

    raise Stop(f"a {tokens[i].text} isn't closed")


def after_angles(tokens, i):
    """The index after the > that closes the < at i."""
    depth = 0

    while i < len(tokens):
        if tokens[i].kind == "mark" and tokens[i].text in OPENING:
            i = after_brackets(tokens, i)
            continue

        depth += (tokens[i].text == "<") - (tokens[i].text == ">")
        i += 1

        if depth == 0:
            return i

    raise Stop("a < isn't closed")


def in_one_line(text):
    return re.sub(r"\s+", " ", text).strip()


SPECIFIERS = {"static", "inline", "constexpr", "consteval", "constinit", "extern", "thread_local", "explicit", "virtual", "friend"}
NO_NAMES = {"decltype", "alignas", "noexcept", "__declspec", "__attribute__", "requires"}


@dataclasses.dataclass
class Declaration:
    """What a piece declares, by the places of its code's tokens."""

    kind: str
    names: list
    code: list
    specifiers: set
    template: bool = False
    opening: int = -1  # the brackets of a function's parameters
    closing: int = -1
    body: int = -1  # the first token after a function's head: its body's brace, or the : = or ; that comes instead
    values: list = dataclasses.field(default_factory=list)  # of a variable: where each name ends and its value ends


def describe(text):
    """What a piece's text declares."""
    code = read_code(text)
    said = Declaration("", [], code, set())
    last, i = len(code) - 1, 0

    def joined(first, end):
        return in_one_line(text[code[first].at : code[end].end])

    def name_up_to(k):
        """A name that ends at a token, with the :: names before it and what is between < and > after it."""
        first = k

        if code[k].text == ">":
            depth = 0

            while depth or first == k:
                depth += (code[first].text == ">") - (code[first].text == "<")
                first -= 1

        while first >= 1 and code[first - 1].text in ("::", "~"):
            first -= 2 if first >= 2 and code[first - 1].text == "::" and code[first - 2].kind == "word" else 1

        return joined(first, k).replace(" ", "")

    if code[last].text == ")":  # a macro's call, which nothing ends
        said.kind, said.names = "macro", [joined(0, last)]
        return said

    while True:
        word = code[i].text

        if word == "[" and code[i + 1].text == "[":
            i = after_brackets(code, i)
        elif word == "template":
            said.template = True
            i = after_angles(code, i + 1)
        elif word in SPECIFIERS:
            said.specifiers.add(word)
            i += 1
        elif word in NO_NAMES:
            i = after_brackets(code, i + 1)
        else:
            break

    if word == "namespace":
        said.kind, said.names = "alias", [f"namespace {code[i + 1].text}"]
    elif word == "using" and code[i + 1].text == "namespace":
        said.kind, said.names = "using namespace", [joined(i, last - 1)]
    elif word == "using" and code[i + 2].text == "=":
        said.kind, said.names = "using", [code[i + 1].text]
    elif word == "using":
        said.kind, said.names = "using declaration", [joined(i, last - 1)]
    elif word == "typedef":
        said.kind, said.names = "using", [code[last - 1].text]
    elif word == "static_assert":
        said.kind, said.names = "assertion", [joined(i, last - 1)]
    elif word in ("class", "struct", "union", "enum"):
        k = i + 1 + (word == "enum" and code[i + 1].text in ("class", "struct"))

        while code[k].text == "[" or code[k].text in NO_NAMES:
            k = after_brackets(code, k + (code[k].text != "["))

        named = k

        while code[k].text != "final" and (code[k].kind == "word" or code[k].text in ("::", "<")):
            k = after_angles(code, k) if code[k].text == "<" else k + 1

        if code[k].text in ("{", ":", "final", ";"):
            name = joined(named, k - 1).replace(" ", "") if k > named else f"{word} {{ {code[k + 1].text}"

            if any(t.text == "{" for t in code[k:]):
                said.kind, said.names = "type", [name]
            else:
                said.kind, said.names = "forward", [joined(i, k - 1) + ";"]

    if said.kind:
        return said

    k = i

    while True:
        token = code[k]

        if token.text == "operator":
            first = k
            k += 1

            while code[k].text != "(" or code[k - 1].text == "operator":  # operator() has brackets in its name
                k += 2 if code[k].text == "(" else 1

            said.names = [name_up_to(first) + joined(first + 1, k - 1).replace(" ", "")]
            said.opening = k
            break
        elif token.text in NO_NAMES and code[k + 1].text == "(":
            k = after_brackets(code, k + 1)
        elif token.text == "<" and code[k - 1].kind == "word":
            k = after_angles(code, k)
        elif token.text == "(":
            if k == i or code[k - 1].kind != "word" and code[k - 1].text != ">":
                raise Stop(f"what this declares isn't known: {joined(0, min(last, 15))}...")

            said.names = [name_up_to(k - 1)]
            said.opening = k
            break
        elif token.text in ("=", "{", ";", "[", ","):
            break
        else:
            k += 1

    if said.opening >= 0:
        said.closing = after_brackets(code, said.opening) - 1
        said.body = next(n for n in range(said.closing + 1, last + 1) if code[n].text in ("{", ":", "=", ";"))
        said.kind = "function" if code[last].text == "}" or code[said.body].text == "=" else "prototype"
        return said

    # A variable or a constant, or several of one type.
    said.kind = "variable"

    while True:
        named = k - 1
        said.names.append(name_up_to(named))

        while code[k].text not in (",", ";"):
            k = after_brackets(code, k) if code[k].text in OPENING else k + 1

        said.values.append((named, k))

        if code[k].text == ";":
            return said

        k += 1

        while code[k].text in ("*", "&", "const"):
            k += 1

        k += 1


def get_parameters(text, said):
    """A function's parameters as its file writes them, in one line, and a const after them."""
    code = said.code
    inside = in_one_line(text[code[said.opening].end : code[said.closing].at])
    return f"({inside})" + (" const" if code[said.closing + 1].text == "const" else "")


# ----------------------------------------------------------------------------------------------------------------------
# Cutting a file into its parts


@dataclasses.dataclass
class Part:
    """Whole lines of a file: a piece, its head, or where a namespace opens or closes. The blank lines and the comments above
    its code are its own."""

    kind: str  # "head", "open", "close" or "end"; else a piece's (describe(), or "directive", "comment")
    text: str
    line: int  # where its code starts: for messages alone
    scope: tuple = ()  # the namespaces it is in as the file writes them, "" for one without a name
    blocks: tuple = ()  # which ones: the place of each one's opening among the parts
    names: list = dataclasses.field(default_factory=list)
    said: Declaration = None
    parameters: str = ""  # a function's
    label: str = ""  # what a plan calls it
    place: int = 0  # among the parts

    @property
    def body(self):
        return self.text.lstrip("\n")

    @property
    def gap(self):
        """The blank lines above it."""
        return len(self.text) - len(self.body)

    @property
    def lines(self):
        return self.body.count("\n")

    @property
    def is_piece(self):
        """Whether a plan says where it goes: a piece, or a namespace's opening with a comment above it."""
        return self.kind not in ("head", "open", "close", "end") or self.kind == "open" and self.has_comment

    @property
    def has_comment(self):
        return self.body.lstrip().startswith("/")


def cut(name, text):
    """A file's parts in their order. Joined, their texts are the file again, to the byte."""
    tokens = [t for t in read_tokens(text) if t.kind != "space"]
    parts, scope, blocks = [], [], []
    done, i = 0, 0

    def stop(at, why):
        raise Stop(f"{name}:{text.count(chr(10), 0, at) + 1}: {why}")

    def add(kind, first, last, names=()):
        """Takes the lines up to the one a token ends on into a part. The index of the first token after them."""
        nonlocal done
        end = text.find("\n", tokens[last].end)
        end = len(text) if end < 0 else end + 1
        line = text.count("\n", 0, tokens[first].at) + 1
        parts.append(Part(kind, text[done:end], line, tuple(scope), tuple(blocks), list(names), place=len(parts)))
        done = end
        after = last + 1

        while after < len(tokens) and tokens[after].at < end:
            if tokens[after].kind != "comment":
                stop(tokens[after].at, "two things on one line: format the file first (sh tools/format.sh)")

            after += 1

        return after

    def end_of_condition(k):
        """A directive's last token: its own, or an #if's #endif."""
        depth, first = 0, k

        while k < len(tokens):
            if tokens[k].kind == "directive":
                depth += bool(re.match(r"#\s*if", tokens[k].text)) - bool(re.match(r"#\s*endif", tokens[k].text))

                if depth <= 0:
                    return k

            k += 1

        stop(tokens[first].at, "an #if has no #endif")

    def end_of_declaration(k):
        """A declaration's last token: its ; or the brace that ends a function's body."""
        first, depth, before, is_value = k, 0, [], False

        while k < len(tokens):
            token = tokens[k]

            if token.kind == "directive":
                if re.match(r"#\s*if", token.text):
                    before.append(depth)
                elif re.match(r"#\s*el", token.text) and before:
                    depth = before[-1]  # each branch starts where the #if does
                elif re.match(r"#\s*endif", token.text) and before:
                    before.pop()
            elif token.text == "template" and tokens[k + 1].text == "<":
                k = after_angles(tokens, k + 1)
                continue
            elif token.kind == "mark" and token.text in OPENING:
                depth += 1
            elif token.kind == "mark" and token.text in CLOSING:
                depth -= 1
                is_call = depth == 0 and token.text == ")" and re.fullmatch(r"[A-Z][A-Z0-9_]+", tokens[first].text)

                if depth < 0:
                    break

                if depth == 0 and (token.text == "}" and not is_value or is_call and tokens[first + 1].text == "("):
                    after = k + 1

                    while after < len(tokens) and tokens[after].kind == "comment":
                        after += 1

                    if after == len(tokens):
                        return k

                    if "\n" in text[token.end : tokens[after].at] and tokens[after].text not in (";", "{", ",", ":", "catch"):
                        return k
            elif token.text == "=" and depth == 0 and "operator" not in (tokens[k - 1].text, tokens[k - 2].text):
                is_value = True
            elif token.text == ";" and depth == 0:
                return k

            k += 1

        stop(tokens[first].at, "where this ends isn't known")

    while i < len(tokens):
        above = i

        while i < len(tokens) and tokens[i].kind == "comment":
            i += 1

        if i > above and (i == len(tokens) or tokens[i].text == "}"):  # a comment over nothing
            i = add("comment", above, i - 1, [in_one_line(tokens[above].text)[:60]])
            continue

        token = tokens[i]

        if token.kind == "directive":
            i = add("directive", i, end_of_condition(i), [in_one_line(token.text)])
            continue

        if token.text == "}":
            if not scope:
                stop(token.at, "a brace closes nothing")

            i = add("close", i, i)
            scope.pop()
            blocks.pop()
            continue

        named = i + (token.text == "inline") + 1

        if tokens[named - 1].text == "namespace":
            brace = named

            while tokens[brace].text not in ("{", "=", ";"):
                brace += 1

            if tokens[brace].text == "{":
                inside = "".join(t.text for t in tokens[named:brace])
                place = len(parts)
                i = add("open", i, brace, [f"namespace {inside}".strip()])
                scope.append(inside)
                blocks.append(place)
                continue

        first = i
        i = add("piece", i, end_of_declaration(i))
        part = parts[-1]

        try:
            part.said = describe(part.text)
        except (Stop, IndexError, StopIteration) as error:
            stop(tokens[first].at, str(error) or "what this declares isn't known")

        part.kind, part.names = part.said.kind, part.said.names

        if part.kind in ("function", "prototype"):
            part.parameters = get_parameters(part.text, part.said)

    if scope:
        raise Stop(f"{name}: a namespace isn't closed")

    if done < len(text):
        parts.append(Part("end", text[done:], text.count("\n", 0, done) + 1, place=len(parts)))

    # What comes before the first namespace is the file's head: its comment and its includes.
    heads = next((n for n, p in enumerate(parts) if p.kind not in ("directive", "comment")), len(parts))

    if heads:
        parts = [Part("head", "".join(p.text for p in parts[:heads]), 1)] + parts[heads:]
        moved = {p.place: n for n, p in enumerate(parts) if n}

        for n, part in enumerate(parts):
            part.place = n
            part.blocks = tuple(moved[b] for b in part.blocks)

    name_pieces(parts)
    return parts


def name_pieces(parts):
    """Gives each piece the shortest name that it alone has: its own, with its parameters where several share it."""
    first = next((p.scope[0] for p in parts if p.scope), "")

    def with_scope(part, name):
        named = [s for s in part.scope[1:] if s]
        return "::".join(([] if part.scope[:1] in ((first,), ()) else ["", part.scope[0]]) + named + [name])

    pieces = [p for p in parts if p.is_piece]

    for part in pieces:
        if part.kind == "open" and part.names == ["namespace"]:  # one without a name goes by its first piece's
            part.names = ["namespace of " + next((p.names[0] for p in parts[part.place + 1 :] if p.names), "nothing")]

    for make in (lambda p: "", lambda p: " " + p.parameters if p.parameters else ""):
        counts = collections.Counter(with_scope(p, p.names[0]) + make(p) for p in pieces)

        for part in pieces:
            name = with_scope(part, part.names[0]) + make(part)

            if not part.label and counts[name] == 1:
                part.label = name

    for part in pieces:
        if part.kind == "prototype" or not part.label:
            part.label = with_scope(part, part.names[0]) + (" " + part.parameters if part.parameters else "")

        if part.kind == "prototype":
            part.label += ";"

        part.names = [with_scope(part, n) for n in part.names]

    # What still shares a name (two assertions alike, two comments) is told apart by its order.
    for name, count in collections.Counter(p.label for p in pieces).items():
        if count > 1:
            for n, part in enumerate([p for p in pieces if p.label == name][1:], 2):
                part.label += f" #{n}"


# ----------------------------------------------------------------------------------------------------------------------
# What a split changes in a piece's text


def edited(text, edits):
    """The text with some of its parts replaced: (from, to, by what)."""
    for first, end, by in sorted(edits, reverse=True):
        text = text[:first] + by + text[end:]

    return text


def without(said, specifier):
    """The edits that take a specifier out of a declaration."""
    head = said.body if said.body >= 0 else said.values[0][0]
    return [(t.at, said.code[k + 1].at, "") for k, t in enumerate(said.code[:head]) if t.text == specifier]


def without_defaults(said):
    """The edits that take a function's default arguments out of its definition: its declaration in the header has them."""
    code, k, edits = said.code, said.opening + 1, []

    def next_after(k):
        if code[k].text in OPENING:
            return after_brackets(code, k)

        return after_angles(code, k) if code[k].text == "<" and code[k - 1].kind == "word" else k + 1

    while k < said.closing:
        if code[k].text != "=":
            k = next_after(k)
            continue

        first = k

        while k < said.closing and code[k].text != ",":
            k = next_after(k)

        edits.append((code[first - 1].end, code[k - 1].end, ""))

    return edits


def declare(part):
    """The line that a header has for a piece which another file defines."""
    text, said, code = part.text, part.said, part.said.code if part.said else []

    def refuse(why):
        raise Stop(f"{part.label} can't be declared alone: {why}")

    if part.kind == "function":
        if said.template or said.specifiers & {"inline", "constexpr", "consteval"}:
            refuse("a template, an inline and a constexpr function go whole into the header, among its pieces")

        first, end = code[0].at, code[said.body - 1].end
        line = edited(text[:end], without(said, "static"))[first:]
    elif part.kind == "variable":
        if said.template or said.specifiers & {"inline", "constexpr"}:
            refuse("a constant goes whole into the header, among its pieces")

        first = code[0].at
        line = edited(text[: code[said.values[0][0]].end], without(said, "static"))[first:]

        for (_, ends), (named, _) in zip(said.values, said.values[1:]):
            line += ", " + text[code[ends + 1].at : code[named].end]

        line = "extern " + line
    elif part.kind == "type" and not said.template:
        end = next(k for k, t in enumerate(code) if t.text in ("{", ":", "final"))
        line = text[code[0].at : code[end - 1].end]
    else:
        refuse(f"it is a {part.kind}, which goes whole into the header, among its pieces")

    if any(t.kind in ("comment", "directive") for t in read_tokens(line)):
        refuse("a comment or a directive is inside its head")

    return in_one_line(line) + ";\n"


def for_header(part):
    """The edits that let a piece stand whole in a header that several files include, as one thing in all of them."""
    said, code = part.said, part.said.code

    if part.kind not in ("function", "variable"):
        return []

    edits = without(said, "static")

    if part.kind == "variable":
        before = [t.text for t in code[: said.values[0][0]]]

        if not said.template and "constexpr" not in before and ("const" not in before or before[-1] == "*"):
            raise Stop(f"{part.label} can change, so it stays one object, in one .cpp file: place it there, and declare it here")
    elif said.specifiers & {"constexpr", "consteval"}:
        return edits  # it is inline as it is

    if said.template or "inline" in said.specifiers:
        return edits

    first = next(k for k, t in enumerate(code) if t.text not in ("[", "]", "nodiscard", "maybe_unused"))
    first += code[first].text == "static"
    return edits + [(code[first].at, code[first].at, "inline ")]


def moved_to(text, column):
    """A piece's text with its code at another column. A directive stays where it is written, as does the inside of a raw string."""
    tokens = read_tokens(text)
    code = next((t for t in tokens if t.kind not in ("space", "comment", "directive")), None) or next(
        t for t in tokens if t.kind != "space"
    )
    by = column - (code.at - (text.rfind("\n", 0, code.at) + 1))

    if by == 0 or code.kind == "directive":
        return text

    still = set()

    for token in tokens:
        if token.kind in ("directive", "text"):
            first = text.count("\n", 0, token.at) + (token.kind == "text")
            still.update(range(first, text.count("\n", 0, token.end) + 1))

    lines = text.split("\n")

    for n, line in enumerate(lines):
        if line and n not in still:
            lines[n] = " " * by + line if by > 0 else line[min(-by, len(line) - len(line.lstrip(" "))) :]

    return "\n".join(lines)


# ----------------------------------------------------------------------------------------------------------------------
# The plan


@dataclasses.dataclass
class Target:
    """A file that the split writes: a new one, or the source with what stays in it."""

    path: str
    head: str = ""  # of a new file: all that is above its namespace
    opening: str = ""  # lines right after its first namespace's brace
    namespace: str = ""  # its first namespace, where that isn't the one that all of its pieces are in
    pieces: list = dataclasses.field(default_factory=list)
    declares: list = dataclasses.field(default_factory=list)
    above: dict = dataclasses.field(default_factory=dict)  # a comment to write over a piece, by the piece's name
    drops: list = dataclasses.field(default_factory=list)  # of the source: the includes that go, and those that come
    adds: list = dataclasses.field(default_factory=list)
    keeps: list = dataclasses.field(default_factory=list)  # its includes that stay: another one is told of
    own: list = dataclasses.field(default_factory=list)  # names of pieces that mean something else in this file
    is_source: bool = False
    whole: list = dataclasses.field(default_factory=list)  # the parts that pieces and declares name
    declared: list = dataclasses.field(default_factory=list)
    entries: list = dataclasses.field(default_factory=list)
    home: tuple = ()  # its first namespace

    @property
    def is_header(self):
        return self.path.endswith(".h")

    @property
    def name(self):
        return pathlib.PurePosixPath(self.path).name


@dataclasses.dataclass
class Entry:
    """What a file has of a piece, its whole text or its declaration, and the namespaces that is in there."""

    part: Part
    scope: tuple
    text: str  # as the split leaves it, before it is indented and formatted
    is_declaration: bool = False


def read_plan(path):
    """A plan, checked for fields that no plan has."""
    with open(path, "rb") as file:
        try:
            plan = tomllib.load(file)
        except tomllib.TOMLDecodeError as error:
            raise Stop(f"{path}: {error}") from None

    known = {
        "the plan": {"source", "internal", "cmake", "stays", "file", "edit"},
        "[stays]": {"pieces", "opening", "above", "own", "keeps", "drops", "adds"},
        "[[file]]": {"path", "head", "opening", "namespace", "pieces", "declares", "above", "own"},
        "[[edit]]": {"path", "old", "new"},
    }

    def check(table, where):
        if unknown := set(table) - known[where]:
            raise Stop(f"{path}: {where} has no {', '.join(sorted(unknown))}: only {', '.join(sorted(known[where]))}.")

    check(plan, "the plan")
    check(plan.get("stays", {}), "[stays]")

    for table in plan.get("file", []):
        check(table, "[[file]]")

    for table in plan.get("edit", []):
        check(table, "[[edit]]")

    if "source" not in plan or not plan.get("file") or any("path" not in f or "head" not in f for f in plan["file"]):
        raise Stop(f"{path}: a plan has a source and at least one [[file]], each with a path and a head.")

    return plan


def to_toml(name):
    return '"' + name.replace("\\", "\\\\").replace('"', '\\"') + '"'


def place_pieces(source, parts, targets):
    """Finds each piece that the plan names. Stops where one is missing, is named twice or has no place."""
    pieces = [p for p in parts if p.is_piece]
    called = collections.defaultdict(list)
    problems, places = [], {}

    for part in pieces:
        for name in {in_one_line(n) for n in (part.label, *part.names, *(f"{n} {part.parameters}" for n in part.names))}:
            called[name].append(part)

    def find(name, target):
        name = in_one_line(name)
        found = [p for p in pieces if p.label == name] or called.get(name, [])

        if len(found) == 1:
            return found[0]

        if found:
            problems.append(f"{to_toml(name)} ({target.path}) is the name of {len(found)} pieces of {source}. Say which:")
            problems.extend(f"    {to_toml(p.label)},  # line {p.line}" for p in found)
        else:
            near = difflib.get_close_matches(name, [p.label for p in pieces], 3, 0.6)
            problems.append(f"{to_toml(name)} ({target.path}) isn't in {source}{': the nearest are ' * bool(near)}{', '.join(near)}.")

        return None

    for target in targets:
        for name in target.pieces:
            if part := find(name, target):
                if part.place in places:
                    problems.append(f"{to_toml(name)} is placed twice: in {places[part.place].path} and in {target.path}.")
                else:
                    places[part.place] = target
                    target.whole.append(part)

        for name in target.declares:
            if part := find(name, target):
                target.declared.append(part)

        for name in list(target.above):
            if part := find(name, target):
                target.above[part.label] = target.above.pop(name)

        target.whole.sort(key=lambda p: p.place)
        target.declared.sort(key=lambda p: p.place)

    without_place = [p for p in pieces if p.place not in places]

    if without_place:
        problems.append(f"{source} has what the plan doesn't place. Paste each line among the pieces of the file it goes to:")

    for part in without_place:
        before = next((p for p in reversed(pieces) if p.place < part.place and p.place in places), None)
        near = f", after {before.label} ({places[before.place].name})" if before else ""
        problems.append(f"    {to_toml(part.label)},  # line {part.line}, {part.lines} lines{near}")

    if problems:
        raise Stop("\n".join(problems))

    return places


def common_start(rows):
    """What several tuples all begin with."""
    count = next((n for n, level in enumerate(zip(*rows)) if len(set(level)) > 1), min(map(len, rows)))
    return rows[0][:count]


def give_scopes(parts, targets, internal):
    """What each file has of its pieces, in the source's order, and the namespaces each is in there."""
    shared = {p.place for t in targets if t.is_header for p in t.whole + t.declared}
    declared = {p.place for t in targets for p in t.declared}
    named = {p.scope[: p.scope.index("") + 2] for p in parts if p.place in shared and "" in p.scope[:-1]}

    def rescope(part, target):
        """What several files share leaves the namespace without a name for the internal one, with the named one it is in. What
        one new file alone uses goes into one without a name there: in the same named one, or, None, in the file's first."""
        if "" not in part.scope:
            return part.scope

        at = part.scope.index("")
        outer, inner = part.scope[:at], part.scope[at + 1 :]
        moves = part.scope[: at + 2] in named

        if part.place not in shared and not moves:
            return part.scope if inner or target.is_source else None

        if not internal:
            raise Stop(f'{part.label} is shared, and the plan names no namespace for that (internal = "...").')

        if part.place in shared or part.kind in ("using namespace", "alias"):
            return outer + (internal,) + inner

        if target.is_source:
            raise Stop(f"{part.label} stays in {target.path}, while others of its namespace leave it: place it with them, or declare it.")

        return outer + (internal,) + inner + ("",)

    for target in targets:
        entries = [Entry(p, rescope(p, target), declare(p), True) for p in target.declared]

        for part in target.whole:
            if part.kind == "open":
                continue

            edits = []

            if target.is_header and "" in part.scope and part.said:
                edits = for_header(part)
            elif part.place in declared and part.kind in ("function", "variable"):
                edits = without(part.said, "static") + (without_defaults(part.said) if part.kind == "function" else [])

            entries.append(Entry(part, rescope(part, target), edited(part.text, edits).lstrip("\n")))

        entries.sort(key=lambda e: e.part.place)

        if not entries:
            raise Stop(f"{target.path} gets no piece.")

        # The namespace that all of them are in, up to one without a name, or the one the plan gives the file.
        scopes = [e.scope for e in entries if e.scope is not None] or [parts[1].scope + tuple(parts[1].names[0].split()[1:])]
        home = common_start([s[: s.index("")] if "" in s else s for s in scopes])

        if target.namespace:
            home = next((s[:n] for s in scopes for n in range(1, len(s) + 1) if "::".join(s[:n]) == target.namespace), home + ("?",))

        if any(s[: len(home)] != home for s in scopes):
            raise Stop(f"{target.path}: not all of its pieces are in {target.namespace}.")

        for entry in entries:
            entry.scope = home + ("",) if entry.scope is None else entry.scope

        target.home, target.entries = home, entries


# ----------------------------------------------------------------------------------------------------------------------
# Writing a file


class Composer:
    """Writes a file's text below its head: its pieces, the namespaces they are in, and the blank lines between them."""

    def __init__(self, target, parts):
        self.target, self.parts = target, parts
        self.out = []
        self.blocks = []  # those open: each one's names, and the place of the source's part that opened it, None for a new one
        self.starts = True  # whether a brace, or the file's head, is right above
        self.last = 0 if target.is_source and parts[0].kind == "head" else None  # the place of the part right above, None for new text
        self.comments = [p for p in target.whole if p.kind == "open"]
        self.opening = target.opening.strip("\n")

    def compose(self):
        for entry in self.target.entries:
            self.write(entry)

        while self.blocks:
            self.close()

        if self.comments:
            raise Stop(f"{self.target.path} opens no namespace that the comment of {self.comments[0].label} could be over.")

        self.out.extend(p.text for p in self.parts if p.kind == "end" and self.target.is_source)
        return "".join(self.out)

    def path(self):
        return tuple(name for names, _ in self.blocks for name in names)

    def indent(self):
        """Of what is in the blocks now open: the first one's content isn't indented."""
        return 4 * max(0, len(self.blocks) - 1)

    def gap(self, part):
        """The blank lines above what comes now: a part's own where the same is above it as in the source."""
        if part is not None and self.last is not None and part.place == self.last + 1:
            return "\n" * part.gap

        return "" if self.starts else "\n"

    def closing_of(self, place):
        return next(p for p in self.parts if p.kind == "close" and p.blocks[-1] == place)

    def close(self):
        names, place = self.blocks.pop()

        if place is None:
            self.out.append(f"{' ' * self.indent()}}} // namespace{' ' * bool(names[0])}{'::'.join(names)}\n")
            self.last = None
        else:
            closing = self.closing_of(place)
            self.out.append("\n" * closing.gap * (self.last is not None and closing.place == self.last + 1) + closing.body)
            self.last = closing.place

        self.starts = False

    def open(self, names, place, comments):
        part = None if place is None else self.parts[place]
        indent = " " * self.indent()
        self.out.append(self.gap(part))

        for comment in comments:
            text = moved_to(comment.body, self.indent())
            self.out.append(text[: re.search(r"^ *(inline )?namespace\b", text, re.M).start()])

        if part is None or part.has_comment:
            inline = "inline " if part and re.search(r"^ *inline namespace\b", part.text, re.M) else ""
            self.out.append(f"{indent}{inline}namespace{' ' * bool(names[0])}{'::'.join(names)}\n{indent}{{\n")
        else:
            self.out.append(part.body)

        self.blocks.append((names, place))
        self.last, self.starts = place, True

        if self.opening:
            self.out.append(self.opening + "\n")
            self.opening, self.last, self.starts = "", None, False

    def is_one_with(self, first, second):
        """Whether two of the source's blocks alike become one: all that was between them, which had to be something, left."""
        between = self.parts[self.closing_of(first).place + 1 : second]
        comments = self.parts[first].has_comment or self.parts[second].has_comment
        return not comments and any(p.kind not in ("open", "close") for p in between)

    def write(self, entry):
        part, scope = entry.part, entry.scope

        def own(level):
            """The source's block that the entry is in at a level, where it is still in that one."""
            if self.target.is_source and level < len(scope) and scope[: level + 1] == part.scope[: level + 1]:
                return part.blocks[level]

            return None

        # The blocks that it is in stay open, the others close.
        keep, inside = 0, ()

        for names, place in self.blocks:
            there = own(len(inside))

            if scope[: len(inside) + len(names)] != inside + names:
                break

            if None not in (place, there) and place != there and not self.is_one_with(place, there):
                break

            inside, keep = inside + names, keep + 1

        while len(self.blocks) > keep:
            self.close()

        # The others that it is in open: a file's first namespace, then the rest, named ones in one where the split makes them.
        blocks = []

        while len(inside) < len(scope):
            level = len(inside)
            names = (scope[level],)

            if not blocks and not self.blocks and not self.target.is_source and self.target.home:
                names = self.target.home
            elif own(level) is None and names[0]:
                while level + len(names) < len(scope) and scope[level + len(names)]:
                    names += (scope[level + len(names)],)

            blocks.append((names, own(level), []))
            inside += names

        # A comment over a namespace in the source goes over the one that has its name, or over the last where it has none.
        for comment in [c for c in self.comments if c.place in part.blocks]:
            name = part.scope[part.blocks.index(comment.place)]
            found = [b for b in blocks if name in b[0]] or [b for b in blocks if not name]

            if found:
                found[-1][2].append(comment)
                self.comments.remove(comment)

        for block in blocks:
            self.open(*block)

        above = self.target.above.get(part.label, "").strip("\n")
        indent = " " * self.indent()

        if entry.is_declaration:
            self.out.append("" if self.starts or self.follows_a_declaration and not above else "\n")
        else:
            self.out.append(self.gap(part))

        self.out.extend(indent + line + "\n" for line in above.split("\n") if above)
        self.out.append(indent + entry.text if entry.is_declaration else moved_to(entry.text, self.indent()))
        self.last, self.starts = None if entry.is_declaration else part.place, False
        self.follows_a_declaration = entry.is_declaration


# ----------------------------------------------------------------------------------------------------------------------
# Who uses what

# The words that can stand right before a name that is used. After any other word, a name is what a declaration declares.
BEFORE_A_USE = set(
    """and case co_await co_return co_yield const consteval constexpr constinit delete do else explicit extern final friend goto if
    inline mutable new noexcept not operator or override private protected public requires return sizeof static template thread_local
    throw typename virtual volatile while""".split()
)


def find_uses(text):
    """What some code names, each name with the one before its ::, and the namespaces that a using inside it opens. Left out are
    members after . and ->, and the names that it declares itself, which the formatter's spaces tell (type& name, a & b)."""
    code = read_code(text)
    uses, own, opened = set(), set(), set()

    def touches(k):
        return k > 0 and code[k - 1].end == code[k].at

    for k, token in enumerate(code):
        before = code[k - 1].text if k else ""
        after = code[k + 1].text if k + 1 < len(code) else ""
        run = k - 1  # the token before the & and * that are before this one

        while run >= 0 and code[run].text in ("&", "*"):
            run -= 1

        if token.text == "[" and run >= 0 and code[run].text == "auto":
            own.update(t.text for t in code[k : after_brackets(code, k)])

        if token.kind != "word" or before in (".", "->"):
            continue

        if before == "::":
            uses.add((code[k - 2].text if k > 1 and code[k - 2].kind == "word" else "::", token.text))

            if k > 2 and "using namespace" in in_one_line(text[code[max(0, k - 6)].at : token.at]) and after == ";":
                opened.add(token.text)

            continue

        if before in ("struct", "class", "enum", "union"):
            is_own = after in ("{", ":", "final")
        elif before in ("using", "namespace"):
            is_own = after == "="

            if before == "namespace" and k > 1 and code[k - 2].text == "using" and after == ";":
                opened.add(token.text)
        elif k and code[k - 1].kind == "word":
            is_own = before not in BEFORE_A_USE
        elif before == ">":
            is_own = touches(k - 1) and not touches(k)
        else:
            is_own = run < k - 1 and touches(run + 1) and not touches(k)

        if is_own:
            own.add(token.text)
        else:
            uses.add(("", token.text))

    return {(q, n) for q, n in uses if q or n not in own}, opened


def get_names(part):
    """The names that code calls a piece by, each without what is before its ::."""
    if found := re.match(r"#\s*define\s+(\w+)", part.names[0] if part.names else ""):
        return [found[1]]

    if part.kind not in ("function", "variable", "type", "using", "alias"):
        return []

    names = [re.sub(r"<.*>$", "", n).split("::")[-1].split(" ")[-1] for n in part.names]
    return [n for n in names if re.fullmatch(r"\w+", n)]


def split_scope(scope):
    """A place's namespaces, each by itself, without those that have no name."""
    return tuple(name for s in scope for name in s.split("::") if name)


def find_users(parts, entries):
    """For each piece, by its place, the entries that use it."""
    opened = collections.defaultdict(set)  # the namespaces that a using opens in another one, for the whole file
    users = collections.defaultdict(list)

    for part in parts:
        if part.kind == "using namespace":
            opened[split_scope(part.scope)].add(re.split(r"::|\s", part.names[0])[-1])

    pieces = [(p, split_scope(p.scope), set(get_names(p))) for p in parts if p.is_piece]

    for entry in entries:
        uses, own_opened = find_uses(entry.text)
        here = split_scope(entry.part.scope)
        seen = own_opened.union(*(opened[here[:n]] for n in range(len(here) + 1)))
        names = {n for _, n in uses}

        for part, scope, called in pieces:
            if part is entry.part or not called & names:
                continue

            is_seen = here[: len(scope)] == scope or scope[-1] in seen
            through = {scope[-1]} | {s[-1] for s, spaces in opened.items() if s and scope[-1] in spaces} if scope else set()

            if any(n in called and (q in through or not q and is_seen) for q, n in uses):
                users[part.place].append(entry)

    return users


def check_uses(parts, targets, places, own_headers):
    """Stops where a file uses a piece that another one has, and includes no header that shows it. Returns what to look at."""
    problems, notes = [], []
    not_included = collections.defaultdict(list)
    header_of = {p.place: t for t in targets if t.is_header for p in t.whole + t.declared}
    whole_in_header = {p.place for t in targets if t.is_header for p in t.whole}
    in_own_headers = {t.text for text in own_headers for t in read_code(text)}
    users = {t.path: find_users(parts, t.entries) for t in targets}
    new_paths = [t.path for t in targets if not t.is_source]
    included = {t.path: {find_header(i.strip('"'), t.path, new_paths) for i in find_includes(t.head)} for t in targets}
    said_there = {t.path: {*t.own, *(c.text for c in read_code(t.opening))} for t in targets}

    for part in parts:
        names = get_names(part) if part.is_piece else []

        if part.kind == "prototype" and "" in part.scope:
            defined = next((p for p in parts if p.kind == "function" and p.label == part.label[:-1]), None)

            if defined and places[defined.place] is not places[part.place]:
                problems.append(f"{part.label} is in {places[part.place].path}, and its body in {places[defined.place].path}.")

        if not names:
            continue

        # What a header that the source includes declares already: a class's member, a function that others call. Not a template's
        # body, nor an inline one, which has to be where it is used.
        home, header = places[part.place], header_of.get(part.place)
        said = part.said or Declaration("", [], [], set())
        is_body = part.kind == "function" and (said.template or said.specifiers & {"inline", "constexpr", "consteval"})
        is_known = "" not in part.scope and set(names) <= in_own_headers and "static" not in said.specifiers and not is_body
        is_used_elsewhere = False

        for target in targets:
            by = [e.part.label for e in users[target.path].get(part.place, []) if not set(names) & said_there[target.path]]

            if not by or target is home:
                continue

            is_used_elsewhere = True
            used = f"{part.label} ({home.name}) is used in {target.path}, by {', '.join(by[:4])}{' and others' * (len(by) > 4)}"

            if header is None and is_known:
                if part.kind == "type":
                    notes.append(f"{used}. The headers that {home.name} includes may only declare it.")
            elif header is None:
                problems.append(f"{used}: a header has to show it.")
            elif header is not target and header.path not in included[target.path]:
                not_included[target.path, header.name].append(part.label)
            elif part.kind == "type" and part.place not in whole_in_header:
                notes.append(f"{used}, where {header.name} only declares it.")

        if header is not None and not is_used_elsewhere and not users[header.path].get(part.place):
            notes.append(f"{part.label} is in {header.name}, and nothing but {home.name} uses it.")

    for (path, header), labels in not_included.items():
        problems.append(f"{path} doesn't include {header}, and uses {', '.join(labels)}.")

    if problems:
        problems.append("(A name that means something else in a file goes into that file's own = [...] in the plan.)")
        raise Stop("\n".join(problems))

    return notes


# ----------------------------------------------------------------------------------------------------------------------
# The files around the split

INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*(<[^>]+>|"[^"]+")', re.M)


def find_includes(text):
    return INCLUDE.findall(text)


def change_includes(head, target):
    """The source's head without the includes that the plan drops, and with those that it adds, each after the last one like it."""
    lines = head.split("\n")

    def like(include):
        return "own" if include[0] == '"' else "library" if "/" in include or "." in include else "standard"

    for include in target.drops:
        found = [n for n, line in enumerate(lines) if find_includes(line) == [include]]

        if len(found) != 1:
            raise Stop(f"{target.path} includes {include} {len(found)} times, and the plan drops it: drops = [...] in [stays].")

        del lines[found[0]]

    for include in target.adds:
        if include in find_includes(head):
            raise Stop(f"{target.path} includes {include} already, and the plan adds it: adds = [...] in [stays].")

        found = [n for n, line in enumerate(lines) if [like(i) for i in find_includes(line)] == [like(include)]]

        if not found:
            raise Stop(f"{target.path} has no include that {include} could go after.")

        lines.insert(found[-1] + 1, f"#include {include}")

    # A group of includes that all went leaves no blank lines of its own.
    return re.sub(r"\n{3,}", "\n\n", "\n".join(lines))


def add_to_cmake(text, source, paths, is_again):
    """CMakeLists.txt with the new files in the source's list, each where its name goes in it."""
    lines = text.split("\n")

    def entry(n):
        found = re.fullmatch(r"([ \t]+)([\w.+/-]+)(\)?)", lines[n]) if n < len(lines) else None
        return found[2] if found else ""

    for path in paths:
        if any(entry(n) == path for n in range(len(lines))):
            if not is_again:
                raise Stop(f"CMakeLists.txt lists {path} already.")

            continue

        found = [n for n in range(len(lines)) if entry(n) == source]

        if len(found) != 1:
            raise Stop(f"CMakeLists.txt lists {source} {len(found)} times.")

        n = found[0]
        folder = source.rpartition("/")[0]

        while entry(n + 1).rpartition("/")[0] == folder and entry(n + 1).lower() < path.lower():
            n += 1

        indent, _, closing = re.fullmatch(r"([ \t]+)([\w.+/-]+)(\)?)", lines[n]).groups()
        lines[n] = indent + entry(n)
        lines.insert(n + 1, indent + path + closing)

    return "\n".join(lines)


def make_edit(text, edit, is_again):
    """A file with one of the plan's edits made."""
    old, new, path = edit["old"], edit["new"], edit["path"]

    if new and text.count(new):
        if is_again:
            return text

        raise Stop(f"{path} has what an edit of the plan writes already: {in_one_line(new)[:100]}")

    if text.count(old) != 1:
        raise Stop(f"{path} has what an edit of the plan replaces {text.count(old)} times, not once: {in_one_line(old)[:100]}")

    made = text.replace(old, new)

    if path.endswith((".cpp", ".h")) and words_of(made, False) != words_of(text, False):
        raise Stop(f"{path}: an edit of the plan changes more than comments: {in_one_line(new)[:100]}")

    return made


def find_formatter():
    """The clang-format that tools/format.sh uses."""
    path = os.environ.get("CLANG_FORMAT")

    if not path:
        said = subprocess.run(["sh", "tools/format.sh", "--which"], capture_output=True, text=True)
        path = said.stdout.partition("\n")[0].strip()  # its version is in the lines below

        if said.returncode or not path:
            raise Stop(f"tools/format.sh finds no clang-format. {said.stderr.strip()}")

    if found := shutil.which(re.sub(r"^/([a-z])/", r"\1:/", path) if os.name == "nt" else path):
        return found

    raise Stop(f"{path} isn't a program that runs.")


def format_text(formatter, path, text):
    said = subprocess.run([formatter, "--style=file", f"--assume-filename={path}"], input=text.encode(), capture_output=True)

    if said.returncode:
        raise Stop(f"clang-format fails on {path}: {said.stderr.decode(errors='replace').strip()}")

    return said.stdout.decode()


def read_file(path):
    with open(path, encoding="utf-8", newline="") as file:
        return file.read()


def read_revision(revision, path):
    said = subprocess.run(["git", "show", f"{revision}:{path}"], capture_output=True)

    if said.returncode:
        raise Stop(said.stderr.decode(errors="replace").strip())

    return said.stdout.decode()


def find_header(include, path, new_paths):
    """The path of a quoted include: next to the file that has it, or under src/."""
    for folder in (path.rpartition("/")[0], "src"):
        found = os.path.normpath(f"{folder}/{include}").replace("\\", "/")

        if found in new_paths or os.path.isfile(found):
            return found

    return None


def find_mentions(source, texts, new_paths):
    """The lines of the docs, the code and the data that name the source by its file's name, as the split leaves them, but for
    those of its own new files."""
    name = pathlib.PurePosixPath(source)
    pattern = re.compile(rf"(?<![\w-]){re.escape(name.stem)}\.(?:{name.suffix[1:]}\b|\*)")
    folders = ("docs", "src", "tests", "tools", "resources", "cmake", ".github")
    kinds = (".cpp", ".h", ".md", ".json", ".txt", ".cmake", ".sh", ".yml")
    paths = [p for folder in folders for p in sorted(pathlib.Path(folder).rglob("*"))] + sorted(pathlib.Path().glob("*.md"))
    found = []

    for path in paths:
        where = path.as_posix()

        if path.suffix not in kinds or where in new_paths or where.startswith(("docs/archive/", "docs/drafts/")):
            continue

        for n, line in enumerate((texts[where] if where in texts else read_file(where)).split("\n"), 1):
            for named in pattern.finditer(line):
                first, end = max(0, named.start() - 70), named.end() + 40
                found.append(f"{where}:{n}: {'...' * (first > 0)}{in_one_line(line[first:end])}{'...' * (end < len(line))}")

    return found


def check_heads(plan, targets, is_again):
    """Stops where a new file is there already, or its head lacks what every file has or includes what isn't there."""
    problems = []
    new_paths = [t.path for t in targets if not t.is_source]
    internal = plan.get("internal", "")

    for target in targets[1:]:
        if os.path.exists(target.path) and not is_again:
            problems.append(f"{target.path} is there already (--again writes over what an earlier run made).")

        if not target.head.startswith("// SPDX-License-Identifier: AGPL-3.0-or-later\n"):
            problems.append(f"{target.path}: its head doesn't begin with the licence's line.")

        if target.is_header != bool(re.search(r"^#pragma once$", target.head, re.M)):
            problems.append(f"{target.path}: a header, and no other file, has #pragma once.")

        for include in find_includes(target.head):
            if include[0] == '"' and not find_header(include.strip('"'), target.path, new_paths):
                problems.append(f"{target.path} includes {include}, which isn't there.")

    if internal and not is_again:
        paths = [p for f in ("src", "tests", "tools") for p in pathlib.Path(f).rglob("*") if p.suffix in (".cpp", ".h")]

        if there := next((p for p in paths if re.search(rf"\b{internal}\b", read_file(p))), None):
            problems.append(f"{internal} names something in {there.as_posix()} already: the split's namespace has to be a new one.")

    if problems:
        raise Stop("\n".join(problems))


# ----------------------------------------------------------------------------------------------------------------------
# The proof


SPACES = ("namespace", "inline namespace")


def lines_of(text):
    """A text's lines without their indentation, and without the blank ones."""
    return [line.strip() for line in text.split("\n") if line.strip()]


def words_of(text, with_comments=True):
    """All of a text but its spaces: its code, its directives and its comments."""
    left_out = ("space",) if with_comments else ("space", "comment")
    return [t.text if t.kind != "directive" else in_one_line(t.text) for t in read_tokens(text) if t.kind not in left_out]


def prove(source, old, parts, targets, texts):
    """Reads the new files again and holds them against the old one. Each piece is in one file, whole, in its namespaces and in the
    order it had; and each line that is new or gone is one of those told here, which are all that the split forces."""
    told = []
    new_lines, gone_lines = collections.Counter(), collections.Counter()

    def tell(mark, lines):
        told.extend(f"    {mark} {line}" for line in lines)

    def tell_difference(old_lines, lines):
        """Both ways, each line in its order."""
        ours, theirs = collections.Counter(lines), collections.Counter(old_lines)
        tell("+", [line for line in lines if line in ours - theirs])
        tell("-", [line for line in old_lines if line in theirs - ours])

    def name_spaces(lines):
        """A namespace in one line: its { and its } go without saying."""
        return [f"{line} {{ ... }}" if line.startswith(SPACES) else line for line in lines if line[0] not in "{}"]

    def get_braces(parts):
        """The lines that open and close namespaces, without the comments over them."""
        return [line for p in parts if p.kind in ("open", "close") for line in lines_of(p.text)[-2 if p.kind == "open" else -1 :]]

    for target in targets:
        parts_now = cut(target.path, texts[target.path])
        pieces = [p for p in parts_now if p.kind not in ("head", "open", "close", "end")]
        is_old = target.is_source and parts[0].kind == "head"
        count = sum(not e.is_declaration for e in target.entries)
        told += ["", f"{target.path}: {count} pieces, {len(texts[target.path].splitlines())} lines"]

        # Its head, its namespaces, and what the plan puts at the start of the first one.
        for lines, old_lines in (
            (lines_of(parts_now[0].text) if parts_now[0].kind == "head" else [], lines_of(parts[0].text) if is_old else []),
            (get_braces(parts_now), get_braces(parts) if target.is_source else []),
        ):
            new_lines.update(lines)
            gone_lines.update(old_lines)
            tell_difference(name_spaces(old_lines), name_spaces(lines))

        opening = words_of(target.opening)

        while opening:
            piece = pieces.pop(0)

            if words_of(piece.text) != opening[: len(words_of(piece.text))]:
                raise Stop(f"{target.path} doesn't begin with its opening.")

            opening = opening[len(words_of(piece.text)) :]
            new_lines.update(lines_of(piece.text))
            tell("+", lines_of(piece.text))

        # Its pieces, one by one.
        if len(pieces) != len(target.entries):
            raise Stop(f"{target.path} has {len(pieces)} pieces, and the plan gives it {len(target.entries)}.")

        changes = []

        for piece, entry in zip(pieces, target.entries):
            above = target.above.get(entry.part.label, "")
            is_there = split_scope(piece.scope) == split_scope(entry.scope) and ("" in piece.scope) == ("" in entry.scope)

            if not is_there or words_of(piece.text) != words_of(above) + words_of(entry.text):
                raise Stop(f"{target.path}:{piece.line}: {piece.label} isn't what the plan makes of it.")

            lines = lines_of(piece.text)
            count = len(lines) if entry.is_declaration else len(lines_of(above))
            new_lines.update(lines[:count])
            tell("+", lines[:count])
            lines, old_lines = lines[count:], [] if entry.is_declaration else lines_of(entry.part.text)

            if lines == old_lines:
                continue

            is_edited = words_of(entry.part.text) != words_of(entry.text)
            changes.append(f"    in {entry.part.label}, {'which a header shows' if is_edited else 'wrapped anew by clang-format'}:")

            for kind, a, b, c, d in difflib.SequenceMatcher(None, old_lines, lines, autojunk=False).get_opcodes():
                if kind != "equal":
                    gone_lines.update(old_lines[a:b])
                    new_lines.update(lines[c:d])
                    changes += [f"        - {line}" for line in old_lines[a:b]] + [f"        + {line}" for line in lines[c:d]]

        told += changes

    # The same by the lines alone: what the files have more or less often of a line than the old one is what is told above.
    before = collections.Counter(lines_of(old))
    after = collections.Counter(line for text in texts.values() for line in lines_of(text))

    for line in before.keys() | after.keys():
        if after[line] - before[line] != new_lines[line] - gone_lines[line]:
            raise Stop(f"a line isn't accounted for: {before[line]} times in {source}, {after[line]} times in the new files: {line}")

    same, whole = (before & after).total(), before.total()
    told += [
        "",
        f"{same} of the {whole} lines of {source} that aren't blank are in these files, each as often as before.",
        "The others, and all that is new, are the lines told with - and +. Every piece is in one file, whole and in its order.",
    ]
    return told


# ----------------------------------------------------------------------------------------------------------------------
# The command line


def print_pieces(path):
    """A file's pieces as lines for a plan, each with who uses it."""
    parts = cut(path, read_file(path))
    entries = [Entry(p, p.scope, p.body) for p in parts if p.is_piece and p.kind != "open"]
    users = find_users(parts, entries)
    scope = None

    for part in parts:
        if not part.is_piece:
            continue

        if part.scope != scope:
            scope = part.scope
            print(f"\n# in {'::'.join(s or '(no name)' for s in scope) or 'no namespace'}")

        by = [e.part.label for e in users.get(part.place, [])]
        used = f"; used by {', '.join(by[:5])}{f' and {len(by) - 5} more' * (len(by) > 5)}" if by else ""
        print(f"    {to_toml(part.label)},  # line {part.line}, {part.lines} lines, {part.kind}{used}")


def join_again(paths):
    """Cuts files into their pieces and puts them together again, once by their texts and once as a split writes them."""
    for path in paths:
        text = read_file(path)
        parts = cut(path, text)
        target = Target(path, pieces=[p.label for p in parts if p.is_piece], is_source=True)

        if "".join(p.text for p in parts) != text:
            raise Stop(f"{path}: its parts joined aren't the file.")

        place_pieces(path, parts, [target])
        written = text

        if any(p.kind != "open" for p in target.whole):
            give_scopes(parts, [target], "")
            written = (parts[0].text if parts[0].kind == "head" else "") + Composer(target, parts).compose()

        if written != text:
            raise Stop(f"{path}: written with all of its pieces staying, it isn't the file.")

        print(f"{path}: {sum(p.is_piece for p in parts)} pieces, the same to the byte when joined and when written anew")


def split(path, options):
    plan = read_plan(path)
    source, is_again = plan["source"], options.again or options.check
    old = read_revision(options.revision, source) if options.revision else read_file(source)
    internal = plan.get("internal", "")

    if is_again and internal and re.search(rf"\b{internal}\b", old):
        raise Stop(f"{source} is split already: put the newer tree's whole file there first, or read it with --from REVISION.")

    parts = cut(source, old)
    targets = [Target(source, is_source=True, **plan.get("stays", {}))] + [Target(**f) for f in plan["file"]]
    head = parts[0].text if parts[0].kind == "head" else ""
    targets[0].head = head
    new_paths = [t.path for t in targets[1:]]
    check_heads(plan, targets, is_again)
    places = place_pieces(source, parts, targets)
    give_scopes(parts, targets, internal)
    headers = [find_header(i.strip('"'), source, []) for i in find_includes(head) if i[0] == '"']
    targets[0].head = change_includes(head, targets[0])
    notes = check_uses(parts, targets, places, [read_file(h) for h in headers if h])

    if known := targets[0].keeps + targets[0].drops:
        new = [i for i in find_includes(head) if i not in known]
        notes += [f"{source} includes {i}, which the plan doesn't know: a new file may need it." for i in new]

    # The files' texts, and the proof.
    formatter = find_formatter()
    texts = {}

    for target in targets:
        above = target.head if target.is_source else target.head.strip("\n") + "\n\n"
        texts[target.path] = format_text(formatter, target.path, above + Composer(target, parts).compose())

    print("\n".join(prove(source, old, parts, targets, texts)))

    # What names the files elsewhere, and the comments in them that name what moved.
    cmake = plan.get("cmake", "CMakeLists.txt")

    def tell(name, old_lines, lines):
        changes = [f"    - {line}" for line in old_lines] + [f"    + {line}" for line in lines]
        print(f"\n{name}:\n" + "\n".join(changes) if changes else f"\n{name}: as an earlier run left it")

    if cmake:
        listed = read_file(cmake)
        texts[cmake] = add_to_cmake(listed, source, new_paths, is_again)
        differences = [line for line in difflib.ndiff(listed.split("\n"), texts[cmake].split("\n")) if line[0] in "+-"]
        tell(cmake, [d[2:].strip() for d in differences if d[0] == "-"], [d[2:].strip() for d in differences if d[0] == "+"])

    for edit in plan.get("edit", []):
        name = edit["path"]
        before = texts[name] if name in texts else read_file(name)
        texts[name] = make_edit(before, edit, is_again and name not in (source, *new_paths))
        is_made = texts[name] != before
        tell(name, lines_of(edit["old"]) * is_made, lines_of(edit["new"]) * is_made)

    if notes:
        print("\nTo look at:")
        print("\n".join(f"    {note}" for note in notes))

    if mentions := find_mentions(source, texts, new_paths):
        print(f"\nWhat names {targets[0].name} once this is written. Where it speaks of what moved, the plan needs an [[edit]]:")
        print("\n".join(f"    {mention}" for mention in mentions))

    if options.check:
        if differ := [p for p, text in texts.items() if not os.path.exists(p) or read_file(p) != text]:
            raise Stop("These aren't what the plan makes: " + ", ".join(differ))

        print("\nThe tree has what the plan makes, to the byte.")
    elif options.dry_run:
        print("\nNothing written (--dry-run).")
    else:
        for name, text in texts.items():
            with open(name, "w", encoding="utf-8", newline="") as file:
                file.write(text)

        print("\nWritten. For the checks that read git's list of files: git add -N " + " ".join(new_paths))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("plan", nargs="?", help="the plan of a split, a .toml file")
    parser.add_argument("--dry-run", action="store_true", help="do all but write: the checks and the proof")
    parser.add_argument("--again", action="store_true", help="what an earlier run wrote may be there: the new files are written over")
    parser.add_argument("--from", dest="revision", metavar="REVISION", help="take the source as it is in a revision (git show)")
    parser.add_argument("--check", action="store_true", help="write nothing, and say whether the tree has what the plan makes")
    parser.add_argument("--pieces", metavar="FILE", help="list a file's pieces, as lines for a plan")
    parser.add_argument("--join", nargs="+", metavar="FILE", help="cut files and put them together again: the same to the byte?")
    options = parser.parse_args()

    if options.pieces:
        print_pieces(options.pieces)
    elif options.join:
        join_again(options.join)
    elif options.plan:
        split(options.plan, options)
    else:
        parser.print_usage()


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", newline="\n")

    try:
        main()
    except Stop as why:
        sys.exit(f"Stopped, with nothing written:\n{why}")
