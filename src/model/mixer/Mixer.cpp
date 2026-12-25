// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Mixer.h"
#include "internal/Containers.h"
#include "internal/Sidechain.h"
#include "internal/SoundLoops.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/PluginIdentity.h"
#include "model/base/Toggles.h"
#include "model/base/Utf8.h"
#include "model/base/internal/Devices.h"
#include "model/base/internal/DevicesArea.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementTree.h"
#include "model/base/internal/IDsHeld.h"
#include "model/base/internal/SavedValues.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/TracksValue.h"
#include "model/base/internal/WholeState.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/Parameters.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/modulation/internal/Modulation.h"
#include "model/plugins/internal/DeviceStore.h"
#include "model/plugins/internal/LoadedPlugins.h"
#include "model/plugins/internal/PluginHost.h"
#include "model/versions/internal/AreaClashes.h"
#include "model/versions/internal/SongMerge.h"
#include "model/versions/internal/SongPieces.h"

#include <PhaziteText/model-arrangement.h>
#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-mixer.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::mixer;
namespace trackNames = ::phazite::text::model::arrangement::names;
namespace categories = ::phazite::text::model::commands::categories;

namespace
{
    constexpr float newSendDb = -6.0f;

    std::atomic<std::uint64_t> deviceLooks { 0 };     // countDeviceLooks(): a count alone, which orders nothing
    std::atomic<std::uint64_t> deviceTypeReads { 0 }; // countDeviceTypeReads(), the same

    // The description of one of Phazite's own devices a value is; nullptr for none, a plug-in, a container or a chain.
    const devices::DeviceInfo* findOwnInfo (const DeviceValue* value)
    {
        return value != nullptr && value->form == DeviceValue::Form::own ? findOwnDevice (std::string_view (value->type.toRawUTF8()))
                                                                         : nullptr;
    }

    // A device or a container (not a chain) by its ID, nullptr for none.
    const DeviceValue* findDeviceOrContainer (const Song& song, DeviceID id)
    {
        const auto* value = findDevice (song, id);
        return value != nullptr && value->form != DeviceValue::Form::chain ? value : nullptr;
    }

    // The list of a channel's devices and containers, none for a channel without any (getDeviceChannelPlace()).
    const immer::flex_vector<DeviceID>* findChannelList (const Song& song, TrackID channel)
    {
        return getDevicesValue (song).findList (getDeviceChannelPlace (song, channel));
    }

    // What a container holds (its chains) or a chain (its devices), in their order; none for anything else.
    const immer::flex_vector<DeviceID>* findInside (const SongDevices& devices, const DeviceValue& value)
    {
        if (value.form == DeviceValue::Form::container)
            return devices.chains.find (value.id.getRaw());

        return value.form == DeviceValue::Form::chain ? devices.chainDevices.find (value.id.getRaw()) : nullptr;
    }

    juce::String getOwnName (const devices::DeviceInfo& info)
    {
        return phazite::toString (info.name);
    }

    // Takes a device out of the song (in the caller's undo step), with what its channel's devices hold of their states
    // stored first, so that an undo brings it back as it was.
    void removeDeviceState (Song& song, DeviceID id)
    {
        // Found once, and taken out at its place (no walk again).
        if (const auto place = findDevicePlace (song, id))
        {
            song.storeDeviceStates ((place->onMaster ? getMasterID (song) : place->track).getRaw());
            eraseDevice (song, id, *place);
            forgetWhatNamesTheGone (song);
        }
    }

    // What a maker made given the place it is put at: the first's, the channel of the rest (a container's chains and their
    // devices, a chain's devices) with the container and the chain they are in, and a container's macros on its channel.
    void placeMade (MadeDevices& made, const DevicePlace& place)
    {
        if (made.devices.empty())
            return;

        auto& first = made.devices.front();
        first.place = place;

        for (size_t i = 1; i < made.devices.size(); ++i)
        {
            auto& inside = made.devices[i];
            inside.place.track = place.track;
            inside.place.onMaster = place.onMaster;

            if (first.form == DeviceValue::Form::chain)
            {
                inside.place.container = place.container;
                inside.place.chain = first.id;
            }
            else
            {
                inside.place.container = first.id;
            }
        }

        for (auto& macro : made.macros)
            macro.place = { .track = place.track, .onMaster = place.onMaster, .container = first.id };
    }

    // A made container's macros, set through modulation's setter of the whole value in the caller's step, once the container
    // is in the song (Modulation.h: setAllModulation(), which finds no owner by walking the song, as setModulator() would
    // for each).
    void setMadeMacros (Song& song, const std::vector<ModulatorValue>& macros)
    {
        auto* values = song.getValues();

        if (macros.empty())
            return;

        auto next = values->modulation.get();

        for (const auto& macro : macros)
            next = withHeldModulator (next, macro);

        setAllModulation (song, std::move (next));
    }

    // The song's sends as its area holds them (SongValues.h: sends), by reference into the area's value as it is now, valid
    // until its next change.
    const SongSends& getHeldSends (const Song& song)
    {
        countSendLook();
        return song.getValues()->sends.get();
    }

    // A value of a channel's as the song holds it, to a ten-thousandth (a volume comes back from a fader's position a little
    // off), the one it has without where it is that near it.
    float roundChannelValue (float value, float none)
    {
        if (const auto rounded = std::round ((double) value * 1.0e4) / 1.0e4; std::abs (rounded - (double) none) >= 1.0e-4)
            return (float) rounded;

        return none;
    }

    // One of a channel's values (its volume, its pan) set, the tracks' narrow setter that a drag's events write through: what
    // the song holds of the channel (the tracks' area's: a look in its map) given the value, and set through the tracks'
    // setter where it is another (one entry of the area's map set), in the mode of the moment.
    void setChannelField (Song& song, TrackID channel, float TrackValue::* field, float value)
    {
        auto next = findHeldTrack (song, channel.isValid() ? channel : getMasterID (song));

        if (! next.has_value() || juce::exactlyEqual ((*next).*field, value))
            return;

        (*next).*field = value;
        setTrack (song, std::move (*next));
    }

    bool holdsAudioClips (const Song& song, TrackID track)
    {
        return hasClips (song, track, ClipValue::Kind::audio);
    }

    // Whether a track can hold an instrument: a track of the playlist's that isn't a folder.
    bool canHoldInstrument (const Song& song, TrackID track)
    {
        return getTrackKind (song, track) == TrackValue::Kind::track;
    }

    // Whether the song holds a channel: a track's by its ID, the master's for none or its ID.
    bool holdsChannel (const Song& song, TrackID channel)
    {
        return ! channel.isValid() || hasTrack (song, channel);
    }

    // One of Phazite's own device types, described as a plug-in is: in Phazite's own format, by its type ID.
    DeviceType makeOwnType (const devices::DeviceInfo& info)
    {
        const auto instrument = info.kind == devices::DeviceKind::instrument;
        juce::PluginDescription description;
        description.name = getOwnName (info);
        description.pluginFormatName = schema::ownDeviceFormat;
        description.category = instrument ? "Synth" : "Effect"; // not user text: a plug-in format's category word, as VST3 writes it
        description.manufacturerName = "Phazite";               // not user text: the product's name
        description.fileOrIdentifier = phazite::toString (info.typeID);
        description.isInstrument = instrument;
        return makeDeviceType (description);
    }

    // Phazite's own instruments, or its effects.
    void addOwnDevices (std::vector<DeviceType>& types, devices::DeviceKind kind)
    {
        for (const auto* info : getOwnDevices())
            if (info->kind == kind)
                types.push_back (makeOwnType (*info));
    }

