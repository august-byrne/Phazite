// SPDX-License-Identifier: AGPL-3.0-or-later
// The plug-ins of files Phazite put in a folder of its own (the catalogue's installs: services/CatalogueInstalls.h), taken
// into the plug-ins Phazite knows as a scan takes any plug-in, in a helper (player/engine/internal/PluginScanner.h), and let
// go of as they are removed. The list they join is the one the plug-in list's window shows and the settings keep.
#pragma once

#include "player/engine/EngineContext.h"

#include <juce_core/juce_core.h>

#include <memory>

namespace phazite
{
class PluginFileScan
{
public:
    // On the engine context, which outlives it.
    explicit PluginFileScan (EngineContext&);
    ~PluginFileScan();

    // Scans each file (a VST3's bundle or single file) in a helper of its own, each with the scan's time limit, and adds what
    // it finds to the plug-ins Phazite knows, as a scan by the plug-in list's window would: how many plug-ins it added. It
    // blocks while the helper scans: any thread but the message thread. A file that crashes or hangs its helper adds
    // nothing, and nothing is blacklisted.
    int scan (const juce::StringArray& files);

    // Stops a scan under way from another thread: the helper ends, and the file it was on adds nothing.
    void cancel();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;

    JUCE_DECLARE_NON_COPYABLE (PluginFileScan)
};

// Forgets every plug-in Phazite knows whose file is in the folder, or is the folder: how many. Any thread.
int forgetPluginsIn (EngineContext&, const juce::File& folder);

// The plug-ins Phazite knows whose files are in the folder, by their names, for the tests. Any thread.
juce::StringArray findPluginsIn (EngineContext&, const juce::File& folder);
} // namespace phazite
