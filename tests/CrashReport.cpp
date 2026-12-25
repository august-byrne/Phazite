// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CrashReport.h"
#include "ThreadStacks.h"

#include <juce_core/juce_core.h>

#include <atomic>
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

#if PHAZITE_WINDOWS_FAULTS
    constexpr DWORD heapDamaged = 0xc0000374; // STATUS_HEAP_CORRUPTION, which only ntstatus.h names

    struct Fault
    {
        DWORD code;
        ULONG_PTR access, address; // of an access violation: what it tried (0 reads, 1 writes, 8 runs) and where
        CONTEXT context;
    };

    thread_local Fault lastFault; // on a thread, noted as Windows raises it, before anything handles it

    // The thread being reported and its last fault, kept where a thread that writes of them finds them however long it takes.
    std::atomic<DWORD> crashedThread { 0 };
    Fault crashedFault {};

    HANDLE reportBegun = nullptr, reportWritten = nullptr; // events, each set once
    constexpr DWORD longestWait = 120000;                  // as long as a test waits (hangTimeout, TestBasics.h)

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

    // The thread that crashed: called on it from a fault's handler, or on another for it, the fault's own place, without the
    // handler's frames before it; else, for abort(), std::terminate() and what the C runtime says, this thread as it is.
    void writeCrashedThread()
    {
        if (crashedFault.code != 0 && (GetCurrentThreadId() != crashedThread || isCalledFrom (crashedFault.context.Rip)))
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

    void sayThatWritingCrashed()
    {
        StderrLine() << "    (writing this crashed too)";
    }

    // Writes a part of the report, which can crash too where the heap or a stack is damaged: the report goes on without the rest
    // of it. Such a crash must not reach doctest's handler, which holds a lock it would then wait for itself.
    void tryToWrite (void (*part)())
    {
        __try
        {
            part();
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            sayThatWritingCrashed();
        }
    }

    void writeThreads()
    {
        tryToWrite (&writeCrashedThread);
        tryToWrite (&writeOtherThreads);
        SetEvent (reportWritten);
    }

    // A thread that starts with the tests and waits for a crash. The thread that crashed writes its report itself, as it may hold
    // the locks that takes (the heap's); this one watches that it ends, and writes it for a thread whose stack has overflowed,
    // which has too little left of it to read the symbols on.
    DWORD WINAPI waitForCrash (void*)
    {
        WaitForSingleObject (reportBegun, INFINITE);

        if (crashedFault.code == EXCEPTION_STACK_OVERFLOW)
            writeThreads();
        else if (WaitForSingleObject (reportWritten, longestWait) != WAIT_OBJECT_0)
        {
            StderrLine() << "    (this took too long: the program ends here)";
            TerminateProcess (GetCurrentProcess(), EXIT_FAILURE);
        }

        return 0;
    }
#endif

    void writeReport (const char* what)
    {
        if (reported.exchange (true))
        {
#if PHAZITE_WINDOWS_FAULTS
            // Where another thread crashed first, its report is written whole before this one ends the program.
            if (GetCurrentThreadId() != crashedThread)
                WaitForSingleObject (reportWritten, longestWait);
#endif
            return;
        }

        const auto* testCase = getRunningTestCase != nullptr ? getRunningTestCase() : nullptr;
        StderrLine() << "";
        StderrLine() << "CRASH REPORT: " << what << ", in \"" << (testCase != nullptr ? testCase : "no test case")
                     << "\" (or just after it).";

#if PHAZITE_WINDOWS_FAULTS
        crashedThread = GetCurrentThreadId();
        crashedFault = lastFault;
        SetEvent (reportBegun);

        if (crashedFault.code == EXCEPTION_STACK_OVERFLOW)
            WaitForSingleObject (reportWritten, longestWait);
        else
            writeThreads();
#else
        StderrLine() << "  It is at:";
        writeOwnStack();
#endif

        StderrLine() << "";
    }

#if PHAZITE_WINDOWS_FAULTS
    // Ends the program at once, what doctest printed whole: nothing of it runs any more.
    [[noreturn]] void endProgram (DWORD code)
    {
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

        auto& fault = lastFault;
        fault.code = record.ExceptionCode;
        fault.access = record.NumberParameters > 1 ? record.ExceptionInformation[0] : 0;
        fault.address = record.NumberParameters > 1 ? record.ExceptionInformation[1] : 0;
        fault.context = *raised->ContextRecord;

        // Windows found the heap damaged, and ends the program without asking what handles unhandled exceptions.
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
    reportBegun = CreateEventW (nullptr, TRUE, FALSE, nullptr);
    reportWritten = CreateEventW (nullptr, TRUE, FALSE, nullptr);

    if (const auto watch = CreateThread (nullptr, 0, &waitForCrash, nullptr, 0, nullptr); watch != nullptr)
        CloseHandle (watch); // it goes on

    AddVectoredExceptionHandler (1, &noteException);
    SetUnhandledExceptionFilter (&endUnhandled);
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
    std::atexit ([] { endProgram (EXIT_FAILURE); });
#endif
}

bool hasReportedCrash() noexcept
{
    return reported.load();
}
} // namespace phazite::test