    juce::String getMixID()
    {
        return phazite::toString (devices::mixParameterID);
    }
} // namespace

//==============================================================================
const SongDevices& getDevicesValue (const Song& song)
{
    return song.getValues()->devices.get();
}

const DeviceValue* findDevice (const Song& song, DeviceID id)
{
    if (! id.isValid())
        return nullptr;

    deviceLooks.fetch_add (1, std::memory_order_relaxed);
    return song.getValues()->devices.get().find (id);
}

std::uint64_t countDeviceLooks() noexcept
{
    return deviceLooks.load (std::memory_order_relaxed);
}

bool hasDevice (const Song& song, DeviceID id)
{
    return findDevice (song, id) != nullptr;
}

bool isPlugin (const Song& song, DeviceID id)
{
    const auto* value = findDevice (song, id);
    return value != nullptr && value->isPlugin();
}

bool isInstrument (const Song& song, DeviceID id)
{
    const auto* value = findDeviceOrContainer (song, id);
    return value != nullptr && value->isInstrument();
}

std::vector<DeviceID> getDevices (const Song& song, TrackID channel)
{
    const auto* list = findChannelList (song, channel);
    return list != nullptr ? std::vector<DeviceID> (list->begin(), list->end()) : std::vector<DeviceID>();
}

DeviceID getInstrument (const Song& song, TrackID track)
{
    const auto* list = findChannelList (song, track);

    if (list == nullptr || list->empty())
        return {};

    const auto* first = getDevicesValue (song).find (list->front());
    return first != nullptr && first->isInstrument() ? first->id : DeviceID();
}

std::vector<DeviceID> getEffects (const Song& song, TrackID channel)
{
    auto devices = getDevices (song, channel);
    std::erase (devices, getInstrument (song, channel));
    return devices;
}

bool hasInstrument (const Song& song, TrackID track)
{
    const auto* list = findChannelList (song, track);
    const auto& devices = getDevicesValue (song);

    return list != nullptr
           && std::any_of (list->begin(), list->end(),
                           [&devices] (DeviceID id)
                           {
                               const auto* value = devices.find (id);
                               return value != nullptr && value->isInstrument();
                           });
}

TrackID getDeviceChannel (const Song& song, DeviceID device)
{
    // The channel of its place, for a device in a container too: a track's ID, or the master's.
    const auto* value = findDeviceOrContainer (song, device);

    if (value == nullptr)
        return {};

    return value->place.onMaster ? getMasterID (song) : value->place.track;
}

bool needsInstrument (const Song& song, TrackID track)
{
    if (! canHoldInstrument (song, track) || getInstrument (song, track).isValid())
        return false;

    return hasClips (song, track, ClipValue::Kind::midi);
}

juce::String getDeviceName (const Song& song, DeviceID id)
{
    const auto* value = findDeviceOrContainer (song, id);
    return value != nullptr ? getDeviceName (*value) : juce::String();
}

juce::String getDeviceName (const ElementTree& deviceInCopy)
{
    // The element alone read as a file's is, by the same readers.
    DocumentSink sink;
    copyElement (deviceInCopy, sink);
    const auto document = sink.take();
    const auto device = NodeView::root (document);

    switch (readDeviceForm (device).value_or (DeviceValue::Form::chain))
    {
        case DeviceValue::Form::container:
            return readDeviceElementName (device);
        case DeviceValue::Form::plugin:
            return readPluginIdentity (device).name;
        case DeviceValue::Form::own:
            if (const auto* own = findOwnDevice (std::string_view (device[schema::deviceType].text().toRawUTF8())))
                return getOwnName (*own);

            return {};
        case DeviceValue::Form::chain:
            break;
    }

    return {};
}

bool opensWindow (const Song& song, DeviceID id)
{
    return isPlugin (song, id);
}

bool popsOut (const Song& song, DeviceID id)
{
    return findOwnInfo (findDevice (song, id)) != nullptr;
}

//==============================================================================
namespace
{
    // An outline's entry of what a value is.
    DeviceOutline outlineOf (const DeviceValue& value, TrackID channel)
    {
        DeviceOutline outline;
        outline.id = value.id;
        outline.form = value.form;
        outline.channel = channel;
        outline.container = value.place.container;
        outline.chain = value.place.chain;

        if (value.form == DeviceValue::Form::own)
            outline.type = value.type;

        if (value.form == DeviceValue::Form::plugin)
            outline.plugin = value.plugin;

        outline.instrument = value.isInstrument();
        outline.sidechain = value.sidechain;
        return outline;
    }

    // Each item of a channel's list in the outline's order (a container followed by its chains, each chain by its devices),
    // after what is there already.
    void forEachOnChannel (const SongDevices& devices, const DevicePlace& channel, const std::function<void (const DeviceValue&)>& each)
    {
        const auto* list = devices.findList (channel);

        if (list == nullptr)
            return;

        // A lambda handed itself, not a std::function that holds it: one of three references is more than libstdc++'s
        // std::function keeps in place, so each channel walked allocated there (a save walks every channel for its plug-ins).
        const auto visit = [&devices, &each] (const auto& self, DeviceID id) -> void
        {
            const auto* value = devices.find (id);

            if (value == nullptr)
                return;

            each (*value);

            if (const auto* inside = findInside (devices, *value))
                for (const auto item : *inside)
                    self (self, item);
        };

        for (const auto id : *list)
            visit (visit, id);
    }

    void addOutlineOf (const Song& song, const SongDevices& devices, TrackID channel, std::vector<DeviceOutline>& outline)
    {
        const auto place = getDeviceChannelPlace (song, channel);
        const auto named = place.onMaster ? getMasterID (song) : channel;
        forEachOnChannel (devices, place, [&outline, named] (const DeviceValue& value) { outline.push_back (outlineOf (value, named)); });
    }

    // Each sound file a device's value names, after those the list holds already.
    void addSoundFilesOf (const DeviceValue& device, std::vector<DeviceSoundFile>& files)
    {
        if (device.form != DeviceValue::Form::own)
            return;

        const auto& properties = getSoundPropertiesOf (std::string_view (device.type.toRawUTF8()));

        for (const auto& [index, path] : device.sounds)
            if (index < properties.size() && schema::isSoundFileProperty (properties[index]) && path.isNotEmpty())
                files.push_back ({ .device = device.id, .property = properties[index], .path = path });
    }
} // namespace

std::vector<DeviceOutline> getDeviceOutline (const Song& song, TrackID channel)
{
    std::vector<DeviceOutline> outline;
    addOutlineOf (song, getDevicesValue (song), channel, outline);
    return outline;
}

std::vector<DeviceOutline> getSongDeviceOutline (const Song& song)
{
    std::vector<DeviceOutline> outline;
    // The devices' area, read in place: nothing here changes it.
    const auto& devices = getDevicesValue (song);

    for (const auto track : getTrackIDs (song))
        addOutlineOf (song, devices, track, outline);

    addOutlineOf (song, devices, {}, outline);
    return outline;
}

const devices::DeviceInfo* getOwnDeviceInfo (const Song& song, DeviceID id)
{
    return findOwnInfo (findDevice (song, id));
}

bool holdsPlugin (const Song& song, TrackID track)
{
    const auto outline = getDeviceOutline (song, track);
    return std::any_of (outline.begin(), outline.end(), [] (const DeviceOutline& each) { return each.form == DeviceValue::Form::plugin; });
}

