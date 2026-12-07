// SPDX-License-Identifier: AGPL-3.0-or-later
// The sampler's Instrument mode (src/devices/sampler/Sampler.h, SamplerInstrument.h): an instrument of many recordings, each
// a region on its keys and velocities. Its regions' keys and velocities to their ends, layers, pitch (root, key tracking,
// tune, and the sampler's Transpose, Fine and bend), volume and pan, start and end, each kind of loop, the envelope's stages,
// the velocity's amount, release sounds quieter the longer their key was held, round robin counted on each key, chance the
// same every time, groups that cut each other off, the sustain pedal (down, up, a key struck again under it, regions that
// play only with it down or up, release sounds that wait for it), 64 voices and the 65th, an instrument swapped as it plays
// with no click and no read after its fade, no instrument, a source that hasn't its samples at hand, recordings at other
// rates in tune, mono and stereo recordings, what of the sampler's own controls applies, and what make() keeps.
//
// And how cleanly it reads between samples: a pure tone played three semitones down and up has no spur within 80 dB of it
// in the audible band.
#include "PerformanceCounts.h"
#include "TestHelpers.h"
#include "TestInstruments.h"
#include "devices/dsp/PolyphaseReader.h"
#include "devices/sampler/Sampler.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace
{
namespace devices = phazite::devices;
namespace test = phazite::test;
using devices::NoteEvent;
using devices::Sampler;
using Instrument = devices::SamplerInstrument;
using test::InstrumentRegion;
constexpr double testRate = 48000.0;
constexpr int testBlockSize = 256;

// The sampler's values in Instrument mode, as the regions play them: its own Velocity off, its Level at 0 dB.
std::vector<float> getValues()
{
    std::vector<float> values;

    for (const auto& parameter : Sampler::info.parameters)
        values.push_back (parameter.defaultValue);

    values[Sampler::mode] = 3.0f;
    values[Sampler::velocity] = 0.0f;
    values[Sampler::level] = 0.0f;
    return values;
}

NoteEvent noteOn (int sample, int note, float velocity = 1.0f)
{
    return { NoteEvent::Type::noteOn, sample, note, velocity };
}

NoteEvent noteOff (int sample, int note)
{
    return { NoteEvent::Type::noteOff, sample, note, 0.0f };
}

NoteEvent pedal (int sample, bool down)
{
    return { NoteEvent::Type::controller, sample, 64, down ? 1.0f : 0.0f };
}

// A recording of one value throughout (a level read at any pitch), so many samples long, at the test's rate.
std::shared_ptr<devices::SamplesInMemory> makeLevel (int length, float level = 0.5f)
{
    return test::makeRecording (1, length, testRate, [=] (int, int) { return level; });
}

std::unique_ptr<Sampler> makeSampler (std::shared_ptr<const Instrument> instrument, double rate = testRate)
{
    auto sampler = std::make_unique<Sampler>();
    sampler->prepare (rate, testBlockSize);
    sampler->setInstrument (std::move (instrument));
    return sampler;
}

using Sides = std::pair<std::vector<float>, std::vector<float>>; // what it plays on the left and on the right

// What it plays, on each side, from where it was, the events at their samples from there; and, if asked, how many voices
// sound after each block.
Sides playBoth (Sampler& sampler, const std::vector<float>& values, int numSamples, const std::vector<NoteEvent>& events,
                std::vector<int>* voicesAfter = nullptr)
{
    juce::AudioBuffer<float> buffer (2, testBlockSize);
    Sides played;
    std::vector<NoteEvent> inBlock;

    for (int done = 0; done < numSamples; done += testBlockSize)
    {
        const auto length = std::min (testBlockSize, numSamples - done);
        buffer.clear();
        inBlock.clear();

        for (auto event : events)
        {
            if (event.sample >= done && event.sample < done + length)
            {
                event.sample -= done;
                inBlock.push_back (event);
            }
        }

        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = 2;
        block.numSamples = length;
        block.parameters = values;
        block.events = inBlock;
        block.isPlaying = true;
        sampler.process (block);

        if (voicesAfter != nullptr)
            voicesAfter->push_back (sampler.getActiveVoices());

        for (int i = 0; i < length; ++i)
        {
            played.first.push_back (buffer.getSample (0, i));
            played.second.push_back (buffer.getSample (1, i));
        }
    }

    return played;
}

std::vector<float> play (Sampler& sampler, const std::vector<float>& values, int numSamples, const std::vector<NoteEvent>& events)
{
    return playBoth (sampler, values, numSamples, events).first;
}

// What it plays in blocks of a size, the events at their samples from where it was, on the left.
std::vector<float> playInBlocks (Sampler& sampler, const std::vector<float>& values, int numSamples, int blockSize,
                                 const std::vector<NoteEvent>& events)
{
    juce::AudioBuffer<float> buffer (2, blockSize);
    std::vector<float> played;
    std::vector<NoteEvent> inBlock;

    for (int done = 0; done < numSamples; done += blockSize)
    {
        const auto length = std::min (blockSize, numSamples - done);
        buffer.clear();
        inBlock.clear();

        for (auto event : events)
        {
            if (event.sample >= done && event.sample < done + length)
            {
                event.sample -= done;
                inBlock.push_back (event);
            }
        }

        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = 2;
        block.numSamples = length;
        block.parameters = values;
        block.events = inBlock;
        block.isPlaying = true;
        sampler.process (block);
        played.insert (played.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + length);
    }

    return played;
}

NoteEvent allNotesOff (int sample)
{
    return { NoteEvent::Type::allNotesOff, sample, 0, 0.0f };
}

float peakOf (const std::vector<float>& sound, size_t from = 0, size_t to = std::numeric_limits<size_t>::max())
{
    auto peak = 0.0f;

    for (auto i = from; i < std::min (to, sound.size()); ++i)
        peak = std::max (peak, std::abs (sound[i]));

    return peak;
}

// The largest step from one sample to the next.
float largestStep (const std::vector<float>& sound, size_t from = 1, size_t to = std::numeric_limits<size_t>::max())
{
    auto largest = 0.0f;

    for (auto i = std::max<size_t> (from, 1); i < std::min (to, sound.size()); ++i)
        largest = std::max (largest, std::abs (sound[i] - sound[i - 1]));

    return largest;
}

// A tone's frequency, from where it crosses 0 going up, each crossing placed between its samples.
double measureFrequency (const std::vector<float>& sound, size_t from, size_t to, double rate)
{
    auto first = 0.0, last = 0.0;
    auto crossings = 0;

    for (auto i = from + 1; i < std::min (to, sound.size()); ++i)
    {
        if (sound[i - 1] < 0.0f && sound[i] >= 0.0f)
        {
            const auto at = (double) (i - 1) + (double) sound[i - 1] / (double) (sound[i - 1] - sound[i]);

            if (crossings == 0)
                first = at;

            last = at;
            ++crossings;
        }
    }

    return crossings > 1 ? (crossings - 1) * rate / (last - first) : 0.0;
}

double centsBetween (double measured, double expected)
{
    return 1200.0 * std::log2 (measured / expected);
}

// The frequency a tone of a recording at its root plays at on a note, in a sampler at a rate.
double playedFrequency (std::shared_ptr<const Instrument> instrument, int note, std::vector<float> values, double rate = testRate,
                        const std::vector<NoteEvent>& more = {}, bool right = false)
{
    auto sampler = makeSampler (std::move (instrument), rate);
    auto events = more;
    events.insert (events.begin(), noteOn (0, note));
    const auto length = (int) rate;
    const auto played = playBoth (*sampler, values, length, events);
    return measureFrequency (right ? played.second : played.first, (size_t) length / 10, (size_t) length, rate);
}

// The largest spur in the audible band, 20 Hz to 20 kHz, in decibels under the tone, over 2^order samples from a place,
// through a Blackman-Harris window (its sidelobes 92 dB down), the tone's main lobe left out. And where asked, the tone's
// own level in decibels against a sine of the amplitude given (within the window's scalloping, under a decibel), and the
// spur's frequency.
double getWorstSpur (const std::vector<float>& sound, size_t from, double rate, double toneFrequency, int order = 15,
                     double fullAmplitude = 0.0, double* toneLevel = nullptr, double* spurFrequency = nullptr)
{
    const auto size = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> data (2 * (size_t) size, 0.0f);

    for (int i = 0; i < size; ++i)
    {
        const auto t = juce::MathConstants<double>::twoPi * i / size;
        const auto window = 0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2.0 * t) - 0.01168 * std::cos (3.0 * t);
        data[(size_t) i] = (float) (sound[from + (size_t) i] * window);
    }

    fft.performFrequencyOnlyForwardTransform (data.data());
    const auto binOf = [&] (double frequency) { return (int) std::lround (frequency * size / rate); };
    const auto toneBin = binOf (toneFrequency);
    auto tone = 0.0f, worst = 0.0f;
    auto worstBin = 0;

    for (int bin = toneBin - 6; bin <= toneBin + 6; ++bin)
        tone = std::max (tone, data[(size_t) bin]);

    for (int bin = binOf (20.0); bin <= std::min (binOf (20000.0), size / 2 - 1); ++bin)
    {
        if (std::abs (bin - toneBin) > 8 && data[(size_t) bin] > worst)
        {
            worst = data[(size_t) bin];
            worstBin = bin;
        }
    }

    if (spurFrequency != nullptr)
        *spurFrequency = worstBin * rate / size;

    // A sine of amplitude a peaks at a x size x 0.35875 / 2 through the window (its mean, at the bin it lies on).
    if (toneLevel != nullptr)
        *toneLevel = 20.0 * std::log10 ((double) tone / (fullAmplitude * size * 0.35875 / 2.0));

    return 20.0 * std::log10 (std::max (worst, 1.0e-20f) / tone);
}
} // namespace

