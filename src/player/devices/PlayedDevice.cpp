// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PlayedDevice.h"
#include "devices/synth/Synth.h"
#include "engine/nodes/DeviceNode.h"
#include "model/devices/internal/DeviceHandle.h"
#include "player/playback/internal/PlaybackSession.h"

#include <cstdint>

namespace phazite
{
namespace
{
    // What plays the device, in the plans of the song the engine plays.
    engine::DeviceRunner* findRunner (const DeviceHandle& device)
    {
        if (auto* song = findSong (device))
            if (auto* session = findPlayingSession (*song))
                if (auto* node = session->getPlayer().findDevice ((std::int64_t) findDeviceID (device).getRaw()))
                    return &node->getRunner();

        return nullptr;
    }
} // namespace

devices::DeviceScope* findScope (const DeviceHandle& device)
{
    auto* runner = findRunner (device);
    return runner != nullptr ? &runner->getScope() : nullptr;
}

devices::Processor* findProcessor (const DeviceHandle& device)
{
    auto* runner = findRunner (device);
    return runner != nullptr ? &runner->getProcessor() : nullptr;
}

std::shared_ptr<const devices::Wavetable> findPlayedWavetable (const DeviceHandle& device, int osc)
{
    const auto* synth = findProcessor<devices::Synth> (device);

    if (synth == nullptr || ! juce::isPositiveAndBelow (osc, devices::Synth::numOscillators))
        return device.getWavetable (osc);

    return synth->getTable (osc);
}
} // namespace phazite
