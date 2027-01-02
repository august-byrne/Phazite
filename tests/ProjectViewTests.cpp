// SPDX-License-Identifier: AGPL-3.0-or-later
// The Project view in the left panel (src/ui/project/ProjectView.h), in the whole window as the app builds it: its icon between
// the browser's and source control's, the song's notes typed into it, and the song's audio files and plug-ins listed in it.
#include "AppScreen.h"
#include "InstrumentFiles.h"
#include "TestCaptures.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "devices/amp/Amp.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/internal/AmpSound.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/midi/MidiLinkModel.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/ModulationModel.h"
#include "model/project/ProjectContents.h"
#include "model/project/UnusedAudio.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"
#include "model/versions/internal/VersionStore.h"
#include "player/devices/InstrumentLoads.h"
#include "player/engine/internal/AudioIO.h"
#include "player/engine/internal/EngineContext.h"
#include "ui/components/Controls.h"
#include "ui/project/ProjectView.h"
#include "ui/shell/ActivityBar.h"

#include <PhaziteText/app.h>

namespace
{
using phazite::ui::LeftView;
using phazite::ui::Panel;

struct Screen : public phazite::test::AppScreen
{
    Screen()
    {
        session.openAtStartup();
        phazite::test::dispatchPendingMessages();
    }

    phazite::ui::ActivityBar& getBar()
    {
        const auto bars = phazite::test::findAll<phazite::ui::ActivityBar> (shell);
        REQUIRE (bars.size() == 1);
        return *bars[0];
    }

    // A track, as the app's command adds one (a new project starts without any).
    phazite::TrackID addTrack()
    {
        REQUIRE (registry.invoke ("track.add"));
        const auto tracks = phazite::getTrackIDs (*findSong (session.getContext()));
        REQUIRE_FALSE (tracks.empty());
        return tracks.back();
    }

    phazite::ui::ProjectView& getView()
    {
        const auto views = phazite::test::findAll<phazite::ui::ProjectView> (shell);
        REQUIRE (views.size() == 1);
        return *views[0];
    }

    // The Project view in the left panel, with what the song holds now.
    phazite::ui::ProjectView& showView()
    {
        if (! (shell.getPanel (Panel::left).isShowing() && shell.getPanelLayout().leftView == LeftView::project))
            REQUIRE (registry.invoke ("view.project"));

        phazite::test::dispatchPendingMessages();
        auto& view = getView();
        REQUIRE (view.isShowing());
        view.refreshNow();
        return view;
    }

    void click (juce::Component& component)
    {
        phazite::test::Mouse mouse (component);
        mouse.click (component.getLocalBounds().getCentre());
        phazite::test::dispatchPendingMessages();
    }

    phazite::Song& getSong() { return *findSong (session.getContext()); }
};
} // namespace

TEST_CASE ("The Project view's icon sits between the browser's and source control's, and shows or hides the view")
{
    Screen screen;
    auto& bar = screen.getBar();
    CHECK (bar.getButton (LeftView::browser).getY() < bar.getButton (LeftView::project).getY());
    CHECK (bar.getButton (LeftView::project).getY() < bar.getButton (LeftView::versions).getY());
    CHECK (bar.getButton (LeftView::versions).getY() < bar.getButton (LeftView::mixCheck).getY());
    CHECK (bar.getButton (LeftView::project).getTitle() == juce::String ("Project"));

    // Its icon shows it, marked, with its title along the top; again, it hides the panel.
    screen.click (bar.getButton (LeftView::project));
    CHECK (screen.getView().isShowing());
    CHECK (bar.isMarked (LeftView::project));
    CHECK_FALSE (bar.isMarked (LeftView::browser));
    const auto titles = phazite::test::findAll<phazite::ui::ViewTitle> (screen.getView());
    REQUIRE (titles.size() == 1);
    CHECK (titles[0]->getName() == juce::String ("Project"));
    CHECK (screen.services.settings.get (phazite::Settings::panelLayout).contains ("leftView=project"));

    screen.click (bar.getButton (LeftView::project));
    CHECK_FALSE (screen.shell.getPanel (Panel::left).isShowing());
    CHECK_FALSE (bar.isMarked (LeftView::project));
}

