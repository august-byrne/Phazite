// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SongHistory.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace phazite
{
SongHistory::SongHistory (int stepsKept)
{
    setLimit (stepsKept);
}

SongHistory::~SongHistory() = default;

//==============================================================================
void SongHistory::record (std::unique_ptr<Change> change)
{
    jassert (! moving && ! telling); // nothing changes the song while an undo or a redo is under way, or while it is told
    jassert (change != nullptr);

    if (moving || change == nullptr)
        return;

    if (! stepOpen)
    {
        // A new step: the steps to redo set aside while it is open, then gone.
        setAside.clear();
        const auto firstAhead = steps.begin() + done;
        std::move (firstAhead, steps.end(), std::back_inserter (setAside));
        steps.erase (firstAhead, steps.end());

        steps.push_back ({ nextName, {}, ++lastNumber });
        ++done;
        stepOpen = true;
    }

    jassert (done > 0 && done == (int) steps.size()); // an open step is the last done, with nothing to redo
    steps.back().changes.add (change.release());
    dropPastLimit();
}

SongHistory::Change* SongHistory::findInOpenStep (const void* owner) const noexcept
{
    if (! stepOpen || owner == nullptr)
        return nullptr;

    const auto& changes = steps[(size_t) (done - 1)].changes;

    for (auto i = changes.size(); --i >= 0;)
        if (auto* change = changes.getUnchecked (i); change->getOwner() == owner)
            return change;

    return nullptr;
}

//==============================================================================
void SongHistory::beginStep (const juce::String& name)
{
    jassert (! telling); // a listener begins no step while it is told

    closeOpenStep();
    nextName = name;
}

void SongHistory::renameStep (const juce::String& name)
{
    jassert (! telling);

    if (stepOpen)
        steps[(size_t) (done - 1)].name = name;
    else
        nextName = name;
}

bool SongHistory::undoStep()
{
    jassert (! moving && ! telling); // a listener moves the history no further while it is told
    const auto hadStep = done > 0;

    if (hadStep)
    {
        {
            const juce::ScopedValueSetter<bool> movingNow (moving, true);
            auto& changes = steps[(size_t) (done - 1)].changes;

            for (auto i = changes.size(); --i >= 0;)
                changes.getUnchecked (i)->putBack();
        }

        --done;
        closeOpenStep();
        nextName = {};
    }

    tellMoved();
    return hadStep;
}

bool SongHistory::redoStep()
{
    jassert (! moving && ! telling);
    const auto hadStep = canRedo();

    if (hadStep)
    {
        {
            const juce::ScopedValueSetter<bool> movingNow (moving, true);

            for (auto* each : steps[(size_t) done].changes)
                each->putForward();
        }

        ++done;
        closeOpenStep();
        nextName = {};
    }

    tellMoved();
    return hadStep;
}

void SongHistory::takeBackOpenStep (int redoStepsBefore)
{
    jassert (! moving && ! telling);

    if (stepOpen)
    {
        {
            const juce::ScopedValueSetter<bool> movingNow (moving, true);
            auto& changes = steps.back().changes;

            for (auto i = changes.size(); --i >= 0;)
                changes.getUnchecked (i)->putBack();
        }

        steps.pop_back();
        --done;
        std::move (setAside.begin(), setAside.end(), std::back_inserter (steps));
        closeOpenStep();
        nextName = {};
    }

    dropRedoStepsPast (redoStepsBefore);
    tellMoved();
}

void SongHistory::dropRedoStepsPast (int kept)
{
    const auto keep = (size_t) done + (size_t) std::max (0, kept);

    if (steps.size() > keep)
        steps.erase (steps.begin() + (std::ptrdiff_t) keep, steps.end());
}

void SongHistory::keepLastSteps (int count)
{
    jassert (count > 0);
    count = std::max (1, count);

    steps.erase (steps.begin() + done, steps.end());
    setAside.clear();

    if (done > count)
        letGoOf (done - count);
}

void SongHistory::clear()
{
    letGoOf (done);
    steps = std::vector<Step>(); // and their storage let go
    setAside = std::vector<Step>();
    done = 0;
    stepOpen = false;
}

void SongHistory::setLimit (int count)
{
    limit = std::max (1, count);
}

void SongHistory::pauseDropping (bool shouldPause)
{
    paused = shouldPause;
}

//==============================================================================
juce::String SongHistory::getUndoName() const
{
    return done > 0 ? steps[(size_t) (done - 1)].name : juce::String();
}

juce::String SongHistory::getRedoName() const
{
    return canRedo() ? steps[(size_t) done].name : juce::String();
}

juce::StringArray SongHistory::getUndoNames() const
{
    juce::StringArray names;

    for (auto i = done; --i >= 0;)
        names.add (steps[(size_t) i].name);

    return names;
}

juce::StringArray SongHistory::getRedoNames() const
{
    juce::StringArray names;

    for (auto i = (size_t) done; i < steps.size(); ++i)
        names.add (steps[i].name);

    return names;
}

std::uint64_t SongHistory::getUndoNumber (int before) const noexcept
{
    return before >= 0 && before < done ? steps[(size_t) (done - 1 - before)].number : 0;
}

bool SongHistory::isInSong (std::uint64_t number) const noexcept
{
    // The numbers of the steps done only grow, so one up to the last let go of is a let go one's or nobody's any more.
    if (number <= letGo)
        return number != 0
               && std::none_of (gaps.begin(), gaps.end(), [number] (const Gap& gap) { return gap.after < number && number < gap.before; });

    const auto firstAhead = steps.begin() + done;
    return std::any_of (steps.begin(), firstAhead, [number] (const Step& step) { return step.number == number; });
}

int SongHistory::countChangesInOpenStep() const noexcept
{
    return stepOpen ? (int) steps.back().changes.size() : 0;
}

std::size_t SongHistory::getSizeInBytes() const noexcept
{
    // The lists' storage as allocated; a step's changes' array by its size, as JUCE doesn't say how much juce::OwnedArray
    // allocates ahead.
    auto bytes = (steps.capacity() + setAside.capacity()) * sizeof (Step) + gaps.capacity() * sizeof (Gap);

    for (const auto* list : { &steps, &setAside })
    {
        for (const auto& step : *list)
        {
            bytes += step.name.getNumBytesAsUTF8() + (size_t) step.changes.size() * sizeof (Change*);

            for (const auto* change : step.changes)
                bytes += change->getSizeInBytes();
        }
    }

    return bytes;
}

void SongHistory::addListener (SongHistoryListener* listener)
{
    listeners.add (listener);
}

void SongHistory::removeListener (SongHistoryListener* listener)
{
    listeners.remove (listener);
}

//==============================================================================
void SongHistory::closeOpenStep()
{
    stepOpen = false;
    setAside.clear();
}

void SongHistory::dropPastLimit()
{
    if (paused)
        return;

    // Never the open step itself: the limit is at least one.
    if (done > limit)
        letGoOf (done - limit);
}

void SongHistory::letGoOf (int count)
{
    if (count <= 0)
        return;

    for (int i = 0; i < count; ++i)
    {
        const auto number = steps[(size_t) i].number;

        if (number > letGo + 1)
            gaps.push_back ({ letGo, number });

        letGo = number;
    }

    steps.erase (steps.begin(), steps.begin() + count);
    done -= count;
}

void SongHistory::tellMoved()
{
    jassert (! telling); // a listener moved the history again while it was told
    const juce::ScopedValueSetter<bool> tellingNow (telling, true);
    listeners.call ([] (SongHistoryListener& listener) { listener.historyMoved(); });
}
} // namespace phazite