//==============================================================================
TEST_CASE ("Instrument mode without an instrument plays nothing, not even the sound its other modes play")
{
    const auto made = std::make_unique<Sampler>(); // on the heap, as every sampler here: its 128 voices are large
    auto& sampler = *made;
    sampler.prepare (testRate, testBlockSize);
    const auto played = playBoth (sampler, getValues(), 9600, { noteOn (0, 36), noteOn (16, 60), noteOff (4800, 36) });
    CHECK (peakOf (played.first) <= 0.0f);
    CHECK (peakOf (played.second) <= 0.0f);
    CHECK (sampler.getActiveVoices() == 0);

    // And with an instrument given and taken away again.
    auto withOne = makeSampler (test::makeInstrument (makeLevel (48000)));
    withOne->setInstrument (nullptr);
    CHECK (withOne->getInstrument() == nullptr);
    CHECK (peakOf (play (*withOne, getValues(), 4800, { noteOn (0, 60) })) <= 0.0f);
}

TEST_CASE ("A region plays on its keys and velocities, both ends of each, and nowhere else")
{
    InstrumentRegion region;
    region.lowKey = 60;
    region.highKey = 62;
    region.lowVelocity = 40;
    region.highVelocity = 90;
    region.velocityAmount = 0.0f;
    const auto instrument = test::makeInstrument (makeLevel (48000), region);

    const auto sounds = [&] (int note, int velocity)
    { return peakOf (play (*makeSampler (instrument), getValues(), 2400, { noteOn (0, note, (float) velocity / 127.0f) })) > 0.4f; };

    CHECK (sounds (60, 40));
    CHECK (sounds (62, 90));
    CHECK (sounds (61, 64));
    CHECK_FALSE (sounds (59, 64));
    CHECK_FALSE (sounds (63, 64));
    CHECK_FALSE (sounds (61, 39));
    CHECK_FALSE (sounds (61, 91));

    // Ends given the wrong way round are swapped; a velocity of 1/254 is velocity 1, the lowest.
    InstrumentRegion reversed;
    reversed.lowKey = 62;
    reversed.highKey = 60;
    reversed.highVelocity = 1;
    reversed.lowVelocity = 127;
    reversed.velocityAmount = 0.0f;
    const auto made = test::makeInstrument (makeLevel (48000), reversed);
    CHECK (made->getRegions()[0].lowKey == 60);
    CHECK (made->getRegions()[0].highVelocity == 127);
    CHECK (peakOf (play (*makeSampler (made), getValues(), 2400, { noteOn (0, 61, 1.0f / 254.0f) })) > 0.4f);
}

TEST_CASE ("Every region on a key plays at once, as layers")
{
    InstrumentRegion region;
    const auto one = Instrument::make ({ makeLevel (48000) }, { region });
    const auto two = Instrument::make ({ makeLevel (48000) }, { region, region });
    const auto single = play (*makeSampler (one), getValues(), 4800, { noteOn (0, 60) });
    const auto layered = play (*makeSampler (two), getValues(), 4800, { noteOn (0, 60) });
    CHECK (single[2400] == doctest::Approx (0.5f).epsilon (1.0e-4));
    CHECK (layered[2400] == doctest::Approx (1.0f).epsilon (1.0e-4));
}

TEST_CASE ("A region plays at its root's pitch, as far from it as its key tracking takes a key, tuned, and as the sampler moves it")
{
    InstrumentRegion region;
    region.rootKey = 69;
    const auto sine = test::makeSineRecording (440.0, 2.0, testRate);
    const auto pitched = [&] (InstrumentRegion changed) { return test::makeInstrument (sine, changed); };
    const auto values = getValues();
    const auto inTune = [] (double measured, double expected)
    {
        INFO ("measured " << measured << " Hz, expected " << expected << " Hz");
        CHECK (std::abs (centsBetween (measured, expected)) < 1.0);
    };

    inTune (playedFrequency (pitched (region), 69, values), 440.0);
    inTune (playedFrequency (pitched (region), 81, values), 880.0);
    inTune (playedFrequency (pitched (region), 57, values), 220.0);
    inTune (playedFrequency (pitched (region), 72, values), 440.0 * std::exp2 (3.0 / 12.0));

    auto halfTracking = region;
    halfTracking.keyTracking = 50.0f;
    inTune (playedFrequency (pitched (halfTracking), 81, values), 440.0 * std::sqrt (2.0));

    auto noTracking = region;
    noTracking.keyTracking = 0.0f;
    inTune (playedFrequency (pitched (noTracking), 93, values), 440.0);

    auto tuned = region;
    tuned.tune = 100.0f;
    inTune (playedFrequency (pitched (tuned), 69, values), 440.0 * std::exp2 (1.0 / 12.0));
    tuned.tune = -1200.0f;
    inTune (playedFrequency (pitched (tuned), 69, values), 220.0);

    // The sampler's Transpose, Fine and pitch bend move it as they move the sound in its other modes.
    auto transposed = values;
    transposed[Sampler::transpose] = 12.0f;
    transposed[Sampler::fine] = 50.0f;
    inTune (playedFrequency (pitched (region), 69, transposed), 880.0 * std::exp2 (0.5 / 12.0));
    inTune (playedFrequency (pitched (region), 69, values, testRate, { { NoteEvent::Type::pitchBend, 0, 0, 1.0f } }),
            440.0 * std::exp2 (2.0 / 12.0));
}

TEST_CASE ("Recordings at 44.1 kHz play in tune at 48 and 96 kHz, mono and stereo")
{
    for (const auto numChannels : { 1, 2 })
    {
        InstrumentRegion region;
        region.rootKey = 60;
        const auto instrument = test::makeInstrument (test::makeSineRecording (1000.0, 2.0, 44100.0, numChannels), region);

        for (const auto rate : { 48000.0, 96000.0 })
        {
            for (const auto right : { false, true })
            {
                const auto measured = playedFrequency (instrument, 60, getValues(), rate, {}, right);
                INFO (numChannels << " channels at " << rate << " Hz, on the " << (right ? "right" : "left") << ": " << measured << " Hz");
                CHECK (std::abs (centsBetween (measured, 1000.0)) < 1.0);
            }
        }
    }
}

TEST_CASE ("A region's volume sets its level, and its pan where it sits, as the mixer's pan does")
{
    const auto levelOf = [] (InstrumentRegion region, std::shared_ptr<devices::SampleSource> source)
    {
        const auto played =
            playBoth (*makeSampler (test::makeInstrument (std::move (source), region)), getValues(), 4800, { noteOn (0, 60) });
        return std::pair (played.first[2400], played.second[2400]);
    };

    InstrumentRegion region;
    region.volume = -6.0206f;
    CHECK (levelOf (region, makeLevel (48000)).first == doctest::Approx (0.25f).epsilon (1.0e-3));

    // Constant power: the middle at its level, a side at 3 dB up (√2) and the other silent.
    for (const auto pan : { -1.0f, -0.4f, 0.0f, 0.5f, 1.0f })
    {
        InstrumentRegion panned;
        panned.pan = pan;
        const auto angle = ((double) pan + 1.0) * juce::MathConstants<double>::pi / 4.0;
        const auto [left, right] = levelOf (panned, makeLevel (48000));
        INFO ("pan " << pan);
        CHECK (left == doctest::Approx (0.5 * std::sqrt (2.0) * std::cos (angle)).epsilon (1.0e-3));
        CHECK (right == doctest::Approx (0.5 * std::sqrt (2.0) * std::sin (angle)).epsilon (1.0e-3));
    }

    // A stereo recording's sides keep their places, turned as a balance.
    const auto stereo = test::makeRecording (2, 48000, testRate, [] (int channel, int) { return channel == 0 ? 0.5f : 0.25f; });
    const auto [left, right] = levelOf (InstrumentRegion {}, stereo);
    CHECK (left == doctest::Approx (0.5f).epsilon (1.0e-3));
    CHECK (right == doctest::Approx (0.25f).epsilon (1.0e-3));

    InstrumentRegion leftOnly;
    leftOnly.pan = -1.0f;
    const auto [panLeft, panRight] = levelOf (leftOnly, stereo);
    CHECK (panLeft == doctest::Approx (0.5 * std::sqrt (2.0)).epsilon (1.0e-3));
    CHECK (std::abs (panRight) < 1.0e-6f);
}

