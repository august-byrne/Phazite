// SPDX-License-Identifier: AGPL-3.0-or-later
// An AI client as Phazite's edits for it know it, and the AI editing the song (model/scripting/AssistantEdits.h): plain
// values in a header of their own, which names no project, so that what the project context keeps of the AI clients
// (internal/AssistantEdits.h) includes nothing that includes the project context again.
#pragma once

#include <juce_core/juce_core.h>

namespace phazite
{
// An AI client's session: the MCP session's id, and the client as it named itself (its title where it gave one, else its
// name) and its version, as the network brought them (made safe as AssistantEdits.h takes them: toClientName()).
struct AssistantClient
{
    juce::String session {}, name {}, version {};
};

// The AI client editing the song: its name, its branch's id, and how many undo steps its changes made there.
struct AssistantEditing
{
    juce::String client {};
    juce::String branch {};
    int changes = 0;
};
} // namespace phazite
