// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's commands: every user action as a named command that menus, shortcuts, the command
// palette and macros run (and, later, scripts and an assistant). The registry has no UI code: menus,
// keys and the shortcuts editor reach it through ui::CommandBridge and ui::KeyDispatcher (src/ui/input). A command that
// changes a project names the song's undo history (Command::undoTarget).
#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <map>
#include <memory>
#include <string_view>
#include <vector>

namespace phazite
{
class SongHistory;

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

    // Runs a command if it exists and is enabled, in one undo step named after it if it changes a project. One that needs
    // the plug-ins' states runs once the gate below lets it (at once, without one, as in the tests), and is true then for
    // having been taken; meanwhile no other command that changes a project, or needs the states, runs (false for those):
    // play, stop, zoom and the views' own do.
    bool invoke (const juce::String& id);
    static bool isEnabled (const Command&);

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
    bool run (const juce::String& id);                 // invoke()'s, once it may
    static bool readsPluginStatesNow (const Command&); // its flag, or its question asked now

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CommandRegistry)
};

// How well a search matches some text: 0 for no match, higher for better matches. Every character
// of the query must appear in the text in order; the start of words and runs of characters score
// higher, and a match of the whole beginning scores highest.
int getMatchScore (const juce::String& query, const juce::String& text);
} // namespace phazite
