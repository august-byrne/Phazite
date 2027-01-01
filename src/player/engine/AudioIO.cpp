// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/AudioIO.h"
#include "AudioDevices.h"
#include "engine/nodes/DeviceRunner.h"

#include <algorithm>
#include <juce_events/juce_events.h>
#include <map>
#include <thread>
#include <utility>

namespace phazite
{
namespace
{
    // The output channels opened until others are chosen: every one the device has; on Linux the first two, as the devices of
    // its sound servers have 32 or 64, which play nowhere. No input unless the setup chose one (Phazite opens no
    // microphone by itself: a track's input opens it, player/transport/internal/AudioRecorder.h).
#if JUCE_LINUX || JUCE_BSD
    constexpr int firstOutputs = 2;
#else
    constexpr int firstOutputs = 512;
#endif
} // namespace

void AudioIO::Devices::createAudioDeviceTypes (juce::OwnedArray<juce::AudioIODeviceType>& drivers)
{
    juce::AudioDeviceManager::createAudioDeviceTypes (drivers);
    makeAlsaLookAgain (drivers);
}

AudioIO::AudioIO()
    : midiDevicesChanged (juce::MidiDeviceListConnection::make (
          [this]
          {
              openMidiInputsOn();
              sendChangeMessage();
          }))
{
    devices.addChangeListener (this);
}

AudioIO::~AudioIO()
{
    devices.removeChangeListener (this);
    openMidiInputs.clear();
    devices.closeAudioDevice();
}

void AudioIO::open (const Saved& saved)
{
    JUCE_ASSERT_MESSAGE_THREAD
    overdub = saved.overdub;
    recordQuantize = saved.recordQuantize;
    countIn = saved.countIn;
    preRoll = saved.preRoll;
    recordingCorrection = saved.recordingCorrection;
    midiInputsOff = saved.midiInputsOff;

    // A setup kept without an output is no choice: JUCE's list of drivers in the welcome window keeps one that has no device (ASIO
    // without an ASIO driver), with which no later start had sound. JUCE workaround W96 (docs/juce-workarounds.md).
    const auto isChosen = saved.audioSetup != nullptr && saved.audioSetup->getStringAttribute ("audioOutputDeviceName").isNotEmpty();
    const auto error = isChosen ? devices.initialise (0, firstOutputs, saved.audioSetup.get(), true)
                                : devices.initialiseWithDefaultDevices (0, firstOutputs);

    if (error.isNotEmpty())
        juce::Logger::writeToLog ("Audio devices: " + error);

    // A first run: Windows' Low Latency Mode, where it offers a small buffer (docs/design.md, section 20).
    if (! isChosen)
        chooseLowLatencySetup (devices);

    midiOpened = true;
    openMidiInputsOn();
}

AudioIO::Saved AudioIO::getSaved() const
{
    Saved saved;
    saved.audioSetup = devices.createStateXml();
    saved.midiInputsOff = midiInputsOff;
    saved.overdub = overdub;
    saved.recordQuantize = recordQuantize;
    saved.countIn = countIn;
    saved.preRoll = preRoll;
    saved.recordingCorrection = recordingCorrection;
    return saved;
}

//==============================================================================
juce::Array<juce::MidiDeviceInfo> AudioIO::getMidiDevices() const
{
    return midiDevicesForTests.has_value() ? *midiDevicesForTests : juce::MidiInput::getAvailableDevices();
}

void AudioIO::setMidiDevicesForTests (std::optional<juce::Array<juce::MidiDeviceInfo>> devicesListed)
{
    JUCE_ASSERT_MESSAGE_THREAD
    midiDevicesForTests = std::move (devicesListed);
    sendChangeMessage(); // as a device plugged in or out does
}

std::vector<AudioIO::MidiInput> AudioIO::getMidiInputs() const
{
    std::vector<MidiInput> inputs;

    for (const auto& device : getMidiDevices())
        inputs.push_back ({ device.identifier, device.name, ! midiInputsOff.contains (device.identifier) });

    return inputs;
}

void AudioIO::setMidiInputOn (const juce::String& id, bool on)
{
    const auto available = getMidiDevices();
    const auto known =
        std::any_of (available.begin(), available.end(), [&id] (const juce::MidiDeviceInfo& device) { return device.identifier == id; });

    if (! known || midiInputsOff.contains (id) != on)
        return;

    if (on)
        midiInputsOff.removeString (id);
    else
        midiInputsOff.add (id);

    openMidiInputsOn();
    sendChangeMessage();
}

void AudioIO::openMidiInputsOn()
{
    if (! midiOpened || midiDevicesForTests.has_value()) // a test's devices are listed, never opened
        return;

    const auto available = juce::MidiInput::getAvailableDevices();
    const auto isThere = [&available] (const juce::String& id)
    {
        return std::any_of (available.begin(), available.end(),
                            [&id] (const juce::MidiDeviceInfo& device) { return device.identifier == id; });
    };

    // Those switched off or unplugged close (each stops before it goes), and what each held live on the track live MIDI plays
    // lets go, its pedal too, as their ends will never come; what other inputs and the computer keyboard hold there plays on
    // (Engine::endLive()).
    std::vector<int> closed;
    std::erase_if (openMidiInputs,
                   [&] (const std::unique_ptr<OpenInput>& each)
                   {
                       const auto id = each->input->getIdentifier();

                       if (! midiInputsOff.contains (id) && isThere (id))
                           return false;

                       closed.push_back (each->source);
                       return true;
                   });

    if (auto* engine = liveEngine.load(); engine != nullptr)
        for (const auto source : closed)
            engine->endLive (liveTrack.load(), source);

    for (const auto& device : available)
    {
        const auto isOpen = std::any_of (openMidiInputs.begin(), openMidiInputs.end(), [&device] (const std::unique_ptr<OpenInput>& each)
                                         { return each->input->getIdentifier() == device.identifier; });

        if (isOpen || midiInputsOff.contains (device.identifier))
            continue;

        auto opened = std::make_unique<OpenInput> (*this, nextMidiInputSource++);

        if ((opened->input = juce::MidiInput::openDevice (device.identifier, opened.get())) != nullptr)
        {
            opened->input->start();
            openMidiInputs.push_back (std::move (opened));
        }
        else
        {
            juce::Logger::writeToLog ("MIDI input didn't open: " + device.name);
        }
    }
}

//==============================================================================
void AudioIO::setOverdubOn (bool on)
{
    if (std::exchange (overdub, on) != on)
        sendChangeMessage();
}

void AudioIO::setRecordQuantizeOn (bool on)
{
    if (std::exchange (recordQuantize, on) != on)
        sendChangeMessage();
}

void AudioIO::setCountInOn (bool on)
{
    if (std::exchange (countIn, on) != on)
        sendChangeMessage();
}

void AudioIO::setPreRollOn (bool on)
{
    if (std::exchange (preRoll, on) != on)
        sendChangeMessage();
}

void AudioIO::setRecordingCorrection (double milliseconds)
{
    if (! juce::exactlyEqual (std::exchange (recordingCorrection, milliseconds), milliseconds))
        sendChangeMessage();
}

//==============================================================================
void AudioIO::setLiveMidi (engine::Engine* engine, std::int64_t track)
{
    liveTrack.store (track);
    liveEngine.store (engine);

    // The engine plays that track live by itself, never ahead, so that what is played into it is heard at once.
    if (engine != nullptr)
        engine->setLiveTrack (track);
}

void AudioIO::stopLiveMidi (const engine::Engine& engine)
{
    auto* const playing = const_cast<engine::Engine*> (&engine);
    auto* expected = playing;

    if (liveEngine.compare_exchange_strong (expected, nullptr))
        playing->setLiveTrack (0);

    // A call that took the engine before finishes before the engine may go: the count goes up before the engine is read.
    while (playingLive.load() > 0)
        std::this_thread::yield();
}

void AudioIO::playLive (const juce::MidiMessage& message) noexcept
{
    if (message.isNoteOn() || message.isNoteOff())
        playLiveEvent (message, computerKeyboardSource);
}

void AudioIO::takeMidi (const juce::MidiMessage& message, int source) noexcept
{
    if (! midiTap.take (message))
        playLiveEvent (message, source);
}

void AudioIO::playLiveEvent (const juce::MidiMessage& message, int source) noexcept
{
    playingLive.fetch_add (1);

    if (auto* engine = liveEngine.load())
        if (const auto event = engine::toNoteEvent (message, 0); event.has_value())
            engine->playLive (liveTrack.load(), *event, true, source);

    playingLive.fetch_sub (1);
}
} // namespace phazite
