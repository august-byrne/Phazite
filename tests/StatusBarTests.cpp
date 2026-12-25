// SPDX-License-Identifier: AGPL-3.0-or-later
// The strip along the bottom of the window (src/ui/shell/StatusBar.h), in the window's content as the app builds it: whether
// the project is saved, what is selected, where MIDI goes, the hints, how many plug-ins still load, how far clips being
// stretched have come, the delay compensation, the audio output and the CPU, each item doing what it is about when clicked.
#include "AppScreen.h"
#include "EnginePlayback.h"
#include "GoldenFiles.h"
#include "HostedDevice.h"
#include "SandboxedPlugins.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestDevices.h"
#include "TestEngine.h"
#include "host/TestPlugins.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/mixer/MixerModel.h"
#include "model/notes/internal/Notes.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TransportModel.h"
#include "player/engine/internal/EngineContext.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/plugins/internal/PluginInstances.h"
#include "ui/shell/StatusBar.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"

namespace
{
using Screen = phazite::test::AppScreen;
using SaveState = phazite::ui::StatusBar::SaveState;
} // namespace

TEST_CASE ("The status bar says whether the project is saved, and a click on that saves it")
{
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    phazite::test::dispatchPendingMessages();
    auto& status = screen.shell.getStatusBar();

    // What the main window tells it, as the project changes.
    status.showSaveState (SaveState::none);
    CHECK (status.getSaveText().isEmpty());
    status.showSaveState (SaveState::saved);
    CHECK (status.getSaveText() == juce::String ("Saved"));

    // With how long ago its changes were autosaved, if they were, in whole minutes.
    const auto now = juce::Time::getCurrentTime();
    status.showSaveState (SaveState::unsaved);
    CHECK (status.getSaveText() == juce::String ("Unsaved changes"));
    status.showSaveState (SaveState::unsaved, now);
    CHECK (status.getSaveText() == juce::String::fromUTF8 ("Unsaved changes \xc2\xb7 autosaved just now"));
    status.showSaveState (SaveState::unsaved, now - juce::RelativeTime::minutes (3));
    CHECK (status.getSaveText() == juce::String::fromUTF8 ("Unsaved changes \xc2\xb7 autosaved 3 min ago"));
    status.showSaveState (SaveState::neverSaved, now - juce::RelativeTime::hours (2));
    CHECK (status.getSaveText() == juce::String::fromUTF8 ("Not saved yet \xc2\xb7 autosaved over an hour ago"));
    status.showSaveState (SaveState::neverSaved);
    CHECK (status.getSaveText() == juce::String ("Not saved yet"));
    REQUIRE (screen.session.isUntitled());

    auto* item = phazite::test::findComponentWithTitle (status, "Not saved yet");
    REQUIRE (item != nullptr);
    phazite::test::Mouse mouse (*item);
    mouse.click (item->getLocalBounds().getCentre());
    CHECK (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); })); // as the dialog suggests

    // The hints in the middle, between the items.
    auto& hints = status.getHintBar();
    CHECK (hints.getX() >= item->getRight());
    phazite::test::checkChildrenApart (status);
}

TEST_CASE ("The status bar shows the audio output's sample rate and delay, Bluetooth's in the warning colour, and the CPU")
{
    Screen screen;
    auto& status = screen.shell.getStatusBar();
    CHECK (status.getAudioText() == juce::String ("No audio output")); // the tests open no audio device

    phazite::EngineContext::AudioOutput output;
    output.isOpen = true;
    output.type = "Windows Audio";
    output.name = "Speakers";
    output.sampleRate = 48000.0;
    output.bufferSamples = 480;
    output.bufferSeconds = 0.01;
    output.latencySeconds = 0.02;
    output.isBluetooth = true;
    status.showAudioOutput (output);
    CHECK (status.getAudioText() == juce::String::fromUTF8 ("48 kHz \xc2\xb7 20 ms \xc2\xb7 Bluetooth"));

    output.sampleRate = 44100.0;
    output.isBluetooth = false;
    status.showAudioOutput (output);
    CHECK (status.getAudioText() == juce::String::fromUTF8 ("44.1 kHz \xc2\xb7 20 ms"));
    CHECK (status.getCpuText().startsWith ("CPU "));
    phazite::test::checkChildrenApart (status);
}

