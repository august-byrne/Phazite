// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MeasuredInstrument.h"
#include "devices/dsp/Math.h"
#include "devices/dsp/Random.h"
#include "devices/dsp/SpectralLoop.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <utility>

namespace phazite::devices
{
namespace
{
    using Vector = juce::FloatVectorOperations;

    // The rates a note may be made at, of which it takes the lowest that holds all of it that is heard: a low piano note has
    // nothing past 6 kHz, and would take three times the memory at 48 kHz. What reads it (dsp::PolyphaseReader) passes two
    // fifths of its rate whole, and what lies past that, this far under the notes' loudness, isn't missed.
    constexpr std::array rates { 16000.0, 24000.0, 48000.0 };
    constexpr double shareHeld = 0.4;
    constexpr float missed = -55.0f; // decibels

    constexpr int blockSize = 32;        // samples, within which a level moves in a straight line: at most 2 ms
    constexpr float quietest = -60.0f;   // decibels under the notes' loudness, where a note ends
    constexpr double longest = 10.0;     // seconds, and over the last of them a note that still rings fades out
    constexpr double longFade = 3.0;     // seconds
    constexpr double shortFade = 0.01;   // seconds, at any other note's end
    constexpr double slowestFall = -4.0; // decibels a second, past the last level measured
    constexpr double rise = 0.0015;      // seconds in which a string or a bar begins to sound
    constexpr float headroom = -9.0f;    // decibels: a note's partials meet about so far over their loudness together
    constexpr int noiseOrder = 16;       // the noise's loops: 2^16 samples, 1.4 s at 48 kHz

    // A level measured at a few times, asked at times that rise: a straight line in decibels from one to the next, and
    // past the last on as it fell over the last three.
    class Level
    {
    public:
        Level (std::span<const float> t, std::span<const float> l)
            : times (t),
              levels (l),
              fall (l.size() < 4 ? slowestFall
                                 : std::min (slowestFall, (double) (l.back() - l[l.size() - 4]) / (t.back() - t[t.size() - 4])))
        {
        }

        double at (double seconds) noexcept
        {
            while (next < times.size() && times[next] <= seconds)
                ++next;

            if (next >= times.size())
                return levels.back() + fall * (seconds - times.back());

            const auto along = (seconds - times[next - 1]) / (times[next] - times[next - 1]);
            return levels[next - 1] + along * (levels[next] - levels[next - 1]);
        }

        // When it is under a level for good, in seconds.
        double getEnd (double under) const noexcept
        {
            for (auto i = levels.size(); i-- > 0;)
                if (levels[i] > under)
                    return i + 1 < levels.size() ? times[i + 1] : times[i] + (under - levels[i]) / fall;

            return 0.0;
        }

    private:
        std::span<const float> times, levels;
        double fall;
        size_t next = 1;
    };

    int toSamples (double seconds, double rate) noexcept
    {
        return (int) std::lround (seconds * rate);
    }
    float toGain (double decibels) noexcept
    {
        return dsp::decibelsToGain ((float) decibels);
    }

    // A partial added to a note: its wave over a block is the same wave turned to where the block starts, so that each
    // block adds four tables at gains of its own (the wave's two parts, and each rising from 0 to 1 for a level on the move).
    void addPartial (std::span<float> note, double rate, double frequency, double phase, Level level)
    {
        std::array<std::array<float, blockSize>, 4> tables;
        const auto step = juce::MathConstants<double>::twoPi * frequency / rate;

        for (int i = 0; i < blockSize; ++i)
        {
            const auto along = (float) i / (float) blockSize;
            tables[0][(size_t) i] = (float) std::cos (step * i);
            tables[1][(size_t) i] = (float) -std::sin (step * i);
            tables[2][(size_t) i] = along * tables[0][(size_t) i];
            tables[3][(size_t) i] = along * tables[1][(size_t) i];
        }

        const auto turn = std::polar (1.0, step * blockSize);
        auto wave = std::polar (1.0, phase);
        auto gain = toGain (level.at (0.0));

        for (size_t start = 0; start < note.size(); start += blockSize)
        {
            const auto count = std::min ((size_t) blockSize, note.size() - start);
            const auto next = toGain (level.at ((double) (start + blockSize) / rate));
            const auto cosine = (float) wave.real(), sine = (float) wave.imag();
            const std::array gains { gain * cosine, gain * sine, (next - gain) * cosine, (next - gain) * sine };

            for (size_t i = 0; i < tables.size(); ++i)
                Vector::addWithMultiply (note.data() + start, tables[i].data(), gains[i], count);

            wave *= turn;
            gain = next;
        }
    }

