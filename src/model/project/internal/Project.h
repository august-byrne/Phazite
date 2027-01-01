// SPDX-License-Identifier: AGPL-3.0-or-later
// A Phazite project: a folder that holds the project file and everything the project uses.
#pragma once

#include "model/base/BackgroundJobs.h"
#include "model/base/Song.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/WholeState.h"
#include "model/project/internal/SongLoader.h"

#include <juce_events/juce_events.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <vector>

namespace phazite
{
class ProgressItem;

// A new song, as a new project's starts, as a state (SongState.h): its tempo map, its master and one empty track, numbered by
// the song itself (Schema.h). What createSong() and Project::create() make a song of. Message thread.
SongState makeNewSong();

// A new song, as a new project's starts (Project::create() makes one in a project folder): its tempo map, its track list
// and one empty track, with no undo steps. Its file, if given, is where its audio files' paths start from. For a song
// outside a project: tests' songs, and what is rendered alone.
Song::Ptr createSong (const juce::File& file = {});

// Where new projects go unless the user picks another folder: Documents/Phazite/Projects.
juce::File getDefaultProjectsFolder();

// A song made of a state (a file's, as a project opens: SongLoader.h, readSongFile(); a new song's, makeNewSong(); a
// version's: VersionHistory.h, readCommitState(); another song's), without the frozen files that are gone (on its switches)
// and playing from its start. Its file, if given, is where its audio files' paths start from, and its cache folder where its
// frozen tracks' files are. No undo steps, and nothing told: no listener is there yet. Message thread.
Song::Ptr makeSong (SongState, const juce::File& file = {}, const juce::File& cacheFolder = {});

// The furthest place in beats a song holds anything at, as a file from elsewhere is taken in: a million beats, days of music
// at any tempo (Schema.h: schema::maxBeats, which the song's ranges are described with).
inline constexpr double maxSongBeats = schema::maxBeats;

// The properties the loader takes as switches (SongLoader.h: makeDocumentConsistent()), by their element's type (Schema.h:
// "bool", or "true, or none"):
// whether Phazite leaves one that is off out (none), as their setters do, rather than writing it false; and what one that
// is none means, as Schema.h gives its default (a switch that is on unless it says otherwise can't be left out when off).
// A switch written in another form ("true", "false") is written as Phazite writes it, its value the same.
struct SwitchProperty
{
    const schema::Element* type;
    const schema::PropertyDescription* property;
    bool offIsNone, noneIsOn;
};

const std::vector<SwitchProperty>& getSwitchProperties();

// Whether a text is the one Phazite writes for the number it reads as (model/base/internal/SongText.h: writeValue(), the
// number as readValueNumber() reads it, the loader's reading of a number as every reader's), told from the text alone: a
// whole number's digits (up to 15, no leading zero, not "-0"), or a decimal from 0.001 up of up to six significant digits,
// without an exponent or a leading or trailing zero. False for anything else, which the loader compares by writing the
// number (isSameValue()). For the loader (SongLoader.h) and its tests.
bool isNumberWrittenAsPhazite (const juce::var&);

// Whether an entry of a project's folders is a link that leads elsewhere, which a copy of the project leaves out with what
// it leads to (a symbolic link or a junction: anywhere, or round to the project itself), given what its isSymbolicLink() and
// getLinkedTarget() said. On Windows isSymbolicLink() is true for any reparse point, a folder OneDrive or Dropbox keeps
// among them, whose target is itself: that is the user's, and copied. JUCE workaround W35 (docs/juce-workarounds.md).
bool isLinkElsewhere (const juce::File& entry, bool isSymbolicLink, const juce::File& linkedTarget);

// Whether a folder is a copy a first save or Save As left when Phazite stopped in the middle of it, which the next one into
// that folder moves to the system's trash (Project::moveTo()): named "<name> (saving)", with Phazite's marker in it
// (Project::copyMarkerName) from before this run started, and no project file in it, so never a project the user named so.
bool isLeftoverCopy (const juce::File& folder);

// How a leftover copy is removed, for the tests, which delete it so that a test run fills nobody's trash: null, by moving it
// to the system's trash. Set on the message thread; a removal already running keeps the way it began with.
void setLeftoverCopyRemoval (std::function<bool (const juce::File&)> removal);

//==============================================================================
// The project folder:
//   <name>.phazite   the project file: the song (Schema.h)
//   Audio/           recordings and imported audio
//   Generated/       sounds made by Phazite's generators
//   Renders/         exports: the song, and its stems
//   Backups/         earlier versions of the project file, kept by age (a backup: below, before tellBackupOutcome()), the
//                    autosave, and while a take records, its journal (findTakeJournals())
//   Cache/           frozen tracks' files (model/mixer/internal/Freeze.h) and renders of stretched audio clips (the song's
//                    cache folder). Closing the project deletes what nothing in it uses any more. Only the clips' renders
//                    can always be made again: a frozen track's file may be all that is left of a plug-in this computer
//                    hasn't, so a copy of the project never leaves one behind.
//   Versions/        the versions of the song the user saved, and their branches (model/versions/; Schema.h:
//                    schema::versions), once there is one
//
// Create, open and destroy Projects on the message thread.
class Project : private SongValues::Listener,
                private juce::AsyncUpdater,
                private juce::Timer
{
public:
    static constexpr const char* fileExtension = ".phazite";

    // Creates the folder <parentFolder>/<name> with a new project in it, and saves it. addContent, if given, adds what the
    // project starts with (the starter song, an outline's sections): it goes into that first save, so the project starts
    // without undo steps or unsaved changes. Returns nullptr and sets error if that folder already exists or can't be
    // written.
    static std::unique_ptr<Project> create (const juce::File& parentFolder, const juce::String& name, juce::String& error,
                                            const std::function<void (Song&)>& addContent = {});

    // Opens a saved project. With restoreAutosave it opens the autosaved changes instead (see hasNewerAutosave()); saving
    // then still writes to the project file. An autosave that can't be read gives way to the project file, as it was last
    // saved, and notRestored, if given, says so (known bug 87: the project's own file wasn't even tried).
    static std::unique_ptr<Project> open (const juce::File& projectFile, bool restoreAutosave, juce::String& error,
                                          juce::String* notRestored = nullptr);

    // Opens a project whose file can't be read with a song from elsewhere (its newest backup that reads, or its branch's last
    // commit: model/versions/internal/VersionHistory.h, readLastCommitSong()), as the project's, which a save then writes
    // into its file: unsaved until then.
    static std::unique_ptr<Project> openWithSong (const juce::File& projectFile, SongState song);

    // The newest of the project's backups and its autosave that reads as a song, and the song, loaded as the project's file is
    // (SongLoader.h: readSongText(), against the project's folder); none for none. Other files in Backups/ (another name's
    // autosave, a file put there) are not the project's (a backup: below, before tellBackupOutcome()). Any thread.
    static std::pair<juce::File, std::optional<SongState>> readNewestBackup (const juce::File& projectFile);

    // True if the project has an autosave from a session that ended without saving or closing the
    // project, such as a crash: saving and closing both delete the autosave.
    static bool hasNewerAutosave (const juce::File& projectFile);

    static juce::File getAutosaveFile (const juce::File& projectFile);

    // What the takes recorded in the project write down as they record, for a crash (player/transport/internal/TakeJournal.h):
    // a file each, beside the autosave and named after the project's file as it is ("<name> (recording <when>).jsonl"), so
    // that each project's file finds its own. Those there, by name, but for links to other places; and one that isn't there
    // yet, for the next. Any thread.
    static std::vector<juce::File> findTakeJournals (const juce::File& projectFile);
    static juce::File getNewTakeJournalFile (const juce::File& projectFile);

    // Which of them stay for the project's next opening, as what plays the song says once it has put back the takes that it can
    // (player/transport/internal/TakeRecovery.h: RecoveredTakes::journalsLeft): a first save and Save As copy those along, as
    // the takes' sound files are; and whether one is there, so that an untitled song isn't let go of with a recording that
    // still waits. Message thread.
    void setTakesLeft (std::vector<juce::File> journals);
    bool hasTakesLeft() const;

    static juce::File getCacheFolder (const juce::File& projectFile) { return projectFile.getSiblingFile ("Cache"); }

    // Closing a project discards its autosave: the user has saved, or chosen not to.
    ~Project() override;

    Song& getSong() const noexcept { return *song; }

    // The song's count of its IDs as it was opened (Song::getIDCount()), what the file it was read from holds: whatever was
    // added to the song since has a later one.
    std::uint64_t getIDCountAsOpened() const noexcept { return idCountAsOpened; }

    const juce::File& getFile() const noexcept { return file; }
    juce::File getFolder() const { return file.getParentDirectory(); }
    juce::File getAudioFolder() const { return getFolder().getChildFile ("Audio"); }
    juce::File getGeneratedFolder() const { return getFolder().getChildFile ("Generated"); }
    juce::File getRendersFolder() const { return getFolder().getChildFile ("Renders"); }
    juce::File getBackupsFolder() const { return getFolder().getChildFile ("Backups"); }
    juce::File getCacheFolder() const { return getCacheFolder (file); }

    // Whether the user kept a sound in Generated (keepSoundInProject(), model/generator/SoundRecipes.h), which no change of the
    // song says: an untitled project isn't let go of with one before the user has said so. Message thread.
    bool hasKeptSounds() const;

    // Whether the project holds anything it didn't hold when it was opened (with Phazite's parts added) or last saved,
    // leaving out what isn't a change (isUncountedProperty()). Compares the project with a copy at most once after each
    // change. Message thread only.
    bool hasUnsavedChanges();

    // As hasUnsavedChanges(), with its plug-ins' settings taken from them as a save takes them and the whole song compared
    // with what was saved, rather than trusting what the plug-ins said: many say their settings changed when nothing did
    // (a VST3's setDirty() as its window opens). What closing the project asks before it asks to save; none found, there
    // are none from then on. Message thread only.
    bool checkUnsavedChanges();

    // Saves to the project file. A copy of the previous version goes into Backups/ first (a backup: below), and the
    // new file only replaces the old one once it has been written completely. What is being tried in place (Swap) is kept
    // first, as its own undo step (model/commands/internal/Undo.h: Trial).
    juce::Result save();

    // Told, on the message thread, when a save (save(), or Auto Save's) couldn't make its backup, which the save goes on
    // without: once, until a backup is made again (known bug 40); as the project closes, into the log instead.
    std::function<void (const juce::String& message)> onBackupFailed;

    // Where the song stands in its versions (Schema.h: versionsBranch, versionsBase), written into the project file as the
    // versions move them (versionsMoved(), below): told, on the message thread, when that write failed, once until one
    // works; the next save, Auto Save's too, writes them then, and the autosave holds them. And whether the file holds them as
    // the song has them (nothing waits to be written, nor is being written), for tests.
    std::function<void (const juce::String& message)> onVersionsNamesFailed;
    bool hasVersionsNamesWritten() const;

    // Whether the names' writer's thread is writing them into the file now, which the autosave waits for; with isAutosaving(),
    // what a test waits for before it copies the project's folder, as Save As waits before it copies.
    bool isWritingVersionsNames() const;

    // Writes the autosave if anything changed since the last save or autosave: after the versions' names, if they are written.
    juce::Result autosave();

    // Whether anything changed since the last save or autosave: what autosave() would write. Message thread only.
    bool hasChangesToAutosave();

    // As autosave(), with the song's state taken here (SongState.h: getSongState(), a cheap copy of each area's value), and its
    // tree, its text and its file made and written from it on a background thread, so that the window and what is played
    // don't wait for it (docs/archive/performance-audit.md, U2): an edit made after this, while the file is written, is no part
    // of it. Nothing while one is being written, or the versions' names, whose file would be the newer (hasNewerAutosave()).
    // Whether the last one failed is told once, by takeAutosaveFailure(), and its changes are written again at the next.
    void autosaveInBackground();
    bool isAutosaving() const;
    bool takeAutosaveFailure();

    // Auto Save (AutosaveTimer::setAutoSave()): as save(), into the project file, with the song's state taken here and its
    // tree and text made and written on a background thread as autosaveInBackground() writes, so that the window and what
    // plays don't wait for it; the previous file into Backups/ at most every backupMinutes (the first one at once), so that
    // the backups keep the project as it was then and not each second of it. Nothing while a write is under way, or with
    // nothing to save. Then, once isAutosaving() is false, finishBackgroundSave() takes in what was written: the project is
    // saved, unless it changed since its state was taken; false if the write failed, which leaves its changes to save again.
    // And how many changes the project has had, to tell when they stop.
    void saveInBackground();
    bool hasBackgroundSave() const noexcept { return backgroundSave.has_value(); }
    bool finishBackgroundSave();
    juce::int64 getChangeCount() const noexcept { return changeCount; }
    static constexpr int backupMinutes = 10;

    // When the autosave was last written, whole, be it the one it was restored from, for the window to say so; none since it
    // opened as last saved, whatever a crash left there, or was last saved (which deletes it). Message thread only.
    std::optional<juce::Time> getLastAutosave() const;

    // Save As: saves the project as it is now, unsaved changes included, as a new project <parentFolder>/<name> with copies
    // of its Audio, Generated, Renders and Cache folders, of the takes left for its next opening (setTakesLeft()) and its
    // versions, copied as moveTo() copies them (below: in the background, its versions last by what writes them, into
    // "<name> (saving)" until it is whole, Cancel leaving nothing);
    // then, once that folder has its name, the song (its plug-ins' own states stored first) written into the new project's
    // file there. This project and its file stay as they are. Calls back on the message thread, once, with what came of it
    // and the new project's file (none for a failure, which leaves nothing at the new place: the folder exists, a file
    // can't be copied, the disk is full). Returns the copy, as moveTo() does, whose deletion cancels it without calling back;
    // nothing, having called back with why, when it couldn't begin. Message thread; the project must outlive what it returns.
    std::unique_ptr<ProgressItem> saveCopyAs (const juce::File& parentFolder, const juce::String& name,
                                              std::function<void (const juce::Result&, const juce::File& newFile)> onFinished);

    // Saves the project, unsaved changes included, as <parentFolder>/<name> with copies of its Audio, Generated, Renders and
    // Cache folders and its versions, and goes on there with its undo history: the first save of a project kept with the
    // unsaved ones until then (model/project/internal/UnsavedProjects.h), which asks where it goes. The folders are copied
    // into "<name> (saving)" beside, which takes the project's folder's name once it is whole, and only then does the project
    // move there and save: until then it stays where it was, and nothing that looks like a project is left half made. The
    // folder it was in stays as it is, for its owner to delete once the project has closed (files in it may be open until
    // then). It calls back with what came of it, on the message thread, once: a failure changes nothing (that folder exists,
    // or something can't be written). The folders are copied on a background thread, however few bytes they hold (known
    // bug 90: the message thread copied gigabytes of recordings; and a small project's copy on the message thread waited
    // for the history's writes and failed at the first file another program held a moment), which this returns as a
    // ProgressItem (model/base/Progress.h), with its progress, whose deletion cancels it, leaving nothing behind and
    // without calling back. Nothing, having called back with why, when the copy couldn't begin (the folder exists, or can't
    // be made). Message thread; the project must outlive what it returns.
    // The copy takes no link inside those folders, nor what it leads to (isLinkElsewhere()); a clip's render in the Cache
    // folder that goes or changes while it copies is left behind, as Phazite renders it again, and nothing else is (a frozen
    // track's file may be all that is left of a plug-in). Its "(saving)" folder holds a marker file (copyMarkerName), which
    // proves it Phazite's: the next first save or Save As into that folder moves one a run that crashed left there (marked
    // before this run started, with no project file in it) to the system's trash, in the background, and nothing else.
    // Its versions are copied last, by what writes them (setVersionsCopier()), so that nothing is written into the folder
    // the project leaves after they were copied (known bug 169); their bytes count with the rest's in the progress, and
    // Cancel stops their copy too. A file another program holds a moment (an antivirus, the indexer) is tried again for a
    // second or so before the save fails, saying which file.
    std::unique_ptr<ProgressItem> moveTo (const juce::File& parentFolder, const juce::String& name,
                                          std::function<void (const juce::Result&)> onFinished);

    // How a first save or Save As copies the project's Versions folder, given by what writes into it, its song's history
    // (model/versions/internal/VersionHistory.h: makeVersionsCopier()). copy() runs what it is given on the writer's own
    // thread, after every write it was given before, holding every write asked for after until end(), and calls back on the
    // message thread with what came of it. end(), once the move is over, moved or not. Without one, the folder is copied
    // with the rest.
    struct VersionsCopier
    {
        std::function<void (std::function<juce::Result (const BackgroundJobs::ShouldStop&)>, std::function<void (const juce::Result&)>)>
            copy;
        std::function<void()> end;
    };

    void setVersionsCopier (VersionsCopier copier) { versionsCopier = std::move (copier); }
    static constexpr const char* copyMarkerName = ".phazite-saving"; // not user text: a file's name

    // For tests: the time backups are made and thinned by, in milliseconds since 1970, which a test moves through days and
    // weeks without waiting (with each saved version's time, its file's modification time, set as it goes); 0: the
    // computer's clock. Message thread.
    static void setBackupTime (juce::int64 now);

private:
    Project (Song::Ptr, const juce::File&);

    Song::Ptr song;
    const std::uint64_t idCountAsOpened;
    std::vector<juce::File> takesLeft; // setTakesLeft()
    juce::File file;
    int changesOutsideHistory = 0; // the song's count of them as it was last compared (a plug-in's own changes)

    // While the song shows another (a version open: Song::isShowingOther()), what changes in it is none of the project's: its
    // changes aren't counted (changeCount), and the plug-ins' own changes made meanwhile are left out of the song's count of
    // them (getOwnChangesOutsideHistory()): those made while it showed another, and the song's count as it began to.
    int outsideWhileShowing = 0, outsideAtShowing = 0;
    int getOwnChangesOutsideHistory() const;

    class BackgroundWriter; // one file at a time; its destructor waits for the one under way
    std::unique_ptr<BackgroundWriter> autosaveWriter;
    VersionsCopier versionsCopier; // setVersionsCopier()'s

    // The copies a save that never finished left beside one, moved to the trash in the background as the next first save or
    // Save As goes there (Project.cpp: removeLeftoverCopies()).
    mutable BackgroundJobs leftoverRemovals { "Phazite leftover copies", 1, juce::Thread::Priority::low };
    bool changedSinceSave = false, changedSinceAutosave = false, isWriting = false;
    juce::int64 autosavedAt = 0; // when autosave(), or what it was restored from, last wrote it, in ms since 1970; 0 for none

    // A save in the background: the song's state it writes (SongState.h: what the writer's thread writes the tree and the
    // text of), the saved copy once it is written; and the counts of the changes as it was taken; when the project file was
    // last backed up (milliseconds since 1970); and the changes counted since the project opened. None while none is under way.
    std::optional<SongState> backgroundSave;
    juce::int64 changesAtBackgroundSave = 0, backedUpAt = 0, changeCount = 0;
    int outsideAtBackgroundSave = 0;

    // The song as it was when the project was opened, with Phazite's parts added, or last saved: its state (SongState.h), what
    // the file holds. While the project has no unsaved changes, a notification only marks what changed (mayHaveChanged, and
    // each area's marks below), and hasUnsavedChanges() and autosave() compare what was marked with this copy, once, area by
    // area, each by identity first (an area the session hasn't changed since shares its root with this one), each item by
    // its ID (docs/archive/performance-audit.md, U3); after many notifications of an area, the area whole. Never changed: a
    // state holds values alone. No song at all while the project file doesn't hold the song that was opened (a restored
    // autosave, or a song from elsewhere: forgetSavedState()): then the song is unsaved, whatever it is compared with, until
    // it is saved.
    std::optional<SongState> savedState;
    bool mayHaveChanged = false;

    // A store of the devices' states, which writes the store without a notification (compareStoredStates()): the tracks and
    // the master compared whole (WholeState.h: holdSameChannels()).
    bool channelsToCompare = false;
    void clearToCompare();

    // The clips whose notes and controllers' values changed (SongValues.h), compared with savedState's values when asked
    // (holdSameNotes()). A clip taken out of the song compares as its track does, which notified.
    std::vector<ClipID> notesToCompare;
    void clipNotesChanged (const std::vector<ClipID>&) override;

    // What the values' listener told of the clips (SongValues.h: Listener::clipsChanged()), compared with savedState when
    // asked: each clip changed in place (a property, a warp marker), with the track it was told on, against the saved copy's
    // clip of its ID (holdSameClip()); and each track a clip was added to, taken out of or moved on, and each whose clips came
    // in another order, whole (holdSameTrackClips()). Bounded: past mostToCompare clips, the track each was
    // on, whole. A clip gone compares as its track does; a track gone as what it was taken out of, which notified.
    std::map<ClipID, TrackID> clipsToCompare;
    std::set<TrackID> tracksToCompare;
    bool comparingClipsWhole = false; // past mostToCompare: each one's track whole
    void clipsChanged (const std::vector<SongValues::ClipChange>&, const std::vector<TrackID>& reordered) override;

    // The tempo map changed (SongValues.h: Listener::tempoMapChanged()): compared with savedState's when asked, as one value
    // (WholeState.h: holdSameTempoMap()), so that a tempo changed and changed back is saved again.
    bool tempoToCompare = false;
    void tempoMapChanged() override;

    // The chord lane changed (SongValues.h: Listener::chordLaneChanged(); a lane placed or taken away too): compared with
    // savedState's when asked, as one value with whether each has a lane (WholeState.h: holdSameChordLane()), so that a chord
    // changed and changed back is saved again.
    bool chordLaneToCompare = false;
    void chordLaneChanged() override;

    // What the song holds of its own changed (SongValues.h: Listener::songOwnChanged(), songStandingChanged()): its own value
    // (the outline, the notes, the numbering, patterns' speed, a merge waiting) and the key set last, each counted as a change,
    // and compared with savedState's kept values when asked (isSongOwnAsSaved(); SongOwnArea.h: holdSameSongOwn()), so that notes
    // changed and changed back are saved again. Where the song stands in its versions is no change: its names go into the project
    // file in the background (versionsMoved()). What it keeps of how it plays and shows (the loop, the grids:
    // songOutsideChanged()) counts nothing.
    bool songOwnToCompare = false;
    void songOwnChanged (const SongOwnChange&) override;
    void songStandingChanged (bool lastKey, bool versionsNames) override;
    void markSongOwnChanged(); // counted, and compared when asked

    // The curves that changed, by their parameters (SongValues.h: Listener::curvesChanged()): compared with savedState's when
    // asked, each as a value, and the curves' order with it (WholeState.h: holdSameCurve(), holdSameCurveOrder()), so that a
    // point moved and moved back is saved again. Bounded: past mostToCompare of them, every curve (holdSameCurves()).
    std::vector<ParameterRef> curvesToCompare;
    bool comparingCurvesWhole = false;
    void curvesChanged (const std::vector<ParameterRef>&) override;
    void clearCurvesToCompare(); // clearToCompare()'s

    // The MIDI links changed (SongValues.h: Listener::midiLinksChanged()): compared with savedState's when asked, as one value
    // (WholeState.h: holdSameMidiLinks(): none is none), so that a link taken away and made again as it was is saved again.
    bool midiLinksToCompare = false;
    void midiLinksChanged() override;

    // The sections changed (SongValues.h: Listener::sectionsChanged()): compared with savedState's when asked, as one value
    // (WholeState.h: holdSameSections(): none is none), so that a section changed and changed back is saved again.
    bool sectionsToCompare = false;
    void sectionsChanged (const std::vector<SectionID>&) override;

    // The modulators and macros that changed, by their IDs, and the owners whose modulators came in another order
    // (SongValues.h: Listener::modulationChanged()): compared with savedState when asked,
    // each against the saved copy's of its ID, as values (WholeState.h: holdSameModulator(), holdSameModulatorOrder()), so
    // that a macro turned and turned back is saved again. Bounded: past mostToCompare of them, the song's
    // modulation whole (holdSameModulation()).
    std::vector<ModulatorID> modulatorsToCompare;
    std::vector<ModulatorPlace> modulatorOwnersToCompare;
    bool comparingModulationWhole = false;
    void modulationChanged (const std::vector<SongValues::ModulationChange>&, const std::vector<ModulatorPlace>& reordered) override;
    bool areModulatorsAsSaved() const;

    // The sends that changed, by their IDs, and the tracks a send was added to, taken out of or came to and from, and those
    // whose sends came in another order (SongValues.h: Listener::sendsChanged()): compared with
    // savedState when asked, each against the saved copy's of its ID, as values (WholeState.h: holdSameSend(),
    // holdSameTrackSendOrder()), so that a level turned and turned back is saved again, and a send taken out and put back at
    // another place before the comparison compares by where it is among its track's. Bounded: past
    // mostToCompare of them, the sends whole (holdSameSends()), as the whole comparison compares them.
    std::vector<DeviceID> sendsToCompare;
    std::vector<TrackID> sendTracksToCompare;
    bool comparingSendsWhole = false;
    void sendsChanged (const std::vector<SongValues::SendChange>&, const std::vector<TrackID>& reordered, const SongSends& now) override;
    bool areSendsAsSaved() const;

    // The devices, containers and chains that changed, by their IDs, and the owners (a channel, a container, a chain) that one
    // was added to, taken out of or came to and from, and those whose devices came in another order (SongValues.h:
    // Listener::devicesChanged()): compared with savedState when asked, each against the
    // saved copy's of its ID, as values (WholeState.h: holdSameDevice(), holdSameDeviceOrder(), each a look in the two
    // values by its ID), its place too, so that a knob turned and turned back is saved again, and a device taken out and put
    // back at another place before the comparison compares by where it is among its owner's.
    // Bounded: past mostToCompare of them, the song's devices whole.
    std::vector<DeviceID> devicesToCompare;
    std::vector<DevicePlace> deviceOwnersToCompare;
    bool comparingDevicesWhole = false;
    void devicesChanged (const std::vector<SongValues::DeviceChange>&, const std::vector<DevicePlace>& reordered,
                         const SongDevices& now) override;
    bool areDevicesAsSaved() const;

    // The devices and chains whose entries in the devices' store changed, by their IDs (SongValues.h:
    // Listener::deviceStoreChanged()): counted as a change where the song's entries changed
    // of an item the song holds (a held value alone, and an answer written for a device a step took away, count nothing),
    // and compared with savedState when asked, each against the saved copy's entries of its ID, as values (WholeState.h:
    // holdSameDeviceStore()), so that a knob a plug-in's window turned and turned back is saved again. A plug-in's own change
    // in its window counts besides, as the song counts it (getOwnChangesOutsideHistory()). Bounded: past
    // mostToCompare of them, the tracks and the master whole.
    std::vector<DeviceID> storeToCompare;
    bool comparingStoreWhole = false;
    void deviceStoreChanged (const std::vector<SongValues::DeviceStoreChange>&, const DeviceStore& now) override;
    bool isDeviceStoreAsSaved() const;

    // The tracks, folders and master that changed, by their IDs (the master by a flag of its own: its ID may be given
    // anew), and the lists (a folder's, by its ID; the top list's, TrackID()) a track was added to, taken out of, or whose
    // tracks came in another order (SongValues.h: Listener::tracksChanged()); and the tracks whose
    // switches changed (trackSwitchesChanged(): a mute toggled outside the history counts, as its property did). Counted as
    // a change, and compared with savedState when asked, never as they are told: as values (WholeState.h: holdSameTrack(),
    // holdSameMaster(), holdSameTrackList()), a track found in the song's kept values and the saved copy's by its ID (one
    // look each, however many tracks the song has: countTrackElementsWalkedWithSaved()), its value and its switches against
    // the saved copy's of its ID (so that a mute toggled and toggled back is saved again), and each list's tracks in their
    // order. Bounded: past mostToCompare of them, the tracks and the master whole. The view
    // (tracksViewChanged()) counts nothing.
    std::vector<TrackID> trackOwnToCompare, trackListsToCompare;
    bool masterOwnToCompare = false, comparingTracksWhole = false;
    void tracksChanged (const std::vector<TrackChange>&, const std::vector<TrackID>& reordered, const SongTracks& now) override;
    void trackSwitchesChanged (const std::vector<TrackSwitchChange>&, const TrackSwitches& now) override;
    bool markTracksChanged(); // counted, as markChanged() counts a change; whether to note what to compare
    void clearTracksToCompare();
    bool areTracksAsSaved() const;

    // What each area marked compared with savedState's values (compareWithSavedState()'s list, a line for each area): true
    // where nothing of it was marked.
    bool areNotesAsSaved() const;
    bool areClipsAsSaved() const;
    bool isTempoMapAsSaved() const;
    bool isChordLaneAsSaved() const;
    bool isSongOwnAsSaved() const;
    bool areCurvesAsSaved() const;
    bool areMidiLinksAsSaved() const;
    bool areSectionsAsSaved() const;

    // Whether a clip of the song is as savedState holds it, all it holds (its properties, its track, its warp markers, its
    // notes and controllers' values), and whether a track holds the clips savedState's does, in the same order: the song's
    // values against savedState's, by their IDs (WholeState.h: holdSameClip(), holdSameTrackClips()). A clip gone, or on
    // a track compared whole anyway, compares as that track does.
    bool holdSameClip (ClipID, const SongState& now) const;
    bool holdSameTrackClips (TrackID, const SongState& now) const;
    bool isTrackComparedWhole (TrackID) const; // a track the song holds, with the tracks whole (channelsToCompare)

    void setSavedState (SongState);

    // What a store of the plug-ins' states wrote into the song without notifying (storeForSaving() while isWriting) where
    // the project file doesn't get it (Save a Copy As, an autosave, a save whose write fails): the tracks and the master
    // compared whole at the next check, as a plug-in may have changed its state without saying so. Kept while the project
    // has unsaved changes, for a save in the background that may yet make an older copy the saved one.
    void compareStoredStates();

    void setFile (const juce::File&); // the project file from now on, the song's too

    // The copy of moveTo() and saveCopyAs(): the folder <parentFolder>/<name> found (or, with why, nothing), and the project's
    // folders copied into "<name> (saving)" beside it in the background (FolderCopy); then, on the message thread, what makes
    // a project of it (finishing, given the copy and the folder it becomes, which puts it in its place or fails, leaving
    // nothing), and the call back with what came of it and that folder.
    class FolderCopy;
    using CopyFinishing = std::function<juce::Result (const juce::File& copy, const juce::File& folder)>;
    using CopyFinished = std::function<void (const juce::Result&, const juce::File& folder)>;
    std::unique_ptr<ProgressItem> startFolderCopy (const juce::File& parentFolder, const juce::String& name, CopyFinishing, CopyFinished);

    // The end of moveTo(): its copy put in the folder's place, and the project saved there. And of saveCopyAs(): its copy put
    // in the folder's place, and the song written into the new project's file there.
    juce::Result finishMoveTo (const juce::File& copy, const juce::File& folder);
    juce::Result finishCopyAs (const juce::File& copy, const juce::File& folder);

    // A backup: the project file into Backups/, unless the newest backup holds the same, named and dated by when that version
    // was saved (its file's modification time): "<project> YYYY-MM-DD HH-MM-SS.phazite", and "_2", "_3"... after the time
    // for more of one second, which come after it. Only files so named are the project's backups, and only they are compared
    // and thinned: anything else there stays. Then the backups thinned by age, as Local History is (model/base/KeptByAge.h:
    // every one of the last two hours, the newest of each hour for a day, the newest of each day for 30 days), and the
    // newest of those older than that kept as well: a version's time is when it was saved, so the file a project opened
    // with after a month away is already older than that as it is backed up, and stays the one the project can go back to.
    // The autosave is no backup and stays.
    // The work of it runs on the writer's thread (Project.cpp: backUpProjectFile()), before the write that replaces the file,
    // never on the message thread: a save in the background's before its own write there, which holds nothing; a save by
    // hand's before it writes, which the message thread waits for (as long as the copy takes, a held file tried again for a
    // second or so). The message thread tells what came of it, once the writer is done (tellBackupOutcome(): a failure once
    // until a backup is made again; as the project closes, into the log alone). A close waits for a backup under way as it
    // waits for the write after it: the copy is whole or not there.
    void tellBackupOutcome();
    bool backupFailed = false; // told until a backup is made again

    // Where the song stands in the project's versions (Schema.h: versionsBranch, versionsBase), which the versions move without
    // an undo step and without an unsaved change (a version saved, a branch made or switched to): written into the project
    // file in the background (namesWriter: the file as it was saved but for them, so no backup is made of it), while the song
    // has no unsaved change, once no other write of the file is under way; while it has one, by the next save, and by the
    // next autosave (marked as a change to autosave). A write that fails leaves them pending (namesPending), which the next
    // save (Auto Save's too) writes, and is told once (onVersionsNamesFailed). So that the file always says which version
    // the song in it grew from, and an untouched project stays saved. Written at once as the project closes, if it still
    // waits. Message thread.
    std::unique_ptr<BackgroundWriter> namesWriter;
    bool namesPending = false, namesWriting = false, namesFailed = false;
    void versionsMoved();
    void writeVersionsNames();
    bool takeNamesWritten(); // a names write under way finished, before another write or copy of the file: pending if it failed
    void tellNamesFailed();  // once, until a write of them works
    void handleAsyncUpdate() override;
    void timerCallback() override;       // a names write under way, or one waiting for another write of the file, looked at
    void rememberSavedState();           // the song as it is now
    void rememberSavedState (SongState); // or a state of it taken since its last change (what save() wrote)
    void forgetSavedState();             // the project file doesn't hold the song: unsaved until a save
    void compareWithSavedState();

public:
    // How many elements the comparisons with the saved copies looked at since the program started (each element compared
    // whole counts, with each of its elements): what the performance tests count (tests/PerformanceGateTests.cpp). Message
    // thread.
    static juce::int64 countElementsCompared();

    // How many trees (ElementTree.h: countTreesMade()) the writers' threads of a save in the background, an autosave and the
    // names made since the program started, as they wrote a file: what the speed gates count of a save's path. Any thread.
    static int countTreesMadeByWriters();

    // How many tracks the comparison of the tracks with the saved copy looked at since the program started (areTracksAsSaved(): a
    // track or a list found by its ID in the song's kept values or the saved copy's, one each), for the same tests. Message
    // thread.
    static juce::int64 countTrackElementsWalkedWithSaved();

    // How many notifications since the last comparison are compared one by one; past them, each one's track whole.
    static constexpr size_t mostToCompare = 64;

    // What the comparison of the whole song with the saved copy says (WholeState.h: holdSameSong(): what isn't a change, as
    // Schema.h says, left out: view state, how the song plays, its next ID, where it stands in its versions), which
    // hasUnsavedChanges() works out comparing only what notified since; false while there is no saved copy. For tests, and
    // closing's check (checkUnsavedChanges()). And, for tests, the song as it is now taken as the saved copy, as a save takes
    // it, but nothing stored nor written: its changes from here on compared with it. Message thread.
    bool isWholeAsSaved() const;
    void takeAsSavedForTests();

    // For tests: what the writer's thread calls as each of its writes begins (a save's in the background, an autosave's),
    // before it makes the song's tree from the state it was handed, so that a test can hold the write there until it lets it
    // go, and what the message thread does meanwhile happens while the write is under way, for certain. None by default; set
    // once a write under way is over (it waits for it, so a hold is let go first). Message thread.
    void setWriteStartForTests (std::function<void()>);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Project)
};