TEST_CASE ("A region plays from its start to its end, without a click where it starts or ends in the middle of its recording")
{
    const auto lengthPlayed = [] (const std::vector<float>& sound)
    { return std::count_if (sound.begin(), sound.end(), [] (float sample) { return std::abs (sample) > 0.25f; }); };

    InstrumentRegion region;
    region.start = 1000;
    region.end = 2000;
    const auto played = play (*makeSampler (test::makeInstrument (makeLevel (4000), region)), getValues(), 9600, { noteOn (0, 60) });
    CHECK (std::abs ((int) lengthPlayed (played) - 1000) <= 40);
    CHECK (largestStep (played) < 0.5f / 16.0f); // a few samples' fade in and out

    // To the recording's end, as until set; and a region that plays no sample is left out.
    region.end = InstrumentRegion::toTheEnd;
    CHECK (std::abs ((int) lengthPlayed (
                         play (*makeSampler (test::makeInstrument (makeLevel (4000), region)), getValues(), 9600, { noteOn (0, 60) }))
                     - 3000)
           <= 40);

    region.start = 3000;
    region.end = 1000;
    CHECK (test::makeInstrument (makeLevel (4000), region)->getRegions().empty());
}

TEST_CASE ("A region with no loop ends with its recording, one that loops as it sounds rings on, and one looped while held plays out")
{
    // A sine of 480 Hz at 48 kHz, whole periods of 100 samples, a second long; the loop a quarter of a second of it.
    const auto sine = test::makeSineRecording (480.0, 1.0, testRate);
    const auto heldTwoSeconds = [&] (Instrument::Loop loop, float release)
    {
        InstrumentRegion region;
        region.loop = loop;
        region.loopStart = 12000;
        region.loopEnd = 24000;
        region.release = release;
        return play (*makeSampler (test::makeInstrument (sine, region)), getValues(), 192000, { noteOn (0, 60), noteOff (96000, 60) });
    };

    const auto once = heldTwoSeconds (Instrument::Loop::none, 5.0f);
    CHECK (peakOf (once, 1000, 47000) > 0.45f);
    CHECK (peakOf (once, 48100) <= 0.0f);

    // Round its loop for as long as it sounds, its release too; seamless round a loop of whole periods.
    const auto continuous = heldTwoSeconds (Instrument::Loop::continuous, 0.5f);
    CHECK (peakOf (continuous, 90000, 96000) > 0.45f);
    CHECK (peakOf (continuous, 96000 + 9600, 96000 + 12000) > 0.01f);
    CHECK (peakOf (continuous, 96000 + 24000 + 512) <= 0.0f);
    CHECK (largestStep (continuous, 1, 96000) < 0.5f * (float) (juce::MathConstants<double>::twoPi * 480.0 / testRate) * 1.01f);

    const auto ringing = heldTwoSeconds (Instrument::Loop::continuous, 5.0f);
    CHECK (peakOf (ringing, 96000 + 40000, 96000 + 42000) > 0.01f);

    // While held, round its loop; let go, on past the loop to its recording's end, however long its release.
    const auto whileHeld = heldTwoSeconds (Instrument::Loop::whileHeld, 5.0f);
    CHECK (peakOf (whileHeld, 90000, 96000) > 0.45f);
    CHECK (peakOf (whileHeld, 96000, 98400) > 0.3f);
    CHECK (peakOf (whileHeld, 96000 + 36000 + 512) <= 0.0f);
}

TEST_CASE ("A region's envelope waits, rises, holds, falls to its sustain and lets go, each stage in its time")
{
    InstrumentRegion region;
    region.delay = 0.1f;
    region.attack = 0.1f;
    region.hold = 0.1f;
    region.decay = 0.1f;
    region.sustain = 0.5f;
    region.release = 0.1f;
    const auto played = play (*makeSampler (test::makeInstrument (makeLevel (144000), region)), getValues(), 72000,
                              { noteOn (0, 60), noteOff (48000, 60) });

    CHECK (std::abs (played[2400]) < 1.0e-6f);                         // waiting
    CHECK (std::abs (played[4790]) < 1.0e-6f);                         // still, at the delay's end
    CHECK (played[7200] == doctest::Approx (0.25f).epsilon (0.02));    // halfway up, in a straight line
    CHECK (played[12000] == doctest::Approx (0.5f).epsilon (1.0e-3));  // held at the top
    CHECK (played[14390] == doctest::Approx (0.5f).epsilon (1.0e-3));  // still, at the hold's end
    CHECK (played[24000] == doctest::Approx (0.25f).epsilon (1.0e-3)); // at its sustain
    CHECK (played[48000 + 2400] < 0.2f);                               // letting go
    CHECK (played[48000 + 2400] > 0.0f);
    CHECK (peakOf (played, 48000 + 4800 + testBlockSize) <= 0.0f); // and gone, the voice with it
}

TEST_CASE ("A region's velocity amount turns softer notes down, along the square of the velocity, and the sampler's Velocity too")
{
    const auto levelAt = [] (float amount, float velocity, float samplersVelocity)
    {
        InstrumentRegion region;
        region.velocityAmount = amount;
        auto values = getValues();
        values[Sampler::velocity] = samplersVelocity;
        return play (*makeSampler (test::makeInstrument (makeLevel (48000), region)), values, 4800, { noteOn (0, 60, velocity) })[2400];
    };

    CHECK (levelAt (1.0f, 0.5f, 0.0f) == doctest::Approx (0.125f).epsilon (1.0e-3));
    CHECK (levelAt (0.0f, 0.5f, 0.0f) == doctest::Approx (0.5f).epsilon (1.0e-3));
    CHECK (levelAt (0.5f, 0.5f, 0.0f) == doctest::Approx (0.3125f).epsilon (1.0e-3));
    CHECK (levelAt (0.0f, 0.5f, 1.0f) == doctest::Approx (0.125f).epsilon (1.0e-3));
}

TEST_CASE ("A release sound plays as its key comes up, quieter by its decibels a second for as long as the key was held")
{
    const auto releasedAfter = [] (int heldSamples, float decayPerSecond)
    {
        InstrumentRegion region;
        region.trigger = Instrument::Trigger::keyUp;
        region.decayPerSecond = decayPerSecond;
        region.release = 5.0f; // played out to its end whatever its release
        return play (*makeSampler (test::makeInstrument (makeLevel (24000), region)), getValues(), heldSamples + 48000,
                     { noteOn (0, 60), noteOff (heldSamples, 60) });
    };

    const auto afterHalf = releasedAfter (24000, 20.0f);
    CHECK (peakOf (afterHalf, 0, 24000) <= 0.0f); // nothing while the key is down
    CHECK (afterHalf[24000 + 2400] == doctest::Approx (0.5f * std::pow (10.0f, -10.0f / 20.0f)).epsilon (2.0e-3));
    CHECK (releasedAfter (48000, 20.0f)[48000 + 2400] == doctest::Approx (0.05f).epsilon (2.0e-3));
    CHECK (releasedAfter (48000, 0.0f)[48000 + 2400] == doctest::Approx (0.5f).epsilon (1.0e-3));

    // Played to its end, its recording's half second.
    CHECK (peakOf (afterHalf, 24000 + 24000 + 64) <= 0.0f);
}

TEST_CASE ("Round robin takes a key's regions in turn, counted on each key apart")
{
    std::vector<InstrumentRegion> regions;

    for (int turn = 0; turn < 3; ++turn)
    {
        InstrumentRegion region;
        region.lowKey = 60;
        region.highKey = 61;
        region.sequenceLength = 3;
        region.sequencePosition = turn + 1;
        region.volume = -6.0206f * (float) turn;
        regions.push_back (region);
    }

    const auto instrument = Instrument::make ({ makeLevel (48000) }, regions);
    const int keys[] = { 60, 60, 61, 60, 60, 61 };
    const float expected[] = { 0.5f, 0.25f, 0.5f, 0.125f, 0.5f, 0.25f };
    std::vector<NoteEvent> events;

    for (int i = 0; i < 6; ++i)
    {
        events.push_back (noteOn (i * 4800, keys[i]));
        events.push_back (noteOff (i * 4800 + 2400, keys[i]));
    }

    const auto played = play (*makeSampler (instrument), getValues(), 6 * 4800, events);

    for (int i = 0; i < 6; ++i)
    {
        INFO ("note " << i);
        CHECK (played[(size_t) (i * 4800 + 1200)] == doctest::Approx (expected[i]).epsilon (1.0e-3));
    }
}

