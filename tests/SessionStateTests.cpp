// SPDX-License-Identifier: AGPL-3.0-or-later
// What the app's session is doing (src/app/SessionState.h): its operations' steps and tickets alone, and the session's
// opens, saves and closes going through them to idle again, by every answer and cancel, without plug-ins (the waits for
// plug-ins' states are in SandboxedPluginTests.cpp). Nothing here may reach a dialog: Linux CI has no display.
#include "SessionIdle.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSongOwn.h"
#include "UiTestHelpers.h"
#include "app/ProjectSession.h"
#include "app/SessionState.h"
#include "model/project/internal/Project.h"
#include "services/RecentProjects.h"
#include "services/Settings.h"

#include <memory>
#include <optional>

namespace
{
using Doing = phazite::SessionState::Doing;
using Waiting = phazite::SessionState::Waiting;
using SessionState = phazite::SessionState;
using Answer = phazite::ProjectSession::UnsavedChanges;

// A session of its own, with a saved project made for it (not open yet), and what it said.
struct Session
{
    Session()
    {
        juce::String error;
        auto made = phazite::Project::create (temp.folder.getChildFile ("Projects"), "Song", error);
        REQUIRE (made != nullptr);
        file = made->getFile();

        session.onError = [this] (const juce::String& title, const juce::String&) { errors.add (title); };
        session.onNotice = [] (const juce::String&, const juce::String&) {};
        session.setAutoSave (false);
    }

    phazite::Song& getSong() { return session.getProject()->getSong(); }

    phazite::test::TemporaryFolder temp;
    juce::File file;
    phazite::Settings settings;
    phazite::RecentProjects recent { settings };
    phazite::ProjectSession session { phazite::test::getEngineContext(), recent, temp.folder.getChildFile ("Projects"),
                                      temp.folder.getChildFile ("Unsaved") };
    juce::StringArray errors;
};
} // namespace

TEST_CASE ("An operation's ticket is its step's until the operation goes on or ends; one of an earlier step does nothing")
{
    SessionState state;
    CHECK (state.isIdle());
    CHECK (state.describe() == "idle");

    const auto begun = state.begin (Doing::closing, 7);
    CHECK (begun.isCurrent());
    CHECK (begun.getProjectNumber() == 7);
    CHECK (state.isDoing (Doing::closing));
    CHECK_FALSE (state.isDoing (Doing::closing, Waiting::pluginStates));
    CHECK (state.describe() == "closing (nothing)");

    // Waiting for the plug-ins' states: the ticket before is stale, its operation under way.
    const auto waiting = SessionState::move (begun, Waiting::pluginStates);
    CHECK (waiting.isCurrent());
    CHECK_FALSE (begun.isCurrent());
    CHECK (begun.isUnderWay());
    CHECK (state.isDoing (Doing::closing, Waiting::pluginStates));
    CHECK (state.describe() == "closing (pluginStates)");

    // A watch of that step sees it end as the operation goes on; ending it by a stale ticket does nothing.
    const SessionState::Watch watched (waiting);
    CHECK (watched.isCurrent());
    CHECK (watched.getProjectNumber() == 7);
    const auto after = SessionState::move (waiting, Waiting::nothing);
    CHECK_FALSE (watched.isCurrent());
    CHECK_FALSE (SessionState::endIfCurrent (waiting));
    CHECK (after.isCurrent());

    // Another project open meanwhile: the close goes on to it, a step of its own.
    const auto again = SessionState::moveToProject (after, 8);
    CHECK (again.isCurrent());
    CHECK (again.getProjectNumber() == 8);
    CHECK_FALSE (after.isCurrent());
    CHECK (state.isDoing (Doing::closing, Waiting::nothing));

    SessionState::end (again);
    CHECK_FALSE (again.isCurrent());
    CHECK_FALSE (again.isUnderWay());
    CHECK (state.isIdle());
}

