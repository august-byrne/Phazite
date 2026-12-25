// SPDX-License-Identifier: AGPL-3.0-or-later
// The song: Phazite's record of a project, held as values (model/base/internal/SongValues.h) whose file's form is the PHAZITE
// element every name of which model/base/internal/Schema.h defines, with its undo history and its count of IDs. Every change
// to it is an undo step in its history (model/commands/internal/Undo.h). Its project owns it (model/project/internal/
// Project.h), and what plays it, its playback session, listens to it (player/playback/internal/PlaybackSession.h).
#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>

namespace phazite
{
struct ParameterRef;
struct SongState;
class AutomationPasses;
class Playing;
class SongHistory;
class SongValues;
struct SongHistoryListener;

class Song final : public juce::ReferenceCountedObject
{
public:
    using Ptr = juce::ReferenceCountedObjectPtr<Song>;

    // A song made of a state (model/base/internal/SongState.h: the song whole as values, as a file's elements read by
    // readSongElements() once the loader made them consistent, or another song's getSongState()), each area set to it with no undo
    // step, its curves' points' keys counted on from the largest it holds. Message thread: a song is made and destroyed there
    // alone (model/project/internal/Project.h: makeSong()). In model/base/SongValues.cpp.
    explicit Song (SongState);
    ~Song() override;

    // What it holds, as values (model/base/internal/SongValues.h): every area of it, which tell their own listeners. Never
    // null: a song holds its values from its making. Message thread.
    SongValues* getValues() noexcept { return values.get(); }
    const SongValues* getValues() const noexcept { return values.get(); }

    // Its undo history (model/base/internal/SongHistory.h, Phazite's own), which keeps the last steps up to the number set for
    // songs made from then on (as the app starts, from its settings: services/Settings.h, undoSteps), however much each step
    // holds. Moved only by the undo code (model/commands/internal/Undo.h). In Song.cpp.
    SongHistory& getHistory() noexcept;
    const SongHistory& getHistory() const noexcept;

    static constexpr int defaultUndoSteps = 1000, minimumUndoSteps = 10, maximumUndoSteps = 100000;
    static void setUndoSteps (int steps); // limited to the range above. Message thread
    static int getUndoSteps();

    // What follows its history as it moves by hand, told by the history once each move is whole: an undo or a redo
    // (model/commands/internal/Undo.h: undo(), redo()), a step taken back alone (a drag's Escape, a trial put back or tried
    // again from its start) and each of a version's held steps done again or undone (Trial::holdHistory(), putBackHeld()).
    // Never told as the song's values tell (during an undo the rest of the step may not be back yet): what reads the song for
    // what a move set reads it here (player/playback/internal/PlaybackSession.h: what a pass writing automation writes from
    // then). Message thread.
    // Only phazite::undo(), redo() and the undo code (Undo.h: a gesture's roll-back, a trial, the held steps) move a song's
    // history. A listener begins no undo step and changes nothing of the song while it is told, nor moves the history again
    // (SongHistory asserts it): what it would write it writes later (AutomationWriter.h: what followValuesSetByHand()
    // finishes, at the next turn of the message loop, in a step of its own). Defined with the history (SongHistory.h).
    using HistoryListener = SongHistoryListener;

    void addHistoryListener (HistoryListener*);
    void removeHistoryListener (HistoryListener*);

    // Where its files are: its project file, which the paths it keeps of the files it plays start from (none for a song
    // outside a project, which keeps whole paths); and the folder of what Phazite makes for it and can make again (renders
    // of its audio clips, its frozen tracks' files): its project's Cache folder, or one of its own in the temporary folder,
    // made as it is first asked for and deleted with the song.
    void setFile (const juce::File& projectFile) { file = projectFile; }
    const juce::File& getFile() const noexcept { return file; }
    void setCacheFolder (const juce::File&);
    juce::File getCacheFolder() const;

    // A new ID for an item of the song (a track, a channel's fader or VCA, a clip, a note, an alias group, a device, a
    // container, a send, a modulator, a macro, a section): the song's next (Schema.h: nextID), never given twice, nor
    // taken back by an undo. A count of the song's own, never told to anyone (no value's listener), taken from the state the
    // song is made of. What a whole copy writes as nextID (model/base/internal/WholeState.h). In Schema.cpp, with the name of
    // the count and the functions that read and set it (Schema.h: getNextID(), countIDsFrom(), countIDs()).
    std::uint64_t makeID();
    std::uint64_t getIDCount() const;     // the count as the song holds it now (from 1)
    void setIDCount (std::uint64_t next); // the count set, unchecked (Schema.h: countIDsFrom() checks it)

