// SPDX-License-Identifier: AGPL-3.0-or-later
// What listeners wrote about the song, as the window shows it: the strip above the playlist's tracks with the note that is
// open under it (src/ui/playlist/ListenerNotesLane.h), and the Project view's list of them (src/ui/project/
// ListenerNotesPane.h), used as the user would, the notes coming from a stand-in for the sharing server (SharedNotes.h). What
// Phazite knows of the notes is in ListenerNotesTests.cpp, and the whole window in MainWindowTests.cpp.
#include "ButtonIntentWalk.h"
#include "EnginePlayback.h"
#include "NotesScreen.h"
#include "PaintCheck.h"
#include "SharedNotes.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/core/Clock.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"
#include "player/transport/RecordingModel.h"
#include "player/transport/internal/Playback.h"
#include "player/transport/internal/Recording.h"
#include "ui/components/SectionHeader.h"
#include "ui/input/KeyDispatcher.h"
#include "ui/playlist/ListenerNotesLane.h"
#include "ui/playlist/Playlist.h"
#include "ui/playlist/TrackHeader.h"
#include "ui/project/ListenerNotesPane.h"
#include "ui/project/ProjectView.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <vector>

using phazite::ListenerNote;
using phazite::ListenerNotes;
using phazite::test::dispatchMessagesUntil;
using phazite::test::dispatchPendingMessages;
using phazite::test::EnginePlayback;
using phazite::test::findAll;
using phazite::test::findComponentWithTitle;
using phazite::test::findMenuItem;
using phazite::test::Mouse;
using phazite::test::NotesScreen;
using phazite::test::runMenuItem;
using phazite::test::SharedNotes;
using phazite::test::SharingStandIn;

namespace
{
phazite::BeatPosition beat (double beats)
{
    return phazite::BeatPosition::fromBeats (beats);
}

// Runs a command's line of a menu, as a click on it does.
bool runCommandItem (const juce::PopupMenu& menu, const juce::String& text)
{
    const auto* item = findMenuItem (menu, { text });
    return item != nullptr && item->isEnabled && item->commandManager != nullptr
           && item->commandManager->invokeDirectly (item->itemID, false);
}

bool isSame (const juce::Image& a, const juce::Image& b)
{
    if (a.getBounds() != b.getBounds())
        return false;

    for (int y = 0; y < a.getHeight(); ++y)
        for (int x = 0; x < a.getWidth(); ++x)
            if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                return false;

    return true;
}
} // namespace

TEST_CASE ("What listeners wrote shows in a strip above the tracks, each note at its bar with its words, while any isn't dealt with")
{
    NotesScreen screen;
    auto& tracks = *findComponentWithTitle (screen.playlist, "Tracks");
    const auto topWithout = screen.playlist.getLocalPoint (&tracks, juce::Point<int>()).y;
    CHECK_FALSE (screen.lane.isVisible());
    CHECK_FALSE (screen.header.isVisible());
    CHECK_FALSE (screen.band.isVisible());

    screen.look();
    CHECK (screen.lane.isVisible());
    CHECK (screen.lane.getHeight() == phazite::ui::ListenerNotesLane::preferredHeight);
    CHECK (screen.header.isVisible());
    CHECK (screen.header.getHeight() == phazite::ui::ListenerNotesLane::preferredHeight);
    CHECK (findComponentWithTitle (screen.header, "4 notes aren't done") != nullptr);
    CHECK_FALSE (screen.band.isVisible()); // none is open
    CHECK (screen.playlist.getLocalPoint (&tracks, juce::Point<int>()).y == topWithout + phazite::ui::ListenerNotesLane::preferredHeight);

    CHECK (screen.getMarks().joinIntoString (", ") == "Note 1, Note 2, Bass?, Note 3");
    const auto& view = screen.playlist.getView();

    for (const auto& [mark, at] : { std::pair { 0, 0.0 }, std::pair { 1, 4.0 }, std::pair { 2, 6.0 }, std::pair { 3, 8.0 } })
    {
        CAPTURE (mark);
        const auto area = screen.lane.getMarkArea (mark);
        CHECK (area.getX() == view.beatToColumn (beat (at)));
        CHECK (area.getWidth() >= phazite::ui::ListenerNoteTint::shortestBlock);

        if (mark < 3)
            CHECK (area.getRight() < screen.lane.getMarkArea (mark + 1).getX());
    }

    // One is dealt with, there or here: it goes from the strip, and with the last of them, the strip.
    screen.notes.setDone (screen.shared.run->getName ("Note 2"), true);
    dispatchPendingMessages();
    CHECK (screen.getMarks().joinIntoString (", ") == "Note 1, Bass?, Note 3");
    CHECK (findComponentWithTitle (screen.header, "3 notes aren't done") != nullptr);
    screen.run ("project.allListenerNotesDone");
    CHECK (screen.lane.getNumMarks() == 0);
    CHECK_FALSE (screen.lane.isVisible());
    CHECK_FALSE (screen.header.isVisible());
    CHECK (screen.playlist.getLocalPoint (&tracks, juce::Point<int>()).y == topWithout);
    CHECK_FALSE (screen.isEnabled ("project.allListenerNotesDone"));
}

TEST_CASE ("Notes stay at their bars as the song's bars change, and are painted again where they were once that is undone")
{
    NotesScreen screen;
    screen.look();
    const auto before = screen.window.paintEverything();
    const auto& view = screen.playlist.getView();

    // From bar 2 on in 3/4: bar 2.5 is a beat and a half into it, and bar 3 three.
    phazite::addTimeSignatureChange (*screen.song, beat (4.0), { 3, 4 });
    dispatchPendingMessages();
    CHECK (screen.lane.getMarkArea (0).getX() == view.beatToColumn (beat (0.0)));
    CHECK (screen.lane.getMarkArea (1).getX() == view.beatToColumn (beat (4.0)));
    CHECK (screen.lane.getMarkArea (2).getX() == view.beatToColumn (beat (5.5)));
    CHECK (screen.lane.getMarkArea (3).getX() == view.beatToColumn (beat (7.0)));
    CHECK_FALSE (isSame (before, screen.window.paintEverything()));

    phazite::undo (*screen.song);
    dispatchPendingMessages();
    CHECK (screen.lane.getMarkArea (3).getX() == view.beatToColumn (beat (8.0)));
    CHECK (isSame (before, screen.window.paintEverything()));

    // A song that opens in the place of this one brings bars of its own.
    const auto other = phazite::createSong();
    phazite::setTimeSignature (*other, { 6, 8 });
    setSong (screen.context, other.get());
    dispatchPendingMessages();
    screen.playlist.zoomTo ({ beat (0.0), beat (16.0) });
    CHECK (screen.lane.getMarkArea (3).getX() == screen.playlist.getView().beatToColumn (beat (6.0)));
    setSong (screen.context, screen.song.get());
}

// The page that a listener hears the song on counts a part of a bar by how long that bar is, in time.
TEST_CASE ("A note is where its listener heard it, also in a bar that is cut short or changes its tempo, and the way goes past it")
{
    NotesScreen screen;
    const auto place = [&screen] (const juce::String& link, size_t index, double bar)
    { screen.shared.change (link, index, [bar] (SharingStandIn::Note& note) { note.bar = bar; }); };

    // The notes a command goes to, one after another, and where each puts the playhead.
    const auto follow = [&screen] (const juce::String& command)
    {
        juce::StringArray places;

        for (int i = 0; i < 4; ++i)
        {
            screen.run (command);
            places.add (screen.getOpen() + " " + juce::String (screen.getPlayhead(), 2));
        }

        return places.joinIntoString (", ");
    };

    SUBCASE ("Cut short by a time signature after it")
    {
        // In 5/4, and from beat 12 on in 3/4: bar 3 is two beats long, from beat 10.
        phazite::addTimeSignatureChange (*screen.song, beat (12.0), { 3, 4 });
        phazite::setTimeSignature (*screen.song, { 5, 4 });
        place ("friends", 0, 3.3);
        place ("friends", 1, 3.75);
        place ("friends", 2, 3.9);
        place ("band", 0, 5.0);
        screen.look();
        screen.playlist.zoomTo ({ beat (9.0), beat (16.0) });
        REQUIRE (screen.lane.getNumMarks() == 4);
        CHECK (screen.lane.getMarkArea (0).getX() == screen.playlist.getView().beatToColumn (beat (10.6)));
        CHECK (screen.lane.getMarkArea (2).getX() == screen.playlist.getView().beatToColumn (beat (11.8)));
        phazite::movePlayhead (*screen.song, beat (20.0));
        CHECK (follow ("transport.previousListenerNote") == "Bass? 15.00, Note 3 11.80, Note 2 11.50, Note 1 10.60");
        CHECK (follow ("transport.nextListenerNote") == "Note 2 11.50, Note 3 11.80, Bass? 15.00, Note 1 10.60");
    }

    SUBCASE ("Slower from its middle on")
    {
        // Beats 0 and 1 at 120 BPM take a second, and beats 2 and 3 at 60 two.
        phazite::addTempoChange (*screen.song, beat (2.0), 60.0);
        place ("friends", 0, 1.5);
        place ("friends", 1, 1.75);
        place ("band", 0, 2.5);
        place ("friends", 2, 3.0);
        screen.look();
        phazite::movePlayhead (*screen.song, beat (20.0));
        CHECK (follow ("transport.previousListenerNote") == "Note 3 8.00, Bass? 6.00, Note 2 3.25, Note 1 2.50");
        CHECK (follow ("transport.nextListenerNote") == "Note 2 3.25, Bass? 6.00, Note 3 8.00, Note 1 2.50");
    }
}