std::optional<DevicePlace> findContainerPlace (const Song& song, DeviceID container)
{
    const auto* value = findDevice (song, container);

    if (value == nullptr || value->form != DeviceValue::Form::container)
        return std::nullopt;

    return value->place;
}

std::vector<DeviceSoundFile> getDeviceSoundFiles (const Song& song, TrackID channel)
{
    // In the outline's order: a channel's devices, and its containers' chains' devices in their places.
    std::vector<DeviceSoundFile> files;
    forEachOnChannel (getDevicesValue (song), getDeviceChannelPlace (song, channel),
                      [&files] (const DeviceValue& value) { addSoundFilesOf (value, files); });
    return files;
}

std::vector<DeviceSoundFile> getDeviceSoundFiles (const Song& song)
{
    // Every channel's in the song's order: each track's (a folder's before the tracks in it), then the master's.
    std::vector<DeviceSoundFile> files;
    const auto& devices = getDevicesValue (song);
    const auto addOf = [&files, &devices] (const DevicePlace& channel)
    { forEachOnChannel (devices, channel, [&files] (const DeviceValue& value) { addSoundFilesOf (value, files); }); };

    for (const auto track : getTrackIDs (song))
        addOf (makeChannelPlace (track, false));

    addOf (makeChannelPlace ({}, true));
    return files;
}

ElementTree copyWholeDevice (const Song& song, DeviceID id)
{
    // Its element with what it holds, made whole: its store's, its window's place, a container's macros.
    if (findDeviceOrContainer (song, id) == nullptr)
        return {};

    return writeDeviceTree (getSongState (song), id);
}

//==============================================================================
std::optional<DevicePlace> findDevicePlace (const Song& song, DeviceID id)
{
    const auto* value = findDeviceOrContainer (song, id);
    return value != nullptr ? std::optional (value->place) : std::nullopt;
}

std::optional<DevicePlace> findChainPlace (const Song& song, DeviceID chain)
{
    const auto* value = findDevice (song, chain);
    return value != nullptr && value->form == DeviceValue::Form::chain ? std::optional (value->place) : std::nullopt;
}

std::vector<DeviceValue> getChannelDeviceValues (const Song& song, TrackID channel)
{
    // Each with what it holds, in the outline's order.
    std::vector<DeviceValue> values;
    forEachOnChannel (getDevicesValue (song), getDeviceChannelPlace (song, channel),
                      [&values] (const DeviceValue& value) { values.push_back (value); });
    return values;
}

juce::String getDeviceName (const DeviceValue& value)
{
    switch (value.form)
    {
        case DeviceValue::Form::own:
            if (const auto* own = findOwnDevice (std::string_view (value.type.toRawUTF8())))
                return getOwnName (*own);

            return {};

        case DeviceValue::Form::plugin:
            return value.plugin.name;
        case DeviceValue::Form::container:
            return value.name;
        case DeviceValue::Form::chain:
            break;
    }

    return {};
}

juce::String getSoundName (const DeviceValue& value)
{
    return value.name.isNotEmpty() ? value.name : getDeviceName (value);
}

DevicePlace getDeviceChannelPlace (const Song& song, TrackID channel)
{
    if (! channel.isValid() || isMaster (song, channel))
        return { .onMaster = true };

    return { .track = channel };
}

MadeDevices makeOwnDevice (Song& song, std::string_view typeID, const std::vector<std::pair<juce::String, float>>& values)
{
    DeviceValue device;
    device.id = DeviceID::fromRaw (song.makeID());
    device.form = DeviceValue::Form::own;
    device.type = phazite::toString (typeID);

    // Its values as the song holds them: none at its default, each within its range and on its steps (SavedValues.h).
    if (const auto* own = findOwnDevice (typeID))
    {
        for (const auto& [parameter, value] : values)
        {
            if (const auto index = devices::findParameter (*own, parameter.toStdString()); index >= 0)
            {
                if (const auto held = keepHeldValue (own->parameters[(size_t) index], value))
                    device.values = device.values.set ((std::uint32_t) index, *held);
                else
                    device.values = device.values.erase ((std::uint32_t) index);
            }
        }
    }

    MadeDevices made;
    made.devices.push_back (std::move (device));
    return made;
}

MadeDevices makeDevice (Song& song, const DeviceType& type)
{
    if (type.isBuiltIn)
        return makeOwnDevice (song, type.identity.identifier.toStdString());

    DeviceValue plugin;
    plugin.id = DeviceID::fromRaw (song.makeID());
    plugin.form = DeviceValue::Form::plugin;
    plugin.plugin = type.identity;

    MadeDevices made;
    made.devices.push_back (std::move (plugin));
    return made;
}

PluginIdentity fromDescription (const juce::PluginDescription& description)
{
    return { .format = description.pluginFormatName,
             .name = description.name,
             .maker = description.manufacturerName,
             .identifier = description.fileOrIdentifier,
             .uid = description.uniqueId,
             .instrument = description.isInstrument };
}

DeviceID insertDevice (Song& song, TrackID channel, MadeDevices made, int index)
{
    if (made.devices.empty() || ! holdsChannel (song, channel) || made.devices.front().form == DeviceValue::Form::chain)
        return {};

    const auto id = made.devices.front().id;
    const auto instrument = made.devices.front().isInstrument();

    if (instrument && ! canHoldInstrument (song, channel))
        return {};

    // A plain folder mixes its tracks through its devices as a bus.
    if (isFolder (song, channel) && ! isBus (song, channel))
        makeBus (song, channel);

    placeMade (made, getDeviceChannelPlace (song, channel));

    if (! setNewDevices (song, made, instrument ? 0 : index)) // instruments come first
        return {};

    setMadeMacros (song, made.macros);
    return id;
}

DeviceID setInstrument (Song& song, TrackID track, MadeDevices instrument)
{
    if (instrument.devices.empty() || ! instrument.devices.front().isInstrument() || ! canHoldInstrument (song, track))
        return {};

    if (const auto old = getInstrument (song, track); old.isValid())
        removeDeviceState (song, old);

    return insertDevice (song, track, std::move (instrument), 0);
}

void copyDevices (Song& song, CopiedIDs& copied)
{
    // The tracks copied whose copies hold no device, each original's devices read once from its element, gathered before any
    // device's ID joins the copied.
    std::vector<std::pair<TrackID, TrackID>> channels;

    for (const auto& [original, copy] : copied)
    {
        const auto from = TrackID::fromRaw (original), to = TrackID::fromRaw (copy);

        if (const auto& tracks = getTracksValue (song); tracks.tracks.find (from.getRaw()) != nullptr
                                                        && tracks.tracks.find (to.getRaw()) != nullptr && ! getDevices (song, from).empty()
                                                        && getDevices (song, to).empty())
            channels.emplace_back (from, to);
    }

    for (const auto& [from, to] : channels)
    {
        const auto values = getChannelDeviceValues (song, from);

        // Each by the ID the copied give it (a duplicate's: Schema.h, CopiedIDs), else a new one of the song's, given it.
        const auto copyOf = [&song, &copied] (DeviceID id)
        {
            if (const auto found = copied.find (id.getRaw()); found != copied.end())
                return DeviceID::fromRaw (found->second);

            const auto fresh = DeviceID::fromRaw (song.makeID());
            copied[id.getRaw()] = fresh.getRaw();
            return fresh;
        };

        for (const auto& value : values)
            copyOf (value.id);

        // Each device or container of the channel, with what it holds, one element put after the others, with what the store
        // holds of each (the song's values alone), under the copies' IDs.
        const auto store = copyStoreOf (song, copied);
        MadeDevices made;

        const auto put = [&song, &store, &made, to]
        {
            if (made.devices.empty())
                return;

            made.store = store;
            placeMade (made, getDeviceChannelPlace (song, to));
            setNewDevices (song, made);
            made = {};
        };

        for (const auto& value : values)
        {
            auto copy = value;
            copy.id = copyOf (value.id);
            copy.place.container = value.place.container.isValid() ? copyOf (value.place.container) : DeviceID();
            copy.place.chain = value.place.chain.isValid() ? copyOf (value.place.chain) : DeviceID();

            // A sidechain that listens to a track copied too listens to the copy, as a copy names what it holds.
            if (const auto source = copied.find (value.sidechain.getRaw()); value.sidechain.isValid() && source != copied.end())
                copy.sidechain = TrackID::fromRaw (source->second);

            if (! value.place.container.isValid())
                put();

            made.devices.push_back (std::move (copy));
        }

        put();
    }

    // Their windows' places, view state outside the history, as a copy of their elements carried them.
    copyWindowPlaces (song, copied);
}

