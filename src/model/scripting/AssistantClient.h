// SPDX-License-Identifier: AGPL-3.0-or-later
// An AI as Phazite's edits for it know it, and the AI editing the song (model/scripting/AssistantEdits.h): plain values in
// a header of their own, which names no project, so that what the project context keeps of the AIs
// (internal/AssistantEdits.h) includes nothing that includes the project context again.
#pragma once

#include <juce_core/juce_core.h>

namespace phazite
{
// Who asks: an AI app through AI Control (its MCP session's id, and the app as it named itself, its title where it gave one,
// else its name, and its version, as the network brought them: made safe as AssistantEdits.h takes them, toClientName()), or
// the model that answers in Phazite's own Assistant panel (ownChat: its name, which model it is, and which of the user's
// messages it answers). An app is known again by its name; the panel's model by which it is, as the name it is shown by can
// come after its first change, with its provider's list.
struct AssistantClient
{
    juce::String session {}, name {}, version {};
    bool ownChat = false;
    juce::String model {}; // its provider's ID and its own; empty for an app
    int turn = 0;          // the user's message the model answers, counted up; 0 for an app
};

// The AI editing the song: its name, its branch's id, and how many undo steps its changes made there since its last version.
struct AssistantEditing
{
    juce::String client {};
    juce::String branch {};
    int changes = 0;
};
} // namespace phazite
