// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the models Phazite downloads when asked (services/ModelStore.h) do their work: one piece at a time, on a thread of its
// own, on this computer's processor.
//
// A feature that uses a model gives ModelRunner::start() the model's file and its work, which runs on the runner's thread with
// what the file holds, read and checked: Phazite's own code makes the model of it (services/BasicPitchNetwork.h). The work cuts
// what it has into windows, runs the model on each, and asks between two windows whether to stop. It reads no file of the
// user's, which may be on a drive that doesn't answer: the runner's end waits for it. It owns what it works on and what it
// makes (a std::shared_ptr it shares with whoever started it); what came of it is told on the message thread, where the song
// may be changed. Nothing here throws: whatever fails is a juce::Result with words for the user.
#pragma once

#include "model/base/BackgroundJobs.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <vector>

namespace phazite
{
// A model's file and what it must be: checked each time before the work gets it, so that a file cut short or changed on the
// disk says so instead of failing somewhere inside the model.
struct ModelFile
{
    juce::File file {};
    juce::int64 size = 0;
    juce::String sha256 {}; // in lowercase hexadecimal
};

// One piece of work on a model, from ModelRunner::start(), for as long as whoever started it wants it: gone, it is cancelled
// and tells nothing. Message thread.
class ModelRun
{
public:
    ~ModelRun();

    double getProgress() const noexcept; // from 0 to 1, as the work says
    void cancel();                       // Finished then hears cancelled, unless the work was over

    JUCE_DECLARE_NON_COPYABLE (ModelRun)

private:
    friend class ModelRunner;
    struct State;
    explicit ModelRun (std::shared_ptr<State>);
    const std::shared_ptr<State> state;
};

// The runner's thread, which does one piece of work at a time, in the order they were started, as two models at once would
// take twice the processor from the song that plays. Message thread.
class ModelRunner
{
public:
    // What the work is given, on the runner's thread.
    struct Context
    {
        const juce::MemoryBlock& file;            // what the model's file holds
        std::function<bool()> shouldStop;         // asked between two windows
        std::function<void (double)> setProgress; // from 0 to 1
    };

    using Work = std::function<juce::Result (Context&)>;

    enum class End
    {
        done,
        cancelled,
        failed // the error says why
    };

    using Finished = std::function<void (End, const juce::String& error)>;

    ModelRunner();
    ~ModelRunner(); // cancels what runs or waits, none of which tells anything any more, and waits for its thread

    // Reads the model's file and does the work, then calls `finished`, once, on the message thread, never from inside this.
    [[nodiscard]] std::unique_ptr<ModelRun> start (const ModelFile&, Work, Finished finished);

private:
    std::vector<std::weak_ptr<ModelRun::State>> runs; // those started that may still go on
    BackgroundJobs jobs;                              // last, so that it goes first

    JUCE_DECLARE_NON_COPYABLE (ModelRunner)
};
} // namespace phazite
