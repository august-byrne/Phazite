// SPDX-License-Identifier: AGPL-3.0-or-later
// A device that can be added (docs/design.md, section 9): one of Phazite's own (model/base/internal/Devices.h) or a plug-in
// found by scanning, as the device menus, the browser and the plug-in picker list them. The model makes them
// (Mixer.h: getDeviceTypes(); MixerModel.h).
#pragma once

#include "model/base/PluginIdentity.h"

#include <juce_core/juce_core.h>

namespace phazite
{
struct DeviceType
{
    juce::String name;
    juce::String category; // "Instrument" or "Effect"

    // Which plug-in it is, as a song names it; one of Phazite's own as a plug-in in Phazite's own format, by its type ID.
    PluginIdentity identity;

    bool isInstrument = false;
    bool isBuiltIn = false; // one of Phazite's own, rather than a plug-in
};

// The device an identity names: an instrument or an effect, by the identity's name.
DeviceType makeDeviceType (const PluginIdentity&);
} // namespace phazite
