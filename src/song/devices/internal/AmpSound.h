// SPDX-License-Identifier: AGPL-3.0-or-later
// The Amp's two files (devices/amp/Amp.h), kept in its device's SOUNDS in the song: the capture of an amp it plays (Schema.h:
// ampCaptureFile), a Neural Amp Modeler file, and the sound file its cabinet plays (ampCabinetFile), the response of a
// speaker. Putting each on it or taking it off, as undo steps; what each is, for its editor; and loading both into an amp.
// Message thread only, but where it says otherwise.
//
// The project keeps its own copy of each in its Audio folder, as of every sound file a device plays
// (song/arrangement/internal/Import.h), so that a song moved to another computer keeps its amp. A capture is no sound, but it
// goes there all the same: a folder of its own would be one more to save, clean up, version and explain for one kind of file.
#pragma once

#include "devices/amp/Amp.h"
#include "devices/amp/Capture.h"
#include "devices/reverb/ImpulseResponse.h"
#include "song/base/IDs.h"
#include "song/base/Song.h"
#include "song/base/internal/DevicesValue.h"

#include <memory>

namespace phazite
{
// Whether a device is Phazite's amp.
bool isAmp (const Song&, DeviceID);

// The names of its capture's and its cabinet's files, without their extensions; none while it has none.
juce::String getCaptureName (const Song&, DeviceID);
juce::String getCabinetName (const Song&, DeviceID);

// Puts a capture on the amp, as one undo step named after it ("Put Plexi on the Amp"): the project plays its own copy. Returns
// false, changing nothing, for a file that isn't a capture the Amp plays (devices/amp/CaptureFile.h). The first reads the
// file here; the second takes it as decodeCapture() read its copy (DeviceHandle::setAmpFile(), in the background), and keeps
// it for the engine as the project's copy's, so that it isn't read again.
bool setCaptureFile (Song&, DeviceID, const juce::File&);
bool setCaptureFile (Song&, DeviceID, const juce::File&, std::shared_ptr<const devices::amp::Capture>);

// The same for its cabinet, a sound file, which also switches its Cabinet on.
bool setCabinetFile (Song&, DeviceID, const juce::File&);
bool setCabinetFile (Song&, DeviceID, const juce::File&, std::shared_ptr<const devices::impulse::Sound>);

// Takes its capture or its cabinet off it, as one undo step; nothing where it has none.
void removeCapture (Song&, DeviceID);
void removeCabinet (Song&, DeviceID);

// A capture's file read, every time, from any thread, kept by nothing: what a drop reads in the background. No file larger
// than largestCaptureBytes is read: the largest captures are under 1 MB.
inline constexpr juce::int64 largestCaptureBytes = 64 * 1024 * 1024;
devices::amp::ReadCapture decodeCapture (const juce::File&);

// The same of a file's bytes, for whoever has them (tests/FuzzTests.cpp).
devices::amp::ReadCapture decodeCapture (const juce::MemoryBlock&);

// The same kept while anything holds it, so that a file is read once however many amps play it; nullptr for one that isn't
// a capture the Amp plays.
std::shared_ptr<const devices::amp::Capture> readCaptureFile (const juce::File&);

// The capture it plays, for what its editor says of it; nullptr for none, or one that can't be read, or another device.
std::shared_ptr<const devices::amp::Capture> getCapture (const Song&, DeviceID);

// Loads what its device's sounds name (the device's value, as the song holds it) into an amp: each file, if it can be read;
// otherwise none, and the sound passes that part as it is.
void loadAmpSounds (devices::Amp&, const Song&, const DeviceValue& device);
} // namespace phazite
