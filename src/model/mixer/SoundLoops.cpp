// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SoundLoops.h"
#include "internal/Mixer.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/DevicesArea.h"
#include "model/base/internal/SongValues.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <unordered_map>
#include <utility>

namespace phazite
{
namespace
{
    // Each channel's sound followed to the next, of the values given: the tracks by their places in the song's order, and what
    // leads from one to another, both ways round.
    class SoundGraph
    {
    public:
        enum class Kind : std::uint8_t
        {
            output,
            send,
            pad,
            sidechain
        };

        enum class Sidechains : std::uint8_t
        {
            leftOut,
            followed
        };

        SoundGraph (const SongTracks& tracks, const std::vector<TrackID>& songOrder, const SongDevices& devices, const SongSends& sends,
                    Sidechains sidechains)
            : order (songOrder),
              leaving (songOrder.size()),
              coming (songOrder.size())
        {
            for (size_t i = 0; i < order.size(); ++i)
                places.emplace (order[i].getRaw(), i);

            for (const auto id : order)
            {
                const auto* value = tracks.tracks.find (id.getRaw());

                if (value == nullptr)
                    continue;

                add (id, findOutput (tracks, *value), Kind::output, id.getRaw());

                if (const auto* list = sends.tracks.find (id.getRaw()))
                    for (const auto send : *list)
                        if (const auto* found = sends.find (send))
                            add (id, found->to, Kind::send, send.getRaw());

                if (value->pad.has_value())
                    if (const auto* sampler = devices.find (value->padDevice); sampler != nullptr && ! sampler->place.onMaster)
                        add (sampler->place.track, id, Kind::pad, id.getRaw());
            }

            // Each device that listens to a track, on a channel or in a container's chain there, by its own place.
            if (sidechains == Sidechains::followed)
                for (const auto& [key, device] : devices.devices)
                    if (device.sidechain.isValid() && ! device.place.onMaster)
                        add (device.sidechain, device.place.track, Kind::sidechain, key);
        }

        // Whether one track's sound reaches another, which it does itself.
        bool reaches (TrackID from, TrackID to) const
        {
            const auto start = places.find (from.getRaw()), end = places.find (to.getRaw());
            return start != places.end() && end != places.end() && follow (start->second, leaving)[end->second];
        }

        // A track first, then those its sound reaches, or those whose sound reaches it, in the song's order.
        std::vector<TrackID> getReached (TrackID track) const { return listOf (track, leaving); }
        std::vector<TrackID> getReaching (TrackID track) const { return listOf (track, coming); }

        bool hasLoop() const
        {
            // Each track let go of once nothing left comes into it: what stays is on a loop, or after one.
            std::vector<size_t> comes, free;

            for (size_t i = 0; i < coming.size(); ++i)
            {
                comes.push_back (coming[i].size());

                if (coming[i].empty())
                    free.push_back (i);
            }

            size_t gone = 0;

            for (; ! free.empty(); ++gone)
            {
                const auto at = free.back();
                free.pop_back();

                for (const auto& way : leaving[at])
                    if (--comes[way.to] == 0)
                        free.push_back (way.to);
            }

            return gone < order.size();
        }

        void cut (Kind kind, std::uint64_t id)
        {
            for (auto* ways : { &leaving, &coming })
                for (auto& each : *ways)
                    std::erase_if (each, [kind, id] (const Way& way) { return way.kind == kind && way.id == id; });
        }

        void cutAll (Kind kind)
        {
            for (auto* ways : { &leaving, &coming })
                for (auto& each : *ways)
                    std::erase_if (each, [kind] (const Way& way) { return way.kind == kind; });
        }

        void add (TrackID from, TrackID to, Kind kind, std::uint64_t id)
        {
            const auto start = places.find (from.getRaw()), end = places.find (to.getRaw());

            if (start == places.end() || end == places.end() || (from == to && kind != Kind::sidechain && kind != Kind::send))
                return;

            leaving[start->second].push_back ({ end->second, kind, id });
            coming[end->second].push_back ({ start->second, kind, id });
        }

    private:
        struct Way
        {
            size_t to = 0;
            Kind kind = Kind::output;
            std::uint64_t id = 0; // the channel whose output it is, the send, the pad's track, or the device that listens
        };

