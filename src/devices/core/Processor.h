// SPDX-License-Identifier: AGPL-3.0-or-later
// How a device's DSP runs, without any engine: what plays it (Phazite's engine, through its runner:
// src/engine/nodes/DeviceRunner.h) prepares it before playback and hands it each block's audio, notes and parameter
// values.
#pragma once

#include "FallingValue.h"

#include <cmath>
#include <cstdint>
#include <span>
#include <type_traits>

namespace phazite::devices
{
// A note or a controller's change for an instrument, at its sample within the block, on a MIDI channel: from 0 to 15, MIDI's
// channels 1 to 16. Phazite's own instruments take every channel as one (they never read it); a plug-in gets each event on
// its channel.
struct NoteEvent
{
    enum class Type : std::uint8_t
    {
        noteOn,
        noteOff,
        pitchBend,  // value: from -1 to 1
        controller, // number: the controller; value: from 0 to 1
        allNotesOff, // every note on every channel lets go: playback stopped or jumped; when it stopped, those that only just began stop at once
        // A note on that glides in from the note played before it, as FL Studio's portamento notes do (an instrument
        // without glides plays it as a note on); and every sounding note, on every channel, gliding to the pitch number,
        // evenly, over value seconds, as FL Studio's slide notes make them (an instrument without glides ignores it).
        portamentoOn,
        slide,
        // How hard a key is pressed while it is held: one note's (polyphonic aftertouch; number: the note), or every note's
        // on the channel (channel pressure); value: from 0 to 1. An instrument that doesn't use pressure ignores both.
        aftertouch,
        channelPressure,
        programChange // number: the program, from 0 to 127 (value 0); a device without programs ignores it
    };

    NoteEvent() = default;

    constexpr NoteEvent (Type eventType, int eventSample, int eventNumber, float eventValue, int eventChannel = 0) noexcept
        : type (eventType),
          channel ((std::uint8_t) (eventChannel & 15)),
          sample (eventSample),
          number (eventNumber),
          value (eventValue)
    {
    }

    Type type = Type::noteOn;
    std::uint8_t channel = 0; // from 0 to 15
    int sample = 0;           // within the block, from 0
    int number = 0;           // the note, the controller or the program
    float value = 0.0f;       // a note's velocity (from 0 to 1), or the bend's or controller's value
};

static_assert (sizeof (NoteEvent) == 16);

// A parameter's value from a sample of the block on, for a device that takes its blocks whole (DeviceTraits::takesWholeBlocks).
struct ParameterChange
{
    int parameter = 0;  // its index in the device's DeviceInfo
    int sample = 0;     // within the block, from 0
    float value = 0.0f; // in its range
};

// An output of a device's own besides its channels, for a part of what it plays that goes to a mixer channel of its own (a
// drum sampler's pad on a track of its own, as FL Studio's FPC sends a pad to a mixer track): the part, by the device's
// own number for it (a pad's note), and its two channels, from the block's start.
struct PartOutput
{
    int part = -1;
    float* channels[2] {};
};

// One block to process.
struct ProcessContext
{
    // The audio, processed in place: an effect's input, or an instrument's output, cleared before it plays.
    float* const* channels = nullptr;
    int numChannels = 0;
    int numSamples = 0;

    // For an effect whose runner mixes what came in back in with what it plays (its mix, DeviceInfo.h): a copy of what came
    // in, on as many channels, which an effect that turns the phase of its whole sound turns the same, in place, so that the
    // two stay in phase at any mix (Safe Bass's split, whose bands add up to an all-pass: devices/motion/SafeBass.h); one
    // whose filters delay the sound as they turn it delays the copy as much with them (DeviceTraits::delaysDry); most leave
    // it alone. None where nothing mixes it back in.
    float* const* dry = nullptr;

    // A sidechain's audio, for a device that has one and a source feeding it; otherwise none.
    const float* const* sidechain = nullptr;
    int numSidechainChannels = 0;

    // Outputs of their own that some of its parts play into, adding to what is there, rather than into its channels, each
    // from outputOffset (where this block starts in them); none for most devices, which have no parts.
    std::span<const PartOutput> partOutputs {};
    int outputOffset = 0;

