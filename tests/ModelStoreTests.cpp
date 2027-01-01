// SPDX-License-Identifier: AGPL-3.0-or-later
// The models Phazite downloads when asked (src/services/ModelStore.h) and a model's window (src/ui/shell/ModelPanel.h). The
// "models" here are a few bytes in a temporary folder, read through a local file's address, or a stand-in for the web that
// waits; nothing here reaches the internet. What runs a model is ModelRunnerTests.cpp's.
#include "ButtonIntentWalk.h"
#include "PaintCheck.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "services/ModelStore.h"
#include "ui/shell/ModelPanel.h"

#include <juce_cryptography/juce_cryptography.h>

#include <atomic>
#include <memory>

namespace
{
using phazite::ModelInfo;
using phazite::ModelStore;
using phazite::StoredModel;
using State = StoredModel::State;

// A model on a "server" in a temporary folder, and the folder it downloads into.
struct ModelServer
{
    phazite::test::TemporaryFolder temp;
    const juce::File served = write (temp.folder.getChildFile ("server/model.onnx"));
    const juce::File models = temp.folder.getChildFile ("Models");
    phazite::Settings settings;

    static juce::File write (const juce::File& file)
    {
        file.getParentDirectory().createDirectory();
        file.replaceWithText ("a stand-in for a model's bytes");
        return file;
    }

    ModelInfo getInfo() const
    {
        return { .id = "stand-in",
                 .name = "Stand-In",
                 .about = "Does nothing.",
                 .fileName = "model.onnx",
                 .address = juce::URL (served),
                 .page = juce::URL ("https://example.com/stand-in"),
                 .size = served.getSize(),
                 .sha256 = juce::SHA256 (served).toHexString(),
                 .licence = "MIT",
                 .licenceText = "You may.",
                 .notice = "Made by the tests.",
                 .trainingData = "Trained on nothing." };
    }
};

bool waitForDownload (const StoredModel& model)
{
    return phazite::test::runTimersUntil ([&model] { return model.getState() != State::downloading; });
}

// A server that answers, sends one byte and then nothing until the download is cancelled.
struct HeldConnection final : phazite::Download::Connection
{
    explicit HeldConnection (std::atomic<bool>& r)
        : body (r)
    {
    }

    struct Body final : juce::InputStream
    {
        explicit Body (std::atomic<bool>& r)
            : reading (r)
        {
        }

        juce::int64 getTotalLength() override { return -1; }
        bool isExhausted() override { return ended; }
        juce::int64 getPosition() override { return position; }
        bool setPosition (juce::int64) override { return false; }

        int read (void* destination, int wanted) override
        {
            if (wanted <= 0 || ended)
                return 0;

            if (position == 0)
            {
                *static_cast<char*> (destination) = 'a';
                position = 1;
                return 1;
            }

            reading = true;
            cancelled.wait();
            ended = true;
            return 0;
        }

        std::atomic<bool>& reading;
        juce::WaitableEvent cancelled;
        juce::int64 position = 0;
        bool ended = false;
    };

    bool connect() override { return true; }
    int getStatusCode() override { return 200; }
    juce::String getLocation() override { return {}; }
    juce::InputStream& getBody() override { return body; }
    void cancel() override { body.cancelled.signal(); }

    Body body;
};
} // namespace

TEST_CASE ("A model downloads only when asked, checked byte for byte, with its license and notice beside it, and Remove takes "
           "all of it away")
{
    ModelServer server;
    ModelStore store (server.settings, server.models, { server.getInfo() });
    REQUIRE (store.size() == 1);
    auto& model = store[0];
    CHECK (store.find ("stand-in") == &model);
    CHECK (store.find ("another") == nullptr);
    CHECK (model.getState() == State::notInstalled);
    CHECK_FALSE (server.models.exists()); // making it touches nothing

    CHECK (model.download());
    REQUIRE (waitForDownload (model));
    CHECK (model.getError() == "");
    CHECK (model.getState() == State::installed);
    const auto folder = model.getFolder();
    CHECK (folder == server.models.getChildFile ("stand-in"));
    CHECK (model.getFile().file.loadFileAsString() == server.served.loadFileAsString());
    CHECK (folder.getChildFile ("LICENSE.txt").loadFileAsString() == "You may.");
    CHECK (folder.getChildFile ("NOTICE.txt").loadFileAsString() == "Made by the tests.");
    CHECK (folder.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 3);

    // The next time Phazite opens, it is there.
    const ModelStore again (server.settings, server.models, { server.getInfo() });
    CHECK (again[0].getState() == State::installed);

    model.remove();
    CHECK (model.getState() == State::notInstalled);
    CHECK_FALSE (folder.exists());
}

TEST_CASE ("A model of another size or with a byte changed is refused, and nothing of it stays")
{
    ModelServer server;
    auto info = server.getInfo();
    juce::String said;

    SUBCASE ("larger than it should be")
    {
        info.size -= 1;
        said = "larger than Stand-In";
    }

    SUBCASE ("smaller than it should be")
    {
        info.size += 1;
        said = "stopped before it finished";
    }

    SUBCASE ("another SHA-256")
    {
        info.sha256 = juce::SHA256 (juce::MemoryBlock ("other", 5)).toHexString();
        said = "damaged";
    }

    ModelStore store (server.settings, server.models, { info });
    CHECK (store[0].download());
    REQUIRE (waitForDownload (store[0]));
    CHECK (store[0].getState() == State::failed);
    INFO (store[0].getError());
    CHECK (store[0].getError().contains (said));
    CHECK_FALSE (store[0].isInstalled());
    CHECK_FALSE (store[0].getFolder().exists());
}

