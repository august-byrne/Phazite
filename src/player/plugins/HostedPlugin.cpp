// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/HostedPlugin.h"
#include "devices/core/AudioThreads.h"
#include "devices/core/Clock.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <juce_events/juce_events.h>
#include <thread>
#include <utility>

namespace phazite
{
namespace
{
    constexpr int defaultStateMilliseconds = 10000; // how long a plug-in's state may take to come or go
    std::atomic<int> stateMilliseconds { defaultStateMilliseconds };
    // How long a channel for another rate may take to come, which the helper makes after whatever it does before (opening
    // another plug-in, which may take a minute): after that the helper is taken for hung, as its answer holds off the
    // heartbeat (sandbox/client/Helper.h).
    constexpr int defaultPrepareMilliseconds = 60000;
    std::atomic<int> prepareMilliseconds { defaultPrepareMilliseconds };
    // How long a state or a program given may take to be set while the helper's message thread answers nothing, as long as a
    // plug-in may take to load (PluginHost::defaultLoadMilliseconds).
    constexpr int defaultSettingMilliseconds = 60000;
    std::atomic<int> settingMilliseconds { defaultSettingMilliseconds };
    constexpr double quietMilliseconds = 250.0;                // how long a plug-in that said it changed is left alone before it is asked
    constexpr double latestAskMilliseconds = 1000.0;           // how long after its first change it is asked at the latest
    constexpr double answerSpacing = 10.0;                     // and no sooner after its last ask than so many times its last answer took
    constexpr int textLookMilliseconds = 10;                   // how often the answers to the texts asked are looked at
    constexpr size_t textsKept = 4096;                         // the values' texts kept at most, before they are forgotten
    constexpr size_t maxCallsWaiting = 64;                     // the calls one text asked keeps at most, for those that show it
    constexpr size_t maxNoticesWaiting = 1024;                 // a plug-in's editor's keys kept at most between turns
    constexpr int smallestChannel = 4096;                      // the longest block a channel takes at least
    constexpr std::int64_t smallestDeadline = 1'000'000;       // a millisecond, which a round trip to the helper takes well within
    constexpr std::int64_t waitNanoseconds = 50'000'000;       // how long a wait for a block goes before it looks whether to go on
    constexpr int waitMilliseconds = 50;                       // and a wait for a channel
    constexpr int preparingLookMilliseconds = 10;              // how often the message thread looks at a channel that waits
    constexpr std::int64_t minimumHoldNanoseconds = 1'000'000; // how long preparing tries for the channel at least
    constexpr int mostTimesGivenBack = 3;                      // the values of a plug-in lent: two that turn each other never end
} // namespace

HostedPlugin::HostedPlugin (std::unique_ptr<sandbox::RemoteInstance> instance, const juce::PluginDescription& described,
                            const juce::MemoryBlock& openedFrom, std::shared_ptr<void> keep, std::function<void()> gone)
    : keepHelper (std::move (keep)),
      onGone (std::move (gone)),
      remote (std::move (instance)),
      description (described),
      lastState (openedFrom),
      parameters (remote->getInfo().parameters.size())
{
    const auto& infos = getParameterInfos();

    for (size_t i = 0; i < infos.size(); ++i)
    {
        parameters[i].setValue (infos[i].value);
        places.emplace (infos[i].id, (int) i);
    }

    // Each ID once, as the helper's info was read (sandbox::readParameters(): known bug 181).
    jassert (places.size() == parameters.size());

    changedSlots.assign (parameters.size(), -1);
    gesturesTold.assign (parameters.size(), {});
    gesturesByPlugin.reserve (parameters.size());
    remote->setListener (this);

    // Its channel is for the rate it opened at, which the engine's first preparing needn't ask of the helper again (a
    // request the message thread would wait for, behind whatever else the helper does, such as opening another plug-in).
    channelRate = remote->getSampleRate();

    // Opened from a state the song holds: that is its state until it changes.
    if (! openedFrom.isEmpty())
        stateTakenAt = stateChanges;
}

HostedPlugin::~HostedPlugin()
{
    // Told of no more, then closed in its helper (remote), then its helper let go of (keepHelper).
    stopTimer();
    textAnswers.stopTimer();
    answerTextsAsGone();

    if (onGone != nullptr)
        onGone();

    remote->setListener (nullptr);
    cancelPendingUpdate();
}

bool HostedPlugin::tryHold() noexcept
{
    auto expected = false;
    return held.compare_exchange_strong (expected, true, std::memory_order_acquire);
}

void HostedPlugin::hold() noexcept
{
    while (! tryHold())
        std::this_thread::yield();
}

void HostedPlugin::let() noexcept
{
    held.store (false, std::memory_order_release);
}

void HostedPlugin::helperLost()
{
    crashed.store (true, std::memory_order_release);

    {
        const juce::ScopedLock locked (lock);
        lossCame = true;
    }

    triggerAsyncUpdate();
}

std::function<bool()> HostedPlugin::watchHelper() const
{
    // The helper lives as long as what keeps it (the plug-in host's), which this lets go of as it goes.
    return [kept = std::weak_ptr<void> (keepHelper), helper = &remote->getHelper()]
    {
        const auto running = kept.lock();
        return running != nullptr && helper->isRunning();
    };
}

bool HostedPlugin::hasParametersOf (const sandbox::RemoteInstance& other) const noexcept
{
    const auto& mine = getParameterInfos();
    const auto& others = other.getInfo().parameters;
    return std::equal (mine.begin(), mine.end(), others.begin(), others.end(),
                       [] (const auto& each, const auto& another) { return each.id == another.id; });
}

void HostedPlugin::replaceRemote (std::unique_ptr<sandbox::RemoteInstance> newRemote, double openedAtRate, std::shared_ptr<void> keep,
                                  std::function<void()> gone)
{
    jassert (hasParametersOf (*newRemote)); // its values are held by their places

    // No block plays while it changes (the engine skips them; a render waits).
    hold();

    if (onGone != nullptr)
        onGone();

    remote->setListener (nullptr);
    auto old = std::exchange (remote, std::move (newRemote));
    auto oldHelper = std::exchange (keepHelper, std::move (keep));
    onGone = std::move (gone);
    channelRate = openedAtRate;
    preparing.store (false, std::memory_order_release);
    prepareAsked = nullptr; // the helper that went owes its answer for ever
    stopTimer();
    liveWanted.store (false, std::memory_order_release); // one newly opened plays live

    {
        const juce::ScopedLock locked (lock);
        lossCame = false;
    }

    remote->setListener (this);
    crashed.store (false, std::memory_order_release);
    let();

    // Opened again from the state it last had, which it has now; an answer the helper that went owed never comes. It may
    // write its values otherwise than it did.
    stateAsked = nullptr;
    given.clear();
    stateTakenAt = stateChanges;
    programWhileGone.reset();
    texts.clear();

    // Its values as the plug-in has them now, but for those that stay Phazite's; and the new helper was given nothing yet.
    const auto& reopened = remote->getInfo().parameters;
    stateNumber = 0;

    for (size_t i = 0; i < parameters.size(); ++i)
    {
        auto& parameter = parameters[i];
        const auto isKept = parameter.isKept();
        parameter.comesWithState = false;
        parameter.setNumber = 0;

        if (! isKept && ! juce::exactlyEqual (parameter.getValue(), reopened[i].value))
        {
            parameter.setValue (reopened[i].value);

            if (onParameterChanged != nullptr)
                onParameterChanged ((int) i, reopened[i].value, true);
        }
    }

    old = nullptr;       // closed in its helper, which has gone
    oldHelper = nullptr; // and that let go of
}

void HostedPlugin::takeOverFrom (const HostedPlugin& gone)
{
    ownChanges = gone.ownChanges;
    ownChangesAsSong = gone.ownChangesAsSong;
    programsSent = gone.countProgramsSent();
    programsSentAsSong = gone.programsSentAsSong;

    // The values it opened with, as replaceRemote() tells them, each against the crashed one's of the same own ID.
    const auto& infos = getParameterInfos();

    for (size_t i = 0; i < parameters.size(); ++i)
    {
        const auto place = gone.findParameter (infos[i].id);

        if (place < 0 || gone.parameters[(size_t) place].isKept())
            continue;

        if (const auto value = parameters[i].getValue(); ! juce::exactlyEqual (gone.getParameterValue (place), value))
            if (onParameterChanged != nullptr)
                onParameterChanged ((int) i, value, true);
    }
}

HostedPlugin::Strayed HostedPlugin::getStrayed() const noexcept
{
    return { .byItself = ownChanges != ownChangesAsSong, .byPrograms = countProgramsSent() != programsSentAsSong };
}

void HostedPlugin::keepAsSong (bool withPrograms) noexcept
{
    ownChangesAsSong = ownChanges;

    if (withPrograms)
        programsSentAsSong = countProgramsSent();
}

std::vector<std::pair<juce::String, float>> HostedPlugin::getValuesKept() const
{
    std::vector<std::pair<juce::String, float>> kept;
    const auto& infos = getParameterInfos();

    for (size_t i = 0; i < parameters.size(); ++i)
        if (parameters[i].isKept())
            kept.emplace_back (infos[i].id, parameters[i].getValue());

    return kept;
}

bool HostedPlugin::knowsValueSetByHand (int parameter) const noexcept
{
    return ! juce::isPositiveAndBelow (parameter, (int) parameters.size()) || ! parameters[(size_t) parameter].comesWithState;
}

void HostedPlugin::takeChanges (sandbox::BlockInfo& info, sandbox::ParameterChange* changes, int maxChanges) noexcept
{
    // Rarely any: a plug-in can have thousands of parameters, looked through only when one was set.
    if (! anyPending.exchange (false, std::memory_order_acquire))
        return;

    // One that nothing moves any more as its value set by hand is now: what a block left for this one may be older.
    size_t i = 0;

    for (; i < parameters.size() && info.numChanges < maxChanges; ++i)
        if (float value = 0.0f; parameters[i].takePending (value))
            changes[info.numChanges++] = { (int) i, 0, parameters[i].isMoved() ? value : parameters[i].getValue() };

    // More set than a block takes: those past here go with the next block, which looks again (they waited until another
    // value was set, however long that was).
    if (i < parameters.size())
        anyPending.store (true, std::memory_order_release);
}

void HostedPlugin::keepChange (int parameter, float value) noexcept
{
    if (! juce::isPositiveAndBelow (parameter, (int) parameters.size()) || ! std::isfinite (value))
        return;

    parameters[(size_t) parameter].keepPending (juce::jlimit (0.0f, 1.0f, value));
    anyPending.store (true, std::memory_order_release);
}

void HostedPlugin::setMovedByEngine (std::span<const int> moved)
{
    for (const auto parameter : movedByEngine)
        parameters[(size_t) parameter].moved.store (false, std::memory_order_relaxed);

    // Those moved now after those moved before, which then go: each of them that isn't among those now is set by hand again,
    // which the plug-in is told here too, as no block may be played with it (its track frozen, no sound device open); but one
    // that a state given set, whose value is still to come, as it comes (handleAsyncUpdate()); and those of a plug-in lent as
    // it is taken back (takeBack()), as the rest of a block that a cancelled render left it on moves them again.
    const auto numBefore = movedByEngine.size();

    for (const auto parameter : moved)
        setMovedByEngine (parameter, true);

    for (size_t i = 0; i < numBefore; ++i)
    {
        const auto index = movedByEngine[i];
        auto& parameter = parameters[(size_t) index];

        if (parameter.isMoved() || ! knowsValueSetByHand (index))
            continue;

        if (isLent())
            parameter.turnedLent = true;
        else
            setParameterValue (index, parameter.getValue());
    }

    movedByEngine.erase (movedByEngine.begin(), movedByEngine.begin() + (std::ptrdiff_t) numBefore);
}

int HostedPlugin::findParameter (const juce::String& ownID) const
{
    if (const auto found = places.find (ownID); found != places.end())
        return found->second;

    return -1;
}

float HostedPlugin::getParameterValue (int parameter) const
{
    return juce::isPositiveAndBelow (parameter, (int) parameters.size()) ? parameters[(size_t) parameter].getValue() : 0.0f;
}

void HostedPlugin::setParameterValue (int parameter, float value)
{
    // Not a value that is no number, which jlimit() passes on (known bug 181).
    if (! juce::isPositiveAndBelow (parameter, (int) parameters.size()) || ! std::isfinite (value))
        return;

    auto& target = parameters[(size_t) parameter];
    value = juce::jlimit (0.0f, 1.0f, value);
    target.setValue (value);

    if (juce::MessageManager::existsAndIsCurrentThread())
    {
        noteStateChange();
        target.setWhileGone = hasCrashed();
        target.comesWithState = false;
        remote->setParameter (parameter, value, target.isMoved());
        target.setNumber = remote->countGiven();
    }
    else
    {
        target.keepPending (value);
        anyPending.store (true, std::memory_order_release);
    }
}

juce::String HostedPlugin::describeValue (int parameter, float value, std::function<void()> whenKnown)
{
    if (! juce::isPositiveAndBelow (parameter, (int) parameters.size()))
        return {};

    if (! std::isfinite (value))
        value = parameters[(size_t) parameter].getValue();

    value = juce::jlimit (0.0f, 1.0f, value);

    if (const auto known = texts.find ({ parameter, value }); known != texts.end())
        return known->second;

    // Asked of the helper without waiting (known bug 166), one value of a parameter at a time, the newest asked for meanwhile
    // next (a knob turned while the helper is busy asks for none it has left); meanwhile the value as a number, never another
    // value's text as if it were this one's, which the hint bar and a screen reader would read too.
    if (! hasCrashed())
    {
        auto asked =
            std::find_if (textAsks.begin(), textAsks.end(), [parameter] (const TextAsk& ask) { return ask.parameter == parameter; });

        if (asked == textAsks.end())
        {
            textAsks.push_back (
                { parameter, value, remote->askParameterText (parameter, value), devices::Clock::getMilliseconds(), {}, {} });
            asked = std::prev (textAsks.end());
            textAnswers.startTimer (textLookMilliseconds);
        }
        else if (! juce::exactlyEqual (asked->value, value))
        {
            asked->next = value;
        }

        if (whenKnown != nullptr && asked->whenKnown.size() < maxCallsWaiting)
            asked->whenKnown.push_back (std::move (whenKnown));
    }

    return juce::String (value, 2);
}

void HostedPlugin::readValue (int parameter, const juce::String& text, std::function<void (std::optional<float>)> then)
{
    if (then == nullptr)
        return;

    if (! juce::isPositiveAndBelow (parameter, (int) parameters.size()) || hasCrashed())
    {
        then (std::nullopt); // never a number the plug-in didn't give (the review of known bug 166)
        return;
    }

    valueAsks.push_back ({ text, remote->askParameterValue (parameter, text), devices::Clock::getMilliseconds(), std::move (then) });
    textAnswers.startTimer (textLookMilliseconds);
}

void HostedPlugin::takeTextAnswers()
{
    ++textLooks;

    // Each answer that came, or that won't (its helper gone, or past its time: a value's text a state's time, a value read
    // a typed value's), taken out before what waits for it is called, which may ask again.
    const auto now = devices::Clock::getMilliseconds();
    std::vector<std::function<void()>> calls;

    for (auto it = textAsks.begin(); it != textAsks.end();)
    {
        auto& ask = *it;

        if (! ask.reply->isDone() && ! hasCrashed() && now - ask.since < (double) getStateMilliseconds())
        {
            ++it;
            continue;
        }

        if (const auto text = sandbox::RemoteInstance::readParameterText (ask.reply))
        {
            if (texts.size() >= textsKept)
                texts.clear();

            texts[{ ask.parameter, ask.value }] = *text;
        }

        // What waits is told whether its text came or not: one that didn't asks again as it shows the value once more.
        calls.insert (calls.end(), ask.whenKnown.begin(), ask.whenKnown.end());

        if (const auto next = ask.next; next.has_value() && ! hasCrashed() && ! texts.contains ({ ask.parameter, *next }))
        {
            ask = { ask.parameter, *next, remote->askParameterText (ask.parameter, *next), now, {}, {} };
            ++it;
        }
        else
        {
            it = textAsks.erase (it);
        }
    }

    for (auto it = valueAsks.begin(); it != valueAsks.end();)
    {
        if (! it->reply->isDone() && ! hasCrashed())
        {
            ++it;
            continue;
        }

        // The plug-in's answer, checked as it came (RemoteInstance.h), waited for as long as its helper lives and answers;
        // none if its helper went (never a number the plug-in didn't give: the review of known bug 166).
        const auto came = it->reply->isDone() && ! it->reply->getReply().isEmpty();
        calls.push_back ([then = std::move (it->then),
                          value = came ? sandbox::RemoteInstance::readParameterValue (it->reply) : std::nullopt] { then (value); });
        it = valueAsks.erase (it);
    }

    if (textAsks.empty() && valueAsks.empty())
        textAnswers.stopTimer();

    // Last, nothing of this touched after them: what they do may let go of it.
    for (const auto& call : calls)
        call();
}

void HostedPlugin::answerTextsAsGone()
{
    // Each ask still to come answered with nothing, a message later (this is going): a text read reads as none, and a
    // value's text is shown as a number again, asked of the instance in its place (known bug 166's review).
    for (auto& ask : std::exchange (valueAsks, {}))
        juce::MessageManager::callAsync ([then = std::move (ask.then)] { then (std::nullopt); });

    for (auto& ask : std::exchange (textAsks, {}))
        for (auto& tell : ask.whenKnown)
            juce::MessageManager::callAsync (std::move (tell));
}

void HostedPlugin::setMovedByEngine (int parameter, bool isMoved)
{
    if (! juce::isPositiveAndBelow (parameter, (int) parameters.size()) || parameters[(size_t) parameter].isMoved() == isMoved)
        return;

    parameters[(size_t) parameter].moved.store (isMoved, std::memory_order_relaxed);

    if (isMoved)
        movedByEngine.push_back (parameter);
    else
        std::erase (movedByEngine, parameter);
}

std::int64_t HostedPlugin::getDeadlineNanoseconds (int numSamples, int maximumBlockSize, double sampleRate) noexcept
{
    const auto lasting = [sampleRate] (int samples) { return (std::int64_t) (1.0e9 * samples / std::max (1.0, sampleRate)); };
    return std::max (lasting (numSamples), std::min (smallestDeadline, lasting (maximumBlockSize)));
}

HostedPlugin::Answer HostedPlugin::waitForAnswer (const std::atomic<bool>& cancelled) noexcept
{
    auto& channel = remote->getChannel();

    for (;;)
    {
        // Nothing rings the bell for a helper that has gone: it is looked for between the slices.
        if (channel.waitForAnswer (0, waitNanoseconds) == sandbox::BlockChannel::Played::done)
            return Answer::played;

        if (cancelled.load (std::memory_order_acquire))
            return Answer::cancelled;

        if (hasCrashed())
            return Answer::gone;
    }
}

void HostedPlugin::prepareToPlay (double sampleRate, int maximumBlockSize)
{
    // What it is to play at, kept by a crashed one too, which its reload opens at.
    preparedRate.store (sampleRate, std::memory_order_relaxed);
    preparedBlockSize.store (maximumBlockSize, std::memory_order_relaxed);

    // While a render holds it, its channel is the render's: the live one is prepared as the last render lets go (playLive()).
    if (hasCrashed() || isRendered())
        return;

    prepareChannel (sampleRate, maximumBlockSize);
}

void HostedPlugin::prepareToRender (double sampleRate, int maximumBlockSize, bool takesHold)
{
    renderRate.store (sampleRate, std::memory_order_relaxed);
    renderBlockSize.store (maximumBlockSize, std::memory_order_relaxed);

    if (takesHold)
        renders.fetch_add (1, std::memory_order_acq_rel);

    if (! hasCrashed())
        prepareChannel (sampleRate, maximumBlockSize);
}

void HostedPlugin::letGoOfRender()
{
    jassert (isRendered());

    // Before the last one's hold goes: so it is never seen held by none and as if it had been told.
    liveWanted.store (true, std::memory_order_release);

    if (renders.fetch_sub (1, std::memory_order_acq_rel) != 1)
        return;

    if (juce::MessageManager::existsAndIsCurrentThread())
        playLive();
    else
        startTimer (preparingLookMilliseconds);
}

double HostedPlugin::getAimedRate() const noexcept
{
    return isRendered() ? renderRate.load (std::memory_order_relaxed) : getPreparedRate();
}

int HostedPlugin::getAimedBlockSize() const noexcept
{
    return isRendered() ? renderBlockSize.load (std::memory_order_relaxed) : getPreparedBlockSize();
}

void HostedPlugin::prepareChannel (double sampleRate, int maximumBlockSize)
{
    // A new channel only for another rate or a longer block than it takes, asked of the helper without waiting (known bug
    // 166: the message thread waited for it, behind whatever else the helper did): the engine skips its blocks until it has
    // come. Not asked while the helper keeps a block, which it can't prepare the plug-in before it gives back: the channel
    // waits for that block first. Not waited for while a render holds the channel, which it may for as long as a plug-in
    // takes over a block: the engine skips its blocks from now on, and the timer prepares it once the channel is let go of
    // (timerCallback()), unless the render has prepared it first (finishPreparing()). The audio thread holds it for most of
    // every block and lets go within one: tried for a block's length first, spinning, so that a plug-in that
    // changed its latency as it played (its processor made anew) isn't skipped until the timer's next look.
    auto isHeld = tryHold();

    if (! isHeld)
    {
        const auto blockNanoseconds = (std::int64_t) (1.0e9 * maximumBlockSize / std::max (1.0, sampleRate));
        const auto until = sandbox::getNanoseconds() + std::max (minimumHoldNanoseconds, blockNanoseconds);

        while (! isHeld && sandbox::getNanoseconds() < until)
        {
            devices::pauseInSpin();
            isHeld = tryHold();
        }
    }

    if (! isHeld)
    {
        if (! isPreparing())
            preparingSince = sandbox::getNanoseconds();

        preparing.store (true, std::memory_order_release);
        startTimer (preparingLookMilliseconds);
        return;
    }

    prepareHeld();
    let();
}

void HostedPlugin::prepareHeld()
{
    if (isPrepared() && prepareAsked == nullptr && ! isLiveWanted())
    {
        preparing.store (false, std::memory_order_release);
    }
    else
    {
        // The clock of one that prepares already goes on (known bug 166: each new plan put the limit off).
        if (! isPreparing())
            preparingSince = sandbox::getNanoseconds();

        preparing.store (true, std::memory_order_release);
        prepareNow();

        if (isPreparing())
            startTimer (preparingLookMilliseconds);
    }
}

bool HostedPlugin::isPrepared() noexcept
{
    // One that nothing plays live is as it was, whatever a render prepared it for.
    return getAimedRate() <= 0.0
           || (juce::exactlyEqual (channelRate, getAimedRate())
               && std::max (smallestChannel, getAimedBlockSize()) <= remote->getChannel().getLimits().maxSamples);
}

void HostedPlugin::prepareNow()
{
    // The channel asked for before, taken in once the helper has answered (or has gone); then, for a rate or a block asked
    // since, another asked for, once the helper has given back the block it keeps. One the helper couldn't make leaves the
    // channel there is.
    auto isAsAsked = false;

    if (prepareAsked != nullptr)
    {
        if (! prepareAsked->reply->isDone() && ! hasCrashed())
            return;

        const auto askedRate = prepareAsked->sampleRate;
        const auto askedSamples = prepareAsked->channel->getLimits().maxSamples;

        if (remote->finishPreparing (*prepareAsked))
            channelRate = remote->getSampleRate();

        prepareAsked = nullptr;
        isAsAsked = juce::exactlyEqual (askedRate, getAimedRate()) && std::max (smallestChannel, getAimedBlockSize()) <= askedSamples;
    }

    // Given back by a render, it is told that it plays live; but not while it is still on the last block of one cancelled, in
    // which it plays offline. Told then, its helper would answer before the plug-in had done all that it does there, and take
    // back a switch to offline that the block may still wait for, which would never come.
    if (isLiveWanted())
    {
        if (remote->getChannel().isBusy())
            return;

        liveWanted.store (false, std::memory_order_release);
        liveAsked = remote->askToPlayLive();
    }

    if (isAsAsked || isPrepared() || hasCrashed())
    {
        preparing.store (false, std::memory_order_release);
        return;
    }

    if (remote->getChannel().isBusy())
        return;

    auto limits = remote->getChannel().getLimits();
    limits.maxSamples = std::max ({ smallestChannel, getAimedBlockSize(), limits.maxSamples });
    prepareAsked = remote->askToPrepare (getAimedRate(), limits);
    preparingSince = sandbox::getNanoseconds();

    if (prepareAsked == nullptr)
        preparing.store (false, std::memory_order_release);
}

void HostedPlugin::playLive()
{
    // Not if another render has taken it since.
    if (hasCrashed() || isRendered())
        return;

    liveWanted.store (true, std::memory_order_release);
    prepareChannel (getPreparedRate(), getPreparedBlockSize());
}

void HostedPlugin::lend()
{
    // One that an earlier job of the same render has played goes on as it was lent to that one.
    timesGivenBack = 0;

    if (! lent.exchange (true, std::memory_order_acq_rel))
        programAsLent = getProgram();
}

bool HostedPlugin::isComingBack() const noexcept
{
    return isLiveWanted() || (! isRendered() && liveAsked != nullptr && ! liveAsked->isDone());
}

bool HostedPlugin::hasToldRender() const noexcept
{
    return hasCrashed() || (! isRendered() && ! isComingBack());
}

HostedPlugin::Returned HostedPlugin::takeBack()
{
    // What came before its helper's answer first, as that of a plug-in lent.
    handleUpdateNowIfNeeded();
    auto anyGiven = false;

    for (size_t i = 0; i < parameters.size(); ++i)
    {
        if (! std::exchange (parameters[i].turnedLent, false))
            continue;

        setParameterValue ((int) i, parameters[i].getValue());
        anyGiven = true;
    }

    // The helper answers once more after all that the plug-in says as it takes them.
    if (anyGiven && ! hasCrashed() && ++timesGivenBack < mostTimesGivenBack)
    {
        liveAsked = remote->askToPlayLive();
        return Returned::stillTelling;
    }

    // (One that came in its place since, another version of the plug-in, was never lent.)
    const auto wasLent = lent.exchange (false, std::memory_order_acq_rel);
    return wasLent && getProgram() != programAsLent ? Returned::onAnotherProgram : Returned::asLent;
}

bool HostedPlugin::finishPreparing (const std::atomic<bool>* cancelled)
{
    // On a thread that may wait (a render's), the channel held, the helper's block back: the channel waited for, a little at a
    // time, until it has come for the rate and block asked last (one asked before, for others, is taken in and another
    // asked), its helper has gone, or the render is cancelled (known bug 166: a render cancelled waited up to a minute, and
    // one that began while an earlier channel was still to come played the plug-in's blocks as silence); the helper taken
    // for hung if it doesn't come in time.
    const auto since = sandbox::getNanoseconds();

    while (isPreparing() && ! hasCrashed() && ! remote->getChannel().isBusy())
    {
        if (cancelled != nullptr && cancelled->load (std::memory_order_acquire))
            return false;

        prepareNow();

        if (prepareAsked != nullptr)
            prepareAsked->reply->wait (waitMilliseconds);

        if (sandbox::getNanoseconds() - since > (std::int64_t) prepareMilliseconds.load() * 1'000'000)
        {
            remote->getHelper().reportHung();
            return false;
        }
    }

    // Prepared for what was asked: not merely done preparing, as a channel the helper refused, or one that couldn't be made,
    // leaves the old one, for another rate or a shorter block (the review of known bug 166: a render played it so).
    return ! isPreparing() && ! hasCrashed() && isPrepared();
}

void HostedPlugin::timerCallback()
{
    ++preparingLooks;

    // Given back by a render on another thread.
    if (isLiveWanted() && ! isPreparing())
        playLive();

    // One whose helper has gone prepares as it is reloaded (replaceRemote()).
    if (! isPreparing() || hasCrashed())
    {
        stopLooking();
        return;
    }

    // Not while a block plays, nor while a render has the channel (it prepares it itself).
    if (! tryHold())
        return;

    prepareNow();

    if (! isPreparing())
    {
        stopLooking();
    }
    else if (prepareAsked == nullptr && remote->getHelper().isHoldingOffHang())
    {
        // The block that a cancelled render left it on waits for settings that its helper still gives, to it or to another
        // plug-in there, which have a time of their own (keepGiven()): its clock starts once they are given.
        preparingSince = sandbox::getNanoseconds();
    }
    else if (const auto waited = sandbox::getNanoseconds() - preparingSince;
             (prepareAsked == nullptr && waited > (std::int64_t) remote->getHelper().getAudioHangMilliseconds() * 1'000'000)
             || (prepareAsked != nullptr && waited > (std::int64_t) prepareMilliseconds.load() * 1'000'000))
    {
        // A block kept as long as a hang takes, or a channel the helper doesn't make in time.
        remote->getHelper().reportHung();
    }

    let();
}

void HostedPlugin::stopLooking()
{
    stopTimer();

    // A render that gave it back on another thread may have started the timer before it was stopped here.
    if (isLiveWanted())
        startTimer (preparingLookMilliseconds);
}

void HostedPlugin::setProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) getPrograms().size()))
        return;

    noteStateChange();

    // Without waiting for the helper (known bug 166), which takes what it is asked in turn.
    if (hasCrashed())
        programWhileGone = index;
    else
        keepGiven (remote->askToSetProgram (index).getPending());

    if (onProgramChanged != nullptr)
        onProgramChanged();
}

