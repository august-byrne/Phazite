// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Amp.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"

#include <PhaziteText/devices-amp.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::amp;

    constexpr float mostTone = 12.0f;

    // The IDs are saved in projects.
    constexpr auto parameters = makeParameterTable<Amp::numParameters> ({
        { Amp::inputGain,
          { .id = "inputGain",
            .name = words::parameters::inputGain,
            .minimum = -24.0f,
            .maximum = 24.0f,
            .defaultValue = 0.0f,
            .unit = Unit::decibels } },
        { Amp::gate, { .id = "gate", .name = words::parameters::gate, .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::toggle } },
        { Amp::gateThreshold,
          { .id = "gateThreshold",
            .name = words::parameters::gateThreshold,
            .minimum = -90.0f,
            .maximum = 0.0f,
            .defaultValue = -60.0f,
            .unit = Unit::decibels } },
        { Amp::gateRelease,
          { .id = "gateRelease",
            .name = words::parameters::gateRelease,
            .minimum = 10.0f,
            .maximum = 1000.0f,
            .defaultValue = 100.0f,
            .unit = Unit::milliseconds,
            .midpoint = 100.0f } },
        { Amp::bass,
          { .id = "bass",
            .name = words::parameters::bass,
            .minimum = -mostTone,
            .maximum = mostTone,
            .defaultValue = 0.0f,
            .unit = Unit::decibels } },
        { Amp::middle,
          { .id = "middle",
            .name = words::parameters::middle,
            .minimum = -mostTone,
            .maximum = mostTone,
            .defaultValue = 0.0f,
            .unit = Unit::decibels } },
        { Amp::treble,
          { .id = "treble",
            .name = words::parameters::treble,
            .minimum = -mostTone,
            .maximum = mostTone,
            .defaultValue = 0.0f,
            .unit = Unit::decibels } },
        { Amp::cabinet,
          { .id = "cabinet", .name = words::parameters::cabinet, .maximum = 1.0f, .defaultValue = 1.0f, .unit = Unit::toggle } },
        { Amp::outputGain,
          { .id = "outputGain",
            .name = words::parameters::outputGain,
            .minimum = -36.0f,
            .maximum = 24.0f,
            .defaultValue = 0.0f,
            .unit = Unit::decibels } },
    });

    constexpr double smoothingSeconds = 0.01; // how long a change of a gain takes, about
    constexpr double cabinetGlide = 0.005;    // and of the cabinet's switch: gone in 20 ms or so
    constexpr float landing = 1.0e-5f;        // how near a glide comes before it lands on what it goes to
    constexpr float quietestGate = 1.0e-5f;   // -100 dB: shut
    constexpr double middleQ = 0.7, shelfQ = 0.70710678;

    // Room past the response's own end for the steps its length is counted in (ImpulseSpace::getKey(): a hundredth of it).
    constexpr double cabinetRoom = 1.02;

    float getSmoothing (double seconds, double sampleRate)
    {
        return (float) (1.0 - std::exp (-1.0 / (seconds * sampleRate)));
    }
} // namespace

const DeviceInfo Amp::info { .typeID = typeID,
                             .presetFolder = "Amp",
                             .name = words::name,
                             .kind = DeviceKind::effect,
                             .family = DeviceFamily::drive,
                             .parameters = parameters };

Amp::Amp()
    : cabinetSpace (cabinetSeconds * cabinetRoom)
{
}

ImpulseSpace::Recipe Amp::getCabinetRecipe() noexcept
{
    return { .source = impulse::Source::sound, .decay = (float) cabinetSeconds, .size = 0.5f };
}

void Amp::setCabinet (std::shared_ptr<const impulse::Sound> sound)
{
    hasCabinet.store (sound != nullptr);
    cabinetSpace.setSound (std::move (sound));
}

void Amp::releaseUnused()
{
    captureStage.releaseUnused();
    cabinetSpace.releaseUnused();
}

int Amp::getLatencySamplesFor (std::span<const float>) const
{
    return captureStage.getWantedLatency();
}

void Amp::takeValuesBeforePrepare (std::span<const float> values)
{
    cabinetWanted = values.size() >= (size_t) numParameters && isOn (values, cabinet) && hasCabinet.load();
}

void Amp::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate;
    smoothing = getSmoothing (smoothingSeconds, sampleRate);
    cabinetSmoothing = getSmoothing (cabinetGlide, sampleRate);
    openStep = getSmoothing (gateOpenSeconds, sampleRate);
    holdSamples = std::max (1, (int) std::lround (gateHoldSeconds * sampleRate));
    captureStage.prepare (sampleRate);
    cabinetSpace.prepare (sampleRate, cabinetWanted);
    tailSeconds.store (0.0f);
    reset();
}

void Amp::reset()
{
    for (auto* glide : { &inputLevel, &outputLevel, &cabinetShare })
        glide->reset();

    for (auto& tone : tones)
        tone.reset();

    for (auto& side : toneStates)
        for (auto& filter : side)
            filter.reset();

    gateGain = 0.0f;
    gateHeld = 0;
    gateStarted = false;
    tonesMade = false;
    cabinetPlays = false;
    captureStage.reset();
    cabinetSpace.reset();
}

