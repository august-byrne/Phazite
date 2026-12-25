// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ScriptValues.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/internal/Mixer.h"

#include <charconv>
#include <cmath>
#include <system_error>

namespace phazite::script
{
CommandValue toValue (BeatPosition beat)
{
    return CommandValue (beat.inBeats());
}

CommandValue toValue (BeatDuration length)
{
    return CommandValue (length.inBeats());
}

CommandValue toValue (float value)
{
    // The float's shortest text, read as a double: the number it shows as.
    char buffer[32];
    const auto [end, problem] = std::to_chars (buffer, buffer + sizeof (buffer), value);
    double shown = 0.0;

    if (problem == std::errc() && std::from_chars (buffer, end, shown).ec == std::errc())
        return CommandValue (shown);

    return CommandValue ((double) value);
}

CommandValue toTextOrNone (const juce::String& text)
{
    return text.isEmpty() ? CommandValue() : CommandValue (text);
}

juce::String describeNumber (double number)
{
    char buffer[32];
    const auto [end, problem] = std::to_chars (buffer, buffer + sizeof (buffer), number);
    return problem == std::errc() ? juce::String (buffer, (size_t) (end - buffer)) : juce::String();
}

std::optional<std::int64_t> getWhole (const CommandValue& arguments, const juce::String& name)
{
    const auto* value = arguments.find (name);
    return value != nullptr ? value->asInteger() : std::nullopt;
}

std::optional<double> getNumber (const CommandValue& arguments, const juce::String& name)
{
    const auto* value = arguments.find (name);
    return value != nullptr ? value->asNumber() : std::nullopt;
}

std::optional<juce::String> getText (const CommandValue& arguments, const juce::String& name)
{
    const auto* value = arguments.find (name);
    return value != nullptr ? value->asText() : std::nullopt;
}

std::optional<bool> getSwitch (const CommandValue& arguments, const juce::String& name)
{
    const auto* value = arguments.find (name);
    return value != nullptr ? value->asBoolean() : std::nullopt;
}

CommandValue getList (const CommandValue& arguments, const juce::String& name)
{
    const auto* value = arguments.find (name);
    return value != nullptr && value->isList() ? *value : CommandValue::makeList();
}

TrackID findTrackID (const Song& song, std::int64_t raw)
{
    const auto id = TrackID::fromRaw (raw > 0 ? (std::uint64_t) raw : 0);
    return id.isValid() && getTrackKind (song, id).has_value() ? id : TrackID();
}

ClipID findClipID (const Song& song, std::int64_t raw)
{
    const auto id = ClipID::fromRaw (raw > 0 ? (std::uint64_t) raw : 0);
    return id.isValid() && getClipValue (song, id).has_value() ? id : ClipID();
}

DeviceID findDeviceID (const Song& song, std::int64_t raw)
{
    const auto id = DeviceID::fromRaw (raw > 0 ? (std::uint64_t) raw : 0);
    return id.isValid() && hasDevice (song, id) ? id : DeviceID();
}

SectionID findSectionID (const Song& song, std::int64_t raw)
{
    const auto id = SectionID::fromRaw (raw > 0 ? (std::uint64_t) raw : 0);
    return id.isValid() && getSection (song, id).has_value() ? id : SectionID();
}

const juce::StringArray& getRootNames()
{
    // not user text: the roots' names a script gives and gets, the same in every language
    static const juce::StringArray names { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    return names;
}

juce::String getRootName (int root)
{
    return getRootNames()[((root % 12) + 12) % 12];
}

const juce::StringArray& getScaleNames()
{
    static const juce::StringArray names = []
    {
        juce::StringArray saved;

        for (const auto scale : getKeyScales())
            saved.add (getSavedScaleName (scale));

        return saved;
    }();

    return names;
}

CommandValue describeKeyValue (const Key& key)
{
    auto value = CommandValue::makeRecord();
    value.set ("key", describeKey (key));
    value.set ("root", getRootName (key.root));
    value.set ("scale", getSavedScaleName (key.scale));
    return value;
}

juce::String getDeviceTypeID (const DeviceType& type)
{
    return type.isBuiltIn ? type.identity.identifier : getPluginTypeID (type.identity);
}

juce::String getPluginTypeID (const PluginIdentity& plugin)
{
    return plugin.format + "-" + plugin.name + "-" + juce::String::toHexString (plugin.identifier.hashCode()) + "-"
           + juce::String::toHexString (plugin.uid);
}
} // namespace phazite::script
