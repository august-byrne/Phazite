// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CrashWriter.h"

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#elif JUCE_LINUX && defined(__x86_64__)
 #define PHAZITE_WRITES_CRASHES 1
 #include <csignal>
 #include <cstring>
 #include <cxxabi.h>
 #include <dlfcn.h>
 #include <fcntl.h>
 #include <link.h>
 #include <sys/stat.h>
 #include <sys/syscall.h>
 #include <ucontext.h>
 #include <unistd.h>
 #include <unwind.h>
#elif JUCE_WINDOWS && defined(_M_X64)
 #define PHAZITE_WRITES_CRASHES 1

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

 #include <csignal>
 #include <cstdlib>
 #include <exception>
#endif

#if PHAZITE_WRITES_CRASHES
 #include <algorithm>
 #include <atomic>
 #include <charconv>
 #include <chrono>
 #include <cstdint>
 #include <ctime>
 #include <iterator>
#endif

#if PHAZITE_WRITES_CRASHES && JUCE_WINDOWS
// What the compiler calls in place of a pure virtual function: no header declares it.
extern "C" int __cdecl _purecall();
#endif

namespace phazite
{
#if PHAZITE_WRITES_CRASHES
// not user text in the block below: a report's lines, the same in every language, as Phazite's server reads them
namespace
{
    // As many places, and letters of a file's name, as a report has room for that Phazite's server takes: 4000 letters.
    constexpr int mostPlaces = 48;
    constexpr int mostLetters = 40;

    // How long a report may take, which is a moment, unless something that it needs is held for ever. In seconds.
    constexpr int longestWrite = 10;

    // Made ready as Phazite starts: how a report begins, what the user's clock is ahead of UTC, in seconds, and when it was then.
    char heading[256] {};
    size_t headingLength = 0;
    std::int64_t aheadOfUtc = 0, opened = 0;

 #if JUCE_WINDOWS
    HANDLE reportFile = INVALID_HANDLE_VALUE;
 #else
    int reportFile = -1;
 #endif

    const char* program = nullptr; // where Phazite itself is in the memory

    void writeToReport (const char* text, size_t length) noexcept
    {
 #if JUCE_WINDOWS
        DWORD written = 0;
        WriteFile (reportFile, text, (DWORD) length, &written, nullptr);
 #else
        [[maybe_unused]] const auto written = ::write (reportFile, text, length);
 #endif
    }

    // A line of the report, written as it goes: nothing is allocated. What is too long is cut.
    class Line
    {
    public:
        Line() = default;

        ~Line()
        {
            letters[length] = '\n'; // which has room: put() and addNumber() leave it
            writeToReport (letters, length + 1);
        }

        // So many letters of a text at most, with "?" for each that isn't ASCII.
        Line& add (const char* text, int most) noexcept
        {
            for (; *text != 0 && most > 0; ++text, --most)
                if (length < std::size (letters) - 1)
                    letters[length++] = *text >= ' ' && *text < 127 ? *text : '?';

            return *this;
        }

        Line& operator<< (const char* text) noexcept { return add (text, (int) std::size (letters)); }
        Line& operator<< (std::int64_t number) noexcept { return addNumber (number, 10); }
        Line& addHex (std::uint64_t number) noexcept { return addNumber (number, 16); }

    private:
        char letters[160];
        size_t length = 0;

        template <typename Number>
        Line& addNumber (Number number, int base) noexcept
        {
            const auto end = std::to_chars (letters + length, letters + std::size (letters) - 1, number, base).ptr;
            length = (size_t) (end - letters);
            return *this;
        }

        Line (const Line&) = delete;
        Line& operator= (const Line&) = delete;
    };

    void prepareReport (const juce::String& version, const juce::String& buildMark)
    {
        const auto now = juce::Time::getCurrentTime();
        opened = now.toMilliseconds() / 1000;
        aheadOfUtc = now.getUTCOffsetSeconds();

        juce::String text;
        text << "Phazite crash report\n\nVersion: " << version;

        if (buildMark.isNotEmpty())
            text << " (" << buildMark << ")";

        text << "\nSystem: " << juce::SystemStats::getOperatingSystemName() << "\n";
        headingLength = text.copyToUTF8 (heading, std::size (heading)) - 1; // without the zero at its end
    }

