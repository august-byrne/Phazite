// SPDX-License-Identifier: AGPL-3.0-or-later
// A song with nobody to play it: made, edited by its commands and its functions, saved and opened again in a project context
// without a player (src/model/project/ProjectContext.h), with its versions, a preset and an example song. Its main thread is
// the test's own (src/model/base/MainThread.h), and no message loop runs. These are the tests of phazite_song_tests, a
// program that has no player: nothing here includes what plays a song, nor a helper of the tests that does.
#include "TestHelpers.h"
#include "devices/delay/Delay.h"
#include "devices/reverb/Reverb.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/SongRange.h"
#include "model/arrangement/SongSelection.h"
#include "model/arrangement/internal/Clipboard.h"
#include "model/arrangement/internal/Outlines.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Selection.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/Beats.h"
#include "model/base/IDs.h"
#include "model/base/MainThread.h"
#include "model/base/ParameterRef.h"
#include "model/base/PluginIdentity.h"
#include "model/base/Song.h"
#include "model/base/internal/SongState.h"
#include "model/base/internal/WholeState.h"
#include "model/chords/ChordModel.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/CommandValue.h"
#include "model/commands/internal/Undo.h"
#include "model/commands/internal/UndoCommands.h"
#include "model/midi/MidiLinkModel.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/ModulationModel.h"
#include "model/notes/NotesModel.h"
#include "model/notes/internal/Notes.h"
#include "model/presets/PresetModel.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ExampleSongs.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/scripting/AssistantEdits.h"
#include "model/scripting/ScriptCommands.h"
#include "model/transport/TempoModel.h"
#include "model/transport/TransportModel.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace
{
using phazite::BeatDuration;
using phazite::BeatPosition;
using phazite::ClipID;
using phazite::DeviceID;
using phazite::Project;
using phazite::ProjectContext;
using phazite::Song;
using phazite::TrackID;

// The song's main thread while one lives, the test's own: the test runs what it is given, as it waits. One at a time.
class OwnMainThread
{
public:
    OwnMainThread()
    {
        static constexpr phazite::MainThread own { .isCurrent = isCurrent, .run = addJob };
        isThisThread = true;
        before = phazite::setMainThread (&own);
    }

    ~OwnMainThread()
    {
        while (runJobs())
        {
        }

        phazite::setMainThread (before);
        isThisThread = false;
    }

    // Runs the jobs given, and JUCE's timers that are due, until a condition holds; false if it still doesn't after the tests'
    // hang limit.
    static bool runUntil (const std::function<bool()>& condition)
    {
        return phazite::test::runTimersUntil (
            [&condition]
            {
                runJobs();
                return condition();
            });
    }

private:
    struct Jobs
    {
        std::mutex lock;
        std::vector<std::function<void()>> waiting;
    };

    static Jobs& getJobs()
    {
        static Jobs jobs;
        return jobs;
    }

    static bool isCurrent() noexcept { return isThisThread; }

    static bool addJob (std::function<void()> job)
    {
        auto& jobs = getJobs();
        const std::scoped_lock lock (jobs.lock);
        jobs.waiting.push_back (std::move (job));
        return true;
    }

    // Those given so far, in their order, each with what it held gone before the next; whether there were any.
    static bool runJobs()
    {
        std::vector<std::function<void()>> given;

        {
            auto& jobs = getJobs();
            const std::scoped_lock lock (jobs.lock);
            given.swap (jobs.waiting);
        }

        for (auto& job : given)
            std::exchange (job, nullptr)();

        return ! given.empty();
    }

    static inline thread_local bool isThisThread = false;
    const phazite::MainThread* before = nullptr;

    JUCE_DECLARE_NON_COPYABLE (OwnMainThread)
};

// A folder of the test's own, deleted once nothing writes into it any more, as the versions of a project that closed may. (The
// helpers' TemporaryFolder waits for them through TestSong.cpp, whose songs are played.)
class Folder
{
public:
    Folder() { REQUIRE (folder.createDirectory()); }

    ~Folder()
    {
        phazite::waitForVersionsFinished();
        folder.deleteRecursively();
    }

    const juce::File folder =
        juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("PhaziteSongAlone", {}, false);

private:
    JUCE_DECLARE_NON_COPYABLE (Folder)
};

std::unique_ptr<Project> makeProject (const Folder& folder, const std::function<void (Song&)>& content = {})
{
    juce::String error;
    auto project = Project::create (folder.folder, "Song", error, content);
    REQUIRE_MESSAGE (project != nullptr, error.toStdString());
    return project;
}

std::unique_ptr<Project> openProject (const juce::File& file)
{
    juce::String error;
    auto project = Project::open (file, false, error);
    REQUIRE_MESSAGE (project != nullptr, error.toStdString());
    return project;
}

// The song as its project's file holds it, but where it stands in its versions, which its history writes meanwhile.
juce::String writeSong (const Song& song)
{
    auto state = getSongState (song);
    state.songStanding.versionsBranch.clear();
    state.songStanding.versionsBase.clear();
    juce::MemoryOutputStream text;
    writeProjectText (text, state);
    return text.toString();
}

// The song without what a track's switches say (mute, solo, its write mode), which no undo step holds.
phazite::SongState getStateWithoutSwitches (const Song& song)
{
    auto state = getSongState (song);
    state.trackSwitches = {};
    return state;
}

// A project's song, open with nobody to play it, and its commands, as the app registers them, without the player's
// (src/app/AppCommands.cpp).
class OpenSong
{
public:
    explicit OpenSong (const Project& project)
        : song (project.getSong())
    {
        auto& selection = getSelection (context);
        auto& range = getRangeSelection (context);
        phazite::addUndoCommands (commands, selection);
        phazite::addSelectionCommands (commands, selection, range, &context);
        phazite::addClipboardCommands (commands, context);
        phazite::addTrackCommands (commands, selection);
        phazite::addSectionCommands (commands, selection);
        phazite::addOutlineCommands (commands, selection);
        phazite::addMixerCommands (commands, selection);
        phazite::addContainerCommands (commands, selection);
        phazite::addAutomationCommands (commands, context);
        phazite::addMidiLinkCommands (commands, context);
        phazite::addLoopCommands (commands, selection, range);
        phazite::addTempoCommands (commands, selection);
        phazite::addScriptCommands (commands, context, {});
        phazite::addAssistantCommands (commands, context);
        phazite::addNoteCommands (commands, selection, [] (BeatPosition) { return BeatDuration::fromBeats (0.25); });
        setSong (context, &song);
        REQUIRE (waitForVersions()); // read, and a new project's first one made
    }

    // Waits until its history of versions has done all it was given.
    bool waitForVersions() const
    {
        return OwnMainThread::runUntil (
            [this]
            {
                const auto* history = getVersionHistory (context);
                return history != nullptr && ! history->isReading() && ! history->isBusy() && ! history->isReadingForCommand();
            });
    }

    int countSteps() const { return getHistorySteps (song).done.size(); }

    // Makes a change, which is one undo step: Undo then gives the song as it was, and Redo as the change left it.
    void change (const juce::String& what, const std::function<void()>& make)
    {
        INFO (what);
        const auto before = getSongState (song);
        const auto steps = countSteps();
        make();
        const auto after = getSongState (song);
        CHECK (countSteps() == steps + 1);
        CHECK_FALSE (holdSameSong (before, after));

        REQUIRE (commands.invoke ("edit.undo"));
        CHECK (countSteps() == steps);
        CHECK (holdSameSong (before, getSongState (song)));

        REQUIRE (commands.invoke ("edit.redo"));
        CHECK (holdSameSong (after, getSongState (song)));
    }

    // The same with a command, as a menu runs it.
    void run (const juce::String& command)
    {
        change (command, [&] { REQUIRE (commands.invoke (command)); });
    }

    Song& song;
    ProjectContext context;
    phazite::CommandRegistry commands;

private:
    JUCE_DECLARE_NON_COPYABLE (OpenSong)
};

phazite::DeviceType findDeviceType (const ProjectContext& context, const char* typeID)
{
    for (const auto& type : getDeviceTypes (context))
        if (type.identity.identifier == juce::String (typeID))
            return type;

    FAIL ("Phazite offers no device of type " << typeID);
    return {};
}

// What fillSong() made, for a test to select.
struct Contents
{
    TrackID keys {}, folder {};
    ClipID clip {}, sound {};
    std::vector<phazite::NoteRef> notes {};
    phazite::ParameterRef cutoff {};
    DeviceID container {}, effect {};
    phazite::SectionID section {};
};

// Fills a new project's song with some of everything, each change by a command or a function of the song's.
Contents fillSong (OpenSong& open, const Folder& folder)
{
    auto& song = open.song;
    auto& context = open.context;
    auto& selection = context.getSongSelection();
    Contents made;

    // Two tracks, one with an instrument and a clip of notes, played again by an alias.
    made.keys = getTrackIDs (song).front();
    open.run ("track.add");
    REQUIRE (getTrackIDs (song).size() == 2);
    const auto other = getTrackIDs (song).back();
    open.change ("Name a track", [&] { renameTrack (context, other, "Room"); });
    open.change ("Choose an instrument",
                 [&] { chooseInstrument (context, made.keys, findDeviceType (context, phazite::devices::Synth::typeID)); });
    open.change ("Add a clip", [&] { made.clip = addMidiClipAt (context, made.keys, BeatPosition()); });
    REQUIRE (made.clip.isValid());
    open.change ("Add notes",
                 [&]
                 {
                     const phazite::UndoStep step (song, "Add Notes"); // each added in its caller's

                     for (const auto pitch : { 60, 64, 67 })
                         made.notes.push_back (addNote (context, made.clip, pitch, BeatPosition(), BeatDuration::fromBeats (2.0), 100));
                 });

    selection.setNoteClips ({ made.clip });
    selection.selectNotes (made.notes);
    open.run ("note.transposeUp");
    std::vector<int> pitches;

    for (const auto& note : getNotes (context, { made.clip }))
        pitches.push_back (note.pitch);

    std::sort (pitches.begin(), pitches.end());
    CHECK (pitches == std::vector<int> { 61, 65, 68 });

    selection.selectOnly (made.clip);
    open.run ("edit.duplicateAsAlias");
    CHECK (getLinkedClips (context, made.clip).size() == 2);

    // Effects, one of them in a container; a parameter set by hand, automated and modulated; and a send.
    const auto addAnEffect = [&] (const char* typeID)
    {
        open.change (typeID, [&] { addEffect (context, made.keys, findDeviceType (context, typeID)); });
        const auto effects = getEffects (context, made.keys);
        REQUIRE_FALSE (effects.empty());
        return effects.back().id;
    };

    const auto reverb = addAnEffect (phazite::devices::Reverb::typeID);
    made.effect = addAnEffect (phazite::devices::Delay::typeID);
    selection.selectOnly (reverb);
    open.run ("device.group");
    REQUIRE (getEffects (context, made.keys).front().isContainer);
    made.container = getEffects (context, made.keys).front().id;

    const auto synth = getInstrument (context, made.keys);
    REQUIRE (synth.has_value());
    made.cutoff = { synth->id, "cutoff" };
    open.change ("Set a parameter", [&] { getParameter (context, made.cutoff).setValue (900.0f); });
    CHECK (getParameter (context, made.cutoff).getValue() == doctest::Approx (900.0f));
    open.change ("Add a point", [&] { addAutomationPoint (context, made.cutoff, { BeatPosition::fromBeats (1.0), 0.5f }); });
    selection.selectAutomationPoints (made.cutoff, { 0 });
    open.run ("automation.raisePoints");
    CHECK (getAutomationPoints (context, made.cutoff).front().position > 0.5f);

    phazite::ModulatorID lfo;
    open.change ("Add an LFO", [&] { lfo = addModulator (context, made.keys, phazite::ModulatorType::lfo); });
    open.change ("Modulate a parameter", [&] { modulate (context, lfo, made.cutoff, 0.25f); });
    open.change ("Add a send", [&] { addSendTo (context, made.keys, other); });

    // Sections, a chord, a tempo and a time signature.
    open.run ("section.outline.pop");
    REQUIRE_FALSE (getSongSections (context).empty());
    made.section = getSongSections (context).front().id;
    open.change ("Add a chord", [&] { addLaneChord (context, { BeatPosition(), BeatDuration::fromBeats (4.0) }, phazite::Numeral()); });
    open.change ("Set the tempo", [&] { getTempoHandle (context).setValue (140.0); });
    open.change ("Change the time signature", [&] { addTimeSignatureChange (context, BeatPosition::fromBeats (16.0), { 3, 4 }); });

    // An audio file on a track of its own, cut in two, and its first part copied to the playhead, which is where playback would
    // start.
    const auto file = phazite::test::writeSound (folder.folder.getChildFile ("Tone.wav"), 1.0);
    open.change ("Import a file",
                 [&]
                 {
                     const auto imported =
                         importFiles (context, juce::StringArray (file.getFullPathName()), {}, BeatPosition::fromBeats (8.0));
                     REQUIRE (imported.size() == 1);
                     made.sound = imported.front();
                 });
    open.change ("Split a clip",
                 [&]
                 {
                     const phazite::UndoStep step (song, "Split Clip"); // in its caller's, as notes are added
                     CHECK (splitClips (context, { made.sound }, BeatPosition::fromBeats (9.0)).size() == 1);
                 });

    selection.selectOnly (made.sound);
    REQUIRE (open.commands.invoke ("edit.copy"));
    movePlayhead (song, BeatPosition::fromBeats (32.0));
    CHECK (getPlayheadBeat (song) == BeatPosition::fromBeats (32.0));
    CHECK_FALSE (isSongPlaying (song));
    open.run ("edit.paste");
    const auto sound = getClip (context, made.sound);
    REQUIRE (sound.has_value());
    const auto clips = getClips (context, sound->track);
    REQUIRE (clips.size() == 3);
    CHECK (clips.back().range.getStart() == BeatPosition::fromBeats (32.0));
    open.run ("transport.addTempoChange");
    CHECK (hasTempoChanges (context));

    // The first two tracks in a folder, a bus from the start, made a plain one.
    selection.selectOnly (made.keys);
    selection.add (other);
    open.run ("track.groupIntoFolder");
    made.folder = getParentFolder (song, made.keys);
    REQUIRE (made.folder.isValid());
    CHECK (getParentFolder (song, other) == made.folder);
    selection.selectOnly (made.folder);
    open.run ("track.mixAsBus");
    return made;
}
} // namespace

