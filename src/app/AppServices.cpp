// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AppServices.h"
#include "devices/core/OutsideXml.h"
#include "player/engine/internal/AudioIO.h"
#include "player/engine/internal/EngineContext.h"
#include "player/engine/internal/Preview.h"
#include "player/plugins/internal/PluginHost.h"
#include "song/base/Numbers.h"
#include "song/base/RealPath.h"
#include "song/base/Song.h"
#include "song/devices/SamplerInstrumentModel.h"
#include "song/versions/VersionsModel.h"

namespace phazite
{
namespace
{
    // The installs' options, on the services' engine, whose plug-in list what they install joins; their folders spelled as the
    // file system does, as every folder the services take (song/base/RealPath.h).
    PluginInstalls::Options withEngine (PluginInstalls::Options options, EngineContext& engine)
    {
        options.engine = &engine;
        options.folder = getRealPath (options.folder);

        if (options.workFolder != juce::File())
            options.workFolder = getRealPath (options.workFolder);

        return options;
    }

    // Where the API keys are kept: the system's store, or in memory with the settings (the tests, a smoke test).
    std::unique_ptr<SecretStore> makeSecretStore (bool inMemory)
    {
        if (inMemory)
            return std::make_unique<MemorySecretStore>();

        return SecretStore::makeForSystem (Settings::getFolder());
    }
} // namespace

struct AppServices::PluginLists final : private juce::ChangeListener
{
    PluginLists (PluginHost& h, Settings& s, Library& l)
        : host (h),
          known (h.getKnownPlugins()),
          settings (s),
          library (l)
    {
        if (const auto xml = devices::parseOutsideXml (settings.get (Settings::knownPlugins)))
            known.recreateFromXml (*xml);

        host.setCrashedWhileLoading (settings.get (Settings::pluginsCrashedLoading));
        known.addChangeListener (this);
        host.addChangeListener (this);
    }

    ~PluginLists() override
    {
        known.removeChangeListener (this);
        host.removeChangeListener (this);
    }

    PluginHost& host;
    juce::KnownPluginList& known;
    Settings& settings;
    Library& library;

    void changeListenerCallback (juce::ChangeBroadcaster* changed) override
    {
        if (changed == &known)
        {
            if (const auto xml = known.createXml())
                settings.set (Settings::knownPlugins, xml->toString (juce::XmlElement::TextFormat().withoutHeader().singleLine()));

            library.noteDevicesChanged(); // what lists the devices lists them again: the browser, search
        }
        else if (const auto crashed = host.getCrashedWhileLoading(); crashed != settings.get (Settings::pluginsCrashedLoading))
        {
            settings.set (Settings::pluginsCrashedLoading, crashed);
        }
    }
};

struct AppServices::DeviceSettings final : private juce::ChangeListener
{
    DeviceSettings (AudioIO& a, Settings& s)
        : audio (a),
          settings (s)
    {
        AudioIO::Saved saved;
        saved.audioSetup = devices::parseOutsideXml (settings.get (Settings::audioSetup));
        saved.midiInputsOff = settings.get (Settings::midiInputsOff);
        saved.overdub = settings.get (Settings::recordOverdub);
        saved.recordQuantize = settings.get (Settings::recordQuantize);
        saved.countIn = settings.get (Settings::recordCountIn);
        saved.preRoll = settings.get (Settings::recordPreRoll);
        saved.recordingCorrection = settings.get (Settings::recordingCorrection);
        audio.open (saved);
        save(); // a first run's choice
        audio.addChangeListener (this);
    }

    ~DeviceSettings() override { audio.removeChangeListener (this); }

    AudioIO& audio;
    Settings& settings;

    void save()
    {
        const auto saved = audio.getSaved();
        settings.set (Settings::audioSetup, saved.audioSetup != nullptr
                                                ? saved.audioSetup->toString (juce::XmlElement::TextFormat().singleLine())
                                                : juce::String());
        settings.set (Settings::midiInputsOff, saved.midiInputsOff);
        settings.set (Settings::recordOverdub, saved.overdub);
        settings.set (Settings::recordQuantize, saved.recordQuantize);
        settings.set (Settings::recordCountIn, saved.countIn);
        settings.set (Settings::recordPreRoll, saved.preRoll);
        settings.set (Settings::recordingCorrection, saved.recordingCorrection);
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override { save(); }
};

struct AppServices::UndoDepth final : private Settings::Listener
{
    explicit UndoDepth (Settings& s)
        : settings (s)
    {
        apply();
        settings.addListener (this);
    }

    ~UndoDepth() override { settings.removeListener (this); }

    Settings& settings;

    void apply() { Song::setUndoSteps (roundToNearestInt (settings.get (Settings::undoSteps))); }