    void writeOpening() noexcept
    {
        writeToReport (heading, headingLength);

        const auto now = (std::int64_t) std::time (nullptr);
        const std::chrono::year_month_day today { std::chrono::sys_days { std::chrono::days { (now + aheadOfUtc) / 86400 } } };
        const auto month = (std::int64_t) (unsigned) today.month(), day = (std::int64_t) (unsigned) today.day();
        Line() << "Day: " << (std::int64_t) (int) today.year() << (month < 10 ? "-0" : "-") << month << (day < 10 ? "-0" : "-") << day;

        const auto minutes = std::max<std::int64_t> (0, (now - opened) / 60);
        Line() << "Open for: " << minutes << (minutes == 1 ? " minute" : " minutes");
    }

    // A place in the program itself, whatever its file is called now, or in a library, by its name without its folder.
    void writePlace (const char* name, std::uint64_t place) noexcept
    {
        Line line;
        (line << "  ").add (name, mostLetters);
        (line << "+0x").addHex (place);
    }

    void writeUnknownPlace() noexcept
    {
        Line() << "  (in no file)";
    }

    void writeThread (bool isMessageThread) noexcept
    {
        Line() << "Thread: " << (isMessageThread ? "message thread" : "another thread");
        Line() << "";
        Line() << "Where:";
    }

 #if JUCE_LINUX
    std::atomic<pid_t> writer { 0 }; // the thread that writes, or wrote
    static_assert (std::atomic<pid_t>::is_always_lock_free);
    volatile std::sig_atomic_t firstSignal = 0; // what it crashed with
    pid_t messageThread = 0;

    // For the message thread, where it crashes for want of any more stack.
    char spareStack[128 * 1024];

    // The program or library that an address is in; false for none. Unlike dladdr(), this waits for no lock: one is held while
    // any thread loads a library, as the one that crashed may.
    bool findFile (const void* address, dl_find_object& file) noexcept
    {
        return _dl_find_object (const_cast<void*> (address), &file) == 0;
    }

    const char* findProgram()
    {
        dl_find_object file {};
        return findFile (reinterpret_cast<const void*> (&writeCrashesTo), file) ? static_cast<const char*> (file.dlfo_map_start) : nullptr;
    }

    // The first digits of the number that the linker gave this build of the program (its build ID), or none.
    juce::String findBuildMark()
    {
        juce::String mark;

        // The program comes first, and the search ends there.
        dl_iterate_phdr (
            [] (dl_phdr_info* loaded, size_t, void* found)
            {
                for (int i = 0; i < loaded->dlpi_phnum; ++i)
                {
                    const auto& segment = loaded->dlpi_phdr[i];

                    if (segment.p_type != PT_NOTE)
                        continue;

                    const auto* next = reinterpret_cast<const char*> (loaded->dlpi_addr + segment.p_vaddr);
                    const auto* const end = next + segment.p_memsz;

                    while (next + sizeof (ElfW (Nhdr)) <= end)
                    {
                        ElfW (Nhdr) note;
                        std::memcpy (&note, next, sizeof (note));
                        const auto* name = next + sizeof (note);
                        const auto* value = name + ((note.n_namesz + 3) & ~3u);

                        if (note.n_type == NT_GNU_BUILD_ID && note.n_descsz >= 5 && std::strcmp (name, "GNU") == 0)
                        {
                            *static_cast<juce::String*> (found) = juce::String::toHexString (value, 5, 0);
                            return 1;
                        }

                        next = value + ((note.n_descsz + 3) & ~3u);
                    }
                }

                return 1;
            },
            &mark);

        return mark;
    }