bool eraseChannelDevices (Song& song, const std::vector<TrackID>& channels)
{
    auto* values = song.getValues();

    // Each channel's list alone, each item with what it holds.
    auto next = values->devices.get();

    for (const auto channel : channels)
        if (const auto* list = next.findList (getDeviceChannelPlace (song, channel)))
            for (const auto id : immer::flex_vector<DeviceID> (*list))
                next = withoutDevice (next, id);

    return values->setAllDevices (song, std::move (next));
}

void takeDevicesOf (Song& song, const ElementTree& channel)
{
    auto* values = song.getValues();
    const auto onMaster = channel.hasType (schema::MASTER);

    if (! (onMaster || channel.hasType (schema::TRACK)))
        return;

    const auto place = makeChannelPlace (readTrackElementID (channel), onMaster);

    if (! onMaster && ! hasTrack (song, place.track))
        return;

    // Each as the song holds it, an owner before what it holds, one of an ID the song holds left out with what it holds.
    auto next = values->devices.get();

    const auto add = [&next] (const ElementTree& element, const DevicePlace& at)
    {
        auto value = readHeldDevice (element, at);

        if (! value.has_value() || next.find (value->id) != nullptr)
            return DeviceID();

        const auto id = value->id;
        next = withDevice (next, std::move (*value));
        return id;
    };

    for (const auto& child : channel)
    {
        if (! (child.hasType (schema::DEVICE) || child.hasType (schema::CONTAINER)))
            continue;

        if (const auto container = add (child, place); container.isValid() && child.hasType (schema::CONTAINER))
            for (const auto& chain : child)
                if (const auto id = chain.hasType (schema::CHAIN) ? add (chain, makeContainerPlace (place, container)) : DeviceID();
                    id.isValid())
                    for (const auto& device : chain)
                        if (device.hasType (schema::DEVICE))
                            add (device, makeContainerPlace (place, container, id));
    }

    values->setAllDevices (song, std::move (next));
}

void removeDevice (Song& song, DeviceID id)
{
    if (findDeviceOrContainer (song, id) == nullptr)
        return;

    const UndoStep step (song, words::steps::removeDevice (getDeviceName (song, id)));
    const auto channel = getDeviceChannel (song, id);

    // A container goes with what it holds, and the devices after a device in a container take its place.
    removeDeviceState (song, id);

    if (const auto folder = findTrack (song, channel);
        folder && folder->isFolder() && folder->isBus() && getDevices (song, channel).empty() && ! folder->bus)
        makePlainFolder (song, channel);
}

std::set<std::uint64_t> getItemIDs (const Song& song)
{
    // Those the song's values hold (IDsHeld.h: forEachNameableIDHeld()), as what names one names it.
    std::set<std::uint64_t> ids;
    forEachNameableIDHeld (song, [&ids] (std::uint64_t id) { ids.insert (id); });
    return ids;
}

template <ElementView View>
std::set<std::uint64_t> getItemIDsIn (const View& song)
{
    // The song's items (Schema.h: holdsID()), as what names one names it: every element's but a clip's and what is in the song's
    // AUTOMATION.
    std::set<std::uint64_t> ids;
    const std::function<void (const View&)> visit = [&ids, &visit] (const View& tree)
    {
        for (const auto child : tree)
        {
            if (child.hasType (schema::CLIP) || child.hasType (schema::AUTOMATION))
                continue;

            const auto type = child.getType();

            for (const auto* property : { &schema::trackID, &schema::channelFader, &schema::channelVCA })
                if (child.hasProperty (*property) && schema::holdsID (type, *property))
                    ids.insert (child[*property].id());

            visit (child);
        }
    };

    visit (song);
    return ids;
}

template std::set<std::uint64_t> getItemIDsIn (const NodeView&);

void forgetWhatNamesTheGone (Song& song)
{
    // A container's macros, with what they modulate, where the song holds the container no more (removed, ungrouped): erased
    // through modulation's code, in one set of its area, before the IDs the song holds are counted, so that what names a
    // macro (a MIDI link of its value) goes below as what names any item gone.
    auto* values = song.getValues();

    {
        const auto& devices = values->devices.get();
        std::vector<ModulatorID> macros;

        for (const auto& [container, list] : values->modulation.get().containers)
            if (const auto* held = devices.find (DeviceID::fromRaw (container));
                held == nullptr || held->form != DeviceValue::Form::container)
                macros.insert (macros.end(), list.begin(), list.end());

        if (! macros.empty())
            values->eraseModulators (song, macros);
    }

    auto ids = getItemIDs (song);

    // A send to a channel that is gone, or that has no sound now (a bus made plain), or one the model never makes
    // (SoundLoops.h: findSendsRefusedIn()), with the ID it is known by: the sends' next value worked out whole, then set once.
    {
        auto next = values->sends.get();

        for (const auto send : findSendsRefusedIn (getTracksValue (song), values->sends.get()))
        {
            ids.erase (send.getRaw());
            next = withoutSend (next, send);
        }

        values->setAllSends (song, std::move (next));
    }

    // A modulation of a parameter of what is gone, a send's among them, through modulation's code.
    forgetModulationsOf (song, [&ids] (DeviceID device) { return ! ids.contains (device.getRaw()); });

    // A MIDI link of a parameter of what is gone.
    forgetMidiLinksOfTheGone (song, ids);

    // An automation curve of a parameter of what is gone, a send's among them, through automation's code, which looks each
    // curve's owner up among the IDs above and reads no curve; the step's Undo brings them back with the rest.
    forgetCurvesOfTheGone (song, ids);

    // A saved output to a channel that is gone, or that can't take one now (a bus made plain), or of a channel that can't
    // have one now (a plain folder, which plays nowhere or anywhere alike): its channel plays where it is, which may close a
    // loop that another output or a send then lets go.
    {
        const auto tracks = getTracksValue (song); // a copy, which shares what it holds
        std::vector<TrackID> outputs;

        for (const auto& [key, value] : tracks.tracks)
            if ((value.output.isValid() && ! isOutputHeld (tracks, value)) || (value.noOutput && ! value.hasSound()))
                outputs.push_back (value.id);

        for (const auto id : outputs)
            setTrackFields (song, id, [] (TrackValue& value) { value.setOutput ({}); });

        if (! outputs.empty())
            forgetSoundLoops (song);
    }

    // A pad's track whose drum sampler is gone: deleted, or, holding clips, a plain track.
    std::vector<TrackID> padTracks;

    for (const auto& pad : getPadTracks (song))
    {
        if (ids.contains (pad.sampler.getRaw()))
            continue;

        if (! hasClips (song, pad.track))
        {
            padTracks.push_back (pad.track);
            continue;
        }

        setTrackFields (song, pad.track,
                        [] (TrackValue& value)
                        {
                            value.padDevice = {};
                            value.pad.reset();
                        });
    }

    if (! padTracks.empty())
        deleteTracks (song, padTracks, nullptr); // which forgets what named them in turn
}

