// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's own engine playing the open project as the app plays it (player/playback/),
// driven by a test a block at a time, as an audio device would drive it, but not in real time: what it plays is the same
// every time. For as long as it lasts, the app's engine plays on a device with two inputs: at 48 kHz in blocks of 256
// samples, or at a rate and in blocks of its own (a condition's, PlaybackConditions.h).
#pragma once

#include "PlaybackConditions.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "engine/audio/FileReader.h"
#include "engine/audio/RecordingFile.h"
#include "player/engine/EngineContext.h"
#include "player/engine/internal/EngineContext.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/plugins/internal/SandboxedProcessor.h"
#include "sandbox/client/Helper.h"

#include <cmath>
#include <memory>
#include <vector>

namespace phazite::test
{
class EnginePlayback
{
public:
    // The device's rate and block size unless others are given, and once it has gone.
    static constexpr double sampleRate = 48000.0;
    static constexpr int blockSize = 256;

    // What comes into the device's two inputs: silence; what it played a block before, as a cable from an audio
    // interface's outputs to its inputs would bring it back (for recording audio), which the device reports as its
    // inputs' delay; or a tone, 440 Hz at -12 dBFS.
    enum class Input
    {
        silence,
        loopback,
        tone
    };

    // How its blocks keep time: as an audio device's do, a plug-in's block in its helper silent once its deadline passes (for
    // what a late or hanging plug-in does); or as a render's, each waiting for what it plays, so that what plug-ins in helpers
    // play is the same however busy the machine is (known bug 7 until 2026-11-06: a block late under load lowered a level),
    // the first of them once the helpers have taken what was sent to them before (waitForHelpers()).
    enum class Timing
    {
        realTime,
        asRender
    };

    explicit EnginePlayback (Input in = Input::silence, Timing timing = Timing::realTime, double deviceRate = sampleRate,
                             int deviceBlock = blockSize)
        : input (in),
          rate (deviceRate),
          block (deviceBlock)
    {
        auto& host = getPlaybackHost (getEngineContext());
        host.prepare (rate, block, 2, input == Input::loopback ? block : 0);
        setTiming (timing);
        previous.clear();
        nextInput();
    }

    // On a device at a condition's rate, in its blocks.
    explicit EnginePlayback (const PlaybackCondition& condition, Input in = Input::silence, Timing timing = Timing::realTime)
        : EnginePlayback (in, timing, condition.getSampleRate(), condition.blockSize)
    {
    }

    // How its blocks keep time from now on: real time for what a late or hanging plug-in does, as a render's for the levels
    // around it.
    static void setTiming (Timing timing)
    {
        playsAsRender = timing == Timing::asRender;
        getPlaybackHost (getEngineContext()).getEngine().setPlayingAsRender (playsAsRender);
    }

    double getSampleRate() const noexcept { return rate; }
    int getBlockSize() const noexcept { return block; }

    // Whether each block waits for the reading thread to catch up with the instruments' recordings read from disk as they
    // play (playSamples()): false for what a disk too slow does, true again after.
    static inline bool letRecordingsCatchUp = true;

    // Stopped, keeping to real time, and on a device without inputs again.
    ~EnginePlayback()
    {
        auto& host = getPlaybackHost (getEngineContext());
        host.getEngine().stop();
        setTiming (Timing::realTime);
        host.prepare (sampleRate, blockSize);
    }

    // Plays so many seconds of what the engine plays, the song's changes given to it first (dispatchPendingMessages()).
    juce::AudioBuffer<float> play (double seconds) { return playSamples ((int) std::lround (seconds * rate)); }

