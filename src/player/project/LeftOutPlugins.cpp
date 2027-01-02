// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/LeftOutPlugins.h"
#include "internal/ExportScope.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/TracksValue.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "player/plugins/internal/PluginInstances.h"

#include <PhaziteText/player-project.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::player::project;

namespace
{
    constexpr int mostNamed = 3; // plug-ins in one sentence

    enum class Why
    {
        notInstalled,
        didntLoad,
        off
    };

    // A plug-in left out, on one channel or several.
    struct LeftOut
    {
        juce::String name;
        Why why = Why::notInstalled;
        std::vector<TrackID> channels;
    };

    // Why a device plays nothing, if it is a plug-in that doesn't.
    std::optional<Why> findWhyLeftOut (PluginInstances& plugins, DeviceID device)
    {
        const auto status = plugins.getStatus (device);

        if (! status.has_value())
            return std::nullopt;

        switch (*status)
        {
            case PluginInstances::Status::missing:
                return Why::notInstalled;
            case PluginInstances::Status::crashedWhileLoading:
            case PluginInstances::Status::failedToLoad:
                return Why::didntLoad;
            case PluginInstances::Status::off:
                return Why::off;
            case PluginInstances::Status::playing:
            case PluginInstances::Status::loading:
            case PluginInstances::Status::crashed:
                break;
        }

        return std::nullopt;
    }

    // Whether a device is switched on, and so is what it is in.
    bool isSwitchedOn (const Song& song, const DeviceOutline& device)
    {
        const auto isOff = [&song] (DeviceID id)
        {
            const auto* value = id.isValid() ? findDevice (song, id) : nullptr;
            return value != nullptr && value->off;
        };

        return ! isOff (device.id) && ! isOff (device.container) && (! device.chain.isValid() || isChainHeard (song, device.chain));
    }

    // Whether what a channel's devices do is heard, by the rules the player mutes and solos by (player/playback/
    // SongPlayerFaders.cpp: updateAudibility(); docs/design/mixer.md, "Mute and solo"): its sound followed from channel to
    // channel, by its output unless it is muted or others' solos silence it; by its sends, of which one before its fader goes on
    // past its mute, and one to a soloed channel past the others' solos; and by the sidechains that listen to it, muted or not.
    class Hearing
    {
    public:
        // Through the master's devices, or of stems, which are taken before them.
        Hearing (const Song& s, const std::vector<DeviceOutline>& d, bool throughMaster)
            : song (s),
              solos (getSongRouting (s).solos),
              devices (d)
        {
            heard[getMasterID (s).getRaw()] = throughMaster;
        }

        bool isHeard (TrackID channel)
        {
            const auto [found, isNew] = heard.try_emplace (channel.getRaw(), false); // no sound comes back to its own channel

            if (isNew)
                found->second = goesOn (channel);

            return found->second;
        }

    private:
        bool goesOn (TrackID channel)
        {
            const auto& tracks = getTracksValue (song);
            const auto* value = tracks.tracks.find (channel.getRaw());

            if (value == nullptr)
                return false;

            // By its output: into the master, or into a channel where it is heard. One that is muted only as that one is goes
            // on into it, whose sidechains and sends may be heard, as one that solos silence goes on into one they silence too.
            const auto isKept = solos.isKept (channel), isMuted = isTrackMuted (song, channel, true);
            const auto into = getOutput (song, channel);

            if (! isMutedBefore (tracks, channel, into)
                && (into.isValid() ? (isKept || ! solos.isKept (into)) && isHeard (into) : isKept && playsIntoMaster (tracks, *value)))
                return true;

            for (const auto& send : getSendValues (song, channel))
            {
                const auto sends =
                    isKept ? send.preFader || ! isMuted : ! isMuted && (solos.isCovered (send.to) || ! solos.isKept (send.to));

                if (sends && isHeard (send.to))
                    return true;
            }

            return std::any_of (devices.begin(), devices.end(), [&] (const DeviceOutline& device)
                                { return device.sidechain == channel && isSwitchedOn (song, device) && isHeard (device.channel); });
        }

        // Whether a mute covers a channel that doesn't cover the one it plays into, which would play what came into it.
        bool isMutedBefore (const SongTracks& tracks, TrackID channel, TrackID into) const
        {
            const auto samplerOf = [this, &tracks] (const TrackValue& pad)
            {
                const auto sampler = pad.pad.has_value() ? getDeviceChannel (song, pad.padDevice) : TrackID();
                return sampler != pad.id && tracks.tracks.find (sampler.getRaw()) != nullptr ? sampler : TrackID();
            };
            const auto covering = into.isValid() ? std::optional<ChannelsCovering> (std::in_place, tracks, into, samplerOf) : std::nullopt;

            return ChannelsCovering (tracks, channel, samplerOf)
                .any ([&] (TrackID each)
                      { return isTrackMuted (song, each, false) && ! (covering.has_value() && covering->contains (each)); });
        }

        const Song& song;
        const KeptBySolos& solos;
        const std::vector<DeviceOutline>& devices;
        std::map<std::uint64_t, bool> heard; // by the channel's ID
    };

    // "Serum (on Lead)", "Serum (on Lead and Bass)", "Serum (on 7 tracks)".
    juce::String nameWithTracks (const Song& song, const LeftOut& plugin)
    {
        if (plugin.channels.size() > 2)
            return words::leftOut::on (plugin.name, words::leftOut::tracks (plugin.channels.size()));

        juce::StringArray tracks;

        for (const auto channel : plugin.channels)
            tracks.add (getTrackName (song, channel));

        return words::leftOut::on (plugin.name, text::joinList (tracks));
    }
} // namespace

juce::StringArray describeLeftOutPlugins (const Song& song, PluginInstances& plugins, BeatRange heard, bool throughMaster)
{
    const auto master = getMasterID (song);
    const auto devices = getSongDeviceOutline (song);
    Hearing hearing (song, devices, throughMaster);
    std::vector<LeftOut> all;

    for (const auto& device : devices)
    {
        const auto why = findWhyLeftOut (plugins, device.id);

        if (! why.has_value() || ! isSwitchedOn (song, device) || isFrozenDevice (song, device.id))
            continue;

        if (! hearing.isHeard (device.channel) || (device.channel != master && ! hasSomethingToPlay (song, device.channel, heard)))
            continue;

        // A track that only carries what others' solos keep plays what comes into it, and nothing of its own.
        if (device.instrument && isOwnSoundCutBySolo (song, device.channel))
            continue;

        auto found = std::find_if (all.begin(), all.end(),
                                   [&] (const LeftOut& other) { return other.why == *why && other.name == device.plugin.name; });

        if (found == all.end())
            found = all.insert (all.end(), { device.plugin.name, *why, {} });

        if (std::find (found->channels.begin(), found->channels.end(), device.channel) == found->channels.end())
            found->channels.push_back (device.channel);
    }

    juce::StringArray sentences;

    for (const auto why : { Why::notInstalled, Why::didntLoad, Why::off })
    {
        juce::StringArray names;
        auto count = 0;

        for (const auto& plugin : all)
            if (plugin.why == why && ++count <= mostNamed)
                names.add (nameWithTracks (song, plugin));

        if (count == 0)
            continue;

        if (count > mostNamed)
            names.add (words::leftOut::more (count - mostNamed));

        const juce::String named = text::joinList (names);
        sentences.add (why == Why::notInstalled ? juce::String (words::leftOut::notInstalled (count, named))
                       : why == Why::didntLoad  ? juce::String (words::leftOut::didntLoad (count, named))
                                                : juce::String (words::leftOut::off (named)));
    }

    return sentences;
}
} // namespace phazite
