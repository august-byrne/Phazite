// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Devices.h"
#include "devices/age/Age.h"
#include "devices/delay/Delay.h"
#include "devices/drums/DrumSampler.h"
#include "devices/dynamics/Compressor.h"
#include "devices/dynamics/Limiter.h"
#include "devices/dynamics/Multiband.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "devices/fm/FmSynth.h"
#include "devices/motion/Motion.h"
#include "devices/pitch/Pitch.h"
#include "devices/reverb/Reverb.h"
#include "devices/sampler/Sampler.h"
#include "devices/saturation/Saturator.h"
#include "devices/stereo/Stereo.h"
#include "devices/synth/Synth.h"
#include "devices/time/Time.h"
#include "devices/tuner/Tuner.h"
#include "devices/vocoder/Vocoder.h"

#include <array>
#include <cstddef>
#include <deque>
#include <iterator>
#include <memory>
#include <mutex>

namespace phazite
{
namespace
{
    struct OwnDevice
    {
        const devices::DeviceInfo* info;
        std::unique_ptr<devices::Processor> (*create)();
    };

    template <typename Device>
    constexpr OwnDevice own()
    {
        return { &Device::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<Device>(); } };
    }

    // Phazite's own devices, in the order menus list them: the instruments, then the effects by what they do (tone,
    // dynamics, colour, space, motion and time, the voice, and the utilities, Stereo and the Tuner, last).
    constexpr OwnDevice ownDevices[] = {
        own<devices::Synth>(),     own<devices::FmSynth>(),      own<devices::Sampler>(),    own<devices::DrumSampler>(),
        own<devices::Equalizer>(), own<devices::FilterEffect>(), own<devices::Compressor>(), own<devices::Multiband>(),
        own<devices::Limiter>(),   own<devices::Saturator>(),    own<devices::Age>(),        own<devices::Delay>(),
        own<devices::Reverb>(),    own<devices::Motion>(),       own<devices::Time>(),       own<devices::Vocoder>(),
        own<devices::Pitch>(),     own<devices::Stereo>(),       own<devices::Tuner>(),
    };

    constexpr auto ownInfos = []
    {
        std::array<const devices::DeviceInfo*, std::size (ownDevices)> infos {};

        for (std::size_t i = 0; i < infos.size(); ++i)
            infos[i] = ownDevices[i].info;

        return infos;
    }();

    // The types tests register (registerDeviceType()), which the message thread adds to while another thread may look for one:
    // the history's, whose checks of a song read from the versions ask a device's parameters (model/project/SongLoader.cpp:
    // makeDocumentConsistent()), even one that outlived an earlier test case. Under a lock, which only a look past Phazite's own
    // devices takes, never on the audio thread (only the model looks); in a deque, whose elements stay where they are as
    // more come.
    struct Registered
    {
        std::mutex lock;
        std::deque<OwnDevice> devices;
    };

    Registered& getRegistered()
    {
        static Registered registered;
        return registered;
    }

    const OwnDevice* findOwn (std::string_view typeID)
    {
        for (const auto& device : ownDevices)
            if (device.info->typeID == typeID)
                return &device;

        auto& registered = getRegistered();
        const std::scoped_lock held (registered.lock);

        for (const auto& device : registered.devices)
            if (device.info->typeID == typeID)
                return &device;

        return nullptr;
    }
} // namespace

std::span<const devices::DeviceInfo* const> getOwnDevices()
{
    return ownInfos;
}

const devices::DeviceInfo* findOwnDevice (std::string_view typeID)
{
    const auto* device = findOwn (typeID);
    return device != nullptr ? device->info : nullptr;
}

std::unique_ptr<devices::Processor> createOwnDevice (std::string_view typeID)
{
    const auto* device = findOwn (typeID);
    return device != nullptr ? device->create() : nullptr;
}

void registerDeviceType (const devices::DeviceInfo& info, DeviceFactory create)
{
    if (findOwn (info.typeID) != nullptr)
        return;

    auto& registered = getRegistered();
    const std::scoped_lock held (registered.lock);
    registered.devices.push_back ({ &info, create });
}
} // namespace phazite