    // A change to the project made outside the song's history: a plug-in's own settings, changed in its window, which the
    // song holds only once they are stored (setDeviceStateStore()). Each counts as an unsaved change. Counted for the song,
    // and for the device it was made in, by the device's ID: a plug-in whose stored settings differ counts as changed in the
    // versions only after it said it changed (model/versions/internal/VersionHistory.h), as some write other bytes each time.
    void markChangedOutsideHistory (std::uint64_t deviceID = 0)
    {
        ++changesOutsideHistory;
        markDeviceReported (deviceID);
    }

    // What a plug-in said of settings that the song gave it and holds, as a version opened or Now came back: no unsaved
    // change, so counted for its device alone, by which the versions compare it again, with its knobs as they are by then.
    void markDeviceReported (std::uint64_t deviceID)
    {
        if (deviceID != 0)
            ++deviceChangesOutsideHistory[deviceID];
    }

    int getChangesOutsideHistory() const noexcept { return changesOutsideHistory; }

    int getChangesOutsideHistory (std::uint64_t deviceID) const
    {
        const auto found = deviceChangesOutsideHistory.find (deviceID);
        return found != deviceChangesOutsideHistory.end() ? found->second : 0;
    }

    const std::map<std::uint64_t, int>& getDeviceChangesOutsideHistory() const noexcept { return deviceChangesOutsideHistory; }

    // The same counts as far as the states stored in the song hold them: a plug-in's stored state may be one it gave before
    // its last changes (a store waits for no plug-in: player/plugins/internal/PluginInstances.h), whose answer, written in
    // later, then counts as a change the versions show (known bug 166). The store sets a device's count as it writes its
    // state; one it didn't set counts as now.
    void setDeviceChangesHeld (std::uint64_t deviceID, int count) { deviceChangesHeld[deviceID] = count; }
    std::map<std::uint64_t, int> getDeviceChangesHeld() const;

    // Values set by hand as they are set: by a control, a command or a preset (setValueSetByHand(),
    // model/devices/internal/Parameters.h), or by a plug-in itself, in its window. For what plays the song, what writes its
    // automation while it plays and what remembers the parameter touched last. Message thread only.
    // And a plug-in's value that a program the song's MIDI set set (player/plugins/internal/PluginInstances.h): the song's
    // own, for what plays it alone, which no one touched and which writes no automation.
    struct ParameterListener
    {
        virtual ~ParameterListener() = default;
        virtual void valueSetByHand (const ParameterRef&, float value, bool byPlugin) = 0;
        virtual void valueSetByProgram (const ParameterRef&, float /* value */) {}
    };

    void addParameterListener (ParameterListener*);
    void removeParameterListener (ParameterListener*);
    void tellValueSetByHand (const ParameterRef&, float value, bool byPlugin);
    void tellValueSetByProgram (const ParameterRef&, float value);

    // While one is alive, the values set by hand are one change of many (a preset loaded or tried, a sampler's sound with its
    // settings), for which no automation begins to be written: in Latch and Write (model/automation/AutomationValues.h:
    // AutomationMode) a control moved by itself begins it, not each of these. The mode of the moment, which a
    // ParameterListener reads as it is told a value. Scopes nest. Message thread.
    class ManyValuesSetByHand final
    {
    public:
        explicit ManyValuesSetByHand (Song&);
        ~ManyValuesSetByHand();

    private:
        Song& song;

        JUCE_DECLARE_NON_COPYABLE (ManyValuesSetByHand)
        JUCE_DECLARE_NON_MOVEABLE (ManyValuesSetByHand)
    };

    bool isSettingManyValues() const noexcept { return settingManyValues > 0; }

    // The automation written by hand as the song plays (model/base/internal/AutomationPasses.h), which editing tells of
    // controls grabbed and let go of, and asks what is being written. What plays the song sets it as it begins and takes it
    // off as it goes (nullptr); one at a time; none while nothing plays the song. Message thread.
    void setAutomationPasses (AutomationPasses*);
    AutomationPasses* getAutomationPasses() noexcept { return automationPasses; }
    const AutomationPasses* getAutomationPasses() const noexcept { return automationPasses; }

    // What plays the song (model/base/internal/Playing.h), which editing asks whether it plays and where its playhead is,
    // and tells where to put it. What plays the song sets it and takes it off (nullptr) as it does its AutomationPasses; none
    // while nobody plays it. Reached through a const song too, as what plays a song is no part of it. Message thread.
    void setPlaying (Playing*);
    Playing* getPlaying() const noexcept { return playing; }

    // What the devices that play the song hold of their state outside it (a plug-in's own settings), stored into the
    // song's elements of them, outside the undo history, before the song is saved or copied: a track's devices (by the
    // track's ID, its folder's tracks' too), or every device for 0. What plays the song sets it
    // (player/plugins/internal/PluginInstances.h).
    void setDeviceStateStore (std::function<void (std::uint64_t trackID)> store);
    void storeDeviceStates (std::uint64_t trackID = 0); // what waits to be written first (writePending()); the states, if a store

