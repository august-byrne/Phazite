// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/TrackNames.h"
#include "model/base/Song.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Immer.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/ValueList.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"

#include <PhaziteText/model-arrangement.h>

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::arrangement;

namespace
{
    // Whether two values of a map hold the same entries, but for what `same` lets differ in one both hold (immer's diff: by the
    // paths one doesn't share with the other, O(changed)).
    template <typename Map, typename Same>
    bool holdAlike (const Map& before, const Map& now, Same&& same)
    {
        if (before.identity() == now.identity())
            return true;

        auto alike = true;
        immer::diff (
            before, now, [&alike] (const auto&) { alike = false; }, [&alike] (const auto&) { alike = false; },
            [&alike, &same] (const auto& was, const auto& is) { alike = alike && same (was.second, is.second); });
        return alike;
    }
} // namespace

TrackNames makeTrackNames (std::vector<TrackToName> tracks)
{
    std::set<juce::String> taken;

    for (const auto& track : tracks)
        if (track.ownName.isNotEmpty())
            taken.insert (track.ownName);

    std::erase_if (tracks, [] (const TrackToName& track) { return track.ownName.isNotEmpty() || track.sound.isEmpty(); });
    std::sort (tracks.begin(), tracks.end(), [] (const TrackToName& a, const TrackToName& b) { return a.id.getRaw() < b.id.getRaw(); });

    TrackNames made;
    made.names.reserve (tracks.size());
    std::map<juce::String, int> numbers; // the last tried of each sound, 1 the plain name: many tracks of one sound try one each

    for (const auto& track : tracks)
    {
        auto& number = numbers.emplace (track.sound, 1).first->second;
        auto name = number == 1 ? track.sound : juce::String (words::names::another (track.sound, ++number));

        while (! taken.insert (name).second)
            name = words::names::another (track.sound, ++number);

        made.names.emplace_back (track.id.getRaw(), std::move (name));
    }

    return made;
}

TrackNames makeTrackNames (const SongTracks& tracks, const SongDevices& devices)
{
    std::vector<TrackToName> toName;
    toName.reserve (tracks.tracks.size());

    for (const auto& [raw, track] : tracks.tracks)
        toName.push_back ({ track.id, track.getOwnName(), track.isFolder() ? juce::String() : getTrackSound (devices, track.id) });

    return makeTrackNames (std::move (toName));
}

juce::String getTrackSound (const SongDevices& devices, TrackID track)
{
    // The instrument in a list, a channel's or a chain's.
    const auto findInstrument = [&devices] (const ValueList<DeviceID>* list) -> const DeviceValue*
    {
        if (list != nullptr)
            for (const auto id : *list)
                if (const auto* device = devices.find (id); device != nullptr && device->isInstrument())
                    return device;

        return nullptr;
    };

    const auto* instrument = findInstrument (devices.channels.find (track.getRaw()));

    if (instrument == nullptr)
        return {};

    if (instrument->form == DeviceValue::Form::container && isContainerNameAsMade (instrument->name))
        if (const auto* chains = devices.chains.find (instrument->id.getRaw()))
            for (const auto chain : *chains)
                if (const auto* inside = findInstrument (devices.chainDevices.find (chain.getRaw())))
                    return getSoundName (*inside);

    return getSoundName (*instrument);
}

const TrackNames& getTrackNames (const Song& song)
{
    const auto& values = *song.getValues();
    const auto& tracks = values.tracks.get();
    const auto& devices = getDevicesValue (song);
    auto& kept = values.keptTrackNames;

    if (kept.has_value() && kept->devices.channels.identity() == devices.channels.identity()
        && kept->devices.chains.identity() == devices.chains.identity()
        && kept->devices.chainDevices.identity() == devices.chainDevices.identity()
        && holdAlike (kept->tracks, tracks.tracks, [] (const TrackValue& was, const TrackValue& is)
                      { return was.getOwnName() == is.getOwnName() && was.isFolder() == is.isFolder(); })
        && holdAlike (kept->devices.devices, devices.devices,
                      [] (const DeviceValue& was, const DeviceValue& is)
                      {
                          return was.name == is.name && was.type == is.type && was.form == is.form && was.instrument == is.instrument
                                 && was.plugin == is.plugin;
                      }))
    {
        kept->tracks = tracks.tracks;
        kept->devices = devices;
        return kept->names;
    }

    kept = SongValues::KeptTrackNames { tracks.tracks, devices, makeTrackNames (tracks, devices) };
    return kept->names;
}
} // namespace phazite
