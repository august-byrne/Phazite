// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Undo.h"
#include "CommandRegistry.h"
#include "model/base/internal/Schema.h"

#include <PhaziteText/model-commands.h>
#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::commands;

namespace
{
    // The song's histories with a gesture in progress (message thread only).
    std::vector<SongHistory*>& getOpenGestures()
    {
        static std::vector<SongHistory*> open;
        return open;
    }

    bool isInGesture (const SongHistory& history)
    {
        const auto& open = getOpenGestures();
        return std::find (open.begin(), open.end(), &history) != open.end();
    }

    // The song's histories with a recording's step in progress that began it, one for each (message thread only).
    std::vector<const SongHistory*>& getOpenRecordings()
    {
        static std::vector<const SongHistory*> open;
        return open;
    }

    // The changes waiting for a song's gesture to end (Gesture::whenEnded()), each with its history and its owner, in order
    // (message thread only).
    struct WaitingChange
    {
        SongHistory* history = nullptr;
        const void* owner = nullptr;
        std::function<void()> change;
    };

    std::vector<WaitingChange>& getWaitingChanges()
    {
        static std::vector<WaitingChange> waiting;
        return waiting;
    }

    // The trials open, each for its song's history (message thread only).
    std::vector<Trial*>& getOpenTrials()
    {
        static std::vector<Trial*> open;
        return open;
    }

    bool isOpenTrial (const Trial* trial)
    {
        const auto& open = getOpenTrials();
        return std::find (open.begin(), open.end(), trial) != open.end();
    }

    // What the outermost step that ended last said of what it made (UndoStep::tellOutcome()), until it is taken or the next
    // begins (message thread only).
    juce::String& getStepOutcome()
    {
        static juce::String outcome;
        return outcome;
    }

} // namespace

// The song's history takes a step back or forth: what plays follows the song (its playback session listens to it), values set
// by hand included. What a trial tries is kept first, so that an undo takes it back, as a step that can be redone.
std::uint64_t countHistoryMoves (const Song& song)
{
    return song.getHistory().countMovesByHand();
}

bool isChangeInStep (const Song& song)
{
    const auto& history = song.getHistory();

    if (song.isWritingOutsideHistory() || isInGesture (history))
        return true;

    for (const auto* step = UndoStep::current; step != nullptr; step = step->outer)
        if (&step->history == &history)
            return true;

    for (const auto* trial : getOpenTrials())
        if (trial->applying && trial->getHistory() == &history)
            return true;

    const auto& recordings = getOpenRecordings();
    return std::find (recordings.begin(), recordings.end(), &history) != recordings.end();
}

void undo (Song& song)
{
    if (song.isShowingOther())
        return; // a trial holds the history (Trial::holdHistory())

    auto& history = song.getHistory();
    const auto steps = history.countDone();
    Trial::keepOpenTrial (song);

    // What was tried put back instead, as it couldn't be kept (a file Swap can't copy): undone with that, not the step before it.
    if (history.countDone() < steps)
        return;

    history.noteMoveByHand();
    history.undoStep();
}

void redo (Song& song)
{
    if (song.isShowingOther())
        return;

    auto& history = song.getHistory();
    Trial::keepOpenTrial (song);

    if (! history.canRedo())
        return;

    history.noteMoveByHand();
    history.redoStep();
}

bool canUndo (const Song& song)
{
    return ! song.isShowingOther() && song.getHistory().canUndo();
}

bool canRedo (const Song& song)
{
    return ! song.isShowingOther() && song.getHistory().canRedo();
}

