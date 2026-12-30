// SPDX-License-Identifier: AGPL-3.0-or-later
// The program that tests/CrashWriterTests.cpp crashes, as the tests' own mustn't. It has its crashes written to a file as
// Phazite does, says where in it the function is that is about to go wrong and what called that, and goes wrong in the way it
// is asked for: phazite_crash_test <file> <way>. Its exit code is 2 where it knows no such way.
#include "app/CrashWriter.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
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
 #include <dlfcn.h>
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
std::uint64_t getPlace (const void* address)
{
#if JUCE_WINDOWS
    const void* program = GetModuleHandleW (nullptr);
#else
    Dl_info found {};
    dladdr (address, &found);
    const void* program = found.dli_fbase;
#endif

    return (std::uint64_t) (static_cast<const char*> (address) - static_cast<const char*> (program));
}

// Says where the function is that calls this, and what called that function.
PHAZITE_OF_ITS_OWN void tell (const void* caller)
{
    std::printf ("%llx %llx\n", (unsigned long long) getPlace (PHAZITE_CALLER), (unsigned long long) getPlace (caller));
    std::fflush (stdout);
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
    unfinished.finish();
    nought = 1;
}

void callPureVirtual()
{
    phazite::test::Finished finished;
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

#if JUCE_WINDOWS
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
    { "heap", &damageHeap },
    { "thread", &readOnAnotherThread },
#if JUCE_WINDOWS
    { "runtime", &misuseRuntime },
    { "window", &readInWindowProcedure },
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

    return argc == 3 ? run (argv[1], argv[2]) : 2;
}
#else
int main (int argc, char* argv[])
{
    return argc == 3 ? run (juce::String::fromUTF8 (argv[1]), juce::String::fromUTF8 (argv[2])) : 2;
}
#endif
