// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AssistantEdits.h"
#include "internal/AssistantEdits.h"
#include "model/arrangement/internal/AudioWork.h"
#include "model/base/Song.h"
#include "model/base/internal/SongHistory.h"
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
namespace parameterWords = ::phazite::text::model::scripting::parameters;
namespace categories = ::phazite::text::model::commands::categories;
namespace invokeWords = ::phazite::text::model::commands::invoke;

namespace
{
    constexpr int maxStepsUndone = 100; // in one call of ai.undo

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

    auto gone = std::move (edits);
    edits.clear();

    for (auto& [key, edit] : gone)
    {
        if (edit.landing.has_value())
            edit.landing->call.done (CommandResult::failure (words::ended));

        refuseWaiting (edit, words::ended, [] (const Call&) { return true; });
    }
}

void AssistantEdits::setLimits (int retryMilliseconds, int waitMilliseconds, int idleMilliseconds)
{
    retryLimit = retryMilliseconds;
    waitLimit = waitMilliseconds;
    idleLimit = idleMilliseconds;
}

juce::String AssistantEdits::getKey (const AssistantClient& client)
{
    return client.ownChat ? "chat:" + client.model : "app:" + client.name; // not user text: a key of its own map
}

AssistantEdits::Edit* AssistantEdits::find (const juce::String& key)
{
    const auto found = edits.find (key);
    return found != edits.end() ? &found->second : nullptr;
}

AssistantEdits::Edit* AssistantEdits::find (const juce::String& key, std::uint64_t serial)
{
    auto* edit = find (key);
    return edit != nullptr && edit->serial == serial ? edit : nullptr;
}

const AssistantEdits::Edit* AssistantEdits::findEditing() const
{
    const auto found = edits.find (editing);
    return found != edits.end() ? &found->second : nullptr;
}

void AssistantEdits::run (CommandRegistry& registry, const AssistantClient& given, const juce::String& commandID,
                          const CommandValue& arguments, std::function<void (CommandResult)> done)
{
    // One that isn't there runs as a read: the registry refuses it, saying so.
    const auto* command = registry.find (commandID);
    const auto kind = command == nullptr || command->readsOnly ? Kind::read : (command->leavesSong ? Kind::play : Kind::change);

    auto client = given;
    client.name = toClientName (given.name);
    client.version = toClientVersion (given.version);
    const auto key = getKey (client);
    auto* edit = find (key);

    if (edit != nullptr)
        edit->lastCall = now();

    if (const auto why = refuse (client, kind); why.isNotEmpty())
    {
        done (CommandResult::failure (why));
        return;
    }

    // Checked before a branch is made for it: one that can't run makes none.
    if (kind == Kind::change)
    {
        if (auto checked = CommandRegistry::checkArguments (*command, arguments); ! checked.ok)
        {
            done (std::move (checked));
            return;
        }
    }

    if (edit != nullptr)
        edit->client = client;

    // One that changes nothing of the song runs at once, wherever the song is, unless a call of the same AI's before it runs or
    // waits: it follows them, in order, so that it reads, or plays, what they made.
    if (kind != Kind::change && (edit == nullptr || (edit->calls.empty() && ! edit->running)))
    {
        if (const auto refusal = kind == Kind::play ? checkPlaying() : std::nullopt)
            done (*refusal);
        else
            registry.invoke (commandID, arguments, std::move (done));

        return;
    }

    if (edit == nullptr)
    {
        edit = &edits[key];
        edit->client = client;
        edit->serial = ++serials;
        edit->lastCall = now();
    }

    edit->calls.push_back ({ .registry = &registry,
                             .session = client.session,
                             .commandID = commandID,
                             .arguments = arguments,
                             .done = std::move (done),
                             .kind = kind,
                             .queuedAt = now() });
    pump (key);
}

juce::String AssistantEdits::refuse (const AssistantClient& client, Kind kind) const
{
    if (kind == Kind::read)
        return {};

    // Stopped by the user: an app until they let it go on, the Assistant panel's model until they write to it again.
    if (client.ownChat && stoppedTurn == client.turn)
        return words::stoppedHere;

    if (! client.ownChat && appsStopped)
        return words::stopped;

    if (kind == Kind::play)
        return {};

    if (findSong (context) == nullptr)
        return words::noProject;

    // One AI at a time: the song is on one branch at a time, so two would write on one.
    if (const auto* other = findEditing(); other != nullptr && getKey (other->client) != getKey (client))
        return words::otherEditing (other->client.name);

    // Its branch needs versions, which a project keeps once it is saved: saving asks where, which only the user answers.
    if (! keepsVersions (context))
        return words::saveFirst;

    return {};
}

