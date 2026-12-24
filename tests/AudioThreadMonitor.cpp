// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AudioThreadMonitor.h"
#include "devices/core/AudioThreads.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <vector>

// How allocations are seen (AudioThreadMonitor.h):
// - Windows Debug builds: the debug C runtime's allocation hook, with each call's stack;
// - Linux builds with glibc and no sanitizer: the test program's own malloc and free, which stand in for the C library's
//   (an executable's definitions come first for every library it loads) and hand each call on to it, with each call's stack;
// - Linux builds with AddressSanitizer or ThreadSanitizer, whose allocator stands in for the C library's: its hooks, which
//   count without stacks;
// - elsewhere (Windows Release builds, Windows with AddressSanitizer, whose allocator the debug hook doesn't see), nothing.
//
// How locks are seen: in Linux builds with glibc and no sanitizer, as allocations are there, by the test program's own
// pthread_mutex_lock and the other functions at the end of this file. The sanitizers stand in for those functions
// themselves, so their builds count no locks, and nothing here changes what they do.
#if defined(__has_feature)
 #if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
  #define PHAZITE_SANITIZER_BUILD 1
 #endif
#endif
#if ! defined(PHAZITE_SANITIZER_BUILD) && (defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__))
 #define PHAZITE_SANITIZER_BUILD 1
#endif
#ifndef PHAZITE_SANITIZER_BUILD
 #define PHAZITE_SANITIZER_BUILD 0
#endif

#if JUCE_WINDOWS && defined(_DEBUG) && ! PHAZITE_SANITIZER_BUILD
 #define PHAZITE_ALLOCATION_HOOK 1
#else
 #define PHAZITE_ALLOCATION_HOOK 0
#endif

// The test program's own functions stand in for glibc's: malloc's, and those that lock or wait.
#if JUCE_LINUX && defined(__GLIBC__) && ! PHAZITE_SANITIZER_BUILD
 #define PHAZITE_GLIBC_MALLOC 1
#else
 #define PHAZITE_GLIBC_MALLOC 0
#endif

#if JUCE_LINUX && PHAZITE_SANITIZER_BUILD
 #define PHAZITE_SANITIZER_HOOKS 1
#else
 #define PHAZITE_SANITIZER_HOOKS 0
#endif

#define PHAZITE_RECORDS_STACKS (PHAZITE_ALLOCATION_HOOK || PHAZITE_GLIBC_MALLOC)

#if PHAZITE_ALLOCATION_HOOK
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <crtdbg.h>
 #include <windows.h>
 // dbghelp.h needs windows.h first.
 #include <dbghelp.h>
 #pragma comment(lib, "dbghelp.lib")
#endif

#if PHAZITE_GLIBC_MALLOC
 #include <cerrno>
 #include <cstdarg>
 #include <cstdio>
 #include <cstdlib>
 #include <ctime>
 #include <cxxabi.h>
 #include <dlfcn.h>
 #include <execinfo.h>
 #include <linux/futex.h>
 #include <pthread.h>
 #include <semaphore.h>
 #include <string_view>
 #include <sys/syscall.h>
 #include <thread>
 #include <unistd.h>
#endif

#if PHAZITE_SANITIZER_HOOKS
// The sanitizers' hooks for malloc and free, declared as their <sanitizer/allocator_interface.h> does: GCC's packages
// have the function in the sanitizers' libraries, but leave that header out.
extern "C" int __sanitizer_install_malloc_and_free_hooks (void (*mallocHook) (const volatile void*, size_t),
                                                          void (*freeHook) (const volatile void*));
#endif

namespace phazite::test
{
namespace
{
    thread_local bool isMarked = false;   // ScopedAudioThread's
    thread_local int inAudioBlocks = 0;   // ScopedAudioBlock's, which may nest
    std::atomic<bool> counting { false }; // from the first reset() on
    std::atomic<int> numAllocations { 0 }, numFrees { 0 }, numLocks { 0 };

#if PHAZITE_ALLOCATION_HOOK || PHAZITE_GLIBC_MALLOC || PHAZITE_SANITIZER_HOOKS
    // An audio thread: one the test marked (the audio device's), or one of Phazite's own (the engine's workers).
    bool isCountedThread() noexcept
    {
        return isMarked || devices::isOwnAudioThread();
    }
#endif

#if PHAZITE_RECORDS_STACKS
    constexpr int maxRecordedEvents = 512;
    constexpr int maxFrames = 24;

    // The functions under way as something was called, the innermost first, each by the address it goes on from.
    struct Stack
    {
        void* frames[maxFrames];
        unsigned short numFrames;
    };

    struct RecordedEvent
    {
        Stack stack;
        bool isFree;
    };