    // A band of noise, as a loop at an RMS of 1 with its first block again after its end, so that a block read from anywhere in
    // it is in one piece: every frequency between the band's edges, and 12 dB an octave less past them.
    std::vector<float> makeNoise (double low, double high, double rate, std::uint32_t seed)
    {
        std::vector<float> power ((size_t) 1 << (noiseOrder - 1), 0.0f);
        const auto width = high - low, centre = low * high;

        for (size_t bin = 1; bin < power.size(); ++bin)
        {
            const auto frequency = (double) bin * rate / (double) (2 * power.size());
            const auto away = (frequency * frequency - centre) / (frequency * width);
            power[bin] = (float) (1.0 / (1.0 + away * away * away * away));
        }

        auto loop = dsp::makeLoopOfPower (power, seed);
        const auto length = loop.size();
        loop.resize (length + blockSize);
        std::copy_n (loop.begin(), blockSize, loop.begin() + (std::ptrdiff_t) length);
        return loop;
    }

    void addNoise (std::span<float> note, double rate, const std::vector<float>& loop, size_t from, Level level)
    {
        std::array<float, blockSize> rising, gains;

        for (int i = 0; i < blockSize; ++i)
            rising[(size_t) i] = (float) i / (float) blockSize;

        auto gain = toGain (level.at (0.0));

        for (size_t start = 0; start < note.size(); start += blockSize)
        {
            const auto count = std::min ((size_t) blockSize, note.size() - start);
            const auto next = toGain (level.at ((double) (start + blockSize) / rate));
            Vector::fill (gains.data(), gain, blockSize);
            Vector::addWithMultiply (gains.data(), rising.data(), next - gain, blockSize);
            Vector::addWithMultiply (note.data() + start, loop.data() + (from + start) % (loop.size() - blockSize), gains.data(), count);
            gain = next;
        }
    }

    float getHighest (const std::vector<float>& levels)
    {
        return *std::max_element (levels.begin(), levels.end());
    }

    // The lowest rate that holds a note: past two fifths of it lies nothing of the note that is heard.
    double chooseRate (const MeasuredInstrument& instrument, const MeasuredInstrument::Note& note)
    {
        const auto pitch = dsp::noteToFrequency (note.key);

        const auto holds = [&] (double rate)
        {
            for (const auto& partial : note.partials)
                if (partial.ratio * pitch > shareHeld * rate && getHighest (partial.levels) > missed)
                    return false;

            for (size_t band = 0; band < note.noise.size(); ++band)
                if (instrument.noiseEdges[band + 1] > shareHeld * rate && getHighest (note.noise[band]) > missed)
                    return false;

            return true;
        };

        for (const auto rate : rates)
            if (holds (rate))
                return rate;

        return rates.back();
    }

    // How long a note rings, in seconds: until it is quiet, which may be past where it is cut (longest).
    double getRinging (const MeasuredInstrument& instrument, const MeasuredInstrument::Note& note)
    {
        auto seconds = 0.0;

        for (const auto& partial : note.partials)
            seconds = std::max (seconds, Level (instrument.times, partial.levels).getEnd (quietest));

        return seconds;
    }

    int getLength (double ringing, double rate)
    {
        return toSamples (std::clamp (ringing, shortFade, longest), rate);
    }

    // The noise's loops at one rate: one for each band it holds, and none for the bands over them.
    using Noise = std::vector<std::vector<float>>;