TEST_CASE ("Notes too near one another for a mark each share one, which says how many, and part as the view zooms in")
{
    const phazite::test::AppFontLook look; // whose letters' widths decide what fits
    NotesScreen screen;
    screen.look (256.0);
    REQUIRE (screen.lane.getNumMarks() == 1);
    CHECK (screen.lane.getMarkText (0) == "4 Note 1");
    CHECK (screen.lane.getMarkNotes (0).size() == 4);

    // Two and two: neither has room for words, but for the last.
    screen.playlist.zoomTo ({ beat (0.0), beat (128.0) });
    REQUIRE (screen.lane.getNumMarks() == 2);
    CHECK (screen.lane.getMarkNotes (0).size() == 2);
    CHECK (screen.lane.getMarkText (0) == "2");
    CHECK (screen.lane.getMarkText (1) == "2 Bass?");
    CHECK (screen.lane.getMarkArea (0).getRight() < screen.lane.getMarkArea (1).getX());

    screen.playlist.zoomTo ({ beat (0.0), beat (16.0) });
    CHECK (screen.lane.getNumMarks() == 4);

    // However far in or out, no two marks touch, and the notes are all there once.
    for (auto beats = 2.0; beats < 2000.0; beats *= 1.3)
    {
        CAPTURE (beats);
        screen.playlist.zoomTo ({ beat (0.0), beat (beats) });
        size_t there = 0;

        for (int mark = 0; mark < screen.lane.getNumMarks(); ++mark)
        {
            there += screen.lane.getMarkNotes (mark).size();

            if (mark > 0)
                CHECK (screen.lane.getMarkArea (mark - 1).getRight() < screen.lane.getMarkArea (mark).getX());
        }

        CHECK (there == 4);
    }
}

TEST_CASE ("A click on a note goes there and opens it, whole, under the strip; another closes it")
{
    NotesScreen screen;
    screen.shared.change ("friends", 1,
                          [] (SharingStandIn::Note& note)
                          {
                              note.name = "Mia";
                              note.version = "Louder drums";
                              note.text = "The drums\nare too loud here";
                          });
    screen.look();
    CHECK (screen.getMarks()[1] == "The drums are too loud here"); // on one line

    screen.click (1);
    CHECK (screen.getPlayhead() == doctest::Approx (4.0));
    CHECK (screen.getOpen() == "The drums\nare too loud here");
    CHECK (screen.band.isVisible());
    CHECK (screen.band.getHeight() == phazite::ui::ListenerNoteBand::preferredHeight);
    auto& text = dynamic_cast<juce::TextEditor&> (screen.getInBand ("What the listener wrote"));
    CHECK (text.getText() == "The drums\nare too loud here");
    CHECK (text.getDescription().startsWith (juce::String::fromUTF8 ("Bar 2 \xc2\xb7 Mia \xc2\xb7 Louder drums \xc2\xb7 ")));
    CHECK (text.isReadOnly());

    // The playhead is at its bar now, and its line goes behind what it says.
    const auto line = screen.window.getLocalPoint (&screen.lane, juce::Point<int> (screen.lane.getMarkArea (1).getX(), 0)).x;
    const auto words = screen.window.getLocalArea (&text, text.getLocalBounds());
    REQUIRE (words.reduced (5, 0).contains (line, words.getCentreY()));
    CHECK (isSame (screen.window.paintEverything().getClippedImage (words),
                   screen.band.createComponentSnapshot (screen.band.getLocalArea (&text, text.getLocalBounds()))));

    // Another at once in its place; then back to the first, wherever the playhead has gone since; and one more click there
    // closes it.
    screen.click (3);
    CHECK (screen.getOpen() == "Note 3");
    CHECK (screen.getPlayhead() == doctest::Approx (8.0));
    phazite::movePlayhead (*screen.song, beat (13.0));
    screen.click (3);
    CHECK (screen.getOpen() == "Note 3");
    CHECK (screen.getPlayhead() == doctest::Approx (8.0));
    screen.click (3);
    CHECK (screen.getOpen().isEmpty());
    CHECK_FALSE (screen.band.isVisible());
    CHECK (screen.getPlayhead() == doctest::Approx (8.0));

    // Beside a mark there is nothing to click; and what moved on under the mouse isn't what was pressed.
    Mouse mouse (screen.lane);
    mouse.click ({ screen.playlist.getView().beatToColumn (beat (14.0)), 5 });
    CHECK (screen.getOpen().isEmpty());
    mouse.press (screen.lane.getMarkArea (0).getCentre());
    mouse.dragTo (screen.lane.getMarkArea (2).getCentre());
    mouse.release();
    CHECK (screen.getOpen().isEmpty());

    // Escape takes a press back.
    mouse.press (screen.lane.getMarkArea (0).getCentre());
    CHECK (screen.playlist.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    mouse.release();
    CHECK (screen.getOpen().isEmpty());
}

TEST_CASE ("Clicks on a mark of several notes go through them, and then close the last")
{
    NotesScreen screen;
    screen.look (256.0);
    REQUIRE (screen.lane.getNumMarks() == 1);
    juce::StringArray opened;

    for (int i = 0; i < 5; ++i)
    {
        screen.click (0);
        opened.add (screen.getOpen() + " " + juce::String (screen.getPlayhead(), 1));
    }

    CHECK (opened.joinIntoString (", ") == "Note 1 0.0, Note 2 4.0, Bass? 6.0, Note 3 8.0,  8.0");

    // The mark says the words of the one that is open.
    screen.click (0);
    screen.click (0);
    CHECK (screen.lane.getMarkText (0) == "4 Note 2");
}

TEST_CASE ("While the song plays, clicks on a mark of several notes go through them all the same, and one on a note's own plays it again")
{
    NotesScreen screen;
    EnginePlayback playback;
    screen.look (256.0);
    REQUIRE (screen.lane.getNumMarks() == 1);
    phazite::playOrStop (*screen.song);
    REQUIRE (phazite::isSongPlaying (*screen.song));
    juce::StringArray opened;

    for (int i = 0; i < 5; ++i)
    {
        screen.click (0);
        opened.add (screen.getOpen());
        playback.play (0.3);
    }

    CHECK (opened.joinIntoString (", ") == "Note 1, Note 2, Bass?, Note 3, ");

    screen.playlist.zoomTo ({ beat (0.0), beat (16.0) });
    REQUIRE (screen.lane.getNumMarks() == 4);
    screen.click (1);
    playback.play (0.3);
    CHECK (screen.getPlayhead() > 4.4);
    screen.click (1);
    CHECK (screen.getOpen() == "Note 2");
    CHECK (screen.getPlayhead() == doctest::Approx (4.0));
}

TEST_CASE ("The commands go from note to note, round from the song's end, past those that are done, and tick them off")
{
    NotesScreen screen;
    screen.look();
    CHECK_FALSE (screen.isEnabled ("project.listenerNoteDone"));
    CHECK_FALSE (screen.isEnabled ("project.deleteListenerNote"));

    // From the song's start, where the first is: on to that one, as it isn't open yet; and past the last, from the first again.
    phazite::movePlayhead (*screen.song, beat (3.0));
    juce::StringArray opened;

    for (int i = 0; i < 5; ++i)
    {
        screen.run ("transport.nextListenerNote");
        opened.add (screen.getOpen());
    }

    CHECK (opened.joinIntoString (", ") == "Note 2, Bass?, Note 3, Note 1, Note 2");
    CHECK (screen.getPlayhead() == doctest::Approx (4.0));
    screen.run ("transport.previousListenerNote");
    screen.run ("transport.previousListenerNote");
    CHECK (screen.getOpen() == "Note 3");

    // Done: it stays open and in the strip until it closes, its tick can go again, and the way goes past it.
    const auto& done = *screen.registry.find ("project.listenerNoteDone");
    CHECK (done.currentName() == "Mark Listener Note as Done");
    screen.run ("project.listenerNoteDone");
    CHECK (done.currentName() == "Mark Listener Note as Not Done");
    CHECK (screen.getOpen() == "Note 3");
    CHECK (screen.band.isVisible());
    CHECK (screen.getMarks().joinIntoString (", ") == "Note 1, Note 2, Bass?, Note 3");
    screen.run ("transport.previousListenerNote");
    CHECK (screen.getOpen() == "Bass?");
    CHECK (screen.getMarks().joinIntoString (", ") == "Note 1, Note 2, Bass?");
    screen.run ("transport.nextListenerNote");
    CHECK (screen.getOpen() == "Note 1");
    REQUIRE (dispatchMessagesUntil ([&screen] { return screen.shared.getDone ("friends").joinIntoString (",") == "note-3"; }));

    // Nothing of this is a change of the song.
    CHECK_FALSE (screen.song->getHistory().canUndo());
    CHECK (phazite::describeUndo (screen.song.get()) == phazite::describeUndo (phazite::createSong().get()));

    // With one left, and that open where the playhead is, there is no other to go to.
    screen.run ("project.allListenerNotesDone");
    CHECK_FALSE (screen.isEnabled ("transport.nextListenerNote"));
    CHECK_FALSE (screen.isEnabled ("transport.previousListenerNote"));
}

TEST_CASE ("The open note's buttons tick it off, go to the notes beside it, delete it once asked, and close it, as Escape does")
{
    NotesScreen screen;
    screen.look();
    screen.click (1);
    auto& doneButton = *findAll<juce::ToggleButton> (screen.band).getFirst();
    CHECK (doneButton.getButtonText() == "Done");
    CHECK_FALSE (doneButton.getToggleState());

    Mouse mouse (doneButton);
    mouse.click (doneButton.getLocalBounds().getCentre());
    dispatchPendingMessages();
    CHECK (doneButton.getToggleState());
    CHECK (screen.lane.getChosen()->isDone);
    mouse.click (doneButton.getLocalBounds().getCentre());
    dispatchPendingMessages();
    CHECK_FALSE (doneButton.getToggleState());
    CHECK_FALSE (screen.lane.getChosen()->isDone);

    screen.press ("Next listener note");
    CHECK (screen.getOpen() == "Bass?");
    screen.press ("Previous listener note");
    screen.press ("Previous listener note");
    CHECK (screen.getOpen() == "Note 1");

    // Deleted for everyone, but only once the user said so.
    screen.press ("Delete this listener note");
    CHECK (screen.askedToDelete.joinIntoString (",") == "Note 1");
    screen.answerToDelete (false);
    dispatchPendingMessages();
    CHECK (screen.getOpen() == "Note 1");
    screen.press ("Delete this listener note");
    screen.answerToDelete (true);
    dispatchPendingMessages();
    CHECK (screen.getOpen().isEmpty());
    CHECK_FALSE (screen.band.isVisible());
    CHECK (screen.getMarks().joinIntoString (", ") == "Note 2, Bass?, Note 3");
    REQUIRE (dispatchMessagesUntil ([&screen] { return screen.shared.server.getNotes ("friends").size() == 2; }));

    screen.click (0);
    screen.press ("Close the listener note");
    CHECK_FALSE (screen.band.isVisible());
    CHECK (screen.getPlayhead() == doctest::Approx (4.0));

    // Its words have the keyboard after a click on them: Space plays the song from there, as from anywhere, and Escape closes it.
    auto numPlayed = 0;
    screen.registry.add ({ .id = "transport.playStop",
                           .name = "Play",
                           .category = "Test",
                           .description = "A test's",
                           .perform = [&numPlayed] { ++numPlayed; } });
    screen.click (0);
    auto& text = screen.getInBand ("What the listener wrote");
    text.grabKeyboardFocus();
    REQUIRE (text.hasKeyboardFocus (true));
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::spaceKey));
    dispatchPendingMessages();
    CHECK (numPlayed == 1);
    CHECK (screen.band.isVisible());
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    dispatchPendingMessages();
    CHECK_FALSE (screen.band.isVisible());
}