    RecordedEvent recordedEvents[maxRecordedEvents];
    std::atomic<int> numRecordedEvents { 0 };
#endif

#if PHAZITE_ALLOCATION_HOOK
    // Called by the debug C runtime for every malloc, realloc and free in the process, which includes
    // operator new and juce::HeapBlock. It must not allocate itself: it only counts and copies return
    // addresses into the fixed array above.
    int __cdecl allocationHook (int type, void*, size_t, int blockType, long, const unsigned char*, int)
    {
        if (! isCountedThread() || blockType == _CRT_BLOCK) // _CRT_BLOCK: the C runtime's own bookkeeping
            return TRUE;

        if (type == _HOOK_FREE)
            ++numFrees;
        else
            ++numAllocations;

        if (const auto index = numRecordedEvents.fetch_add (1); index < maxRecordedEvents)
        {
            auto& event = recordedEvents[index];
            event.stack.numFrames = RtlCaptureStackBackTrace (1, maxFrames, event.stack.frames, nullptr);
            event.isFree = type == _HOOK_FREE;
        }

        return TRUE;
    }

    // Sets up the symbol handler once, and keeps it to the end of the run: the first name looked up after setting it up
    // loads the test program's symbols, which in a Debug build takes seconds. JUCE's SystemStats::getStackBacktrace()
    // sets it up the same way, and SymInitialize() fails if it already has: the symbols are there to use all the same.
    bool hasSymbols (HANDLE process)
    {
        static const bool available = [process]
        {
            SymSetOptions (SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
            return SymInitialize (process, nullptr, TRUE) != FALSE || GetLastError() == ERROR_INVALID_PARAMETER;
        }();

        return available;
    }

    juce::String getSymbolName (void* address)
    {
        const auto process = GetCurrentProcess();
        alignas (SYMBOL_INFO) char storage[sizeof (SYMBOL_INFO) + MAX_SYM_NAME];
        auto* symbol = reinterpret_cast<SYMBOL_INFO*> (storage);
        symbol->SizeOfStruct = sizeof (SYMBOL_INFO);
        symbol->MaxNameLen = MAX_SYM_NAME;

        if (DWORD64 displacement = 0; SymFromAddr (process, reinterpret_cast<DWORD64> (address), &displacement, symbol))
            return juce::String (symbol->Name);

        return juce::String::toHexString (reinterpret_cast<juce::pointer_sized_int> (address));
    }

    bool canNameSymbols()
    {
        return hasSymbols (GetCurrentProcess());
    }
#endif

#if PHAZITE_GLIBC_MALLOC
    // On while the calling thread notes a call: what noting does itself is no event (backtrace() can allocate and lock, the
    // first time it loads the unwinder).
    thread_local bool inHook = false;

    // How many threads are noting a call at this moment, which reset() waits for.
    std::atomic<int> numNoting { 0 };

    // Whether a call the calling thread makes now is one to note.
    bool isToBeNoted() noexcept
    {
        return ! inHook && counting.load (std::memory_order_relaxed) && isCountedThread();
    }

    // Lives while the calling thread notes a call. Whoever made the call finds errno as it was.
    class Noting
    {
    public:
        Noting() noexcept
        {
            inHook = true;
            ++numNoting;
        }

        ~Noting()
        {
            --numNoting;
            inHook = false;
            errno = errnoBefore;
        }

        Noting (const Noting&) = delete;
        Noting& operator= (const Noting&) = delete;

        // Not while reset() clears what was noted before: it waits first for every thread that was told yes.
        bool mayWrite() const noexcept { return counting.load(); }

    private:
        const int errnoBefore = errno;
    };

    // The stack of a call of one of the functions at the end of this file, from its caller on: calledFrom is the address the
    // call returns to, and the frames before it are the monitor's own (a stack without that address is kept as it is).
    Stack takeStack (void* calledFrom) noexcept
    {
        void* taken[maxFrames + 8];
        auto* const end = taken + std::max (0, backtrace (taken, maxFrames + 8));
        const auto* const caller = std::find (taken, end, calledFrom);
        const auto* const first = caller != end ? caller : taken;

        Stack stack {};
        stack.numFrames = (unsigned short) std::min ((int) (end - first), maxFrames);
        std::copy (first, first + stack.numFrames, stack.frames);
        return stack;
    }

    void noteAllocation (bool isFree, void* calledFrom) noexcept
    {
        if (! isToBeNoted())
            return;

        const Noting noting;

        if (! noting.mayWrite())
            return;

        if (isFree)
            ++numFrees;
        else
            ++numAllocations;

        if (const auto index = numRecordedEvents.fetch_add (1); index < maxRecordedEvents)
            recordedEvents[index] = { takeStack (calledFrom), isFree };
    }

    // A place where audio threads locked or waited, by its stack. Each is kept once, with how often it came, so that what
    // comes in every block leaves room for what comes once. A thread takes an unused one and writes it; the others read it
    // once it is written.
    struct LockPlace
    {
        enum class State
        {
            unused,
            beingWritten,
            written
        };

        std::atomic<State> state { State::unused };
        const char* call = nullptr; // the function called, by its name, or "futex"
        Stack stack {};
        std::atomic<int> count { 0 };
        int first = 0; // how many locks came before its first
    };

    constexpr int maxLockPlaces = 256;
    LockPlace lockPlaces[maxLockPlaces];
    std::atomic<int> numLocksWithoutPlace { 0 };  // those that came once no place was left
    std::atomic<int> firstLockWithoutPlace { 0 }; // how many locks came before the first of them

    void noteLock (const char* call, void* calledFrom) noexcept
    {
        if (! isToBeNoted())
            return;

        const Noting noting;

        if (! noting.mayWrite())
            return;

        const auto number = numLocks.fetch_add (1);
        const auto stack = takeStack (calledFrom);

        // A place that another thread is writing at this moment is passed over, not waited for: if it is this one, it is kept
        // twice, and getLockSites() makes one of the two.
        for (auto& place : lockPlaces)
        {
            auto state = place.state.load (std::memory_order_acquire);

            if (state == LockPlace::State::unused
                && place.state.compare_exchange_strong (state, LockPlace::State::beingWritten, std::memory_order_acquire))
            {
                place.call = call;
                place.stack = stack;
                place.count = 1;
                place.first = number;
                place.state.store (LockPlace::State::written, std::memory_order_release);
                return;
            }

            if (state == LockPlace::State::written && place.call == call && place.stack.numFrames == stack.numFrames
                && std::equal (stack.frames, stack.frames + stack.numFrames, place.stack.frames))
            {
                ++place.count;
                return;
            }
        }

        if (numLocksWithoutPlace.fetch_add (1) == 0)
            firstLockWithoutPlace = number;
    }

    // One of glibc's functions, which the test program's own of the same name (at the end of this file) hands each call on to.
    // The program's comes first for every library it loads; glibc's is the next of that name, which dlsym() finds. (glibc
    // has it under another name too, __pthread_mutex_lock, but since 2.34 a new program can't link to that.) Locks are taken
    // before main(), and before the program's own objects are made: so these are there from the start (constinit), and one is
    // found at its first call if that comes before the first reset(). Finding one doesn't come back here: dlsym()
    // allocates nothing for a function it finds, and the lock it takes is the loader's, inside glibc.
    template <typename Function>
    struct GlibcFunction
    {
        const char* name;
        const char* version = nullptr; // which to find where glibc has two of the name
        std::atomic<Function*> found { nullptr };

        Function* get() noexcept
        {
            auto* function = found.load (std::memory_order_acquire);

            if (function == nullptr)
            {
                auto* address = version != nullptr ? dlvsym (RTLD_NEXT, name, version) : nullptr;

                if (address == nullptr)
                    address = dlsym (RTLD_NEXT, name);

                if (address == nullptr)
                {
                    std::fprintf (stderr, "AudioThreadMonitor.cpp: no %s in glibc\n", name);
                    std::abort();
                }

                function = reinterpret_cast<Function*> (address);
                found.store (function, std::memory_order_release);
            }

            return function;
        }

        // Notes the call, if it is an audio thread's, by the address it returns to, and hands it on.
        template <typename... Arguments>
        auto noteAndCall (void* calledFrom, Arguments... arguments)
        {
            noteLock (name, calledFrom);
            return get() (arguments...);
        }
    };

    constinit GlibcFunction<int (pthread_mutex_t*)> mutexLock { "pthread_mutex_lock" };
    constinit GlibcFunction<int (pthread_mutex_t*, const timespec*)> mutexTimedLock { "pthread_mutex_timedlock" };
    constinit GlibcFunction<int (pthread_mutex_t*, clockid_t, const timespec*)> mutexClockLock { "pthread_mutex_clocklock" };
    constinit GlibcFunction<int (pthread_rwlock_t*)> readLock { "pthread_rwlock_rdlock" };
    constinit GlibcFunction<int (pthread_rwlock_t*, const timespec*)> readTimedLock { "pthread_rwlock_timedrdlock" };
    constinit GlibcFunction<int (pthread_rwlock_t*, clockid_t, const timespec*)> readClockLock { "pthread_rwlock_clockrdlock" };
    constinit GlibcFunction<int (pthread_rwlock_t*)> writeLock { "pthread_rwlock_wrlock" };
    constinit GlibcFunction<int (pthread_rwlock_t*, const timespec*)> writeTimedLock { "pthread_rwlock_timedwrlock" };
    constinit GlibcFunction<int (pthread_rwlock_t*, clockid_t, const timespec*)> writeClockLock { "pthread_rwlock_clockwrlock" };

    // On x86-64 glibc has each of the next two twice, the older for condition variables as they were before 2.3.2, which
    // dlsym() finds first in a glibc before 2.36; elsewhere it has each once, under another version.
    constinit GlibcFunction<int (pthread_cond_t*, pthread_mutex_t*)> conditionWait { "pthread_cond_wait", "GLIBC_2.3.2" };
    constinit GlibcFunction<int (pthread_cond_t*, pthread_mutex_t*, const timespec*)> conditionTimedWait { "pthread_cond_timedwait",
                                                                                                           "GLIBC_2.3.2" };
    constinit GlibcFunction<int (pthread_cond_t*, pthread_mutex_t*, clockid_t, const timespec*)> conditionClockWait {
        "pthread_cond_clockwait"
    };
    constinit GlibcFunction<int (sem_t*)> semaphoreWait { "sem_wait" };
    constinit GlibcFunction<int (sem_t*, const timespec*)> semaphoreTimedWait { "sem_timedwait" };
    constinit GlibcFunction<int (sem_t*, clockid_t, const timespec*)> semaphoreClockWait { "sem_clockwait" };
    constinit GlibcFunction<int (pthread_t, void**)> threadJoin { "pthread_join" };
    constinit GlibcFunction<long (long, ...)> systemCall { "syscall" };

    template <typename... Functions>
    bool areFound (Functions&... functions) noexcept
    {
        return ((functions.get() != nullptr) && ...);
    }

    // Finds them all.
    bool findGlibcFunctions() noexcept
    {
        return areFound (mutexLock, mutexTimedLock, mutexClockLock, readLock, readTimedLock, readClockLock, writeLock, writeTimedLock,
                         writeClockLock, conditionWait, conditionTimedWait, conditionClockWait, semaphoreWait, semaphoreTimedWait,
                         semaphoreClockWait, threadJoin, systemCall);
    }

    // The name of the function at an address, as backtrace_symbols() gives it ("program(name+0x12) [0x...]"; the test
    // program exports its symbols for it: CMakeLists.txt), demangled.
    juce::String getSymbolName (void* address)
    {
        char** names = backtrace_symbols (&address, 1);

        if (names == nullptr)
            return juce::String::toHexString (reinterpret_cast<juce::pointer_sized_int> (address));

        const juce::String line (names[0]);
        std::free (names);
        auto name = line.fromFirstOccurrenceOf ("(", false, false).upToFirstOccurrenceOf ("+", false, false);

        if (name.isEmpty())
            return line;

        int status = 0;

        if (char* demangled = abi::__cxa_demangle (name.toRawUTF8(), nullptr, nullptr, &status); demangled != nullptr)
        {
            name = juce::String (demangled);
            std::free (demangled);
        }

        return name;
    }

    bool canNameSymbols()
    {
        return true;
    }

    // The same name as the compiler wrote it, which says first what the function is in (a function template's, demangled, says
    // first what it returns); empty for a function without one in the table the loader reads, as those in an unnamed
    // namespace, static ones and lambdas have none.
    std::string_view getMangledName (const void* address)
    {
        Dl_info info {};
        return dladdr (address, &info) != 0 && info.dli_sname != nullptr ? std::string_view (info.dli_sname) : std::string_view();
    }

    // Functions that only say *how* a thread locked or waited, not *who* did: the C++ library's (std::mutex, std::atomic's
    // wait...), juce::CriticalSection's and its scoped locks', and the wait for a helper's answer (sandbox::Bell and
    // BlockChannel::waitForAnswer()).
    bool isLockingFrame (std::string_view mangledName)
    {
        for (const auto* start :
             { "_ZNSt", "_ZNKSt", "_ZSt", "_ZN9__gnu_cxx", "_ZNK4juce15CriticalSection5enterEv", "_ZN4juce17GenericScopedLockI",
               "_ZN4juce19GenericScopedUnlockI", "_ZN7phazite7sandbox4Bell", "_ZN7phazite7sandbox12BlockChannel13waitForAnswerE" })
            if (mangledName.starts_with (start))
                return true;

        return false;
    }

    // The functions of the C++ library's mutexes, which lock through static ones of its headers (__gthread_mutex_lock()...).
    // An unoptimised build calls those, and they have no name in a stack.
    bool isMutexFrame (std::string_view mangledName)
    {
        for (const auto* start : { "_ZNSt5mutex", "_ZNSt11timed_mutex", "_ZNSt15recursive_mutex", "_ZNSt21recursive_timed_mutex",
                                   "_ZNSt22__shared_mutex_pthread", "_ZNSt18shared_timed_mutex" })
            if (mangledName.starts_with (start))
                return true;

        return false;
    }

    // How many functions of a stack, from the innermost on, only say how its thread locked or waited. One without a name is
    // who did (a lambda, say), unless one of the library's mutexes called it.
    int countLockingFrames (const Stack& stack)
    {
        const auto getName = [&stack] (int frame) { return getMangledName (stack.frames[frame]); };
        auto named = 0;

        while (named < stack.numFrames && getName (named).empty())
            ++named;

        auto locking = named < stack.numFrames && isMutexFrame (getName (named)) ? named : 0;

        while (locking < stack.numFrames && isLockingFrame (getName (locking)))
            ++locking;

        return locking;
    }

    // Where an audio thread may lock or wait: what it called, and who called it, by the start of that function's name. Who is
    // the innermost function of the stack but for those that only say how (countLockingFrames()): so a lock that something
    // deeper in JUCE's callback takes is that one's, not the callback's, and isn't allowed with it. What docs/realtime-audit.md
    // accepts, and nothing else, has a line here; a lock in Phazite's own code is a fault to fix.
    struct AllowedLock
    {
        const char* call;
        const char* who;
        const char* why;
    };

    // The reasons, as a report gives them; the findings are docs/realtime-audit.md's.
    constexpr const char* deviceManagersLock = "JUCE's device manager holds a lock of its own through each callback, finding 31";
    constexpr const char* pluginsAnswer = "a track waits for its plug-in's answer, until a deadline, finding 9";
    constexpr const char* workersSleep = "a worker of the engine sleeps until its next job, and no block waits for it";

    // JUCE's callback has three names, and the plug-in's track two: an optimised build may have the first inlined into the
    // next.
    constexpr AllowedLock allowedLocks[] = {
        { "pthread_mutex_lock", "juce::AudioDeviceManager::audioDeviceIOCallbackInt(", deviceManagersLock },
        { "pthread_mutex_lock", "juce::AudioDeviceManager::CallbackHandler::audioDeviceIOCallbackWithContext(", deviceManagersLock },
        { "pthread_mutex_lock", "juce::CallbackMaxSizeEnforcer::audioDeviceIOCallbackWithContext(", deviceManagersLock },
        { "futex", "phazite::engine::Workers::Worker::run(", workersSleep },
        { "futex", "phazite::SandboxedProcessor::collect(", pluginsAnswer },
        { "futex", "phazite::SandboxedProcessor::process(", pluginsAnswer },
    };

    const char* getWhyAllowed (const char* call, const juce::String& who)
    {
        // A virtual function that one of a class's further bases declares may be called through a thunk, with a name of its own.
        const auto name = who.replace ("non-virtual thunk to ", "");

        for (const auto& allowed : allowedLocks)
            if (std::string_view (call) == allowed.call && name.startsWith (allowed.who))
                return allowed.why;

        return nullptr;
    }
#endif

#if PHAZITE_SANITIZER_HOOKS
    void sanitizerMallocHook (const volatile void*, size_t)
    {
        if (counting.load (std::memory_order_relaxed) && isCountedThread())
            ++numAllocations;
    }

    void sanitizerFreeHook (const volatile void*)
    {
        if (counting.load (std::memory_order_relaxed) && isCountedThread())
            ++numFrees;
    }
#endif

#if PHAZITE_RECORDS_STACKS
    // Frames that only say *how* memory was allocated, not *who* asked for it.
    bool isAllocatorFrame (const juce::String& name)
    {
        for (auto* part :
             { "malloc", "realloc", "calloc", "free", "_dbg", "heap_alloc", "operator new", "operator delete", "juce::HeapBlock",
               "juce::ArrayBase", "std::allocator", "std::_", "allocationHook", "noteAllocation", "__gnu_cxx::new_allocator", "backtrace" })
            if (name.contains (part))
                return true;

        return false;
    }

    // Names of functions by their addresses, each looked up once while one lives.
    struct SymbolNames
    {
        const juce::String& get (void* address)
        {
            auto found = names.find (address);

            if (found == names.end())
                found = names.emplace (address, getSymbolName (address)).first;

            return found->second;
        }

        std::map<void*, juce::String> names;
    };

    // The names of a stack's functions as one line, from the frame given on, so many at most.
    juce::String describeStack (const Stack& stack, int firstFrame, int mostFrames, SymbolNames& names)
    {
        juce::StringArray functions;

        for (int f = firstFrame; f < stack.numFrames && functions.size() < mostFrames; ++f)
            functions.add (names.get (stack.frames[f]));

        return functions.joinIntoString (" <- ");
    }

    // Whether an event was JUCE's, making an assertion's message (juce_Logger.cpp: logAssertion()) or, on Linux, asking
    // whether a debugger is there to stop in (jassert's juce_isRunningUnderDebugger(), which reads /proc/self/status into
    // strings each time: 129 allocations an assertion, CI's linux-debug, 2026-11-17).
    bool isOfAssertion (const Stack& stack, SymbolNames& names)
    {
        for (int f = 0; f < stack.numFrames; ++f)
            if (const auto name = names.get (stack.frames[f]);
                name.contains ("juce::logAssertion") || name.contains ("juce_isRunningUnderDebugger"))
                return true;

        return false;
    }
#endif
} // namespace

bool AudioThreadMonitor::isAvailable()
{
    return PHAZITE_ALLOCATION_HOOK != 0 || PHAZITE_GLIBC_MALLOC != 0 || PHAZITE_SANITIZER_HOOKS != 0;
}

bool AudioThreadMonitor::keepsStacks()
{
    return PHAZITE_RECORDS_STACKS != 0;
}

bool AudioThreadMonitor::countsLocks()
{
    return PHAZITE_GLIBC_MALLOC != 0;
}

AudioThreadMonitor::ScopedAudioThread::ScopedAudioThread()
{
    isMarked = true;
}

AudioThreadMonitor::ScopedAudioThread::~ScopedAudioThread()
{
    isMarked = false;
}

AudioThreadMonitor::ScopedAudioBlock::ScopedAudioBlock() noexcept
{
    ++inAudioBlocks;
}

AudioThreadMonitor::ScopedAudioBlock::~ScopedAudioBlock()
{
    --inAudioBlocks;
}

bool AudioThreadMonitor::isAudioThread() noexcept
{
    return isMarked || inAudioBlocks > 0 || devices::isOwnAudioThread();
}

void AudioThreadMonitor::reset()
{
#if PHAZITE_ALLOCATION_HOOK
    static const auto previousHook = _CrtSetAllocHook (allocationHook);
    juce::ignoreUnused (previousHook);
#endif
#if PHAZITE_GLIBC_MALLOC
    // backtrace() loads the unwinder the first time, which allocates, and finding glibc's functions takes the loader's lock:
    // here, not in a counted call.
    static const bool isReady = []
    {
        void* frames[2];
        return findGlibcFunctions() && backtrace (frames, 2) > 0;
    }();
    juce::ignoreUnused (isReady);

    // The engine's workers may be noting that they go to sleep: each has done before what was noted is cleared.
    counting = false;

    while (numNoting.load() > 0)
        std::this_thread::yield();

    for (auto& place : lockPlaces)
        place.state = LockPlace::State::unused;

    numLocksWithoutPlace = 0;
#endif
#if PHAZITE_SANITIZER_HOOKS
    static const auto installed = __sanitizer_install_malloc_and_free_hooks (sanitizerMallocHook, sanitizerFreeHook);
    juce::ignoreUnused (installed);
#endif
#if PHAZITE_RECORDS_STACKS
    numRecordedEvents = 0;
#endif
    numAllocations = 0;
    numFrees = 0;
    numLocks = 0;
    counting = true;
}

AudioThreadMonitor::Counts AudioThreadMonitor::getCounts()
{
    return { numAllocations.load(), numFrees.load(), numLocks.load() };
}

int AudioThreadMonitor::getNumEvents()
{
    return numAllocations.load() + numFrees.load();
}

juce::StringArray AudioThreadMonitor::describeCallSites ([[maybe_unused]] int framesPerSite, [[maybe_unused]] int firstEvent)
{
    juce::StringArray lines;

#if PHAZITE_RECORDS_STACKS
    if (! canNameSymbols())
        return { "(symbols unavailable)" };

    std::map<juce::String, int> sites;
    SymbolNames names;

    for (int i = juce::jmax (0, firstEvent); i < juce::jmin (numRecordedEvents.load(), maxRecordedEvents); ++i)
    {
        const auto& stack = recordedEvents[i].stack;

        if (isOfAssertion (stack, names))
            continue;

        // Past the allocator's own frames, up to whoever called it.
        auto caller = 0;

        while (caller < stack.numFrames && isAllocatorFrame (names.get (stack.frames[caller])))
            ++caller;

        ++sites[describeStack (stack, caller, framesPerSite, names)];
    }

    std::vector<std::pair<int, juce::String>> sorted;

    for (const auto& [site, count] : sites)
        sorted.emplace_back (count, site);

    std::sort (sorted.begin(), sorted.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });

    for (const auto& [count, site] : sorted)
        lines.add (juce::String (count) + " x  " + site);
#endif

    return lines;
}

AudioThreadMonitor::Counts AudioThreadMonitor::ofAssertions ([[maybe_unused]] int firstEvent)
{
    Counts counts;

#if PHAZITE_RECORDS_STACKS
    if (! canNameSymbols())
        return counts;

    SymbolNames names;

    for (int i = juce::jmax (0, firstEvent); i < juce::jmin (numRecordedEvents.load(), maxRecordedEvents); ++i)
        if (const auto& event = recordedEvents[i]; isOfAssertion (event.stack, names))
            ++(event.isFree ? counts.frees : counts.allocations);
#endif

    return counts;
}

std::vector<AudioThreadMonitor::LockSite> AudioThreadMonitor::getLockSites ([[maybe_unused]] int framesPerSite)
{
    std::vector<LockSite> sites;

#if PHAZITE_GLIBC_MALLOC
    SymbolNames names;

    for (const auto& place : lockPlaces)
    {
        if (place.state.load (std::memory_order_acquire) != LockPlace::State::written || isOfAssertion (place.stack, names))
            continue;

        // Past the frames that only say how it locked or waited, up to who did.
        const auto who = countLockingFrames (place.stack);
        LockSite site;
        site.call = place.call;
        site.stack = describeStack (place.stack, who, framesPerSite, names);
        site.count = place.count.load();
        site.first = place.first;

        if (who < place.stack.numFrames)
            site.whyAllowed = getWhyAllowed (place.call, names.get (place.stack.frames[who]));

        // One place, where the same functions called it: from another line of them, or kept twice (noteLock()).
        const auto same = std::find_if (sites.begin(), sites.end(),
                                        [&site] (const LockSite& other)
                                        {
                                            return other.call == site.call && other.stack == site.stack
                                                   && (other.whyAllowed == nullptr) == (site.whyAllowed == nullptr);
                                        });

        if (same == sites.end())
        {
            sites.push_back (site);
        }
        else
        {
            same->count += site.count;
            same->first = std::min (same->first, site.first);
        }
    }

    std::sort (sites.begin(), sites.end(), [] (const LockSite& a, const LockSite& b) { return a.count > b.count; });

    if (const auto others = numLocksWithoutPlace.load(); others > 0)
        sites.push_back ({ .call = "locks and waits",
                           .stack = "(past the " + juce::String (maxLockPlaces) + " places kept)",
                           .count = others,
                           .first = firstLockWithoutPlace.load() });
#endif

    return sites;
}
} // namespace phazite::test