TEST_CASE ("Operations under way at once each say what they wait for, and the session is idle once each has ended")
{
    SessionState state;
    const auto save = SessionState::move (state.begin (Doing::saving, 1), Waiting::pluginStates);
    const auto close = SessionState::move (state.begin (Doing::closing, 1), Waiting::pluginStates);
    const auto command = SessionState::move (state.begin (Doing::command, 1), Waiting::pluginStates);
    CHECK (state.describe() == "saving (pluginStates), closing (pluginStates), command (pluginStates)");

    SessionState::end (command);
    CHECK_FALSE (state.isDoing (Doing::command));
    CHECK (state.isDoing (Doing::closing, Waiting::pluginStates));

    const auto asking = SessionState::move (close, Waiting::answer);
    CHECK_FALSE (state.isDoing (Doing::closing, Waiting::pluginStates));
    CHECK (state.isDoing (Doing::closing, Waiting::answer));

    SessionState::end (asking);
    SessionState::end (save);
    CHECK (state.isIdle());

    // What each operation may wait for.
    CHECK (SessionState::canWait (Doing::command, Waiting::pluginStates));
    CHECK_FALSE (SessionState::canWait (Doing::command, Waiting::answer));
    CHECK (SessionState::canWait (Doing::quitting, Waiting::versions));
    CHECK_FALSE (SessionState::canWait (Doing::quitting, Waiting::pluginStates));
    CHECK (SessionState::canWait (Doing::closing, Waiting::save));
    CHECK_FALSE (SessionState::canWait (Doing::savingAs, Waiting::pluginStates));
    CHECK (SessionState::canWait (Doing::savingAs, Waiting::work)); // its copy, in the background
    CHECK (SessionState::canWait (Doing::closing, Waiting::work));  // Save As from its question
    CHECK (SessionState::canWait (Doing::opening, Waiting::close));
    CHECK (SessionState::canWait (Doing::importing, Waiting::work));

    for (const auto doing :
         { Doing::opening, Doing::saving, Doing::savingAs, Doing::closing, Doing::quitting, Doing::importing, Doing::command })
        CHECK (SessionState::canWait (doing, Waiting::nothing));
}

TEST_CASE ("An operation whose callbacks are dropped without being called ends as the last of them goes; a watch keeps none")
{
    SessionState state;
    SessionState::Watch watched;

    {
        // A callback that holds its step, as a progress window's copy holds a first save's, deleted without being called.
        auto callback = std::make_unique<std::function<void()>> ([step = SessionState::move (state.begin (Doing::saving, 1), Waiting::work)]
                                                                 { juce::ignoreUnused (step); });
        watched = SessionState::Watch (SessionState::move (state.begin (Doing::closing, 1), Waiting::save));
        CHECK (state.isDoing (Doing::saving, Waiting::work));
        CHECK_FALSE (watched.isCurrent()); // its ticket gone with the line above: nothing held it
        CHECK_FALSE (state.isDoing (Doing::closing));
        callback = nullptr;
    }

    CHECK (state.isIdle());

    // Tickets outlive the state they came from (a session gone while a callback still holds one): they still answer.
    auto gone = std::make_unique<SessionState>();
    const auto left = gone->begin (Doing::opening, 3);
    gone = nullptr;
    CHECK (left.isCurrent());
    SessionState::end (left);
    CHECK_FALSE (left.isUnderWay());
}

TEST_CASE ("The computer's session ending, and the next project opened without its plug-ins, are the state's too")
{
    SessionState state;
    CHECK_FALSE (state.isEnding());
    state.setEnding (true);
    CHECK (state.isEnding());
    state.setEnding (false);
    CHECK_FALSE (state.isEnding());

    // Taken once, by the project set next.
    CHECK_FALSE (state.takeOpenWithoutPlugins());
    state.openNextWithoutPlugins();
    CHECK (state.takeOpenWithoutPlugins());
    CHECK_FALSE (state.takeOpenWithoutPlugins());
}

TEST_CASE ("A close waits for the answer to its question, and every answer leaves the session idle")
{
    Session s;
    s.session.openProject (s.file);
    REQUIRE (s.session.getProject() != nullptr);
    phazite::test::checkSessionIdle (s.session);

    std::function<void (Answer)> answer;
    s.session.askToSave = [&answer] (const juce::File&, const juce::String&, std::function<void (Answer)> then)
    { answer = std::move (then); };

    for (const auto choice : { Answer::cancel, Answer::discard, Answer::save })
    {
        CAPTURE ((int) choice);
        phazite::test::changeSongInStep (s.getSong(), "pop");
        std::optional<bool> closed;
        s.session.closeThen ([&closed] (bool wasClosed) { closed = wasClosed; });
        REQUIRE (answer != nullptr);
        CHECK (s.session.getState().isDoing (Doing::closing, Waiting::answer));
        CHECK_FALSE (closed.has_value());

        std::exchange (answer, nullptr) (choice);
        REQUIRE (closed.has_value());
        CHECK (*closed == (choice != Answer::cancel));
        phazite::test::checkSessionIdle (s.session);
    }

    CHECK (s.file.loadFileAsString().contains ("pop")); // saved by the last answer
    CHECK (s.errors.isEmpty());
}