HistorySteps getHistorySteps (const Song& song)
{
    // The steps Undo would take back newest first, and those Redo would do again oldest first.
    const auto& history = song.getHistory();
    auto done = history.getUndoNames();
    auto ahead = history.getRedoNames();

    // While a trial holds the history, under the steps on top of it and its own: the song's redo steps, done again.
    if (const auto* held = Trial::findHolding (history))
    {
        const auto above = held->countStepsOnTop() + held->heldSets;
        ahead.clear();

        for (int i = 0; i < held->heldRedo; ++i)
            ahead.insert (0, done[above + i]);

        done.removeRange (0, above + held->heldRedo);
    }

    HistorySteps steps;
    steps.ahead = ahead;

    for (int i = done.size(); --i >= 0;)
        steps.done.add (done[i]);

    return steps;
}

bool isStepInSong (const Song& song, std::uint64_t number)
{
    const auto& history = song.getHistory();

    // While a trial holds the history, the steps on top of it, its own and, under them, the song's redo steps, done again out
    // of sight, are all undone as it is put back.
    if (const auto* held = Trial::findHolding (history))
        for (int i = held->countStepsOnTop() + held->heldSets + held->heldRedo; --i >= 0;)
            if (history.getUndoNumber (i) == number)
                return false;

    return history.isInSong (number);
}

void startHistoryAgain (Song& song, int lastSteps)
{
    auto& history = song.getHistory();

    if (lastSteps <= 0 || history.countChangesInOpenStep() == 0)
    {
        jassert (lastSteps <= 0); // the last a step with changes, just ended
        history.clear();
        return;
    }

    history.keepLastSteps (lastSteps);
}

void undoOrRedo (Song& song)
{
    if (canRedo (song))
        redo (song);
    else
        undo (song);
}

juce::String describeUndo (Song* song)
{
    namespace names = words::commands::edit::undo;

    if (song == nullptr)
        return names::name;

    if (song->isShowingOther())
        return names::backToNowFirst; // greyed: a version is open (Trial::holdHistory())

    // "Undo Change Volume": with the name of the step, when there is a step and it is named.
    const auto& history = song->getHistory();
    const auto step = history.getUndoName();
    return history.canUndo() && step.isNotEmpty() ? juce::String (names::withStep (step)) : juce::String (names::name);
}

juce::String describeRedo (Song* song)
{
    namespace names = words::commands::edit::redo;

    if (song == nullptr)
        return names::name;

    if (song->isShowingOther())
        return names::backToNowFirst;

    const auto step = song->getHistory().getRedoName();
    return canRedo (*song) && step.isNotEmpty() ? juce::String (names::withStep (step)) : juce::String (names::name);
}

juce::String describeUndoOrRedo (Song* song)
{
    return song != nullptr && canRedo (*song) ? describeRedo (song) : describeUndo (song);
}

UndoStep::UndoStep (Song& song, const juce::String& stepName)
    : UndoStep (song.getHistory(), stepName)
{
}

UndoStep::UndoStep (SongHistory& songHistory, const juce::String& stepName)
    : history (songHistory),
      outer (current),
      name (stepName)
{
    // Within a gesture, a trial's change, or another step for the same song, it joins that one. Else what a trial tried is
    // kept first, as a step of its own.
    auto joinsOuterStep = isInGesture (history);

    for (auto* trial : getOpenTrials())
        joinsOuterStep = joinsOuterStep || (trial->applying && trial->getHistory() == &history);

    for (auto* step = outer; step != nullptr && ! joinsOuterStep; step = step->outer)
        joinsOuterStep = &step->history == &history;

    if (! joinsOuterStep)
    {
        Trial::keepOpenTrial (history, nullptr);
        history.noteMoveByHand();
        history.beginStep (name);
        begun = true;
        Trial::stepBegins (history, this, name);
    }

    if (findOutermostStep (history, outer) == nullptr)
        getStepOutcome().clear(); // what an earlier step said is no news of this one

    current = this;
}

UndoStep::~UndoStep()
{
    jassert (current == this); // steps end in the reverse order of their beginning, on the message thread
    current = outer;

    if (findOutermostStep (history, outer) == nullptr)
        getStepOutcome() = outcome;

    if (begun)
        Trial::stepEnds (history, this);
}

