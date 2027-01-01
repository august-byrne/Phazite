// SPDX-License-Identifier: AGPL-3.0-or-later
// The Reverb's Impulse space (Reverb.h): what comes in played through a response (ImpulseResponse.h), a sound file's or a
// shape's, by a convolution at no latency (dsp/StagedConvolution.h).
//
// Its responses are made off the audio thread and handed to it whole:
// - prepare() makes the convolution where the values before it ask for the Impulse space (Reverb::takeValuesBeforePrepare()),
//   and no response: its sound comes after it (the player loads it once the device is prepared). A reverb that never plays an
//   Impulse holds none of its memory (about 10 MB at 48 kHz); nor does one that plays a Sound it hasn't got.
// - Live, the audio thread says what it wants (its Source, Decay and Size, in steps too fine to hear: getKey()), and the
//   message thread, as it frees what the audio thread let go of (releaseUnused(), 30 times a second), wakes a thread of the
//   space's own, started the first time, which makes the convolution if there is none yet and the response, and hands them
//   over; a response made while another waits to be taken replaces it (the last value wins); a build the space's end or a
//   new prepare() made unwanted gives up between two parts of its work. The audio thread takes a
//   response as a block begins, unless it is still gliding to the one before: the convolution glides to it, crossfading
//   over glideSeconds once each of its stages has it (StagedConvolution::glideTo()). What it lets go of it names in a queue
//   the message thread frees from.
// - A render (ProcessContext::isRendering) makes what it wants itself, on its own thread: as it starts, and where the
//   largest partitions' lines fall (at each, if what it wants has changed and nothing glides), so that what it plays is the
//   same whatever its blocks, and every time. (A render waits for what it plays; it isn't held to real time.)
//
// A new sound (setSound()) is taken in once for the rate (ImpulseResponse.h, takeIn()), and kept for the responses made
// from it until another sound or another rate.
#pragma once