TEST_CASE ("A song is made, edited, saved and opened again with nobody to play it")
{
    const OwnMainThread mainThread;
    const Folder folder;
    auto project = makeProject (folder);
    juce::String saved;

    {
        OpenSong open (*project);
        auto& song = open.song;
        const auto start = getSongState (song);
        fillSong (open, folder);
        const auto full = getSongState (song);

        // Every step taken back and made again.
        const auto steps = open.countSteps();

        while (canUndo (song))
            REQUIRE (open.commands.invoke ("edit.undo"));

        CHECK (holdSameSong (start, getSongState (song)));

        while (canRedo (song))
            REQUIRE (open.commands.invoke ("edit.redo"));

        CHECK (open.countSteps() == steps);
        CHECK (holdSameSong (full, getSongState (song)));

        goToStart (song); // where the playhead is as a project opens
        CHECK (project->hasUnsavedChanges());
        REQUIRE (project->save().wasOk());
        CHECK_FALSE (project->hasUnsavedChanges());
        saved = writeSong (song);
    }

    const auto file = project->getFile();
    project = nullptr;
    project = openProject (file);
    OpenSong again (*project);
    CHECK (writeSong (again.song) == saved);
    CHECK_FALSE (project->hasUnsavedChanges());
    CHECK (again.countSteps() == 0);

    again.run ("track.add");
    CHECK (project->hasUnsavedChanges());
}

