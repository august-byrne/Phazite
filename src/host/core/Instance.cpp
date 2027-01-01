// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Instance.h"
#include "devices/core/AudioThreads.h"
#include "sandbox/core/Protocol.h"
#include "sandbox/core/SharedMemory.h"
#include "sandbox/core/Vst3State.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace phazite::host
{
namespace
{
    constexpr std::int64_t checkForExitNanoseconds = 100'000'000; // how long the thread sleeps before it checks it should end

    // A plug-in's channels the thread plays at most: fewer than the 32 channel pointers juce::AudioBuffer keeps in itself, so
    // that the buffer each piece of a block makes on them allocates nothing (32 or more, it allocates its own room for them,
    // on the audio thread, at every piece).
    constexpr int maximumChannels = 31;
    constexpr int maximumPrograms = 1024; // the programs' names Phazite is told at most

    // Its main buses in stereo, a stereo sidechain as its second input where it takes one, and no others; failing that,
    // without the sidechain; failing that, its main buses as they are.
    void chooseLayout (juce::AudioPluginInstance& plugin)
    {
        auto layout = plugin.getBusesLayout();
        const auto stereo = juce::AudioChannelSet::stereo();

        for (int i = 0; i < layout.inputBuses.size(); ++i)
            layout.inputBuses.getReference (i) = i < 2 ? stereo : juce::AudioChannelSet::disabled();

        for (int i = 0; i < layout.outputBuses.size(); ++i)
            layout.outputBuses.getReference (i) = i == 0 ? stereo : juce::AudioChannelSet::disabled();

        if (plugin.setBusesLayout (layout))
            return;

        if (layout.inputBuses.size() > 1)
        {
            layout.inputBuses.getReference (1) = juce::AudioChannelSet::disabled();

            if (plugin.setBusesLayout (layout))
                return;
        }

        plugin.disableNonMainBuses();
    }

    juce::String getOwnID (juce::AudioProcessorParameter& parameter, int index)
    {
        if (const auto* hosted = dynamic_cast<juce::HostedAudioProcessorParameter*> (&parameter))
            if (hosted->getParameterID().isNotEmpty())
                return hosted->getParameterID();

        return juce::String (index);
    }
} // namespace

// The song's place for the plug-in, set for each piece it plays (on the thread that plays it): so far on from the block's
// start while the song plays, the place the engine gives in every piece while it is stopped (the playhead's, or where the song
// stopped while Stop's way back holds it: engine/core/Engine.h, returnTo()); and the bar it is in, the block's
// or one of the bars after it, each as long.
class Instance::PlayHead final : public juce::AudioPlayHead
{
public:
    void set (const sandbox::BlockInfo& info, double sampleRate, int offset) noexcept
    {
        const auto moved = info.isPlaying != 0 ? offset : 0;
        const auto ppq = info.beat + moved * info.tempo / (60.0 * sampleRate);
        const auto barLength = info.barLength > 0.0 ? info.barLength : 4.0;
        const auto barsOn = moved > 0 ? std::max (0.0, std::floor ((ppq - info.barStart) / barLength + 1.0e-9)) : 0.0;

        position = {};
        position.setBpm (info.tempo);
        position.setTimeSignature (juce::AudioPlayHead::TimeSignature { info.timeSignatureNumerator, info.timeSignatureDenominator });
        position.setTimeInSamples (info.sample + moved);
        position.setTimeInSeconds ((double) (info.sample + moved) / sampleRate);
        position.setPpqPosition (ppq);
        position.setPpqPositionOfLastBarStart (info.barStart + barsOn * barLength);
        position.setBarCount (info.barCount + (std::int64_t) barsOn);
        position.setIsPlaying (info.isPlaying != 0);
    }

    juce::Optional<PositionInfo> getPosition() const override { return position; }

private:
    PositionInfo position;
};

Instance::Instance (std::int64_t instanceID, std::unique_ptr<juce::AudioPluginInstance> pluginToHost,
                    std::unique_ptr<sandbox::BlockChannel> blockChannel, double sampleRate)
    : juce::Thread ("Phazite plug-in"),
      id (instanceID),
      plugin (std::move (pluginToHost)),
      playHead (std::make_unique<PlayHead>())
{
    chooseLayout (*plugin);

    if (auto* sidechain = plugin->getBus (true, 1); sidechain != nullptr && sidechain->isEnabled() && sidechain->getNumberOfChannels() == 2)
        sidechainChannel = plugin->getChannelIndexInProcessBlockBuffer (true, 1, 0);

    parameters = plugin->getParameters();
    changedValues = std::make_unique<std::atomic<float>[]> ((size_t) parameters.size());
    changedAsGiven = std::make_unique<std::atomic<bool>[]> ((size_t) parameters.size());
    changed = std::make_unique<std::atomic<bool>[]> ((size_t) parameters.size());

    // Whole before any listener is added: a plug-in's thread may tell a change as soon as one is, which reads it.
    for (auto* parameter : parameters)
        automatable.push_back (parameter->isAutomatable());

    for (auto* parameter : parameters)
        parameter->addListener (this);

    // A VST3's class ID, from the preset file JUCE's VST3 client writes with it.
    if (const auto* vst3 = plugin->getVST3Client())
        vst3ClassID = sandbox::readVst3ClassID (vst3->getPreset());

    toldProgram = plugin->getCurrentProgram(); // as Phazite is told it opened (describe())
    plugin->addListener (this);
    plugin->setPlayHead (playHead.get());
    start (std::move (blockChannel), sampleRate);
}

Instance::~Instance()
{
    stop();
    plugin->removeListener (this);

    for (auto* parameter : parameters)
        parameter->removeListener (this);
}

sandbox::PluginInfo Instance::describe() const
{
    sandbox::PluginInfo info;
    info.name = plugin->getName();
    info.isInstrument = plugin->getPluginDescription().isInstrument || (plugin->acceptsMidi() && plugin->getTotalNumInputChannels() == 0);
    info.latencySamples = plugin->getLatencySamples();
    info.tailSeconds = plugin->getTailLengthSeconds();
    info.numInputChannels = plugin->getMainBusNumInputChannels();
    info.numOutputChannels = plugin->getMainBusNumOutputChannels();
    info.hasSidechain = sidechainChannel >= 0;

    for (int i = 0; i < parameters.size(); ++i)
    {
        auto& parameter = *parameters[i];
        sandbox::ParameterInfo described;
        described.id = getOwnID (parameter, i);
        described.name = parameter.getName (128);
        described.label = parameter.getLabel();
        described.defaultValue = parameter.getDefaultValue();
        described.value = parameter.getValue();
        described.numSteps = parameter.isDiscrete() ? parameter.getNumSteps() : 0;

        // A switch as the plug-in says, or a parameter of two steps (each with its own text, which Phazite asks the plug-in
        // for): JUCE's VST3 host says that of a VST3's switch, which VST3 describes as a parameter of one step and no more. JUCE
        // workaround W33 (docs/juce-workarounds.md).
        described.isBoolean = parameter.isBoolean() || described.numSteps == 2;
        described.isAutomatable = parameter.isAutomatable();
        info.parameters.push_back (described);
    }

    // Its programs, but not the one nameless program that a plug-in without programs of its own may report (JUCE's
    // AudioProcessor counts at least one; a VST3 without a program list reports none).
    if (const auto numPrograms = plugin->getNumPrograms(); numPrograms > 1 || plugin->getProgramName (0).isNotEmpty())
        for (int i = 0; i < std::min (numPrograms, maximumPrograms); ++i)
            info.programs.push_back (plugin->getProgramName (i));

    info.program = plugin->getCurrentProgram();
    info.hasEditor = plugin->hasEditor();
    return info;
}

void Instance::start (std::unique_ptr<sandbox::BlockChannel> blockChannel, double sampleRate)
{
    channel = std::move (blockChannel);
    rate = sampleRate;
    const auto& limits = channel->getLimits();
    plugin->setRateAndBufferSizeDetails (rate, limits.maxSamples);
    plugin->prepareToPlay (rate, limits.maxSamples);
    numPluginChannels = std::min (maximumChannels, std::max (plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels()));
    monoIn = plugin->getMainBusNumInputChannels() == 1;
    monoOut = plugin->getMainBusNumOutputChannels() == 1;
    extra.setSize (std::max (1, numPluginChannels), limits.maxSamples);
    midi.ensureSize ((size_t) (limits.maxEvents + 16 * 128) * 16); // a block's events, and a note-off for every note

    for (auto& notes : notesOn)
        notes.reset();

    endsNotes = false;
    devices::startAudioThread (*this);
}

void Instance::stop()
{
    // Its wait for a block woken, so that it ends at once (the next instance re-prepared or closed doesn't wait a tenth of a
    // second for each before it); waited for however long the plug-in takes over its block, never ended by force, which
    // could leave the plug-in's locks held: a plug-in that hangs keeps the helper's message thread from answering, and
    // Phazite ends the helper (sandbox/client/Helper.h).
    signalThreadShouldExit();
    channel->wakeWaiter();
    stopThread (-1);
    plugin->releaseResources();
}

void Instance::prepare (std::unique_ptr<sandbox::BlockChannel> blockChannel, double sampleRate)
{
    stop();
    start (std::move (blockChannel), sampleRate);
}

void Instance::playLive()
{
    offlineWanted = false;
    tellOffline();
}

void Instance::tellOffline()
{
    // The plug-in told whether it plays offline, as the blocks Phazite hands it say (a render's or live playback's), or as
    // Phazite says once a render has given it back: not while a block plays, and not by waiting for one to end (a plug-in
    // that hangs in its block would keep the message thread too, and with it the values that would let it go): tried again
    // at the next tick (takeNotices()).
    if (const auto wanted = offlineWanted.load(); wanted != offline.load())
    {
        const juce::ScopedTryLock held (plugin->getCallbackLock());

        if (held.isLocked())
        {
            setOffline (wanted);
            offline = wanted;
        }
    }
}

void Instance::setOffline (bool isOffline)
{
    // As JUCE's hosts tell a plug-in: set while it isn't prepared, then prepared again, which a VST3 takes its process mode
    // from (kOffline or kRealtime, as JUCE's VST3 host sets it up).
    const auto maximumSamples = channel->getLimits().maxSamples;
    plugin->releaseResources();
    plugin->setNonRealtime (isOffline);
    plugin->setRateAndBufferSizeDetails (rate, maximumSamples);
    plugin->prepareToPlay (rate, maximumSamples);
}

juce::MemoryBlock Instance::getState()
{
    // As JUCE takes it (which first sends the plug-in the parameter changes on their way), then, for a VST3 that gave its
    // processor's part, the same streams as its format's own preset file, which requires that part; one that gave its
    // controller's alone (the SDK's own Component::getState() gives nothing) keeps JUCE's block, which setPluginState()
    // gives back as it is.
    juce::MemoryBlock state;
    plugin->getStateInformation (state);

    if (vst3ClassID.isNotEmpty())
        if (const auto streams = sandbox::readJuceVst3State (state, vst3ClassID); streams.has_value() && streams->hasComponent)
            return sandbox::writeVst3Preset (*streams);

    return state;
}

void Instance::setState (const juce::MemoryBlock& state, std::int64_t number, const std::vector<std::int32_t>& moved)
{
    // Read first, then given not while a block plays: the plug-in's lock, which the audio thread holds as it plays, isn't
    // held while the state's XML is read.
    if (const auto given = getStateToGive (*plugin, state))
    {
        const juce::ScopedLock held (plugin->getCallbackLock());
        givingSettings = true;
        plugin->setStateInformation (given->getData(), (int) given->getSize());
        givingSettings = false;

        // Before a block moves them again.
        for (const auto index : moved)
            if (juce::isPositiveAndBelow (index, parameters.size()))
                noteChange (index, parameters[index]->getValue(), true);
    }

    lastGiven = number;
}

std::optional<juce::MemoryBlock> getStateToGive (const juce::AudioPluginInstance& plugin, const juce::MemoryBlock& state)
{
    // A VST3's as JUCE's writer writes its block, or nothing: JUCE's host reads the block's XML with JUCE's reader, which
    // reads past the text's end at a reference left open. JUCE workaround W71 (docs/juce-workarounds.md).
    if (plugin.getVST3Client() != nullptr)
        return sandbox::getVst3StateToGive (state);

    return state;
}

void setPluginState (juce::AudioPluginInstance& plugin, const juce::MemoryBlock& state)
{
    if (const auto given = getStateToGive (plugin, state))
        plugin.setStateInformation (given->getData(), (int) given->getSize());
}

void Instance::setProgram (int index, std::int64_t number)
{
    // As a state is given, not while a block plays.
    if (juce::isPositiveAndBelow (index, plugin->getNumPrograms()))
    {
        const juce::ScopedLock held (plugin->getCallbackLock());
        givingSettings = true;
        plugin->setCurrentProgram (index);
        givingSettings = false;
        toldProgram = plugin->getCurrentProgram(); // Phazite's own choice, which it knows of
    }

    lastGiven = number;
}

void Instance::setProgramPlayed (int index, const Send& send)
{
    // One of its programs, of a plug-in that has more than one, whatever the message's channel; set as a state is given, not
    // while a block plays. What the plug-in tells of its parameters as it is set is the program's doing, which Phazite isn't
    // told of as a change of the plug-in's own (parameterValueChanged()); Phazite is told the program instead, as the song's,
    // with those values. JUCE workaround W60 (docs/juce-workarounds.md).
    const auto numPrograms = plugin->getNumPrograms();

    if (numPrograms <= 1 || ! juce::isPositiveAndBelow (index, numPrograms))
        return;

    if (index == plugin->getCurrentProgram() && index == toldProgram)
        return;

    programValues.clear();

    if (index != plugin->getCurrentProgram())
    {
        settingProgramPlayed = true;

        {
            const juce::ScopedLock held (plugin->getCallbackLock());
            plugin->setCurrentProgram (index);
        }

        settingProgramPlayed = false;
    }

    toldProgram = plugin->getCurrentProgram();
    sandbox::messages::ProgramPlayed played { id, (std::int32_t) toldProgram, {}, lastGiven };

    for (const auto& [parameter, value] : programValues)
        played.values.emplace_back ((std::int32_t) parameter, (double) value);

    send (sandbox::encode (played));
}

void Instance::setParameter (int index, float value, std::int64_t number, bool isMoved)
{
    lastGiven = number;

    // A value that is no number sets nothing.
    if (! juce::isPositiveAndBelow (index, parameters.size()) || ! std::isfinite (value))
        return;

    // Told before this, and not sent yet: older, as the values of a state given just before are (an Undo of a preset gives the
    // state, then the values set by hand).
    changed[(size_t) index] = false;

    if (! isMoved)
        parameters[index]->setValue (juce::jlimit (0.0f, 1.0f, value));
}

juce::String Instance::getParameterText (int index, float value) const
{
    return juce::isPositiveAndBelow (index, parameters.size()) ? parameters[index]->getText (juce::jlimit (0.0f, 1.0f, value), 64)
                                                               : juce::String();
}

float Instance::getParameterValue (int index, const juce::String& text) const
{
    // A VST3 reads it with getParamValueByString(), as JUCE asks it; one that can't, as a number.
    return juce::isPositiveAndBelow (index, parameters.size()) ? juce::jlimit (0.0f, 1.0f, parameters[index]->getValueForText (text))
                                                               : 0.0f;
}

void Instance::takeNotices (const Send& send)
{
    namespace messages = sandbox::messages;
    using sandbox::encode;

    std::vector<std::pair<int, bool>> gesturesNow;

    {
        const juce::ScopedLock held (gestureLock);
        gesturesNow.swap (gestures);
    }

    // The gestures that begin, then the values, then those that end: a value moved by a control grabbed comes in its
    // gesture.
    const auto sendGestures = [&] (bool starting)
    {
        for (const auto& [index, isStart] : gesturesNow)
        {
            if (isStart == starting)
                send (encode (messages::Gesture { id, (std::int32_t) index, isStart }));
        }
    };

    sendGestures (true);

    for (int i = 0; i < parameters.size(); ++i)
        if (changed[(size_t) i].exchange (false))
            send (encode (messages::ParameterChanged { id, (std::int32_t) i, (double) changedValues[(size_t) i].load(), lastGiven,
                                                       changedAsGiven[(size_t) i].load() }));

    sendGestures (false);

    tellOffline();

    if (const auto wanted = programPlayed.exchange (-1); wanted >= 0)
    {
        setProgramPlayed (wanted & 0x7f, send);
        programSetFor = wanted >> 7;
    }

    if (latencyChanged.exchange (false))
        send (encode (messages::LatencyChanged { id, (std::int32_t) plugin->getLatencySamples() }));

    // Its settings changed, or it is on another program than Phazite knows of, however it said so (a restart's echo of the same
    // program changes nothing): by itself, unless it said all of that as it was given a state or a program.
    if (const auto said = saidOfSettings.exchange (0); said != 0)
    {
        const auto program = plugin->getCurrentProgram();
        const auto saysOwn = settingsChanged | (program != toldProgram ? programMayHaveChanged : 0);
        const auto saysGiven = settingsChangedAsGiven | (program != toldProgram ? programMayHaveChangedAsGiven : 0);

        if ((said & (saysOwn | saysGiven)) != 0)
        {
            toldProgram = program;
            send (encode (messages::StateChanged { id, (std::int32_t) program, lastGiven, (said & saysOwn) == 0 }));
        }
    }

    if (parametersChanged.exchange (false))
        send (encode (messages::ParametersChanged { id, describe().parameters }));
}

void Instance::run()
{
    const devices::ProAudioTask proAudio;
    const juce::ScopedNoDenormals noDenormals; // as a host's audio thread has them: a plug-in's tails cost no more as they fade

    while (! threadShouldExit())
    {
        if (! channel->waitForBlock (checkForExitNanoseconds))
            continue;

        // A render's block waits for the plug-in to be told that it plays offline, which the message thread tells it (as
        // JUCE's VST3 host prepares a plug-in only there) within a tick of its timer: so that one that streams from disk
        // or loads in the background has what it plays in time, and one with a mode of its own for rendering takes it.
        // A live block after a render's doesn't wait for the plug-in to be told that it plays live again.
        const auto rendering = channel->getInfo().isRendering != 0;
        offlineWanted = rendering;

        while (rendering && ! offline.load() && ! threadShouldExit())
            juce::Thread::sleep (1);

        // A render's block that holds a program change waits, the same way, for the message thread to have set the program
        // (setProgramPlayed()), so that in every render the program plays from the start of the block its change lies in. A
        // live block plays at once, the program coming at the next tick.
        if (const auto program = rendering ? findProgramChange() : -1; program >= 0)
        {
            const auto ticket = askForProgram (program);

            while (programSetFor.load() != ticket && ! threadShouldExit())
                juce::Thread::sleep (1);
        }

        if (threadShouldExit())
            break;

        // Played under the plug-in's lock, which the message thread holds while it sets the plug-in (a state, a program,
        // the switch to or from playing offline). A render's block waits for it, as a render waits for the plug-in; a live
        // block waits for it half its own length at most, spinning, which a quick preset takes well within (so that
        // auditioning presets as a loop plays doesn't cut the sound), and is answered as one the plug-in didn't play past
        // that: Phazite's side doesn't take the plug-in for hung however long a sampler takes to read its library, and
        // hands the block's notes and changes on with the next.
        auto& lock = plugin->getCallbackLock();
        auto played = false;

        if (rendering)
        {
            const juce::ScopedLock held (lock);
            play (rendering);
            played = true;
        }
        else if (takeLockWithin (lock, channel->getInfo().numSamples))
        {
            play (rendering);
            lock.exit();
            played = true;
        }

        channel->getInfo().played = played ? 1 : 0;
        channel->finish();
    }
}

bool Instance::takeLockWithin (const juce::CriticalSection& lock, int numSamples) const noexcept
{
    // Tried again and again, a pause between, for half the block's length in real time at the most (a live block's
    // deadline on Phazite's side is its whole length): never longer, nor given up the core meanwhile.
    if (lock.tryEnter())
        return true;

    const auto halfBlock = (std::int64_t) (0.5e9 * std::max (0, numSamples) / std::max (1.0, rate));
    const auto until = sandbox::getNanoseconds() + halfBlock;

    while (sandbox::getNanoseconds() < until)
    {
        devices::pauseInSpin();

        if (lock.tryEnter())
            return true;
    }

    return false;
}

void Instance::play (bool rendering) noexcept
{
    const auto& info = channel->getInfo();
    const auto& limits = channel->getLimits();
    const auto numSamples = juce::jlimit (0, limits.maxSamples, info.numSamples);
    const auto* changes = channel->getChanges();
    const auto numChanges = juce::jlimit (0, limits.maxChanges, info.numChanges);

    // Playback starting from a stop: what the plug-in still rings with stops before it plays (a VST3's setActive() off and
    // on, which can take longer than a block: this block is late then, and silent, as the song starts), and the notes it
    // was given end, for a plug-in whose reset leaves them sounding.
    if (info.reset != 0)
    {
        plugin->reset();
        endsNotes = true;
    }

    // In pieces between the parameters' changes, each taking those at its start.
    auto start = 0, next = 0;

    while (start < numSamples)
    {
        for (; next < numChanges && changes[next].sample <= start; ++next)
            if (juce::isPositiveAndBelow (changes[next].index, parameters.size()))
                parameters[changes[next].index]->setValue (juce::jlimit (0.0f, 1.0f, changes[next].value));

        const auto end = next < numChanges ? juce::jlimit (start + 1, numSamples, changes[next].sample) : numSamples;
        playPiece (start, end - start, rendering);
        start = end;
    }

    // Any past the block's end take effect for the next.
    for (; next < numChanges; ++next)
        if (juce::isPositiveAndBelow (changes[next].index, parameters.size()))
            parameters[changes[next].index]->setValue (juce::jlimit (0.0f, 1.0f, changes[next].value));
}

void Instance::playPiece (int start, int numSamples, bool rendering) noexcept
{
    const auto& info = channel->getInfo();
    const auto& limits = channel->getLimits();
    const auto numChannels = juce::jlimit (0, limits.maxChannels, info.numChannels);
    const auto numSidechain = juce::jlimit (0, limits.maxSidechainChannels, info.numSidechainChannels);

    // The channel's audio in place, its sidechain where the plug-in has its bus, and any other channels of the plug-in's
    // cleared, as anything that didn't come.
    std::array<float*, maximumChannels> channels {};

    for (int i = 0; i < numPluginChannels; ++i)
    {
        const auto sidechain = sidechainChannel >= 0 ? i - sidechainChannel : -1;
        auto heard = false;

        if (sidechain >= 0 && sidechain < limits.maxSidechainChannels)
        {
            channels[(size_t) i] = channel->getSidechain (sidechain) + start;
            heard = sidechain < numSidechain;
        }
        else if (i < limits.maxChannels)
        {
            channels[(size_t) i] = channel->getChannel (i) + start;
            heard = i < numChannels;
        }
        else
        {
            channels[(size_t) i] = extra.getWritePointer (i) + start;
        }

        if (! heard)
            juce::FloatVectorOperations::clear (channels[(size_t) i], numSamples);
    }

    // Its MIDI in the piece (in the last, any at or past the block's end too), with the notes it gives the plug-in kept
    // count of: where every note is to end, each ends with a note-off of its own, before the controller that says so.
    midi.clear();

    if (std::exchange (endsNotes, false))
        for (int midiChannel = 0; midiChannel < 16; ++midiChannel)
            endNotes (midiChannel, 0);

    const auto* events = channel->getEvents();
    const auto end = start + numSamples;
    const auto isLast = end >= juce::jlimit (0, limits.maxSamples, info.numSamples);

    for (int i = 0; i < juce::jlimit (0, limits.maxEvents, info.numEvents); ++i)
    {
        const auto& event = events[i];

        if (event.size == 0 || event.size > 3 || event.sample < start || (event.sample >= end && ! isLast))
            continue;

        const auto at = juce::jlimit (0, numSamples - 1, event.sample - start);

        if (event.size == 3)
        {
            const auto status = event.bytes[0] & 0xf0;
            const auto midiChannel = event.bytes[0] & 0x0f;
            const auto number = (size_t) (event.bytes[1] & 0x7f);

            if (status == 0x90 && event.bytes[2] > 0)
                notesOn[(size_t) midiChannel].set (number);
            else if (status == 0x80 || status == 0x90)
                notesOn[(size_t) midiChannel].reset (number);
            else if (status == 0xb0 && (number == 123 || number == 120)) // all notes off, all sound off
                endNotes (midiChannel, at);
        }
        else if (event.size == 2 && (event.bytes[0] & 0xf0) == 0xc0 && ! rendering)
        {
            // A live block's program, which the message thread sets at its next tick (takeNotices()). A render's block has
            // had its program set before it plays (run()), so its MIDI asks for none: a program asked for stays asked for
            // until that tick, and would set the plug-in to it again over one picked by hand before then.
            askForProgram (event.bytes[1] & 0x7f);
        }

        midi.addEvent (event.bytes, event.size, at);
    }

    // A plug-in in mono (one that would take neither of its main buses in stereo) between Phazite's two sides: it hears
    // both, half each, on its one input, and its one output goes to both, so that no side is left as it came (or silent).
    const auto stereo = numChannels >= 2 && limits.maxChannels >= 2 && numPluginChannels >= 1;
    auto* right = stereo ? channel->getChannel (1) + start : nullptr;

    if (stereo && monoIn)
    {
        juce::FloatVectorOperations::multiply (channels[0], 0.5f, numSamples);
        juce::FloatVectorOperations::addWithMultiply (channels[0], right, 0.5f, numSamples);
    }

    playHead->set (info, rate, start);
    juce::AudioBuffer<float> buffer (channels.data(), numPluginChannels, numSamples);
    plugin->processBlock (buffer, midi);

    if (stereo && monoOut)
        juce::FloatVectorOperations::copy (right, channels[0], numSamples);
}

void Instance::endNotes (int midiChannel, int sample) noexcept
{
    auto& notes = notesOn[(size_t) midiChannel];

    if (notes.none())
        return;

    for (size_t note = 0; note < notes.size(); ++note)
    {
        if (notes[note])
        {
            const std::uint8_t noteOff[] = { (std::uint8_t) (0x80 | midiChannel), (std::uint8_t) note, 0 };
            midi.addEvent (noteOff, 3, sample);
        }
    }

    notes.reset();
}

int Instance::findProgramChange() const noexcept
{
    const auto& info = channel->getInfo();
    const auto* events = channel->getEvents();
    auto program = -1;

    for (int i = 0; i < juce::jlimit (0, channel->getLimits().maxEvents, info.numEvents); ++i)
        if (events[i].size == 2 && (events[i].bytes[0] & 0xf0) == 0xc0)
            program = events[i].bytes[1] & 0x7f;

    return program;
}

int Instance::askForProgram (int program) noexcept
{
    programTicket = programTicket % maximumProgramTicket + 1;
    programPlayed.store ((programTicket << 7) | program);
    return programTicket;
}

void Instance::audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& details)
{
    if (details.latencyChanged)
        latencyChanged = true;

    if (details.parameterInfoChanged)
        parametersChanged = true;

    // Its settings changed: as it says itself (a VST3's setDirty()), or another program. JUCE's VST3 host says the program
    // changed, with new parameter info, at every restartComponent() a VST3 makes, for its latency or its parameters' names
    // too, which many make as they sit there: that alone changes nothing (the values it changes come as theirs), and counting
    // it made an idle project's plug-ins an unsaved change. JUCE workaround W3 (docs/juce-workarounds.md).
    // Not what the program the song's MIDI set says as it is set (setProgramPlayed()), which is the song's own choice.
    const auto playedProgram = settingProgramPlayed.load() && juce::MessageManager::existsAndIsCurrentThread();
    const auto isGiven = isBeingGiven();

    if (! playedProgram && (details.nonParameterStateChanged || (details.programChanged && ! details.parameterInfoChanged)))
        saidOfSettings.fetch_or (isGiven ? settingsChangedAsGiven : settingsChanged);

    // A restart that does change the program (a MIDI program change, as JUCE's VST3 host tells it) is one, which the
    // message thread tells by the program's number (takeNotices()).
    if (details.programChanged)
        saidOfSettings.fetch_or (isGiven ? programMayHaveChangedAsGiven : programMayHaveChanged);
}

