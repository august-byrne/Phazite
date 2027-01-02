// SPDX-License-Identifier: AGPL-3.0-or-later
// A helper process as Phazite holds it: the program started (HelperProcess.h) with the name of a pipe of Phazite's (JUCE's
// InterprocessConnection), the requests sent to it, each answered within a time limit or not at all, and what it tells
// unasked. A thread of its own watches the process, waiting on its end (JUCE's pipe, on Windows, waits for another to
// connect when the helper goes, rather than saying so): a helper that crashes is lost the moment it goes, and the pipe
// closed, which wakes a write waiting for it to connect. One that hangs is ended (kill()), so that nothing of Phazite's
// waits for it: by the watching thread, which looks at the clock a fifth of a second at a time for it, when it hasn't
// answered as it starts within the time start() gives it, or when its message thread hasn't answered the heartbeat it
// sends each second for a while, but while a request waits for its own answer (a plug-in loading, its state asked or
// given, each for as long as its asker allows); or when an audio thread of its has kept a block too long, which the engine
// tells it without waiting (reportHung()). The pipe's thread delivers the answers and the notices, the watching thread the
// loss; requests may come from any other. JUCE workaround W5 (docs/juce-workarounds.md), for the crashes. Its own process
// and JUCE's InterprocessConnection rather than JUCE's ChildProcessCoordinator, which can't end a helper that hangs: JUCE
// workaround W28 (docs/juce-workarounds.md).
#pragma once

#include "HelperProcess.h"
#include "sandbox/core/Protocol.h"