//==============================================================================
// Autosaves a project while it has unsaved changes, on a background thread (Project::autosaveInBackground()): the first
// time soon after the first change, then once changes have waited a few minutes, and at once when a recording begins, so
// that what it records comes back after a crash on the tracks it was recorded on (player/transport/internal/
// TakeRecovery.h), and when it ends (what a crash would lose most of). Never else while recording: the recording isn't in
// the song until it ends. While the song plays, it waits for it to stop, for at most maxWaitWhilePlayingSeconds.
class AutosaveTimer : private juce::Timer
{
public:
    explicit AutosaveTimer (Project&, int intervalSeconds = 120, int firstDelaySeconds = 15);
    ~AutosaveTimer() override;

    // Called once when failuresToReport autosaves (or auto saves) in a row have failed (docs/archive/performance-audit.md, R7);
    // and whether they have, until one works, which the status bar says.
    std::function<void()> onRepeatedFailures;
    static constexpr int failuresToReport = 3;
    bool hasFailedRepeatedly() const noexcept { return failures >= failuresToReport; }
    static constexpr int maxWaitWhilePlayingSeconds = 600;

    // Auto Save, as VS Code's files.autoSave "afterDelay": while on (for a project with a file of its own), the project saves
    // itself autoSaveDelayMs after its last change (Project::saveInBackground()), in place of autosaving for a crash; while
    // the song plays, at most every playingSaveSeconds; never while it records, halfway through a drag (a Gesture) or while
    // something is tried in place (a Trial: model/commands/internal/Undo.h), and at once as a recording begins and as it ends.
    void setAutoSave (bool);
    bool isAutoSaving() const noexcept { return autoSave; }
    static constexpr int autoSaveDelayMs = 1000, playingSaveSeconds = 10;