#if PHAZITE_GLIBC_MALLOC
// The test program's malloc and free, which every library it loads calls in place of the C library's (ELF interposition, as
// a replacement allocator's are), each handing the call on to glibc's own (its __libc_ names, which glibc exports for this),
// so that every block is glibc's whichever of them made or frees it. Those not defined here (valloc, reallocarray...) go to
// glibc's straight, uncounted: Phazite's code and JUCE's don't use them.
extern "C"
{
    void* __libc_malloc (size_t);
    void* __libc_calloc (size_t, size_t);
    void* __libc_realloc (void*, size_t);
    void* __libc_memalign (size_t, size_t);
    void __libc_free (void*);

    void* malloc (size_t size) noexcept
    {
        phazite::test::noteAllocation (false, __builtin_return_address (0));
        return __libc_malloc (size);
    }

    void* calloc (size_t count, size_t size) noexcept
    {
        phazite::test::noteAllocation (false, __builtin_return_address (0));
        return __libc_calloc (count, size);
    }

    void* realloc (void* block, size_t size) noexcept
    {
        phazite::test::noteAllocation (false, __builtin_return_address (0));
        return __libc_realloc (block, size);
    }

    void* memalign (size_t, size_t) noexcept; // glibc's, which only its <malloc.h> declares

    void* memalign (size_t alignment, size_t size) noexcept
    {
        phazite::test::noteAllocation (false, __builtin_return_address (0));
        return __libc_memalign (alignment, size);
    }

    void* aligned_alloc (size_t alignment, size_t size) noexcept
    {
        phazite::test::noteAllocation (false, __builtin_return_address (0));
        return __libc_memalign (alignment, size);
    }

    int posix_memalign (void** block, size_t alignment, size_t size) noexcept
    {
        if (alignment == 0 || alignment % sizeof (void*) != 0 || (alignment & (alignment - 1)) != 0)
            return EINVAL;

        phazite::test::noteAllocation (false, __builtin_return_address (0));
        auto* made = __libc_memalign (alignment, size);

        if (made == nullptr && size != 0)
            return ENOMEM;

        *block = made;
        return 0;
    }

    void free (void* block) noexcept
    {
        if (block != nullptr)
            phazite::test::noteAllocation (true, __builtin_return_address (0));

        __libc_free (block);
    }
}