#include <juce_events/juce_events.h>

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::sandbox
{
template <typename Request>
class Answer;

class Helper final
{
public:
    explicit Helper (const juce::File& program);
    ~Helper(); // asks the helper to quit, and ends it if it doesn't soon

    // Starts the program and checks that it speaks this version; false if it didn't start or answer within the time.
    bool start (int timeoutMilliseconds);

    bool isRunning() const noexcept { return running.load(); }

    // Whether its process has ended, asked of the system now (any thread), rather than as the watching thread last told
    // it: a helper that crashed a moment ago counts as running until that thread has told its loss.
    bool hasProcessEnded() { return ! process.isRunning(); }

    // The helper's process's ID, as Phazite started it (0 before). On Windows it is in a job of Phazite's that ends it as
    // Phazite ends, however that is (not what it starts), from the start; on Linux and macOS it watches for Phazite to go
    // itself (host/core/Host.h).
    std::int64_t getProcessID() const noexcept { return process.getID(); }

    // A number no other request or instance of this helper's has.
    std::int64_t makeNumber() noexcept { return nextRequest++; }

    // A request (Protocol.h) sent under a number of its own, and its answer waited for: its reply, or none if it didn't
    // come within the time, the helper went, or it didn't read whole as that request's reply.
    template <typename Request>
    std::optional<typename Request::Reply> request (const Request&, int timeoutMilliseconds);

    // A request's answer, which comes on the pipe's thread: done once it has come, or once none will (the helper went, or
    // the request couldn't be sent), with its message then (empty for none), which its Answer reads. Its asker keeps it while
    // it waits for it: one let go of is given up on, and an answer that comes after goes nowhere.
    class Reply
    {
    public:
        bool isDone() const noexcept { return done.load (std::memory_order_acquire); }
        bool wait (int timeoutMilliseconds) { return answered.wait ((double) timeoutMilliseconds) && isDone(); }
        const juce::MemoryBlock& getReply() const noexcept { return reply; } // once done

        // From now on the helper is taken for hung if its message thread doesn't answer the heartbeat meanwhile (any thread):
        // what waited for something that may take long (a plug-in's editor made) without giving up on it.
        void stopHoldingOffHang() noexcept { holdsOffHang.store (false); }

        // The same once so many milliseconds have passed from when the helper starts on it (any thread): what may take long,
        // but not for ever (a plug-in given a state that reads a sampler's library), so that a message thread that never comes
        // back from it is still taken for hung, the heartbeat's limit later. The helper takes its requests in turn: it starts
        // on this one as it answers the one before it, or as this is sent when none waits; meanwhile the one it is on holds
        // the hang off, so that several sent at once (states given to several plug-ins in one helper) each have their time.
        void stopHoldingOffHangAfter (int milliseconds) noexcept { holdOffFor.store (juce::jmax (0, milliseconds)); }

    private:
        friend class Helper;
        std::int64_t request = 0;
        std::atomic<bool> holdsOffHang { true };
        std::atomic<int> holdOffFor { -1 };    // for how long from its start it holds it off, in milliseconds; -1: for ever
        std::atomic<double> startedAt { 0.0 }; // when the helper started on it (getMillisecondCounterHiRes()); 0: not yet
        juce::WaitableEvent answered { true }; // stays signalled once it is
        juce::MemoryBlock reply;
        std::atomic<bool> done { false };
    };

    // A request sent without waiting for its answer, from any thread but the pipe's: while its reply is kept and not done,
    // the helper isn't taken for hung for not answering the heartbeat, as for request(), unless it doesn't hold that off
    // (a channel for another rate, which the helper makes at once: known bug 166).
    template <typename Request>
    Answer<Request> send (const Request&, bool holdsOffHang = true);

    // For the tests: a request's bytes sent as they are, under the number they carry (one cut short, which the helper
    // refuses), its answer as send()'s.
    template <typename Request>
    Answer<Request> sendBytes (std::int64_t number, const juce::MemoryBlock&);

    // A message that wants no answer: a notice, or a request whose answer nothing waits for.
    template <typename Message>
    bool post (const Message&);

    // Ends the helper at once, as a hang asks, and keeps it from starting if start() hasn't started it yet (from any thread
    // but the pipe's: one that quits may end it while another starts it).
    void kill();

    // How long a helper asked to quit, as this goes, has before it is ended (a second; longer in a test that holds a
    // helper's ending).
    static constexpr int quitMilliseconds = 1000;
    void setQuitMilliseconds (int milliseconds) noexcept { quitLimit = milliseconds; }

    // How long its message thread may go without answering the heartbeat, and an audio thread of its keep a block,
    // before it is taken for hung and ended (shorter in the tests); and a block kept that long, told from any thread, the
    // audio thread's included (it waits for nothing).
    static constexpr int messageHangMilliseconds = 10000, audioHangMilliseconds = 5000;
    void setHangLimits (int messageThreadMilliseconds, int audioThreadMilliseconds) noexcept;
    int getAudioHangMilliseconds() const noexcept { return audioLimit.load (std::memory_order_relaxed); }
    void reportHung() noexcept { hung.store (true, std::memory_order_relaxed); }
    bool wasEndedForHanging() const noexcept { return endedForHanging.load(); }

    // Whether a request that may take long holds the message thread's hang off now (one of its plug-ins takes its settings),
    // behind which everything else waits that the message thread is to do. It takes a lock: no audio thread asks.
    bool isHoldingOffHang();

    // What the helper tells unasked (on the pipe's thread), and its loss (a crash, or kill()), once (on the watching
    // thread): set before start().
    std::function<void (const HelperNotice&)> onNotice;
    std::function<void()> onLost;

    Helper (const Helper&) = delete;
    Helper& operator= (const Helper&) = delete;

private:
    class Pipe;
    class Watch;

    const juce::File program;
    HelperProcess process; // which any thread may use at once (HelperProcess.h)
    std::unique_ptr<Pipe> pipe;
    std::unique_ptr<Watch> watch; // stopped before the process and the pipe go
    std::atomic<bool> running { false }, lost { false }, hung { false }, endedForHanging { false };
    bool stopped = false; // kill() called: it doesn't start (processLock held)
    std::atomic<int> quitLimit { quitMilliseconds };
    std::atomic<std::int64_t> nextRequest { 1 };
    std::atomic<int> messageLimit { messageHangMilliseconds }, audioLimit { audioHangMilliseconds };
    std::atomic<std::int64_t> heartbeat { 0 }; // the heartbeat's request not answered yet, or 0
    std::atomic<double> startDeadline { 0.0 }; // while it starts: when it must have answered (getMillisecondCounterHiRes())
    juce::CriticalSection lock, pipeLock;
    juce::CriticalSection sendLock;            // held while a message is written to the pipe, by whichever thread sends it
    std::vector<std::weak_ptr<Reply>> waiting; // the requests whose answers are still wanted (those let go of are pruned)

    bool isWaiting (double now);                    // for an answer still wanted that holds off the hang now (lock held)
    void startNext (double now);                    // the first request still waiting started on now, if it isn't (lock held)
    void finish (Reply&, const juce::MemoryBlock&); // done, with the reply (lock held)

    // Held while the process starts and while kill() keeps it from starting (stopped), so that a kill() from another thread
    // either comes before the start, which then doesn't start it, or after it, and ends what it started.
    juce::CriticalSection processLock;

    std::shared_ptr<Reply> sendMessage (std::int64_t number, const juce::MemoryBlock&, bool holdsOffHang);
    bool postMessage (const juce::MemoryBlock&);
    bool write (const juce::MemoryBlock&); // into the pipe, whole, one thread at a time; or the helper is lost (kill())
    void received (const juce::MemoryBlock&);
    void helperLost();
    void closePipe(); // as the helper is lost, and before the watching thread is stopped
    void stopWaiting();
};

// A request's answer as its asker keeps it (Helper::send()): the answer to come (Helper::Reply, through ->), read only as
// that request's reply (read()), so that reading it as another request's doesn't compile.
template <typename Request>
class Answer
{
public:
    Answer() = default;
    Answer (std::nullptr_t) noexcept {}

    explicit Answer (std::shared_ptr<Helper::Reply> toCome) noexcept
        : reply (std::move (toCome))
    {
    }

    Helper::Reply* operator->() const noexcept { return reply.get(); }
    bool operator== (std::nullptr_t) const noexcept { return reply == nullptr; }

    // The answer to come, whatever it answers (what keeps a state or a program given holding off the helper's hang).
    const std::shared_ptr<Helper::Reply>& getPending() const noexcept { return reply; }

    // Its reply, once done: none if none came (the helper went, or it was given up on) or it didn't read whole.
    std::optional<typename Request::Reply> read() const
    {
        if (reply == nullptr || ! reply->isDone() || reply->getReply().isEmpty())
            return {};

        return decode<typename Request::Reply> (reply->getReply());
    }

private:
    std::shared_ptr<Helper::Reply> reply;
};

template <typename Request>
std::optional<typename Request::Reply> Helper::request (const Request& asked, int timeoutMilliseconds)
{
    const auto answer = send (asked);

    if (! answer->wait (timeoutMilliseconds) || ! running)
        return {};

    return answer.read();
}

template <typename Request>
Answer<Request> Helper::send (const Request& asked, bool holdsOffHang)
{
    const auto number = makeNumber();
    return Answer<Request> (sendMessage (number, encode (asked, number), holdsOffHang));
}

template <typename Request>
Answer<Request> Helper::sendBytes (std::int64_t number, const juce::MemoryBlock& bytes)
{
    return Answer<Request> (sendMessage (number, bytes, true));
}

template <typename Message>
bool Helper::post (const Message& message)
{
    if constexpr (isRequest<Message>)
        return postMessage (encode (message, makeNumber())); // its answer goes nowhere
    else
        return postMessage (encode (message));
}
} // namespace phazite::sandbox
