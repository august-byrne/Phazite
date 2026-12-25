// SPDX-License-Identifier: AGPL-3.0-or-later
// The main thread as the song knows it: the one that makes, changes and destroys songs, the message thread in the app. The
// song asks whether it is on it, and has jobs run there, through what the program gives it as it starts: JUCE's message
// thread (services/JuceMainThread.h), or a thread of its own in a program without JUCE's message loop.
#pragma once

#include <functional>

namespace phazite
{
// Functions, not an object with virtual ones: a thread left behind (BackgroundJobs.h: runLeftBehind()) may still ask while the
// program ends, when an object would have gone. Any thread may call both.
struct MainThread
{
    // Whether the calling thread is it.
    bool (*isCurrent)() noexcept = nullptr;

    // Runs a job there later, never at once, after the jobs given before it. False where it can't be run (the program is
    // ending): the job is let go of.
    bool (*run) (std::function<void()> job) = nullptr;
};

// Gives the song its main thread: a constant of the program's, set once as it starts, before it makes a song. None for
// nullptr, as before it is set. Returns the one it had, for a test that gives it another for a while.
const MainThread* setMainThread (const MainThread*) noexcept;

// Runs a job on the main thread, as MainThread::run() says. False without one: the job is let go of.
bool runOnMainThread (std::function<void()> job);

// Whether the calling thread is the main thread; false without one.
bool isMainThread() noexcept;
} // namespace phazite
