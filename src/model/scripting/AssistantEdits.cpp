// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AssistantEdits.h"
#include "internal/AssistantEdits.h"
#include "model/base/Song.h"
#include "model/commands/internal/Undo.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Recording.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-scripting.h>
#include <algorithm>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::scripting::assistant;
namespace commandWords = ::phazite::text::model::scripting::commands;
namespace categories = ::phazite::text::model::commands::categories;
namespace invokeWords = ::phazite::text::model::commands::invoke;

namespace
{
    juce::uint32 now()
    {
        return juce::Time::getMillisecondCounter();
    }
} // namespace

juce::String toClientName (const juce::String& given)
{
    const auto name = toOneLineName (given, maxBranchName);
    return name.isNotEmpty() ? name : juce::String (words::unnamedClient);
}

juce::String toClientVersion (const juce::String& given)
{
    return toOneLineName (given, maxBranchName);
}

//==============================================================================
AssistantEdits::AssistantEdits (ProjectContext& c)
    : context (c)
{
}

AssistantEdits::~AssistantEdits()
{
    stopTimer(); // the registry's and the history's answers to come find it gone (alive), and answer nothing of it

    auto gone = std::move (sessions);
    sessions.clear();

    for (auto& [id, session] : gone)
        refuseWaiting (session, words::ended, true);
}

void AssistantEdits::setLimits (int retryMilliseconds, int waitMilliseconds)
{
    retryLimit = retryMilliseconds;
    waitLimit = waitMilliseconds;
}

AssistantEdits::Session* AssistantEdits::find (const juce::String& id)
{
    const auto found = sessions.find (id);
    return found != sessions.end() ? &found->second : nullptr;
}

AssistantEdits::Session* AssistantEdits::find (const juce::String& id, std::uint64_t serial)
{
    auto* session = find (id);
    return session != nullptr && session->serial == serial ? session : nullptr;
}

const AssistantEdits::Session* AssistantEdits::findEditing() const
{
    const auto found = sessions.find (editing);
    return found != sessions.end() ? &found->second : nullptr;
}

void AssistantEdits::run (CommandRegistry& registry, const AssistantClient& given, const juce::String& commandID,
                          const CommandValue& arguments, std::function<void (CommandResult)> done)
{
    // One that isn't there runs as a read: the registry refuses it, saying so.
    const auto* command = registry.find (commandID);
    const auto readsOnly = command == nullptr || command->readsOnly;
    const AssistantClient client { given.session, toClientName (given.name), toClientVersion (given.version) };
    auto* session = find (client.session);

    if (readsOnly)
    {
        // At once, wherever the song is, unless a call of the session's before it runs or waits: it follows them, in order,
        // so that it reads what they made.
        if (session == nullptr || (session->calls.empty() && ! session->running))
        {
            registry.invoke (commandID, arguments, std::move (done));
            return;
        }

        session->calls.push_back ({ .registry = &registry,
                                    .commandID = commandID,
                                    .arguments = arguments,
                                    .done = std::move (done),
                                    .readsOnly = true,
                                    .queuedAt = now() });
        pump (client.session);
        return;
    }

    if (session == nullptr)
    {
        session = &sessions[client.session];
        session->serial = ++serials;
    }

    session->client = client;

    if (const auto why = refuseChange (*session); why.isNotEmpty())
    {
        done (CommandResult::failure (why));
        return;
    }

    session->calls.push_back (
        { .registry = &registry, .commandID = commandID, .arguments = arguments, .done = std::move (done), .queuedAt = now() });

    if (session->stage == Stage::reading)
        begin (*session);
    else
        pump (client.session);

    keepTicking();
}

juce::String AssistantEdits::refuseChange (const Session& session) const
{
    if (findSong (context) == nullptr)
        return words::noProject;

    // Its changes stopped: a new session edits again, on a branch of its own.
    if (session.stage == Stage::stopped || session.ended)
        return words::stopped;

    // One AI at a time: the song is on one branch at a time, so two would write on one.
    if (const auto* other = findEditing(); other != nullptr && other->client.session != session.client.session)
        return words::otherEditing (other->client.name);

    // Its branch needs versions, which a project keeps once it is saved: saving asks where, which only the user answers.
    if (session.stage == Stage::reading && ! keepsVersions (context))
        return words::saveFirst;

    return {};
}