TEST_CASE ("The open note has as much room as its words take, from three lines to a dozen, and shows that it goes on where they are more")
{
    namespace ListenerNoteTint = phazite::ui::ListenerNoteTint;
    const phazite::test::AppFontLook look; // whose letters' height decides what fits
    NotesScreen screen;
    const auto write = [&screen] (size_t note, int numLines)
    {
        juce::StringArray lines;

        for (int line = 1; line <= numLines; ++line)
            lines.add ("Line " + juce::String (line));

        screen.shared.change ("friends", note, [&lines] (SharingStandIn::Note& said) { said.text = lines.joinIntoString ("\n"); });
    };

    write (0, 2);
    write (1, 8);
    write (2, 40);
    screen.look();

    // The scroll bar beside the open note's words, painted: whether anything of it can be seen.
    const auto showsBar = [&screen]
    {
        for (auto* bar : findAll<juce::ScrollBar> (screen.band))
            if (bar->isShowing() && bar->isVertical())
            {
                const auto picture = bar->createComponentSnapshot (bar->getLocalBounds());

                for (int y = 0; y < picture.getHeight(); ++y)
                    if (picture.getPixelAt (picture.getWidth() / 2, y).getAlpha() > 0)
                        return true;
            }

        return false;
    };

    screen.click (0);
    CHECK (screen.band.getHeight() == ListenerNoteTint::bandHeight);
    CHECK_FALSE (showsBar());

    // All of it is in sight.
    screen.click (1);
    CHECK (screen.band.getHeight() > ListenerNoteTint::bandHeight);
    CHECK (screen.band.getHeight() < ListenerNoteTint::tallestBand);
    CHECK_FALSE (showsBar());
    const auto& text = screen.getInBand ("What the listener wrote");
    CHECK (screen.band.getLocalBounds().contains (screen.band.getLocalArea (&text, text.getLocalBounds())));

    // From its start.
    screen.click (3);
    CHECK (screen.band.getHeight() == ListenerNoteTint::tallestBand);
    CHECK (showsBar());
    CHECK (screen.band.getLocalArea (&text, text.getLocalBounds()).getY() > 0);

    // Where the playlist is low, half of it stays the song's, but for the band's least height.
    screen.window.setSize (1000, 300);
    CHECK (screen.band.getHeight() == 150);
    screen.window.setSize (1000, 180);
    CHECK (screen.band.getHeight() == ListenerNoteTint::bandHeight);
    screen.click (0);
    CHECK_FALSE (showsBar());
}

TEST_CASE ("A note whose writer changes it while Phazite asks whether to delete it stays, with its new words before the user")
{
    NotesScreen screen;
    screen.look();
    screen.click (1);
    screen.press ("Delete this listener note");
    screen.shared.change ("friends", 1, [] (SharingStandIn::Note& note) { note.text = "Much better now"; });
    screen.lookAgain();
    screen.answerToDelete (true);
    dispatchPendingMessages();
    CHECK (screen.getOpen() == "Much better now");
    screen.lookAgain();
    CHECK (screen.shared.server.getNotes ("friends").size() == 3);

    // Asked about those, it goes.
    screen.press ("Delete this listener note");
    screen.answerToDelete (true);
    REQUIRE (dispatchMessagesUntil ([&screen] { return screen.shared.server.getNotes ("friends").size() == 2; }));
    dispatchPendingMessages();
    CHECK (screen.getMarks().joinIntoString (", ") == "Note 1, Bass?, Note 3");
}

TEST_CASE ("A note that goes, or is changed, while it is open: the open one follows")
{
    NotesScreen screen;
    screen.look();
    screen.click (1);
    auto& text = dynamic_cast<juce::TextEditor&> (screen.getInBand ("What the listener wrote"));
    screen.shared.change ("friends", 1, [] (SharingStandIn::Note& note) { note.text = "Much too loud"; });
    screen.lookAgain();
    CHECK (text.getText() == "Much too loud");
    CHECK (screen.getMarks()[1] == "Much too loud");

    // Its writer deletes it.
    auto left = screen.shared.server.getNotes ("friends");
    left.erase (left.begin() + 1);
    screen.shared.server.setNotes ("friends", left);
    screen.lookAgain();
    CHECK_FALSE (screen.band.isVisible());
    CHECK (screen.getMarks().joinIntoString (", ") == "Note 1, Bass?, Note 3");

    // And the project closes: nothing of its notes stays.
    screen.click (0);
    REQUIRE (screen.band.isVisible());
    screen.shared.run->links.setProjectFile ({});
    dispatchPendingMessages();
    CHECK_FALSE (screen.band.isVisible());
    CHECK_FALSE (screen.lane.isVisible());
}

