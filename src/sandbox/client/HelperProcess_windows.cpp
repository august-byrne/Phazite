// SPDX-License-Identifier: AGPL-3.0-or-later
// A helper's process on Windows (HelperProcess.h): started suspended, put in the helpers' job, then let run; held by its
// handle, which a wait waits on with an event that wakes it.
#include "HelperProcess.h"

#include <algorithm>
#include <atomic>
#include <string>

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace phazite::sandbox
{
namespace
{
    // The job the helpers are in, which ends them as this process ends however it ends (a crash, or ended from outside),
    // as the system closes the job's last handle then: made once, its handle never closed nor inherited. What a helper
    // starts (a plug-in's browser for its manual, a licence manager) breaks away from it without asking, and outlives
    // Phazite as it would have outlived a plug-in hosted in Phazite's own process.
    HANDLE getHelpersJob()
    {
        static const HANDLE job = []
        {
            auto* made = CreateJobObjectW (nullptr, nullptr);

            if (made != nullptr)
            {
                JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
                limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
                SetInformationJobObject (made, JobObjectExtendedLimitInformation, &limits, sizeof (limits));
            }

            return made;
        }();

        return job;
    }

    // An argument as the program's C runtime reads it back from the command line (CommandLineToArgvW's rules): as it is
    // when it holds no space, tab or quote; otherwise between quotes, a quote in it and the backslashes before one, or
    // before the closing quote, each escaped with a backslash.
    juce::String quote (const juce::String& argument)
    {
        if (argument.isNotEmpty() && ! argument.containsAnyOf (" \t\n\v\""))
            return argument;

        juce::String quoted ("\"");
        int backslashes = 0;

        for (auto c = argument.getCharPointer(); ! c.isEmpty();)
        {
            const auto character = c.getAndAdvance();

            if (character == '\\')
            {
                ++backslashes;
                continue;
            }

            quoted += juce::String::repeatedString ("\\", character == '"' ? backslashes * 2 + 1 : backslashes);
            quoted += juce::String::charToString (character);
            backslashes = 0;
        }

        return quoted + juce::String::repeatedString ("\\", backslashes * 2) + "\"";
    }
} // namespace

struct HelperProcess::Native
{
    // Set once by start(), with the process's ID before it: null until then.
    std::atomic<HANDLE> process { nullptr };
    std::atomic<DWORD> id { 0 };

    // What wakes a wait (one wake for one wait). Null if it couldn't be made: a wait then ends by its time alone.
    const HANDLE wake = CreateEventW (nullptr, FALSE, FALSE, nullptr);

    ~Native()
    {
        if (auto* held = process.load(); held != nullptr)
        {
            TerminateProcess (held, 1); // fails, and changes nothing, for one that has ended
            CloseHandle (held);
        }

        if (wake != nullptr)
            CloseHandle (wake);
    }
};

HelperProcess::HelperProcess()
    : native (std::make_unique<Native>())
{
}

HelperProcess::~HelperProcess() = default;

bool HelperProcess::start (const juce::StringArray& arguments)
{
    if (arguments.isEmpty() || native->process.load() != nullptr)
        return false;

    const auto program = arguments[0];
    juce::StringArray quoted;

    for (const auto& argument : arguments)
        quoted.add (quote (argument));

    std::wstring commandLine (quoted.joinIntoString (" ").toWideCharPointer()); // which CreateProcessW may write into

    // No window, no handle of this process's inherited, and no standard handles: what it writes goes nowhere, and nothing
    // of Phazite's waits on a pipe that a process the plug-in started could hold open. This process's environment and
    // working folder. Suspended, until it is in the job.
    STARTUPINFOW startup {};
    startup.cb = sizeof (startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    PROCESS_INFORMATION started {};

    if (CreateProcessW (program.toWideCharPointer(), commandLine.data(), nullptr, nullptr, FALSE,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr, nullptr, &startup, &started)
        == FALSE)
        return false;

    // In the job before it runs a single instruction, so that nothing it does can outlive Phazite's crash. A job that
    // couldn't be made or joined (the system refuses: rare since Windows 8, which nests jobs) leaves it outside, running
    // all the same: it still quits as its pipe goes and when Phazite asks, and only a crash of Phazite's could then leave
    // it behind, where refusing to start it would leave every plug-in unloaded.
    if (auto* job = getHelpersJob(); job != nullptr)
        AssignProcessToJobObject (job, started.hProcess);

    if (ResumeThread (started.hThread) == (DWORD) -1)
    {
        TerminateProcess (started.hProcess, 1);
        CloseHandle (started.hThread);
        CloseHandle (started.hProcess);
        return false;
    }

    CloseHandle (started.hThread);
    native->id = started.dwProcessId;
    native->process = started.hProcess;
    return true;
}

bool HelperProcess::isRunning()
{
    auto* process = native->process.load();
    return process != nullptr && WaitForSingleObject (process, 0) == WAIT_TIMEOUT;
}

HelperProcess::Waited HelperProcess::wait (int timeoutMilliseconds)
{
    auto* process = native->process.load();

    if (process == nullptr)
        return Waited::ended;

    // The process first: one that has ended and a wake both there, it has ended.
    const HANDLE handles[] = { process, native->wake };
    const auto count = native->wake != nullptr ? 2u : 1u;
    const auto waited = WaitForMultipleObjects ((DWORD) count, handles, FALSE, (DWORD) std::max (0, timeoutMilliseconds));

    if (waited == WAIT_OBJECT_0)
        return Waited::ended;

    if (waited == WAIT_OBJECT_0 + 1)
        return Waited::woken;

    if (waited == WAIT_TIMEOUT)
        return Waited::timedOut;

    return isRunning() ? Waited::timedOut : Waited::ended; // the wait failed: as the process is now
}

void HelperProcess::wake()
{
    if (native->wake != nullptr)
        SetEvent (native->wake);
}

bool HelperProcess::waitForEnd (int timeoutMilliseconds)
{
    auto* process = native->process.load();
    return process == nullptr || WaitForSingleObject (process, (DWORD) std::max (0, timeoutMilliseconds)) == WAIT_OBJECT_0;
}

void HelperProcess::kill()
{
    // Its own handle: never another process, whatever number it had.
    if (auto* process = native->process.load(); process != nullptr)
        TerminateProcess (process, 1);
}

std::int64_t HelperProcess::getID() const noexcept
{
    return (std::int64_t) native->id.load();
}

bool HelperProcess::endsWithThisProcess() const
{
    auto* process = native->process.load();
    auto* job = getHelpersJob();
    auto inJob = FALSE;
    return process != nullptr && job != nullptr && IsProcessInJob (process, job, &inJob) != FALSE && inJob != FALSE;
}
} // namespace phazite::sandbox
