// SPDX-License-Identifier: AGPL-3.0-or-later
// A helper's process on Linux (HelperProcess.h): started with posix_spawn, which makes nothing in the child (a child of a
// fork made while another thread held the allocator's lock could wait on it for ever), and held by a process file
// descriptor (a pidfd), which becomes readable as the process ends; a wait polls it with an eventfd that wakes it. The
// process is reaped once, under a lock that every signal to it takes too, so that it is never signalled after its number
// was freed for another process.
#include "HelperProcess.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h> // environ too (GCC and Clang define _GNU_SOURCE for C++, under which it declares it)

// pidfd_open's number on x86-64 and arm64, the architectures Phazite builds for, for C library headers older than Linux
// 5.3's.
#ifndef SYS_pidfd_open
 #define SYS_pidfd_open 434
#endif

namespace phazite::sandbox
{
namespace
{
    using Clock = std::chrono::steady_clock;

    // Where there is no pidfd (a kernel before 5.3, which has no pidfd_open), how often a wait looks whether the process
    // has ended (waitpid() with WNOHANG): nothing else tells it.
    constexpr int fallbackLookMilliseconds = 50;

    // How long a process ended as it is let go of is waited for, to reap it. A process in a kernel wait that can't be
    // interrupted (a plug-in inside a driver's call) ends only once that returns, and the thread that lets the helper go
    // (and through it Phazite's message thread as Phazite quits, which waits for those threads) mustn't wait for that.
    constexpr int reapMilliseconds = 2000;

    int millisecondsUntil (Clock::time_point until)
    {
        constexpr auto most = std::numeric_limits<int>::max();
        const auto left = std::chrono::ceil<std::chrono::milliseconds> (until - Clock::now()).count();

        if (left <= 0)
            return 0;

        return left >= most ? most : static_cast<int> (left);
    }
} // namespace

struct HelperProcess::Native
{
    // What wakes a wait (one wake for one wait); -1 if it couldn't be made: a wait then ends by its time alone. Never
    // inherited by a process this one starts.
    const int wakeFd = ::eventfd (0, EFD_CLOEXEC | EFD_NONBLOCK);

    // Set once by start(): the pidfd (-1 for none) before the pid (0 until then), which is stored last and read first, so
    // that a thread that finds the pid finds the pidfd. Closed only as this goes, once every other thread is done with it.
    std::atomic<int> pidfd { -1 };
    std::atomic<pid_t> pid { 0 };

    // Whether the process has been reaped, after which its pid may be another process's: it and every reap and signal are
    // under this lock.
    std::mutex lock;
    bool reaped = false;

    ~Native()
    {
        // Ended if it still runs, and reaped once it has gone, so that no zombie is left of it; waited for a while at most
        // (reapMilliseconds), after which one that hasn't gone is left, never signalled again.
        if (! hasEnded())
        {
            {
                const std::lock_guard held (lock);

                if (! hasEndedLocked())
                    ::kill (pid.load (std::memory_order_acquire), SIGKILL);
            }

            // Reaped as it goes (waitpid() with WNOHANG, as each wait looks); still there after it, it is left: a zombie
            // once it ends, until this process exits.
            wait (reapMilliseconds, false);
        }

        if (const auto fd = pidfd.load (std::memory_order_acquire); fd >= 0)
            ::close (fd);

        if (wakeFd >= 0)
            ::close (wakeFd);
    }

    // Whether it has ended (or never started), reaping it if it has (lock held).
    bool hasEndedLocked()
    {
        if (reaped)
            return true;

        const auto child = pid.load (std::memory_order_acquire);

        if (child <= 0)
            return true;

        for (;;)
        {
            int status = 0;
            const auto found = ::waitpid (child, &status, WNOHANG);

            if (found == child)
            {
                reaped = true;
                return true;
            }

            if (found == 0)
                return false;

            if (errno == EINTR)
                continue;

            // No such child any more (ECHILD: a SIGCHLD set to be ignored reaps children as they end): taken for reaped,
            // and never signalled again.
            reaped = true;
            return true;
        }
    }

    bool hasEnded()
    {
        const std::lock_guard held (lock);
        return hasEndedLocked();
    }

    void takeWake() const
    {
        std::uint64_t count = 0;

        while (::read (wakeFd, &count, sizeof (count)) < 0 && errno == EINTR)
        {
        }
    }

