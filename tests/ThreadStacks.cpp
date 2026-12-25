// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ThreadStacks.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif

 // Windows' own headers, whose warnings aren't Phazite's.
 #pragma warning(push, 0)
 #include <windows.h>

 #ifdef _M_X64
  #define PHAZITE_WINDOWS_STACKS 1
  #include <dbghelp.h>
  #include <tlhelp32.h>
  #pragma comment(lib, "dbghelp.lib")
 #endif

 #pragma warning(pop)
#else
 #include <unistd.h>
#endif

#if JUCE_LINUX
 #include <execinfo.h>
 #include <pthread.h>
 #include <signal.h>
#endif

namespace phazite::test
{
#if PHAZITE_WINDOWS_STACKS
namespace
{
    constexpr int maxFrames = 64;

    struct Frames
    {
        DWORD64 addresses[maxFrames] = {};
        int count = 0;
    };

    // Where a context is and what called it, as addresses. Nothing here may allocate or take a lock that a thread held still
    // could hold (it may be in the middle of an allocation), so the frames are unwound by the tables the linker made, and the
    // names are found later. Not instrumented by AddressSanitizer, which would check the reads of another thread's context.
    __declspec (no_sanitize_address) void unwind (CONTEXT context, Frames& frames)
    {
        do
        {
            frames.addresses[frames.count++] = context.Rip;
            DWORD64 imageBase = 0;

            if (auto* function = RtlLookupFunctionEntry (context.Rip, &imageBase, nullptr))
            {
                void* handlerData = nullptr;
                DWORD64 establisherFrame = 0;
                RtlVirtualUnwind (UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context, &handlerData, &establisherFrame, nullptr);
            }
            else
            {
                // A function with no table is a leaf: what called it is at the top of its stack, if that can be read. So it is
                // where a call went to no code at all (a null pointer to a function), which is a fault's first frame.
                DWORD64 caller = 0;

                if (! ReadProcessMemory (GetCurrentProcess(), reinterpret_cast<const void*> (context.Rsp), &caller, sizeof (caller),
                                         nullptr))
                    break;

                context.Rip = caller;
                context.Rsp += sizeof (caller);
            }
        } while (frames.count < maxFrames && context.Rip != 0);
    }

    // The frames of another thread, held still meanwhile.
    __declspec (no_sanitize_address) void unwindThread (HANDLE thread, Frames& frames)
    {
        if (SuspendThread (thread) == (DWORD) -1)
            return;

        CONTEXT context;
        std::memset (&context, 0, sizeof (context));
        context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;

        if (GetThreadContext (thread, &context))
            unwind (context, frames);

        ResumeThread (thread);
    }