bool AssistantEdits::isSaveDue() const
{
    // Not while a merge waits for its version (theirs to save): versionsChanged() looks again once it is saved or cancelled.
    if (saving || saves.empty() || isMerging (context))
        return false;

    const auto current = getCurrentBranch (context);
    return current.has_value()
           && std::any_of (saves.begin(), saves.end(), [&current] (const Save& save) { return save.branch == current->id; });
}

bool AssistantEdits::areVersionsBusy() const
{
    const auto* history = getVersionHistory (context);
    return isSavingVersion (context) || isReadingVersions (context) || (history != nullptr && history->isReadingForCommand()) || saving
           || isSaveDue();
}

std::optional<CommandResult> AssistantEdits::checkStart (const Edit& edit) const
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

    if (const auto refusal = checkPlaying())
        return refusal;

    if (const auto why = whyNotSwitchBranch (context); why.isNotEmpty())
        return CommandResult::failure (why);

    // Waited for: the versions saving or reading, the project's work, and the user's edit under way, which the version saved
    // first would take half done.
    if (areVersionsBusy() || context.isHoldingForWork() || ! getBaseVersion (context).has_value())
        return CommandResult::busyNow (words::versionsBusy);

    if (isSoundWorkBusy())
        return CommandResult::busyNow (words::soundsBusy);

    if (isAnyEditInProgress() || (! edit.calls.empty() && edit.calls.front().registry->isWaitingForPluginStates()))
        return CommandResult::busyNow (invokeWords::inEdit);

    return std::nullopt;
}

std::optional<CommandResult> AssistantEdits::checkPlaying() const
{
    const auto* song = findSong (context);

    if (song == nullptr)
        return CommandResult::failure (words::noProject);

    // A recording is the user's to end, and a render has what plays.
    if (isRecording (*song))
        return CommandResult::failure (words::recording);

    if (const auto* playback = getSession (context); playback != nullptr && playback->isLentToRender())
        return CommandResult::failure (words::render);

    return std::nullopt;
}

std::optional<CommandResult> AssistantEdits::checkChange (const Edit& edit) const
{
    // Only on its own branch: where the user switched to another, never on theirs, and never switched back.
    if (getPlace (edit) != Place::onBranch)
        return CommandResult::failure (words::notOnBranch (getBranchName (edit)));

    if (const auto* song = findSong (context); song != nullptr && song->isShowingOther())
        return CommandResult::failure (words::versionOpen);

    if (const auto refusal = checkPlaying())
        return refusal;

    if (areVersionsBusy())
        return CommandResult::busyNow (words::versionsBusy);

    // The user's own import or preset, whose step is still to come: theirs, so never among the steps of this change.
    if (isSoundWorkBusy())
        return CommandResult::busyNow (words::soundsBusy);

    return std::nullopt;
}

bool AssistantEdits::isSoundWorkBusy() const
{
    // Until the change it was for is done, too, a tick later: the version that names its AI comes before another's edit.
    return getAudioWork (context).isBusy()
           || std::any_of (edits.begin(), edits.end(), [] (const auto& each) { return each.second.landing.has_value(); });
}

AssistantEdits::Place AssistantEdits::getPlace (const Edit& edit) const
{
    if (edit.stage == Stage::reading)
        return Place::startAnew;

    if (const auto current = getCurrentBranch (context); current.has_value() && current->id == edit.branch)
        return Place::onBranch;

    // The user is on another branch. Where the AI had finished, what they ask of it next is about the song they have open now,
    // so it starts another branch there. In the middle of its work they may only be looking, so it waits for them, unless its
    // branch is done with: deleted, or merged into the one they are on.
    if (edit.stage == Stage::resting)
        return Place::startAnew;

    const auto branches = getBranches (context);
    const auto isThere =
        std::any_of (branches.begin(), branches.end(), [&edit] (const BranchInfo& branch) { return branch.id == edit.branch; });

    if (! isThere)
        return Place::startAnew;

    const auto versions = getVersions (context);
    const auto hasVersions =
        std::any_of (versions.begin(), versions.end(), [&edit] (const VersionInfo& version) { return version.branch == edit.branch; });

    return hasVersions && countCommitsToMerge (context, edit.branch) == 0 ? Place::startAnew : Place::elsewhere;
}

