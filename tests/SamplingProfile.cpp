// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SamplingProfile.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <random>
#include <thread>
#include <unordered_map>
#include <utility>

// Not under AddressSanitizer: a sample copies the top of the other thread's stack while it is held, poisoned zones and
// all, and MSVC's sanitizer checks that copy (its memcpy is intercepted whatever the function's attributes say).
#if JUCE_WINDOWS && defined(_M_X64) && ! defined(__SANITIZE_ADDRESS__)
 #define PHAZITE_SAMPLING_PROFILE 1

 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif

 // Windows' own headers, whose warnings aren't Phazite's.
 #pragma warning(push, 0)
 #include <windows.h>

 #include <dbghelp.h>
 #pragma warning(pop)

 #pragma comment(lib, "dbghelp.lib")
#endif

namespace phazite::test
{
#if PHAZITE_SAMPLING_PROFILE
namespace
{
    constexpr int maxFrames = 32;           // a sample's frames, innermost first: far more than reach a device's process()
    constexpr size_t copyLimit = 64 * 1024; // of the sampled thread's stack, from where it is toward its base
    constexpr size_t copySlack = 64 * 1024; // after the copy, which an unwind that reads past its end reads
    constexpr int maxNameLength = 1024;

    // The symbol at an address, in an inline frame (a context from SymQueryInlineTrace()) or the function itself.
    struct SymbolBuffer
    {
        SymbolBuffer()
        {
            std::memset (bytes, 0, sizeof (bytes));
            get()->SizeOfStruct = sizeof (SYMBOL_INFO);
            get()->MaxNameLen = maxNameLength - 1;
        }

        SYMBOL_INFO* get() noexcept { return reinterpret_cast<SYMBOL_INFO*> (bytes); }

        alignas (SYMBOL_INFO) char bytes[sizeof (SYMBOL_INFO) + maxNameLength];
    };
} // namespace
#endif

struct SamplingProfile::Taker
{
    Taker (int maxSamplesToTake, double microsecondsApart)
        : maxSamples (std::max (0, maxSamplesToTake)),
          apart (microsecondsApart)
    {
#if PHAZITE_SAMPLING_PROFILE
        sampled = OpenThread (THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, GetCurrentThreadId());
        ULONG_PTR low = 0, high = 0;
        GetCurrentThreadStackLimits (&low, &high);
        stackBase = (DWORD64) high;
        frames.assign ((size_t) maxSamples * maxFrames, 0);
        depths.assign ((size_t) maxSamples, 0);
        copy.assign ((copyLimit + copySlack) / sizeof (DWORD64), 0);
#endif
    }

    ~Taker()
    {
        stop();

#if PHAZITE_SAMPLING_PROFILE
        if (sampled != nullptr)
            CloseHandle (sampled);
#endif
    }

    void start()
    {
#if PHAZITE_SAMPLING_PROFILE
        if (sampled != nullptr && ! thread.joinable())
        {
            stopping.store (false);
            thread = std::thread ([this] { run(); });
        }
#endif
    }

    void stop()
    {
        stopping.store (true);

        if (thread.joinable())
            thread.join();
    }

#if PHAZITE_SAMPLING_PROFILE
    void run()
    {
        LARGE_INTEGER frequency, now;
        QueryPerformanceFrequency (&frequency);
        const auto ticksApart = std::max<LONGLONG> (1, (LONGLONG) ((double) frequency.QuadPart * apart / 1.0e6));
        QueryPerformanceCounter (&now);
        auto next = now.QuadPart + ticksApart;

        // Each period moved by up to an eighth either way (a quarter of it in all, the mean kept), so that a block whose
        // length is near the period isn't sampled at the same places in it every time; from a fixed seed, so that runs are
        // alike in kind.
        std::minstd_rand jitter (0x5a3d1u);
        std::uniform_int_distribution<LONGLONG> moved (-ticksApart / 8, ticksApart / 8);

        while (! stopping.load (std::memory_order_relaxed) && taken.load (std::memory_order_relaxed) < maxSamples)
        {
            // A spin, not a sleep: a sleep on Windows lasts a millisecond at best, often far more.
            for (QueryPerformanceCounter (&now); now.QuadPart < next && ! stopping.load (std::memory_order_relaxed);
                 QueryPerformanceCounter (&now))
                YieldProcessor();

            next = std::max (next + ticksApart + moved (jitter), now.QuadPart + ticksApart / 2);
            take();
        }
    }

