// SPDX-License-Identifier: AGPL-3.0-or-later
// An AI's edits, whether an app's through AI Control (services/AiControl.h) or the Assistant panel's model's
// (services/AssistantChat.h; docs/design/ai.md): every change it asks for goes on a branch of its own, made as its first
// change comes, never on the branch the user was on, and never moves the user. The state lives with the open project
// (ProjectContext.h), forgotten as another opens, and views hear of it through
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
// Runs a command for an AI: one that only reads (Command::readsOnly) or leaves the song as it is (Command::leavesSong) at
// once, wherever the song is, unless a call of the same AI's runs or waits before it, which it follows in order; a change
// only on the AI's own branch, so that nothing an AI does lands on the user's work:
// - An AI is known by its name, not by its session: an app that connects again, or a second chat in it, goes on with the
//   same edit.
// - Its first change makes the branch: refused where the project keeps no versions (it was never saved, and saving asks
//   where, which only the user answers); the song saved first as a version on the current branch where it has changes since
//   its version (no name, so that its summary names it; no madeBy: the changes are the user's), then a branch from it named
//   for the AI and the time of day ("LM Studio 14:32", a number after it where another branch has that name), on which the
//   song goes on. The window isn't held while that version is written, so whatever the user changes meanwhile (an edit, a
//   value set by hand, a plug-in's own settings) is saved again on their branch, and a drag begun waited for, before the
//   branch is made: nothing of the user's goes on the AI's branch. Saved again once at once, then a tick later each time,
//   until the start limit (30 s), past which the change is refused as the song kept changing. Refused at once while a merge
//   waits for its version, which that save would make for the user.
// - Its edit rests, a version of its changes saved on its branch (as Stop saves one, below), once it says it is done
//   (endAssistantSession()), once the user stops it, or, for an app, once it asked nothing for 5 minutes. Its next change
//   goes on there where the song still is on that branch, and otherwise begins another branch from where the user is now.
// - In the middle of its work, where the user switched to another branch, its changes are refused, saying where its branch
//   is; the user is never switched back (an AI never moves the user). Where its branch is gone meanwhile, deleted or merged
//   into the one the user is on, it begins another.
// - One AI edits at a time: the song is on one branch at a time, so two would write on one. Another's change is refused
//   meanwhile, its reads run.
// - Calls wait, in order, while the branch is being made (its version saves on the history's thread first), and are refused
//   all at once where it can't be made.
// - A change never joins the user's edit: a refusal the registry marks busy (a drag or a trial under way, the plug-ins'
//   states or the project's work awaited), and the project's versions being saved or read, is asked again every 50 ms, up
//   to 30 s (a start the same, from its first change), then the AI gets the last refusal's words; any other refusal is the
//   AI's at once. A call that waited 90 s in all is refused rather than run late (AI Control gives up on its answer at 2
//   minutes).
// - Refused too, playing with them, while the song records or a render has its plug-ins, and once the user stopped it; and a
//   change while a version is open in the song's place. A version waits while a merge does.
// - Each change is the registry's one undo step (Command::undoTarget), none of its own: mute, never an undo step, is none
//   here either. A preset whose sounds are copied into the project first makes its step once they are, and is answered then,
//   the calls after it waiting. An AI takes back its own latest steps with ai.undo, never the user's, whatever made them.
// done is called once, on the message thread, maybe later; the registry outlives the project context.
void runForAssistant (ProjectContext&, CommandRegistry&, const AssistantClient&, const juce::String& commandID,
                      const CommandValue& arguments, std::function<void (CommandResult)> done);

// The AI is done for now: an app ended its session (its DELETE, or AI Control turned off or moved), or the Assistant panel's
// model finished its answer. What that session still had waiting is refused, and its edit rests, unless another session of the
// same app has calls waiting.
void endAssistantSession (ProjectContext&, const AssistantClient&);

// The AI editing now, once its branch is made; none otherwise.
std::optional<AssistantEditing> getAssistantEditing (const ProjectContext&);

// Stop (the transport bar's button, and ai.stopEditing): where the song is on the AI's branch and has changes, a version
// saved there (no name; madeBy the AI's name and version; a note listing its steps' names in order, the first 20 and how
// many more), after the change the registry has of it (which it names), once the song is on that branch and the versions can
// save one: never given up on while the project is open. The user stays on its branch to hear it (by track, the version open
// live, A/B), then merges or deletes it. Edits the user made on the AI's branch meanwhile are there too, as on any branch,
// and in that version. False where no AI is editing.
//
// Then nothing an AI app asks changes or plays the song, whichever app and however it connects, until the user lets them go
// on (the bar's Continue, ai.letContinue); it stays so as another project opens. The Assistant panel's model is
// stopped for the turn it was in alone (isAssistantTurnStopped()): the user's next message there lets it go on, and says so
// itself. Reads run all the same.
bool stopAssistantEditing (ProjectContext&);
bool areAssistantAppsStopped (const ProjectContext&);
void letAssistantAppsContinue (ProjectContext&);
bool isAssistantTurnStopped (const ProjectContext&, int turn);

// Every AI call waiting refused with these words (one starting makes no branch), the edits kept: the app's, as a close or a
// quit begins, which may be cancelled; AI Control refuses new calls meanwhile.
void refuseAssistantCalls (ProjectContext&, const juce::String& why);

// An AI's name or version as the network gave it, as a branch's name is made (toBranchName(): no control or format
// characters, one space for each run of white space, at most maxBranchName characters); a name left empty is "AI client".
juce::String toClientName (const juce::String& given);
juce::String toClientVersion (const juce::String& given);

// Registers ai.stopEditing (Stop AI Editing) and ai.letContinue (Let AI Apps Continue), each enabled while it does something,
// offered to people and never to an AI; and ai.undo, offered to an AI alone.
void addAssistantCommands (CommandRegistry&, ProjectContext&);
} // namespace phazite
