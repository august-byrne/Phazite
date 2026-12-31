// SPDX-License-Identifier: AGPL-3.0-or-later
// A song made through the model's functions, by IDs, beats and plain values, as the UI makes one: what a test builds
// with it keeps working however the model holds the song. It is a project in a temporary folder, open in a context of
// its own as the app opens one, with the commands the app registers for the song.
#pragma once

#include "TestEngine.h"
#include "TestHelpers.h"
#include "model/automation/AutomationValues.h"
#include "model/commands/CommandRegistry.h"
#include "model/devices/ParameterHandle.h"
#include "model/modulation/ModulationValues.h"
#include "model/project/ProjectContext.h"

#include <functional>
#include <initializer_list>
#include <memory>
#include <vector>

namespace phazite
{
class Project;
struct DeviceType;
} // namespace phazite

namespace phazite::test
{
class TestSong
{
public:
    // How the project starts: empty but for the track every new song has (firstTrack), or as the Exodus example song
    // (model/project/ExampleSongs.h), with the presets in resources/presets.
    enum class Start
    {
        empty,
        exodus
    };

    explicit TestSong (Start = Start::empty);
    ~TestSong();

    ProjectContext context { getEngineContext() };
    CommandRegistry commands; // the song's commands, as the app registers them (app/AppCommands.h)
    TestProgressHost renders; // what runs the freezes and bounces they start
    TrackID firstTrack;

    Project& getProject() const;
    juce::File getSoundsFolder() const;  // for the test's sound files, outside the project
    juce::File getPresetsFolder() const; // the user's presets, which its commands load: empty until a test saves one there

    // Saves the project as the app does: every plug-in asked for its state first, and waited for
    // while the message loop turns (a save writes the states they gave last, and those that come after are unsaved
    // changes).
    void saveWithPluginStates();

    // Saves the project as the app does (saveWithPluginStates()), closes it and opens it again from its file in the same context, as the app opens one, waiting for
    // its plug-ins to load unless asked not to. And closes it and opens another song, written into its file in its place.
    void reopen (bool waitForPlugins = true);
    void openSong (const juce::ValueTree& song);

    // The same, opened again from its file as another path names it (through a link to its folder, say).
    void reopenFrom (const juce::File& sameFile);

    // Closes the project without saving it, as Don't Save closes one, and opens it again from its file; or, as after a crash,
    // with its autosave written first and left behind (closing deletes it), opened again from the autosave ("Restore") or
    // from its file ("Open Last Saved Version"). False if it can't be opened.
    enum class Reopening
    {
        withoutSaving,
        afterCrashRestoring,
        afterCrashFromFile
    };

    bool reopenAs (Reopening);

    // The project saved as the app's save saves one that has its file, calling back with whether it saved: what Save Version
    // and a switch to another branch take (model/versions/VersionsModel.h: SaveProjectThen).
    std::function<void (std::function<void (bool saved)>)> save;

    // Runs a command on what is selected, as a menu or a key does; it must be there and enabled. And a switch's command
    // (one menus tick, such as transport.metronome), run if it isn't on or off as asked.
    void run (const juce::String& commandID);
    void setSwitch (const juce::String& commandID, bool on);

    //==============================================================================
    void setTempo (double bpm);
    void setTimeSignature (int numerator, int denominator);

    // Tracks: one added after the others, named; a bus, a folder named so, whose tracks' sound (these, moved into it in
    // their order) mixes through its own fader.
    TrackID addTrack (const juce::String& name);
    TrackID addBus (const juce::String& name, const std::vector<TrackID>& tracks);
    void rename (TrackID, const juce::String& name);

    //==============================================================================
    // Devices, by their types (phazite::devices::Synth::typeID): a track's instrument, in place of any it had; an effect
    // after a track's effects, or the master's with an empty TrackID; and a parameter's value in its own range.
    DeviceType findDeviceType (const char* typeID) const;
    DeviceID setInstrument (TrackID, const char* typeID);
    DeviceID addEffect (TrackID, const char* typeID);
    void setParameter (DeviceID, const juce::String& parameterID, float value);

    // Waits for the song's plug-ins to load, which they do in the background (one added, or brought back by an undo, too):
    // setInstrument() and addEffect() wait so for a plug-in they add.
    void waitForPlugins();

    // How a plug-in device plays, why it didn't load if it has no instance, and how long the last wait for the plug-ins
    // took: for a failure's message, where a plug-in's load ended without it (known bug 191). Nothing for another device.
    juce::String describePlugin (DeviceID) const;

    // The mixer: a track's volume in decibels and its pan from -1 to 1, and their parameters, for automation and modulation.
    void setVolume (TrackID, float decibels);
    void setPan (TrackID, float pan);
    ParameterRef getVolumeParameter (TrackID);
    ParameterRef getPanParameter (TrackID);

    // A track holding an effect alone, the last, fed by a send after the fader of another, at a level in decibels if given
    // (else as the mixer starts a send); and a send from one channel to another, at a level.
    TrackID addEffectTrack (TrackID sender, const char* effectTypeID);
    TrackID addEffectTrack (TrackID sender, const char* effectTypeID, float sendDecibels);
    void addSend (TrackID from, TrackID to, float decibels);

    //==============================================================================
    // Clips, in song beats: a MIDI clip, and notes added to it at song beats; an audio clip of a file, which the project
    // copies into its Audio folder, and the clips the playlist's commands act on, selected alone.
    ClipID addMidiClip (TrackID, double startBeat, double lengthBeats);
    void addNote (ClipID, int pitch, double startBeat, double lengthBeats, int velocity = 100);
    void addChord (ClipID, std::initializer_list<int> pitches, double startBeat, double lengthBeats, int velocity = 100);
    ClipID addAudioClip (TrackID, const juce::File&, double startBeat);
    void select (ClipID);

