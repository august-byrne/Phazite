// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Effects.h"

#include "devices/age/Age.h"
#include "devices/delay/Delay.h"
#include "devices/dynamics/Compressor.h"
#include "devices/dynamics/Limiter.h"
#include "devices/dynamics/Multiband.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "devices/motion/Motion.h"
#include "devices/reverb/Reverb.h"
#include "devices/saturation/Saturator.h"
#include "devices/stereo/Stereo.h"
#include "engine/nodes/DeviceRunner.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace phazite::soundkit
{
namespace
{
    constexpr int blockSize = 512;

    template <typename Device>
    std::unique_ptr<devices::Processor> makeDevice()
    {
        return std::make_unique<Device>();
    }

    template <typename Device>
    Effect describeDevice()
    {
        return { .info = &Device::info, .make = &makeDevice<Device>, .values = {} };
    }

    juce::String toString (std::string_view text)
    {
        return juce::String::fromUTF8 (text.data(), (int) text.size());
    }

    Effect findDevice (const juce::String& name)
    {
        for (auto& device :
             std::array { describeDevice<devices::Age>(), describeDevice<devices::Compressor>(), describeDevice<devices::Delay>(),
                          describeDevice<devices::Equalizer>(), describeDevice<devices::FilterEffect>(), describeDevice<devices::Limiter>(),
                          describeDevice<devices::Motion>(), describeDevice<devices::Multiband>(), describeDevice<devices::Reverb>(),
                          describeDevice<devices::Saturator>(), describeDevice<devices::Stereo>() })
            if (toString (device.info->presetFolder) == name)
                return device;

        fail ("No effect \"" + name + "\"");
    }

    float readValue (const devices::ParameterInfo& parameter, const juce::var& value, const juce::String& where)
    {
        if (parameter.unit == devices::Unit::choice)
        {
            const auto choice = devices::findChoice (parameter, value.toString().toStdString());

            if (! choice.has_value())
                fail (where + " has no choice \"" + value.toString() + "\"");

            return parameter.minimum + (float) *choice;
        }

        if (! (value.isInt() || value.isInt64() || value.isDouble()))
            fail (where + " needs a number");

        const auto number = (float) (double) value;

        if (number < parameter.minimum || number > parameter.maximum)
            fail (where + " goes from " + juce::String (parameter.minimum) + " to " + juce::String (parameter.maximum) + ", not to "
                  + juce::String (number));

        return devices::constrain (parameter, number);
    }

    // An effect as the engine plays it in a render, the song at its start and going on at a tempo.
    class Playing
    {
    public:
        Playing (const Effect& e, double bpm)
            : effect (e),
              tempo (bpm),
              runner (*e.info, e.make())
        {
            // Its values first, as the player gives them to a device it makes: some, a linear phase or a lookahead, are read
            // only then, and its latency depends on them.
            runner.getProcessor().takeValuesBeforePrepare (effect.values);
            runner.prepare (rate, blockSize);
        }

        int getLatency() const { return runner.getLatencySamples(); }

        // Plays a sound through it, in stereo, in place.
        void play (Buffer& sound)
        {
            const auto beatsPerSample = tempo / (60.0 * rate);

            for (int start = 0; start < sound.getNumSamples(); start += blockSize)
            {
                const auto length = juce::jmin (blockSize, sound.getNumSamples() - start);
                engine::DeviceRunner::Block block;
                block.values = effect.values;
                block.isPlaying = block.isRendering = true;
                block.valuesChanged = played == 0;
                block.tempo = tempo;
                block.beat = block.automationBeat = (double) played * beatsPerSample;
                block.bars = block.beat / 4.0;
                block.barStart = std::floor (block.bars) * 4.0;
                block.songSample = block.sample = played;
                block.beatsPerSample = beatsPerSample;
                block.barsPerSample = beatsPerSample / 4.0;
                runner.process (sound, start, length, block);
                played += length;
            }
        }

        // How long it rings on, which it knows once it has played with its values.
        double getTailSeconds()
        {
            auto silence = makeSilence (blockSize);
            play (silence);
            return runner.getTailSeconds();
        }

    private:
        const Effect& effect;
        double tempo;
        engine::DeviceRunner runner;
        std::int64_t played = 0;
    };

    // One effect over a sound in stereo, in place; whatever it plays late is moved back to where it came in, so that the
    // last samples, as many as its latency, are lost.
    void playOne (Buffer& sound, const Effect& effect, double bpm)
    {
        Playing playing (effect, bpm);
        const auto latency = playing.getLatency(), length = sound.getNumSamples();
        sound.setSize (2, length + latency, true, true);
        playing.play (sound);

        if (latency > 0)
            sound = slice (sound, latency, length);
    }
} // namespace

std::vector<Effect> readEffects (const juce::var& list)
{
    std::vector<Effect> effects;

    if (list.isVoid())
        return effects;

    const auto* entries = list.getArray();

    if (entries == nullptr)
        fail ("\"effects\" is a list: " + juce::JSON::toString (list, true));

    for (const auto& entry : *entries)
    {
        const auto* properties = entry.getDynamicObject();

        if (properties == nullptr)
            fail ("An effect is a device with its parameters: " + juce::JSON::toString (entry, true));

        auto effect = findDevice (entry["device"].toString());

        for (const auto& parameter : effect.info->parameters)
            effect.values.push_back (parameter.defaultValue);

        for (const auto& property : properties->getProperties())
        {
            const auto name = property.name.toString();

            if (name == "device")
                continue;

            const auto index = devices::findParameter (*effect.info, name.toStdString());

            if (index < 0)
                fail (entry["device"].toString() + " has no parameter \"" + name + "\"");

            effect.values[(size_t) index] =
                readValue (effect.info->parameters[(size_t) index], property.value, entry["device"].toString() + "'s \"" + name + "\"");
        }

        effects.push_back (std::move (effect));
    }

    return effects;
}

Buffer playThrough (Buffer sound, const std::vector<Effect>& effects, double bpm, double tailSeconds)
{
    if (effects.empty())
        return sound;

    auto tail = 0.0;

    for (const auto& effect : effects)
        tail += Playing (effect, bpm).getTailSeconds();

    sound = inStereo (std::move (sound));
    sound.setSize (2, sound.getNumSamples() + toSamples (juce::jlimit (0.05, tailSeconds, tail)), true, true);

    for (const auto& effect : effects)
        playOne (sound, effect, bpm);

    return sound;
}

Buffer playRound (const Buffer& loop, const std::vector<Effect>& effects, double bpm)
{
    if (effects.empty())
        return loop;

    // At least one round before the one that is kept, and as many as cover the effects' tails and the slow side of a
    // compressor or a limiter; and a little after it, which closes the seam.
    constexpr auto settleSeconds = 6.0, seamSeconds = 0.008;
    const auto length = loop.getNumSamples();
    const auto before = juce::jmax (1, (int) std::ceil (settleSeconds * rate / length));
    const auto seam = juce::jmin (length, toSamples (seamSeconds));
    const auto round = inStereo (loop);
    auto sound = makeSilence (length * (before + 1) + seam);

    for (int start = 0; start < sound.getNumSamples(); start += length)
        for (int channel = 0; channel < 2; ++channel)
            sound.copyFrom (channel, start, round, channel, 0, juce::jmin (length, sound.getNumSamples() - start));

    for (const auto& effect : effects)
        playOne (sound, effect, bpm);

    return closeLoop (slice (sound, length * before, length + seam), length, seamSeconds, true);
}

juce::StringArray getNames (const std::vector<Effect>& effects)
{
    juce::StringArray names;

    for (const auto& effect : effects)
        names.addIfNotAlreadyThere (toString (effect.info->presetFolder));

    return names;
}
} // namespace phazite::soundkit
