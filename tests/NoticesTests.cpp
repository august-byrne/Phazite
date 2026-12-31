// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite tells without asking anything (src/ui/shell/Notices.h; the owner's UX audit, 2026-11-12): news and problems in
// cards over the window's corner, where VS Code shows its notifications, rather than dialogs that stop everything.
#include "AppScreen.h"
#include "ButtonIntentWalk.h"
#include "TestEngine.h"
#include "TestLabels.h"
#include "TestSong.h"
#include "devices/synth/Synth.h"
#include "model/commands/CommandRegistry.h"
#include "model/devices/DeviceHandle.h"
#include "model/midi/MidiLinkModel.h"
#include "player/engine/internal/AudioIO.h"
#include "ui/input/CommandBridge.h"
#include "ui/shell/Notices.h"
#include "ui/theme/LookAndFeel.h"

#include <optional>
#include <utility>

TEST_CASE ("A notice tells news or a problem with a button for what to do next; news goes by itself, a problem stays")
{
    phazite::ui::Notices notices;
    phazite::test::TestWindow window (notices, 500, 600);
    auto changes = 0;
    notices.onChange = [&changes] { ++changes; };
    CHECK (notices.getNumNotices() == 0);
    CHECK (notices.getHeightFor (400) == 0);

    // A song exported: its title, what it says, and Show in Folder, which does that and closes it.
    auto shownInFolder = false;
    notices.show ({ .title = "Exported My Song",
                    .text = "Phazite wrote My Song.wav into the Exports folder.",
                    .actionName = "Show in Folder",
                    .action = [&shownInFolder] { shownInFolder = true; } });
    REQUIRE (notices.getNumNotices() == 1);
    CHECK (notices.isVisible());
    CHECK (changes == 1);
    CHECK (notices.getTitle (0) == "Exported My Song");
    CHECK_FALSE (notices.isProblem (0));
    CHECK (notices.getHeightFor (400) > 0);
    auto* action = notices.getActionButton (0);
    REQUIRE (action != nullptr);
    CHECK (action->getButtonText() == "Show in Folder");
    phazite::test::Mouse (*action).click (action->getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (shownInFolder);
    CHECK (notices.getNumNotices() == 0);
    CHECK_FALSE (notices.isVisible());

    // A problem, with no button but its X, and news over it; time passing takes the news and leaves the problem.
    notices.show ({ .title = "Autosave failed", .text = "Phazite couldn't save your changes automatically.", .isProblem = true });
    notices.show ({ .title = "Imported a.mid", .text = "Its notes are on a new track." });
    phazite::test::checkButtonIntents (notices, "the notices");
    REQUIRE (notices.getNumNotices() == 2);
    CHECK (notices.getActionButton (0) == nullptr);
    CHECK (notices.isProblem (0));
    notices.countShown (phazite::ui::NoticeTint::shownSeconds + 1.0);
    REQUIRE (notices.getNumNotices() == 1);
    CHECK (notices.getTitle (0) == "Autosave failed");

    // Its X closes it.
    auto& close = notices.getCloseButton (0);
    phazite::test::Mouse (close).click (close.getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (notices.getNumNotices() == 0);

    // The same notice again takes the old one's place; at most three show, the oldest news going first, problems staying.
    notices.show ({ .title = "Save failed", .text = "The disk is full.", .isProblem = true });
    notices.show ({ .title = "One", .text = "News." });
    notices.show ({ .title = "One", .text = "News." });
    CHECK (notices.getNumNotices() == 2);
    notices.show ({ .title = "Two", .text = "News." });
    notices.show ({ .title = "Three", .text = "News." });
    REQUIRE (notices.getNumNotices() == phazite::ui::NoticeTint::mostShown);
    CHECK (notices.getTitle (0) == "Save failed");
    CHECK (notices.getTitle (1) == "Two");
    CHECK (notices.getTitle (2) == "Three");

    for (auto* card : notices.getChildren())
        phazite::test::checkChildrenApart (*card);
}

TEST_CASE ("A notice shows its title and what it says whole, wherever their lines break")
{
    const phazite::test::AppFontLook look;
    phazite::ui::Notices notices;
    phazite::test::TestWindow window (notices, phazite::ui::NoticeCard::getWidthIn (1000), 600);

    const auto check = [&notices] (const juce::String& title, const juce::String& text)
    {
        CAPTURE (title);
        CAPTURE (text);
        notices.show ({ .title = title, .text = text });
        notices.setSize (notices.getWidth(), notices.getHeightFor (notices.getWidth()));
        const auto labels = phazite::test::findAll<juce::Label> (notices);
        REQUIRE (labels.size() == 2);

        for (auto* label : labels)
            CHECK (phazite::test::showsWhole (*label));

        notices.countShown (phazite::ui::NoticeTint::shownSeconds + 1.0); // news, which goes by itself
        phazite::test::dispatchPendingMessages();
        REQUIRE (notices.getNumNotices() == 0);
    };

    // A name a letter longer each time, so that the lines are full to every degree, until it is longer than a line itself:
    // with more after it, and at the end, where JUCE's label cuts it short.
    for (const auto& [letter, most] : { std::pair ("i", 120), std::pair ("m", 60) })
    {
        for (int letters = 1; letters <= most; ++letters)
        {
            const auto name = juce::String::repeatedString (letter, letters);
            check ("Exported " + name + " and all of its stems into one folder",
                   "Phazite wrote " + name + " there, with a file for each track.");
            check ("Exported " + name, "Phazite wrote a file for each track into /home/" + name + "/Renders.");
        }
    }

    // What an export for another DAW says on Windows, whose paths have no place for a line to end.
    check ("Exported Demo", R"(Phazite wrote Demo.dawproject into C:\Users\Me\Documents\Phazite\Projects\Demo\Renders.)");
}

TEST_CASE ("A notice that lasts while a state holds is never pushed out by others: the oldest news and problems go first")
{
    // MIDI learn's notice, waiting for a knob, then more news and problems than show at once: it stays, the others take turns.
    phazite::ui::Notices notices;
    phazite::test::TestWindow window (notices, 500, 600);
    notices.show ({ .title = "MIDI Learn", .text = "Move a knob.", .lasts = [] { return true; } });

    for (const auto* title : { "One", "Two", "Three" })
        notices.show ({ .title = title, .text = "News." });

    notices.show ({ .title = "Save failed", .text = "The disk is full.", .isProblem = true });
    notices.show ({ .title = "Autosave failed", .text = "The disk is full.", .isProblem = true });
    notices.show ({ .title = "Export failed", .text = "The disk is full.", .isProblem = true });

    REQUIRE (notices.getNumNotices() == phazite::ui::NoticeTint::mostShown);
    CHECK (notices.getTitle (0) == "MIDI Learn");
    CHECK (notices.getTitle (notices.getNumNotices() - 1) == "Export failed");
}

TEST_CASE ("The window's notices show over its bottom right corner, above the status bar")
{
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& notices = screen.shell.getNotices();
    notices.show ({ .title = "Recordings recovered", .text = "1 recording that wasn't in the song yet is on a new track." });
    REQUIRE (notices.isVisible());
    CHECK (notices.getRight() <= screen.shell.getWidth());
    CHECK (notices.getBottom() <= screen.shell.getStatusBar().getY());
    CHECK (notices.getHeight() == notices.getHeightFor (notices.getWidth()));
}

namespace
{
// What the open project tells in a column of notices, without the window: a test song's, with the commands its notices run.
struct ProjectNoticesScreen
{
    phazite::test::TestSong song;
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::Notices notices;
    phazite::test::TestWindow window { notices, 500, 600 };
    phazite::ui::ProjectNotices told { notices, song.context, commands };

    void click (juce::Button& button)
    {
        phazite::test::Mouse (button).click (button.getLocalBounds().getCentre());
        phazite::test::dispatchPendingMessages();
    }
};

// A controller moved on a MIDI input, as its thread hands it over, and the message loop's turn that takes it.
void moveController (int channel, int number, int value)
{
    phazite::getAudioIO (phazite::test::getEngineContext()).takeMidi (juce::MidiMessage::controllerEvent (channel, number, value));
    phazite::test::dispatchPendingMessages();
}
} // namespace

TEST_CASE ("MIDI learn says so in a notice with Cancel while a parameter learns, then what it linked, as news")
{
    ProjectNoticesScreen screen;
    const auto synth = screen.song.setInstrument (screen.song.firstTrack, phazite::devices::Synth::typeID);
    auto cutoff = phazite::getDeviceHandle (screen.song.context, synth).getParameter ("cutoff");
    auto& notices = screen.notices;

    // Learning: the notice, with Cancel, which ends it, and the notice with it.
    phazite::startMidiLearn (cutoff);
    const auto learning = phazite::getMidiLearnName (screen.song.context);
    REQUIRE (learning.has_value());
    REQUIRE (notices.getNumNotices() == 1);
    CHECK (notices.getTitle (0) == "MIDI Learn");
    CHECK (notices.getText (0) == "Move a knob or fader on your MIDI controller to link it to " + *learning + ".");
    CHECK_FALSE (notices.isProblem (0));
    auto* cancel = notices.getActionButton (0);
    REQUIRE (cancel != nullptr);
    CHECK (cancel->getButtonText() == "Cancel");
    screen.click (*cancel);
    CHECK_FALSE (phazite::isLearningMidi (cutoff));
    CHECK (notices.getNumNotices() == 0);

    // Its X cancels too.
    phazite::startMidiLearn (cutoff);
    REQUIRE (notices.getNumNotices() == 1);
    screen.click (notices.getCloseButton (0));
    CHECK_FALSE (phazite::isLearningMidi (cutoff));
    CHECK (notices.getNumNotices() == 0);

    // A knob moved: the learning notice goes, and what was linked is news, with nothing to do.
    phazite::startMidiLearn (cutoff);
    moveController (1, 21, 0);
    REQUIRE (phazite::getMidiLink (cutoff).has_value());
    REQUIRE (notices.getNumNotices() == 1);
    CHECK (notices.getTitle (0) == "MIDI Link");
    CHECK (notices.getText (0) == "CC 21 on channel 1 now turns " + cutoff.getName() + ".");
    CHECK (notices.getActionButton (0) == nullptr);
}

TEST_CASE ("An edit while a version is open says that it started a branch, with the way back to the branch it left")
{
    ProjectNoticesScreen screen;
    auto& s = screen.song;
    juce::String switchedTo;
    screen.registry.add ({ .id = "version.switchBranch",
                           .name = "Switch to Branch",
                           .category = "Versions",
                           .description = "Switches to the branch picked.",
                           .perform = [&switchedTo] { switchedTo = "switched"; } });

    const auto bass = s.addTrack ("Bass");
    REQUIRE (phazite::test::waitForVersionHistory (s.context));
    phazite::setVersionDraft (s.context, "Verse 2", {});
    std::optional<juce::Result> saved;
    REQUIRE (phazite::saveVersion (s.context, [&saved] (juce::Result r) { saved = r; }));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&saved] { return saved.has_value(); }, phazite::test::versionHistoryTimeout));
    REQUIRE (phazite::test::waitForVersionHistory (s.context));
    const auto verse = phazite::getLastVersion (s.context)->id;
    s.setVolume (bass, -6.0f); // Now's change: the song is no longer the version, which opens then

    REQUIRE (phazite::test::finished (s.context, [&s, &verse] { return phazite::openVersion (s.context, verse, s.save); }));
    REQUIRE (phazite::test::waitForVersionHistory (s.context));
    CHECK (screen.notices.getNumNotices() == 0);

    s.setVolume (bass, -3.0f);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.notices.getNumNotices() == 1; }));
    CHECK (screen.notices.getTitle (0).isNotEmpty());
    CHECK (screen.notices.getText (0)
           == "You changed \"Verse 2\", so this is now the branch idea-2. 'main' keeps the song as you left it.");
    auto* back = screen.notices.getActionButton (0);
    REQUIRE (back != nullptr);
    CHECK (back->getButtonText() == "Back to main");
    screen.click (*back);
    CHECK (switchedTo == "switched");
}