    // A copy of a clip, or an alias that plays what it plays, moved to start at a song beat on the same track.
    ClipID copyClip (ClipID, double startBeat, bool asAlias);

    // Waits for the renders of clips that follow the tempo, or are pitched or reversed, which Phazite makes in the
    // background (model/arrangement/AudioClipModel.h); a clip is silent until its own is ready.
    void waitForClipRenders();

    //==============================================================================
    // Automation as a test writes it: each point's value in the parameter's own units (hertz, a pan from -1 to 1, a fader's
    // position), put where its control would be (AutomationValues.h: toControlPosition()), with the bend of the line after it.
    struct ValuePoint
    {
        BeatPosition beat;
        float value = 0.0f;
        float curve = 0.0f;
    };

    void addAutomation (const ParameterRef&, std::initializer_list<ValuePoint>);

    ModulatorID addModulator (TrackID, ModulatorType);
    void setModulatorParameter (ModulatorID, const juce::String& parameterID, float value);
    void setMacroValue (ModulatorID, float value); // from 0 to 1
    void modulate (ModulatorID, const ParameterRef&, float amount);

private:
    TemporaryFolder temporary;

    // Where the project and the sounds go: a folder no earlier song of this run had, as Phazite keeps what it read of an
    // audio file by its path, its size and when it was written (getAudioFileInfo()), which a test's sound written again
    // within the same moment would keep.
    const juce::File folder;
    std::unique_ptr<Project> project;
    void openAgain (juce::File, bool waitForPlugins); // closed, and opened from the file given (a copy: the project's own goes)
    double pluginsWaitedFor = 0.0;                    // the last wait for the plug-ins, in milliseconds (describePlugin())

    // Takes the song out of the context first as the test song goes, before the project and its song do: also when the
    // constructor gave up part way (a REQUIRE failed), when the destructor doesn't run. The members go in the reverse of
    // their order, so this one, the last, goes first.
    struct SongDetacher
    {
        ProjectContext& context;
        ~SongDetacher();
    } detacher { context };
};

// The level of a channel's send to another, made as the send menus make it where there is none (MixerModel.h: addSendTo(), an
// undo step of its own): of nothing where it can't send there.
ParameterHandle makeSend (ProjectContext&, TrackID from, TrackID to);

// How long a test waits for a song's version history to finish what it is doing (reading itself as the song opens, a
// commit, a merge): a minute, far longer than its work takes on a quiet machine, so that a loaded machine slows a test
// rather than failing it, while a history that hangs still fails it. And the wait: whether it finished within it.
inline constexpr int versionHistoryTimeout = 60000;
bool waitForVersionHistory (ProjectContext&);

// Copies an open project's folder whole into another, for a test that damages or opens a copy of it, file by file: once the
// project's history has done all its thread was given (VersionHistory::waitForThread()), and once nothing writes the
// project's file, its autosave or its versions on a thread, as Save As waits before it copies. (The names of a test's song's
// first commit are written into its file in the background as the song starts: a copy made while that write put the new
// file in the old one's place failed, twice on CI.) Empty if all of it was copied; else the first file that wasn't, with
// what is known of it (still there or gone, and whether a second try a moment later copied it).
juce::String copyProjectFolder (ProjectContext&, const Project&, const juce::File& from, const juce::File& to);

// Waits until the changes of the song against the version it grew from (and against a version compared with it, if one is)
// are worked out on the history's thread for the song as it is now (model/versions/VersionsModel.h: areChangesWorkedOut()),
// asking for them as the views do, and returns the context: for a test that reads them after an edit,
// getChangesSinceLastVersion (withChangesIn (context)).
ProjectContext& withChangesIn (ProjectContext&);
const ProjectContext& withChangesIn (const ProjectContext&);

// Runs a command of the versions that may read whole songs on the history's thread before it changes the song (a branch
// switch, a merge's list, a restore: model/versions/internal/VersionHistory.h, startReading()), and waits until
// what it read is taken in, and the history has done what came of it (a save after a switch): whether the command did what
// it does (false if it couldn't start). One that read nothing is done as it returns.
bool finished (ProjectContext&, const std::function<bool()>& command);

// The time the versions keep by (model/versions/internal/PieceStore.h: getVersionsTime()), set while one lives, so that a
// test lets days pass without waiting; the computer's clock again as it goes. Days later, by addDays(). Meanwhile the
// store's sweep leaves out whatever it may, however few bytes that frees (StoreSweep.h: setSweepFloorForTests()).
class VersionsTime
{
public:
    explicit VersionsTime (juce::int64 now);
    ~VersionsTime();

    juce::int64 get() const noexcept { return now; }
    void set (juce::int64);
    void addDays (double days);

private:
    juce::int64 now;

    JUCE_DECLARE_NON_COPYABLE (VersionsTime)
};

// Days passing for a project opened once a week of them (and at their end), as its history sweeps its store as it opens
// (StoreSweep.h): the store keeps by a week past its last sweep at most.
void openEachWeek (TestSong&, VersionsTime&, double days);

// The store's sweep letting go of what nothing names, and each computer copying what its history names, while one lives
// (StoreSweep.h: doesSweepLetGo(), off in the product), so that what is turned on later stays tested. Made before the song
// it is for, as the sweep runs as a history opens.
class SweepLetsGo
{
public:
    SweepLetsGo();
    ~SweepLetsGo();

    JUCE_DECLARE_NON_COPYABLE (SweepLetsGo)
};
} // namespace phazite::test