TEST_CASE ("Regions chosen by chance alternate, each note playing one, the same way every time and after a reset")
{
    InstrumentRegion lower, upper;
    lower.highChance = 0.5f;
    upper.lowChance = 0.5f;
    upper.volume = -6.0206f;
    const auto instrument = Instrument::make ({ makeLevel (48000) }, { lower, upper });

    std::vector<NoteEvent> events;

    for (int i = 0; i < 24; ++i)
    {
        events.push_back (noteOn (i * 2400, 60));
        events.push_back (noteOff (i * 2400 + 1200, 60));
    }

    const auto choices = [&] (Sampler& sampler)
    {
        const auto played = play (sampler, getValues(), 24 * 2400, events);
        std::vector<int> chosen;

        for (int i = 0; i < 24; ++i)
        {
            const auto level = played[(size_t) (i * 2400 + 600)];
            CHECK ((std::abs (level - 0.5f) < 1.0e-3f || std::abs (level - 0.25f) < 1.0e-3f));
            chosen.push_back (level > 0.375f ? 0 : 1);
        }

        return chosen;
    };

    auto sampler = makeSampler (instrument);
    const auto first = choices (*sampler);
    CHECK (std::count (first.begin(), first.end(), 0) > 0);
    CHECK (std::count (first.begin(), first.end(), 1) > 0);
    CHECK (choices (*makeSampler (instrument)) == first);

    sampler->reset();
    CHECK (choices (*sampler) == first);
}

TEST_CASE ("A region of a group cuts off those its group cuts, but not one that starts with it")
{
    InstrumentRegion open, closed;
    open.lowKey = open.highKey = 46;
    open.group = 1;
    open.offBy = 2;
    closed.lowKey = closed.highKey = 42;
    closed.group = 2;
    closed.volume = -144.0f; // silent: what is heard is the open one alone
    const auto hats = Instrument::make ({ makeLevel (96000) }, { open, closed });
    const auto played = play (*makeSampler (hats), getValues(), 9600, { noteOn (0, 46), noteOn (4800, 42) });
    CHECK (played[4790] == doctest::Approx (0.5f).epsilon (1.0e-3));
    CHECK (peakOf (played, 4800 + 200) <= 0.0f); // within a few milliseconds
    CHECK (largestStep (played, 4800) < 0.5f / 100.0f);

    // Regions of a group that cuts itself, which start together, play together; a region of it on another key, struck while
    // they still sound (their keys held, their releases long), cuts them both off.
    InstrumentRegion self;
    self.group = self.offBy = 1;
    self.lowKey = self.highKey = 60;
    self.release = 5.0f;
    InstrumentRegion other = self;
    other.lowKey = other.highKey = 62;
    const auto both = Instrument::make ({ makeLevel (96000) }, { self, self, other });
    std::vector<int> voicesAfter;
    const auto cut = playBoth (*makeSampler (both), getValues(), 9600, { noteOn (0, 60), noteOn (4800, 62) }, &voicesAfter).first;
    CHECK (cut[1200] == doctest::Approx (1.0f).epsilon (1.0e-3));
    CHECK (cut[4800 + 1200] == doctest::Approx (0.5f).epsilon (1.0e-3)); // the new one alone
    CHECK (voicesAfter.back() == 1);
}

TEST_CASE ("The sustain pedal holds what plays, lets it go as it comes up, and chooses the regions that ask for it")
{
    InstrumentRegion region;
    region.release = 0.01f;
    const auto instrument = test::makeInstrument (makeLevel (96000), region);

    // Down: the note rings on after its key comes up, until the pedal does.
    const auto held =
        play (*makeSampler (instrument), getValues(), 14400, { pedal (0, true), noteOn (16, 60), noteOff (2400, 60), pedal (7200, false) });
    CHECK (held[4800] == doctest::Approx (0.5f).epsilon (1.0e-3));
    CHECK (peakOf (held, 7200 + 1200) <= 0.0f);

    // A key struck again under the pedal lets go of the note it rang with, which rings out over its release under the new
    // one: two voices while it does, the older falling (the pedal holds it no more), the newer at its level.
    InstrumentRegion longRelease;
    longRelease.release = 5.0f;
    std::vector<int> voicesAfter;
    auto sampler = makeSampler (test::makeInstrument (makeLevel (192000), longRelease));
    const auto again =
        playBoth (*sampler, getValues(), 96000, { pedal (0, true), noteOn (16, 60), noteOff (2400, 60), noteOn (4800, 60) }, &voicesAfter)
            .first;
    CHECK (again[4700] == doctest::Approx (0.5f).epsilon (1.0e-3));
    CHECK (voicesAfter.back() == 2);
    CHECK (again[4800 + 48000] > 0.55f);
    CHECK (again[4800 + 48000] < 0.9f);
    CHECK (again[4800 + 48000] > again[4800 + 72000]);

    // Regions for the pedal down, or up.
    InstrumentRegion down, up;
    down.pedal = Instrument::Pedal::down;
    up.pedal = Instrument::Pedal::up;
    up.volume = -6.0206f;
    const auto byPedal = Instrument::make ({ makeLevel (48000) }, { down, up });
    CHECK (play (*makeSampler (byPedal), getValues(), 4800, { pedal (0, true), noteOn (16, 60) })[2400]
           == doctest::Approx (0.5f).epsilon (1.0e-3));
    CHECK (play (*makeSampler (byPedal), getValues(), 4800, { noteOn (16, 60) })[2400] == doctest::Approx (0.25f).epsilon (1.0e-3));
}

TEST_CASE ("Release sounds under the pedal wait for it to come up, and a key struck again meanwhile has none")
{
    InstrumentRegion release;
    release.trigger = Instrument::Trigger::keyUp;
    const auto instrument = test::makeInstrument (makeLevel (4800), release);

    const auto waited =
        play (*makeSampler (instrument), getValues(), 14400, { pedal (0, true), noteOn (16, 60), noteOff (2400, 60), pedal (7200, false) });
    CHECK (peakOf (waited, 0, 7200) <= 0.0f);
    CHECK (waited[7200 + 1200] == doctest::Approx (0.5f).epsilon (1.0e-3));

    // Struck again before the pedal came up: its dampers never fell, until its key comes up again.
    const auto struck =
        play (*makeSampler (instrument), getValues(), 19200,
              { pedal (0, true), noteOn (16, 60), noteOff (2400, 60), noteOn (4800, 60), pedal (7200, false), noteOff (12000, 60) });
    CHECK (peakOf (struck, 0, 12000) <= 0.0f);
    CHECK (struck[12000 + 1200] == doctest::Approx (0.5f).epsilon (1.0e-3));
}

TEST_CASE ("Instrument mode plays 64 voices, a 65th note taking one, while the other modes keep 16")
{
    InstrumentRegion region;
    region.release = 1.0f;
    const auto counting = std::make_shared<test::CountingSource> (makeLevel (96000, 0.01f));
    const auto instrument = test::makeInstrument (counting, region);

    std::vector<NoteEvent> events;

    for (int note = 0; note < 64; ++note)
        events.push_back (noteOn (note, note));

    events.push_back (noteOn (4800, 64));

    std::vector<int> voicesAfter;
    auto sampler = makeSampler (instrument);
    const auto played = playBoth (*sampler, getValues(), 9600, events, &voicesAfter).first;
    CHECK (voicesAfter[4800 / testBlockSize - 1] == 64);
    CHECK (voicesAfter.back() == 64);
    CHECK (played[4700] == doctest::Approx (0.64f).epsilon (1.0e-3));
    CHECK (played[9000] == doctest::Approx (0.64f).epsilon (1.0e-3)); // the 65th in the place of the one it took

    // Every voice that began reading ends, the one taken too.
    sampler->reset();
    CHECK (counting->begun.load() == 65);
    CHECK (counting->ended.load() == 65);

    // Classic, 16.
    auto values = getValues();
    values[Sampler::mode] = 0.0f;
    std::vector<int> classicVoices;
    const auto made = std::make_unique<Sampler>();
    auto& classic = *made;
    classic.prepare (testRate, testBlockSize);
    playBoth (classic, values, 4800, events, &classicVoices);
    CHECK (classicVoices.front() == 16);
}

TEST_CASE ("Voices stopped at once, and more notes than voices in the same block: every reading begun ends, those in the copies' "
           "places too")
{
    // Released with no release time, a voice and a copy fading in its place stop as all notes go off, outside the block's
    // playing; then more notes than voices in the same block take them all again, and take copies' places.
    InstrumentRegion region;
    region.release = 0.0f;
    const auto counting = std::make_shared<test::CountingSource> (makeLevel (96000, 0.01f));
    auto sampler = makeSampler (test::makeInstrument (counting, region));
    const auto values = getValues();
    std::vector<NoteEvent> chord, chased { allNotesOff (0) };

    for (int i = 0; i < 128; ++i)
        chord.push_back (noteOn (0, i));

    for (int i = 0; i < 70; ++i)
        chased.push_back (noteOn (0, i));

    playInBlocks (*sampler, values, 16, 16, chord); // 64 voices, and 64 copies fading in their places
    playInBlocks (*sampler, values, 16, 16, chased);
    playInBlocks (*sampler, values, 512, 256, { allNotesOff (0) });
    CHECK (sampler->getActiveVoices() == 0);
    CHECK (counting->begun.load() == 128 + 70);
    CHECK (counting->ended.load() == counting->begun.load());
}

