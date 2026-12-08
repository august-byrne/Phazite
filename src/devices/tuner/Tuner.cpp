// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Tuner.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"

#include <PhaziteText/devices-tuner.h>
#include <algorithm>
#include <cmath>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::tuner;

    // The IDs are saved in projects.
    constexpr auto parameters = makeParameterTable<Tuner::numParameters> ({
        { Tuner::reference,
          { .id = "reference",
            .name = words::parameters::reference,
            .minimum = 415.0f,
            .maximum = 466.0f,
            .defaultValue = 440.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic,
            .help = words::help::reference } },
        { Tuner::mute,
          { .id = "mute",
            .name = words::parameters::mute,
            .maximum = 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::toggle,
            .help = words::help::mute } },
    });
} // namespace

const DeviceInfo Tuner::info { .typeID = typeID,
                               .presetFolder = "Tuner",
                               .name = words::name,
                               .kind = DeviceKind::effect,
                               .family = DeviceFamily::stereo,
                               .parameters = parameters };

Tuner::Note Tuner::findNote (double frequency, double referenceHertz) noexcept
{
    if (frequency <= 0.0 || referenceHertz <= 0.0)
        return {};

    const auto note = 69.0 + 12.0 * std::log2 (frequency / referenceHertz);
    const auto number = (int) std::lround (note);
    return { number, 100.0 * (note - number) };
}

void Tuner::prepare (double sampleRate, int)
{
    muteSamples = std::max (1, (int) std::lround (muteSeconds * sampleRate));
    reset();
}

void Tuner::reset()
{
    muted = 0;
    started = false;
}

Played Tuner::process (const ProcessContext& block)
{
    silenceWhatIsNotSound (block);
    const auto target = isOn (block.parameters, mute) ? muteSamples : 0;

    // Its first block since a reset starts where Mute is.
    if (! started)
    {
        muted = target;
        started = true;
    }

    // All of the sound, to the bit: nothing to do.
    if (muted == 0 && target == 0)
        return restsOnceQuiet;

    for (int i = 0; i < block.numSamples; ++i)
    {
        muted += muted < target ? 1 : (muted > target ? -1 : 0);
        const auto gain = 1.0f - (float) muted / (float) muteSamples;

        for (int channel = 0; channel < block.numChannels; ++channel)
            block.channels[channel][i] *= gain;
    }

    return restsOnceQuiet;
}
} // namespace phazite::devices