UndoStep* UndoStep::findOutermostStep (SongHistory& songHistory, UndoStep* from)
{
    UndoStep* found = nullptr;

    for (auto* step = from; step != nullptr; step = step->outer)
        if (&step->history == &songHistory)
            found = step;

    return found;
}

void UndoStep::tellOutcome (Song& song, const juce::String& asked, const juce::String& made, const juce::String& said)
{
    auto* step = findOutermostStep (song.getHistory(), current);

    if (step == nullptr)
        return;

    if (step->begun && step->name == asked && made.isNotEmpty())
        song.getHistory().renameStep (made);

    step->outcome = said;
}

juce::String takeCommandOutcome()
{
    return std::exchange (getStepOutcome(), {});
}

//==============================================================================
Gesture::Gesture (Song& s, const juce::String& name)
    : song (s),
      open (true)
{
    auto& history = song.getHistory();
    jassert (! isInGesture (history)); // one at a time for a song
    Trial::keepOpenTrial (history, nullptr);
    redoStepsBefore = history.countAhead();
    history.noteMoveByHand();
    history.beginStep (name);
    getOpenGestures().push_back (&history);
    Trial::stepBegins (history, this, name);
}

Gesture::~Gesture()
{
    commit();
}

void Gesture::commit()
{
    if (! open)
        return;

    auto& gestures = getOpenGestures();
    auto* history = &song.getHistory();
    gestures.erase (std::remove (gestures.begin(), gestures.end(), history), gestures.end());
    open = false;

    // An edit of a song shown in place (a version open) ends what shows it first, so that what waited is a step after it.
    Trial::stepEnds (*history, this);

    // What waited for it, now, in order: each takes it out before it runs, so that one it adds meanwhile waits on.
    for (auto& waiting = getWaitingChanges(); ! isInGesture (*history);) // until a change begins another gesture
    {
        const auto next = std::find_if (waiting.begin(), waiting.end(), [history] (const auto& each) { return each.history == history; });

        if (next == waiting.end())
            break;

        const auto change = std::move (next->change);
        waiting.erase (next);
        change();
    }
}

bool Gesture::isInProgress (Song& song)
{
    return isInGesture (song.getHistory());
}

void Gesture::whenEnded (Song& song, const void* owner, std::function<void()> change)
{
    if (! isInProgress (song))
    {
        change();
        return;
    }

    getWaitingChanges().push_back ({ &song.getHistory(), owner, std::move (change) });
}

void Gesture::forget (const void* owner)
{
    std::erase_if (getWaitingChanges(), [owner] (const auto& each) { return each.owner == owner; });
}

void Gesture::rollBack()
{
    if (! open)
        return;

    song.getHistory().takeBackOpenStep (redoStepsBefore);
    commit();
}

//==============================================================================
Trial::Trial (Song& s, const juce::String& stepName, std::function<void()> keepWhatWasTried)
    : song (&s),
      name (stepName),
      keepFirst (std::move (keepWhatWasTried))
{
    // One trial with changes at a time for a history: one tried meanwhile is kept first, as a step beginning would keep it.
    keepOpenTrial (s);
    getOpenTrials().push_back (this);
}

Trial::~Trial()
{
    putBack();
}

SongHistory* Trial::getHistory() const
{
    return song != nullptr ? &song->getHistory() : nullptr;
}

bool Trial::hasChanges() const
{
    // Holding the history: with its step. Else begun, and with changes since: a step that began elsewhere meanwhile, while it
    // had none, made it begin again.
    auto* history = getHistory();

    if (holding)
        return open && heldSets > 0;

    return open && begun && history != nullptr && history->countChangesInOpenStep() > 0;
}

