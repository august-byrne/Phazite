// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's main thread (model/base/MainThread.h), which is JUCE's message thread here as in the app
// (services/JuceMainThread.h).
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/base/MainThread.h"

#include <atomic>
#include <juce_events/juce_events.h>
#include <memory>
#include <string>
#include <thread>

namespace
{
using phazite::isMainThread;
using phazite::runOnMainThread;

// What a job holds: it notes whether it goes on the main thread.
class Held
{
public:
    explicit Held (std::atomic<bool>& note)
        : goneOnMainThread (note)
    {
    }

    ~Held() { goneOnMainThread = isMainThread(); }

private:
    std::atomic<bool>& goneOnMainThread;
};

// No main thread while it lives, as before a program has given one.
class NoMainThread
{
public:
    NoMainThread() = default;
    ~NoMainThread() { phazite::setMainThread (before); }

    NoMainThread (const NoMainThread&) = delete;
    NoMainThread& operator= (const NoMainThread&) = delete;

private:
    const phazite::MainThread* const before = phazite::setMainThread (nullptr);
};
} // namespace

TEST_CASE ("A job given to the main thread runs later, in its turn among JUCE's messages")
{
    std::string order;
    bool onMainThread = false;

    juce::MessageManager::callAsync ([&order] { order += 'a'; });

    CHECK (runOnMainThread (
        [&order, &onMainThread]
        {
            order += 'b';
            onMainThread = isMainThread();
        }));

    juce::MessageManager::callAsync ([&order] { order += 'c'; });
    CHECK (runOnMainThread ([&order] { order += 'd'; }));
    CHECK (isMainThread());
    CHECK (order.empty());

    phazite::test::dispatchPendingMessages();
    CHECK (order == "abcd");
    CHECK (onMainThread);
}

TEST_CASE ("A job given by another thread runs on the main thread, which lets go of what it held")
{
    std::atomic<bool> otherIsMainThread { true }, taken { false }, goneOnMainThread { false };
    bool ranOnMainThread = false;

    std::thread other (
        [&]
        {
            otherIsMainThread = isMainThread();
            taken = runOnMainThread ([held = std::make_shared<Held> (goneOnMainThread), &ranOnMainThread]
                                     { ranOnMainThread = isMainThread(); });
        });

    other.join();
    CHECK_FALSE (otherIsMainThread.load());
    CHECK (taken.load());
    CHECK_FALSE (ranOnMainThread);
    CHECK_FALSE (goneOnMainThread.load());

    CHECK (phazite::test::dispatchMessagesUntil ([&] { return ranOnMainThread && goneOnMainThread.load(); }));
}

TEST_CASE ("Without a main thread no thread is it, and a job is let go of")
{
    bool ran = false;
    const auto held = std::make_shared<int> (0);

    {
        const NoMainThread none;
        CHECK_FALSE (isMainThread());
        CHECK_FALSE (runOnMainThread ([held, &ran] { ran = true; }));
    }

    CHECK (held.use_count() == 1);
    CHECK (isMainThread());

    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (ran);
}
