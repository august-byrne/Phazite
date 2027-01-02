// SPDX-License-Identifier: AGPL-3.0-or-later
// The open project, as commands, panels and dialogs find it: what is selected in it, by IDs, the time range selected across
// tracks, its undo history, and what changes in it. The app's ProjectSession owns the one ProjectContext and is the only
// code (besides tests) that opens a song in it. Views listen to it, to show another project or none. Message thread
// only. The model, the app and tests reach the open song, the selection and the range selection through
// internal/ProjectContext.h; model code given the selection may read selection.getSong(), the same song.
#pragma once

#include "model/arrangement/SongRange.h"
#include "model/arrangement/SongSelection.h"
#include "model/base/IDs.h"
#include "model/base/ParameterRef.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

namespace phazite
{
class PlayerMaker;
class SongHistory;

// What holds the window's input while work runs (an audio file's work, model/arrangement/internal/AudioWork.h; a hold for
// work to come, ProjectContext::holdForWork()): the app's one (src/app/InputHold.h), which the context hands both
// (ProjectContext::setInputHolder()); none in most tests. Each holdInput() is matched by a releaseInput(); holds are counted.
class InputHolder
{
public:
    virtual ~InputHolder() = default;
    virtual void holdInput() = 0;
    virtual void releaseInput() = 0;
};

// Which items of one kind a group of changes was in: those it names, each once, or, after a change that couldn't be tied
// to its items, any of them.
template <typename ItemID>
struct ChangedItems
{
    std::vector<ItemID> named {};
    bool any = false;

    bool mayInclude (ItemID id) const { return any || std::find (named.begin(), named.end(), id) != named.end(); }
};

// What changed in the open project's song, in groups, for views to show it again. Changes made at once (in one turn of
// the message loop) come together, after it, or before a frame of a time-line editor's own drag (tellChangesNow()). View
// state (model/base/internal/Schema.h), such as how tall a track shows, is no change to the song: it has a group of its own.
// A drag can change the song as often as the mouse moves: views that take long to show a change show the last one at their
// next timer tick instead. A view of many items (the mixer's strips, the playlist's clips, the automation lanes) shows again
// only those a change was in, as the groups name them. A group's items name only what changed itself: what a view works out
// from other items (a channel silenced by another's solo, the name of the bus a channel goes into) it reads again where its
// group changed.
struct SongChanges
{
    bool tracks = false;     // tracks added, deleted, moved or changed
    bool devices = false;    // devices or sends added, deleted, moved or changed
    bool clips = false;      // clips added, deleted or changed, their notes included
    bool automation = false; // automation points added, moved or deleted
    bool modulation = false; // modulators and macros added, deleted or changed, and what they modulate
    bool sections = false;   // sections added, deleted or changed
    bool chords = false;     // the chord lane's chords and keys, and the key set last on a track (model/chords/ChordModel.h)
    bool tempo = false;      // the tempo or the time signature
    bool view = false;       // how tracks show: their heights, collapsed and pinned ones, drum rows, automation lanes (view state)
    bool notes = false;      // the project's notes (model/project/ProjectContents.h)
    bool midiLinks = false;  // MIDI links made or removed (model/midi/MidiLinkModel.h)
    bool loop = false;       // the loop: whether it is on, where it is (or was, while it is off), and whether Record punches into it

    // The song's version (ProjectContext::getSongVersion()) once these changes were made, as they were taken to be told: what
    // a view keeps by the version, told of changes that alter none of it, holds at this one (ui/timeline/KeptSong.h:
    // keepIfReadSince()), whatever a listener told before it changed meanwhile, which the next changes tell.
    int version = 0;

    // Whether any group is set, and whether the loop's is the only one (a loop dragged along a ruler tells one at each move,
    // which a view that shows nothing of the loop needn't answer). Each group is named in both.
    bool any() const noexcept { return loop || anyButLoop(); }
    bool isLoopAlone() const noexcept { return loop && ! anyButLoop(); }

    bool anyButLoop() const noexcept
    {
        return tracks || devices || clips || automation || modulation || sections || chords || tempo || view || notes || midiLinks;
    }

    // With clips: the clips added, changed (their notes included) or removed, and the tracks they were on or went to (both of
    // a clip moved to another track).
    ChangedItems<ClipID> changedClips {};
    ChangedItems<TrackID> clipTracks {};

    // With devices: the channels (tracks, folders and the master) whose devices or sends changed, and the channels
    // those sends go to; any of them after a plug-in's helper went or one was reloaded, and after a change of where sound can
    // go (a send added or removed, a sidechain's source), which what each strip shows of its routing follows.
    ChangedItems<TrackID> deviceChannels {};

