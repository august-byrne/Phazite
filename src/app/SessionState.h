// SPDX-License-Identifier: AGPL-3.0-or-later
// What the open project's session (ProjectSession.h) is doing, held in one place: the operations under way, each with what
// it waits for, and the tickets their callbacks hold to tell whether they are still wanted.
#pragma once

#include <juce_core/juce_core.h>

#include <memory>
#include <utility>
#include <vector>

namespace phazite
{
// What ProjectSession is doing now: the operations under way (opening a project, saving it, saving a copy of it, closing it,
// quitting, importing a DAWproject, and a command that reads the plug-ins' states), each with what it waits for; whether
// the computer's session is ending; and whether the next project opens with its plug-ins off. Message thread.
//
// An operation begins as the session starts it (begin()), takes a step each time it goes on to wait for something else
// (move()), and ends as it calls back (end()); a first save's copy cancelled (its progress window's Cancel, Escape, a quit)
// calls back as not saved. One whose callbacks are dropped without being called (a copy let go of as another project opens,
// the session going) ends as the last of them goes: what is under way is what a callback still waits to go on with.
//
// Each step gives a Ticket, which the callbacks of that step hold: a callback that comes after a wait asks its ticket
// whether it is still its operation's step (isCurrent()), and the session whether the project the operation is for is
// still the one open (ProjectSession::isStillFor()). That is the one way a stale callback is told apart: one an earlier
// step left, or an operation that ended, does nothing. What only looks (a progress window shown after a second, a wait's
// window as it goes) holds a Watch, which keeps no operation going.
//
// Several operations may be under way at once: the window takes input while a save or a close waits for the plug-ins'
// states (it holds its input only for a command's wait, for work, and while a question or a progress window shows). What
// each combination does:
//
// | Asked for              | While                                   | What happens                                                    |
// |------------------------|-----------------------------------------|-----------------------------------------------------------------|
// | Save                   | a save waits for the plug-ins' states   | Both wait; each saves once as the states are in, in turn; one   |
// |                        |                                         | progress window shows (the first), whose Cancel ends every wait |
// |                        |                                         | for them, each going on with what the plug-ins gave last.       |
// | Close (open, quit...)  | a save waits for the states             | Both wait, and go on in the order asked: a save after a close   |
// |                        |                                         | that opened another project saves nothing, and says nothing.    |
// | Close                  | a close of the project open now is      | The second joins the first (ProjectSession::closeThen()): one   |
// |                        | under way (waits for the states, asks,  | question, whose answer each is told, in the order asked.        |
// |                        | saves), or one that went on to it       |                                                                 |
// | Close                  | a close waits for the states of a       | Both wait. The first goes on with the project open by then      |
// |                        | project another has taken the place of  | (moveToProject()); the second, asked for before it went on, is  |
// |                        |                                         | a close of that project of its own: it waits too, and asks too. |
// | Open (a double-click)  | a question, a file chooser, a progress  | Waits until no dialog shows (ProjectSession::openFile()), then  |
// |                        | window, or the window's hold            | begins, with the close it needs.                                |
// | Quit                   | a question, a file chooser or a         | The dialog comes to the front, and nothing else: the user       |
// |                        | progress window (not the window's hold, | answers it first (Main.cpp: systemRequestedQuit()).             |
// |                        | not the settings' card)                 |                                                                 |
// | Quit                   | a command waits for the states          | Waits until the command has run or been dropped, then begins.   |
// | Quit                   | work holds the window (a song read from | The work is cancelled first (cancelWork(): a first save's or    |
// |                        | the versions, an audio file's, a first  | Save As's copy stops, and its save calls back as not saved, the |
// |                        | save's or Save As's copy, a damaged     | close that asked for it as not closed; a damaged project's      |
// |                        | file's copies, Clean Up's deletion)     | copies read stops, offering nothing), then the close begins,    |
// |                        |                                         | once all of it has let go of the window (afterWorkHold()).      |
// | Quit                   | a save or a close waits for the states, | A close begins beside it (the rows above).                      |
// |                        | its window not shown yet                |                                                                 |
// | A command (the gate)   | a save or a close waits for the states  | Waits too, holding the window; each goes on as the states are   |
// |                        |                                         | in, in the order asked.                                         |
// | Anything               | the computer's session ending           | Every wait for the states goes on at once, with what the        |
// |                        |                                         | plug-ins gave last, and a new one doesn't wait; held work is    |
// |                        |                                         | cancelled; a close begins unless one waits for the states or a  |
// |                        |                                         | dialog shows.                                                   |
// | Auto Save              | anything                                | Saves on its own (Project.h: AutosaveTimer): not an operation   |
// |                        |                                         | here; a project closing stops it.                               |
// | Open, Import's chooser | anything                                | Asked before the operation begins: closing it changes nothing.  |
// | or Open Recent's menu  |                                         |                                                                 |
class SessionState
{
public:
    SessionState() = default;