TEST_CASE ("The Project view reads nothing while it can't be seen, its timer resting, and what changed meanwhile as it is seen again")
{
    Screen screen;
    auto& view = screen.showView();
    auto& context = screen.session.getContext();
    CHECK (view.isTicking());

    // Out of sight two ways: its panel hidden, the view itself still visible in it; another view in the panel's place. The
    // disk's answers to a look started while it showed, coming after it went, are read as it is seen again too.
    for (const auto* hide : { "view.toggleLeftPanel", "view.browser" })
    {
        INFO (hide);
        REQUIRE (screen.registry.invoke (hide));
        REQUIRE_FALSE (view.isShowing());
        CHECK_FALSE (view.isTicking());
        const auto reads = view.countReads();

        // The song changes meanwhile: nothing read, even at a tick.
        const auto notes = juce::String ("Notes while hidden by ") + hide;
        phazite::setProjectNotes (context, notes);
        REQUIRE (screen.registry.invoke ("track.add"));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return ! view.isLooking(); }));
        view.tickNow();
        CHECK (view.countReads() == reads);
        CHECK (view.getNotesField().getText() != notes);

        // Seen again: read at once, the notes as they are now.
        REQUIRE (screen.registry.invoke ("view.project"));
        phazite::test::dispatchPendingMessages();
        REQUIRE (view.isShowing());
        CHECK (view.isTicking());
        CHECK (view.countReads() > reads);
        CHECK (view.getNotesField().getText() == notes);
    }
}

TEST_CASE ("Notes typed in the Project view go into the song, a burst of typing one undo step, and show what an undo leaves")
{
    Screen screen;
    auto& view = screen.showView();
    auto& notes = view.getNotesField();
    auto& context = screen.session.getContext();
    phazite::test::HeldClock clock; // which a burst's pause is measured by, and which moves only as the test says

    // Typed, in the song at once (a save would have them).
    screen.click (notes);
    REQUIRE (notes.hasKeyboardFocus (true));
    notes.insertTextAtCaret ("Bridge: try a key change");
    phazite::test::dispatchPendingMessages(); // a text field tells of its change after it
    CHECK (phazite::getProjectNotes (context) == juce::String ("Bridge: try a key change"));

    // More typed in the same burst, which a click elsewhere ends: one step.
    notes.insertTextAtCaret (" up");
    phazite::test::dispatchPendingMessages();
    screen.click (screen.shell.getPanel (Panel::song));
    CHECK (screen.getSong().getHistory().getUndoName() == juce::String ("Change Notes"));
    phazite::undo (screen.getSong());
    CHECK (phazite::getProjectNotes (context).isEmpty());

    // What the undo left shows in the field.
    phazite::test::dispatchPendingMessages();
    CHECK (notes.getText().isEmpty());

    // A pause of a second and a half ends a burst too.
    screen.click (notes);
    notes.insertTextAtCaret ("Verse");
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::Gesture::isInProgress (screen.getSong()));
    clock.advance (1499.0);
    view.tickNow();
    CHECK (phazite::Gesture::isInProgress (screen.getSong()));
    clock.advance (2.0);
    view.tickNow();
    CHECK_FALSE (phazite::Gesture::isInProgress (screen.getSong()));
    CHECK (screen.getSong().getHistory().getUndoName() == juce::String ("Change Notes"));
    CHECK (phazite::getProjectNotes (context) == juce::String ("Verse"));

    // The project read again between a key and the field's telling of it, a message later (the answer of the check for
    // missing files comes at any time, and reads it): what was typed stays in the field and goes into the song. It put the
    // song's notes back over it, and the change the field then told of was those (CI's Linux, 2026-11-20).
    phazite::test::dispatchPendingMessages();
    notes.insertTextAtCaret (", then a bridge");
    view.refreshNow();
    CHECK (notes.getText() == juce::String ("Verse, then a bridge"));
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getProjectNotes (context) == juce::String ("Verse, then a bridge"));
}

