// SPDX-License-Identifier: AGPL-3.0-or-later
// What the open project keeps of the AI clients' sessions (model/scripting/AssistantEdits.h, whose rules it keeps): each
// session's stage, its branch, the names of the steps its changes made, and its calls waiting, in order; the session editing;
// and the versions Stop saves, waiting for the history. The project context owns one (internal/ProjectContext.h:
// getAssistantEdits()), which forgets every session as another project opens. Message thread.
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

    // Another project: every session forgotten, what each had waiting refused, nothing saved (the closing project's autosave
    // and Local History keep its song as they do). And every call waiting refused, the sessions kept (a close or a quit
    // begun, which may be cancelled).
    void forgetAll();
    void refuseAll (const juce::String& why);

    // The project's versions, its branches or the song's branch may have changed (ProjectContext::Listener::versionsChanged()):
    // a version Stop saves waits for the song to be on its branch.
    void versionsChanged();

    static constexpr int retryInterval = 50;  // milliseconds between two tries of a call refused as busy
    static constexpr int maxStepsInNote = 20; // the steps a stopped session's version names in its note

    // How long a call refused as busy, and a session's start, are tried again (30 s), and how long a call may wait in all
    // before it is refused rather than run (90 s, within the 2 minutes AI Control waits for its answer): shorter for tests.
    void setLimits (int retryMilliseconds, int waitMilliseconds);

private:
    enum class Stage
    {
        reading,  // no change yet
        starting, // its first change came: its version being saved, then its branch made
        editing,  // on its branch
        stopped   // Stop: its changes refused from then on, its reads run
    };

    struct Call
    {
        CommandRegistry* registry = nullptr;
        juce::String commandID {};
        CommandValue arguments {};
        std::function<void (CommandResult)> done {};
        bool readsOnly = false;
        juce::uint32 firstRefused = 0; // when it was first refused as busy (Time::getMillisecondCounter()); 0 before
        bool refused = false;
        CommandResult lastRefusal {};
        juce::uint32 queuedAt = 0; // when it came (Time::getMillisecondCounter())
    };

    struct Session
    {
        AssistantClient client {};
        std::uint64_t serial = 0; // this session's, among every one made: what a callback finds it again by
        Stage stage = Stage::reading;
        juce::String branch {}, branchName {}; // its branch, once made, and its name then (where it was deleted since)
        juce::StringArray steps {};            // the names of the undo steps its changes made, in order
        std::deque<Call> calls {};             // waiting, in order: the first runs next
        bool running = false;                  // the first of them taken by the registry, which gives its result later
        bool waiting = false;                  // refused as busy: asked again at the next tick
        juce::uint32 startBegan = 0;           // when its first change came (Time::getMillisecondCounter())
        bool resaved = false;                  // saved again at once as the song changed under its first save
        bool stopWhenDone = false;             // stopped while the registry had a change of its: Stop's version waits for it
        bool ended = false;                    // ended while the registry had a call of its: forgotten once it answers
    };

    // A version Stop saves, waiting for the history to take it.
    struct StopSave
    {
        juce::String branch {}, note {}, madeBy {};
    };

    ProjectContext& context;
    std::map<juce::String, Session> sessions; // by the MCP session's id
    juce::String editing;                     // the session starting or editing, or none
    std::uint64_t serials = 0;
    std::deque<StopSave> stopSaves;
    bool savingStop = false;      // the first of stopSaves is being written
    std::set<juce::String> toRun; // the sessions whose calls are to be run (pump())
    bool pumping = false;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    int retryLimit = 30000;
    int waitLimit = 90000;

    Session* find (const juce::String& id);
    Session* find (const juce::String& id, std::uint64_t serial);
    const Session* findEditing() const;

    juce::String refuseChange (const Session&) const;
    std::optional<CommandResult> checkStart (const Session&) const;
    std::optional<CommandResult> checkChange (const Session&) const;
    bool areVersionsBusy() const;
    bool isStopSaveDue() const; // one for the branch the song is on, not being written

    void begin (Session&);
    void startBranch (const juce::String& id);
    void afterSave (const juce::String& id, std::uint64_t serial, const juce::Result&);
    bool waitToStart (Session&); // false once its start is given up on (its last refusal's words then the client's)
    void makeBranch (Session&);
    void failStart (Session&, const juce::String& why);
    void backToReading (Session&);
    juce::String makeBranchName (const Session&) const;

    void pump (const juce::String& id);
    void runCalls (const juce::String& id);
    bool retry (Session&, Call&, const CommandResult& refusal); // false once it is given up on
    void finished (const juce::String& id, std::uint64_t serial, Call, bool countsAsStep, const juce::String& stepName,
                   const CommandResult&);

    void stopSession (Session&);
    void queueStopSave (const Session&);
    void refuseWaiting (Session&, const juce::String& why, bool readsToo);
    void saveStops();
    juce::String describeSteps (const Session&) const;
    void tellChanged();
    void keepTicking(); // the timer on while anything waits for it, off otherwise

    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssistantEdits)
};
} // namespace phazite