TEST_CASE ("Every command of the song that people run does so with nobody to play it, whatever is selected, and is undone exactly")
{
    const OwnMainThread mainThread;
    const Folder folder;
    const auto project = makeProject (folder);
    OpenSong open (*project);
    auto& song = open.song;
    auto& selection = open.context.getSongSelection();
    auto& range = open.context.getSongRange();
    const auto made = fillSong (open, folder);

    struct Choice
    {
        const char* what;
        std::function<void()> select;
    };

    const std::vector<Choice> choices {
        { "a track", [&] { selection.selectOnly (made.keys); } },
        { "a folder", [&] { selection.selectOnly (made.folder); } },
        { "a MIDI clip", [&] { selection.selectOnly (made.clip); } },
        { "an audio clip", [&] { selection.selectOnly (made.sound); } },
        { "notes",
          [&]
          {
              selection.setNoteClips ({ made.clip });
              selection.selectNotes (made.notes);
          } },
        { "an automation point", [&] { selection.selectAutomationPoints (made.cutoff, { 0 }); } },
        { "an effect", [&] { selection.selectOnly (made.effect); } },
        { "a container", [&] { selection.selectOnly (made.container); } },
        { "a section", [&] { selection.selectOnly (made.section); } },
        { "a time range", [&] { range.set ({ BeatPosition(), BeatDuration::fromBeats (8.0) }, { made.keys }); } },
    };

    const juce::StringArray historyCommands { "edit.undo", "edit.redo", "edit.undoOrRedo" };
    juce::StringArray notRun;

    for (int i = 0; i < open.commands.getNumCommands(); ++i)
        if (const auto& command = *open.commands.getCommand (i);
            phazite::CommandRegistry::isForPeople (command) && ! historyCommands.contains (command.id))
            notRun.add (command.id);

    for (const auto& choice : choices)
        for (int i = 0; i < open.commands.getNumCommands(); ++i)
        {
            const auto& command = *open.commands.getCommand (i);
            INFO (command.id << " with " << choice.what << " selected");
            range.clear();
            selection.clear();
            choice.select();

            if (historyCommands.contains (command.id) || ! phazite::CommandRegistry::isForPeople (command)
                || ! phazite::CommandRegistry::isEnabled (command))
                continue;

            const auto before = getStateWithoutSwitches (song);
            const auto steps = open.countSteps();
            CHECK (open.commands.invoke (command.id));
            REQUIRE (OwnMainThread::runUntil ([&] { return ! isReadingAudio (open.context); })); // Normalize's change comes later
            CHECK (open.countSteps() <= steps + 1);

            if (open.countSteps() > steps)
                REQUIRE (open.commands.invoke ("edit.undo"));

            CHECK (holdSameSong (before, getStateWithoutSwitches (song)));
            notRun.removeString (command.id);
        }

    // Each ran at least once, but those that act on the parameter touched last, which the song learns from JUCE's message loop,
    // and those that stop an AI's edits and let them go on, as none edits here.
    CHECK (notRun.joinIntoString (", ") == "automation.automateLastTouched, midi.learnLastTouched, ai.stopEditing, ai.letContinue");
}

