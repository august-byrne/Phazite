// SPDX-License-Identifier: AGPL-3.0-or-later
// Which plug-in a device is, as the song keeps it (Schema.h: pluginFormat, pluginName, pluginMaker, pluginIdentifier,
// pluginUid, pluginInstrument), in Phazite's own types, no juce::PluginDescription: JUCE's module of plug-ins stays with what
// hosts them (player/plugins/internal/PluginHost.h: getIdentities(), the plug-ins scanning found, named so).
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
