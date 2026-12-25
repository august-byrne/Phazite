// SPDX-License-Identifier: AGPL-3.0-or-later
// What the script commands (ScriptReads.h, ScriptChanges.h) share: the song's values as a script gets them (an ID as its
// raw value, a beat as a number), the arguments read once the registry has checked them (CommandRegistry::checkArguments()),
// what an ID a script gives names in the song, and the words keys and devices are named by.
#pragma once

#include "model/base/Beats.h"
#include "model/base/IDs.h"
#include "model/base/NoteValues.h"
#include "model/commands/CommandValue.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <optional>

namespace phazite
{
class Song;
struct DeviceType;
struct PluginIdentity;
} // namespace phazite

namespace phazite::script
{
// The longest name a script may give a track, a clip, a section or a container, in characters (a project file holds any),
// and the most notes note.write writes in a call: what a message from anyone is bounded by.
inline constexpr int maxNameLength = 1000, maxNotesWritten = 65536;

// An ID as a script gets it, its raw value as a whole number; none for an invalid ID (no folder, no instrument).
template <typename Kind>
CommandValue toValue (ItemID<Kind> id)
{
    return id.isValid() ? CommandValue ((std::int64_t) id.getRaw()) : CommandValue();
}

// A place or a length as a number of beats; a float as the shortest number that reads back as it (0.35, not
// 0.3499999940395355); text that may be empty as none where it is.
CommandValue toValue (BeatPosition);
CommandValue toValue (BeatDuration);
CommandValue toValue (float);
CommandValue toTextOrNone (const juce::String&);

// A number as a message says it: 20, 0.5, -100.
juce::String describeNumber (double);

// An argument by its name, read as its parameter's kind (checked already), or none where it was left out.
std::optional<std::int64_t> getWhole (const CommandValue& arguments, const juce::String& name);
std::optional<double> getNumber (const CommandValue& arguments, const juce::String& name);
std::optional<juce::String> getText (const CommandValue& arguments, const juce::String& name);
std::optional<bool> getSwitch (const CommandValue& arguments, const juce::String& name);

// A list argument by its name: the list, or an empty one where it was left out.
CommandValue getList (const CommandValue& arguments, const juce::String& name);

// What an ID a script gives names in the song: a track (the master too), a clip, a device (a container and a chain too) or a
// section, or an invalid ID where the song has none of its kind.
TrackID findTrackID (const Song&, std::int64_t raw);
ClipID findClipID (const Song&, std::int64_t raw);
DeviceID findDeviceID (const Song&, std::int64_t raw);
SectionID findSectionID (const Song&, std::int64_t raw);

// A key's root as a script names it, by its number from 0 (C) to 11 (B): sharps for C# and F#, flats for Eb, Ab and Bb, one
// name each (a key's own text spells it as its signature does: describeKey()); and all twelve, from C.
juce::String getRootName (int root);
const juce::StringArray& getRootNames();

// The scales by the names projects save them with ("major", "dorian"...), in the order menus show them.
const juce::StringArray& getScaleNames();

// A key as a record: its text ("F# minor"), its root's name and its scale's saved name.
CommandValue describeKeyValue (const Key&);

// The type a script gives Insert Device for a device that can be added: one of Phazite's own devices' type ID ("synth"), a
// plug-in's identity as a text of its format, name, file and ID ("VST3-Name-1a2b3c-4d5e6f").
juce::String getDeviceTypeID (const DeviceType&);
juce::String getPluginTypeID (const PluginIdentity&);
} // namespace phazite::script