TEST_CASE ("A switch from Instrument mode to another with a note in the same block plays the other mode's note")
{
    // A region with no release time stops at once as the switch lets go of every note, outside the block's playing: the note
    // played next takes its voice, and plays what a sampler that never played an instrument plays.
    InstrumentRegion region;
    region.release = 0.0f;
    const auto instrument = test::makeInstrument (makeLevel (96000), region);

    for (const auto mode : { Sampler::Mode::classic, Sampler::Mode::oneShot, Sampler::Mode::slice })
    {
        auto other = getValues();
        other[Sampler::mode] = (float) mode;
        const auto note = mode == Sampler::Mode::slice ? Sampler::firstSliceNote : 60;

        auto switched = makeSampler (instrument);
        playInBlocks (*switched, getValues(), 256, 256, { noteOn (0, 60) });
        const auto played = playInBlocks (*switched, other, 2048, 256, { noteOn (0, note) });

        auto fresh = makeSampler (instrument);
        playInBlocks (*fresh, other, 256, 256, {});
        const auto expected = playInBlocks (*fresh, other, 2048, 256, { noteOn (0, note) });

        INFO ("mode " << (int) mode);
        CHECK (peakOf (expected) > 0.01f);
        CHECK (played == expected);
    }
}

TEST_CASE ("A voice asks its source only for what its region plays: nothing before its start or past its end, and nothing of "
           "what lies there is heard")
{
    // A recording loud outside the region's stretch and silent within it, read pitched up, so that every read weighs its
    // neighbours; its source refuses anything asked outside the stretch.
    const auto recording = test::makeRecording (1, 48000, testRate, [] (int, int i) { return i >= 8000 && i < 40000 ? 0.0f : 1.0f; });
    const auto values = getValues();

    for (const auto loops : { false, true })
    {
        InstrumentRegion region;
        region.start = 8000;
        region.end = 40000;
        region.rootKey = 57;

        if (loops)
        {
            region.loop = Instrument::Loop::continuous;
            region.loopStart = 12000;
            region.loopEnd = 30000;
        }

        const auto source = std::make_shared<test::PiecesSource> (recording, 1 << 20, region.start, region.end);
        auto sampler = makeSampler (test::makeInstrument (source, region));
        const auto played = play (*sampler, values, 96000, { noteOn (0, 60) });
        INFO ((loops ? "looped" : "once"));
        CHECK (source->refused.load() == 0);
        CHECK (sampler->getMissedReads() == 0);
        CHECK (peakOf (played) < 1.0e-6f); // -120 dB
    }

    // And what lies within it plays: a tone between two loud stretches, whole.
    const auto between = test::makeRecording (
        1, 48000, testRate, [] (int, int i)
        { return i >= 8000 && i < 40000 ? 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * i / testRate) : 1.0f; });
    InstrumentRegion tone;
    tone.start = 8000;
    tone.end = 40000;
    tone.rootKey = 57;
    const auto toneSource = std::make_shared<test::PiecesSource> (between, 1 << 20, tone.start, tone.end);
    auto toneSampler = makeSampler (test::makeInstrument (toneSource, tone));
    const auto toned = play (*toneSampler, values, 48000, { noteOn (0, 60) });
    CHECK (toneSource->refused.load() == 0);
    CHECK (peakOf (toned, 1000, 20000) == doctest::Approx (0.5f).epsilon (0.01));
    CHECK (peakOf (toned) < 0.51f);
}

TEST_CASE ("A source that gives its samples in pieces of any size plays exactly what one that holds them whole plays")
{
    // A tone with a little of everything, read pitched up (every read weighing its neighbours), from the recording's start, from
    // the middle of it, and round a loop; in blocks of 1, 37 and 512 samples.
    const auto recording = test::makeRecording (2, 48000, testRate,
                                                [] (int channel, int i)
                                                {
                                                    const auto t = juce::MathConstants<double>::twoPi * 330.0 * i / testRate;
                                                    return (float) (0.4 * std::sin (t) + 0.2 * std::sin (3.1 * t + channel));
                                                });

    InstrumentRegion pitched;
    pitched.rootKey = 57;
    pitched.release = 0.05f;
    InstrumentRegion fromMiddle = pitched;
    fromMiddle.start = 10007;
    fromMiddle.end = 30011;
    InstrumentRegion looped = pitched;
    looped.loop = Instrument::Loop::continuous;
    looped.loopStart = 4001;
    looped.loopEnd = 9003;

    const auto values = getValues();
    const std::vector<NoteEvent> notes { noteOn (3, 60), noteOff (20000, 60) };

    for (const auto& region : { pitched, fromMiddle, looped })
    {
        for (const auto blockSize : { 1, 37, 512 })
        {
            const auto whole = playInBlocks (*makeSampler (test::makeInstrument (recording, region)), values, 24000, blockSize, notes);
            REQUIRE (peakOf (whole) > 0.1f);

            for (const auto most : { 1, 31, 32, 33, 4096, 32768 })
            {
                const auto pieces = std::make_shared<test::PiecesSource> (recording, most);
                auto sampler = makeSampler (test::makeInstrument (pieces, region));
                const auto played = playInBlocks (*sampler, values, 24000, blockSize, notes);
                INFO ("region from " << region.start << ", in blocks of " << blockSize << ", pieces of " << most);
                CHECK (sampler->getMissedReads() == 0);
                CHECK (played == whole);
            }
        }
    }
}

TEST_CASE ("A release sound's pedal is as it was as its key came up, whether the sound waits for the pedal or not")
{
    InstrumentRegion down, up;
    down.trigger = up.trigger = Instrument::Trigger::keyUp;
    down.pedal = Instrument::Pedal::down;
    up.pedal = Instrument::Pedal::up;
    up.volume = -6.0206f;
    const auto instrument = Instrument::make ({ makeLevel (4800) }, { down, up });

    // The key up under the pedal: the pedal-down sound, as the pedal comes up.
    const auto underPedal =
        play (*makeSampler (instrument), getValues(), 14400, { pedal (0, true), noteOn (16, 60), noteOff (2400, 60), pedal (7200, false) });
    CHECK (peakOf (underPedal, 0, 7200) <= 0.0f);
    CHECK (underPedal[7200 + 1200] == doctest::Approx (0.5f).epsilon (1.0e-3));

    // Without it: the pedal-up sound, at once.
    const auto without = play (*makeSampler (instrument), getValues(), 9600, { noteOn (16, 60), noteOff (2400, 60) });
    CHECK (without[2400 + 1200] == doctest::Approx (0.25f).epsilon (1.0e-3));
}

TEST_CASE ("A key that isn't down coming up plays no release sound, and one quieter than -120 dB isn't started")
{
    InstrumentRegion release;
    release.trigger = Instrument::Trigger::keyUp;
    const auto counting = std::make_shared<test::CountingSource> (makeLevel (4800));
    const auto played = play (*makeSampler (test::makeInstrument (counting, release)), getValues(), 9600,
                              { noteOff (0, 60), noteOn (2400, 61), noteOff (4800, 61), noteOff (6000, 61) });
    CHECK (peakOf (played, 0, 4800) <= 0.0f);
    CHECK (played[4800 + 600] == doctest::Approx (0.5f).epsilon (1.0e-3));
    CHECK (counting->begun.load() == 1); // the key that was down, once

    // Held a second, falling 200 dB a second: 200 dB down, never started.
    release.decayPerSecond = 200.0f;
    const auto quiet = std::make_shared<test::CountingSource> (makeLevel (4800));
    play (*makeSampler (test::makeInstrument (quiet, release)), getValues(), 57600, { noteOn (0, 60), noteOff (48000, 60) });
    CHECK (quiet->begun.load() == 0);

    // Held a tenth of that, 20 dB down: started.
    const auto heard = std::make_shared<test::CountingSource> (makeLevel (4800));
    play (*makeSampler (test::makeInstrument (heard, release)), getValues(), 9600, { noteOn (0, 60), noteOff (4800, 60) });
    CHECK (heard->begun.load() == 1);
}

TEST_CASE ("Round robin on a key counts every going down of the key, whatever its velocity, as SFZ players count a region on one key")
{
    // Two turns, each with a soft and a loud layer: the turns alternate at each going down, soft or loud, as a player that
    // counts each region's own notes on its key (every note on the key, its velocity aside) alternates them.
    std::vector<InstrumentRegion> regions;

    for (int turn = 0; turn < 2; ++turn)
    {
        for (int layer = 0; layer < 2; ++layer)
        {
            InstrumentRegion region;
            region.lowKey = region.highKey = 60;
            region.lowVelocity = layer == 0 ? 1 : 65;
            region.highVelocity = layer == 0 ? 64 : 127;
            region.velocityAmount = 0.0f;
            region.sequenceLength = 2;
            region.sequencePosition = turn + 1;
            region.volume = -6.0206f * (float) (2 * turn + layer); // 0.5, 0.25, 0.125, 0.0625
            regions.push_back (region);
        }
    }

    const auto instrument = Instrument::make ({ makeLevel (48000) }, regions);
    const float velocities[] = { 0.2f, 0.2f, 0.9f, 0.2f, 0.9f, 0.9f };
    const float expected[] = { 0.5f, 0.125f, 0.25f, 0.125f, 0.25f, 0.0625f };
    std::vector<NoteEvent> events;

    for (int i = 0; i < 6; ++i)
    {
        events.push_back (noteOn (i * 4800, 60, velocities[i]));
        events.push_back (noteOff (i * 4800 + 2400, 60));
    }

    const auto played = play (*makeSampler (instrument), getValues(), 6 * 4800, events);

    for (int i = 0; i < 6; ++i)
    {
        INFO ("note " << i);
        CHECK (played[(size_t) (i * 4800 + 1200)] == doctest::Approx (expected[i]).epsilon (1.0e-3));
    }
}