TEST_CASE ("The CPU's tooltip names the tracks that take the most of it, while the song plays")
{
    using phazite::test::TestBusy;
    Screen screen;
    screen.session.openAtStartup();
    REQUIRE (screen.registry.invoke ("track.add"));
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *findSong (context);
    const auto track = phazite::getAllPlaylistTracks (context).front();
    phazite::setTrackName (song, track, "Pad");
    phazite::test::addTestDevice (song, track, TestBusy::typeID);
    auto& status = screen.shell.getStatusBar();
    auto* item = phazite::test::findComponentWithTitle (status, status.getCpuText());
    REQUIRE (item != nullptr);
    const auto tooltip = [item] { return dynamic_cast<juce::TooltipClient&> (*item).getTooltip(); };

    const phazite::test::HeldClock clock;
    phazite::test::EnginePlayback playback;
    playback.play (1.5);
    const auto said = tooltip();
    CHECK (said.contains ("the most now: Pad 20%"));

    // It holds still while it is read, as a tooltip that changed at every look would never show; and then says what is now.
    phazite::setTrackName (song, track, "Strings");
    CHECK (tooltip() == said);
    CHECK (phazite::test::runTimersUntil ([&] { return tooltip().contains ("Strings"); }));
}

TEST_CASE ("The status bar says what is selected, and where what is played on a keyboard goes")
{
    Screen screen;
    screen.session.openAtStartup();
    REQUIRE (screen.registry.invoke ("help.example.exodus")); // tracks with clips, as Help > Example Songs opens it
    phazite::test::dispatchPendingMessages();
    phazite::test::dispatchPendingMessages();
    auto& status = screen.shell.getStatusBar();
    auto& context = screen.session.getContext();
    auto& selection = context.getSongSelection();
    const auto tracks = phazite::getAllPlaylistTracks (context);
    REQUIRE (tracks.size() >= 2);

    // Nothing selected: nothing said.
    selection.clear();
    context.getSongRange().clear();
    phazite::test::dispatchPendingMessages();
    CHECK (status.getSelectionText().isEmpty());

    // A track by its name; two, counted.
    selection.selectOnly (tracks[0]);
    phazite::test::dispatchPendingMessages();
    const auto first = phazite::getChannel (context, tracks[0]);
    REQUIRE (first.has_value());
    CHECK (status.getSelectionText() == first->name);
    selection.add (tracks[1]);
    phazite::test::dispatchPendingMessages();
    CHECK (status.getSelectionText() == juce::String ("2 tracks"));

    // Clips, counted; a time range, by its bars (from 1, as the bar numbers show them).
    std::vector<phazite::ClipID> clips;

    for (const auto track : tracks)
        for (const auto& clip : phazite::getClips (context, track))
            clips.push_back (clip.id);

    REQUIRE (clips.size() >= 2);
    selection.selectOnly (clips[0]);
    selection.add (clips[1]);
    phazite::test::dispatchPendingMessages();
    CHECK (status.getSelectionText() == juce::String ("2 clips"));
    context.getSongRange().set ({ phazite::BeatPosition::fromBeats (4.0), phazite::BeatPosition::fromBeats (16.0) }, { tracks[0] });
    phazite::test::dispatchPendingMessages();
    CHECK (status.getSelectionText() == juce::String ("Bars 2 to 4"));
    context.getSongRange().clear();
    phazite::test::dispatchPendingMessages();

    // Where MIDI goes: the track live MIDI plays, by its name, or no track (as before Phazite has found the MIDI inputs,
    // which on a computer without them, as in CI, it may not have yet).
    status.refreshNow();
    const auto arrow = juce::String::fromUTF8 ("MIDI \xe2\x86\x92 ");

    if (const auto live = phazite::getLiveMidiTrack (context); live.isValid())
    {
        const auto liveChannel = phazite::getChannel (context, live);
        REQUIRE (liveChannel.has_value());
        CHECK (status.getMidiText() == arrow + liveChannel->name);
    }
    else
    {
        CHECK (status.getMidiText() == arrow + "no track");
    }

    phazite::test::checkChildrenApart (status);

    // In a narrow window the hints keep their room: what is selected goes first, and nothing overlaps.
    screen.shell.setSize (700, screen.shell.getHeight());
    CHECK (status.getHintBar().getWidth() >= phazite::ui::Shell::statusHintsMinimumWidth);
    phazite::test::checkChildrenApart (status);
}

