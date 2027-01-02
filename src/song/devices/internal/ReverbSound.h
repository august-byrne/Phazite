// SPDX-License-Identifier: AGPL-3.0-or-later
// The Reverb's sound, for its Impulse space (devices/reverb/Reverb.h, ImpulseResponse.h): a sound file kept in its device's
// SOUNDS in the song, under the name the Sampler's file is kept by (Schema.h: samplerSampleFile, "sampleFile"); putting one
// on it, as an undo step; its name and its sound, for its editor; and loading it into a reverb. Message thread only.
#pragma once

#include "devices/reverb/ImpulseResponse.h"
#include "devices/reverb/Reverb.h"
#include "song/base/IDs.h"
#include "song/base/Song.h"
#include "song/base/internal/DevicesValue.h"

#include <memory>

namespace phazite
{
// Whether a device is Phazite's reverb.
bool isReverb (const Song&, DeviceID);

// The name of the sound file it plays (its file's name without the extension); none while it has none.
juce::String getImpulseName (const Song&, DeviceID);

// Puts a sound file on the reverb, as one undo step named after it ("Put Hall on the Reverb"): the project plays its own copy,
// in its Audio folder (song/arrangement/internal/Import.h); its Mode set to Impulse and its Source to Sound, and its Decay
// made long enough for the sound to play whole (a third longer than it, as its fade takes the Decay's last quarter: up to
// the Decay's longest), the rest as it was. Returns false, changing nothing, for a file that isn't a sound Phazite can read.
// The first reads the file here; the second takes it as decodeImpulseSound() read its copy (DeviceHandle::setImpulseFile(),
// in the background), and keeps it for the engine as the project's copy's sound, so that it isn't read again.
bool setImpulseFile (Song&, DeviceID, const juce::File&);
bool setImpulseFile (Song&, DeviceID, const juce::File&, std::shared_ptr<const devices::impulse::Sound>);

// A sound file as the reverb takes it in (its first longestImpulseReadSeconds: what is left after its silence at the start
// is trimmed, and cut at ImpulseResponse.h's longestSeconds), kept while anything holds it, so that a file is read once
// however many reverbs play it (and the sound a drop read, as its copy's, until the first ask for it). nullptr for one that
// isn't a sound Phazite can read, or holds no samples.
inline constexpr double longestImpulseReadSeconds = 20.0;
std::shared_ptr<const devices::impulse::Sound> readImpulseSound (const juce::File&);

// The same read, every time, from any thread, kept by nothing: what a drop reads in the background.
std::shared_ptr<const devices::impulse::Sound> decodeImpulseSound (const juce::File&);

// A sound decodeImpulseSound() read, kept as its project's copy's until the first ask for it, so that what plays the copy
// doesn't read it again: for what puts one on a device.
void keepImpulseSound (const juce::File& copy, std::shared_ptr<const devices::impulse::Sound>);

// For tests: the sound files decoded for reverbs since the program started, and those of them decoded on the message thread.
struct ImpulseDecodes
{
    int all = 0, onMessageThread = 0;
};

ImpulseDecodes countImpulseDecodes() noexcept;

// The sound it plays, for drawing it; nullptr for none, or a device that isn't a reverb.
std::shared_ptr<const devices::impulse::Sound> getImpulseSound (const Song&, DeviceID);

// Loads what its device's sounds name (the device's value, as the song holds it) into a reverb: its file, if it can be read;
// otherwise none, and its Sound source is silent.
void loadReverbSound (devices::Reverb&, const Song&, const DeviceValue& device);
} // namespace phazite
