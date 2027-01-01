// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound files Phazite's own devices play, which their states keep by path: a drum sampler's pads (DrumKit.h), a
// synth's oscillators (Wavetables.h), a sampler's sound (SamplerSound.h), a reverb's (ReverbSound.h) and an amp's capture
// and cabinet (AmpSound.h). A project keeps its own copy of each, in its Audio folder
// (model/arrangement/internal/Import.h), named by its path within the project's folder.
#pragma once

#include "devices/core/DeviceInfo.h"
#include "model/base/Song.h"
#include "model/base/internal/DevicesValue.h"

#include <vector>

namespace phazite
{
// What of one of Phazite's own devices' states names a sound file, a factory sound, a table or slices, besides its
// parameters: a drum sampler's pads', a synth's oscillators', a sampler's (Schema.h). None for other devices.
const std::vector<juce::Identifier>& getSoundProperties (const devices::DeviceInfo&);

// The path a device, or an audio clip, keeps for a file: within the project's folder, written the same on every system, or
// for one outside it (or while the project has no file) "~/" and the rest under the user's home folder, else its full path
// (model/base/WholeFile.h: writeSongPath()). And the file a kept path names, or none (readSongPath()).
juce::String getProjectPath (const Song&, const juce::File&);
juce::File findProjectFile (const Song&, const juce::String& path);

// One of a device's sounds (a property of its type's, getSoundProperties(), and the song's text of it) as a preset holds it
// before it is written (model/presets/internal/Presets.h): a file by its full path, so that another project can copy it in
// (a preset's file names it from its own folder: PresetModel.h); any other sound, and a file the path names none of, as the
// song holds it.
juce::String getPresetSoundPath (const Song& from, const juce::Identifier& property, const juce::String& path);

// Whether a path a preset names is a sound file a device can take from it for one of its sounds (a property of its type's,
// schema::isSoundFileProperty()): a full path to a file there, whose name says it is audio, or for an amp's capture a
// capture (model/arrangement/internal/Import.h: getFileKind()), and never a network path, which isn't even looked at. A
// preset is a file from anyone: what it names is copied into the project, or played from where it is. And why one isn't,
// as words that follow its name ("on a network share", "not found"), or nothing for one that is. Each judged by where the
// path leads (model/base/WholeFile.h: readSongPath()), not by its text alone. And the file of one it takes, made as
// readSongPath() makes it, never by juce::File of the text, or none.
bool isSoundFileToTake (const juce::Identifier& property, const juce::String& path);
juce::String getWhySoundNotTaken (const juce::Identifier& property, const juce::String& path);
juce::File findSoundFileToTake (const juce::Identifier& property, const juce::String& path);

// The other way, one of Phazite's own devices made from a preset (model/presets/Presets.cpp), its value not in the song yet:
// its sounds' files copied into the project's Audio folder and named by their copies, and those that aren't there any more
// left out, so that the device plays its own sound (a factory sound, or a factory table).
void copyDeviceFilesInto (Song&, DeviceValue& device);

// A sampler's instrument from a preset (its full path, or one from the home folder) named as the song names it, never copied
// (model/devices/internal/InstrumentPaths.h), there or not; taken off where it leads elsewhere or isn't an instrument's.
// copyDeviceFilesInto() does it too. Nothing for another device.
void nameInstrumentIn (const Song&, DeviceValue& device);
} // namespace phazite
