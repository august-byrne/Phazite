// SPDX-License-Identifier: AGPL-3.0-or-later
// The drum sampler's pads (devices/drums/DrumSampler.h), each by its note, and their layers, from 0: what each plays, for
// its editor, the piano roll's drum rows and sounds dropped from the browser onto them, kept in its device's SOUNDS in the
// song (Schema.h): one of the factory sounds by its name (schema::getPadSound()), and a sound file that plays instead
// while it is there (schema::getPadSoundFile(), a path within the project's folder).
#pragma once

#include "devices/drums/DrumSampler.h"
#include "model/base/IDs.h"
#include "model/base/Song.h"
#include "model/base/internal/DevicesValue.h"

#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace phazite
{
// Whether a device is Phazite's drum sampler, by its value (model/base/internal/DevicesValue.h) or its ID.
bool isDrumSampler (const DeviceValue&);
bool isDrumSampler (const Song&, DeviceID);

// What a pad's layer plays: its sound file's name, or its factory sound's ("808 Kick", or the default kit's "Kick"), or
// nothing; and whether it plays a file. And whether a pad is empty, none of its layers playing a file or a factory sound
// (as a pad off the default kit's sixteen is until it is given one).
juce::String getPadName (const Song&, const DeviceValue&, int pad, int layer = 0);
juce::String getPadName (const Song&, DeviceID, int pad, int layer = 0);
bool hasPadSound (const Song&, DeviceID, int pad, int layer = 0);
bool isPadEmpty (const Song&, const DeviceValue&, int pad);
bool isPadEmpty (const Song&, DeviceID, int pad);

// The factory sound a pad's layer plays (devices/drums/FactoryDrums.h: its index), where it plays one and no file; else -1.
// And the factory kit the drum sampler's pads play most: of the pads whose first layer plays a factory sound, the kit (the
// factory sounds sixteen at a time: getFactoryKitNames()) most of those sounds come from, the first of those as many; -1
// where none plays one, or the device is no drum sampler. For its editor, which names the kit over its pads.
int getPadFactorySound (const Song&, DeviceID, int pad, int layer = 0);
int getPadKit (const Song&, DeviceID);

// What a pad's layer plays as the pads and the piano roll's drum rows show it, where the kit most pads play is known already
// (getPadKit()): a factory sound of that kit without the words its sounds all start with ("Kick", not "808 Kick":
// devices::getNameWithinKit()); another kit's sound and a file whole. How a name shows, never what is saved.
juce::String getShownPadName (const Song&, const DeviceValue&, int pad, int layer, int kit);
juce::String getShownPadName (const Song&, DeviceID, int pad, int layer, int kit);

// A drum sampler's pads that play a sound (those not empty: isPadEmpty()), in their order, each with its name as the pads
// show it (its first layer's: getShownPadName()): one look for the device, for the piano roll's drum rows
// (model/notes/internal/Notes.h: getSamplerSounds()). None for a device that is no drum sampler.
std::vector<std::pair<int, juce::String>> getSoundingPads (const Song&, DeviceID);

// Puts a sound file on a pad's layer, as one undo step named after it ("Put Clap on Pad 38's Layer 2"): the project plays
// its own copy, in its Audio folder (model/arrangement/internal/Import.h). Returns false, changing nothing, for a file that
// isn't a sound Phazite can read.
bool setPadSound (Song&, DeviceID, int pad, const juce::File&, int layer = 0);

// Takes a pad's layer's sound away, as one undo step: the first layer's file, after which it plays its kit's sound again,
// the factory sound a preset put there or the default kit's ("Reset Pad 36"); another layer's sound, after which it plays
// nothing ("Clear Pad 36's Layer 2").
void clearPadSound (Song&, DeviceID, int pad, int layer = 0);

// A pad on a mixer channel of its own (roadmap step 4.12), as FL Studio's FPC sends a pad to a mixer track: a track that
// plays it (schema::trackPadDevice and trackPad), with its own effects, sends, fader and the sidechains that listen to it,
// the pad's sound leaving its sampler's track for it. The track that plays a pad, or none; and the sampler and the pad a
// track plays, if it plays one.
TrackID findPadTrack (const Song&, DeviceID, int pad);
std::optional<std::pair<DeviceID, int>> getPlayedPad (const Song&, TrackID);

// Gives a pad a track of its own, after its sampler's track, named after what it plays and in that track's colour, as one
// undo step ("Give Pad 36 Its Own Track"), or the one it has; or brings it back to its sampler's track, deleting its track,
// as one undo step ("Bring Pad 36 Back"). Returns the pad's track, or none.
TrackID givePadItsOwnTrack (Song&, DeviceID, int pad);
void bringPadBack (Song&, DeviceID, int pad);

// Whether a track's drum samplers have pads on tracks of their own, which a freeze or a bounce of it would leave out.
bool hasPadsOnOwnTracks (const Song&, TrackID);

// Loads what some pads' layers play into a drum sampler, as its device's sounds name it (the device's value, as the song
// holds it): each its file, if it can be read, or else the factory sound it names, or the first its own in the default kit, or
// nothing.
void loadPadSounds (devices::DrumSampler&, const Song&, const DeviceValue& device, std::span<const int> pads);
} // namespace phazite