void moveDevice (Song& song, DeviceID id, int newIndex)
{
    if (findDeviceOrContainer (song, id) == nullptr)
        return;

    // To the place of the device that is there now: after it when moving down, before it when moving up.
    const UndoStep step (song, words::steps::moveDevice);
    moveInDeviceList (song, id, newIndex);
}

void setDeviceOn (Song& song, DeviceID id, bool on)
{
    if (findDeviceOrContainer (song, id) == nullptr || isDeviceOn (song, id) == on)
        return;

    const UndoStep step (song, on ? words::steps::turnDeviceOn : words::steps::turnDeviceOff);
    setDeviceFields (song, id, [on] (DeviceValue& value) { value.off = ! on; });
}

bool isDeviceOn (const Song& song, DeviceID id)
{
    const auto* value = findDeviceOrContainer (song, id);
    return value == nullptr || ! value->off;
}

bool hasMix (const Song& song, DeviceID id)
{
    const auto* value = findDeviceOrContainer (song, id);

    if (const auto* own = findOwnInfo (value))
        return own->kind != devices::DeviceKind::instrument && devices::findParameter (*own, devices::mixParameterID) >= 0;

    return value != nullptr && (value->form == DeviceValue::Form::container || value->isPlugin()) && ! value->isInstrument();
}

float getMix (const Song& song, DeviceID id)
{
    if (! hasMix (song, id))
        return 1.0f;

    const auto* value = findDeviceOrContainer (song, id);

    if (const auto* own = findOwnInfo (value))
        return value->getParameterValue (devices::findParameter (*own, devices::mixParameterID));

    return value->mix;
}

float getDefaultMix (const Song& song, DeviceID id)
{
    if (const auto* own = hasMix (song, id) ? findOwnInfo (findDevice (song, id)) : nullptr)
        return own->parameters[(size_t) devices::findParameter (*own, devices::mixParameterID)].defaultValue;

    return 1.0f;
}

void setMix (Song& song, DeviceID id, float mix)
{
    if (! hasMix (song, id))
        return;

    // One of Phazite's own effects' mix parameter, or a plug-in's or a container's mix.
    const auto wet = juce::jlimit (0.0f, 1.0f, mix);

    if (const auto* own = findOwnInfo (findDevice (song, id)))
        setDeviceValue (song, id, devices::findParameter (*own, devices::mixParameterID), wet);
    else
        setDeviceFields (song, id, [wet] (DeviceValue& value) { value.mix = wet; });
}

juce::PluginDescription getPluginIdentity (const ElementTree& device)
{
    return toDescription (readPluginIdentity (device));
}

juce::PluginDescription toDescription (const PluginIdentity& identity)
{
    juce::PluginDescription description;
    description.pluginFormatName = identity.format;
    description.name = identity.name;
    description.manufacturerName = identity.maker;
    description.fileOrIdentifier = identity.identifier;
    description.uniqueId = identity.uid;
    description.isInstrument = identity.instrument;
    return description;
}

//==============================================================================
DeviceID addDeviceTo (Song& song, TrackID track, const DeviceType& type, Selection* selection)
{
    const UndoStep step (song, words::steps::addDevice (type.name));
    return placeDevice (song, track, makeDevice (song, type), selection);
}

DeviceID placeDevice (Song& song, TrackID track, MadeDevices device, Selection* selection)
{
    if (device.devices.empty() || device.devices.front().form == DeviceValue::Form::chain)
        return {};

    if (! device.devices.front().isInstrument())
        return insertDevice (song, track, std::move (device));

    // An instrument would silence a track's audio clips, so a track with audio gets one next to it instead, and so does a
    // folder or none.
    auto target = track;

    if (! takesInstrument (song, track))
    {
        target = insertTrack (song, getTracksValue (song).tracks.find (track.getRaw()) != nullptr ? track : TrackID(), selection);

        if (! target.isValid())
            return {};

        // Called after it (TrackNames.h), and coloured by what its sound's name says it is, else its own.
        const auto& made = device.devices.front();
        auto colour = getColourForName (getSoundName (made));

        if (! colour.has_value())
            colour = getColourForName (getDeviceName (made));

        if (colour.has_value())
            setTrackColour (song, target, *colour);
    }

    return setInstrument (song, target, std::move (device));
}

bool takesInstrument (const Song& song, TrackID track)
{
    return canHoldInstrument (song, track) && ! holdsAudioClips (song, track);
}

DeviceID chooseInstrument (Song& song, TrackID track, const DeviceType& type)
{
    const UndoStep step (song, getInstrument (song, track).isValid() ? words::steps::replaceInstrument (type.name)
                                                                     : words::steps::addDevice (type.name));
    return setInstrument (song, track, makeDevice (song, type));
}

DeviceID addEffect (Song& song, TrackID channel, const DeviceType& type)
{
    const UndoStep step (song, words::steps::addDevice (type.name));
    return insertDevice (song, channel, makeDevice (song, type));
}

//==============================================================================
void setMixedAsBus (Song& song, TrackID folder, bool bus)
{
    if (! isFolder (song, folder))
        return;

    const UndoStep step (song, bus ? words::steps::mixFolderAsBus : words::steps::makeFolderPlain);

    if (bus)
    {
        mixAsBus (song, folder);
    }
    else if (getDevices (song, folder).empty())
    {
        setTrackFields (song, folder, [] (TrackValue& value) { value.bus = false; });
        makePlainFolder (song, folder);
    }
}

bool areSelectedFoldersBuses (const Selection& selection)
{
    return areAllOn (getSelectedFolders (selection), [&selection] (TrackID folder) { return isBus (*selection.getSong(), folder); });
}

bool canSwitchSelectedBuses (const Selection& selection)
{
    // Turned on, any folder; turned off, one without effects, which need it to be a bus.
    const auto folders = getSelectedFolders (selection);
    const auto turnsOff = areSelectedFoldersBuses (selection);
    return std::any_of (folders.begin(), folders.end(),
                        [&] (TrackID folder) { return ! turnsOff || getDevices (*selection.getSong(), folder).empty(); });
}

void toggleSelectedFoldersBus (Song& song, const Selection& selection)
{
    toggleAll (
        getSelectedFolders (selection), [&song] (TrackID folder) { return isBus (song, folder); },
        [&song] (TrackID folder, bool bus) { setMixedAsBus (song, folder, bus); });
}

DeviceID getFader (const Song& song, TrackID channel)
{
    const auto value = findTrack (song, channel.isValid() ? channel : getMasterID (song));
    return value ? value->getVolumeDevice() : DeviceID();
}

juce::String getVolumeParameterID (const Song& song, TrackID channel)
{
    const auto value = findTrack (song, channel.isValid() ? channel : getMasterID (song));

    if (! value)
        return schema::faderVolume;

    if (value->isMaster())
        return schema::masterVolume;

    return value->vca.isValid() ? schema::vcaVolume : schema::faderVolume;
}

juce::String getPanParameterID (const Song& song, TrackID channel)
{
    const auto value = findTrack (song, channel.isValid() ? channel : getMasterID (song));

    if (! value)
        return schema::faderPan;

    if (value->isMaster())
        return schema::masterPan;

    return value->vca.isValid() ? juce::String() : juce::String (schema::faderPan);
}