    // The same, for so many samples: in the device's blocks, and a shorter one last if they don't fill them.
    juce::AudioBuffer<float> playSamples (int numSamples)
    {
        dispatchPendingMessages();

        if (playsAsRender)
            waitForHelpers();

        auto& engine = getPlaybackHost (getEngineContext()).getEngine();
        juce::AudioBuffer<float> audio (2, numSamples);

        for (int done = 0; done < numSamples; done += block)
        {
            // Played faster than real time, the instruments' recordings read from disk as they play (engine/audio/
            // RecordingFile.h) are caught up with before each block, as the reading thread keeps up in real time.
            if (letRecordingsCatchUp && engine::RecordingFile::countReading() > 0)
                getPlaybackHost (getEngineContext()).getFileReader().waitUntilCaughtUp();

            const auto length = std::min (block, numSamples - done);
            const float* inputs[] = { previous.getReadPointer (0), previous.getReadPointer (1) };
            float* channels[] = { audio.getWritePointer (0, done), audio.getWritePointer (1, done) };
            engine.process (inputs, 2, channels, 2, length);

            if (input == Input::loopback)
                for (int channel = 0; channel < 2; ++channel)
                    previous.copyFrom (channel, 0, audio, channel, done, length);

            nextInput();
        }

        return audio;
    }

    // Waits until the audio files the engine's plan plays have been read (its audio clips', and a version's bounce compared
    // with the song: a short file whole, a longer one's start), the song's changes given to it first. Live, the engine's
    // reading thread reads them ahead of the audio thread (engine/audio/AudioFile.h), and played faster than real time, what
    // isn't read yet would sound as silence.
    static void waitForFiles()
    {
        dispatchPendingMessages();
        const auto isRead = [] (const std::shared_ptr<engine::AudioFile>& file)
        {
            if (file == nullptr)
                return true;

            const auto whole = (double) file->getLength() <= engine::AudioFile::shortSeconds * file->getSampleRate();
            const auto end = whole ? file->getLength() : std::min<std::int64_t> (file->getLength(), engine::AudioFile::chunkSamples);

            for (std::int64_t at = 0; at < end; at += engine::AudioFile::chunkSamples)
                if (auto count = 1; file->getSamples (0, at, count) == nullptr)
                    return false;

            return true;
        };

        REQUIRE (dispatchMessagesUntil (
            [&isRead]
            {
                const auto* plan = getPlaybackHost (getEngineContext()).getEngine().getPlan();

                if (plan == nullptr)
                    return false;

                for (const auto& strip : plan->strips)
                    for (const auto& region : strip.audio)
                        if (! isRead (region.file))
                            return false;

                return ! plan->comparison.has_value() || isRead (plan->comparison->bounce.file);
            }));
    }

private:
    static inline bool playsAsRender = false;
    const Input input;
    const double rate;
    const int block;
    juce::AudioBuffer<float> previous { 2, block }; // what comes in
    std::int64_t toneSample = 0;

    // Waits until the helpers of the plug-ins the engine's plan plays have taken what was sent to them before: a value set by
    // hand, or a program, goes to a plug-in on its helper's pipe, beside its blocks, and in real time it has it within a block
    // or two; played faster than that, a whole part came before it. A helper takes its pipe's messages in turn, so its answer
    // to one sent now comes after them (at once from one that has gone); its message thread must not be held up meanwhile.
    static void waitForHelpers()
    {
        const auto* plan = getPlaybackHost (getEngineContext()).getEngine().getPlan();

        if (plan == nullptr)
            return;

        std::vector<std::shared_ptr<sandbox::Helper::Reply>> answers;

        for (const auto& strip : plan->strips)
            for (const auto& device : strip.devices)
                if (const auto* plugin = dynamic_cast<const SandboxedProcessor*> (&device.node->getRunner().getProcessor()))
                    answers.push_back (
                        plugin->getInstance().getRemote().getHelper().send (sandbox::messages::Heartbeat {}, false).getPending());

        for (const auto& answer : answers)
            REQUIRE (answer->wait (hangTimeout));
    }

    // The tone's next block.
    void nextInput()
    {
        if (input == Input::tone)
            for (int i = 0; i < block; ++i, ++toneSample)
                for (int channel = 0; channel < 2; ++channel)
                    previous.setSample (channel, i,
                                        0.25f * (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * (double) toneSample / rate));
    }

    EnginePlayback (const EnginePlayback&) = delete;
    EnginePlayback& operator= (const EnginePlayback&) = delete;
};
} // namespace phazite::test
