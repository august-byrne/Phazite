// SPDX-License-Identifier: AGPL-3.0-or-later
// Where a test crashed. doctest says which test case crashed and by what signal, and nothing of where, so a crash that came
// once in twenty of CI's runs left nothing to find it by (known bug 298). This writes the stack of the thread that crashed to
// stderr (ThreadStacks.h). On Windows it also writes what the thread did to which address, its registers, and where the
// program's other threads are, as what one thread damages another often trips over. A pointer's value says much there: a
// Debug build's heap fills what it frees with 0xdd, what it gives with 0xcd and what lies past a block with 0xfd; and
// Windows says 0xffffffffffffffff of any address that no program can have, such as one made of those. Where the heap is so
// damaged that finding a function's name crashes too, the report has its place in the program's file, which
// tools/name-places.py names while the program is still there, as CI does. A sanitizer's build writes nothing: its own
// reports say as much.
#pragma once

namespace phazite::test
{
// Called once, as the tests begin. From then on, on Windows, what doctest hears nothing of is reported too: a crash outside
// any test case, a heap that Windows finds damaged, a call that the C runtime refuses, and what a Debug build's runtime and
// standard library assert (an index out of range, a block freed twice), which ends the program with nothing to catch, or is
// gone on from. The function given names the test case running, or the last that ran.
void watchForCrashes (const char* (*getTestCase)());

// Writes the report of a crash that doctest caught, by the name it gives it, on the thread that crashed, before anything
// has unwound (doctest's listener). Only the first crash is reported: one that follows is often its consequence. On Windows
// the program then ends as soon as doctest has said its own, before its static objects go.
void reportCrash (const char* what);

// Whether one was reported, or is being written, which fails the run, whatever the program went on to do. Any thread.
bool hasReportedCrash() noexcept;

// Returns once a report that another thread is writing is whole: the program's end would cut it short.
void waitForCrashReport() noexcept;
} // namespace phazite::test