bool AssistantEdits::isStopSaveDue() const
{
    // Not while a merge waits for its version (theirs to save): versionsChanged() looks again once it is saved or cancelled.
    if (savingStop || stopSaves.empty() || isMerging (context))
        return false;

    const auto current = getCurrentBranch (context);
    return current.has_value()
           && std::any_of (stopSaves.begin(), stopSaves.end(), [&current] (const StopSave& save) { return save.branch == current->id; });
}

bool AssistantEdits::areVersionsBusy() const
{
    const auto* history = getVersionHistory (context);
    return isSavingVersion (context) || isReadingVersions (context) || (history != nullptr && history->isReadingForCommand()) || savingStop
           || isStopSaveDue();
}

std::optional<CommandResult> AssistantEdits::checkStart (const Session& session) const
{
    const auto* song = findSong (context);

    if (song == nullptr)
        return CommandResult::failure (words::noProject);

    if (! keepsVersions (context))
        return CommandResult::failure (words::saveFirst);

    // Not while a merge waits for its version, which the version saved first would save for the user: theirs to decide.
    if (isMerging (context))
        return CommandResult::failure (words::merging);

    // Not while a version is open in the song's place (its branch would be made from Now, under it), while the song records
    // or a render has its plug-ins, nor where the song's branch isn't in the folder (whyNotSwitchBranch() says so).
    if (song->isShowingOther())
        return CommandResult::failure (words::versionOpen);

    if (isRecording (*song))
        return CommandResult::failure (words::recording);

    if (const auto* playback = getSession (context); playback != nullptr && playback->isLentToRender())
        return CommandResult::failure (words::render);

    if (const auto why = whyNotSwitchBranch (context); why.isNotEmpty())
        return CommandResult::failure (why);

    // Waited for: the versions saving or reading, the project's work, and the user's edit under way, which the version saved
    // first would take half done.
    if (areVersionsBusy() || context.isHoldingForWork() || ! getBaseVersion (context).has_value())
        return CommandResult::busyNow (words::versionsBusy);

    if (isAnyEditInProgress() || (! session.calls.empty() && session.calls.front().registry->isWaitingForPluginStates()))
        return CommandResult::busyNow (invokeWords::inEdit);

    return std::nullopt;
}

std::optional<CommandResult> AssistantEdits::checkChange (const Session& session) const
{
    const auto* song = findSong (context);

    if (song == nullptr)
        return CommandResult::failure (words::noProject);

    if (session.stage != Stage::editing)
        return CommandResult::failure (words::stopped);

    // Only on its own branch: where the user switched to another, never on theirs, and never switched back.
    if (const auto current = getCurrentBranch (context); ! current.has_value() || current->id != session.branch)
    {
        auto name = session.branchName;

        for (const auto& branch : getBranches (context))
            if (branch.id == session.branch)
                name = branch.name;

        return CommandResult::failure (words::notOnBranch (name));
    }

    if (song->isShowingOther())
        return CommandResult::failure (words::versionOpen);

    if (isRecording (*song))
        return CommandResult::failure (words::recording);

    if (const auto* playback = getSession (context); playback != nullptr && playback->isLentToRender())
        return CommandResult::failure (words::render);

    if (areVersionsBusy())
        return CommandResult::busyNow (words::versionsBusy);

    return std::nullopt;
}

//==============================================================================
void AssistantEdits::begin (Session& session)
{
    session.stage = Stage::starting;
    session.startBegan = now();
    session.resaved = false;
    editing = session.client.session;
    startBranch (session.client.session);
}

void AssistantEdits::startBranch (const juce::String& id)
{
    auto* session = find (id);

    if (session == nullptr || session->stage != Stage::starting)
        return;

    // Every call it had waiting refused meanwhile (a close begun): no branch for nothing.
    if (session->calls.empty())
    {
        backToReading (*session);
        return;
    }

    if (const auto refusal = checkStart (*session))
    {
        if (refusal->busy && waitToStart (*session))
            return;

        failStart (*session, refusal->error);
        return;
    }

    // The user's changes kept first, as a version on their branch, where the song has any since its version: no name, so
    // that the summary of its changes names it, and no madeBy, as they are the user's.
    if (! mayHaveChangesSinceLastVersion (context))
    {
        makeBranch (*session);
        return;
    }

    saveVersionWith (context, {}, words::savedBefore (session->client.name), {},
                     [this, kept = std::weak_ptr<bool> (alive), id, serial = session->serial] (juce::Result result)
                     {
                         if (! kept.expired())
                             afterSave (id, serial, result);
                     });
}