void Trial::apply (const std::function<void()>& change, bool fromStart)
{
    auto* history = getHistory();

    if (! open || history == nullptr)
        return;

    // Holding the history: from the song's own, always, its step undone first; not under a step begun on top of it, nor
    // with changes on top of it.
    if (holding)
    {
        jassert (stepsOnTop.empty() && countStepsOnTop() == 0);

        if (! stepsOnTop.empty() || countStepsOnTop() > 0)
            return;

        undoHeld();
        history->noteMoveByHand();
        history->beginStep (name);
        begun = true;

        {
            const juce::ScopedValueSetter<bool> applyingNow (applying, true);
            change();
        }

        heldSets = history->countChangesInOpenStep() > 0 ? 1 : 0;
        heldAt = history->countDone();
        return;
    }

    if (fromStart && hasChanges())
    {
        history->takeBackOpenStep (redoStepsBefore);
        begun = false;
    }

    if (! hasChanges())
    {
        // Another trial of the history with changes is kept first, closed, so that each has its own step: begun alongside it,
        // each counted the other's changes as its own, and one kept or put back the other's with its own (2026-11-14).
        keepOpenTrial (*history, this);
        redoStepsBefore = history->countAhead();
        history->noteMoveByHand();
        history->beginStep (name);
        begun = true;
        stepBegins (*history, this, name);
    }

    const juce::ScopedValueSetter<bool> applyingNow (applying, true);
    change();
}

void Trial::undoHeld()
{
    if (auto* history = getHistory())
        for (; heldSets > 0; --heldSets)
            history->undoStep();
}

void Trial::rename (const juce::String& newName)
{
    name = newName;

    if (! holding && hasChanges())
        getHistory()->renameStep (name);
}

void Trial::keep (const juce::String& keptName)
{
    if (! open)
        return;

    // Holding the history, its step is kept under the name it was given, which no step on top of it can be renamed past.
    if (! holding && hasChanges())
        getHistory()->renameStep (keptName);

    close();

    if (auto* history = getHistory())
        stepEnds (*history, this);
}

void Trial::putBack()
{
    if (! open)
        return;

    if (holding)
    {
        putBackHeld();
        return;
    }

    if (hasChanges())
        getHistory()->takeBackOpenStep (redoStepsBefore);

    close();

    if (auto* history = getHistory())
        stepEnds (*history, this);
}

void Trial::close()
{
    open = false;
    auto& trials = getOpenTrials();
    trials.erase (std::remove (trials.begin(), trials.end(), this), trials.end());
    heldSets = heldRedo = heldAt = 0;
    stepsOnTop.clear();

    if (std::exchange (holding, false) && song != nullptr)
        song->setShowingOther (false);
}

int Trial::countStepsOnTop() const
{
    auto* history = getHistory();
    return holding && history != nullptr ? juce::jmax (0, history->countDone() - heldAt) : 0;
}

void Trial::holdHistory (Holder heldBy)
{
    jassert (open && ! hasChanges()); // before its first change

    if (! open || song == nullptr)
        return;

    holder = std::move (heldBy);
    holding = true;
    auto& history = song->getHistory();
    heldRedo = history.countAhead();
    song->setShowingOther (true); // before the redo steps are done again: what hears it takes the song as it is

    // The song's redo steps done again, out of sight, so that its step goes on top of them and putBackHeld() takes everything
    // back with undos alone: a version kept as a restore keeps them under it, and Undo reaches them (countUndosBack()).
    for (int i = 0; i < heldRedo; ++i)
        history.redoStep();

    heldAt = history.countDone();
}