TEST_CASE ("The Project view lists the song's audio files, a missing one with its Locate, and the files nothing plays")
{
    Screen screen;
    REQUIRE (screen.registry.invoke ("project.save")); // a folder of its own, which the audio files are copied into
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));
    auto& song = screen.getSong();
    const auto track = screen.addTrack();
    const auto sounds = screen.temp.folder.getChildFile ("Sounds");
    const auto kick = phazite::test::writeSound (sounds.getChildFile ("Kick.wav"), 0.5);

    {
        const phazite::UndoStep step (song, "Add File");
        REQUIRE (phazite::importFile (song, track, kick, phazite::BeatPosition()).isValid());
    }

    auto& view = screen.showView();
    REQUIRE (view.getNumAudioFiles() == 1);
    const auto trackName = phazite::getTrackName (song, track);
    CHECK (view.describeAudioFile (0) == "Kick.wav: " + trackName);
    CHECK (view.getLocatePosition (0).isEmpty()); // a file that is there has none

    // Its copy gone from the project's folder: missing, its Locate under the pointer; what is chosen takes its place.
    const auto copy = song.getFile().getParentDirectory().getChildFile ("Audio/Kick.wav");
    REQUIRE (copy.deleteFile());
    view.refreshNow();
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return view.describeAudioFile (0) == "Kick.wav, missing: " + trackName; }));

    auto& list = view.getAudioList();
    phazite::test::Mouse mouse (list);
    mouse.moveTo (list.getRowPosition (0, true).getCentre());
    const auto locate = view.getLocatePosition (0);
    REQUIRE_FALSE (locate.isEmpty());

    const auto found = phazite::test::writeSound (sounds.getChildFile ("Kick found.wav"), 0.5);
    view.chooseReplacement = [&found] (const phazite::ProjectAudioFile& missing, std::function<void (const juce::File&)> put)
    {
        CHECK (missing.path == juce::String ("Audio/Kick.wav"));
        put (found);
    };

    mouse.click (locate.getCentre());
    phazite::test::waitForAudioWork(); // the file found copied into the project in the background (known bug 123)
    view.refreshNow();
    REQUIRE (view.getNumAudioFiles() == 1);
    CHECK (view.describeAudioFile (0) == "Kick found.wav: " + trackName);
    CHECK (song.getHistory().getUndoName() == juce::String ("Locate Audio File"));

    // A file in the project's folder that nothing plays: how many, with Clean Up (once the versions are read, which play
    // files too).
    phazite::test::writeSound (song.getFile().getParentDirectory().getChildFile ("Audio/Old take.wav"), 0.5);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return phazite::canCleanUpAudio (screen.session.getContext()); }));
    view.refreshNow();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getCleanUpButton().isShowing(); })); // found in the background
    CHECK (view.getUnusedText().startsWith ("1 file"));
    CHECK (view.getCleanUpButton().isEnabled());

    // While a snapshot of Local History is written, Clean Up can't look: the button stays, greyed, saying why.
    phazite::VersionHistory::holdWritesForTests = true;
    phazite::getVersionHistory (screen.session.getContext())->takeSnapshot ("auto");
    view.refreshNow();
    CHECK (view.getCleanUpButton().isShowing());
    CHECK_FALSE (view.getCleanUpButton().isEnabled());
    CHECK (view.getCleanUpButton().getTooltip().contains ("being written"));
    phazite::VersionHistory::holdWritesForTests = false;
    REQUIRE (phazite::test::waitForVersionHistory (screen.session.getContext()));
    view.refreshNow();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getCleanUpButton().isEnabled(); }));
}