void AssistantEdits::afterSave (const juce::String& id, std::uint64_t serial, const juce::Result& result)
{
    auto* session = find (id, serial);

    // Stopped or ended meanwhile, or another project open: its calls were refused then.
    if (session == nullptr || session->stage != Stage::starting)
        return;

    if (session->calls.empty())
    {
        backToReading (*session);
        return;
    }

    // A version that found nothing changed (an edit and its Undo) leaves nothing of the user's to keep.
    if (result.failed() && ! didLastSaveFindNothing (context))
    {
        failStart (*session, words::couldntSave (result.getErrorMessage()));
        return;
    }

    // The window isn't held while the version is written on the history's thread, so the user may change the song meanwhile
    // (an edit, a value set by hand, a plug-in's own settings): the branch is made only from a save whose copy is the song as
    // it is now (didLastSaveCopyTheSong(): the history's own count of every change), so that nothing of the user's goes on the
    // AI's branch to be credited to it. Otherwise saved again on their branch: once at once, then a tick later each time,
    // until the session's start limit, past which the song kept changing.
    if (! didLastSaveCopyTheSong (context))
    {
        if (now() - session->startBegan >= (juce::uint32) retryLimit)
        {
            failStart (*session, words::keptChanging);
            return;
        }

        if (! session->resaved)
        {
            session->resaved = true;
            startBranch (id);
            return;
        }

        session->waiting = true; // startBranch() at the next tick
        keepTicking();
        return;
    }

    if (const auto refusal = checkStart (*session))
    {
        if (refusal->busy && waitToStart (*session))
            return;

        failStart (*session, refusal->error);
        return;
    }

    makeBranch (*session);
}

bool AssistantEdits::waitToStart (Session& session)
{
    // Asked again at the next tick, for at most retryLimit from its first change; the client then gets these words.
    if (now() - session.startBegan >= (juce::uint32) retryLimit)
        return false;

    session.waiting = true;
    keepTicking();
    return true;
}

void AssistantEdits::makeBranch (Session& session)
{
    // From the version the song grows from now, the song going on there, in the same turn of the message loop as the song
    // was found to be that version's, so that no edit of the user's comes between.
    const auto id = session.client.session;
    const auto branch = newBranchNamed (context, makeBranchName (session));

    if (branch.isEmpty())
    {
        failStart (session, words::couldntBranch);
        return;
    }

    session.stage = Stage::editing;
    session.branch = branch;

    if (const auto current = getCurrentBranch (context))
        session.branchName = current->name;

    tellChanged();
    pump (id);
}

void AssistantEdits::backToReading (Session& session)
{
    session.stage = Stage::reading;
    session.waiting = false;

    if (editing == session.client.session)
        editing.clear();
}

void AssistantEdits::failStart (Session& session, const juce::String& why)
{
    // Its changes refused all at once, its reads run; a later change tries again.
    backToReading (session);
    const auto id = session.client.session;
    refuseWaiting (session, why, false);
    pump (id);
}

juce::String AssistantEdits::makeBranchName (const Session& session) const
{
    // The client's name and the time of day, with a number after it where another branch has that name (in any case), so
    // that newBranchNamed() never falls back to an "idea-" name; the client's name shortened to leave room for both.
    const auto name = session.client.name.substring (0, maxBranchName - 12).trimEnd();
    const auto base =
        toBranchName (words::branchName (name, juce::Time::getCurrentTime().formatted ("%H:%M"))); // not user text: a time's format
    const auto branches = getBranches (context);
    const auto isTaken = [&branches] (const juce::String& wanted)
    {
        return std::any_of (branches.begin(), branches.end(),
                            [&wanted] (const BranchInfo& branch) { return branch.name.equalsIgnoreCase (wanted); });
    };

    auto candidate = base;

    for (int number = 2; isTaken (candidate); ++number)
        candidate = toBranchName (words::branchNumbered (base, juce::String (number)));

    return candidate;
}