void HostedPlugin::keepGiven (std::shared_ptr<sandbox::Helper::Reply> reply)
{
    // Its answer kept until it has come (those that have, let go of): a plug-in may take long to take a state, its helper's
    // message thread answering nothing meanwhile, which isn't a hang until the setting's time is up from when the helper
    // started on it.
    reply->stopHoldingOffHangAfter (settingMilliseconds.load());
    std::erase_if (given, [] (const auto& each) { return each->isDone(); });
    given.push_back (std::move (reply));
}

bool HostedPlugin::isGivingState() const noexcept
{
    return std::any_of (given.begin(), given.end(), [] (const auto& each) { return ! each->isDone(); });
}

void HostedPlugin::setState (const juce::MemoryBlock& state)
{
    setLastState (state);

    // It sets every value, those that Phazite's engine moves too, which the plug-in has where they were moved to and tells
    // anew once it has taken it; one whose helper has gone has them all as it is reloaded. An empty state sets nothing.
    const auto sets = ! state.isEmpty();

    for (auto& parameter : parameters)
    {
        parameter.setWhileGone = false;
        parameter.comesWithState = sets && (hasCrashed() || parameter.isMoved());
        parameter.turnedLent = parameter.turnedLent && ! sets; // what a render turned before it is set by it too
    }

    // Without waiting for the helper (known bug 166): what is asked of it after this, it answers after it. A state may leave
    // it on another program, whatever it says.
    if (! hasCrashed())
    {
        keepGiven (remote->askToSetState (lastState, sets ? movedByEngine : std::vector<int>()).getPending());
        stateNumber = remote->countGiven();
    }

    if (onProgramChanged != nullptr)
        onProgramChanged();
}

