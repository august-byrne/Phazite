// SPDX-License-Identifier: AGPL-3.0-or-later
// What the open project keeps of the AIs' edits (model/scripting/AssistantEdits.h, whose rules it keeps): for each AI, by its
// name, its stage, its branch, the names of the steps its changes made, and its calls waiting, in order; the one editing;
// whether the user stopped the AI apps; and the versions it saves for them, waiting for the history. The project context owns
// one (internal/ProjectContext.h: getAssistantEdits()), which forgets every edit as another project opens. Message thread.
#pragma once

#include "model/commands/CommandRegistry.h"
#include "model/scripting/AssistantClient.h"

#include <juce_events/juce_events.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace phazite
{
class ProjectContext;

class AssistantEdits : private juce::Timer
{
public:
    explicit AssistantEdits (ProjectContext&);
    ~AssistantEdits() override; // every call waiting refused; nothing it began runs after it

    void run (CommandRegistry&, const AssistantClient&, const juce::String& commandID, const CommandValue& arguments,
              std::function<void (CommandResult)> done);
    void end (const AssistantClient&);
    std::optional<AssistantEditing> getEditing() const;
    bool stop();
    bool areAppsStopped() const noexcept { return appsStopped; }
    void letAppsContinue();
    bool isTurnStopped (int turn) const noexcept { return stoppedTurn == turn; }

    // The latest steps the AI whose call runs now made, taken back (ai.undo): at most count, and none the user made, nor any
    // before one of the user's. What it took back, by name, latest first, and how many more it could.
    CommandResult undoOwnSteps (int count);

    // Another project: every edit forgotten, what each had waiting refused, nothing saved (the closing project's autosave
    // and Local History keep its song as they do); apps the user stopped stay so. And every call waiting refused, the edits
    // kept (a close or a quit begun, which may be cancelled).
    void forgetAll();
    void refuseAll (const juce::String& why);

    // The project's versions, its branches or the song's branch may have changed (ProjectContext::Listener::versionsChanged()):
    // a version to be saved waits for the song to be on its branch, and a branch left begins its undo history again.
    void versionsChanged();

    static constexpr const char* undoCommand = "ai.undo"; // which begins no branch: there is nothing of the AI's to undo then
    static constexpr int retryInterval = 50;              // milliseconds between two tries of a call refused as busy
    static constexpr int maxStepsInNote = 20;             // the steps an AI's version names in its note

    // How long a call refused as busy, and an edit's start, are tried again (30 s), how long a call may wait in all before it
    // is refused rather than run (90 s, within the 2 minutes AI Control waits for its answer), and how long an app may ask
    // nothing before its edit rests (5 minutes): shorter for tests.
    void setLimits (int retryMilliseconds, int waitMilliseconds, int idleMilliseconds = 300000);

private:
    enum class Stage
    {
        reading,  // no branch
        starting, // its first change came: its version being saved, then its branch made
        editing,  // on its branch
        resting   // stopped, ended or gone quiet, its version saved: its next change goes on there, if it may
    };

    // What a call does to the song: reads it, plays it or moves in it (Command::leavesSong), or changes it.
    enum class Kind
    {
        read,
        play,
        change
    };

    struct Call
    {
        CommandRegistry* registry = nullptr;
        juce::String session {}; // the client's that asked, whose end refuses it
        juce::String commandID {};
        CommandValue arguments {};
        std::function<void (CommandResult)> done {};
        Kind kind = Kind::change;
        juce::uint32 firstRefused = 0; // when it was first refused as busy (Time::getMillisecondCounter()); 0 before
        bool refused = false;
        juce::uint32 queuedAt = 0; // when it came (Time::getMillisecondCounter())
    };

    // A step a change of its made, by its number in the song's history (SongHistory.h), which no other step has: the user's
    // are told from it whatever made them, a recording of automation as the song plays included.
    struct OwnStep
    {
        std::uint64_t number = 0;
        juce::String name {}; // as Undo shows it
    };

    // What there was just before a change ran (CommandRegistry::invoke(): aboutToRun): the steps numbered after it, and the
    // work on sounds added after it, are the change's own. What the user did while the change waited came before, and what
    // they do while its sounds are copied is no job's of its.
    struct Before
    {
        std::uint64_t lastStep = 0; // SongHistory::getLastNumber()
        int soundJobs = 0;          // AudioWork::countAdded()
    };

    // A change made whose step comes later, once the sounds it brings into the project are copied (AudioWork.h: a preset's):
    // it isn't done, nor answered, until the tick after that.
    struct Landing
    {
        Call call {};
        CommandResult result {};
        std::optional<bool> landed {}; // whether its sounds' work made its step, once that has ended
    };

    struct Edit
    {
        AssistantClient client {}; // as it asked last
        std::uint64_t serial = 0;  // this edit's, among every one made: what a callback finds it again by
        Stage stage = Stage::reading;
        juce::String branch {}, branchName {}; // its branch, once made, and its name then (where it was deleted since)
        std::vector<OwnStep> steps {};         // the undo steps made since its last version, in order, undone ones among them
        std::set<std::uint64_t> own {};        // every step it made on this branch, by number, those in its versions too
        std::optional<Landing> landing {};     // the change that runs, waiting for its sounds
        std::deque<Call> calls {};             // waiting, in order: the first runs next
        bool running = false;                  // the first of them taken by the registry, which gives its result later
        bool waiting = false;                  // refused as busy: asked again at the next tick
        juce::uint32 startBegan = 0;           // when its first change came (Time::getMillisecondCounter())
        juce::uint32 lastCall = 0;             // when it last asked anything
        bool resaved = false;                  // saved again at once as the song changed under its first save
        bool saveWhenDone = false;             // resting while the registry has a change of its: its version waits for it
    };

    // A version saved for an AI, waiting for the history to take it.
    struct Save
    {
        juce::String branch {}, note {}, madeBy {};
    };

    ProjectContext& context;
    std::map<juce::String, Edit> edits; // by getKey()
    juce::String editing;               // the edit starting or editing, or none
    bool appsStopped = false;           // the user pressed Stop, and not Continue since
    std::optional<int> stoppedTurn;     // the Assistant panel's turn the user stopped last
    std::uint64_t serials = 0;
    std::deque<Save> saves;
    bool saving = false;          // the first of saves is being written
    std::set<juce::String> toRun; // the edits whose calls are to be run (pump())
    bool pumping = false;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    int retryLimit = 30000;
    int waitLimit = 90000;
    int idleLimit = 300000;

    static juce::String getKey (const AssistantClient&); // the same AI's next session goes on with its edit
    Edit* find (const juce::String& key);
    Edit* find (const juce::String& key, std::uint64_t serial);
    const Edit* findEditing() const;

    juce::String refuse (const AssistantClient&, Kind) const; // at once, before it waits for anything
    std::optional<CommandResult> checkStart (const Edit&) const;
    std::optional<CommandResult> checkPlaying() const;
    std::optional<CommandResult> checkChange (const Edit&) const;
    bool areVersionsBusy() const;
    bool isSaveDue() const; // one for the branch the song is on, not being written

    // Before a change of an edit runs: whether the song is on its branch, or the edit may begin another where the song is.
    enum class Place
    {
        onBranch,
        startAnew,
        elsewhere
    };
    Place getPlace (const Edit&) const;
    juce::String getBranchName (const Edit&) const; // its name now, or as it was made where it is gone

    void begin (Edit&);
    void startBranch (const juce::String& key);
    void afterSave (const juce::String& key, std::uint64_t serial, const juce::Result&);
    bool waitToStart (Edit&); // false once its start is given up on (its last refusal's words then the client's)
    void makeBranch (Edit&);
    void failStart (Edit&, const juce::String& why);
    void backToReading (Edit&);
    juce::String makeBranchName (const Edit&) const;

    void pump (const juce::String& key);
    void runCalls (const juce::String& key);
    bool retry (Edit&, Call&); // false once it is given up on
    void finished (const juce::String& key, std::uint64_t serial, Call, const std::optional<Before>&, const CommandResult&);
    void land (const juce::String& key);                            // once its sounds are in, or weren't copied: its change is done
    void settle (Edit&, Call, const CommandResult&);                // answered, the next one run
    void noteSteps (Edit&, const std::vector<std::uint64_t>& made); // as its own, at once, by their numbers in the history
    bool isSoundWorkBusy() const; // audio files read or copied for the song (AudioWork.h), or a change of an AI's landing
    std::vector<OwnStep> getStepsInSong (const Edit&) const; // since its last version, without those undone

    void rest (Edit&, const juce::String& why); // what it had waiting but its reads refused with why, its version saved
    void restIfQuiet();
    void queueSave (Edit&);
    void refuseWaiting (Edit&, const juce::String& why, const std::function<bool (const Call&)>& which);
    void saveNext();
    juce::String describeSteps (const Edit&) const;
    void tellChanged();
    void keepTicking(); // the timer on while anything waits for it, off otherwise

    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssistantEdits)
};
} // namespace phazite