//==============================================================================
void AssistantEdits::pump (const juce::String& id)
{
    // Each session's calls run in order, one at a time; a result given at once runs the next in this loop rather than in the
    // registry's call back, however many wait.
    toRun.insert (id);

    if (pumping)
        return;

    {
        const juce::ScopedValueSetter<bool> held (pumping, true);

        while (! toRun.empty())
        {
            const auto next = *toRun.begin();
            toRun.erase (toRun.begin());
            runCalls (next);
        }
    }

    keepTicking();
}

void AssistantEdits::runCalls (const juce::String& id)
{
    for (;;)
    {
        auto* session = find (id);

        if (session == nullptr || session->running || session->waiting || session->calls.empty() || session->stage == Stage::starting)
            return;

        // One that waited past what its client waits for its answer is refused, never run late.
        if (now() - session->calls.front().queuedAt >= (juce::uint32) waitLimit)
        {
            auto late = std::move (session->calls.front());
            session->calls.pop_front();
            late.done (CommandResult::failure (words::tooLate));
            continue;
        }

        if (auto& call = session->calls.front(); ! call.readsOnly)
        {
            if (const auto refusal = checkChange (*session))
            {
                if (refusal->busy && retry (*session, call, *refusal))
                    return;

                auto refused = std::move (call);
                session->calls.pop_front();
                refused.done (*refusal);
                continue;
            }
        }

        // Taken by the registry, which runs a change as one undo step named after its command (none for mute or the
        // selection, which never are), and gives its result at once or once the plug-ins' states are in.
        auto taken = std::move (session->calls.front());
        session->calls.pop_front();
        session->running = true;

        const auto* command = taken.registry->find (taken.commandID);
        const auto countsAsStep = command != nullptr && ! taken.readsOnly && command->undoTarget != nullptr;
        const auto stepName = command != nullptr ? getCurrentName (*command) : juce::String();
        auto* registry = taken.registry;
        const auto commandID = taken.commandID;
        const auto arguments = taken.arguments;

        registry->invoke (commandID, arguments,
                          [this, kept = std::weak_ptr<bool> (alive), id, serial = session->serial, call = std::move (taken), countsAsStep,
                           stepName] (CommandResult result) mutable
                          {
                              if (kept.expired())
                                  call.done (std::move (result));
                              else
                                  finished (id, serial, std::move (call), countsAsStep, stepName, result);
                          });
    }
}

bool AssistantEdits::retry (Session& session, Call& call, const CommandResult& refusal)
{
    // Asked again at the next tick, for at most retryLimit from its first refusal: never joined to the user's edit.
    const auto time = now();

    if (! call.refused)
    {
        call.refused = true;
        call.firstRefused = time;
    }

    call.lastRefusal = refusal;

    if (time - call.firstRefused >= (juce::uint32) retryLimit)
        return false;

    session.waiting = true;
    keepTicking();
    return true;
}

void AssistantEdits::finished (const juce::String& id, std::uint64_t serial, Call call, bool countsAsStep, const juce::String& stepName,
                               const CommandResult& result)
{
    auto* session = find (id, serial);

    // Another project open while the registry had it: its result is the client's all the same.
    if (session == nullptr)
    {
        call.done (result);
        return;
    }

    session->running = false;

    // A refusal worth asking again (an edit of the user's began, the plug-ins' states are awaited): first in line again,
    // while the session edits.
    if (result.busy && session->stage == Stage::editing)
    {
        session->calls.push_front (std::move (call));

        if (retry (*session, session->calls.front(), result))
            return;

        auto refused = std::move (session->calls.front());
        session->calls.pop_front();
        refused.done (result);
        pump (id);
        return;
    }

    // Its step counted, also where Stop came while the registry had it: Stop's version waited for it, and names it.
    if (result.ok && countsAsStep && (session->stage == Stage::editing || session->stopWhenDone))
    {
        session->steps.add (stepName);

        if (session->stage == Stage::editing)
            tellChanged();
    }

    if (session->stopWhenDone)
    {
        session->stopWhenDone = false;
        queueStopSave (*session);
    }

    if (session->ended)
    {
        sessions.erase (id);
        call.done (result);
        keepTicking();
        return;
    }

    call.done (result);
    pump (id);
}