TEST_CASE ("The Project view lists an amp's capture among the audio files, a missing one with its Locate, which another capture answers")
{
    Screen screen;
    REQUIRE (screen.registry.invoke ("project.save"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));
    auto& song = screen.getSong();
    const auto track = screen.addTrack();
    const auto captures = screen.temp.folder.getChildFile ("Captures");
    const auto plexi = captures.getChildFile ("Plexi.nam"), bright = captures.getChildFile ("Bright.nam");
    REQUIRE (captures.createDirectory());
    REQUIRE (plexi.replaceWithText (phazite::test::makeLinearText()));
    REQUIRE (bright.replaceWithText (phazite::test::makeLstmText()));
    phazite::DeviceID amp;

    {
        const phazite::UndoStep step (song, "Amp");
        amp = phazite::test::addOwnDevice (song, track, phazite::devices::Amp::typeID);
        REQUIRE (phazite::setCaptureFile (song, amp, plexi));
    }

    auto& view = screen.showView();
    REQUIRE (view.getNumAudioFiles() == 1);
    const auto trackName = phazite::getTrackName (song, track);
    CHECK (view.describeAudioFile (0) == "Plexi.nam: " + trackName);

    REQUIRE (song.getFile().getParentDirectory().getChildFile ("Audio/Plexi.nam").deleteFile());
    view.refreshNow();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return view.describeAudioFile (0) == "Plexi.nam, missing: " + trackName; }));

    auto& list = view.getAudioList();
    REQUIRE (list.getListBoxModel() != nullptr);
    CHECK (list.getListBoxModel()->getTooltipForRow (0).contains ("another capture"));
    phazite::test::Mouse mouse (list);
    mouse.moveTo (list.getRowPosition (0, true).getCentre());
    const auto locate = view.getLocatePosition (0);
    REQUIRE_FALSE (locate.isEmpty());

    view.chooseReplacement = [&bright] (const phazite::ProjectAudioFile& missing, std::function<void (const juce::File&)> put)
    {
        CHECK (missing.capture);
        put (bright);
    };

    mouse.click (locate.getCentre());
    phazite::test::waitForAudioWork(); // the capture found copied into the project in the background
    view.refreshNow();
    REQUIRE (view.getNumAudioFiles() == 1);
    CHECK (view.describeAudioFile (0) == "Bright.nam: " + trackName);
    CHECK (phazite::getCaptureName (song, amp) == juce::String ("Bright"));
}

TEST_CASE ("The Project view lists an SFZ instrument after the audio files, a missing one with its Locate, which another SFZ file answers")
{
    Screen screen;
    REQUIRE (screen.registry.invoke ("project.save"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));
    auto& context = screen.session.getContext();
    auto& song = screen.getSong();
    const auto grand = phazite::test::writeGrand (screen.temp.folder.getChildFile ("Instruments"));
    const auto sampler = phazite::addInstrumentTrack (context, grand, {});
    REQUIRE (sampler.isValid());
    const auto trackName = phazite::getTrackName (song, phazite::getDeviceChannel (song, sampler));
    REQUIRE (phazite::test::runTimersUntil ( // loaded, its files let go of, so that its folder can move
        [&]
        {
            return phazite::getInstrumentInfo (phazite::makeDeviceHandle (song, sampler)).state == phazite::InstrumentInfo::State::loaded;
        }));

    auto& view = screen.showView();
    REQUIRE (view.getNumAudioFiles() == 1);
    CHECK (view.describeAudioFile (0) == "Grand.sfz, an instrument: " + trackName);
    CHECK (view.getLocatePosition (0).isEmpty());

    // Moved away: missing, with its Locate under the pointer; the SFZ file chosen is named where it is, on its sampler.
    const auto moved = screen.temp.folder.getChildFile ("Moved");
    REQUIRE (moved.createDirectory());
    REQUIRE (grand.getParentDirectory().moveFileTo (moved.getChildFile ("Grand")));
    view.refreshNow();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return view.describeAudioFile (0) == "Grand.sfz, an instrument, missing: " + trackName; }));

    auto& list = view.getAudioList();
    phazite::test::Mouse mouse (list);
    mouse.moveTo (list.getRowPosition (0, true).getCentre());
    const auto locate = view.getLocatePosition (0);
    REQUIRE_FALSE (locate.isEmpty());

    const auto found = moved.getChildFile ("Grand/Grand.sfz");
    view.chooseReplacement = [&found] (const phazite::ProjectAudioFile& missing, std::function<void (const juce::File&)> put)
    {
        CHECK (missing.instrument);
        put (found);
    };

    mouse.click (locate.getCentre());
    view.refreshNow();
    CHECK (song.getHistory().getUndoName() == juce::String ("Locate Instrument"));
    CHECK (phazite::makeDeviceHandle (song, sampler).getInstrumentFile() == found);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            view.refreshNow();
            return view.describeAudioFile (0) == "Grand.sfz, an instrument: " + trackName;
        }));
}

