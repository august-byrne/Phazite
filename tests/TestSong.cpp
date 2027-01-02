// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestSong.h"
#include "TestEngine.h"
#include "UiTestHelpers.h"
#include "app/AppCommands.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/ClipRenders.h"
#include "model/automation/AutomationModel.h"
#include "model/mixer/MixerModel.h"
#include "model/modulation/ModulationModel.h"
#include "model/notes/NotesModel.h"
#include "model/project/internal/ExampleSongs.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TempoModel.h"
#include "model/transport/TransportModel.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/StoreSweep.h"
#include "model/versions/internal/VersionHistory.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/internal/PluginInstances.h"

#include <optional>
#include <utility>

namespace phazite::test
{
namespace
{
    BeatPosition at (double beat)
    {
        return BeatPosition::fromBeats (beat);
    }

    int songsMade = 0; // in this run
} // namespace

TestSong::TestSong (Start start)
    : folder (temporary.folder.getChildFile ("Song " + juce::String (++songsMade)))
{
    juce::String error;
    REQUIRE (folder.createDirectory().wasOk());
    project = Project::create (folder, "Song", error,
                               start == Start::exodus ? getExampleSongContent ("exodus", getFactoryPresetsFolder()) : nullptr);
    REQUIRE_MESSAGE (project != nullptr, error.toStdString());
    setSong (context, &project->getSong());
    addSongCommands (commands, context, getEngineContext(), renders, { .user = getPresetsFolder(), .factory = getFactoryPresetsFolder() });

    // As the app's (ProjectSession::addCommands()), but for its progress window: a command that reads the plug-ins' states
    // runs once those that said they changed have given them.
    context.setPluginStatesGate (
        [this] (std::function<void (bool)> run)
        { whenPluginStatesIn (project->getSong(), HostedPlugin::Ask::changedAndAnswering, [run] (bool) { run (true); }); });
    commands.setPluginStatesGate ([this] (std::function<void (bool)> run) { context.withPluginStates (std::move (run)); });
    commands.setBusyCheck ([this] { return context.isHoldingForWork(); });

    // As the app's save (ProjectSession::saveThen()): its plug-ins asked for their states first.
    save = [this] (std::function<void (bool)> then)
    { whenPluginStatesIn (project->getSong(), true, [this, then] (bool) { then (project != nullptr && project->save().wasOk()); }); };

    // Its history read, and its initial commit made, as a project's are as it starts.
    REQUIRE (waitForVersionHistory (context));

    // And the folder of its clips' renders looked at, on a thread of low priority, which a busy machine lets wait: what ends
    // that look goes through every clip, and came in the middle of what a test counted (CI's Windows ASan build, 2026-12-29).
    REQUIRE (dispatchMessagesUntil ([this] { return ! getClipRenders (context)->isLookingAtFolder(); }));

    const auto tracks = getAllPlaylistTracks (context);
    REQUIRE (! tracks.empty());
    firstTrack = tracks.front();
}

TestSong::~TestSong()
{
    renders.shown = nullptr; // a freeze or a bounce still running, which needs the project
}

TestSong::SongDetacher::~SongDetacher()
{
    setSong (context, nullptr);

    // What its history still writes (its initial commit, say), which a close leaves to finish on its own, done before the
    // project's folder goes with the test, so that no test's writes run on into the next.
    waitForVersionsFinished();
}

bool waitForVersionHistory (ProjectContext& context)
{
    return dispatchMessagesUntil (
        [&context]
        {
            const auto* history = getVersionHistory (context);
            return history == nullptr || (! history->isReading() && ! history->isBusy());
        },
        versionHistoryTimeout);
}

namespace
{
    juce::String copyFolderSayingWhatFailed (const juce::File& from, const juce::File& to)
    {
        if (! from.isDirectory() || ! to.createDirectory())
            return "the folder " + to.getFullPathName() + " couldn't be made";

        for (const auto& file : from.findChildFiles (juce::File::findFiles, false))
        {
            const auto target = to.getChildFile (file.getFileName());

            if (file.copyFileTo (target))
                continue;

            // Only to say what kind of failure it was: a file gone since the folder was listed, one held for a moment, or one
            // that stays uncopied.
            const auto there = file.existsAsFile();
            juce::Thread::sleep (200);
            const auto thereLater = file.existsAsFile();
            const auto copiedLater = file.copyFileTo (target);
            return file.getFullPathName() + " wasn't copied: " + (there ? "still there" : "gone") + " at once, "
                   + (thereLater ? "still there" : "gone") + " 200 ms later, a second try then "
                   + (copiedLater ? "copied it" : "failed too");
        }

        for (const auto& folder : from.findChildFiles (juce::File::findDirectories, false))
            if (const auto problem = copyFolderSayingWhatFailed (folder, to.getChildFile (folder.getFileName())); problem.isNotEmpty())
                return problem;

        return {};
    }
} // namespace

juce::String copyProjectFolder (ProjectContext& context, const Project& project, const juce::File& from, const juce::File& to)
{
    if (const auto* history = getVersionHistory (context))
        history->waitForThread();

    // A message that comes meanwhile may start another write of the versions, which is waited for too.
    waitForVersionsFinished();
    REQUIRE (dispatchMessagesUntil (
        [&]
        {
            const auto* history = getVersionHistory (context);
            return ! project.isAutosaving() && ! project.isWritingVersionsNames() && (history == nullptr || ! history->isWriting());
        }));
    return copyFolderSayingWhatFailed (from, to);
}

const ProjectContext& withChangesIn (const ProjectContext& context)
{
    REQUIRE (dispatchMessagesUntil (
        [&context]
        {
            // Asked for, as a view asks: a round for what changed since the last.
            getChangesSinceLastVersion (context);
            getListedChanges (context);
            return areChangesWorkedOut (context);
        },
        versionHistoryTimeout));

    return context;
}

ProjectContext& withChangesIn (ProjectContext& context)
{
    withChangesIn (static_cast<const ProjectContext&> (context));
    return context;
}

bool finished (ProjectContext& context, const std::function<bool()>& command)
{
    const auto* history = getVersionHistory (context);
    const auto before = history != nullptr ? history->getReadingsStarted() : 0;

    if (! command())
        return false;

    history = getVersionHistory (context);

    if (history == nullptr || history->getReadingsStarted() == before)
        return true;

    const auto over = dispatchMessagesUntil (
        [&context]
        {
            const auto* reading = getVersionHistory (context);
            return reading == nullptr || ! reading->isReadingForCommand();
        },
        versionHistoryTimeout);

    history = getVersionHistory (context);
    return over && history != nullptr && history->didLastReading() && waitForVersionHistory (context);
}

Project& TestSong::getProject() const
{
    return *project;
}

juce::File TestSong::getPresetsFolder() const
{
    return folder.getChildFile ("Presets");
}

juce::File TestSong::getSoundsFolder() const
{
    return folder.getChildFile ("Sounds");
}

void TestSong::saveWithPluginStates()
{
    // As the app saves: every plug-in asked for its state first, which a save doesn't wait for
    // (ProjectSession::saveThen(); player/plugins/internal/PluginInstances.h).
    auto asked = false;
    whenPluginStatesIn (project->getSong(), true, [&asked] (bool) { asked = true; });
    REQUIRE (dispatchMessagesUntil ([&asked] { return asked; }));
    REQUIRE (project->save().wasOk());
}

void TestSong::reopen (bool waitForPlugins)
{
    saveWithPluginStates();
    openAgain (project->getFile(), waitForPlugins);
}

void TestSong::reopenFrom (const juce::File& sameFile)
{
    saveWithPluginStates();
    openAgain (sameFile, true);
}

void TestSong::openAgain (juce::File file, bool waitForPlugins)
{
    setSong (context, nullptr);
    project = nullptr;

    juce::String error;
    project = Project::open (file, false, error);
    REQUIRE_MESSAGE (project != nullptr, error.toStdString());
    setSong (context, &project->getSong());

    // Its plug-ins open in the background as it opens (player/plugins/internal/PluginInstances.h).
    if (waitForPlugins)
        REQUIRE (dispatchMessagesUntil ([this] { return getPluginsLoading (project->getSong()).isEmpty(); }));
}

bool TestSong::reopenAs (Reopening how)
{
    const auto file = project->getFile();
    const auto autosaveFile = Project::getAutosaveFile (file);
    juce::MemoryBlock autosave;

    if (how != Reopening::withoutSaving)
    {
        REQUIRE (project->autosave().wasOk());
        REQUIRE (autosaveFile.loadFileAsData (autosave));
    }

    setSong (context, nullptr);
    project = nullptr; // which deletes the autosave, as a close does; a crash leaves it

    if (how != Reopening::withoutSaving)
        REQUIRE (autosaveFile.replaceWithData (autosave.getData(), autosave.getSize()));

    juce::String error;
    project = Project::open (file, how == Reopening::afterCrashRestoring, error);

    if (project == nullptr)
        return false;

    setSong (context, &project->getSong());
    return true;
}

void TestSong::openSong (const juce::ValueTree& song)
{
    const auto file = project->getFile();
    setSong (context, nullptr);
    project = nullptr;

    const auto xml = song.createXml();
    REQUIRE ((xml != nullptr && xml->writeTo (file)));

    juce::String error;
    project = Project::open (file, false, error);
    REQUIRE_MESSAGE (project != nullptr, error.toStdString());
    setSong (context, &project->getSong());
    REQUIRE (dispatchMessagesUntil ([this] { return getPluginsLoading (project->getSong()).isEmpty(); }));
}

void TestSong::run (const juce::String& commandID)
{
    REQUIRE_MESSAGE (commands.invoke (commandID), (commandID + " is unknown or greyed out").toStdString());

    // One of the versions' that reads whole songs first is done once what it read is taken in (finished()).
    REQUIRE (dispatchMessagesUntil (
        [this]
        {
            const auto* history = getVersionHistory (context);
            return history == nullptr || ! history->isReadingForCommand();
        },
        versionHistoryTimeout));
}

void TestSong::setSwitch (const juce::String& commandID, bool on)
{
    const auto* command = commands.find (commandID);
    REQUIRE_MESSAGE ((command != nullptr && command->isTicked != nullptr), (commandID + " is no switch").toStdString());

    if (command->isTicked() != on)
        run (commandID);

    REQUIRE (command->isTicked() == on);
}

//==============================================================================
void TestSong::setTempo (double bpm)
{
    auto tempo = getTempoHandle (context);
    REQUIRE (tempo.isValid());
    tempo.setValue (bpm);
}

void TestSong::setTimeSignature (int numerator, int denominator)
{
    phazite::setTimeSignatureAt (context, {}, { numerator, denominator });
}

TrackID TestSong::addTrack (const juce::String& name)
{
    const auto track = addTrackAtEnd (context, false);
    REQUIRE (track.isValid());
    renameTrack (context, track, name);
    return track;
}

TrackID TestSong::addBus (const juce::String& name, const std::vector<TrackID>& tracks)
{
    const auto bus = addTrackAtEnd (context, true);
    REQUIRE (bus.isValid());
    renameTrack (context, bus, name);

    for (const auto track : tracks)
        setOutput (context, track, bus);

    setMixedAsBus (context, bus, true);
    return bus;
}

void TestSong::rename (TrackID track, const juce::String& name)
{
    renameTrack (context, track, name);
}

//==============================================================================
DeviceType TestSong::findDeviceType (const char* typeID) const
{
    for (const auto& type : getDeviceTypes (context))
        if (type.identity.identifier == juce::String (typeID))
            return type;

    FAIL ("Phazite offers no device of type " << typeID);
    return {};
}

DeviceID TestSong::setInstrument (TrackID track, const char* typeID)
{
    chooseInstrument (context, track, findDeviceType (typeID));
    const auto instrument = getInstrument (context, track);
    REQUIRE (instrument.has_value());
    waitForPlugins();
    return instrument->id;
}

DeviceID TestSong::addEffect (TrackID track, const char* typeID)
{
    phazite::addEffect (context, track, findDeviceType (typeID));
    const auto effects = getEffects (context, track);
    REQUIRE (! effects.empty());
    waitForPlugins();
    return effects.back().id;
}

void TestSong::waitForPlugins()
{
    // A plug-in added opens in the background, as the song's do as it opens (player/plugins/internal/PluginInstances.h):
    // once its session has heard of it, then until none loads.
    auto& song = project->getSong();

    if (auto* session = findSession (song))
        session->update();

    const auto since = juce::Time::getMillisecondCounterHiRes();
    REQUIRE (dispatchMessagesUntil ([&song] { return getPluginsLoading (song).isEmpty(); }));
    pluginsWaitedFor = juce::Time::getMillisecondCounterHiRes() - since;
}

juce::String TestSong::describePlugin (DeviceID device) const
{
    const auto status = getPluginStatus (project->getSong(), device);

    if (! status.has_value())
        return {};

    const auto named = [] (PluginInstances::Status s) -> juce::String
    {
        switch (s)
        {
            case PluginInstances::Status::playing:
                return "playing";
            case PluginInstances::Status::loading:
                return "loading";
            case PluginInstances::Status::crashed:
                return "crashed";
            case PluginInstances::Status::crashedWhileLoading:
                return "crashed while loading";
            case PluginInstances::Status::failedToLoad:
                return "failed to load";
            case PluginInstances::Status::missing:
                return "missing";
            case PluginInstances::Status::off:
                return "off";
        }

        return "?";
    };

    const auto error = getPluginError (project->getSong(), device);
    return "its plug-in " + named (*status) + (error.isNotEmpty() ? " (" + error + ")" : juce::String())
           + ", after a wait for the plug-ins of " + juce::String (juce::roundToInt (pluginsWaitedFor)) + " ms";
}

void TestSong::setParameter (DeviceID device, const juce::String& parameterID, float value)
{
    auto parameter = getParameter (context, { device, parameterID });
    REQUIRE_MESSAGE (parameter.exists(), ("no parameter " + parameterID + "; " + describePlugin (device)).toStdString());
    parameter.setValue (value);
}

void TestSong::setVolume (TrackID track, float decibels)
{
    auto volume = getVolume (context, track);
    REQUIRE (volume.exists());
    volume.setValue (decibelsToFaderPosition (decibels));
}

void TestSong::setPan (TrackID track, float pan)
{
    auto parameter = getPan (context, track);
    REQUIRE (parameter.exists());
    parameter.setValue (pan);
}

ParameterRef TestSong::getVolumeParameter (TrackID track)
{
    return getVolume (context, track).getRef();
}

ParameterRef TestSong::getPanParameter (TrackID track)
{
    return getPan (context, track).getRef();
}

TrackID TestSong::addEffectTrack (TrackID sender, const char* effectTypeID)
{
    const auto added = addSendToNewTrackWith (context, sender, findDeviceType (effectTypeID));
    REQUIRE (added.isValid());
    return added;
}

TrackID TestSong::addEffectTrack (TrackID sender, const char* effectTypeID, float sendDecibels)
{
    const auto added = addEffectTrack (sender, effectTypeID);
    addSend (sender, added, sendDecibels);
    return added;
}

void TestSong::addSend (TrackID from, TrackID to, float decibels)
{
    auto level = makeSend (context, from, to);
    REQUIRE (level.isValid());
    level.setValue (decibelsToFaderPosition (decibels));
}

//==============================================================================
ClipID TestSong::addMidiClip (TrackID track, double startBeat, double lengthBeats)
{
    const auto clip = addMidiClipAt (context, track, at (startBeat));
    REQUIRE (clip.isValid());
    trimClipEnd (context, clip, at (startBeat + lengthBeats));
    return clip;
}

void TestSong::addNote (ClipID clip, int pitch, double startBeat, double lengthBeats, int velocity)
{
    REQUIRE (phazite::addNote (context, clip, pitch, at (startBeat), BeatDuration::fromBeats (lengthBeats), velocity).isValid());
}

void TestSong::addChord (ClipID clip, std::initializer_list<int> pitches, double startBeat, double lengthBeats, int velocity)
{
    for (const auto pitch : pitches)
        addNote (clip, pitch, startBeat, lengthBeats, velocity);
}

ClipID TestSong::addAudioClip (TrackID track, const juce::File& file, double startBeat)
{
    const auto added = importFiles (context, juce::StringArray (file.getFullPathName()), track, at (startBeat));
    REQUIRE (added.size() == 1);
    return added.front();
}

void TestSong::select (ClipID clip)
{
    context.getSongSelection().selectOnly (clip);
}

ClipID TestSong::copyClip (ClipID clip, double startBeat, bool asAlias)
{
    const auto info = getClip (context, clip);
    REQUIRE (info.has_value());
    const auto copies = copyClips (context, { clip }, asAlias);
    REQUIRE (copies.size() == 1);
    moveClip (context, copies.front(), at (startBeat), info->track);
    return copies.front();
}

void TestSong::waitForClipRenders()
{
    const auto anyPreparing = [this]
    {
        for (const auto track : getAllPlaylistTracks (context))
            for (const auto& clip : getClips (context, track))
                if (const auto audio = getAudioClip (context, clip.id); audio.has_value() && audio->state == AudioState::preparing)
                    return true;

        return false;
    };

    // Seen to take over 30 s while six other test programs ran: a limit only a hang reaches.
    REQUIRE (dispatchMessagesUntil ([&anyPreparing] { return ! anyPreparing(); }, hangTimeout));
}

//==============================================================================
void TestSong::addAutomation (const ParameterRef& parameter, std::initializer_list<ValuePoint> points)
{
    const auto range = getParameter (context, parameter).getRange();

    for (const auto& point : points)
        addAutomationPoint (context, parameter, { point.beat, toControlPosition (range, point.value), point.curve });

    REQUIRE (getAutomationPoints (context, parameter).size() >= points.size());
}

ModulatorID TestSong::addModulator (TrackID track, ModulatorType type)
{
    const auto modulator = phazite::addModulator (context, track, type);
    REQUIRE (modulator.isValid());
    return modulator;
}

void TestSong::setModulatorParameter (ModulatorID modulator, const juce::String& parameterID, float value)
{
    auto parameter = getModulatorParameter (context, modulator, parameterID);
    REQUIRE_MESSAGE (parameter.exists(), ("no modulator parameter " + parameterID).toStdString());
    parameter.setValue (value);
}

void TestSong::setMacroValue (ModulatorID macro, float value)
{
    const auto parameters = getModulatorParameters (context, macro);
    REQUIRE (parameters.size() == 1); // a macro's one knob
    setModulatorParameter (macro, parameters.front().id, value);
}

void TestSong::modulate (ModulatorID modulator, const ParameterRef& parameter, float amount)
{
    phazite::modulate (context, modulator, parameter, amount);
    REQUIRE (! getModulations (context, parameter).empty());
}
} // namespace phazite::test