TEST_CASE ("A trill under the sustain pedal never takes more than 64 voices: the oldest ringing out goes first")
{
    // Two keys in turn, 32 notes a second for ten seconds under the pedal, each ringing out over ten seconds as its key is
    // struck again: 320 notes, which would ring at once.
    InstrumentRegion region;
    region.release = 10.0f;
    region.lowKey = 60;
    region.highKey = 62;
    std::vector<NoteEvent> events { pedal (0, true) };

    for (int i = 0; i < 320; ++i)
    {
        events.push_back (noteOn (16 + i * 1500, i % 2 == 0 ? 60 : 62));
        events.push_back (noteOff (16 + i * 1500 + 700, i % 2 == 0 ? 60 : 62));
    }

    std::vector<int> voicesAfter;
    auto sampler = makeSampler (test::makeInstrument (makeLevel (960000, 0.01f), region));
    const auto played = playBoth (*sampler, getValues(), 480000, events, &voicesAfter).first;
    CHECK (*std::max_element (voicesAfter.begin(), voicesAfter.end()) == 64);
    CHECK (voicesAfter.back() == 64);

    // The two keys' newest notes, which the pedal holds, still play at their level under those ringing out.
    CHECK (played.back() > 0.02f);
}

TEST_CASE ("A sampler that never had an instrument holds the rings its 16 voices' and 16 places' filters held before Instrument "
           "mode; one given an instrument, those and the rest's in one piece")
{
    // Counted where allocations are (Windows Debug, Linux): each comb's ring of its own, and the rest's in one.
    const auto madePlain = std::make_unique<Sampler>();
    auto& plain = *madePlain;
    const auto plainAllocations = test::countAllocations ([&plain] { plain.prepare (testRate, testBlockSize); });

    const auto madeGiven = std::make_unique<Sampler>();
    auto& given = *madeGiven;
    given.setInstrument (test::makeTestInstrument());
    const auto givenAllocations = test::countAllocations ([&given] { given.prepare (testRate, testBlockSize); });

    if (plainAllocations.has_value() && givenAllocations.has_value())
    {
        CHECK (*plainAllocations == 2 * Sampler::maxVoices * 2);
        CHECK (*givenAllocations == 2 * Sampler::maxVoices * 2 + 1);
    }

    // What it says it holds: each comb's ring is the power of two past the longest delay, a period of 20 Hz, 4,096 samples at
    // 48 kHz and 16,384 at 192 kHz; two combs a voice, 32 voices and places without an instrument and 128 with one.
    const auto ringBytes = [] (double rate) { return (size_t) juce::nextPowerOfTwo ((int) std::ceil (rate / 20.0) + 3) * sizeof (float); };
    CHECK (plain.getFilterMemory() == 32 * 2 * ringBytes (testRate));
    CHECK (given.getFilterMemory() == 128 * 2 * ringBytes (testRate));
    CHECK (ringBytes (testRate) == 4096 * sizeof (float));

    plain.prepare (192000.0, testBlockSize);
    given.prepare (192000.0, testBlockSize);
    CHECK (plain.getFilterMemory() == 32 * 2 * ringBytes (192000.0));
    CHECK (given.getFilterMemory() == 128 * 2 * ringBytes (192000.0));
    CHECK (ringBytes (192000.0) == 16384 * sizeof (float));

    if (juce::SystemStats::getEnvironmentVariable ("PHAZITE_DEVICE_REPORT", {}).isNotEmpty())
        std::printf ("A sampler's filters hold %.1f MB without an instrument and %.1f MB with one at 48 kHz; %.1f and %.1f MB at 192 kHz "
                     "(a sampler is %d bytes itself)\n",
                     (double) (32 * 2 * ringBytes (testRate)) / 1048576.0, (double) (128 * 2 * ringBytes (testRate)) / 1048576.0,
                     (double) plain.getFilterMemory() / 1048576.0, (double) given.getFilterMemory() / 1048576.0, (int) sizeof (Sampler));

    // Given one, then none: it keeps the memory while it may play (until it is prepared again), and lets go of it then.
    plain.setInstrument (test::makeTestInstrument());
    CHECK (plain.getFilterMemory() == 128 * 2 * ringBytes (192000.0));
    plain.setInstrument (nullptr);
    CHECK (plain.getFilterMemory() == 128 * 2 * ringBytes (192000.0));
    plain.prepare (testRate, testBlockSize);
    CHECK (plain.getFilterMemory() == 32 * 2 * ringBytes (testRate));
}

TEST_CASE ("An instrument given before the sampler is prepared, after, or held as it is prepared at another rate plays 64 voices "
           "through combs, alike")
{
    // A comb as low as it goes reads deep into every voice's ring; the 64 notes, layered, each sound through it.
    auto values = getValues();
    values[Sampler::filterOn] = 1.0f;
    values[Sampler::filterType] = 4.0f; // Comb +
    values[Sampler::cutoff] = 20.0f;
    values[Sampler::resonance] = 0.9f;
    const auto instrument = test::makeTestInstrument();
    std::vector<NoteEvent> chord;

    for (int i = 0; i < 64; ++i)
        chord.push_back (noteOn (i, 30 + i, 0.3f + 0.01f * (float) i));

    const auto playChord = [&] (Sampler& sampler)
    {
        std::vector<int> voicesAfter;
        const auto played = playBoth (sampler, values, 9600, chord, &voicesAfter);
        CHECK (voicesAfter.back() == 64);
        CHECK (sampler.getSlotsInUse() == 128);
        CHECK (peakOf (played.first) > 0.01f);
        CHECK (std::all_of (played.first.begin(), played.first.end(), [] (float sample) { return std::isfinite (sample); }));
        return played;
    };

    const auto madeBefore = std::make_unique<Sampler>(), madeAfter = std::make_unique<Sampler>(), madeAgain = std::make_unique<Sampler>();
    auto& before = *madeBefore;
    before.setInstrument (instrument);
    before.prepare (testRate, testBlockSize);
    const auto first = playChord (before);

    auto& after = *madeAfter;
    after.prepare (testRate, testBlockSize);
    after.setInstrument (instrument);
    CHECK (playChord (after) == first);

    auto& again = *madeAgain;
    again.prepare (testRate, testBlockSize);
    again.setInstrument (instrument);
    playChord (again);
    again.prepare (96000.0, testBlockSize);
    playChord (again);
    again.prepare (testRate, testBlockSize);
    CHECK (playChord (again) == first);
}

TEST_CASE ("Outside Instrument mode, or in it without an instrument, a block goes through the 16 voices and 16 places the other "
           "modes use, and past them only through those still sounding")
{
    auto sampler = makeSampler (nullptr);
    auto classic = getValues();
    classic[Sampler::mode] = 0.0f;
    playInBlocks (*sampler, classic, 512, 256, { noteOn (0, 60) });
    CHECK (sampler->getSlotsInUse() == 32);
    playInBlocks (*sampler, getValues(), 4864, 256, { noteOn (0, 60) }); // Classic's note let go, over its 50 ms release
    CHECK (sampler->getSlotsInUse() == 32);
    CHECK (sampler->getActiveVoices() == 0);
    CHECK (sampler->getFilterMemory() == 32 * 2 * 4096 * sizeof (float));

    // With an instrument: all of them; and a switch away lets those still sounding ring out, then goes through 32 again.
    InstrumentRegion region;
    region.release = 0.05f;
    sampler->setInstrument (test::makeInstrument (makeLevel (96000), region));
    std::vector<NoteEvent> chord;

    for (int i = 0; i < 40; ++i)
        chord.push_back (noteOn (0, 40 + i));

    playInBlocks (*sampler, getValues(), 256, 256, chord);
    CHECK (sampler->getSlotsInUse() == 128);
    CHECK (sampler->getActiveVoices() == 40);
    playInBlocks (*sampler, classic, 256, 256, {});
    CHECK (sampler->getSlotsInUse() > 32);
    playInBlocks (*sampler, classic, 9600, 256, {});
    CHECK (sampler->getSlotsInUse() == 32);
    CHECK (sampler->getActiveVoices() == 0);
}

