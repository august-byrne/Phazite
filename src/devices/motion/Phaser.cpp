// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Phaser.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"
#include "devices/dsp/NoteValues.h"

#include <PhaziteText/devices-phaser.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <complex>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::phaser;

    constexpr std::string_view notchCounts[] = { "1", "2", "3", "4", "5", "6" };
    constexpr std::string_view shapes[] = { words::shapes::sine, words::shapes::triangle };
    constexpr std::string_view shapeIDs[] = { "Sine", "Triangle" }; // the names saved in projects

    // Its values, as Motion's map to them (Motion.h), which are what projects save.
    constexpr auto parameters = makeParameterTable<Phaser::numParameters> ({
        { Phaser::notches,
          { .id = "notches",
            .name = words::parameters::notches,
            .maximum = 5.0f,
            .defaultValue = 1.0f,
            .unit = Unit::choice,
            .choices = notchCounts,
            .choiceIDs = notchCounts,
            .choicesAreAScale = true } },
        { Phaser::frequency,
          { .id = "frequency",
            .name = words::parameters::frequency,
            .minimum = 50.0f,
            .maximum = 10000.0f,
            .defaultValue = 800.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Phaser::depth, { .id = "depth", .name = words::parameters::depth, .defaultValue = 0.6f, .unit = Unit::percent } },
        { Phaser::sync, { .id = "sync", .name = words::parameters::sync, .maximum = 1.0f, .defaultValue = 1.0f, .unit = Unit::toggle } },
        { Phaser::division,
          { .id = "division",
            .name = words::parameters::division,
            .maximum = (float) std::size (dsp::noteValueNames) - 1.0f,
            .defaultValue = dsp::barNoteValue,
            .unit = Unit::choice,
            .choices = dsp::noteValueNames,
            .choiceIDs = dsp::noteValueIDs,
            .choicesAreAScale = true } },
        { Phaser::rate,
          { .id = "rate",
            .name = words::parameters::rate,
            .minimum = 0.05f,
            .maximum = 20.0f,
            .defaultValue = 0.5f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Phaser::shape,
          { .id = "shape",
            .name = words::parameters::shape,
            .maximum = 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::choice,
            .choices = shapes,
            .choiceIDs = shapeIDs } },
        { Phaser::feedback,
          { .id = "feedback",
            .name = words::parameters::feedback,
            .minimum = -0.85f,
            .maximum = 0.85f,
            .defaultValue = 0.3f,
            .unit = Unit::percent } },
        { Phaser::spacing, { .id = "spacing", .name = words::parameters::spacing, .defaultValue = 0.5f, .unit = Unit::percent } },
        { Phaser::stereo, { .id = "stereo", .name = words::parameters::stereo, .defaultValue = 0.5f, .unit = Unit::percent } },
        { Phaser::safeBass,
          { .id = "safeBass",
            .name = words::parameters::safeBass,
            .minimum = 20.0f,
            .maximum = 1000.0f,
            .defaultValue = 20.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Phaser::mix, { .id = mixParameterID, .name = words::parameters::mix, .defaultValue = 1.0f, .unit = Unit::percent } },
    });

    constexpr float lowestCentre = 20.0f;
    constexpr float sweepOctaves = 2.0f; // each way, at full depth

    int getNotches (std::span<const float> values)
    {
        return std::clamp (choice<int> (values, Phaser::notches) + 1, 1, Phaser::maxNotches);
    }

    // Each all-pass section's Q: at 50 % spacing a half (two first-order stages alike, the classic), wider apart or closer
    // together either side.
    double getQ (std::span<const float> values)
    {
        return 0.5 * std::pow (4.0, 1.0 - 2.0 * (double) values[Phaser::spacing]);
    }

    // The sound and its phased copy, half and half, as the classic phasers mix them: where the copy is in phase (below and
    // above the sweep, and between the notches) the sound keeps its level without feedback, and where it is upside down,
    // the notches, nothing is left. Feedback then raises peaks over that, as a filter's resonance does.
    constexpr float outputGain = 0.5f;
} // namespace

const DeviceInfo Phaser::info { .typeID = typeID,
                                .presetFolder = "Phaser",
                                .name = words::name,
                                .kind = DeviceKind::effect,
                                .family = DeviceFamily::motion,
                                .parameters = parameters };

double Phaser::getSweptCentre (std::span<const float> values, float lfoValue, double rate)
{
    const auto centre = values[frequency] * std::exp2 (sweepOctaves * values[depth] * std::clamp (lfoValue, -1.0f, 1.0f));
    return std::clamp ((double) centre, (double) lowestCentre, 0.45 * rate);
}

std::complex<double> Phaser::getResponse (std::span<const float> values, double centre, double frequency, double rate)
{
    // y = output (x + a), with a = A (x + feedback a): the loop solved at once, as in process().
    const auto section = dsp::makeFilter (dsp::FilterShape::allPass, centre, rate, getQ (values));
    const auto one = dsp::getResponse (section, frequency, rate);
    std::complex<double> stages (1.0, 0.0);

    for (int i = 0; i < getNotches (values); ++i)
        stages *= one;

    const auto g = (double) values[feedback];
    auto response = (double) outputGain * (1.0 + stages / (1.0 - g * stages));

    // Safe Bass: the sections hear the band above it, and the band below goes around them, added back after them, as
    // process() plays them (SafeBass.h).
    if (SafeBass::isOn (values[safeBass]))
    {
        const auto bands = dsp::Crossover::getResponses (values[safeBass], frequency, rate);
        response = bands.low + bands.high * response;
    }

    return response;
}

double Phaser::getMagnitude (std::span<const float> values, double centre, double frequency, double rate)
{
    return std::abs (getResponse (values, centre, frequency, rate));
}

void Phaser::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate;
    lfo.prepare (sampleRate);
    bassSplit.prepare (sampleRate);
    reset();
}

void Phaser::reset()
{
    for (auto& channel : sections)
        for (auto& section : channel)
            section.reset();

    bassSplit.reset();
    lfo.reset();
    grid.reset();
}

double Phaser::getTailSeconds() const
{
    // The notches ring a little, more with feedback: at most about a second.
    return 0.05 + 1.0 * std::abs ((double) shownFeedback.load (std::memory_order_relaxed));
}

Played Phaser::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    silenceWhatIsNotSound (block);
    const auto& values = block.parameters;
    const auto numChannels = std::min (block.numChannels, 2);

    if (numChannels <= 0)
        return { .tailSeconds = getTailSeconds() };

    const auto numSections = getNotches (values);
    const auto q = getQ (values);
    const auto g = values[feedback];
    const auto lfoShape = choice<dsp::SyncedLfo::Shape> (values, shape, (int) std::size (shapes));
    const auto offset = 0.5 * (double) values[stereo]; // up to half a cycle, the sides opposite
    shownFeedback.store (g, std::memory_order_relaxed);
    bassSplit.startBlock (values[safeBass]);

    lfo.startBlock (isOn (values, sync), values[rate], dsp::getNoteLength (values[division]), block.tempo, block.barLength, block.isPlaying,
                    block.beat, block.bars);

    // Where its notches are as the block starts, for its editor.
    for (int channel = 0; channel < numChannels; ++channel)
        centres[(size_t) channel].set ((float) getSweptCentre (values, lfo.valueAt (lfoShape, channel == 1 ? offset : 0.0), sampleRate));

    // A control step at a time, on the song's grid of them (dsp/ControlGrid.h).
    grid.startBlock (block.isPlaying, block.songSample);

    for (int start = 0; start < block.numSamples;)
    {
        if (grid.startsStep())
        {
            stepSplits = bassSplit.startStretch (grid.startStep(), grid.getReached());

            for (int channel = 0; channel < numChannels; ++channel)
            {
                const auto centre = getSweptCentre (values, lfo.valueAt (lfoShape, channel == 1 ? offset : 0.0), sampleRate);
                stepCoefficients[(size_t) channel] = dsp::makeFilter (dsp::FilterShape::allPass, centre, sampleRate, q);
            }
        }

        const auto length = grid.take (block.numSamples - start);
        const auto done = grid.getDone();
        const auto splitting = stepSplits;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto& coefficients = stepCoefficients[(size_t) channel];
            auto& chain = sections[(size_t) channel];
            auto* samples = block.channels[channel] + start;
            auto* dry = block.dry != nullptr ? block.dry[channel] + start : nullptr;

            for (int i = 0; i < length; ++i)
            {
                // Safe Bass: the band below it goes around the effect, and back in after it; the sound the runner mixes in
                // is split and added up again, to stay in phase with the two (SafeBass.h).
                const auto x = samples[i];
                auto in = x, around = 0.0f;

                if (splitting)
                {
                    const auto parts = bassSplit.split (channel, x, done + i);
                    in = parts.through;
                    around = parts.around;

                    if (dry != nullptr)
                        dry[i] = parts.dry;
                }

                // What comes out of the sections goes back in at once: they will put out gain * w + offset for what goes
                // in, w = in + g * that, so the loop is solved for this sample before they take it.
                auto gain = 1.0f, instantOffset = 0.0f;

                for (int s = 0; s < numSections; ++s)
                {
                    const auto instant = chain[(size_t) s].getInstant (coefficients);
                    instantOffset = instant.gain * instantOffset + instant.offset;
                    gain *= instant.gain;
                }

                auto y = in + g * (gain * in + instantOffset) / (1.0f - g * gain);

                for (int s = 0; s < numSections; ++s)
                    y = chain[(size_t) s].process (y, coefficients);

                samples[i] = around + outputGain * (in + y);
            }
        }

        lfo.advance (length);
        grid.advance (length);
        start += length;
    }

    shownPhase.set ((float) lfo.getPhase());

    if (numChannels < 2)
        centres[1].set (centres[0].get());

    return { .tailSeconds = getTailSeconds() };
}
} // namespace phazite::devices