void Trial::putBackHeld (const std::function<void()>& whileHeld)
{
    auto* history = getHistory();

    if (! open || ! holding || history == nullptr)
        return;

    const juce::ScopedValueSetter<bool> puttingBackNow (puttingBack, true); // what ends meanwhile is no edit

    // A trial with changes on top of it (Swap's), put back by its own putBack(), so that it leaves nothing begun.
    for (auto* trial : std::vector<Trial*> (getOpenTrials())) // a copy: putting one back closes it
        if (isOpenTrial (trial) && trial != this && ! trial->holding && trial->getHistory() == history && trial->hasChanges())
            trial->putBack();

    // Steps begun on top of it and still open, taken back first (undone, and dropped below); they go on after, on the song's
    // own.
    const auto goesOn = ! stepsOnTop.empty();
    const auto goesOnAs = stepOnTopName;

    for (auto above = countStepsOnTop(); above > 0; --above)
        history->undoStep();

    undoHeld();
    const auto ownRedoSteps = heldRedo;

    for (; heldRedo > 0; --heldRedo)
        history->undoStep();

    // The song's redo steps as they were: those it had (done again under its step, undone now), and none past them.
    history->dropRedoStepsPast (ownRedoSteps);

    if (whileHeld != nullptr)
        whileHeld();

    close();

    if (goesOn)
        history->beginStep (goesOnAs);
}

bool Trial::putBackShowing (Song& song)
{
    const auto& history = song.getHistory();
    const auto trials = getOpenTrials(); // a copy: putting one back closes it

    for (auto* trial : trials)
    {
        if (! isOpenTrial (trial) || ! trial->holding || trial->getHistory() != &history)
            continue;

        // A copy: the call puts the trial back, which may destroy it. Its owner may refuse (a render has the song): then it
        // stays, and nothing is written. Only one without an owner's way is put back as it is.
        if (const auto putBackFirst = trial->holder.putBack; putBackFirst != nullptr)
            putBackFirst();
        else if (isOpenTrial (trial))
            trial->putBack();
    }

    return findHolding (history) == nullptr;
}

bool Trial::makeWayForEdit (Song& song)
{
    const auto& history = song.getHistory();
    auto* held = findHolding (history);

    if (held == nullptr)
        return true;

    // A copy: the call ends the hold, which may destroy the trial. Refused, the hold may have ended all the same (the version
    // kept as a step, where its branch couldn't be made): what asked was told it must be made, so it doesn't go on.
    const auto edited = held->holder.edited;
    const auto made = edited != nullptr && edited (true);
    return made && findHolding (history) == nullptr;
}

bool Trial::isStepOpenOnHeld (const Song& song)
{
    const auto* held = findHolding (song.getHistory());
    return held != nullptr && ! held->stepsOnTop.empty();
}

bool Trial::isTrialOnHeld (const Song& song)
{
    const auto& history = song.getHistory();

    if (findHolding (history) == nullptr)
        return false;

    for (auto* trial : getOpenTrials())
        if (! trial->holding && trial->getHistory() == &history && trial->hasChanges())
            return true;

    return false;
}

Trial* Trial::findHolding (const SongHistory& history)
{
    for (auto* trial : getOpenTrials())
        if (trial->holding && trial->getHistory() == &history)
            return trial;

    return nullptr;
}

void Trial::stepBegins (SongHistory& history, const void* by, const juce::String& stepName)
{
    auto* held = findHolding (history);

    if (held == nullptr || held->applying)
        return;

    if (held->stepsOnTop.empty())
        held->stepOnTopName = stepName;

    held->stepsOnTop.push_back (by);
}

void Trial::stepEnds (SongHistory& history, const void* by)
{
    auto* held = findHolding (history);

    if (held == nullptr)
        return;

    auto& open = held->stepsOnTop;
    const auto found = std::find (open.begin(), open.end(), by);

    if (found == open.end())
        return;

    open.erase (found);

    // Once the last begun on top of it has ended (steps begun inside one another, which can end in another order), and
    // not as it is put back. Without changes on top of it, nothing happened: it holds on.
    if (! open.empty() || held->puttingBack || held->countStepsOnTop() == 0)
        return;

    // A copy: the call ends the hold, which may destroy the trial. Refused (an owner without a way), it is kept as it is, the
    // steps on top of it.
    const auto edited = held->holder.edited;

    if (edited != nullptr && edited (false))
        return;

    if (auto* still = findHolding (history))
        still->keep (still->name);
}