ChannelRef findChannelOfFader (const Song& song, DeviceID fader)
{
    if (! fader.isValid())
        return {};

    return findChannelOfFaderIn (getTracksValue (song), getTrackOrder (song).order, fader);
}

ChannelRef findChannelOfFaderIn (const SongTracks& tracks, const std::vector<TrackID>& order, DeviceID fader)
{
    if (! fader.isValid())
        return {};

    // The tracks in the order given, then the master (a walk of the values, as the elements were walked).
    for (const auto id : order)
        if (const auto* value = tracks.tracks.find (id.getRaw()); value != nullptr && (value->fader == fader || value->vca == fader))
            return { .track = id };

    if (tracks.master.fader == fader || tracks.master.vca == fader)
        return { .onMaster = true };

    return {};
}

float keepVolumeInRange (float decibels)
{
    return std::isfinite (decibels) ? juce::jlimit (lowestVolume, highestVolume, decibels) : 0.0f;
}

void setChannelVolume (Song& song, TrackID channel, float decibels)
{
    const auto none =
        TrackValue::defaultVolume (channel.isValid() && ! isMaster (song, channel) ? TrackValue::Kind::track : TrackValue::Kind::master);
    setChannelField (song, channel, &TrackValue::volume, roundChannelValue (keepVolumeInRange (decibels), none));
}

void setChannelPan (Song& song, TrackID channel, float pan)
{
    if (getPanParameterID (song, channel).isNotEmpty())
        setChannelField (song, channel, &TrackValue::pan,
                         roundChannelValue (std::isfinite (pan) ? juce::jlimit (-1.0f, 1.0f, pan) : 0.0f, 0.0f));
}

float getChannelVolume (const Song& song, TrackID channel)
{
    const auto value = findTrack (song, channel.isValid() ? channel : getMasterID (song));
    return value ? value->volume : 0.0f;
}

float getChannelPan (const Song& song, TrackID channel)
{
    const auto value = findTrack (song, channel.isValid() ? channel : getMasterID (song));
    return value ? value->pan : 0.0f;
}

TrackID getOutput (const Song& song, TrackID track)
{
    const auto& tracks = getTracksValue (song);
    const auto* value = tracks.tracks.find (track.getRaw());
    return value != nullptr ? findOutput (tracks, *value) : TrackID();
}

std::vector<SongRouting::Feeder> getFeeders (const Song& song, TrackID channel)
{
    // Read of where sound goes, worked out once for each change (Tracks.h: getSongRouting()), not of every track for each ask.
    if (const auto* into = channel.isValid() ? getSongRouting (song).findFeeders (channel) : nullptr)
        return *into;

    return {};
}

bool hasNoOutput (const Song& song, TrackID channel)
{
    const auto track = findTrack (song, channel);
    return track && track->noOutput;
}

juce::String describeSavedOutput (const Song& song, TrackID channel, const juce::var& saved)
{
    // The channel as it is in the song, with that output.
    auto value = findHeldTrack (song, channel).value_or (TrackValue());
    setTrackProperty (value, schema::trackOutput.getName(), saved);

    if (value.noOutput)
        return words::outputs::none;

    const auto into = value.output.isValid() ? value.output : findOutput (getTracksValue (song), value);

    if (! into.isValid())
        return words::outputs::master;

    return hasTrack (song, into) ? getTrackName (song, into) : juce::String (words::outputs::gone);
}

juce::String getWhyNotOutput (const Song& song, TrackID channel, TrackID output)
{
    const auto& tracks = getTracksValue (song);
    const auto* from = tracks.tracks.find (channel.getRaw());

    if (from == nullptr || ! from->hasSound())
        return words::outputs::noSoundOfItsOwn;

    if (! output.isValid())
        return {};

    const auto* to = tracks.tracks.find (output.getRaw());

    if (output == channel || to == nullptr || ! to->hasSound())
        return words::outputs::takesNoSound;

    // Where its sound would come back: the output's sound already goes into the channel, through the channels sound plays
    // into, sends and drum pads' tracks (a loop through a sidechain alone is made, and the sidechain goes).
    const auto fed = getTracksSoundFedBy (song, output);

    if (std::find (fed.begin(), fed.end(), channel) != fed.end())
        return words::outputs::goesInto (getTrackName (song, channel));

    return {};
}

bool setSavedOutput (Song& song, TrackID channel, TrackID output)
{
    if (getWhyNotOutput (song, channel, output).isNotEmpty())
        return false;

    setTrackFields (song, channel, [output] (TrackValue& value) { value.setOutput (output); });
    forgetSoundLoops (song); // a loop its sound falling back to its bus closes, and the sidechains this makes loops
    return true;
}

bool setSavedOutputNone (Song& song, TrackID channel)
{
    return hasSound (song, channel) && setTrackFields (song, channel, [] (TrackValue& value) { value.setNoOutput(); });
}

void playWhere (Song& song, TrackID channel, TrackID original)
{
    const auto value = findHeldTrack (song, original);

    if (! value.has_value())
        return;

    if (value->output.isValid())
        setSavedOutput (song, channel, value->output);

    if (! value->noOutput)
        return;

    // Heard through its sends alone: the channel through its own of the same.
    setSavedOutputNone (song, channel);

    for (const auto& send : getSendValues (song, original))
        if (const auto copy = addSend (song, channel, send.to, send.preFader); copy.isValid())
            setSendLevel (song, copy, send.level);
}

bool takesInOnly (const Song& song, TrackID id)
{
    const auto track = findTrack (song, id);
    return track && takesInOnly (song, *track);
}

bool takesInOnly (const Song& song, const TrackValue& track)
{
    // What comes into it from the routing worked out once for each change (a drum pad's sound comes from its sampler's track,
    // whatever else does); the rest a look each.
    if (track.kind != TrackValue::Kind::track || track.input.isNotEmpty())
        return false;

    return (track.pad.has_value() || getSongRouting (song).findFeeders (track.id) != nullptr) && ! hasClips (song, track.id)
           && ! getInstrument (song, track.id).isValid();
}

//==============================================================================
std::vector<DeviceID> getSends (const Song& song, TrackID track)
{
    const auto* list = getHeldSends (song).tracks.find (track.getRaw());
    return list != nullptr ? std::vector<DeviceID> (list->begin(), list->end()) : std::vector<DeviceID>();
}

std::optional<SendValue> getSendValue (const Song& song, DeviceID send)
{
    if (! send.isValid())
        return std::nullopt;

    const auto* found = getHeldSends (song).find (send);
    return found != nullptr ? std::optional<SendValue> (*found) : std::nullopt;
}

TrackID getSendTrack (const Song& song, DeviceID send)
{
    const auto found = getSendValue (song, send);
    return found.has_value() ? found->from : TrackID();
}

std::vector<SendValue> getSendValues (const Song& song, TrackID track)
{
    const auto& held = getHeldSends (song);
    std::vector<SendValue> sends;

    if (const auto* list = held.tracks.find (track.getRaw()))
        for (const auto id : *list)
            if (const auto* send = held.find (id))
                sends.push_back (*send);

    return sends;
}

DeviceID findSendFromTo (const Song& song, TrackID from, TrackID to)
{
    const auto& held = getHeldSends (song);

    if (const auto* list = held.tracks.find (from.getRaw()))
        for (const auto id : *list)
            if (const auto* send = held.find (id); send != nullptr && send->to == to)
                return id;

    return {};
}