void AssistantEdits::timerCallback()
{
    std::vector<juce::String> due;
    std::vector<Call> late;
    const auto time = now();

    for (auto& [id, session] : sessions)
    {
        // What waited past what its client waits for its answer, refused rather than run late: taken out here, answered
        // below, as an answer may run another call.
        for (auto it = session.calls.begin(); it != session.calls.end();)
        {
            if (time - it->queuedAt >= (juce::uint32) waitLimit)
            {
                late.push_back (std::move (*it));
                it = session.calls.erase (it);
            }
            else
            {
                ++it;
            }
        }

        if (session.waiting)
        {
            session.waiting = false;
            due.push_back (id);
        }
    }

    for (auto& call : late)
        call.done (CommandResult::failure (words::tooLate));

    for (const auto& id : due)
    {
        if (const auto* session = find (id); session != nullptr && session->stage == Stage::starting)
            startBranch (id);
        else
            pump (id);
    }

    if (isStopSaveDue())
        saveStops();

    keepTicking();
}

void AssistantEdits::keepTicking()
{
    const auto needed = isStopSaveDue()
                        || std::any_of (sessions.begin(), sessions.end(),
                                        [] (const auto& each) { return each.second.waiting || ! each.second.calls.empty(); });

    if (needed && ! isTimerRunning())
        startTimer (retryInterval);
    else if (! needed)
        stopTimer();
}

//==============================================================================
std::optional<AssistantEditing> AssistantEdits::getEditing() const
{
    const auto* session = findEditing();

    if (session == nullptr || session->stage != Stage::editing)
        return std::nullopt;

    return AssistantEditing { session->client.name, session->branch, session->steps.size() };
}

bool AssistantEdits::stop()
{
    auto* session = find (editing);

    if (session == nullptr || (session->stage != Stage::editing && session->stage != Stage::starting))
        return false;

    stopSession (*session);
    tellChanged();
    return true;
}

void AssistantEdits::end (const AssistantClient& client)
{
    auto* session = find (client.session);

    if (session == nullptr)
        return;

    const auto wasEditing = session->stage == Stage::editing;

    if (session->stage == Stage::editing || session->stage == Stage::starting)
        stopSession (*session);

    refuseWaiting (*session, words::ended, true);

    // A call the registry has answers first (finished()), then the session is forgotten.
    if (session->running)
        session->ended = true;
    else
        sessions.erase (client.session);

    if (wasEditing)
        tellChanged();

    keepTicking();
}

void AssistantEdits::stopSession (Session& session)
{
    // Its changes saved as a version on its branch (with the user's own edits on it since, as on any branch), once the song
    // is there and the history can take it: named by the summary, its note the steps the client made, and who made them;
    // after the change the registry has of it, which goes in that version.
    if (session.stage == Stage::editing)
    {
        if (session.running)
            session.stopWhenDone = true;
        else
            queueStopSave (session);
    }

    session.stage = Stage::stopped;
    session.waiting = false;

    if (editing == session.client.session)
        editing.clear();

    const auto id = session.client.session;
    refuseWaiting (session, words::stopped, false);
    pump (id);
}

void AssistantEdits::queueStopSave (const Session& session)
{
    stopSaves.push_back ({ .branch = session.branch,
                           .note = describeSteps (session),
                           .madeBy = toOneLineName (session.client.name + " " + session.client.version, maxMadeBy) });
    saveStops();
}

void AssistantEdits::refuseWaiting (Session& session, const juce::String& why, bool readsToo)
{
    // Taken out first, then answered: an answer may run another call.
    std::vector<Call> refused;
    std::deque<Call> left;

    for (auto& call : session.calls)
    {
        if (readsToo || ! call.readsOnly)
            refused.push_back (std::move (call));
        else
            left.push_back (std::move (call));
    }

    session.calls = std::move (left);
    session.waiting = false;

    for (auto& call : refused)
        call.done (CommandResult::failure (why));
}

