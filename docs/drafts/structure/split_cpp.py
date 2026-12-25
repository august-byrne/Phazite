#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Splits C++ files of this repository by a plan: one into several, a header together with its .cpp, or several that give pieces
to one new file. It moves code and changes nothing else.

From the repository's root, in Git Bash, with Python 3.11 or newer:

  python docs/drafts/structure/split_cpp.py --pieces src/ui/theme/Materials.cpp            what a file is made of, and who uses it
  python docs/drafts/structure/split_cpp.py --dry-run docs/drafts/structure/materials.toml  the checks and the proof alone
  python docs/drafts/structure/split_cpp.py docs/drafts/structure/materials.toml            the split

THE PIECES
  A file is cut into whole lines: its head (from the licence's line to the last include), then each function, type, constant,
  variable, using, macro and #if block in its namespaces, each with the comment right above it, and with a "// clang-format on"
  right below. A class is one piece with the bodies in it, and so is all from an #if to its #endif. Joined, the pieces are the
  file again, to the byte (--join).
  A plan calls a piece by its name, after the named namespaces it is in but for the file's first one: kept::place. Where several
  share a name, its parameters tell them apart, as the file writes them: getShapeCorner (Look look, float corner). Where these
  are alike too, as of two blocks of one #if, a number does, from the top of the file: "#if JUCE_WINDOWS #1". A function's
  declaration goes by its name too, or as --pieces writes it: "getLoop (const Song&);". A comment over a namespace is a piece of
  its own: "namespace kept", or "namespace of isSameArea", its first piece, over one without a name.

THE PLAN
  A TOML file with these fields:
    source      the file to split
    internal    a new namespace for what several files share, in the one that the source's nameless namespaces are in; or that one
                itself (phazite), where what they share is to be one of its functions
    cmake       "CMakeLists.txt" where it isn't named; "" for none
    leaves      files whose includes stay as they are where a header is split: paths, or patterns of them (tests/*)
    [stays]     what stays in the source: its pieces; opening, lines to put after its first namespace's brace; the includes it
                drops, adds and keeps (where keeps is given, an include that is in none of them is told of), or its whole head,
                where more of it changes than its includes; own, above and declares, as a new file has them; and where another
                plan follows for the same source, or few of its pieces go, rest = true: what the plan names nowhere stays too,
                and is told
    [[source]]  in place of source and [stays], a table for each of several files that are split at once: its path, and the fields
                of [stays]
    [[file]]    a new file: its path; its head, from the licence's line to the last include; its opening; its pieces; what it
                declares, in a header: the pieces that another file defines; and where they are needed own, names of pieces that
                mean something else in this file; above, a table of comments to write over pieces here; namespace, its first one,
                where that isn't the one that all of its pieces are in
    [[edit]]    a line of the docs, or a comment, that names what moved: path, old (there once), new. In a C++ file it changes
                comments alone, and includes where the file isn't one of the split's own
  The order of the names in a plan means nothing: every file has its pieces in the source's order, the first source's first.

A HEADER WITH ITS .cpp, OR SEVERAL SOURCES
  Each is a [[source]]. A name is looked for among the file's own pieces, then in the sources of its kind, headers or not; where
  two of them have it, "Playback.cpp: getLoop" says which.
    - A type that a header declares ahead (class Song;) is a piece: place it in one file, and write it in the opening of each new
      one that needs it too. The tool names those.
    - A comment over a group of declarations is the first one's. Where the group parts, above can say it over the others.
    - What a source has in a nameless namespace and two files use is declared in a header, a new one or a source (declares).
    - Each other file of the repository that uses or defines what moved includes the header that has it now, and no longer the one
      that it came from, where it names nothing more of that. That one stays where a file would lose something else with it, and is
      told. A file in leaves, or one whose includes an [[edit]] changes, is left to the plan.

WHAT IT WRITES
  The new files, the sources without what left them, the files' entries in CMakeLists.txt, the includes of other files where a
  header is split, and the edits; all of it once every check and the proof have passed, or nothing. What the split forces, and the
  proof tells line by line:
    - what a header shows leaves the nameless namespace for the internal one, with the named one it is in (kept). What one new
      file alone uses stays in a nameless one there;
    - a declaration has the default arguments and its definition loses them; neither is static; a constant or a function that is
      whole in a header is inline; a variable that a header declares is extern there;
    - clang-format wraps some lines anew, as code comes nearer to the edge or moves from it.

WHAT STOPS IT
  A name of the plan that isn't there, or is there twice; a piece that the plan doesn't place, told with the line to paste into
  the plan; a piece that two files use and no header declares; a file that uses or defines what a header declares and doesn't
  see that one, or that uses what is in the internal namespace and doesn't open it; two things of one name in one file; an
  include that isn't there; a new file, or a new internal namespace's name, that is there already; a variable that can change
  and would be whole in a header; a line of a source that declares ahead what a header is to declare; a clang-format off that
  parts from its on; an edit whose old text isn't there once, whose new text is there beside it, or that changes C++ code; a
  file whose lines end as Windows ends them, with CR LF; a line that is new or gone and that nothing above forces.

WHAT IT CAN'T SEE
  It compiles nothing. Who uses what it tells by names and by the formatter's spaces, so a local or a member with a piece's name
  can fool it, and who uses an operator, or what a macro makes, is hidden from it. It looks for the headers of the sources' own
  pieces alone, and follows quoted includes alone: what a file had of another header, of the standard library or of JUCE through
  one that it no longer includes is for a reader. So is an order of construction that changes: a constant with a constructor of
  its own, one that reads another's. And so is a template's instantiation (template void f (int);), which has to be in the file
  that has the template's body.

ON A NEWER TREE
  Give each source the newer text (take the other branch's whole file where a merge stops at it), then run the plan with --again:
  what the earlier run wrote is written over, and the entries, includes and edits already made are left. What is new in a source
  stops the run by name until the plan places it. --from REVISION reads the sources from a revision and needs no such step.
  --check --from REVISION writes nothing and says whether the tree has what the plan makes of that revision's sources: with the
  revision that the split was made of, it tells the new files that someone changed since, which --again would write over.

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
import concurrent.futures
import dataclasses
import difflib
import fnmatch
import functools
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
MACRO = re.compile(r"[A-Z][A-Z0-9_]+")  # a macro's name, as this repository and JUCE write one
MARK = re.compile(r"(?://|/\*)\s*clang-format (on|off)\b")  # a comment that turns the formatter off, or on again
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

    if code[last].text == ")" or last == 0 and code[0].kind == "word":  # a macro's call or its name, which nothing ends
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

    def is_made_with_arguments(k):
        """Whether the brackets at k hold what a value is made with (const juce::String hint ("...");), not a function's parameters:
        they begin with a text or a number, or it is a constant, as no function's result is here, or more names follow."""
        n, is_constant = i, "constexpr" in said.specifiers

        while n < k:
            is_constant = code[n].text == "const" or is_constant and code[n].text not in ("*", "&")
            n = next_after(code, n)

        after = code[after_brackets(code, k)].text if k > i + 1 and code[k + 1].text != ")" else ""
        return after == "," or after == ";" and (is_constant or code[k + 1].kind in ("text", "number"))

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

            if is_made_with_arguments(k):
                break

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
            k = next_after(code, k)

        said.values.append((named, k))

        if code[k].text == ";":
            return said

        k += 1

        while code[k].text in ("*", "&", "const"):
            k += 1

        while code[k + 1].text == "::":
            k += 2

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
    number: int = 0  # among the pieces that share its name and can't be told apart by it, from the top of the file
    place: int = 0  # among the parts
    file: str = ""  # which it is cut from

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


def check_form(path, text):
    """Stops at a file whose lines the tool would mix with its own: every text file of the repository has LF alone."""
    if text.startswith("\ufeff"):
        raise Stop(f"{path} begins with a byte order mark: save it as UTF-8 without one first.")

    if at := text.find("\r") + 1:
        line = text.count("\n", 0, at) + 1
        raise Stop(f"{path}:{line} has a CR, as Windows ends its lines: save the file with LF alone first, as git stores it.")


def cut(name, text):
    """A file's parts in their order. Joined, their texts are the file again, to the byte."""
    check_form(name, text)
    tokens = [t for t in read_tokens(text) if t.kind != "space"]
    parts, scope, blocks = [], [], []
    done, i = 0, 0

    def stop(at, why):
        raise Stop(f"{name}:{text.count(chr(10), 0, at) + 1}: {why}")

    def add(kind, first, last, names=()):
        """Takes the lines up to the one a token ends on into a part. The index of the first token after them."""
        nonlocal done
        line = text.count("\n", 0, tokens[first].at) + 1
        after = last + 1

        def end_of_line(at):
            end = text.find("\n", at)
            return len(text) if end < 0 else end + 1

        end = end_of_line(tokens[last].end)

        while after < len(tokens) and tokens[after].at < end:
            if tokens[after].kind != "comment":
                stop(tokens[after].at, "two things on one line: format the file first (sh tools/format.sh)")

            after += 1

        # The mark that turns the formatter on again is the last line of what it was off for.
        if after < len(tokens) and (mark := MARK.match(tokens[after].text)) and mark[1] == "on":
            end = end_of_line(tokens[after].end)
            after += 1

        parts.append(Part(kind, text[done:end], line, tuple(scope), tuple(blocks), list(names), place=len(parts), file=name))
        done = end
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

        if MACRO.fullmatch(tokens[k].text):
            after = next((n for n in range(k + 1, len(tokens)) if tokens[n].kind != "comment"), None)

            if after is None or "\n" in text[tokens[k].end : tokens[after].at]:
                return k  # a macro alone on its line, as JUCE_END_IGNORE_WARNINGS_GCC_LIKE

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
                is_call = depth == 0 and token.text == ")" and MACRO.fullmatch(tokens[first].text)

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
        except Stop as error:
            stop(tokens[first].at, str(error))
        except (IndexError, StopIteration):
            stop(tokens[first].at, "what this declares isn't known")

        part.kind, part.names = part.said.kind, part.said.names

        if part.kind in ("function", "prototype"):
            part.parameters = get_parameters(part.text, part.said)

    if scope:
        raise Stop(f"{name}: a namespace isn't closed")

    if done < len(text):
        parts.append(Part("end", text[done:], text.count("\n", 0, done) + 1, place=len(parts), file=name))

    # What comes before the first namespace is the file's head: its comment and its includes.
    heads = next((n for n, p in enumerate(parts) if p.kind not in ("directive", "comment")), len(parts))

    if heads:
        parts = [Part("head", "".join(p.text for p in parts[:heads]), 1, file=name)] + parts[heads:]
        moved = {p.place: n for n, p in enumerate(parts) if n}

        for n, part in enumerate(parts):
            part.place = n
            part.blocks = tuple(moved[b] for b in part.blocks)

    name_pieces(parts)
    return parts


def cut_all(texts):
    """The parts of several files, by their paths, in one list: each file's after those of the file before it."""
    parts = []

    for path, text in texts.items():
        before = len(parts)

        for part in cut(path, text):
            part.place += before
            part.blocks = tuple(place + before for place in part.blocks)
            parts.append(part)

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

    # What still shares a name (two assertions alike, two comments) is told apart by its order: the first has a number too, so
    # that a plan's name without one stops where a newer tree has another of them.
    for name, count in collections.Counter(p.label for p in pieces).items():
        if count > 1:
            for number, part in enumerate([p for p in pieces if p.label == name], 1):
                part.number = number
                part.label += f" #{number}"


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


def next_after(code, k):
    """The index after a token, or after all that is in the brackets that it opens."""
    if code[k].text in OPENING:
        return after_brackets(code, k)

    is_template = code[k].text == "<" and code[k - 1].kind == "word" and code[k - 1].end == code[k].at  # a < b has spaces
    return after_angles(code, k) if is_template else k + 1


def without_defaults(said):
    """The edits that take a function's default arguments out of its definition: its declaration in the header has them."""
    code, k, edits = said.code, said.opening + 1, []

    while k < said.closing:
        if code[k].text != "=":
            k = next_after(code, k)
            continue

        first = k

        while k < said.closing and code[k].text != ",":
            k = next_after(code, k)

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
    head: str = ""  # all that is above its namespace; of a source, where the plan gives it one
    opening: str = ""  # lines right after its first namespace's brace
    namespace: str = ""  # its first namespace, where that isn't the one that all of its pieces are in
    pieces: list = dataclasses.field(default_factory=list)
    declares: list = dataclasses.field(default_factory=list)
    above: dict = dataclasses.field(default_factory=dict)  # a comment to write over a piece, by its name, then by its place
    drops: list = dataclasses.field(default_factory=list)  # of the source: the includes that go, and those that come
    adds: list = dataclasses.field(default_factory=list)
    keeps: list = dataclasses.field(default_factory=list)  # its includes that stay: another one is told of
    own: list = dataclasses.field(default_factory=list)  # names of pieces that mean something else in this file
    rest: bool = False  # of the source: what the plan names nowhere stays too
    is_source: bool = False
    whole: list = dataclasses.field(default_factory=list)  # the parts that pieces and declares name
    unnamed: list = dataclasses.field(default_factory=list)  # and those that rest keeps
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
    """A plan, checked for its fields and for what each holds."""
    try:
        with open(path, "rb") as file:
            plan = tomllib.load(file)
    except OSError as error:
        raise Stop(f"{path} can't be read: {error.strerror}.") from None
    except ValueError as error:
        raise Stop(f"{path}: {error}") from None

    def is_all(kind, values):
        return all(isinstance(value, kind) for value in values)

    kinds = {
        "a text": lambda value: isinstance(value, str),
        "a list of texts": lambda value: isinstance(value, list) and is_all(str, value),
        "a table of texts": lambda value: isinstance(value, dict) and is_all(str, value.values()),
        "true or false": lambda value: isinstance(value, bool),
        "a table": lambda value: isinstance(value, dict),
        "a table for each, its name in two brackets": lambda value: isinstance(value, list) and is_all(dict, value),
        "a text, or a [[source]] for each": lambda value: isinstance(value, str) or isinstance(value, list) and is_all(dict, value),
    }
    text, texts, comments, switch, table, tables, source = kinds
    of_a_file = {"opening": text, "pieces": texts, "declares": texts, "above": comments, "own": texts}
    stays = {**of_a_file, "head": text, "rest": switch, "keeps": texts, "drops": texts, "adds": texts}
    known = {
        "the plan": dict(source=source, internal=text, cmake=text, leaves=texts, stays=table, file=tables, edit=tables),
        "[stays]": stays,
        "[[source]]": {"path": text, **stays},
        "[[file]]": {"path": text, "head": text, "namespace": text, **of_a_file},
        "[[edit]]": {"path": text, "old": text, "new": text},
    }

    def check(table, where):
        if unknown := set(table) - set(known[where]):
            raise Stop(f"{path}: {where} has no {', '.join(sorted(unknown))}: only {', '.join(sorted(known[where]))}.")

        for field, value in table.items():
            if not kinds[known[where][field]](value):
                raise Stop(f"{path}: {field}, in {where}, has to be {known[where][field]}.")

        if where == "[[edit]]" and (missing := [f for f in known[where] if f not in table or f == "old" and not table[f]]):
            raise Stop(f"{path}: an [[edit]] of {table.get('path', 'no path')} has no {list_names(missing)}.")

    check(plan, "the plan")
    check(plan.get("stays", {}), "[stays]")

    for table in plan.get("file", []):
        check(table, "[[file]]")

    for table in plan.get("edit", []):
        check(table, "[[edit]]")

    if not plan.get("source") or not plan.get("file") or any("path" not in f or "head" not in f for f in plan["file"]):
        raise Stop(f"{path}: a plan has a source and at least one [[file]], each with a path and a head.")

    if isinstance(plan["source"], str):
        plan["source"] = [{"path": plan["source"], **plan.get("stays", {})}]
    elif "stays" in plan or any("path" not in table for table in plan["source"]):
        raise Stop(f"{path}: each [[source]] has its path and says itself what stays in it. [stays] goes with a source = \"...\".")

    for table in plan["source"]:
        check(table, "[[source]]")

        if "head" in table and {"drops", "adds", "keeps"} & set(table):
            raise Stop(f"{path}: {table['path']} gets a head, which says all of its includes: no drops, adds or keeps beside it.")

    # Paths are compared as they are written, and the internal namespace goes into the files as it is.
    paths = [table["path"] for table in plan["source"] + plan["file"]]

    for name in paths + [edit["path"] for edit in plan.get("edit", [])]:
        if "\\" in name or os.path.isabs(name) or name.startswith("..") or os.path.normpath(name).replace("\\", "/") != name:
            raise Stop(f"{path}: {name} has to be a path from the repository's root, with / between its folders.")

    if twice := [name for name, count in collections.Counter(paths).items() if count > 1]:
        raise Stop(f"{path}: {twice[0]} is the path of two files.")

    if not re.fullmatch(r"(\w+(::\w+)*)?", plan.get("internal", "")):
        raise Stop(f"{path}: internal has to be a namespace's name.")

    return plan


def to_toml(name):
    return '"' + name.replace("\\", "\\\\").replace('"', '\\"') + '"'


def list_names(names):
    """Several names in a sentence."""
    names = list(names)
    return " and ".join([", ".join(names[:-1])] * (len(names) > 1) + names[-1:])


def place_pieces(parts, targets):
    """Finds each piece that the plan names. Stops where one is missing, is named twice or has no place."""
    pieces = [p for p in parts if p.is_piece]
    files = list(dict.fromkeys(p.file for p in parts))
    called = {p.place: {in_one_line(n) for n in (p.label, *p.names, *(f"{n} {p.parameters}" for n in p.names))} for p in pieces}
    problems, places = [], {}

    def look_for(name, among):
        return [p for p in among if p.label == name] or [p for p in among if name in called[p.place]]

    def find(name, target):
        """The piece of a name: among the target's own, where it is a source; or those of the files of its kind, headers or not; or
        all; or, for "Playback.cpp: getLoop", those of the file that is said."""
        name = in_one_line(name)
        file, _, rest = name.partition(": ")
        own = [p for p in pieces if p.file == target.path]
        alike = [p for p in pieces if p.file.endswith(".h") == target.is_header]
        said = [p for p in pieces if rest and f"/{p.file}".endswith(f"/{file}")]
        found = look_for(name, own) or look_for(name, alike) or look_for(name, pieces) or look_for(rest, said)

        if len(found) == 1:
            return found[0]

        if found:
            problems.append(f"{to_toml(name)} ({target.path}) is the name of {len(found)} pieces of {list_names(files)}. Say which:")
            is_told = len({p.label for p in found}) == len(found)
            problems.extend(f"    {to_toml(p.label if is_told else f'{p.file}: {p.label}')},  # line {p.line}" for p in found)
        else:
            near = difflib.get_close_matches(name, [p.label for p in pieces], 3, 0.6)
            where = f"{list_names(files)}{': the nearest are ' * bool(near)}{', '.join(near)}"
            problems.append(f"{to_toml(name)} ({target.path}) isn't in {where}.")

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

        above, target.above = target.above, {}

        for name, comment in above.items():
            if part := find(name, target):
                target.above[part.place] = comment

    for file in files:
        own = [p for p in pieces if p.file == file]
        without_place = [p for p in own if p.place not in places]

        for target in [t for t in targets if t.rest and t.path == file]:
            target.unnamed, without_place = without_place, []
            target.whole += target.unnamed
            places.update((p.place, target) for p in target.unnamed)

        if without_place:
            problems.append(f"{file} has what the plan doesn't place. Paste each line among the pieces of the file it goes to:")

        for part in without_place:
            before = next((p for p in reversed(own) if p.place < part.place and p.place in places), None)
            near = f", after {before.label} ({places[before.place].name})" if before else ""
            numbered = "; numbers count from the top, so the others' may have changed" * bool(part.number)
            problems.append(f"    {to_toml(part.label)},  # line {part.line}, {part.lines} lines{near}{numbered}")

    for target in targets:
        here = {p.place for p in target.whole + target.declared if p.kind != "open"}
        others = [parts[place].label for place in target.above if place not in here]
        problems += [f"above has a comment for {to_toml(name)}, and {target.path} has no such piece to write it over." for name in others]

    if problems:
        raise Stop("\n".join(problems))

    for target in targets:
        target.whole.sort(key=lambda p: p.place)
        target.declared.sort(key=lambda p: p.place)

    return places


def common_start(rows):
    """What several tuples all begin with."""
    count = next((n for n, level in enumerate(zip(*rows)) if len(set(level)) > 1), min(map(len, rows)))
    return rows[0][:count]


def is_given(internal, outer):
    """Whether the plan's internal namespace is the one that a nameless one is in already, not a new one in there."""
    return bool(internal) and split_scope(outer)[-1:] == (internal,)


def give_scopes(parts, targets, internal):
    """What each file has of its pieces, in the sources' order, and the namespaces each is in there."""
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

        inner = inner if is_given(internal, outer) else (internal,) + inner

        if part.place in shared or part.kind in ("using namespace", "alias"):
            return outer + inner

        if target.is_source:
            raise Stop(f"{part.label} stays in {target.path}, while others of its namespace leave it: place it with them, or declare it.")

        return outer + inner + ("",)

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
        scopes = [e.scope for e in entries if e.scope is not None]

        if not scopes:
            first = next(p for p in parts if p.kind == "open" and p.file == entries[0].part.file)
            scopes = [first.scope + tuple(first.names[0].split()[1:])]

        home = common_start([s[: s.index("")] if "" in s else s for s in scopes])

        if target.namespace:
            home = next((s[:n] for s in scopes for n in range(1, len(s) + 1) if "::".join(s[:n]) == target.namespace), home + ("?",))

        if any(s[: len(home)] != home for s in scopes):
            raise Stop(f"{target.path}: not all of its pieces are in {target.namespace}.")

        for entry in entries:
            entry.scope = home + ("",) if entry.scope is None else entry.scope

        # What two sources had each for itself.
        for n, entry in enumerate(entries):
            for other in entries[:n]:
                kinds = {entry.part.kind, other.part.kind}

                if other.part.file == entry.part.file or split_scope(other.scope) != split_scope(entry.scope):
                    continue

                if kinds == {"function", "prototype"} or kinds <= {"function", "prototype"} and not has_same_types(entry.part, other.part):
                    continue

                if set(get_names(entry.part)) & set(get_names(other.part)):
                    raise Stop(f"{target.path} gets {entry.part.label} from {other.part.file} and from {entry.part.file}.")

        target.home, target.entries = home, entries


# ----------------------------------------------------------------------------------------------------------------------
# Writing a file


class Composer:
    """Writes a file's text below its head: its pieces, the namespaces they are in, and the blank lines between them."""

    def __init__(self, target, parts):
        self.target, self.parts = target, parts
        self.own = [p for p in parts if target.is_source and p.file == target.path]
        self.out = []
        self.blocks = []  # those open: each one's names, and the place of the source's part that opened it, None for a new one
        self.starts = True  # whether a brace, or the file's head, is right above
        self.last = self.own[0].place if self.own and self.own[0].kind == "head" else None  # the part right above, None for new text
        self.follows_a_declaration = False
        self.comments = [p for p in target.whole if p.kind == "open"]
        self.opening = target.opening.strip("\n")

    def compose(self):
        for entry in self.target.entries:
            self.write(entry)

        while self.blocks:
            self.close()

        if self.comments:
            raise Stop(f"{self.target.path} opens no namespace that the comment of {self.comments[0].label} could be over.")

        self.out.extend(p.text for p in self.own if p.kind == "end")
        return "".join(self.out)

    def path(self):
        return tuple(name for names, _ in self.blocks for name in names)

    def indent(self):
        """Of what is in the blocks now open: the first one's content isn't indented."""
        return 4 * max(0, len(self.blocks) - 1)

    def gap(self, part):
        """The blank lines above what comes now: a part's own where the same is above it as in the source. In a header, whose lines
        stand in groups, it is all that were between the two where what was between them left."""
        if part is not None and self.last is not None and part.place > self.last:
            between = self.parts[self.last + 1 : part.place + 1]

            if len(between) == 1:
                return "\n" * part.gap

            if is_header(part.file) and not self.starts and all(p.is_piece and p.kind != "open" for p in between):
                return "\n" * max(p.gap for p in between)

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
            if part.file == self.target.path and level < len(scope) and scope[: level + 1] == part.scope[: level + 1]:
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

        # A comment over a namespace needs one that opens: where the file has it open already, that one closes first.
        comments = [(c, part.scope[part.blocks.index(c.place)]) for c in self.comments if c.place in part.blocks]

        for _, name in comments:
            if name not in scope[len(inside) :]:
                keep = next((n for n in reversed(range(keep)) if name in self.blocks[n][0]), keep)
                inside = tuple(name for names, _ in self.blocks[:keep] for name in names)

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
        for comment, name in comments:
            found = [b for b in blocks if name in b[0]] or [b for b in blocks if not name]

            if found:
                found[-1][2].append(comment)
                self.comments.remove(comment)

        for block in blocks:
            self.open(*block)

        above = self.target.above.get(part.place, "").strip("\n")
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


@functools.cache
def find_uses(text):
    """What some code names, each name with the one before its ::, and the namespaces that a using inside it opens. Left out are
    members after . and ->, and the names that it declares itself, which the formatter's spaces tell (type& name, a & b)."""
    code = read_code(text)
    uses, own, opened = set(), set(), set()
    depth = 0

    def touches(k):
        return k > 0 and code[k - 1].end == code[k].at

    for k, token in enumerate(code):
        if token.kind == "mark":
            depth += (token.text in OPENING) - (token.text in CLOSING)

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

        if not is_own:
            uses.add(("", token.text))
        elif depth or after != "(":  # a function can call the others of its name
            own.add(token.text)

    return {(q, n) for q, n in uses if q or n not in own}, opened


def is_header(path):
    return path.endswith(".h")


def get_names(part):
    """The names that code calls a piece by, each without what is before its ::. A prototype has one in a header, which shows a
    function by it; elsewhere it only goes ahead of the function."""
    if part.kind == "directive":
        return get_names_inside(part.file, part.text)

    if part.kind not in ("function", "variable", "type", "using", "alias") + ("prototype",) * is_header(part.file):
        return []

    names = [re.sub(r"<.*>$", "", n).split("::")[-1].split(" ")[-1] for n in part.names]
    return [n for n in names if re.fullmatch(r"\w+", n)]


def get_macro(text):
    """The name that a #define gives, or nothing."""
    found = re.match(r"\s*(?://[^\n]*\s*)*#\s*define\s+(\w+)", text)
    return found[1] if found else ""


@functools.cache
def cut_inside(path, text):
    """The pieces between an #if and its #endif, as they would be without the directives; none where that can't be read."""
    try:
        return [p for p in cut(path, "\n".join(line for line in text.split("\n") if not line.lstrip().startswith("#"))) if p.is_piece]
    except Stop:
        return []


def get_names_inside(path, text):
    """The names that a macro has, or what is between an #if and its #endif."""
    return [get_macro(text)] if get_macro(text) else [name for part in cut_inside(path, text) for name in get_names(part)]


def get_name_ahead(part):
    """The name of the type that a piece only declares ahead (class Song;), or nothing."""
    return part.names[0].rstrip(";").split(" ")[-1].split("::")[-1] if part.kind == "forward" else ""


def get_types(said):
    """What a function takes: the marks and the names in it, each name with those before its ::. Without attributes and default
    values."""
    code, k, kept = said.code, said.opening + 1, []

    while k < said.closing:
        end = next_after(code, k)

        if code[k].text == "=":
            while end < said.closing and code[end].text != ",":
                end = next_after(code, end)
        elif code[k].text != "[" or code[k + 1].text != "[":
            kept += [t.text for t in code[k:end]]

        k = end

    return re.sub(r"(?<=\w) :: (?=\w)", "::", " ".join(kept)).split()


def get_full_names(part):
    """A piece's names with all the namespaces that it is in, so that those of two files can be compared."""
    outer = split_scope(part.scope[:1])
    return [name[2:] if name.startswith("::") else "::".join([*outer, name]) for name in part.names]


def name_all(part):
    """A piece with its full names, or each of those between an #if and its #endif with its own."""
    outer = split_scope(part.scope)

    if part.kind == "directive":
        inside = [found for piece in cut_inside(part.file, part.text) for found in name_all(piece)]
        return [(piece, ["::".join([*outer, name]) for name in names]) for piece, names in inside]

    return [(part, ["::".join([*outer, get_name_ahead(part)])] if part.kind == "forward" else get_full_names(part))]


def find_declared(pieces):
    """What a header's pieces declare for a .cpp file to define, each full name with those that do; and its classes with their words."""
    names, classes = collections.defaultdict(list), collections.defaultdict(set)

    for piece, called in (found for p in pieces for found in name_all(p)):
        if piece.kind == "type":
            classes[called[0]].update(t.text for t in piece.said.code)
        elif piece.kind in ("prototype", "forward", "using", "alias") or piece.kind == "variable" and "extern" in piece.said.specifiers:
            for name in called:
                names[name].append(piece)

    return names, classes


@functools.cache
def read_declared(path, text):
    """The same of a header's text, with the macros that it defines."""
    names, classes = find_declared(p for p in cut(path, text) if p.is_piece)
    names.update((macro, []) for t in read_tokens(text) if t.kind == "directive" and (macro := get_macro(t.text)))
    return names, classes


def is_declared(part, declared):
    """Whether a header shows what a piece of a .cpp file defines: it declares each of its names, a function's with the parameters
    that it has, or it has the class that the piece is in, with that name there."""
    names, classes = declared

    def has(piece, name):
        levels = name.split("::")

        if name in names and (piece.kind != "function" or any(has_same_types(piece, p) for p in names[name])):
            return True

        return any(set(levels[n:]) <= classes.get("::".join(levels[:n]), set()) for n in range(1, len(levels)))

    if part.kind == "directive" and get_macro(part.text):
        return get_macro(part.text) in names

    called = [(piece, name) for piece, some in name_all(part) for name in some]
    return bool(called) and all(has(*one) for one in called)


# Words that are never what a parameter is called, and those that its type has yet to come after.
BUILT_IN = {"bool", "char", "short", "int", "long", "float", "double", "const"}
NO_TYPE_YET = {"(", ",", "typename", "struct", "class", "enum"}


def has_same_types(function, other):
    """Whether two functions take the same. What a parameter is called can differ or be left out, in a function type among them too
    (std::function<void (bool done)>), and a type can have its namespaces before it or not."""
    ours, theirs = (["(", *get_types(f.said), ")"] for f in (function, other))
    i = j = 0

    def is_name(row, k):
        """Whether a word is what a parameter is called: the last of it, after its type."""
        before = k - 1

        while row[before] in ("const", "volatile"):
            before -= 1

        is_last = k + 1 < len(row) and row[k + 1] in (",", ")", "[")
        return is_last and row[before] not in NO_TYPE_YET and row[k] not in BUILT_IN and re.fullmatch(r"\w+", row[k]) is not None

    while i < len(ours) and j < len(theirs):
        a, b = f"::{ours[i]}", f"::{theirs[j]}"
        skips = (is_name(ours, i), is_name(theirs, j))

        if a.endswith(b) or b.endswith(a):
            i, j = i + 1, j + 1
        elif any(skips):
            i, j = i + skips[0], j + skips[1]
        else:
            return False

    return i == len(ours) and j == len(theirs)


def shows(piece, part):
    """Whether a header's piece shows what another piece defines, one of the things in it where that is an #if block: a function's
    prototype, of the same types, a variable's extern line, or the class that it is a member of."""

    def is_pair(one, names, other, others):
        if one.kind == "type":
            return others[0].startswith(names[0] + "::")

        if (one.kind, other.kind) == ("prototype", "function"):
            return names == others and has_same_types(one, other)

        return one.kind == other.kind == "variable" and "extern" in one.said.specifiers and bool({*names} & {*others})

    if piece.kind not in ("prototype", "type", "variable", "directive") or part.kind not in ("function", "variable", "directive"):
        return False

    defined = [(p, names) for p, names in name_all(part) if p.kind in ("function", "variable")]
    return any(is_pair(*one, *other) for one in (name_all(piece) if defined else ()) for other in defined)


def split_scope(scope):
    """A place's namespaces, each by itself, without those that have no name."""
    return tuple(name for s in scope for name in s.split("::") if name)


def is_own_of_its_file(part):
    """Whether no other file can name a piece: it is in a .cpp file, and in a namespace without a name or of a kind that a header
    can't declare for it."""
    if is_header(part.file):
        return False

    is_inside = part.said is not None and part.said.specifiers & {"static", "constexpr"}
    return bool("" in part.scope or part.kind not in ("function", "variable", "type") or is_inside)


def find_users(parts, entries):
    """For each piece, by its place, the entries that use it."""
    opened = []  # the namespaces that a using opens in another one: in which file, in which one, and its name
    users = collections.defaultdict(list)

    for part in parts:
        if part.kind == "using namespace":
            opened.append((part.file, split_scope(part.scope), re.split(r"::|\s", part.names[0])[-1]))

    pieces = [(p, split_scope(p.scope), set(get_names(p)), is_own_of_its_file(p)) for p in parts if p.is_piece]

    for entry in entries:
        uses, own_opened = find_uses(entry.text)
        file, here = entry.part.file, split_scope(entry.part.scope)
        usings = [(scope, name) for path, scope, name in opened if path == file or is_header(path)]
        seen = own_opened | {name for scope, name in usings if here[: len(scope)] == scope}
        names = {n for _, n in uses}

        for part, scope, called, is_own in pieces:
            if part is entry.part or not called & names or is_own and part.file != file:
                continue

            is_seen = here[: len(scope)] == scope or scope[-1] in seen
            through = {scope[-1]} | {s[-1] for s, name in usings if s and scope[-1] == name} if scope else set()

            if any(n in called and (q in through or not q and is_seen) for q, n in uses):
                users[part.place].append(entry)

    return users


def find_usings(targets):
    """The namespaces that each file opens, or a header of the split for it: the last of each one's names, and where that is."""
    opened = {}

    for target in targets:
        start = target.home[:1] if target.is_source else target.home  # where its opening is
        own = [(p, start) for p in cut(f"{target.path}, its opening", target.opening)] + [(e.part, e.scope) for e in target.entries]
        usings = [(split_scope(scope), p.names[0]) for p, scope in own if p.kind == "using namespace"]
        opened[target.path] = [(scope, re.split(r"::|\s", name)[-1]) for scope, name in usings]

    shown = [using for t in targets if t.is_header for using in opened[t.path]]
    return {path: own + shown for path, own in opened.items()}


def find_closed(entry, names, scope, usings):
    """The namespace that an entry doesn't see into, where it uses a piece that is in there by its name; nothing where it does."""
    uses, opened = find_uses(entry.text)
    here, closed = split_scope(entry.scope), ""
    opened = opened | {name for start, name in usings if here[: len(start)] == start}

    for before, name in uses:
        if name in names and (not before or before in scope):
            levels = scope[: scope.index(before)] if before else scope

            if here[: len(levels)] == levels or levels[-1] in opened:
                return ""

            closed = "::".join(levels)

    return closed


def check_uses(parts, targets, places, before, seen, includes):
    """Stops where a file uses a piece that another one has, and no header shows it that. Of the headers that aren't the split's
    own, before has those that each source included or was led to, and seen those that each file includes or is led to once the
    split is made: their texts, by their paths. Returns what to look at."""
    problems, notes = [], []
    header_of = {p.place: t for t in targets if t.is_header for p in t.whole + t.declared}
    whole_in_header = {p.place for t in targets if t.is_header for p in t.whole}
    shared = {e.part.place: split_scope(e.scope) for t in targets if t.is_header for e in t.entries if "" in e.part.scope}
    declared = {path: read_declared(path, text) for some in (*before.values(), *seen.values()) for path, text in some.items()}
    own_declared = find_declared(p for p in parts if p.is_piece and is_header(p.file))
    usings = find_usings(targets)
    not_included, not_opened = collections.defaultdict(list), collections.defaultdict(list)  # for a file and what it lacks, for what
    users = {t.path: find_users(parts, t.entries) for t in targets}
    new_paths = [t.path for t in targets if not t.is_source]
    included = {t.path: {find_header(i.strip('"'), t.path, new_paths) for i in find_includes(t.head)} for t in targets}
    said_there = {t.path: {*t.own, *(c.text for c in read_code(t.opening))} for t in targets}
    in_headers = [p for p in parts if p.kind in ("prototype", "type", "variable", "directive") and is_header(p.file)]
    needs = collections.defaultdict(lambda: collections.defaultdict(dict))  # a file, what it uses, and what shows that: its label
    defines = collections.defaultdict(list)  # a file, and a header that shows what it defines

    for part in parts:
        names = get_names(part) if part.is_piece else []
        home, header = places.get(part.place), header_of.get(part.place)

        if part.kind == "prototype" and not is_header(part.file):
            for body in [p for p in parts if p.kind == "function" and (p.file, p.scope) == (part.file, part.scope) and shows(part, p)]:
                if shown := header_of.get(body.place):
                    problems.append(
                        f"{part.file}:{part.line} declares {body.label} ahead, and {shown.name} would declare it too: a call finds both, "
                        "or GCC warns of it. Take that line out first, in a commit of its own."
                    )
                elif "" in part.scope and places[body.place] is not home:
                    problems.append(f"{part.label} is in {home.path}, and its body in {places[body.place].path}.")

        if ahead := get_name_ahead(part) if is_header(part.file) else "":
            others = {t.path: [e for e in t.entries if e.part is not part] for t in targets}
            using = [t for t in targets if any(n == ahead for e in others[t.path] for _, n in find_uses(e.text)[0])]

            for target in using:
                if target is not home and ahead not in said_there[target.path] and not includes.is_seen(ahead, target.path):
                    problems.append(f"{target.path} uses {ahead}, which {home.name} declares ahead: {part.label} goes into its opening.")

            if home not in using:
                notes.append(f"{home.path} declares {ahead} ahead, and names it nowhere: {part.label} can go where it is used.")

        if not names:
            continue

        # What a header that the source includes declares already: a class's member, a function that others call. Not a template's
        # body, nor an inline one, which has to be where it is used.
        said = part.said or Declaration("", [], [], set())
        is_body = part.kind == "function" and (said.template or said.specifiers & {"inline", "constexpr", "consteval"})
        is_outside = "" not in part.scope and "static" not in said.specifiers and not is_body and not is_header(part.file)
        shown_by = {path for path in declared if is_declared(part, declared[path])} if is_outside else set()
        is_shown = is_outside and (bool(shown_by) or is_declared(part, own_declared))
        is_member = len(get_full_names(part)[0].split("::")) > len(split_scope(part.scope)) + 1
        is_used_elsewhere = False

        # A file that defines what a header declares needs that header, but for a type, a using or an alias, which it has whole.
        if (is_member or part.kind in ("function", "variable", "directive")) and not shown_by & seen[home.path].keys():
            for header_before in sorted(shown_by & before[part.file].keys())[:1]:
                not_included[home.path, header_before].append(part.label)

        for target in targets:
            uses = [e for e in users[target.path].get(part.place, []) if not set(names) & said_there[target.path]]
            by = [e.part.label for e in uses]

            for entry in uses if part.place in shared else ():
                if closed := find_closed(entry, names, shared[part.place], usings[target.path]):
                    not_opened[target.path, closed].append(part.label)

            if not by or target is home:
                continue

            is_used_elsewhere = True
            used = f"{part.label} ({home.name}) is used in {target.path}, by {', '.join(by[:4])}{' and others' * (len(by) > 4)}"

            if header is not None:
                needs[target.path][names[0]][header.path] = part.label

                if part.kind == "type" and part.place not in whole_in_header:
                    notes.append(f"{used}, where {header.name} only declares it.")
            elif not is_shown:
                problems.append(f"{used}: a header has to show it{', with the parameters that it has' * (part.kind == 'function')}.")
            else:
                if part.kind == "type":
                    notes.append(f"{used}. The headers that {home.name} includes only declare it.")

                if shown_by and not is_member and not shown_by & seen[target.path].keys():
                    not_included[target.path, min(shown_by)].append(part.label)

        # The header that shows a function or a variable goes into the file that defines it.
        for place in [p.place for p in in_headers if shows(p, part)] + [part.place] * (part.place not in whole_in_header):
            if place in header_of and header_of[place] is not home:
                defines[home.path, header_of[place].path].append(part.label)

        if header is not None and "" in part.scope and not is_used_elsewhere and not users[header.path].get(part.place):
            notes.append(f"{part.label} is in {header.name}, and nothing but {home.name} uses it.")

    # What a file uses needs one of the headers that show its name: two can, where each has a function of that name.
    for (path, header), labels in defines.items():
        if header not in included[path]:
            not_included[path, header] += labels

    for path, used in needs.items():
        for name, shown_by in used.items():
            missing = [h for h in shown_by if h != path and h not in included[path]]

            if len(missing) == len(shown_by):
                for header in missing:
                    not_included[path, header].append(shown_by[header])
            elif missing:
                notes.append(f"{path} uses {name}, and doesn't include all that show one: {list_names(missing)}.")

    def list_some(labels):
        names = list(dict.fromkeys(label.partition(" (")[0] for label in labels))
        return ", ".join(names[:6]) + f" and {len(names) - 6} more" * (len(names) > 6)

    for (path, header), labels in not_included.items():
        problems.append(f"{path} doesn't include {header.rpartition('/')[2]}, and uses or defines {list_some(labels)}.")

    for (path, closed), labels in not_opened.items():
        problems.append(f"{path} uses {list_some(labels)}, in a namespace that it doesn't open: using namespace {closed}; in its opening.")

    for target in targets:
        for header in [t for t in targets if t.is_header and t.path in included[target.path]]:
            is_used = any(header.path in shown_by for shown_by in needs[target.path].values()) or (target.path, header.path) in defines

            if not is_used and not header.path.endswith(f"/{pathlib.PurePosixPath(target.path).stem}.h"):
                notes.append(f"{target.path} includes {header.name}, and names nothing of it.")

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


def add_to_cmake(text, sources, paths, is_again):
    """CMakeLists.txt with the new files in the list that has the sources, each among its folder's and where its name goes there."""
    check_form("CMakeLists.txt", text)
    lines = text.split("\n")

    def entry(n):
        found = re.fullmatch(r"([ \t]+)([\w.+/-]+)(\)?)", lines[n]) if 0 <= n < len(lines) else None
        return found[2] if found else ""

    def folder_of(path):
        return path.rpartition("/")[0].lower()

    for path in paths:
        if any(entry(n) == path for n in range(len(lines))):
            if not is_again:
                raise Stop(f"CMakeLists.txt lists {path} already.")

            continue

        source = next((s for s in sources if folder_of(s) == folder_of(path)), sources[0])
        found = [n for n in range(len(lines)) if entry(n) == source]

        if len(found) != 1:
            raise Stop(f"CMakeLists.txt lists {source} {len(found)} times.")

        first = end = found[0]

        while entry(first - 1):
            first -= 1

        while entry(end):
            end += 1

        beside = [n for n in range(first, end) if folder_of(entry(n)) == folder_of(path)]
        before = [n for n in beside if entry(n).lower() < path.lower()]
        later = [n for n in range(first, end) if folder_of(entry(n)) > folder_of(path)]
        n = before[-1] + 1 if before else (beside or later or [end])[0]
        indent, last, closing = re.fullmatch(r"([ \t]+)([\w.+/-]+)(\)?)", lines[max(first, n - 1)]).groups()

        if n > first:
            lines[n - 1] = indent + last

        lines.insert(n, indent + path + closing * (n > first))

    return "\n".join(lines)


def make_edit(text, edit, is_again, is_own):
    """A file with one of the plan's edits made. In C++ it changes comments, and in a file that isn't the split's own includes too."""
    old, new, path = edit["old"], edit["new"], edit["path"]

    if "\n" in old + new:
        check_form(path, text)

    # Which of the two the file has. One can be a part of the other: that one counts only where it stands outside of it.
    has_old = old in text if not new or old not in new else any(old in rest for rest in text.split(new))
    has_new = not has_old if not new else new in text if old in new else any(new in rest for rest in text.split(old))

    if is_again and has_new and not has_old:
        return text

    if new and has_new:
        more = ", beside what it replaces: take one out, or give the edit more of the lines around it" * has_old
        raise Stop(f"{path} has what an edit of the plan writes already{more}: {in_one_line(new)[:100]}")

    if text.count(old) != 1:
        raise Stop(f"{path} has what an edit of the plan replaces {text.count(old)} times, not once: {in_one_line(old)[:100]}")

    made = text.replace(old, new)
    left_out = ("comment",) if is_own else ("comment", "include")

    if path.endswith((".cpp", ".h")) and words_of(made, left_out) != words_of(text, left_out):
        raise Stop(f"{path}: an edit of the plan changes more than {'s and '.join(left_out)}s: {in_one_line(new)[:100]}")

    return made


def find_formatter():
    """The clang-format that tools/format.sh uses."""
    path = os.environ.get("CLANG_FORMAT")

    if not path:
        if not shutil.which("sh"):
            raise Stop("sh isn't found, which tools/format.sh runs in: start this from Git Bash.")

        said = subprocess.run(["sh", "tools/format.sh", "--which"], capture_output=True, text=True)
        path = said.stdout.partition("\n")[0].strip()  # its version is in the lines below

        if said.returncode or not path:
            raise Stop(f"tools/format.sh finds no clang-format. {said.stderr.strip()}")

    if found := shutil.which(re.sub(r"^/([a-z])/", r"\1:/", path) if os.name == "nt" else path):
        return found

    raise Stop(f"{path} isn't a program that runs.")


def is_whole(text):
    """Whether each mark that turns the formatter off has the one that turns it on again."""
    marks = [found[1] for t in read_tokens(text) if t.kind == "comment" and (found := MARK.match(t.text))]
    return marks == ["off", "on"] * (len(marks) // 2)


def format_text(formatter, path, text):
    said = subprocess.run([formatter, "--style=file", f"--assume-filename={path}"], input=text.encode(), capture_output=True)

    if said.returncode:
        raise Stop(f"clang-format fails on {path}: {said.stderr.decode(errors='replace').strip()}")

    return said.stdout.decode()


def read_file(path):
    try:
        with open(path, encoding="utf-8", newline="") as file:
            return file.read()
    except OSError as error:
        raise Stop(f"{path} can't be read: {error.strerror}.") from None
    except UnicodeDecodeError:
        raise Stop(f"{path} isn't UTF-8.") from None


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


def find_headers(path, text, heads):
    """The headers in quotes that a file's text includes, and those that they include in turn: their texts, by their paths. The
    split's own files, whose heads are given, are gone through and left out."""
    found, left = {}, [(path, text)]

    while left:
        path, text = left.pop()

        for include in find_includes(text):
            header = find_header(include.strip('"'), path, heads) if include[0] == '"' else None

            if header and header not in found:
                found[header] = heads[header] if header in heads else read_file(header)
                left.append((header, found[header]))

    return {path: text for path, text in found.items() if path not in heads}


def find_mentions(sources, texts, new_paths):
    """For each source, the lines of the docs, the code and the data that name it by its file's name, as the split leaves them, but
    for those of its own new files and those that include it."""
    names = {source: pathlib.PurePosixPath(source) for source in sources}
    patterns = {s: re.compile(rf"(?<![\w-])((?:[\w.-]+/)*){re.escape(n.stem)}\.(?:{n.suffix[1:]}\b|\*)") for s, n in names.items()}
    folders = ("docs", "src", "tests", "tools", "resources", "cmake", ".github")
    kinds = (".cpp", ".h", ".md", ".json", ".txt", ".cmake", ".sh", ".yml")
    paths = [p for folder in folders for p in sorted(pathlib.Path(folder).rglob("*"))] + sorted(pathlib.Path().glob("*.md"))
    found = {source: [] for source in sources}

    for path in paths:
        where = path.as_posix()

        if path.suffix not in kinds or where in new_paths or where.startswith(("docs/archive/", "docs/drafts/")):
            continue

        text = texts[where] if where in texts else read_file(where)
        named_there = {source: pattern for source, pattern in patterns.items() if pattern.search(text)}

        for n, line in enumerate(text.split("\n"), 1) if named_there else ():
            for source, pattern in named_there.items() if not INCLUDE.match(line) else ():
                for named in pattern.finditer(line):
                    if not f"/{names[source].parent.as_posix()}/".endswith(f"/{named[1]}"):
                        continue  # another folder's file of that name

                    first, end = max(0, named.start() - 70), named.end() + 40
                    around = f"{'...' * (first > 0)}{in_one_line(line[first:end])}{'...' * (end < len(line))}"
                    found[source].append(f"{where}:{n}: {around}")

    return found


def check_heads(targets, internal, is_again):
    """Stops where a new file is there already, its head lacks what every file has or includes what isn't there, or the internal
    namespace, where it is a new one, isn't."""
    problems = []
    new_paths = [t.path for t in targets if not t.is_source]

    for target in targets:
        for include in find_includes(target.head) if target.head else target.adds:
            if include[0] == '"' and not find_header(include.strip('"'), target.path, new_paths):
                problems.append(f"{target.path} includes {include}, which isn't there.")

        if target.is_source and not target.head:
            continue

        if os.path.exists(target.path) and not target.is_source and not is_again:
            problems.append(f"{target.path} is there already (--again writes over what an earlier run made).")

        if not target.head.startswith("// SPDX-License-Identifier: AGPL-3.0-or-later\n"):
            problems.append(f"{target.path}: its head doesn't begin with the licence's line.")

        if target.is_header != bool(re.search(r"^#pragma once$", target.head, re.M)):
            problems.append(f"{target.path}: a header, and no other file, has #pragma once.")

    if internal and not is_again:
        if there := next((p for p, text in read_code_files().items() if re.search(rf"\b{internal}\b", text)), None):
            problems.append(f"{internal} names something in {there} already: the split's namespace has to be a new one.")

    if problems:
        raise Stop("\n".join(problems))


# ----------------------------------------------------------------------------------------------------------------------
# Who includes a header that is split


@functools.cache
def read_code_files():
    """The repository's C++ files, by their paths."""
    paths = [p for folder in ("src", "tests", "tools") for p in sorted(pathlib.Path(folder).rglob("*")) if p.suffix in (".cpp", ".h")]
    return {p.as_posix(): read_file(p) for p in paths}


def find_code_files(names):
    """The C++ files that paths and patterns name. Stops at one that names none."""
    found = {name: [p for p in read_code_files() if fnmatch.fnmatchcase(p, name)] for name in names}

    if none := [name for name, paths in found.items() if not paths]:
        raise Stop(f"the plan's leaves names no file with {', '.join(none)}.")

    return {path for paths in found.values() for path in paths}


def reach(includes, path):
    """The files that one includes, and all that those do."""
    found, left = set(), [path]

    while left:
        new = includes.get(left.pop(), set()) - found
        found |= new
        left += new

    return found


class Includes:
    """What each C++ file of the repository includes in quotes, before the split and after it."""

    def __init__(self, targets, olds):
        self.targets, self.olds, self.cuts = {t.path: t for t in targets}, olds, {}
        self.files = {**read_code_files(), **olds}
        self.paths = {*self.files, *self.targets}
        heads = {t.path: self.find(t.path, t.head) for t in targets}
        self.before = {**heads, **{path: self.find(path, text) for path, text in self.files.items()}}
        self.after = {**self.before, **heads}

    def find(self, path, text):
        return {h for i in find_includes(text) if i[0] == '"' and (h := find_header(i.strip('"'), path, self.paths))}

    def cut(self, path):
        """The pieces of a file as it was before the split."""
        if path not in self.cuts:
            self.cuts[path] = [p for p in cut(path, self.files[path]) if p.is_piece]

        return self.cuts[path]

    def is_seen(self, name, path):
        """Whether a file, or one that it includes, has something of a name once the split is made, or a type of it ahead."""

        def has_name(part):
            return name in get_names(part) or name == get_name_ahead(part)

        for file in (path, *reach(self.after, path)):
            if target := self.targets.get(file):
                if name in [t.text for t in read_code(target.opening)] or any(has_name(e.part) for e in target.entries):
                    return True
            elif re.search(rf"\b{name}\b", self.files[file]) and any(map(has_name, self.cut(file))):
                return True

        return False

    def find_used(self, path, among):
        """Which of some pieces of headers a file uses or defines."""
        own = self.cut(path)
        entries = [Entry(p, p.scope, p.body) for p in own if p.kind != "open"]
        used = find_users(among + [p for p in own if p.kind == "using namespace"], entries)
        return [p for p in among if p.place in used or any(shows(p, q) for q in own)]

    def change_users(self, parts, places, leaves):
        """What the split of a header forces on other files. One that uses or defines what moved includes the header that has it
        now, and no longer the one it came from, where it names nothing more of that and no file loses something else with it.
        Returns for each file the headers that come, with what for, and those that go; and what to look at."""
        headers = {path for path in self.olds if is_header(path)}
        shown = [p for p in parts if p.file in headers and p.is_piece and get_names(p)]
        moved = {p.place: places[p.place] for p in shown if places[p.place].path != p.file}
        words = re.compile(rf"\b(?:{'|'.join(sorted({n for p in shown if p.place in moved for n in get_names(p)}))})\b")
        users = [path for path in self.files if moved and path not in self.targets and headers & reach(self.before, path)]
        adds, drops, notes, problems = {}, {}, [], []

        for path in users:
            used = self.find_used(path, shown) if path not in leaves and words.search(self.files[path]) else []
            gone = [p for p in used if p.place in moved]

            if hidden := [p.label.rstrip(";") for p in gone if not moved[p.place].is_header]:
                problems.append(f"{path} uses {', '.join(hidden)}, and no header shows that any more.")

            for part in gone:
                if (header := moved[part.place].path) not in self.before[path]:
                    adds.setdefault(path, {}).setdefault(header, []).append(get_names(part)[0])

            if no_more := {p.file for p in gone} & self.before[path] - {p.file for p in used if p.place not in moved}:
                drops[path] = no_more

        if problems:
            raise Stop("\n".join(problems))

        shrunk = {path: gone for path, was in self.before.items() if (gone := was - self.after[path])}  # by the plan itself

        def change():
            for path in {*adds, *drops}:
                self.after[path] = (self.before[path] | {*adds.get(path, ())}) - drops.get(path, set())

        change()
        kept = set()

        for path in users if drops or shrunk else ():
            through = [path, *sorted(reach(self.before, path))]

            for lost in sorted(reach(self.before, path) - reach(self.after, path)):
                ahead = [p for p in self.cut(lost) if (name := get_name_ahead(p)) and re.search(rf"\b{name}\b", self.files[path])]

                for part in self.find_used(path, [p for p in self.cut(lost) if get_names(p)]) + ahead:
                    if any(self.is_seen(name, path) for name in get_names(part) or [get_name_ahead(part)]):
                        continue

                    dropped = [(p, h) for p in through for h in sorted(drops.get(p, ())) if lost in (h, *reach(self.before, h))]
                    why = f"{path} has {part.label} ({lost}) through"
                    notes += [f"{p} keeps {h} and names nothing of it: {why} it." for p, h in dropped if (p, h) not in kept]

                    if not dropped:
                        by = [p for p in through if any(lost in (h, *reach(self.before, h)) for h in shrunk.get(p, ()))]
                        notes.append(f"{why} {list_names(by)}, whose include of it the plan drops.")

                    kept.update(dropped)

        for path, header in kept:
            drops[path].discard(header)

        change()
        return adds, drops, notes

    def write(self, path, adds, drops):
        """A file's text with some headers included and others no longer."""
        lines = self.files[path].split("\n")
        folder = path.rpartition("/")[0] + "/"
        there = {}  # for each header, the line that includes it, and as what

        for n, line in enumerate(lines):
            for include in find_includes(line):
                if include[0] == '"' and (header := find_header(include.strip('"'), path, self.paths)):
                    there.setdefault(header, (n, include.strip('"')))

        for header in adds:
            # Below the split's own header, or the one that is nearest by its folders, and as that is written.
            near = max(there, key=lambda h: (h in self.olds, len(common_start([tuple(p.split("/")) for p in (header, h)]))))
            n, said = there[near]
            is_beside = said != near.removeprefix("src/") and header.startswith(folder)
            lines[n] += f'\n#include "{header.removeprefix(folder if is_beside else "src/")}"'

        for header in drops:
            n = there[header][0]
            lines[n] = lines[n].partition("\n")[2] or None

            if lines[n] is None and n and lines[n - 1] == lines[n + 1] == "":
                lines[n + 1] = None  # it was alone between two blank lines

        return "\n".join(line for line in lines if line is not None)


def check_given(parts, targets, places, internal, includes):
    """Where what several files share goes into a namespace that is there already: stops where that has the same thing already, or
    a file that includes the header has one of its own in a nameless one."""
    problems, notes = [], []

    for target, entry in [(t, e) for t in targets if t.is_header for e in t.entries if "" in e.part.scope]:
        part = entry.part

        for name in get_names(part) if is_given(internal, part.scope[: part.scope.index("")]) else ():
            files = [f for f, text in includes.files.items() if f not in includes.targets and re.search(rf"\b{name}\b", text)]
            others = [(p, places[p.place].path) for p in parts if p.is_piece and p is not part]
            others += [(p, f) for f in files for p in includes.cut(f)]

            for other, path in others:
                if name not in get_names(other) or split_scope(other.scope) != split_scope(entry.scope):
                    continue

                if "" in other.scope and target.path not in reach(includes.after, path):
                    continue

                if part.kind == "function" and other.kind in ("function", "prototype") and not has_same_types(part, other):
                    notes += [f"{part.label} becomes another {name} beside that of {path}."] * (other.file != part.file)
                else:
                    problems.append(f"{part.label} meets the {name} of {path}: give the split a namespace of its own (internal).")

    if problems:
        raise Stop("\n".join(problems))

    return notes


# ----------------------------------------------------------------------------------------------------------------------
# The proof


SPACES = ("namespace", "inline namespace")


def lines_of(text):
    """A text's lines without their indentation, and without the blank ones."""
    return [line.strip() for line in text.split("\n") if line.strip()]


def words_of(text, left_out=()):
    """All of a text but its spaces: its code, its directives and its comments, or without its comments, or its includes."""
    kept = [t for t in read_tokens(text) if t.kind != "space" and t.kind not in left_out]
    words = [in_one_line(t.text) if t.kind == "directive" or "\n" in t.text and t.kind == "comment" else t.text for t in kept]
    return [w for w in words if "include" not in left_out or not INCLUDE.match(w)]


def prove(olds, parts, targets, texts):
    """Reads the new files again and holds them against the old ones. Each piece is in one file, whole, in its namespaces and in the
    order it had; and each line that is new or gone is one of those told here, which are all that the split forces."""
    told = []
    new_lines, gone_lines = collections.Counter(), collections.Counter()

    def tell(mark, lines):
        told.extend(f"    {mark} {line}" for line in lines)

    def tell_difference(old_lines, lines):
        """Both ways, each line in its order."""
        for mark, some, others in (("+", lines, old_lines), ("-", old_lines, lines)):
            left = collections.Counter(some) - collections.Counter(others)

            for line in some:
                if left[line]:
                    left[line] -= 1
                    tell(mark, [line])

    def name_spaces(lines):
        """A namespace in one line: its { and its } go without saying."""
        return [f"{line} {{ ... }}" if line.startswith(SPACES) else line for line in lines if line[0] not in "{}"]

    def get_braces(parts):
        """The lines that open and close namespaces, without the comments over them."""
        return [line for p in parts if p.kind in ("open", "close") for line in lines_of(p.text)[-2 if p.kind == "open" else -1 :]]

    for target in targets:
        parts_now = cut(target.path, texts[target.path])
        parts_before = [p for p in parts if target.is_source and p.file == target.path]
        pieces = [p for p in parts_now if p.kind not in ("head", "open", "close", "end")]
        count = sum(not e.is_declaration for e in target.entries)
        told += ["", f"{target.path}: {count} pieces, {len(texts[target.path].splitlines())} lines"]

        # Its head, its namespaces, and what the plan puts at the start of the first one.
        heads = [[line for p in some if p.kind == "head" for line in lines_of(p.text)] for some in (parts_now, parts_before)]

        for lines, old_lines in (heads, (get_braces(parts_now), get_braces(parts_before))):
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
            above = target.above.get(entry.part.place, "")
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

    # The same by the lines alone: what the files have more or less often of a line than the old ones is what is told above.
    before = collections.Counter(line for text in olds.values() for line in lines_of(text))
    after = collections.Counter(line for text in texts.values() for line in lines_of(text))
    sources = list_names(olds)

    for line in before.keys() | after.keys():
        if after[line] - before[line] != new_lines[line] - gone_lines[line]:
            raise Stop(f"a line isn't accounted for: {before[line]} times in {sources}, {after[line]} times in the new files: {line}")

    same, whole = (before & after).total(), before.total()
    told += [
        "",
        f"{same} of the {whole} lines of {sources} that aren't blank are in these files, each as often as before.",
        "The others, and all that is new, are the lines told with - and +. Every piece is in one file, whole and in its order.",
    ]
    return told


# ----------------------------------------------------------------------------------------------------------------------
# The command line


def print_pieces(paths):
    """Files' pieces as lines for a plan, each with who uses it in these files."""
    parts = cut_all({path: read_file(path) for path in paths})
    entries = [Entry(p, p.scope, p.body) for p in parts if p.is_piece and p.kind != "open"]
    users = find_users(parts, entries)
    at = None

    for part in [p for p in parts if p.is_piece]:
        if (part.file, part.scope) != at:
            at = part.file, part.scope
            where = f" ({part.file})" * (len(paths) > 1)
            print(f"\n# in {'::'.join(s or '(no name)' for s in part.scope) or 'no namespace'}{where}")

        by = [e.part.label for e in users.get(part.place, [])]
        used = f"; used by {', '.join(by[:5])}{f' and {len(by) - 5} more' * (len(by) > 5)}" if by else ""
        print(f"    {to_toml(part.label)},  # line {part.line}, {part.lines} lines, {part.kind}{used}")


def join_again(paths):
    """Cuts files into their pieces and puts them together again, once by their texts and once as a split writes them."""
    for path in paths:
        text = read_file(path)
        parts = cut(path, text)
        target = Target(path, pieces=[p.label for p in parts if p.is_piece], is_source=True)  # all of them stay

        if "".join(p.text for p in parts) != text:
            raise Stop(f"{path}: its parts joined aren't the file.")

        place_pieces(parts, [target])
        written = text

        if any(p.kind != "open" for p in target.whole):
            give_scopes(parts, [target], "")
            written = (parts[0].text if parts[0].kind == "head" else "") + Composer(target, parts).compose()

        if written != text:
            raise Stop(f"{path}: written with all of its pieces staying, it isn't the file.")

        print(f"{path}: {sum(p.is_piece for p in parts)} pieces, the same to the byte when joined and when written anew")


def split(path, options):
    plan = read_plan(path)
    is_again = options.again or options.check
    sources = [table["path"] for table in plan["source"]]
    olds = {source: read_revision(options.revision, source) if options.revision else read_file(source) for source in sources}
    parts = cut_all(olds)
    internal = plan.get("internal", "")
    is_there = any("" in p.scope and is_given(internal, p.scope[: p.scope.index("")]) for p in parts)

    if is_again and internal and not is_there:
        if there := [source for source, old in olds.items() if re.search(rf"\b{internal}\b", old)]:
            raise Stop(f"{there[0]} is split already: put the newer tree's whole file there first, or read it with --from REVISION.")

    # Which file each piece goes to, and in which namespaces.
    targets = [Target(is_source=True, **table) for table in plan["source"]] + [Target(**table) for table in plan["file"]]
    new_paths = [t.path for t in targets if not t.is_source]
    heads = {p.file: p.text for p in parts if p.kind == "head"}
    check_heads(targets, "" if is_there else internal, is_again)
    places = place_pieces(parts, targets)
    give_scopes(parts, targets, internal)
    notes, users = [], {}

    for target in targets:
        if target.is_source and target.head:
            target.head = target.head.strip("\n") + "\n\n"
        elif target.is_source:
            target.head = change_includes(heads.get(target.path, ""), target)

            if target.keeps:
                new = [i for i in find_includes(heads.get(target.path, "")) if i not in target.keeps + target.drops]
                notes += [f"{target.path} includes {i}, which the plan doesn't know: a new file may need it." for i in new]

    # Whether each file sees what it uses, the other files too where a header is split.
    includes = Includes(targets, olds) if is_there or any(map(is_header, sources)) else None
    is_own = {*sources, *new_paths}
    heads_now = {t.path: t.head for t in targets}
    before = {source: find_headers(source, heads.get(source, ""), heads_now) for source in sources}
    seen = {path: find_headers(path, head, heads_now) for path, head in heads_now.items()}
    notes = check_uses(parts, targets, places, before, seen, includes) + notes

    leaves = find_code_files(plan.get("leaves", []))

    if includes:
        edited_ones = [p for e in plan.get("edit", []) if find_includes(e["old"] + "\n" + e["new"]) and (p := e["path"]) not in is_own]
        now = {name: read_file(name) for name in edited_ones}

        for edit in [e for e in plan["edit"] if e["path"] in now] if now else ():
            now[edit["path"]] = make_edit(now[edit["path"]], edit, is_again, False)

        includes.after.update({name: includes.find(name, text) for name, text in now.items()})
        adds, drops, more = includes.change_users(parts, places, {*leaves, *edited_ones})
        users = {path: (adds.get(path, {}), drops.get(path, set())) for path in sorted({*adds, *drops})}
        notes += more + check_given(parts, targets, places, internal, includes)

    # The files' texts, and the proof.
    formatter = find_formatter()
    texts = {}

    for target in targets:
        above = target.head if target.is_source else target.head.strip("\n") + "\n\n"
        text = above + Composer(target, parts).compose()

        if not is_whole(text) and all(map(is_whole, olds.values())):
            raise Stop(
                f"{target.path} has a clang-format off without its on, or an on without its off: what is between the two goes into one "
                "file. To part it, give each part its own two in the source first, in a commit of its own."
            )

        texts[target.path] = format_text(formatter, target.path, text)

    print("\n".join(prove(olds, parts, targets, texts)))

    for target in [t for t in targets if t.unnamed]:
        print(f"\nWhat the plan names nowhere stays in {target.path}:")
        print("\n".join(f"    {to_toml(p.label)},  # line {p.line}, {p.lines} lines" for p in target.unnamed))

    # What includes the headers, what names the files elsewhere, and the comments in them that name what moved.
    cmake = plan.get("cmake", "CMakeLists.txt")

    def tell(name, old_lines, lines):
        changes = [f"    - {line}" for line in old_lines] + [f"    + {line}" for line in lines]
        print(f"\n{name}:\n" + "\n".join(changes) if changes else f"\n{name}: as an earlier run left it")

    with concurrent.futures.ThreadPoolExecutor() as pool:
        written = pool.map(lambda name: format_text(formatter, name, includes.write(name, *users[name])), users)

    for (name, (comes, goes)), text in zip(users.items(), written):
        before, after = ([line for line in lines_of(t) if not INCLUDE.match(line)] for t in (read_file(name), text))
        texts[name] = text

        if before != after:
            raise Stop(f"{name}: more than its includes would change.")

        tell(name, sorted(goes), [f"{header} for {', '.join(why[:4])}{'...' * (len(why) > 4)}" for header, why in sorted(comes.items())])

    if cmake:
        listed = read_file(cmake)
        texts[cmake] = add_to_cmake(listed, sources, new_paths, is_again)
        differences = [line for line in difflib.ndiff(listed.split("\n"), texts[cmake].split("\n")) if line[0] in "+-"]
        tell(cmake, [d[2:].strip() for d in differences if d[0] == "-"], [d[2:].strip() for d in differences if d[0] == "+"])

    for edit in plan.get("edit", []):
        name = edit["path"]
        before = texts[name] if name in texts else read_file(name)
        texts[name] = make_edit(before, edit, is_again and name not in is_own, name in is_own)
        is_made = texts[name] != before
        tell(name, lines_of(edit["old"]) * is_made, lines_of(edit["new"]) * is_made)

    folders = sorted({os.path.dirname(name) for name in texts} - {""})
    notes += [f"{folder} is a new folder." for folder in folders if not os.path.isdir(folder)]

    if notes:
        print("\nTo look at:")
        print("\n".join(f"    {note}" for note in notes))

    for source, mentions in find_mentions(sources, texts, new_paths).items():
        if mentions:
            name = pathlib.PurePosixPath(source).name
            print(f"\nWhat names {name} once this is written. Where it speaks of what moved, the plan needs an [[edit]]:")
            print("\n".join(f"    {mention}" for mention in mentions))

    if options.check:
        if differ := [p for p, text in texts.items() if not os.path.exists(p) or read_file(p) != text]:
            raise Stop("These aren't what the plan makes: " + ", ".join(differ))

        print("\nThe tree has what the plan makes, to the byte.")
    elif options.dry_run:
        print("\nNothing written (--dry-run).")
    else:
        for folder in folders:
            os.makedirs(folder, exist_ok=True)

        # The sources last: where a file can't be written, what moves is still in them.
        for name in sorted(texts, key=lambda name: name in sources):
            try:
                with open(name, "w", encoding="utf-8", newline="") as file:
                    file.write(texts[name])
            except OSError as error:
                sys.exit(f"{name} can't be written: {error.strerror}. The sources come last: see to it, then run this with --again.")

        print("\nWritten. For the checks that read git's list of files: git add -N " + " ".join(new_paths))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("plan", nargs="?", help="the plan of a split, a .toml file")
    parser.add_argument("--dry-run", action="store_true", help="do all but write: the checks and the proof")
    parser.add_argument("--again", action="store_true", help="what an earlier run wrote may be there: the new files are written over")
    parser.add_argument("--from", dest="revision", metavar="REVISION", help="take the sources as they are in a revision (git show)")
    parser.add_argument("--check", action="store_true", help="write nothing, and say whether the tree has what the plan makes")
    parser.add_argument("--pieces", nargs="+", metavar="FILE", help="list files' pieces, as lines for a plan, and who uses each")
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