    std::span<const NoteEvent> events {}; // in time order
    std::span<const float> parameters {}; // each parameter's value now, in the order and ranges of the device's DeviceInfo

    // For a device that takes its blocks whole: the values of the parameters that automation or modulation moves, each at
    // the block's start and on each control point after where it changes, and each that they move no more at its value
    // again, in time order; nothing for those set by hand alone, which reach it otherwise.
    std::span<const ParameterChange> changes {};

    // Where the song is as the block (or stretch) starts, for rates and sweeps in time with it and for a plug-in's playhead:
    // its tempo there, in beats (quarter notes) a minute; its place, in beats from its start, in bars (2.5 half way through
    // bar 2) and in samples at the device's rate; and its time signature there, with how long its bar is and where the bar
    // the song is in starts, in beats. A rate in bars counts the song's bars (dsp/NoteValues.h).
    double tempo = 120.0, beat = 0.0, bars = 0.0;
    std::int64_t songSample = 0;
    int timeSignatureNumerator = 4, timeSignatureDenominator = 4;
    double barLength = 4.0, barStart = 0.0;

    bool isPlaying = false;   // whether the song is playing (rather than only the computer keyboard)
    bool isRendering = false; // a render, offline, which waits for what it plays rather than keep to real time
};

// What a device says of itself after each block (or stretch) it plays: whether its runner may let it rest, and on what
// terms. Its runner keeps what the last one said and decides from that alone, with what only the runner knows (silence
// coming in and going out, notes held and pedals down, a render, the latency): engine/nodes/DeviceRunner.h. A device asleep
// isn't played, so it can say nothing more until it wakes: what wakes it is sound or a note the runner sees, or what the
// device said here as it fell asleep. A block of no samples calls no process(), so what the runner holds then is what the
// block before said (the engine sends none). A few bytes, trivially copied by value on the audio thread: real-time safe.
struct Played
{
    enum class Rest : std::uint8_t
    {
        onceQuiet, // once what comes in and what it plays have been silent long enough: as long as its tail, at least
        never      // it may sound with nothing coming in (a plug-in's arpeggiator or drone; Age's noise while the song plays)
    };

    Rest rest = Rest::onceQuiet;

    // Once it rests, what wakes it besides sound and a note's start: a change of its values, which the runner then compares
    // block by block, waking it where the device would sound for the new ones (Processor::wakesFor(): the Filter, which a lane
    // can switch to Driven at a Resonance that sings); and the song starting to play (Age, whose noise starts with the song).
    bool wakesWhenValuesChange = false;
    bool wakesAsTheSongPlays = false;

    // How long its sound goes on after what comes in stops, in seconds, with its values as they are now (a reverb's decay, a
    // delay's echoes): the runner waits for so long a silence before it lets it rest (Processor::getTailSeconds()).
    double tailSeconds = 0.0;

    // The runner's silence: no sample louder than this (and every one a number), in and out; and the least of it, in
    // seconds, after which it lets a device rest (and no less than the tail it said, nor twice its latency). Here, so that a
    // device that must know whether it could have rested (Time) knows it by the same rule.
    static constexpr float silence = 1.0e-6f; // -120 dBFS
    static constexpr double restAfterSeconds = 0.25;
};

static_assert (std::is_trivially_copyable_v<Played>);

// What a device without a tail returns that rests once it is quiet, with nothing else to wake it.
inline constexpr Played restsOnceQuiet {};

// What a device returns that may sound with nothing coming in, so is never let rest.
inline constexpr Played neverRests { .rest = Played::Rest::never };

class Processor
{
public:
    virtual ~Processor() = default;

    // Before playback starts, off the audio thread: it may allocate.
    virtual void prepare (double sampleRate, int maximumBlockSize) = 0;

    // Silences what is sounding: voices, tails, delay lines. Real-time safe.
    virtual void reset() = 0;

    // Plays a block (or a stretch of one), and says whether it may rest now (Played). Real-time safe: no allocation, no locks,
    // no waiting, no I/O.
    virtual Played process (const ProcessContext&) = 0;

    // How long the device delays its sound, in samples (a limiter's look-ahead), so that the engine can delay the other
    // tracks to match. Known once prepared.
    virtual int getLatencySamples() const { return 0; }