    // With tracks: the tracks, folders and the master added, taken out or changed (their own properties, their mute,
    // frozen switch or automation mode); any of them after tracks came in another order (which moved isn't told, only the
    // lists they are in), after a solo, which changes whether every other track is heard, after the master was given another
    // ID, and after a track came, went or was renamed, or an instrument came, went or was given another sound: what a track
    // without a name of its own is called hangs on the others' names. It names the tracks that changed, not those whose shown
    // values derive from them (a folder recoloured or moved changes its tracks' rows: their depth and folder colours), so a
    // view of rows reads its rows again whenever the group is set and uses the names only for what belongs to a track alone.
    ChangedItems<TrackID> changedTracks {};

    // With automation: the parameters whose curves changed (model/base/ParameterRef.h): a point added, moved, bent or
    // taken out, a curve added or taken out, or given another parameter (both named). An automation lane shows its
    // parameter's curve, whichever track it is under, so it matches itself by its parameter alone.
    ChangedItems<ParameterRef> changedCurves {};

    // With modulation: the modulators and macros added, taken out or changed (by their IDs, as the devices' view keys its
    // slots), and the channels they were on and are on (the master's by its ID; a container's macro by its container's
    // channel).
    ChangedItems<ModulatorID> changedModulators {};
    ChangedItems<TrackID> modulatorChannels {};

    // With sections: the sections added, taken out or changed; any of them after a change of their order alone.
    ChangedItems<SectionID> changedSections {};
};

class ProjectContext
{
public:
    // Hears when another project is open, or none, at once: before a project that closes goes. And what changes in it.
    // IDs (model/base/IDs.h) name the items of one project, and another project's items can have the same ones, so
    // views forget what they show by ID when the project changes.
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void projectChanged() = 0;
        virtual void songChanged (const SongChanges&) {}

        // The project's versions, its branches or the changes since its last version may have changed
        // (model/versions/VersionsModel.h): at most a few times a second.
        virtual void versionsChanged() {}

        // MIDI learn started or ended for a parameter, or a link learned (model/midi/MidiLinkModel.h): at once.
        virtual void midiLearnChanged() {}

        // An AI client began editing the song on its branch, made a change there, or stopped
        // (model/scripting/AssistantEdits.h: getAssistantEditing()): at once.
        virtual void assistantChanged() {}

        // A check of the mix began, ended or was cancelled, or its target or what is dismissed of it changed
        // (player/mixer/MixCheckModel.h: getMixCheckStatus()): at once.
        virtual void mixCheckChanged() {}
    };

    // What plays the song it holds is made by the maker given, which outlives it: the app's engine context
    // (player/engine/EngineContext.h). Made without one, it holds a song that nothing plays: the song opens, changes, saves and
    // closes as ever, its playhead where playback starts; of the devices only Phazite's own are offered, a hosted plug-in is off
    // (its values and its state kept as the song holds them), and no version can be bounced or heard, nor a DAWproject exported.
    explicit ProjectContext (PlayerMaker&);
    ProjectContext();
    ~ProjectContext();

    bool hasProject() const noexcept;

    // Which project is open, or none: a number that changes each time another one opens, so that a view told the
    // project changed can tell the same one again from another.
    int getProjectNumber() const noexcept;

    // A number that changes at once with each change to the song that songChanged() will tell of (that comes once a turn
    // of the message loop, or at a frame of a time-line editor's own drag: tellChangesNow()), but a change of the loop alone
    // (SongChanges::loop), which nothing kept by it depends on, and with each project opened: for a view that keeps what it
    // read from the song between paints, and reads it again when this differs.
    int getSongVersion() const noexcept;

    // The open project's song's undo history, for the commands that change it (Command::undoTarget): none while no project
    // is open.
    SongHistory* getSongHistory() const noexcept;

    SongSelection& getSongSelection() noexcept;
    const SongSelection& getSongSelection() const noexcept;
    SongRange& getSongRange() noexcept; // the time range selected across tracks, by beats and IDs
    const SongRange& getSongRange() const noexcept;

    void addListener (Listener*);
    void removeListener (Listener*);

    // Tells the listeners now what songChanged() would tell them at the next turn of the message loop: the changes made since
    // they were told last, merged as they are, each told once (the turn then has none of them left to tell). For a view about
    // to paint a frame while a drag of its own runs, so that the frame shows the drag's own step, made since the turn began
    // (ui/timeline/TimelineEditor.h: showFrame()); only then. What the song's writers would write at the next turn
    // (Song::writePending(): the freeze keeper's unfreeze of a frozen track whose clip moved) is written first, and told in
    // the same telling. The song's changes alone are told: the selection and the time range tell of theirs by messages of
    // their own, and the automation writer writes at the next turn, so a view told early outside its own drag would show an
    // edit apart from what follows it for a frame. Calling it more widely needs those messages flushed with it, and that
    // writer run, first. On the message thread, outside the model's own code: while the song's history puts a step back or
    // forward (an Undo's areas need not all be back yet), and while the listeners are being told, it writes and tells nothing,
    // and the turn does. With nothing to tell, it does nothing and allocates nothing.
    void tellChangesNow();

