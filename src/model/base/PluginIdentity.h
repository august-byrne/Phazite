// SPDX-License-Identifier: AGPL-3.0-or-later
// Which plug-in a device is, as the song keeps it (Schema.h: pluginFormat, pluginName, pluginMaker, pluginIdentifier,
// pluginUid, pluginInstrument), in Phazite's own types, no juce::PluginDescription: the plug-ins' module stays out of the
// model's base (Mixer.h's getPluginIdentity() makes one).
#pragma once

#include <juce_core/juce_core.h>

namespace phazite
{
struct PluginIdentity
{
    juce::String format {}, name {}, maker {}, identifier {};
    int uid = 0;
    bool instrument = false;

    bool operator== (const PluginIdentity&) const = default;
};
} // namespace phazite