juce::String AssistantEdits::getBranchName (const Edit& edit) const
{
    for (const auto& branch : getBranches (context))
        if (branch.id == edit.branch)
            return branch.name;

    return edit.branchName;
}

//==============================================================================
void AssistantEdits::begin (Edit& edit)
{
    edit.stage = Stage::starting;
    edit.startBegan = now();
    edit.resaved = false;
    edit.branch.clear();
    edit.branchName.clear();
    edit.steps.clear();
    edit.own.clear();
    editing = getKey (edit.client);
    startBranch (juce::String (editing)); // a copy: what follows may clear editing
}

void AssistantEdits::startBranch (const juce::String& key)
{
    auto* edit = find (key);

    if (edit == nullptr || edit->stage != Stage::starting)
        return;

    // Every call it had waiting refused meanwhile (a close begun): no branch for nothing.
    if (edit->calls.empty())
    {
        backToReading (*edit);
        return;
    }

    if (const auto refusal = checkStart (*edit))
    {
        if (refusal->busy && waitToStart (*edit))
            return;

        failStart (*edit, refusal->error);
        return;
    }

    // The user's changes kept first, as a version on their branch, where the song has any since its version: no name, so
    // that the summary of its changes names it, and no madeBy, as they are the user's.
    if (! mayHaveChangesSinceLastVersion (context))
    {
        makeBranch (*edit);
        return;
    }

    saveVersionWith (context, {}, words::savedBefore (edit->client.name), {},
                     [this, kept = std::weak_ptr<bool> (alive), key, serial = edit->serial] (juce::Result result)
                     {
                         if (! kept.expired())
                             afterSave (key, serial, result);
                     });
}

void AssistantEdits::afterSave (const juce::String& key, std::uint64_t serial, const juce::Result& result)
{
    auto* edit = find (key, serial);

    // Stopped or ended meanwhile, or another project open: its calls were refused then.
    if (edit == nullptr || edit->stage != Stage::starting)
        return;

    if (edit->calls.empty())
    {
        backToReading (*edit);
        return;
    }

    // A version that found nothing changed (an edit and its Undo) leaves nothing of the user's to keep.
    if (result.failed() && ! didLastSaveFindNothing (context))
    {
        failStart (*edit, words::couldntSave (result.getErrorMessage()));
        return;
    }

    // The window isn't held while the version is written on the history's thread, so the user may change the song meanwhile
    // (an edit, a value set by hand, a plug-in's own settings): the branch is made only from a save whose copy is the song as
    // it is now (didLastSaveCopyTheSong(): the history's own count of every change), so that nothing of the user's goes on the
    // AI's branch to be credited to it. Otherwise saved again on their branch: once at once, then a tick later each time,
    // until the start limit, past which the song kept changing.
    if (! didLastSaveCopyTheSong (context))
    {
        if (now() - edit->startBegan >= (juce::uint32) retryLimit)
        {
            failStart (*edit, words::keptChanging);
            return;
        }

        if (! edit->resaved)
        {
            edit->resaved = true;
            startBranch (key);
            return;
        }

        edit->waiting = true; // startBranch() at the next tick
        keepTicking();
        return;
    }

    if (const auto refusal = checkStart (*edit))
    {
        if (refusal->busy && waitToStart (*edit))
            return;

        failStart (*edit, refusal->error);
        return;
    }

    makeBranch (*edit);
}

bool AssistantEdits::waitToStart (Edit& edit)
{
    // Asked again at the next tick, for at most retryLimit from its first change; the client then gets these words.
    if (now() - edit.startBegan >= (juce::uint32) retryLimit)
        return false;

    edit.waiting = true;
    keepTicking();
    return true;
}