    enum class Doing
    {
        opening,   // a project: the question after a crash, its autosave's, a damaged file's copies read and offered
        saving,    // Save, or the save a close's question asks for: where an untitled project goes, then its states or its copy
        savingAs,  // Save As: where the copy goes, then its copy
        closing,   // the open project: its plug-ins' states, then whether to save its changes (or a copy of it: Save As)
        quitting,  // what the versions of the projects that closed still write, as Phazite quits
        importing, // a DAWproject: its audio unpacked, then the open project closed; or a branch of the open one made
        command    // a command that reads the plug-ins' states (the context's gate), until it has run or been dropped
    };

    enum class Waiting
    {
        nothing,      // it goes on now
        answer,       // the user's: a question, or where a file goes
        pluginStates, // the open project's plug-ins' states
        work,         // work that holds the window or shows its progress: a first save's or Save As's copy, a damaged
                      // project's copies read, an import's audio unpacked or its branch made
        versions,     // what the versions of the projects that closed still write
        save,         // a save it began (a close whose question was answered Save, for an untitled project)
        close         // a close it began (an open, an import: the project open before)
    };

    // Whether an operation may wait for that: what each one's steps are, which move() asserts.
    static bool canWait (Doing, Waiting) noexcept;

    struct Operation;
    class Watch;

    // What a step's callbacks hold.
    class Ticket
    {
    public:
        Ticket() = default;

        bool isCurrent() const noexcept;  // its operation under way, at this step still
        bool isUnderWay() const noexcept; // its operation under way, at this step or a later one
        Doing getDoing() const noexcept;
        Waiting getWaiting() const noexcept;   // at this step
        int getProjectNumber() const noexcept; // the project it is for (ProjectContext::getProjectNumber())

    private:
        friend class SessionState;
        friend class Watch;
        std::shared_ptr<Operation> operation;
        int step = 0;
        Waiting waiting = Waiting::nothing;
    };

    // A step looked at, without keeping its operation going.
    class Watch
    {
    public:
        Watch() = default;
        Watch (const Ticket&); // not explicit: a step's ticket is handed where its watch is asked for

        bool isCurrent() const noexcept;
        bool isUnderWay() const noexcept;         // its operation under way, at this step or a later one
        int getProjectNumber() const noexcept;    // the project it was for
        int getProjectNumberNow() const noexcept; // the project its operation is for now (moveToProject()); 0 once it is over

    private:
        std::weak_ptr<Operation> operation;
        int step = 0, projectNumber = 0;
    };

    // An operation begun, for the project open now, waiting for nothing yet.
    Ticket begin (Doing, int projectNumber);

    // The steps after that change only the operation, which its tickets share, so that what outlives the session (a progress
    // window) may take them too.
    //
    // Its next step, from the step the ticket is (which must be current): what it waits for now. The ticket before is stale
    // from now on.
    static Ticket move (const Ticket& from, Waiting);

    // A close whose wait for the plug-ins' states is over when another project is open than the one it was for: it closes the
    // one open now, from its start. From closing, waiting for nothing (the step after that wait).
    static Ticket moveToProject (const Ticket& from, int projectNumber);

    // The operation over, from its current step.
    static void end (const Ticket&);

    // The operation over if the ticket is still its step (a progress window going before what it showed was over: its
    // Cancel); false if it had gone on.
    static bool endIfCurrent (const Ticket&);

    // What is under way.
    bool isIdle() const;
    bool isDoing (Doing) const;
    bool isDoing (Doing, Waiting) const;
    juce::String describe() const; // "closing (pluginStates), command (pluginStates)"; "idle" for nothing

    // The computer's session ending (or not after all): while it ends, nothing waits for the plug-ins' states.
    void setEnding (bool shouldEnd) noexcept { ending = shouldEnd; }
    bool isEnding() const noexcept { return ending; }

    // The next project the session opens opens with its plug-ins off (the user's choice after a crash), and plug-ins load
    // again once it is open: asked for, and taken by the session as it sets that project (true once).
    void openNextWithoutPlugins() noexcept { nextWithoutPlugins = true; }
    bool takeOpenWithoutPlugins() noexcept { return std::exchange (nextWithoutPlugins, false); }

    static juce::String getName (Doing);
    static juce::String getName (Waiting);

private:
    std::vector<std::weak_ptr<Operation>> operations; // in the order begun; those that ended are dropped as the next begins
    bool ending = false, nextWithoutPlugins = false;

    template <typename Visit>
    void forEachUnderWay (Visit&&) const;

    JUCE_DECLARE_NON_COPYABLE (SessionState)
};
} // namespace phazite
