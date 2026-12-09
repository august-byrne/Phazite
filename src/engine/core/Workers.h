// SPDX-License-Identifier: AGPL-3.0-or-later
// The threads that help Phazite's engine play a block: the audio thread hands them a job of tasks, numbered, which it
// and they take in their order, each the next not taken yet, until all are done. A task waits for what it needs itself
// (its strip's inputs, done in tasks before it). The workers spin a moment for the next job, then sleep until it comes;
// the audio thread neither waits on a lock nor allocates, and wakes them without one (std::atomic's wait and notify).
// The workers play at the audio thread's priority, never raising the whole process's: on Windows in MMCSS's Pro Audio
// task, as JUCE's WASAPI thread does; elsewhere as real-time threads. A render's workers (Use::render) are plain threads
// at the normal priority, as the thread that renders is: they play flat out for as long as an export takes, which at
// the audio device's priority would keep the window, the audio device's own thread and other programs' sound waiting.
#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace phazite::engine
{
class Workers
{
public:
    using Task = void (*) (void* context, int index) noexcept;

    Workers();
    ~Workers();

    // What the workers help play: an audio device's blocks, in real time, or a render's, as fast as they come.
    enum class Use
    {
        live,
        render
    };

    // Message thread, while the audio thread runs no job (the engine is stopped, or prepared anew): so many threads in all,
    // the audio thread one of them (1 for none to help it), at the priority of what they help play.
    void setNumThreads (int, Use = Use::live);
    int getNumThreads() const noexcept { return (int) threads.size() + 1; }

    // Audio thread: runs a task for each index from 0 to numTasks - 1, on itself and the workers, and returns once all are
    // done. Real-time safe.
    void run (int numTasks, Task, void* context) noexcept;

    // What a live worker does between jobs (never a render's): it calls the task again for as long as it says it did
    // something, looking for the next job first each time, which always comes first; and once it says it did nothing,
    // spins for the next job and sleeps as it would. Message thread, or nullptr for none, while no worker runs: before they
    // start, or once they are stopped (setNumThreads (1)), as a worker reads the task and its context one after the other.
    using IdleTask = bool (*) (void* context) noexcept;
    void setIdleWork (IdleTask, void* context) noexcept;

    // Audio thread: the workers woken, as a job does, for their idle work. Real-time safe.
    void wake() noexcept;

    // Any thread: a count that moves on as each job is given and as the workers are woken, which idle work that sees it
    // move on stops for, to look for the job first. Real-time safe.
    std::uint32_t getGeneration() const noexcept { return generation.load (std::memory_order_acquire); }

private:
    class Worker;
    std::vector<std::unique_ptr<Worker>> threads;
    Use use = Use::live; // of the threads there are

    // The job, which the audio thread sets before it starts it; and which job it is, how many tasks it has and the next
    // not taken yet, in one value (the job's number in the top 32 bits, then the count, then the index, 16 bits each), so
    // that a thread takes a task of the job it read the count of, or none: read apart, a worker late from the last job
    // could read the next job's count with the last's index, and take a task twice. The generation wakes the workers.
    static constexpr int maximumTasks = 0xffff;
    std::atomic<Task> task { nullptr };
    std::atomic<void*> context { nullptr };
    std::atomic<int> doneTasks { 0 };
    std::atomic<std::uint64_t> next { 0 };
    std::atomic<std::uint32_t> generation { 0 };
    std::atomic<bool> quitting { false };
    std::atomic<IdleTask> idleTask { nullptr };
    std::atomic<void*> idleContext { nullptr };
    static_assert (std::atomic<std::uint64_t>::is_always_lock_free);

    void takeTasks() noexcept;
};
} // namespace phazite::engine
