// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Sidechain.h"
#include "devices/dynamics/Compressor.h"
#include "devices/dynamics/Multiband.h"
#include "devices/vocoder/Vocoder.h"
#include "internal/Containers.h"
#include "internal/Mixer.h"
#include "internal/SoundLoops.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/base/internal/Devices.h"
#include "song/base/internal/DevicesArea.h"
#include "song/base/internal/DevicesValue.h"
#include "song/base/internal/Schema.h"
#include "song/base/internal/SendsValue.h"
#include "song/base/internal/SongValues.h"
#include "song/base/internal/TracksValue.h"
#include "song/commands/internal/Undo.h"
#include "song/devices/internal/DrumKit.h"
#include "song/devices/internal/Parameters.h"
#include "song/plugins/internal/LoadedPlugins.h"

#include <PhaziteText/song-mixer.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::song::mixer;

namespace
{
    bool contains (const std::vector<TrackID>& tracks, TrackID track)
    {
        return std::find (tracks.begin(), tracks.end(), track) != tracks.end();
    }

    // The tracks and the buses, in the song's order: what a sidechain can listen to, a bus as it mixes the tracks in it (as
    // Ableton Live's, Logic's and Cubase's sidechains take group channels); not a plain folder, which only scales its tracks'
    // volumes (Buses.h).
    std::vector<TrackID> getSoundTracks (const Song& song)
    {
        std::vector<TrackID> tracks;
        const auto& values = getTracksValue (song);

        for (const auto id : getTrackOrder (song).order)
            if (const auto* value = values.tracks.find (id.getRaw()); value != nullptr && value->hasSound())
                tracks.push_back (id);

        return tracks;
    }

    SidechainChoice describe (const Song& song, TrackID track)
    {
        const auto tracks = getTrackIDs (song);
        const auto row = (int) std::distance (tracks.begin(), std::find (tracks.begin(), tracks.end(), track));
        return { track, getTrackName (song, track), getTrackColour (song, track, row) };
    }

    // Whether a track plays a drum sampler, or, for a bus, a track in it does.
    bool playsDrumSampler (const Song& song, TrackID track)
    {
        const auto plays = [&song] (TrackID each)
        {
            const auto devices = getDevices (song, each); // the devices' (Mixer.h)
            return std::any_of (devices.begin(), devices.end(), [&song] (DeviceID device) { return isDrumSampler (song, device); });
        };

        const auto inside = getTracksInFolder (song, track);
        return plays (track) || std::any_of (inside.begin(), inside.end(), plays);
    }

    // Points the sidechains that listen to any of these tracks back at the sound passing through each device, in containers
    // too, each through the devices' setter. Joins the caller's undo step.
    void forgetSidechainsListeningTo (Song& song, const std::set<juce::int64>& going)
    {
        if (going.empty())
            return;

        for (const auto& device : getSongDeviceOutline (song))
            if (device.sidechain.isValid() && going.contains ((juce::int64) device.sidechain.getRaw()))
                setDeviceFields (song, device.id, [] (DeviceValue& value) { value.sidechain = {}; });
    }

    // Whether every parameter of a device's is still as it was made, as the song holds its values set by hand, but the one
    // given, if any.
    bool isAsMade (const DeviceValue& value, const devices::DeviceInfo& info, std::string_view except = {})
    {
        for (size_t i = 0; i < info.parameters.size(); ++i)
            if (const auto& parameter = info.parameters[i];
                parameter.id != except && std::abs (value.getParameterValue ((int) i) - parameter.defaultValue) > 1.0e-4f)
                return false;

        return true;
    }

    // A device's value of one of Phazite's own types, by its type's ID: nullptr for none, or for another type.
    const DeviceValue* findOfType (const Song& song, DeviceID id, std::string_view typeID)
    {
        const auto* value = findDevice (song, id);
        return value != nullptr && value->form == DeviceValue::Form::own && std::string_view (value->type.toRawUTF8()) == typeID ? value
                                                                                                                                 : nullptr;
    }