TEST_CASE ("The hint bar says what a command made that its name doesn't: Duplicate's copies that didn't fit")
{
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto* song = phazite::findSong (context);
    REQUIRE (song != nullptr);

    // A clip from beat 0 to 4 that the next keeps from growing, with notes from beat 2 to its end: their copies, from beat 4,
    // don't fit.
    const auto track = phazite::addTrackAtEnd (*song, false, nullptr);
    REQUIRE (track.isValid());
    const auto clip = phazite::insertMidiClip (*song, track, { phazite::test::at (0.0), phazite::test::at (4.0) }, nullptr);
    REQUIRE (phazite::insertMidiClip (*song, track, { phazite::test::at (4.0), phazite::test::at (8.0) }, nullptr).isValid());
    phazite::addNote (*song, clip, 60, phazite::test::at (2.0), phazite::test::lasting (0.5), 100);
    phazite::addNote (*song, clip, 62, phazite::test::at (3.0), phazite::test::lasting (1.0), 100);
    auto& selection = context.getSongSelection();
    selection.setNoteClips ({ clip });
    selection.selectNotes (phazite::getRefs (phazite::getClipNotes (*song, clip)));
    phazite::test::dispatchPendingMessages();

    auto& hints = screen.shell.getStatusBar().getHintBar();
    REQUIRE (screen.registry.invoke ("edit.duplicate"));
    CHECK (hints.getHint().startsWith ("2 notes of 2 weren't made"));
    CHECK (phazite::getClipNotes (*song, clip).size() == 2);

    // A command that made all it says says nothing more, and the outcome stays for a while, whatever else is under the
    // pointer.
    REQUIRE (screen.registry.invoke ("edit.selectAll"));
    CHECK (hints.getHint().startsWith ("2 notes of 2 weren't made"));
}

TEST_CASE ("The status bar shows the song's delay compensation, while it has some")
{
    // Played through a device, as the app has it: devices know their latency once playback has prepared them.
    phazite::test::HostedDevice device;
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& status = screen.shell.getStatusBar();
    auto& context = screen.session.getContext();
    phazite::getPlaybackHost (phazite::test::getEngineContext()).setLowLatency (false);

    // A limiter on the master looks ahead.
    phazite::DeviceType limiter;

    for (const auto& type : phazite::getDeviceTypes (context))
        if (type.identity.identifier == juce::String ("phaziteLimiter"))
            limiter = type;

    phazite::addEffect (context, {}, limiter);
    phazite::test::dispatchPendingMessages(); // the song handed to the engine for its next block
    device.process (20);
    status.refreshNow();
    CHECK (status.getDelayText().startsWith ("Delay comp. "));
    CHECK (status.getDelayText().endsWith (" ms"));

    // Low latency turns it off.
    phazite::getPlaybackHost (phazite::test::getEngineContext()).setLowLatency (true);
    status.refreshNow();
    CHECK (status.getDelayText().isEmpty());
    phazite::getPlaybackHost (phazite::test::getEngineContext()).setLowLatency (false);
}

TEST_CASE ("Low Latency is a switch beside the CPU, washed in blue in a blue edge while it is on, which a click turns on and off")
{
    // The owner, 2026-11-19, of the transport bar: "the elements that live here might also need a sanity check". Low Latency is a
    // state of the audio engine that is set once and left, as Logic keeps it out of its default control bar: it moved here.
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& status = screen.shell.getStatusBar();
    auto& host = phazite::getPlaybackHost (phazite::test::getEngineContext());
    host.setLowLatency (false);
    const juce::ScopeGuard off { [&host] { host.setLowLatency (false); } }; // the tests' engine is every test's
    status.refreshNow();

    auto& lowLatency = status.getLowLatencySwitch();
    CHECK (lowLatency.isShowing());
    CHECK_FALSE (lowLatency.getToggleState());
    CHECK (lowLatency.getTitle() == juce::String ("Low latency: off"));
    CHECK (lowLatency.getTooltip().contains ("Click to turn it on"));

    // Beside the CPU, at the bar's right end.
    auto* cpu = phazite::test::findComponentWithTitle (status, status.getCpuText());
    REQUIRE (cpu != nullptr);
    CHECK (lowLatency.getRight() == cpu->getX());

    // A click turns it on, as its command does; meanwhile its pill edged in the switch's blue, as a switch that is on is
    // (isDrawnAsSwitch()). Another turns it off.
    const auto litAt = [&lowLatency]
    {
        const auto image = lowLatency.createComponentSnapshot (lowLatency.getLocalBounds());
        const auto pillLeft = phazite::ui::Space::xs / 2;
        return image.getPixelAt (pillLeft, lowLatency.getHeight() / 2) == phazite::ui::getPalette (lowLatency).switchedOnEdge;
    };

    CHECK_FALSE (litAt());
    phazite::test::Mouse mouse (lowLatency);
    mouse.click (lowLatency.getLocalBounds().getCentre());
    CHECK (phazite::test::getEngineContext().isLowLatency());
    CHECK (lowLatency.getToggleState());
    CHECK (lowLatency.getTitle() == juce::String ("Low latency: on"));
    mouse.moveTo ({ -10, -10 }); // not lit by the pointer's wash
    CHECK (litAt());

    mouse.pause();
    mouse.click (lowLatency.getLocalBounds().getCentre());
    CHECK_FALSE (phazite::test::getEngineContext().isLowLatency());
    CHECK_FALSE (lowLatency.getToggleState());
}

