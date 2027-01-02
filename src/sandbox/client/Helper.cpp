// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Helper.h"

#include <algorithm>

#if ! JUCE_WINDOWS
 #include <unistd.h>
#endif

// Built with a sanitizer (the linux-asan and linux-tsan presets): GCC says so by these, Clang by __has_feature.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
 #define PHAZITE_SANITIZED 1
#elif defined(__has_feature)
 #if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(undefined_behavior_sanitizer)
  #define PHAZITE_SANITIZED 1
 #endif
#endif

#ifndef PHAZITE_SANITIZED
 #define PHAZITE_SANITIZED 0
#endif

namespace phazite::sandbox
{
namespace
{
    // The pipe's reads and writes wait for as long as it takes: JUCE takes a read that times out for the pipe's loss, and
    // the pipe is quiet while a song plays. How often the watching thread looks at what needs the clock: a block kept too
    // long, which an audio thread tells it without waking it (a wake is a call into the system), and the heartbeat. The
    // process's end wakes it at once.
    constexpr int pipeTimeoutMilliseconds = -1;
    constexpr int lookMilliseconds = 200;
    constexpr double heartbeatMilliseconds = 1000.0; // how often the message thread is asked whether it answers

    // The program's arguments: the pipe it connects to; and, built with a sanitizer on Linux and macOS, a copy of this
    // process's stderr, which it inherits (HelperProcess_linux.cpp passes on what isn't closed on exec) and writes its own
    // to, so that its reports (a race, a leak, undefined behaviour, a bad access) reach the tests' output as the tests' own
    // do (tools/ci-sanitizer-reports.sh). Otherwise its output goes nowhere.
    juce::StringArray getArguments (const juce::File& program, const juce::String& pipeName)
    {
        juce::StringArray arguments { program.getFullPathName(), juce::String ("--") + helperProcessID + ":" + pipeName };

#if PHAZITE_SANITIZED && ! JUCE_WINDOWS
        static const int errors = ::dup (STDERR_FILENO);

        if (errors >= 0)
            arguments.add (juce::String ("--") + helperErrorsID + ":" + juce::String (errors));
#endif

        return arguments;
    }
} // namespace

class Helper::Pipe final : public juce::InterprocessConnection
{
public:
    explicit Pipe (Helper& h)
        : juce::InterprocessConnection (false), // its callbacks on its own thread
          owner (h)
    {
    }

    ~Pipe() override { disconnect(); }

private:
    Helper& owner;

    void connectionMade() override {}
    void connectionLost() override { owner.helperLost(); }
    void messageReceived (const juce::MemoryBlock& message) override { owner.received (message); }
};

class Helper::Watch final : private juce::Thread
{
public:
    explicit Watch (Helper& h)
        : juce::Thread ("Phazite helper watch"),
          owner (h)
    {
        startThread (juce::Thread::Priority::low);
    }

    // Woken from its wait, and waited for, never ended by force, which can leave a lock it held held for ever: the pipe is
    // closed first, which wakes a heartbeat it may be sending (closePipe()).
    ~Watch() override
    {
        signalThreadShouldExit();
        owner.process.wake();
        stopThread (-1);
    }

private:
    Helper& owner;

    void run() override
    {
        auto beatSent = juce::Time::getMillisecondCounterHiRes();

        while (! threadShouldExit())
        {
            // Starting, and not answered in time: it may never have connected to the pipe, which a write waits for. Ended,
            // its loss wakes the write.
            const auto deadline = owner.startDeadline.load();
            const auto now = juce::Time::getMillisecondCounterHiRes();

            if (deadline > 0.0 && now > deadline)
            {
                owner.kill();
            }
            else if (owner.running && looksHung (beatSent))
            {
                owner.endedForHanging = true;
                owner.kill(); // which the wait below tells of at once
            }

            // Until the process ends, this thread is woken to stop, or the time comes to look again (the start's deadline,
            // to the millisecond). Gone: what waits on the pipe is woken too, as a write to a helper that never connected
            // would wait for ever.
            const auto look =
                deadline > 0.0 && now <= deadline ? std::min (juce::roundToInt (deadline - now) + 1, lookMilliseconds) : lookMilliseconds;

            if (owner.process.wait (look) == HelperProcess::Waited::ended)
            {
                owner.helperLost();
                owner.closePipe();
                return;
            }
        }
    }