void HostedPlugin::setLastState (const juce::MemoryBlock& state)
{
    // The state it has now: an answer still to come from before is older, and is given up; taken in, it would replace this
    // one, and the next store would write it over what the song gave the plug-in (a preset, an undo).
    lastState = state;
    givenSinceOpened = true;
    stateAsked = nullptr;
    stateTakenAt = stateChanges;
    editorSinceTaken = editorsOpen > 0;
}

void HostedPlugin::keepStateAsOpened() noexcept
{
    if (stateTakenAt >= 0)
        stateTakenAt = stateChanges;

    openedAt = stateChanges;
    givenSinceOpened = false;
}

bool HostedPlugin::mayHaveChangedState() const noexcept
{
    return stateTakenAt != stateChanges || editorsOpen > 0 || editorSinceTaken;
}

bool HostedPlugin::isStateOlder() const noexcept
{
    return stateTakenAt != stateChanges;
}

bool HostedPlugin::hasMissedState() const noexcept
{
    return isStateOlder() && (hasCrashed() || stateMissedAt > stateTakenAt);
}

void HostedPlugin::noteStateChange() noexcept
{
    ++stateChanges;
    changedAt = devices::Clock::getMilliseconds();

    if (firstUnaskedChangeAt <= 0.0)
        firstUnaskedChangeAt = changedAt;

    if (onStateMayChange != nullptr)
        onStateMayChange();
}