TEST_CASE ("Hidden, the strip takes no room, and a note opened from elsewhere shows there all the same")
{
    NotesScreen screen;
    screen.look();
    CHECK (screen.playlist.areListenerNotesShown());
    screen.playlist.setListenerNotesShown (false);
    CHECK_FALSE (screen.playlist.areListenerNotesShown());
    CHECK_FALSE (screen.lane.isVisible());
    CHECK_FALSE (screen.header.isVisible());

    screen.playlist.goToListenerNote (screen.shared.run->getName ("Bass?"));
    CHECK (screen.getPlayhead() == doctest::Approx (6.0));
    CHECK (screen.band.isVisible());
    CHECK_FALSE (screen.lane.isVisible());
    screen.run ("transport.nextListenerNote"); // which go on working
    CHECK (screen.getOpen() == "Note 3");
    screen.playlist.setListenerNotesShown (true);
    CHECK (screen.lane.isVisible());
    CHECK (screen.getMarks().joinIntoString (", ") == "Note 1, Note 2, Bass?, Note 3");
}

TEST_CASE ("A note opened from elsewhere brings its bar into view")
{
    NotesScreen screen;
    screen.shared.change ("friends", 2, [] (SharingStandIn::Note& note) { note.bar = 41.0; });
    screen.look();
    const auto& view = screen.playlist.getView();
    REQUIRE (view.beatToColumn (beat (160.0)) > screen.lane.getWidth());

    const auto isInView = [&]
    {
        const auto x = view.beatToColumn (beat (160.0));
        return x >= 0 && x < screen.lane.getWidth();
    };

    SUBCASE ("From the list")
    {
        screen.playlist.goToListenerNote (screen.shared.run->getName ("Note 3"));
        CHECK (isInView());
    }

    SUBCASE ("By a command")
    {
        phazite::movePlayhead (*screen.song, beat (7.0));
        screen.run ("transport.nextListenerNote");
        CHECK (screen.getOpen() == "Note 3");
        CHECK (isInView());
    }
}

TEST_CASE ("A note about one stem says which, and opening it selects that stem's track, which comes into view")
{
    NotesScreen screen;
    const auto& selection = screen.context.getSongSelection();
    const auto tracks = phazite::ensureTracks (*screen.song, 40);
    const auto bass = tracks[30];
    screen.shared.run->links.addMix (screen.shared.makeLink ("friends"), { { .name = "Bass", .track = bass } });
    screen.shared.change ("friends", 2, [] (SharingStandIn::Note& note) { note.stem = "Bass"; });
    screen.look();
    const auto isInView = [&screen] (phazite::TrackID track)
    {
        const auto headers = findAll<phazite::ui::TrackHeader> (screen.playlist);
        return std::ranges::any_of (headers, [track] (const phazite::ui::TrackHeader* header) { return header->getTrack() == track; });
    };

    // Who wrote it follows, as where one is about all of the song.
    const auto dot = juce::String::fromUTF8 (" \xc2\xb7 ");
    Mouse mouse (screen.lane);
    mouse.moveTo (screen.lane.getMarkArea (3).getCentre());
    CHECK (screen.lane.getTooltip().startsWith ("Bar 3" + dot + "Bass" + dot + "No name" + dot));
    mouse.moveTo (screen.lane.getMarkArea (0).getCentre());
    CHECK (screen.lane.getTooltip().startsWith ("Bar 1" + dot + "No name" + dot));

    // Told each time, with the playhead there, also where the track is selected already: what shows it shows it there.
    std::vector<phazite::TrackID> told;
    screen.playlist.onStemTrackPicked = [&] (phazite::TrackID track)
    {
        told.push_back (track);
        CHECK (selection.getTracks() == std::vector { track });
        CHECK (screen.getPlayhead() == doctest::Approx (8.0));
    };

    REQUIRE_FALSE (isInView (bass));
    const auto steps = screen.song->getHistory().getUndoNames();
    screen.click (3);
    CHECK (screen.getOpen() == "Note 3");
    CHECK (selection.getTracks() == std::vector { bass });
    CHECK (isInView (bass));
    CHECK (told == std::vector { bass });
    screen.playlist.goToListenerNote (screen.shared.run->getName ("Note 3"));
    CHECK (told == std::vector { bass, bass });
    CHECK (screen.song->getHistory().getUndoNames() == steps); // nothing of the song's

    // One about all of the song leaves the selection as it is.
    told.clear();
    screen.context.getSongSelection().selectOnly (tracks[1]);
    screen.run ("transport.previousListenerNote");
    CHECK (screen.getOpen() == "Bass?");
    CHECK (selection.getTracks() == std::vector { tracks[1] });
    CHECK (told.empty());

    SUBCASE ("Whatever the track is called now")
    {
        phazite::setTrackName (*screen.song, bass, "Synth");
        phazite::setTrackName (*screen.song, tracks[0], "Bass");
        screen.run ("transport.nextListenerNote");
        CHECK (screen.getOpen() == "Note 3");
        CHECK (selection.getTracks() == std::vector { bass });
    }

    SUBCASE ("The one that has its name now, where it has gone: none that plays nothing, as that makes no stem")
    {
        phazite::deleteTracks (*screen.song, { bass }, nullptr);
        phazite::setTrackName (*screen.song, tracks[2], "Bass");
        screen.run ("transport.nextListenerNote");
        CHECK (selection.getTracks() == std::vector { tracks[1] });
        phazite::setTrackName (*screen.song, tracks[0], "Bass"); // which has a clip
        screen.run ("transport.previousListenerNote");
        screen.run ("transport.nextListenerNote");
        CHECK (screen.getOpen() == "Note 3");
        CHECK (selection.getTracks() == std::vector { tracks[0] });
    }

    SUBCASE ("Not while a take is recorded, which would go on in another track")
    {
        EnginePlayback playback (EnginePlayback::Input::loopback);
        phazite::setTrackInput (screen.context, tracks[1], "1");
        phazite::setInputMonitoring (screen.context, tracks[1], phazite::InputMonitoring::never);
        phazite::setArmed (screen.context, tracks[1], true);
        phazite::startRecording (*screen.song);
        REQUIRE (phazite::isRecording (*screen.song));
        playback.play (0.25);
        screen.run ("transport.nextListenerNote");
        CHECK (screen.getOpen() == "Note 3");
        CHECK (selection.getTracks() == std::vector { tracks[1] });
        CHECK (told.empty());
        phazite::stopRecording (*screen.song);
    }
}

TEST_CASE ("While a take is recorded a note opens, and the playhead records on")
{
    NotesScreen screen;
    EnginePlayback playback (EnginePlayback::Input::loopback);
    const auto track = phazite::ensureTracks (*screen.song, 3).back();
    phazite::setTrackInput (screen.context, track, "1");
    phazite::setInputMonitoring (screen.context, track, phazite::InputMonitoring::never);
    phazite::setArmed (screen.context, track, true);
    screen.look();
    phazite::startRecording (*screen.song);
    REQUIRE (phazite::isRecording (*screen.song));
    playback.play (0.25); // half a beat

    screen.click (3);
    CHECK (screen.getOpen() == "Note 3");
    CHECK (screen.getPlayhead() == doctest::Approx (0.5).epsilon (0.05));
    CHECK (phazite::isRecording (*screen.song));

    // From the open one on to the next, as the playhead stays where it is.
    screen.run ("transport.previousListenerNote");
    CHECK (screen.getOpen() == "Bass?");
    screen.run ("transport.previousListenerNote");
    CHECK (screen.getOpen() == "Note 2");
    CHECK (phazite::isRecording (*screen.song));
    phazite::stopRecording (*screen.song);
}

TEST_CASE ("While the song plays, Next goes on from the open note, not from what has played since")
{
    NotesScreen screen;
    EnginePlayback playback;
    screen.shared.change ("friends", 2, [] (SharingStandIn::Note& note) { note.bar = 2.55; }); // a tenth of a second after "Bass?"
    screen.look();
    phazite::playOrStop (*screen.song);
    REQUIRE (phazite::isSongPlaying (*screen.song));
    screen.playlist.goToListenerNote (screen.shared.run->getName ("Bass?"));
    playback.play (0.3);
    CHECK (screen.getPlayhead() > 6.4);
    screen.run ("transport.nextListenerNote");
    CHECK (screen.getOpen() == "Note 3");
    playback.play (0.3);
    screen.run ("transport.previousListenerNote");
    CHECK (screen.getOpen() == "Bass?");
}

