// SPDX-License-Identifier: AGPL-3.0-or-later
// What the song player's own .cpp files share (SongPlayer.h). What each of them has:
//   - SongPlayer.cpp: what the player hears of the song and takes of it at once, and a plan compiled from the channels' notes,
//     devices, containers and modulation.
//   - SongPlayerFaders.cpp: which channels are heard, and how loud.
//   - SongPlayerCurves.cpp: automation's curves.
//   - SongPlayerAudio.cpp: the audio clips and their files.
//   - SongPlayerRouting.cpp: the channels' order, what plays into each, and the delays that line them up.
#pragma once

#include "SongPlayer.h"
#include "model/base/internal/DevicesArea.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/TrackSwitchesValue.h"
#include "model/base/internal/TracksValue.h"

#include <atomic>
#include <cstdint>

namespace phazite
{
struct SongPlayer::HeldTracks
{
    SongTracks tracks {};
    TrackSwitches switches {};
};

namespace songPlayerInternal
{
    // A channel's ID as the plans key it: a track's raw ID (the master's is 0, which no track's is).
    inline std::int64_t getChannelKey (const TrackValue& channel)
    {
        return channel.isMaster() ? 0 : (std::int64_t) channel.id.getRaw();
    }

    // Whether a value is a device's, of Phazite's own or a plug-in (not a container nor a chain).
    inline bool isDeviceForm (const DeviceValue& value)
    {
        return value.form == DeviceValue::Form::own || value.form == DeviceValue::Form::plugin;
    }

    // The place of what a channel holds (a track's by its ID, the master's by its flag), as the devices' area lists it.
    inline DevicePlace getChannelPlaceOf (const TrackValue& channel)
    {
        return makeChannelPlace (channel.id, channel.isMaster());
    }

    // Each item of a channel's list in the devices' values, in its order (a device, or a container, which holds the rest).
    template <typename Each>
    void forEachOnChannel (const SongDevices& all, const TrackValue& channel, Each&& each)
    {
        if (const auto* list = all.findList (getChannelPlaceOf (channel)))
            for (const auto id : *list)
                if (const auto* value = all.find (id))
                    each (*value);
    }

    // What a container holds (its chains) or a chain (its devices), in their order, each as the values hold it.
    template <typename Each>
    void forEachInside (const SongDevices& all, const DeviceValue& owner, Each&& each)
    {
        const auto* list = owner.form == DeviceValue::Form::container ? all.chains.find (owner.id.getRaw())
                           : owner.form == DeviceValue::Form::chain   ? all.chainDevices.find (owner.id.getRaw())
                                                                      : nullptr;

        if (list != nullptr)
            for (const auto id : *list)
                if (const auto* value = all.find (id))
                    each (*value);
    }

    // The clips looked at to know whether a track's notes or audio are kept (SongPlayer::countClipsLooked()).
    extern std::atomic<std::uint64_t> clipsLooked;
} // namespace songPlayerInternal
} // namespace phazite