    // What copies, saves, replaces or records what the plug-ins hold of their own (a preset loaded or saved, a chain
    // duplicated, a track dragged into the browser, every command with Command::needsPluginStates) does it once those that
    // said they changed have given their states: then runs with true to go on, false if it is dropped (the wait's Cancel,
    // another project opened), once (known bug 166). The app's session sets how (asking them, the window holding input,
    // and a wait of more than a second in its progress window); without one, then runs at once. The command registry's
    // gate is this one.
    using PluginStatesGate = std::function<void (std::function<void (bool go)>)>;
    void setPluginStatesGate (PluginStatesGate gate) { pluginStatesGate = std::move (gate); }
    void withPluginStates (std::function<void (bool go)> then);
    // The same where what a change takes away or moves holds a plug-in (reads: a device's Remove and Replace, a chain removed, a
    // device moved into another chain, an instrument chosen in another's place or put into a container), so that an Undo
    // brings it back as it played; then at once where it holds none.
    void withPluginStates (bool reads, std::function<void (bool go)> then);

    // The one way to hold the window while a command waits for work on another thread before it changes the song (the
    // versions' commands that read whole songs: model/versions/internal/VersionHistory.h, startReading(); known bug 126):
    // - From holdForWork() on, the window takes no input: the hold is the input holder's (setInputHolder(): the app's one,
    //   src/app/InputHold.h, which an audio file's work holds too, AudioWork.h), counted with every other, which passes only
    //   the keys that run while a mouse button is down (play and stop, the tools, the editors' zoom) and keys let go; the
    //   message loop runs on; no command that changes a project runs (CommandRegistry::setBusyCheck()), nor does a file
    //   dropped on the window (JUCE gives a drop to no component a modal one blocks).
    // - After a second a progress window shows title, what is waited for ("Reading branch 'idea-2'"), with progress's value
    //   (0 to 1, read at the window's ticks on the message thread: an atomic the work sets; none, or below 0, shows it busy),
    //   through the app's progress queue (ProgressHost), so that it waits its turn behind another's window, never on top of
    //   it. Its Cancel, and Escape (in the first second too, before it shows: app/ProjectSession.h, cancelHeldWork()), call
    //   cancel with no why: the caller stops its work, lets go of the hold and changes nothing. A quit or the computer's
    //   session ending calls cancel too (ProjectSession::cancelWork(), which gives up an audio file's work alike), with why
    //   ('Stopped, as Phazite was closing'), which the caller says where it says its problems, and the close goes on to its
    //   question. cancel is called on the message thread, at most once, and never after the hold went.
    // - The wait is over as what holdForWork() returns goes. Holds can follow one another, the next made before the one before
    //   goes, without the window taking input in between.
    // The app's session shows the wait (setWorkHolder()); without one (as in most tests), nothing shows, and the hold is still
    //   counted, the input holder's too where there is one. Whether one is held now.
    struct WorkHold
    {
        virtual ~WorkHold() = default;
    };

    using Cancel = std::function<void (const juce::String& why)>;
    using Progress = std::function<float()>;
    using WorkHolder = std::function<std::unique_ptr<WorkHold> (const juce::String& title, Cancel cancel, Progress progress)>;
    void setWorkHolder (WorkHolder holder) { workHolder = std::move (holder); }
    std::unique_ptr<WorkHold> holdForWork (const juce::String& title, Cancel cancel, Progress progress = {});
    bool isHoldingForWork() const noexcept { return held->count > 0; }

    // What holds the window's input, for the work of the model's that holds it (holdForWork(), and an audio file's: AudioWork.h):
    // the app's one, which the main window sets; none in most tests. Another set takes over the holds of the one before.
    void setInputHolder (InputHolder*);
    InputHolder* getInputHolder() const noexcept { return held->holder; }

    struct Impl; // the open song, the selection and the range selection (internal/ProjectContext.h)
    Impl& getImpl() const noexcept { return *impl; }

private:
    std::unique_ptr<Impl> impl;
    PluginStatesGate pluginStatesGate;
    WorkHolder workHolder;
    // How many holds for work are alive, and the input holder they hold, which they let go of as they go.
    struct Held
    {
        int count = 0;
        InputHolder* holder = nullptr;
    };

    std::shared_ptr<Held> held = std::make_shared<Held>();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProjectContext)
};
} // namespace phazite