TEST_CASE ("The rows under the strip stay where they are while the mouse holds something, and move once it is let go")
{
    NotesScreen screen;
    auto& tracks = *findComponentWithTitle (screen.playlist, "Tracks");
    const auto getTop = [&] { return screen.playlist.getLocalPoint (&tracks, juce::Point<int>()).y; };
    const auto top = getTop();
    Mouse mouse (tracks);
    mouse.press ({ 200, 200 });
    REQUIRE (juce::Component::isMouseButtonDownAnywhere());
    screen.startToLook();
    screen.shared.run->waitUntilLooked();
    CHECK (screen.lane.getNumMarks() > 0);
    CHECK (getTop() == top);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    ticker->tickNow();
    CHECK (getTop() == top);
    mouse.release();
    ticker->tickNow();
    CHECK (screen.lane.isVisible());
    CHECK (getTop() == top + phazite::ui::ListenerNotesLane::preferredHeight);
}

TEST_CASE ("A note's menu has what to do with it and with all of them, and that of a mark with several the way to each")
{
    NotesScreen screen;
    screen.look();

    // Of a note, which it opens, though the playhead stays.
    REQUIRE (runCommandItem (screen.lane.getMenuAt (screen.lane.getMarkArea (2).getCentre()), "Mark Listener Note as Done"));
    dispatchPendingMessages();
    CHECK (screen.getOpen() == "Bass?");
    CHECK (screen.lane.getChosen()->isDone);
    CHECK (screen.getPlayhead() == doctest::Approx (0.0));
    REQUIRE (runCommandItem (screen.lane.getMenuAt (screen.lane.getMarkArea (2).getCentre()), "Mark Listener Note as Not Done"));
    REQUIRE (runCommandItem (screen.lane.getMenuAt (screen.lane.getMarkArea (2).getCentre()), "Delete Listener Note..."));
    CHECK (screen.askedToDelete.joinIntoString (",") == "Bass?");

    // The version its writer heard isn't known, which the menu says.
    const auto ofNote = screen.lane.getMenuAt (screen.lane.getMarkArea (2).getCentre());
    const auto* version =
        findMenuItem (ofNote, { "Open Listener Note's Version (Phazite doesn't know which version of the song this mix was)" });
    REQUIRE (version != nullptr);
    CHECK_FALSE (version->isEnabled);

    // Of the strip's empty space, and of its header's button.
    for (const auto& menu : { screen.lane.getMenuAt ({ screen.lane.getWidth() - 3, 5 }), screen.header.getMoreMenu() })
    {
        CHECK (findMenuItem (menu, { "Mark Listener Note as Done" }) == nullptr);
        CHECK (findMenuItem (menu, { "Mark All Listener Notes as Done" }) != nullptr);
        CHECK (findMenuItem (menu, { "Look for New Listener Notes" }) != nullptr);
    }

    // Of several: a line for each.
    screen.lane.close();
    screen.playlist.zoomTo ({ beat (0.0), beat (256.0) });
    REQUIRE (screen.lane.getNumMarks() == 1);
    const auto menu = screen.lane.getMenuAt (screen.lane.getMarkArea (0).getCentre());
    CHECK (screen.getOpen().isEmpty()); // none yet
    CHECK (findMenuItem (menu, { "Mark Listener Note as Done" }) == nullptr);
    juce::PopupMenu::MenuItemIterator items (menu);
    juce::String third;

    for (int i = 0; i < 3 && items.next(); ++i)
        third = items.getItem().text;

    CHECK (third.startsWith ("Bar 2"));
    CHECK (third.endsWith (": Bass?"));
    REQUIRE (runMenuItem (menu, { third }));
    CHECK (screen.getOpen() == "Bass?");
    CHECK (screen.getPlayhead() == doctest::Approx (6.0));
}

TEST_CASE ("The pointer over a note shows its words, who wrote it and when, and the hint bar and screen readers say it")
{
    NotesScreen screen;
    screen.look();
    const auto hint = screen.lane.getDescription();
    CHECK (hint.isNotEmpty());
    CHECK (screen.lane.getTooltip().isEmpty());
    Mouse mouse (screen.lane);
    mouse.moveTo (screen.lane.getMarkArea (2).getCentre());
    CHECK (screen.lane.getTooltip().startsWith ("Bar 2"));
    CHECK (screen.lane.getTooltip().endsWith (": Bass?"));
    CHECK (screen.lane.getDescription().endsWith (screen.lane.getTooltip()));
    mouse.moveTo ({ screen.lane.getWidth() - 3, 5 });
    CHECK (screen.lane.getTooltip().isEmpty());
    CHECK (screen.lane.getDescription() == hint);

    // A mark of several: a line of each.
    screen.playlist.zoomTo ({ beat (0.0), beat (256.0) });
    mouse.moveTo (screen.lane.getMarkArea (0).getCentre());
    CHECK (juce::StringArray::fromLines (screen.lane.getTooltip()).size() == 4);
}

TEST_CASE ("A look for new notes that the user asked for says what it found, or why it couldn't; one that Phazite begins says nothing")
{
    struct Told
    {
        juce::String problem;
        int numNew = 0;
    };

    NotesScreen screen;
    std::vector<Told> told;
    screen.playlist.onListenerNotesLooked = [&told] (const juce::String& problem, int numNew) { told.push_back ({ problem, numNew }); };
    screen.look();
    CHECK (told.empty());

    screen.run ("project.lookForListenerNotes");
    screen.shared.run->waitUntilLooked();
    REQUIRE (told.size() == 1);
    CHECK (told[0].problem.isEmpty());
    CHECK (told[0].numNew == 0);

    // Two more, and one that its writer changed, which is to be read again.
    auto notes = screen.shared.server.getNotes ("band");
    notes[0].text = "Bass!";
    notes.push_back ({ .id = "another", .at = 9.0, .bar = 5.0, .text = "Nice" });
    notes.push_back ({ .id = "one-more", .at = 9.5, .bar = 5.5, .text = "Very" });
    screen.shared.server.setNotes ("band", notes);
    screen.run ("project.lookForListenerNotes");
    screen.shared.run->waitUntilLooked();
    REQUIRE (told.size() == 2);
    CHECK (told[1].problem.isEmpty());
    CHECK (told[1].numNew == 3);

    // The server is away.
    screen.shared.server.refusals.push_back ({ .method = "GET", .pathEnd = "/notes", .status = 503, .error = "try_again", .times = 2 });
    screen.run ("project.lookForListenerNotes");
    screen.shared.run->waitUntilLooked();
    REQUIRE (told.size() == 3);
    CHECK (told[2].problem.isNotEmpty());
    CHECK (told[2].numNew == 0);

    // Another project opens before the answer: nothing of the song before is said about that.
    screen.shared.server.refusals.push_back ({ .method = "GET", .pathEnd = "/notes", .holds = true });
    screen.run ("project.lookForListenerNotes");
    const auto other = phazite::createSong();
    setSong (screen.context, other.get());
    screen.shared.run->links.setProjectFile ({});
    screen.shared.server.server.release();
    dispatchPendingMessages();
    CHECK (told.size() == 3);
    CHECK_FALSE (screen.isEnabled ("project.lookForListenerNotes"));
    setSong (screen.context, screen.song.get());
}

//==============================================================================
namespace
{
// A playlist on a project that keeps its song's versions, as the app shows it, with the notes of SharedNotes.h. Those on the
// friends' link are about the version "Mix": in 4/4, its track at -3 dB. The song has gone on since, in 3/4 and softer.
struct VersionScreen
{
    VersionScreen()
    {
        song.addMidiClip (song.firstTrack, 0.0, 240.0);
        song.setVolume (song.firstTrack, -3.0f);
        mix = save ("Mix");
        song.setTimeSignature (3, 4);
        song.setVolume (song.firstTrack, -12.0f);
        shared.run->links.setVersion ("friends", 1, mix);
        phazite::ui::addTimelineCommands (song.commands, [this] { return &playlist; });
        phazite::addVersionCommands (song.commands, context, song.save, song.renders);
        playlist.setListenerNotes (&notes);
        playlist.addCommands (song.commands);
        notes.setLooksByItself (true);
        notes.setInFront (true);
        shared.run->waitUntilLooked();
        playlist.zoomTo ({ beat (0.0), beat (24.0) });
        dispatchPendingMessages();
    }

    template <typename Type>
    Type& find()
    {
        auto* found = findAll<Type> (playlist).getFirst();
        REQUIRE (found != nullptr);
        return *found;
    }

