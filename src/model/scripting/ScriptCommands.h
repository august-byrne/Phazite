// SPDX-License-Identifier: AGPL-3.0-or-later
// The commands that scripts and an assistant run with arguments and that give back results (docs/design/commands-keys-help.md:
// Commands with parameters): reads of the song, which change nothing (internal/ScriptReads.h), and changes, each one undo
// step named after its command but mute's, which is none, as mute never is (internal/ScriptChanges.h). They name what they
// act on by IDs, as whole numbers, and times in beats (quarter notes, whatever the time signature) from the song's start,
// notes' from their clip's start. None of them selects what it makes, nor is offered to people: menus, keys and the palette
// show only commands that run without arguments (CommandRegistry::isForPeople()).
#pragma once

namespace phazite
{
class CommandRegistry;
class PluginHost;
class Selection;

// Registers them, each acting on the selection's song (the open project's), the devices that can be added read from the
// plug-in host's (Mixer.h: getDeviceTypes()): last of the song's commands (app/AppCommands.cpp: addSongCommands()). Each is
// offered to an assistant in its small set of tools (AssistantTools::small) but selection.set, which is in the full set alone.
void addScriptCommands (CommandRegistry&, Selection&, const PluginHost&);
} // namespace phazite
