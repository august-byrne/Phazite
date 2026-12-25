// SPDX-License-Identifier: AGPL-3.0-or-later
// Threads' stacks written to stderr, innermost frame first, for what says where the tests were: a test case that takes too
// long (StallReport.h) and a crash (CrashReport.h). On Windows (x64) each frame has its module, its function and its line, as
// far as the program's symbols say; on Linux its function, where the program exports it. Elsewhere nothing is written.
#pragma once

#include <cstdint>
#include <memory>

namespace phazite::test
{
// A line for stderr, written as it goes, past the C runtime: a Debug build's takes its heap's lock for each fprintf(), which a
// thread that crashed as it freed something holds, and no other thread could print then. What is too long is cut.
class StderrLine
{
public:
    StderrLine() = default;
    ~StderrLine();

    StderrLine& operator<< (const char* text) noexcept;
    StderrLine& operator<< (std::uint64_t number) noexcept; // in decimal
    StderrLine& addHex (std::uint64_t number, int digits = 1) noexcept;

private:
    char line[1200];
    int length = 0;

    void add (char) noexcept;

    StderrLine (const StderrLine&) = delete;
    StderrLine& operator= (const StderrLine&) = delete;
};

// Whether a stack can be written here.
bool canWriteStacks() noexcept;

// The stack of the thread that calls. On Linux, what taking a stack loads the first time is loaded by prepareToWriteStacks(),
// so that a signal's handler needn't.
void writeOwnStack();
void prepareToWriteStacks();

// The thread it is made on, whose stack another thread can write as it goes on: held still on Windows while its frames are
// read, and asked with a signal on Linux, where it writes them itself.
class WatchedThread
{
public:
    WatchedThread();
    ~WatchedThread();

    void writeStack() const;

private:
    struct Native;
    const std::unique_ptr<Native> native;
};

// On Windows alone; elsewhere nothing is written. The stack from a fault's context, as the system hands it to what handles
// the fault (a CONTEXT); whether the thread that calls was called, however far down, from an instruction, as a fault's
// handler is from the fault; and the stacks of the program's threads that are in the program's own code, but for the one that
// calls and one more, by the system's number.
void writeStackFrom (const void* context);
bool isCalledFrom (std::uint64_t instruction);
void writeOtherStacks (std::uint32_t besides);
} // namespace phazite::test
