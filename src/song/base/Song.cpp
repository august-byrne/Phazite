// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Song.h"
#include "MainThread.h"
#include "RealPath.h"
#include "internal/SongHistory.h"
#include "internal/SongValues.h"

#include <atomic>
#include <juce_core/juce_core.h>

namespace phazite
{
namespace
{
    // Set and read on the message thread, where songs are made; atomic for a test's thread that reads it.
    std::atomic<int> undoSteps { Song::defaultUndoSteps };
} // namespace

void Song::setUndoSteps (int steps)
{
    undoSteps = juce::jlimit (minimumUndoSteps, maximumUndoSteps, steps);
}

int Song::getUndoSteps()
{
    return undoSteps;
}

Song::~Song()
{
    values = nullptr; // its areas' tellers, before the history their areas hold changes in

    if (ownCacheFolder != juce::File())
        ownCacheFolder.deleteRecursively();
}

SongHistory& Song::getHistory() noexcept
{
    return *history;
}

const SongHistory& Song::getHistory() const noexcept
{
    return *history;
}

void Song::addHistoryListener (HistoryListener* listener)
{
    history->addListener (listener);
}

void Song::removeHistoryListener (HistoryListener* listener)
{
    history->removeListener (listener);
}

void Song::setCacheFolder (const juce::File& folder)
{
    cacheFolder = folder;
}

juce::File Song::getCacheFolder() const
{
    if (cacheFolder != juce::File())
        return cacheFolder;

    if (ownCacheFolder == juce::File())
    {
        ownCacheFolder = getTemporaryFolder().getChildFile ("Phazite").getNonexistentChildFile ("Song", {}, false);
        ownCacheFolder.createDirectory();
    }

    return ownCacheFolder;
}

void Song::addParameterListener (ParameterListener* listener)
{
    parameterListeners.add (listener);
}

void Song::removeParameterListener (ParameterListener* listener)
{
    parameterListeners.remove (listener);
}

void Song::tellValueSetByHand (const ParameterRef& parameter, float value, bool byPlugin)
{
    parameterListeners.call ([&] (ParameterListener& l) { l.valueSetByHand (parameter, value, byPlugin); });
}

void Song::tellValueSetByProgram (const ParameterRef& parameter, float value)
{
    parameterListeners.call ([&] (ParameterListener& l) { l.valueSetByProgram (parameter, value); });
}

Song::ManyValuesSetByHand::ManyValuesSetByHand (Song& s)
    : song (s)
{
    jassert (isMainThread());
    ++song.settingManyValues;
}

Song::ManyValuesSetByHand::~ManyValuesSetByHand()
{
    jassert (song.settingManyValues > 0);
    --song.settingManyValues;
}

void Song::setAutomationPasses (AutomationPasses* passes)
{
    jassert (isMainThread());
    jassert (passes == nullptr || automationPasses == nullptr); // one at a time: a song is played by one session
    automationPasses = passes;
}

void Song::setPlaying (Playing* newPlaying)
{
    jassert (isMainThread());
    jassert (newPlaying == nullptr || playing == nullptr); // one at a time, as its passes
    playing = newPlaying;
}

void Song::setDeviceStateStore (std::function<void (std::uint64_t)> store)
{
    deviceStateStore = std::move (store);
}

void Song::storeDeviceStates (std::uint64_t trackID)
{
    writePending();

    if (deviceStateStore != nullptr)
        deviceStateStore (trackID);
}

void Song::addPendingWriter (PendingWriter* writer)
{
    jassert (isMainThread());
    pendingWriters.add (writer);
}

void Song::removePendingWriter (PendingWriter* writer)
{
    jassert (isMainThread());
    pendingWriters.remove (writer);
}

void Song::writePending()
{
    pendingWriters.call ([] (PendingWriter& writer) { writer.writePending(); });
}

void Song::addPlayedFilesListener (PlayedFilesListener* listener)
{
    jassert (isMainThread());
    playedFilesListeners.add (listener);
}

void Song::removePlayedFilesListener (PlayedFilesListener* listener)
{
    jassert (isMainThread());
    playedFilesListeners.remove (listener);
}

void Song::tellPlayedFilesChanged() const
{
    jassert (isMainThread());
    jassert (! history->isMoving()); // what hears it reads the song whole
    playedFilesListeners.call ([] (PlayedFilesListener& listener) { listener.playedFilesChanged(); });
}

void Song::setShowingOther (bool showing)
{
    if (showing == showingOther)
        return;

    if (showingHeard != nullptr)
        showingHeard (showing);

    showingOther = showing;

    // The history drops none of its steps while it shows the other, so that neither the step that shows it nor the steps
    // begun on top of it take one of the song's own away (Trial::holdHistory()).
    history->pauseDropping (showing);
}

Song::OutsideHistory::OutsideHistory (Song& s)
    : song (s)
{
    jassert (isMainThread());
    ++song.writingOutsideHistory;
}

Song::OutsideHistory::~OutsideHistory()
{
    jassert (song.writingOutsideHistory > 0);
    --song.writingOutsideHistory;
}

std::map<std::uint64_t, int> Song::getDeviceChangesHeld() const
{
    auto counts = deviceChangesOutsideHistory;

    for (const auto& [device, held] : deviceChangesHeld)
        if (const auto found = counts.find (device); found != counts.end())
            found->second = std::min (found->second, held);

    return counts;
}
} // namespace phazite