TEST_CASE ("A block sets the envelopes of the voices that sound, and of no other of its 128 voices and places")
{
    // In Instrument mode with an instrument's memory, none while nothing sounds, one for a note held; in Classic, the same.
    InstrumentRegion region;
    region.release = 0.01f;
    auto sampler = makeSampler (test::makeInstrument (makeLevel (96000), region));
    playInBlocks (*sampler, getValues(), 256, 256, {});
    CHECK (sampler->getSlotsInUse() == 128);
    CHECK (sampler->getVoicesSet() == 0);

    playInBlocks (*sampler, getValues(), 512, 256, { noteOn (0, 60) });
    CHECK (sampler->getActiveVoices() == 1);
    CHECK (sampler->getVoicesSet() == 1);

    playInBlocks (*sampler, getValues(), 4800, 256, { noteOff (0, 60) });
    CHECK (sampler->getActiveVoices() == 0);
    playInBlocks (*sampler, getValues(), 256, 256, {});
    CHECK (sampler->getVoicesSet() == 0);

    auto classic = getValues();
    classic[Sampler::mode] = 0.0f;
    playInBlocks (*sampler, classic, 512, 256, { noteOn (0, 60) });
    CHECK (sampler->getSlotsInUse() == 32);
    CHECK (sampler->getVoicesSet() == 1);
}

TEST_CASE ("An instrument swapped as it plays fades out without a click, and its recordings aren't read once it has")
{
    InstrumentRegion region;
    const auto before = std::make_shared<test::CountingSource> (test::makeSineRecording (440.0, 2.0, testRate));
    const auto after = std::make_shared<test::CountingSource> (test::makeSineRecording (440.0, 2.0, testRate));
    auto sampler = makeSampler (test::makeInstrument (before, region));
    const auto values = getValues();

    auto played = play (*sampler, values, 12000, { noteOn (0, 60) });
    sampler->setInstrument (test::makeInstrument (after, region));
    const auto fading = play (*sampler, values, 2400, {});
    played.insert (played.end(), fading.begin(), fading.end());

    const auto readsWhenFaded = before->reads.load();
    const auto later = play (*sampler, values, 9600, { noteOn (2400, 60) });

    CHECK (largestStep (played) < 0.04f);
    CHECK (peakOf (fading, 400) <= 0.0f);
    CHECK (before->reads.load() == readsWhenFaded);
    CHECK (before->begun.load() == 1);
    CHECK (before->ended.load() == 1);
    CHECK (after->begun.load() == 1); // the next note plays the new one
    CHECK (peakOf (later, 2400 + 1200) > 0.45f);
}

TEST_CASE ("A voice whose recording isn't at hand fades out over a few milliseconds and ends, and is counted")
{
    InstrumentRegion region;
    const auto source = std::make_shared<test::CountingSource> (test::makeSineRecording (440.0, 2.0, testRate));
    auto sampler = makeSampler (test::makeInstrument (source, region));
    const auto values = getValues();

    auto played = play (*sampler, values, 4800, { noteOn (0, 60) });
    CHECK (sampler->getMissedReads() == 0);
    source->refusing = true;
    const auto missed = play (*sampler, values, 2400, {});
    played.insert (played.end(), missed.begin(), missed.end());
    const auto readsWhenEnded = source->reads.load();
    play (*sampler, values, 9600, {});

    CHECK (sampler->getMissedReads() == 1);
    CHECK (largestStep (played) < 0.04f);
    CHECK (peakOf (missed, 240 + 16) <= 0.0f); // 5 ms
    CHECK (source->reads.load() == readsWhenEnded);
    CHECK (source->begun.load() == 1);
    CHECK (source->ended.load() == 1);
    CHECK (sampler->getActiveVoices() == 0);
}

TEST_CASE ("In Instrument mode the sampler's Level, filter and LFO shape what the regions play, and mono glides between keys")
{
    InstrumentRegion region;
    region.rootKey = 60;
    const auto instrument = test::makeInstrument (test::makeSineRecording (8000.0, 2.0, testRate), region);
    auto values = getValues();
    values[Sampler::level] = -6.0206f;
    CHECK (play (*makeSampler (test::makeInstrument (makeLevel (48000), region)), values, 4800, { noteOn (0, 60) })[2400]
           == doctest::Approx (0.25f).epsilon (1.0e-3));

    values = getValues();
    values[Sampler::filterOn] = 1.0f;
    values[Sampler::cutoff] = 500.0f;
    CHECK (peakOf (play (*makeSampler (instrument), values, 9600, { noteOn (0, 60) }), 4800) < 0.01f);

    values = getValues();
    values[Sampler::lfoOn] = 1.0f;
    values[Sampler::lfoTarget] = 2.0f; // Level
    values[Sampler::lfoDepth] = 1.0f;
    const auto swaying = play (*makeSampler (test::makeInstrument (makeLevel (96000), region)), values, 48000, { noteOn (0, 60) });
    CHECK (*std::min_element (swaying.begin() + 4800, swaying.end()) < 0.05f);
    CHECK (*std::max_element (swaying.begin() + 4800, swaying.end()) > 0.45f);

    // Mono: a second key held glides the voice there, playing on: no second voice.
    values = getValues();
    values[Sampler::voiceMode] = 1.0f;
    values[Sampler::glide] = 50.0f;
    std::vector<int> voicesAfter;
    auto sampler = makeSampler (test::makeInstrument (test::makeSineRecording (440.0, 2.0, testRate), region));
    const auto glided = playBoth (*sampler, values, 48000, { noteOn (0, 60), noteOn (9600, 72) }, &voicesAfter).first;
    CHECK (std::all_of (voicesAfter.begin(), voicesAfter.end(), [] (int count) { return count <= 1; }));
    CHECK (std::abs (centsBetween (measureFrequency (glided, 2400, 9600, testRate), 440.0)) < 1.0);
    CHECK (std::abs (centsBetween (measureFrequency (glided, 36000, 48000, testRate), 880.0)) < 1.0);
}

TEST_CASE ("make() refuses more regions or sources than it takes, and puts every field within its range")
{
    const auto source = makeLevel (4800);
    std::vector<InstrumentRegion> most ((size_t) Instrument::maxRegions);
    CHECK (Instrument::make ({ source }, most) != nullptr);
    most.emplace_back();
    CHECK (Instrument::make ({ source }, most) == nullptr);

    std::vector<std::shared_ptr<devices::SampleSource>> sources ((size_t) Instrument::maxSources + 1, source);
    CHECK (Instrument::make (sources, {}) == nullptr);
    sources.pop_back();
    CHECK (Instrument::make (sources, {}) != nullptr);

    InstrumentRegion wild;
    wild.lowKey = -5;
    wild.highKey = 300;
    wild.rootKey = 200;
    wild.keyTracking = std::numeric_limits<float>::quiet_NaN();
    wild.tune = 1.0e9f;
    wild.volume = 60.0f;
    wild.pan = -3.0f;
    wild.start = -10;
    wild.loop = Instrument::Loop::continuous;
    wild.loopStart = 100;
    wild.loopEnd = 120; // shorter than a loop may be
    wild.attack = -1.0f;
    wild.sustain = 2.0f;
    wild.sequenceLength = 0;
    wild.sequencePosition = 9;
    wild.lowChance = 0.8f;
    wild.highChance = 0.2f;
    wild.source = 7; // none such: left out
    InstrumentRegion kept = wild;
    kept.source = 0;

    const auto made = Instrument::make ({ source }, { wild, kept });
    REQUIRE (made->getRegions().size() == 1);
    const auto& region = made->getRegions()[0];
    CHECK (region.lowKey == 0);
    CHECK (region.highKey == 127);
    CHECK (region.rootKey == 127);
    CHECK (region.keyTracking == doctest::Approx (100.0f));
    CHECK (region.tune == doctest::Approx (9600.0f));
    CHECK (region.volume == doctest::Approx (24.0f));
    CHECK (region.pan == doctest::Approx (-1.0f));
    CHECK (region.start == 0);
    CHECK (region.end == 4800);
    CHECK (region.loop == Instrument::Loop::none);
    CHECK (region.attack == doctest::Approx (0.0f));
    CHECK (region.sustain == doctest::Approx (1.0f));
    CHECK (region.sequenceLength == 1);
    CHECK (region.sequencePosition == 1);
    CHECK (region.lowChance == doctest::Approx (0.2f));
    CHECK (region.highChance == doctest::Approx (0.8f));
    CHECK (made->getRegionsOn (64, Instrument::Trigger::keyDown).size() == 1);
    CHECK (made->getRegionsOn (64, Instrument::Trigger::keyUp).empty());
    CHECK (made->getRegionsOn (128, Instrument::Trigger::keyDown).empty());
}

