// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CrashReport.h"
#include "ThreadStacks.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>

#if JUCE_WINDOWS && defined(_M_X64)
 #define PHAZITE_WINDOWS_FAULTS 1

 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif

 // Windows' own headers, whose warnings aren't Phazite's.
 #pragma warning(push, 0)
 #include <windows.h>
 #pragma warning(pop)

 #include <crtdbg.h>
#endif

namespace phazite::test
{
namespace
{
    const char* (*getRunningTestCase)() = nullptr;
    std::atomic<bool> reported { false };

    // The crash reported: what it is, and the test case running then, or the last that ran.
    const char* crashName = nullptr;
    const char* crashedTestCase = nullptr;

    void writeHeading()
    {
        StderrLine() << "";
        StderrLine() << "CRASH REPORT: " << crashName << ", in \"" << (crashedTestCase != nullptr ? crashedTestCase : "no test case")
                     << "\" (or just after it).";
    }

#if PHAZITE_WINDOWS_FAULTS
    constexpr DWORD heapDamaged = 0xc0000374; // STATUS_HEAP_CORRUPTION, which only ntstatus.h names

    struct Fault
    {
        DWORD code;
        ULONG_PTR access, address; // of an access violation: what it tried (0 reads, 1 writes, 8 runs) and where
        CONTEXT context;
    };

    thread_local Fault lastFault;      // on a thread, noted as Windows raises it, before anything handles it
    thread_local bool writing = false; // whether a thread is at the report, whose faults are its own

    // The thread being reported and its last fault, kept where a thread that writes of them finds them however long it takes.
    std::atomic<DWORD> crashedThread { 0 };
    Fault crashedFault {};

    // Events, each set once: there is a crash to report, it is a stack that overflowed, its report is whole, and the program is
    // about to end.
    HANDLE reportBegun = nullptr, stackOverflowed = nullptr, reportWritten = nullptr, endBegun = nullptr;
    constexpr DWORD longestWait = 120000; // as long as a test waits (hangTimeout, TestBasics.h)

    void writeFault()
    {
        if (crashedFault.code == EXCEPTION_ACCESS_VIOLATION)
            (StderrLine() << "  It "
                          << (crashedFault.access == 0 ? "read from" : (crashedFault.access == 1 ? "wrote to" : "ran what isn't code at"))
                          << " 0x")
                .addHex (crashedFault.address, 16);

        const auto& c = crashedFault.context;
        const struct
        {
            const char* name;
            DWORD64 value;
        } registers[] = { { "rax ", c.Rax }, { "rbx ", c.Rbx }, { "rcx ", c.Rcx }, { "rdx ", c.Rdx }, { "rsi ", c.Rsi }, { "rdi ", c.Rdi },
                          { "rbp ", c.Rbp }, { "rsp ", c.Rsp }, { "r8  ", c.R8 },  { "r9  ", c.R9 },  { "r10 ", c.R10 }, { "r11 ", c.R11 },
                          { "r12 ", c.R12 }, { "r13 ", c.R13 }, { "r14 ", c.R14 }, { "r15 ", c.R15 } };

        for (size_t row = 0; row < std::size (registers); row += 4)
        {
            StderrLine text;

            for (size_t i = row; i < row + 4; ++i)
                (text << (i == row ? "    " : "  ") << registers[i].name).addHex (registers[i].value, 16);
        }

        StderrLine() << "  It is at:";
        writeStackFrom (&c);
    }

    // The thread that crashed: called on it from what handles its fault, or on another for it, the fault's own place, without the
    // handler's frames before it; else, for abort(), std::terminate() and what the C runtime says, this thread as it is.
    void writeCrashedThread()
    {
        if (GetCurrentThreadId() != crashedThread || (crashedFault.code != 0 && isHandlingFault (&crashedFault.context)))
        {
            writeFault();
            return;
        }

        StderrLine() << "  It is at:";
        writeOwnStack();
    }

    void writeOtherThreads()
    {
        StderrLine() << "";
        StderrLine() << "  The program's other threads:";
        writeOtherStacks (crashedThread);
    }

    void writeEveryOtherThread()
    {
        writeOtherStacks (0);
    }

