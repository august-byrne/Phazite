// SPDX-License-Identifier: AGPL-3.0-or-later
// The plug-ins that an export plays the song without (player/project/Export.h), which its report says: one that isn't
// installed here, didn't load, or is off after Phazite closed unexpectedly. An instrument of them plays nothing, and an effect
// lets what comes into it through as it is. One still loading, or that has crashed, fails the export
// (player/playback/internal/OfflineRender.h). Not for the UI.
#pragma once

#include "model/base/Beats.h"
#include "model/base/Song.h"

#include <juce_core/juce_core.h>

namespace phazite
{
class PluginInstances;

// A sentence for each reason there is, which names the plug-ins and the tracks they are on ("Serum (on Lead) isn't installed on
// this computer, so the song plays without it."): those that would be heard in a part of the song, switched on, on a channel
// that has something to play there (ExportScope.h: hasSomethingToPlay()) and is heard, if only through a send of it or a
// sidechain that listens to it, and whose sound no frozen file holds. The master's only where the sound goes through its
// devices, which that of stems doesn't.
juce::StringArray describeLeftOutPlugins (const Song&, PluginInstances&, BeatRange heard, bool throughMaster);
} // namespace phazite
