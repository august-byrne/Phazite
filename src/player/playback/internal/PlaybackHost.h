// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's own engine on the audio device: one for the app, which its EngineContext owns, a callback on the device
// Phazite opens (player/engine/internal/AudioIO.h), which plays the song of the open project's PlaybackSession, with
// what comes into the device's inputs, which the tracks that hear them play and a take records; and the browser's
// previews beside it.
#pragma once

#include "engine/audio/FileReader.h"
#include "engine/core/Engine.h"
#include "model/base/BackgroundJobs.h"
#include <juce_audio_devices/juce_audio_devices.h>

#include <array>
#include <atomic>
#include <deque>
#include <optional>
#include <vector>

namespace phazite
{
class AudioIO;
class EngineContext;
class PlaybackSession;
class PluginHost;

class PlaybackHost : private juce::AudioIODeviceCallback,
                     private juce::Timer // which takes in what was played live, and logs blocks that came late
{
public:
    // On the audio device Phazite opens (player/engine/internal/AudioIO.h), with the plug-ins hosted in helpers, on so many
    // threads, the audio device's among them.
    PlaybackHost (AudioIO&, PluginHost&, int numThreads);
    ~PlaybackHost() override;

    AudioIO& getAudioIO() const noexcept { return audio; }
    PluginHost& getPluginHost() const noexcept { return plugins; }
    int getNumThreads() const noexcept { return numThreads; } // for renders, which play on as many

    engine::Engine& getEngine() noexcept { return engine; }
    engine::FileReader& getFileReader() noexcept { return fileReader; } // the audio files the engine plays, read ahead

    // The browser's previews (player/engine/Preview.cpp): an engine of their own, which plays beside the song's, its
    // sound added to the song's after the master, prepared as the song's is; and a reading thread of its own for what it
    // plays, where a loop stretched as it starts waits for its render, never holding up the song's files.
    engine::Engine& getPreviewEngine() noexcept { return previews; }
    engine::FileReader& getPreviewFileReader() noexcept { return previewFiles; }

    // The audio thread, or a test as a device would: plays a block of the song's engine with the device's open inputs (by
    // their channels), and the previews' added to it.
    void process (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs, int numSamples) noexcept;

    // The sessions of the projects open (player/playback/internal/PlaybackSession.h): the one added last plays, and the one
    // before it again when it goes (a test's second project). As one goes, what the engine played of it goes too (plug-ins
    // among it, which the session's PluginInstances own), once the audio thread can't be playing it; and so do the
    // notes played into it, which Capture takes no more.
    void add (PlaybackSession&);
    void remove (PlaybackSession&);
    PlaybackSession* getPlayingSession() const noexcept;

    // Gives the engine no plan, and lets go of what it played once the audio thread can't be playing it, waiting for a
    // block it is still in so many milliseconds at most: past them, what it played is left to the handover, which frees it
    // once the block has finished. Whether the audio thread let go of it (a render that plays the project's plug-ins has
    // them alone then: PlaybackSession::lendToRender(), which waits as long as a render waits).
    bool dropPlan (int waitMilliseconds = 500) { return letGoOfPlans (waitMilliseconds); }

    // How long a render waits for a block the audio thread is still in before it doesn't start (a driver that stalls, a
    // debugger, a block too heavy for the machine): five seconds; a test's own, shorter. Message thread.
    int getRenderWait() const noexcept { return renderWaitMilliseconds; }
    void setRenderWait (int milliseconds) noexcept { renderWaitMilliseconds = milliseconds; }

    // Whether letting go of the plans waits, past half a second, for a block the audio thread is still in (for the tests).
    bool isWaitingForAudioThread() const noexcept { return waitingForAudioThread.load(); }

    // Prepares the engine as a device would (the tests' devices, which aren't JUCE's, with so many inputs, whose sound comes in
    // so late, and an output that plays so late), and gives it the playing session's song for that rate, as a device that
    // starts does (PlaybackSession::deviceStarted()).
    void prepare (double sampleRate, int maximumBlockSize, int deviceInputs = 0, int deviceInputLatency = 0, int deviceOutputLatency = 0);

    // The audio device's inputs, as many as it has (open or not), and how late what comes in through them is, and what
    // goes out to be heard, in samples, as its driver reports them.
    int getNumInputs() const noexcept { return numInputs.load(); }

    // How many times the engines were prepared for the audio device as it started, at any rate (any thread): a take recorded
    // while the device starts again ends (PlaybackSession::deviceStarted()).
    int getDeviceStarts() const noexcept { return deviceStarts.load(); }
    int getInputLatency() const noexcept { return inputLatency.load(); }
    int getOutputLatency() const noexcept { return outputLatency.load(); }

    // Low Latency (docs/design.md, section 20): while it is on, what is played live has no delay compensation. Phazite's
    // devices that look ahead by more than lowLatencyLimitSeconds let the sound through as it comes and report no latency,
    // and the output's buffer shrinks to chooseLowLatencyBufferSize()'s (player/engine/AudioDevices.h) where it offers one
    // smaller. Turning it off puts the buffer back, unless it was changed meanwhile. Nothing is saved: the setup saved stays
    // the one chosen in the settings. The playing session takes it in with its next plan, without stopping.
    bool isLowLatency() const noexcept { return lowLatency; }
    void setLowLatency (bool);

    // The recordable notes played live in the last 30 seconds by the engine's clock (Engine::takePlayed()), oldest first:
    // what Capture and a take make clips of. Message thread.
    const std::deque<engine::Engine::PlayedEvent>& getPlayedEvents();
    void keepPlayedFrom (std::optional<std::int64_t> clock) { keepFrom = clock; } // older ones too, while a take records

    // Where the instruments the songs' samplers name load (player/devices/internal/SamplerInstruments.h), two at a time, for
    // every project: a load nothing holds any more stops between two pieces of what it reads, and those still running as
    // Phazite closes are asked to stop and waited for (a piece each at most).
    BackgroundJobs& getInstrumentLoads() noexcept { return instrumentLoads; }

private:
    AudioIO& audio;
    PluginHost& plugins;
    juce::AudioDeviceManager& devices;
    const int numThreads;
    bool lowLatency = false;
    int bufferBeforeLowLatency = 0, lowLatencyBuffer = 0; // the output's buffer before Low Latency, and the one it chose
    engine::Engine engine;
    engine::FileReader fileReader;
    engine::Engine previews;
    engine::FileReader previewFiles;
    juce::AudioBuffer<float> previewBlock; // the audio thread's, made as the engines are prepared
    void prepareEngines (double sampleRate, int maximumBlockSize);
    std::vector<PlaybackSession*> sessions;
    std::atomic<bool> running { false }; // a device calls the engine from its own thread
    std::atomic<bool> waitingForAudioThread { false };
    int renderWaitMilliseconds = 5000;
    bool letGoOfPlans (int waitMilliseconds = 500);
    void forgetPlayed();

    std::atomic<int> numInputs { 0 }, inputLatency { 0 }, outputLatency { 0 }, deviceStarts { 0 };
    std::vector<int> openInputs;                                       // each open input's channel, as the device hands them
    std::array<const float*, engine::Engine::maximumInputs> inputs {}; // the audio thread's: by their channels
    std::deque<engine::Engine::PlayedEvent> played;
    std::optional<std::int64_t> keepFrom;
    std::vector<engine::Engine::PlayedEvent> taking;
    void timerCallback() override;

    void audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs, int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void setIdle (bool); // both engines (engine::Engine::setIdle())

    BackgroundJobs instrumentLoads { "Phazite instrument loads", 2, juce::Thread::Priority::normal };

    JUCE_DECLARE_WEAK_REFERENCEABLE (PlaybackHost)
    JUCE_DECLARE_NON_COPYABLE (PlaybackHost)
};

// How far a device may look ahead while Low Latency is on, in seconds.
inline constexpr double lowLatencyLimitSeconds = 0.001;

} // namespace phazite
