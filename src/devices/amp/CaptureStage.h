// SPDX-License-Identifier: AGPL-3.0-or-later
// The Amp's capture as it plays (Amp.h): what comes in, both sides as one, through the capture's model (Capture.h) at the
// engine's rate (RateMatch.h); or as it is, where the Amp holds no capture.
//
// Its models are made off the audio thread and handed to it whole, as the Reverb's responses are
// (reverb/ImpulseSpace.h):
// - setCapture() only says what to play. The message thread, as it frees what the audio thread let go of (releaseUnused(),
//   30 times a second), wakes a thread of the stage's own, started the first time, which makes the model and hands it over.
//   The audio thread takes it as a block begins, fades out what plays, and fades in with the new one, 10 ms each: two
//   networks crossfaded would cost twice as much, just as the processor is making a third.
// - A model can't be made to forget what it heard without allocating. So one more is kept ready of the capture that plays,
//   which reset() puts in the place of one that has heard anything, and the thread makes another. A second reset before
//   that is ready (some milliseconds) leaves the model as it is, with a few tenths of a second of what it heard before.
// - A render (ProcessContext::isRendering) makes what it plays itself, on its own thread, as it starts, so that it plays the
//   same every time.
// - Until the first model of a capture is ready, live, it plays silence rather than the guitar without its amp.
//
// A capture at another rate than the engine's is behind it (getLatencySamples()), and what an engine plays on the other
// tracks is delayed to match as the device is prepared. So a capture that would be behind by another time than the stage was
// prepared with isn't taken: what played goes on until the device is made anew, which the model does as it sees the latency
// change (player/playback/internal/SongPlayer.h), and which then plays the new one.
#pragma once

#include "Capture.h"
#include "RateMatch.h"

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace phazite::devices::amp
{
class CaptureStage
{
public:
    static constexpr double fadeSeconds = 0.01; // out of one capture, and into the next

    CaptureStage();
    ~CaptureStage();

    CaptureStage (const CaptureStage&) = delete;
    CaptureStage& operator= (const CaptureStage&) = delete;

    // Message thread: the capture it plays (nullptr for none), and the one it holds.
    void setCapture (std::shared_ptr<const Capture>);
    std::shared_ptr<const Capture> getCapture() const { return shown; }

    // Any thread: a number that changes each time a capture is set, so that a display asks for it only then.
    std::uint32_t getCaptureNumber() const noexcept { return currentNumber.load(); }

    // Message thread, regularly: frees what the audio thread let go of, and has what it wants made.
    void releaseUnused();

    // Not while it plays: for a rate. What it played is let go of. Allocates.
    void prepare (double sampleRate);

    // How far it is behind, in samples, as it was prepared; and as the capture it holds now would have it at that rate
    // (message thread).
    int getLatencySamples() const noexcept { return latency; }
    int getWantedLatency() const;

    // Audio thread: silence in what it heard. Real-time safe.
    void reset() noexcept;

    // Audio thread: so many samples of one or two channels, in place. Real-time safe live; a render makes its model.
    void process (float* const* channels, int numChannels, int numSamples, bool rendering) noexcept;

    // For tests: the models made since it was made, those it holds (made and not yet freed), whether one waits for the audio
    // thread to take it, and whether everything it has been asked for is made and taken: it plays the capture it holds, or
    // fades to it, with another model of it ready once it has heard anything.
    int getModelsMade() const noexcept { return modelsMade.load(); }
    std::size_t getModelsHeld() const;
    bool hasPending() const noexcept { return pending.load() != nullptr; }
    bool isSettled() const;

private:
    // What plays one stretch of sound without a reset: a model, or nothing, which passes the sound as it is.
    struct Voice
    {
        std::unique_ptr<RateMatch> player {};
        std::uint32_t number = 0; // the capture's
        bool hasHeard = false;    // the audio thread's
    };

    class Worker;

    // Shared by the message thread, the worker and a render, under the lock; never the live audio thread's.
    mutable std::mutex lock;
    std::shared_ptr<const Capture> capture;
    std::uint32_t number = 1; // counts the captures set
    double sampleRate = 0.0;
    std::uint32_t generation = 0; // counts prepare()s: what a worker made for one before is thrown away
    std::vector<std::unique_ptr<Voice>> owned;
    std::uint32_t madeNumber = 0, answeredAsks = 0; // what was made last, and how many of the audio thread's asks that met
    std::unique_ptr<Worker> worker;

    std::shared_ptr<const Capture> shown; // the capture again, the message thread's alone, so that it waits for no render

    // Between the threads.
    std::atomic<Voice*> pending { nullptr };
    std::atomic<std::uint32_t> currentNumber { 1 }; // number, for the audio thread
    std::atomic<std::uint32_t> asks { 0 };          // how often the audio thread found itself with no model ready
    std::atomic<int> modelsMade { 0 };
    static constexpr int dropSlots = 32;
    juce::AbstractFifo dropFifo { dropSlots };
    std::array<const Voice*, dropSlots> dropped {};

    // The audio thread's, but while it is prepared.
    int latency = 0;
    Voice* played = nullptr;
    Voice* next = nullptr; // the same capture's, unheard, for a reset; or another's, to change to
    float level = 1.0f, levelStep = 0.001f;
    bool hasAsked = false;  // for a model, and it hasn't come yet
    bool isUnfresh = false; // reset with no model ready
    bool hasWaited = false; // played silence for want of its first model, which then fades in
    std::array<double, maxModelFrames> monoIn {}, monoOut {};

    bool isNeededLocked() const;
    void freeDroppedLocked();
    static std::unique_ptr<Voice> make (const Capture*, std::uint32_t captureNumber, double rate);
    void buildWanted(); // the worker's
    void makeNow();     // a render's
    void take() noexcept;
    void drop (const Voice*) noexcept;
    void swap() noexcept;
    void play (float* const* channels, int numChannels, int from, int length) noexcept;
};
} // namespace phazite::devices::amp
