// SPDX-License-Identifier: AGPL-3.0-or-later
// The services the app owns and hands to what needs them: what Phazite keeps outside any project (docs/design.md,
// section 24). Made right after the engine context they play on, which outlives them, and gone just before it: after the
// window and the project's session.
#pragma once

#include "player/engine/EngineContext.h"
#include "player/engine/Preview.h"
#include "services/CatalogueInstalls.h"
#include "services/ChatSetup.h"
#include "services/CrashReports.h"
#include "services/Library.h"
#include "services/ListenerNotes.h"
#include "services/ModelRunner.h"
#include "services/ModelStore.h"
#include "services/RecentProjects.h"
#include "services/Settings.h"
#include "services/Sharing.h"
#include "services/SongLinks.h"
#include "services/SoundGenerator.h"
#include "services/SoundPack.h"
#include "services/Updates.h"
#include "services/UsageNumbers.h"

namespace phazite
{
// At namespace scope, not nested in AppServices: GCC refuses a nested struct with default member initialisers as a
// default argument of its enclosing class (CWG 1397).
struct AppServicesOptions
{
    bool settingsInMemory = false;                                 // for tests: nothing is read from or written to Phazite.settings
    juce::File packsFolder = SoundPack::getDefaultPacksFolder();   // where the sound packs are installed
    juce::File presetsFolder = Library::getDefaultPresetsFolder(); // where the user's presets are saved
    juce::File generatedSoundsFolder = SoundGenerator::getDefaultFavoritesFolder(); // where generated sounds made favorites go
    juce::File factoryPresetsFolder = Library::getDefaultFactoryPresetsFolder();    // the presets that come with Phazite
    // The releases of the packs Phazite pins itself, downloaded when the user asks; the catalogue's sound packs
    // (pluginInstalls') follow them.
    std::vector<SoundPack::Release> soundPackReleases = SoundPack::getPinnedReleases();
    Download::Opener packsOpener {};    // for tests: a stand-in for the web that the packs download through (none: the web)
    SoundPack::Discard packsDiscard {}; // for tests: what throws a removed pack away (none: the recycle bin)
    juce::File updatesFolder = Updates::getDefaultDownloadsFolder(); // where an update's installer is downloaded
    Updates::Source updateSource = Updates::getReleases();           // where updates are asked for

    juce::File modelsFolder = ModelStore::getDefaultFolder(); // where the models are downloaded
    Download::Opener modelsOpener {};                         // for tests: a stand-in for the web they download through

    // The catalogue's free plug-ins, installed when the user asks: the list beside the app, and where they go. Its engine is
    // the services' own.
    PluginInstalls::Options pluginInstalls = { .catalogue = readCatalogueFile (getShippedCatalogueFile()) };

    juce::String sharingServer = Sharing::getServerAddress();          // where songs are shared, none until there is one
    juce::File sharedSoundsFolder = Sharing::getDefaultSoundsFolder(); // where their sound is made, until it is sent
    juce::File usageFolder = UsageNumbers::getDefaultFolder();         // where a day's usage numbers are kept, until they are sent there
    juce::File crashFolder = CrashReports::getDefaultFolder(); // where a crash's report is, until the user says whether it goes there
};

struct AppServices
{
    // On the engine context the app makes as it starts (src/app/Main.cpp), or the tests' one.
    explicit AppServices (EngineContext&, AppServicesOptions = {});

    // In this order: each may use those before it. The browser's library indexes Phazite Sounds' folder, keeping what it read
    // of the sounds' files beside the settings (but in tests, whose settings are in memory), and writes its settings until the
    // window that shows it goes; what the previewer plays goes before the engine context.
    EngineContext& engineContext;                       // the engine as the UI reaches it
    std::unique_ptr<juce::PropertiesFile> settingsFile; // Phazite's own (Settings::getFileOptions()), or none in memory
    Settings settings;
    RecentProjects recentProjects;
    SoundPacks soundPacks;         // Phazite's and the catalogue's, downloaded when asked; the model knows their folder
    SoundPack& soundPack;          // Phazite Sounds, the first of them
    PluginInstalls pluginInstalls; // the catalogue's free plug-ins, installed when the user asks
    Updates updates;               // the update check, which asks Phazite's releases only when the user asks or turned it on
    ChatSetup chatSetup;           // the model the AI Assistant talks to, none until the user chooses one
    Sharing sharing;               // the songs shared by links, whose server hears nothing before the user shares one
    SongLinks songLinks;           // those of the open project's song, which the main window tells it of
    ListenerNotes listenerNotes;   // what was written about that song there
    UsageNumbers usageNumbers;     // how Phazite is used, counted and sent to that server only once the user agreed
    CrashReports crashReports;     // where Phazite stopped, if it crashed the last time, sent there only if the user says so
    ModelStore models;             // the models Phazite can download when the user asks
    ModelRunner modelRunner;       // what runs them, on a thread of its own
    Library library;               // what the browser and the plug-in picker show

    SoundGenerator soundGenerator; // the sets of drum sounds made in this run, whose favorites the library stars

    // The library's packs as the list of sound packs grows.
    struct PacksFollower;
    std::unique_ptr<PacksFollower> packsFollower;

    std::unique_ptr<Previewer> previewer; // the browser's

    // The plug-ins the scan found, and those that crashed their helpers as they loaded, kept off, at the next start too:
    // read from the settings into the engine context's plug-in host as the services start, and kept there as they change.
    struct PluginLists;
    std::unique_ptr<PluginLists> pluginLists;

    // The undo history's depth (Settings::undoSteps), for every song made from then on, as the settings keep it and as it
    // changes there.
    struct UndoDepth;
    std::unique_ptr<UndoDepth> undoDepth;

    // Opens the audio device and the MIDI inputs as the settings saved them (or as a first run chooses), with the
    // recordings' options, and keeps them there from then on as they change (player/engine/internal/AudioIO.h): the app's,
    // as it starts. Tests open devices of their own, and their services save none.
    void openAudioDevices();
    struct DeviceSettings;
    std::unique_ptr<DeviceSettings> deviceSettings;

    // Render-ahead as the settings keep it (Settings::renderAhead), set on the engine context now and as it changes there,
    // and off again once the services go: the app's, which openAudioDevices() starts; tests start it themselves, as their
    // engine context is every test's.
    void followRenderAhead();
    struct RenderAheadFollower;
    std::unique_ptr<RenderAheadFollower> renderAheadFollower;
    ~AppServices();

    JUCE_DECLARE_NON_COPYABLE (AppServices)
};
} // namespace phazite