TEST_CASE ("The Project view asks the disk nothing on the message thread, and looks again only once something could have changed")
{
    // The audit of 2026-11-20: every five seconds while it showed, and after each edit, the view asked the disk on the message
    // thread whether each of the song's audio files was there, and started a fresh look for the unused files: on a network
    // share or a synced folder with hundreds of files, the window stalled every few seconds.
    Screen screen;
    REQUIRE (screen.registry.invoke ("project.save")); // a folder of its own, which the audio files are copied into
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));
    auto& song = screen.getSong();
    const auto track = screen.addTrack();
    const auto sounds = screen.temp.folder.getChildFile ("Sounds");

    for (int i = 0; i < 12; ++i)
    {
        const phazite::UndoStep step (song, "Add File");
        const auto sound = phazite::test::writeSound (sounds.getChildFile ("Hit " + juce::String (i + 1) + ".wav"), 0.1);
        REQUIRE (phazite::importFile (song, track, sound, phazite::BeatPosition::fromBeats (4.0 * i)).isValid());
    }

    REQUIRE (phazite::test::waitForVersionHistory (screen.session.getContext()));

    // What refuses a look for the unused files (a file's copy still being made in the background, a version being written)
    // is over before the view looks: a look refused is made at a later tick, once it can be (shouldLookAgain()), and the
    // ticks counted below would find it under way, as they did once in CI's linux-asan run.
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return phazite::canCleanUpAudio (screen.session.getContext()); }));
    auto& view = screen.showView();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return ! view.isLooking(); }));
    REQUIRE (view.getNumAudioFiles() == 12);
    const auto audio = song.getFile().getParentDirectory().getChildFile ("Audio");
    const auto queriesBefore = phazite::getProjectDiskQueriesOnMessageThread();

    // Phazite in front or not as the test says: the system's answer would change as other windows take the front.
    auto inFront = false;
    view.isInFront = [&inFront] { return inFront; };

    // What the song's history still finds in the background as the view shows (what changed since the last version, worked out
    // on its thread) makes it look once more as it comes: ticks until one finds nothing new, so that none of those counted
    // below is the one that hears of it, as one was once in CI's linux-debug run.
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&view]
        {
            if (! view.isLooking())
                view.tickNow();

            return ! view.isLooking();
        }));

    // Nothing changes: the ticks read the model again, and ask nothing of the disk.
    for (int i = 0; i < 25; ++i)
    {
        view.tickNow();
        CHECK_FALSE (view.isLooking());
    }

    // A file gone: the next look, as the song changes, finds it missing; held there, as a drive that doesn't answer, the view
    // goes on with the song meanwhile, showing what it knew.
    REQUIRE (audio.getChildFile ("Hit 3.wav").deleteFile());
    const auto going = std::make_shared<std::atomic<bool>> (false);
    const auto held = std::make_shared<std::atomic<int>> (0);
    const juce::ScopeGuard letGo { [going] { *going = true; } };
    view.getMissingCheck().setBeforeChecking (
        [going, held] (const juce::File&)
        {
            ++*held;
            const auto since = juce::Time::getMillisecondCounterHiRes();

            while (! going->load() && juce::Time::getMillisecondCounterHiRes() - since < phazite::test::hangTimeout)
                juce::Thread::sleep (1);
        });

    phazite::setTrackName (song, track, "Hits");
    phazite::test::dispatchPendingMessages();
    view.tickNow();
    REQUIRE (phazite::test::dispatchMessagesUntil ([held] { return held->load() > 0; }));
    CHECK (view.isLooking());
    CHECK (view.describeAudioFile (2) == "Hit 3.wav: Hits"); // the name changed; missing not known yet
    *going = true;
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return ! view.isLooking(); }));
    CHECK (view.describeAudioFile (2) == "Hit 3.wav, missing: Hits");

    // The next look, held again: still shown missing meanwhile, and after.
    *going = false;
    *held = 0;
    view.refreshNow();
    REQUIRE (phazite::test::dispatchMessagesUntil ([held] { return held->load() > 0; }));
    CHECK (view.describeAudioFile (2) == "Hit 3.wav, missing: Hits");
    *going = true;
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return ! view.isLooking(); }));
    CHECK (view.describeAudioFile (2) == "Hit 3.wav, missing: Hits");
    CHECK (view.describeAudioFile (3) == "Hit 4.wav: Hits");
    view.getMissingCheck().setBeforeChecking (nullptr);

    // Phazite coming to the front again (the user back from Explorer): a look.
    inFront = true;
    view.tickNow();
    CHECK (view.isLooking());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return ! view.isLooking(); }));
    view.isInFront = nullptr;

    // getProjectAudioFiles(), read at every tick, asked the disk nothing.
    CHECK (phazite::getProjectDiskQueriesOnMessageThread() == queriesBefore);
}