    void settingChanged (const juce::String& key) override
    {
        if (key == Settings::undoSteps.key)
            apply();
    }
};

struct AppServices::RenderAheadFollower final : private Settings::Listener
{
    RenderAheadFollower (Settings& s, EngineContext& e)
        : settings (s),
          engine (e)
    {
        apply();
        settings.addListener (this);
    }

    ~RenderAheadFollower() override
    {
        settings.removeListener (this);
        engine.setRenderAhead (false);
    }

    Settings& settings;
    EngineContext& engine;

    void apply() { engine.setRenderAhead (settings.get (Settings::renderAhead)); }

    void settingChanged (const juce::String& key) override
    {
        if (key == Settings::renderAhead.key)
            apply();
    }
};

struct AppServices::PacksFollower final : private SoundPacks::Listener
{
    PacksFollower (SoundPacks& p, Library& l)
        : packs (p),
          library (l)
    {
        packs.addListener (this);
    }

    ~PacksFollower() override { packs.removeListener (this); }

    void soundPackAdded (SoundPack&) override { library.setPacks (packs.getOtherFolders()); }

    SoundPacks& packs;
    Library& library;
};

namespace
{
    // The releases of the packs Phazite pins itself, then the catalogue's sound packs'.
    std::vector<SoundPack::Release> withCatalogue (std::vector<SoundPack::Release> releases, const Catalogue& catalogue)
    {
        for (auto& release : SoundPacks::getCatalogueReleases (catalogue))
            releases.push_back (std::move (release));

        return releases;
    }
} // namespace

AppServices::AppServices (EngineContext& context, AppServicesOptions options)
    : engineContext (context),
      settingsFile (options.settingsInMemory ? nullptr : std::make_unique<juce::PropertiesFile> (Settings::getFileOptions())),
      settings (settingsFile.get()),
      recentProjects (settings),
      soundPacks (getRealPath (options.packsFolder),
                  withCatalogue (std::move (options.soundPackReleases), options.pluginInstalls.catalogue), std::move (options.packsOpener),
                  std::move (options.packsDiscard)),
      soundPack (soundPacks.getPhaziteSounds()),
      pluginInstalls (withEngine (std::move (options.pluginInstalls), context)),
      updates (settings, getRealPath (options.updatesFolder), options.updateSource),
      chatSetup (settings, makeSecretStore (options.settingsInMemory)),
      sharing ({ .server = options.sharingServer,
                 .keyFile = options.settingsInMemory ? juce::File() : Settings::getFolder().getChildFile ("Sharing key.txt"),
                 .soundsFolder = getRealPath (options.sharedSoundsFolder) }),
      songLinks (sharing),
      listenerNotes (sharing, songLinks),
      usageNumbers (settings, { .server = options.sharingServer, .folder = getRealPath (options.usageFolder) }),
      crashReports ({ .server = options.sharingServer, .folder = getRealPath (options.crashFolder) }),
      models (settings, getRealPath (options.modelsFolder), ModelStore::getCatalogue(), options.modelsOpener),
      library (engineContext, settings, soundPack.getFolder(), getRealPath (options.presetsFolder),
               getRealPath (options.factoryPresetsFolder),
               options.settingsInMemory ? juce::File() : Settings::getFolder().getChildFile ("Library facts.txt"), nullptr,
               soundPacks.getOtherFolders()),
      soundGenerator (settings, library, getRealPath (options.generatedSoundsFolder)),
      packsFollower (std::make_unique<PacksFollower> (soundPacks, library)),
      previewer (createPreviewer (engineContext))
{
    // Plug-ins in helper processes: the scan's list, and those that crashed as they loaded kept off.
    pluginLists = std::make_unique<PluginLists> (getPluginHost (engineContext), settings, library);

    // This computer, as projects' histories know it: an ID made once and kept, before any project opens.
    auto computer = settings.get (Settings::computer);

    if (computer.isEmpty())
    {
        computer = juce::Uuid().toString();
        settings.set (Settings::computer, computer);
    }

    setThisComputer (computer);

    // Where the sound packs are, for the instruments in them, which songs and presets name by their pack's form.
    setPacksFolder (soundPacks.getFolder());

    // The undo history's depth, for every song made from now on.
    undoDepth = std::make_unique<UndoDepth> (settings);
}

void AppServices::openAudioDevices()
{
    if (deviceSettings == nullptr)
        deviceSettings = std::make_unique<DeviceSettings> (getAudioIO (engineContext), settings);

    followRenderAhead();
}

void AppServices::followRenderAhead()
{
    if (renderAheadFollower == nullptr)
        renderAheadFollower = std::make_unique<RenderAheadFollower> (settings, engineContext);
}

AppServices::~AppServices()
{
    // The packs' folder no longer the model's, unless another's services set theirs since (tests make several).
    if (getPacksFolder() == soundPacks.getFolder())
        setPacksFolder ({});
}
} // namespace phazite
