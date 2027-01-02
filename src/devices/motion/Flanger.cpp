// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Flanger.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"
#include "devices/dsp/NoteValues.h"

#include <PhaziteText/devices-flanger.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <complex>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::flanger;

    constexpr std::string_view shapes[] = { words::shapes::sine, words::shapes::triangle }; // as the phaser's
    constexpr std::string_view shapeIDs[] = { "Sine", "Triangle" };                         // the names saved in projects

    // Its values, as Motion's map to them (Motion.h), which are what projects save.
    constexpr auto parameters = makeParameterTable<Flanger::numParameters> ({
        { Flanger::delay,
          { .id = "delay",
            .name = words::parameters::delay,
            .minimum = 0.2f,
            .maximum = 25.0f,
            .defaultValue = 3.0f,
            .unit = Unit::milliseconds,
            .midpoint = 2.0f } },
        { Flanger::depth, { .id = "depth", .name = words::parameters::depth, .defaultValue = 0.7f, .unit = Unit::percent } },
        { Flanger::sync, { .id = "sync", .name = words::parameters::sync, .maximum = 1.0f, .defaultValue = 1.0f, .unit = Unit::toggle } },
        { Flanger::division,
          { .id = "division",
            .name = words::parameters::division,
            .maximum = (float) std::size (dsp::noteValueNames) - 1.0f,
            .defaultValue = dsp::twoBarsNoteValue,
            .unit = Unit::choice,
            .choices = dsp::noteValueNames,
            .choiceIDs = dsp::noteValueIDs,
            .choicesAreAScale = true } },
        { Flanger::rate,
          { .id = "rate",
            .name = words::parameters::rate,
            .minimum = 0.05f,
            .maximum = 20.0f,
            .defaultValue = 0.25f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Flanger::shape,
          { .id = "shape",
            .name = words::parameters::shape,
            .maximum = 1.0f,
            .defaultValue = 1.0f,
            .unit = Unit::choice,
            .choices = shapes,
            .choiceIDs = shapeIDs } },
        { Flanger::feedback,
          { .id = "feedback",
            .name = words::parameters::feedback,
            .minimum = -1.0f,
            .maximum = 1.0f,
            .defaultValue = 0.3f,
            .unit = Unit::percent } },
        { Flanger::stereo, { .id = "stereo", .name = words::parameters::stereo, .defaultValue = 0.5f, .unit = Unit::percent } },
        { Flanger::safeBass,
          { .id = "safeBass",
            .name = words::parameters::safeBass,
            .minimum = 20.0f,
            .maximum = 1000.0f,
            .defaultValue = 20.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Flanger::mix, { .id = mixParameterID, .name = words::parameters::mix, .defaultValue = 1.0f, .unit = Unit::percent } },
    });

    constexpr double leastLoss = 0.02;           // what the loop loses each time round at full feedback: 2 %
    constexpr double signGlideSeconds = 0.01;    // the feedback's sign, turning from one side to the other
    constexpr double longestMilliseconds = 25.0; // Motion's longest Delay (Motion.h)

    // The comb, as the comb filter's makeComb() (devices/dsp/CombFilter.h) makes it, with the copy lagging so many
    // milliseconds and the feedback's sign as given (it glides): positive, the comb rings at multiples of 1 / the delay
    // (metallic); negative, it hollows out there. Its notches are as deep at any feedback. Its output is its own: of white
    // noise's power the comb lets through 2 output^2 loss, which an output of loss^-1/2 / 2 keeps at a half, as without
    // feedback, the peaks rising by up to 17 dB. Music falls a little as the feedback rises, by 4 to 5 dB at full, and another
    // make-up would only raise the peaks. (The comb filter's, loss^-1/4 / 2, makes its peaks rise by as much as noise falls,
    // for a note tuned to them, which a sweep has none of: music fell by 12 to 13 dB with it.)
    dsp::CombCoefficients makeComb (std::span<const float> values, double milliseconds, float sign, double sampleRate)
    {
        const auto loss = std::pow (leastLoss, std::clamp (std::abs ((double) values[Flanger::feedback]), 0.0, 1.0));
        dsp::CombCoefficients c;
        c.delay = (float) std::max (2.0, milliseconds * 0.001 * sampleRate);
        c.feedback = (float) ((double) sign * (1.0 - loss));
        c.input = (float) loss;
        c.output = (float) (0.5 / std::sqrt (loss));
        c.sign = sign;
        return c;
    }
} // namespace

const DeviceInfo Flanger::info { .typeID = typeID,
                                 .presetFolder = "Flanger",
                                 .name = words::name,
                                 .kind = DeviceKind::effect,
                                 .family = DeviceFamily::motion,
                                 .parameters = parameters };

double Flanger::getSweptDelay (std::span<const float> values, float lfoValue)
{
    // The LFO's top is the Delay; its bottom, up to five octaves shorter at full depth.
    const auto up = 0.5f * (std::clamp (lfoValue, -1.0f, 1.0f) + 1.0f);
    return (double) values[delay] * std::exp2 (-sweepOctaves * values[depth] * (1.0f - up));
}

std::complex<double> Flanger::getResponse (std::span<const float> values, double milliseconds, double frequency, double rate)
{
    const auto c = makeComb (values, milliseconds, values[feedback] < 0.0f ? -1.0f : 1.0f, rate);
    const auto z = std::polar (1.0, -juce::MathConstants<double>::twoPi * frequency * (double) c.delay / rate);
    auto response = (double) c.output * (double) c.input * (1.0 + (double) c.sign * z) / (1.0 - (double) c.feedback * z);

    // Safe Bass: the comb hears the band above it, and the band below goes around it, added back after it, as process()
    // plays them (SafeBass.h).
    if (SafeBass::isOn (values[safeBass]))
    {
        const auto bands = dsp::Crossover::getResponses (values[safeBass], frequency, rate);
        response = bands.low + bands.high * response;
    }

    return response;
}

double Flanger::getMagnitude (std::span<const float> values, double milliseconds, double frequency, double rate)
{
    return std::abs (getResponse (values, milliseconds, frequency, rate));
}

void Flanger::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate;
    signStep = (float) std::min (2.0, 2.0 * controlStep / (signGlideSeconds * sampleRate));
    lfo.prepare (sampleRate);
    bassSplit.prepare (sampleRate);

    for (auto& comb : combs)
        comb.prepare ((int) std::ceil (longestMilliseconds * 0.001 * sampleRate) + 4);

    reset();
}