TEST_CASE ("A close whose save fails asks again; Save As there, its file chooser cancelled, leaves the project open and the session idle")
{
    Session s;
    s.session.setAutoSave (true);
    s.session.openProject (s.file);
    REQUIRE (s.session.getProject() != nullptr);
    phazite::test::changeSongInStep (s.getSong(), "pop");

    // A folder where the project file goes, which a file can't take the place of.
    REQUIRE (s.file.deleteFile());
    REQUIRE (s.file.createDirectory().wasOk());
    REQUIRE (s.file.getChildFile ("In the way").replaceWithText ("in the way"));

    juce::StringArray asked;
    std::function<void (Answer)> answer;
    s.session.askToSave = [&] (const juce::File&, const juce::String& saveFailed, std::function<void (Answer)> then)
    {
        asked.add (saveFailed);
        answer = std::move (then);
    };

    std::function<void (const juce::File&)> choose;
    s.session.chooseSaveFile = [&choose] (const juce::File&, std::function<void (const juce::File&)> then) { choose = std::move (then); };

    std::optional<bool> closed;
    s.session.closeThen ([&closed] (bool wasClosed) { closed = wasClosed; });
    REQUIRE (asked.size() == 1); // Auto Save's save failed: it asks
    CHECK (asked[0].isNotEmpty());
    CHECK (s.session.getState().isDoing (Doing::closing, Waiting::answer));

    // Save As: where the copy goes, still the close's question.
    std::exchange (answer, nullptr) (Answer::saveAs);
    REQUIRE (choose != nullptr);
    CHECK (s.session.getState().isDoing (Doing::closing, Waiting::answer));
    CHECK_FALSE (closed.has_value());

    std::exchange (choose, nullptr) (juce::File());
    REQUIRE (closed.has_value());
    CHECK_FALSE (*closed);
    phazite::test::checkSessionIdle (s.session);
    CHECK (s.session.getProject()->hasUnsavedChanges());

    // Save As again, a place chosen, its copy cancelled by Escape: the close calls back as not closed, as at Cancel.
    closed.reset();
    REQUIRE (s.temp.folder.getChildFile ("Elsewhere").createDirectory().wasOk());
    s.session.closeThen ([&closed] (bool wasClosed) { closed = wasClosed; });
    REQUIRE (answer != nullptr);
    std::exchange (answer, nullptr) (Answer::saveAs);
    REQUIRE (choose != nullptr);
    std::exchange (choose, nullptr) (s.temp.folder.getChildFile ("Elsewhere").getChildFile ("Song"));
    CHECK (s.session.getState().isDoing (Doing::closing, Waiting::work));
    CHECK (s.session.cancelHeldWork());
    REQUIRE (closed.has_value());
    CHECK_FALSE (*closed);
    phazite::test::dispatchPendingMessages();
    phazite::test::checkSessionIdle (s.session);
    CHECK (s.session.getProject()->hasUnsavedChanges());
}