TrackID getSendTarget (const Song& song, DeviceID send)
{
    const auto found = getSendValue (song, send);
    return found.has_value() ? found->to : TrackID();
}

juce::String getWhyNotSend (const Song& song, TrackID from, TrackID to)
{
    if (! hasSound (song, from))
        return words::outputs::noSoundOfItsOwn;

    if (from == to || ! hasSound (song, to))
        return words::outputs::takesNoSound;

    // Nor to a channel whose sound comes back to it (through the channels sound plays into, sends and drum pads' tracks): a
    // loop, which Phazite's engine can't play. One that comes back only through a sidechain is made, and the sidechain goes
    // (addSend()), as FL Studio's routing does.
    if (const auto fed = getTracksSoundFedBy (song, to); std::find (fed.begin(), fed.end(), from) != fed.end())
        return words::outputs::goesInto (getTrackName (song, from));

    return {};
}

DeviceID addSend (Song& song, TrackID from, TrackID to, bool preFader)
{
    // Whatever offered the send (a menu open since before the routing changed), one that can't be isn't made.
    if (findSendFromTo (song, from, to).isValid() || getWhyNotSend (song, from, to).isNotEmpty())
        return {};

    // After the channel's other sends, in the step in progress.
    const auto id = DeviceID::fromRaw (song.makeID());
    song.getValues()->setSend (song, { .id = id, .from = from, .to = to, .level = newSendDb, .preFader = preFader });
    forgetSidechainLoops (song); // a sidechain on the channel that listens to the one it sends to now, say
    return id;
}

bool isPreFader (const Song& song, DeviceID send)
{
    const auto found = getSendValue (song, send);
    return found.has_value() && found->preFader;
}

void setPreFader (Song& song, DeviceID send, bool preFader)
{
    auto* values = song.getValues();
    auto found = getSendValue (song, send);

    if (! found.has_value() || found->preFader == preFader)
        return;

    const UndoStep step (song, words::steps::changeSend);
    found->preFader = preFader;
    values->setSend (song, *found);
}

void setSendLevel (Song& song, DeviceID send, float decibels)
{
    auto* values = song.getValues();

    if (auto found = getSendValue (song, send); found.has_value())
    {
        found->level = keepSendLevel (decibels);
        values->setSend (song, *found); // nothing for the level it holds
    }
}

float getSendLevel (const Song& song, DeviceID send)
{
    const auto found = getSendValue (song, send);
    return found.has_value() ? found->level : 0.0f;
}

DeviceID addSendTo (Song& song, TrackID from, TrackID to)
{
    const UndoStep step (song, words::steps::addSend);
    return addSend (song, from, to, false);
}

TrackID addSendToNewTrack (Song& song, TrackID from)
{
    if (! hasSound (song, from))
        return {};

    const UndoStep step (song, words::steps::addSend);
    const auto created = insertTrack (song, {}, nullptr);

    if (created.isValid())
        addSend (song, from, created, false);

    return created;
}

TrackID addSendToNewTrackWith (Song& song, TrackID from, const DeviceType& type)
{
    if (type.isInstrument || ! hasSound (song, from))
        return {};

    const UndoStep step (song, words::steps::addSendWith (type.name));
    return addSendToNewTrackWith (song, from, makeDevice (song, type));
}

TrackID addSendToNewTrackWith (Song& song, TrackID from, MadeDevices effect)
{
    if (effect.devices.empty() || effect.devices.front().form == DeviceValue::Form::chain || effect.devices.front().isInstrument())
        return {};

    // Named after the effect: "Reverb", or "Reverb 2" if there is one already.
    const auto tracks = getTrackIDs (song);
    const auto isTaken = [&song, &tracks] (const juce::String& candidate)
    { return std::any_of (tracks.begin(), tracks.end(), [&] (TrackID other) { return getTrackName (song, other) == candidate; }); };

    const auto& made = effect.devices.front();
    const auto effectName = made.form == DeviceValue::Form::own ? getDeviceName (made) : made.plugin.name;
    auto name = effectName;

    for (auto number = 2; isTaken (name); ++number)
        name = trackNames::another (effectName, number);

    const auto created = insertTrack (song, {}, nullptr);

    if (! created.isValid())
        return {};

    setTrackName (song, created, name);
    const auto device = insertDevice (song, created, std::move (effect));

    // The dry sound goes on through the sender's own output, so this track plays only the effect.
    if (hasMix (song, device))
        setMix (song, device, 1.0f);

    addSend (song, from, created, false);
    return created;
}

void removeSend (Song& song, DeviceID send)
{
    if (auto* values = song.getValues(); getSendValue (song, send).has_value())
    {
        const UndoStep step (song, words::steps::removeSend);
        values->eraseSend (song, send);
        forgetWhatNamesTheGone (song);
    }
}

bool eraseTrackSends (Song& song, const std::vector<TrackID>& tracks)
{
    auto* values = song.getValues();

    std::vector<DeviceID> gone;

    for (const auto track : tracks)
        if (const auto* list = values->sends.get().tracks.find (track.getRaw()))
            gone.insert (gone.end(), list->begin(), list->end());

    return ! gone.empty() && values->eraseSends (song, gone);
}

void takeSendsOf (Song& song, const ElementTree& track)
{
    auto* values = song.getValues();
    const auto from = readTrackElementID (track);

    if (! track.hasType (schema::TRACK) || ! from.isValid())
        return;

    for (const auto& element : track)
        if (element.hasType (schema::SEND))
            if (auto value = readHeldSend (element, from); value.has_value() && values->sends.get().find (value->id) == nullptr)
                values->setSend (song, std::move (*value));
}

void copySends (Song& song, CopiedIDs& copied)
{
    auto* values = song.getValues();

    // The tracks copied whose copies hold none, by the sends' lists alone: each original's, onto its copy, gathered before
    // any send's ID joins the copied.
    auto next = values->sends.get();
    std::vector<std::pair<TrackID, std::vector<SendValue>>> tracks;

    for (const auto& [original, copy] : copied)
    {
        if (const auto* list = next.tracks.find (original); list != nullptr && next.tracks.find (copy) == nullptr)
        {
            std::vector<SendValue> sends;

            for (const auto id : *list)
                if (const auto* send = next.find (id))
                    sends.push_back (*send);

            tracks.emplace_back (TrackID::fromRaw (copy), std::move (sends));
        }
    }

    // Each a new ID, in the copied IDs, before what names one (a modulation, a curve) is copied by them; the channel it goes to
    // the copy's where that one was copied too, as a copy names what it holds (Schema.h: CopiedIDs).
    for (const auto& [track, sends] : tracks)
    {
        for (auto copy : sends)
        {
            const auto original = copy.id;
            copy.id = DeviceID::fromRaw (song.makeID());
            copy.from = track;

            if (const auto to = copied.find (copy.to.getRaw()); to != copied.end())
                copy.to = TrackID::fromRaw (to->second);

            copied[original.getRaw()] = copy.id.getRaw();
            next = withSend (next, std::move (copy));
        }
    }

    values->setAllSends (song, std::move (next));
}

