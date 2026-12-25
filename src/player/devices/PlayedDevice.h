// SPDX-License-Identifier: AGPL-3.0-or-later
// One of Phazite's own devices as the engine plays it, for its editor's displays: what goes into it and comes out, its DSP, and
// what a synth's oscillators play. The device as the song holds it is its handle (DeviceHandle.h), by which it is asked for
// here. None while the engine doesn't play the song, for another device, and once it is gone: ask each time, and never keep the
// pointer. Message thread.
#pragma once

#include "devices/core/DeviceScope.h"
#include "devices/core/Processor.h"
#include "devices/wavetable/Wavetable.h"
#include "model/devices/DeviceHandle.h"

#include <memory>

namespace phazite
{
// What goes into the device and comes out (devices/core/DeviceScope.h).
devices::DeviceScope* findScope (const DeviceHandle&);

// The device's DSP, for an editor's lock-free reads; and as its own type, none for a device of another.
devices::Processor* findProcessor (const DeviceHandle&);

template <typename DeviceProcessor>
DeviceProcessor* findProcessor (const DeviceHandle& device)
{
    return dynamic_cast<DeviceProcessor*> (findProcessor (device));
}

// The table one of a synth's oscillators plays, for drawing it; the one the song names (DeviceHandle::getWavetable()) while the
// engine plays none.
std::shared_ptr<const devices::Wavetable> findPlayedWavetable (const DeviceHandle&, int osc);
} // namespace phazite