//==============================================================================
TEST_CASE ("The polyphase reader weighs each tap as the windowed sinc worked out at its place does, at every table and place, "
           "on a sample and between")
{
    // Its weights, read one at a time (a recording of a single 1 at a tap), against the kernel worked out in doubles at the
    // place itself, each row's weights adding up to 1 as the reader's do: the same to within a float's rounding on a row of
    // the table, and what a straight line between two rows leaves between them (a few hundred-thousandths), at a place on a
    // sample too, where the sinc's middle tap is its limit, the table's cutoff (it once took 1 there, which put spurs 73 dB
    // under the recording's level beside a tone high in the band).
    using devices::dsp::PolyphaseReader;
    const PolyphaseReader reader;
    const auto bessel = [] (double x)
    {
        auto sum = 1.0, term = 1.0;

        for (int k = 1; k < 80 && term > 1.0e-16 * sum; ++k)
        {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
        }

        return sum;
    };

    auto worst = 0.0;

    for (int table = 0; table < PolyphaseReader::numTables; ++table)
    {
        const auto cutoff = std::exp2 (-table / 12.0);

        // On a row of the table (to within a float's rounding), and between two (to within what the straight line leaves).
        for (const auto& [fraction, within] : { std::pair (0.0, 1.0e-6), std::pair (0.25, 1.0e-6), std::pair (0.5, 1.0e-6),
                                                std::pair (1.0 - 1.0 / PolyphaseReader::phases, 1.0e-6),
                                                std::pair (0.3 / PolyphaseReader::phases, 5.0e-5), std::pair (0.999, 5.0e-5) })
        {
            std::array<double, PolyphaseReader::taps> exact {};
            auto sum = 0.0;

            for (int k = 0; k < PolyphaseReader::taps; ++k)
            {
                const auto x = (double) (k - PolyphaseReader::getTapsBefore (1)) - fraction;
                const auto along = x / PolyphaseReader::zeroCrossings;
                const auto window = std::abs (along) < 1.0 ? bessel (8.0 * std::sqrt (1.0 - along * along)) / bessel (8.0) : 0.0;
                const auto pi = juce::MathConstants<double>::pi;
                const auto sinc = std::abs (x) < 1.0e-12 ? cutoff : std::sin (pi * cutoff * x) / (pi * x);
                exact[(size_t) k] = sinc * window;
                sum += exact[(size_t) k];
            }

            for (int k = 0; k < PolyphaseReader::taps; ++k)
            {
                std::array<float, PolyphaseReader::taps> one {};
                one[(size_t) k] = 1.0f;
                const auto weight = reader.read (one.data(), (float) fraction, { table, 1 });
                INFO ("table " << table << ", place " << fraction << ", tap " << k);
                CHECK (std::abs (weight - exact[(size_t) k] / sum) < within);
                worst = std::max (worst, std::abs (weight - exact[(size_t) k] / sum));
            }
        }
    }

    if (juce::SystemStats::getEnvironmentVariable ("PHAZITE_DEVICE_REPORT", {}).isNotEmpty())
        std::printf ("The reader's weights against the kernel worked out at each place: %.2g at most\n", worst);
}

TEST_CASE ("A pure tone read at any engine's rate from a recording at any rate, three semitones down to two octaves up, has no spur "
           "within 80 dB of the recording's level in the audible band, on the reader's fall too")
{
    // How cleanly it reads between samples (dsp/PolyphaseReader.h): what it reads besides the tone, its images, what folds
    // back and the interpolation's own error, at engines' rates of 44.1, 48 and 96 kHz from recordings at each of them, three
    // semitones down and up, as it is and an octave and two up; each step's worst, an octave of steps at a time (to a step of
    // 1, 2, 4 and 8), in decibels under the recording's level (the tone's, or what is left of it at the top of the band).
    // Past the step from which the reader lets what lies above its narrowest band fold back (6.6 at 44.1 kHz, 7 at 48), a
    // tone within that band reads as cleanly: what the header promises there.
    const auto reporting = juce::SystemStats::getEnvironmentVariable ("PHAZITE_DEVICE_REPORT", {}).isNotEmpty();
    constexpr int order = 14;
    constexpr size_t settled = 2048;
    std::array<double, 4> worstByOctave { -200.0, -200.0, -200.0, -200.0 }, worstOnFall = worstByOctave;
    InstrumentRegion region;
    region.rootKey = 60;

    for (const auto engineRate : { 44100.0, 48000.0, 96000.0 })
    {
        for (const auto recordingRate : { 44100.0, 48000.0, 96000.0 })
        {
            for (const auto frequency : { 1000.0, 9000.0, 15000.0 })
            {
                const auto instrument = test::makeInstrument (test::makeSineRecording (frequency, 4.0, recordingRate, 1, 0.5f), region);

                for (const auto semitones : { -3, 0, 3, 12, 24 })
                {
                    const auto played = frequency * std::exp2 (semitones / 12.0);
                    const auto step = recordingRate / engineRate * std::exp2 (semitones / 12.0);

                    if (played > 19000.0 || (semitones == 0 && juce::exactlyEqual (engineRate, recordingRate)))
                        continue;

                    const auto sound = play (*makeSampler (instrument, engineRate), getValues(), (int) settled + (1 << order),
                                             { noteOn (0, 60 + semitones) });
                    // Against the recording's level: a tone near the top of the band at a step over 1 is turned down by the
                    // table's fall, which keeps what lies above it from folding back, and what the reading adds is measured
                    // against what it was given, not against what the fall left of the tone.
                    auto toneLevel = 0.0, spurAt = 0.0;
                    const auto underTone = getWorstSpur (sound, settled, engineRate, played, order, 0.5, &toneLevel, &spurAt);
                    const auto spur = underTone + std::min (toneLevel, 0.0);
                    const auto octave = (size_t) std::clamp ((int) std::ceil (std::log2 (step) - 1.0e-9), 0, 3);

                    // On the fall: past the edge of the band the voice's table passes whole, its cutoff less half its fall
                    // (Kaiser's estimate for its taps and beta, 0.165 of the recording's Nyquist frequency, stretched as the
                    // table is), where the tone is what the voice's step and the engine's rate choose.
                    const auto choice = devices::dsp::PolyphaseReader::choose (step, engineRate);
                    const auto inTable = frequency / (0.5 * recordingRate) * choice.stretch;
                    const auto onFall = inTable > std::exp2 (-choice.table / 12.0) - 0.165;
                    (onFall ? worstOnFall : worstByOctave)[octave] = std::max ((onFall ? worstOnFall : worstByOctave)[octave], spur);
                    INFO (frequency << " Hz recorded at " << recordingRate << " Hz, " << semitones << " semitones, played at " << engineRate
                                    << " Hz (a step of " << step << "): the worst spur " << spur << " dB, the tone at " << toneLevel
                                    << " dB" << (onFall ? ", on the fall" : ""));
                    CHECK (spur < -80.0);

                    if (reporting)
                        std::printf (
                            "%5.0f Hz at %6.0f Hz, %+3d semitones, at %6.0f Hz, step %.3f: %.1f dB at %.0f Hz, the tone at %.1f dB%s\n",
                            frequency, recordingRate, semitones, engineRate, step, spur, spurAt, toneLevel, onFall ? ", on the fall" : "");
                }
            }
        }
    }

    // What a recording at 96 kHz holds above the audible band, read at 44.1 and 48 kHz at its own pitch and three semitones up
    // (steps of 2.18 and 2.59, 2 and 2.38): none of it folds back.
    const auto ultrasonic =
        test::makeRecording (1, 4 * 96000, 96000.0,
                             [] (int, int i)
                             {
                                 const auto t = juce::MathConstants<double>::twoPi * (double) i / 96000.0;
                                 return (float) (0.3 * std::sin (1000.0 * t) + 0.3 * std::sin (30000.0 * t) + 0.3 * std::sin (41000.0 * t));
                             });

    for (const auto engineRate : { 44100.0, 48000.0 })
    {
        for (const auto semitones : { 0, 3 })
        {
            const auto sound = play (*makeSampler (test::makeInstrument (ultrasonic, region), engineRate), getValues(),
                                     (int) settled + (1 << order), { noteOn (0, 60 + semitones) });
            const auto spur = getWorstSpur (sound, settled, engineRate, 1000.0 * std::exp2 (semitones / 12.0), order);
            INFO ("above the band, at " << engineRate << " Hz, " << semitones << " semitones up: " << spur << " dB");
            CHECK (spur < -80.0);

            if (reporting)
                std::printf ("A 96 kHz recording's 30 and 41 kHz at %.0f Hz, %d semitones up: %.1f dB\n", engineRate, semitones, spur);
        }
    }

    if (reporting)
    {
        std::printf ("The worst spur at a step to 1: %.1f dB, to 2: %.1f dB, to 4: %.1f dB, to 8: %.1f dB\n", worstByOctave[0],
                     worstByOctave[1], worstByOctave[2], worstByOctave[3]);
        std::printf ("And of a tone on the fall: %.1f dB, %.1f dB, %.1f dB, %.1f dB\n", worstOnFall[0], worstOnFall[1], worstOnFall[2],
                     worstOnFall[3]);
    }
}

TEST_CASE ("The spurs' measurement sees a spur put 90 dB under a tone, 1 kHz from it, to within a decibel, at either length")
{
    // So what the spur test finds is the reader's.
    std::vector<float> known (40000);

    for (size_t i = 0; i < known.size(); ++i)
        known[i] = (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 5000.0 * (double) i / testRate)
                            + 0.5 * std::pow (10.0, -90.0 / 20.0)
                                  * std::sin (juce::MathConstants<double>::twoPi * 6000.0 * (double) i / testRate));

    CHECK (getWorstSpur (known, 2048, testRate, 5000.0) == doctest::Approx (-90.0).epsilon (0.012));
    CHECK (getWorstSpur (known, 2048, testRate, 5000.0, 14) == doctest::Approx (-90.0).epsilon (0.012));
}