void Flanger::reset()
{
    for (auto& comb : combs)
        comb.reset();

    bassSplit.reset();
    lfo.reset();
    sign = 1.0f;
    grid.reset();
}

Played Flanger::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    silenceWhatIsNotSound (block);
    const auto& values = block.parameters;
    const auto numChannels = std::min (block.numChannels, 2);

    if (numChannels <= 0)
        return { .tailSeconds = getTailSeconds() };

    const auto lfoShape = choice<dsp::SyncedLfo::Shape> (values, shape, (int) std::size (shapes));
    const auto offset = 0.5 * (double) values[stereo]; // up to half a cycle, the sides opposite
    const auto targetSign = values[feedback] < 0.0f ? -1.0f : 1.0f;
    bassSplit.startBlock (values[safeBass]);

    // How long it rings, at its longest delay.
    tailSeconds.store (dsp::getRingSeconds (makeComb (values, values[delay], targetSign, sampleRate), sampleRate) + 0.01,
                       std::memory_order_relaxed);

    lfo.startBlock (isOn (values, sync), values[rate], dsp::getNoteLength (values[division]), block.tempo, block.barLength, block.isPlaying,
                    block.beat, block.bars);

    // How far the copy lags as the block starts, for its editor.
    for (int channel = 0; channel < numChannels; ++channel)
        delays[(size_t) channel].set ((float) getSweptDelay (values, lfo.valueAt (lfoShape, channel == 1 ? offset : 0.0)));

    // A control step at a time, on the song's grid of them (dsp/ControlGrid.h).
    grid.startBlock (block.isPlaying, block.songSample);

    for (int start = 0; start < block.numSamples;)
    {
        if (grid.startsStep())
        {
            const auto stepLength = grid.startStep();
            sign += std::clamp (targetSign - sign, -signStep, signStep);
            stepSplits = bassSplit.startStretch (stepLength, grid.getReached());

            for (int channel = 0; channel < numChannels; ++channel)
            {
                const auto milliseconds = getSweptDelay (values, lfo.valueAt (lfoShape, channel == 1 ? offset : 0.0));
                combs[(size_t) channel].setTarget (makeComb (values, milliseconds, sign, sampleRate), stepLength);
            }
        }

        const auto length = grid.take (block.numSamples - start);
        const auto done = grid.getDone();
        const auto splitting = stepSplits;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto& comb = combs[(size_t) channel];
            auto* samples = block.channels[channel] + start;
            auto* dry = block.dry != nullptr ? block.dry[channel] + start : nullptr;

            for (int i = 0; i < length; ++i)
            {
                // Safe Bass: the band below it goes around the comb, and back in after it; the sound the runner mixes in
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

                samples[i] = around + comb.process (in);
            }
        }

        lfo.advance (length);
        grid.advance (length);
        start += length;
    }

    shownPhase.set ((float) lfo.getPhase());

    if (numChannels < 2)
        delays[1].set (delays[0].get());

    return { .tailSeconds = getTailSeconds() };
}
} // namespace phazite::devices
