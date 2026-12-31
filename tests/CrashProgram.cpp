// SPDX-License-Identifier: AGPL-3.0-or-later
// The program that tests/CrashWriterTests.cpp crashes, as the tests' own mustn't. It has its crashes written to a file as
// Phazite does, says where in it the function is that is about to go wrong and what called that, and goes wrong in the way it
// is asked for: phazite_crash_test <file> <way>. Its exit code is 2 where it can't (it knows no such way, came back from one, or
// a thread has nothing kept of its stack for the report that it is used up), and 4 where the crash waited for the report for as
// long as it ever does (3 is what abort() can end a program with on Windows).
#include "app/CrashWriter.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <thread>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>

 #include <crtdbg.h>
 #include <intrin.h>
 #define PHAZITE_OF_ITS_OWN __declspec (noinline)
 #define PHAZITE_CALLER _ReturnAddress()
#else
 #include <csignal>
 #include <dlfcn.h>
 #include <sys/ioctl.h>
 #include <unistd.h>
 #define PHAZITE_OF_ITS_OWN __attribute__ ((noinline))
 #define PHAZITE_CALLER __builtin_return_address (0)
#endif

// Of no one file, as far as the compiler knows, so that it doesn't work out which function a call of finish() must mean.
namespace phazite::test
{
struct Unfinished
{
    Unfinished();
    virtual ~Unfinished() = default;
    virtual void finish() = 0;
};

struct Finished final : Unfinished
{
    void finish() override {}
};
} // namespace phazite::test