TEST_CASE ("A close whose question asks for an untitled project's first save waits for it; cancelled, either way, both end")
{
    Session s;
    REQUIRE (s.session.createProject ({}).wasOk());
    REQUIRE (s.session.isUntitled());

    s.session.askToSave = [] (const juce::File&, const juce::String&, std::function<void (Answer)> then) { then (Answer::save); };
    std::function<void (const juce::File&)> choose;
    juce::File suggested;
    s.session.chooseSaveFile = [&] (const juce::File& file, std::function<void (const juce::File&)> then)
    {
        suggested = file;
        choose = std::move (then);
    };

    auto closes = 0;
    std::optional<bool> closed;
    const auto close = [&]
    {
        phazite::test::changeSongInStep (s.getSong(), "pop");
        s.session.closeThen (
            [&] (bool wasClosed)
            {
                ++closes;
                closed = wasClosed;
            });
        REQUIRE (choose != nullptr);
        CHECK (s.session.getState().isDoing (Doing::closing, Waiting::save));
        CHECK (s.session.getState().isDoing (Doing::saving, Waiting::answer));
    };

    // Where it goes, cancelled: no save, and the project stays open.
    close();
    std::exchange (choose, nullptr) (juce::File());
    REQUIRE (closed.has_value());
    CHECK_FALSE (*closed);
    phazite::test::checkSessionIdle (s.session);

    // Chosen, its copy goes on in the background, the close waiting; Escape, or a quit (cancelWork()), cancels the copy. The
    // save calls back as not saved, and the close that waited for it as not closed, as at Cancel (known bug 254: neither
    // called back, so the quit, Open or New that asked never went on, nor said it was cancelled), the project untitled and
    // open.
    for (const auto quit : { false, true })
    {
        CAPTURE (quit);
        const auto closesBefore = closes;
        closed.reset();
        close();
        std::exchange (choose, nullptr) (suggested);
        CHECK (s.session.getState().isDoing (Doing::saving, Waiting::work));
        CHECK (s.session.getState().isDoing (Doing::closing, Waiting::save));

        if (quit)
            s.session.cancelWork();
        else
            CHECK (s.session.cancelHeldWork());

        REQUIRE (closed.has_value());
        CHECK_FALSE (*closed);
        CHECK (closes == closesBefore + 1);
        phazite::test::dispatchPendingMessages();
        phazite::test::checkSessionIdle (s.session);
        CHECK (closes == closesBefore + 1);
        CHECK (s.session.isUntitled());
    }

    // The computer's session ending meanwhile (Main.cpp: sessionEndChanged()), the close a quit's, which turns the ending off
    // as it is told it didn't close (Main.cpp: systemRequestedQuit()): the copy is cancelled before the ending is set, so that
    // the ending stays on, and the close the quit asks for next waits for no plug-in as Windows ends Phazite.
    {
        closed.reset();
        phazite::test::changeSongInStep (s.getSong(), "pop");
        s.session.closeThen (
            [&] (bool wasClosed)
            {
                ++closes;
                closed = wasClosed;

                if (! wasClosed)
                    s.session.setSessionEnding (false);
            });
        REQUIRE (choose != nullptr);
        std::exchange (choose, nullptr) (suggested);
        CHECK (s.session.getState().isDoing (Doing::saving, Waiting::work));

        s.session.setSessionEnding (true);
        REQUIRE (closed.has_value());
        CHECK_FALSE (*closed);
        CHECK (s.session.getState().isEnding());
        phazite::test::dispatchPendingMessages();
        phazite::test::checkSessionIdle (s.session);
        CHECK (s.session.isUntitled());
        s.session.setSessionEnding (false);
    }

    // A close after them asks again, and goes on as answered.
    close();
    std::exchange (choose, nullptr) (juce::File());
    CHECK (closes == 5);
    phazite::test::checkSessionIdle (s.session);
}

TEST_CASE ("After a crash, opening waits for how to open the project, and every answer leaves the session idle")
{
    for (const auto choice : { phazite::ProjectSession::AfterCrash::startNew, phazite::ProjectSession::AfterCrash::open })
    {
        CAPTURE ((int) choice);
        Session s;
        s.recent.add (s.file);
        std::function<void (phazite::ProjectSession::AfterCrash)> answer;
        s.session.askAfterCrash = [&answer] (const juce::File&, std::function<void (phazite::ProjectSession::AfterCrash)> then)
        { answer = std::move (then); };

        s.session.openAtStartup (true);
        REQUIRE (answer != nullptr);
        CHECK (s.session.getState().isDoing (Doing::opening, Waiting::answer));
        CHECK (s.session.getProject() == nullptr);

        std::exchange (answer, nullptr) (choice);
        REQUIRE (s.session.getProject() != nullptr);
        CHECK (s.session.isUntitled() == (choice == phazite::ProjectSession::AfterCrash::startNew));
        phazite::test::checkSessionIdle (s.session);
    }
}

TEST_CASE ("Opening a project waits for the open one's close, and is idle again once it is open, or left as it was")
{
    Session s;
    REQUIRE (s.session.createProject ({}).wasOk());
    phazite::test::changeSongInStep (s.getSong(), "pop");
    std::function<void (Answer)> answer;
    s.session.askToSave = [&answer] (const juce::File&, const juce::String&, std::function<void (Answer)> then)
    { answer = std::move (then); };

    // Its close cancelled: the open ends, the untitled project open still.
    s.session.openProject (s.file);
    REQUIRE (answer != nullptr);
    CHECK (s.session.getState().isDoing (Doing::opening, Waiting::close));
    CHECK (s.session.getState().isDoing (Doing::closing, Waiting::answer));
    std::exchange (answer, nullptr) (Answer::cancel);
    CHECK (s.session.isUntitled());
    phazite::test::checkSessionIdle (s.session);

    // Its changes left: it opens.
    s.session.openProject (s.file);
    REQUIRE (answer != nullptr);
    std::exchange (answer, nullptr) (Answer::discard);
    REQUIRE (s.session.getProject() != nullptr);
    CHECK (s.session.getProject()->getFile() == s.file);
    phazite::test::checkSessionIdle (s.session);
}
