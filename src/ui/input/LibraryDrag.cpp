// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LibraryDrag.h"
#include "model/devices/SamplerInstrumentModel.h"

#include <PhaziteText/ui-input.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::input;

namespace
{
    // Which plug-in a dragged device is (model/base/PluginIdentity.h), as its description carries it.
    juce::var describeIdentity (const PluginIdentity& identity)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("format", identity.format);
        object->setProperty ("name", identity.name);
        object->setProperty ("maker", identity.maker);
        object->setProperty ("identifier", identity.identifier);
        object->setProperty ("uid", identity.uid);
        object->setProperty ("instrument", identity.instrument);
        return juce::var (object);
    }

    PluginIdentity readIdentity (const juce::var& device)
    {
        PluginIdentity identity;
        identity.format = device["format"].toString();
        identity.name = device["name"].toString();
        identity.maker = device["maker"].toString();
        identity.identifier = device["identifier"].toString();
        identity.uid = (int) device["uid"];
        identity.instrument = (bool) device["instrument"];
        return identity;
    }
} // namespace

juce::var toDragDescription (const LibraryItem& item)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("phaziteItem", item.getKey());

    if (item.device.has_value())
        object->setProperty ("device", describeIdentity (item.device->identity));
    else
        object->setProperty ("file", item.file.getFullPathName());

    return juce::var (object);
}

juce::var makeFileDrag (const juce::File& file)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("file", file.getFullPathName());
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
    const auto device = description.getProperty ("device", {});

    if (! device.isObject())
        return std::nullopt;

    return makeDeviceType (readIdentity (device));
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

namespace
{
    std::function<void (const juce::String&)>& getPlacedLaterListener()
    {
        static std::function<void (const juce::String&)> listener;
        return listener;
    }
} // namespace

void setPlacedLaterListener (std::function<void (const juce::String& key)> listener)
{
    getPlacedLaterListener() = std::move (listener);
}

void notePlacedLater (const juce::var& description)
{
    if (const auto key = getDraggedKey (description); key.isNotEmpty() && getPlacedLaterListener() != nullptr)
        getPlacedLaterListener() (key);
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
    using Kind = InstrumentDropPlace::Kind;
    namespace drop = words::libraryDrag::instrumentDrop;

    if (place.kind == Kind::deviceLine)
        return ! place.takes ? juce::String (drop::onlyOnSampler) : place.frozen ? juce::String (drop::unfreezesSampler) : juce::String();

    if (! place.takes)
        return place.kind == Kind::folder ? juce::String (drop::belowFolder (place.trackName))
                                          : juce::String (drop::belowAudio (place.trackName));

    return place.frozen ? juce::String (drop::replacesAndUnfreezes (place.trackName)) : juce::String();
}
} // namespace phazite::ui