bool HostedPlugin::isStateUnasked() const noexcept
{
    return ! hasCrashed() && stateTakenAt != stateChanges && stateMissedAt != stateChanges;
}

bool HostedPlugin::shouldBeAsked() const noexcept
{
    // Once it has been quiet for a moment, or at the latest a second after the first change it hasn't been asked about, as
    // changes go on (a plug-in that reports a value of its own all the time: an LFO's, a meter's); and no more often than ten
    // times as long as its last answer took (a state of tens of megabytes costs both sides each time).
    const auto now = devices::Clock::getMilliseconds();
    const auto due =
        now - changedAt >= quietMilliseconds || (firstUnaskedChangeAt > 0.0 && now - firstUnaskedChangeAt >= latestAskMilliseconds);
    return stateAsked == nullptr && isStateUnasked() && due && now - stateAskedSince >= answerSpacing * lastAnswerMilliseconds;
}

void HostedPlugin::editorOpened() noexcept
{
    ++editorsOpen;
    ++editorMoves;
    editorSinceTaken = true;
}

void HostedPlugin::editorClosed() noexcept
{
    editorsOpen = std::max (0, editorsOpen - 1);
    ++editorMoves;
}

void HostedPlugin::askState (Ask which, bool unasked)
{
    // A store, and what is asked unasked, ask what said it changed and answers, so that one that didn't answer isn't asked
    // again until it changes again, nor is what a save just took; Auto Save asks what may have changed, as its window was
    // open too, and asks again one that didn't answer before.
    const auto wanted = which == Ask::all || (which == Ask::changed && mayHaveChangedState())
                        || (which == Ask::changedAndAnswering && stateTakenAt != stateChanges && stateMissedAt != stateChanges);

    if (stateAsked != nullptr || hasCrashed() || ! wanted)
        return;

    stateAsked = remote->askState();
    stateAskedUnasked = unasked;
    stateAskedAt = stateChanges;
    firstUnaskedChangeAt = 0.0;
    editorMovesAtAsk = editorMoves;
    stateAskedSince = devices::Clock::getMilliseconds();
}

