// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's commands: every user action as a named command that menus, shortcuts, the command
// palette and macros run, and scripts and an assistant, with arguments (docs/design/commands-keys-help.md: Commands with
// parameters). The registry has no UI code: menus, keys and the shortcuts editor reach it through ui::CommandBridge and
// ui::KeyDispatcher (src/ui/input). A command that changes a project names the song's undo history (Command::undoTarget).
#pragma once

#include "CommandValue.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace phazite
{
class SongHistory;

//==============================================================================
// What a command takes from a script or an assistant: a parameter, by its name, of a kind. Text a user reads (its
// description) comes from the strings table; its name and its choices are what scripts name, never shown (not user text).
struct CommandParameter
{
    juce::String name {};        // as an argument names it: "track", "notes"
    CommandValue::Kind kind {};  // boolean, integer (an ID too), number, text, list or record; never none
    juce::String description {}; // one sentence: what it is, its unit, and what leaving it out means where it may be
    bool required {};
    std::optional<double> minimum {}, maximum {}; // a number's or a whole number's least and greatest
    juce::StringArray choices {};                 // text that must be one of these words, where there are any
    // A record's fields; a list's item, as the one parameter here (its name says what an item is: "note").
    std::vector<CommandParameter> parts {};
};

// What a command run with arguments gives back: what it read or made (a record, as a rule: { "track": 12 }), or why it
// didn't run, said for a person or an assistant to read and act on; and whether that refusal could pass a moment later
// (busy: another command waits for the plug-ins' states, the project for work of its own, or an edit that spans events is
// under way on the song), which is worth asking again, unlike any other failure.
struct CommandResult
{
    bool ok = true;
    CommandValue value {};
    juce::String error {};
    bool busy = false;

    static CommandResult success (CommandValue value = {}) { return { true, std::move (value), {}, false }; }
    static CommandResult failure (const juce::String& why) { return { false, {}, why, false }; }
    static CommandResult busyNow (const juce::String& why) { return { false, {}, why, true }; }
};

// Whether an assistant is offered a command as one of its tools (services/AiTools.h): in the small set that local models
// handle well and the full set, in the full set alone, or not at all (the default: the views', the files', the versions',
// the app's own, and anything that opens a window or waits on the user).
enum class AssistantTools
{
    none,
    full,
    small
};

//==============================================================================
// Written with designated initializers that leave out what a command doesn't need. Every member has
// a default ({}), because GCC's -Wmissing-field-initializers warns about left-out members without one.
struct Command
{
    juce::String id {};            // stable, e.g. "transport.playStop": keymaps and macros refer to it
    juce::String name {};          // shown in menus, the palette and as the undo step's name
    juce::String category {};      // "Transport", "Edit", "Project", "View", ...
    juce::String description {};   // one sentence, for hover help and the hint bar
    juce::StringArray synonyms {}; // other words the palette's search should match
    std::function<void()> perform {};
    std::function<bool()> isEnabled {}; // optional: when false the command is greyed out and doesn't run
    // Optional: the undo history of the project this command changes (Undo.h: undoTargetOf(); ProjectContext's
    // getSongHistory()): an opaque pointer, which only the model reads. Running the command then begins an undo step named
    // after it (an UndoStep, Undo.h), so the whole command undoes in one go.
    std::function<SongHistory*()> undoTarget {};
    std::function<bool()> isTicked {}; // optional: for on/off settings, shown with a tick in menus
    // Optional: the name as it is now, which menus and the palette show, such as "Undo Change Volume".
    std::function<juce::String()> currentName {};
    // Optional: when commands share a key, the enabled one with the highest priority runs. Commands for
    // selected notes use notePriority, so the arrow keys move notes while notes are selected and select
    // tracks otherwise; so do those for selected automation points and devices (Ctrl+G groups them).
    int keyPriority {};
    // Optional: whether holding the command's key runs it again each time the key repeats, for commands
    // that take a step (nudging, zooming, moving through tracks, undo). Others run once per press, so that
    // holding Space doesn't start and stop playing over and over.
    bool repeatsWhileHeld {};
    // Optional: called when the key that ran the command is let go. The tools use it to spring back.
    std::function<void()> keyReleased {};
    // Optional: whether it puts the playhead elsewhere (Go to End, Go to Next Section), which the playlist then shows, turning
    // its page where that is out of view.
    bool movesPlayhead {};
    // Optional: whether the command's keys work while a plug-in's window has the keyboard focus, so that a sound can be
    // played while it is tweaked (play and stop). The plug-in gets every other key.
    bool overPlugins {};
    // Optional: whether it reads what the project's plug-ins hold of their own (it stores their states into the song, or
    // copies, saves or restores them: a commit, a preset saved, Save As), always; or, for one whose acting on them depends
    // on what is selected (Delete and Duplicate of tracks), whether it does now, asked as it is invoked. It then runs once
    // the plug-ins that said they changed have given their states (CommandRegistry::setPluginStatesGate()), so that it
    // holds what they play now, not what they gave last (known bug 166).
    bool needsPluginStates {};
    std::function<bool()> readsPluginStates {};
    // Optional: whether its change comes later than its perform, as an undo step of its own made once work in the background
    // is done (Normalize and Quantize Audio: model/arrangement/internal/AudioWork.h); its registry opens no step for it, and
    // a macro, which promises one undo step for all it runs, refuses it (addMacro()).
    bool changesLater {};

    // Optional, for scripts and an assistant (docs/design/commands-keys-help.md: Commands with parameters): what it takes, and
    // its run with those arguments, which gives back a result. Its arguments are checked against its parameters before it
    // runs (CommandRegistry::checkArguments()), so it reads them knowing their kinds and ranges; with undoTarget, its run is
    // one undo step named as perform's is. A command needs perform, performWith or both: one with performWith alone (it needs
    // arguments, or only reads) runs only with arguments, and menus, keys and the palette don't offer it (isForPeople()).
    std::vector<CommandParameter> parameters {};
    std::function<CommandResult (const CommandValue& arguments)> performWith {};
    // Optional: it only reads (the song, the selection) and changes nothing: never an undo step, nor any other change.
    bool readsOnly {};
    // Optional: it changes nothing that a version of the song holds: it plays the song or moves in it (play, stop, the loop),
    // or makes something that stays outside the song. So an assistant's runs without a branch of its own
    // (model/scripting/AssistantEdits.h), and during an edit under way.
    bool leavesSong {};
    // Optional: whether an assistant is offered it as a tool, and in which set.
    AssistantTools assistant {};

    static constexpr int notePriority = 1;
};

// The command's name as menus and the palette show it now (its currentName, if it has one).
juce::String getCurrentName (const Command&);

// A command's synonyms from the strings table, where they are one text with a comma after each ("click, beat, tick"), so
// that a translator writes a language's own words, as many as it needs: each, without the spaces around it.
juce::StringArray splitSynonyms (std::string_view synonyms);

// What the command that changed a project last made that its name doesn't say ("4 copies didn't fit..."), told as it ran
// (UndoStep::tellOutcome(), internal/Undo.h), for the hint bar to say once a registry's listener hears it ran; empty if it
// said nothing. Taking it clears it. Message thread only.
juce::String takeCommandOutcome();

//==============================================================================
class CommandRegistry
{
public:
    CommandRegistry() = default;
    ~CommandRegistry(); // its listeners (a ui::CommandBridge) go first

    // Adds a command; its id must be new, and it needs a name and an action. False if not.
    bool add (Command);

    // A command that runs other commands in order, as one undo step (named after the macro); the plug-ins' states got
    // first, once, if a step of it reads them. False, with why if asked, for one that holds a command whose change comes
    // later (changesLater), which would make a step of its own after the macro's.
    bool addMacro (const juce::String& id, const juce::String& name, const juce::StringArray& commandIDs, juce::String* whyNot = nullptr);

    const Command* find (const juce::String& id) const;
    juce::Array<const Command*> getAll() const;

    // The commands in the order they were added: JUCE's command numbers and the order in which keys find commands
    // follow it.
    int getNumCommands() const noexcept { return (int) commands.size(); }
    const Command* getCommand (int index) const; // nullptr if there is none
    int indexOf (const juce::String& id) const;  // -1 if there is none

    // Runs a command if it exists, is enabled and has perform (one with performWith alone runs only with arguments, below),
    // in one undo step named after it if it changes a project. One that needs
    // the plug-ins' states runs once the gate below lets it (at once, without one, as in the tests), and is true then for
    // having been taken; meanwhile no other command that changes a project, or needs the states, runs (false for those):
    // play, stop, zoom and the views' own do. didntRun, where given, is told of one taken so that doesn't run after all: the
    // wait was cancelled, or it can't run any more.
    bool invoke (const juce::String& id, std::function<void()> didntRun = {});
    static bool isEnabled (const Command&);

    // Runs a command with arguments, for a script or an assistant: a record of them by their parameters' names (none or an
    // empty record for none). Checked first (checkArguments()), then run by its performWith (by its perform, giving back
    // nothing, for one without), in one undo step named after it if it changes a project, as invoke() runs it; done is called
    // with what it gave back: at once, or once the plug-ins' states are in for one that needs them (as invoke() waits). A
    // failure, with why, for a command that doesn't exist, isn't enabled now, takes arguments it doesn't, or can't run now
    // (another command waits for the plug-ins' states, or the project for work of its own; or, for one that changes the song, a
    // gesture or a trial is under way on any song, which what it changes would join: Undo.h, isAnyEditInProgress()),
    // each of the last busy, at once, without waiting: the caller asks again. The listeners hear it ran, as
    // they hear invoke(), where it ran (not where its performWith refused, an ID that names nothing). done is called exactly
    // once, but never once the registry is gone. Message thread only: never the audio thread.
    // aboutToRun, where given, is called just before the run, in the same call: what the user did while it waited for the
    // plug-ins' states is done by then, and what comes between it and done is the run's alone. Not called for one refused.
    void invoke (const juce::String& id, const CommandValue& arguments, std::function<void (CommandResult)> done,
                 std::function<void()> aboutToRun = {});

    // The same for a command that doesn't wait for the plug-ins' states (as in tests): its result, at once; a failure for one
    // that would wait.
    CommandResult invokeNow (const juce::String& id, const CommandValue& arguments = {});

    // Whether arguments suit a command's parameters: a record (or none, for none) naming only parameters it has, each of its
    // kind (a whole number where a number is asked for is one; a number that is whole where a whole number is asked for is
    // one), within its range and among its choices (exactly: text is compared as it is), every required one there, a list's
    // items and a record's fields checked alike; a member that is none (JSON's null) counts as one left out. A success, or a
    // failure saying which argument, by its path ("notes[3].pitch"), and why.
    static CommandResult checkArguments (const Command&, const CommandValue& arguments);

    // Whether menus, keys, the palette and the shortcuts editor offer a command: one that runs without arguments (it has
    // perform) and doesn't only read.
    static bool isForPeople (const Command&);

    // What runs a command that needs the plug-ins' states (the app's open project, which asks its plug-ins and shows a wait
    // of more than a second in its progress window): it calls back once, with true once the states are in (or the wait was
    // given up on, which goes on with what each gave last), or false if the command is not to run (another project opened
    // meanwhile). Whether a command waits for it now.
    using PluginStatesGate = std::function<void (std::function<void (bool run)>)>;
    void setPluginStatesGate (PluginStatesGate gate) { pluginStatesGate = std::move (gate); }
    bool isWaitingForPluginStates() const noexcept { return waitingForStates; }

    // What says the open project waits for work of its own before a command changes it (the app's: ProjectContext's
    // isHoldingForWork(), while a branch's song is read to switch to it): meanwhile, as while a command waits for the
    // plug-ins' states, no command that changes a project, or needs the states, runs (invoke() is false for those).
    void setBusyCheck (std::function<bool()> check) { busyCheck = std::move (check); }

    // The command palette's search: matches on the name, category and synonyms, best first.
    juce::Array<const Command*> search (const juce::String& query, int maxResults = 20) const;

    // Told about each command added from then on (the ones added before are getCommand()'s), and about each command that
    // invoke() ran, once it has run.
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void commandAdded (const Command&) = 0;
        virtual void commandInvoked (const Command&) {}
    };

    void addListener (Listener*);
    void removeListener (Listener*);

private:
    std::vector<std::unique_ptr<Command>> commands;
    std::map<juce::String, size_t> indexByID;
    juce::ListenerList<Listener> listeners;
    PluginStatesGate pluginStatesGate;
    std::function<bool()> busyCheck;
    bool waitingForStates = false;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true); // what the gate calls back checks

    void runWithoutUndoStep (const Command&);
    static bool readsPluginStatesNow (const Command&); // its flag, or its question asked now

    // Why a command found by its id can't be invoked now, or none where it can: it isn't there, it is greyed out, or, for one
    // that changes a project or reads the plug-ins' states, another waits for the states or the project for work of its own.
    std::optional<CommandResult> refuseNow (const juce::String& id) const;

    // Whether a command run with arguments would join an edit under way (Undo.h: isAnyEditInProgress()): any that only
    // reads, or leaves the song as it is, doesn't.
    static bool isInEdit (const Command&);

    // Asks the gate for the plug-ins' states: then runs once they are in, or cancelled where the command is not to run;
    // neither once the registry is gone.
    void waitForPluginStates (std::function<void()> then, std::function<void()> cancelled);

    // invoke()'s, once it may: the command found again by its id, still enabled, run by its perform (arguments none) or
    // its performWith (by its perform, giving back nothing, for one without), in one undo step named after it where it
    // changes a project; its listeners told it ran, where it did.
    CommandResult run (const juce::String& id, const CommandValue* arguments, const std::function<void()>& aboutToRun = {});

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CommandRegistry)
};

// How well a search matches some text: 0 for no match, higher for better matches. Every character
// of the query must appear in the text in order; the start of words and runs of characters score
// higher, and a match of the whole beginning scores highest.
int getMatchScore (const juce::String& query, const juce::String& text);
} // namespace phazite