    Noise makeNoises (const MeasuredInstrument& instrument, double rate)
    {
        Noise loops;

        for (size_t band = 0; band + 1 < instrument.noiseEdges.size() && instrument.noiseEdges[band + 1] <= shareHeld * rate; ++band)
            loops.push_back (makeNoise (instrument.noiseEdges[band], instrument.noiseEdges[band + 1], rate, (std::uint32_t) band + 1));

        return loops;
    }

    juce::AudioBuffer<float> makeNote (const MeasuredInstrument& instrument, const MeasuredInstrument::Note& note, double rate,
                                       const Noise& noise, std::uint32_t seed)
    {
        const auto pitch = dsp::noteToFrequency (note.key);
        const auto ringing = getRinging (instrument, note);
        const auto length = getLength (ringing, rate);
        juce::AudioBuffer<float> audio (1, length);
        audio.clear();
        const std::span whole (audio.getWritePointer (0), (size_t) length);
        const auto until = [&] (double end) { return whole.first (std::min (whole.size(), (size_t) toSamples (end, rate))); };

        for (const auto& partial : note.partials)
        {
            const Level level (instrument.times, partial.levels);

            if (const auto frequency = partial.ratio * pitch; frequency <= shareHeld * rate)
                addPartial (until (level.getEnd (quietest - 12.0)), rate, frequency, juce::MathConstants<double>::twoPi * partial.phase,
                            level);
        }

        const auto rising = std::min (toSamples (rise, rate), length);

        for (int i = 0; i < rising; ++i)
            whole[(size_t) i] *= 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * (float) i / (float) rising);

        // Each note reads the noise from a place of its own.
        dsp::Random random (seed);

        for (size_t band = 0; band < noise.size(); ++band)
        {
            const Level level (instrument.noiseTimes, note.noise[band]);
            addNoise (until (level.getEnd (quietest - 12.0)), rate, noise[band], random.nextInt() % (1u << noiseOrder), level);
        }

        audio.applyGain (toGain (headroom));
        const auto fade = toSamples (ringing > longest ? longFade : shortFade, rate);
        audio.applyGainRamp (length - fade, fade, 1.0f, 0.0f);
        return audio;
    }
} // namespace

std::int64_t getBytesMade (const MeasuredInstrument& instrument)
{
    std::int64_t samples = 0;

    for (const auto& layer : instrument.layers)
        for (const auto& note : layer.notes)
            samples += getLength (getRinging (instrument, note), chooseRate (instrument, note));

    return samples * (std::int64_t) sizeof (float);
}

std::shared_ptr<const SamplerInstrument> makeInstrument (const MeasuredInstrument& instrument, const std::function<bool()>& stopped)
{
    std::map<double, Noise> noises; // by the rate they are made at, once a note needs them
    std::vector<std::shared_ptr<SampleSource>> sources;
    std::vector<SamplerInstrument::Region> regions;

    for (const auto& layer : instrument.layers)
    {
        for (size_t i = 0; i < layer.notes.size(); ++i)
        {
            if (stopped != nullptr && stopped())
                return nullptr;

            const auto& note = layer.notes[i];
            const auto isFirst = i == 0, isLast = i + 1 == layer.notes.size();
            const auto range = layer.notes.back().key - layer.notes.front().key;
            auto& region = regions.emplace_back();
            region.source = (int) sources.size();
            region.lowKey = isFirst ? 0 : (layer.notes[i - 1].key + note.key) / 2 + 1;
            region.highKey = isLast ? 127 : (note.key + layer.notes[i + 1].key) / 2;
            region.lowVelocity = layer.lowVelocity;
            region.highVelocity = layer.highVelocity;
            region.rootKey = note.key;
            region.release = instrument.release;
            region.pan =
                range > 0 ? instrument.spread * (2.0f * (float) (note.key - layer.notes.front().key) / (float) range - 1.0f) : 0.0f;

            const auto rate = chooseRate (instrument, note);

            if (! noises.contains (rate))
                noises.emplace (rate, makeNoises (instrument, rate));

            sources.push_back (std::make_shared<SamplesInMemory> (
                makeNote (instrument, note, rate, noises[rate], (std::uint32_t) sources.size() + 1), rate));
        }
    }

    return SamplerInstrument::make (std::move (sources), std::move (regions));
}
} // namespace phazite::devices