    // Writes a part of the report, which can crash too where the heap or a stack is damaged. That stays here: doctest's handler is
    // still at the first crash, and can't take another. Returns whether the part is whole.
    bool tryToWrite (void (*part)())
    {
        __try
        {
            part();
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    // After finding the frames' names crashed too: their places in their files from here on. Returns false where they were already.
    bool goOnWithoutNames()
    {
        if (! stopNamingFrames())
            return false;

        StderrLine() << "    (finding names crashed too: again, as places in the files, which tools/name-places.py names)";
        return true;
    }

    int nextPart = 0; // of the report: the one being written, or to be written next

    // Writes the report, or what is left of it. Never inlined: what calls it may have hardly any stack left, and no need of it then.
    __declspec (noinline) void writeParts()
    {
        void (*const parts[])() = { &writeHeading, &writeCrashedThread, &writeOtherThreads };
        writing = true;

        for (; nextPart < (int) std::size (parts); ++nextPart)
            if (! tryToWrite (parts[nextPart]) && ! (goOnWithoutNames() && tryToWrite (parts[nextPart])))
                StderrLine() << "    (writing this crashed too)";

        StderrLine() << "";
        writing = false;
        SetEvent (reportWritten);
    }

    // Two threads start with the tests and wait for a crash. The thread that crashed writes its report itself, as it may hold the
    // locks that takes (the heap's), but a stack that has overflowed has too little left to read the symbols on: this one writes it.
    DWORD WINAPI writeForOverflowed (void*)
    {
        WaitForSingleObject (stackOverflowed, INFINITE);
        writeParts();
        return 0;
    }

    // And this one ends the program where a lock that another thread holds keeps the report waiting, or what comes after it.
    DWORD WINAPI watchCrash (void*)
    {
        WaitForSingleObject (reportBegun, INFINITE);
        const auto limit = IsDebuggerPresent() ? INFINITE : longestWait; // someone looking at it there takes their time

        if (WaitForSingleObject (reportWritten, limit) != WAIT_OBJECT_0)
        {
            StderrLine() << "    (this took too long, so the program ends here: its threads as they are now, by their places)";
            writing = true;
            stopNamingFrames();
            tryToWrite (&writeEveryOtherThread);
            TerminateProcess (GetCurrentProcess(), EXIT_FAILURE);
        }

        WaitForSingleObject (endBegun, INFINITE);
        Sleep (limit);
        TerminateProcess (GetCurrentProcess(), EXIT_FAILURE);
        return 0;
    }
#endif

    // Writes the report of the first crash. One that follows is often its consequence, and gets none.
    void writeReport (const char* what)
    {
        if (reported.exchange (true))
        {
#if PHAZITE_WINDOWS_FAULTS
            // Where another thread crashed first, its report is written whole before this one ends the program.
            if (GetCurrentThreadId() != crashedThread)
                waitForCrashReport();
#endif
            return;
        }

        crashName = what;
        crashedTestCase = getRunningTestCase != nullptr ? getRunningTestCase() : nullptr;

#if PHAZITE_WINDOWS_FAULTS
        crashedThread = GetCurrentThreadId();
        crashedFault = lastFault;
        SetEvent (reportBegun);

        if (crashedFault.code == EXCEPTION_STACK_OVERFLOW)
        {
            SetEvent (stackOverflowed);
            waitForCrashReport();
        }
        else
        {
            writeParts();
        }
#else
        writeHeading();
        StderrLine() << "  It is at:";
        writeOwnStack();
        StderrLine() << "";
#endif
    }

#if PHAZITE_WINDOWS_FAULTS
    // Ends the program at once, what doctest printed whole: nothing of it runs any more.
    [[noreturn]] void endProgram (DWORD code)
    {
        static std::atomic<bool> begun { false };
        SetEvent (endBegun);

        if (! begun.exchange (true)) // which can crash as well, and come here again
            std::fflush (stdout);

        TerminateProcess (GetCurrentProcess(), code);
        std::_Exit (EXIT_FAILURE); // not reached
    }

    // Windows calls this for every exception before anything can handle it: C++'s own, and those that something handles, which
    // nothing comes of.
    LONG CALLBACK noteException (EXCEPTION_POINTERS* raised)
    {
        const auto& record = *raised->ExceptionRecord;

        if (record.ExceptionCode != EXCEPTION_ACCESS_VIOLATION && record.ExceptionCode != EXCEPTION_STACK_OVERFLOW
            && record.ExceptionCode != EXCEPTION_ILLEGAL_INSTRUCTION && record.ExceptionCode != EXCEPTION_INT_DIVIDE_BY_ZERO
            && record.ExceptionCode != heapDamaged)
            return EXCEPTION_CONTINUE_SEARCH;

        // The report's own. Windows ends the program for a damaged heap without asking what handles exceptions, so the rest of the
        // report is written here. Any other is handled where it was met.
        if (writing)
        {
            if (record.ExceptionCode != heapDamaged)
                return EXCEPTION_CONTINUE_SEARCH;

            if (goOnWithoutNames())
                writeParts();

            endProgram (heapDamaged);
        }

        // Another while the last is being handled: doctest allocates before it says a word, which crashes too where the heap is
        // damaged, and would start over. The report is the first one's, from here.
        auto& fault = lastFault;

        if (record.ExceptionCode != EXCEPTION_STACK_OVERFLOW && fault.code != 0)
        {
            writing = true;
            const auto isWithin = isHandlingFault (&fault.context, raised->ContextRecord);
            writing = false;

            if (isWithin)
            {
                writeReport ("a crash whose handling crashed too");
                endProgram (record.ExceptionCode);
            }
        }

        fault.code = record.ExceptionCode;
        fault.access = record.NumberParameters > 1 ? record.ExceptionInformation[0] : 0;
        fault.address = record.NumberParameters > 1 ? record.ExceptionInformation[1] : 0;
        fault.context = *raised->ContextRecord;

        // Nothing in the tests handles this one, and what would report it later may find no stack left to do it on.
        if (record.ExceptionCode == EXCEPTION_STACK_OVERFLOW)
            writeReport ("the stack overflowed");

        if (record.ExceptionCode == heapDamaged)
        {
            writeReport ("Windows found the heap damaged");
            endProgram (heapDamaged);
        }

        return EXCEPTION_CONTINUE_SEARCH;
    }

    // What handles an unhandled exception outside a test case; doctest's own does while one runs.
    LONG CALLBACK endUnhandled (EXCEPTION_POINTERS* raised)
    {
        writeReport ("nothing handled an exception");
        endProgram (raised->ExceptionRecord->ExceptionCode);
    }

    // What abort() calls outside a test case, and std::terminate() through it; doctest's own handler while one runs.
    void endAborted (int)
    {
        writeReport ("the program was aborted");
        endProgram (EXIT_FAILURE);
    }

    // The C runtime ends the program at once, with no exception, where it is called with what it can't take.
    void refuseCall (const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, std::uintptr_t)
    {
        writeReport ("the C runtime refused a call");
        endProgram (STATUS_INVALID_CRUNTIME_PARAMETER);
    }
#endif

#if PHAZITE_WINDOWS_FAULTS && defined(_DEBUG)
    // What a Debug build's C runtime and standard library assert, before the runtime prints it and ends the program or goes on.
    template <typename Character>
    int hearRuntime (int kind, Character*, int*)
    {
        if (kind != _CRT_WARN)
            writeReport ("the C runtime or the standard library asserted what is printed next");

        return FALSE; // the runtime goes on as ever
    }
#endif
} // namespace

void watchForCrashes (const char* (*getTestCase)())
{
    getRunningTestCase = getTestCase;
    prepareToWriteStacks();

#if PHAZITE_WINDOWS_FAULTS
    for (auto* const event : { &reportBegun, &stackOverflowed, &reportWritten, &endBegun })
        *event = CreateEventW (nullptr, TRUE, FALSE, nullptr);

    for (auto* const function : { &writeForOverflowed, &watchCrash })
        if (const auto thread = CreateThread (nullptr, 0, function, nullptr, 0, nullptr); thread != nullptr)
            CloseHandle (thread); // it goes on

    AddVectoredExceptionHandler (1, &noteException);
    SetUnhandledExceptionFilter (&endUnhandled);
    std::signal (SIGABRT, &endAborted);
    _set_invalid_parameter_handler (&refuseCall);
#endif

#if PHAZITE_WINDOWS_FAULTS && defined(_DEBUG)
    // On stderr, also outside a test case, never in a box that waits for someone to close it.
    for (const auto kind : { _CRT_ERROR, _CRT_ASSERT })
    {
        _CrtSetReportMode (kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile (kind, _CRTDBG_FILE_STDERR);
    }

    _CrtSetReportHook2 (_CRT_RPTHOOK_INSTALL, &hearRuntime<char>);
    _CrtSetReportHookW2 (_CRT_RPTHOOK_INSTALL, &hearRuntime<wchar_t>);
#endif
}

void reportCrash (const char* what)
{
    writeReport (what);

#if PHAZITE_WINDOWS_FAULTS
    // doctest's handler ends the program with exit(), which would destroy every static object of a program that crashed: that
    // crashed again, or found its heap damaged, whatever the first crash was. The function registered last is called first.
    SetEvent (endBegun);
    std::atexit ([] { endProgram (EXIT_FAILURE); });
#endif
}

void waitForCrashReport() noexcept
{
#if PHAZITE_WINDOWS_FAULTS
    // A last resort: where the report takes too long, the watching thread ends the program sooner.
    if (reported)
        WaitForSingleObject (reportWritten, 2 * longestWait);
#endif
}

bool hasReportedCrash() noexcept
{
    return reported.load();
}
} // namespace phazite::test