TEST_CASE ("While clips are stretched in the background after a tempo change, the status bar shows how far, as a bar")
{
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    phazite::test::dispatchPendingMessages();
    auto& status = screen.shell.getStatusBar();
    auto& context = screen.session.getContext();
    status.refreshNow();
    CHECK (status.getRenderText().isEmpty());

    // A loop long enough to take a while, at its own tempo, then the song a little slower.
    const auto track = phazite::addTrackAtEnd (context, false);
    REQUIRE (! phazite::importFiles (context,
                                     { phazite::test::writeClicks (screen.temp.folder.getChildFile ("Loop"), 64, 120.0).getFullPathName() },
                                     track, phazite::BeatPosition::fromBeats (64.0))
                   .empty());
    phazite::getTempoHandle (context).setValue (100.0);

    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&status]
        {
            status.refreshNow();
            return status.getRenderText().isNotEmpty();
        }));
    CHECK (status.getRenderText().startsWith ("Stretching "));
    CHECK (status.getRenderProgress() >= 0.0);
    CHECK (status.getRenderProgress() <= 1.0);
    phazite::test::checkChildrenApart (status);

    // Once it is made, the bar goes.
    CHECK (phazite::test::dispatchMessagesUntil (
        [&status]
        {
            status.refreshNow();
            return status.getRenderText().isEmpty();
        }));
}

TEST_CASE ("While the project's plug-ins load, the status bar says how many, and drops that after what is selected")
{
    // Two slow stand-ins, held back as they are made (host/TestPlugins.h: the slow gate), in a project opened as the app
    // opens one: they load in the background, the song silent where they are meanwhile.
    phazite::test::SandboxedPlugins sandboxed;
    Screen screen;
    juce::File file;

    {
        juce::String error;
        auto made = phazite::Project::create (screen.temp.folder, "Slow", error);
        REQUIRE (made != nullptr);
        auto& song = made->getSong();
        const auto track = phazite::getTrackIDs (song).front();

        for (const auto kind : { phazite::test::TestPlugins::Kind::slow, phazite::test::TestPlugins::Kind::slowToo })
            phazite::test::addPluginDevice (song, track, phazite::test::TestPlugins::getDescription (kind));

        REQUIRE (made->save().wasOk());
        file = made->getFile();
    }

    const auto gate = phazite::test::TestPlugins::getSlowGate();
    REQUIRE (gate.create());
    const juce::ScopeGuard opened { [&gate] { gate.deleteFile(); } };
    screen.session.openProject (file);
    auto* song = phazite::findSong (screen.session.getContext());
    REQUIRE (song != nullptr);
    REQUIRE (phazite::test::dispatchMessagesUntil ([song] { return phazite::getPluginsLoading (*song).size() == 2; }));

    auto& status = screen.shell.getStatusBar();
    status.refreshNow();
    CHECK (status.getPluginsLoadingText() == juce::String ("Loading 2 plug-ins"));
    auto* item = phazite::test::findComponentWithTitle (status, "Loading 2 plug-ins");
    REQUIRE (item != nullptr);
    auto* button = dynamic_cast<juce::Button*> (item);
    REQUIRE (button != nullptr);
    CHECK (button->getTooltip()
           == juce::String ("This project's plug-ins are still loading. Each plays once it has loaded, and is silent meanwhile."));
    CHECK (button->onClick == nullptr); // a click does nothing
    phazite::test::checkChildrenApart (status);

    // In a narrow window it goes after what is selected, the hints keeping their room.
    auto& context = screen.session.getContext();
    context.getSongSelection().selectOnly (phazite::getTrackIDs (*song).front());
    phazite::test::dispatchPendingMessages();
    REQUIRE (status.getSelectionText().isNotEmpty());
    auto* selected = phazite::test::findComponentWithTitle (status, status.getSelectionText());
    REQUIRE (selected != nullptr);
    auto shownAlone = false, gone = false;

    for (int width = 1600; width >= 300; width -= 10)
    {
        screen.shell.setSize (width, screen.shell.getHeight());
        const auto loadingShown = ! item->getBounds().isEmpty(), selectionShown = ! selected->getBounds().isEmpty();
        CAPTURE (width);
        CHECK ((loadingShown || ! selectionShown));

        if (loadingShown) // it goes before the hints give up their room (narrower still, the items that always show take it)
            CHECK (status.getHintBar().getWidth() >= phazite::ui::Shell::statusHintsMinimumWidth);

        shownAlone = shownAlone || (loadingShown && ! selectionShown);
        gone = gone || ! loadingShown;
        phazite::test::checkChildrenApart (status);
    }

    CHECK (shownAlone);
    CHECK (gone);
    screen.shell.setSize (1600, screen.shell.getHeight());

    // Once they are in, it goes.
    gate.deleteFile();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&status]
        {
            status.refreshNow();
            return status.getPluginsLoadingText().isEmpty();
        }));
    CHECK_FALSE (item->isVisible());
}
