// SPDX-License-Identifier: AGPL-3.0-or-later
// The audio device and MIDI inputs Phazite plays through: JUCE's device manager and MIDI inputs, which the engine context
// owns (EngineContext.h), opened as the app's settings saved them (the app's AppServices: Settings) and kept there as they
// change. What the MIDI inputs and the computer keyboard play goes to the engine
// that plays the open project, into the track live MIDI plays (setLiveMidi(), from player/playback/). With the
// recordings' options and their correction, which are Phazite's settings too. Message thread, but where it says.
#pragma once

#include "MidiTap.h"
#include "engine/core/Engine.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

namespace phazite
{
class AudioIO final : public juce::ChangeBroadcaster, // the devices came, went or changed, or an option changed
                      private juce::ChangeListener
{
public:
    AudioIO();
    ~AudioIO() override;

    juce::AudioDeviceManager& getDevices() noexcept { return devices; }

    // What Phazite's settings keep of them.
    struct Saved
    {
        std::unique_ptr<juce::XmlElement> audioSetup; // JUCE's device manager's state, or none yet (a first run)
        juce::StringArray midiInputsOff;              // by their IDs: every other MIDI input plays
        bool overdub = true, recordQuantize = false;  // the MIDI recordings' options (player/transport/internal/Recording.h)
        bool countIn = false;                         // a bar of clicks before recording (player/transport/internal/CountIn.h)
        bool preRoll = false;                         // two bars of the song before what is kept (Recording.h)
        double recordingCorrection = 0.0;             // milliseconds (player/transport/internal/AudioRecorder.h)
    };

    // Opens the output and inputs as saved, or else the default output with no inputs (on a first run, Windows' Low Latency
    // Mode where it offers a small buffer: AudioDevices.h; a setup saved without an output counts as none), and the MIDI
    // inputs not switched off, and takes the options. The app's, at its start; tests open a device of their own on getDevices().
    void open (const Saved&);

    // What to keep, after a change it told of. The audio setup is JUCE's, as chosen in the settings (not the Low Latency
    // switch's buffer).
    Saved getSaved() const;

    // The MIDI devices connected, each on or off, by their IDs; listed again as they are plugged in.
    struct MidiInput
    {
        juce::String id, name;
        bool isOn = false;
    };

    std::vector<MidiInput> getMidiInputs() const;
    void setMidiInputOn (const juce::String& id, bool); // an ID that is gone changes nothing

    // For tests: the MIDI devices listed in place of the system's (juce::MidiInput::getAvailableDevices()), which none is
    // opened from; none to list the system's again. Message thread.
    void setMidiDevicesForTests (std::optional<juce::Array<juce::MidiDeviceInfo>>);

    bool isOverdubOn() const noexcept { return overdub; }
    void setOverdubOn (bool);
    bool isRecordQuantizeOn() const noexcept { return recordQuantize; }
    void setRecordQuantizeOn (bool);
    bool isCountInOn() const noexcept { return countIn; }
    void setCountInOn (bool);
    bool isPreRollOn() const noexcept { return preRoll; }
    void setPreRollOn (bool);
    double getRecordingCorrection() const noexcept { return recordingCorrection; }
    void setRecordingCorrection (double milliseconds);

    // Where live MIDI goes: an engine and a track in it, by its raw ID, or none; set by the session of the project the
    // engine plays (player/playback/internal/PlaybackSession.h), and let go of by it before its engine goes. The engine is told
    // the track, which it plays live by itself, never ahead (engine::Engine::setLiveTrack()).
    void setLiveMidi (engine::Engine*, std::int64_t track);
    void stopLiveMidi (const engine::Engine&); // if it goes to that engine

    // What plays live, each a source of its own, by which the engine follows what each holds (engine::Engine::playLive()),
    // so that a MIDI input that closes ends what it held alone: the computer keyboard, the on-screen keys (the piano roll's
    // and an audition's guide notes, player/playback/internal/PlaybackSession.h), and each MIDI input as it opens, numbered
    // on from the first.
    static constexpr int computerKeyboardSource = 1, onScreenKeysSource = 2, firstMidiInputSource = 3;

    // Plays a note-on or note-off into it as a MIDI keyboard would (the computer keyboard's, from the message thread).
    // Lock-free; other messages, and notes while it goes nowhere, do nothing. What the MIDI inputs play goes there too, from
    // their threads, with their pitch bends and controllers.
    void playLive (const juce::MidiMessage&) noexcept;

    // What a MIDI input plays (any thread: each input calls it from its own, with its source, and tests from theirs, with
    // none): what MIDI learn takes (getMidiTap()), its controllers linked and, while a parameter learns, any it can link,
    // goes to it alone; the rest is played live, as playLive() plays it, with its bend, pressure and controllers.
    void takeMidi (const juce::MidiMessage&, int source = 0) noexcept;
    MidiTap& getMidiTap() noexcept { return midiTap; }

private:
    // JUCE's, with the drivers it makes here, and ALSA's of Phazite's own (AudioDevices.h: makeAlsaLookAgain()).
    struct Devices final : juce::AudioDeviceManager
    {
        void createAudioDeviceTypes (juce::OwnedArray<juce::AudioIODeviceType>&) override;
    };

    Devices devices;

    // Those on, open, each with what it plays through, which knows its source (and goes after it: it stops first).
    struct OpenInput final : juce::MidiInputCallback
    {
        OpenInput (AudioIO& io, int number)
            : audio (io),
              source (number)
        {
        }

        ~OpenInput() override { input = nullptr; }

        void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& message) override { audio.takeMidi (message, source); }

        AudioIO& audio;
        const int source;
        std::unique_ptr<juce::MidiInput> input;
    };

    std::vector<std::unique_ptr<OpenInput>> openMidiInputs;
    int nextMidiInputSource = firstMidiInputSource;
    juce::StringArray midiInputsOff;
    bool midiOpened = false; // once open() has opened them: tests open none
    juce::MidiDeviceListConnection midiDevicesChanged;
    std::optional<juce::Array<juce::MidiDeviceInfo>> midiDevicesForTests;
    juce::Array<juce::MidiDeviceInfo> getMidiDevices() const; // the system's, or the tests' in their place
    bool overdub = true, recordQuantize = false, countIn = false, preRoll = false;
    double recordingCorrection = 0.0;

    std::atomic<engine::Engine*> liveEngine { nullptr };
    std::atomic<std::int64_t> liveTrack { 0 };
    std::atomic<int> playingLive { 0 }; // the calls of playLive() under way, which stopLiveMidi() waits for
    MidiTap midiTap;

    void openMidiInputsOn(); // closes those switched off or gone, and opens those on
    void changeListenerCallback (juce::ChangeBroadcaster*) override { sendChangeMessage(); }
    void playLiveEvent (const juce::MidiMessage&, int source) noexcept; // any message the engine plays

    JUCE_DECLARE_NON_COPYABLE (AudioIO)
};

static_assert (std::atomic<std::int64_t>::is_always_lock_free);
} // namespace phazite