    // For a device whose latency depends on its values set by hand (the compressor looks ahead only while it ducks): its
    // latency with these values, at the rate it is prepared at; -1 for a device whose latency doesn't. Its engine's model makes
    // the device anew when a value would change it (player/playback/internal/SongPlayer.h), giving it the values before it is
    // prepared, so that getLatencySamples() is known once prepared still. Message thread.
    virtual int getLatencySamplesFor (std::span<const float> /* valuesSetByHand */) const { return -1; }
    virtual void takeValuesBeforePrepare (std::span<const float> /* valuesSetByHand */) {}

    // How long its sound goes on after its input stops, in seconds (a reverb's tail), with its values as they are now, for
    // who asks between blocks: a render, for how long it plays on past the song's end (player/playback/OfflineRender.cpp).
    // Its runner doesn't ask: it takes the tail each block's process() returns (Played::tailSeconds), which a device with a
    // tail gives from this function, so that the two never differ. Any thread: no allocation, no lock.
    virtual double getTailSeconds() const { return 0.0; }

    // Message thread, called regularly by what owns the device (its song's playback session, 30 times a second): what
    // the device was given and the audio thread has since let go of (a sound swapped out, a wavetable) is freed here, so
    // that it doesn't wait for the next thing given. Most devices hold nothing such.
    virtual void releaseUnused() {}

    // Asked only of a device asleep that said, as it fell asleep, that a change of its values wakes it
    // (Played::wakesWhenValuesChange): whether it would sound for these values, from silence. Its runner wakes it for a change
    // only where it says yes, which it says to any unless a device knows better (the Filter: only for values that make it
    // Driven, so that an LFO on a sleeping Clean filter's cutoff doesn't keep it awake on a silent track). Real-time safe.
    virtual bool wakesFor (std::span<const float> /* values */) const noexcept { return true; }

    // For an instrument that starts early (DeviceTraits::startsEarly): takes the block as process() would, and the next
    // process(), of the same block, only takes what it played into its channels. Real-time safe.
    virtual void start (const ProcessContext&) {}

    // Whether something came in other than as a note or sound and waits for its next block, such as a pad its editor
    // played: asked as each block starts, before the device plays it, as what it returned last can't say what came since
    // (a device asleep has returned nothing since it fell asleep): its runner, asleep on silence, wakes for it, and counts it
    // as heard. Real-time safe.
    virtual bool isWaitingToPlay() const noexcept { return false; }

    // Whether it plays something other than its effect now, such as a compressor letting its key be heard: its runner
    // then passes what it plays on whole, whatever its mix. Real-time safe.
    virtual bool overridesMix() const noexcept { return false; }

    // How far it turns the sound down now, in decibels (0 or more), for what shows it besides its editor, such as its slot
    // in the mixer (FallingValue.h: any number of readers); nullptr for a device that doesn't turn the sound down.
    virtual const FallingValue* getGainReduction() const noexcept { return nullptr; }
};

// How fast a gain reduction shown outside a device's editor falls back, as the editors' meters do: 15 dB a second.
inline constexpr float reductionFallPerSecond = 15.0f;

// What an effect takes in as sound: a sample as it is, or silence in place of one that isn't sound, not a number, infinite or
// beyond any level sound has (a plug-in gone wrong, a stray value in a float file). An effect's filters and delay lines would
// keep such a sample, and pass it on, until they are reset (a filter that holds a NaN plays nothing else again), and one squared
// or looked up in a table takes the effect down with it. Real-time safe.
inline constexpr float loudestSound = 1.0e6f; // 120 dB over full scale

inline float soundOf (float sample) noexcept
{
    return std::abs (sample) <= loudestSound ? sample : 0.0f; // false for what isn't a number
}

// The same for a block, in place: its channels and the copy of them for its mix. An effect's first step. Its sidechain isn't
// its own to change: it reads that through soundOf().
inline void silenceWhatIsNotSound (const ProcessContext& block) noexcept
{
    for (float* const* channels : { block.channels, block.dry })
    {
        if (channels == nullptr)
            continue;

        for (int channel = 0; channel < block.numChannels; ++channel)
            for (int i = 0; i < block.numSamples; ++i)
                channels[channel][i] = soundOf (channels[channel][i]);
    }
}
} // namespace phazite::devices