// The test program's functions that lock or wait for another thread, in place of glibc's the same way: every library's
// std::mutex, std::shared_mutex and std::condition_variable, and JUCE's CriticalSection and WaitableEvent, come to them, and so
// does a message posted to the message thread, whose queue has a lock. Each notes the call and hands it on (GlibcFunction).
// A try (pthread_mutex_trylock...) never waits, so it isn't one of them; nor is a wake (pthread_cond_signal, sem_post...).
// Declared as glibc's headers do, with noexcept where those say the function throws nothing: the others are points where a
// thread can be cancelled. The clock ones came with glibc 2.30.
extern "C"
{
    int pthread_mutex_lock (pthread_mutex_t* mutex) noexcept
    {
        return phazite::test::mutexLock.noteAndCall (__builtin_return_address (0), mutex);
    }

    int pthread_mutex_timedlock (pthread_mutex_t* mutex, const timespec* until) noexcept
    {
        return phazite::test::mutexTimedLock.noteAndCall (__builtin_return_address (0), mutex, until);
    }

    int pthread_mutex_clocklock (pthread_mutex_t* mutex, clockid_t clockID, const timespec* until) noexcept
    {
        return phazite::test::mutexClockLock.noteAndCall (__builtin_return_address (0), mutex, clockID, until);
    }

    int pthread_rwlock_rdlock (pthread_rwlock_t* lock) noexcept
    {
        return phazite::test::readLock.noteAndCall (__builtin_return_address (0), lock);
    }

    int pthread_rwlock_timedrdlock (pthread_rwlock_t* lock, const timespec* until) noexcept
    {
        return phazite::test::readTimedLock.noteAndCall (__builtin_return_address (0), lock, until);
    }

    int pthread_rwlock_clockrdlock (pthread_rwlock_t* lock, clockid_t clockID, const timespec* until) noexcept
    {
        return phazite::test::readClockLock.noteAndCall (__builtin_return_address (0), lock, clockID, until);
    }

    int pthread_rwlock_wrlock (pthread_rwlock_t* lock) noexcept
    {
        return phazite::test::writeLock.noteAndCall (__builtin_return_address (0), lock);
    }

    int pthread_rwlock_timedwrlock (pthread_rwlock_t* lock, const timespec* until) noexcept
    {
        return phazite::test::writeTimedLock.noteAndCall (__builtin_return_address (0), lock, until);
    }

    int pthread_rwlock_clockwrlock (pthread_rwlock_t* lock, clockid_t clockID, const timespec* until) noexcept
    {
        return phazite::test::writeClockLock.noteAndCall (__builtin_return_address (0), lock, clockID, until);
    }

    int pthread_cond_wait (pthread_cond_t* condition, pthread_mutex_t* mutex)
    {
        return phazite::test::conditionWait.noteAndCall (__builtin_return_address (0), condition, mutex);
    }

    int pthread_cond_timedwait (pthread_cond_t* condition, pthread_mutex_t* mutex, const timespec* until)
    {
        return phazite::test::conditionTimedWait.noteAndCall (__builtin_return_address (0), condition, mutex, until);
    }

    int pthread_cond_clockwait (pthread_cond_t* condition, pthread_mutex_t* mutex, clockid_t clockID, const timespec* until)
    {
        return phazite::test::conditionClockWait.noteAndCall (__builtin_return_address (0), condition, mutex, clockID, until);
    }

    int sem_wait (sem_t* semaphore)
    {
        return phazite::test::semaphoreWait.noteAndCall (__builtin_return_address (0), semaphore);
    }

    int sem_timedwait (sem_t* semaphore, const timespec* until)
    {
        return phazite::test::semaphoreTimedWait.noteAndCall (__builtin_return_address (0), semaphore, until);
    }

    int sem_clockwait (sem_t* semaphore, clockid_t clockID, const timespec* until)
    {
        return phazite::test::semaphoreClockWait.noteAndCall (__builtin_return_address (0), semaphore, clockID, until);
    }

    int pthread_join (pthread_t thread, void** result)
    {
        return phazite::test::threadJoin.noteAndCall (__builtin_return_address (0), thread, result);
    }

    // A system call made by its number, as the waits of std::atomic, std::counting_semaphore, std::latch and std::future and the
    // helpers' bell (src/sandbox/core/SharedMemory.cpp) are: noted where it waits on a futex. It hands on as many arguments as a
    // system call can have, as glibc's own does, which can't know either how many it was given.
    long syscall (long number, ...) noexcept
    {
        long arguments[6];
        va_list given;
        va_start (given, number);

        for (auto& argument : arguments)
            argument = va_arg (given, long);

        va_end (given);

        if (number == SYS_futex)
            if (const auto operation = (int) arguments[1] & FUTEX_CMD_MASK; operation == FUTEX_WAIT || operation == FUTEX_WAIT_BITSET)
                phazite::test::noteLock ("futex", __builtin_return_address (0));

        return phazite::test::systemCall.get() (number, arguments[0], arguments[1], arguments[2], arguments[3], arguments[4], arguments[5]);
    }
}
#endif