TEST_CASE ("A script reads and edits a song nobody plays, and is told that it can't play it")
{
    const OwnMainThread mainThread;
    const Folder folder;
    const auto project = makeProject (folder);
    OpenSong open (*project);
    auto& song = open.song;
    fillSong (open, folder);

    // Every read that needs no argument, a new one by itself: none changes the song or its history.
    const auto before = getSongState (song);
    const auto steps = open.countSteps();
    juce::StringArray reads;

    for (int i = 0; i < open.commands.getNumCommands(); ++i)
        if (const auto& command = *open.commands.getCommand (i);
            command.readsOnly
            && std::none_of (command.parameters.begin(), command.parameters.end(), [] (const auto& p) { return p.required; }))
        {
            INFO (command.id);
            const auto read = open.commands.invokeNow (command.id);
            CHECK_MESSAGE (read.ok, read.error.toStdString());
            CHECK (read.value.isRecord());
            reads.add (command.id);
        }

    CHECK (reads.contains ("song.describe"));
    CHECK (reads.contains ("device.listTypes"));
    CHECK (open.countSteps() == steps);
    CHECK (holdSameSong (before, getSongState (song)));

    // The devices it can add are Phazite's own, as no plug-in is known; one goes in as one undo step.
    auto delay = phazite::CommandValue::makeRecord();
    delay.set ("track", (std::int64_t) getTrackIDs (song).front().getRaw());
    delay.set ("type", phazite::devices::Delay::typeID);
    open.change ("Add a device", [&] { CHECK (open.commands.invokeNow ("device.insert", delay).ok); });

    // It isn't played, and the script hears so; stopping what is stopped is no failure.
    CHECK_FALSE (open.commands.invokeNow ("transport.play").ok);
    CHECK (open.commands.invokeNow ("transport.stop").ok);
    CHECK_FALSE (isSongPlaying (song));
}