    // Until it ends, a wake (if wakeable) or the time is up.
    Waited wait (int timeoutMilliseconds, bool wakeable)
    {
        const auto until = Clock::now() + std::chrono::milliseconds (std::max (0, timeoutMilliseconds));
        const auto wakes = wakeable && wakeFd >= 0;

        // A pidfd that says it has ended while waitpid() doesn't find it so (a kernel that tells the end of the process's
        // first thread while others run) is left for the timed looks, rather than polled again at once for ever.
        auto watchesEnd = true;

        for (;;)
        {
            if (hasEnded())
                return Waited::ended;

            const auto endFd = watchesEnd ? pidfd.load (std::memory_order_acquire) : -1;
            const auto left = millisecondsUntil (until);
            const auto slice = endFd >= 0 ? left : std::min (left, fallbackLookMilliseconds);

            pollfd watched[2] {};
            nfds_t count = 0;
            constexpr auto none = std::numeric_limits<nfds_t>::max();
            auto wakeAt = none, endAt = none;

            if (wakes)
            {
                wakeAt = count++;
                watched[wakeAt].fd = wakeFd;
                watched[wakeAt].events = POLLIN;
            }

            if (endFd >= 0)
            {
                endAt = count++;
                watched[endAt].fd = endFd;
                watched[endAt].events = POLLIN;
            }

            const auto ready = ::poll (watched, count, slice); // with nothing to watch, a sleep for the slice

            if (ready < 0)
            {
                if (errno == EINTR)
                    continue;

                return hasEnded() ? Waited::ended : Waited::timedOut; // the poll failed: as the process is now
            }

            if (endAt != none && watched[endAt].revents != 0)
            {
                if (hasEnded())
                    return Waited::ended;

                watchesEnd = false;
            }

            if (wakeAt != none && (watched[wakeAt].revents & POLLIN) != 0)
            {
                takeWake();
                return Waited::woken;
            }

            if (ready == 0 && slice >= left)
                return hasEnded() ? Waited::ended : Waited::timedOut;
        }
    }
};

HelperProcess::HelperProcess()
    : native (std::make_unique<Native>())
{
}

HelperProcess::~HelperProcess() = default;

bool HelperProcess::start (const juce::StringArray& arguments)
{
    if (arguments.isEmpty() || native->pid.load (std::memory_order_acquire) != 0)
        return false;

    // The arguments as exec takes them, made here: the child makes nothing.
    std::vector<std::string> strings;

    for (const auto& argument : arguments)
        strings.push_back (argument.toStdString());

    std::vector<char*> argv;

    for (auto& argument : strings)
        argv.push_back (argument.data());

    argv.push_back (nullptr);

    // What it writes goes nowhere: nothing of Phazite's waits on a pipe that a process the plug-in started could hold open.
    // It inherits what a fork and exec would: its standard input, and each descriptor of this process's that isn't closed
    // on exec (a build with a sanitizer gives it a copy of stderr so: Helper.cpp). This process's environment and working
    // folder.
    posix_spawn_file_actions_t actions;

    if (posix_spawn_file_actions_init (&actions) != 0)
        return false;

    pid_t child = 0;
    const auto started = posix_spawn_file_actions_addopen (&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0) == 0
                         && posix_spawn_file_actions_addopen (&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0) == 0
                         && posix_spawn (&child, argv[0], &actions, nullptr, argv.data(), environ) == 0;
    posix_spawn_file_actions_destroy (&actions);

    if (! started)
        return false;

    // Its pidfd, made while it can't have been reaped (only this reaps it), so that it is this child's whatever it does;
    // none on a kernel without pidfd_open (ENOSYS), and a wait then looks at the time instead. Closed on exec by itself.
    const auto opened = ::syscall (SYS_pidfd_open, child, 0);
    native->pidfd.store (opened >= 0 ? static_cast<int> (opened) : -1, std::memory_order_release);
    native->pid.store (child, std::memory_order_release);
    return true;
}

bool HelperProcess::isRunning()
{
    return native->pid.load (std::memory_order_acquire) != 0 && ! native->hasEnded();
}

HelperProcess::Waited HelperProcess::wait (int timeoutMilliseconds)
{
    return native->wait (timeoutMilliseconds, true);
}

void HelperProcess::wake()
{
    if (native->wakeFd < 0)
        return;

    // A count already at its greatest (EAGAIN) is a wake already waiting: nothing more to do.
    const std::uint64_t one = 1;

    while (::write (native->wakeFd, &one, sizeof (one)) < 0 && errno == EINTR)
    {
    }
}

bool HelperProcess::waitForEnd (int timeoutMilliseconds)
{
    return native->wait (timeoutMilliseconds, false) == Waited::ended;
}

void HelperProcess::kill()
{
    // Not reaped, its pid is still its own (a zombie's at the worst), as the lock keeps it from being reaped meanwhile.
    const std::lock_guard held (native->lock);

    if (! native->hasEndedLocked())
        ::kill (native->pid.load (std::memory_order_acquire), SIGKILL);
}

std::int64_t HelperProcess::getID() const noexcept
{
    return native->pid.load (std::memory_order_acquire);
}

bool HelperProcess::endsWithThisProcess() const
{
    return false; // the helper watches for Phazite to go itself (host/core/Host.h)
}
} // namespace phazite::sandbox