    // What writes into the song a while after the changes that ask for it, at the next turn of the message loop (a frozen
    // track whose clips changed plays live again: model/mixer/internal/Freeze.h, FreezeKeeper), and writes it at once when
    // asked: before the song is stored (storeDeviceStates(), which every save, autosave and version kept asks first) and
    // before what plays it compiles a plan of it (player/playback/internal/PlaybackSession.h), so that neither takes the song
    // as it was before what is pending. A writer writes nothing while the song's history undoes or redoes a step: it waits for
    // its own turn then. Message thread.
    struct PendingWriter
    {
        virtual ~PendingWriter() = default;
        virtual void writePending() = 0;
    };

    void addPendingWriter (PendingWriter*);
    void removePendingWriter (PendingWriter*);
    void writePending(); // each writer's

    // The files the song plays changed where nothing of the song did, told at once by what changed them: renders of its audio
    // clips newly made (model/arrangement/internal/ClipRenders.h: announceClipRenders()), its project's file and folder moved
    // (model/project/internal/Project.h), or one it plays no more that is to be deleted, which what played it may still be
    // reading (model/versions/VersionsModel.h: deleteBounce()). What plays the song plays the files as they are now from
    // there, before the call returns, and lets go of those it plays no more. A listener begins no undo step, and is never told
    // while the history moves; what waits to be written into the song (writePending()) it may ask for first. A file found
    // written again in its place is told by the record of files (model/engine/AudioFiles.h: FileIdentityListener), not here.
    // Message thread.
    struct PlayedFilesListener
    {
        virtual ~PlayedFilesListener() = default;
        virtual void playedFilesChanged() = 0;
    };

    void addPlayedFilesListener (PlayedFilesListener*);
    void removePlayedFilesListener (PlayedFilesListener*);
    void tellPlayedFilesChanged() const;

    // Whether it shows another song for a while, in place, which goes again as it was (a version opened live:
    // model/versions/VersionsModel.h, openVersion(); the trial that shows it holds the undo history meanwhile:
    // model/commands/internal/Undo.h, Trial::holdHistory()). What changes in it meanwhile is no change of its own: its
    // project keeps its unsaved mark as it was and writes none of it (model/project/internal/Project.h). What hears the
    // start, its project, is told before the flag is set, so that it can take its mark as it is. Message thread.
    void setShowingOther (bool);
    bool isShowingOther() const noexcept { return showingOther; }
    void setShowingHeard (std::function<void (bool showing)> heard) { showingHeard = std::move (heard); }

    // While one is alive, what is written of the song is written outside its undo history: what makes the song another one
    // whole without a step (model/versions/internal/ApplySong.h: makeSongTheSame(), makeSongAsCopied()), and what a maker
    // gives an item before the song holds it. The mode of the moment, which the areas' setters read (model/base/internal/
    // SongValues.h). Scopes nest. Message thread.
    class OutsideHistory final
    {
    public:
        explicit OutsideHistory (Song&);
        ~OutsideHistory();

    private:
        Song& song;

        JUCE_DECLARE_NON_COPYABLE (OutsideHistory)
        JUCE_DECLARE_NON_MOVEABLE (OutsideHistory)
    };

    bool isWritingOutsideHistory() const noexcept { return writingOutsideHistory > 0; }

private:
    std::unique_ptr<SongHistory> history; // before the values, so that it goes after them
    juce::File file, cacheFolder;
    mutable juce::File ownCacheFolder; // in the temporary folder, while no other is given
    int changesOutsideHistory = 0;
    std::map<std::uint64_t, int> deviceChangesOutsideHistory, deviceChangesHeld;
    juce::ListenerList<ParameterListener> parameterListeners;
    int settingManyValues = 0;                    // ManyValuesSetByHand scopes alive
    AutomationPasses* automationPasses = nullptr; // what plays the song owns it
    Playing* playing = nullptr;                   // and this
    juce::ListenerList<PendingWriter> pendingWriters;
    mutable juce::ListenerList<PlayedFilesListener> playedFilesListeners; // told of a song that is only read (a render's)
    std::function<void (std::uint64_t)> deviceStateStore;
    std::function<void (bool)> showingHeard;
    bool showingOther = false;
    int writingOutsideHistory = 0;      // OutsideHistory scopes alive
    std::uint64_t nextID = 1;           // the count of IDs (makeID())
    std::unique_ptr<SongValues> values; // after the history, so that they go first

    JUCE_DECLARE_WEAK_REFERENCEABLE (Song)
    JUCE_DECLARE_NON_COPYABLE (Song)
};
} // namespace phazite