bool HostedPlugin::takeAskedState (double waitUntil, bool giveUp)
{
    if (stateAsked == nullptr)
        return true;

    if (const auto now = devices::Clock::getMilliseconds(); ! stateAsked->isDone() && waitUntil > now)
        stateAsked->wait ((int) std::ceil (waitUntil - now));

    if (stateAsked->isDone())
    {
        // As it was when it was asked: changed since, it is asked again at the next save; and so is one whose window is open,
        // or was shown or closed meanwhile.
        lastAnswerMilliseconds = devices::Clock::getMilliseconds() - stateAskedSince;
        ++answers;

        if (auto taken = sandbox::RemoteInstance::readState (stateAsked))
        {
            lastState = std::move (*taken);
            stateTakenAt = stateAskedAt;
            editorSinceTaken = editorsOpen > 0 || editorMoves != editorMovesAtAsk;
        }
        else
        {
            stateMissedAt = stateAskedAt;
        }

        stateAsked = nullptr;
        return true;
    }

    if (giveUp || devices::Clock::getMilliseconds() - stateAskedSince >= (double) stateMilliseconds.load())
    {
        stateMissedAt = stateAskedAt; // given up on: the helper is taken for hung if it still doesn't answer
        stateAsked = nullptr;
        return true;
    }

    return false;
}

