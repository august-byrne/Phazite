// SPDX-License-Identifier: AGPL-3.0-or-later
// The tools AI Control offers an AI app (AiControl.h, McpServer.h), made from Phazite's commands: those marked for an assistant
// (Command::assistant), each with a name the Model Context Protocol takes, its command's name and description, and a JSON
// Schema of its parameters (CommandParameter), in the registry's order. The small set is for local models, which choose
// well among a short list of tools; the full set has every command an AI may run.
#pragma once

#include "model/commands/CommandRegistry.h"

#include <juce_core/juce_core.h>

#include <vector>

namespace phazite
{
enum class AiToolSet
{
    small, // the commands marked AssistantTools::small
    full   // those marked small or full
};

struct AiTool
{
    juce::String name {};      // the command's id as one word of small letters, digits and '_': track_set_mute
    juce::String commandID {}; // track.setMute
    juce::String title {};     // the command's name
    juce::String description {};
    CommandValue inputSchema {}; // a JSON Schema of an object: its parameters
    bool readsOnly = false;

    // As tools/list gives it: name, title, description, inputSchema and annotations (readOnlyHint, openWorldHint false).
    CommandValue toJson() const;
};

// The tools of a set, in the registry's order. A command whose name would be longer than maxAiToolName, or the same as an
// earlier one's, is a mistake in the commands' ids, left out: it asserts, or, where problems are asked for, is said there.
std::vector<AiTool> makeAiTools (const CommandRegistry&, AiToolSet, juce::StringArray* problems = nullptr);

// A tool by its name; nullptr if there is none.
const AiTool* findAiTool (const std::vector<AiTool>&, const juce::String& name);

// A command's id as a tool's name: each '.' a '_', a word's capital a '_' and its small letter (section.outline.hipHop is
// section_outline_hip_hop, a run of capitals one word: export.midiFile, export.MIDIFile are export_midi_file), anything else
// that isn't a small letter or a digit a '_', with no '_' twice in a row, first or last.
juce::String makeAiToolName (const juce::String& commandID);
inline constexpr int maxAiToolName = 64; // what clients take

// A JSON Schema of an object whose properties are these parameters: each with its type (integer, number, boolean, string with
// enum for choices, array with items, object with its parts), its range, its description; required as they say, and no other
// property (additionalProperties false).
CommandValue makeInputSchema (const std::vector<CommandParameter>&);
} // namespace phazite
