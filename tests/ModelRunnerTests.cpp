// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the work on Phazite's downloaded models is done (src/services/ModelRunner.h), with a few words for a model's file: what
// a file holds is the work's own concern (BasicPitchNetworkTests.cpp).
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "services/ModelRunner.h"

#include <juce_cryptography/juce_cryptography.h>

#include <atomic>
#include <memory>
#include <new>
#include <optional>

namespace
{
using phazite::ModelFile;
using phazite::ModelRunner;
using End = ModelRunner::End;

struct ModelOnDisk
{
    phazite::test::TemporaryFolder temp;
    const juce::String words = "what the model learned";
    const ModelFile model = write();

    ModelFile write() const
    {
        const auto file = temp.folder.getChildFile ("model.onnx");
        file.replaceWithText (words);
        return { .file = file, .size = file.getSize(), .sha256 = juce::SHA256 (file).toHexString() };
    }
};

// What a run told as it ended.
struct Ending
{
    std::optional<End> end;
    juce::String error;

    ModelRunner::Finished hear()
    {
        return [this] (End e, const juce::String& why)
        {
            CHECK_FALSE (end.has_value()); // told once
            CHECK (juce::MessageManager::existsAndIsCurrentThread());
            end = e;
            error = why;
        };
    }

    bool wait() const
    {
        return phazite::test::dispatchMessagesUntil ([this] { return end.has_value(); });
    }
};
} // namespace

TEST_CASE ("Work on a model gets what the file holds on the runner's thread, and what came of it is told on the message thread")
{
    const ModelOnDisk disk;
    ModelRunner runner;
    Ending ending;

    struct Seen
    {
        juce::String words;
        bool onMessageThread = true;
    };

    const auto seen = std::make_shared<Seen>();
    const auto run = runner.start (
        disk.model,
        [seen] (ModelRunner::Context& context)
        {
            seen->words = context.file.toString();
            seen->onMessageThread = juce::MessageManager::existsAndIsCurrentThread();
            context.setProgress (0.5);
            return juce::Result::ok();
        },
        ending.hear());
    REQUIRE (ending.wait());
    CHECK (ending.end == End::done);
    CHECK (ending.error == "");
    CHECK (seen->words == disk.words);
    CHECK_FALSE (seen->onMessageThread);
    CHECK (juce::exactlyEqual (run->getProgress(), 0.5));
}

TEST_CASE ("Work on a model that fails tells its own reason, and work that runs out of memory says so")
{
    const ModelOnDisk disk;
    ModelRunner runner;
    Ending failed, starved;
    const auto first =
        runner.start (disk.model, [] (ModelRunner::Context&) { return juce::Result::fail ("a reason of its own"); }, failed.hear());
    const auto second = runner.start (disk.model, [] (ModelRunner::Context&) -> juce::Result { throw std::bad_alloc(); }, starved.hear());
    REQUIRE (failed.wait());
    REQUIRE (starved.wait());
    CHECK (failed.end == End::failed);
    CHECK (failed.error == "a reason of its own");
    CHECK (starved.end == End::failed);
    CHECK (starved.error.contains ("enough memory"));
}

TEST_CASE ("A model's file missing, cut short or changed is refused with what to do")
{
    const ModelOnDisk disk;
    ModelRunner runner;
    Ending ending;
    juce::String said = "Remove the model";

    SUBCASE ("missing")
    {
        disk.model.file.deleteFile();
        said = "Download the model again";
    }

    SUBCASE ("cut short")
    {
        disk.model.file.replaceWithText (disk.words.dropLastCharacters (1));
    }

    SUBCASE ("changed, as long as it was")
    {
        disk.model.file.replaceWithText (disk.words.toUpperCase());
    }

    auto worked = std::make_shared<std::atomic<bool>> (false);
    const auto run = runner.start (
        disk.model,
        [worked] (ModelRunner::Context&)
        {
            *worked = true;
            return juce::Result::ok();
        },
        ending.hear());
    REQUIRE (ending.wait());
    CHECK (ending.end == End::failed);
    INFO (ending.error);
    CHECK (ending.error.contains (said));
    CHECK_FALSE (worked->load());
}

TEST_CASE ("A run cancelled stops between two windows and says so, and one let go of tells nothing")
{
    const ModelOnDisk disk;
    ModelRunner runner;
    const auto working = std::make_shared<std::atomic<bool>> (false);
    const ModelRunner::Work untilStopped = [working] (ModelRunner::Context& context)
    {
        *working = true;

        while (! context.shouldStop())
            juce::Thread::sleep (1);

        return juce::Result::fail ("cut short"); // which no one is told: it was asked to stop
    };

    Ending cancelled, letGo, after;
    const auto run = runner.start (disk.model, untilStopped, cancelled.hear());
    REQUIRE (phazite::test::runTimersUntil ([&working] { return working->load(); }));
    run->cancel();
    REQUIRE (cancelled.wait());
    CHECK (cancelled.end == End::cancelled);
    CHECK (cancelled.error == "");

    *working = false;
    auto second = runner.start (disk.model, untilStopped, letGo.hear());
    REQUIRE (phazite::test::runTimersUntil ([&working] { return working->load(); }));
    second = nullptr;

    // The one after it runs once it is over, so all it would have told has come.
    const auto third = runner.start (disk.model, [] (ModelRunner::Context&) { return juce::Result::ok(); }, after.hear());
    REQUIRE (after.wait());
    CHECK (after.end == End::done);
    CHECK_FALSE (letGo.end.has_value());
}
