// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ModelRunner.h"

#include <PhaziteText/services.h>

#include <juce_cryptography/juce_cryptography.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <new>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::services;

namespace
{
    // What the file holds, whole and unchanged since it was downloaded, or why not.
    juce::Result read (const ModelFile& model, juce::MemoryBlock& bytes)
    {
        const auto path = model.file.getFullPathName();

        // By its size first, so that a file of any other isn't read into memory.
        if (model.file.existsAsFile() && model.file.getSize() != model.size)
            return juce::Result::fail (words::models::damagedFile (path));

        if (! model.file.loadFileAsData (bytes))
            return juce::Result::fail (words::models::missingFile (path));

        if (juce::SHA256 (bytes).toHexString() != model.sha256)
            return juce::Result::fail (words::models::damagedFile (path));

        return juce::Result::ok();
    }
} // namespace

//==============================================================================
// What a run shares with its job on the runner's thread.
struct ModelRun::State
{
    std::atomic<bool> stop { false };
    std::atomic<double> progress { 0.0 };
    ModelRunner::Finished finished; // message thread; none once it was told, or no one is to be

    // The job: the model's file read, and the work done with it.
    juce::Result run (const ModelFile& model, const ModelRunner::Work& work, const BackgroundJobs::ShouldStop& runnerStops)
    {
        try
        {
            juce::MemoryBlock bytes;

            if (const auto result = read (model, bytes); result.failed())
                return result;

            ModelRunner::Context context { .file = bytes,
                                           .shouldStop = [this, &runnerStops] { return stop.load() || runnerStops(); },
                                           .setProgress = [this] (double done) { progress = juce::jlimit (0.0, 1.0, done); } };
            return context.shouldStop() ? juce::Result::ok() : work (context);
        }
        catch (const std::bad_alloc&) // most of it the work's own: a model's answers
        {
            return juce::Result::fail (words::models::noMemory);
        }
    }
};

ModelRun::ModelRun (std::shared_ptr<State> shared)
    : state (std::move (shared))
{
}

ModelRun::~ModelRun()
{
    JUCE_ASSERT_MESSAGE_THREAD
    state->finished = nullptr;
    state->stop = true;
}

double ModelRun::getProgress() const noexcept
{
    return state->progress.load();
}

void ModelRun::cancel()
{
    state->stop = true;
}

//==============================================================================
ModelRunner::ModelRunner()
    : jobs ("Phazite models", 1, juce::Thread::Priority::low) // not user text: a thread's name
{
}

ModelRunner::~ModelRunner()
{
    for (const auto& each : runs)
    {
        if (const auto run = each.lock())
        {
            run->finished = nullptr;
            run->stop = true;
        }
    }
}

std::unique_ptr<ModelRun> ModelRunner::start (const ModelFile& file, Work work, Finished finished)
{
    JUCE_ASSERT_MESSAGE_THREAD
    std::erase_if (runs, [] (const std::weak_ptr<ModelRun::State>& each) { return each.expired(); });

    auto state = std::make_shared<ModelRun::State>();
    state->finished = std::move (finished);
    runs.push_back (state);

    jobs.add (
        [state, file, doWork = std::move (work)] (const BackgroundJobs::ShouldStop& runnerStops)
        {
            const auto result = state->stop.load() ? juce::Result::ok() : state->run (file, doWork, runnerStops);
            const auto end = state->stop.load() || runnerStops() ? End::cancelled : result.wasOk() ? End::done : End::failed;

            juce::MessageManager::callAsync (
                [state, end, error = result.getErrorMessage()]
                {
                    // Taken out first: what it does may let the run go.
                    if (const auto tell = std::exchange (state->finished, nullptr))
                        tell (end, end == End::failed ? error : juce::String());
                });
        });

    return std::unique_ptr<ModelRun> (new ModelRun (std::move (state)));
}
} // namespace phazite