void Trial::keepOpenTrial (Song& song)
{
    keepOpenTrial (song.getHistory(), nullptr);
}

void Trial::keepOpenTrial (SongHistory& history, const Trial* except)
{
    const auto trials = getOpenTrials(); // a copy: keeping one closes it

    for (auto* trial : trials)
    {
        // One whose keep is under way is kept by it, once. One that holds the history stays: what begins goes on top of it, and
        // is told to it as it ends (stepEnds()).
        if (! isOpenTrial (trial) || trial == except || trial->getHistory() != &history || trial->applying || trial->keepPending
            || trial->holding)
            continue;

        // Without changes, it begins again at its next one, after the step beginning now.
        if (! trial->hasChanges())
        {
            trial->begun = false;
            continue;
        }

        // A copy: the call may keep the trial, which may destroy it.
        if (const auto keepWhatWasTried = trial->keepFirst; keepWhatWasTried != nullptr)
            keepWhatWasTried();

        if (isOpenTrial (trial))
            trial->keep (trial->name);
    }
}

bool Trial::isKeepPending (const Song& song)
{
    for (auto* trial : getOpenTrials())
        if (trial->getHistory() == &song.getHistory() && trial->keepPending)
            return true;

    return false;
}

bool Trial::isInProgress (const Song& song)
{
    return isInProgress (song.getHistory());
}

bool Trial::isInProgress (const SongHistory& history)
{
    for (auto* trial : getOpenTrials())
        if (trial->getHistory() == &history && (trial->holding || trial->hasChanges()))
            return true;

    return false;
}

bool Trial::isAnyInProgress()
{
    for (auto* trial : getOpenTrials())
        if (trial->holding || trial->hasChanges())
            return true;

    return false;
}

bool isAnyEditInProgress()
{
    return ! getOpenGestures().empty() || Trial::isAnyInProgress();
}

bool Trial::isTrying (const Song& song)
{
    for (auto* trial : getOpenTrials())
        if (trial->getHistory() == &song.getHistory() && ! trial->holding && trial->hasChanges())
            return true;

    return false;
}

//==============================================================================
RecordingStep::RecordingStep (Song& song, const juce::String& name)
    : history (song.getHistory())
{
    if (! isInGesture (history))
    {
        Trial::keepOpenTrial (history, nullptr);
        history.beginStep (name);
        begun = true;
        getOpenRecordings().push_back (&history);

        // On a song shown in place (a version open), what it records goes on top of what shows it, and is an edit of it as
        // it ends with changes (a branch), as any step's; one that records nothing changed nothing.
        Trial::stepBegins (history, this, name);
    }
}

RecordingStep::~RecordingStep()
{
    if (! begun)
        return;

    auto& recordings = getOpenRecordings();

    if (const auto found = std::find (recordings.begin(), recordings.end(), &history); found != recordings.end())
        recordings.erase (found);

    Trial::stepEnds (history, this);
}

std::function<void()> withSong (const Selection& selection, std::function<void (Song&)> action)
{
    return [&selection, action]
    {
        if (auto* song = selection.getSong())
            action (*song);
    };
}

std::function<bool()> ifSong (const Selection& selection, std::function<bool (const Song&)> test)
{
    return [&selection, test]
    {
        auto* song = selection.getSong();
        return song != nullptr && test (*song);
    };
}

std::function<SongHistory*()> undoTargetOf (const Selection& selection)
{
    return [&selection]() -> SongHistory*
    {
        auto* song = selection.getSong();
        return song != nullptr ? &song->getHistory() : nullptr;
    };
}

std::function<CommandResult (const CommandValue&)> withSongArguments (const Selection& selection,
                                                                      std::function<CommandResult (Song&, const CommandValue&)> action)
{
    return [&selection, action] (const CommandValue& arguments)
    {
        if (auto* song = selection.getSong())
            return action (*song, arguments);

        return CommandResult::failure (words::invoke::noProject);
    };
}
} // namespace phazite
