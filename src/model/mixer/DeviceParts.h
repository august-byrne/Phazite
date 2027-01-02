// SPDX-License-Identifier: AGPL-3.0-or-later
// What people look for by a name of its own and Phazite has as a part of one of its devices: a flanger is a mode of Motion, a
// de-esser a dynamic band of the EQ, a gate a shape of the Compressor's curve (docs/design/decisions.md, "Sound and devices"). And the
// other words its devices go by: an echo is a Delay. For a search for a device to add (services/Library.h: searchDevices()).
#pragma once

#include <juce_core/juce_core.h>

#include <utility>
#include <vector>

namespace phazite
{
struct DevicePart
{
    juce::String name;            // as other programs name such a device: "Flanger"
    juce::StringArray otherWords; // it is looked for by, besides its name and its device's

    // What the device starts with to be it, by its parameters' IDs (DeviceType::start): its mode, or the few values that make
    // it one; the rest is as the device always starts.
    std::vector<std::pair<juce::String, float>> start;
};

// The parts of one of Phazite's own devices, by its type ID, in the order of its modes; none for a device without any, and
// for a plug-in.
std::vector<DevicePart> getDeviceParts (const juce::String& typeID);

// The other words one of Phazite's own devices is looked for by, besides its name; none for a plug-in.
juce::StringArray getOtherDeviceWords (const juce::String& typeID);
} // namespace phazite
