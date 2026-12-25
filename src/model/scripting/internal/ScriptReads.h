// SPDX-License-Identifier: AGPL-3.0-or-later
// The script commands' reads (ScriptCommands.h): each the song, or what is selected in it, as a record of plain values, by
// IDs as whole numbers and times in beats (quarter notes) from the song's start, notes' from their clip's start. Each takes
// its arguments as the registry checked them against its parameters, and changes nothing; a failure says why where an ID
// names nothing of its kind in the song. For the model and the tests.
#pragma once

#include "model/base/IDs.h"
#include "model/commands/CommandRegistry.h"
#include "model/presets/PresetModel.h"

#include <juce_core/juce_core.h>
#include <vector>

namespace phazite
{
class ProjectContext;
class Selection;
class Song;
struct DeviceType;
} // namespace phazite

namespace phazite::script
{
// song.describe: { tempo, tempoChanges, timeSignatures: [ { start, beats, noteValue } ], end, tracks, keys: [ { start, key,
// root, scale } ], playing, playhead }: every time signature, since where a bar starts hangs on them all.
CommandResult describeSong (const Song&);

// track.list: { tracks: [ { track, name, kind, folder, muted, soloed, volume, pan, instrument: { device, name }, key, clips
// } ] }, top to bottom, the master last; kind is track, folder or master.
CommandResult listTracks (const Song&);

// device.list { track }: { devices: [ { device, name, type, kind, on, chain } ] }, in the outline's order (Mixer.h:
// getDeviceOutline()); kind is instrument, effect, container or chain, chain the chain a device is in.
CommandResult listDevices (const Song&, const CommandValue& arguments);

// device.getParameters { device, search?, from? }: { device, name, parameters: [ { parameter, name, value, text, minimum,
// maximum, choices } ], total, next }: one of Phazite's own devices' in its description's order, a plug-in's as its instance
// lists them (none while it doesn't load), a chain's volume, pan and crossover; with search, those whose name or ID has each
// of its words. A long list, here and below, is read a part at a time: from an item's place on (0 without it), so many at
// most; total is how many there are, next the place that reads on, or none.
CommandResult getDeviceParameters (const Song&, const CommandValue& arguments);
inline constexpr int parametersPerPage = 50, notesPerPage = 500, presetsPerPage = 200;

// device.listPads { device }: { device, pads: [ { pitch, sound } ] }: a drum sampler's pads that play a sound, by the note
// that plays each (DrumKit.h: getSoundingPads()); refused for any other device.
CommandResult listPads (const Song&, const CommandValue& arguments);

// preset.list { device, search?, from? }: { device, presets: [ name ], total, next }: the presets of an instrument's or an
// effect's folder, the user's and Phazite's, each by its path in the folder without its extension ("Bass/Warm Sub"), one of
// the user's standing for Phazite's of the same name. And a preset's file by such a name, whatever its capitals; none for a
// name that isn't among them.
CommandResult listPresets (const ProjectContext&, const PresetFolders&, const CommandValue& arguments);
juce::File findPreset (const ProjectContext&, const PresetFolders&, DeviceID, const juce::String& name);

// clip.list { track? }: { clips: [ { clip, track, name, kind, start, length, muted } ] }, a track's or every track's, top to
// bottom; kind is midi or audio.
CommandResult listClips (const Song&, const CommandValue& arguments);

// note.list { clip, from? }: { clip, start, length, notes: [ { note, pitch, start, length, velocity } ], total, next }: the
// notes the clip plays (Notes.h: getClipNotesPlayed()), each from the clip's start, note its ID in the clip.
CommandResult listNotes (const Song&, const CommandValue& arguments);

// section.list: { sections: [ { section, name, role, start, length } ] }, in song order.
CommandResult listSections (const Song&);

// chord.list: { chords: [ { start, length, chord, numeral, key } ] }, by their starts.
CommandResult listChords (const Song&);

// selection.get: { tracks, clips, devices, sections }, each a list of IDs, of what is selected and still there.
CommandResult getSelected (const Selection&);

// device.listTypes { kind? }: { types: [ { type, name, kind, plugin } ] }: the devices that can be added (MixerModel.h:
// getDeviceTypes()), Phazite's own first; kind is instrument or effect.
CommandResult listDeviceTypes (const std::vector<DeviceType>&, const CommandValue& arguments);
} // namespace phazite::script