void HostedPlugin::takeAskedStateIfIn()
{
    // Or given up on once its time has passed, if it was asked unasked (while it waits, the helper isn't taken for hung:
    // sandbox/client/Helper.h); what else asked for it (Auto Save, a save, a store) gives it up itself.
    if (stateAsked != nullptr
        && (stateAsked->isDone()
            || (stateAskedUnasked && devices::Clock::getMilliseconds() - stateAskedSince >= (double) stateMilliseconds.load())))
        takeAskedState (0.0, true);
}

void HostedPlugin::setStateMilliseconds (int milliseconds) noexcept
{
    stateMilliseconds = milliseconds > 0 ? milliseconds : defaultStateMilliseconds;
}

void HostedPlugin::setPrepareMilliseconds (int milliseconds) noexcept
{
    prepareMilliseconds = milliseconds > 0 ? milliseconds : defaultPrepareMilliseconds;
}

int HostedPlugin::getPrepareMilliseconds() noexcept
{
    return prepareMilliseconds.load();
}

int HostedPlugin::getStateMilliseconds() noexcept
{
    return stateMilliseconds.load();
}

void HostedPlugin::setSettingMilliseconds (int milliseconds) noexcept
{
    settingMilliseconds = milliseconds > 0 ? milliseconds : defaultSettingMilliseconds;
}

