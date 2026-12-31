// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/PlaybackHost.h"
#include "internal/PlaybackSession.h"
#include "player/engine/AudioDevices.h"
#include "player/engine/internal/AudioIO.h"

#include <algorithm>
#include <juce_events/juce_events.h>
#include <utility>

namespace phazite
{
PlaybackHost::PlaybackHost (AudioIO& a, PluginHost& p, int threads)
    : audio (a),
      plugins (p),
      devices (a.getDevices()),
      numThreads (std::max (1, threads)),
      taking (512)
{
    engine.setNumThreads (numThreads);
    setIdle (true);                  // no device has started
    devices.addAudioCallback (this); // which prepares the engines at once, if a device is open
    startTimerHz (looksPerSecond);
}

void PlaybackHost::setIdle (bool isIdle)
{
    engine.setIdle (isIdle);
    previews.setIdle (isIdle);
}

PlaybackHost::~PlaybackHost()
{
    jassert (sessions.empty()); // each project's session goes before the app's engine
    stopTimer();
    devices.removeAudioCallback (this);
    engine.stop();
    engine.dropPlans();
    previews.stop();
    previews.dropPlans();
}

void PlaybackHost::setLowLatency (bool on)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (std::exchange (lowLatency, on) == on)
        return;

    // Sets the output's buffer outside what is saved (JUCE saves setups chosen as such only): the engine is prepared again
    // for it as the device starts again.
    const auto setBufferSize = [this] (int bufferSize)
    {
        auto setup = devices.getAudioDeviceSetup();
        setup.bufferSize = bufferSize;
        setUpAudioDevice (devices, setup, false);
    };

    if (auto* device = devices.getCurrentAudioDevice())
    {
        if (on)
        {
            const auto current = device->getCurrentBufferSizeSamples();

            if (const auto smaller = chooseLowLatencyBufferSize (device->getAvailableBufferSizes());
                smaller.has_value() && *smaller < current)
            {
                bufferBeforeLowLatency = current;
                lowLatencyBuffer = *smaller;
                setBufferSize (*smaller);
            }
        }
        else if (bufferBeforeLowLatency > 0)
        {
            // Back as it was, unless the settings changed it meanwhile.
            if (device->getCurrentBufferSizeSamples() == lowLatencyBuffer)
                setBufferSize (bufferBeforeLowLatency);

            bufferBeforeLowLatency = lowLatencyBuffer = 0;
        }
    }

    if (auto* session = getPlayingSession())
        session->update();
}

void PlaybackHost::prepareEngines (double sampleRate, int maximumBlockSize)
{
    deviceStarts.fetch_add (1);
    engine.prepare (sampleRate, maximumBlockSize);
    previews.prepare (sampleRate, maximumBlockSize);
    previewBlock.setSize (2, std::max (1, maximumBlockSize));
}

void PlaybackHost::add (PlaybackSession& session)
{
    forgetPlayed();
    sessions.push_back (&session);
}

void PlaybackHost::remove (PlaybackSession& session)
{
    const auto wasPlaying = getPlayingSession() == &session;
    std::erase (sessions, &session);

    if (wasPlaying)
    {
        engine.stop();
        forgetPlayed();
    }

    letGoOfPlans();

    if (auto* next = getPlayingSession())
        next->update();
}