TEST_CASE ("A project opened while its versions are read shows its own count of unused files once they are read, with no edit")
{
    // The audit's review, 2026-11-20: Clean Up can't look while the versions are read, so the view kept the project before's
    // count, and nothing looked again until an edit or a trip to another program.
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("project.save"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));
    REQUIRE (phazite::test::waitForVersionHistory (context));
    phazite::test::writeSound (screen.getSong().getFile().getParentDirectory().getChildFile ("Audio/Old take.wav"), 0.5);
    auto& view = screen.showView();
    view.isInFront = [] { return false; };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getUnusedText().startsWith ("1 file"); }));

    // Another project, with two files nothing plays, opened while its versions' first read is held.
    juce::File other;

    {
        juce::String error;
        const auto made = phazite::Project::create (screen.temp.folder.getChildFile ("Others"), "Other", error);
        REQUIRE (made != nullptr);
        other = made->getFile();
        phazite::test::writeSound (made->getAudioFolder().getChildFile ("Take 1.wav"), 0.2);
        phazite::test::writeSound (made->getAudioFolder().getChildFile ("Take 2.wav"), 0.2);
    }

    struct FirstReadHeld
    {
        FirstReadHeld() { phazite::VersionHistory::holdFirstReadsForTests = true; }
        ~FirstReadHeld() { letGo(); }
        void letGo() { phazite::VersionHistory::holdFirstReadsForTests = false; }
    } held;

    screen.session.openProject (other);
    REQUIRE (phazite::test::dispatchMessagesUntil ([] { return phazite::VersionHistory::firstReadsHeldForTests.load() >= 1; }));
    view.tickNow();
    CHECK_FALSE (phazite::canCleanUpAudio (context));
    CHECK_FALSE (view.getCleanUpButton().isVisible()); // no count: not the project before's

    // Read: the view's ticks find its own, with no edit and no trip elsewhere.
    held.letGo();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&view]
        {
            view.tickNow();
            return view.getUnusedText().startsWith ("2 files");
        }));
    view.isInFront = nullptr;
}