    void writeFault (int signal, const siginfo_t& info, const ucontext_t& context) noexcept
    {
        Line line;
        line << "What happened: ";

        switch (signal)
        {
            // An exception that nothing catches is the one being handled as the runtime ends the program for it.
            case SIGABRT:
                line << (abi::__cxa_current_exception_type() != nullptr ? "an exception that nothing caught" : "abort()");
                return;
            case SIGFPE:
                line << "division by zero";
                return;
            case SIGILL:
                line << "illegal instruction";
                return;
            case SIGBUS:
                line << "a file in memory that couldn't be read";
                return;
            default:
                break;
        }

        const auto* registers = context.uc_mcontext.gregs;
        const auto address = (std::uint64_t) reinterpret_cast<std::uintptr_t> (info.si_addr);
        const auto stack = (std::uint64_t) registers[REG_RSP];

        // Of an address that no program can have the system doesn't say which, and a signal that a program sent has none.
        if (info.si_code <= 0 || info.si_code == SI_KERNEL)
        {
            line << "access violation";
        }
        // The memory below a stack is kept empty, so that one that grows too far stops there.
        else if (address + 64 * 1024 > stack && address < stack + 64 * 1024)
        {
            line << "stack overflow";
        }
        else
        {
            const auto tried = (std::uint64_t) registers[REG_ERR]; // as the processor says it: 2 for a write, 16 for code
            (line << "access violation" << ((tried & 16) != 0 ? " running" : ((tried & 2) != 0 ? " writing" : " reading")) << " 0x")
                .addHex (address);
        }
    }

    void writePlaceOf (const void* address) noexcept
    {
        dl_find_object file {};

        if (! findFile (address, file))
        {
            writeUnknownPlace();
            return;
        }

        const auto* path = file.dlfo_link_map->l_name;
        const auto* slash = std::strrchr (path, '/');
        writePlace (file.dlfo_map_start == program ? "Phazite" : (slash != nullptr ? slash + 1 : path),
                    (std::uint64_t) (static_cast<const char*> (address) - static_cast<const char*> (file.dlfo_map_start)));
    }

    // How far the stack has been read.
    struct Reading
    {
        const void* crash; // the place of the crash, before which come this file's own and the system's
        bool isPastCrash = false;
        int looked = 0, written = 0;
    };

    _Unwind_Reason_Code readCaller (_Unwind_Context* context, void* given)
    {
        auto& reading = *static_cast<Reading*> (given);
        const auto* place = reinterpret_cast<const void*> (_Unwind_GetIP (context));

        if (place == nullptr || reading.looked == mostPlaces + 16 || reading.written == mostPlaces)
            return _URC_END_OF_STACK;

        ++reading.looked;

        if (reading.isPastCrash)
        {
            writePlaceOf (place);
            ++reading.written;
        }

        reading.isPastCrash = reading.isPastCrash || place == reading.crash;
        return _URC_NO_REASON;
    }

    // Each place is written as it is found: what crashed may have damaged the stack, so that reading on from there crashes too,
    // which ends the report (handleSignal()).
    void writePlaces (ucontext_t& context) noexcept
    {
        auto& place = context.uc_mcontext.gregs[REG_RIP];
        auto& stack = context.uc_mcontext.gregs[REG_RSP];
        const auto crashPlace = place, crashStack = stack;

        // After a call to where no code is, such as a function of an object that is gone, nothing says where the stack goes on.
        // But what called is at its top: the stack is read as if the call had just returned.
        if (dl_find_object code {}; ! findFile (reinterpret_cast<const void*> (place), code))
        {
            writeUnknownPlace();
            place = *reinterpret_cast<const greg_t*> (stack);
            stack += (greg_t) sizeof (greg_t);
        }

        Reading reading { .crash = reinterpret_cast<const void*> (place), .written = 1 };
        writePlaceOf (reading.crash);
        _Unwind_Backtrace (&readCaller, &reading);

        place = crashPlace;
        stack = crashStack;
    }

    void letThrough (int signal) noexcept
    {
        sigset_t signals;
        ::sigemptyset (&signals);
        ::sigaddset (&signals, signal);
        ::pthread_sigmask (SIG_UNBLOCK, &signals, nullptr);
    }