namespace
{
// In the program's file, or in the library's that an address is in.
std::uint64_t getPlace (const void* address)
{
#if JUCE_WINDOWS
    const void* file = GetModuleHandleW (nullptr);
#else
    dl_find_object found {};
    _dl_find_object (const_cast<void*> (address), &found); // which waits for no lock, as dladdr() does
    const void* file = found.dlfo_map_start;
#endif

    return (std::uint64_t) (static_cast<const char*> (address) - static_cast<const char*> (file));
}

#if JUCE_WINDOWS
ULONGLONG crashTime = 0; // when it was about to
#endif

// Says where the function is that calls this, and what called that function.
PHAZITE_OF_ITS_OWN void tell (const void* caller)
{
    std::printf ("%llx %llx\n", (unsigned long long) getPlace (PHAZITE_CALLER), (unsigned long long) getPlace (caller));
    std::fflush (stdout);
#if JUCE_WINDOWS
    crashTime = GetTickCount64();
#endif
}

// Numbers and addresses that the compiler can't know, so that it leaves what goes wrong as it is.
volatile int nought = 0;
volatile std::uintptr_t nowhere = 0;

PHAZITE_OF_ITS_OWN void readNothing()
{
    tell (PHAZITE_CALLER);
    nought = *reinterpret_cast<volatile int*> (nowhere + 0x18);
}

PHAZITE_OF_ITS_OWN void writeNothing()
{
    tell (PHAZITE_CALLER);
    *reinterpret_cast<volatile int*> (nowhere + 0x18) = 1;
}

PHAZITE_OF_ITS_OWN void callNothing()
{
    tell (PHAZITE_CALLER);
    reinterpret_cast<void (*)()> (nowhere)();
    nought = 1; // so that it is a call, not a jump
}

PHAZITE_OF_ITS_OWN void divideByNothing()
{
    tell (PHAZITE_CALLER);
    nought = 12345 / nought;
}

PHAZITE_OF_ITS_OWN void callAbort()
{
    tell (PHAZITE_CALLER);
    std::abort();
}

PHAZITE_OF_ITS_OWN void throwPastAll()
{
    tell (PHAZITE_CALLER);
    throw std::runtime_error ("a text that no report holds");
}

PHAZITE_OF_ITS_OWN void throwInNoexcept() noexcept
{
    throwPastAll();
}

PHAZITE_OF_ITS_OWN void finishEarly (phazite::test::Unfinished& unfinished)
{
    tell (PHAZITE_CALLER);
    unfinished.finish(); // NOLINT(clang-analyzer-cplusplus.PureVirtualCall): the mistake that this way makes on purpose
    nought = 1;
}

void callPureVirtual()
{
    phazite::test::Finished finished;
}

// As a text does that is too long for its room: over where the function goes back to that has the room, and beyond.
PHAZITE_OF_ITS_OWN void writePastEnd (volatile std::uint64_t* room)
{
    for (int i = 0; i < 64; ++i)
        room[i] = 0x4141414141414141;
}

template <void (*goWrong)()>
PHAZITE_OF_ITS_OWN void goWrongAfterDamage (volatile char* above)
{
    static void (*volatile go)() = goWrong; // of which the compiler knows no more than that it is a function
    volatile std::uint64_t room[2] {};
    above[0] = 0;
    writePastEnd (room);
    go();
    nought = 1; // so that it is a call, not a jump
}

// With more above it than is damaged, so that this stays on the stack.
template <void (*goWrong)()>
void damageStack()
{
    volatile char above[1024];
    goWrongAfterDamage<goWrong> (above);
}

PHAZITE_OF_ITS_OWN int callForEver (int depth)
{
    volatile char room[512];
    room[0] = (char) depth;
    return depth + (nought == 0 ? callForEver (depth + 1) : 0) + room[0];
}

void overflowStack()
{
    tell (PHAZITE_CALLER);
    nought = callForEver (0);
}

PHAZITE_OF_ITS_OWN void damageHeap()
{
    auto* memory = static_cast<char*> (std::calloc (1, 64)); // nothing in it that could be taken for a block's beginning
    tell (PHAZITE_CALLER);
    std::free (memory + 8 + nought); // where none can be
    nought = 1;
}

void readOnAnotherThread()
{
    std::thread (readNothing).join();
}

// While the system is loading a library, for which it holds a lock of its own: for ever here.
void readWhileLoading()
{
#if JUCE_WINDOWS
    auto* const lock = reinterpret_cast<void*> (GetProcAddress (GetModuleHandleW (L"ntdll.dll"), "LdrLockLoaderLock"));
    ULONG state = 0;
    ULONG_PTR cookie = 0;
    reinterpret_cast<LONG (NTAPI*) (ULONG, ULONG*, ULONG_PTR*)> (lock) (0, &state, &cookie);
#else
    // The library is a pipe, which has its first letter and never gets another.
    int ends[2] {};

    if (::pipe (ends) != 0 || ::write (ends[1], "\x7f", 1) != 1)
        std::_Exit (2);

    std::thread (
        [library = "/proc/self/fd/" + std::to_string (ends[0])]
        {
            ::dlopen (library.c_str(), RTLD_NOW);
            std::_Exit (2); // it isn't to come back
        })
        .detach();

    for (int waiting = 1; waiting > 0; ::usleep (1000))
        ::ioctl (ends[0], FIONREAD, &waiting);
#endif

    readNothing();
}

#if JUCE_WINDOWS
// As a thread does that crashes inside an allocation.
void readWithHeapLocked()
{
    HeapLock (GetProcessHeap());
    readNothing();
}

void overflowStackOnAnotherThread()
{
    std::thread (
        []
        {
            // Which has some of its stack kept for that: what Windows keeps by itself is enough on some processors only.
            ULONG kept = 0;
            SetThreadStackGuarantee (&kept); // which only asks, with nought

            if (kept < 32 * 1024)
                std::_Exit (2);

            overflowStack();
        })
        .join();
}

PHAZITE_OF_ITS_OWN void misuseRuntime()
{
    tell (PHAZITE_CALLER);
    std::fclose (nullptr);
    nought = 1;
}

LRESULT CALLBACK handleMessage (HWND window, UINT message, WPARAM first, LPARAM second)
{
    if (message == WM_APP)
        readNothing();

    return DefWindowProcW (window, message, first, second);
}

void readInWindowProcedure()
{
    WNDCLASSW kind {};
    kind.lpfnWndProc = &handleMessage;
    kind.hInstance = GetModuleHandleW (nullptr);
    kind.lpszClassName = L"PhaziteCrashTest";
    RegisterClassW (&kind);

    // Posted and dispatched, so that Windows calls the procedure, as it does for a window's messages.
    const auto window = CreateWindowExW (0, kind.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, kind.hInstance, nullptr);
    PostMessageW (window, WM_APP, 0, 0);

    for (MSG message; GetMessageW (&message, window, 0, 0) > 0;)
        DispatchMessageW (&message);
}

// Milliseconds: nearly the ten seconds after which CrashWriter.cpp waits no longer, as this clock goes in steps.
constexpr ULONGLONG nearlyGaveUp = 9'000;
LPTOP_LEVEL_EXCEPTION_FILTER runtimeFilter = nullptr;

// Called on the thread that crashed once its report is written, before anything else is done about the crash.
LONG WINAPI lookAfterReport (EXCEPTION_POINTERS* raised)
{
    if (GetTickCount64() - crashTime >= nearlyGaveUp)
        TerminateProcess (GetCurrentProcess(), 4);

    // Time for what wrote the report to get in the way of the program's end, were it to go on doing anything.
    Sleep (50);
    return runtimeFilter != nullptr ? runtimeFilter (raised) : EXCEPTION_CONTINUE_SEARCH;
}
#else
// Nothing of its own goes wrong, so that nothing but the signal ends it.
PHAZITE_OF_ITS_OWN void getSignal()
{
    tell (PHAZITE_CALLER);
    ::kill (::getpid(), SIGSEGV);
    nought = 1;
}
#endif

struct Way
{
    const char* name;
    void (*go)();
};

const Way ways[] = {
    { "read", &readNothing },
    { "write", &writeNothing },
    { "call", &callNothing },
    { "divide", &divideByNothing },
    { "abort", &callAbort },
    { "throw", &throwPastAll },
    { "throwInNoexcept", &throwInNoexcept },
    { "pureVirtual", &callPureVirtual },
    { "stack", &overflowStack },
    { "damagedStack", &damageStack<&readNothing> },
    { "damagedStackAbort", &damageStack<&callAbort> },
    { "heap", &damageHeap },
    { "thread", &readOnAnotherThread },
    { "loading", &readWhileLoading },
#if JUCE_WINDOWS
    { "allocating", &readWithHeapLocked },
    { "stackThread", &overflowStackOnAnotherThread },
    { "runtime", &misuseRuntime },
    { "window", &readInWindowProcedure },
#else
    { "signal", &getSignal },
#endif
    { "end", [] {} },
};
} // namespace

// What begins is no Finished yet, and has no finish() to call.
phazite::test::Unfinished::Unfinished()
{
    finishEarly (*this);
}

namespace
{
int run (const juce::String& file, const juce::String& asked)
{
    phazite::writeCrashesTo (juce::File (file), "1.2.3");

    for (const auto& way : ways)
    {
        if (asked == way.name)
        {
            way.go();
            return 0;
        }
    }

    return 2;
}
} // namespace

#if JUCE_WINDOWS
int wmain (int argc, wchar_t* argv[]) // main()'s arguments have no letters but those of the computer's own language
{
    // No window that says that the program stopped, which nobody would close.
    SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior (0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

 #ifdef _DEBUG
    for (const auto kind : { _CRT_WARN, _CRT_ERROR, _CRT_ASSERT })
    {
        _CrtSetReportMode (kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile (kind, _CRTDBG_FILE_STDERR);
    }
 #endif

    runtimeFilter = SetUnhandledExceptionFilter (&lookAfterReport);
    return argc == 3 ? run (argv[1], argv[2]) : 2;
}
#else
int main (int argc, char* argv[])
{
    return argc == 3 ? run (juce::String::fromUTF8 (argv[1]), juce::String::fromUTF8 (argv[2])) : 2;
}
#endif
