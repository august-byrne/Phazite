// SPDX-License-Identifier: AGPL-3.0-or-later
// How a plug-in of the song's plays now, as the Project view says it (model/project/ProjectContents.h) and its instance tells
// it (player/plugins/internal/PluginInstances.h).
#pragma once

namespace phazite
{
enum class PluginState
{
    playing,
    loading,   // it opens in the background, as the project opened, and plays once it has
    crashed,   // its helper went, or it crashed as it loaded: it plays nothing until it is reloaded (reloadDevice())
    didntLoad, // its load ended without it for another reason (its helper didn't start, it took too long): the same, why said
    missing,   // it isn't installed here, or scanning hasn't found it
    off        // the project was opened with its plug-ins off, after a crash of Phazite's
};
} // namespace phazite