    void handleSignal (int signal, siginfo_t* info, void* found)
    {
        pid_t none = 0;
        const auto self = ::gettid();

        if (writer.compare_exchange_strong (none, self))
        {
            firstSignal = signal;

            // Where something keeps the report waiting, the alarm ends the program: let through, as what started that may have
            // kept alarms from it.
            ::signal (SIGALRM, SIG_DFL);
            letThrough (SIGALRM);
            ::alarm (longestWrite);

            auto& context = *static_cast<ucontext_t*> (found);
            writeOpening();
            writeFault (signal, *info, context);
            writeThread (self == messageThread);
            writePlaces (context);
        }
        else if (none != self)
        {
            // Another thread crashed first, and ends the program once its report is whole.
            for (;;)
                ::pause();
        }
        else
        {
            // Writing the report crashed, which ends there: the program ends as the crash that it is of ends it.
            ::signal (firstSignal, SIG_DFL);
            letThrough (firstSignal);
            ::raise (firstSignal);
        }

        // As the program would have ended without this, once it goes back to where it crashed: with the same signal, so that the
        // system's own dump of it says of what address it was.
        ::signal (signal, SIG_DFL);

        if (::syscall (SYS_rt_tgsigqueueinfo, ::getpid(), self, signal, info) != 0)
            ::raise (signal);
    }