void AssistantEdits::makeBranch (Edit& edit)
{
    // From the version the song grows from now, the song going on there, in the same turn of the message loop as the song
    // was found to be that version's, so that no edit of the user's comes between.
    const auto key = getKey (edit.client);
    const auto branch = newBranchNamed (context, makeBranchName (edit));

    if (branch.isEmpty())
    {
        failStart (edit, words::couldntBranch);
        return;
    }

    edit.stage = Stage::editing;
    edit.branch = branch;
    edit.lastCall = now();

    if (const auto current = getCurrentBranch (context))
        edit.branchName = current->name;

    tellChanged();
    pump (key);
}

void AssistantEdits::backToReading (Edit& edit)
{
    edit.stage = Stage::reading;
    edit.waiting = false;

    if (editing == getKey (edit.client))
        editing.clear();
}

void AssistantEdits::failStart (Edit& edit, const juce::String& why)
{
    // Its changes refused all at once, the rest run; a later change tries again.
    backToReading (edit);
    const auto key = getKey (edit.client);
    refuseWaiting (edit, why, [] (const Call& call) { return call.kind == Kind::change; });
    pump (key);
}

juce::String AssistantEdits::makeBranchName (const Edit& edit) const
{
    // The client's name and the time of day, with a number after it where another branch has that name (in any case), so
    // that newBranchNamed() never falls back to an "idea-" name; the client's name shortened to leave room for both.
    const auto name = edit.client.name.substring (0, maxBranchName - 12).trimEnd();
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
void AssistantEdits::pump (const juce::String& key)
{
    // Each edit's calls run in order, one at a time; a result given at once runs the next in this loop rather than in the
    // registry's call back, however many wait.
    toRun.insert (key);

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

void AssistantEdits::runCalls (const juce::String& key)
{
    for (;;)
    {
        auto* edit = find (key);

        if (edit == nullptr || edit->running || edit->waiting || edit->calls.empty() || edit->stage == Stage::starting)
            return;

        // One that waited past what its client waits for its answer is refused, never run late.
        if (now() - edit->calls.front().queuedAt >= (juce::uint32) waitLimit)
        {
            auto late = std::move (edit->calls.front());
            edit->calls.pop_front();
            late.done (CommandResult::failure (words::tooLate));
            continue;
        }

        if (auto& call = edit->calls.front(); call.kind != Kind::read)
        {
            std::optional<CommandResult> refusal;

            // Stopped, or another AI began, since it came.
            if (const auto why = refuse (edit->client, call.kind); why.isNotEmpty())
            {
                refusal = CommandResult::failure (why);
            }
            else if (call.kind == Kind::play)
            {
                refusal = checkPlaying();
            }
            else
            {
                const auto startsAnew = getPlace (*edit) == Place::startAnew;

                if (startsAnew && call.commandID != undoCommand)
                {
                    begin (*edit); // its calls run once its branch is made
                    return;
                }

                refusal = startsAnew ? CommandResult::failure (words::nothingToUndo) : checkChange (*edit);
            }

            if (refusal.has_value())
            {
                if (refusal->busy && retry (*edit, call))
                    return;

                auto refused = std::move (call);
                edit->calls.pop_front();
                refused.done (*refusal);
                continue;
            }

            // Back at work on its branch.
            if (call.kind == Kind::change && edit->stage == Stage::resting)
            {
                edit->stage = Stage::editing;
                editing = key;
                tellChanged();
            }
        }

        // Taken by the registry, which runs a change as one undo step named after its command (none for mute, which never is
        // one), and gives its result at once or once the plug-ins' states are in.
        auto taken = std::move (edit->calls.front());
        edit->calls.pop_front();
        edit->running = true;

        auto* registry = taken.registry;
        const auto commandID = taken.commandID;
        const auto arguments = taken.arguments;
        const auto before = std::make_shared<std::optional<Before>>(); // none for one that never ran

        registry->invoke (
            commandID, arguments,
            [this, kept = std::weak_ptr<bool> (alive), key, serial = edit->serial, call = std::move (taken),
             before] (CommandResult result) mutable
            {
                if (kept.expired())
                    call.done (std::move (result));
                else
                    finished (key, serial, std::move (call), *before, result);
            },
            [this, kept = std::weak_ptr<bool> (alive), before]
            {
                if (kept.expired())
                    return;

                if (const auto* song = findSong (context))
                    *before = Before { song->getHistory().getLastNumber(), getAudioWork (context).countAdded() };
            });
    }
}

bool AssistantEdits::retry (Edit& edit, Call& call)
{
    // Asked again at the next tick, for at most retryLimit from its first refusal: never joined to the user's edit.
    const auto time = now();

    if (! call.refused)
    {
        call.refused = true;
        call.firstRefused = time;
    }

    if (time - call.firstRefused >= (juce::uint32) retryLimit)
        return false;

    edit.waiting = true;
    keepTicking();
    return true;
}

void AssistantEdits::finished (const juce::String& key, std::uint64_t serial, Call call, const std::optional<Before>& before,
                               const CommandResult& result)
{
    auto* edit = find (key, serial);

    // Another project open while the registry had it: its result is the client's all the same.
    if (edit == nullptr)
    {
        call.done (result);
        return;
    }

    edit->lastCall = now();

    // The steps the run made, which nothing came between: it and this are one call.
    if (const auto* song = findSong (context); song != nullptr && call.kind == Kind::change && before.has_value())
    {
        std::vector<std::uint64_t> made;

        for (auto number = before->lastStep + 1; number <= song->getHistory().getLastNumber(); ++number)
            made.push_back (number);

        noteSteps (*edit, made);
    }

    // Its sounds are being copied into the project, and its step comes once they are. It runs until then, so that what
    // follows it finds it made.
    if (auto& work = getAudioWork (context);
        call.kind == Kind::change && result.ok && before.has_value() && work.countAdded() > before->soundJobs)
    {
        edit->landing = Landing { std::move (call), result, {} };
        work.whenEnded (before->soundJobs,
                        [this, kept = std::weak_ptr<bool> (alive), key, serial] (const std::vector<std::uint64_t>& steps)
                        {
                            if (kept.expired())
                                return;

                            // Done at the next tick, before which the user may undo it: its step is noted now.
                            if (auto* waiting = find (key, serial); waiting != nullptr && waiting->landing.has_value())
                            {
                                waiting->landing->landed = ! steps.empty();
                                noteSteps (*waiting, steps);
                            }
                        });
        keepTicking();
        return;
    }

    settle (*edit, std::move (call), result);
}

void AssistantEdits::settle (Edit& edit, Call call, const CommandResult& result)
{
    const auto key = getKey (edit.client);
    edit.running = false;

    // A refusal worth asking again (an edit of the user's began, the plug-ins' states are awaited): first in line again,
    // unless a change's AI stopped working meanwhile.
    if (result.busy && (call.kind != Kind::change || edit.stage == Stage::editing))
    {
        edit.calls.push_front (std::move (call));

        if (retry (edit, edit.calls.front()))
            return;

        auto refused = std::move (edit.calls.front());
        edit.calls.pop_front();
        refused.done (result);
        pump (key);
        return;
    }

    // Where Stop came while the registry had it, the version saved for it waited, and names its step.
    if (edit.saveWhenDone)
    {
        edit.saveWhenDone = false;
        queueSave (edit);
    }

    call.done (result);
    pump (key);
}

void AssistantEdits::land (const juce::String& key)
{
    auto* edit = find (key);

    if (edit == nullptr || ! edit->landing.has_value() || ! edit->landing->landed.has_value())
        return;

    auto landing = std::move (*edit->landing);
    edit->landing.reset();
    edit->lastCall = now();

    // Cancelled by the user, or a sound that couldn't be read: the song is as it was.
    if (! *landing.landed)
        landing.result = CommandResult::failure (words::soundsNotIn);

    settle (*edit, std::move (landing.call), landing.result);
}

void AssistantEdits::noteSteps (Edit& edit, const std::vector<std::uint64_t>& made)
{
    const auto* song = findSong (context);

    // None for a change that made no step: mute, one that found nothing to change or was refused, and one that took steps
    // back (undoOwnSteps()).
    if (song == nullptr || made.empty())
        return;

    const auto& history = song->getHistory();
    const auto names = history.getUndoNames(); // the latest first
    edit.own.insert (made.begin(), made.end());

    for (int i = names.size(); --i >= 0;)
        if (const auto number = history.getUndoNumber (i); std::find (made.begin(), made.end(), number) != made.end())
            edit.steps.push_back ({ number, names[i] });

    if (edit.stage == Stage::editing)
        tellChanged();
}

std::vector<AssistantEdits::OwnStep> AssistantEdits::getStepsInSong (const Edit& edit) const
{
    // Without those undone since, by its own ai.undo or by the user.
    std::vector<OwnStep> inSong;

    if (const auto* song = findSong (context))
        std::copy_if (edit.steps.begin(), edit.steps.end(), std::back_inserter (inSong),
                      [song] (const OwnStep& step) { return isStepInSong (*song, step.number); });

    return inSong;
}

CommandResult AssistantEdits::undoOwnSteps (int count)
{
    auto* edit = find (editing);
    auto* song = findSong (context);

    if (edit == nullptr || ! edit->running || song == nullptr)
        return CommandResult::failure (words::undoNotYours);

    // Its own alone, from the latest step back: the first that isn't stands before the rest.
    const auto& history = song->getHistory();
    auto undone = CommandValue::makeList();

    while (undone.size() < count && canUndo (*song) && edit->own.count (history.getUndoNumber()) > 0)
    {
        undone.add (history.getUndoName());
        undo (*song);
    }

    if (undone.size() == 0)
        return CommandResult::failure (words::nothingToUndo);

    auto left = 0;

    while (edit->own.count (history.getUndoNumber (left)) > 0)
        ++left;

    tellChanged();

    auto value = CommandValue::makeRecord();
    value.set ("undone", undone);
    value.set ("left", left);
    return CommandResult::success (value);
}

void AssistantEdits::timerCallback()
{
    std::vector<juce::String> due, landed;
    std::vector<Call> late;
    const auto time = now();

    for (auto& [key, edit] : edits)
    {
        // What waited past what its client waits for its answer, refused rather than run late: taken out here, answered
        // below, as an answer may run another call.
        for (auto it = edit.calls.begin(); it != edit.calls.end();)
        {
            if (time - it->queuedAt >= (juce::uint32) waitLimit)
            {
                late.push_back (std::move (*it));
                it = edit.calls.erase (it);
            }
            else
            {
                ++it;
            }
        }

        if (edit.waiting)
        {
            edit.waiting = false;
            due.push_back (key);
        }

        if (edit.landing.has_value() && edit.landing->landed.has_value())
            landed.push_back (key);
    }

    for (auto& call : late)
        call.done (CommandResult::failure (words::tooLate));

    for (const auto& key : landed)
        land (key);

    for (const auto& key : due)
    {
        if (const auto* edit = find (key); edit != nullptr && edit->stage == Stage::starting)
            startBranch (key);
        else
            pump (key);
    }

    restIfQuiet();

    if (isSaveDue())
        saveNext();

    keepTicking();
}

void AssistantEdits::restIfQuiet()
{
    // An app that asked nothing for so long is done, whether it says so or not: its version saved, so that another may edit.
    // The Assistant panel says itself when its model is done.
    auto* edit = find (editing);

    if (edit == nullptr || edit->stage != Stage::editing || edit->client.ownChat || edit->running || ! edit->calls.empty()
        || now() - edit->lastCall < (juce::uint32) idleLimit)
        return;

    rest (*edit, words::ended);
    tellChanged();
}

void AssistantEdits::keepTicking()
{
    const auto isBusy = isSaveDue()
                        || std::any_of (edits.begin(), edits.end(), [] (const auto& each)
                                        { return each.second.waiting || each.second.landing.has_value() || ! each.second.calls.empty(); });
    const auto* edit = findEditing();
    const auto mayGoQuiet = edit != nullptr && edit->stage == Stage::editing && ! edit->client.ownChat;
    const auto interval = isBusy ? retryInterval : (mayGoQuiet ? juce::jlimit (retryInterval, 5000, idleLimit / 4) : 0);

    if (interval == 0)
        stopTimer();
    else if (! isTimerRunning() || getTimerInterval() != interval)
        startTimer (interval);
}

//==============================================================================
std::optional<AssistantEditing> AssistantEdits::getEditing() const
{
    const auto* edit = findEditing();

    if (edit == nullptr || edit->stage != Stage::editing)
        return std::nullopt;

    return AssistantEditing { edit->client.name, edit->branch, (int) getStepsInSong (*edit).size() };
}

bool AssistantEdits::stop()
{
    auto* edit = find (editing);

    if (edit == nullptr || (edit->stage != Stage::editing && edit->stage != Stage::starting))
        return false;

    // The Assistant panel's model stops for this turn, as the user's next message is what lets it go on. Every AI app that
    // edits stops, not this one alone: another would otherwise go on where it stopped.
    if (edit->client.ownChat)
        stoppedTurn = edit->client.turn;

    if (std::any_of (edits.begin(), edits.end(), [] (const auto& each) { return ! each.second.client.ownChat; }))
        appsStopped = true;

    rest (*edit, edit->client.ownChat ? words::stoppedHere : words::stopped);
    tellChanged();
    return true;
}

void AssistantEdits::letAppsContinue()
{
    if (! appsStopped)
        return;

    appsStopped = false;
    tellChanged();
}

void AssistantEdits::end (const AssistantClient& given)
{
    auto client = given;
    client.name = toClientName (given.name);
    const auto key = getKey (client);
    auto* edit = find (key);

    if (edit == nullptr)
        return;

    refuseWaiting (*edit, words::ended, [&client] (const Call& call) { return call.session == client.session; });
    edit = find (key); // an answer may have ended more

    // Another session of the same app still asks: its edit goes on. What this one had the registry run answers it all the same.
    if (edit == nullptr || ! edit->calls.empty())
        return;

    if (edit->stage == Stage::editing || edit->stage == Stage::starting)
    {
        const auto wasEditing = edit->stage == Stage::editing;
        rest (*edit, words::ended);

        if (wasEditing)
            tellChanged();
    }

    // Nothing of it to go on with.
    if (edit = find (key); edit != nullptr && edit->stage == Stage::reading && ! edit->running && edit->calls.empty())
        edits.erase (key);

    keepTicking();
}

void AssistantEdits::rest (Edit& edit, const juce::String& why)
{
    const auto key = getKey (edit.client);

    if (editing == key)
        editing.clear();

    // Its changes saved as a version on its branch (with the user's own edits on it since, as on any branch), once the song
    // is there and the history can take it: named by the summary, its note the steps the AI made, and who made them; after
    // the change the registry has of it, which goes in that version.
    if (edit.stage == Stage::editing)
    {
        edit.stage = Stage::resting;

        if (edit.running)
            edit.saveWhenDone = true;
        else
            queueSave (edit);
    }
    else if (edit.stage == Stage::starting)
    {
        edit.stage = Stage::reading;
    }

    refuseWaiting (edit, why, [] (const Call& call) { return call.kind != Kind::read; });
    pump (key);
}

void AssistantEdits::queueSave (Edit& edit)
{
    saves.push_back ({ .branch = edit.branch,
                       .note = describeSteps (edit),
                       .madeBy = toOneLineName (edit.client.name + " " + edit.client.version, maxMadeBy) });
    edit.steps.clear();
    saveNext();
}

void AssistantEdits::refuseWaiting (Edit& edit, const juce::String& why, const std::function<bool (const Call&)>& which)
{
    // Taken out first, then answered: an answer may run another call.
    std::vector<Call> refused;
    std::deque<Call> left;

    for (auto& call : edit.calls)
    {
        if (which (call))
            refused.push_back (std::move (call));
        else
            left.push_back (std::move (call));
    }

    edit.calls = std::move (left);
    edit.waiting = false;

    for (auto& call : refused)
        call.done (CommandResult::failure (why));
}

void AssistantEdits::saveNext()
{
    // Never given up on while the project is open: each waits until the song is on its branch (versionsChanged() looks again
    // as the user comes back to it; nothing polls meanwhile), then until the history is free and no edit of the user's is
    // half done.
    if (saving || findSong (context) == nullptr || isMerging (context))
        return;

    const auto current = getCurrentBranch (context);

    if (! current.has_value())
        return;

    for (auto it = saves.begin(); it != saves.end();)
    {
        if (it->branch != current->id)
        {
            ++it;
            continue;
        }

        const auto* history = getVersionHistory (context);

        if (isSavingVersion (context) || isReadingVersions (context) || (history != nullptr && history->isReadingForCommand())
            || context.isHoldingForWork() || isSoundWorkBusy() || isAnyEditInProgress())
        {
            keepTicking();
            return;
        }

        const auto taken = *it;
        it = saves.erase (it);

        if (! mayHaveChangesSinceLastVersion (context))
            continue;

        saving = true;
        saveVersionWith (context, {}, taken.note, taken.madeBy,
                         [this, kept = std::weak_ptr<bool> (alive)] (juce::Result)
                         {
                             if (kept.expired())
                                 return;

                             saving = false;
                             saveNext();
                         });
        return;
    }
}

void AssistantEdits::versionsChanged()
{
    if (isSaveDue())
        saveNext();
}

juce::String AssistantEdits::describeSteps (const Edit& edit) const
{
    // The steps' names in order, the first maxStepsInNote and how many more: "Insert Track, Rename Track and Write Notes.".
    const auto steps = getStepsInSong (edit);

    if (steps.empty())
        return {};

    juce::StringArray listed;

    for (size_t i = 0; i < juce::jmin ((size_t) maxStepsInNote, steps.size()); ++i)
        listed.add (steps[i].name);

    if (steps.size() > (size_t) maxStepsInNote)
        listed.add (words::moreSteps ((int) steps.size() - maxStepsInNote));

    return words::stepsMade (text::joinList (listed));
}

void AssistantEdits::forgetAll()
{
    const auto wasEditing = getEditing().has_value();
    auto gone = std::move (edits);
    edits.clear();
    editing.clear();
    saves.clear();
    toRun.clear();
    stopTimer();

    // What the history of the project that closes still saves for an AI answers nothing of this one's.
    alive = std::make_shared<bool> (true);
    saving = false;

    for (auto& [key, edit] : gone)
    {
        if (edit.landing.has_value()) // the audio work gave its sounds up with the project
            edit.landing->call.done (CommandResult::failure (words::anotherProject));

        refuseWaiting (edit, words::anotherProject, [] (const Call&) { return true; });
    }

    if (wasEditing)
        tellChanged();
}

void AssistantEdits::refuseAll (const juce::String& why)
{
    // One starting goes back to reading: the save under way finds it so, and makes no branch.
    for (auto& [key, edit] : edits)
    {
        refuseWaiting (edit, why, [] (const Call&) { return true; });

        if (edit.stage == Stage::starting)
            backToReading (edit);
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

bool areAssistantAppsStopped (const ProjectContext& context)
{
    return getAssistantEdits (context).areAppsStopped();
}

void letAssistantAppsContinue (ProjectContext& context)
{
    getAssistantEdits (context).letAppsContinue();
}

bool isAssistantTurnStopped (const ProjectContext& context, int turn)
{
    return getAssistantEdits (context).isTurnStopped (turn);
}

void addAssistantCommands (CommandRegistry& registry, ProjectContext& context)
{
    // Offered to people alone (the transport bar's buttons run them): no undo step, as what Stop saves is a version, not a
    // change.
    registry.add ({ .id = "ai.stopEditing",
                    .name = commandWords::ai::stopEditing::name,
                    .category = categories::edit,
                    .description = commandWords::ai::stopEditing::description,
                    .synonyms = splitSynonyms (commandWords::ai::stopEditing::synonyms),
                    .perform = [&context] { stopAssistantEditing (context); },
                    .isEnabled = [&context] { return getAssistantEditing (context).has_value(); } });

    registry.add ({ .id = "ai.letContinue",
                    .name = commandWords::ai::letContinue::name,
                    .category = categories::edit,
                    .description = commandWords::ai::letContinue::description,
                    .synonyms = splitSynonyms (commandWords::ai::letContinue::synonyms),
                    .perform = [&context] { letAssistantAppsContinue (context); },
                    .isEnabled = [&context] { return areAssistantAppsStopped (context); } });

    // Offered to an AI alone, for its own mistakes: people have Undo, which takes back anyone's steps.
    registry.add ({ .id = AssistantEdits::undoCommand,
                    .name = commandWords::ai::undo::name,
                    .category = categories::edit,
                    .description = commandWords::ai::undo::description,
                    .parameters = { { .name = "steps",
                                      .kind = CommandValue::Kind::integer,
                                      .description = parameterWords::undoSteps,
                                      .minimum = 1,
                                      .maximum = maxStepsUndone } },
                    .performWith =
                        [&context] (const CommandValue& arguments)
                    {
                        const auto* steps = arguments.find ("steps");
                        return getAssistantEdits (context).undoOwnSteps (steps != nullptr ? (int) steps->asInteger().value_or (1) : 1);
                    },
                    .assistant = AssistantTools::small });
}
} // namespace phazite