    // Before either writes, the plug-ins whose states may have changed are asked for them at once, and the write waits for
    // their answers without keeping the message thread (player/plugins/internal/PluginInstances.h; known bug 89). Called after
    // a write that holds an older state of some plug-ins than theirs (one that didn't answer in time, or whose helper went),
    // with their names, once for each change of that list.
    std::function<void (const juce::StringArray& plugins)> onOlderPluginStates;

    // What it does at each of its ticks (four a second), done now: for tests, which hold the clock it reads its waits by
    // (devices/core/Clock.h) and tick it as they move the clock on.
    void tickNow() { timerCallback(); }

private:
    Project& project;
    const int intervalSeconds, firstDelaySeconds;
    juce::uint32 changedSince = 0; // when the timer first saw a change not yet autosaved (devices::Clock's millisecond counter), or 0
    bool autosavedOnce = false;
    bool wasRecording = false, wasAutosaving = false;
    bool recordingBegins = false; // until what was unsaved as it began is written
    int failures = 0;             // in a row
    bool autoSave = false;
    juce::int64 lastChangeCount = 0;
    juce::uint32 lastChangeAt = 0, savedAt = 0; // devices::Clock's millisecond counter
    bool saveDue = false;                       // Auto Save's, waiting for the plug-ins' states
    juce::StringArray toldOlder;                // the plug-ins onOlderPluginStates last named

    void timerCallback() override;
    bool havePluginStates(); // the plug-ins that may have changed asked, and answered
    void tellOlderPluginStates();
};
} // namespace phazite