AreaChoice chooseSendClash (Song& song, const MergeClash& clash, int value, const MergeSides& sides)
{
    // A path through a SEND ("TRACKS:", "TRACK:12", "SEND:44"): sends merge as items by their IDs, each property of theirs at
    // a time (SongMerge.cpp); so a clash is a property of one, or one whole (added or taken out on a side).
    int step = -1;

    for (int i = 0; i < clash.path.size() && step < 0; ++i)
        if (clash.path[i].startsWith (schema::SEND.toString() + ":"))
            step = i;

    if (step < 0)
        return AreaChoice::notTheArea;

    // Refused (nothing written) for what a merge of two songs Phazite holds never makes, but a commit's song may come from anyone
    // (tests/FuzzTests.cpp chooses every clash of a damaged merge): a path past the send, one whose track the song hasn't, a send
    // the song holds on another track, its ID, a property that isn't a send's, an element of another type or ID, one that stands
    // in for what its version couldn't read where it would be read (one chosen whole, or put back: SongPieces.h, holdsStandIn()),
    // as modulation's and the curves' choosers refuse one, and a send the song would read otherwise than it was chosen
    // (SendsValue.h: readHeldSend(): a level finer than a ten-thousandth).
    auto* values = song.getValues();

    if (step == 0 || clash.path.size() != step + 1 || ! juce::isPositiveAndBelow (value, 3))
        return AreaChoice::refused;

    auto ownerPath = clash.path;
    ownerPath.removeRange (step, clash.path.size() - step);
    const auto owner = findChannelOnPath (song, ownerPath); // a track's, read from the tracks' area
    const auto from = owner.has_value() && ! owner->onMaster ? owner->track : TrackID();
    const auto id = DeviceID::fromRaw (readID (clash.path[step].fromFirstOccurrenceOf (":", false, false)));
    const auto held = getSendValue (song, id);

    if (! from.isValid() || ! id.isValid() || (held.has_value() && held->from != from))
        return AreaChoice::refused;

    const ElementTree* elements[] = { &clash.baseElement, &clash.oursElement, &clash.theirsElement };
    const juce::var* chosenValues[] = { &clash.base, &clash.ours, &clash.theirs };

    // Its own property: the value chosen given to it (SendsValue.h: setSendProperty(), a void value taking it away). A send both
    // lines made under one ID (only in a damaged commit's song: the merge renumbers what both lines add), whose property's clash
    // the side chosen holds no send for, taken away rather than left without the property (known bug 239's shape), where that
    // side's song can be read; and one the song holds none of (an earlier choice took it away) put back first as the side chosen
    // holds it, as modulation's chooser puts back a modulation. Where the song holds the send, the side's element is asked only
    // whether it is there (one that stands in is), never read, as modulation's chooser asks of a modulation: the value chosen
    // goes to the send the song holds.
    if (clash.property.isValid())
    {
        if (clash.property == schema::sendID)
            return AreaChoice::refused;

        const ElementTree* songs[] = { &sides.base, &sides.before, &sides.theirs };
        const auto& side = *songs[value];
        const auto canRead = side.hasType (schema::PHAZITE);
        const auto there = canRead ? findByPath (side, clash.path) : ElementTree();

        if (held.has_value() && canRead && ! there.isValid())
        {
            values->eraseSend (song, id);
            return AreaChoice::chosen;
        }

        // One the song holds none of (an earlier choice took it away) put back first as the side chosen holds it.
        const auto start = held.has_value() ? held : there.isValid() && ! holdsStandIn (there) ? readHeldSend (there, from) : std::nullopt;

        if (! start.has_value() || start->id != id)
            return AreaChoice::refused;

        auto next = *start;

        if (const auto read = setSendProperty (next, clash.property, *chosenValues[value])
                                  ? readHeldSend (writeSendElementTree (next), from)
                                  : std::nullopt;
            ! read.has_value() || ! (*read == next))
            return AreaChoice::refused;

        values->setSend (song, next);
        return AreaChoice::chosen;
    }

    // One whole: the side chosen's (read as the song holds one) made the song's, in its place or after the track's others, or
    // the song's taken out where that side had none.
    const auto& chosen = *elements[value];

    if (! chosen.isValid())
    {
        values->eraseSend (song, id);
        return AreaChoice::chosen;
    }

    const auto read = readHeldSendID (chosen) == id && ! holdsStandIn (chosen) ? readHeldSend (chosen, from) : std::nullopt;

    if (! read.has_value())
        return AreaChoice::refused;

    values->setSend (song, *read);
    return AreaChoice::chosen;
}

//==============================================================================
void addMixerCommands (CommandRegistry& registry, Selection& selection)
{
    registry.add ({ .id = "track.mixAsBus",
                    .name = words::commands::track::mixAsBus::name,
                    .category = categories::track,
                    .description = words::commands::track::mixAsBus::description,
                    .synonyms = phazite::splitSynonyms (words::commands::track::mixAsBus::synonyms),
                    .perform = withSong (selection, [&selection] (Song& song) { toggleSelectedFoldersBus (song, selection); }),
                    .isEnabled = [&selection] { return canSwitchSelectedBuses (selection); },
                    .undoTarget = undoTargetOf (selection),
                    .isTicked = [&selection] { return areSelectedFoldersBuses (selection); } });
}

//==============================================================================
DeviceType makeDeviceType (const juce::PluginDescription& description)
{
    return { .name = description.name,
             .category = description.isInstrument ? words::deviceKinds::instrument : words::deviceKinds::effect,
             .identity = fromDescription (description),
             .description = description,
             .isInstrument = description.isInstrument,
             .isBuiltIn = description.pluginFormatName == schema::ownDeviceFormat };
}

std::vector<DeviceType> getDeviceTypes (const PluginHost& host)
{
    // Phazite's own devices (roadmap step 1.6), instruments first, then the plug-ins found by scanning.
    deviceTypeReads.fetch_add (1, std::memory_order_relaxed);
    std::vector<DeviceType> types;
    addOwnDevices (types, devices::DeviceKind::instrument);
    addOwnDevices (types, devices::DeviceKind::effect);

    for (const auto& description : host.getKnownPlugins().getTypes())
        types.push_back (makeDeviceType (description));

    return types;
}

std::uint64_t countDeviceTypeReads() noexcept
{
    return deviceTypeReads.load (std::memory_order_relaxed);
}

std::optional<juce::PluginDescription> findKnownPlugin (const PluginHost& host, const juce::PluginDescription& wanted)
{
    const auto types = host.getKnownPlugins().getTypes();

    // By its format's own ID first (JUCE's number for it, which for a VST3 is made from its class ID), with its maker,
    // wherever this computer keeps its file and whatever it is called now; then by its file and name; then by name.
    if (wanted.uniqueId != 0)
        for (const auto& type : types)
            if (type.pluginFormatName == wanted.pluginFormatName && type.uniqueId == wanted.uniqueId
                && type.manufacturerName == wanted.manufacturerName)
                return type;

    for (const auto& type : types)
        if (wanted.fileOrIdentifier.isNotEmpty() && type.fileOrIdentifier == wanted.fileOrIdentifier && type.name == wanted.name)
            return type;

    for (const auto& type : types)
        if (type.name == wanted.name && type.manufacturerName == wanted.manufacturerName
            && type.pluginFormatName == wanted.pluginFormatName)
            return type;

    return {};
}

juce::StringArray getKeyControls (const Song& song, DeviceID id, int maximum)
{
    juce::StringArray ids;

    // A plug-in's own parameters, as it lists them while it is loaded; Phazite's own devices show theirs in their editors, and
    // a container shows its macros. The ID a device's mix goes by names the mix, not a parameter of the plug-in's.
    if (! isPlugin (song, id))
        return ids;

    if (const auto* plugin = findLoadedPlugin (song, id))
        for (const auto& parameter : plugin->getParameterInfos())
            if (ids.size() < maximum && parameter.isAutomatable && parameter.id != getMixID())
                ids.addIfNotAlreadyThere (parameter.id);

    return ids;
}
} // namespace phazite