void AssistantEdits::saveStops()
{
    // Never given up on while the project is open: each waits until the song is on its branch (versionsChanged() looks again
    // as the user comes back to it; nothing polls meanwhile), then until the history is free and no edit of the user's is
    // half done.
    if (savingStop || findSong (context) == nullptr || isMerging (context))
        return;

    const auto current = getCurrentBranch (context);

    if (! current.has_value())
        return;

    for (auto it = stopSaves.begin(); it != stopSaves.end();)
    {
        if (it->branch != current->id)
        {
            ++it;
            continue;
        }

        const auto* history = getVersionHistory (context);

        if (isSavingVersion (context) || isReadingVersions (context) || (history != nullptr && history->isReadingForCommand())
            || context.isHoldingForWork() || isAnyEditInProgress())
        {
            keepTicking();
            return;
        }

        const auto taken = *it;
        it = stopSaves.erase (it);

        if (! mayHaveChangesSinceLastVersion (context))
            continue;

        savingStop = true;
        saveVersionWith (context, {}, taken.note, taken.madeBy,
                         [this, kept = std::weak_ptr<bool> (alive)] (juce::Result)
                         {
                             if (kept.expired())
                                 return;

                             savingStop = false;
                             saveStops();
                         });
        return;
    }
}

void AssistantEdits::versionsChanged()
{
    if (isStopSaveDue())
        saveStops();
}

juce::String AssistantEdits::describeSteps (const Session& session) const
{
    // The steps' names in order, the first maxStepsInNote and how many more: "Insert Track, Rename Track and Write Notes.".
    if (session.steps.isEmpty())
        return {};

    juce::StringArray listed;

    for (int i = 0; i < juce::jmin (maxStepsInNote, session.steps.size()); ++i)
        listed.add (session.steps[i]);

    if (session.steps.size() > maxStepsInNote)
        listed.add (words::moreSteps (session.steps.size() - maxStepsInNote));

    return words::stepsMade (text::joinList (listed));
}

void AssistantEdits::forgetAll()
{
    const auto wasEditing = getEditing().has_value();
    auto gone = std::move (sessions);
    sessions.clear();
    editing.clear();
    stopSaves.clear();
    toRun.clear();
    stopTimer();

    // What the history of the project that closes still saves for a Stop answers nothing of this one's.
    alive = std::make_shared<bool> (true);
    savingStop = false;

    for (auto& [id, session] : gone)
        refuseWaiting (session, words::anotherProject, true);

    if (wasEditing)
        tellChanged();
}

void AssistantEdits::refuseAll (const juce::String& why)
{
    // A session starting goes back to reading: the save under way finds it so, and makes no branch.
    for (auto& [id, session] : sessions)
    {
        refuseWaiting (session, why, true);

        if (session.stage == Stage::starting)
            backToReading (session);
    }

    keepTicking();
}

void AssistantEdits::tellChanged()
{
    tellAssistantChanged (context);
}

//==============================================================================
void runForAssistant (ProjectContext& context, CommandRegistry& registry, const AssistantClient& client, const juce::String& commandID,
                      const CommandValue& arguments, std::function<void (CommandResult)> done)
{
    getAssistantEdits (context).run (registry, client, commandID, arguments, std::move (done));
}

void endAssistantSession (ProjectContext& context, const AssistantClient& client)
{
    getAssistantEdits (context).end (client);
}

void refuseAssistantCalls (ProjectContext& context, const juce::String& why)
{
    getAssistantEdits (context).refuseAll (why);
}

std::optional<AssistantEditing> getAssistantEditing (const ProjectContext& context)
{
    return getAssistantEdits (context).getEditing();
}

bool stopAssistantEditing (ProjectContext& context)
{
    return getAssistantEdits (context).stop();
}

void addAssistantCommands (CommandRegistry& registry, ProjectContext& context)
{
    // Offered to people alone (the transport bar's Stop runs it): no undo step, as what it saves is a version, not a change.
    registry.add ({ .id = "ai.stopEditing",
                    .name = commandWords::ai::stopEditing::name,
                    .category = categories::edit,
                    .description = commandWords::ai::stopEditing::description,
                    .synonyms = splitSynonyms (commandWords::ai::stopEditing::synonyms),
                    .perform = [&context] { stopAssistantEditing (context); },
                    .isEnabled = [&context] { return getAssistantEditing (context).has_value(); } });
}
} // namespace phazite
