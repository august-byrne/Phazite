// SPDX-License-Identifier: AGPL-3.0-or-later
// Instruments for the sampler's Instrument mode (devices/sampler/SamplerInstrument.h) in tests: recordings made of a function
// of their samples, held in memory; a source that counts what is asked of it and can refuse to give; one that gives its
// samples in pieces and refuses what lies outside a stretch; an instrument with a little of everything an instrument has,
// which the conformance suite, the real-time audit and the benchmark play; and Phazite's own instruments, as the presets
// name them.
#pragma once

#include "devices/core/SampleSource.h"
#include "devices/sampler/MeasuredInstrument.h"
#include "devices/sampler/SamplerInstrument.h"
#include "model/devices/MeasuredInstrumentFile.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/internal/InstrumentPaths.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace phazite::test
{
using InstrumentRegion = devices::SamplerInstrument::Region;

// One of Phazite's own instruments (resources/instruments) by the name a sampler's SOUNDS hold ("pack:Phazite/Nylon
// Guitar.phaziteinstrument"), made once in a test program; none for any other name.
inline std::shared_ptr<const devices::SamplerInstrument> getOwnInstrument (const juce::String& path)
{
    static std::map<juce::String, std::shared_ptr<const devices::SamplerInstrument>> made;

    if (! isOwnInstrumentPath (path))
        return nullptr;

    auto& instrument = made[path];

    if (instrument == nullptr)
        if (const auto measured = readMeasuredInstrument (readInstrumentPath (path, {}).loadFileAsString().toStdString()))
            instrument = devices::makeInstrument (*measured);

    return instrument;
}

// How many octaves up, in semitones, brings a note to where one of Phazite's own instruments was measured: a glockenspiel
// begins at G5, and notes far under it are all its lowest bar's. 0 for any other sound.
inline int getOctavesToRange (const juce::String& path, int note)
{
    const auto instrument = getOwnInstrument (path);

    if (instrument == nullptr)
        return 0;

    auto lowest = 127, shift = 0;

    for (const auto& region : instrument->getRegions())
        lowest = std::min (lowest, region.rootKey);

    while (note + shift < lowest - 6)
        shift += 12;

    return shift;
}

// A recording of so many channels and samples at a rate, each sample what the function gives for its channel and place.
inline std::shared_ptr<devices::SamplesInMemory> makeRecording (int numChannels, int length, double rate,
                                                                const std::function<float (int channel, int sample)>& at)
{
    juce::AudioBuffer<float> samples (numChannels, length);

    for (int channel = 0; channel < numChannels; ++channel)
        for (int i = 0; i < length; ++i)
            samples.setSample (channel, i, at (channel, i));

    return std::make_shared<devices::SamplesInMemory> (std::move (samples), rate);
}

// A sine of a frequency, the same on every channel, so many seconds long.
inline std::shared_ptr<devices::SamplesInMemory> makeSineRecording (double frequency, double seconds, double rate, int numChannels = 1,
                                                                    float level = 0.5f)
{
    const auto step = juce::MathConstants<double>::twoPi * frequency / rate;
    return makeRecording (numChannels, (int) std::lround (seconds * rate), rate,
                          [=] (int, int i) { return level * (float) std::sin (step * i); });
}

// A source that hands over another's samples, counting what is asked of it, and gives nothing (nullptr) while it refuses:
// a file read too late.
class CountingSource final : public devices::SampleSource
{
public:
    explicit CountingSource (std::shared_ptr<devices::SampleSource> givenInner)
        : inner (std::move (givenInner))
    {
    }

    int getNumChannels() const noexcept override { return inner->getNumChannels(); }
    double getSampleRate() const noexcept override { return inner->getSampleRate(); }
    std::int64_t getLength() const noexcept override { return inner->getLength(); }

    const float* getSamples (int channel, std::int64_t start, int& numSamples) noexcept override
    {
        ++reads;
        return refusing.load() ? nullptr : inner->getSamples (channel, start, numSamples);
    }

    void beginReading (std::int64_t) noexcept override { ++begun; }
    void endReading() noexcept override { ++ended; }

    std::atomic<bool> refusing { false };
    std::atomic<int> reads { 0 }, begun { 0 }, ended { 0 };

private:
    std::shared_ptr<devices::SampleSource> inner;
};

// A source that hands over another's samples a run of at most so many at a time (a file read in pieces), and refuses what
// lies outside a stretch of them, [from, to): asked to begin before it or to run past its end, it gives nothing (nullptr) and
// counts it.
class PiecesSource final : public devices::SampleSource
{
public:
    PiecesSource (std::shared_ptr<devices::SampleSource> givenInner, int givenMost, std::int64_t givenFrom = 0,
                  std::int64_t givenTo = std::numeric_limits<std::int64_t>::max())
        : inner (std::move (givenInner)),
          most (givenMost),
          from (givenFrom),
          to (givenTo)
    {
    }

    int getNumChannels() const noexcept override { return inner->getNumChannels(); }
    double getSampleRate() const noexcept override { return inner->getSampleRate(); }
    std::int64_t getLength() const noexcept override { return inner->getLength(); }

    const float* getSamples (int channel, std::int64_t start, int& numSamples) noexcept override
    {
        if (start < from || start >= to || numSamples > to - start)
        {
            ++refused;
            return nullptr;
        }

        auto given = std::min (numSamples, most);
        const auto* samples = inner->getSamples (channel, start, given);

        if (samples != nullptr)
            numSamples = given;

        return samples;
    }

    std::atomic<int> refused { 0 };

private:
    std::shared_ptr<devices::SampleSource> inner;
    int most;
    std::int64_t from, to;
};

// An instrument of one recording on every key and velocity, as the region says (its source set to it).
inline std::shared_ptr<const devices::SamplerInstrument> makeInstrument (std::shared_ptr<devices::SampleSource> source,
                                                                         InstrumentRegion region = {})
{
    region.source = 0;
    return devices::SamplerInstrument::make ({ std::move (source) }, { region });
}

// An instrument with a little of everything: a mono recording at 44.1 kHz on the lower keys, looped as it sounds, in two
// velocity layers; a stereo one at 48 kHz on the upper keys, looped while held, two of them in turn (round robin); and a
// short release sound on every key, quieter the longer its key was held. Each a few tones, nothing constant under them, and
// each with an envelope of its own.
inline std::shared_ptr<const devices::SamplerInstrument> makeTestInstrument()
{
    const auto tones = [] (double rate, double frequency, double seconds, int numChannels, float decay)
    {
        const auto step = juce::MathConstants<double>::twoPi * frequency / rate;
        return makeRecording (numChannels, (int) std::lround (seconds * rate), rate,
                              [=] (int channel, int i)
                              {
                                  const auto t = step * i;
                                  const auto shape =
                                      (float) (0.4 * std::sin (t) + 0.15 * std::sin (2.0 * t + channel) + 0.08 * std::sin (3.0 * t));
                                  return shape * std::exp (-decay * (float) i / (float) rate);
                              });
    };

    std::vector<std::shared_ptr<devices::SampleSource>> sources {
        tones (44100.0, 220.0, 1.0, 1, 0.5f), tones (44100.0, 220.0, 1.0, 1, 0.2f), tones (48000.0, 523.25, 0.8, 2, 0.3f),
        tones (48000.0, 523.25, 0.8, 2, 0.4f), tones (48000.0, 1500.0, 0.15, 1, 30.0f)
    };

    using Loop = devices::SamplerInstrument::Loop;
    std::vector<InstrumentRegion> regions;

    for (int layer = 0; layer < 2; ++layer)
    {
        InstrumentRegion low;
        low.source = layer;
        low.lowKey = 0;
        low.highKey = 63;
        low.lowVelocity = layer == 0 ? 1 : 81;
        low.highVelocity = layer == 0 ? 80 : 127;
        low.rootKey = 57;
        low.loop = Loop::continuous;
        low.loopStart = 4410;
        low.loopEnd = 3 * 4410; // a fifth of a second: 44 whole periods of 220 Hz
        low.attack = 0.002f;
        low.decay = 0.3f;
        low.sustain = 0.6f;
        low.release = 0.25f;
        low.volume = layer == 0 ? -3.0f : 0.0f;
        regions.push_back (low);
    }

    for (int turn = 0; turn < 2; ++turn)
    {
        InstrumentRegion high;
        high.source = 2 + turn;
        high.lowKey = 64;
        high.highKey = 127;
        high.rootKey = 72;
        high.loop = Loop::whileHeld;
        high.loopStart = 9600;
        high.loopEnd = 9600 + 4800;
        high.sequenceLength = 2;
        high.sequencePosition = turn + 1;
        high.release = 0.1f;
        high.pan = turn == 0 ? -0.3f : 0.3f;
        regions.push_back (high);
    }

    InstrumentRegion release;
    release.source = 4;
    release.trigger = devices::SamplerInstrument::Trigger::keyUp;
    release.rootKey = 60;
    release.keyTracking = 0.0f;
    release.decayPerSecond = 6.0f;
    release.volume = -12.0f;
    release.release = 0.05f;
    regions.push_back (release);

    return devices::SamplerInstrument::make (std::move (sources), std::move (regions));
}
} // namespace phazite::test