int HostedPlugin::getSettingMilliseconds() noexcept
{
    return settingMilliseconds.load();
}

//==============================================================================
void HostedPlugin::parameterChanged (const sandbox::RemoteInstance::ToldValue& told)
{
    // Checked as it came (RemoteInstance::handleNotice()); here too, as nothing past this may see what isn't a number.
    if (! std::isfinite (told.value))
        return;

    // The last of each parameter's alone until the message thread takes them (known bug 181's review: a helper that told
    // values without end grew this, and each wrote the song): one for each parameter at most.
    {
        const juce::ScopedLock locked (lock);

        if (! juce::isPositiveAndBelow (told.index, (int) changedSlots.size()))
            return;

        if (auto& slot = changedSlots[(size_t) told.index]; slot >= 0)
        {
            changedByPlugin[(size_t) slot] = { told };
        }
        else
        {
            slot = (int) changedByPlugin.size();
            changedByPlugin.push_back ({ told });
        }
    }

    triggerAsyncUpdate();
}

void HostedPlugin::programPlayed()
{
    {
        const juce::ScopedLock locked (lock);
        programPlayedCame = true;
    }

    triggerAsyncUpdate();
}

void HostedPlugin::parameterSetByProgram (const sandbox::RemoteInstance::ToldValue& told)
{
    if (! std::isfinite (told.value))
        return;

    {
        const juce::ScopedLock locked (lock);

        if (! juce::isPositiveAndBelow (told.index, (int) changedSlots.size())
            || setByProgram.size() >= changedSlots.size() + maxNoticesWaiting)
            return;

        setByProgram.push_back (told);

        if (const auto slot = changedSlots[(size_t) told.index]; slot >= 0)
            changedByPlugin[(size_t) slot].isOlder = true;
    }

    triggerAsyncUpdate();
}

void HostedPlugin::gestureChanged (int index, bool starting)
{
    {
        const juce::ScopedLock locked (lock);

        if (! juce::isPositiveAndBelow (index, (int) gesturesTold.size()))
            return;

        auto& told = gesturesTold[(size_t) index];

        if (! told.pending)
        {
            told = { true, starting, false };
            gesturesByPlugin.push_back (index);
        }

        told.begun = starting;
        told.sawBegin = told.sawBegin || starting;
    }

    triggerAsyncUpdate();
}

void HostedPlugin::latencyChanged (int)
{
    // How long it is, the remote keeps (RemoteInstance::getLatencySamples()).
    {
        const juce::ScopedLock locked (lock);
        latencyCame = true;
    }

    triggerAsyncUpdate();
}

void HostedPlugin::stateChanged (std::int64_t after, bool isGiven)
{
    {
        const juce::ScopedLock locked (lock);
        stateCame = true;

        if (! isGiven)
            ownStateAfter = after;
    }

    triggerAsyncUpdate();
}

void HostedPlugin::programChanged()
{
    {
        const juce::ScopedLock locked (lock);
        programCame = true;
    }

    triggerAsyncUpdate();
}

void HostedPlugin::editorResized (int width, int height)
{
    {
        const juce::ScopedLock locked (lock);
        editorSize = std::pair (width, height);
    }

    triggerAsyncUpdate();
}

void HostedPlugin::editorKey (bool isDown, int keyCode, int modifiers, int scanCode)
{
    {
        const juce::ScopedLock locked (lock);

        if (editorKeys.size() >= maxNoticesWaiting)
            return;

        editorKeys.push_back ({ isDown, keyCode, modifiers, scanCode });
    }

    triggerAsyncUpdate();
}

