// SPDX-License-Identifier: AGPL-3.0-or-later
// Counts what audio threads do that the real-time rules (CLAUDE.md) forbid, for the real-time audit: heap allocations and
// frees, the locks they take, and what else they wait for another thread with. An audio thread is one marked as such
// (ScopedAudioThread: the tests' audio device's), or one of Phazite's own that play audio (devices/core/AudioThreads.h: the
// engine's workers).
//
// Allocations are measured, with each call's stack, in Windows Debug builds (the debug C runtime's allocation hook) and in
// Linux builds with glibc (the test program's own malloc and free, which hand each call on to glibc's); without stacks under
// Linux's AddressSanitizer and ThreadSanitizer (their allocator's hooks). Elsewhere (Windows Release builds, and
// windows-asan, whose allocator the debug hook doesn't see) isAvailable() is false and the counts stay at zero.
//
// Locks are measured, with each place's stack, in Linux builds with glibc and no sanitizer alone, the same way: the test
// program's own pthread_mutex_lock, and the other functions a thread waits for another with, stand in for glibc's and hand
// each call on. Elsewhere countsLocks() is false. AudioThreadMonitor.cpp lists the functions, and the few places where an
// audio thread may lock or wait, each with its reason; docs/realtime-audit.md says what isn't seen.
#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace phazite::test
{
class AudioThreadMonitor
{
public:
    // Whether it counts allocations and frees.
    static bool isAvailable();

    // Whether it keeps each event's stack, which describeCallSites() and ofAssertions() read: in Windows Debug builds and
    // Linux builds with glibc, not under the sanitizers.
    static bool keepsStacks();

    // Whether it counts locks: in Linux builds with glibc, not under the sanitizers, and not on other systems.
    static bool countsLocks();

    // Marks the calling thread as an audio thread while this object exists.
    struct ScopedAudioThread
    {
        ScopedAudioThread();
        ~ScopedAudioThread();
    };

    // Marks the calling thread as one that plays audio while this lives, without counting its allocations: a block of
    // the tests' audio device (TestAudioDevice::process()), on whichever thread plays it.
    struct ScopedAudioBlock
    {
        ScopedAudioBlock() noexcept;
        ~ScopedAudioBlock();
    };

    // Whether the calling thread plays audio: marked as above, in a block of the tests' audio device, or one of Phazite's
    // own (devices/core/AudioThreads.h: the engine's workers). Where the assertion net (TestRunner.cpp) takes a JUCE
    // assertion without a lock or an allocation of its own. Real-time safe.
    static bool isAudioThread() noexcept;

    struct Counts
    {
        int allocations = 0; // including reallocations
        int frees = 0;
        int locks = 0; // locks taken and waits for another thread, the allowed ones too; not a try, which never waits
    };

    // Starts counting from zero. Call while no audio thread is running but the engine's workers, waiting for a block.
    static void reset();
    static Counts getCounts();

    // How many allocations and frees have happened since reset(): the number of the next one, for describeCallSites().
    static int getNumEvents();

    // Where the recorded allocations and frees came from (the first 512 after reset(), from the one numbered firstEvent on),
    // grouped by call stack and most frequent first, e.g. "12 x  phazite::Foo::bar <- phazite::Baz::process <- ...". Those
    // of a JUCE assertion's log are left out (ofAssertions()).
    static juce::StringArray describeCallSites (int framesPerSite = 6, int firstEvent = 0);

    // Of the recorded events from the one numbered firstEvent on, the allocations and frees that JUCE made for an
    // assertion's message (juce::logAssertion(), which builds it as a juce::String before the assertion net hears of it,
    // in Debug builds): the test's fault, which the net reports, not the code's that played. Recorded events only (the
    // first 512 after reset()), and none where no stacks are kept (under the sanitizers).
    static Counts ofAssertions (int firstEvent = 0);

    // A place where audio threads took a lock or waited for another thread since reset().
    struct LockSite
    {
        juce::String call;                // the function called ("pthread_mutex_lock"...), or "futex": a wait in the kernel
        juce::String stack;               // who called it, and who called that, as describeCallSites() writes a stack
        int count = 0;                    // how many times
        int first = 0;                    // how many locks and waits (Counts::locks) came before the first of these
        const char* whyAllowed = nullptr; // the reason, from the table in AudioThreadMonitor.cpp; nullptr where it isn't allowed
    };

    // Those places, the most frequent first, each counted whole however often it comes; past 256 of them the rest are
    // counted together, as one that isn't allowed. A JUCE assertion's are left out, as in describeCallSites().
    static std::vector<LockSite> getLockSites (int framesPerSite = 6);
};
} // namespace phazite::test
