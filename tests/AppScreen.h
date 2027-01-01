// SPDX-License-Identifier: AGPL-3.0-or-later
// The main window's content built as the app builds it (Main.cpp and MainWindow), without a screen: the services, the
// session, AppShell and the commands, in the app's order, in a TestWindow. For the tests and benchmarks that need the
// whole window (AppShellTests.cpp, Benchmarks.cpp). Nothing in it opens a dialog: the save dialog answers with what it
// suggests, the question about restoring an autosave with no, and an error (a save that failed) fails the test, as a
// message box can't show without a display.
#pragma once

#include "CatalogueTestHelpers.h"
#include "SessionIdle.h"
#include "SoundPackTestHelpers.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "app/AppCommands.h"
#include "app/AppServices.h"
#include "app/ProjectSession.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/internal/ProjectContext.h"
#include "model/versions/VersionsModel.h"
#include "player/engine/internal/EngineContext.h"
#include "services/SoundGenerator.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/ComputerKeyboard.h"
#include "ui/input/KeyDispatcher.h"
#include "ui/mixer/DevicesView.h"
#include "ui/shell/AppShell.h"

#include <optional>
#include <vector>

namespace phazite::test
{
// Members in the order the app makes them, so that they go in the order the app destroys them.
struct AppScreen
{
    // With the audio clips' waveforms a maker makes, as the main window has them, or none (most tests); and Get More
    // Plug-ins' catalogue (CataloguePageTests.cpp), or the one Phazite ships. What it installs goes in the test's folder.
    // And the sound packs' releases, which download through packServer, never the web (the pinned ones' addresses answer
    // nothing until a test gives them a file).
    explicit AppScreen (ui::ClipWaveformMaker* maker = nullptr, std::optional<Catalogue> given = std::nullopt,
                        std::vector<SoundPack::Release> packs = SoundPack::getPinnedReleases())
        : catalogue (given.has_value() ? std::move (*given) : readCatalogueFile (getSourceCatalogueFile())),
          packReleases (std::move (packs)),
          shell (services.engineContext, commands, shortcutKeys, keyboard, gate, session.getContext(), services.settings,
                 services.soundPacks, services.pluginInstalls, services.library, *services.previewer, services.chatSetup, maker)
    {
        // As Main.cpp and MainWindow do.
        addSongCommands (registry, session.getContext(), services.engineContext, progressHost,
                         { .user = {}, .factory = getFactoryPresetsFolder() });
        session.addCommands (registry, progressHost);
        shell.addCommands (registry);
        addSoundGeneratorCommands (registry, services.soundGenerator, session.getContext());
        keyboard.leaveKeysOf (&commands); // as MainWindow does

        session.chooseSaveFile = [] (const juce::File& suggested, std::function<void (const juce::File&)> callback)
        { callback (suggested); };
        session.askToRestore = [] (const juce::File&, bool, std::function<void (bool)> callback) { callback (false); };
        session.onError = [] (const juce::String& title, const juce::String& message)
        { FAIL_CHECK ((title + ": " + message).toStdString()); };
        dispatchPendingMessages();
    }

    ~AppScreen()
    {
        runTimersUntil ([this] { return ! services.library.isIndexing(); });
        checkSessionIdle (session); // every open, save or close the test began is over
    }

    TemporaryFolder temp;

    // What the project's history still writes as the session closes it (VersionsModel.h), done before the folder goes.
    struct VersionsFinished
    {
        ~VersionsFinished() { waitForVersionsFinished(); }
    } versionsFinished;

    Catalogue catalogue;
    PackServer packServer;
    std::vector<SoundPack::Release> packReleases;
    AppServices services { getEngineContext(),
                           { .settingsInMemory = true,
                             .packsFolder = temp.folder.getChildFile ("Packs"),
                             .presetsFolder = temp.folder.getChildFile ("Presets"),
                             .generatedSoundsFolder = temp.folder.getChildFile ("Generated Sounds"),
                             .soundPackReleases = packReleases,
                             .packsOpener = packServer.getOpener(),
                             .packsDiscard = phazite::PluginInstalls::deleteInstead,
                             .modelsFolder = temp.folder.getChildFile ("Models"),
                             .pluginInstalls = { .folder = temp.folder.getChildFile ("Plug-ins"),
                                                 .catalogue = catalogue,
                                                 .discard = phazite::PluginInstalls::deleteInstead },
                             .sharingServer = {} } }; // no song is shared from a test's window
    TestProgressHost progressHost;                    // the main window's part
    CommandRegistry registry;
    ui::CommandBridge commands { registry };
    ui::InputGate gate; // the main window's (ui/input/InputGate.h)
    ui::KeyDispatcher shortcutKeys { commands, phazite::ui::getUsLayout(), &gate };
    ProjectSession session { getEngineContext(), services.recentProjects, temp.folder.getChildFile ("Projects"),
                             temp.folder.getChildFile ("Unsaved") };
    juce::Array<juce::MidiMessage> keyboardSent; // what the computer keyboard played, in order
    ui::ComputerKeyboard keyboard { [this] (const juce::MidiMessage& message) { keyboardSent.add (message); }, phazite::ui::getUsLayout(),
                                    &gate };
    ui::AppShell shell;
    TestWindow window { shell, 1280, 800 };

    // Runs a command that shows a view until a view of a type shows (a view's command hides it where it showed already,
    // the piano roll's say: then it shows it again), and returns it.
    template <typename View>
    View& showView (const juce::String& commandID)
    {
        View* shown = nullptr;

        for (int tries = 0; tries < 2 && shown == nullptr; ++tries)
        {
            REQUIRE (registry.invoke (commandID));
            dispatchPendingMessages();

            for (auto* view : findAll<View> (shell))
                if (view->isShowing())
                    shown = view;
        }

        INFO ("no view shows after " << commandID);
        REQUIRE (shown != nullptr);
        return *shown;
    }

    // One track for each of Phazite's own devices (getOwnDevices()), named after it, with the device on it: an instrument as
    // its instrument, an effect after its effects. The devices, in the order the device list offers them.
    std::vector<DeviceID> addEveryOwnDevice()
    {
        auto& song = *findSong (session.getContext());
        std::vector<DeviceID> added;

        for (const auto& type : getDeviceTypes (session.getContext()))
        {
            if (! type.isBuiltIn)
                continue;

            const auto track = addTrackAtEnd (song, false, nullptr);
            REQUIRE (track.isValid());
            setTrackName (song, track, type.name);
            const auto device = addDeviceTo (song, track, type, nullptr);
            INFO (type.name);
            REQUIRE (device.isValid());
            added.push_back (device);
        }

        dispatchPendingMessages();
        return added;
    }

    // The Devices view, showing a device.
    ui::DevicesView& showInDevicesView (DeviceID device)
    {
        auto* view = findAll<ui::DevicesView> (shell).getFirst();

        if (view == nullptr || ! view->isShowing())
            view = &showView<ui::DevicesView> ("view.devices");

        view->showDevice (device);
        dispatchPendingMessages();
        CHECK (view->getShownBody() != nullptr);
        return *view;
    }
};
} // namespace phazite::test
