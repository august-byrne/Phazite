// SPDX-License-Identifier: AGPL-3.0-or-later
// The commands that scripts and an assistant run with arguments and that give back results (docs/design/commands-keys-help.md:
// Commands with parameters): reads of the song, which change nothing (internal/ScriptReads.h), and changes, each one undo
// step named after its command but mute's and solo's, which are none, as they never are, and playing's
// (internal/ScriptChanges.h). They name what they act on by IDs, as whole numbers, never by what is selected, and times in
// beats (quarter notes, whatever the time signature) from the song's start, notes' from their clip's start. None of them
// selects what it makes, nor is offered to people: menus, keys and the palette show only commands that run without arguments
// (CommandRegistry::isForPeople()).
#pragma once

#include "model/presets/PresetModel.h"

namespace phazite
{
class CommandRegistry;
class ProjectContext;

// Registers them, each acting on the context's open project's song, the devices that can be added read from its plug-in host's
// (Mixer.h: getDeviceTypes()) and the presets from their folders: last of the song's commands (app/AppCommands.cpp:
// addSongCommands()). Each is offered to an assistant: the ones most songs need in its small set of tools
// (AssistantTools::small), the rest in the full set.
void addScriptCommands (CommandRegistry&, ProjectContext&, const PresetFolders&);
} // namespace phazite