    bool open (const juce::File& path)
    {
        reportFile = ::open (path.getFullPathName().toRawUTF8(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, S_IRUSR | S_IWUSR);
        return reportFile >= 0;
    }

    void listen()
    {
        messageThread = ::gettid();

        // What reading a stack makes ready the first time, which a crash mustn't.
        _Unwind_Backtrace ([] (_Unwind_Context*, void*) { return _URC_END_OF_STACK; }, nullptr);

        stack_t stack {};
        stack.ss_sp = spareStack;
        stack.ss_size = std::size (spareStack);
        ::sigaltstack (&stack, nullptr);

        struct sigaction action {};
        action.sa_sigaction = &handleSignal;
        action.sa_flags = SA_SIGINFO | SA_ONSTACK;
        ::sigemptyset (&action.sa_mask);

        for (const auto signal : { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT })
            ::sigaction (signal, &action, nullptr);
    }

 #else // Windows
    constexpr DWORD heapDamaged = 0xc0000374;    // STATUS_HEAP_CORRUPTION, which only ntstatus.h names
    constexpr DWORD callbackFailed = 0xc000041d; // STATUS_FATAL_USER_CALLBACK_EXCEPTION, the same
    constexpr DWORD thrown = 0xe06d7363;         // what the runtime raises for a C++ exception

    struct Fault
    {
        DWORD code;
        ULONG_PTR access, address; // of an access violation: what it tried (0 reads, 1 writes, 8 runs) and where
        CONTEXT context;
    };

    thread_local Fault lastFault; // on a thread, noted as Windows raises it, before anything handles it

    // What the thread that crashed tells the one that writes.
    struct Crash
    {
        const char* what;       // what happened, unless the thread is still at its last fault
        const Fault* lastFault; // of that thread
        const CONTEXT* context; // where it is now
        bool isMessageThread;
    };

    Crash crash {};
    std::atomic<DWORD> crashedThread { 0 };
    static_assert (std::atomic<DWORD>::is_always_lock_free);
    DWORD messageThread = 0;
    LPTOP_LEVEL_EXCEPTION_FILTER previousFilter = nullptr;
    HANDLE waiting = nullptr; // an event: the thread that writes is ready
    HANDLE crashed = nullptr; // another
    HANDLE written = nullptr; // and another: the report is whole
    HANDLE writer = nullptr;  // that thread
    DWORD writerThread = 0;

    const char* findProgram()
    {
        return reinterpret_cast<const char*> (GetModuleHandleW (nullptr));
    }

    const IMAGE_NT_HEADERS& getHeaders (const char* loaded) noexcept
    {
        return *reinterpret_cast<const IMAGE_NT_HEADERS*> (loaded + reinterpret_cast<const IMAGE_DOS_HEADER*> (loaded)->e_lfanew);
    }

    // The time that the linker wrote into this build of the program, which no other build has.
    juce::String findBuildMark()
    {
        return juce::String::toHexString ((int) getHeaders (program).FileHeader.TimeDateStamp).paddedLeft ('0', 8);
    }

    // The program or library that an address is in, where that is in the memory; nullptr for none.
    const char* findFile (DWORD64 address) noexcept
    {
        MEMORY_BASIC_INFORMATION memory {};
        const auto isFound = VirtualQuery (reinterpret_cast<const void*> (address), &memory, sizeof (memory)) != 0;
        return isFound && memory.Type == MEM_IMAGE ? static_cast<const char*> (memory.AllocationBase) : nullptr;
    }

    // Makes a context the one of what called it; false where that can't be read.
    bool goToCaller (CONTEXT& context)
    {
        DWORD64 imageBase = 0;

        if (auto* function = RtlLookupFunctionEntry (context.Rip, &imageBase, nullptr))
        {
            void* handlerData = nullptr;
            DWORD64 establisherFrame = 0;
            RtlVirtualUnwind (UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context, &handlerData, &establisherFrame, nullptr);
            return true;
        }

        // A function with no table is a leaf, whose caller is at the top of its stack. So it is after a call to where no code is,
        // such as a function of an object that is gone.
        DWORD64 caller = 0;

        if (! ReadProcessMemory (GetCurrentProcess(), reinterpret_cast<const void*> (context.Rsp), &caller, sizeof (caller), nullptr))
            return false;

        context.Rip = caller;
        context.Rsp += sizeof (caller);
        return true;
    }

    struct Stack
    {
        DWORD64 places[mostPlaces];
        int count = 0;
        bool isAtFault = false; // it begins with the thread's last fault
    };

    // What led to where the thread is, innermost first, as far as it can be read: what crashed may have damaged it. Where the
    // thread is handling a fault, or a throw that nothing catches, it is read from that on: what handles it is the runtime's.
    void readStack (Stack& stack)
    {
        const auto& fault = *crash.lastFault;
        auto context = *crash.context;
        bool isAfterUnknown = false;

        __try
        {
            for (int i = 0; i < 4 * mostPlaces; ++i)
            {
                if (fault.code != 0 && context.Rip == fault.context.Rip && context.Rsp == fault.context.Rsp)
                {
                    stack.count = 0;
                    stack.isAtFault = true;
                    isAfterUnknown = false;
                }

                // Places in no file one after the other are one: a damaged part of the stack reads as many.
                const auto isKnown = findFile (context.Rip) != nullptr;

                if (stack.count < mostPlaces && (isKnown || ! isAfterUnknown))
                    stack.places[stack.count++] = context.Rip;

                isAfterUnknown = ! isKnown;

                if (! goToCaller (context) || context.Rip == 0) // past the thread's first function
                    break;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }

    // Where the program's own code went wrong: past the runtime's functions that threw or ended it, which are part of the
    // program, so that each of them wouldn't be one place where everything goes wrong.
    int findFirstPlace (const Stack& stack)
    {
        if (stack.isAtFault)
            return crash.lastFault->code == thrown ? 2 : 0; // Windows' RaiseException() and the runtime's _CxxThrowException()

        const DWORD64 ending[] = { reinterpret_cast<DWORD64> (&std::abort), reinterpret_cast<DWORD64> (&std::terminate),
                                   reinterpret_cast<DWORD64> (&_purecall) };
        int first = 1; // past this file's own

        for (int i = 0; i < std::min (stack.count, 12); ++i)
        {
            DWORD64 base = 0;
            const auto* function = RtlLookupFunctionEntry (stack.places[i], &base, nullptr);

            if (function != nullptr
                && std::find (std::begin (ending), std::end (ending), base + function->BeginAddress) != std::end (ending))
                first = i + 1;
        }

        return first;
    }

    void writeFault (const Fault& fault)
    {
        Line line;
        line << "What happened: ";

        switch (fault.code)
        {
            case EXCEPTION_ACCESS_VIOLATION:
                line << "access violation";

                // Of an address that no program can have Windows says this one.
                if (fault.address != ~(ULONG_PTR) 0)
                    (line << (fault.access == 0 ? " reading" : (fault.access == 1 ? " writing" : " running")) << " 0x")
                        .addHex (fault.address);

                break;

            case EXCEPTION_STACK_OVERFLOW:
                line << "stack overflow";
                break;
            case EXCEPTION_ILLEGAL_INSTRUCTION:
                line << "illegal instruction";
                break;
            case EXCEPTION_INT_DIVIDE_BY_ZERO:
                line << "division by zero";
                break;
            case EXCEPTION_IN_PAGE_ERROR:
                line << "a file in memory that couldn't be read";
                break;
            case heapDamaged:
                line << "damaged heap";
                break;
            case thrown:
                line << "an exception that nothing caught";
                break;
            default:
                (line << "exception 0x").addHex (fault.code);
                break;
        }
    }

    void writePlaceOf (DWORD64 address)
    {
        const auto* file = findFile (address);

        if (file == nullptr)
        {
            writeUnknownPlace();
            return;
        }

        // A library's name is the one it was built with, in its own memory: Windows, asked for its file, may wait for a lock that
        // the thread which crashed holds.
        const auto exports = getHeaders (file).OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
        const auto* name = file == program ? "Phazite.exe"
                           : exports != 0  ? file + reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*> (file + exports)->Name
                                           : "?";
        writePlace (name, address - reinterpret_cast<DWORD64> (file));
    }

    void writePlaces (const Stack& stack)
    {
        for (int i = findFirstPlace (stack); i < stack.count; ++i)
        {
            __try
            {
                writePlaceOf (stack.places[i]);
            }
            __except (EXCEPTION_EXECUTE_HANDLER) // a library that isn't as it should be in the memory
            {
                writeUnknownPlace();
            }
        }
    }

    // Waits for a crash with a stack of its own, as that of the thread that crashes may be at its end, or damaged. Then it stays,
    // for as long as the program does. To end a thread Windows takes the lock that it loads libraries under, and then the heap's,
    // which the thread that crashed may hold; and that thread may need the first to end the program.
    DWORD WINAPI writeOnceCrashed (void*)
    {
        SetEvent (waiting);

        if (WaitForSingleObject (crashed, INFINITE) != WAIT_OBJECT_0)
            return 0;

        writeOpening();

        Stack stack;
        readStack (stack);

        if (stack.isAtFault || crash.what == nullptr)
            writeFault (*crash.lastFault);
        else
            Line() << "What happened: " << crash.what;

        writeThread (crash.isMessageThread);
        writePlaces (stack);
        SetEvent (written);

        for (;;)
            Sleep (INFINITE);
    }

    // Has the report written: of the thread's last fault, if it is still at that, or else of `what`, from where it is now.
    void report (const char* what, const CONTEXT& context)
    {
        DWORD none = 0;
        const auto self = GetCurrentThreadId();

        if (self == writerThread) // which can't wait for itself: the report ends where that crashed
            return;

        if (crashedThread.compare_exchange_strong (none, self))
        {
            crash = { .what = what, .lastFault = &lastFault, .context = &context, .isMessageThread = self == messageThread };
            SetEvent (crashed);
        }
        else if (none == self) // the first crash is the one to know of
        {
            return;
        }

        // Written, or never: where Phazite is ending, Windows has ended that thread already; and it may wait for something that is
        // held for ever.
        const HANDLE either[] = { written, writer };
        WaitForMultipleObjects (2, either, FALSE, longestWrite * 1000);
    }

    void note (const EXCEPTION_POINTERS& raised) noexcept
    {
        const auto& record = *raised.ExceptionRecord;
        auto& fault = lastFault;
        fault.code = record.ExceptionCode;
        fault.access = record.NumberParameters > 1 ? record.ExceptionInformation[0] : 0;
        fault.address = record.NumberParameters > 1 ? record.ExceptionInformation[1] : 0;
        fault.context = *raised.ContextRecord;
    }

    // Windows calls this for every exception, before anything can handle it.
    LONG CALLBACK noteFault (EXCEPTION_POINTERS* raised)
    {
        const auto code = raised->ExceptionRecord->ExceptionCode;

        // Those that are errors, as Windows numbers them, but its own word for one in a call that it made (below).
        if (code >> 30 == 3 && code != callbackFailed)
            note (*raised);

        // Windows ends the program for the one without asking what handles exceptions, and at the other a thread may not have the
        // stack left that asking takes.
        if (code == heapDamaged || code == EXCEPTION_STACK_OVERFLOW)
            report (nullptr, lastFault.context);

        return EXCEPTION_CONTINUE_SEARCH;
    }

    // And this for one that nothing handled. One in a call that Windows made into the program, such as for a window's message,
    // comes as another, of the call's own, by when the thread is past the first: the last one noted says where that was.
    LONG WINAPI handleUnhandled (EXCEPTION_POINTERS* raised)
    {
        if (raised->ExceptionRecord->ExceptionCode != callbackFailed || lastFault.code == 0)
            note (*raised);

        report (nullptr, lastFault.context);
        return previousFilter != nullptr ? previousFilter (raised) : EXCEPTION_CONTINUE_SEARCH;
    }

    void handleAbort (int)
    {
        std::signal (SIGABRT, &handleAbort); // which the runtime forgets as it calls it: another thread may abort meanwhile

        CONTEXT context;
        RtlCaptureContext (&context);
        report ("abort()", context);
    }

    void refuseCall (const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t)
    {
        CONTEXT context;
        RtlCaptureContext (&context);
        report ("a call that the C runtime refused", context);
        __fastfail (FAST_FAIL_INVALID_ARG); // as the runtime does by itself
    }

    bool open (const juce::File& path)
    {
        // Others may read it meanwhile, as the user may.
        reportFile = CreateFileW (path.getFullPathName().toWideCharPointer(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        return reportFile != INVALID_HANDLE_VALUE;
    }

    // Keeps some of a thread's stack for when that is at its end, to say so: Windows keeps little by itself, and telling the
    // program of it may take all of that, more on a processor with more registers. Nothing of a small stack, which its thread may
    // need whole.
    void keepSpareStack() noexcept
    {
        ULONG spareStack = 32 * 1024;
        ULONG_PTR end = 0, beginning = 0;
        GetCurrentThreadStackLimits (&end, &beginning);

        if (beginning - end >= 16 * (ULONG_PTR) spareStack)
            SetThreadStackGuarantee (&spareStack);
    }

    // Windows calls this on each thread as it begins, but the program's first.
    void NTAPI threadBegins (void*, DWORD reason, void*)
    {
        if (reason == DLL_THREAD_ATTACH)
            keepSpareStack();
    }

    void listen()
    {
        messageThread = GetCurrentThreadId();
        waiting = CreateEventW (nullptr, TRUE, FALSE, nullptr);
        crashed = CreateEventW (nullptr, TRUE, FALSE, nullptr);
        written = CreateEventW (nullptr, TRUE, FALSE, nullptr);
        writer = CreateThread (nullptr, 64 * 1024, &writeOnceCrashed, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, &writerThread);

        // A thread doesn't begin while Windows loads a library, and what crashes may be that.
        if (writer != nullptr)
            WaitForSingleObject (waiting, longestWrite * 1000);

        keepSpareStack();
        AddVectoredExceptionHandler (1, &noteFault);
        previousFilter = SetUnhandledExceptionFilter (&handleUnhandled);
        std::signal (SIGABRT, &handleAbort);
        _set_invalid_parameter_handler (&refuseCall);
    }
 #endif
} // namespace
#endif

void writeCrashesTo ([[maybe_unused]] const juce::File& path, [[maybe_unused]] const juce::String& version)
{
#if PHAZITE_WRITES_CRASHES
    if (! open (path))
    {
        juce::Logger::writeToLog ("Phazite couldn't open the file for its crash reports."); // not user text: the log's
        return;
    }

    program = findProgram();
    prepareReport (version, findBuildMark());
    listen();
#endif
}
} // namespace phazite

#if PHAZITE_WRITES_CRASHES && JUCE_WINDOWS
 // The list of what Windows calls as a thread begins (the TLS callbacks of a program's file), of which this is a part between the
 // runtime's own. The linker would leave out what nothing names.
 #pragma section(".CRT$XLB", long, read)                 // not user text: the linker's name for that list
 #pragma comment(linker, "/INCLUDE:_tls_used")           // not user text: what the linker is told
 #pragma comment(linker, "/INCLUDE:phaziteThreadBegins") // not user text: what the linker is told
// not user text: the linker's name for that list
extern "C" __declspec (allocate (".CRT$XLB")) const PIMAGE_TLS_CALLBACK phaziteThreadBegins = &phazite::threadBegins;
#endif