namespace phazite::test
{
void waitForVersionsWrites()
{
    waitForVersionsFinished();
}

juce::File saveCopyAs (Project& project, const juce::File& parentFolder, const juce::String& name, juce::String& error)
{
    std::optional<std::pair<juce::Result, juce::File>> finished;
    const auto copying = project.saveCopyAs (parentFolder, name, [&finished] (const juce::Result& result, const juce::File& file)
                                             { finished.emplace (result, file); });
    REQUIRE (dispatchMessagesUntil ([&finished] { return finished.has_value(); }));
    error = finished->first.getErrorMessage();
    return finished->second;
}

VersionsTime::VersionsTime (juce::int64 time)
    : now (time)
{
    setVersionsTimeForTests (now);
    setSweepFloorForTests (0);
}

VersionsTime::~VersionsTime()
{
    setVersionsTimeForTests (0);
    setSweepFloorForTests (-1);
}

SweepLetsGo::SweepLetsGo()
{
    setSweepLetsGoForTests (true);
}

SweepLetsGo::~SweepLetsGo()
{
    setSweepLetsGoForTests (false);
}

ParameterHandle makeSend (ProjectContext& context, TrackID from, TrackID to)
{
    addSendTo (context, from, to);

    for (const auto& send : getSends (context, from))
        if (send.to == to)
            return getSendLevel (context, send.id);

    return {};
}

void openEachWeek (TestSong& song, VersionsTime& clock, double days)
{
    while (days > 0.0)
    {
        const auto step = juce::jmin (7.0, days);
        clock.addDays (step);
        days -= step;
        song.reopen();
        REQUIRE (waitForVersionHistory (song.context));
    }
}

void VersionsTime::set (juce::int64 time)
{
    now = time;
    setVersionsTimeForTests (now);
}

void VersionsTime::addDays (double days)
{
    set (now + (juce::int64) (days * 24.0 * 60.0 * 60.0 * 1000.0));
}
} // namespace phazite::test
