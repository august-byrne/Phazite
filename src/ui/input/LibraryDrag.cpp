// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LibraryDrag.h"
#include "model/devices/SamplerInstrumentModel.h"

namespace phazite::ui
{
juce::var toDragDescription (const LibraryItem& item)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("phaziteItem", item.getKey());

    if (item.device.has_value())
    {
        if (const auto xml = item.device->description.createXml())
            object->setProperty ("device", xml->toString());
    }
    else
    {
        object->setProperty ("file", item.file.getFullPathName());
    }

    return juce::var (object);
}

std::optional<juce::File> getDraggedFile (const juce::var& description)
{
    const auto path = description.getProperty ("file", {}).toString();

    if (path.isEmpty() || ! juce::File::isAbsolutePath (path))
        return std::nullopt;

    return juce::File (path);
}

std::optional<juce::File> getDraggedPreset (const juce::var& description)
{
    if (auto file = getDraggedFile (description); file.has_value() && isPresetFile (*file))
        return file;

    return std::nullopt;
}

std::optional<juce::File> getDraggedInstrument (const juce::var& description)
{
    if (auto file = getDraggedFile (description); file.has_value() && isInstrumentFile (*file))
        return file;

    return std::nullopt;
}

std::optional<DeviceType> getDraggedDevice (const juce::var& description)
{
    const auto text = description.getProperty ("device", {}).toString();
    juce::PluginDescription plugin;

    if (const auto xml = text.isNotEmpty() ? juce::parseXML (text) : nullptr; xml == nullptr || ! plugin.loadFromXml (*xml))
        return std::nullopt;

    return makeDeviceType (plugin);
}

juce::String getDraggedKey (const juce::var& description)
{
    return description.getProperty ("phaziteItem", {}).toString();
}

void markPlaced (const juce::var& description)
{
    // The description's object is shared by every copy of it, the browser's included.
    if (auto* object = description.getDynamicObject())
        object->setProperty ("placed", true);
}

bool wasPlaced (const juce::var& description)
{
    return description.getProperty ("placed", false);
}

juce::var makeTrackDrag (TrackID track)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("phaziteTrack", (juce::int64) track.getRaw());
    return juce::var (object);
}

std::optional<TrackID> getDraggedTrack (const juce::var& description)
{
    const auto raw = description.getProperty ("phaziteTrack", {});

    if (raw.isVoid())
        return std::nullopt;

    return TrackID::fromRaw ((std::uint64_t) (juce::int64) raw);
}

juce::String describeInstrumentDrop (const InstrumentDropPlace& place)
{
    // The words (a strings table takes them later).
    using Kind = InstrumentDropPlace::Kind;

    if (place.kind == Kind::deviceLine)
        return ! place.takes  ? juce::String ("An SFZ instrument goes on a Sampler: drop it on a Sampler's line")
               : place.frozen ? juce::String ("Goes on this Sampler, and unfreezes its track")
                              : juce::String();

    if (! place.takes)
    {
        const auto why = place.kind == Kind::returnTrack ? juce::String ("a return holds no instrument")
                         : place.kind == Kind::folder    ? juce::String ("a folder holds no instrument")
                                                         : juce::String ("a track of audio holds no instrument");
        return "Goes on a new track below " + place.trackName + ": " + why;
    }

    return place.frozen ? "Goes on " + place.trackName + " in place of its instrument, and unfreezes it" : juce::String();
}
} // namespace phazite::ui