    // One sample. While the thread is held still nothing here may take a lock it could hold (an allocation, dbghelp, even
    // the function tables' lookup), so only its registers and the top of its stack are copied then; its frames are unwound
    // from the copy once it runs again, every pointer into the stack moved to the copy (the copy's frames are where the
    // unwind looks for what each saved).
    void take()
    {
        CONTEXT context;
        std::memset (&context, 0, sizeof (context));
        context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;

        // SuspendThread() returns before the thread has stopped; GetThreadContext() waits until it has.
        if (SuspendThread (sampled) == (DWORD) -1)
            return;

        size_t size = 0;
        auto marked = false;

        if (GetThreadContext (sampled, &context) != FALSE && context.Rsp != 0 && context.Rsp < stackBase)
        {
            size = (size_t) std::min<DWORD64> (stackBase - context.Rsp, copyLimit) & ~(size_t) 7;
            std::memcpy (copy.data(), reinterpret_cast<const void*> (context.Rsp), size);
            marked = inside.load (std::memory_order_relaxed);
        }

        ResumeThread (sampled);

        if (size == 0)
            return;

        // Every pointer into the stack, in the copy and in the registers, moved to the copy.
        const auto from = context.Rsp, to = context.Rsp + size;
        const auto begin = (DWORD64) copy.data(), end = begin + size;
        const auto moved = [from, to, begin] (DWORD64& value)
        {
            if (value >= from && value < to)
                value = value - from + begin;
        };

        for (size_t i = 0; i < size / sizeof (DWORD64); ++i)
            moved (copy[i]);

        for (auto* reg : { &context.Rax, &context.Rcx, &context.Rdx, &context.Rbx, &context.Rsp, &context.Rbp, &context.Rsi, &context.Rdi,
                           &context.R8, &context.R9, &context.R10, &context.R11, &context.R12, &context.R13, &context.R14, &context.R15 })
            moved (*reg);

        const auto index = (size_t) taken.load (std::memory_order_relaxed);
        auto* out = frames.data() + index * maxFrames;
        auto depth = 0;

        // Each frame's place, then the frame that called it, by the tables the linker made; a function without one is a
        // leaf, whose caller's place is at the top of its stack. Within the copy only.
        while (depth < maxFrames && context.Rip != 0 && context.Rsp >= begin && context.Rsp <= end)
        {
            out[depth++] = context.Rip;

            if (context.Rsp == end)
                break;

            DWORD64 imageBase = 0;

            if (auto* function = RtlLookupFunctionEntry (context.Rip, &imageBase, nullptr))
            {
                void* handlerData = nullptr;
                DWORD64 establisherFrame = 0;
                RtlVirtualUnwind (UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context, &handlerData, &establisherFrame, nullptr);
            }
            else
            {
                context.Rip = *reinterpret_cast<const DWORD64*> (context.Rsp);
                context.Rsp += sizeof (DWORD64);
            }
        }

        depths[index] = (std::uint8_t) depth;

        if (marked)
            markedCount.fetch_add (1, std::memory_order_relaxed);

        taken.store ((int) index + 1, std::memory_order_release);
    }

    HANDLE sampled = nullptr;
    DWORD64 stackBase = 0;
    std::vector<DWORD64> frames, copy;
    std::vector<std::uint8_t> depths;
#endif