bool PlaybackHost::letGoOfPlans (int waitMilliseconds)
{
    // While a device plays the engine, the audio thread may be in a block of a plan it was handed: once it has finished
    // two blocks since it was handed none, it plays none of them, and they go at once. A block that takes longer than the
    // wait (a debugger, a suspended machine, a driver that stalls) may still be in one: they are left to the handover,
    // which frees them once it has finished (Handover.h), never while it plays them (known bug 83 until 2026-11-14). A
    // render that takes the plug-ins it plays waits longer (getRenderWait()), and doesn't start if the block is still
    // under way then: it never plays them beside it. A device that asks for no block (isDeviceSilent()) isn't waited for.
    engine.setPlan (nullptr);

    if (running)
    {
        const auto drop = [this] { engine.dropPlans(); };

        if (isDeviceSilent() && runBetweenBlocks (drop))
            return true;

        const auto from = engine.getBlocksPlayed().load();
        const auto hasLetGo = [this, from] { return ! running || engine.getBlocksPlayed().load() >= from + 2; };
        const auto start = juce::Time::getMillisecondCounter();
        const auto waited = [start] { return (int) (juce::Time::getMillisecondCounter() - start); };

        while (! hasLetGo() && waited() < waitMilliseconds)
        {
            waitingForAudioThread = waited() >= 500;
            juce::Thread::sleep (1);
        }

        waitingForAudioThread = false;

        if (! hasLetGo())
            return runBetweenBlocks (drop);
    }

    engine.dropPlans();
    return true;
}

bool PlaybackHost::runBetweenBlocks (const std::function<void()>& job)
{
    const juce::ScopedTryLock noBlock (devices.getAudioCallbackLock());

    if (! noBlock.isLocked())
        return false;

    job();
    return true;
}

void PlaybackHost::forgetPlayed()
{
    getPlayedEvents(); // what is left in the engine's queue too
    played.clear();
}

PlaybackSession* PlaybackHost::getPlayingSession() const noexcept
{
    return sessions.empty() ? nullptr : sessions.back();
}

void PlaybackHost::prepare (double sampleRate, int maximumBlockSize, int deviceInputs, int deviceInputLatency, int deviceOutputLatency)
{
    running = false; // the tests call the engine from the message thread
    setIdle (false); // and keep a plan across their blocks for its fades, as a device's are
    prepareEngines (sampleRate, maximumBlockSize);
    numInputs = deviceInputs;
    inputLatency = deviceInputLatency;
    outputLatency = deviceOutputLatency;

    if (auto* session = getPlayingSession())
        session->deviceStarted();
}

void PlaybackHost::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    // The device is stopped meanwhile, so the engine plays nothing. The song is given again for the new rate once the
    // message loop turns: until then a plan for another rate plays silence, and records nothing (a take recorded at another
    // rate ends then: PlaybackSession::deviceStarted()). Not idle from here, before its first block: a plan replaced from
    // now waits for its blocks.
    setIdle (false);
    prepareEngines (device->getCurrentSampleRate(), device->getCurrentBufferSizeSamples());

    // Its inputs: the channel of each open one, in the order it hands them.
    const auto open = device->getActiveInputChannels();
    openInputs.clear();

    for (int channel = 0; channel <= open.getHighestBit(); ++channel)
        if (open[channel])
            openInputs.push_back (channel);

    numInputs = device->getInputChannelNames().size();
    inputLatency = device->getInputLatencyInSamples();
    outputLatency = device->getOutputLatencyInSamples();
    clockAtStart = engine.getClock();
    mayStartLate = ! (open.isZero() && device->getActiveOutputChannels().isZero());
    looksWithoutBlock = 0;
    running = true;

    juce::MessageManager::callAsync (
        [host = juce::WeakReference<PlaybackHost> (this)]
        {
            if (host != nullptr)
                if (auto* session = host->getPlayingSession())
                    session->deviceStarted();
        });
}

void PlaybackHost::audioDeviceStopped()
{
    // JUCE calls this once the device's last block for this callback has ended (as the device stops, its callbacks are
    // removed, or taken away a while under the device manager's lock), and calls no block after it until it is about to
    // start again (audioDeviceAboutToStart()): the engines are idle, and a plan given from now lets go at once of those it
    // replaces, which no block will play (engine::Engine::setIdle()).
    running = false;
    looksWithoutBlock = 0;
    setIdle (true);
}