    // The song as it is, saved as a version by hand; by its ID.
    juce::String save (const juce::String& name)
    {
        std::optional<juce::Result> result;
        REQUIRE (phazite::saveVersionWith (context, name, {}, {}, [&result] (juce::Result r) { result = r; }));
        REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }));
        REQUIRE (result->wasOk());
        REQUIRE (phazite::test::waitForVersionHistory (context));
        return phazite::getBaseVersion (context)->id;
    }

    // A note opened from its row in the Project view, as a click on its mark does.
    void goTo (const juce::String& note)
    {
        playlist.goToListenerNote (shared.run->getName (note));
        dispatchPendingMessages();
    }

    // The open note's button for the version that its writer heard; a click on it, and what comes of that.
    juce::TextButton& getButton()
    {
        const auto buttons = findAll<juce::TextButton> (band);
        const auto found =
            std::ranges::find_if (buttons, [] (const juce::TextButton* button)
                                  { return button->getButtonText() == "Open Version" || button->getButtonText() == "Back to Now"; });
        REQUIRE (found != buttons.end());
        return **found;
    }

    void click()
    {
        auto& button = getButton();
        REQUIRE (button.isEnabled());
        Mouse mouse (button);
        mouse.click (button.getLocalBounds().getCentre());
    }

    void press()
    {
        REQUIRE (phazite::test::finished (context,
                                          [this]
                                          {
                                              click();
                                              return true;
                                          }));
        dispatchPendingMessages();
    }

    juce::String getOpen() const { return lane.getChosen() != nullptr ? lane.getChosen()->text : juce::String(); }
    juce::String getOpenVersion() const { return phazite::getOpenVersion (context); }
    double getPlayhead() const { return playlist.getPlayheadBeat().inBeats(); }
    float getVolume() const { return phazite::getChannelVolume (getSong(), song.firstTrack); }
    phazite::Song& getSong() const { return *phazite::findSong (context); }

    // What the command is called now, and whether it runs.
    juce::String getName() const { return song.commands.find ("project.openListenerNoteVersion")->currentName(); }
    bool isEnabled() const { return song.commands.find ("project.openListenerNoteVersion")->isEnabled(); }

    SharedNotes shared;
    ListenerNotes& notes = shared.start (false).notes;
    phazite::test::TestSong song;
    phazite::ProjectContext& context = song.context;
    juce::String mix;
    phazite::ui::CommandBridge commands { song.commands };
    phazite::ui::Playlist playlist { commands, context };
    phazite::test::TestWindow window { playlist, 1000, 600 };
    phazite::ui::ListenerNotesLane& lane = find<phazite::ui::ListenerNotesLane>();
    phazite::ui::ListenerNoteBand& band = find<phazite::ui::ListenerNoteBand>();
};

// The versions' reads, held where they start while this lives.
struct HeldReads
{
    HeldReads() { phazite::VersionHistory::holdReadsForTests = true; }
    ~HeldReads() { phazite::VersionHistory::holdReadsForTests = false; }
};
} // namespace

TEST_CASE ("The open note's button opens the version its writer heard, at its bar there, and then brings the song back as it was")
{
    VersionScreen screen;
    screen.goTo ("Note 3");
    CHECK (screen.getPlayhead() == doctest::Approx (6.0)); // bar 3 of the song as it is, in 3/4
    CHECK (screen.getButton().getButtonText() == "Open Version");
    CHECK (screen.getButton().getTooltip().startsWith ("Open the song as it was in this mix, at this bar."));
    CHECK (screen.getName() == "Open Listener Note's Version");
    const auto step = screen.getSong().getHistory().getUndoName();

    screen.press();
    CHECK (screen.getOpenVersion() == screen.mix);
    CHECK (screen.getVolume() == doctest::Approx (-3.0).epsilon (0.01));
    CHECK (screen.getPlayhead() == doctest::Approx (8.0)); // that bar in 4/4
    CHECK (screen.lane.getMarkArea (3).getX() == screen.playlist.getView().beatToColumn (beat (8.0)));
    CHECK (screen.getOpen() == "Note 3");
    CHECK (screen.getButton().getButtonText() == "Back to Now");
    CHECK (screen.getButton().getTooltip().startsWith ("Return to the song as it is now."));
    CHECK (screen.getName() == "Back to Now");

    // It is the one that the mix's other notes are about too, and no other mix's.
    screen.goTo ("Bass?");
    CHECK (screen.getButton().getButtonText() == "Open Version");
    CHECK_FALSE (screen.getButton().isEnabled());
    screen.goTo ("Note 2");
    CHECK (screen.getButton().getButtonText() == "Back to Now");

    // Back at the same beat, as A/B goes there; and there once more, now that it is read, at the note's bar again.
    phazite::movePlayhead (screen.getSong(), beat (5.0));
    screen.press();
    CHECK (screen.getOpenVersion().isEmpty());
    CHECK (screen.getVolume() == doctest::Approx (-12.0).epsilon (0.01));
    CHECK (screen.getPlayhead() == doctest::Approx (5.0));
    CHECK (screen.getOpen() == "Note 2");
    CHECK (screen.getButton().getButtonText() == "Open Version");
    CHECK (screen.getSong().getHistory().getUndoName() == step);
    screen.press();
    CHECK (screen.getOpenVersion() == screen.mix);
    CHECK (screen.getPlayhead() == doctest::Approx (4.0));

    // A version opened elsewhere is no reason to go to the note.
    phazite::movePlayhead (screen.getSong(), beat (1.0));
    REQUIRE (phazite::backToNow (screen.context));
    REQUIRE (phazite::test::finished (screen.context, [&] { return phazite::openVersion (screen.context, screen.mix, screen.song.save); }));
    dispatchPendingMessages();
    CHECK (screen.getOpenVersion() == screen.mix);
    CHECK (screen.getPlayhead() == doctest::Approx (1.0));
    CHECK (screen.getButton().getButtonText() == "Back to Now");
}

TEST_CASE ("The version that a note about one stem was heard in opens with that stem's track selected, which the song may not have now")
{
    VersionScreen screen;
    const auto& selection = screen.context.getSongSelection();
    const auto bass = screen.song.addTrack ("Bass");
    const auto withBass = screen.save ("With bass");
    phazite::deleteTracks (screen.getSong(), { bass }, nullptr);
    screen.context.getSongSelection().selectOnly (screen.song.firstTrack);
    auto& links = screen.shared.run->links;
    links.addMix (screen.shared.makeLink ("friends"), { { .name = "Bass", .track = bass } });
    links.setVersion ("friends", 1, withBass);
    screen.shared.change ("friends", 2, [] (SharingStandIn::Note& note) { note.stem = "Bass"; });
    screen.shared.run->look();

    screen.goTo ("Note 3");
    CHECK (selection.getTracks() == std::vector { screen.song.firstTrack });
    screen.press();
    REQUIRE (screen.getOpenVersion() == withBass);
    CHECK (selection.getTracks() == std::vector { bass });
}

TEST_CASE ("While the song plays, the version a note's writer heard plays on from the note's bar, out of the view or not")
{
    VersionScreen screen;
    EnginePlayback playback;
    screen.shared.change ("friends", 2, [] (SharingStandIn::Note& note) { note.bar = 20.0; });
    screen.shared.run->look();
    phazite::playOrStop (screen.getSong());
    REQUIRE (phazite::isSongPlaying (screen.getSong()));
    screen.goTo ("Note 3");
    screen.playlist.zoomTo ({ beat (0.0), beat (24.0) });
    playback.play (0.3);
    screen.press();
    CHECK (phazite::isSongPlaying (screen.getSong()));
    playback.play (0.3); // at 120 BPM
    CHECK (screen.getPlayhead() == doctest::Approx (76.6).epsilon (0.002));
    screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0);
    const auto& view = screen.playlist.getView();
    CHECK (juce::isPositiveAndBelow (view.beatToColumn (beat (76.0)), screen.lane.getWidth()));
    phazite::playOrStop (screen.getSong());
}

TEST_CASE ("Where the version that a note's writer heard can't be opened, its button and its command say why, and again once it can")
{
    VersionScreen screen;
    CHECK_FALSE (screen.isEnabled()); // no note is open
    CHECK (screen.getName() == "Open Listener Note's Version");
    const auto waitFor = [&screen] (const juce::String& why)
    {
        CAPTURE (why);
        REQUIRE (phazite::test::runTimersUntil ([&] { return screen.getButton().getTooltip() == why; }));
        CHECK (screen.getButton().getButtonText() == "Open Version");
        CHECK_FALSE (screen.getButton().isEnabled());
        CHECK_FALSE (screen.isEnabled());
        CHECK (screen.getName() == "Open Listener Note's Version (" + why.dropLastCharacters (1) + ")");
    };

    // A mix that was shared from another computer, and one whose version the project hasn't, as in a copy without them.
    auto& links = screen.shared.run->links;
    screen.goTo ("Bass?");
    waitFor ("Phazite doesn't know which version of the song this mix was.");
    links.setVersion ("band", 1, juce::String::repeatedString ("a", 64));
    waitFor ("The project doesn't have the version that this mix was.");

    // The song is that one: there is nothing to open, until it changes.
    links.setVersion ("band", 1, screen.save ("Softer"));
    waitFor ("The song is \"Softer\" already, with no changes since.");
    screen.song.setVolume (screen.song.firstTrack, -20.0f);
    REQUIRE (phazite::test::runTimersUntil ([&] { return screen.getButton().isEnabled(); }));
    CHECK (screen.isEnabled());

    // Not before the project's versions are read, as it has just opened.
    {
        const HeldReads held;
        screen.song.reopen();
        REQUIRE (phazite::isReadingVersions (screen.context));
        waitFor ("Not now: the project's versions are still being read.");
    }

    REQUIRE (phazite::test::waitForVersionHistory (screen.context));
    REQUIRE (phazite::test::runTimersUntil ([&] { return screen.getButton().isEnabled(); }));
    screen.press();
    CHECK (screen.getVolume() == doctest::Approx (-12.0).epsilon (0.01));
    CHECK (screen.getPlayhead() == doctest::Approx (4.5)); // halfway through bar 2, in 3/4
}