bool Instance::isBeingGiven() const noexcept
{
    return givingSettings.load() && juce::MessageManager::existsAndIsCurrentThread();
}

void Instance::parameterValueChanged (int index, float value)
{
    if (! juce::isPositiveAndBelow (index, parameters.size()))
        return;

    // A parameter that can't be automated, told as the plug-in plays a block (on this thread): what a VST3 outputs to its
    // host as it processes, which JUCE's VST3 host tells as a change of the parameter (its setValueWithoutUpdatingProcessor()
    // after process()), a meter's, which the user can't set (VST3's read-only parameters can't be automated). Told, Phazite
    // would take each for a value set in the plug-in's window, an unsaved change and its state asked again, for as long as
    // the meter moves. One the plug-in's window sets comes on the message thread, as a VST3's performEdit() does. JUCE
    // workaround W58 (docs/juce-workarounds.md).
    if (! automatable[(size_t) index] && juce::Thread::getCurrentThreadId() == getThreadId())
        return;

    // The program the song's MIDI set, as the message thread sets it (setProgramPlayed()): no change of the plug-in's own, but
    // the song's, told with the program.
    if (settingProgramPlayed.load() && juce::MessageManager::existsAndIsCurrentThread())
    {
        programValues.emplace_back (index, value);
        return;
    }

    noteChange (index, value, isBeingGiven());
}

void Instance::noteChange (int index, float value, bool isGiven) noexcept
{
    changedValues[(size_t) index] = value;
    changedAsGiven[(size_t) index] = isGiven;
    changed[(size_t) index] = true;
}

void Instance::parameterGestureChanged (int index, bool starting)
{
    const juce::ScopedLock held (gestureLock);
    gestures.emplace_back (index, starting);
}
} // namespace phazite::host
