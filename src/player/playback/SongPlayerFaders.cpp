// SPDX-License-Identifier: AGPL-3.0-or-later
// Which of the song player's channels are heard, and how loud (SongPlayer.h): each channel's fader with the VCAs over it, and
// what mute and solo leave of the channels and their sends.
#include "internal/SongPlayerParts.h"
#include "model/base/internal/Immer.h"
#include "model/base/internal/TrackSwitchesValue.h"
#include "model/base/internal/TracksValue.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace phazite
{
void SongPlayer::setChannelFrom (const SongTracks& tracks, const TrackValue& channel)
{
    if (auto* strip = findStrip (channel.isMaster() ? 0 : (std::int64_t) channel.id.getRaw()))
    {
        // Its fader, turned by the VCAs of the plain folders it is in (the master's -3 dB where it has none: TracksValue.h),
        // from the values handed: the compile's, and what tracksChanged() tells.
        auto volume = channel.volume;

        if (! channel.isMaster())
            for (const auto* parent = tracks.tracks.find (channel.parent.getRaw()); parent != nullptr;
                 parent = tracks.tracks.find (parent->parent.getRaw()))
                if (parent->isFolder() && ! parent->fader.isValid())
                    volume += parent->volume;

        auto& faderChannel = strip->getChannel();
        faderChannel.setVolume (std::max (volume, engine::Channel::silenceDb));
        faderChannel.setPan (channel.pan);
    }
}

namespace
{
    // Which channels are heard and which sends send, of the tracks, their switches, their sends and the devices' sidechains
    // given (SongPlayer::updateAudibility(); docs/design/mixer.md, "Mute and solo").
    //
    // A channel is heard unless it is muted, or something that covers it is (a folder it is in, a channel its sound plays into,
    // a pad's own track its sampler's track: model/base/internal/TracksValue.h, ChannelsCovering), or other channels are soloed
    // and no solo keeps it (KeptBySolos: the one rule the window shows too, model/arrangement/internal/Tracks.h:
    // isTrackMuted(), isSilencedBySolo()). A render before a channel's fader (a freeze, a bounce: RenderOf) hears that
    // channel whatever its switches say, and what feeds it whatever other channels' solos say: it plays the channel alone
    // already.
    class Audibility
    {
    public:
        Audibility (const SongTracks& songTracks, const TrackSwitches& songSwitches, const SongSends& songSends,
                    const std::set<std::int64_t>& sidechainKeys, const SamplerOf& sampler, std::int64_t renderedChannel)
            : tracks (songTracks),
              switches (songSwitches),
              sends (songSends),
              keys (sidechainKeys),
              samplerOf (sampler),
              rendered (renderedChannel)
        {
            if (rendered == 0)
                kept = findKeptBySolos (
                    tracks, sends, [this] (const TrackValue& track) { return isOn (switches.solos, track.id); }, samplerOf);

            if (kept.isAnySoloed())
                wanted.emplace(); // made only then: an empty one allocates in MSVC's Debug build, and a mute's click asks this
        }

        bool isHeard (const TrackValue& track) const { return isRendered (track) || (! isMuted (track) && ! isSoloedOut (track)); }

        // A track kept heard only as it carries what a solo keeps: what comes into it plays, its own sound is cut ahead of
        // that, its instrument playing on underneath as a muted track's does. A render of the track itself hears all of it.
        bool isOwnSoundHeard (const TrackValue& track) const { return isRendered (track) || ! kept.isCarrier (track); }

        // Whether a send of a channel goes on. Mute silences a channel's output only (the owner's decision;
        // docs/design/decisions.md): its sends before its fader go on, and those after it are silent with it. What another
        // channel's solo silences sends nothing, but what only a solo silences (not its mute) still sends to a channel that
        // plays all that comes into it (wantsWhatComes()): else soloing a reverb's track, to hear the reverb alone, would play
        // silence.
        bool sendGoesOn (const TrackValue& track, const SendValue& send) const
        {
            if (isHeard (track) || (send.preFader && ! isSoloedOut (track)))
                return true;

            if (isMuted (track))
                return false;

            const auto* to = find (send.to);
            return to != nullptr && wantsWhatComes (*to);
        }

        // Whether a channel that isn't heard plays on into a channel downstream (findOutput(), to the master) that something
        // still listens to while that one isn't heard either (soloed out, or muted: a muted bus feeds its key, as a muted track
        // does, and its sends before its fader), unless it is muted below that one, a pad on a track of its own by its
        // sampler's track too (known bug 18): that one's own mute or solo, and what covers it, silences it after it has
        // taken it in, and what else it sends, after its fader, is silent meanwhile. A bus that is heard plays its tracks
        // as they are heard, so a track soloed in it plays alone (the owner, 2026-11-13: soloing a drum in the Drums bus
        // played the bus's other drums).
        bool playsForListener (const TrackValue& track) const
        {
            auto steps = tracks.tracks.size(); // a loop never reaches the plan (SoundLoops.h), and this ends anyway

            for (const auto* next = find (findOutput (tracks, track)); next != nullptr && steps-- > 0;
                 next = find (findOutput (tracks, *next)))
                if (! isHeard (*next) && isListenedTo (*next))
                    return ! isMutedBelow (track, next);

            return false;
        }

    private:
        static bool isOn (const immer::map<std::uint64_t, bool>& map, TrackID track)
        {
            const auto* on = map.find (track.getRaw());
            return on != nullptr && *on;
        }

        const TrackValue* find (TrackID id) const { return tracks.tracks.find (id.getRaw()); }
        bool isRendered (const TrackValue& track) const { return rendered != 0 && (std::int64_t) track.id.getRaw() == rendered; }
        bool isSoloedOut (const TrackValue& track) const { return ! isRendered (track) && ! kept.isKept (track.id); }

        // Whether a mute in a track's covering is on, but for those that cover the channel given too (the channel a track plays
        // on into: its own mute, and what covers it, don't count). Nothing allocated.
        bool isMutedBelow (const TrackValue& track, const TrackValue* below) const
        {
            const auto belowCovering =
                below != nullptr ? std::optional<ChannelsCovering> (std::in_place, tracks, below->id, samplerOf) : std::nullopt;
            return ChannelsCovering (tracks, track.id, samplerOf)
                .any ([&] (TrackID each)
                      { return isOn (switches.mutes, each) && ! (belowCovering.has_value() && belowCovering->contains (each)); });
        }

        bool isMuted (const TrackValue& track) const { return isMutedBelow (track, nullptr); }

        // Whether something still listens to a channel that isn't heard: a sidechain keyed from it, or a send of it that
        // goes on (one before its fader, while it is muted).
        bool isListenedTo (const TrackValue& channel) const
        {
            if (keys.contains ((std::int64_t) channel.id.getRaw()))
                return true;

            if (const auto* list = sends.tracks.find (channel.id.getRaw()))
                for (const auto id : *list)
                    if (const auto* send = sends.find (id); send != nullptr && sendGoesOn (channel, *send))
                        return true;

            return false;
        }

        // Whether a channel plays all that comes into it, what only a solo silences too: one a solo covers, that is heard;
        // or one that isn't heard, while something it feeds listens to it. Asked only while something is soloed, each
        // channel once: the answer follows the sound downstream, which never comes back (SoundLoops.h).
        bool wantsWhatComes (const TrackValue& channel) const
        {
            if (! wanted.has_value())
                return false;

            const auto [found, isNew] = wanted->try_emplace (channel.id.getRaw(), false);

            if (isNew)
            {
                const auto wants = isHeard (channel) ? kept.isCovered (channel.id) : isListenedTo (channel) || playsForListener (channel);
                (*wanted)[channel.id.getRaw()] = wants;
                return wants;
            }

            return found->second;
        }

        const SongTracks& tracks;
        const TrackSwitches& switches;
        const SongSends& sends;
        const std::set<std::int64_t>& keys;
        const SamplerOf& samplerOf;
        const std::int64_t rendered; // the channel a render plays before its fader, 0 for none
        KeptBySolos kept;
        mutable std::optional<std::map<std::uint64_t, bool>> wanted;
    };
} // namespace

void SongPlayer::updateAudibility()
{
    // From the tracks, their switches, the sends and the devices the player holds: never the song's, as this runs as the song's
    // values tell a track muted or soloed (takeTrackSwitches()).
    const auto& tracks = heldTracks->tracks;

    // What the song's sidechains listen to, the master's and those in containers too.
    std::set<std::int64_t> keys;

    for (const auto& [id, device] : heldDevices)
        if (device.sidechain != 0)
            keys.insert (device.sidechain);

    // A pad's track goes with its sampler's track, whose mute and solo cover its pads on tracks of their own (its sampler's
    // channel as the player holds it; none on the master).
    const SamplerOf samplerOf = [this] (const TrackValue& pad)
    {
        const auto found = heldDevices.find (pad.padDevice.getRaw());
        return found != heldDevices.end() && found->second.channel != 0 ? TrackID::fromRaw ((std::uint64_t) found->second.channel)
                                                                        : TrackID();
    };

    const Audibility audibility (tracks, heldTracks->switches, heldSends, keys, samplerOf,
                                 rendered.has_value() && rendered->beforeFader ? rendered->channel : 0);

    for (const auto& entry : tracks.tracks)
    {
        const auto& track = entry.second;
        auto* strip = findStrip ((std::int64_t) entry.first);

        if (strip == nullptr)
            continue;

        // A track plays on, its devices too, whether it is heard or not; each of its sends as it goes on.
        if (const auto* list = heldSends.tracks.find (entry.first))
            for (const auto id : *list)
                if (const auto* send = heldSends.find (id))
                    if (const auto found = sendLevels.find ((std::int64_t) id.getRaw()); found != sendLevels.end())
                        found->second->setCut (! audibility.sendGoesOn (track, *send));

        strip->getChannel().setAudible (audibility.isHeard (track) || audibility.playsForListener (track));
        strip->getChannel().setOwnSoundAudible (audibility.isOwnSoundHeard (track));
    }
}
} // namespace phazite