    // Each address as its module, its function and its line, as far as the program's symbols say; each written as it is found,
    // so that those found stay if finding the next fails (a heap that is damaged).
    void writeFrames (const Frames& frames)
    {
        const auto process = GetCurrentProcess();
        SymSetOptions (SymGetOptions() | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
        SymInitialize (process, nullptr, TRUE); // fails where JUCE's own stack traces have done it already, which is as good

        for (int i = 0; i < frames.count; ++i)
        {
            // A caller's address is where it goes on after its call, which can be the next line's: it is looked up a byte before.
            const DWORD64 back = i > 0 ? 1 : 0;
            const auto address = frames.addresses[i] - back;

            IMAGEHLP_MODULE64 moduleInfo;
            std::memset (&moduleInfo, 0, sizeof (moduleInfo));
            moduleInfo.SizeOfStruct = sizeof (moduleInfo);
            const auto hasModule = SymGetModuleInfo64 (process, address, &moduleInfo) != FALSE;

            alignas (SYMBOL_INFO) char buffer[sizeof (SYMBOL_INFO) + 512];
            std::memset (buffer, 0, sizeof (buffer));
            auto* symbol = reinterpret_cast<SYMBOL_INFO*> (buffer);
            symbol->SizeOfStruct = sizeof (SYMBOL_INFO);
            symbol->MaxNameLen = 511;
            DWORD64 fromFunction = 0;
            const auto hasSymbol = SymFromAddr (process, address, &fromFunction, symbol) != FALSE;

            IMAGEHLP_LINE64 line;
            std::memset (&line, 0, sizeof (line));
            line.SizeOfStruct = sizeof (line);
            DWORD fromLine = 0;
            const auto hasLine = SymGetLineFromAddr64 (process, address, &fromLine, &line) != FALSE;

            StderrLine text;
            text << (i < 10 ? "     " : "    ") << (std::uint64_t) i << ": " << (hasModule ? moduleInfo.ModuleName : "?") << ": ";

            if (hasSymbol)
                (text << symbol->Name << " + 0x").addHex (fromFunction + back);
            else
                (text << "0x").addHex (frames.addresses[i]);

            if (hasLine)
                text << " (" << line.FileName << ":" << (std::uint64_t) line.LineNumber << ")";
        }
    }

    // Whether a thread is in this program's own code, not only in the system's or a driver's (a thread that waits for work
    // there says nothing).
    bool isInProgram (const Frames& frames)
    {
        const auto program = reinterpret_cast<DWORD64> (GetModuleHandleW (nullptr));

        for (int i = 0; i < frames.count; ++i)
        {
            DWORD64 imageBase = 0;

            if (RtlLookupFunctionEntry (frames.addresses[i], &imageBase, nullptr) != nullptr && imageBase == program)
                return true;
        }

        return false;
    }

    // Its name, as the program gave it (juce::Thread does), after its number.
    void writeHeading (HANDLE thread, DWORD number)
    {
        PWSTR name = nullptr;
        char text[128] = {};

        if (SUCCEEDED (GetThreadDescription (thread, &name)) && name != nullptr)
        {
            WideCharToMultiByte (CP_UTF8, 0, name, -1, text, (int) sizeof (text) - 1, nullptr, nullptr);
            LocalFree (name);
        }

        StderrLine() << "  Thread " << (std::uint64_t) number << (text[0] != 0 ? ", " : "") << text << " is at:";
    }
} // namespace
#endif

StderrLine::~StderrLine()
{
    line[length++] = '\n'; // add() leaves room for it

#if JUCE_WINDOWS
    DWORD written = 0;
    WriteFile (GetStdHandle (STD_ERROR_HANDLE), line, (DWORD) length, &written, nullptr);
#else
    [[maybe_unused]] const auto written = ::write (STDERR_FILENO, line, (size_t) length);
#endif
}

void StderrLine::add (char c) noexcept
{
    if (length < (int) sizeof (line) - 1)
        line[length++] = c;
}

StderrLine& StderrLine::operator<< (const char* text) noexcept
{
    for (; *text != 0; ++text)
        add (*text);

    return *this;
}

StderrLine& StderrLine::operator<< (std::uint64_t number) noexcept
{
    char digits[20]; // the most a 64-bit number has
    int count = 0;

    do
        digits[count++] = (char) ('0' + (char) (number % 10));
    while ((number /= 10) != 0);

    while (count > 0)
        add (digits[--count]);

    return *this;
}

StderrLine& StderrLine::addHex (std::uint64_t number, int digits) noexcept
{
    for (int place = 15; place >= 0; --place)
        if (const auto rest = number >> (4 * place); rest != 0 || place < digits)
            add ("0123456789abcdef"[rest & 15]);

    return *this;
}

bool canWriteStacks() noexcept
{
#if PHAZITE_WINDOWS_STACKS || JUCE_LINUX
    return true;
#else
    return false;
#endif
}

void prepareToWriteStacks()
{
#if JUCE_LINUX
    void* first[1];
    backtrace (first, 1);
#endif
}

void writeOwnStack()
{
#if PHAZITE_WINDOWS_STACKS
    CONTEXT context;
    RtlCaptureContext (&context);
    Frames frames;
    unwind (context, frames);
    writeFrames (frames);
#elif JUCE_LINUX
    // Its frames as glibc finds them, named as far as the program exports its functions (JUCE's are; the rest are addresses).
    void* frames[64];
    const auto count = backtrace (frames, 64);
    backtrace_symbols_fd (frames, count, STDERR_FILENO);
#endif
}

struct WatchedThread::Native
{
#if PHAZITE_WINDOWS_STACKS
    const HANDLE thread = OpenThread (THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, GetCurrentThreadId());
#elif JUCE_LINUX
    const pthread_t thread = pthread_self();
#endif
};

WatchedThread::WatchedThread()
    : native (std::make_unique<Native>())
{
#if JUCE_LINUX
    // It writes its stack in a signal's handler; calls the signal interrupts start again (a test case that is only slow goes on
    // as it was). A test file that hung on Linux said its test case's name and nothing of where it was (AppTests, CI,
    // 2026-11-17: known bug 190).
    prepareToWriteStacks();
    struct sigaction action = {};
    action.sa_handler = [] (int) { writeOwnStack(); };
    action.sa_flags = SA_RESTART;
    sigemptyset (&action.sa_mask);
    sigaction (SIGUSR2, &action, nullptr);
#endif
}

WatchedThread::~WatchedThread()
{
#if PHAZITE_WINDOWS_STACKS
    if (native->thread != nullptr)
        CloseHandle (native->thread);
#endif
}

void WatchedThread::writeStack() const
{
#if PHAZITE_WINDOWS_STACKS
    if (native->thread == nullptr)
        return;

    Frames frames;
    unwindThread (native->thread, frames);
    writeFrames (frames);
#elif JUCE_LINUX
    std::fflush (stderr);
    pthread_kill (native->thread, SIGUSR2);
    std::this_thread::sleep_for (std::chrono::milliseconds (500)); // its handler writes meanwhile
#endif
}

void writeStackFrom ([[maybe_unused]] const void* context)
{
#if PHAZITE_WINDOWS_STACKS
    Frames frames;
    unwind (*static_cast<const CONTEXT*> (context), frames);
    writeFrames (frames);
#endif
}

bool isCalledFrom ([[maybe_unused]] std::uint64_t instruction)
{
#if PHAZITE_WINDOWS_STACKS
    CONTEXT context;
    RtlCaptureContext (&context);
    Frames frames;
    unwind (context, frames);
    return std::find (frames.addresses, frames.addresses + frames.count, instruction) != frames.addresses + frames.count;
#else
    return false;
#endif
}

void writeOtherStacks ([[maybe_unused]] std::uint32_t besides)
{
#if PHAZITE_WINDOWS_STACKS
    const auto snapshot = CreateToolhelp32Snapshot (TH32CS_SNAPTHREAD, 0);

    if (snapshot == INVALID_HANDLE_VALUE)
        return;

    THREADENTRY32 entry;
    entry.dwSize = sizeof (entry);

    for (auto more = Thread32First (snapshot, &entry); more != FALSE; more = Thread32Next (snapshot, &entry))
    {
        if (entry.th32OwnerProcessID != GetCurrentProcessId() || entry.th32ThreadID == GetCurrentThreadId()
            || entry.th32ThreadID == besides)
            continue;

        const auto thread =
            OpenThread (THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);

        if (thread == nullptr)
            continue;

        Frames frames;
        unwindThread (thread, frames);

        if (isInProgram (frames))
        {
            writeHeading (thread, entry.th32ThreadID);
            writeFrames (frames);
        }

        CloseHandle (thread);
    }

    CloseHandle (snapshot);
#endif
}
} // namespace phazite::test