TEST_CASE ("The Project view finds the unused audio in the background, reading each branch's song once until the versions change")
{
    // Known bug 129: every branch's song was read again on the message thread every few seconds and after each edit.
    Screen screen;
    auto& context = screen.session.getContext();
    auto& song = screen.getSong();
    REQUIRE (phazite::test::waitForVersionHistory (context));
    const auto main = phazite::getCurrentBranch (context)->id;
    REQUIRE (phazite::test::finished (context, [&]
                                      { return phazite::newBranch (context, {}, [] (std::function<void (bool)> then) { then (true); }); }));
    const auto track = screen.addTrack();
    REQUIRE (phazite::test::finished (
        context,
        [&] { return phazite::switchBranch (context, main, [] (std::function<void (bool)> then) { then (true); }); })); // a song left there
    phazite::test::writeSound (song.getFile().getParentDirectory().getChildFile ("Audio/Old take.wav"), 0.5);
    REQUIRE (phazite::test::waitForVersionHistory (context));

    const auto before = phazite::VersionStore::countSongsRead();
    auto& view = screen.showView();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getUnusedText().startsWith ("1 file"); }));
    const auto first = phazite::VersionStore::countSongsRead();
    CHECK (first.onMessageThread == before.onMessageThread);
    CHECK (first.all > before.all); // the song left on the other branch, read in the background

    // Read again, after edits and while time goes by: the branch's song isn't read again.
    for (int i = 0; i < 3; ++i)
    {
        phazite::setTrackName (song, track, "Track " + juce::String (i));
        phazite::test::dispatchPendingMessages();
        view.refreshNow();
    }

    phazite::test::writeSound (song.getFile().getParentDirectory().getChildFile ("Audio/Older take.wav"), 0.5);
    view.refreshNow();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getUnusedText().startsWith ("2 files"); }));
    const auto then = phazite::VersionStore::countSongsRead();
    CHECK (then.onMessageThread == before.onMessageThread);
    CHECK (then.all == first.all);
}

TEST_CASE ("The Project view lists the song's plug-ins on their tracks, and a click on one selects it and shows it")
{
    phazite::test::TestPlugin plugin; // the host knows it, before the songs that hold it

    {
        Screen screen;
        auto& song = screen.getSong();
        const auto track = screen.addTrack();
        phazite::DeviceID device;

        {
            const phazite::UndoStep step (song, "Add Device");
            device = phazite::test::TestPlugin::add (song, track);
        }

        auto& view = screen.showView();
        REQUIRE (view.getNumPlugins() == 1);
        CHECK (view.describePlugin (0) == "Test Effect: " + phazite::getTrackName (song, track));
        CHECK (view.getReloadPosition (0).isEmpty()); // it plays

        auto& list = view.getPluginList();
        phazite::test::Mouse mouse (list);
        mouse.click (list.getRowPosition (0, true).getCentre());
        phazite::test::dispatchPendingMessages();
        const auto selected = screen.session.getContext().getSongSelection().getDevices();
        REQUIRE (selected.size() == 1);
        CHECK (selected.front() == device);
    }
}