void PlaybackHost::audioDeviceIOCallbackWithContext (const float* const* open, int numOpen, float* const* outputs, int numOutputs,
                                                     int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    // The inputs by their channels: the device hands the open ones alone.
    inputs.fill (nullptr);
    auto count = 0;

    for (int i = 0; i < numOpen && i < (int) openInputs.size(); ++i)
    {
        if (const auto channel = openInputs[(size_t) i]; channel < (int) inputs.size())
        {
            inputs[(size_t) channel] = open[i];
            count = std::max (count, channel + 1);
        }
    }

    process (inputs.data(), count, outputs, numOutputs, numSamples);
}

void PlaybackHost::process (const float* const* deviceInputs, int numDeviceInputs, float* const* outputs, int numOutputs,
                            int numSamples) noexcept
{
    engine.process (deviceInputs, numDeviceInputs, outputs, numOutputs, numSamples);

    // The previews' sound on top, a stereo pair over the outputs' pairs, in as many blocks as its buffer takes (none before
    // the engines are first prepared).
    for (int done = 0; done < numSamples && previewBlock.getNumSamples() > 0;)
    {
        const auto length = std::min (numSamples - done, previewBlock.getNumSamples());
        float* block[] = { previewBlock.getWritePointer (0), previewBlock.getWritePointer (1) };
        previews.process (block, 2, length);

        for (int channel = 0; channel < numOutputs; ++channel)
            if (outputs[channel] != nullptr)
                juce::FloatVectorOperations::add (outputs[channel] + done, block[channel % 2], length);

        done += length;
    }
}

void PlaybackHost::lookWhetherDeviceAsks()
{
    const auto clock = engine.getClock(); // which every block moves on, playing or not
    const auto asked = clock != std::exchange (clockAtLastLook, clock);

    if (! running)
        return;

    const auto wasSilent = isDeviceSilent();
    const auto isStarting = mayStartLate && clock == clockAtStart;
    looksWithoutBlock = asked || isStarting ? 0 : std::min (looksWithoutBlock.load() + 1, looksUntilSilent);

    // Every edit gives a plan, and the one it replaces goes once two blocks have played, which don't come now.
    if (isDeviceSilent())
        runBetweenBlocks (
            [this]
            {
                engine.dropReplacedPlans();
                previews.dropReplacedPlans();
            });

    if (isDeviceSilent() == wasSilent)
        return;

    // not user text: the log's
    juce::Logger::writeToLog (wasSilent ? "Audio: the output asks for blocks again."
                                        : "Audio: the output has asked for no block for two seconds, so nothing can be heard.");
    audio.sendChangeMessage();
}

void PlaybackHost::timerCallback()
{
    getPlayedEvents();
    lookWhetherDeviceAsks();

    // Blocks a device asked for late, or the engine played late, in the log (Engine::takeBlockTimes()): what a crackle
    // heard then can be told by.
    const auto times = engine.takeBlockTimes();
    // not user text: the log's, as English as the rest of it
    const auto milliseconds = [] (double seconds) { return juce::String (seconds * 1000.0, 1) + " ms"; };

    if (running && times.late > 0)
        juce::Logger::writeToLog ("Audio: " + juce::String (times.late) + (times.late == 1 ? " block" : " blocks") + " came late (up to "
                                  + milliseconds (times.longestGap) + " after the one before, in blocks of "
                                  + milliseconds (times.blockLength) + "); the longest took " + milliseconds (times.longestBlock)
                                  + " to play.");
}

const std::deque<engine::Engine::PlayedEvent>& PlaybackHost::getPlayedEvents()
{
    for (auto taken = engine.takePlayed (taking); taken > 0; taken = engine.takePlayed (taking))
    {
        played.insert (played.end(), taking.begin(), taking.begin() + taken);
        playedCount += (std::uint64_t) taken;
    }

    // The last 30 seconds by the engine's clock.
    auto oldest = engine.getClock() - (std::int64_t) (30.0 * engine.getSampleRate());

    if (keepFrom.has_value())
        oldest = std::min (oldest, *keepFrom);

    while (! played.empty() && played.front().clock < oldest)
        played.pop_front();

    return played;
}
} // namespace phazite