    // Phazite's compressor, still as it was made (but for its mode, set by its Duck tab first), ducks under the key chosen for
    // it (its Duck mode), joining the caller's step (setSidechainSource()); one set its own way keeps its mode, and compressing,
    // it compresses as its key says (a keyed compressor). As made, it is set up to pump under a kick (docs/design.md,
    // section 8): from -14 dB, 14 dB down, in 1 ms, held 120 ms
    // from the hit and as long as the key stays over -14 dB, and back in a straight line over 80 ms. When the key plays a drum
    // sampler it hears only its kick's body from 60 to 150 Hz: below 60 Hz a kick's long boom would hold it down through the
    // beat, and the snare, clap and hats on the same track sound above 150 Hz. Under every factory kit's kick at velocity 100 at
    // 120 BPM it ducks 6 to 14 dB and is back within 3 dB in 180 to 270 ms, and no kit's snare, clap, hats or cymbals move it
    // (measured as docs/presets.md measures the sidechain presets). And a multiband still as it was made, its low band, which
    // then hears the key, so that the lows duck under it and the rest plays on (every band's Key is off at first, and a band at
    // first limits at 0 dB, which a kick under full scale never reaches): as the preset Low Duck, 11 dB down while the key is
    // over -14 dB, and back within 3 dB in 0.2 to 0.3 s under each kit's kick, so that the lows are whole again before the next
    // beat. It hears less of the key than the compressor does, from 60 to 100 Hz: its step is steeper, and a dark snare's body
    // reaches it up to 150 Hz.
    void startDucking (Song& song, DeviceID id, TrackID source)
    {
        using devices::Compressor, devices::Multiband;
        const auto setValue = [&song, id] (const devices::DeviceInfo& info, std::string_view parameter, float value)
        {
            if (const auto index = devices::findParameter (info, parameter); index >= 0)
                setDeviceValue (song, id, index, value);
        };

        if (const auto* compressor = findOfType (song, id, Compressor::typeID))
        {
            const auto& info = Compressor::info;
            if (! isAsMade (*compressor, info, info.parameters[(size_t) Compressor::mode].id))
                return;

            setValue (info, "mode", (float) Compressor::Mode::duck);
            setValue (info, "threshold", -14.0f);
            setValue (info, "depth", 14.0f);
            setValue (info, "attack", 1.0f);
            setValue (info, "hold", 120.0f);
            setValue (info, "release", 80.0f);
            setValue (info, "releaseCurve", 0.0f);

            if (playsDrumSampler (song, source))
            {
                setValue (info, "keyLowCut", 60.0f);
                setValue (info, "keyHighCut", 150.0f);
            }

            return;
        }

        if (const auto* multiband = findOfType (song, id, Multiband::typeID);
            multiband == nullptr || ! isAsMade (*multiband, Multiband::info))
            return;

        // Its low band's curve: a step 11 dB down between -18 and -14 dB, its last point in the places the others leave.
        namespace curves = devices::curves;
        const auto& info = Multiband::info;
        const auto firstPoint = Multiband::getBandParameter (Multiband::low, Multiband::points);
        using curves::axisForDecibels, curves::makePoint;
        const std::array points { makePoint (0.0f, 0.0f), makePoint (axisForDecibels (-18.0f), axisForDecibels (-18.0f)),
                                  makePoint (axisForDecibels (-14.0f), axisForDecibels (-25.0f)),
                                  makePoint (1.0f, axisForDecibels (curves::topDecibels - 11.0f)) };
        setValue (info, info.parameters[(size_t) firstPoint].id, (float) points.size());

        for (int point = 0; point < curves::maxPoints; ++point)
            for (int field = 0; field < curves::pointFields; ++field)
                setValue (info, info.parameters[(size_t) (firstPoint + curves::getPointParameter (point, (curves::PointField) field))].id,
                          points[(size_t) std::min (point, (int) points.size() - 1)][(size_t) field]);

        // Quick to grip, held for a moment, and letting go over the second release, the slowing one.
        setValue (info, "lowKey", 1.0f);
        setValue (info, "lowAttack", 3.0f);
        setValue (info, "lowSustain", 30.0f);
        setValue (info, "lowRelease2", 80.0f);

        if (playsDrumSampler (song, source))
        {
            setValue (info, "keyLowCut", 60.0f);
            setValue (info, "keyHighCut", 100.0f);
        }
    }

    // A vocoder plays the track it listens to: its carrier becomes Track, joining the caller's step (setSidechainSource()),
    // so that the track chosen is heard at once, whatever carrier it had.
    void startCarrying (Song& song, DeviceID id)
    {
        using devices::Vocoder;
        if (findOfType (song, id, Vocoder::typeID) != nullptr)
            setDeviceValue (song, id, (int) Vocoder::carrier, (float) Vocoder::Carrier::track);
    }
} // namespace