#include "devices/dsp/StagedConvolution.h"
#include "devices/reverb/ImpulseResponse.h"

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace phazite::devices
{
class ImpulseSpace
{
public:
    // What a response is made of.
    struct Recipe
    {
        impulse::Source source = impulse::Source::sound;
        float decay = 2.0f; // in seconds
        float size = 0.5f;  // from 0 to 1; for a sound only
    };

    // A recipe in steps too fine to hear (the Decay's 1 % apart, the Size's half a percent), as one number, never 0; and the
    // recipe it stands for.
    static std::uint64_t getKey (const Recipe&) noexcept;
    static Recipe fromKey (std::uint64_t) noexcept;

    static constexpr double glideSeconds = 0.02; // the crossfade from one response to the next

    // For responses up to so many seconds, which its convolution's memory follows: the Reverb's longest, or a cabinet's, which
    // are far shorter (amp/Amp.h). A recipe's Decay asks for no longer one.
    explicit ImpulseSpace (double longestResponseSeconds = impulse::longestSeconds);
    ~ImpulseSpace();

    // Message thread: the sound the Sound source plays (nullptr for none, and it plays silence), and the sound it holds
    // (without a lock: what a render's thread holds doesn't hold it up).
    void setSound (std::shared_ptr<const impulse::Sound>);
    std::shared_ptr<const impulse::Sound> getSound() const;

    // Any thread: a number that changes each time a sound is set, so that a display asks for the sound only then.
    std::uint32_t getSoundNumber() const noexcept { return currentSound.load(); }

    // Message thread, regularly: frees what the audio thread let go of, and makes what it wants if that is new.
    void releaseUnused();

    // Not while it plays: for a rate, and whether the values before it want the Impulse space (its convolution made now).
    // What it played is let go of. Allocates.
    void prepare (double sampleRate, bool wanted);

    // Audio thread: silence in what it heard, the responses kept. Real-time safe.
    void reset() noexcept;

    // Audio thread: so many samples of one or two sides through the response, in to out (they may be the same), with what
    // it wants. Real-time safe live; a render makes its responses as it goes (above).
    void process (const float* const* in, float* const* out, int numChannels, int length, const Recipe&, bool rendering) noexcept;

    // Audio thread: it plays another space, and wants no response made. Real-time safe.
    void leave() noexcept;

    // Any thread: how long the responses it plays are, in seconds (the longer, while it glides).
    double getSeconds() const noexcept { return (double) seconds.load (std::memory_order_relaxed); }

    // For tests: the responses made since it was made, those it holds (made and not yet freed), whether one waits for the
    // audio thread to take it; whether it has a convolution, whether it glides now, and whether it plays a response for a
    // recipe and the sound it holds (the one it plays, or glides to).
    int getResponsesMade() const noexcept { return responsesMade.load(); }
    std::size_t getResponsesHeld() const;
    bool hasPending() const noexcept { return pending.load() != nullptr; }
    bool hasConvolution() const noexcept { return engine != nullptr; }
    bool isGliding() const noexcept { return engine != nullptr && engine->isGliding(); }
    bool plays (const Recipe&) const noexcept;
    bool hasMade (const Recipe&) const; // whether the response made last is for a recipe and the sound it holds

    // Its thread's build of a response gives up at once, between the parts of its work (a few thousand samples read or made,
    // a partition transformed: impulse::KeepGoing), when the space goes or is prepared again, so that neither waits for
    // it. For tests: the builds given up, and a function its thread calls after each part, with how many parts it has done
    // and whether it should stop now (set before its thread is woken; it may wait for that).
    using BuildWatcher = std::function<void (int partsDone, const std::function<bool()>& shouldStop)>;
    int getBuildsGivenUp() const noexcept { return buildsGivenUp.load(); }
    void watchBuilds (BuildWatcher);

private:
    using Response = dsp::StagedConvolution::Response;

    // A response made, with what it was made for: the recipe's key, and the sound's number (setSound() counts them; 0 for a
    // shape, which takes none).
    struct Built
    {
        std::unique_ptr<Response> response; // none: silence
        std::uint64_t key = 0;
        std::uint32_t sound = 0;
        float seconds = 0.0f;
    };

    class Worker;

    const double longestResponse; // in seconds

    // Shared by the message thread, the worker and a render, under the lock; never the live audio thread's.
    mutable std::mutex lock;
    std::shared_ptr<const impulse::Sound> sound;
    std::shared_ptr<const impulse::Sound> soundShown; // the same, the message thread's alone
    BuildWatcher watcher;
    std::uint32_t soundNumber = 1;
    std::shared_ptr<const impulse::Taps> takenIn; // the sound taken in, at takenInRate, for takenInSound
    std::uint32_t takenInSound = 0;
    double takenInRate = 0.0;
    double sampleRate = 0.0;
    dsp::StagedConvolution::Layout layout;
    std::uint32_t generation = 0; // counts prepare()s: what a worker made for one before is thrown away
    std::unique_ptr<dsp::StagedConvolution> ownedEngine;
    std::vector<std::unique_ptr<Built>> owned; // every response made and not yet freed
    std::uint64_t madeKey = 0;                 // what was made last: what it wants once it is taken
    std::uint32_t madeSound = 0;
    std::uint32_t madeGeneration = 0;
    std::unique_ptr<Worker> worker;

    // Between the threads.
    std::atomic<dsp::StagedConvolution*> givenEngine { nullptr };
    std::atomic<Built*> pending { nullptr };
    std::atomic<std::uint64_t> wantedKey { 0 };
    std::atomic<std::uint32_t> currentSound { 1 }; // soundNumber, for the audio thread
    std::atomic<float> seconds { 0.0f };
    std::atomic<int> responsesMade { 0 }, buildsGivenUp { 0 };
    std::atomic<std::uint32_t> generationNow { 0 }; // generation, for the worker's build to see without the lock
    static constexpr int dropSlots = 32;
    juce::AbstractFifo dropFifo { dropSlots };
    std::array<const Built*, dropSlots> dropped {};

    // The audio thread's.
    dsp::StagedConvolution* engine = nullptr;
    const Built* played = nullptr;
    const Built* next = nullptr;
    int glideSamples = 1;

    // What a recipe makes, for a sound taken in (or none) at a rate, for a layout; nullptr if given up. Allocates; any thread.
    static std::unique_ptr<Built> make (std::uint64_t key, std::uint32_t soundNumber, const impulse::Taps* takenIn, double rate,
                                        const dsp::StagedConvolution::Layout&, const impulse::KeepGoing& = {});

    // Under the lock: the sound taken in at the rate, taken in now if it isn't yet (allocates); none for no sound.
    std::shared_ptr<const impulse::Taps> takeInLocked();
    void freeDroppedLocked();
    std::uint32_t getSoundFor (std::uint64_t key) const noexcept;

    void buildWanted(); // the worker's
    void give (const Built*) noexcept;
    void drop (const Built*) noexcept;
    void settle() noexcept;
    void makeNow (std::uint64_t key, std::uint32_t soundWanted);
    void run (const float* const* in, float* const* out, int numChannels, int from, int length) noexcept;
};
} // namespace phazite::devices
