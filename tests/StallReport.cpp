// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StallReport.h"
#include "ThreadStacks.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>

namespace phazite::test
{
namespace
{
    static_assert (std::atomic<std::int64_t>::is_always_lock_free);

    std::int64_t getNow()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now().time_since_epoch()).count();
    }
} // namespace

struct StallReport::Watch
{
    explicit Watch (int secondsToAllow)
        : seconds (secondsToAllow)
    {
        mark (nullptr, false);
        thread = std::thread ([this] { run(); });
    }

    ~Watch()
    {
        {
            const std::lock_guard lock (mutex);
            stopping = true;
        }

        wake.notify_all();
        thread.join();
    }

    // What the tests' thread does from now: a test case, or what comes after one (or before the first, with no name).
    void mark (const char* testCase, bool running)
    {
        name.store (testCase, std::memory_order_relaxed);
        isRunning.store (running, std::memory_order_relaxed);
        since.store (getNow(), std::memory_order_relaxed);
        changes.fetch_add (1, std::memory_order_release);
    }

    void run()
    {
        // So many reports of one test case: more than an hour of them with two minutes between.
        constexpr int maxReports = 40;
        int reported = 0;
        auto seen = changes.load (std::memory_order_acquire);
        std::unique_lock lock (mutex);

        while (! stopping)
        {
            wake.wait_for (lock, std::chrono::seconds (1));

            if (const auto now = changes.load (std::memory_order_acquire); now != seen)
            {
                seen = now;
                reported = 0;
            }

            const auto taken = (getNow() - since.load (std::memory_order_relaxed)) / 1000;

            if (stopping || reported >= maxReports || taken < (std::int64_t) seconds * (reported + 1))
                continue;

            ++reported;
            report ((long long) taken);
        }
    }

    void report (long long taken) const
    {
        const auto* testCase = name.load (std::memory_order_relaxed);

        if (testCase == nullptr)
            std::fprintf (stderr, "\nSTALLED: %lld s before the first test case.\n", taken);
        else if (isRunning.load (std::memory_order_relaxed))
            std::fprintf (stderr, "\nSTALLED: the test case \"%s\" has run for %lld s.\n", testCase, taken);
        else
            std::fprintf (stderr, "\nSTALLED: %lld s since the test case \"%s\" ended (between test cases, or as the tests end).\n", taken,
                          testCase);

        if (canWriteStacks())
        {
            std::fprintf (stderr, "  The tests' thread is at:\n");
            std::fflush (stderr); // the stack goes past the C runtime
            testsThread.writeStack();
        }

        std::fflush (stderr);
    }

    const int seconds;
    std::atomic<const char*> name { nullptr };
    std::atomic<bool> isRunning { false };
    std::atomic<std::int64_t> since { 0 };
    std::atomic<int> changes { 0 };

    const WatchedThread testsThread; // the thread the report is made on

    std::mutex mutex;
    std::condition_variable wake;
    bool stopping = false;
    std::thread thread;
};

int StallReport::getSecondsAsked()
{
    return juce::SystemStats::getEnvironmentVariable ("PHAZITE_TEST_STALL_SECONDS", {}).getIntValue();
}

StallReport::StallReport (int seconds)
    : watch (std::make_unique<Watch> (seconds))
{
}

StallReport::~StallReport() = default;

void StallReport::testCaseStarted (const char* name)
{
    watch->mark (name, true);
}

void StallReport::testCaseEnded()
{
    watch->mark (watch->name.load (std::memory_order_relaxed), false);
}
} // namespace phazite::test