    const int maxSamples;
    const double apart;
    std::atomic<bool> stopping { false }, inside { false };
    std::atomic<int> taken { 0 }, markedCount { 0 };
    std::thread thread;
};

bool SamplingProfile::canSample() noexcept
{
#if PHAZITE_SAMPLING_PROFILE
    return true;
#else
    return false;
#endif
}

SamplingProfile::SamplingProfile (int maxSamples, double microsecondsApart)
    : taker (std::make_unique<Taker> (maxSamples, microsecondsApart))
{
}

SamplingProfile::~SamplingProfile() = default;

void SamplingProfile::start()
{
    taker->start();
}

void SamplingProfile::stop()
{
    taker->stop();
}

void SamplingProfile::markInside (bool isInside) noexcept
{
    taker->inside.store (isInside, std::memory_order_relaxed);
}

int SamplingProfile::getSamplesTaken() const noexcept
{
    return taker->taken.load (std::memory_order_acquire);
}

int SamplingProfile::getSamplesMarked() const noexcept
{
    return taker->markedCount.load (std::memory_order_relaxed);
}

SamplingProfile::Result SamplingProfile::resolve ([[maybe_unused]] std::string_view within) const
{
    Result result;
    result.samples = getSamplesTaken();

#if PHAZITE_SAMPLING_PROFILE
    const auto process = GetCurrentProcess();
    SymSetOptions (SymGetOptions() | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
    SymInitialize (process, nullptr, TRUE); // fails where JUCE's stack traces or the stall report did it already, which is as good

    // Each function's name once, by its number.
    std::vector<std::string> names;
    std::unordered_map<std::string, int> numbers;

    const auto numberOf = [&] (const std::string& name)
    {
        const auto [found, isNew] = numbers.try_emplace (name, (int) names.size());

        if (isNew)
            names.push_back (name);

        return found->second;
    };

    // The functions at an address, innermost first: the frames inlined there (dbghelp counts inline contexts on from the
    // innermost that SymQueryInlineTrace() gives), then the function the code is in. With each one's file and line, for
    // the example.
    struct Place
    {
        std::vector<int> functions;
        std::vector<std::string> lines;
    };

    std::unordered_map<DWORD64, Place> places;

    const auto placeOf = [&] (DWORD64 address) -> const Place&
    {
        if (const auto found = places.find (address); found != places.end())
            return found->second;

        Place place;
        SymbolBuffer symbol;
        DWORD64 displacement = 0;

        // The file's name alone: its folder says where the program was built.
        const auto lineOf = [] (BOOL found, const IMAGEHLP_LINE64& line)
        {
            if (found == FALSE)
                return std::string();

            const std::string path (line.FileName);
            return " (" + path.substr (path.find_last_of ("\\/") + 1) + ":" + std::to_string (line.LineNumber) + ")";
        };

        if (const auto inlined = SymAddrIncludeInlineTrace (process, address); inlined > 0)
        {
            DWORD context = 0, frameIndex = 0;

            if (SymQueryInlineTrace (process, address, 0, address, address, &context, &frameIndex) != FALSE)
            {
                for (DWORD i = 0; i < inlined; ++i, ++context)
                {
                    if (SymFromInlineContext (process, address, context, &displacement, symbol.get()) == FALSE)
                        continue;

                    IMAGEHLP_LINE64 line;
                    std::memset (&line, 0, sizeof (line));
                    line.SizeOfStruct = sizeof (line);
                    DWORD lineDisplacement = 0;
                    const auto hasLine = SymGetLineFromInlineContext (process, address, context, 0, &lineDisplacement, &line);
                    place.functions.push_back (numberOf (symbol.get()->Name));
                    place.lines.push_back (std::string (symbol.get()->Name) + " [inlined]" + lineOf (hasLine, line));
                }
            }
        }

        IMAGEHLP_LINE64 line;
        std::memset (&line, 0, sizeof (line));
        line.SizeOfStruct = sizeof (line);
        DWORD lineDisplacement = 0;
        const auto hasLine = SymGetLineFromAddr64 (process, address, &lineDisplacement, &line);

        if (SymFromAddr (process, address, &displacement, symbol.get()) != FALSE)
        {
            place.functions.push_back (numberOf (symbol.get()->Name));
            place.lines.push_back (std::string (symbol.get()->Name) + lineOf (hasLine, line));
        }
        else
        {
            IMAGEHLP_MODULE64 moduleInfo;
            std::memset (&moduleInfo, 0, sizeof (moduleInfo));
            moduleInfo.SizeOfStruct = sizeof (moduleInfo);
            const auto name =
                std::string (SymGetModuleInfo64 (process, address, &moduleInfo) != FALSE ? moduleInfo.ModuleName : "?") + "!?";
            place.functions.push_back (numberOf (name));
            place.lines.push_back (name);
        }

        return places.emplace (address, std::move (place)).first->second;
    };

    std::vector<int> selfs, insides, frameFunctions, counted;
    std::vector<const Place*> framePlaces;

    for (int s = 0; s < result.samples; ++s)
    {
        // A caller's frame is named where its call is, the byte before where it returns to.
        frameFunctions.clear();
        framePlaces.clear();
        const auto* sampleFrames = taker->frames.data() + (size_t) s * maxFrames;

        for (int f = 0; f < (int) taker->depths[(size_t) s]; ++f)
        {
            const auto& place = placeOf (f == 0 ? sampleFrames[f] : sampleFrames[f] - 1);
            framePlaces.push_back (&place);
            frameFunctions.insert (frameFunctions.end(), place.functions.begin(), place.functions.end());
        }

        const auto withinAt =
            std::find_if (frameFunctions.begin(), frameFunctions.end(), [&] (int function) { return names[(size_t) function] == within; });

        if (withinAt == frameFunctions.end())
        {
            ++result.outside;
            continue;
        }

        ++result.inside;
        selfs.resize (names.size(), 0);
        insides.resize (names.size(), 0);
        ++selfs[(size_t) frameFunctions.front()];
        counted.clear();

        for (auto it = frameFunctions.begin(); it <= withinAt; ++it)
        {
            if (std::find (counted.begin(), counted.end(), *it) == counted.end())
            {
                counted.push_back (*it);
                ++insides[(size_t) *it];
            }
        }

        // An example whose innermost frame was inlined, which shows the inline frames named.
        if (result.example.empty() && framePlaces.front()->functions.size() > 1)
            for (const auto* place : framePlaces)
                result.example.insert (result.example.end(), place->lines.begin(), place->lines.end());
    }

    for (size_t function = 0; function < insides.size(); ++function)
        if (insides[function] > 0)
            result.steps.push_back ({ .name = names[function], .self = selfs[function], .inside = insides[function] });

    std::stable_sort (result.steps.begin(), result.steps.end(),
                      [] (const Step& a, const Step& b) { return a.self != b.self ? a.self > b.self : a.inside > b.inside; });
#else
    result.outside = result.samples;
#endif

    return result;
}
} // namespace phazite::test