    // An audio thread told to have kept a block too long; or the message thread not answering the heartbeat, sent a
    // second after it last answered, for as long as it may (its clock started again while a request waits for its own
    // answer, which the message thread may be busy with).
    bool looksHung (double& beatSent)
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();

        if (owner.hung.exchange (false))
            return true;

        {
            const juce::ScopedLock held (owner.lock);

            if (owner.isWaiting (now))
            {
                beatSent = now;
                return false;
            }
        }

        if (owner.heartbeat.load() == 0)
        {
            if (now - beatSent >= heartbeatMilliseconds)
            {
                const auto beat = owner.makeNumber();
                owner.heartbeat = beat;
                beatSent = now;
                owner.postMessage (encode (messages::Heartbeat {}, beat));
            }

            return false;
        }

        return now - beatSent > owner.messageLimit.load();
    }
};

Helper::Helper (const juce::File& programToStart)
    : program (programToStart)
{
}

Helper::~Helper()
{
    if (running)
        post (messages::Quit {});

    running = false;
    lost = true; // no loss told as it goes
    stopWaiting();

    if (! process.waitForEnd (quitLimit.load()))
        process.kill();

    closePipe();
    watch = nullptr;
    pipe = nullptr;
}

void Helper::closePipe()
{
    // What waits on the pipe woken (a read, or a write that waits for the helper to connect, as JUCE's pipe does for one
    // that never connected or has gone), and its thread ended; what is sent after it goes nowhere. The watching thread
    // and the helper's owner may both close it, one after the other.
    const juce::ScopedLock held (pipeLock);

    if (pipe != nullptr)
        pipe->disconnect();
}

bool Helper::start (int timeoutMilliseconds)
{
    if (! program.existsAsFile())
        return false;

    // A pipe of a name no other has, which the helper connects to; the process started, and its watch; none of them once
    // kill() has been called (by one that quits meanwhile: then nothing is left to end).
    // not user text: the pipe's name, which no one reads
    const auto pipeName = "phazite-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64());

    {
        const juce::ScopedLock held (processLock);

        if (stopped)
            return false;

        pipe = std::make_unique<Pipe> (*this);

        if (! pipe->createPipe (pipeName, pipeTimeoutMilliseconds, true) || ! process.start (getArguments (program, pipeName)))
            return false;

        // Until it has answered, a loss isn't told (a start that fails says so itself), and the watching thread ends a
        // helper that doesn't answer in time: one that never connects to the pipe would keep the hello's write waiting for
        // ever.
        running = true;
        lost = true;
        startDeadline = juce::Time::getMillisecondCounterHiRes() + timeoutMilliseconds;
        watch = std::make_unique<Watch> (*this);
    }

    const auto answer = request (messages::Hello { protocolVersion }, timeoutMilliseconds);
    startDeadline = 0.0;

    if (answer.has_value() && answer->version == protocolVersion)
    {
        lost = false; // from now on a loss is told

        if (running)
            return true;
    }

    running = false;
    lost = true;
    process.kill();
    closePipe();
    watch = nullptr; // not under the process's lock, which its thread may wait for (kill())
    return false;
}

std::shared_ptr<Helper::Reply> Helper::sendMessage (std::int64_t number, const juce::MemoryBlock& message, bool holdsOffHang)
{
    auto reply = std::make_shared<Reply>();
    reply->request = number;
    reply->holdsOffHang = holdsOffHang;

    {
        const juce::ScopedLock held (lock);

        if (! running)
        {
            finish (*reply, {});
            return reply;
        }

        std::erase_if (waiting, [] (const auto& wanted) { return wanted.expired(); });
        waiting.push_back (reply);
        startNext (juce::Time::getMillisecondCounterHiRes()); // this one, if none waits before it
    }

    if (! write (message))
    {
        const juce::ScopedLock held (lock);
        finish (*reply, {});
    }

    return reply;
}

void Helper::finish (Reply& reply, const juce::MemoryBlock& message)
{
    if (reply.isDone())
        return;

    reply.reply = message; // read whole as its request's reply (Answer::read())
    reply.done.store (true, std::memory_order_release);
    reply.answered.signal();
}