TEST_CASE ("A version read for a note that is closed by then, or not the open one any more, leaves the playhead where it is")
{
    enum class Meanwhile
    {
        closed,
        anotherOpen,
        cancelled, // the progress window's Cancel
        projectOpenedAnew
    };

    for (const auto meanwhile : { Meanwhile::closed, Meanwhile::anotherOpen, Meanwhile::cancelled, Meanwhile::projectOpenedAnew })
    {
        CAPTURE ((int) meanwhile);
        VersionScreen screen;
        juce::StringArray told;
        screen.playlist.onHeardVersionNotOpened = [&told] (const juce::String& why) { told.add (why); };
        screen.goTo ("Note 3");

        {
            const HeldReads held;
            screen.click();
            dispatchPendingMessages();
            REQUIRE (phazite::getVersionHistory (screen.context)->isReadingForCommand());
            CHECK (screen.getOpenVersion().isEmpty());

            if (meanwhile == Meanwhile::closed)
                screen.lane.close();
            else if (meanwhile == Meanwhile::anotherOpen)
                screen.goTo ("Note 1");
            else if (meanwhile == Meanwhile::cancelled)
                phazite::getVersionHistory (screen.context)->cancelReading();
            else
                screen.song.reopen();

            phazite::movePlayhead (screen.getSong(), beat (1.0));
            dispatchPendingMessages();
        }

        if (meanwhile == Meanwhile::cancelled || meanwhile == Meanwhile::projectOpenedAnew) // it stays closed, until by hand
        {
            REQUIRE (phazite::test::waitForVersionHistory (screen.context));
            CHECK (screen.getOpenVersion().isEmpty());
            REQUIRE (phazite::test::finished (screen.context,
                                              [&] { return phazite::openVersion (screen.context, screen.mix, screen.song.save); }));
        }

        REQUIRE (dispatchMessagesUntil ([&screen] { return screen.getOpenVersion() == screen.mix; }));
        dispatchPendingMessages();
        CHECK (screen.getPlayhead() == doctest::Approx (1.0));
        CHECK (told.isEmpty());
    }
}

TEST_CASE ("A version waits for the plug-ins' settings to open for a note, however often it is asked for, and doesn't once that is "
           "cancelled")
{
    VersionScreen screen;
    std::function<void (bool)> answer;
    screen.song.commands.setPluginStatesGate ([&answer] (std::function<void (bool)> run) { answer = std::move (run); });
    screen.goTo ("Note 3");
    phazite::movePlayhead (screen.getSong(), beat (1.0));
    screen.click();
    screen.click();
    dispatchPendingMessages();
    REQUIRE (answer != nullptr);
    CHECK (screen.getOpenVersion().isEmpty());
    REQUIRE (phazite::test::finished (screen.context,
                                      [&answer]
                                      {
                                          std::exchange (answer, {}) (true);
                                          return true;
                                      }));
    dispatchPendingMessages();
    CHECK (screen.getOpenVersion() == screen.mix);
    CHECK (screen.getPlayhead() == doctest::Approx (8.0));

    // The wait's Cancel. Opened by hand later, the version isn't for the note.
    REQUIRE (phazite::backToNow (screen.context));
    dispatchPendingMessages();
    screen.click();
    REQUIRE (answer != nullptr);
    std::exchange (answer, {}) (false);
    phazite::movePlayhead (screen.getSong(), beat (1.0));
    REQUIRE (phazite::test::finished (screen.context, [&] { return phazite::openVersion (screen.context, screen.mix, screen.song.save); }));
    dispatchPendingMessages();
    CHECK (screen.getOpenVersion() == screen.mix);
    CHECK (screen.getPlayhead() == doctest::Approx (1.0));
}

TEST_CASE ("Why a version that a note's writer heard can't be read is said each time it is asked for there, and nowhere else")
{
    VersionScreen screen;
    juce::StringArray told;
    screen.playlist.onHeardVersionNotOpened = [&told] (const juce::String& why) { told.add (why); };
    screen.goTo ("Note 3");

    // What it is made of has gone from the project's folder, as where a program that syncs it lost some.
    const auto pieces = phazite::getVersionsFolder (screen.getSong()).getChildFile ("pieces");

    for (const auto& pack : pieces.findChildFiles (juce::File::findFiles, false, "*.pack"))
        REQUIRE (pack.deleteFile());

    const auto click = [&screen]
    {
        screen.click();
        REQUIRE (dispatchMessagesUntil ([&screen] { return ! phazite::getVersionHistory (screen.context)->isReadingForCommand(); }));
        dispatchPendingMessages();
        CHECK (screen.getOpenVersion().isEmpty());
        CHECK (screen.getPlayhead() == doctest::Approx (6.0));
    };

    click();
    REQUIRE (told.size() == 1);
    CHECK (told[0].startsWith ("\"Mix\" can't be opened"));
    CHECK (told[0] == phazite::getReadingProblem (screen.context));
    click();
    CHECK (told.size() == 2);

    // Asked for in the Versions view, whose own words are enough.
    CHECK_FALSE (
        phazite::test::finished (screen.context, [&] { return phazite::openVersion (screen.context, screen.mix, screen.song.save); }));
    CHECK (told.size() == 2);
}

TEST_CASE ("A mark's menu opens the version too, and the open note's buttons have room beside the narrowest track headers")
{
    const phazite::test::AppFontLook look; // whose letters' widths decide what fits
    VersionScreen screen;
    const auto mark = screen.lane.getMarkArea (3).getCentre();
    REQUIRE (phazite::test::finished (screen.context,
                                      [&] { return runCommandItem (screen.lane.getMenuAt (mark), "Open Listener Note's Version"); }));
    dispatchPendingMessages();
    CHECK (screen.getOpen() == "Note 3");
    CHECK (screen.getOpenVersion() == screen.mix);
    CHECK (screen.getPlayhead() == doctest::Approx (8.0));

    const auto fits = [&screen]
    {
        phazite::test::checkChildrenApart (screen.band);
        const auto& button = screen.getButton();
        CAPTURE (button.getButtonText());
        const auto font = button.getLookAndFeel().getTextButtonFont (const_cast<juce::TextButton&> (button), button.getHeight());
        CHECK (juce::GlyphArrangement::getStringWidth (font, button.getButtonText()) <= (float) (button.getWidth() - 8));
    };

    for (const auto width : { phazite::ui::Playlist::minHeaderWidth, phazite::ui::Playlist::maxHeaderWidth })
    {
        CAPTURE (width);
        screen.playlist.setHeaderWidth (width);
        fits();
    }

    phazite::test::checkButtonIntents (screen.playlist, "the playlist with a note's version open");
    phazite::test::checkPaints (screen.playlist, "the playlist with a note's version open");
    REQUIRE (runCommandItem (screen.lane.getMenuAt (screen.lane.getMarkArea (3).getCentre()), "Back to Now"));
    dispatchPendingMessages();
    CHECK (screen.getOpenVersion().isEmpty());
    screen.playlist.setHeaderWidth (phazite::ui::Playlist::minHeaderWidth);
    fits();
}

TEST_CASE ("Without a sharing server the playlist has nothing of listeners' notes, no command either")
{
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::Playlist playlist { commands, context };
    const phazite::test::TestWindow window { playlist, 1000, 600 };
    playlist.addCommands (registry);
    CHECK (registry.find ("transport.nextListenerNote") == nullptr);
    CHECK (registry.find ("project.lookForListenerNotes") == nullptr);
    CHECK_FALSE (findAll<phazite::ui::ListenerNotesLane> (playlist).getFirst()->isVisible());
    CHECK_FALSE (findAll<phazite::ui::ListenerNoteBand> (playlist).getFirst()->isVisible());
}

