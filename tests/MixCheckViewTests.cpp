// SPDX-License-Identifier: AGPL-3.0-or-later
// The Mix Check view (src/ui/mixer/MixCheckView.h): Check Mix's results, a row for each problem with Show Me and Dismiss,
// what it says of a clean song, a song changed since and problems dismissed, the target of loudness kept in the settings;
// and in the whole window, shown by its icon and by a check begun.
#include "AppScreen.h"
#include "EnginePlayback.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/stereo/Stereo.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/SongRange.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "player/mixer/MixCheckModel.h"
#include "player/transport/RecordingModel.h"
#include "player/transport/internal/Recording.h"
#include "services/Settings.h"
#include "ui/input/CommandBridge.h"
#include "ui/mixer/MixCheckView.h"
#include "ui/shell/ActivityBar.h"
#include "ui/shell/PanelLayout.h"

#include <memory>

using phazite::MixTarget;
using phazite::ui::LeftView;
using phazite::ui::MixCheckView;

namespace
{
// A song at 120 BPM of four bars: a bass and a lead, clean together; its view in a window as narrow as the left panel.
struct Screen
{
    explicit Screen (const char* target = "none")
    {
        settings.set (phazite::Settings::mixCheckTarget, target);
        song.rename (bass, "Bass");
        addTone (bass, "Bass", 70.0, 0.2f);
        addTone (song.addTrack ("Lead"), "Lead", 440.0, 0.1f);
        view = std::make_unique<MixCheckView> (commands, song.context, settings);
        window = std::make_unique<phazite::test::TestWindow> (*view, 280, 700);
    }

    void addTone (phazite::TrackID track, const juce::String& name, double frequency, float amplitude)
    {
        const auto file = song.getSoundsFolder().getChildFile (name + ".wav");
        phazite::test::writeSound (file, 8.0, frequency, amplitude);
        REQUIRE (song.addAudioClip (track, file, 0.0).isValid());
        song.waitForClipRenders();
    }

    // The bass's left side upside down, which makes it wide: one problem.
    void makeBassWide()
    {
        song.setParameter (song.addEffect (bass, phazite::devices::Stereo::typeID), "invertLeft", 1.0f);
        phazite::test::dispatchPendingMessages();
    }

    void click (juce::Button& button)
    {
        REQUIRE (button.isEnabled());
        button.triggerClick();
        phazite::test::dispatchPendingMessages();
    }

    // Check Mix by its button, waited for.
    void check()
    {
        click (view->getCheckButton());
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [this] { return phazite::getMixCheckStatus (song.context).stage == phazite::MixCheckStatus::Stage::checked; }));
        phazite::test::dispatchPendingMessages();
    }

    phazite::test::TestSong song;
    const phazite::TrackID bass = song.firstTrack;
    phazite::Settings settings;
    phazite::ui::CommandBridge commands { song.commands };
    std::unique_ptr<MixCheckView> view;
    std::unique_ptr<phazite::test::TestWindow> window;
};
} // namespace

TEST_CASE ("The Mix Check view says what it is for before a check, and that a clean song has no likely problems after one")
{
    Screen screen;
    CHECK (screen.view->getMessage().isNotEmpty());
    CHECK (screen.view->getNumRows() == 0);
    CHECK (screen.view->getFigures().isEmpty());

    screen.check();
    CHECK (screen.view->getMessage() == juce::String ("No likely problems found."));
    CHECK (screen.view->getNumRows() == 0);
    CHECK (screen.view->getFigures().contains ("LUFS"));
    CHECK (screen.view->getFigures().contains ("dBTP"));
    CHECK (screen.view->getNote().isEmpty());
}

TEST_CASE ("Each problem is a row with its tracks, its bars and why, and Show Me goes to it")
{
    Screen screen;
    screen.makeBassWide();
    screen.check();
    REQUIRE (screen.view->getNumRows() == 1);
    const auto lines = juce::StringArray::fromLines (screen.view->getRowText (0));
    REQUIRE (lines.size() == 3);
    CHECK (lines[0] == juce::String ("Wide bass"));
    CHECK (lines[1] == juce::String ("Bass: Bars 1 to 4"));
    CHECK (lines[2].isNotEmpty());
    CHECK (screen.view->getMessage().isEmpty());

    // Whole in the narrow panel.
    auto& showButton = screen.view->getShowButton (0);
    CHECK (showButton.getRight() < screen.view->getDismissButton (0).getX());
    CHECK (screen.view->getDismissButton (0).getRight() <= showButton.getParentComponent()->getWidth());
    CHECK (showButton.getTitle().contains ("Wide bass"));

    auto timesShown = 0;
    screen.view->onShown = [&timesShown] { ++timesShown; };
    screen.click (showButton);
    CHECK (timesShown == 1);
    CHECK (screen.song.context.getSongRange().getRange()
           == phazite::BeatRange (phazite::BeatPosition::fromBeats (0.0), phazite::BeatPosition::fromBeats (16.0)));
}