void Amp::playGate (float* const* channels, int numChannels, int from, int length, std::span<const float> values) noexcept
{
    const auto targetGain = dsp::decibelsToGain (values[inputGain]);
    const auto gates = isOn (values, gate);
    const auto opens = dsp::decibelsToGain (values[gateThreshold]);
    const auto closes = opens * gateCloses;
    const auto fall = std::pow (10.0f, (float) (-3.0 / (std::max (0.001, values[gateRelease] * 0.001) * sampleRate)));
    inputLevel.aim (targetGain);

    // A gate that is on starts shut, and one that is off, open.
    if (! gateStarted)
    {
        gateGain = gates ? 0.0f : 1.0f;
        gateStarted = true;
    }

    auto loudest = 0.0f;

    for (int i = from; i < from + length; ++i)
    {
        inputLevel.stepAndLand (targetGain, smoothing, landing);
        auto level = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            channels[channel][i] *= inputLevel.value;
            level = std::max (level, std::abs (channels[channel][i]));
        }

        loudest = std::max (loudest, level);

        if (level > opens || (gateHeld > 0 && level > closes))
            gateHeld = holdSamples;
        else if (gateHeld > 0)
            --gateHeld;

        if (! gates || gateHeld > 0)
        {
            gateGain += (1.0f - gateGain) * openStep;

            if (gateGain > 1.0f - landing)
                gateGain = 1.0f;
        }
        else
        {
            gateGain = gateGain > quietestGate ? gateGain * fall : 0.0f;
        }

        for (int channel = 0; channel < numChannels; ++channel)
            channels[channel][i] *= gateGain;
    }

    inputPeak.raise (loudest);
    gateOpening.set (gateGain);
}

void Amp::playTone (float* const* channels, int numChannels, int from, int length, std::span<const float> values) noexcept
{
    const std::array<float, numTones> targets { values[bass], values[middle], values[treble] };

    for (int done = 0; done < length; done += toneStep)
    {
        const auto count = std::min (toneStep, length - done);

        // The gains glide in decibels, and the filters are made again where one has moved.
        const auto share = 1.0f - std::pow (1.0f - smoothing, (float) count);
        auto moved = ! tonesMade;

        for (size_t tone = 0; tone < tones.size(); ++tone)
        {
            tones[tone].aim (targets[tone]);
            tones[tone].stepAndLand (targets[tone], share, 0.001f);
            moved = moved || ! tones[tone].isAt (toneMade[tone]);
            toneMade[tone] = tones[tone].value;
        }

        if (moved)
        {
            toneFilters[0] = dsp::makeFilter (dsp::FilterShape::lowShelf, bassFrequency, sampleRate, shelfQ, toneMade[0]);
            toneFilters[1] = dsp::makeFilter (dsp::FilterShape::bell, middleFrequency, sampleRate, middleQ, toneMade[1]);
            toneFilters[2] = dsp::makeFilter (dsp::FilterShape::highShelf, trebleFrequency, sampleRate, shelfQ, toneMade[2]);
            tonesMade = true;
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto& states = toneStates[(size_t) channel];
            auto* samples = channels[channel] + from + done;

            for (int i = 0; i < count; ++i)
            {
                auto sample = samples[i];

                for (size_t tone = 0; tone < states.size(); ++tone)
                    sample = states[tone].process (sample, toneFilters[tone]);

                samples[i] = sample;
            }
        }
    }
}

void Amp::playCabinet (float* const* channels, int numChannels, int from, int length, bool isSwitchedOn, bool rendering) noexcept
{
    const auto wanted = isSwitchedOn && hasCabinet.load (std::memory_order_relaxed);

    if (! wanted && cabinetShare.isAt (0.0f))
    {
        cabinetSpace.leave();
        cabinetPlays = false;
        return;
    }

    // Off a while and on again: nothing of what it heard before.
    if (! cabinetPlays)
        cabinetSpace.reset();

    cabinetPlays = true;
    const float* const in[] = { channels[0] + from, numChannels > 1 ? channels[1] + from : channels[0] + from };
    float* const out[] = { cabinetOut[0].data(), cabinetOut[1].data() };
    cabinetSpace.process (in, out, numChannels, length, getCabinetRecipe(), rendering);

    // The sound as it is until its response is made, then through it. The Reverb's even level is a quiet one; a cabinet's
    // is made as loud as what comes in.
    const auto makeup = (float) (1.0 / std::sqrt (impulse::targetEnergy));
    const auto target = wanted && cabinetSpace.getSeconds() > 0.0 ? 1.0f : 0.0f;
    cabinetShare.aim (target);

    for (int i = 0; i < length; ++i)
    {
        cabinetShare.stepAndLand (target, cabinetSmoothing, landing);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto& sample = channels[channel][from + i];
            sample += cabinetShare.value * (makeup * cabinetOut[(size_t) channel][(size_t) i] - sample);
        }
    }
}

Played Amp::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    silenceWhatIsNotSound (block);
    const auto& values = block.parameters;
    const auto numChannels = std::min (block.numChannels, 2);

    if (numChannels <= 0)
        return { .tailSeconds = getTailSeconds() };

    const auto targetOutput = dsp::decibelsToGain (values[outputGain]);
    const auto hasSwitchedOn = isOn (values, cabinet);
    outputLevel.aim (targetOutput);

    for (int from = 0; from < block.numSamples; from += chunk)
    {
        const auto length = std::min (chunk, block.numSamples - from);
        playGate (block.channels, numChannels, from, length, values);
        float* const part[] = { block.channels[0] + from, numChannels > 1 ? block.channels[1] + from : nullptr };
        captureStage.process (part, numChannels, length, block.isRendering);
        playTone (block.channels, numChannels, from, length, values);
        playCabinet (block.channels, numChannels, from, length, hasSwitchedOn, block.isRendering);

        for (int i = from; i < from + length; ++i)
        {
            outputLevel.stepAndLand (targetOutput, smoothing, landing);

            for (int channel = 0; channel < numChannels; ++channel)
                block.channels[channel][i] *= outputLevel.value;
        }
    }

    tailSeconds.store (cabinetPlays ? (float) cabinetSpace.getSeconds() : 0.0f, std::memory_order_relaxed);
    return { .tailSeconds = getTailSeconds() };
}
} // namespace phazite::devices