//==============================================================================
namespace
{
// The Project view on a song, as the left panel shows it, with the notes of SharedNotes.h.
struct ListScreen
{
    explicit ListScreen (int height = 700)
        : window (view, 300, height)
    {
        phazite::ensureTracks (*song, 2);
        song->getHistory().clear();

        // What the playlist does with a note that is picked here, and with its commands: noted.
        for (const auto* id :
             { "project.listenerNoteDone", "project.replyToListenerNote", "project.openListenerNoteVersion", "project.deleteListenerNote",
               "project.lookForListenerNotes", "project.allListenerNotesDone", "view.listenerNotes" })
            registry.add ({ .id = id,
                            .name = id,
                            .category = "Test",
                            .description = "A test's",
                            .perform = [this, id = juce::String (id)] { ran.add (id); } });

        pane.setNotes (&notes);
        pane.onPicked = [this] (const ListenerNotes::Name& name)
        {
            picked.add (notes.find (name) != nullptr ? notes.find (name)->said.text : juce::String ("?"));
            notes.choose (name);
        };
        setSong (context, song.get());
        dispatchPendingMessages();
    }

    ~ListScreen()
    {
        pane.setNotes (nullptr);
        setSong (context, nullptr);
    }

    juce::StringArray getRows() const
    {
        juce::StringArray rows;

        for (int row = 0; row < pane.getNumNotes(); ++row)
            rows.add (pane.describeNote (row));

        return rows;
    }

    void click (int row, bool onBox, juce::ModifierKeys modifiers = {})
    {
        auto& list = pane.getList();
        const auto box = pane.getBoxPosition (row);
        Mouse mouse (list);
        mouse.click (onBox ? box.getCentre() : juce::Point<int> (box.getRight() + 40, box.getCentreY()), modifiers);
        dispatchPendingMessages();
    }

    SharedNotes shared;
    ListenerNotes& notes = shared.start().notes;
    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ProjectView view { commands, context };
    phazite::ui::ListenerNotesPane& pane = view.getListenerNotes();
    phazite::test::TestWindow window;
    juce::StringArray picked, ran;
};
} // namespace

TEST_CASE ("The Project view lists what listeners wrote, those dealt with too: a row's box ticks its note off, the rest goes there")
{
    ListScreen screen;
    auto& pane = screen.pane;
    screen.shared.run->waitUntilLooked();
    REQUIRE (pane.isVisible());
    CHECK (pane.getNumNotes() == 4);
    CHECK (screen.getRows()[0].startsWith ("Bar 1"));
    CHECK (screen.getRows()[0].endsWith (": Note 1 (new)"));
    CHECK (screen.getRows()[2].endsWith (": Bass? (new)"));
    CHECK (pane.getList().getHeight() == 4 * phazite::ui::ListenerNoteTint::rowHeight); // there is room for all of them
    CHECK (pane.getEmptyText().isEmpty());

    // Ticked off by its box, which doesn't go there; and once more.
    screen.click (2, true);
    CHECK (screen.shared.run->describe().joinIntoString (", ") == "Note 1, Note 2, (Bass?), Note 3");
    CHECK (screen.getRows()[2].endsWith (": Bass? (done)"));
    CHECK (screen.picked.isEmpty());
    REQUIRE (dispatchMessagesUntil ([&screen] { return screen.shared.getDone ("band").size() == 1; }));
    screen.click (2, true);
    CHECK (screen.shared.run->describe().joinIntoString (", ") == "Note 1, Note 2, Bass?, Note 3");
    CHECK (screen.getRows()[2].endsWith (": Bass?")); // and not new any more

    // The rest of a row goes there, and so does Return.
    screen.click (3, false);
    CHECK (screen.picked.joinIntoString (", ") == "Note 3");
    CHECK (pane.getList().isRowSelected (3));
    pane.getList().grabKeyboardFocus();
    REQUIRE (pane.getList().keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
    REQUIRE (pane.getList().keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    dispatchPendingMessages();
    CHECK (screen.picked.joinIntoString (", ") == "Note 3, Bass?");

    // The one that is open in the playlist is the selected row, wherever it was opened, and none once it closes.
    screen.notes.choose (screen.shared.run->getName ("Note 1"));
    dispatchPendingMessages();
    CHECK (pane.getList().isRowSelected (0));
    CHECK (pane.getList().getNumSelectedRows() == 1);
    screen.notes.choose ({});
    dispatchPendingMessages();
    CHECK (pane.getList().getNumSelectedRows() == 0);

    // Delete asks about the row's own, by the command, which acts on the open one.
    pane.getList().selectRow (1);
    REQUIRE (pane.getList().keyPressed (juce::KeyPress (juce::KeyPress::deleteKey)));
    CHECK (screen.ran.joinIntoString (", ") == "project.deleteListenerNote");
    REQUIRE (screen.notes.getChosen() != nullptr);
    CHECK (screen.notes.getChosen()->said.text == "Note 2");

    // And its menu is of that note too.
    const auto menu = pane.getMenuFor (3);
    CHECK (screen.notes.getChosen()->said.text == "Note 3");

    for (const auto* id :
         { "project.listenerNoteDone", "project.replyToListenerNote", "project.openListenerNoteVersion", "project.deleteListenerNote",
           "project.lookForListenerNotes", "project.allListenerNotesDone", "view.listenerNotes" })
    {
        CAPTURE (id);
        CHECK (findMenuItem (menu, { id }) != nullptr);
    }

    // None of it is a change of the song.
    CHECK_FALSE (screen.song->getHistory().canUndo());
}

TEST_CASE ("The Project view has the listeners' notes only for a song that has a link, or notes, and says where there are none yet")
{
    ListScreen screen;
    auto& pane = screen.pane;
    screen.shared.run->waitUntilLooked();
    REQUIRE (pane.isVisible());

    // A project that was never shared.
    screen.shared.run->open (screen.shared.makeProject ("Another"));
    dispatchPendingMessages();
    CHECK_FALSE (pane.isVisible());
    CHECK (pane.getHeight() == 0);

    // One that was, and nobody has written.
    screen.shared.server.setNotes ("friends", {});
    screen.shared.server.setNotes ("band", {});
    screen.shared.run->open (screen.shared.project);
    screen.shared.run->waitUntilLooked();
    CHECK (pane.isVisible());
    CHECK (pane.getNumNotes() == 0);
    CHECK (pane.getEmptyText().startsWith ("No notes yet."));

    // The first comes in.
    screen.shared.server.setNotes ("band", { { .id = "first", .at = 1.0, .bar = 2.0, .text = "Nice" } });
    screen.shared.run->look();
    CHECK (pane.getEmptyText().isEmpty());
    CHECK (pane.getList().isVisible());
    CHECK (screen.getRows().size() == 1);
}

TEST_CASE ("The listeners' notes fold in the Project view, and share its room with the other lists, never less than a row")
{
    ListScreen screen (420);
    auto& pane = screen.pane;
    screen.shared.run->waitUntilLooked();
    auto many = screen.shared.server.getNotes ("friends");

    for (int i = 0; i < 60; ++i)
        many.push_back ({ .id = "more-" + juce::String (i), .at = i * 0.5, .bar = 4.0 + i, .text = "More " + juce::String (i) });

    screen.shared.server.setNotes ("friends", many);
    screen.shared.run->look();
    REQUIRE (pane.getNumNotes() == 64);
    CHECK (pane.getList().getHeight() >= phazite::ui::ListenerNoteTint::rowHeight);
    CHECK (pane.getBottom() <= screen.view.getHeight());

    // Every pane's header stays in view under it.
    for (auto* section :
         { &screen.view.getNotesSection(), &screen.view.getAudioSection(), &screen.view.getPluginSection(), &screen.view.getLinkSection() })
    {
        CAPTURE (section->getName());
        CHECK (section->getHeight() == dynamic_cast<const phazite::ui::SectionHeader&> (*section).getPreferredHeight());
        CHECK (section->getBottom() <= screen.view.getHeight());
    }

    // A note opened elsewhere comes into view here.
    screen.notes.choose (screen.shared.run->getName ("More 59"));
    dispatchPendingMessages();
    CHECK (pane.getList().getRowPosition (63, true).getBottom() <= pane.getList().getHeight());

    // Folded: its header alone.
    const auto header = pane.getSection().getHeight();
    REQUIRE (header > 0);
    Mouse mouse (pane.getSection());
    mouse.click ({ 40, header / 2 });
    dispatchPendingMessages();
    CHECK (pane.getHeight() == header);
    CHECK_FALSE (pane.getList().isVisible());
    mouse.click ({ 40, header / 2 });
    dispatchPendingMessages();
    CHECK (pane.getList().isVisible());
    CHECK (pane.getHeight() > header);
}