void HostedPlugin::handleAsyncUpdate()
{
    std::vector<ChangedValue> changes;
    std::vector<sandbox::RemoteInstance::ToldValue> programChanges;
    struct Told
    {
        int index;
        bool begun, sawBegin;
    };

    std::vector<Told> gestures;
    std::vector<EditorKey> keys;
    std::optional<std::pair<int, int>> newEditorSize;
    bool newLatency = false, newState = false, newProgram = false, newProgramPlayed = false, lost = false;
    std::int64_t newOwnStateAfter = -1;

    {
        const juce::ScopedLock locked (lock);
        changes.swap (changedByPlugin);
        programChanges.swap (setByProgram);

        for (const auto& change : changes)
            changedSlots[(size_t) change.told.index] = -1;

        for (const auto index : std::exchange (gesturesByPlugin, {}))
        {
            auto& told = gesturesTold[(size_t) index];
            gestures.push_back ({ index, told.begun, told.sawBegin });
            told = {};
        }
        keys.swap (editorKeys);
        std::swap (newEditorSize, editorSize);
        std::swap (newLatency, latencyCame);
        std::swap (newState, stateCame);
        std::swap (newOwnStateAfter, ownStateAfter);
        std::swap (newProgram, programCame);
        std::swap (newProgramPlayed, programPlayedCame);
        std::swap (lost, lossCame);
    }

    // Its editor's keys first, as they came: they play.
    for (const auto& key : keys)
        if (onEditorKey != nullptr)
            onEditorKey (key.isDown, key.keyCode, key.modifiers, key.scanCode);

    if (newEditorSize.has_value() && onEditorResized != nullptr)
        onEditorResized (newEditorSize->first, newEditorSize->second);

    // As the helper told them: the gestures that begin, the values, then (a message later) the gestures that end. Each
    // parameter's in turn, a begin then its end, whatever the helper tells (known bug 181's review: two begun, or one ended
    // that wasn't begun), from the last it told of each since the last turn: one begun again before its end has gone on is
    // the same gesture; one begun and ended meanwhile begins and ends.
    inGesture.resize (parameters.size(), false);

    for (const auto& told : gestures)
    {
        const auto index = told.index;

        if (! juce::isPositiveAndBelow (index, (int) parameters.size()))
            continue;

        const auto ending = std::find (gesturesToEnd.begin(), gesturesToEnd.end(), index);

        if (told.begun && inGesture[(size_t) index])
        {
            if (ending != gesturesToEnd.end())
                gesturesToEnd.erase (ending);

            continue;
        }

        if (! inGesture[(size_t) index] && (told.begun || told.sawBegin))
        {
            if (isLent())
                continue; // its notes' doing, in a render

            inGesture[(size_t) index] = true;

            if (onGesture != nullptr)
                onGesture (index, true);
        }

        if (! told.begun && inGesture[(size_t) index]
            && std::find (gesturesToEnd.begin(), gesturesToEnd.end(), index) == gesturesToEnd.end())
            gesturesToEnd.push_back (index);
    }

    // What a program the song set set, before what the plug-in told of its own since: Phazite's copy of the values, no change
    // of the plug-in's own (nor an unsaved one), so that the plug-in telling the same again changes nothing. Not one of a
    // program from before its helper had the value set by hand last, which the plug-in has by now.
    for (const auto& told : programChanges)
    {
        if (! juce::isPositiveAndBelow (told.index, (int) parameters.size()))
            continue;

        auto& parameter = parameters[(size_t) told.index];

        if (told.after < parameter.setNumber || juce::exactlyEqual (parameter.getValue(), told.value))
            continue;

        parameter.setValue (told.value);

        if (onParameterSetByProgram != nullptr)
            onParameterSetByProgram (told.index, told.value);
    }

    // Not one it told before its helper had the value set by hand last, which the plug-in has by now, nor before such a
    // program. And a value it tells again as it was (many plug-ins do, as their windows open) changes nothing, nor is an
    // unsaved change.
    for (const auto& [told, isOlder] : changes)
    {
        const auto& [index, value, after, isGiven] = told;

        if (! juce::isPositiveAndBelow (index, (int) parameters.size()) || after < parameters[(size_t) index].setNumber)
            continue;

        auto& parameter = parameters[(size_t) index];
        const auto cameWithState = parameter.comesWithState && after >= stateNumber;

        if (cameWithState)
            parameter.comesWithState = false;

        if (! isOlder && ! juce::exactlyEqual (parameter.getValue(), value) && isLent() && ! isGiven)
        {
            // Given Phazite's value back as the loan ends (takeBack()), unless a state given since has set it already.
            parameter.turnedLent = parameter.turnedLent || after >= stateNumber;
        }
        else if (! isOlder && ! juce::exactlyEqual (parameter.getValue(), value))
        {
            noteStateChange();
            parameter.setValue (value);

            // One of its own that no state given to it since has set again.
            if (! isGiven && after >= stateNumber)
                ++ownChanges;

            if (onParameterChanged != nullptr)
                onParameterChanged (index, value, isGiven);
        }

        // Moved no more since the state was given (setMovedByEngine()): a block may have moved it after the state all the same.
        if (cameWithState && ! parameter.isMoved())
            setParameterValue (index, parameter.getValue());
    }

    if (! gesturesToEnd.empty())
        endedGestures.triggerAsyncUpdate();

    if (newLatency && onLatencyChanged != nullptr)
        onLatencyChanged();

    // A program that the song's MIDI set changes its settings too: no change of its own, but its state is asked for again.
    if (newState || newProgramPlayed)
        noteStateChange();

    const auto isOwnState = newOwnStateAfter >= stateNumber;

    if (isOwnState)
        ++ownChanges;

    if (newProgram && onProgramChanged != nullptr)
        onProgramChanged();

    if (newState && onStateChanged != nullptr && ! (isOwnState && isLent()))
        onStateChanged (! isOwnState);

    // Its helper gone: no change of its own, which would be an unsaved one; the views are told (the plug-in host's).
    if (lost && hasCrashed() && onLost != nullptr)
        onLost();
}

void HostedPlugin::endGestures()
{
    for (const auto index : std::exchange (gesturesToEnd, {}))
    {
        if (! inGesture[(size_t) index])
            continue;

        inGesture[(size_t) index] = false;

        if (onGesture != nullptr)
            onGesture (index, false);
    }
}
} // namespace phazite
