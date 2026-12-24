// SPDX-License-Identifier: AGPL-3.0-or-later
// An AI client's edits through AI Control (services/AiControl.h; docs/design/ai.md): every change it asks for goes on a
// branch of its own, made as its first change comes, never on the branch the user was on, and never moves the user. The
// state lives with the open project (ProjectContext.h), forgotten as another opens, and views hear of it through
// ProjectContext::Listener::assistantChanged(). Plain values, so that the window reaches them. Message thread.
#pragma once

#include "model/commands/CommandRegistry.h"
#include "model/project/ProjectContext.h"
#include "model/scripting/AssistantClient.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <optional>

namespace phazite
{
// Runs a command for an AI client: one that only reads (Command::readsOnly) at once, wherever the song is, unless a call of
// the same session runs or waits before it, which it follows in order; a change only on the client's own branch:
// - A change runs only on the client's own branch, so that nothing an AI does lands on the user's work. Its session's first
//   change makes the branch: refused where the project keeps no versions (it was never saved, and saving asks where, which
//   only the user answers); the song saved first as a version on the current branch where it has changes since its version
//   (no name, so that its summary names it; no madeBy: the changes are the user's), then a branch from it named for the
//   client and the time of day ("LM Studio 14:32", a number after it where another branch has that name), on which the song
//   goes on. The window isn't held while that version is written, so whatever the user changes meanwhile (an edit, a value
//   set by hand, a plug-in's own settings) is saved again on their branch, and a drag begun waited for, before the branch is
//   made: nothing of the user's goes on the AI's branch. Saved again once at once, then a tick later each time, until the
//   start limit (30 s), past which the change is refused as the song kept changing. Refused at once while a merge waits for
//   its version, which that save would make for the user.
// - Later changes run only while the song is on that branch: where the user switched to another, refused, saying where the
//   AI's branch is; the user is never switched back (an AI never moves the user).
// - One AI edits at a time: the song is on one branch at a time, so two would write on one. Another session's change is
//   refused meanwhile, its reads run.
// - Calls wait, in order, while the session's branch is being made (its version saves on the history's thread first), and
//   are refused all at once where it can't be made.
// - A change never joins the user's edit: a refusal the registry marks busy (a drag or a trial under way, the plug-ins'
//   states or the project's work awaited), and the project's versions being saved or read, is asked again every 50 ms, up
//   to 30 s (a session's start the same, from its first change), then the client gets the last refusal's words; any other
//   refusal is the client's at once. A call that waited 90 s in all is refused rather than run late (AI Control gives up on
//   its answer at 2 minutes).
// - Refused too while a version is open in the song's place, while the song records or a render has its plug-ins, and once
//   the session was stopped (its reads run). Stop's version waits while a merge does.
// - Each change is the registry's one undo step (Command::undoTarget), none of its own: mute and the selection, never undo
//   steps, are none here either.
// done is called once, on the message thread, maybe later; the registry outlives the project context.
void runForAssistant (ProjectContext&, CommandRegistry&, const AssistantClient&, const juce::String& commandID,
                      const CommandValue& arguments, std::function<void (CommandResult)> done);

// The client ended its session (its DELETE, or AI Control turned off or moved): what Stop does for it, and it is forgotten,
// what it still had waiting refused.
void endAssistantSession (ProjectContext&, const AssistantClient&);

// The AI editing now, once its branch is made; none otherwise.
std::optional<AssistantEditing> getAssistantEditing (const ProjectContext&);

// Stop (the transport bar's button, and ai.stopEditing): where the song is on the editing session's branch and has changes,
// a version saved there (no name; madeBy the client's name and version; a note listing its steps' names in order, the first
// 20 and how many more), after the change the registry has of it (which it names), once the song is on that branch and the
// versions can save one: never given up on while the project is open. Then that session's changes are refused, its reads run; the user
// stays on its branch to hear it (by track, the version open live, A/B), then merges or deletes it. A new session edits
// again, on a new branch. Edits the user made on the AI's branch meanwhile are there too, as on any branch, and in that
// version. False where no AI is editing.
bool stopAssistantEditing (ProjectContext&);

// Every AI call waiting refused with these words (a session starting makes no branch), the sessions kept: the app's, as a
// close or a quit begins, which may be cancelled; AI Control refuses new calls meanwhile.
void refuseAssistantCalls (ProjectContext&, const juce::String& why);

// An AI client's name or version as the network gave it, as a branch's name is made (toBranchName(): no control or format
// characters, one space for each run of white space, at most maxBranchName characters); a name left empty is "AI client".
juce::String toClientName (const juce::String& given);
juce::String toClientVersion (const juce::String& given);

// Registers ai.stopEditing (Stop AI Editing), enabled while an AI is editing, offered to people and never to an assistant.
void addAssistantCommands (CommandRegistry&, ProjectContext&);
} // namespace phazite