TEST_CASE ("Dismiss takes a problem off the list, which says how many are and brings them back")
{
    Screen screen;
    screen.makeBassWide();
    screen.check();
    REQUIRE (screen.view->getNumRows() == 1);
    CHECK_FALSE (screen.view->getBringBackButton().isVisible());

    screen.click (screen.view->getDismissButton (0));
    CHECK (screen.view->getNumRows() == 0);
    CHECK (screen.view->getMessage() == juce::String ("No other problems found."));
    REQUIRE (screen.view->getBringBackButton().isVisible());

    screen.click (screen.view->getBringBackButton());
    CHECK (screen.view->getNumRows() == 1);
    CHECK_FALSE (screen.view->getBringBackButton().isVisible());
}

TEST_CASE ("The keys stay at a problem's button as one above it is dismissed")
{
    Screen screen ("loud"); // far too quiet for that, so two problems
    screen.makeBassWide();
    screen.check();
    REQUIRE (screen.view->getNumRows() == 2);
    const auto text = screen.view->getRowText (1);
    screen.view->getShowButton (1).grabKeyboardFocus();
    REQUIRE (screen.view->getShowButton (1).hasKeyboardFocus (true));

    screen.click (screen.view->getDismissButton (0));
    REQUIRE (screen.view->getNumRows() == 1);
    CHECK (screen.view->getRowText (0) == text);
    CHECK (screen.view->getShowButton (0).hasKeyboardFocus (true));
}

TEST_CASE ("While a take is recorded, Show Me is greyed and says why")
{
    Screen screen;
    screen.makeBassWide();
    screen.check();
    REQUIRE (screen.view->getNumRows() == 1);
    CHECK (screen.view->getShowButton (0).isEnabled());

    auto& context = screen.song.context;
    auto& song = *findSong (context);
    const auto vocals = screen.song.addTrack ("Vocals");

    {
        phazite::test::EnginePlayback playback (phazite::test::EnginePlayback::Input::loopback);
        phazite::setTrackInput (context, vocals, "1");
        phazite::setInputMonitoring (context, vocals, phazite::InputMonitoring::never);
        phazite::setArmed (context, vocals, true);
        phazite::startRecording (song);
        REQUIRE (phazite::isRecording (context));
        screen.view->tickNow();
        CHECK_FALSE (screen.view->getShowButton (0).isEnabled());
        CHECK (screen.view->getShowButton (0).getTooltip().isNotEmpty());
        CHECK (screen.view->getShowButton (0).getTooltip() == phazite::getWhyNotCheckMix (context));
        phazite::stopRecording (song);
    }

    screen.view->tickNow();
    CHECK (screen.view->getShowButton (0).isEnabled());
}

TEST_CASE ("A fader turned after a check shows that the song has changed since, and turned back that it hasn't")
{
    Screen screen;
    screen.song.setVolume (screen.bass, -1.0f);
    screen.check();
    CHECK (screen.view->isTicking());

    screen.song.setVolume (screen.bass, -6.0f); // a value set by hand, which tells no one: the view's timer looks
    screen.view->tickNow();
    CHECK (screen.view->getNote().isNotEmpty());

    screen.song.setVolume (screen.bass, -1.0f);
    screen.view->tickNow();
    CHECK (screen.view->getNote().isEmpty());

    // Out of sight it looks at nothing.
    screen.view->setVisible (false);
    CHECK_FALSE (screen.view->isTicking());
}

TEST_CASE ("The target of loudness is kept in the settings, and the results are held against another at once")
{
    Screen screen ("loud");
    CHECK (phazite::getMixTarget (screen.song.context) == MixTarget::loud);
    screen.check();
    REQUIRE (screen.view->getNumRows() == 1); // far too quiet for that

    // The last of its choices is none.
    auto& box = screen.view->getTargetBox();
    box.setSelectedItemIndex (box.getNumItems() - 1, juce::sendNotificationSync);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.settings.get (phazite::Settings::mixCheckTarget) == "none");
    CHECK (phazite::getMixTarget (screen.song.context) == MixTarget::none);
    CHECK (screen.view->getNumRows() == 0);
}

TEST_CASE ("The Mix Check view opens by its icon, and as a check begins, whatever the left panel showed")
{
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shell.getPanelLayout().leftView == LeftView::browser);

    auto& view = screen.showView<MixCheckView> ("view.mixCheck");
    CHECK (screen.shell.getPanelLayout().leftView == LeftView::mixCheck);
    CHECK (screen.shell.getActivityBar().isMarked (LeftView::mixCheck));

    // Nothing in the song: nothing to check, and the button says why.
    CHECK_FALSE (view.getCheckButton().isEnabled());
    CHECK (view.getCheckButton().getTooltip().isNotEmpty());

    REQUIRE (screen.registry.invoke ("track.add"));
    const auto sound = phazite::test::writeSound (screen.temp.folder.getChildFile ("Tone.wav"), 2.0);
    const auto track = phazite::getTrackIDs (*findSong (screen.session.getContext())).front();
    REQUIRE_FALSE (
        phazite::importFiles (screen.session.getContext(), juce::StringArray (sound.getFullPathName()), track, phazite::BeatPosition())
            .empty());
    phazite::test::waitForAudioWork();
    REQUIRE (screen.registry.invoke ("view.browser"));
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (view.isShowing());

    REQUIRE (screen.registry.invoke ("mix.check"));
    CHECK (view.isShowing());
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&screen] { return phazite::getMixCheckStatus (screen.session.getContext()).stage == phazite::MixCheckStatus::Stage::checked; }));
}
