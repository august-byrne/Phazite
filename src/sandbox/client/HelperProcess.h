// SPDX-License-Identifier: AGPL-3.0-or-later
// A helper's process as Phazite starts and holds it: the program started with its arguments, its output going nowhere
// and no window of its own, and held by its handle (Windows) or its process file descriptor (Linux) until this goes, so
// that its end is known the moment it comes, by a wait on that handle, and nothing but the process Phazite started is ever
// waited for or ended by it. On Windows it is in the job that ends the helpers as Phazite ends before it runs a single
// instruction; on Linux it watches for Phazite to go itself (host/core/Host.h). One file for each operating system:
// HelperProcess_windows.cpp, HelperProcess_linux.cpp. Its end waited on, as JUCE's pipe doesn't tell the helper's loss on
// Windows: JUCE workaround W5 (docs/juce-workarounds.md). Phazite's own, as JUCE's ChildProcess keeps its handle to itself:
// JUCE workaround W28 (docs/juce-workarounds.md).
#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <memory>

namespace phazite::sandbox
{
class HelperProcess final
{
public:
    HelperProcess();
    ~HelperProcess(); // ends the process if it still runs, and lets go of it

    // Starts the program, the first of the arguments (its full path), with the others, in this process's environment and
    // working folder; once. False if it couldn't be started (no such file, or not a program).
    bool start (const juce::StringArray& arguments);

    // Every other function may be called from any thread, at once with any other, start() included.

    // Started, and not ended yet.
    bool isRunning();

    // Waits until the process ends (or has ended, or was never started), wake() is called, or the time is up.
    enum class Waited
    {
        ended,
        woken,
        timedOut
    };

    Waited wait (int timeoutMilliseconds);

    // Wakes a wait() of another thread's now, or the next one at once (one wake for one wait).
    void wake();

    // Waits until the process ends, or the time is up (wake() doesn't end it): whether it has ended.
    bool waitForEnd (int timeoutMilliseconds);

    // Ends the process at once, if it runs; nothing once it has ended (never another process that came to have its
    // number).
    void kill();

    // Its process ID (0 before it started), from Phazite's own record of what it started.
    std::int64_t getID() const noexcept;

    // Whether the system ends it as this process ends, however that is: on Windows it is then in the helpers' job (false
    // if it couldn't be put there); on Linux, false (the helper watches for Phazite to go itself).
    bool endsWithThisProcess() const;

    HelperProcess (const HelperProcess&) = delete;
    HelperProcess& operator= (const HelperProcess&) = delete;

private:
    struct Native;
    std::unique_ptr<Native> native;
};
} // namespace phazite::sandbox
