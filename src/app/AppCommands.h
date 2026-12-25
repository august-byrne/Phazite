// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "model/presets/PresetModel.h"

namespace phazite
{
class CommandRegistry;
class EngineContext;
class ProjectContext;
class ProgressHost;

// The commands that work on the open song and need no window of their own, in the order the app registers them, which
// decides which of two commands on the same key runs, the order of the palette's equal matches and of the shortcuts list:
// undo, redo and the transport, then the selection's, the tracks' (with the playlist's track heights), the sections', the
// song outlines', the mixer's (with freezing and bouncing, whose renders the host shows) and the loop's. The engine context is
// the one the songs play on. The project's own commands are ProjectSession's; the panels' are the UI's.
// The presets' folders are what an AI lists and loads presets from (model/scripting/ScriptCommands.h); without them it finds none.
void addSongCommands (CommandRegistry&, ProjectContext&, EngineContext&, ProgressHost&, const PresetFolders& = {});
} // namespace phazite