bool hasSidechain (const Song& song, DeviceID id)
{
    // A device of a channel's, or one in a container's chain, alike.
    const auto* value = findDevice (song, id);

    if (value == nullptr || ! (value->form == DeviceValue::Form::own || value->isPlugin()))
        return false;

    if (value->form == DeviceValue::Form::own)
    {
        const auto* own = findOwnDevice (std::string_view (value->type.toRawUTF8()));
        return own != nullptr && own->hasSidechain;
    }

    // A plug-in's inputs, as it tells them while it is loaded: a sidechain's beside its main ones.
    const auto* plugin = findLoadedPlugin (song, id);
    return plugin != nullptr && plugin->hasSidechain();
}

std::vector<TrackID> getSidechainSources (const Song& song, DeviceID id)
{
    std::vector<TrackID> sources;

    if (! hasSidechain (song, id))
        return sources;

    // A device on the master, which no track's sound comes from, can listen to any track.
    const auto channel = getDeviceChannel (song, id);
    const auto fed = channel.isValid() && ! isMaster (song, channel) ? getTracksFedBy (song, channel) : std::vector<TrackID>();

    for (const auto track : getSoundTracks (song))
        if (! contains (fed, track))
            sources.push_back (track);

    return sources;
}

TrackID getSidechainSource (const Song& song, DeviceID id)
{
    const auto* value = findDevice (song, id);
    const auto source = value != nullptr ? value->sidechain : TrackID();
    return hasSound (song, source) ? source : TrackID();
}

bool hearsSidechain (const Song& song, DeviceID id)
{
    if (! getSidechainSource (song, id).isValid())
        return false;

    const auto* value = findDevice (song, id);
    return value != nullptr && hearsSidechainAsSet (*value);
}

SidechainChoice describeSidechainSource (const Song& song, DeviceID id)
{
    const auto source = getSidechainSource (song, id);
    return source.isValid() ? describe (song, source) : SidechainChoice();
}

std::vector<SidechainChoice> describeTracksToListenTo (const Song& song, TrackID listener)
{
    std::vector<SidechainChoice> choices;
    const auto fed = listener.isValid() && ! isMaster (song, listener) ? getTracksFedBy (song, listener) : std::vector<TrackID>();

    const auto tracks = getTracksValue (song); // a copy, which shares what it holds

    for (const auto track : getTrackIDs (song))
    {
        const auto* value = tracks.tracks.find (track.getRaw());

        if (track == listener || value == nullptr)
            continue;

        auto choice = describe (song, track);

        if (! value->hasSound())
            choice.whyNot = words::sidechains::plainFolder;
        else if (contains (fed, track))
            choice.whyNot = words::sidechains::comesFrom (getTrackName (song, listener));

        choices.push_back (choice);
    }

    return choices;
}

std::vector<SidechainChoice> describeSidechainChoices (const Song& song, DeviceID id)
{
    if (! hasSidechain (song, id))
        return {};

    return describeTracksToListenTo (song, getDeviceChannel (song, id));
}

void setSidechainSource (Song& song, DeviceID id, TrackID source)
{
    if (source == getSidechainSource (song, id) || (source.isValid() && ! contains (getSidechainSources (song, id), source)))
        return;

    if (findDevice (song, id) == nullptr)
        return;

    const UndoStep step (song, source.isValid() ? juce::String (words::steps::sidechainFrom (getTrackName (song, source)))
                                                : juce::String (words::steps::turnSidechainOff));
    setDeviceFields (song, id, [source] (DeviceValue& value) { value.sidechain = source; });

    if (source.isValid())
    {
        startDucking (song, id, source);
        startCarrying (song, id);
    }
}

DeviceID duckUnder (Song& song, TrackID ducked, TrackID key)
{
    if (ducked == key || ! hasTrack (song, ducked) || isMaster (song, ducked) || ! hasSound (song, key)
        || contains (getTracksFedBy (song, ducked), key))
        return {};

    const UndoStep step (song, words::steps::duckUnder (getTrackName (song, ducked), getTrackName (song, key)));
    const auto compressor = insertDevice (song, ducked, makeOwnDevice (song, devices::Compressor::typeID));

    if (compressor.isValid())
        setSidechainSource (song, compressor, key);

    return compressor;
}

void forgetSidechainSources (Song& song, const std::vector<TrackID>& tracks)
{
    std::set<juce::int64> going;

    for (const auto track : tracks)
    {
        going.insert ((juce::int64) track.getRaw());

        for (const auto inside : getTracksInFolder (song, track))
            going.insert ((juce::int64) inside.getRaw());
    }

    forgetSidechainsListeningTo (song, going);
}

void forgetSidechainsOfBus (Song& song, TrackID bus)
{
    forgetSidechainsListeningTo (song, { (juce::int64) bus.getRaw() });
}
} // namespace phazite
