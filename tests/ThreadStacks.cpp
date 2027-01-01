// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ThreadStacks.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cwchar>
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
    std::atomic<bool> namingFrames { true };
    DWORD64 ntdll = 0; // where it is loaded
    constexpr int maxFrames = 64;

    struct Frames
    {
        DWORD64 addresses[maxFrames] = {};
        int count = 0;
    };

    // Makes a context the one of what called it; false where that can't be read. Nothing here may allocate or take a lock that a
    // thread held still could hold (it may be in the middle of an allocation), so the frames are unwound by the tables the linker
    // made, and the names are found later. Not instrumented by AddressSanitizer, which would check the reads of another thread's
    // context.
    __declspec (no_sanitize_address) bool goToCaller (CONTEXT& context)
    {
        DWORD64 imageBase = 0;

        if (auto* function = RtlLookupFunctionEntry (context.Rip, &imageBase, nullptr))
        {
            void* handlerData = nullptr;
            DWORD64 establisherFrame = 0;
            RtlVirtualUnwind (UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context, &handlerData, &establisherFrame, nullptr);
            return true;
        }

        // A function with no table is a leaf: what called it is at the top of its stack, if that can be read. So it is where a call
        // went to no code at all (a null pointer to a function), which is a fault's first frame.
        DWORD64 caller = 0;

        if (! ReadProcessMemory (GetCurrentProcess(), reinterpret_cast<const void*> (context.Rsp), &caller, sizeof (caller), nullptr))
            return false;

        context.Rip = caller;
        context.Rsp += sizeof (caller);
        return true;
    }

    // Where a context is and what called it, as addresses: all those found before the stack can't be read any further, as what
    // crashed may have damaged it.
    __declspec (no_sanitize_address) void unwind (CONTEXT context, Frames& frames)
    {
        __try
        {
            do
                frames.addresses[frames.count++] = context.Rip;
            while (frames.count < maxFrames && goToCaller (context) && context.Rip != 0);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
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

    DWORD64 getProgramBase() noexcept
    {
        return reinterpret_cast<DWORD64> (GetModuleHandleW (nullptr));
    }

    // A frame by its place in its module's file, as the loader knows it: tools/name-places.py names it from outside.
    void writePlace (int number, DWORD64 address)
    {
        void* base = nullptr;
        wchar_t path[MAX_PATH] = {};
        char file[MAX_PATH] = {};

        if (RtlPcToFileHeader (reinterpret_cast<void*> (address), &base) != nullptr)
            GetModuleFileNameW (static_cast<HMODULE> (base), path, MAX_PATH - 1);

        const auto* slash = std::wcsrchr (path, L'\\');
        const auto* name = slash != nullptr ? slash + 1 : path;

        for (size_t i = 0; name[i] != 0; ++i)
            file[i] = name[i] < 128 ? (char) name[i] : '?';

        (StderrLine() << (number < 10 ? "     " : "    ") << (std::uint64_t) number << ": " << (file[0] != 0 ? file : "?") << " + 0x")
            .addHex (address - reinterpret_cast<DWORD64> (base));
    }

    // Each address as its module, its function and its line, or as its place where the program's symbols don't name it; each
    // written as it is found, so that those found stay if finding the next fails (a heap that is damaged).
    void writeFrames (const Frames& frames)
    {
        if (! namingFrames)
        {
            for (int i = 0; i < frames.count; ++i)
                writePlace (i, frames.addresses[i]);

            return;
        }

        const auto process = GetCurrentProcess();
        SymSetOptions (SymGetOptions() | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
        SymInitialize (process, nullptr, TRUE); // fails where JUCE's own stack traces have done it already, which is as good

        for (int i = 0; i < frames.count; ++i)
        {
            // A caller's address is where it goes on after its call, which can be the next line's: it is looked up a byte before.
            const DWORD64 back = i > 0 ? 1 : 0;
            const auto address = frames.addresses[i] - back;

            alignas (SYMBOL_INFO) char buffer[sizeof (SYMBOL_INFO) + 512];
            std::memset (buffer, 0, sizeof (buffer));
            auto* symbol = reinterpret_cast<SYMBOL_INFO*> (buffer);
            symbol->SizeOfStruct = sizeof (SYMBOL_INFO);
            symbol->MaxNameLen = 511;
            DWORD64 fromFunction = 0;
            const auto hasSymbol = SymFromAddr (process, address, &fromFunction, symbol) != FALSE;

            IMAGEHLP_MODULE64 moduleInfo;
            std::memset (&moduleInfo, 0, sizeof (moduleInfo));
            moduleInfo.SizeOfStruct = sizeof (moduleInfo);
            const auto hasModule = SymGetModuleInfo64 (process, address, &moduleInfo) != FALSE;

            // Without the program's .pdb file (a Release build has none) its functions have the name of the nearest that it exports.
            if (! hasSymbol || (moduleInfo.SymType == SymExport && moduleInfo.BaseOfImage == getProgramBase()))
            {
                writePlace (i, frames.addresses[i]);
                continue;
            }

            IMAGEHLP_LINE64 line;
            std::memset (&line, 0, sizeof (line));
            line.SizeOfStruct = sizeof (line);
            DWORD fromLine = 0;
            const auto hasLine = SymGetLineFromAddr64 (process, address, &fromLine, &line) != FALSE;

            StderrLine text;
            (text << (i < 10 ? "     " : "    ") << (std::uint64_t) i << ": " << (hasModule ? moduleInfo.ModuleName : "?") << ": "
                  << symbol->Name << " + 0x")
                .addHex (fromFunction + back);

            if (hasLine)
                text << " (" << line.FileName << ":" << (std::uint64_t) line.LineNumber << ")";
        }
    }

    // Whether a thread is in this program's own code, not only in the system's or a driver's (a thread that waits for work
    // there says nothing).
    bool isInProgram (const Frames& frames)
    {
        for (int i = 0; i < frames.count; ++i)
        {
            DWORD64 imageBase = 0;

            if (RtlLookupFunctionEntry (frames.addresses[i], &imageBase, nullptr) != nullptr && imageBase == getProgramBase())
                return true;
        }

        return false;
    }

    // Its name, as the program gave it (juce::Thread does), after its number; its number alone where nothing may be allocated.
    void writeHeading (HANDLE thread, DWORD number)
    {
        PWSTR name = nullptr;
        char text[128] = {};

        if (namingFrames && SUCCEEDED (GetThreadDescription (thread, &name)) && name != nullptr)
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
#if PHAZITE_WINDOWS_STACKS
    ntdll = reinterpret_cast<DWORD64> (GetModuleHandleW (L"ntdll.dll"));
#elif JUCE_LINUX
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

bool isHandlingFault ([[maybe_unused]] const void* fault, [[maybe_unused]] const void* later)
{
#if PHAZITE_WINDOWS_STACKS
    const auto& place = *static_cast<const CONTEXT*> (fault);
    CONTEXT context;

    if (later != nullptr)
        context = *static_cast<const CONTEXT*> (later);
    else
        RtlCaptureContext (&context);

    // The fault's place is where ntdll is called from to handle it, not where a function of the program's is, which may be the
    // same instruction. Nor is it where this starts from: two faults at one place, one after the other, aren't one in the other. And
    // a call to nowhere has its place at 0, where a stack ends otherwise, so the stack's pointer has to agree too.
    __try
    {
        for (int depth = 0; depth < 4 * maxFrames; ++depth)
        {
            DWORD64 module = 0;
            RtlLookupFunctionEntry (context.Rip, &module, nullptr);

            if (! goToCaller (context))
                break;

            if (context.Rip == place.Rip && context.Rsp == place.Rsp && module == ntdll)
                return true;

            if (context.Rip == 0)
                break;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
#endif

    return false;
}

bool stopNamingFrames() noexcept
{
#if PHAZITE_WINDOWS_STACKS
    return namingFrames.exchange (false);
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