TEST_CASE ("MIDI learn the whole way: a control's MIDI Learn, a knob moved, the notice, the control turned, and the MIDI Links pane")
{
    Screen screen;
    auto& context = screen.session.getContext();
    auto& song = screen.getSong();
    const auto track = screen.addTrack();
    auto& audio = phazite::getAudioIO (phazite::test::getEngineContext());
    const auto send = [&audio] (int value)
    {
        audio.takeMidi (juce::MidiMessage::controllerEvent (1, 7, value));
        phazite::test::dispatchPendingMessages();
    };

    // The fader as a slider shows it, with its menu.
    juce::Slider fader;
    phazite::ui::ParameterAttachment attachment (fader);
    attachment.setParameter (phazite::getVolume (context, track));
    auto& view = screen.showView();
    CHECK (view.getNumLinks() == 0);
    CHECK (view.getEmptyLinksText() == "No MIDI links. Right-click a control and choose MIDI Learn.");

    // MIDI Learn: the notice says so, with Cancel, until a knob moves.
    REQUIRE (phazite::test::runMenuItem (attachment.getMenu(), { "MIDI Learn" }));
    auto& notices = screen.shell.getNotices();
    REQUIRE (notices.getNumNotices() == 1);
    CHECK (notices.getText (0) == "Move a knob or fader on your MIDI controller to link it to Volume.");
    REQUIRE (notices.getActionButton (0) != nullptr);
    CHECK (notices.getActionButton (0)->getButtonText() == "Cancel");
    CHECK (phazite::test::findMenuItem (attachment.getMenu(), { "Cancel MIDI Learn" }) != nullptr);

    send (100);
    REQUIRE (notices.getNumNotices() == 1);
    CHECK (notices.getText (0) == "CC 7 on channel 1 now turns Volume.");
    CHECK (phazite::test::findMenuItem (attachment.getMenu(), { "Remove MIDI Link (CC 7, Channel 1)" }) != nullptr);
    CHECK (phazite::test::findMenuItem (attachment.getMenu(), { "MIDI Learn" }) != nullptr);

    // The knob turns the fader, which the slider shows.
    send (0);
    CHECK (phazite::getVolume (context, track).getValue() == doctest::Approx (0.0f));
    attachment.update(); // as the display ticker has the control's owner update it
    CHECK (fader.getValue() == doctest::Approx (0.0));

    // The pane lists it; a click on its row selects its track, and its cross removes it.
    view.refreshNow();
    REQUIRE (view.getNumLinks() == 1);
    CHECK (view.describeLink (0) == "CC 7, Channel 1: " + phazite::getTrackName (song, track) + ": Mixer: Volume");
    auto& list = view.getLinkList();
    phazite::test::Mouse mouse (list);
    mouse.click (list.getRowPosition (0, true).withTrimmedRight (list.getRowPosition (0, true).getWidth() / 2).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (context.getSongSelection().getTracks() == std::vector { track });
    list.selectRow (0);
    const auto remove = view.getRemovePosition (0);
    REQUIRE_FALSE (remove.isEmpty());
    mouse.click (remove.getCentre());
    phazite::test::dispatchPendingMessages();
    view.tickNow(); // read again after the click
    CHECK (view.getNumLinks() == 0);
    CHECK (phazite::describeUndo (&song) == "Undo Remove MIDI Link");

    // The notice's Cancel ends learning, and the notice with it.
    REQUIRE (phazite::test::runMenuItem (attachment.getMenu(), { "MIDI Learn" }));
    auto* cancel = notices.getActionButton (notices.getNumNotices() - 1);
    REQUIRE (cancel != nullptr);
    screen.click (*cancel);
    CHECK_FALSE (phazite::isLearningMidi (context));
    CHECK (phazite::test::runTimersUntil (
        [&notices] { return notices.getNumNotices() == 0 || notices.getText (notices.getNumNotices() - 1).startsWith ("CC"); }));

    // A macro's knob and a device's have it too.
    const auto macro = phazite::addModulator (context, track, phazite::ModulatorType::macro);
    REQUIRE (macro.isValid());
    juce::Slider macroKnob;
    phazite::ui::ParameterAttachment macroAttachment (macroKnob);
    macroAttachment.setParameter (
        phazite::getModulatorParameter (context, macro, phazite::getModulatorParameters (context, macro).front().id));
    CHECK (phazite::test::findMenuItem (macroAttachment.getMenu(), { "MIDI Learn" }) != nullptr);

    phazite::DeviceID synth;

    {
        const phazite::UndoStep step (song, "Add Device");
        synth = phazite::test::setOwnInstrument (song, track, phazite::devices::Synth::typeID);
    }

    juce::Slider cutoffKnob;
    phazite::ui::ParameterAttachment cutoffAttachment (cutoffKnob);
    cutoffAttachment.setParameter (phazite::getDeviceHandle (context, synth).getParameter ("cutoff"));
    CHECK (phazite::test::findMenuItem (cutoffAttachment.getMenu(), { "MIDI Learn" }) != nullptr);
}

TEST_CASE ("A plug-in not installed here says so in its hover help, naming the scan by its command's own name")
{
    Screen screen;
    // As the window registers it, with its own name.
    screen.registry.add (
        { .id = "options.scanPlugins", .name = phazite::text::app::commands::options::scanPlugins::name, .perform = [] {} });
    auto& song = screen.getSong();
    const auto track = screen.addTrack();

    {
        const phazite::UndoStep step (song, "Add Device");
        phazite::test::TestPlugin::add (song, track); // no stand-in alive: the host doesn't know it
    }

    auto& view = screen.showView();
    REQUIRE (view.getNumPlugins() == 1);
    auto* rows = view.getPluginList().getListBoxModel();
    REQUIRE (rows != nullptr);
    CHECK (rows->getTooltipForRow (0)
           == "Test Effect by Phazite Tests (Test), on " + phazite::getTrackName (song, track)
                  + ": not installed here, or not found yet. Scan for Plug-ins, in the gear's menu, looks again");
}
