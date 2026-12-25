// SPDX-License-Identifier: AGPL-3.0-or-later
// Presets (model/presets/PresetModel.h), for the model, the app and tests; not for the UI: a preset as its file holds it,
// in Phazite's own names (Schema.h: schema::preset), made from a device or a track of the song as the song's values hold
// them (DevicesValue.h, ModulationValue.h, and the devices' store: DeviceStore.h), read and written, and what it holds made
// into the song's values, with new IDs of the song's.
#pragma once

#include "model/base/IDs.h"
#include "model/base/PluginIdentity.h"
#include "model/base/Song.h"
#include "model/base/internal/Selection.h"
#include "model/mixer/internal/Mixer.h"

#include <functional>
#include <vector>

namespace phazite
{
// A preset of a device (of a container: its devices and macros) or of a track, as PresetModel.h says what each holds, from
// the song, what its plug-ins keep of their own stored into it first (Song::storeDeviceStates()); void for a device that is
// neither one of Phazite's own, a plug-in nor a container, or for one the song hasn't.
juce::var makeDevicePreset (Song&, DeviceID);
juce::var makeTrackPreset (Song&, TrackID);

// A preset of a device or a track holds its sounds by their full paths, until it is saved (PresetModel.h:
// saveDevicePreset()), which names them from the file's folder.
//
// A preset file's contents, with the sounds it names from its folder ("Kit Sounds/Boom.wav") as full paths, those inside
// it (one that leaves it by ".." stays as it is, and one written as a full path is cut to its file's name: neither is taken,
// and each is told as not beside the preset), a sampler's instrument in a pack by its pack's form; void for a file that
// isn't a preset. And writing one as it is, replacing what the file held; true if it did.
juce::var readPreset (const juce::File&);
bool writePreset (const juce::var& preset, const juce::File&);

// How a preset's files are removed: a sound its preset, saved again over itself, no longer names (PresetModel.h:
// saveDevicePreset()), and a preset of the user's deleted with its folder of sounds (deleteUserPreset()). To the system's
// recycle bin (juce::File::moveToTrash()), unless set: the tests delete them, so that a run fills nobody's bin (and Linux CI
// has none), or refuse, as a bin may. True if it went. Set none to remove them as the app does. Message thread.
void setPresetFileRemoval (std::function<bool (const juce::File&)> removal);

// A device preset's device or a container preset's container as the devices' makers make one (model/mixer/internal/Mixer.h:
// MadeDevices: with its chains and their devices, its macros and what they modulate), with new IDs, on no channel yet: one of
// Phazite's own devices with its values and its sounds (their files copied into the project), or a plug-in with its own
// settings (the store's entries of it) and its mix, one that isn't among those known (model/project/internal/ProjectContext.h:
// getKnownPlugins(); not installed here) kept as a missing plug-in, as a project keeps one; none for a preset of a track. The
// files are copied at once, on the calling thread (copyIntoProject()): loadPreset() (PresetModel.h) brings them into the
// project first, in the background, so that this, and the two below, find each copy made without reading. The plug-ins it
// leaves out where the preset has them (an instrument in a container of effects, or after a chain's first device) are added to
// leftOut by name, if given.
MadeDevices makeDeviceFromPreset (Song&, const std::vector<PluginIdentity>& known, const juce::var& preset,
                                  juce::StringArray* leftOut = nullptr);

// What a preset holds, made anew in the song: a device's or a container's on a channel (a track's, or the master's with
// none) as a dropped device goes (Mixer.h: placeDevice()), and a track's as a new track after another (at the end with
// none), with its devices, its modulators and macros and what they modulate on it, its volume and pan. Each returns what it
// added, or none (an instrument where none can go, say), and joins the caller's undo step. What plays the song makes the
// plug-ins' instances. The plug-ins left out where the preset has them (an instrument among a track's effects, too) are
// added to leftOut by name, if given. The preset's own name, if given, is what a device's sound is called then (Schema.h:
// deviceSoundName), a container, and a track saved without a name of its own.
DeviceID addDeviceFromPreset (Song&, const std::vector<PluginIdentity>& known, TrackID, const juce::var& preset, Selection*,
                              juce::StringArray* leftOut = nullptr, const juce::String& name = {});
TrackID addTrackFromPreset (Song&, const std::vector<PluginIdentity>& known, TrackID after, const juce::var& preset, Selection*,
                            juce::StringArray* leftOut = nullptr, const juce::String& presetName = {});

// Whether a file is a preset of one of Phazite's own devices of a device's type, as Swap tries them (model/devices/
// SwapModel.h). And its settings put into the device as loadPresetInto() puts them (PresetModel.h), in the caller's undo step
// and with the sound files it names left where they are, by their full paths, rather than copied into the project: Swap
// copies those it keeps. Returns false, changing nothing, for what isPresetFor() refuses.
bool isPresetFor (const Song&, DeviceID, const juce::File&);
bool tryPresetIn (Song&, DeviceID, const juce::File&);
} // namespace phazite