TEST_CASE ("A version of a song nobody plays is saved, and brought back as one undo step")
{
    const OwnMainThread mainThread;
    const Folder folder;
    const auto project = makeProject (folder);
    OpenSong open (*project);
    auto& context = open.context;
    const auto track = getTrackIDs (open.song).front();
    open.change ("Name a track", [&] { renameTrack (context, track, "Bass"); });

    setVersionDraft (context, "Verse", {});
    std::optional<juce::Result> result;
    REQUIRE (saveVersion (context, [&result] (juce::Result r) { result = r; }));
    REQUIRE (OwnMainThread::runUntil ([&result] { return result.has_value(); }));
    REQUIRE (result->wasOk());
    REQUIRE (open.waitForVersions());
    const auto version = getLastVersion (context);
    REQUIRE (version.has_value());
    CHECK (version->name == "Verse");
    const auto verse = getSongState (open.song);

    open.run ("track.add");
    open.change ("Name it again", [&] { renameTrack (context, track, "Lead"); });
    open.change ("Bring the version back",
                 [&]
                 {
                     REQUIRE (bringBackVersion (context, version->id));
                     REQUIRE (open.waitForVersions());
                 });
    CHECK (holdSameSong (verse, getSongState (open.song)));
}

TEST_CASE ("A preset's plug-in goes in where no plug-in is known: the song keeps its place, and the user is told")
{
    const OwnMainThread mainThread;
    const Folder folder;
    const auto project = makeProject (folder);
    OpenSong open (*project);
    auto& context = open.context;
    const auto track = getTrackIDs (open.song).front();

    phazite::PluginIdentity plugin;
    plugin.format = "VST3";
    plugin.name = "Shimmer";
    plugin.maker = "Nobody Audio";
    plugin.identifier = "Shimmer.vst3";
    plugin.uid = 1234;
    open.change ("Add a plug-in", [&] { addEffect (context, track, phazite::makeDeviceType (plugin)); });

    const auto file = folder.folder.getChildFile ("Shimmer Track" + juce::String (phazite::presetExtension));
    REQUIRE (saveTrackPreset (context, track, file));

    juce::StringArray problems;
    setProblemReporter (context, [&problems] (const juce::String&, const juce::String& message) { problems.add (message); });
    open.change ("Load a preset", [&] { CHECK (loadPreset (context, file, track)); });

    REQUIRE (getTrackIDs (open.song).size() == 2);
    const auto effects = getEffects (context, getTrackIDs (open.song).back());
    REQUIRE (effects.size() == 1);
    CHECK (effects.front().name == "Shimmer");
    REQUIRE (problems.size() == 1);
    CHECK (problems[0].contains ("Shimmer isn't installed on this computer"));
}

TEST_CASE ("An example song is made, saved and opened again with nobody to play it")
{
    const OwnMainThread mainThread;
    const Folder folder;
    auto project = makeProject (folder, phazite::getExampleSongContent ("loFiBeat", phazite::test::getFactoryPresetsFolder()));
    const auto file = project->getFile();
    const auto made = writeSong (project->getSong());

    {
        const OpenSong open (*project);
        CHECK_FALSE (project->hasUnsavedChanges());
        CHECK (getTrackIDs (open.song).size() > 1);
    }

    project = nullptr;
    project = openProject (file);
    const OpenSong again (*project);
    CHECK (writeSong (again.song) == made);
    CHECK_FALSE (project->hasUnsavedChanges());
}
