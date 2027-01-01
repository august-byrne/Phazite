#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Names the places in the tests' crash reports (tests/CrashReport.h), on Windows.

    python tools/name-places.py build/windows-debug build/windows-debug/Testing/Temporary/LastTest.log

A program that crashed finds its functions' names on its own heap. Where that is damaged too, its report has a frame's place
in the program's file instead ("phazite_tests.exe + 0x1eecb47"). The program and its .pdb file, as that build left them, still
name it: this prints each report that has such places, with the names. A new build has other places.
"""
import ctypes, os, re, sys
from ctypes import wintypes
from pathlib import Path

PLACE = re.compile(r"\b(\d+): (\S+\.(?:exe|dll)) \+ 0x([0-9a-f]+)", re.IGNORECASE)


class Symbol(ctypes.Structure):    # SYMBOL_INFO, with room for a name
    _fields_ = [("SizeOfStruct", wintypes.ULONG), ("TypeIndex", wintypes.ULONG), ("Reserved", ctypes.c_uint64 * 2),
                ("Index", wintypes.ULONG), ("Size", wintypes.ULONG), ("ModBase", ctypes.c_uint64), ("Flags", wintypes.ULONG),
                ("Value", ctypes.c_uint64), ("Address", ctypes.c_uint64), ("Register", wintypes.ULONG), ("Scope", wintypes.ULONG),
                ("Tag", wintypes.ULONG), ("NameLen", wintypes.ULONG), ("MaxNameLen", wintypes.ULONG), ("Name", ctypes.c_char * 512)]


class Line(ctypes.Structure):    # IMAGEHLP_LINE64
    _fields_ = [("SizeOfStruct", wintypes.DWORD), ("Key", ctypes.c_void_p), ("LineNumber", wintypes.DWORD),
                ("FileName", ctypes.c_char_p), ("Address", ctypes.c_uint64)]


class Symbols:
    """What the files of a build know of their places."""

    def __init__(self, build):
        self.build, self.bases = build, {}
        self.session = ctypes.c_void_p(1)    # any number: the symbols of no process, but of files
        self.library = library = ctypes.WinDLL("dbghelp")
        library.SymInitialize.argtypes = [ctypes.c_void_p, ctypes.c_char_p, wintypes.BOOL]
        library.SymLoadModuleExW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, wintypes.LPCWSTR, wintypes.LPCWSTR, ctypes.c_uint64,
                                             wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD]
        library.SymLoadModuleExW.restype = ctypes.c_uint64
        library.SymFromAddr.argtypes = [ctypes.c_void_p, ctypes.c_uint64, ctypes.POINTER(ctypes.c_uint64), ctypes.POINTER(Symbol)]
        library.SymGetLineFromAddr64.argtypes = [ctypes.c_void_p, ctypes.c_uint64, ctypes.POINTER(wintypes.DWORD), ctypes.POINTER(Line)]
        library.SymSetOptions(0x2 | 0x10)    # names as they are written, and their lines
        library.SymInitialize(self.session, None, False)

    def get_base(self, name):
        """Where a file's places are counted from here, its symbols loaded the first time; 0 where it has none to name them."""
        if name not in self.bases:
            files = sorted(self.build.rglob(name), key=os.path.getmtime)
            file = files[-1] if files else Path(os.environ["SystemRoot"], "System32", name)
            wanted = (len(self.bases) + 1) << 32
            base = self.library.SymLoadModuleExW(self.session, None, str(file), None, wanted, 0, None, 0)
            # A program without its .pdb file, as a Release build's, knows only what it exports, whose names would mislead.
            self.bases[name] = base if file.suffix.lower() != ".exe" or file.with_suffix(".pdb").exists() else 0
        return self.bases[name]

    def name(self, place):
        """What a match of PLACE names: its function and its line, or itself where neither is known."""
        number, file, offset = int(place[1]), place[2], int(place[3], 16)
        back = 1 if number > 0 else 0    # a caller goes on after its call, which can be the next line's
        address = self.get_base(file) + offset - back
        symbol, line = Symbol(SizeOfStruct=88, MaxNameLen=511), Line(SizeOfStruct=ctypes.sizeof(Line))
        within, column = ctypes.c_uint64(), wintypes.DWORD()

        if not self.get_base(file) or not self.library.SymFromAddr(self.session, address, within, symbol):
            return place[0]

        named = f"{number}: {Path(file).stem}: {symbol.Name.decode(errors='replace')} + 0x{within.value + back:x}"

        if self.library.SymGetLineFromAddr64(self.session, address, column, line):
            named += f" ({line.FileName.decode(errors='replace')}:{line.LineNumber})"

        return named


def main():
    if len(sys.argv) < 3 or sys.platform != "win32":
        sys.exit(__doc__)

    sys.stdout.reconfigure(encoding="utf-8", errors="replace")    # which it isn't where it is piped, before Python 3.15
    symbols, found = Symbols(Path(sys.argv[1])), 0

    for log in sys.argv[2:]:
        # Each test's output in ctest's log ends so.
        for output in Path(log).read_text(encoding="utf-8", errors="replace").split("<end of output>"):
            report = output[output.find("CRASH REPORT:"):] if "CRASH REPORT:" in output else ""

            if PLACE.search(report):
                print(PLACE.sub(symbols.name, report))
                found += 1

    if found == 0:
        print("No crash report here has a place to name.")


main()