TEST_CASE ("Cancel stops a model's download and leaves no file")
{
    ModelServer server;
    std::atomic<bool> reading { false };
    auto info = server.getInfo();
    info.address = juce::URL ("https://example.com/model.onnx");
    ModelStore store (server.settings, server.models, { info },
                      [&reading] (const juce::URL&) { return std::make_unique<HeldConnection> (reading); });
    auto& model = store[0];
    CHECK (model.download());
    CHECK_FALSE (model.download()); // it is under way
    REQUIRE (phazite::test::runTimersUntil ([&reading] { return reading.load(); }));

    model.cancel();
    REQUIRE (waitForDownload (model));
    CHECK (model.getState() == State::notInstalled);
    CHECK (model.getError() == "");
    CHECK_FALSE (model.getFolder().exists());
}

TEST_CASE ("A model that must be accepted downloads only once its license is accepted, and another version asks again")
{
    ModelServer server;
    auto info = server.getInfo();
    info.needsAcceptance = true;
    ModelStore store (server.settings, server.models, { info });
    auto& model = store[0];

    CHECK (model.needsAccepting());
    CHECK_FALSE (model.download());
    CHECK (model.getState() == State::notInstalled);
    CHECK_FALSE (server.models.exists());

    model.accept();
    CHECK_FALSE (model.needsAccepting());
    CHECK (model.download());
    REQUIRE (waitForDownload (model));
    CHECK (model.getState() == State::installed);

    const ModelStore again (server.settings, server.models, { info });
    CHECK_FALSE (again[0].needsAccepting());

    auto newer = info;
    newer.sha256 = juce::String::repeatedString ("0", 64);
    const ModelStore next (server.settings, server.models, { newer });
    CHECK (next[0].needsAccepting());
}

TEST_CASE ("Every model in the catalogue is pinned over HTTPS, with its license's text and what it was trained on")
{
    const auto catalogue = ModelStore::getCatalogue();
    REQUIRE_FALSE (catalogue.empty());
    CHECK (catalogue.front().id == phazite::basicPitchModel);

    for (const auto& info : catalogue)
    {
        INFO (info.id);
        CHECK (info.address.toString (false).startsWith ("https://"));
        CHECK (info.address.getFileName() == info.fileName);
        CHECK (info.size > 0);
        CHECK (info.sha256.length() == 64);
        CHECK (info.sha256.containsOnly ("0123456789abcdef"));
        CHECK (info.name.isNotEmpty());
        CHECK (info.about.isNotEmpty());
        CHECK (info.licence.isNotEmpty());
        CHECK (info.licenceText.length() > 100);
        CHECK (info.trainingData.isNotEmpty());
    }

    // Apache-2.0 asks for its NOTICE to go with a copy.
    CHECK (catalogue.front().licenceText.contains ("Apache License"));
    CHECK (catalogue.front().notice.contains ("Spotify AB"));

    // Part of what it learned from is for non-commercial use only, so each user accepts it first (docs/design/ai.md).
    CHECK (catalogue.front().needsAcceptance);
}

TEST_CASE ("A model's window says what it is and under which terms, and its button accepts, downloads and then goes")
{
    ModelServer server;
    auto info = server.getInfo();
    info.needsAcceptance = true;
    ModelStore store (server.settings, server.models, { info });
    auto& model = store[0];
    phazite::ui::ModelPanel panel (model);
    phazite::test::TestWindow window (panel, phazite::ui::ModelPanel::width, phazite::ui::ModelPanel::height);
    phazite::test::checkButtonIntents (panel, "a model's window");

    CHECK (panel.getTitle() == "Stand-In, a Model");
    CHECK (panel.getAbout() == "Does nothing.");
    CHECK (panel.getFacts().contains ("License: MIT."));
    CHECK (panel.getLicenceText().contains ("You may."));
    CHECK (panel.getLicenceText().contains ("Made by the tests."));
    CHECK (panel.getStatus().contains ("Accept the License"));
    CHECK (panel.getActionButton().getButtonText() == "Accept the License");

    phazite::test::Mouse mouse (panel);
    mouse.click (panel.getActionButton().getBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (model.needsAccepting());
    CHECK (model.getState() == State::notInstalled);
    CHECK (panel.getStatus() == "Not downloaded.");
    CHECK (panel.getActionButton().getButtonText() == "Download");
    phazite::test::checkPaints (panel, "a model's window");

    mouse.pause();
    mouse.click (panel.getActionButton().getBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&panel] { return ! panel.getActionButton().isVisible(); }));
    CHECK (model.getState() == State::installed);
    CHECK (panel.getStatus().startsWith ("Downloaded, in "));
    CHECK_FALSE (panel.showsProgress());
}
