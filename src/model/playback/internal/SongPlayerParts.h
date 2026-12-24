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
#include "model/arrangement/internal/AudioClips.h"
#include "model/base/internal/DevicesArea.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/TrackSwitchesValue.h"
#include "model/base/internal/TracksValue.h"

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace phazite
{
struct SongPlayer::HeldTracks
{
    SongTracks tracks {};
    TrackSwitches switches {};
};

// What one compile of a plan holds of its own (SongPlayer::compile()): made as it starts, handed to what it calls, and gone
// with it. What the next compile compares with, what plays on from plan to plan and what is read between plans are the
// player's (SongPlayer.h).
struct SongPlayer::Compiling
{
    const std::optional<Live>& live; // what plays live, as the session sees it: none in a render
    Changes changes {};              // since the plan before, taken whole as the compile starts
    bool afresh = false;             // no path the plan has is new to a song that plays
    bool realigned = false;          // a path of the plan was lined up otherwise in the last

    bool isLive() const { return live.has_value(); }
    bool isLowLatency() const { return live.has_value() && live->lowLatency; }
    bool isArmed (TrackID track) const { return live.has_value() && live->armed.contains (track); }

    // What the plan plays of what the player keeps, each by its key there; compile() lets go of the rest as it ends. The
    // devices, modulators, sends' levels, containers and chains; the tracks' notes and audio clips; the clips' places in their
    // files; the files, and by their paths the sources of the renders it plays (fileKeys); the paths, those that need no delay
    // too; and the outputs of pads on mixer channels of their own.
    std::set<std::int64_t> usedDevices {}, usedModulators {}, usedSends {}, usedContainers {}, usedChains {}, usedNotes {}, usedRegions {};
    std::set<juce::String> usedFiles {}, usedSources {};
    std::set<PathKey> usedDelays {};
    std::set<std::pair<std::int64_t, int>> usedPartOutputs {};

    // The tracks, by their IDs, where the clips or their notes differ from those the last compile read (findTracksChanged()).
    std::set<std::int64_t> clipsChangedOn {}, notesChangedOn {};

    // The files the disk was asked about, by their paths, each at most once (getFileKey()); whether one's key was found
    // changed; and the tracks whose audio the plan kept, or made without asking the disk again about their files, with their
    // values, which compile() makes again then. And the song's tempo as clips' places need it, read once, if a track's audio is
    // placed again.
    std::set<juce::String> askedForPlan {};
    bool filesChangedForPlan = false;
    std::vector<std::pair<std::int64_t, TrackValue>> trustedForPlan {};
    std::optional<ClipTempo> clipTempo {};

    // Each send's modulation, by its ID, from its channel's modulators, which the strip it goes to takes.
    std::map<std::int64_t, std::vector<engine::Plan::Route>> sendModulation {};

    // The paths that read a strip's tap, each its tap and whether it is new; and the output of the pad a tap is of.
    struct TappedPath
    {
        TapKey tap {};
        bool isNew = false;
    };

    std::map<PathKey, TappedPath> tappedPaths {};
    std::map<TapKey, std::shared_ptr<engine::PartOutput>> tapParts {};

    // The pads on mixer channels of their own, by their samplers' IDs, each once, however many tracks name it; and of each
    // one's output, its sampler and how late it comes out of it (for its channel's delay).
    struct PartSource
    {
        std::int64_t sampler = 0;
        int latency = 0;
    };

    std::map<std::int64_t, std::set<int>> separatedPads {};
    std::map<const engine::PartOutput*, PartSource> partSources {};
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