bool Helper::isHoldingOffHang()
{
    const juce::ScopedLock held (lock);
    return isWaiting (juce::Time::getMillisecondCounterHiRes());
}

bool Helper::isWaiting (double now)
{
    return std::any_of (waiting.begin(), waiting.end(),
                        [now] (const auto& wanted)
                        {
                            const auto reply = wanted.lock();

                            if (reply == nullptr || reply->isDone() || ! reply->holdsOffHang)
                                return false;

                            // For ever, or for its time from when the helper started on it: one it hasn't started on holds
                            // nothing off itself (the one before it does, while it may), so that a hang behind it is still found.
                            const auto limit = reply->holdOffFor.load();
                            const auto started = reply->startedAt.load();
                            return limit < 0 || (started > 0.0 && now < started + limit);
                        });
}

void Helper::startNext (double now)
{
    for (const auto& wanted : waiting)
    {
        if (const auto reply = wanted.lock(); reply != nullptr && ! reply->isDone())
        {
            if (reply->startedAt.load() <= 0.0)
                reply->startedAt.store (now);

            return;
        }
    }
}

bool Helper::postMessage (const juce::MemoryBlock& message)
{
    return running && write (message);
}

bool Helper::write (const juce::MemoryBlock& message)
{
    // One message at a time: JUCE's connection lets several threads write at once, and on Linux and macOS its pipe writes a
    // message longer than the pipe takes at once (4,096 bytes) in parts, so a heartbeat or a value set from another thread
    // could land inside a plug-in's state, after which the helper reads no message right and quits.
    {
        const juce::ScopedLock sending (sendLock);

        if (pipe->sendMessage (message))
            return true;
    }

    // Not written whole: the helper is going, and has closed its end of the pipe before its process has ended, which the
    // watching thread waits for; or it got a part of the message, after which it reads none right. Lost now, and ended if it
    // still runs: a plug-in's load sent to one that was going failed as one that took too long (known bug 213).
    kill();
    return false;
}

void Helper::kill()
{
    // The process, whose end the watching thread then tells of; or none, if it hasn't started yet.
    {
        const juce::ScopedLock held (processLock);
        stopped = true;
    }

    running = false;
    process.kill();
    stopWaiting();
}

void Helper::setHangLimits (int messageThreadMilliseconds, int audioThreadMilliseconds) noexcept
{
    messageLimit = messageThreadMilliseconds;
    audioLimit = audioThreadMilliseconds;
}

void Helper::received (const juce::MemoryBlock& message)
{
    MessageReader reader (message);

    if (reader.hasFailed())
        return;

    // An answer, or a refusal of a request the helper couldn't read whole, which is done then with none (it fails at once).
    if (const auto refused = reader.getType() == MessageType::refused; refused || reader.getType() == MessageType::reply)
    {
        // The heartbeat answered: the message thread is alive.
        if (auto beat = heartbeat.load(); beat != 0 && reader.getRequest() == beat)
        {
            heartbeat.compare_exchange_strong (beat, 0);
            return;
        }

        const juce::ScopedLock held (lock);

        for (const auto& wanted : waiting)
        {
            if (const auto reply = wanted.lock(); reply != nullptr && reply->request == reader.getRequest())
            {
                finish (*reply, refused ? juce::MemoryBlock() : message);
                break;
            }
        }

        std::erase_if (waiting,
                       [] (const auto& wanted)
                       {
                           const auto reply = wanted.lock();
                           return reply == nullptr || reply->isDone();
                       });

        // The helper takes its requests in turn: it starts on the next now.
        startNext (juce::Time::getMillisecondCounterHiRes());
        return; // or one given up on
    }

    // A notice that isn't one of the helper's, or doesn't read whole, is dropped.
    if (onNotice != nullptr)
        if (const auto notice = readHelperNotice (reader))
            onNotice (*notice);
}

void Helper::helperLost()
{
    running = false;
    stopWaiting();

    if (! lost.exchange (true) && onLost != nullptr)
        onLost();
}

void Helper::stopWaiting()
{
    const juce::ScopedLock held (lock);

    for (const auto& wanted : waiting)
        if (const auto reply = wanted.lock())
            finish (*reply, {});

    waiting.clear();
}
} // namespace phazite::sandbox