        using Ways = std::vector<std::vector<Way>>;

        static std::vector<bool> follow (size_t start, const Ways& ways)
        {
            std::vector<bool> reached (ways.size(), false);
            std::vector<size_t> toVisit { start };
            reached[start] = true;

            while (! toVisit.empty())
            {
                const auto at = toVisit.back();
                toVisit.pop_back();

                for (const auto& way : ways[at])
                {
                    if (! reached[way.to])
                    {
                        reached[way.to] = true;
                        toVisit.push_back (way.to);
                    }
                }
            }

            return reached;
        }

        std::vector<TrackID> listOf (TrackID track, const Ways& ways) const
        {
            std::vector<TrackID> tracks { track };

            if (const auto start = places.find (track.getRaw()); start != places.end())
            {
                const auto reached = follow (start->second, ways);

                for (size_t i = 0; i < order.size(); ++i)
                    if (reached[i] && i != start->second)
                        tracks.push_back (order[i]);
            }

            return tracks;
        }

        const std::vector<TrackID>& order;
        std::unordered_map<std::uint64_t, size_t> places;
        Ways leaving, coming; // each way with the track at its other end
    };

    using Kind = SoundGraph::Kind;
    using Sidechains = SoundGraph::Sidechains;

    SoundGraph makeGraph (const Song& song, Sidechains sidechains)
    {
        return { getTracksValue (song), getTrackOrder (song).order, getDevicesValue (song), getSendsValue (song), sidechains };
    }
} // namespace

std::vector<TrackID> getTracksFedBy (const Song& song, TrackID track)
{
    return makeGraph (song, Sidechains::followed).getReached (track);
}

std::vector<TrackID> getTracksSoundFedBy (const Song& song, TrackID track)
{
    return makeGraph (song, Sidechains::leftOut).getReached (track);
}

std::vector<TrackID> getTracksFeeding (const Song& song, TrackID track)
{
    return makeGraph (song, Sidechains::leftOut).getReaching (track);
}

namespace
{
    // The pads' own tracks that close a loop through samplers and folders alone, which only a file or a merge holds: each pad
    // added to where the folders lead, in the song's order.
    std::vector<TrackID> findPadsLooped (const SongTracks& tracks, const std::vector<TrackID>& order, const SongDevices& devices)
    {
        std::vector<TrackID> looped;
        SoundGraph graph (tracks, order, devices, {}, Sidechains::leftOut);
        graph.cutAll (Kind::output);
        graph.cutAll (Kind::pad);

        for (const auto id : order)
        {
            if (const auto* value = tracks.tracks.find (id.getRaw()))
            {
                auto inFolders = *value;
                inFolders.setOutput ({});
                graph.add (id, findOutput (tracks, inFolders), Kind::output, id.getRaw());
            }
        }

        for (const auto id : order)
        {
            const auto* value = tracks.tracks.find (id.getRaw());
            const auto* sampler = value != nullptr && value->pad.has_value() ? devices.find (value->padDevice) : nullptr;

            if (sampler == nullptr || sampler->place.onMaster || sampler->place.track == id)
                continue;

            if (graph.reaches (id, sampler->place.track))
                looped.push_back (id);
            else
                graph.add (sampler->place.track, id, Kind::pad, id.getRaw());
        }

        return looped;
    }
} // namespace

SoundLoops findSoundLoopsIn (const SongTracks& tracks, const std::vector<TrackID>& order, const SongDevices& devices,
                             const SongSends& sends)
{
    SoundLoops loops;
    SoundGraph graph (tracks, order, devices, sends, Sidechains::leftOut);

    if (! graph.hasLoop())
        return loops;

    loops.pads = findPadsLooped (tracks, order, devices);

    for (const auto id : loops.pads)
        graph.cut (Kind::pad, id.getRaw());

    // The outputs: each round, the first channel in the song's order whose output leads back to it lets go of it, its sound
    // going on from where it is.
    auto next = tracks;

    for (auto found = true; found;)
    {
        found = false;

        for (const auto id : order)
        {
            const auto* value = next.tracks.find (id.getRaw());

            if (value == nullptr || ! isOutputHeld (next, *value) || ! graph.reaches (value->output, id))
                continue;

            auto cut = *value;
            cut.setOutput ({});
            graph.cut (Kind::output, id.getRaw());
            graph.add (id, findOutput (next, cut), Kind::output, id.getRaw());
            next.tracks = next.tracks.set (id.getRaw(), std::move (cut));
            loops.outputs.push_back (id);
            found = true;
            break;
        }
    }

    if (! graph.hasLoop())
        return loops;

    // The sends: put back one at a time, so that none goes for a loop that another one's going opens.
    std::vector<const SendValue*> each;

    for (const auto id : order)
        if (const auto* list = sends.tracks.find (id.getRaw()))
            for (const auto sendID : *list)
                if (const auto* send = sends.find (sendID))
                    each.push_back (send);

    graph.cutAll (Kind::send);

    for (const auto* send : each)
    {
        if (graph.reaches (send->to, send->from))
            loops.sends.push_back (send->id);
        else
            graph.add (send->from, send->to, Kind::send, send->id.getRaw());
    }

    return loops;
}

std::vector<DeviceID> findSendsRefusedIn (const SongTracks& tracks, const SongSends& sends)
{
    std::vector<DeviceID> refused;

    const auto hasSound = [&tracks] (TrackID id)
    {
        const auto* value = tracks.tracks.find (id.getRaw());
        return value != nullptr && value->hasSound();
    };

    for (const auto& entry : sends.tracks)
    {
        const auto from = TrackID::fromRaw (entry.first);
        std::set<std::uint64_t> sentTo;

        for (const auto id : entry.second)
            if (const auto* send = sends.find (id);
                send != nullptr
                && (send->to == from || ! hasSound (from) || ! hasSound (send->to) || ! sentTo.insert (send->to.getRaw()).second))
                refused.push_back (id);
    }

    return refused;
}

std::vector<DeviceID> findSidechainLoopsIn (const SongTracks& tracks, const std::vector<TrackID>& order, const SongDevices& devices,
                                            const SongSends& sends)
{
    std::vector<DeviceID> loops;

    // The devices that listen to a track, each channel's in the song's order (the master's hears no loop: nothing comes after
    // it), a container's chains' devices in their places.
    std::vector<std::pair<DeviceID, TrackID>> listening;
    const auto addIfListening = [&devices, &listening] (DeviceID id, TrackID on)
    {
        if (const auto* device = devices.find (id); device != nullptr && device->sidechain.isValid())
            listening.emplace_back (id, on);
    };

    for (const auto track : order)
    {
        const auto* list = devices.findList (makeChannelPlace (track, false));

        if (list == nullptr)
            continue;

        for (const auto id : *list)
        {
            addIfListening (id, track);

            if (const auto* chains = devices.chains.find (id.getRaw()))
                for (const auto chain : *chains)
                    if (const auto* inside = devices.chainDevices.find (chain.getRaw()))
                        for (const auto device : *inside)
                            addIfListening (device, track);
        }
    }

    if (listening.empty())
        return loops;

    SoundGraph graph (tracks, order, devices, sends, Sidechains::followed);

    for (const auto& [id, track] : listening)
    {
        if (! graph.reaches (track, devices.find (id)->sidechain))
            continue;

        graph.cut (Kind::sidechain, id.getRaw());
        loops.push_back (id);
    }

    return loops;
}

void forgetSoundLoops (Song& song)
{
    const auto loops = findSoundLoopsIn (getTracksValue (song), getTrackOrder (song).order, getDevicesValue (song), getSendsValue (song));

    for (const auto id : loops.pads)
        setTrackFields (song, id,
                        [] (TrackValue& value)
                        {
                            value.padDevice = {};
                            value.pad.reset();
                        });

    for (const auto id : loops.outputs)
        setTrackFields (song, id, [] (TrackValue& value) { value.setOutput ({}); });

    if (! loops.sends.empty())
    {
        song.getValues()->eraseSends (song, loops.sends);
        forgetWhatNamesTheGone (song); // their levels' curves, modulations and MIDI links
    }

    forgetSidechainLoops (song);
}

void forgetSidechainLoops (Song& song)
{
    for (const auto id :
         findSidechainLoopsIn (getTracksValue (song), getTrackOrder (song).order, getDevicesValue (song), getSendsValue (song)))
        setDeviceFields (song, id, [] (DeviceValue& value) { value.sidechain = {}; });
}
} // namespace phazite
