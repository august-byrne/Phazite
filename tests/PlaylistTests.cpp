// SPDX-License-Identifier: AGPL-3.0-or-later
// The playlist, driven with the mouse and the keys as the user would.
#include "AppScreen.h"
#include "EnginePlayback.h"
#include "GoldenFiles.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "UiTestHelpers.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/Outlines.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/TimelineModel.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/ClipRenders.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Outlines.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Selection.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/TrackColours.h"
#include "model/base/internal/Schema.h"
#include "model/chords/ChordModel.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DrumKit.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/NotesModel.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TempoModel.h"
#include "model/transport/TransportModel.h"
#include "model/transport/internal/LiveTrack.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Metronome.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/project/internal/Mp3Writer.h"
#include "player/transport/PlaybackModel.h"
#include "player/transport/RecordingModel.h"
#include "player/transport/internal/Playback.h"
#include "player/transport/internal/Recording.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/components/ArmButton.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/InputMeter.h"
#include "ui/components/TrackSwitch.h"
#include "ui/input/KeyDispatcher.h"
#include "ui/playlist/ClipComponent.h"
#include "ui/playlist/ClipWaveform.h"
#include "ui/playlist/Playlist.h"
#include "ui/playlist/TrackHeader.h"
#include "ui/playlist/TrackHeights.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <set>
#include <utility>

namespace
{
phazite::BeatPosition beats (double b)
{
    return phazite::BeatPosition::fromBeats (b);
}

// A playlist in a window, with three tracks and the commands and keys the app gives it. The mouse uses the tools
// in its lanes.
struct PlaylistScreen
{
    explicit PlaylistScreen (phazite::ui::ClipWaveformMaker* maker = nullptr)
        : playlist (commands, context, maker) // the audio clips' waveforms, if any
    {
        tracks = phazite::ensureTracks (*song, 3);
        song->getHistory().clear();

        phazite::addTrackCommands (registry, selection); // Collapse All's
        phazite::ui::addTimelineCommands (registry, [this] { return &playlist; });
        playlist.addCommands (registry);
        setSong (context, song.get());
        window.addKeyListener (&shortcutKeys); // as the main window does
        phazite::test::dispatchPendingMessages();

        lanes = phazite::test::findComponentWithTitle (playlist, "Tracks");
        REQUIRE (lanes != nullptr);
        REQUIRE (dynamic_cast<phazite::ui::TimelinePartWindow*> (lanes->getParentComponent()) != nullptr);
    }

    // Where the lanes show, in the playlist: the window they show through, which they are a pixel wider than
    // (TimelineEditor::addTimelinePart()). At rest, their own x 0 is its left.
    juce::Rectangle<int> lanesArea() const { return lanes->getParentComponent()->getBounds(); }

    ~PlaylistScreen()
    {
        window.removeKeyListener (&shortcutKeys);
        setSong (context, nullptr);
    }

    // How tall a track shows, through the model's row of it.
    int heightOf (int track) const
    {
        return phazite::ui::getTrackHeight (phazite::getTrackRow (context, tracks[(size_t) track]).value_or (phazite::TrackRow()));
    }

    // Where a beat is on a track's row, in the lanes (the middle of the row).
    juce::Point<int> at (double beat, int track) const
    {
        auto y = 0;

        for (int i = 0; i < track; ++i)
            y += heightOf (i);

        return { juce::roundToInt (playlist.getView().beatToX (beats (beat))), y + heightOf (track) / 2 };
    }

    phazite::Song& getSong() const { return *song; }

    double startOf (phazite::ClipID clip) const { return phazite::getClipRange (getSong(), clip).getStart().inBeats(); }

    std::vector<double> getClipStarts (int track) const
    {
        std::vector<double> starts;

        for (const auto clip : phazite::getClips (getSong(), tracks[(size_t) track]))
            starts.push_back (startOf (clip));

        std::sort (starts.begin(), starts.end());
        return starts;
    }

    phazite::ClipID addClip (int track, double start, double length)
    {
        const auto clip = phazite::insertMidiClip (getSong(), tracks[(size_t) track], { beats (start), beats (start + length) }, nullptr);
        REQUIRE (clip.isValid());
        return clip;
    }

    // Where a clip shows, in the lanes; nothing while it has no component (out of view).
    juce::Rectangle<int> boundsOf (phazite::ClipID clip)
    {
        for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (playlist))
            if (component->getClip() == clip)
                return lanes->getLocalArea (component, component->getLocalBounds());

        return {};
    }

    phazite::Song::Ptr song = phazite::createSong(); // 120 BPM, 4/4
    std::vector<phazite::TrackID> tracks;
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    phazite::Selection& selection = getSelection (context);
    phazite::RangeSelection& range = getRangeSelection (context);
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry }; // with the default keymap
    phazite::ui::KeyDispatcher shortcutKeys { commands, phazite::ui::getUsLayout() };
    phazite::ui::Playlist playlist;
    phazite::test::TestWindow window { playlist, 1000, 600 };
    juce::Component* lanes = nullptr;
};

const juce::KeyPress keyB ('b', 0, 'b'); // the Paint tool's key
} // namespace

TEST_CASE ("The Paint tool goes on painting while its key repeats")
{
    // A held key repeats. Choosing the tool again used to end the drag after a copy or two.
    PlaylistScreen screen;
    screen.selection.selectOnly (screen.addClip (0, 0.0, 4.0)); // the clip the Paint tool places copies of
    phazite::test::dispatchPendingMessages();

    screen.window.pressKey (keyB);
    phazite::test::Mouse mouse (*screen.lanes);
    mouse.press (screen.at (8.1, 0)); // the first copy starts at the grid line before

    for (auto beat = 9.0; beat <= 25.0; beat += 1.0)
    {
        mouse.dragTo (screen.at (beat, 0));
        screen.window.pressKey (keyB);
    }

    mouse.release();

    // The original, and copies end to end from beat 8.
    const auto starts = screen.getClipStarts (0);
    REQUIRE (starts.size() == 6);

    for (size_t i = 1; i < starts.size(); ++i)
        CHECK (starts[i] == doctest::Approx (4.0 + 4.0 * (double) i));
}

TEST_CASE ("A tool's key springs back when it was held while the mouse was used")
{
    PlaylistScreen screen;
    phazite::test::Mouse mouse (*screen.lanes);

    // A tap keeps the tool.
    screen.window.pressKey (keyB);
    screen.window.releaseKeys();
    CHECK (screen.playlist.getTool() == phazite::ui::Tool::paint);

    // A hold while clicking goes back to the tool before when the key is let go.
    REQUIRE (screen.registry.invoke ("tool.smart"));
    screen.window.pressKey (keyB);
    mouse.click (screen.at (20.0, 2));
    CHECK (screen.playlist.getTool() == phazite::ui::Tool::paint);
    screen.window.releaseKeys();
    CHECK (screen.playlist.getTool() == phazite::ui::Tool::smart);

    // Let go during a drag: the drag ends with the tool it began with.
    screen.window.pressKey (juce::KeyPress ('8', 0, '8')); // the Select tool, by its digit
    mouse.press (screen.at (20.0, 2));
    mouse.dragTo (screen.at (24.0, 1));
    screen.window.releaseKeys();
    CHECK (screen.playlist.getTool() == phazite::ui::Tool::select);
    mouse.release();
    CHECK (screen.playlist.getTool() == phazite::ui::Tool::smart);
}

TEST_CASE ("Dragging a clip past the edge of the playlist scrolls it")
{
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 0.0, 4.0);
    phazite::test::dispatchPendingMessages(); // the playlist shows the new clip
    phazite::test::Mouse mouse (*screen.lanes);

    // The lower half of a clip moves it (the Smart Tool). The pointer stays past the right edge while the
    // lanes scroll. (In the app JUCE keeps sending drags while the mouse is still; here it moves a pixel
    // each time, since JUCE skips a drag that doesn't move.)
    const auto start = screen.at (1.0, 0).translated (0, phazite::ui::TrackHeight::standard / 4);
    mouse.press (start);

    for (int i = 0; i < 20; ++i)
        mouse.dragTo ({ screen.lanesArea().getWidth() + 40 + i % 2, start.y });

    mouse.release();

    const auto& view = screen.playlist.getView();
    CHECK (view.start.inBeats() > 0.0);

    // The clip went along, to beyond what showed when the drag began.
    const auto widthInBeats = screen.lanesArea().getWidth() / view.pixelsPerBeat;
    CHECK (screen.startOf (clip) > widthInBeats);
}

TEST_CASE ("While a clip is dragged, the playlist says where it starts, and trimmed, where its edge is and how long it is")
{
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 4.0, 4.0);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.playlist.getDragReadout().isEmpty());

    // Moved by its lower half, four beats on (bar 3 in 4/4).
    phazite::test::Mouse mouse (*screen.lanes);
    const auto lower = phazite::ui::TrackHeight::standard / 4;
    const auto from = screen.at (6.0, 0).translated (0, lower);
    mouse.press (from);
    mouse.dragTo (from.translated (3, 0));
    mouse.dragTo (screen.at (10.0, 0).translated (0, lower));
    CHECK (screen.startOf (clip) == 8.0);
    CHECK (screen.playlist.getDragReadout() == "Starts at 3.1.1");
    mouse.release();
    CHECK (screen.playlist.getDragReadout().isEmpty());

    // Its end dragged out to bar 5: two bars long.
    mouse.pause();
    const auto edge = screen.boundsOf (clip);
    REQUIRE_FALSE (edge.isEmpty());
    const auto grab = juce::Point<int> (edge.getRight() - 2, edge.getBottom() - 4);
    mouse.press (grab);
    mouse.dragTo (grab.translated (3, 0));
    mouse.dragTo ({ screen.at (16.0, 0).x, grab.y });
    CHECK (screen.playlist.getDragReadout() == "Ends at 5.1.1, 2 bars long");
    mouse.release();
    CHECK (screen.playlist.getDragReadout().isEmpty());
}

TEST_CASE ("A drag past the playlist's edge scrolls as far in the same time however often the mouse reports")
{
    // Known bug 15 until 2026-11-11: each drag counted as at least a 60th of a second, so a mouse that reports a thousand times
    // a second, moving, scrolled sixteen times as fast as one held still, whose drags JUCE repeats every 16 ms.
    const auto pixelsScrolled = [] (int millisecondsApart)
    {
        PlaylistScreen screen;
        screen.addClip (0, 0.0, 4.0);
        phazite::test::dispatchPendingMessages();
        phazite::test::Mouse mouse (*screen.lanes);
        mouse.setEventInterval (millisecondsApart);
        const auto start = screen.at (1.0, 0).translated (0, phazite::ui::TrackHeight::standard / 4); // the lower half moves it
        mouse.press (start);

        // Half a second past the right edge, a pixel back and forth, so that each report is a move.
        for (auto elapsed = 0; elapsed < 500; elapsed += millisecondsApart)
            mouse.dragTo ({ screen.lanesArea().getWidth() + 20 + (elapsed / millisecondsApart) % 2, start.y });

        mouse.release();
        const auto& view = screen.playlist.getView();
        return view.start.inBeats() * view.pixelsPerBeat;
    };

    const auto still = pixelsScrolled (16), moving = pixelsScrolled (1);
    CHECK (still > 100.0);
    CHECK (moving == doctest::Approx (still).epsilon (0.1));
}

TEST_CASE ("A clip dragged past the playlist's edge shows where the song has it at the next frame, before the playlist hears of it")
{
    // Past the edge, the view scrolls first, laying the clips out where the song had them, then the drag moves the clip, which
    // the playlist hears of a message later: a frame painted between showed the clip a scroll's step from the pointer
    // (2026-11-11). The display's frame comes first (TimelineEditor::showFrame()).
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 0.0, 4.0);
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (*screen.lanes);
    const auto start = screen.at (1.0, 0).translated (0, phazite::ui::TrackHeight::standard / 4); // the lower half moves it
    mouse.press (start);
    mouse.dragTo ({ screen.lanesArea().getWidth() - 4, start.y }); // into the margin along the edge, which scrolls
    REQUIRE (screen.playlist.getView().start.inBeats() > 0.0);     // it scrolled
    REQUIRE (screen.startOf (clip) > 0.0);                         // and moved the clip, which shows still

    screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0);
    CHECK (screen.boundsOf (clip).getX() == screen.playlist.getView().beatToColumn (beats (screen.startOf (clip))));
    mouse.release();
}

TEST_CASE ("A clip dragged along the playlist's edge, a frame after each step, is under the pointer in every frame")
{
    // Each step scrolls the view, which lays the clips out where the song had them, then moves the clip: the song's changes are
    // told as each frame comes (ProjectContext::tellChangesNow()), so that it shows the clip where the drag put it, no message
    // of the app's loop between.
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 0.0, 4.0);
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (*screen.lanes);
    const auto start = screen.at (1.0, 0).translated (0, phazite::ui::TrackHeight::standard / 4); // the lower half moves it
    mouse.press (start);
    auto scrolls = 0;

    for (int i = 0; i < 12; ++i)
    {
        const auto viewBefore = screen.playlist.getView().start;
        const auto x = screen.lanesArea().getWidth() - 4 - i % 2; // in the margin along the edge, which scrolls
        mouse.dragTo ({ x, start.y });
        scrolls += screen.playlist.getView().start != viewBefore ? 1 : 0;

        screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0);
        const auto shown = screen.boundsOf (clip);
        CHECK (shown.getX() == screen.playlist.getView().beatToColumn (beats (screen.startOf (clip))));
        CHECK (shown.getX() <= x);
        CHECK (shown.getRight() > x);
    }

    mouse.release();
    CHECK (scrolls > 1);
}

TEST_CASE ("A frozen track's clip dragged a step shows, in the next frame, where the drag put it on its track played live again")
{
    // The freeze keeper unfreezes the track at the next turn of the message loop, or as the song's pending writes are written
    // (Song::writePending()), which the frame of the drag does before it tells the song's changes: the clip moved and its track
    // live in the same frame, told once, never moved and still frosted.
    PlaylistScreen screen;
    phazite::test::TemporaryFolder temp;
    screen.getSong().setCacheFolder (temp.folder.getChildFile ("Cache"));
    const auto clip = screen.addClip (0, 0.0, 4.0);
    const auto track = screen.tracks[0];
    phazite::freezeFromFile (screen.getSong(), track, phazite::test::writeSound (temp.folder.getChildFile ("Frozen.wav"), 1.0));
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::isTrackFrozen (screen.getSong(), track));

    // Whether the clip shows frosted, as its track frozen.
    const auto showsFrozen = [&screen, clip]
    {
        for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (component->getClip() == clip)
                return component->isFrozen();

        FAIL ("the clip has no component");
        return false;
    };

    REQUIRE (showsFrozen());

    struct View : phazite::ProjectContext::Listener
    {
        explicit View (phazite::TrackID t)
            : watched (t)
        {
        }

        void projectChanged() override {}

        void songChanged (const phazite::SongChanges& changes) override
        {
            trackTold += changes.tracks && changes.changedTracks.mayInclude (watched) ? 1 : 0;
        }

        phazite::TrackID watched;
        int trackTold = 0;
    };

    View view (track);
    screen.context.addListener (&view);
    const juce::ScopeGuard unlisten { [&screen, &view] { screen.context.removeListener (&view); } };

    // A step along its track, within the view: no scroll.
    phazite::test::Mouse mouse (*screen.lanes);
    const auto start = screen.at (1.0, 0).translated (0, phazite::ui::TrackHeight::standard / 4); // the lower half moves it
    const auto viewStart = screen.playlist.getView().start;
    mouse.press (start);
    mouse.dragTo (screen.at (3.0, 0).translated (0, phazite::ui::TrackHeight::standard / 4));
    REQUIRE (screen.playlist.getView().start == viewStart);
    REQUIRE (screen.startOf (clip) > 0.0);

    screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0);
    CHECK_FALSE (phazite::isTrackFrozen (screen.getSong(), track));
    CHECK (screen.boundsOf (clip).getX() == screen.playlist.getView().beatToColumn (beats (screen.startOf (clip))));
    CHECK_FALSE (showsFrozen());
    CHECK (view.trackTold == 1);
    phazite::test::dispatchPendingMessages();
    CHECK (view.trackTold == 1);

    // Escape puts the clip back; the track plays live still, as it did when the keeper unfroze it at the next turn: unfreezing
    // is no undo step, and what it froze is no longer known.
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    phazite::test::dispatchPendingMessages();
    CHECK (screen.startOf (clip) == doctest::Approx (0.0));
    CHECK_FALSE (phazite::isTrackFrozen (screen.getSong(), track));
    mouse.release();
}

TEST_CASE ("A clip dragged along its track takes the automation under it, Ctrl copies it too, and to another track it stays")
{
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 4.0, 4.0);
    const auto volume = phazite::getVolume (screen.context, screen.tracks[0]).getRef();

    // A peak at beat 6, under the clip.
    for (const auto& [beat, value] :
         { std::pair (0.0, 0.5f), std::pair (5.0, 0.5f), std::pair (6.0, 0.9f), std::pair (7.0, 0.5f), std::pair (16.0, 0.5f) })
        phazite::addAutomationPoint (screen.context, volume, { phazite::BeatPosition::fromBeats (beat), value });

    screen.getSong().getHistory().clear();
    phazite::test::dispatchPendingMessages();

    const auto valueAt = [&screen, &volume] (double beat)
    {
        const auto at = phazite::BeatPosition::fromBeats (beat);
        return phazite::getAutomationPositions (screen.context, volume, { at, at }, 1).front();
    };

    // The lower half of a clip moves it. The first track's automation shows its lane under it, above the second track.
    phazite::test::Mouse mouse (*screen.lanes);
    const juce::Point<int> lower (0, phazite::ui::TrackHeight::standard / 4);
    const auto onFirst = [&screen, lower] (double beat) { return screen.at (beat, 0) + lower; };
    const auto onSecond = [&screen, lower] (double beat)
    { return screen.at (beat, 1) + lower + juce::Point<int> (0, phazite::AutomationLane::defaultHeight); };

    // Four beats later along its track: the peak goes along, in the drag's one undo step.
    mouse.press (onFirst (5.0));
    mouse.dragTo (onFirst (7.0));
    mouse.dragTo (onFirst (9.0));
    mouse.release();
    mouse.pause();
    CHECK (screen.startOf (clip) == doctest::Approx (8.0));
    CHECK (valueAt (10.0) == doctest::Approx (0.9f));
    CHECK (valueAt (6.0) == doctest::Approx (0.5f));
    CHECK (phazite::describeUndo (&screen.getSong()) == juce::String ("Undo Move Clip"));
    phazite::undo (screen.getSong());
    CHECK (valueAt (6.0) == doctest::Approx (0.9f));
    phazite::test::dispatchPendingMessages();

    // With Ctrl, a copy goes, with a copy of the peak; the original keeps its own.
    mouse.press (onFirst (5.0), juce::ModifierKeys::ctrlModifier);
    mouse.dragTo (onFirst (7.0));
    mouse.dragTo (onFirst (9.0));
    mouse.release();
    mouse.pause();
    CHECK (screen.getClipStarts (0) == std::vector { 4.0, 8.0 });
    CHECK (valueAt (6.0) == doctest::Approx (0.9f));
    CHECK (valueAt (10.0) == doctest::Approx (0.9f));
    phazite::undo (screen.getSong());
    phazite::test::dispatchPendingMessages();

    // To another track, the automation stays: that track's devices are others.
    mouse.press (onFirst (5.0));
    mouse.dragTo (onSecond (5.0) + juce::Point<int> (0, -2));
    mouse.dragTo (onSecond (5.0));
    mouse.release();
    mouse.pause();
    CHECK (screen.getClipStarts (1) == std::vector { 4.0 });
    CHECK (valueAt (6.0) == doctest::Approx (0.9f));
}

TEST_CASE ("A notch of the mouse wheel zooms or scrolls the playlist once")
{
    // The playlist used to hear about the wheel twice, and zoomed or scrolled two steps for one.
    PlaylistScreen screen;
    phazite::test::Mouse mouse (*screen.lanes);
    const auto notch = (float) phazite::ui::wheelNotch; // as JUCE reports one

    const auto before = screen.playlist.getView().pixelsPerBeat;
    mouse.wheel (screen.at (8.0, 0), notch, juce::ModifierKeys::ctrlModifier);
    CHECK (screen.playlist.getView().pixelsPerBeat == doctest::Approx (before * 1.25));

    // Shift+wheel scrolls sideways, by 48 pixels a notch.
    const auto startBefore = screen.playlist.getView().start.inBeats();
    mouse.wheel (screen.at (8.0, 0), -notch, juce::ModifierKeys::shiftModifier);
    const auto& view = screen.playlist.getView();
    CHECK ((view.start.inBeats() - startBefore) * view.pixelsPerBeat == doctest::Approx (48.0));
}

TEST_CASE ("A double-click under the last track adds one at the end, on the lanes and under the headers, and a right-click offers to")
{
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
    PlaylistScreen screen;
    const auto countTracks = [&] { return phazite::getTrackIDs (screen.getSong()).size(); };
    auto* headers = phazite::test::findComponentWithTitle (screen.playlist, "Track headers");
    REQUIRE (headers != nullptr);
    phazite::test::Mouse onLanes (*screen.lanes), underHeaders (*headers);
    const auto under = [&] { return (int) countTracks() * phazite::ui::TrackHeight::standard + 40; }; // the window is taller than five
    REQUIRE (headers->getHeight() > 6 * phazite::ui::TrackHeight::standard);

    // The headers' column has nothing of its own there: over them is the button that adds a track.
    CHECK (phazite::test::findComponentWithTitle (screen.playlist, "Add track") != nullptr);
    CHECK (phazite::test::findComponentWithTitle (screen.playlist, "Add track at the end") == nullptr);

    onLanes.doubleClick ({ 100, under() });
    CHECK (countTracks() == 4);
    phazite::test::dispatchPendingMessages();
    underHeaders.doubleClick ({ 60, under() });
    CHECK (countTracks() == 5);
    phazite::test::dispatchPendingMessages();

    // Down to the column's foot, not a row's height alone.
    underHeaders.doubleClick ({ 60, headers->getHeight() - 4 });
    CHECK (countTracks() == 6);

    // Each is an undo step.
    phazite::undo (screen.getSong());
    phazite::undo (screen.getSong());
    phazite::test::dispatchPendingMessages();
    CHECK (countTracks() == 4);

    // A click there adds none, nor two of the right button's, which offers a track or a folder.
    underHeaders.click ({ 60, under() });
    CHECK (countTracks() == 4);

    for (auto& [mouse, x] : { std::pair { &onLanes, 100 }, std::pair { &underHeaders, 60 } })
    {
        mouse->doubleClick ({ x, under() }, juce::ModifierKeys::rightButtonModifier);
        juce::PopupMenu::dismissAllActiveMenus();
        phazite::test::dispatchPendingMessages();
        CHECK (countTracks() == 4);
    }

    for (auto& [mouse, x] : { std::pair { &onLanes, 100 }, std::pair { &underHeaders, 60 } })
    {
        CAPTURE (x);
        mouse->press ({ x, under() }, juce::ModifierKeys::rightButtonModifier);
        CHECK (phazite::test::isMenuShown());
        juce::PopupMenu::dismissAllActiveMenus();
        mouse->release();
        mouse->pause();
        phazite::test::dispatchPendingMessages();
    }

    CHECK (countTracks() == 4);

    // With FL Studio's keymap the right button deletes clips on the lanes, and offers with Shift.
    screen.commands.setKeymap (*phazite::ui::Keymap::findBuiltIn ("FL Studio"));

    for (const auto shift : { false, true })
    {
        CAPTURE (shift);
        const auto right = juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier);
        onLanes.press ({ 100, under() }, shift ? right.withFlags (juce::ModifierKeys::shiftModifier) : right);

        if (shift)
            CHECK (phazite::test::isMenuShown());
        else
            CHECK (juce::Component::getCurrentlyModalComponent() == nullptr);

        juce::PopupMenu::dismissAllActiveMenus();
        onLanes.release();
        onLanes.pause();
        phazite::test::dispatchPendingMessages();
    }
}

TEST_CASE ("Shrink Other Tracks, a switch beside Collapse All, makes every track small but the selected ones while it is on")
{
    PlaylistScreen screen;
    const auto find = [&] (const char* title)
    {
        auto* button = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (screen.playlist, title));
        REQUIRE (button != nullptr);
        return button;
    };
    auto* add = find ("Add track");
    auto* shrink = find ("Shrink other tracks");
    auto* collapse = find ("Collapse all");
    const auto getHeights = [&]
    {
        phazite::test::dispatchPendingMessages();
        std::vector<int> heights;

        for (const auto track : screen.tracks)
            for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
                if (header->getTrack() == track)
                    heights.push_back (header->getHeight());

        return heights;
    };
    constexpr auto tall = phazite::ui::TrackHeight::standard, small = 20;
    screen.selection.selectOnly (screen.tracks[1]);
    CHECK (getHeights() == std::vector { tall, tall, tall });
    CHECK_FALSE (shrink->getToggleState());

    phazite::test::Mouse mouse (*shrink);
    mouse.click (shrink->getLocalBounds().getCentre());
    CHECK (shrink->getToggleState());
    CHECK (screen.registry.find ("track.shrinkOthers")->isTicked());
    CHECK (getHeights() == std::vector { small, tall, small });

    // It follows what is selected, a clip's track too; with nothing selected, or what is on no track, the tracks chosen last
    // stay tall.
    screen.selection.selectOnly (screen.tracks[2]);
    CHECK (getHeights() == std::vector { small, small, tall });
    screen.selection.deselectAll();
    CHECK (getHeights() == std::vector { small, small, tall });
    screen.selection.selectOnly (screen.tracks[0]);
    screen.selection.addToSelection (screen.tracks[2]);
    CHECK (getHeights() == std::vector { tall, small, tall });
    screen.selection.deselectAll();
    CHECK (getHeights() == std::vector { tall, small, tall });
    const auto clip = screen.addClip (1, 0.0, 4.0);
    screen.selection.selectOnly (clip);
    CHECK (getHeights() == std::vector { small, tall, small });
    screen.selection.selectOnly (screen.tracks[0]);
    CHECK (getHeights() == std::vector { tall, small, small });
    CHECK (shrink->isToggleable()); // for screen readers
    screen.getSong().getHistory().clear();

    // Off by the command too, which its switch shows; no undo step, and the tracks' own heights as they were.
    REQUIRE (screen.registry.invoke ("track.shrinkOthers"));
    CHECK_FALSE (shrink->getToggleState());
    CHECK (getHeights() == std::vector { tall, tall, tall });
    CHECK_FALSE (screen.getSong().getHistory().canUndo());

    // The three stand apart, however narrow the headers' column is, with room for the word beside the first one's plus.
    const auto word =
        juce::GlyphArrangement::getStringWidth (juce::Font (juce::FontOptions (phazite::ui::TextSize::body)), add->getButtonText());

    for (const auto width :
         { phazite::ui::Playlist::minHeaderWidth, phazite::ui::Playlist::defaultHeaderWidth, phazite::ui::Playlist::maxHeaderWidth })
    {
        CAPTURE (width);
        screen.playlist.setHeaderWidth (width);
        CHECK (add->getX() >= 0);
        CHECK ((float) add->getWidth() >= 16.0f + 3.0f * phazite::ui::Space::s + word); // its icon, and the gap and margins about them
        CHECK (add->getRight() < shrink->getX());
        CHECK (shrink->getRight() < collapse->getX());
        CHECK (collapse->getRight() < width);
        CHECK (shrink->getWidth() == shrink->getHeight());
    }
}

TEST_CASE ("The rows Shrink Other Tracks changes stay put under a held mouse, and the track chosen keeps its place in the view")
{
    PlaylistScreen screen;
    screen.tracks = phazite::ensureTracks (screen.getSong(), 40);
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (*screen.lanes);

    // Where a track's header shows, from the top of the headers' column; an empty place while it is out of view.
    auto* headers = phazite::test::findComponentWithTitle (screen.playlist, "Track headers");
    REQUIRE (headers != nullptr);
    const auto findRow = [&] (int track)
    {
        phazite::test::dispatchPendingMessages();

        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == screen.tracks[(size_t) track])
                return headers->getLocalArea (header, header->getLocalBounds());

        return juce::Rectangle<int>();
    };
    constexpr auto tall = phazite::ui::TrackHeight::standard, small = 20;

    // The 21st track scrolled into view, somewhere in its middle, and switched on: it is where it was, the rest small round it.
    screen.selection.selectOnly (screen.tracks[25]);
    phazite::test::dispatchPendingMessages();
    screen.selection.selectOnly (screen.tracks[20]);
    const auto before = findRow (20);
    REQUIRE (! before.isEmpty());
    REQUIRE (before.getY() > tall);
    REQUIRE (screen.registry.invoke ("track.shrinkOthers"));
    REQUIRE (! findRow (20).isEmpty());
    CHECK (findRow (20).getY() == before.getY());
    CHECK (findRow (20).getHeight() == tall);
    CHECK (findRow (19).getHeight() == small);

    // A clip two tracks down pressed: no row moves while the mouse is down, however long, and it stays on its track in a drag along it.
    const auto clip = screen.addClip (22, 4.0, 8.0);
    const auto pressed = findRow (22);
    REQUIRE (! pressed.isEmpty());
    const juce::Point<int> place (juce::roundToInt (screen.playlist.getView().beatToX (beats (8.0))), pressed.getCentreY());
    mouse.press (place);
    CHECK (findRow (22) == pressed);
    CHECK (screen.context.getSongSelection().isSelected (clip));
    mouse.dragTo (place.translated (60, 0));
    CHECK (findRow (22) == pressed);
    mouse.dragTo (place.translated (120, 2));
    CHECK (findRow (22) == pressed);
    CHECK (findRow (20).getHeight() == tall);
    CHECK (phazite::getClips (screen.getSong(), screen.tracks[22]).size() == 1);

    // Let go after a drag, which no double-click begins with, its track is the tall one, from where the pointer has it.
    mouse.release();
    mouse.pause();
    REQUIRE (! findRow (22).isEmpty());
    CHECK (findRow (22).getY() == pressed.getY());
    CHECK (findRow (22).getHeight() == tall);
    CHECK (findRow (20).getHeight() == small);
    CHECK (phazite::getClips (screen.getSong(), screen.tracks[22]).size() == 1);

    // Dragged to the track under it, that one is, though the same clip is selected; and an Undo's is the one it goes back to.
    const auto from = juce::Point<int> (
        juce::roundToInt (screen.playlist.getView().beatToX (phazite::getClipRange (screen.getSong(), clip).getStart()) + 20.0),
        findRow (22).getBottom() - 8);
    mouse.press (from);
    mouse.dragTo (from.translated (0, 8));
    mouse.dragTo (from.translated (0, 18));
    REQUIRE (phazite::getClips (screen.getSong(), screen.tracks[23]).size() == 1);
    CHECK (findRow (22).getHeight() == tall);
    mouse.release();
    mouse.pause();
    CHECK (findRow (23).getHeight() == tall);
    CHECK (findRow (22).getHeight() == small);
    phazite::undo (screen.getSong());
    CHECK (findRow (22).getHeight() == tall);
    CHECK (findRow (23).getHeight() == small);

    // The track that is tall deleted, the others aren't all small: the selection, or else the lower panel, names another.
    phazite::deleteTracks (screen.getSong(), { screen.tracks[22] }, &screen.selection);
    phazite::test::dispatchPendingMessages();
    auto heights = std::vector<int>();

    for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
        heights.push_back (header->getHeight());

    CHECK (std::count (heights.begin(), heights.end(), (int) tall) == 1);

    // Off, every one is tall.
    REQUIRE (screen.registry.invoke ("track.shrinkOthers"));
    CHECK (findRow (24).getHeight() == tall);

    // On again, it starts from what is selected then, not from before; and of a track deep in a folder it is the track that comes
    // into view, not the folder, which stays tall over it.
    std::vector<phazite::TrackID> inside;

    for (size_t i = 2; i < 38; ++i)
        if (i != 22) // the one deleted
            inside.push_back (screen.tracks[i]);

    REQUIRE (phazite::groupIntoFolder (screen.getSong(), inside, nullptr).isValid());
    screen.selection.selectOnly (screen.tracks[39]);
    phazite::test::dispatchPendingMessages();
    screen.selection.selectOnly (screen.tracks[36]);
    REQUIRE (! findRow (36).isEmpty());
    REQUIRE (screen.registry.invoke ("track.shrinkOthers"));
    CHECK (findRow (36).getHeight() == tall);
    CHECK (findRow (36).getY() >= 0);
    CHECK (findRow (36).getBottom() <= headers->getHeight());
    CHECK (findRow (2).isEmpty()); // out of view over it, with the folder

    // Scrolled away from it first, too.
    REQUIRE (screen.registry.invoke ("track.shrinkOthers"));

    for (int i = 0; i < 20; ++i) // near the song's top, but past the folder
        mouse.wheel ({ 100, 100 }, (float) phazite::ui::wheelNotch);

    REQUIRE (findRow (36).isEmpty());
    REQUIRE (findRow (2).isEmpty());
    REQUIRE (screen.registry.invoke ("track.shrinkOthers"));
    CHECK (findRow (36).getHeight() == tall);
    CHECK (findRow (36).getBottom() <= headers->getHeight());
}

TEST_CASE ("With Shrink Other Tracks on, a double-click on a small row is that row's, and a lane or a device chosen opens its track")
{
    // A song that fits the window, so that no row can be scrolled to keep its place: with two tracks tall over it, the row
    // clicked moves up as they shrink.
    PlaylistScreen screen;
    screen.tracks = phazite::ensureTracks (screen.getSong(), 8);
    std::vector<phazite::ClipID> clips;

    for (int i = 0; i < 8; ++i)
        clips.push_back (screen.addClip (i, 0.0, 8.0));

    std::vector<phazite::ClipID> opened;
    screen.playlist.onOpenClip = [&opened] (phazite::ClipID clip) { opened.push_back (clip); };
    auto* headers = phazite::test::findComponentWithTitle (screen.playlist, "Track headers");
    REQUIRE (headers != nullptr);
    const auto findRow = [&] (int track)
    {
        phazite::test::dispatchPendingMessages();

        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == screen.tracks[(size_t) track])
                return headers->getLocalArea (header, header->getLocalBounds());

        return juce::Rectangle<int>();
    };
    constexpr auto tall = phazite::ui::TrackHeight::standard, small = 20;
    const auto isTall = [&] (int track) { return findRow (track).getHeight() >= tall; };

    // Whether the rows are held still, from a click begun then: on a machine so slow that a double-click's time is over by now,
    // they may have changed.
    const auto areHeldSince = [] (juce::uint32 clicked)
    { return juce::Time::getMillisecondCounter() - clicked < (juce::uint32) juce::MouseEvent::getDoubleClickTimeout(); };
    screen.selection.selectOnly (screen.tracks[0]);
    screen.selection.addToSelection (screen.tracks[1]);
    REQUIRE (screen.registry.invoke ("track.shrinkOthers"));
    REQUIRE (isTall (0));
    REQUIRE (isTall (1));
    REQUIRE (findRow (3).getHeight() == small);

    // On a clip: it opens, and no other; the rows change once no click more can be the double-click's.
    phazite::test::Mouse onLanes (*screen.lanes), onHeaders (*headers);
    const auto before = findRow (3);
    auto clicked = juce::Time::getMillisecondCounter();
    onLanes.doubleClick ({ juce::roundToInt (screen.playlist.getView().beatToX (beats (4.0))), before.getCentreY() });
    CHECK (opened == std::vector { clips[3] });

    if (const auto now = findRow (3); areHeldSince (clicked))
        CHECK (now == before);

    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return isTall (3); }));
    CHECK (findRow (0).getHeight() == small);
    CHECK (findRow (1).getHeight() == small);
    CHECK (findRow (3).getY() < before.getY()); // where the first press was is another track now

    // On a header: that track is the tall one, not folded, nor is another.
    onHeaders.doubleClick ({ 60, findRow (6).getCentreY() });
    CHECK (screen.context.getSongSelection().isSelected (screen.tracks[6]));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return isTall (6); }));

    for (const auto track : screen.tracks)
        CHECK_FALSE (phazite::isCollapsed (screen.getSong(), track));

    // Of a click alone the same; and one after the next, the rows wait for the last.
    clicked = juce::Time::getMillisecondCounter();
    onHeaders.click ({ 60, findRow (2).getCentreY() });
    onHeaders.click ({ 60, findRow (4).getCentreY() });

    if (const auto isAsItWas = isTall (6); areHeldSince (clicked))
        CHECK (isAsItWas);

    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return isTall (4); }));
    CHECK_FALSE (isTall (2));

    // An automation lane shown on a small track, as Automate shows one from the mixer: that track opens for it, beside the one
    // selected, until the selection names another; a change of the song's clips doesn't close it.
    phazite::showAutomationLane (screen.context, phazite::getVolume (screen.context, screen.tracks[7]).getRef());
    CHECK (isTall (7));
    CHECK (isTall (4));
    screen.addClip (0, 16.0, 4.0);
    CHECK (isTall (7));
    screen.selection.selectOnly (screen.tracks[5]);
    CHECK (isTall (5));
    CHECK_FALSE (isTall (7));
    CHECK_FALSE (isTall (4));

    // A device chosen in the mixer is its track's.
    const auto device = phazite::insertDevice (screen.getSong(), screen.tracks[2], phazite::makeOwnDevice (screen.getSong(), "delay"));
    REQUIRE (device.isValid());
    screen.selection.selectOnly (device);
    CHECK (isTall (2));
    CHECK_FALSE (isTall (5));

    // The foot of a small header drags no height: a click there selects its track.
    onHeaders.click ({ 60, findRow (6).getBottom() - 2 });
    CHECK (screen.context.getSongSelection().isSelected (screen.tracks[6]));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return isTall (6); }));

    // A closed folder made small opens by a double-click, and its tracks are small, one with a lane too.
    const auto folder = phazite::groupIntoFolder (screen.getSong(), { screen.tracks[4], screen.tracks[5] }, nullptr);
    REQUIRE (folder.isValid());
    phazite::showAutomationLane (screen.context, phazite::getVolume (screen.context, screen.tracks[5]).getRef());
    phazite::setCollapsed (screen.context, folder, true);
    screen.selection.selectOnly (screen.tracks[0]);
    REQUIRE (isTall (0));
    REQUIRE (findRow (5).isEmpty());
    screen.tracks.push_back (folder);
    REQUIRE (findRow (8).getHeight() == small);
    onHeaders.doubleClick ({ 60, findRow (8).getCentreY() });
    CHECK_FALSE (phazite::isCollapsed (screen.getSong(), folder));
    CHECK (findRow (5).getHeight() == small);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return findRow (0).getHeight() == small; })); // the folder is chosen
    CHECK (findRow (5).getHeight() == small);

    // A track added is selected, and tall; also as a Redo brings it back.
    REQUIRE (screen.registry.invoke ("track.add"));
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.selection.getTracks().size() == 1);
    screen.tracks.push_back (screen.selection.getTracks().front());
    CHECK (isTall (9));
    phazite::undo (screen.getSong());
    CHECK (findRow (9).isEmpty());
    phazite::redo (screen.getSong());
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.context.getSongSelection().isSelected (screen.tracks[9]));
    CHECK (isTall (9));
}

TEST_CASE ("An empty song's playlist says over its lanes how to start, and a double-click there still adds a track")
{
    PlaylistScreen screen;
    juce::Label* hint = nullptr;

    for (auto* label : phazite::test::findAll<juce::Label> (screen.playlist))
        if (label->getText() == "This song is empty")
            hint = label;

    REQUIRE (hint != nullptr);
    CHECK (! hint->isVisible()); // a song with tracks has none

    phazite::deleteTracks (screen.getSong(), screen.tracks, &screen.selection);
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getTrackIDs (screen.getSong()).empty());
    CHECK (hint->isShowing());
    CHECK (screen.lanesArea().contains (hint->getBounds()));

    // It takes no clicks: the lanes under it do.
    phazite::test::Mouse mouse (*screen.lanes);
    mouse.doubleClick (screen.lanes->getLocalPoint (&screen.playlist, hint->getBounds().getCentre()));
    CHECK (phazite::getTrackIDs (screen.getSong()).size() == 1);
    CHECK (! hint->isVisible());
}

TEST_CASE ("An empty song's title is in Phazite's serif, Newsreader, where its file is there, and in Inter's SemiBold where it isn't")
{
    // 2026-12-12: a second font, for where Phazite speaks to you rather than shows a control.
    PlaylistScreen screen;
    juce::Label* title = nullptr;

    for (auto* label : phazite::test::findAll<juce::Label> (screen.playlist))
        if (label->getText() == "This song is empty")
            title = label;

    REQUIRE (title != nullptr);
    const auto fonts = phazite::test::getGoldenFolder().getParentDirectory().getParentDirectory().getChildFile ("resources/fonts");

    // The fonts as they are next to the app: Newsreader beside Inter.
    {
        phazite::ui::LookAndFeel look { fonts.getChildFile ("Inter") };
        REQUIRE (look.hasSerif());
        screen.playlist.setLookAndFeel (&look);
        const juce::ScopeGuard noLook { [&screen] { screen.playlist.setLookAndFeel (nullptr); } };
        CHECK (title->getFont().getTypefaceName().startsWith ("Newsreader"));
        CHECK (title->getFont().getHeight() == doctest::Approx (phazite::ui::Serif::titleSize));
        CHECK (title->getFont().getHeight() == doctest::Approx (phazite::ui::TextSize::heading * 1.22f)); // its letters smaller
    }

    // Inter alone: the title in its SemiBold, at the heading size.
    {
        phazite::test::TemporaryFolder temp;
        const auto inter = temp.folder.getChildFile ("Inter");
        REQUIRE (fonts.getChildFile ("Inter").copyDirectoryTo (inter));
        phazite::ui::LookAndFeel look { inter };
        REQUIRE (look.hasInter());
        CHECK_FALSE (look.hasSerif());
        screen.playlist.setLookAndFeel (&look);
        const juce::ScopeGuard noLook { [&screen] { screen.playlist.setLookAndFeel (nullptr); } };
        const auto font = title->getFont();
        CHECK (font.isBold());
        CHECK (font.getHeight() == doctest::Approx (phazite::ui::TextSize::heading));
        CHECK (look.getTypefaceForFont (font)->getName().startsWith ("Inter"));
    }
}

namespace
{
// How many pixels of an area differ between two pictures of the same window.
int countChanged (const juce::Image& before, const juce::Image& after, juce::Rectangle<int> area)
{
    auto changed = 0;
    area = area.getIntersection (before.getBounds()).getIntersection (after.getBounds());

    for (int y = area.getY(); y < area.getBottom(); ++y)
        for (int x = area.getX(); x < area.getRight(); ++x)
            changed += before.getPixelAt (x, y) != after.getPixelAt (x, y) ? 1 : 0;

    return changed;
}
} // namespace

TEST_CASE (
    "The playlist paints a song's sections above its tracks, a clip where it lies and nowhere else, and a selected track's header apart")
{
    PlaylistScreen screen;
    const auto lanes = screen.lanesArea();
    const auto empty = screen.window.paintEverything();

    // The sections, in their strip above the lanes.
    REQUIRE (phazite::findOutline ("pop") != nullptr);
    phazite::applyOutline (screen.getSong(), *phazite::findOutline ("pop"));
    phazite::test::dispatchPendingMessages();
    const auto withSections = screen.window.paintEverything();
    CHECK (countChanged (empty, withSections, { lanes.getX(), 0, lanes.getWidth(), lanes.getY() }) > 0);

    // A clip on the second track, from beat 4 to 12: most of its own area changes, and the first track's row doesn't.
    const auto clip = screen.addClip (1, 4.0, 8.0);
    phazite::test::dispatchPendingMessages();
    const auto withClip = screen.window.paintEverything();
    const auto clipArea = screen.playlist.getLocalArea (screen.lanes, screen.boundsOf (clip)).reduced (2);
    REQUIRE_FALSE (clipArea.isEmpty());
    CHECK (countChanged (withSections, withClip, clipArea) > clipArea.getWidth() * clipArea.getHeight() / 2);
    const auto firstRow =
        screen.playlist.getLocalArea (screen.lanes, juce::Rectangle<int> (0, 0, screen.lanes->getWidth(), screen.heightOf (0)))
            .getIntersection (lanes)
            .reduced (0, 2);
    CHECK (countChanged (withSections, withClip, firstRow) == 0);

    // The third track selected: its header, left of the lanes, changes.
    screen.selection.selectOnly (screen.tracks[2]);
    phazite::test::dispatchPendingMessages();
    const auto selected = screen.window.paintEverything();
    const auto thirdRowTop =
        screen.playlist.getLocalPoint (screen.lanes, juce::Point<int> (0, screen.heightOf (0) + screen.heightOf (1))).y;
    CHECK (countChanged (withClip, selected, { 0, thirdRowTop, lanes.getX(), screen.heightOf (2) }) > 0);
}

TEST_CASE ("The playlist paints its sections, its chords and its automation as the song has them, after a change and after its Undo")
{
    // What the time bar's strip and the lanes, the chord lane and an automation lane paint is what they keep of the song,
    // which hearing of its changes reads again.
    PlaylistScreen screen;
    auto& song = screen.getSong();
    phazite::SectionID section;

    {
        const phazite::UndoStep step (song, "Sections");
        section = phazite::insertSection (song, beats (0.0), { .name = "Verse", .length = phazite::BeatDuration::fromBeats (8.0) });
    }

    {
        const phazite::UndoStep step (song, "Tempo");
        phazite::addTempoChange (song, beats (16.0), 140.0); // the tempo lane shows
    }

    phazite::addLaneChord (screen.context, { beats (0.0), beats (4.0) }, { 1, 0, phazite::ChordType::major, 0 });
    const auto volume = phazite::getVolume (screen.context, screen.tracks[0]).getRef();
    phazite::showAutomationLane (screen.context, volume);
    phazite::addAutomationPoint (screen.context, volume, { beats (0.0), 0.2f });
    phazite::addAutomationPoint (screen.context, volume, { beats (8.0), 0.8f });
    phazite::test::dispatchPendingMessages();
    REQUIRE (section.isValid());

    const auto paint = [&screen] { return screen.window.paintEverything (juce::SoftwareImageType()); };
    const auto before = paint();
    const auto whole = before.getBounds();

    SUBCASE ("a section renamed")
    {
        phazite::renameSection (screen.context, section, "Chorus");
    }

    SUBCASE ("a section recoloured")
    {
        phazite::setSectionColour (screen.context, section, phazite::TrackColourKey::bluishGreen);
    }

    SUBCASE ("a chord added")
    {
        phazite::addLaneChord (screen.context, { beats (4.0), beats (8.0) }, { 5, 0, phazite::ChordType::major, 0 });
    }

    SUBCASE ("a point moved")
    {
        phazite::moveAutomationPoints (screen.context, volume, { 1 }, phazite::BeatDuration(), -0.5f);
    }

    SUBCASE ("the time signature: the ruler's bars and the grid")
    {
        const phazite::UndoStep step (song, "Time Signature");
        phazite::setTimeSignature (song, { 3, 4 });
    }

    SUBCASE ("a tempo: the tempo lane's line")
    {
        phazite::setTempoChangeBpm (screen.context, 1, 90.0);
    }

    phazite::test::dispatchPendingMessages();
    CHECK (countChanged (before, paint(), whole) > 0);
    phazite::undo (song);
    phazite::test::dispatchPendingMessages();
    CHECK (countChanged (before, paint(), whole) == 0);
}

TEST_CASE ("The playlist paints the tracks, the sections and the time range selected as the selection told it last")
{
    PlaylistScreen screen;
    auto& song = screen.getSong();
    phazite::SectionID section;

    {
        const phazite::UndoStep step (song, "Sections");
        section = phazite::insertSection (song, beats (0.0), { .name = "Verse", .length = phazite::BeatDuration::fromBeats (8.0) });
    }

    phazite::test::dispatchPendingMessages();
    const auto paint = [&screen] { return screen.window.paintEverything (juce::SoftwareImageType()); };
    const auto before = paint();

    // The track the lower panel shows already (MixerModel.h: getShownChannel()), which, deselected, it goes on showing, lit
    // as it was.
    SUBCASE ("a track")
    {
        const auto shown = phazite::getShownChannel (screen.context);
        REQUIRE (shown.has_value());
        screen.selection.selectOnly (*shown);
    }

    SUBCASE ("a section")
    {
        screen.selection.selectOnly (section);
    }

    SUBCASE ("a time range")
    {
        screen.range.set ({ beats (2.0), beats (6.0) }, { screen.tracks[0], screen.tracks[2] });
    }

    phazite::test::dispatchPendingMessages();
    CHECK (countChanged (before, paint(), before.getBounds()) > 0);
    screen.selection.deselectAll();
    screen.range.clear();
    phazite::test::dispatchPendingMessages();
    CHECK (countChanged (before, paint(), before.getBounds()) == 0);
}

TEST_CASE ("The playlist paints another track selected as selected, and, deselected, lit as the track the lower panel shows")
{
    // Selecting a track makes it the lower panel's (MixerModel.h: getShownChannel()): its header paints selected, and,
    // deselected, goes on lit as the track shown, where the one shown before is no longer.
    PlaylistScreen screen;
    const auto paint = [&screen] { return screen.window.paintEverything (juce::SoftwareImageType()); };
    const auto header = [&screen] (phazite::TrackID track) -> phazite::ui::TrackHeader&
    {
        phazite::ui::TrackHeader* found = nullptr;

        for (auto* each : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (each->getTrack() == track)
                found = each;

        REQUIRE (found != nullptr);
        return *found;
    };

    const auto first = phazite::getShownChannel (screen.context);
    REQUIRE (first.has_value());
    const auto other = *first == screen.tracks[0] ? screen.tracks[1] : screen.tracks[0];
    CHECK (header (*first).isLitAsShown());
    const auto before = paint();

    screen.selection.selectOnly (other);
    phazite::test::dispatchPendingMessages();
    const auto selected = paint();
    CHECK (countChanged (before, selected, before.getBounds()) > 0);
    CHECK_FALSE (header (other).isLitAsShown()); // selected, washed as such
    CHECK_FALSE (header (*first).isLitAsShown());

    screen.selection.deselectAll();
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getShownChannel (screen.context) == other);
    CHECK (header (other).isLitAsShown());
    CHECK_FALSE (header (*first).isLitAsShown());
    const auto after = paint();
    CHECK (countChanged (before, after, before.getBounds()) > 0);
    CHECK (countChanged (selected, after, before.getBounds()) > 0);

    // The first selected and deselected again: as it was.
    screen.selection.selectOnly (*first);
    phazite::test::dispatchPendingMessages();
    screen.selection.deselectAll();
    phazite::test::dispatchPendingMessages();
    CHECK (countChanged (before, paint(), before.getBounds()) == 0);
}

TEST_CASE ("The ruler paints the loop and punch as they are told: changed elsewhere, while hidden too, and its own at once")
{
    PlaylistScreen screen;
    const auto paint = [&screen] { return screen.window.paintEverything (juce::SoftwareImageType()); };
    const auto before = paint();

    // Elsewhere (the transport's keys, another editor), while the window that holds the editor is hidden: told as the song's
    // changes are, and shown as the window shows again, with no look of the editor's own between.
    screen.window.setVisible (false);
    phazite::loopRange (screen.context, { beats (4.0), beats (12.0) });
    phazite::test::dispatchPendingMessages();
    screen.window.setVisible (true);
    const auto looped = paint();
    CHECK (countChanged (before, looped, before.getBounds()) > 0);

    // Punch, which shows the loop red: told the same way.
    phazite::setPunchOn (screen.context, true);
    phazite::test::dispatchPendingMessages();
    CHECK (countChanged (looped, paint(), before.getBounds()) > 0);
    phazite::setPunchOn (screen.context, false);
    phazite::test::dispatchPendingMessages();

    // The ruler's own: a click in its loop's lane turns looping off, shown at once.
    auto* ruler = phazite::test::findComponentWithTitle (screen.playlist, "Timeline");
    REQUIRE (ruler != nullptr);
    phazite::test::Mouse mouse (*ruler);
    mouse.press ({ ruler->getWidth() / 2, 2 });
    mouse.release();
    CHECK_FALSE (phazite::getLoop (screen.context).has_value());

    // The pointer away from the loop's lane, which washes under it. The range stays as an outline (TimelineRulerTests.cpp), and
    // nothing of the loop where it was the song's.
    mouse.moveTo ({ ruler->getWidth() / 2, ruler->getHeight() + 300 });
    const auto off = paint();
    CHECK (countChanged (looped, off, before.getBounds()) > 0);
    CHECK (countChanged (before, off, before.getBounds()) > 0);
    phazite::loopSong (screen.context);
    phazite::toggleLoop (screen.context);
    phazite::test::dispatchPendingMessages();
    CHECK (countChanged (before, paint(), before.getBounds()) == 0);
}

TEST_CASE ("A clip shown again as it was keeps its picture and reads nothing again, unless told that what it holds changed")
{
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 0.0, 4.0);
    phazite::addNote (screen.context, clip, 60, beats (1.0), phazite::BeatDuration::fromBeats (1.0), 100);
    phazite::ui::ClipComponent component (screen.context, clip);
    phazite::test::TestWindow window { component, 200, 40 };
    const auto info = phazite::getClip (screen.context, clip);
    REQUIRE (info.has_value());
    component.showClip (*info);
    component.showLook (phazite::TrackColourKey::blue, false);
    const auto before = window.paintEverything (juce::SoftwareImageType());

    // A note added in the song: the clip as it was, what it holds the same as far as it is told, paints nothing again and
    // shows the notes it read before.
    phazite::addNote (screen.context, clip, 72, beats (2.5), phazite::BeatDuration::fromBeats (1.0), 100);
    window.takeRepaintedArea();
    component.showClip (*info, false);
    CHECK (window.takeRepaintedArea().isEmpty());
    CHECK (countChanged (before, window.paintEverything (juce::SoftwareImageType()), before.getBounds()) == 0);

    // Told what it holds changed: it reads the note.
    component.showClip (*info);
    CHECK_FALSE (window.takeRepaintedArea().isEmpty());
    CHECK (countChanged (before, window.paintEverything (juce::SoftwareImageType()), before.getBounds()) > 0);
}

TEST_CASE ("A track's header shows how loud the track plays now in a narrow bar along its right edge, as tall as its colour mark")
{
    PlaylistScreen screen;
    const auto headers = phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist);
    REQUIRE (headers.size() == 3);
    constexpr auto inset = phazite::ui::TrackStrip::inset;

    for (auto* header : headers)
    {
        // On the edge, as tall as the row above its border less the mark's inset at each end, apart from the switch beside
        // it; clicks go to the header.
        auto& bar = header->getPeakBar();
        CHECK (bar.isVisible());
        CHECK (bar.getRight() == header->getWidth());
        CHECK (bar.getWidth() == phazite::ui::PeakBarTint::width);
        CHECK (bar.getY() == inset);
        CHECK (bar.getBottom() == header->getHeight() - 1 - inset);
        const auto switches = phazite::test::findAll<phazite::ui::TrackSwitch> (*header);
        REQUIRE (switches.size() == 1);
        CHECK (switches.getFirst()->getRight() < bar.getX());
        CHECK_FALSE (bar.hitTest (bar.getWidth() / 2, bar.getHeight() / 2));
    }

    // A collapsed row keeps it, as tall as the row less the inset.
    auto& first = *headers[0];
    phazite::setCollapsed (screen.context, first.getTrack(), true);
    phazite::test::dispatchPendingMessages();
    CHECK (first.getPeakBar().isVisible());
    CHECK (first.getPeakBar().getHeight() == first.getHeight() - 1 - 2 * inset);
}

TEST_CASE ("Dragging the track headers' right edge makes them wider or narrower, within limits; a double-click puts them back")
{
    using phazite::ui::Playlist;
    PlaylistScreen screen;
    auto& playlist = screen.playlist;
    auto kept = 0;
    playlist.onHeaderWidthChanged = [&kept] (int width) { kept = width; };
    const auto headers = phazite::test::findAll<phazite::ui::TrackHeader> (playlist);
    REQUIRE_FALSE (headers.isEmpty());
    CHECK (headers[0]->getWidth() == Playlist::defaultHeaderWidth);

    // In the playlist's coordinates, which stay put as the edge moves.
    const auto dragEdge = [&playlist] (int by)
    {
        auto* edge = phazite::test::findComponentWithTitle (playlist, "Track headers' edge");
        REQUIRE (edge != nullptr);
        phazite::test::Mouse mouse (playlist);
        const auto from = playlist.getLocalArea (edge, edge->getLocalBounds()).getCentre();
        mouse.press (from);
        mouse.dragTo (from + juce::Point<int> (by / 2, 0));
        mouse.dragTo (from + juce::Point<int> (by, 0));
        mouse.release();
    };

    // Wider: the headers and what is over them follow, and the app is told the width to keep as the drag ends.
    dragEdge (60);
    CHECK (playlist.getHeaderWidth() == Playlist::defaultHeaderWidth + 60);
    CHECK (headers[0]->getWidth() == playlist.getHeaderWidth());
    CHECK (kept == playlist.getHeaderWidth());

    // Never past its limits.
    dragEdge (-500);
    CHECK (playlist.getHeaderWidth() == Playlist::minHeaderWidth);
    dragEdge (800);
    CHECK (playlist.getHeaderWidth() == Playlist::maxHeaderWidth);

    // A double-click puts it back.
    auto* edge = phazite::test::findComponentWithTitle (playlist, "Track headers' edge");
    REQUIRE (edge != nullptr);
    phazite::test::Mouse mouse (*edge);
    mouse.doubleClick (edge->getLocalBounds().getCentre());
    CHECK (playlist.getHeaderWidth() == Playlist::defaultHeaderWidth);
    CHECK (kept == Playlist::defaultHeaderWidth);
}

TEST_CASE ("A track's header moves the selected tracks from anywhere on it, a double-click collapses it, and its edge resizes it")
{
    PlaylistScreen screen;
    auto headers = phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist);
    REQUIRE (headers.size() == 3);

    // From the top: the playlist keeps its headers by their tracks, in no order (another on Linux than on Windows).
    std::sort (headers.begin(), headers.end(), [] (const auto* a, const auto* b) { return a->getY() < b->getY(); });
    auto& header = *headers[0];
    REQUIRE (header.getTrack() == screen.tracks[0]);
    CHECK (phazite::test::findComponentWithTitle (header, "Collapse track") == nullptr); // no chevron, and no handle

    phazite::test::Mouse mouse (screen.playlist);
    const auto inPlaylist = [&screen, &header] (juce::Point<int> p) { return screen.playlist.getLocalPoint (&header, p); };
    const auto standard = phazite::ui::TrackHeight::standard;

    // Dragged from its middle into the lower half of the third track, it goes after that one, faded while it moves.
    const auto middle = inPlaylist (header.getLocalBounds().getCentre());
    mouse.press (middle);
    mouse.dragTo (middle + juce::Point<int> (0, 2 * standard + 10));
    CHECK (header.getAlpha() < 1.0f);
    CHECK (headers[1]->getAlpha() == 1.0f);
    mouse.release();
    mouse.pause();
    phazite::test::dispatchPendingMessages();
    CHECK (header.getAlpha() == 1.0f);
    using Tracks = std::vector<phazite::TrackID>;
    CHECK (phazite::getTrackIDs (screen.getSong()) == Tracks { screen.tracks[1], screen.tracks[2], screen.tracks[0] });
    CHECK (phazite::describeUndo (&screen.getSong()) == juce::String ("Undo Move Track"));

    // Several selected tracks move together, in their order in the playlist, by any of their headers: the third track
    // added to the selection, both dragged by the first's into the upper half of the top row, go before it.
    auto& third = *headers[2];
    mouse.click (screen.playlist.getLocalPoint (&third, third.getLocalBounds().getCentre()), juce::ModifierKeys::ctrlModifier);
    REQUIRE (phazite::getSelectedTracks (screen.selection).size() == 2);
    const auto last = inPlaylist (header.getLocalBounds().getCentre());
    mouse.press (last);
    mouse.dragTo (last - juce::Point<int> (0, 2 * standard + standard / 4));
    mouse.release();
    mouse.pause();
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getTrackIDs (screen.getSong()) == Tracks { screen.tracks[2], screen.tracks[0], screen.tracks[1] });
    CHECK (phazite::describeUndo (&screen.getSong()) == juce::String ("Undo Move Tracks"));

    // A click without a drag selects it alone; a double-click collapses it to a thin row, which shows its name.
    mouse.click (inPlaylist (header.getLocalBounds().getCentre()));
    CHECK (phazite::getSelectedTracks (screen.selection).size() == 1);
    mouse.doubleClick (inPlaylist (header.getLocalBounds().getCentre()));
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::isCollapsed (screen.getSong(), screen.tracks[0]));
    CHECK (header.getHeight() == phazite::ui::TrackHeight::collapsed);
    CHECK (phazite::getTrackIDs (screen.getSong()) == Tracks { screen.tracks[2], screen.tracks[0], screen.tracks[1] }); // nothing moved
    mouse.doubleClick (inPlaylist (header.getLocalBounds().getCentre()));
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (phazite::isCollapsed (screen.getSong(), screen.tracks[0]));
    mouse.doubleClick (inPlaylist (header.getLocalBounds().getCentre()));
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::isCollapsed (screen.getSong(), screen.tracks[0]));

    // Dragging its bottom edge down expands it to where the edge is let go.
    const auto edge = inPlaylist ({ header.getWidth() / 2, header.getHeight() - 2 });
    mouse.press (edge);
    mouse.dragTo (edge + juce::Point<int> (0, 30));
    mouse.release();
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (phazite::isCollapsed (screen.getSong(), screen.tracks[0]));
    CHECK (header.getHeight() == phazite::ui::TrackHeight::collapsed + 30);
}

TEST_CASE (
    "Tracks dropped on a folder's middle go into it, at its top edge before it, at its bottom edge first in it, and never a folder into itself")
{
    PlaylistScreen screen;
    const auto folder = phazite::groupIntoFolder (screen.getSong(), { screen.tracks[2] }, nullptr); // 0, 1, the folder (2)
    REQUIRE (folder.isValid());
    phazite::test::dispatchPendingMessages();

    phazite::test::Mouse mouse (screen.playlist);
    using Tracks = std::vector<phazite::TrackID>;
    const auto order = [&screen] { return phazite::getAllPlaylistTracks (screen.context); };
    const auto headerOf = [&screen] (phazite::TrackID track) -> phazite::ui::TrackHeader&
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == track)
                return *header;

        FAIL ("no header for the track");
        return *phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist)[0];
    };

    // Dragged by its middle (which selects it alone) to a height below the top of a track's row.
    const auto drag = [&screen, &mouse, &headerOf] (phazite::TrackID track, phazite::TrackID to, int below)
    {
        auto& header = headerOf (track);
        auto& target = headerOf (to);
        const auto from = screen.playlist.getLocalPoint (&header, header.getLocalBounds().getCentre());
        mouse.press (from);
        mouse.dragTo ({ from.x, screen.playlist.getLocalPoint (&target, juce::Point<int> (0, below)).y });
        mouse.release();
        mouse.pause();
        phazite::test::dispatchPendingMessages();
    };

    // The folder's row, thin while its track shows under it: dropped in its middle, the first track goes in it, after its track.
    const auto folderHeight = phazite::ui::TrackHeight::collapsed;
    REQUIRE (headerOf (folder).getHeight() == folderHeight);
    drag (screen.tracks[0], folder, folderHeight / 2);
    CHECK (order() == Tracks { screen.tracks[1], folder, screen.tracks[2], screen.tracks[0] });
    CHECK (phazite::isInside (screen.context, screen.tracks[0], folder));

    // Its bottom edge, while its tracks show: first in it.
    drag (screen.tracks[1], folder, folderHeight - 3);
    CHECK (order() == Tracks { folder, screen.tracks[1], screen.tracks[2], screen.tracks[0] });

    // Its top edge: before it, out of it.
    drag (screen.tracks[0], folder, 3);
    CHECK (order() == Tracks { screen.tracks[0], folder, screen.tracks[1], screen.tracks[2] });
    CHECK_FALSE (phazite::isInside (screen.context, screen.tracks[0], folder));

    // The folder among its own tracks: nothing moves. Under the last track: at the end, out of the folder.
    const auto standard = phazite::ui::TrackHeight::standard;
    drag (folder, screen.tracks[1], standard * 3 / 4);
    CHECK (order() == Tracks { screen.tracks[0], folder, screen.tracks[1], screen.tracks[2] });
    drag (screen.tracks[1], screen.tracks[2], standard * 2);
    CHECK (order() == Tracks { screen.tracks[0], folder, screen.tracks[2], screen.tracks[1] });
    CHECK_FALSE (phazite::isInside (screen.context, screen.tracks[1], folder));
    CHECK (phazite::getTrackRow (screen.context, screen.tracks[2])->folderColours.size() == 1);

    // Closed over a clip, its row is taller, and its middle and its edges as much of it.
    screen.addClip (2, 0.0, 4.0);
    phazite::setCollapsed (screen.context, folder, true);
    phazite::test::dispatchPendingMessages();
    const auto closedHeight = phazite::ui::TrackHeight::folder;
    REQUIRE (headerOf (folder).getHeight() == closedHeight);
    drag (screen.tracks[1], folder, closedHeight / 4 + 1);
    CHECK (phazite::isInside (screen.context, screen.tracks[1], folder));
    drag (screen.tracks[0], folder, closedHeight - closedHeight / 4);
    CHECK_FALSE (phazite::isInside (screen.context, screen.tracks[0], folder));
    CHECK (order() == Tracks { folder, screen.tracks[2], screen.tracks[1], screen.tracks[0] });
}

TEST_CASE ("A double-click low on a header, and another in the same place, folds a row and opens it again, and leaves what came under "
           "the pointer as it was")
{
    // A row it makes shorter leaves the pointer over what follows it, which the second double-click took in its place: a folder
    // opened so shrank its first track as the user meant to close it again, a lane folded, and the last track's added two more.
    PlaylistScreen screen;
    auto& song = screen.getSong();
    const auto folder = phazite::groupIntoFolder (song, { screen.tracks[1], screen.tracks[2] }, nullptr);
    screen.addClip (1, 0.0, 4.0);
    phazite::showAutomationLane (screen.context, phazite::getVolume (screen.context, screen.tracks[2]).getRef());
    phazite::setCollapsed (screen.context, folder, true);
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (screen.playlist);
    using Tracks = std::vector<phazite::TrackID>;
    const auto selected = [&screen] { return screen.context.getSongSelection().getTracks(); };
    // On the plain part of what follows it too: right of an empty lane's button, which names its parameter, left of the switches.
    const auto placeLowOn = [&screen] (phazite::TrackID track)
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == track)
                return screen.playlist.getLocalPoint (header, juce::Point<int> (header->getWidth() * 5 / 8, header->getHeight() - 8));

        FAIL ("no header for the track");
        return juce::Point<int>();
    };
    const auto doubleClick = [&mouse] (juce::Point<int> at)
    {
        mouse.doubleClick (at);
        phazite::test::dispatchPendingMessages();
    };
    const auto isFolded = [&song] (phazite::TrackID track) { return phazite::isCollapsed (song, track); };

    const auto lowOnFolder = placeLowOn (folder);

    // What it is for is what is selected, never the track it hides.
    for (const auto closed : { false, true, false })
    {
        doubleClick (lowOnFolder);
        CHECK (isFolded (folder) == closed);
        CHECK_FALSE (isFolded (screen.tracks[1]));
        CHECK (selected() == Tracks { folder });
    }

    // Elsewhere on the row that is there now, it is that row's.
    doubleClick (placeLowOn (screen.tracks[1]));
    CHECK (isFolded (screen.tracks[1]));
    CHECK_FALSE (isFolded (folder));

    // A track the same, over the folder under it; one with a lane, over the lane's header; and the last one, over the space under
    // it, where a double-click adds a track.
    const auto lowOnTrack = placeLowOn (screen.tracks[0]);

    for (const auto collapsed : { true, false, true })
    {
        doubleClick (lowOnTrack);
        CHECK (isFolded (screen.tracks[0]) == collapsed);
        CHECK_FALSE (isFolded (folder));
        CHECK (selected() == Tracks { screen.tracks[0] });
    }

    for (const auto withLane : { true, false })
    {
        CAPTURE (withLane);

        if (! withLane)
            phazite::removeAutomationLane (screen.context, phazite::getVolume (screen.context, screen.tracks[2]).getRef());

        phazite::test::dispatchPendingMessages();
        const auto lowOnLast = placeLowOn (screen.tracks[2]);

        for (const auto collapsed : { true, false })
        {
            doubleClick (lowOnLast);
            CHECK (isFolded (screen.tracks[2]) == collapsed);
            CHECK (phazite::getAllPlaylistTracks (screen.context).size() == 4);
            CHECK (selected() == Tracks { screen.tracks[2] });

            if (withLane)
                CHECK_FALSE (phazite::getAutomationLanes (screen.context, screen.tracks[2])[0].collapsed);
        }
    }

    // Nor does one whose mouse trembles add one; and with the mouse moved off and back, a double-click there does again.
    const auto lowOnLast = placeLowOn (screen.tracks[2]);
    doubleClick (lowOnLast);
    REQUIRE (isFolded (screen.tracks[2]));

    for (int i = 0; i < 2; ++i)
    {
        mouse.press (lowOnLast);
        mouse.dragTo (lowOnLast.translated (1, 0));
        mouse.release();
    }

    mouse.pause();
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (isFolded (screen.tracks[2]));
    CHECK (phazite::getAllPlaylistTracks (screen.context).size() == 4);
    doubleClick (lowOnLast);
    REQUIRE (isFolded (screen.tracks[2]));
    mouse.moveTo (lowOnLast.translated (-40, 0));
    mouse.moveTo (lowOnLast);
    doubleClick (lowOnLast);
    CHECK (phazite::getAllPlaylistTracks (screen.context).size() == 5);

    // The row moved meanwhile, the pointer is on another: that one's.
    phazite::moveTracksTo (screen.context, { screen.tracks[0] }, folder, phazite::TrackDrop::after);
    phazite::test::dispatchPendingMessages();
    doubleClick (lowOnTrack);
    CHECK (isFolded (screen.tracks[0]));
}

TEST_CASE ("A folder's row is sized by its edge only while it is closed over clips, and Alt and a click there give it its first height")
{
    PlaylistScreen screen;
    const auto folder = phazite::groupIntoFolder (screen.getSong(), { screen.tracks[1] }, nullptr);
    screen.addClip (1, 0.0, 4.0);
    phazite::test::dispatchPendingMessages();
    const auto header = [&screen, folder]
    {
        for (auto* each : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (each->getTrack() == folder)
                return each;

        return static_cast<phazite::ui::TrackHeader*> (nullptr);
    };
    phazite::test::Mouse mouse (screen.playlist);
    const auto edge = [&screen, &header]
    { return screen.playlist.getLocalPoint (header(), juce::Point<int> (header()->getWidth() / 2, header()->getHeight() - 2)); };
    const auto dragEdge = [&mouse, &edge] (int by)
    {
        const auto from = edge();
        mouse.moveTo (from);
        mouse.press (from);
        mouse.dragTo (from.translated (0, by));
        mouse.release();
        mouse.pause();
        phazite::test::dispatchPendingMessages();
    };

    // Open, it is thin, and its edge is a header's like any other part: no pointer to size it with.
    REQUIRE (header() != nullptr);
    REQUIRE (header()->getHeight() == phazite::ui::TrackHeight::collapsed);
    mouse.moveTo (edge());
    CHECK (header()->getMouseCursor() == juce::MouseCursor (juce::MouseCursor::NormalCursor));

    phazite::setCollapsed (screen.context, folder, true);
    phazite::test::dispatchPendingMessages();
    constexpr auto initial = phazite::ui::TrackHeight::folder;
    REQUIRE (header()->getHeight() == initial);
    mouse.moveTo (edge());
    CHECK (header()->getMouseCursor() == juce::MouseCursor (juce::MouseCursor::UpDownResizeCursor));

    for (const auto reset : { &phazite::test::Mouse::click, &phazite::test::Mouse::doubleClick })
    {
        dragEdge (30);
        CHECK (header()->getHeight() == initial + 30);
        (mouse.*reset) (edge(), reset == &phazite::test::Mouse::click ? juce::ModifierKeys::altModifier : juce::ModifierKeys());
        phazite::test::dispatchPendingMessages();
        CHECK (header()->getHeight() == initial);
    }
}

TEST_CASE ("Clips in a collapsed folder, dragged with others, move with them in time, and none of them to another track")
{
    // They stayed behind as the rest moved along the song, and went to the first track as the rest moved down by one (2026-12-22).
    PlaylistScreen screen;
    auto& song = screen.getSong();
    const auto shown = screen.addClip (0, 4.0, 4.0), hidden = screen.addClip (2, 0.0, 4.0);
    const auto folder = phazite::groupIntoFolder (song, { screen.tracks[2] }, nullptr);
    phazite::setCollapsed (screen.context, folder, true);
    song.getHistory().clear();
    screen.context.getSongSelection().selectOnly (shown);
    screen.context.getSongSelection().add (hidden);
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (*screen.lanes);
    const auto trackOf = [&song] (phazite::ClipID clip) { return phazite::getClipValue (song, clip)->track; };
    const auto from = screen.boundsOf (shown).getCentre().translated (0, screen.boundsOf (shown).getHeight() / 4);
    const auto along = juce::roundToInt (4.0 * screen.playlist.getView().pixelsPerBeat);

    // Down by a row alone, nothing moves; along the song, both do, and down with that they stay on their tracks.
    mouse.press (from);
    mouse.dragTo (from.translated (0, phazite::ui::TrackHeight::standard));
    CHECK (screen.startOf (shown) == doctest::Approx (4.0));
    CHECK (trackOf (shown) == screen.tracks[0]);
    CHECK (trackOf (hidden) == screen.tracks[2]);
    mouse.dragTo (from.translated (along, phazite::ui::TrackHeight::standard));
    CHECK (screen.startOf (shown) == doctest::Approx (8.0));
    CHECK (screen.startOf (hidden) == doctest::Approx (4.0));
    CHECK (trackOf (shown) == screen.tracks[0]);
    CHECK (trackOf (hidden) == screen.tracks[2]);
    mouse.release();
    mouse.pause();
    phazite::test::dispatchPendingMessages();
    CHECK (song.getHistory().getUndoName() == juce::String ("Move Clips"));
    phazite::undo (song);
    CHECK (screen.startOf (shown) == doctest::Approx (4.0));
    CHECK (screen.startOf (hidden) == doctest::Approx (0.0));
}

TEST_CASE ("A drum pad's own track is a thin row that names its sampler's track, and a thin row has no arm switch until it has an input")
{
    // The owner, 2026-12-22: a pad's track looked like an empty one waiting for clips, and a reverb's offered to record.
    PlaylistScreen screen;
    auto& song = screen.getSong();
    phazite::setTrackName (song, screen.tracks[0], "Beat");
    const auto sampler = phazite::test::setOwnInstrument (song, screen.tracks[0], "phaziteDrums");
    const auto pad = phazite::givePadItsOwnTrack (song, sampler, 36);
    REQUIRE (pad.isValid());
    phazite::setTrackName (song, pad, "Kick");
    phazite::addSendTo (screen.context, screen.tracks[0], screen.tracks[2]);
    phazite::test::dispatchPendingMessages();
    constexpr auto thin = phazite::ui::TrackHeight::collapsed, standard = phazite::ui::TrackHeight::standard;
    const auto headerOf = [&screen] (phazite::TrackID track) -> phazite::ui::TrackHeader&
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == track)
                return *header;

        FAIL ("no header for the track");
        return *phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist)[0];
    };
    // As a row shows what can be done with its track: under the pointer.
    phazite::test::Mouse mouse (screen.playlist);
    const auto showsArm = [&] (phazite::TrackID track)
    {
        mouse.moveTo (screen.playlist.getLocalPoint (&headerOf (track), juce::Point<int> (headerOf (track).getWidth() / 2, 10)));
        return phazite::test::findAll<phazite::ui::ArmButton> (headerOf (track)).getFirst()->isVisible();
    };

    CHECK (headerOf (pad).getHeight() == thin);
    CHECK (headerOf (pad).getTitle() == "Kick (pad of Beat)");
    CHECK (headerOf (screen.tracks[2]).getHeight() == thin);
    CHECK (headerOf (screen.tracks[0]).getHeight() == standard);

    // Neither has an arm switch, thin or taller, where an empty track has; with an input, each is a track like any other.
    CHECK_FALSE (showsArm (pad));
    CHECK_FALSE (showsArm (screen.tracks[2]));
    CHECK (showsArm (screen.tracks[1]));
    phazite::ui::setShownTrackHeight (screen.context, screen.tracks[2], standard);
    phazite::test::dispatchPendingMessages();
    CHECK (headerOf (screen.tracks[2]).getHeight() == standard);
    CHECK_FALSE (showsArm (screen.tracks[2]));

    for (const auto track : { pad, screen.tracks[2] })
    {
        phazite::setTrackInput (screen.context, track, "1");
        phazite::test::dispatchPendingMessages();
        CHECK (headerOf (track).getHeight() == standard);
        CHECK (showsArm (track));
    }
}

TEST_CASE ("A track that only takes in others is a thin row with an arrow, in the song's order, which its first clip makes a row like any "
           "other, and which a double-click gives a height of its own")
{
    PlaylistScreen screen;
    auto& song = screen.getSong();
    const auto track = screen.tracks[1];
    const auto header = [&screen, track]
    {
        for (auto* each : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (each->getTrack() == track)
                return each;

        return static_cast<phazite::ui::TrackHeader*> (nullptr);
    };
    REQUIRE (header() != nullptr);
    phazite::setTrackName (song, track, "Reverb");
    phazite::test::dispatchPendingMessages();
    constexpr auto thin = phazite::ui::TrackHeight::collapsed, standard = phazite::ui::TrackHeight::standard;
    CHECK (header()->getHeight() == standard);
    CHECK (header()->getTitle() == "Reverb");
    const auto before = screen.window.paintEverything (juce::SoftwareImageType());

    // Another sends to it: thin at once, and it says what it is; Undo makes it a row again, painted as it was.
    phazite::addSendTo (screen.context, screen.tracks[0], track);
    phazite::test::dispatchPendingMessages();
    CHECK (header()->getHeight() == thin);
    CHECK (header()->getTitle() != "Reverb");
    CHECK (header()->getTitle().contains ("Reverb"));
    phazite::undo (song);
    phazite::test::dispatchPendingMessages();
    CHECK (header()->getHeight() == standard);
    CHECK (header()->getTitle() == "Reverb");
    CHECK (countChanged (before, screen.window.paintEverything (juce::SoftwareImageType()), before.getBounds()) == 0);
    phazite::redo (song);
    phazite::test::dispatchPendingMessages();
    REQUIRE (header()->getHeight() == thin);

    // It stays where it is among the tracks.
    std::vector<phazite::TrackID> order;

    for (const auto& row : phazite::getPlaylistRows (screen.context))
        order.push_back (row.id);

    CHECK (order == screen.tracks);

    // Its first clip, an instrument, or its last sender gone: a row like any other; and thin again as they go.
    {
        const phazite::UndoStep step (song, "Add Clip");
        screen.addClip (1, 0.0, 4.0);
    }

    phazite::test::dispatchPendingMessages();
    CHECK (header()->getHeight() == standard);
    phazite::undo (song);
    phazite::test::dispatchPendingMessages();
    CHECK (header()->getHeight() == thin);
    const auto synth = phazite::test::setOwnInstrument (song, track, "phaziteSynth");
    phazite::test::dispatchPendingMessages();
    CHECK (header()->getHeight() == standard);
    phazite::removeDevice (song, synth);
    phazite::test::dispatchPendingMessages();
    CHECK (header()->getHeight() == thin);

    // Collapse All leaves it as thin as the others, and Expand All as thin as it was.
    phazite::toggleAllRowsCollapsed (song);
    phazite::test::dispatchPendingMessages();
    CHECK (header()->getHeight() == thin);
    CHECK_FALSE (phazite::isAnyRowExpanded (song));
    phazite::toggleAllRowsCollapsed (song);
    phazite::test::dispatchPendingMessages();
    CHECK (header()->getHeight() == thin);

    // An edge dragged a few pixels, and Shorter Tracks, leave it as it is: collapsed by accident, it wouldn't grow with its
    // first clip. Dragged further, it has a height of its own.
    phazite::ui::setShownTrackHeight (screen.context, track, thin + 3);
    CHECK_FALSE (phazite::isCollapsed (song, track));
    phazite::ui::resizeTracks (screen.context, screen.tracks, -phazite::ui::TrackHeight::step);
    CHECK_FALSE (phazite::isCollapsed (song, track));
    {
        const auto edgeAt = [&]
        { return screen.playlist.getLocalPoint (header(), juce::Point<int> (header()->getWidth() / 2, header()->getHeight() - 2)); };
        phazite::test::Mouse edge (screen.playlist);
        const auto pressed = edgeAt();
        edge.press (pressed);
        edge.dragTo (pressed.translated (0, 2));
        edge.dragTo (pressed.translated (0, 1));
        edge.release();
        edge.pause();
    }
    phazite::test::dispatchPendingMessages();
    CHECK (header()->getHeight() == thin);
    CHECK_FALSE (phazite::isCollapsed (song, track));
    {
        const phazite::UndoStep step (song, "Add Clip");
        screen.addClip (1, 0.0, 4.0);
    }
    phazite::test::dispatchPendingMessages();
    CHECK (header()->getHeight() == standard);
    phazite::undo (song);
    phazite::test::dispatchPendingMessages();
    REQUIRE (header()->getHeight() == thin);

    // A double-click gives it a row's height, another collapses it, and a third gives it that height back; none an undo step.
    const auto steps = song.getHistory().getUndoName();
    phazite::test::Mouse mouse (screen.playlist);
    const auto doubleClick = [&]
    {
        mouse.doubleClick (screen.playlist.getLocalPoint (header(), header()->getLocalBounds().getCentre()));
        phazite::test::dispatchPendingMessages();
    };
    doubleClick();
    CHECK (header()->getHeight() == standard);
    doubleClick();
    CHECK (header()->getHeight() == thin);
    doubleClick();
    CHECK (header()->getHeight() == standard);
    CHECK (song.getHistory().getUndoName() == steps);
}

TEST_CASE ("The button over the track headers, and Alt+U, collapse every track and lane, and expand them all again")
{
    PlaylistScreen screen;
    phazite::showAutomationLane (screen.context, phazite::getVolume (screen.context, screen.tracks[0]).getRef());
    phazite::test::dispatchPendingMessages();
    auto* button = phazite::test::findComponentWithTitle (screen.playlist, "Collapse all");
    REQUIRE (button != nullptr);
    CHECK (button->isShowing());

    phazite::test::Mouse mouse (*button);
    mouse.click (button->getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();

    for (const auto track : screen.tracks)
        CHECK (phazite::isCollapsed (screen.getSong(), track));

    CHECK (phazite::getAutomationLanes (screen.context, screen.tracks[0])[0].collapsed);
    CHECK (phazite::test::findComponentWithTitle (screen.playlist, "Expand all") == button);
    CHECK (phazite::getCurrentName (*screen.registry.find ("track.collapseAll")) == juce::String ("Expand All"));
    CHECK_FALSE (screen.getSong().getHistory().canUndo()); // view state

    // Alt+U, as in Ableton Live.
    screen.window.pressKey (juce::KeyPress ('u', juce::ModifierKeys::altModifier, 0));
    screen.window.releaseKeys();
    phazite::test::dispatchPendingMessages();

    for (const auto track : screen.tracks)
        CHECK_FALSE (phazite::isCollapsed (screen.getSong(), track));

    CHECK_FALSE (phazite::getAutomationLanes (screen.context, screen.tracks[0])[0].collapsed);
    CHECK (phazite::test::findComponentWithTitle (screen.playlist, "Collapse all") == button);
}

TEST_CASE ("With FL Studio's keymap, a click on empty space places the last clip used, and right-click deletes it")
{
    PlaylistScreen screen;
    screen.commands.setKeymap (*phazite::ui::Keymap::findBuiltIn ("FL Studio"));
    const auto clip = screen.addClip (0, 0.0, 4.0);
    phazite::test::dispatchPendingMessages();
    screen.selection.selectOnly (clip); // the clip used last
    phazite::test::dispatchPendingMessages();

    phazite::test::Mouse mouse (*screen.lanes);
    mouse.click (screen.at (8.05, 1));
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.getClipStarts (1).size() == 1);
    CHECK (screen.getClipStarts (1)[0] == doctest::Approx (8.0).epsilon (0.01)); // from the grid line before the click

    mouse.click (screen.at (9.0, 1), juce::ModifierKeys::rightButtonModifier);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getClipStarts (1).empty());

    // In Phazite's own keymap, a click on empty space selects the track, and places nothing.
    screen.commands.setKeymap (*phazite::ui::Keymap::findBuiltIn ("Phazite"));
    mouse.click (screen.at (8.05, 1));
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getClipStarts (1).empty());
    CHECK (screen.selection.isSelected (screen.tracks[1]));
}

#if JUCE_WINDOWS
TEST_CASE ("With FL Studio's keymap, a click places the clip selected just before, also while another thread's wake-up is late")
{
    // As CI once saw: the selection's change message, which tells the playlist which clip was used last, queued behind
    // another thread's message whose wake-up wasn't posted yet, so it got none of its own, and the click came first.
    PlaylistScreen screen;
    screen.commands.setKeymap (*phazite::ui::Keymap::findBuiltIn ("FL Studio"));
    const auto clip = screen.addClip (0, 0.0, 4.0);
    auto lateWakeUp = phazite::test::queueWithoutWakeUp (100); // delivers what is waiting first
    screen.selection.selectOnly (clip);
    phazite::test::dispatchPendingMessages();

    phazite::test::Mouse mouse (*screen.lanes);
    mouse.click (screen.at (8.05, 1));
    lateWakeUp.join(); // before this was fixed, the selection's message came only after this
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.getClipStarts (1).size() == 1);
    CHECK (screen.getClipStarts (1)[0] == doctest::Approx (8.0).epsilon (0.01));
}
#endif

TEST_CASE ("With FL Studio's keymap, a selected time range loops while it is selected")
{
    PlaylistScreen screen;
    screen.commands.setKeymap (*phazite::ui::Keymap::findBuiltIn ("FL Studio"));
    screen.addClip (0, 0.0, 16.0);
    phazite::test::dispatchPendingMessages();

    // Ctrl+drag along the ruler selects that time on every track, as FL Studio's timeline selection does (over the tracks it
    // selects clips: EditorToolTests.cpp), and it loops, played from its start.
    phazite::test::Mouse mouse (*screen.lanes);
    auto* ruler = phazite::test::findComponentWithTitle (screen.playlist, "Timeline");
    REQUIRE (ruler != nullptr);
    phazite::test::Mouse along (*ruler);
    const auto on = [&] (double beat) { return juce::Point<int> (screen.at (beat, 0).x, ruler->getHeight() - 4); };
    along.press (on (20.0), juce::ModifierKeys::commandModifier);
    along.dragTo (on (28.0));
    along.release();
    phazite::test::dispatchPendingMessages();
    REQUIRE_FALSE (screen.range.isEmpty());
    CHECK (screen.range.getTracks() == screen.tracks);
    CHECK (phazite::getPlayStart (screen.context).inBeats() == doctest::Approx (20.0));
    CHECK (phazite::isLoopOn (screen.getSong()));
    CHECK_FALSE (phazite::doesLoopFollowSong (screen.getSong()));
    const auto loop = phazite::getLoopBeats (screen.getSong());
    CHECK (loop.getStart().inBeats() == doctest::Approx (screen.range.getRange().getStart().inBeats()));
    CHECK (loop.getEnd().inBeats() == doctest::Approx (screen.range.getRange().getEnd().inBeats()));

    // Without a selection, the song loops again.
    mouse.click (screen.at (2.0, 2), juce::ModifierKeys::commandModifier);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.range.isEmpty());
    CHECK (phazite::doesLoopFollowSong (screen.getSong()));
    CHECK (phazite::getLoopBeats (screen.getSong()).getEnd().inBeats() == doctest::Approx (16.0));

    // A loop drawn in the lane, then another time drawn with Ctrl and Escape in the middle of it: the first loops again, and
    // goes on looping once the selection's messages come; what was selected is selected again.
    screen.selection.selectOnly (screen.tracks[1]);
    phazite::loopRange (screen.context, { beats (4.0), beats (8.0) });
    phazite::test::dispatchPendingMessages();
    along.press (on (20.0), juce::ModifierKeys::commandModifier);
    along.dragTo (on (28.0));
    phazite::test::dispatchPendingMessages();
    REQUIRE_FALSE (screen.range.isEmpty());
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    along.release();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.range.isEmpty());
    CHECK (screen.selection.isSelected (screen.tracks[1]));
    REQUIRE (phazite::getLoop (screen.context).has_value());
    CHECK (phazite::getLoop (screen.context)->getStart() == beats (4.0));
    CHECK (phazite::getLoop (screen.context)->getEnd() == beats (8.0));
}

TEST_CASE ("With FL Studio's keymap, another project keeps its own loop as the time range selected in the one before goes")
{
    const auto other = phazite::createSong(); // outlives the screen, which shows it at the end
    const phazite::BeatRange range (beats (4.0), beats (12.0));
    phazite::loopBeats (*other, range);

    PlaylistScreen screen;
    screen.commands.setKeymap (*phazite::ui::Keymap::findBuiltIn ("FL Studio"));
    screen.addClip (0, 0.0, 16.0);
    screen.range.set (range, screen.tracks);
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getLoop (screen.context) == range);

    // The other loops the same bars, on purpose.
    setSong (screen.context, other.get());
    phazite::test::dispatchPendingMessages();
    CHECK (screen.range.isEmpty());
    CHECK (phazite::getLoop (screen.context) == range);
    CHECK_FALSE (phazite::doesLoopFollowSong (*other));
}

TEST_CASE ("With FL Studio's keymap, Ctrl+B repeats a selected time range, and the loop follows it")
{
    PlaylistScreen screen;
    phazite::addSelectionCommands (screen.registry, screen.selection, screen.range, &screen.context);
    screen.commands.setKeymap (*phazite::ui::Keymap::findBuiltIn ("FL Studio"));
    screen.addClip (0, 0.0, 4.0);
    phazite::test::dispatchPendingMessages();

    // Two bars on the first two tracks; in this keymap the range loops while it is selected.
    screen.range.set ({ beats (0.0), beats (8.0) }, { screen.tracks[0], screen.tracks[1] });
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::isLoopOn (screen.getSong()));

    screen.window.pressKey (juce::KeyPress::createFromDescription ("command + B"));
    phazite::test::dispatchPendingMessages();

    // What was in the range is there again right after it, the range is the copy, and the loop went with it.
    const auto starts = screen.getClipStarts (0);
    REQUIRE (starts.size() == 2);
    CHECK (starts[1] == doctest::Approx (8.0));
    CHECK (screen.getClipStarts (1).empty());
    CHECK (screen.getSong().getHistory().getUndoName() == juce::String ("Duplicate Range"));
    CHECK (screen.range.getRange().getStart().inBeats() == doctest::Approx (8.0));
    CHECK (screen.range.getRange().getEnd().inBeats() == doctest::Approx (16.0));
    const auto loop = phazite::getLoopBeats (screen.getSong());
    CHECK (loop.getStart().inBeats() == doctest::Approx (8.0));
    CHECK (loop.getEnd().inBeats() == doctest::Approx (16.0));

    // Undo takes the copy back and puts the range back, and the loop follows the range there.
    phazite::undo (screen.getSong());
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getClipStarts (0).size() == 1);
    CHECK (screen.range.getRange().getStart().inBeats() == doctest::Approx (0.0));
    CHECK (screen.range.getRange().getEnd().inBeats() == doctest::Approx (8.0));
    const auto loopAfterUndo = phazite::getLoopBeats (screen.getSong());
    CHECK (loopAfterUndo.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (loopAfterUndo.getEnd().inBeats() == doctest::Approx (8.0));
}

TEST_CASE (
    "The playlist's vertical scroll bar shows only while its tracks don't fit, thin, over the lanes' edge, and the time line has no other")
{
    PlaylistScreen screen;                      // three tracks, which fit
    CHECK (screen.playlist.getFollow().isOn()); // unlike the piano roll
    juce::ScrollBar* vertical = nullptr;

    for (auto* bar : phazite::test::findAll<juce::ScrollBar> (screen.playlist))
        if (bar->isVertical() && bar->getParentComponent() == &screen.playlist)
            vertical = bar;

    REQUIRE (vertical != nullptr);
    CHECK_FALSE (vertical->isVisible());
    CHECK (screen.lanesArea().getRight() == screen.playlist.getWidth());

    // The overview of the song along the time bar's top scrolls the time line, as FL Studio's: no scroll bar under the lanes.
    for (auto* bar : phazite::test::findAll<juce::ScrollBar> (screen.playlist))
        if (! bar->isVertical())
            CHECK_FALSE (bar->isVisible());

    // Tracks that don't fit: the bar shows over the lanes' right edge, thin, and the lanes keep their whole width; it is drawn in
    // front of them, over a see-through track.
    phazite::ensureTracks (screen.getSong(), 30);
    phazite::test::dispatchPendingMessages();
    CHECK (vertical->isVisible());
    CHECK (screen.lanesArea().getRight() == screen.playlist.getWidth());
    CHECK (vertical->getWidth() == phazite::ui::ScrollTint::overlayWidth);
    CHECK (vertical->getRight() == screen.lanesArea().getRight());
    CHECK (vertical->getY() == screen.lanesArea().getY());
    CHECK (screen.playlist.getIndexOfChildComponent (vertical)
           > screen.playlist.getIndexOfChildComponent (screen.lanes->getParentComponent()));
    CHECK_FALSE (vertical->findColour (juce::ScrollBar::trackColourId).isTransparent());
    CHECK (vertical->findColour (juce::ScrollBar::thumbColourId).getAlpha() < 255);

    std::vector<phazite::TrackID> added;

    for (const auto track : phazite::getTrackIDs (screen.getSong()))
        if (std::find (screen.tracks.begin(), screen.tracks.end(), track) == screen.tracks.end())
            added.push_back (track);

    phazite::deleteTracks (screen.getSong(), added, nullptr);

    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (vertical->isVisible());
    CHECK (screen.lanesArea().getRight() == screen.playlist.getWidth());
}

TEST_CASE (
    "The overview along the time bar's top shows the whole song; its thumb drags to scroll, its end to zoom, a press elsewhere goes there")
{
    PlaylistScreen screen;
    REQUIRE (screen.addClip (0, 0.0, 4.0).isValid());
    REQUIRE (screen.addClip (2, 32.0, 4.0).isValid());
    phazite::test::dispatchPendingMessages();

    auto* overview = phazite::test::findComponentWithTitle (screen.playlist, "Overview");
    REQUIRE (overview != nullptr);
    CHECK (overview->getY() < screen.lanesArea().getY());
    CHECK (overview->getX() == screen.lanesArea().getX());
    CHECK (overview->getRight() == screen.lanesArea().getRight());

    // The time line's range and the part in view, as its hidden scroll bar keeps them: where the overview puts its thumb.
    juce::ScrollBar* timeline = nullptr;

    for (auto* bar : phazite::test::findAll<juce::ScrollBar> (screen.playlist))
        if (! bar->isVertical() && bar->getParentComponent() == &screen.playlist)
            timeline = bar;

    REQUIRE (timeline != nullptr);
    const auto xFor = [&] (double beat)
    {
        const auto whole = timeline->getRangeLimit();
        return (float) ((beat - whole.getStart()) / whole.getLength() * overview->getWidth());
    };

    // Dragging the thumb scrolls the playlist along.
    phazite::test::Mouse mouse (*overview);
    const auto startBefore = screen.playlist.getView().start.inBeats();
    const auto view = timeline->getCurrentRange();
    const auto middle = juce::Point<int> (juce::roundToInt (xFor (view.getStart() + view.getLength() / 2.0)), overview->getHeight() / 2);
    mouse.press (middle);
    mouse.dragTo (middle + juce::Point<int> (20, 0));
    mouse.release();
    CHECK (screen.playlist.getView().start.inBeats() > startBefore);

    // Dragging its right end zooms out, its left end staying where it was.
    const auto zoomBefore = screen.playlist.getView().pixelsPerBeat;
    const auto startNow = screen.playlist.getView().start.inBeats();
    const auto end = juce::Point<int> (juce::roundToInt (xFor (timeline->getCurrentRange().getEnd())), overview->getHeight() / 2);
    mouse.press (end);
    mouse.dragTo (end + juce::Point<int> (30, 0));
    mouse.release();
    CHECK (screen.playlist.getView().pixelsPerBeat < zoomBefore);
    // On the whole pixel nearest it at the new zoom (TimelineEditor::setViewStart()).
    CHECK (std::abs (screen.playlist.getView().start.inBeats() - startNow) * screen.playlist.getView().pixelsPerBeat <= 0.5);

    // A press away from the thumb brings that part of the song into view, centred.
    const auto far = juce::Point<int> (overview->getWidth() - 4, overview->getHeight() / 2);
    const auto beatThere =
        timeline->getRangeLimit().getStart() + (double) far.x / overview->getWidth() * timeline->getRangeLimit().getLength();
    mouse.click (far);
    const auto shown = timeline->getCurrentRange();
    CHECK (shown.contains (beatThere));
}

TEST_CASE ("The overview's thumb or its end, dragged far past the strip's end, stops at the time line's end")
{
    // The owner, 2026-11-06: dragged off the screen, the view ran on, each move of the mouse further than the one before,
    // until its beats were so far out that the ruler's loop never ended, and Phazite froze.
    PlaylistScreen screen;
    REQUIRE (screen.addClip (0, 0.0, 4.0).isValid());
    REQUIRE (screen.addClip (2, 32.0, 4.0).isValid());
    phazite::test::dispatchPendingMessages();

    auto* overview = phazite::test::findComponentWithTitle (screen.playlist, "Overview");
    REQUIRE (overview != nullptr);
    juce::ScrollBar* timeline = nullptr;

    for (auto* bar : phazite::test::findAll<juce::ScrollBar> (screen.playlist))
        if (! bar->isVertical() && bar->getParentComponent() == &screen.playlist)
            timeline = bar;

    REQUIRE (timeline != nullptr);
    const auto whole = timeline->getRangeLimit();
    const auto xFor = [&] (double beat) { return juce::roundToInt ((beat - whole.getStart()) / whole.getLength() * overview->getWidth()); };

    // The thumb, carried as far as forty strips past the strip's end, a step at a time, as a pointer dragged off the screen
    // goes: the part in view ends where the time line does, which doesn't grow.
    phazite::test::Mouse mouse (*overview);
    const auto view = timeline->getCurrentRange();
    const juce::Point<int> thumb (xFor (view.getStart() + view.getLength() / 2.0), overview->getHeight() / 2);
    mouse.press (thumb);

    for (int step = 1; step <= 40; ++step)
        mouse.dragTo (thumb + juce::Point<int> (step * overview->getWidth(), 0));

    REQUIRE (screen.playlist.getView().start.inBeats() < whole.getEnd());
    mouse.release();
    CHECK (timeline->getCurrentRange().getEnd() == doctest::Approx (whole.getEnd()));
    CHECK (timeline->getRangeLimit().getEnd() == doctest::Approx (whole.getEnd()));

    // Back at the start, its right end carried as far: it zooms out as far as the whole time line, no further.
    mouse.click ({ 1, overview->getHeight() / 2 });
    REQUIRE (timeline->getCurrentRange().getStart() == doctest::Approx (whole.getStart()));
    const juce::Point<int> end (xFor (timeline->getCurrentRange().getEnd()), overview->getHeight() / 2);
    mouse.press (end);

    for (int step = 1; step <= 40; ++step)
        mouse.dragTo (end + juce::Point<int> (step * overview->getWidth(), 0));

    REQUIRE (screen.playlist.getView().pixelsPerBeat >= phazite::ui::TimelineView::minPixelsPerBeat);
    mouse.release();
    CHECK (timeline->getCurrentRange().getEnd() <= whole.getEnd() + 1.0e-6);
    CHECK (timeline->getRangeLimit().getEnd() == doctest::Approx (whole.getEnd()));

    // And the window paints, its rulers too.
    CHECK (screen.window.paintEverything().isValid());
}

TEST_CASE ("Every clip shows in its track's color, and the rows themselves aren't colored")
{
    PlaylistScreen screen;
    REQUIRE (screen.addClip (0, 0.0, 4.0).isValid());
    phazite::test::dispatchPendingMessages();

    const auto clipComponents = phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist);
    REQUIRE (clipComponents.size() == 1);
    CHECK (clipComponents[0]->getColour()
           == phazite::ui::getTrackHue (phazite::getTrackColour (screen.getSong(), screen.tracks[0], 0), screen.playlist));

    // An empty stretch of an unselected track's row is the playlist's background, between grid lines.
    const auto image = screen.window.paintEverything();
    const auto point = screen.lanesArea().getPosition() + screen.at (10.37, 1);
    CHECK (image.getPixelAt (point.x, point.y) == phazite::ui::getPalette (screen.playlist).background);
}

TEST_CASE ("A clip fills its row down to the line under it, and the grid shows through it")
{
    // The owner, 2026-11-07: clips kept a wider gap under them than other DAWs do, and hid the grid, which shows through
    // automation lanes.
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 0.0, 8.0);
    const auto next = screen.addClip (1, 0.0, 8.0);
    phazite::test::dispatchPendingMessages();

    // From its row's top to the line under the row; the next track's clip starts right under that line.
    const auto bounds = screen.boundsOf (clip);
    CHECK (bounds.getY() == 0);
    CHECK (bounds.getBottom() == phazite::ui::TrackHeight::standard - 1);
    CHECK (screen.boundsOf (next).getY() == phazite::ui::TrackHeight::standard);

    // Its track's colour, see-through: over the row as it shows without a clip, and with the bar line at beat 4 through it.
    const auto image = screen.window.paintEverything();
    const auto lanesAt = screen.lanesArea().getPosition();
    const auto xOf = [&screen, lanesAt] (double beat)
    { return lanesAt.x + juce::roundToInt (screen.playlist.getView().beatToX (beats (beat))); };
    const auto y = lanesAt.y + screen.at (0.0, 0).y; // under its name
    const auto row = image.getPixelAt (xOf (10.37), y);
    const auto colour = phazite::ui::getTrackHue (phazite::getTrackColour (screen.getSong(), screen.tracks[0], 0), screen.playlist);
    const auto expected = row.overlaidWith (colour.withAlpha (phazite::ui::ClipTint::body));
    const auto shown = image.getPixelAt (xOf (2.37), y);
    CHECK (std::abs ((int) shown.getRed() - (int) expected.getRed()) <= 2);
    CHECK (std::abs ((int) shown.getGreen() - (int) expected.getGreen()) <= 2);
    CHECK (std::abs ((int) shown.getBlue() - (int) expected.getBlue()) <= 2);
    CHECK (image.getPixelAt (xOf (4.0), y) != shown);
}

TEST_CASE ("Clips side by side on a track have a line of what is behind them between them, not their two edges")
{
    // The owner, 2026-11-07: "the borders of the tracks, when sitting right next to each other, make that part of the border
    // look thick. maybe a 1 px line between would help?"
    PlaylistScreen screen;
    screen.addClip (0, 0.0, 4.0);
    screen.addClip (0, 4.0, 4.0);
    phazite::test::dispatchPendingMessages();

    const auto image = screen.window.paintEverything();
    const auto lanesAt = screen.lanesArea().getPosition();
    const auto y = lanesAt.y + screen.at (0.0, 0).y;
    const auto boundary = lanesAt.x + juce::roundToInt (screen.playlist.getView().beatToX (beats (4.0)));
    const auto colour = phazite::ui::getTrackHue (phazite::getTrackColour (screen.getSong(), screen.tracks[0], 0), screen.playlist);
    const auto row = image.getPixelAt (lanesAt.x + juce::roundToInt (screen.playlist.getView().beatToX (beats (10.37))), y);
    const auto near = [] (juce::Colour a, juce::Colour b)
    {
        return std::abs (a.getRed() - b.getRed()) <= 2 && std::abs (a.getGreen() - b.getGreen()) <= 2
               && std::abs (a.getBlue() - b.getBlue()) <= 2;
    };

    // The first clip's edge, then the row as it shows without a clip, then the second clip's edge.
    CHECK (near (image.getPixelAt (boundary - 2, y), colour));
    CHECK (near (image.getPixelAt (boundary - 1, y), row));
    CHECK (near (image.getPixelAt (boundary, y), colour));
}

TEST_CASE ("A closed folder's row shows its tracks' clips in their colors, with no components of its own, and an open one's none")
{
    PlaylistScreen screen;
    screen.addClip (1, 4.0, 4.0);
    const auto folder = phazite::groupIntoFolder (screen.getSong(), { screen.tracks[1] }, nullptr);
    REQUIRE (folder.isValid());
    phazite::setCollapsed (screen.context, folder, true);
    phazite::test::dispatchPendingMessages();

    // Only the folder's header shows of it: its track is hidden, and its clip has no component.
    const auto headers = phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist);
    auto* header = std::find_if (headers.begin(), headers.end(),
                                 [folder] (phazite::ui::TrackHeader* each) { return each->getTrack() == folder && each->isShowing(); });
    REQUIRE (header != headers.end());
    CHECK (phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist).isEmpty());
    CHECK ((*header)->getHeight() == phazite::ui::TrackHeight::folder); // shorter than a track's at first: it holds no clips

    // The row shows the clip, in its track's color, in the middle of its row (between grid lines); and nothing after it.
    const auto row = screen.lanes->getLocalArea (*header, (*header)->getLocalBounds());
    const auto image = screen.window.paintEverything();
    const auto lanesAt = screen.lanesArea().getPosition();
    const auto xOf = [&screen, lanesAt] (double beat)
    { return lanesAt.x + juce::roundToInt (screen.playlist.getView().beatToX (beats (beat))); };
    const auto y = lanesAt.y + row.getCentreY();
    const auto trackColour = phazite::ui::getTrackHue (phazite::getTrackRow (screen.context, screen.tracks[1])->colour, screen.playlist);
    const auto background = phazite::ui::getPalette (screen.playlist).background;
    const auto expected = background.overlaidWith (trackColour.withAlpha (phazite::ui::FolderTint::clip));
    const auto shown = image.getPixelAt (xOf (5.37), y);
    CHECK (std::abs ((int) shown.getRed() - (int) expected.getRed()) <= 2);
    CHECK (std::abs ((int) shown.getGreen() - (int) expected.getGreen()) <= 2);
    CHECK (std::abs ((int) shown.getBlue() - (int) expected.getBlue()) <= 2);
    CHECK (image.getPixelAt (xOf (10.37), y) == background);

    // The clip gone, there is nothing to show: a thin row; and as it was with the clip back.
    {
        const phazite::UndoStep step (screen.getSong(), "Delete Clip");
        phazite::deleteClips (screen.getSong(), phazite::getClips (screen.getSong(), screen.tracks[1]), false);
    }

    phazite::test::dispatchPendingMessages();
    CHECK ((*header)->getHeight() == phazite::ui::TrackHeight::collapsed);
    phazite::undo (screen.getSong());
    phazite::test::dispatchPendingMessages();
    CHECK ((*header)->getHeight() == phazite::ui::TrackHeight::folder);
    CHECK (countChanged (image, screen.window.paintEverything(), image.getBounds()) == 0);

    // Open, its track shows the clip right under it, and its own row is thin and shows its name alone.
    phazite::setCollapsed (screen.context, folder, false);
    phazite::test::dispatchPendingMessages();
    REQUIRE ((*header)->getHeight() == phazite::ui::TrackHeight::collapsed);
    CHECK (phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist).size() == 1);
    const auto open = screen.window.paintEverything();
    const auto thinRow = screen.lanes->getLocalArea (*header, (*header)->getLocalBounds());

    for (int i = thinRow.getY(); i < thinRow.getBottom() - 1; ++i) // but for its line
        CHECK (open.getPixelAt (xOf (5.37), lanesAt.y + i) == background);
}

TEST_CASE ("Only the clips in view have components, which come and go as the playlist scrolls and zooms")
{
    // A song much bigger than the playlist (docs/archive/performance-audit.md, section 8): its clips once all had components, each
    // moved at every step of a scroll, and all built again at each change of a clip.
    PlaylistScreen screen;
    screen.tracks = phazite::ensureTracks (screen.getSong(), 40);

    for (int track = 0; track < 40; ++track)
        for (int c = 0; c < 30; ++c)
            screen.addClip (track, c * 8.0 + 4.0, 4.0);

    // Two that overlap on the first track, one under the other: the second, made later, below.
    const auto first = screen.addClip (0, 0.0, 2.0);
    const auto second = screen.addClip (0, 1.0, 2.0);
    phazite::test::dispatchPendingMessages();

    const auto componentOf = [&screen] (phazite::ClipID clip) -> phazite::ui::ClipComponent*
    {
        for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (component->getClip() == clip)
                return component;

        return nullptr;
    };

    // Of 1202 clips, those that show: a few bars of the tracks in view, all bars of them once zoomed out.
    const auto checkOnlyInView = [&screen] (int most)
    {
        const auto components = phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist);
        CHECK_FALSE (components.isEmpty());
        CHECK (components.size() <= most);

        for (auto* component : components)
            CHECK (component->getParentComponent()->getLocalBounds().intersects (component->getBounds()));
    };

    checkOnlyInView (100);
    const auto lastTrackClips = phazite::getClips (screen.getSong(), screen.tracks[39]);
    REQUIRE_FALSE (lastTrackClips.empty());
    CHECK (componentOf (lastTrackClips.front()) == nullptr);
    REQUIRE (componentOf (first) != nullptr);
    REQUIRE (componentOf (second) != nullptr);
    CHECK (screen.lanes->getIndexOfChildComponent (componentOf (first)->getParentComponent()) >= 0);

    // Scrolled down to the last track: its clips have components, the first track's none, and a click finds what is there.
    phazite::test::Mouse mouse (*screen.lanes);
    const auto middle = screen.lanes->getLocalBounds().getCentre();

    for (int notch = 0; notch < 60; ++notch)
        mouse.wheel (middle, -(float) phazite::ui::wheelNotch);

    checkOnlyInView (100);
    CHECK (componentOf (first) == nullptr);
    auto* last = componentOf (lastTrackClips.front());
    REQUIRE (last != nullptr);
    mouse.click (screen.lanes->getLocalPoint (last, last->getLocalBounds().getCentre()));
    CHECK (screen.selection.isSelected (lastTrackClips.front()));

    // Back at the top, scrolled along so that only the second of the two that overlap shows, and back: the first comes
    // into view before the second in their layer, as the playlist lists them (where clips crossfade, the later shows over
    // the earlier), and stays there. A click in the lower half of the row finds the second.
    for (int notch = 0; notch < 60; ++notch)
        mouse.wheel (middle, (float) phazite::ui::wheelNotch);

    screen.playlist.setViewStart (phazite::BeatPosition::fromBeats (2.5));
    phazite::test::dispatchPendingMessages(); // what a jump leaves is made a turn of the message loop later (Playlist.h)
    CHECK (componentOf (first) == nullptr);
    CHECK (componentOf (second) != nullptr);
    screen.playlist.setViewStart ({});
    phazite::test::dispatchPendingMessages();
    auto* firstShown = componentOf (first);
    auto* secondShown = componentOf (second);
    REQUIRE (firstShown != nullptr);
    REQUIRE (secondShown != nullptr);
    REQUIRE (firstShown->getParentComponent() == secondShown->getParentComponent());
    const auto* layer = firstShown->getParentComponent();
    CHECK (layer->getIndexOfChildComponent (firstShown) < layer->getIndexOfChildComponent (secondShown));
    mouse.click (screen.at (1.5, 0) + juce::Point<int> (0, phazite::ui::TrackHeight::standard / 4));
    CHECK (screen.selection.isSelected (second));

    // Zoomed out, every clip of the tracks in view shows, the song's last ones too.
    screen.playlist.zoomToFit();
    phazite::test::dispatchPendingMessages();
    checkOnlyInView (400);

    for (const auto clip : phazite::getClips (screen.getSong(), screen.tracks[0]))
        CHECK (componentOf (clip) != nullptr);
}

TEST_CASE ("Clips that overlap on a track show one under another, and each is grabbed where it shows")
{
    // A two-bar clip and another a bar later on the first track, which play together: they used to show one over the other,
    // where only the later one could be grabbed.
    PlaylistScreen screen;
    const auto first = screen.addClip (0, 0.0, 8.0);
    const auto second = screen.addClip (0, 4.0, 8.0);
    const auto alone = screen.addClip (1, 0.0, 8.0);
    screen.getSong().getHistory().clear();
    phazite::test::dispatchPendingMessages();

    // The first, made first, above the second, a pixel apart, together as tall as a clip alone on its track.
    const auto top = screen.boundsOf (first), bottom = screen.boundsOf (second), whole = screen.boundsOf (alone);
    REQUIRE_FALSE (top.isEmpty());
    REQUIRE_FALSE (bottom.isEmpty());
    CHECK (top.getY() == 0);
    CHECK (bottom.getY() == top.getBottom() + 1);
    CHECK (bottom.getBottom() == phazite::ui::TrackHeight::standard - 1);
    CHECK (whole.getHeight() == phazite::ui::TrackHeight::standard - 1);

    // Where they overlap, each is clicked in its own half.
    phazite::test::Mouse mouse (*screen.lanes);
    const auto x = screen.at (6.0, 0).x;
    mouse.click ({ x, top.getCentreY() });
    mouse.pause();
    CHECK (screen.selection.isSelected (first));
    CHECK_FALSE (screen.selection.isSelected (second));
    mouse.click ({ x, bottom.getCentreY() });
    mouse.pause();
    CHECK (screen.selection.isSelected (second));
    CHECK_FALSE (screen.selection.isSelected (first));

    // The first, dragged from there, goes, and the second stays; still overlapping, each keeps its place.
    mouse.press ({ x, top.getCentreY() });
    mouse.dragTo ({ screen.at (8.0, 0).x, top.getCentreY() });
    mouse.dragTo ({ screen.at (10.0, 0).x, top.getCentreY() });
    mouse.release();
    mouse.pause();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.startOf (first) == doctest::Approx (4.0));
    CHECK (screen.startOf (second) == doctest::Approx (4.0));
    CHECK (screen.boundsOf (first).getY() == top.getY());
    CHECK (screen.boundsOf (second).getY() == bottom.getY());

    // Once they no longer overlap, each has the whole row again.
    phazite::moveClip (screen.context, second, phazite::BeatPosition::fromBeats (12.0), screen.tracks[0]);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.boundsOf (first).getHeight() == whole.getHeight());
    CHECK (screen.boundsOf (second).getHeight() == whole.getHeight());
}

TEST_CASE ("Dragging along the top of the ruler loops part of the song, and the loop's edges and middle change it")
{
    PlaylistScreen screen;
    screen.addClip (0, 0.0, 16.0); // four bars
    phazite::test::dispatchPendingMessages();

    auto* ruler = dynamic_cast<phazite::ui::TimelineRuler*> (phazite::test::findComponentWithTitle (screen.playlist, "Timeline"));
    REQUIRE (ruler != nullptr);
    const auto lane = ruler->getLoopLane().getCentreY(), lower = ruler->getHeight() - 4;
    const auto x = [&screen] (double beat) { return juce::roundToInt (screen.playlist.getView().beatToX (beats (beat))); };
    const auto isLoop = [&screen] (double start, double end)
    {
        const auto loop = phazite::getLoopBeatRange (screen.getSong());
        return loop.has_value() && std::abs (loop->first - start) < 1.0e-6 && std::abs (loop->second - end) < 1.0e-6;
    };

    phazite::test::Mouse mouse (*ruler);

    // A drag along the top loops what it covers, on the grid.
    mouse.press ({ x (4.1), lane });
    mouse.dragTo ({ x (8.1), lane });
    mouse.release();
    CHECK (isLoop (4.0, 8.0));
    CHECK_FALSE (phazite::doesLoopFollowSong (screen.getSong()));

    // Its end, then its middle.
    mouse.press ({ x (8.0), lane });
    mouse.dragTo ({ x (12.0), lane });
    mouse.release();
    CHECK (isLoop (4.0, 12.0));
    mouse.press ({ x (6.0), lane });
    mouse.dragTo ({ x (8.0), lane });
    mouse.release();
    CHECK (isLoop (6.0, 14.0));
    mouse.pause();

    // A click there turns looping off and on again; a double-click loops the whole song.
    mouse.click ({ x (20.0), lane });
    CHECK_FALSE (phazite::getLoopBeatRange (screen.getSong()).has_value());
    mouse.click ({ x (20.0), lane });
    CHECK (isLoop (6.0, 14.0));
    mouse.doubleClick ({ x (20.0), lane });
    CHECK (phazite::isLoopingSong (screen.getSong()));

    // Lower down, a click moves the playhead and leaves the loop alone; Ctrl+drag there makes a loop, as in FL Studio.
    mouse.click ({ x (3.0), lower });
    CHECK (screen.playlist.getPlayheadBeat().inBeats() == doctest::Approx (3.0));
    CHECK (phazite::isLoopingSong (screen.getSong()));
    mouse.press ({ x (1.0), lower }, juce::ModifierKeys::commandModifier);
    mouse.dragTo ({ x (2.0), lower });
    mouse.release();
    CHECK (isLoop (1.0, 2.0));
}

TEST_CASE ("While the song plays, the playlist turns the page at the playhead, until it is scrolled away until it plays again")
{
    PlaylistScreen screen;
    screen.addClip (0, 0.0, 256.0);
    screen.playlist.zoomTo ({ phazite::BeatPosition(), phazite::BeatPosition::fromBeats (16.0) });
    const auto viewStart = [&screen] { return screen.playlist.getView().start.inBeats(); };
    const auto playTo = [&screen] (double beat) { phazite::movePlayhead (screen.getSong(), beats (beat)); };

    phazite::playOrStop (screen.getSong());
    REQUIRE (phazite::isSongPlaying (screen.getSong()));

    // Past the right edge, the page turns.
    playTo (20.0);
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return viewStart() > 16.0; }));

    // Scrolled back while it plays (Shift and the wheel), the view stays there as the playhead plays on out of it.
    phazite::test::Mouse mouse (*screen.lanes);
    mouse.wheel ({ 10, 10 }, 1.0f, juce::ModifierKeys::shiftModifier);
    const auto scrolledTo = viewStart();
    REQUIRE (scrolledTo < 19.0);
    CHECK (screen.playlist.getFollow().isPaused());
    playTo (40.0);
    screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0); // a frame of the display, as the window shows one
    CHECK (viewStart() == doctest::Approx (scrolledTo));

    // Stopped and played again, from where it was moved to last, the view follows it there.
    phazite::playOrStop (screen.getSong());
    screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0); // a frame of the display, as the window shows one
    phazite::playOrStop (screen.getSong());
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return viewStart() > 30.0; }));
    CHECK_FALSE (screen.playlist.getFollow().isPaused());
    phazite::playOrStop (screen.getSong());
}

TEST_CASE ("Scrolling continuously, the playlist keeps the playhead in the middle while the song plays, once it gets there")
{
    PlaylistScreen screen;
    screen.addClip (0, 0.0, 256.0);
    screen.playlist.zoomTo ({ phazite::BeatPosition(), phazite::BeatPosition::fromBeats (16.0) });
    screen.playlist.setScrollingContinuously (true);
    const auto viewStart = [&screen] { return screen.playlist.getView().start.inBeats(); };
    const auto playTo = [&screen] (double beat) { phazite::movePlayhead (screen.getSong(), beats (beat)); };

    phazite::playOrStop (screen.getSong());
    REQUIRE (phazite::isSongPlaying (screen.getSong()));

    // Before the middle of the view (8 of its 16 beats), the playhead crosses it; after, the song scrolls under it, a pixel
    // at a time.
    playTo (3.0);
    screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0); // a frame of the display, as the window shows one
    CHECK (viewStart() == doctest::Approx (0.0));
    playTo (40.0);
    screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0);
    CHECK (viewStart() == doctest::Approx (32.0).epsilon (0.002));
    playTo (40.5);
    screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0);
    CHECK (viewStart() == doctest::Approx (32.5).epsilon (0.002));

    // Scrolled away while it plays, it stays there.
    phazite::test::Mouse mouse (*screen.lanes);
    mouse.wheel ({ 10, 10 }, 1.0f, juce::ModifierKeys::shiftModifier);
    const auto scrolledTo = viewStart();
    playTo (41.0);
    screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0); // a frame of the display, as the window shows one
    CHECK (viewStart() == doctest::Approx (scrolledTo));
    phazite::playOrStop (screen.getSong());
}

TEST_CASE ("Scrolling continuously, the playhead stays on one column while the song moves on by parts of a pixel")
{
    // The owner, 2026-11-07: the playhead jittered while the playlist followed it. With the time line an odd number of
    // pixels wide its middle was half a pixel in, and the playhead's place, rounded, went from one side of it to the other.
    PlaylistScreen screen;
    screen.addClip (0, 0.0, 256.0);

    if (screen.lanesArea().getWidth() % 2 == 0)
        screen.window.setSize (screen.window.getWidth() + 1, screen.window.getHeight());

    REQUIRE (screen.lanesArea().getWidth() % 2 == 1);
    screen.playlist.zoomTo ({ phazite::BeatPosition(), phazite::BeatPosition::fromBeats (16.0) });
    screen.playlist.setScrollingContinuously (true);
    auto* playhead = phazite::test::findComponentWithTitle (screen.playlist, "Playhead");
    REQUIRE (playhead != nullptr);
    phazite::playOrStop (screen.getSong());
    REQUIRE (phazite::isSongPlaying (screen.getSong()));

    // Past the middle, at a quarter and three quarters of a pixel: the same column for both, which the view moves under.
    const auto pixelsPerBeat = screen.playlist.getView().pixelsPerBeat;
    const auto pixel = std::floor (40.0 * pixelsPerBeat);
    std::set<int> columns;
    std::set<double> lines;

    for (const auto part : { 0.25, 0.75, 1.25, 1.75 })
    {
        phazite::movePlayhead (screen.getSong(), beats ((pixel + part) / pixelsPerBeat));
        screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0); // a frame of the display, as the window shows one
        REQUIRE (playhead->isVisible());
        columns.insert (playhead->getX());
        lines.insert (screen.playlist.getPlayheadX());
    }

    // Its line on the column too: drawn between pixels, it would wobble while the view moves by whole ones.
    CHECK (columns.size() == 1);
    CHECK (lines.size() == 1);
    CHECK (screen.playlist.getView().start.inBeats() > 0.0);
    phazite::playOrStop (screen.getSong());
}

TEST_CASE ("The playhead's line is drawn where the playhead is, between pixels, so that it glides rather than steps")
{
    // docs/archive/performance-audit.md, section 16 (G2): drawn on whole pixels, at 0.8 of a pixel a frame (the default zoom at 120 BPM
    // on a 60 Hz display) it stood still one frame in five.
    PlaylistScreen screen;
    phazite::test::dispatchPendingMessages();
    auto* playhead = phazite::test::findComponentWithTitle (screen.playlist, "Playhead");
    REQUIRE (playhead != nullptr);
    phazite::ui::LookAndFeel lookAndFeel;
    playhead->setLookAndFeel (&lookAndFeel);
    const auto focus = phazite::ui::getPalette (*playhead).focus;

    // Where the line's colour is, weighed by how much of each pixel it covers, along a row under the marker, in the
    // lanes' pixels.
    const auto paintedCentre = [&]
    {
        juce::Image image (juce::Image::ARGB, playhead->getWidth(), playhead->getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (image);
            playhead->paintEntireComponent (g, false);
        }

        auto weighed = 0.0, total = 0.0;

        for (int x = 0; x < image.getWidth(); ++x)
            if (const auto pixel = image.getPixelAt (x, image.getHeight() - 4); std::abs (pixel.getRed() - focus.getRed()) < 8)
            {
                weighed += (x + 0.5) * pixel.getFloatAlpha();
                total += pixel.getFloatAlpha();
            }

        return playhead->getX() - screen.lanesArea().getX() + weighed / std::max (1.0e-9, total);
    };

    const auto pixelsPerBeat = screen.playlist.getView().pixelsPerBeat;

    for (const auto x : { 100.25, 100.75, 101.5 })
    {
        screen.playlist.movePlayheadTo (beats (x / pixelsPerBeat));
        CHECK (screen.playlist.getPlayheadX() == doctest::Approx (x));
        CHECK (paintedCentre() == doctest::Approx (x).epsilon (0.0005));
    }

    playhead->setLookAndFeel (nullptr);
}

TEST_CASE ("At each frame while the song plays, the playhead shows the beat heard then, and the frames go into the log once it stops")
{
    // docs/archive/performance-audit.md, section 16 (G3, G6 and option 5): the playhead was read whenever the message thread got to a
    // frame, from the first frame after a fifth of a second; the frames' log tells how the display's frames went.
    PlaylistScreen screen;
    screen.addClip (0, 0.0, 64.0);

    // Phazite's log, as the app writes it, caught for as long as the test lasts, however it ends.
    struct Log : juce::Logger
    {
        Log() { juce::Logger::setCurrentLogger (this); }
        ~Log() override { juce::Logger::setCurrentLogger (nullptr); }
        void logMessage (const juce::String& message) override { lines.add (message); }
        juce::StringArray lines;
    } log;

    // Playing from beat 2, shown from the first frame on. The tests' engine plays no blocks, so the playhead waits where it
    // is put, as if the song had played on to there.
    phazite::movePlayhead (screen.getSong(), beats (2.0));
    phazite::playOrStop (screen.getSong());
    REQUIRE (phazite::isSongPlaying (screen.getSong()));
    auto* session = phazite::findPlayingSession (screen.getSong());
    REQUIRE (session != nullptr);
    session->locate (beats (5.37));
    const auto start = phazite::devices::Clock::getMilliseconds();
    const auto heard = phazite::getHeardPlayheadBeat (screen.context, start);
    CHECK (heard.inBeats() == doctest::Approx (5.37));
    screen.playlist.showFrame (start / 1000.0);
    CHECK (screen.playlist.getPlayheadX() == doctest::Approx (screen.playlist.getView().beatToX (heard)));

    for (int frame = 1; frame < 70; ++frame)
        screen.playlist.showFrame ((start + frame * 1000.0 / 60.0) / 1000.0);

    // Stopped: the next frame puts the playhead back where playback started, and writes the log.
    phazite::playOrStop (screen.getSong());
    screen.playlist.showFrame ((start + 70 * 1000.0 / 60.0) / 1000.0);
    CHECK (screen.playlist.getPlayheadX() == doctest::Approx (screen.playlist.getView().beatToX (beats (2.0))));

    juce::StringArray frameLines;

    for (const auto& line : log.lines)
        if (line.startsWith ("Frames, "))
            frameLines.add (line);

    REQUIRE (frameLines.size() == 1);
    CHECK (frameLines[0].startsWith ("Frames, Playlist (turning pages): 70 in "));
    CHECK (frameLines[0].contains ("one every 16.7 ms"));
}

TEST_CASE ("Scrolling continuously, the song glides under the playhead by parts of a pixel, and a click finds what shows there")
{
    // docs/archive/performance-audit.md, section 16 (option 15): by whole pixels alone, the song stood still one frame in four at the
    // owner's zoom.
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 0.0, 256.0);
    phazite::test::dispatchPendingMessages(); // the playlist shows the clip
    screen.playlist.zoomTo ({ phazite::BeatPosition(), phazite::BeatPosition::fromBeats (16.0) });
    screen.playlist.setScrollingContinuously (true);
    phazite::playOrStop (screen.getSong());
    REQUIRE (phazite::isSongPlaying (screen.getSong()));
    auto* session = phazite::findPlayingSession (screen.getSong());
    auto* ruler = phazite::test::findComponentWithTitle (screen.playlist, "Timeline");
    REQUIRE (session != nullptr);
    REQUIRE (ruler != nullptr);

    // Past whole pixels by parts of one: the lanes and the ruler move left by the part of a pixel the song is past the one it
    // reached, always left, and the playhead stays on its column.
    const auto pixelsPerBeat = screen.playlist.getView().pixelsPerBeat;
    const auto pixel = std::floor (40.0 * pixelsPerBeat);
    const auto frame = [&screen] { screen.playlist.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0); };
    std::set<double> lines;

    for (const auto part : { 0.1, 0.3, -0.2, -0.4 })
    {
        session->locate (beats ((pixel + part) / pixelsPerBeat)); // the tests' engine plays no blocks: the song waits there
        frame();
        const auto past = part - std::floor (part);
        CHECK (screen.playlist.getTimelineParts().getShift() == doctest::Approx (past));
        CHECK (screen.lanes->getTransform().getTranslationX() == doctest::Approx (-past));
        CHECK (ruler->getTransform().getTranslationX() == doctest::Approx (-past));
        lines.insert (screen.playlist.getPlayheadX());
    }

    CHECK (lines.size() == 1);

    // The mouse, moved with them, still finds the clip where it shows.
    REQUIRE_FALSE (juce::exactlyEqual (screen.playlist.getTimelineParts().getShift(), 0.0f));
    phazite::test::Mouse mouse (*screen.lanes);
    mouse.click (screen.at (44.0, 0));
    mouse.pause();
    CHECK (screen.selection.isSelected (clip));

    // Stopped, on whole pixels again.
    phazite::playOrStop (screen.getSong());
    frame();
    CHECK (screen.playlist.getTimelineParts().getShift() == 0.0f);
    CHECK (screen.lanes->getTransform().isIdentity());
    CHECK (ruler->getTransform().isIdentity());
}

TEST_CASE ("A view that moves by whole pixels moves the grid's lines and the clips' edges with it, those half a pixel in too")
{
    // The owner, 2026-11-09: scrolling continuously, every other line of the grid wiggled and clips' edges flickered. Each was
    // rounded where it was in view, and one half a pixel in went one way in one frame and the other in the next.
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 40.25, 8.0);
    phazite::test::dispatchPendingMessages();

    // At 54 pixels a beat, a quarter beat is 13.5 pixels: every other line, and both of the clip's edges, half a pixel in.
    screen.playlist.zoom (1.5);
    screen.playlist.zoom (1.5);
    REQUIRE (screen.playlist.getView().pixelsPerBeat == 54.0);
    auto grid = screen.playlist.getGrid();
    grid.adaptive = false;
    grid.fixedLevel = phazite::GridSettings::beatLevel - 2; // a quarter beat
    screen.playlist.setGrid (grid);

    // The columns in a row of the lanes, under the clips' track, that aren't the background: the grid's lines.
    auto& lanes = *screen.lanes;
    const auto background = phazite::ui::getPalette (lanes).background;
    const auto row = screen.at (0.0, 2).y;
    const auto lines = [&lanes, background, row]
    {
        juce::Image image (juce::Image::ARGB, lanes.getWidth(), lanes.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (image);
            lanes.paintEntireComponent (g, false);
        }

        std::set<int> columns;

        for (int x = 0; x < image.getWidth(); ++x)
            if (image.getPixelAt (x, row) != background)
                columns.insert (x);

        return columns;
    };

    // The view starting a whole pixel later each time, as scrolling continuously starts it: everything moves a pixel left.
    const auto pixelsPerBeat = screen.playlist.getView().pixelsPerBeat;
    const auto firstPixel = juce::roundToInt (38.0 * pixelsPerBeat);
    std::optional<juce::Rectangle<int>> firstClip;
    std::set<int> before;

    for (int step = 0; step < 16; ++step)
    {
        CAPTURE (step);
        screen.playlist.setViewStart (beats ((firstPixel + step) / pixelsPerBeat));
        const auto bounds = screen.boundsOf (clip);
        REQUIRE_FALSE (bounds.isEmpty());

        if (! firstClip.has_value())
            firstClip = bounds;

        CHECK (bounds == firstClip->translated (-step, 0));

        const auto now = lines();
        CHECK (now.size() > 20);

        if (step > 0)
            for (const auto x : before)
                if (x > 1 && x < lanes.getWidth() - 1)
                    CHECK (now.contains (x - 1));

        before = now;
    }
}

TEST_CASE ("A clip is kept as a picture, which scrolling only moves; one that draws the part of it in view is painted afresh while "
           "the view's edge cuts it")
{
    // docs/archive/performance-audit.md, section 16 (option 16): every clip in view was painted again at each frame the song scrolled.
    PlaylistScreen screen;
    const auto whole = screen.addClip (0, 4.0, 4.0);  // named after its track: no tag
    const auto tagged = screen.addClip (1, 4.0, 4.0); // its name in a tag, which stays in view
    const auto wide = screen.addClip (2, 0.0, 400.0); // larger than a picture should be
    phazite::renameClips (screen.context, { tagged }, "Hook");
    phazite::test::dispatchPendingMessages();

    const auto componentOf = [&screen] (phazite::ClipID id) -> phazite::ui::ClipComponent*
    {
        for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (component->getClip() == id)
                return component;

        return nullptr;
    };

    const auto kept = [&componentOf] (phazite::ClipID id)
    {
        auto* component = componentOf (id);
        REQUIRE (component != nullptr);
        return component->getCachedComponentImage() != nullptr;
    };

    CHECK (kept (whole));
    CHECK (kept (tagged));
    CHECK_FALSE (kept (wide));

    // The view's left edge across them: the one with a tag is painted afresh, its tag moving to stay in view; all of it in view
    // again, kept. What the other draws doesn't change with the view, and it stays a picture.
    screen.playlist.setViewStart (beats (6.0));
    CHECK (kept (whole));
    CHECK_FALSE (kept (tagged));
    screen.playlist.setViewStart ({});
    CHECK (kept (tagged));

    // A change to it drops its picture: muted, it shows faint at once.
    const auto lanesAt = screen.lanesArea().getPosition();
    const auto at = lanesAt + screen.at (6.37, 0);
    const auto before = screen.window.paintEverything().getPixelAt (at.x, at.y);
    phazite::toggleClipsMuted (screen.context, { whole });
    phazite::test::dispatchPendingMessages();
    CHECK (screen.window.paintEverything().getPixelAt (at.x, at.y) != before);
}

TEST_CASE ("A clip with a tag stays a picture while the view's top edge cuts it, and draws again with its tag in view as the rows scroll")
{
    // docs/archive/performance-audit.md, section 16 (option 16): only the view's left and right edges, which scroll at every frame of a
    // song playing, stop a clip with a tag being kept; scrolled up or down, it draws its picture again, its tag where it shows.
    PlaylistScreen screen;
    screen.tracks = phazite::ensureTracks (screen.getSong(), 30); // more than fit: the rows scroll
    const auto tagged = screen.addClip (1, 4.0, 4.0);
    phazite::renameClips (screen.context, { tagged }, "Hook");
    phazite::test::dispatchPendingMessages();

    juce::ScrollBar* vertical = nullptr;

    for (auto* bar : phazite::test::findAll<juce::ScrollBar> (screen.playlist))
        if (bar->isVertical() && bar->getParentComponent() == &screen.playlist)
            vertical = bar;

    REQUIRE (vertical != nullptr);
    REQUIRE (vertical->isVisible());

    const auto kept = [&screen, tagged]
    {
        for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (component->getClip() == tagged)
                return component->getCachedComponentImage() != nullptr;

        return false;
    };

    // Drawn as a picture all in view; then scrolled down by its track's row and 10 pixels more, its top out of view.
    CHECK (kept());
    screen.window.paintEverything();
    vertical->setCurrentRangeStart (screen.heightOf (0) + 10.0, juce::sendNotificationSync);
    const auto shown = screen.boundsOf (tagged);
    REQUIRE (shown.getY() == -10);
    CHECK (kept());

    // Its tag is at the top of what shows of it, in the clip's color: not 10 pixels higher, where its picture had it.
    const auto lanesAt = screen.lanesArea().getPosition();
    const auto tag = screen.window.paintEverything().getPixelAt (lanesAt.x + shown.getX() + phazite::ui::ClipLabelTint::margin + 2,
                                                                 lanesAt.y + phazite::ui::ClipLabelTint::margin
                                                                     + phazite::ui::ClipLabelTint::height / 2);
    const auto colour = phazite::ui::getTrackHue (phazite::getTrackColour (screen.getSong(), screen.tracks[1], 1), screen.playlist);
    CHECK (std::abs ((int) tag.getRed() - (int) colour.getRed()) <= 2);
    CHECK (std::abs ((int) tag.getGreen() - (int) colour.getGreen()) <= 2);
    CHECK (std::abs ((int) tag.getBlue() - (int) colour.getBlue()) <= 2);
}

TEST_CASE ("A clip too long to keep as a picture draws its notes where they are as the view moves along it, muted too")
{
    // docs/archive/performance-audit.md, section 16: such a clip is painted again at each frame the song scrolls, and draws only the
    // notes where it is being painted. Muted, it paints in a layer of its own, faint.
    for (const auto muted : { false, true })
    {
        CAPTURE (muted);
        PlaylistScreen screen;
        const auto clip = screen.addClip (0, 0.0, 400.0); // larger than a picture should be

        if (muted)
            phazite::toggleClipsMuted (screen.context, { clip });

        phazite::test::dispatchPendingMessages();
        screen.playlist.setViewStart (beats (200.0));

        const auto lanesAt = screen.lanesArea().getPosition();
        const auto columnAt = [&screen, lanesAt] (const juce::Image& image, double beat)
        {
            const auto x = lanesAt.x + juce::roundToInt (screen.playlist.getView().beatToX (beats (beat)));
            std::vector<juce::Colour> column;

            for (int y = 0; y < screen.heightOf (0); ++y)
                column.push_back (image.getPixelAt (x, lanesAt.y + y));

            return column;
        };

        const auto before = screen.window.paintEverything();

        // A note in each bar, for its first two beats.
        for (int bar = 0; bar < 100; ++bar)
            phazite::test::addMidiNote (screen.getSong(), clip, 60, phazite::test::at (bar * 4.0), phazite::test::lasting (2.0));

        phazite::test::dispatchPendingMessages();
        const auto after = screen.window.paintEverything();
        CHECK (columnAt (after, 200.37) != columnAt (before, 200.37)); // the 51st bar's note
        CHECK (columnAt (after, 203.37) == columnAt (before, 203.37)); // none
    }
}

TEST_CASE ("The Smart Tool finds where two audio clips meet as the mouse moves, and follows the clips and the zoom")
{
    // docs/archive/performance-audit.md, section 16: each move of the mouse asked the model where the track's audio clips meet, which
    // took a frame's time over a track of a dozen, and the song stuttered as the mouse moved. The playlist keeps them now.
    PlaylistScreen screen;
    phazite::test::TemporaryFolder temp;
    const auto file = phazite::test::writeSound (temp.folder.getChildFile ("Tone.wav"), 4.0); // 8 beats
    const auto imported = phazite::importFiles (screen.context, { file.getFullPathName() }, screen.tracks[0], beats (0.0));
    REQUIRE (imported.size() == 1);
    const auto halves = phazite::splitClips (screen.context, imported, beats (4.0));
    REQUIRE (halves.size() == 1);
    phazite::test::dispatchPendingMessages();

    // In the lower third of the row, at the boundary: there, the Smart Tool draws a crossfade.
    phazite::test::Mouse mouse (*screen.lanes);
    const auto crossfadesAt = [&screen, &mouse] (double beat)
    {
        mouse.moveTo ({ juce::roundToInt (screen.playlist.getView().beatToX (beats (beat))), screen.heightOf (0) - 8 });
        return screen.lanes->getDescription().startsWith ("Drag to crossfade");
    };

    CHECK (crossfadesAt (4.0));
    CHECK_FALSE (crossfadesAt (2.0));

    // Zoomed in, where the boundary shows now.
    screen.playlist.zoomTo ({ beats (2.0), beats (6.0) });
    CHECK (crossfadesAt (4.0));
    CHECK_FALSE (crossfadesAt (3.0));

    // The second half moved away: they no longer meet.
    phazite::moveClip (screen.context, halves[0], beats (6.0), screen.tracks[0]);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (crossfadesAt (4.0));
    CHECK_FALSE (crossfadesAt (6.0)); // the first ends at 4, two beats before it
}

TEST_CASE ("An audio clip's waveform stays while its clip leaves the view, and lets go of what it drew")
{
    // The window's waveforms keep what they drew, as large as the part of the clip in view (src/ui/playlist/ClipWaveform.cpp).
    // The playlist keeps a clip's waveform, so that its levels don't load again as it comes back into view, and what it drew
    // only while it shows, so that a long song's don't add up.
    struct Waveform : phazite::ui::ClipWaveform
    {
        void paint (juce::Graphics&, juce::Rectangle<int>, int) override { ++paints; }
        void paintSpan (juce::Graphics&, juce::Rectangle<int>, phazite::BeatRange) override {}
        void forgetDrawing() override { ++forgotten; }
        int paints = 0, forgotten = 0;
    };

    struct Maker : phazite::ui::ClipWaveformMaker
    {
        std::unique_ptr<phazite::ui::ClipWaveform> makeWaveform (phazite::ProjectContext&, phazite::ClipID, std::function<void()>) override
        {
            auto waveform = std::make_unique<Waveform>();
            made.push_back (waveform.get());
            return waveform;
        }

        std::vector<Waveform*> made;
    } maker;

    auto& made = maker.made;
    PlaylistScreen screen (&maker);
    phazite::test::TemporaryFolder temp;
    const auto file = phazite::test::writeSound (temp.folder.getChildFile ("Tone.wav"), 2.0); // 4 beats
    REQUIRE (phazite::importFiles (screen.context, { file.getFullPathName() }, screen.tracks[0], beats (0.0)).size() == 1);
    phazite::test::dispatchPendingMessages();
    screen.window.paintEverything();
    REQUIRE (made.size() == 1);
    CHECK (made[0]->paints > 0);
    CHECK (made[0]->forgotten == 0);

    // Scrolled past it, its waveform forgets what it drew; back in view, the same waveform draws it again.
    screen.playlist.setViewStart (beats (64.0));
    CHECK (made[0]->forgotten == 1);
    const auto paints = made[0]->paints;
    screen.playlist.setViewStart ({});
    screen.window.paintEverything();
    CHECK (made.size() == 1);
    CHECK (made[0]->paints > paints);
    CHECK (made[0]->forgotten == 1);
}

TEST_CASE ("The playhead drags along the ruler to the grid; a song playing is silent until it is let go, then plays on from there")
{
    PlaylistScreen screen;
    screen.addClip (0, 0.0, 16.0);
    phazite::test::dispatchPendingMessages();

    auto* ruler = dynamic_cast<phazite::ui::TimelineRuler*> (phazite::test::findComponentWithTitle (screen.playlist, "Timeline"));
    REQUIRE (ruler != nullptr);
    const auto y = ruler->getHeight() - 4;
    const auto x = [&screen] (double beat) { return juce::roundToInt (screen.playlist.getView().beatToX (beats (beat))); };
    const auto playhead = [&screen] { return screen.playlist.getPlayheadBeat().inBeats(); };
    auto& song = screen.getSong();

    // Stopped: a press takes it there, and a drag along, line by line of the grid; playback starts where it is let go.
    phazite::test::Mouse mouse (*ruler);
    mouse.press ({ x (3.0), y });
    CHECK (playhead() == doctest::Approx (3.0));
    mouse.dragTo ({ x (4.0) + 1, y });
    CHECK (playhead() == doctest::Approx (4.0));
    mouse.dragTo ({ x (6.0), y });
    CHECK (playhead() == doctest::Approx (6.0));
    mouse.release();
    CHECK_FALSE (phazite::isSongPlaying (song));
    CHECK (phazite::getPlayStartBeat (song).inBeats() == doctest::Approx (6.0));

    // Playing: the press pauses the song, the drag takes the playhead along in silence, and let go, the song plays on from
    // there.
    phazite::playOrStop (song);
    REQUIRE (phazite::isSongPlaying (song));
    mouse.press ({ x (2.0), y });
    CHECK_FALSE (phazite::isSongPlaying (song));
    CHECK (playhead() == doctest::Approx (2.0));
    mouse.dragTo ({ x (8.0), y });
    CHECK_FALSE (phazite::isSongPlaying (song));
    CHECK (playhead() == doctest::Approx (8.0));
    mouse.release();
    CHECK (phazite::isSongPlaying (song));
    CHECK (playhead() >= 8.0 - 1.0e-6);
    CHECK (playhead() < 9.0);
    phazite::playOrStop (song);
    CHECK (playhead() == doctest::Approx (8.0)); // stopped, back where it was let go
}

TEST_CASE ("While recording, a press in the ruler takes the playhead there once and recording goes on; a drag takes it no further")
{
    // Each move of the playhead ends the take where it is and starts another there (phazite::movePlayhead()): the press is
    // one move, and a drag after it would be one at every line of the grid.
    PlaylistScreen screen;
    phazite::test::EnginePlayback playback (phazite::test::EnginePlayback::Input::loopback);
    auto& song = screen.getSong();
    phazite::setTrackInput (screen.context, screen.tracks[1], "1");
    phazite::setInputMonitoring (screen.context, screen.tracks[1], phazite::InputMonitoring::never);
    phazite::setArmed (screen.context, screen.tracks[1], true);
    REQUIRE (phazite::isArmed (screen.context, screen.tracks[1]));

    auto* ruler = dynamic_cast<phazite::ui::TimelineRuler*> (phazite::test::findComponentWithTitle (screen.playlist, "Timeline"));
    REQUIRE (ruler != nullptr);
    const auto y = ruler->getHeight() - 4;
    const auto x = [&screen] (double beat) { return juce::roundToInt (screen.playlist.getView().beatToX (beats (beat))); };

    phazite::startRecording (song);
    REQUIRE (phazite::isRecording (song));
    playback.play (0.5); // a beat at 120 BPM

    phazite::test::Mouse mouse (*ruler);
    mouse.press ({ x (8.0), y });
    CHECK (phazite::isRecording (song));
    CHECK (phazite::isSongPlaying (song));
    CHECK (phazite::getPlayStartBeat (song).inBeats() == doctest::Approx (8.0));
    mouse.dragTo ({ x (10.0), y });
    mouse.dragTo ({ x (12.0), y });
    mouse.release();
    CHECK (phazite::getPlayStartBeat (song).inBeats() == doctest::Approx (8.0));
    CHECK (phazite::isRecording (song));

    playback.play (0.5);
    phazite::stopRecording (song);
    phazite::test::dispatchPendingMessages();

    // What came in before the press, and what came in after it from where the press put the playhead.
    const auto starts = screen.getClipStarts (1);
    REQUIRE (starts.size() == 2);
    CHECK (starts[0] == doctest::Approx (0.0));
    CHECK (starts[1] == doctest::Approx (8.0));
}

TEST_CASE ("The playhead is a marker at the foot of the ruler with a line from its point down, in the focus colour")
{
    PlaylistScreen screen;
    phazite::test::dispatchPendingMessages();
    auto* ruler = phazite::test::findComponentWithTitle (screen.playlist, "Timeline");
    auto* playhead = phazite::test::findComponentWithTitle (screen.playlist, "Playhead");
    REQUIRE (ruler != nullptr);
    REQUIRE (playhead != nullptr);
    REQUIRE (playhead->isVisible());

    // Its top is the marker's, at the foot of the ruler (where it shows, through its window): nothing of it above, in the bar
    // numbers.
    const auto rulerArea = screen.playlist.getLocalArea (ruler, ruler->getLocalBounds());
    CHECK (playhead->getY() == rulerArea.getBottom() - phazite::ui::PlayheadTint::markerHeight);
    CHECK (playhead->getBottom() > rulerArea.getBottom());
    CHECK (playhead->getX() + playhead->getWidth() / 2 == rulerArea.getX() + juce::roundToInt (screen.playlist.getView().beatToX ({})));

    // Painted: the marker filled across its top, the line under its point, in the focus colour; clear beside the line.
    phazite::ui::LookAndFeel lookAndFeel;
    playhead->setLookAndFeel (&lookAndFeel);
    const auto focus = phazite::ui::getPalette (*playhead).focus;
    juce::Image image (juce::Image::ARGB, playhead->getWidth(), playhead->getHeight(), true, juce::SoftwareImageType());
    {
        juce::Graphics g (image);
        playhead->paintEntireComponent (g, false);
    }
    playhead->setLookAndFeel (nullptr);

    const auto isFocus = [&focus] (juce::Colour c) { return c.getAlpha() > 200 && std::abs (c.getRed() - focus.getRed()) < 8; };
    const auto centre = playhead->getWidth() / 2;
    CHECK (isFocus (image.getPixelAt (centre, 2)));
    CHECK (isFocus (image.getPixelAt (1, 3)));
    CHECK (isFocus (image.getPixelAt (centre, playhead->getHeight() - 2)));
    CHECK (image.getPixelAt (1, playhead->getHeight() - 2).getAlpha() == 0);
}

TEST_CASE ("The ruler is quiet: a numbered bar's tick reaches its lane, short ticks for bars and beats far enough apart, none finer")
{
    // The owner, 2026-11-06: "clean up the timeline rulers to be less busy and fit well with our design".
    PlaylistScreen screen;
    phazite::test::dispatchPendingMessages();
    auto* found = dynamic_cast<phazite::ui::TimelineRuler*> (phazite::test::findComponentWithTitle (screen.playlist, "Timeline"));
    REQUIRE (found != nullptr);
    auto& ruler = *found;
    phazite::ui::LookAndFeel lookAndFeel;
    ruler.setLookAndFeel (&lookAndFeel);
    const auto background = phazite::ui::getPalette (ruler).surfaceRaised;
    const auto foot = ruler.getHeight() - 1;

    const auto paintRuler = [&ruler]
    {
        juce::Image image (juce::Image::ARGB, ruler.getWidth(), ruler.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        ruler.paintEntireComponent (g, false);
        return image;
    };

    // The columns a row has ticks in: just above the line along the ruler's foot, under the numbers.
    const auto ticksIn = [&background] (const juce::Image& image, int y)
    {
        std::vector<int> columns;

        for (int x = 0; x < image.getWidth(); ++x)
            if (image.getPixelAt (x, y) != background)
                columns.push_back (x);

        return columns;
    };

    // Two bars across, after the song's loop (its first bar): ticks at its bars and beats only, though eighths would be far
    // enough apart to tick, and a bar's number by a tick that reaches up to the loop's lane, a beat's short.
    screen.playlist.zoomTo ({ phazite::BeatPosition::fromBeats (8.0), phazite::BeatPosition::fromBeats (16.0) });
    auto image = paintRuler();
    const auto beatWidth = screen.playlist.getView().pixelsPerBeat;
    REQUIRE (beatWidth / 8.0 >= phazite::ui::RulerTint::tickSpacing);
    const auto ticks = ticksIn (image, foot - 1);
    CHECK (ticks.size() >= 8);
    CHECK (ticks.size() <= 9);
    const auto xOf = [&screen] (double beat)
    { return juce::roundToInt (screen.playlist.getView().beatToX (phazite::BeatPosition::fromBeats (beat))); };
    CHECK (image.getPixelAt (xOf (12.0), phazite::ui::LoopTint::laneHeight + 1) != background);
    CHECK (image.getPixelAt (xOf (13.0), foot - phazite::ui::RulerTint::beatTick - 1) == background);

    // Zoomed far out, the ticks are as far apart as they need to be, wherever the view is.
    screen.playlist.zoomTo ({ phazite::BeatPosition::fromBeats (64.0), phazite::BeatPosition::fromBeats (64.0 + 2048.0) });
    image = paintRuler();
    const auto farTicks = ticksIn (image, foot - 1);
    REQUIRE (farTicks.size() >= 2);

    for (size_t i = 1; i < farTicks.size(); ++i)
        CHECK (farTicks[i] - farTicks[i - 1] >= phazite::ui::RulerTint::tickSpacing - 1.0);

    // The loop's lane is the ruler's colour, but washed under the pointer, where a drag loops.
    screen.playlist.zoomTo ({ phazite::BeatPosition::fromBeats (8.0), phazite::BeatPosition::fromBeats (16.0) });
    const juce::Point<int> inLane (xOf (10.5), phazite::ui::LoopTint::laneHeight / 2);
    CHECK (paintRuler().getPixelAt (inLane.x, inLane.y) == background);
    phazite::test::Mouse mouse (ruler);
    mouse.moveTo (inLane);
    CHECK (ruler.isLoopLaneLit());
    CHECK (paintRuler().getPixelAt (inLane.x, inLane.y) != background);
    mouse.moveTo ({ inLane.x, ruler.getHeight() + 40 });
    CHECK_FALSE (ruler.isLoopLaneLit());
    ruler.setLookAndFeel (nullptr);
}

TEST_CASE ("The sections strip adds, selects, resizes, moves and copies sections with the mouse")
{
    PlaylistScreen screen;
    auto& context = screen.context;
    auto& undo = screen.getSong().getHistory();
    screen.playlist.zoomTo ({ phazite::BeatPosition(), phazite::BeatPosition::fromBeats (64.0) });

    auto* strip = phazite::test::findComponentWithTitle (screen.playlist, "Sections");
    REQUIRE (strip != nullptr);
    const auto y = strip->getHeight() / 2;
    const auto x = [&screen] (double beat)
    { return juce::roundToInt (screen.playlist.getView().beatToX (phazite::BeatPosition::fromBeats (beat))); };
    const auto sectionNamed = [&context] (const char* name)
    {
        for (const auto& section : phazite::getSongSections (context))
            if (section.name == juce::String (name))
                return std::optional (section);

        return std::optional<phazite::SongSection>();
    };

    phazite::test::Mouse mouse (*strip);

    // A double-click adds a section from the start of the bar, eight bars long, selected alone.
    mouse.doubleClick ({ x (2.0), y });
    mouse.doubleClick ({ x (34.0), y });
    REQUIRE (phazite::getSongSections (context).size() == 2);
    const auto first = sectionNamed ("Section 1"), second = sectionNamed ("Section 2");
    REQUIRE (first.has_value());
    REQUIRE (second.has_value());
    CHECK (second->range.getStart().inBeats() == doctest::Approx (32.0));
    CHECK (context.getSongSelection().getSections() == std::vector { second->id });

    // A click selects one alone.
    mouse.click ({ x (8.0), y });
    CHECK (context.getSongSelection().getSections() == std::vector { first->id });

    // Dragging its right edge makes it shorter, and what comes after moves along.
    mouse.press ({ x (32.0) - 2, y });
    mouse.dragTo ({ x (16.0), y });
    mouse.release();
    CHECK (undo.getUndoName() == juce::String ("Resize Section"));
    CHECK (sectionNamed ("Section 1")->range.getEnd().inBeats() == doctest::Approx (16.0));
    CHECK (sectionNamed ("Section 2")->range.getStart().inBeats() == doctest::Approx (16.0));

    // Dragging it moves it to the boundary nearest the mouse: the end of the song.
    mouse.pause();
    mouse.press ({ x (8.0), y });
    mouse.dragTo ({ x (46.0), y });
    mouse.release();
    CHECK (undo.getUndoName() == juce::String ("Move Section"));
    CHECK (sectionNamed ("Section 2")->range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (sectionNamed ("Section 1")->range.getStart().inBeats() == doctest::Approx (32.0));

    // Ctrl+drag copies it there, and selects the copy.
    mouse.pause();
    mouse.press ({ x (4.0), y }, juce::ModifierKeys::commandModifier);
    mouse.dragTo ({ x (47.0), y });
    mouse.release();
    CHECK (undo.getUndoName() == juce::String ("Copy Section"));
    const auto sections = phazite::getSongSections (context);
    REQUIRE (sections.size() == 3);
    CHECK (sections[2].name == juce::String ("Section 2"));
    CHECK (sections[2].range.getStart().inBeats() == doctest::Approx (48.0));
    CHECK (context.getSongSelection().getSections() == std::vector { sections[2].id });
}

TEST_CASE ("A sample that follows the song's tempo is marked in the playlist, so a change of tempo stretches no surprise")
{
    PlaylistScreen screen;
    phazite::test::TemporaryFolder temp;
    REQUIRE (phazite::importFile (screen.getSong(), screen.tracks[0],
                                  phazite::test::writeSound (temp.folder.getChildFile ("Beat 120 BPM.wav"), 2.0), beats (0.0))
                 .isValid());
    REQUIRE (phazite::importFile (screen.getSong(), screen.tracks[1],
                                  phazite::test::writeSound (temp.folder.getChildFile ("Hit sound.wav"), 0.5), beats (0.0))
                 .isValid());
    phazite::test::dispatchPendingMessages();

    // The loop, which knows its tempo, follows the song's; the hit plays at its own speed.
    const auto findClip = [&screen] (const juce::String& name)
    {
        auto* clip = dynamic_cast<phazite::ui::ClipComponent*> (phazite::test::findComponentWithTitle (screen.playlist, name));
        REQUIRE (clip != nullptr);
        return clip;
    };

    CHECK (findClip ("Beat 120 BPM")->getDescription() == juce::String ("Stretches with the song's tempo"));
    CHECK (findClip ("Hit sound")->getDescription().isEmpty());

    // Samples Follow Tempo: every one of them does.
    {
        const phazite::UndoStep step (screen.getSong(), "Samples Follow Tempo");
        phazite::toggleSamplesFollowTempo (screen.getSong());
    }

    phazite::test::dispatchPendingMessages();
    CHECK (findClip ("Hit sound")->getDescription() == juce::String ("Stretches with the song's tempo"));
}

TEST_CASE ("While an audio clip's render is being made it shows faint, with how far the render has come along its bottom edge")
{
    PlaylistScreen screen;
    phazite::test::TemporaryFolder temp;
    const auto id =
        phazite::importFile (screen.getSong(), screen.tracks[0], phazite::test::writeClicks (temp.folder.getChildFile ("Loop"), 16, 120.0),
                             beats (0.0)); // long enough to see it under way
    REQUIRE (phazite::isAudioClip (screen.getSong(), id));
    phazite::test::dispatchPendingMessages();
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;

    // What its component shows: how far its render has come, or nothing; and nothing at all without a component.
    const auto shownRendering = [&screen, &ticker, id]() -> std::optional<std::optional<double>>
    {
        ticker->tickNow();

        for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (component->getClip() == id)
                return component->getRendering();

        return std::nullopt;
    };

    REQUIRE (shownRendering().has_value());
    CHECK_FALSE (shownRendering()->has_value()); // at its own tempo it plays its file

    // Slower, it waits for its render, which a while later it plays.
    phazite::setTempo (screen.getSong(), 100.0);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&shownRendering] { return shownRendering().value_or (std::nullopt).has_value(); }));
    const auto progress = *shownRendering().value_or (std::nullopt);
    CHECK (progress >= 0.0);
    CHECK (progress < 1.0);
    CHECK (phazite::test::dispatchMessagesUntil ([&shownRendering] { return ! shownRendering().value_or (0.0).has_value(); }));
}

TEST_CASE (
    "An audio clip whose render fails says so in place of waiting, and the render is tried again only once its file or its folder changes")
{
    // A cache folder that can't be written: where it should be, a file. The render failed, was taken off the list and
    // queued again, for ever (known bug 86).
    PlaylistScreen screen;
    phazite::test::TemporaryFolder temp;
    const auto cache = temp.folder.getChildFile ("Cache");
    REQUIRE (cache.replaceWithText ("not a folder"));
    screen.getSong().setCacheFolder (cache);

    const auto source = phazite::test::writeClicks (temp.folder.getChildFile ("Loop"), 8, 120.0);
    const auto id = phazite::importFile (screen.getSong(), screen.tracks[0], source, beats (0.0));
    REQUIRE (phazite::isAudioClip (screen.getSong(), id));
    phazite::test::dispatchPendingMessages();
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;

    const auto findComponent = [&screen, &ticker, id]() -> phazite::ui::ClipComponent*
    {
        ticker->tickNow();

        for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (component->getClip() == id)
                return component;

        return nullptr;
    };

    const auto stateOf = [&screen, id] { return phazite::getAudioClip (screen.context, id).value().state; };

    // Slower, it needs a render, which fails: the clip says so, and nothing is being made any more.
    phazite::setTempo (screen.getSong(), 100.0);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&findComponent]
        {
            auto* component = findComponent();
            return component != nullptr && component->hasRenderFailed();
        }));
    CHECK_FALSE (findComponent()->getRendering().has_value());
    CHECK (stateOf() == phazite::AudioState::failed);
    CHECK (phazite::getClipsWhoseRenderFailed (screen.context) == std::vector { id });

    // The audio clip editor shows it too, and sees it come good below: it looked again only while the audio was being
    // prepared, and said "couldn't be prepared" for good (a reviewer, 2026-11-14).
    phazite::ui::AudioClipEditor editor { screen.commands, screen.context };
    phazite::test::TestWindow editorWindow { editor, 800, 300 };
    editor.showClip (id);
    CHECK (editor.getShownState() == phazite::AudioState::failed);

    // While nothing changes, it looks again a few times a second and repaints nothing: it fitted its view and repainted its
    // waveform at each look (a reviewer, 2026-11-14). Over a second of its looks goes by without a repaint, once the
    // file's picture has loaded: in pieces, each repainting it, as far apart as the machine is busy (CI's windows-debug saw
    // one after 400 ms without any, 2026-11-14), so the wait is for that second, however long the pieces take.
    CHECK (phazite::test::dispatchMessagesUntil (
        [&editorWindow, &editor]
        {
            editorWindow.takeRepaintedArea();
            phazite::test::dispatchMessagesUntil ([] { return false; }, 1100);
            return editorWindow.takeRepaintedArea().isEmpty() || editor.getShownState() != phazite::AudioState::failed;
        }));
    CHECK (editor.getShownState() == phazite::AudioState::failed);

    // It isn't tried again while nothing changed: the check the renders make every two seconds while one has failed, made
    // at once, starts nothing. (Rounds of messages alone, which pass in microseconds, never reached that check.)
    auto* renders = phazite::getClipRenders (screen.context);
    REQUIRE (renders != nullptr);
    const auto started = renders->getRendersStarted();

    for (int round = 0; round < 3; ++round)
    {
        renders->checkFailedAgain(); // its folder looked at in the background
        REQUIRE (phazite::test::dispatchMessagesUntil ([renders] { return ! renders->isCheckingFolders(); }));
        REQUIRE (renders->getRendersStarted() == started);
        REQUIRE (stateOf() == phazite::AudioState::failed);
    }

    // The clip deleted, it isn't listed as failed at once, before the renders look again; back by Undo, it is again.
    {
        const phazite::UndoStep step (screen.getSong(), "Delete Clip");
        phazite::deleteClips (screen.getSong(), { id }, false);
    }

    CHECK (phazite::getClipsWhoseRenderFailed (screen.context).empty());
    phazite::undo (screen.getSong());
    CHECK (phazite::getClipsWhoseRenderFailed (screen.context) == std::vector { id });

    // The cache can be written now, the file unchanged: the next check tries it again (it was never tried again while the
    // file stayed the same), and the render is made and played, and the clip no longer says so.
    REQUIRE (cache.deleteFile());
    REQUIRE (cache.createDirectory());
    renders->checkFailedAgain();
    REQUIRE (phazite::test::dispatchMessagesUntil ([renders, started] { return renders->getRendersStarted() == started + 1; }));
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&findComponent, &stateOf]
        {
            auto* component = findComponent();
            return component != nullptr && ! component->hasRenderFailed() && stateOf() == phazite::AudioState::ready;
        }));
    CHECK (phazite::getClipsWhoseRenderFailed (screen.context).empty());
    CHECK (phazite::test::dispatchMessagesUntil ([&editor] { return editor.getShownState() == phazite::AudioState::ready; }));
}

TEST_CASE ("A track without an instrument has an arm switch: with an input, a click arms it, and its header says what it records")
{
    PlaylistScreen screen;
    const auto findArm = [&screen] (int track) -> juce::Button*
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == screen.tracks[(size_t) track])
                return dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (*header, "Arm"));

        return nullptr;
    };

    const auto isLabelShown = [&screen] (const juce::String& text)
    {
        const auto labels = phazite::test::findAll<juce::Label> (screen.playlist);
        return std::any_of (labels.begin(), labels.end(),
                            [&text] (juce::Label* label) { return label->isVisible() && label->getText() == text; });
    };

    // Each shows while the pointer is on its header.
    phazite::test::Mouse pointer (screen.playlist);
    const auto pointAt = [&] (juce::Button* arm)
    {
        auto* header = arm->getParentComponent();
        pointer.moveTo (screen.playlist.getLocalPoint (header, juce::Point<int> (header->getWidth() / 2, 10)));
    };

    auto* arm = findArm (0);
    REQUIRE (arm != nullptr);
    pointAt (arm);
    CHECK (arm->isVisible());

    // A track with an instrument records what is played on MIDI: its switch is lit on the track live MIDI plays, as Ableton
    // Live arms the selected MIDI track by itself, and a click sends live MIDI there, or stops it recording there.
    phazite::test::setOwnInstrument (screen.getSong(), screen.tracks[1], "phaziteSynth");
    phazite::test::dispatchPendingMessages();
    auto* midiArm = findArm (1);
    REQUIRE (midiArm != nullptr);
    pointAt (midiArm);
    CHECK (midiArm->isVisible());
    CHECK (midiArm->getComponentID() == juce::String ("track.armMidi")); // the recording lesson rings the audio one
    CHECK_FALSE (midiArm->getToggleState());

    phazite::test::Mouse (*midiArm).click (midiArm->getLocalBounds().getCentre());
    CHECK (phazite::getLiveMidiTrack (screen.context) == screen.tracks[1]);
    CHECK (phazite::isMidiArmed (screen.context, screen.tracks[1]));
    CHECK (midiArm->getToggleState());
    CHECK (isLabelShown ("MIDI"));
    CHECK (phazite::describeRecordTargets (screen.context) == phazite::getTrackName (screen.getSong(), screen.tracks[1]) + " (MIDI)");

    phazite::test::Mouse (*midiArm).click (midiArm->getLocalBounds().getCentre());
    CHECK (phazite::getLiveMidiTrack (screen.context) == screen.tracks[1]); // it still plays
    CHECK_FALSE (phazite::isMidiArmed (screen.context, screen.tracks[1]));
    CHECK_FALSE (midiArm->getToggleState());
    CHECK_FALSE (isLabelShown ("MIDI"));

    // With an input, a click arms the track; its header says what it records, and the click is no undo step.
    phazite::setTrackInput (screen.context, screen.tracks[0], "1");
    phazite::test::dispatchPendingMessages();
    screen.getSong().getHistory().clear();
    phazite::test::Mouse mouse (*arm);
    mouse.click (arm->getLocalBounds().getCentre());
    CHECK (phazite::isArmed (screen.context, screen.tracks[0]));
    CHECK (arm->getToggleState());
    CHECK_FALSE (screen.getSong().getHistory().canUndo());
    CHECK (isLabelShown ("In 1"));

    // Armed elsewhere (the Arm Track command, the mixer), it shows at the displays' next tick.
    phazite::setArmed (screen.context, screen.tracks[0], false);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK_FALSE (arm->getToggleState());
}

TEST_CASE ("A header shows its track's arm switch and volume while the row is in use, selected, under the pointer or reached by the Tab "
           "key, and at rest an arm switch that is on alone")
{
    // The owner, 2026-12-22: as the mixer's strips show what can be done. The volume is what users of FL Studio and Cubase ask of a
    // track's header; on every row it was louder than the names.
    PlaylistScreen screen;
    auto& tracks = screen.tracks;
    auto& selection = screen.context.getSongSelection();

    for (const auto track : tracks)
        phazite::setTrackInput (screen.context, track, "1");

    phazite::setCollapsed (screen.context, tracks[2], true);
    phazite::test::dispatchPendingMessages();
    const auto headerOf = [&screen] (phazite::TrackID track) -> phazite::ui::TrackHeader&
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == track)
                return *header;

        FAIL ("no header for the track");
        return *phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist)[0];
    };

    // Which of the two each of the three headers shows: "-", "arm", "volume" or "both".
    const auto shown = [&]
    {
        juce::StringArray each;

        for (const auto track : tracks)
        {
            auto& header = headerOf (track);
            const auto arm = phazite::test::findAll<phazite::ui::ArmButton> (header).getFirst()->isVisible();
            const auto volume = header.getVolumeFader() != nullptr && header.getVolumeFader()->isVisible();
            each.add (arm && volume ? "both" : arm ? "arm" : volume ? "volume" : "-");
        }

        return each.joinIntoString (" ");
    };
    const auto look = [] { juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow(); };
    phazite::test::Mouse mouse (screen.playlist);
    const auto pointAt = [&] (int track)
    {
        auto& header = headerOf (tracks[(size_t) track]);
        mouse.moveTo (screen.playlist.getLocalPoint (&header, juce::Point<int> (header.getWidth() / 2, 10)));
    };
    const auto pointAway = [&] { mouse.moveTo ({ screen.playlist.getWidth() - 20, screen.playlist.getHeight() - 20 }); };

    pointAway();
    CHECK (shown() == juce::String ("- - -"));

    // Under the pointer, at once; a thin row has no line for the volume.
    pointAt (0);
    CHECK (shown() == juce::String ("both - -"));
    pointAt (1);
    CHECK (shown() == juce::String ("- both -"));
    pointAt (2);
    CHECK (shown() == juce::String ("- - arm"));
    pointAway();
    CHECK (shown() == juce::String ("- - -"));

    // Selected.
    selection.selectOnly (tracks[1]);
    phazite::test::dispatchPendingMessages();
    CHECK (shown() == juce::String ("- both -"));
    selection.clear();
    phazite::test::dispatchPendingMessages();
    CHECK (shown() == juce::String ("- - -"));

    // Armed elsewhere, at rest, its switch shows with what it records; in use, the volume after those words and their input's
    // meter, over the edge that sizes the row, and up to under the switches. Disarmed elsewhere, it is at rest again.
    phazite::setArmed (screen.context, tracks[0], true);
    look();
    CHECK (shown() == juce::String ("arm - -"));
    pointAt (0);
    CHECK (shown() == juce::String ("both - -"));
    auto& header = headerOf (tracks[0]);
    const auto volume = header.getVolumeFader()->getBounds();
    auto words = juce::Rectangle<int>();

    for (auto* label : phazite::test::findAll<juce::Label> (header))
        if (label->isVisible() && label->getText() == "In 1")
            words = label->getBounds();

    CAPTURE (volume.toString());
    CHECK_FALSE (words.isEmpty());
    CHECK (words.getRight() <= volume.getX());
    CHECK (volume.getBottom() <= header.getHeight() - 5);
    CHECK (volume.getWidth() >= 64);
    phazite::test::checkChildrenApart (header);
    pointAway();
    phazite::setArmed (screen.context, tracks[0], false);
    look();
    CHECK (shown() == juce::String ("- - -"));

    // By the Tab key: to the switch every header has, which brings the row into use, and on to what shows then.
    screen.playlist.grabKeyboardFocus();
    auto* reached = &headerOf (tracks[0]);
    const auto tab = [&screen] { screen.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey)); };

    for (int i = 0; i < 80 && ! reached->hasKeyboardFocus (true); ++i)
        tab();

    const auto focused = [] { return juce::Component::getCurrentlyFocusedComponent(); };
    REQUIRE (reached->hasKeyboardFocus (true));
    CHECK (dynamic_cast<phazite::ui::TrackSwitch*> (focused()) != nullptr);
    CHECK (shown() == juce::String ("both - -"));
    tab();
    CHECK (dynamic_cast<phazite::ui::ArmButton*> (focused()) != nullptr);
    tab();
    CHECK (focused() == reached->getVolumeFader());
    look();
    CHECK (shown() == juce::String ("both - -"));

    // A level typed there leaves the row in use, its arm still to go back to.
    for (const auto typed : { '-', '6' })
        screen.window.pressKey (juce::KeyPress (typed, {}, (juce::juce_wchar) typed));

    REQUIRE (reached->getVolumeFader()->getValueField() != nullptr);
    look();
    CHECK (shown() == juce::String ("both - -"));
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::faderPositionToDecibels (phazite::getVolume (screen.context, tracks[0]).getValue())
           == doctest::Approx (-6.0f).epsilon (0.01));
    CHECK (focused() == reached->getVolumeFader());
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey, juce::ModifierKeys::shiftModifier, 0));
    look();
    CHECK (dynamic_cast<phazite::ui::ArmButton*> (focused()) != nullptr);
    CHECK (shown() == juce::String ("both - -"));

    // On to the next header's, whose row is in use then.
    tab();
    tab();
    CHECK (headerOf (tracks[1]).hasKeyboardFocus (true));
    CHECK (shown() == juce::String ("- both -"));
}

TEST_CASE ("An armed track's header shows how loud its input comes in beside its name, the same at rest and in use, with a light once it "
           "clips")
{
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
    PlaylistScreen screen;
    phazite::test::EnginePlayback playback; // a device with two inputs
    auto& context = screen.context;
    const auto track = screen.tracks[0];
    const auto look = [] { juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow(); };
    const auto getHeader = [&screen, track]() -> phazite::ui::TrackHeader&
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == track)
                return *header;

        FAIL ("no header for the track");
        return *phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist)[0];
    };
    const auto findWords = [&getHeader] (const juce::String& text)
    {
        for (auto* label : phazite::test::findAll<juce::Label> (getHeader()))
            if (label->isVisible() && label->getText() == text)
                return label->getBounds();

        return juce::Rectangle<int>();
    };
    phazite::test::Mouse mouse (screen.playlist);
    const auto pointAt = [&] (juce::Point<int> place) { mouse.moveTo (screen.playlist.getLocalPoint (&getHeader(), place)); };
    const auto pointAway = [&] { mouse.moveTo ({ screen.playlist.getWidth() - 20, screen.playlist.getHeight() - 20 }); };

    // None before the track is armed with an input.
    phazite::setTrackInput (context, track, "1");
    phazite::test::dispatchPendingMessages();
    CHECK (getHeader().getInputMeter() == nullptr);
    phazite::setArmed (context, track, true);
    look();
    REQUIRE (getHeader().getInputMeter() != nullptr);

    // At every width of the headers: after the input's name, where it stays as the row comes into use, the volume after it.
    for (const auto width :
         { phazite::ui::Playlist::minHeaderWidth, phazite::ui::Playlist::defaultHeaderWidth, phazite::ui::Playlist::maxHeaderWidth })
    {
        CAPTURE (width);
        screen.playlist.setHeaderWidth (width);
        pointAway();
        auto& header = getHeader();
        const auto& meter = *header.getInputMeter();
        REQUIRE (header.getWidth() == width);
        CHECK (meter.isVisible());
        const auto atRest = meter.getBounds();
        CHECK_FALSE (findWords ("In 1").isEmpty());
        CHECK (findWords ("In 1").getRight() <= atRest.getX());
        CHECK (atRest.getWidth() >= phazite::ui::InputMeterTint::leastWidth);
        CHECK (atRest.getWidth() <= phazite::ui::InputMeterTint::mostWidth);
        CHECK (atRest.getBottom() <= header.getHeight() - 5);
        pointAt ({ width / 2, 10 });
        CHECK (meter.getBounds() == atRest);
        REQUIRE (header.getVolumeFader() != nullptr);
        CHECK (header.getVolumeFader()->isVisible());
        CHECK (header.getVolumeFader()->getX() >= atRest.getRight());
        CHECK (header.getVolumeFader()->getWidth() >= 48);
        phazite::test::checkChildrenApart (header);
    }

    // While it records, when its words are longer; and in a header too narrow for both, it stays, in place of the volume.
    phazite::startRecording (screen.getSong());
    REQUIRE (phazite::isRecording (screen.getSong()));
    playback.play (0.1);

    for (const auto width : { phazite::ui::Playlist::defaultHeaderWidth, phazite::ui::Playlist::minHeaderWidth })
    {
        CAPTURE (width);
        screen.playlist.setHeaderWidth (width);
        look();
        pointAt ({ width / 2, 10 });
        auto& header = getHeader();
        CHECK_FALSE (findWords ("Rec In 1").isEmpty());
        CHECK (header.getInputMeter()->isVisible());
        CHECK (header.getInputMeter()->getX() >= findWords ("Rec In 1").getRight());
        CHECK (header.getInputMeter()->getWidth() >= phazite::ui::InputMeterTint::leastWidth);
        phazite::test::checkChildrenApart (header);
    }

    phazite::stopRecording (screen.getSong());
    screen.playlist.setHeaderWidth (phazite::ui::Playlist::defaultHeaderWidth);
    phazite::test::dispatchPendingMessages();
    look();

    // Its light: a click on it puts it out, and nothing else; while it is out, a click there is the header's.
    const auto measure = [&context, &look] (float sample)
    {
        const float* channels[] = { &sample };
        phazite::getSession (context)->getEngine().getInputMeter (0)->measure (channels, 1, 1);
        look();
    };
    auto& light = getHeader().getInputMeter()->getClipLight();
    CHECK_FALSE (light.isVisible());
    measure (1.0f);
    measure (0.0f);
    CHECK (light.isVisible());
    phazite::test::checkChildrenApart (getHeader());
    screen.selection.deselectAll();
    phazite::test::dispatchPendingMessages();
    const auto place = screen.playlist.getLocalPoint (&light, light.getLocalBounds().getCentre());
    mouse.click (place);
    CHECK_FALSE (light.isVisible());
    CHECK (screen.selection.getTracks().empty());
    mouse.click (place);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.selection.getTracks() == std::vector { track });

    // A double-click on it does no more than put it out; while it is out one there folds the row and unfolds it, as anywhere.
    const auto isFolded = [&screen, track] { return phazite::isCollapsed (screen.getSong(), track); };
    screen.selection.deselectAll();
    measure (1.0f);
    mouse.doubleClick (place);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (light.isVisible());
    CHECK_FALSE (isFolded());
    CHECK (screen.selection.getTracks().empty());
    mouse.doubleClick (place);
    phazite::test::dispatchPendingMessages();
    CHECK (isFolded());
    phazite::setCollapsed (context, track, false);
    phazite::test::dispatchPendingMessages();

    // A right-click on it has the track's menu, as anywhere on the header, and leaves it on.
    screen.selection.deselectAll();
    phazite::test::dispatchPendingMessages();
    measure (1.0f);
    CHECK (light.isVisible());
    mouse.click (place, juce::ModifierKeys::rightButtonModifier);
    CHECK (phazite::test::isMenuShown());
    CHECK (light.isVisible());
    CHECK (screen.selection.getTracks() == std::vector { track });
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();

    // None in a thin row, nor once the track isn't armed, nor on a track that records MIDI.
    const auto isShown = [&getHeader] { return getHeader().getInputMeter() != nullptr && getHeader().getInputMeter()->isVisible(); };
    CHECK (isShown());
    phazite::setCollapsed (context, track, true);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (isShown());
    phazite::setCollapsed (context, track, false);
    phazite::test::dispatchPendingMessages();
    CHECK (isShown());
    phazite::setArmed (context, track, false);
    look();
    CHECK_FALSE (isShown());
    phazite::setArmed (context, track, true);
    look();
    CHECK (isShown());
    phazite::setArmed (context, track, false);
    phazite::test::setOwnInstrument (screen.getSong(), track, "phaziteSynth");
    phazite::setMidiArmed (context, track, true);
    phazite::test::dispatchPendingMessages();
    look();
    CHECK_FALSE (findWords ("MIDI").isEmpty());
    CHECK_FALSE (isShown());
}

TEST_CASE ("A track deleted with the keyboard's focus in its header leaves the focus in another's, the header's parts gone while it is "
           "whole")
{
    PlaylistScreen screen;
    auto& context = screen.context;

    for (const auto track : screen.tracks)
        phazite::setTrackInput (context, track, "1");

    phazite::test::dispatchPendingMessages();
    const auto headerOf = [&screen] (phazite::TrackID track) -> phazite::ui::TrackHeader*
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == track)
                return header;

        return nullptr;
    };

    // On each of what the Tab key reaches in it: the switch, the arm and the volume. The displays tick now and then before the
    // playlist hears that the track is gone, on a slow machine.
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;

    for (int round = 0; round < 6; ++round)
    {
        const auto stops = 1 + round / 2;
        const auto ticksFirst = round % 2 == 1;
        CAPTURE (stops);
        CAPTURE (ticksFirst);
        const auto track = phazite::getAllPlaylistTracks (context)[1];
        phazite::setTrackInput (context, track, "1");
        phazite::test::dispatchPendingMessages();
        REQUIRE (headerOf (track) != nullptr);
        screen.playlist.grabKeyboardFocus();

        for (int i = 0; i < 80 && ! headerOf (track)->hasKeyboardFocus (true); ++i)
            screen.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));

        for (int i = 1; i < stops; ++i)
            screen.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));

        REQUIRE (headerOf (track)->hasKeyboardFocus (true));
        phazite::test::LeavingWatch watch;
        juce::Component::getCurrentlyFocusedComponent()->addComponentListener (&watch);
        phazite::deleteTracks (screen.getSong(), { track }, nullptr);

        if (ticksFirst)
            ticker->tickNow();

        phazite::test::dispatchPendingMessages();
        CHECK (headerOf (track) == nullptr);
        CHECK (watch.leftFirst);
        auto* focused = juce::Component::getCurrentlyFocusedComponent();
        REQUIRE (focused != nullptr);
        CHECK (focused->findParentComponentOfClass<phazite::ui::TrackHeader>() != nullptr);
        phazite::addTrackAtEnd (context, false); // for the next round
        phazite::test::dispatchPendingMessages();
    }
}

TEST_CASE ("Only a drag along a header's volume is the volume's: a click there selects the track, a double-click folds its row, a drag "
           "up or down moves the tracks, the wheel scrolls them, and the keys go back to them")
{
    // It comes under a pointer that is on the header for something else.
    PlaylistScreen screen;
    auto& context = screen.context;
    auto& song = screen.getSong();
    auto& tracks = screen.tracks;
    auto& selection = context.getSongSelection();
    using Tracks = std::vector<phazite::TrackID>;
    phazite::test::Mouse mouse (screen.playlist);

    // The middle of a track's volume, shown by the pointer on its header.
    const auto volumeAt = [&] (phazite::TrackID track)
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
        {
            if (header->getTrack() != track)
                continue;

            mouse.moveTo (screen.playlist.getLocalPoint (header, juce::Point<int> (header->getWidth() / 2, 10)));
            REQUIRE (header->getVolumeFader() != nullptr);
            REQUIRE (header->getVolumeFader()->isVisible());
            return screen.playlist.getLocalPoint (header->getVolumeFader(), header->getVolumeFader()->getLocalBounds().getCentre());
        }

        FAIL ("no header for the track");
        return juce::Point<int>();
    };
    const auto volumeOf = [&context] (phazite::TrackID track) { return phazite::getVolume (context, track).getValue(); };

    // How many times one of the volumes was held, which a track in touch writes automation from.
    auto held = 0;
    const auto countHolds = [&]
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (auto* volume = header->getVolumeFader())
                volume->onDragStart = [&held, begin = volume->onDragStart]
                {
                    ++held;
                    begin();
                };
    };
    const auto settle = [&mouse]
    {
        mouse.pause();
        phazite::test::dispatchPendingMessages();
    };
    const auto first = volumeOf (tracks[0]);
    song.getHistory().clear();
    const auto unchanged = [&] { return juce::exactlyEqual (volumeOf (tracks[0]), first) && ! song.getHistory().canUndo(); };

    // Along it: one undo step, from where the volume was, and nothing selected. The arrow keys are the tracks' again.
    auto at = volumeAt (tracks[1]); // there too, to be counted
    at = volumeAt (tracks[0]);
    countHolds();
    mouse.press (at);
    mouse.dragTo (at.translated (3, 0));
    CHECK (juce::exactlyEqual (volumeOf (tracks[0]), first));
    CHECK (held == 0);
    mouse.dragTo (at.translated (-5, 1));
    const auto little = volumeOf (tracks[0]);
    CHECK (little < first);
    CHECK (first - little < 0.05f); // a pixel's, past the way to where the drag began
    CHECK (held == 1);
    mouse.dragTo (at.translated (-40, 6));
    CHECK (volumeOf (tracks[0]) < little);
    mouse.release();
    settle();
    CHECK (song.getHistory().getUndoName().contains ("Volume"));
    CHECK (selection.getTracks().empty());
    CHECK (screen.lanes->hasKeyboardFocus (true));
    phazite::undo (song);
    CHECK (juce::exactlyEqual (volumeOf (tracks[0]), first));
    song.getHistory().clear();

    // With Alt too, which on another fader is a click back to its default.
    at = volumeAt (tracks[0]);
    mouse.press (at, juce::ModifierKeys::altModifier);
    mouse.dragTo (at.translated (-40, 0));
    CHECK (volumeOf (tracks[0]) < little);
    mouse.release();
    settle();
    phazite::undo (song);
    song.getHistory().clear();

    // Escape in the middle takes it back.
    at = volumeAt (tracks[0]);
    mouse.press (at);
    mouse.dragTo (at.translated (-40, 0));
    CHECK (volumeOf (tracks[0]) < first);
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK (juce::exactlyEqual (volumeOf (tracks[0]), first));
    mouse.release();
    screen.window.releaseKeys();
    settle();
    CHECK (unchanged());
    CHECK (std::exchange (held, 0) == 3);

    // A click, one whose mouse trembles too, selects the track; with Ctrl, it as well.
    at = volumeAt (tracks[0]);
    mouse.press (at);
    mouse.dragTo (at.translated (2, 1));
    mouse.release();
    settle();
    CHECK (selection.getTracks() == Tracks { tracks[0] });
    mouse.click (volumeAt (tracks[1]), juce::ModifierKeys::commandModifier);
    settle();
    CHECK (selection.getTracks() == Tracks { tracks[0], tracks[1] });
    mouse.click (volumeAt (tracks[0]));
    settle();
    CHECK (selection.getTracks() == Tracks { tracks[0] });
    CHECK (screen.lanes->hasKeyboardFocus (true));
    CHECK (unchanged());

    // A double-click folds the row.
    mouse.doubleClick (volumeAt (tracks[0]));
    settle();
    CHECK (phazite::isCollapsed (song, tracks[0]));
    CHECK (unchanged());
    phazite::setCollapsed (context, tracks[0], false);
    settle();

    // Down, the tracks move.
    at = volumeAt (tracks[0]);
    mouse.press (at);
    mouse.dragTo (at.translated (1, 20));
    mouse.dragTo (at.translated (2, phazite::ui::TrackHeight::standard));
    mouse.release();
    settle();
    CHECK (phazite::getAllPlaylistTracks (context) == Tracks { tracks[1], tracks[0], tracks[2] });
    CHECK (juce::exactlyEqual (volumeOf (tracks[0]), first));
    CHECK (screen.lanes->hasKeyboardFocus (true));
    CHECK (held == 0); // by none of those
    phazite::undo (song);
    song.getHistory().clear();
    settle();

    // The wheel scrolls the tracks.
    const auto many = phazite::ensureTracks (song, 30);
    settle();
    song.getHistory().clear();
    const auto topOf = [&] (phazite::TrackID track)
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == track)
                return screen.playlist.getLocalPoint (header, juce::Point<int>()).y;

        return -1000;
    };
    const auto top = topOf (many[3]);
    mouse.wheel (volumeAt (many[3]), -0.25f);
    settle();
    CHECK (topOf (many[3]) != top);
    CHECK (unchanged());

    // A right-click shows the volume's menu, as on any fader.
    at = volumeAt (many[5]);
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
    mouse.click (at, juce::ModifierKeys::rightButtonModifier);
    CHECK (phazite::test::isMenuShown());
    juce::PopupMenu::dismissAllActiveMenus();
    settle();
}

TEST_CASE ("A header's volume follows the song as it shows, takes a level typed through its menu, and gives the keys back after")
{
    PlaylistScreen screen;
    auto& context = screen.context;
    const auto track = screen.tracks[1];
    phazite::test::Mouse mouse (screen.playlist);
    phazite::ui::TrackHeader* header = nullptr;

    for (auto* each : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
        if (each->getTrack() == track)
            header = each;

    REQUIRE (header != nullptr);
    const auto point = [&] { mouse.moveTo (screen.playlist.getLocalPoint (header, juce::Point<int> (header->getWidth() / 2, 10))); };
    const auto pointAway = [&] { mouse.moveTo ({ screen.playlist.getWidth() - 20, screen.playlist.getHeight() - 20 }); };
    const auto look = [] { juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow(); };
    const auto setVolume = [&] (float decibels)
    { phazite::getVolume (context, track).setValue (phazite::decibelsToFaderPosition (decibels)); };
    const auto volumeNow = [&] { return phazite::faderPositionToDecibels (phazite::getVolume (context, track).getValue()); };

    // Changed elsewhere (the mixer), while it shows at the next look, and hidden before it shows again.
    point();
    auto* volume = header->getVolumeFader();
    REQUIRE (volume != nullptr);
    setVolume (-12.0f);
    look();
    CHECK (volume->getTextFromValue (volume->getValue()).startsWith ("-12"));

    // Its value doesn't pop up under a pointer that passes over it, where there is a monitor for it to: its tip, which the hint
    // bar shows at once, has it.
    mouse.moveTo (screen.playlist.getLocalPoint (volume, volume->getLocalBounds().getCentre()));
    CHECK (volume->getCurrentPopupDisplay() == nullptr);
    CHECK (volume->getTooltip().contains ("volume, -12.0 dB."));
    pointAway();
    REQUIRE_FALSE (volume->isVisible());
    setVolume (-3.0f);
    point();
    CHECK (volume->isVisible());
    CHECK (volume->getTextFromValue (volume->getValue()).startsWith ("-3"));

    // Typed through its menu, which closes with the pointer off the header: it shows for as long as the field does.
    auto menu = header->makeVolumeMenu();
    pointAway();
    look();
    REQUIRE_FALSE (volume->isVisible());
    REQUIRE (phazite::test::runMenuItem (menu, { "Type a Value..." }));
    CHECK (volume->isVisible());
    look();
    REQUIRE (volume->getValueField() != nullptr);
    volume->getValueField()->setText ("-6");
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    screen.window.releaseKeys();
    phazite::test::dispatchPendingMessages();
    CHECK (volumeNow() == doctest::Approx (-6.0f).epsilon (0.01));
    CHECK (screen.lanes->hasKeyboardFocus (true));
    look();
    CHECK_FALSE (volume->isVisible());
}

TEST_CASE ("A folder's volume in its header stays the folder's as it is mixed as a bus, and no more")
{
    // Its fader is of another kind then, and its volume another parameter.
    PlaylistScreen screen;
    auto& context = screen.context;
    screen.addClip (2, 0.0, 4.0); // what a collapsed folder sums up, and has a height for
    const auto folder = phazite::groupIntoFolder (screen.getSong(), { screen.tracks[2] }, nullptr);
    phazite::setCollapsed (context, folder, true);
    phazite::ui::setShownTrackHeight (context, folder, 64);
    context.getSongSelection().selectOnly (folder);
    phazite::test::dispatchPendingMessages();
    phazite::ui::ValueSlider* volume = nullptr;

    for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
        if (header->getTrack() == folder)
            volume = header->getVolumeFader();

    REQUIRE (volume != nullptr);
    REQUIRE (volume->isVisible());

    for (const auto bus : { false, true })
    {
        CAPTURE (bus);
        phazite::setMixedAsBus (context, folder, bus);
        phazite::getVolume (context, folder).setValue (phazite::decibelsToFaderPosition (bus ? -9.0f : -15.0f));
        phazite::test::dispatchPendingMessages();
        juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
        CHECK (volume->isEnabled());
        CHECK (volume->getTextFromValue (volume->getValue()).startsWith (bus ? "-9" : "-15"));
        volume->setValue (phazite::decibelsToFaderPosition (-6.0f), juce::sendNotificationSync);
        CHECK (phazite::faderPositionToDecibels (phazite::getVolume (context, folder).getValue())
               == doctest::Approx (-6.0f).epsilon (0.01));
    }
}

TEST_CASE ("While recording, what comes in shows on its track as a clip growing with the playhead, until the take's clip is there")
{
    // As Ableton Live draws a clip as it records (player/transport/RecordingModel.h: getRecordingsInProgress()).
    PlaylistScreen screen;
    phazite::test::EnginePlayback playback (phazite::test::EnginePlayback::Input::loopback);
    auto& song = screen.getSong();
    phazite::setTrackInput (screen.context, screen.tracks[1], "1");
    phazite::setInputMonitoring (screen.context, screen.tracks[1], phazite::InputMonitoring::never);
    phazite::setArmed (screen.context, screen.tracks[1], true);
    REQUIRE (phazite::isArmed (screen.context, screen.tracks[1]));

    const auto findRecording = [&screen]() -> phazite::ui::ClipComponent*
    {
        for (auto* clip : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (clip->isRecording())
                return clip;

        return nullptr;
    };

    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    phazite::startRecording (song);
    REQUIRE (phazite::isRecording (song));
    playback.play (1.0); // two beats at 120 BPM
    ticker.tickNow();

    // On the armed track's row, from where recording started to the playhead, saying that it records.
    auto* recording = findRecording();
    REQUIRE (recording != nullptr);
    CHECK (recording->isVisible());
    CHECK (recording->getLabel() == "Recording");
    const auto shown = screen.lanes->getLocalArea (recording, recording->getLocalBounds());
    CHECK (shown.getX() == screen.at (0.0, 1).x);
    CHECK (std::abs (shown.getRight() - screen.at (2.0, 1).x) <= 1);
    CHECK (shown.contains (screen.at (1.0, 1)));

    // It grows as the song plays on.
    playback.play (1.0);
    ticker.tickNow();
    REQUIRE (findRecording() == recording);
    CHECK (std::abs (screen.lanes->getLocalArea (recording, recording->getLocalBounds()).getRight() - screen.at (4.0, 1).x) <= 1);

    // A part of a pixel on, what it shows is over the beats of its whole columns still: spread over the beats it had recorded,
    // an input's levels went from one column to the next at every frame as it grew (2026-11-11).
    playback.play (0.013);
    ticker.tickNow();
    REQUIRE (findRecording() == recording);
    CHECK (recording->getInfo().range.getLength().inBeats() * screen.playlist.getView().pixelsPerBeat
           == doctest::Approx ((double) recording->getWidth()));

    // Stopped: it goes, and the clip the take made is where it was.
    phazite::stopRecording (song);
    phazite::test::dispatchPendingMessages();
    ticker.tickNow();
    CHECK (findRecording() == nullptr);
    const auto clips = phazite::getClips (song, screen.tracks[1]);
    REQUIRE (clips.size() == 1);
    CHECK (screen.boundsOf (clips[0]).getX() == shown.getX());
}

TEST_CASE ("Recorded again, the clip growing on its track starts over, and draws nothing of the take dropped")
{
    // The clip that shows a recording is known by its track and by where it starts (PlaylistRecording.cpp), both of which stay.
    PlaylistScreen screen;
    phazite::test::EnginePlayback playback (phazite::test::EnginePlayback::Input::loopback);
    auto& song = screen.getSong();
    const auto track = screen.tracks[1];
    phazite::setMetronomeOn (song, true); // its clicks come back into the armed track's input
    phazite::setTrackInput (screen.context, track, "1");
    phazite::setInputMonitoring (screen.context, track, phazite::InputMonitoring::never);
    phazite::setArmed (screen.context, track, true);
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();

    const auto findRecording = [&screen]() -> phazite::ui::ClipComponent*
    {
        for (auto* clip : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (clip->isRecording())
                return clip;

        return nullptr;
    };

    // In how many columns about beat 1's click the clip draws a waveform: where its middle row isn't as it is half a beat on.
    const auto countDrawn = [&screen] (phazite::ui::ClipComponent& clip)
    {
        juce::Image painted (juce::Image::ARGB, clip.getWidth(), clip.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (painted);
            clip.paintEntireComponent (g, false);
        }

        const auto middle = clip.getHeight() / 2;
        const auto pixelsPerBeat = screen.playlist.getView().pixelsPerBeat;
        const auto quiet = painted.getPixelAt ((int) (1.5 * pixelsPerBeat), middle);
        auto drawn = 0;

        for (auto x = (int) (0.95 * pixelsPerBeat); x <= (int) (1.15 * pixelsPerBeat); ++x)
            drawn += painted.getPixelAt (x, middle) != quiet ? 1 : 0;

        return drawn;
    };

    phazite::startRecording (song);
    playback.play (2.0); // to beat 4
    const auto click = phazite::BeatRange (phazite::BeatPosition::fromBeats (1.0), phazite::BeatPosition::fromBeats (1.25));
    REQUIRE (
        phazite::test::dispatchMessagesUntil ([&] { return phazite::getRecordingLevels (screen.context, track, click, 1)[0] > 0.0f; }));
    ticker.tickNow();
    REQUIRE (findRecording() != nullptr);
    CHECK (countDrawn (*findRecording()) > 0);

    // Dropped, with the metronome off: silence comes in from the song's start again.
    phazite::setMetronomeOn (song, false);
    playback.play (0.1);
    phazite::recordAgain (song);
    REQUIRE (phazite::isRecording (song));
    playback.play (1.0); // to beat 2
    ticker.tickNow();
    auto* recording = findRecording();
    REQUIRE (recording != nullptr);
    CHECK (recording->isVisible());
    const auto shown = screen.lanes->getLocalArea (recording, recording->getLocalBounds());
    CHECK (shown.getX() == screen.at (0.0, 1).x);
    CHECK (std::abs (shown.getRight() - screen.at (2.0, 1).x) <= 1);
    CHECK (countDrawn (*recording) == 0);

    phazite::stopRecording (song);
    phazite::test::dispatchPendingMessages();
    ticker.tickNow();
    CHECK (findRecording() == nullptr);
    CHECK (phazite::getClips (song, track).size() == 1);
}

TEST_CASE ("A take waiting for a drag's end and the take recording after it on the same track each draw their own levels")
{
    // Known bug 176's review: the levels of a track's recording came from the latest take that showed on it, so a take
    // stopped during a drag, still waiting to be placed, drew the next take's levels over its own stretch (none there). The
    // metronome's clicks, on beats 0 and 1, come back into the armed track's input.
    PlaylistScreen screen;
    phazite::test::EnginePlayback playback (phazite::test::EnginePlayback::Input::loopback);
    auto& song = screen.getSong();
    const auto track = screen.tracks[1];
    phazite::setMetronomeOn (song, true);
    phazite::setTrackInput (screen.context, track, "1");
    phazite::setInputMonitoring (screen.context, track, phazite::InputMonitoring::never);
    phazite::setArmed (screen.context, track, true);
    REQUIRE (phazite::isArmed (screen.context, track));
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();

    phazite::startRecording (song);
    playback.play (1.0); // beats 0 to 2

    // Stopped while a fader is held: the take waits; then another, from beat 4.
    auto volume = phazite::getVolume (screen.context, screen.tracks[0]);
    volume.beginGesture();
    volume.setValue (0.3f);
    phazite::stopRecording (song);
    phazite::movePlayhead (song, phazite::BeatPosition::fromBeats (4.0));
    phazite::startRecording (song);
    REQUIRE (phazite::isRecording (song));
    playback.play (1.0); // beats 4 to 6

    const auto loudest = [] (const std::vector<float>& levels) { return *std::max_element (levels.begin(), levels.end()); };
    const auto span = [] (double from, double to)
    { return phazite::BeatRange (phazite::BeatPosition::fromBeats (from), phazite::BeatPosition::fromBeats (to)); };
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return loudest (phazite::getRecordingLevels (screen.context, track, span (4.0, 6.0), 64)) > 0.0f; }));
    CHECK (loudest (phazite::getRecordingLevels (screen.context, track, span (0.0, 2.0), 64)) > 0.0f);

    // On the screen: both, the waiting one with its clicks drawn.
    ticker.tickNow();
    std::vector<phazite::ui::ClipComponent*> recordings;

    for (auto* clip : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
        if (clip->isRecording())
            recordings.push_back (clip);

    REQUIRE (recordings.size() == 2);
    std::sort (recordings.begin(), recordings.end(),
               [] (const auto* a, const auto* b) { return a->getInfo().range.getStart() < b->getInfo().range.getStart(); });
    auto& waiting = *recordings.front();
    juce::Image painted (juce::Image::ARGB, waiting.getWidth(), waiting.getHeight(), true, juce::SoftwareImageType());
    {
        juce::Graphics g (painted);
        waiting.paintEntireComponent (g, false);
    }

    // Where nothing came in (half a beat after the click on beat 1), the middle row is the clip's own colour; at the click,
    // the waveform crosses it.
    const auto middle = waiting.getHeight() / 2;
    const auto pixelsPerBeat = screen.playlist.getView().pixelsPerBeat;
    const auto quiet = painted.getPixelAt ((int) (1.5 * pixelsPerBeat), middle);
    auto drawn = 0;

    for (auto x = (int) (0.95 * pixelsPerBeat); x <= (int) (1.15 * pixelsPerBeat); ++x)
        drawn += painted.getPixelAt (x, middle) != quiet ? 1 : 0;

    CHECK (drawn > 0);

    phazite::stopRecording (song);
    volume.endGesture();
    CHECK (phazite::getClips (song, track).size() == 2);
}

TEST_CASE ("Recording from before a looped range, the part before it shows on its own once round it, this time round beside it")
{
    // Known bug 10 until 2026-11-10: the part before the range was a take of the range's clip. Beats 4 to 8 are looped.
    PlaylistScreen screen;
    phazite::test::EnginePlayback playback (phazite::test::EnginePlayback::Input::loopback);
    auto& song = screen.getSong();
    phazite::setTrackInput (screen.context, screen.tracks[1], "1");
    phazite::setInputMonitoring (screen.context, screen.tracks[1], phazite::InputMonitoring::never);
    phazite::setArmed (screen.context, screen.tracks[1], true);
    REQUIRE (phazite::isArmed (screen.context, screen.tracks[1]));
    phazite::loopBeatRange (song, 4.0, 8.0);

    // The clips that show what is being recorded, left to right, and where each is in the lanes.
    const auto areaOf = [&screen] (juce::Component* clip) { return screen.lanes->getLocalArea (clip, clip->getLocalBounds()); };
    const auto findRecordings = [&screen, &areaOf]
    {
        std::vector<phazite::ui::ClipComponent*> found;

        for (auto* clip : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (clip->isRecording() && clip->isVisible())
                found.push_back (clip);

        std::sort (found.begin(), found.end(), [&areaOf] (auto* a, auto* b) { return areaOf (a).getX() < areaOf (b).getX(); });
        return found;
    };

    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    phazite::startRecording (song);
    REQUIRE (phazite::isRecording (song));

    // The first time round: one clip, growing from where recording started.
    playback.play (3.0); // to beat 6
    ticker.tickNow();
    auto shown = findRecordings();
    REQUIRE (shown.size() == 1);
    CHECK (std::abs (areaOf (shown[0]).getX() - screen.at (0.0, 1).x) <= 1);
    CHECK (std::abs (areaOf (shown[0]).getRight() - screen.at (6.0, 1).x) <= 1);

    // Round once: the part before the range, which grows no more, and this time round from the range's start to the playhead.
    playback.play (2.0); // to beat 10, beat 6 the second time round
    ticker.tickNow();
    shown = findRecordings();
    REQUIRE (shown.size() == 2);
    CHECK (std::abs (areaOf (shown[0]).getX() - screen.at (0.0, 1).x) <= 1);
    CHECK (std::abs (areaOf (shown[0]).getRight() - screen.at (4.0, 1).x) <= 1);
    CHECK (shown[0]->getLabel() == "Recording");
    CHECK (std::abs (areaOf (shown[1]).getX() - screen.at (4.0, 1).x) <= 1);
    CHECK (std::abs (areaOf (shown[1]).getRight() - screen.at (6.0, 1).x) <= 1);
    CHECK (shown[1]->getLabel() == "Recording take 2");

    // Just round again, the playhead within the reach that a growing recording's end keeps to it, the part before the range
    // still ends at the range's start.
    const auto pastStart = phazite::ui::RecordingTint::reach / 2.0 / screen.playlist.getView().pixelsPerBeat; // in beats
    playback.play (1.0 + pastStart * 0.5);                                                                    // at 120 BPM
    ticker.tickNow();
    shown = findRecordings();
    REQUIRE (shown.size() == 2);
    CHECK (std::abs (areaOf (shown[0]).getRight() - screen.at (4.0, 1).x) <= 1);
    CHECK (std::abs (areaOf (shown[1]).getRight() - screen.at (4.0 + pastStart, 1).x) <= 1);

    // Stopped: the clips the take made are where they showed.
    phazite::stopRecording (song);
    phazite::test::dispatchPendingMessages();
    ticker.tickNow();
    CHECK (findRecordings().empty());
    const auto clips = phazite::getClips (song, screen.tracks[1]);
    REQUIRE (clips.size() == 2);
    CHECK (std::abs (screen.boundsOf (clips[0]).getRight() - screen.at (4.0, 1).x) <= 1);
    CHECK (std::abs (screen.boundsOf (clips[1]).getX() - screen.at (4.0, 1).x) <= 1);
}

TEST_CASE ("A clip shows a tag with its name only where that isn't its track's or like it, and a link while it is an alias")
{
    // The owner, 2026-11-07: a strip along the top of every clip repeated its track's name, with a "*" after an alias's.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    PlaylistScreen screen;
    auto& song = screen.getSong();
    phazite::setTrackName (song, screen.tracks[0], "Keys");
    const auto clip = screen.addClip (0, 0.0, 8.0);
    const auto aliases = phazite::copyClips (song, { clip }, true);
    REQUIRE (aliases.size() == 1);
    phazite::moveClip (song, aliases[0], beats (16.0), screen.tracks[0]);
    const auto alone = screen.addClip (1, 0.0, 8.0);
    phazite::test::dispatchPendingMessages();

    const auto componentOf = [&screen] (phazite::ClipID id) -> phazite::ui::ClipComponent*
    {
        for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (component->getClip() == id)
                return component;

        return nullptr;
    };

    // Where its name's tag goes, at its top left: whether the tag's colour, opaque, shows there, or the clip see-through
    // (inside the tag's edge, beside what is drawn on it). At its top right, whether its marks show: a pixel of their icon's
    // slot drawn in their ink, well apart from the box they sit on, the clip's own fill made opaque, which shows as the clip
    // does where there is none (these clips hold no notes).
    const auto tagShows = [&screen] (const phazite::ui::ClipComponent& shown)
    {
        const auto area = screen.playlist.getLocalArea (&shown, shown.getLocalBounds());
        const auto x = area.getX() + phazite::ui::ClipLabelTint::margin + 1;
        const auto y = area.getY() + phazite::ui::ClipLabelTint::margin + phazite::ui::ClipLabelTint::height / 2;
        return screen.window.paintEverything().getPixelAt (x, y) == shown.getColour();
    };

    const auto marksShow = [&screen] (const phazite::ui::ClipComponent& shown)
    {
        namespace ClipLabelTint = phazite::ui::ClipLabelTint;
        const auto area = screen.playlist.getLocalArea (&shown, shown.getLocalBounds());
        const auto box =
            phazite::ui::getPalette (shown).background.overlaidWith (shown.getColour().withAlpha (phazite::ui::ClipTint::body));
        const auto slot =
            juce::Rectangle<int> (area.getRight() - 1 - ClipLabelTint::margin - ClipLabelTint::iconGap - ClipLabelTint::iconSize,
                                  area.getY() + ClipLabelTint::margin + (ClipLabelTint::height - ClipLabelTint::iconSize) / 2,
                                  ClipLabelTint::iconSize, ClipLabelTint::iconSize);
        const auto image = screen.window.paintEverything();
        auto farthest = 0;

        for (auto y = slot.getY(); y < slot.getBottom(); ++y)
            for (auto x = slot.getX(); x < slot.getRight(); ++x)
            {
                const auto pixel = image.getPixelAt (x, y);
                farthest = std::max (farthest, std::abs (pixel.getRed() - box.getRed()) + std::abs (pixel.getGreen() - box.getGreen())
                                                   + std::abs (pixel.getBlue() - box.getBlue()));
            }

        return farthest > 60;
    };

    // Called after its track: no name over it, which screen readers still read, as they read that it is an alias. The link
    // shows on both aliases, not on the clip that is none.
    auto* shown = componentOf (clip);
    auto* other = componentOf (alone);
    REQUIRE (shown != nullptr);
    REQUIRE (other != nullptr);
    CHECK (shown->getLabel().isEmpty());
    CHECK (shown->getTitle() == juce::String ("Keys"));
    CHECK (shown->getDescription().contains ("alias"));
    CHECK_FALSE (tagShows (*shown));
    CHECK (marksShow (*shown));
    CHECK_FALSE (marksShow (*other));

    // A name of its own like its track's, but for its capitals and a tempo, as a sample's file name often is: no tag either,
    // though screen readers read it (2026-11-07, the owner: "Shaker" over the track, "Shaker 85bmp" over its clips).
    phazite::renameClips (screen.context, { clip }, "keys_120bpm");
    phazite::test::dispatchPendingMessages();
    CHECK (shown->getLabel().isEmpty());
    CHECK (shown->getTitle() == juce::String ("keys_120bpm"));
    CHECK_FALSE (tagShows (*shown));

    // A name of its own: on it and its alias.
    phazite::renameClips (screen.context, { clip }, "Verse");
    phazite::test::dispatchPendingMessages();
    CHECK (shown->getLabel() == juce::String ("Verse"));
    REQUIRE (componentOf (aliases[0]) != nullptr);
    CHECK (componentOf (aliases[0])->getLabel() == juce::String ("Verse"));
    CHECK (tagShows (*shown));

    // Made unique, the link goes; called after its track again, so does the name.
    phazite::makeClipsUnique (song, { clip });
    phazite::renameClips (screen.context, { clip }, {});
    phazite::test::dispatchPendingMessages();
    CHECK (shown->getLabel().isEmpty());
    CHECK_FALSE (marksShow (*shown));
}

TEST_CASE ("A muted clip is drawn faint, all of it: its row shows through it more than through a clip that plays")
{
    // Known bug 11 until 2026-11-07: the playlist drew a muted clip as any other, though a folder's row and the overview
    // showed it faint.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 0.0, 8.0);
    phazite::test::dispatchPendingMessages();

    // The middle of its row, between the grid's lines, in it and past its end.
    const auto lanesAt = screen.lanesArea().getPosition();
    const auto inClip = lanesAt + screen.at (2.37, 0), pastIt = lanesAt + screen.at (12.37, 0);
    const auto distance = [] (juce::Colour a, juce::Colour b)
    {
        return std::abs ((int) a.getRed() - (int) b.getRed()) + std::abs ((int) a.getGreen() - (int) b.getGreen())
               + std::abs ((int) a.getBlue() - (int) b.getBlue());
    };

    auto image = screen.window.paintEverything();
    const auto row = image.getPixelAt (pastIt.x, pastIt.y);
    const auto playing = image.getPixelAt (inClip.x, inClip.y);

    phazite::toggleClipsMuted (screen.getSong(), { clip });
    phazite::test::dispatchPendingMessages();
    image = screen.window.paintEverything();
    const auto muted = image.getPixelAt (inClip.x, inClip.y);
    CHECK (distance (muted, row) < distance (playing, row) / 2);
    CHECK (muted != row); // faint, not gone

    // Screen readers say so too.
    const auto components = phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist);
    REQUIRE (components.size() == 1);
    CHECK (components.getFirst()->getDescription().contains ("Muted"));
}

TEST_CASE ("A track that isn't heard, muted or kept quiet by another's solo, shows its clips faint, as a muted clip shows")
{
    // The owner, 2026-11-07, as other DAWs dim a muted track's clips.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    PlaylistScreen screen;
    const auto first = screen.addClip (0, 0.0, 8.0);
    screen.addClip (1, 0.0, 8.0);
    phazite::test::dispatchPendingMessages();

    // How far a track's clip is from its row's colour past its end, in the middle of the row, between the grid's lines.
    const auto lanesAt = screen.lanesArea().getPosition();
    const auto contrast = [&screen, lanesAt] (int track)
    {
        const auto image = screen.window.paintEverything();
        const auto inClip = lanesAt + screen.at (2.37, track), pastIt = lanesAt + screen.at (12.37, track);
        const auto a = image.getPixelAt (inClip.x, inClip.y), b = image.getPixelAt (pastIt.x, pastIt.y);
        return std::abs ((int) a.getRed() - (int) b.getRed()) + std::abs ((int) a.getGreen() - (int) b.getGreen())
               + std::abs ((int) a.getBlue() - (int) b.getBlue());
    };

    const std::array playing { contrast (0), contrast (1) }; // each in its track's colour
    REQUIRE (playing[0] > 0);
    REQUIRE (playing[1] > 0);
    const auto isFaint = [&contrast, &playing] (int track)
    {
        const auto shown = contrast (track);
        return shown > 0 && shown < playing[(size_t) track] / 2; // faint, not gone
    };

    const auto clipOf = [&screen] (phazite::ClipID clip) -> phazite::ui::ClipComponent*
    {
        for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (component->getClip() == clip)
                return component;

        return nullptr;
    };

    // Muted, its clips are faint, and screen readers say why; unmuted, they are as they were.
    phazite::toggleMute (screen.context, screen.tracks[0]);
    phazite::test::dispatchPendingMessages();
    CHECK (isFaint (0));
    REQUIRE (clipOf (first) != nullptr);
    CHECK (clipOf (first)->getDescription().contains ("isn't heard"));
    phazite::toggleMute (screen.context, screen.tracks[0]);
    phazite::test::dispatchPendingMessages();
    CHECK (contrast (0) == playing[0]);
    CHECK_FALSE (clipOf (first)->getDescription().contains ("isn't heard"));

    // The other track soloed: its clips play, and this one's are faint until the solo goes.
    phazite::toggleSolo (screen.context, screen.tracks[1]);
    phazite::test::dispatchPendingMessages();
    CHECK (isFaint (0));
    CHECK (contrast (1) == playing[1]);
    phazite::toggleSolo (screen.context, screen.tracks[1]);
    phazite::test::dispatchPendingMessages();
    CHECK (contrast (0) == playing[0]);
}

TEST_CASE ("With Snap on, a move takes clips by the grid's steps from where they were: a clip off the grid stays as far off it")
{
    // A drag to another track pulled a clip off the grid onto it, and every selected clip with it: the start snapped, not
    // the move.
    PlaylistScreen screen;
    REQUIRE (screen.playlist.getGrid().snap);
    const auto step = screen.playlist.getGridStepAt ({}).inBeats();
    REQUIRE (step > 0.05);
    const auto offGrid = 4.0 + step * 0.3; // as a clip placed with Alt, or a split's half, is
    const auto clip = screen.addClip (0, offGrid, 4.0);
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (*screen.lanes);
    const auto lower = phazite::ui::TrackHeight::standard / 4;

    // Down a track, and nothing sideways: on the next track, where it was in time.
    const auto from = screen.at (offGrid + 2.0, 0).translated (0, lower);
    mouse.press (from);
    mouse.dragTo (from.translated (0, 5));
    mouse.dragTo (screen.at (offGrid + 2.0, 1).translated (0, lower));
    mouse.release();
    mouse.pause();
    CHECK (screen.getClipStarts (0).empty());
    REQUIRE (screen.getClipStarts (1).size() == 1);
    CHECK (screen.startOf (clip) == doctest::Approx (offGrid));
    CHECK (phazite::describeUndo (&screen.getSong()) == juce::String ("Undo Move Clip"));
    phazite::test::dispatchPendingMessages(); // the playlist shows the clip on its new track

    // Sideways by a bar: a bar later, as far off the grid as it was.
    const auto grabbed = screen.at (offGrid + 2.0, 1).translated (0, lower);
    mouse.press (grabbed);
    mouse.dragTo (grabbed.translated (5, 0));
    mouse.dragTo (grabbed.translated (screen.at (4.0, 0).x - screen.at (0.0, 0).x, 0));
    mouse.release();
    mouse.pause();
    CHECK (screen.startOf (clip) == doctest::Approx (offGrid + 4.0));
}

TEST_CASE ("A Ctrl+click on a clip whose pointer slips copies nothing, and a drag that ends where it began leaves no undo step")
{
    // Ctrl+click toggles a clip, but four pixels of movement began a drag that copied at once: with Snap on the copy stayed
    // on its original, in a sub-row of its own, playing twice.
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 4.0, 4.0);
    screen.getSong().getHistory().clear();
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (*screen.lanes);
    const auto from = screen.at (6.0, 0).translated (0, phazite::ui::TrackHeight::standard / 4);
    auto& selection = screen.context.getSongSelection();
    REQUIRE_FALSE (selection.isSelected (clip));

    // The pointer slips five pixels during a Ctrl+click: the clip is selected, as a Ctrl+click's is; again, and it isn't.
    for (const auto selected : { true, false })
    {
        mouse.press (from, juce::ModifierKeys::commandModifier);
        mouse.dragTo (from.translated (5, 0));
        mouse.release();
        mouse.pause();
        CHECK (screen.getClipStarts (0) == std::vector { 4.0 });
        CHECK (selection.isSelected (clip) == selected);
        CHECK_FALSE (phazite::canUndo (screen.getSong()));
    }

    // A Ctrl+drag makes its copy once it moves it; back where it began, the copy goes, and nothing is left to undo or redo.
    const auto fourBeats = screen.at (4.0, 0).x - screen.at (0.0, 0).x;
    mouse.press (from, juce::ModifierKeys::commandModifier);
    mouse.dragTo (from.translated (5, 0));
    CHECK (screen.getClipStarts (0) == std::vector { 4.0 });
    mouse.dragTo (from.translated (fourBeats, 0));
    CHECK (screen.getClipStarts (0) == std::vector { 4.0, 8.0 });
    mouse.dragTo (from.translated (2, 0));
    mouse.release();
    mouse.pause();
    CHECK (screen.getClipStarts (0) == std::vector { 4.0 });
    CHECK (selection.isSelected (clip)); // the click
    CHECK_FALSE (phazite::canUndo (screen.getSong()));
    CHECK_FALSE (phazite::canRedo (screen.getSong()));

    // A move there and back leaves no step either.
    mouse.press (from);
    mouse.dragTo (from.translated (fourBeats, 0));
    CHECK (screen.startOf (clip) == 8.0);
    mouse.dragTo (from.translated (1, 0));
    mouse.release();
    mouse.pause();
    CHECK (screen.startOf (clip) == 4.0);
    CHECK_FALSE (phazite::canUndo (screen.getSong()));

    // And a Ctrl+drag that ends elsewhere copies, as one step.
    mouse.press (from, juce::ModifierKeys::commandModifier);
    mouse.dragTo (from.translated (5, 0));
    mouse.dragTo (from.translated (2 * fourBeats, 0));
    mouse.release();
    mouse.pause();
    CHECK (screen.getClipStarts (0) == std::vector { 4.0, 12.0 });
    CHECK (phazite::describeUndo (&screen.getSong()) == juce::String ("Undo Copy Clip"));
    phazite::undo (screen.getSong());
    CHECK (screen.getClipStarts (0) == std::vector { 4.0 });
}

TEST_CASE ("A drag of selected clips that ends where it began keeps them all selected, and a click on one still selects it alone")
{
    // A drag by less than half a grid step moves nothing: taken for the click, it selected the clip pressed alone.
    PlaylistScreen screen;
    const auto first = screen.addClip (0, 4.0, 4.0), second = screen.addClip (0, 12.0, 4.0);
    screen.getSong().getHistory().clear();
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (*screen.lanes);
    const auto lower = phazite::ui::TrackHeight::standard / 4;
    const auto from = screen.at (6.0, 0).translated (0, lower);
    auto& selection = screen.context.getSongSelection();
    mouse.click (from);
    mouse.click (screen.at (14.0, 0).translated (0, lower), juce::ModifierKeys::commandModifier);
    REQUIRE (selection.getClips() == std::vector { first, second });

    // The pointer goes five pixels and the mouse goes up: nothing moved, both stay selected, and no undo step.
    mouse.press (from);
    mouse.dragTo (from.translated (5, 0));
    mouse.release();
    mouse.pause();
    CHECK (selection.getClips() == std::vector { first, second });
    CHECK_FALSE (phazite::canUndo (screen.getSong()));

    // There and back likewise.
    mouse.press (from);
    mouse.dragTo (from.translated (5, 0));
    mouse.dragTo (from.translated (screen.at (4.0, 0).x - screen.at (0.0, 0).x, 0));
    CHECK (screen.startOf (first) == 8.0);
    mouse.dragTo (from.translated (1, 0));
    mouse.release();
    mouse.pause();
    CHECK (screen.getClipStarts (0) == std::vector { 4.0, 12.0 });
    CHECK (selection.getClips() == std::vector { first, second });
    CHECK_FALSE (phazite::canUndo (screen.getSong()));

    // A Ctrl+press that slips still takes the clip out, as its click does; a click without a drag selects one alone.
    mouse.press (from, juce::ModifierKeys::commandModifier);
    mouse.dragTo (from.translated (5, 0));
    mouse.release();
    mouse.pause();
    CHECK (selection.getClips() == std::vector { second });
    mouse.click (from, juce::ModifierKeys::commandModifier);
    REQUIRE (selection.getClips().size() == 2);
    mouse.click (from);
    CHECK (selection.getClips() == std::vector { first });
}

TEST_CASE ("A sound file dropped on a track's row in the playlist becomes a clip there, from the beat under it, selected, in one undo step")
{
    // As Explorer drops a file: the playlist, a JUCE file drag's target, is asked whether it wants the files, told where they
    // move, and given them, at a place in its own coordinates.
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    const auto tracks = phazite::ensureTracks (song, 2);
    song.getHistory().clear();
    auto& playlist = screen.showView<phazite::ui::Playlist> ("view.playlist");
    auto* lanes = phazite::test::findComponentWithTitle (playlist, "Tracks");
    REQUIRE (lanes != nullptr);

    auto& dropTarget = static_cast<juce::FileDragAndDropTarget&> (playlist); // as JUCE finds it under the files
    const auto sound = phazite::test::writeSound (screen.temp.folder.getChildFile ("Dropped.wav"), 1.0);
    const auto text = screen.temp.folder.getChildFile ("Notes.txt");
    REQUIRE (text.replaceWithText ("not a sound"));
    CHECK (dropTarget.isInterestedInFileDrag ({ sound.getFullPathName() }));
    CHECK_FALSE (dropTarget.isInterestedInFileDrag ({ text.getFullPathName() }));

    // On the second track's row, half a beat after beat 4: from beat 4, the grid's line before it.
    const auto rowHeight = [&context] (phazite::TrackID track)
    { return phazite::ui::getTrackHeight (phazite::getTrackRow (context, track).value_or (phazite::TrackRow())); };
    const juce::Point<int> inLanes (juce::roundToInt (playlist.getView().beatToX (beats (4.5))),
                                    rowHeight (tracks[0]) + rowHeight (tracks[1]) / 2);
    const auto at = playlist.getLocalPoint (lanes, inLanes);
    dropTarget.fileDragMove ({ sound.getFullPathName() }, at.x, at.y);
    dropTarget.filesDropped ({ sound.getFullPathName() }, at.x, at.y);
    CHECK (phazite::getClips (context, tracks[1]).empty()); // read in the background (known bug 123): added once it is
    phazite::test::waitForAudioWork (context);
    phazite::test::dispatchPendingMessages();

    CHECK (phazite::getClips (context, tracks[0]).empty());
    const auto clips = phazite::getClips (context, tracks[1]);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (4.0));
    REQUIRE (phazite::isAudioClip (song, clips[0].id));
    CHECK (phazite::getClipFile (song, clips[0].id).getFileNameWithoutExtension().startsWith ("Dropped"));
    CHECK (getSelection (context).isSelected (clips[0].id));
    REQUIRE (phazite::canUndo (song));
    phazite::undo (song);
    CHECK (phazite::getClips (context, tracks[1]).empty());
    CHECK_FALSE (phazite::canUndo (song));
}

TEST_CASE ("WAV, FLAC and MP3 files dropped under the last track each get a track of their own, in one undo step")
{
    // As Explorer drops them, chosen together.
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    const auto before = phazite::getTrackIDs (song);
    song.getHistory().clear();
    auto& playlist = screen.showView<phazite::ui::Playlist> ("view.playlist");
    auto* lanes = phazite::test::findComponentWithTitle (playlist, "Tracks");
    REQUIRE (lanes != nullptr);

    // The same second of a sound in each format.
    const auto wav = phazite::test::writeSound (screen.temp.folder.getChildFile ("Kick.wav"), 1.0);
    const auto flac = wav.getSiblingFile ("Pad.flac"), mp3 = wav.getSiblingFile ("Voice.mp3");
    const auto reader = phazite::makeAudioReader (wav);
    REQUIRE (reader != nullptr);
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (flac);
    auto flacWriter = juce::FlacAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                                           .withSampleRate (reader->sampleRate)
                                                                           .withNumChannels ((int) reader->numChannels)
                                                                           .withBitsPerSample (24));
    REQUIRE (flacWriter != nullptr);
    REQUIRE (flacWriter->writeFromAudioReader (*reader, 0, reader->lengthInSamples));
    flacWriter.reset();
    juce::AudioBuffer<float> sound (2, (int) reader->lengthInSamples);
    REQUIRE (reader->read (&sound, 0, sound.getNumSamples(), 0, true, true));
    const auto mp3Writer = phazite::Mp3Writer::create (mp3, reader->sampleRate, 192);
    REQUIRE (mp3Writer != nullptr);
    REQUIRE (mp3Writer->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()));
    REQUIRE (mp3Writer->finish());

    // Half a beat after beat 4: from beat 4, the grid's line before it.
    const juce::StringArray paths { wav.getFullPathName(), flac.getFullPathName(), mp3.getFullPathName() };
    const juce::Point<int> inLanes (juce::roundToInt (playlist.getView().beatToX (beats (4.5))), lanes->getHeight() - 10);
    const auto at = playlist.getLocalPoint (lanes, inLanes);
    auto& dropTarget = static_cast<juce::FileDragAndDropTarget&> (playlist);
    REQUIRE (dropTarget.isInterestedInFileDrag (paths));
    dropTarget.fileDragMove (paths, at.x, at.y);
    dropTarget.filesDropped (paths, at.x, at.y);
    phazite::test::waitForAudioWork (context);
    phazite::test::dispatchPendingMessages();

    const auto after = phazite::getTrackIDs (song);
    REQUIRE (after.size() == before.size() + 3);
    CHECK (std::equal (before.begin(), before.end(), after.begin()));

    for (size_t i = 0; i < 3; ++i)
    {
        const auto file = juce::File (paths[(int) i]);
        INFO (file.getFileName());
        const auto track = after[before.size() + i];
        CHECK (phazite::getTrackName (song, track) == file.getFileNameWithoutExtension());
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (phazite::isAudioClip (song, clips[0].id));
        CHECK (phazite::getClipFile (song, clips[0].id).getFileExtension() == file.getFileExtension());
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (4.0));
        CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.0)); // a second at 120 BPM
    }

    phazite::undo (song);
    CHECK (phazite::getTrackIDs (song) == before);
    CHECK_FALSE (phazite::canUndo (song));
}

TEST_CASE ("Only the tracks in view have headers, made as they scroll into view; one being renamed stays while it scrolls away and back")
{
    PlaylistScreen screen;
    const auto tracks = phazite::ensureTracks (screen.getSong(), 40);
    phazite::test::dispatchPendingMessages();

    const auto headerOf = [&screen] (phazite::TrackID track) -> phazite::ui::TrackHeader*
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == track)
                return header;

        return nullptr;
    };

    // The rows in view and one more, not the last; a screen reader hears how many tracks there are.
    CHECK (phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist).size() < 20);
    REQUIRE (headerOf (tracks.front()) != nullptr);
    CHECK (headerOf (tracks.back()) == nullptr);
    auto* column = phazite::test::findComponentWithTitle (screen.playlist, "Track headers");
    REQUIRE (column != nullptr);
    CHECK (column->getDescription().startsWith ("40 tracks"));

    // The first track's name being typed.
    juce::Component::SafePointer<phazite::ui::TrackHeader> renamed (headerOf (tracks.front()));
    renamed->startRenaming();
    juce::Component::SafePointer<juce::TextEditor> field (phazite::test::findAll<juce::TextEditor> (*renamed).getFirst());
    REQUIRE (field != nullptr);
    REQUIRE (field->hasKeyboardFocus (false));
    field->setText ("Lead");

    // The rows scrolled to the last track and back meanwhile, as the playlist scrolls a lane just shown into view (JUCE's
    // label holds the mouse off while its name is typed, so the wheel can't): the header stays, and its field with what was
    // typed in it.
    juce::ScrollBar* rowsBar = nullptr;

    for (auto* bar : phazite::test::findAll<juce::ScrollBar> (screen.playlist))
        if (bar->isVertical() && bar->getParentComponent() == &screen.playlist)
            rowsBar = bar;

    REQUIRE (rowsBar != nullptr);
    rowsBar->setCurrentRangeStart (rowsBar->getMaximumRangeLimit(), juce::sendNotificationSync);
    phazite::test::dispatchPendingMessages(); // what a jump leaves is made a turn of the message loop later
    REQUIRE (headerOf (tracks.back()) != nullptr);
    CHECK (renamed != nullptr);
    CHECK (field != nullptr);
    CHECK (headerOf (tracks[1]) == nullptr); // the others near the top left

    rowsBar->setCurrentRangeStart (0.0, juce::sendNotificationSync);
    phazite::test::dispatchPendingMessages();
    REQUIRE (renamed != nullptr);
    CHECK (headerOf (tracks.front()) == renamed.getComponent());
    CHECK (headerOf (tracks.back()) == nullptr);
    REQUIRE (field != nullptr);
    CHECK (field->getText() == "Lead");

    // Enter keeps the name.
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getTrackRow (screen.context, tracks.front())->name == "Lead");
    REQUIRE (headerOf (tracks.front()) != nullptr);
    CHECK (headerOf (tracks.front())->getTitle() == "Lead");
}

TEST_CASE ("The Tab key goes on from the last track header in view to the next track's, which scrolls into view")
{
    PlaylistScreen screen;
    const auto tracks = phazite::ensureTracks (screen.getSong(), 40);
    phazite::test::dispatchPendingMessages();

    const auto headerOf = [&screen] (phazite::TrackID track) -> phazite::ui::TrackHeader*
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == track)
                return header;

        return nullptr;
    };

    // The last header whole in view, its mute switch given the keys.
    const auto inView = [&screen] (juce::Component& header)
    {
        return screen.lanesArea().getY() <= header.getScreenY() - screen.playlist.getScreenY()
               && header.getScreenBounds().getBottom() <= screen.playlist.getScreenY() + screen.lanesArea().getBottom();
    };
    auto lastWhole = 0;

    while (headerOf (tracks[(size_t) lastWhole + 1]) != nullptr && inView (*headerOf (tracks[(size_t) lastWhole + 1])))
        ++lastWhole;

    auto* switches = phazite::test::findAll<phazite::ui::TrackSwitch> (*headerOf (tracks[(size_t) lastWhole])).getFirst();
    REQUIRE (switches != nullptr);
    switches->grabKeyboardFocus();
    REQUIRE (switches->hasKeyboardFocus (false));

    const auto next = tracks[(size_t) lastWhole + 1];
    const auto nextHasFocus = [&] { return headerOf (next) != nullptr && headerOf (next)->hasKeyboardFocus (true); };

    for (int i = 0; i < 20 && ! nextHasFocus(); ++i)
        screen.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));

    REQUIRE (nextHasFocus());
    phazite::test::dispatchPendingMessages(); // it scrolls into view as the focus has moved
    CHECK (inView (*headerOf (next)));
    CHECK (headerOf (tracks[(size_t) lastWhole + 2]) != nullptr); // the one after it, for the Tab key to go on to
}

TEST_CASE ("A clip dragged while a note is added to another goes where it is let go, and the other shows its note")
{
    PlaylistScreen screen;
    const auto dragged = screen.addClip (0, 0.0, 4.0);
    const auto other = screen.addClip (2, 8.0, 4.0);
    phazite::test::dispatchPendingMessages();

    const auto componentOf = [&screen] (phazite::ClipID clip) -> phazite::ui::ClipComponent*
    {
        for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
            if (component->getClip() == clip)
                return component;

        return nullptr;
    };

    juce::Component::SafePointer<phazite::ui::ClipComponent> draggedComponent (componentOf (dragged));
    REQUIRE (draggedComponent != nullptr);
    REQUIRE (componentOf (other) != nullptr);

    // The lower half of a clip moves it (the Smart Tool).
    phazite::test::Mouse mouse (*screen.lanes);
    const auto beat = screen.playlist.getView().pixelsPerBeat;
    const auto start = screen.at (1.0, 0).translated (0, phazite::ui::TrackHeight::standard / 4);
    mouse.press (start);
    mouse.dragTo (start.translated (juce::roundToInt (beat * 2.0), 0));
    const auto moving = screen.startOf (dragged);
    CHECK (moving > 0.0);

    // Meanwhile a note is added to the other clip (as the piano roll adds one, or Undo puts one back): that clip shows it, and
    // the dragged one stays where the drag has it, with its component.
    screen.window.takeRepaintedArea();
    phazite::addNote (screen.context, other, 60, beats (0.0), phazite::BeatDuration::fromBeats (1.0), 100);
    phazite::test::dispatchPendingMessages();
    const auto repainted = screen.window.takeRepaintedArea().getBounds();
    CHECK (repainted.contains (screen.window.getLocalArea (screen.lanes, screen.boundsOf (other))));
    CHECK (draggedComponent != nullptr);
    CHECK (screen.boundsOf (dragged).getX() == screen.playlist.getView().beatToColumn (beats (moving)));

    mouse.dragTo (start.translated (juce::roundToInt (beat * 4.0), 0));
    mouse.release();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.startOf (dragged) > moving);
    CHECK (draggedComponent != nullptr);
    CHECK (screen.boundsOf (dragged).getX() == screen.playlist.getView().beatToColumn (beats (screen.startOf (dragged))));
    CHECK (phazite::getClipNotes (screen.getSong(), other).size() == 1);
    CHECK (screen.startOf (other) == doctest::Approx (8.0));
}

TEST_CASE ("A track header dragged past the playlist's foot stays while the tracks scroll under it, and moves its track there")
{
    PlaylistScreen screen;
    const auto tracks = phazite::ensureTracks (screen.getSong(), 40);
    phazite::test::dispatchPendingMessages();

    const auto headerOf = [&screen] (phazite::TrackID track) -> phazite::ui::TrackHeader*
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == track)
                return header;

        return nullptr;
    };

    // Pressed on its name, and dragged down past the lanes' foot, where the tracks scroll along.
    juce::Component::SafePointer<phazite::ui::TrackHeader> dragged (headerOf (tracks.front()));
    REQUIRE (dragged != nullptr);
    phazite::test::Mouse mouse (screen.playlist);
    const auto start = screen.playlist.getLocalPoint (dragged, juce::Point<int> (60, dragged->getHeight() / 2));
    mouse.press (start);

    for (int i = 0; i < 400 && headerOf (tracks.back()) == nullptr; ++i)
        mouse.dragTo ({ start.x, screen.playlist.getHeight() + 20 + i % 2 });

    REQUIRE (headerOf (tracks.back()) != nullptr); // scrolled to the end
    CHECK (dragged != nullptr);                    // and its header still there, out of view, with the mouse
    CHECK (headerOf (tracks[1]) == nullptr);

    // Let go under the last track: the track goes to the end.
    mouse.dragTo ({ start.x, screen.lanesArea().getBottom() - 4 });
    mouse.release();
    phazite::test::dispatchPendingMessages();
    const auto order = phazite::getAllPlaylistTracks (screen.context);
    REQUIRE (order.size() == tracks.size());
    CHECK (order.front() == tracks[1]);
    CHECK (std::find (order.end() - 3, order.end(), tracks.front()) != order.end());
}

namespace
{
// What a component draws, into a software image, children and all.
juce::Image pictureOf (juce::Component& component)
{
    juce::Image image (juce::Image::ARGB, std::max (1, component.getWidth()), std::max (1, component.getHeight()), true,
                       juce::SoftwareImageType());
    juce::Graphics g (image);
    component.paintEntireComponent (g, false);
    return image;
}

bool isSamePicture (const juce::Image& a, const juce::Image& b)
{
    if (a.getBounds() != b.getBounds())
        return false;

    for (int y = 0; y < a.getHeight(); ++y)
        for (int x = 0; x < a.getWidth(); ++x)
            if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                return false;

    return true;
}

juce::ScrollBar* getRowsScrollBar (juce::Component& playlist)
{
    for (auto* bar : phazite::test::findAll<juce::ScrollBar> (playlist))
        if (bar->isVertical() && bar->getParentComponent() == &playlist)
            return bar;

    return nullptr;
}

// What the playlist shows, as a second one made now on the same project shows it, which reads the whole song as it opens: the
// first brought only what changed up to date (Playlist::showChangedClips()). Every clip the same (where it is, its look, what
// it draws, what a screen reader hears of it), and the lanes (the folders' rows) and the overview the same pixels.
void checkShowsAsBuiltAfresh (PlaylistScreen& screen)
{
    phazite::test::dispatchPendingMessages();
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::Playlist fresh { commands, screen.context };
    phazite::test::TestWindow window { fresh, screen.window.getWidth(), screen.window.getHeight() };
    phazite::test::dispatchPendingMessages();

    // The same rows in view.
    auto* shownBar = getRowsScrollBar (screen.playlist);
    auto* freshBar = getRowsScrollBar (fresh);
    REQUIRE (shownBar != nullptr);
    REQUIRE (freshBar != nullptr);
    freshBar->setCurrentRangeStart (shownBar->getCurrentRangeStart(), juce::sendNotificationSync);
    REQUIRE (juce::exactlyEqual (fresh.getView().pixelsPerBeat, screen.playlist.getView().pixelsPerBeat));
    REQUIRE (fresh.getView().start == screen.playlist.getView().start);

    auto* freshLanes = phazite::test::findComponentWithTitle (fresh, "Tracks");
    REQUIRE (freshLanes != nullptr);
    const auto shown = phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist);
    const auto made = phazite::test::findAll<phazite::ui::ClipComponent> (fresh);
    CHECK (shown.size() == made.size());

    for (auto* clip : made)
    {
        INFO ("the clip " << (juce::int64) clip->getClip().getRaw());
        const auto found = std::find_if (shown.begin(), shown.end(), [clip] (auto* c) { return c->getClip() == clip->getClip(); });
        REQUIRE (found != shown.end());
        auto* other = *found;
        CHECK (screen.lanes->getLocalArea (other, other->getLocalBounds()) == freshLanes->getLocalArea (clip, clip->getLocalBounds()));
        CHECK (other->getColour() == clip->getColour());
        CHECK (other->isFaint() == clip->isFaint());
        CHECK (other->isFrozen() == clip->isFrozen());
        CHECK (other->getLabel() == clip->getLabel());
        CHECK (other->getTitle() == clip->getTitle());
        CHECK (other->getDescription() == clip->getDescription());
        CHECK (isSamePicture (pictureOf (*other), pictureOf (*clip)));
    }

    CHECK (isSamePicture (pictureOf (*screen.lanes), pictureOf (*freshLanes)));
    auto* shownOverview = phazite::test::findComponentWithTitle (screen.playlist, "Overview");
    auto* freshOverview = phazite::test::findComponentWithTitle (fresh, "Overview");
    REQUIRE (shownOverview != nullptr);
    REQUIRE (freshOverview != nullptr);
    CHECK (isSamePicture (pictureOf (*shownOverview), pictureOf (*freshOverview)));
}

phazite::ui::ClipComponent* findClipComponent (PlaylistScreen& screen, phazite::ClipID clip)
{
    for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (screen.playlist))
        if (component->getClip() == clip)
            return component;

    return nullptr;
}
} // namespace

TEST_CASE ("A clip dragged to another track takes that track's look, as a playlist made afresh shows it, and back with Undo and Redo")
{
    PlaylistScreen screen;
    using Key = phazite::TrackColourKey;
    phazite::setTrackColours (screen.context, { screen.tracks[0] }, Key::vermilion);
    phazite::setTrackColours (screen.context, { screen.tracks[1] }, Key::blue);
    const auto red = phazite::ui::getTrackHue (Key::vermilion, *screen.lanes), blue = phazite::ui::getTrackHue (Key::blue, *screen.lanes);
    phazite::toggleMute (screen.context, screen.tracks[2]); // not heard
    const auto dragged = screen.addClip (0, 0.0, 4.0);
    const auto unheard = screen.addClip (2, 8.0, 4.0);
    phazite::test::dispatchPendingMessages();
    REQUIRE (findClipComponent (screen, dragged) != nullptr);
    CHECK (findClipComponent (screen, dragged)->getColour() == red);
    CHECK (findClipComponent (screen, unheard)->isFaint());

    // Dragged by its lower half (the Smart Tool moves it) down to the blue track: blue, in the middle of the drag and after.
    phazite::test::Mouse mouse (*screen.lanes);
    const auto start = screen.at (1.0, 0).translated (0, phazite::ui::TrackHeight::standard / 4);
    mouse.press (start);
    mouse.dragTo (start.translated (4, screen.heightOf (0)));
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.getSong().getHistory().canUndo());
    CHECK (phazite::getClipTrack (screen.getSong(), dragged) == screen.tracks[1]);
    CHECK (findClipComponent (screen, dragged)->getColour() == blue);
    checkShowsAsBuiltAfresh (screen);
    mouse.release();
    checkShowsAsBuiltAfresh (screen);

    // From the track that isn't heard to one that is: no longer faint, and a screen reader no longer hears that it isn't.
    const auto from = screen.at (9.0, 2).translated (0, phazite::ui::TrackHeight::standard / 4);
    mouse.press (from);
    mouse.dragTo (from.translated (4, -screen.heightOf (1)));
    mouse.release();
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getClipTrack (screen.getSong(), unheard) == screen.tracks[1]);
    CHECK_FALSE (findClipComponent (screen, unheard)->isFaint());
    CHECK_FALSE (findClipComponent (screen, unheard)->getDescription().contains ("isn't heard"));
    checkShowsAsBuiltAfresh (screen);

    // Undo puts each back on its track, in its look, and Redo again.
    for (int i = 0; i < 2; ++i)
    {
        phazite::undo (screen.getSong());
        checkShowsAsBuiltAfresh (screen);
    }

    CHECK (findClipComponent (screen, dragged)->getColour() == red);
    CHECK (findClipComponent (screen, unheard)->isFaint());

    for (int i = 0; i < 2; ++i)
    {
        phazite::redo (screen.getSong());
        checkShowsAsBuiltAfresh (screen);
    }

    CHECK (findClipComponent (screen, dragged)->getColour() == blue);
    CHECK_FALSE (findClipComponent (screen, unheard)->isFaint());
}

TEST_CASE ("A note added to a clip with aliases on other tracks shows on every one of them, as a playlist made afresh shows it")
{
    PlaylistScreen screen;
    const auto clip = screen.addClip (0, 0.0, 4.0);
    phazite::test::dispatchPendingMessages();
    const auto aliases = phazite::copyClips (screen.context, { clip }, true);
    REQUIRE (aliases.size() == 1);
    phazite::moveClip (screen.context, aliases[0], beats (8.0), screen.tracks[2]);
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getLinkedClips (screen.context, clip).size() == 2);

    screen.window.takeRepaintedArea();
    phazite::addNote (screen.context, clip, 64, beats (1.0), phazite::BeatDuration::fromBeats (1.0), 100);
    phazite::test::dispatchPendingMessages();
    const auto repainted = screen.window.takeRepaintedArea();

    for (const auto each : { clip, aliases[0] })
    {
        INFO ("the clip " << (juce::int64) each.getRaw());
        CHECK (phazite::getClipNotes (screen.getSong(), each).size() == 1);
        CHECK (repainted.containsRectangle (screen.window.getLocalArea (screen.lanes, screen.boundsOf (each))));
    }

    checkShowsAsBuiltAfresh (screen);
}

TEST_CASE ("A clip moved into a collapsed folder's track and out again shows in the folder's row and the overview, as made afresh")
{
    PlaylistScreen screen;
    const auto folder = phazite::addTrackAtEnd (screen.context, true);
    phazite::moveTracksTo (screen.context, { screen.tracks[2] }, folder, phazite::TrackDrop::into);
    phazite::setCollapsed (screen.context, folder, true);
    const auto clip = screen.addClip (0, 0.0, 4.0);
    phazite::test::dispatchPendingMessages();
    checkShowsAsBuiltAfresh (screen);

    // Into the hidden track: off the first row, onto the folder's.
    phazite::moveClip (screen.context, clip, beats (4.0), screen.tracks[2]);
    phazite::test::dispatchPendingMessages();
    CHECK (findClipComponent (screen, clip) == nullptr);
    checkShowsAsBuiltAfresh (screen);

    // A note added to it there, and moved within it: the folder's row and the overview follow.
    phazite::addNote (screen.context, clip, 60, beats (0.0), phazite::BeatDuration::fromBeats (1.0), 100);
    checkShowsAsBuiltAfresh (screen);
    phazite::moveClip (screen.context, clip, beats (12.0), screen.tracks[2]);
    checkShowsAsBuiltAfresh (screen);

    // And out again.
    phazite::moveClip (screen.context, clip, beats (2.0), screen.tracks[1]);
    phazite::test::dispatchPendingMessages();
    CHECK (findClipComponent (screen, clip) != nullptr);
    checkShowsAsBuiltAfresh (screen);
}

TEST_CASE ("Shift+Tab goes back from the first track header in view to the one above it, which scrolls into view")
{
    PlaylistScreen screen;
    const auto tracks = phazite::ensureTracks (screen.getSong(), 40);
    phazite::test::dispatchPendingMessages();

    const auto headerOf = [&screen] (phazite::TrackID track) -> phazite::ui::TrackHeader*
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (header->getTrack() == track)
                return header;

        return nullptr;
    };

    const auto inView = [&screen] (juce::Component& header)
    {
        const auto area = screen.lanesArea() + screen.playlist.getScreenPosition();
        return area.getY() <= header.getScreenY() && header.getScreenBounds().getBottom() <= area.getBottom();
    };

    // Scrolled half way down, a part of a row more, so that the row above the first whole one is cut by the view's top.
    auto* bar = getRowsScrollBar (screen.playlist);
    REQUIRE (bar != nullptr);
    bar->setCurrentRangeStart (bar->getMaximumRangeLimit() / 2 + 7, juce::sendNotificationSync);
    phazite::test::dispatchPendingMessages();
    auto firstWhole = 0;

    while (headerOf (tracks[(size_t) firstWhole]) == nullptr || ! inView (*headerOf (tracks[(size_t) firstWhole])))
        ++firstWhole;

    REQUIRE (firstWhole >= 2);
    auto* switches = phazite::test::findAll<phazite::ui::TrackSwitch> (*headerOf (tracks[(size_t) firstWhole])).getFirst();
    REQUIRE (switches != nullptr);
    switches->grabKeyboardFocus();

    const auto previous = tracks[(size_t) firstWhole - 1];
    const auto previousHasFocus = [&] { return headerOf (previous) != nullptr && headerOf (previous)->hasKeyboardFocus (true); };

    for (int i = 0; i < 20 && ! previousHasFocus(); ++i)
        screen.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey, juce::ModifierKeys::shiftModifier, 0));

    REQUIRE (previousHasFocus());
    phazite::test::dispatchPendingMessages(); // it scrolls into view as the focus has moved
    CHECK (inView (*headerOf (previous)));
    CHECK (headerOf (tracks[(size_t) firstWhole - 2]) != nullptr); // the one before it, for the keys to go on to
}

TEST_CASE ("Only the automation lanes in view have components; a point dragged in one stays dragged while the view scrolls")
{
    PlaylistScreen screen;
    const auto tracks = phazite::ensureTracks (screen.getSong(), 40);

    for (const auto track : tracks)
    {
        const auto volume = phazite::getVolume (screen.context, track);
        phazite::showAutomationLane (volume);
        phazite::addAutomationPoint (screen.context, volume.getRef(), { beats (2.0), 0.5f });
    }

    phazite::test::dispatchPendingMessages();
    const auto volume = phazite::getVolume (screen.context, tracks.front()).getRef();

    // The first track's lane is under its row: its point, in the middle of the lane's height at beat 2.
    const auto row = screen.heightOf (0);
    auto* laneView = screen.lanes->getComponentAt (screen.at (2.0, 0).withY (row + 4));
    REQUIRE (laneView != nullptr);
    REQUIRE (laneView != screen.lanes);
    juce::Component::SafePointer<juce::Component> pressedLane (laneView);
    const auto lanePoint =
        juce::Point<int> (screen.at (2.0, 0).x, screen.lanes->getLocalArea (laneView, laneView->getLocalBounds()).getCentreY());

    // The lanes far down have no components.
    auto* bar = getRowsScrollBar (screen.playlist);
    REQUIRE (bar != nullptr);
    const auto countAll = [&screen] { return phazite::test::findAll<juce::Component> (screen.playlist).size(); };
    const auto before = countAll();

    // The point pressed and dragged up; the view scrolled to the end meanwhile, and back.
    phazite::test::Mouse mouse (*screen.lanes);
    mouse.press (lanePoint);
    mouse.dragTo (lanePoint.translated (0, -6));
    bar->setCurrentRangeStart (bar->getMaximumRangeLimit(), juce::sendNotificationSync);
    CHECK (pressedLane != nullptr); // kept, while its point is dragged
    CHECK (countAll() < before + 10);
    bar->setCurrentRangeStart (0.0, juce::sendNotificationSync);
    REQUIRE (pressedLane != nullptr);
    mouse.dragTo (lanePoint.translated (0, -12));
    mouse.release();
    phazite::test::dispatchPendingMessages();
    const auto points = phazite::getAutomationPoints (screen.context, volume);
    REQUIRE (points.size() == 1);
    CHECK (points[0].position > 0.5f);

    // One undo step, which puts it back.
    phazite::undo (screen.getSong());
    CHECK (phazite::getAutomationPoints (screen.context, volume)[0].position == doctest::Approx (0.5f));
}

//==============================================================================
// Scrolls by hand while the display's frames come (TimelineEditor::scrollViewTo()). The owner, 2026-11-16: "when scrolling
// the horizontal bar on a playlist song, it can be visually choppy/laggy", the song playing, either bar dragged, in the
// release build: a mouse that reports a thousand times a second moved the view at each report.
namespace
{
// Where the view is in the song's pixels, the part of a step its parts are shifted by counted in.
double placeOf (const phazite::ui::Playlist& playlist)
{
    return playlist.getView().start.inBeats() * playlist.getView().pixelsPerBeat + (double) playlist.getTimelineParts().getShift();
}

juce::ScrollBar* getTimelineScrollBar (phazite::ui::Playlist& playlist)
{
    for (auto* bar : phazite::test::findAll<juce::ScrollBar> (playlist))
        if (! bar->isVertical())
            return bar;

    return nullptr;
}
} // namespace

TEST_CASE ("While the display's frames come, the overview's drag moves the view once a frame, gliding to where the pointer took it")
{
    PlaylistScreen screen;
    REQUIRE (screen.addClip (0, 0.0, 4.0).isValid());
    REQUIRE (screen.addClip (2, 32.0, 4.0).isValid());
    phazite::test::dispatchPendingMessages();
    auto* overview = phazite::test::findComponentWithTitle (screen.playlist, "Overview");
    auto* timeline = getTimelineScrollBar (screen.playlist);
    REQUIRE (overview != nullptr);
    REQUIRE (timeline != nullptr);
    auto& playlist = screen.playlist;
    CHECK_FALSE (playlist.getScrolls().isAtFrames()); // a window on no screen: scrolls go at once, as every other test has them
    playlist.setScrollingAtFrames (true);

    // Sixteen of the mouse's reports, a pixel of the overview each, as a frame's are at a thousand a second: none moves the
    // view, and the thumb, which shows where the view is going, goes with the pointer.
    const auto before = playlist.getView().start;
    const auto shown = timeline->getCurrentRange();
    const juce::Point<int> thumb (juce::roundToInt (shown.getLength() / timeline->getRangeLimit().getLength() * overview->getWidth() / 2.0),
                                  overview->getHeight() / 2);
    phazite::test::Mouse mouse (*overview);
    mouse.setEventInterval (1);
    mouse.press (thumb);

    for (int report = 1; report <= 16; ++report)
        mouse.dragTo (thumb.translated (report, 0));

    CHECK (playlist.getView().start == before);
    const auto target = playlist.getScrollTarget();
    CHECK (target > before);
    CHECK (timeline->getCurrentRange().getStart() == doctest::Approx (target.inBeats()));
    const auto targetPlace = target.inBeats() * playlist.getView().pixelsPerBeat;
    REQUIRE (targetPlace - placeOf (playlist) > 20.0); // a pixel of the overview is several of the song

    // The frames: each takes the view a share of the way, never back, between pixels (the view on whole steps, its parts
    // shifted by the rest), until it rests on the target's whole step.
    auto seconds = 100.0, last = placeOf (playlist);
    auto frames = 0, between = 0;

    while (playlist.getScrollTarget() != playlist.getView().start || playlist.getTimelineParts().getShift() > 0.0f)
    {
        REQUIRE (++frames < 60);
        seconds += 1.0 / 60.0;
        playlist.showFrame (seconds);
        const auto now = placeOf (playlist);
        CHECK (now > last);
        CHECK (now <= targetPlace);
        CHECK (playlist.getTimelineParts().getShift() >= 0.0f);
        CHECK (playlist.getTimelineParts().getShift() < (float) playlist.getEditorView().getStep());
        CHECK (playlist.getView().start.inBeats() * playlist.getView().pixelsPerBeat
               == doctest::Approx (std::round (playlist.getView().start.inBeats() * playlist.getView().pixelsPerBeat)));
        between += playlist.getTimelineParts().getShift() > 0.0f ? 1 : 0;
        last = now;
    }

    CHECK (frames >= 4);  // it glides
    CHECK (frames <= 20); // and is there within a third of a second
    CHECK (between >= 2);
    CHECK (playlist.getView().start == target);

    // A frame more moves nothing, and the mouse let go leaves the view there.
    playlist.showFrame (seconds + 1.0 / 60.0);
    mouse.release();
    CHECK (playlist.getView().start == target);
    CHECK (playlist.getTimelineParts().getShift() == 0.0f);

    // The wheel, two notches before a frame: both counted, from where the view was going.
    const auto centre = screen.lanesArea().getCentre();
    phazite::test::Mouse wheel (playlist);
    wheel.wheel (centre, -0.1f, juce::ModifierKeys::shiftModifier);
    const auto afterOne = playlist.getScrollTarget();
    CHECK (afterOne > target);
    CHECK (playlist.getView().start == target);
    wheel.wheel (centre, -0.1f, juce::ModifierKeys::shiftModifier);

    // As far again, to a step of the view: each lands on a whole one, and a notch isn't a whole count of them everywhere
    // (Linux's is another than Windows').
    const auto stepInBeats = playlist.getEditorView().getStep() / playlist.getView().pixelsPerBeat;
    CHECK (std::abs ((playlist.getScrollTarget() - afterOne).inBeats() - (afterOne - target).inBeats()) <= stepInBeats + 1.0e-9);

    // The view put somewhere meanwhile (a zoom, a command) drops what was on its way.
    playlist.setViewStart (before);
    CHECK (playlist.getScrollTarget() == before);
    playlist.showFrame (seconds + 2.0 / 60.0);
    CHECK (playlist.getView().start == before);

    // No longer waiting for frames, what waits goes at once.
    wheel.wheel (centre, -0.1f, juce::ModifierKeys::shiftModifier);
    CHECK (playlist.getView().start == before);
    playlist.setScrollingAtFrames (false);
    const auto scrolled = playlist.getView().start;
    CHECK (scrolled > before);

    // And a pan, the song held by the middle button, goes straight where the pointer took it at the next frame.
    playlist.setScrollingAtFrames (true);
    phazite::test::Mouse pan (*screen.lanes);
    pan.press ({ 300, 20 }, juce::ModifierKeys::middleButtonModifier);
    pan.dragTo ({ 280, 20 });
    pan.dragTo ({ 270, 20 });
    CHECK (playlist.getView().start == scrolled);
    playlist.showFrame (seconds + 3.0 / 60.0);
    CHECK ((playlist.getView().start - scrolled).inBeats() * playlist.getView().pixelsPerBeat == doctest::Approx (30.0));
    CHECK (playlist.getTimelineParts().getShift() == 0.0f);
    pan.release();
}

TEST_CASE ("While the display's frames come, the rows' scroll bar and the wheel scroll the rows once a frame")
{
    PlaylistScreen screen;
    phazite::ensureTracks (screen.getSong(), 30);
    phazite::test::dispatchPendingMessages();
    auto& playlist = screen.playlist;
    auto* bar = getRowsScrollBar (playlist);
    REQUIRE (bar != nullptr);
    REQUIRE (bar->isVisible());

    // How far the rows are scrolled: the track headers' holder, moved up by it.
    auto* header = phazite::test::findAll<phazite::ui::TrackHeader> (playlist).getFirst();
    REQUIRE (header != nullptr);
    auto* headers = header->getParentComponent();
    const auto scrolled = [headers] { return -headers->getY(); };
    REQUIRE (scrolled() == 0);
    playlist.setScrollingAtFrames (true);

    // The bar moved three times before a frame, as the mouse's reports move it: the rows go where the last put them, once.
    for (const auto y : { 40.0, 90.0, 120.0 })
        bar->setCurrentRangeStart (y, juce::sendNotificationSync);

    CHECK (scrolled() == 0);
    playlist.showFrame (100.0);
    CHECK (scrolled() == 120);
    CHECK (bar->getCurrentRangeStart() == doctest::Approx (120.0));

    // The wheel, two notches before a frame: both counted.
    phazite::test::Mouse mouse (playlist);
    const auto centre = screen.lanesArea().getCentre();
    mouse.wheel (centre, -0.1f);
    mouse.wheel (centre, -0.1f);
    CHECK (scrolled() == 120);
    playlist.showFrame (100.0 + 1.0 / 60.0);
    const auto afterWheel = scrolled();
    CHECK (afterWheel > 120);

    // Without frames, a notch at once: half of the two, to the part of a pixel the wheel keeps from each turn for the next.
    playlist.setScrollingAtFrames (false);
    mouse.wheel (centre, -0.1f);
    CHECK (std::abs ((scrolled() - afterWheel) * 2 - (afterWheel - 120)) <= 2);

    // The mouse's pan of the rows, likewise once a frame.
    playlist.setScrollingAtFrames (true);
    const auto beforePan = scrolled();
    phazite::test::Mouse pan (*screen.lanes);
    pan.press ({ 300, 200 }, juce::ModifierKeys::middleButtonModifier);
    pan.dragTo ({ 300, 180 });
    pan.dragTo ({ 300, 170 });
    CHECK (scrolled() == beforePan);
    playlist.showFrame (100.0 + 2.0 / 60.0);
    CHECK (scrolled() == beforePan + 30);

    // Escape takes the pan back, what its last move asked for with it.
    pan.dragTo ({ 300, 100 });
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    playlist.showFrame (100.0 + 3.0 / 60.0);
    CHECK (scrolled() == beforePan);
    pan.release();
}

TEST_CASE ("Scrolls by hand stop waiting for the display's frames once they stop coming")
{
    PlaylistScreen screen;
    auto& playlist = screen.playlist;

    // A frame of the display, as its vertical blank gives one: scrolls wait for the next from then on.
    playlist.showDisplayFrame (100.0);
    CHECK (playlist.getScrolls().isAtFrames());
    const auto before = playlist.getView().start;
    phazite::test::Mouse mouse (playlist);
    mouse.wheel (screen.lanesArea().getCentre(), -0.1f, juce::ModifierKeys::shiftModifier);
    const auto target = playlist.getScrollTarget();
    REQUIRE (target > before);

    // No more come (a display asleep): by the editor's second tick the view is where the wheel took it, and scrolls go at once.
    REQUIRE (phazite::test::dispatchMessagesUntil ([&playlist] { return ! playlist.getScrolls().isAtFrames(); }));
    CHECK (playlist.getView().start == target);
    mouse.wheel (screen.lanesArea().getCentre(), -0.1f, juce::ModifierKeys::shiftModifier);
    CHECK (playlist.getView().start > target);
}

TEST_CASE ("The playlist asks for the song's whole extent only once the song has changed, at the next tick of its timer")
{
    // The threading audit, 2026-11-20: each editor that showed asked for where its content ends five times a second, which
    // walks the whole song (its clips, sections and chords), while nothing changed.
    PlaylistScreen screen;
    auto& playlist = screen.playlist;
    REQUIRE (playlist.isShowing());
    playlist.tickNow(); // what changed as it was made
    const auto asks = playlist.getKeptSong().getContentAsks();

    for (int i = 0; i < 20; ++i)
        playlist.tickNow();

    CHECK (playlist.getKeptSong().getContentAsks() == asks);

    // A clip far past the song's end: the next tick once the playlist is told of it asks once, and the scroll bar reaches past
    // it; a tick before it is told asks nothing (it would ask what the telling might find unchanged, by the timer's timing).
    const auto scrollsTo = [&playlist]
    {
        auto most = 0.0;

        for (auto* bar : phazite::test::findAll<juce::ScrollBar> (playlist))
            if (! bar->isVertical())
                most = std::max (most, bar->getMaximumRangeLimit());

        return most;
    };

    REQUIRE (scrollsTo() < 1000.0);
    screen.addClip (0, 1000.0, 4.0);
    playlist.tickNow();
    CHECK (playlist.getKeptSong().getContentAsks() == asks);
    phazite::test::dispatchPendingMessages();
    playlist.tickNow();
    CHECK (playlist.getKeptSong().getContentAsks() == asks + 1);
    CHECK (scrollsTo() > 1004.0);

    for (int i = 0; i < 20; ++i)
        playlist.tickNow();

    CHECK (playlist.getKeptSong().getContentAsks() == asks + 1);
}

TEST_CASE ("A section moved by its strip shows where it went in the frame its drag ends, before the playlist hears of the move")
{
    PlaylistScreen screen;
    auto& song = screen.getSong();

    {
        const phazite::UndoStep step (song, "Sections");
        phazite::insertSection (song, beats (0.0), { .name = "A", .length = phazite::BeatDuration::fromBeats (8.0) });
        phazite::insertSection (song, beats (8.0), { .name = "B", .length = phazite::BeatDuration::fromBeats (8.0) });
    }

    phazite::test::dispatchPendingMessages();
    auto* strip = phazite::test::findAll<phazite::ui::SectionsStrip> (screen.playlist).getFirst();
    REQUIRE (strip != nullptr);
    const auto xOf = [&screen] (double beat) { return juce::roundToInt (screen.playlist.getView().beatToX (beats (beat))); };

    // A dragged to after B; no message delivered between the release and the paint.
    phazite::test::Mouse mouse (*strip);
    mouse.press ({ xOf (3.0), strip->getHeight() / 2 });
    mouse.dragTo ({ xOf (10.0), strip->getHeight() / 2 });
    mouse.dragTo ({ xOf (15.5), strip->getHeight() / 2 });
    mouse.release();
    REQUIRE (phazite::getSongSections (screen.context).front().name == juce::String ("B"));
    const auto shown = screen.window.paintEverything (juce::SoftwareImageType());

    phazite::test::dispatchPendingMessages();
    CHECK (countChanged (shown, screen.window.paintEverything (juce::SoftwareImageType()), shown.getBounds()) == 0);
}

TEST_CASE ("A section clicked clears the time range selected in the frame of the click, before the range tells of it")
{
    PlaylistScreen screen;
    auto& song = screen.getSong();

    {
        const phazite::UndoStep step (song, "Sections");
        phazite::insertSection (song, beats (0.0), { .name = "A", .length = phazite::BeatDuration::fromBeats (8.0) });
    }

    screen.range.set ({ beats (2.0), beats (6.0) }, { screen.tracks[0], screen.tracks[1] });
    phazite::test::dispatchPendingMessages();
    auto* strip = phazite::test::findAll<phazite::ui::SectionsStrip> (screen.playlist).getFirst();
    REQUIRE (strip != nullptr);

    phazite::test::Mouse mouse (*strip);
    mouse.click ({ juce::roundToInt (screen.playlist.getView().beatToX (beats (3.0))), strip->getHeight() / 2 });
    REQUIRE (screen.range.isEmpty());
    const auto shown = screen.window.paintEverything (juce::SoftwareImageType()); // no message delivered since

    phazite::test::dispatchPendingMessages();
    CHECK (countChanged (shown, screen.window.paintEverything (juce::SoftwareImageType()), shown.getBounds()) == 0);
}

TEST_CASE ("A track header's marks while off, the arm's sign and a muted switch's symbol, read at least 3:1 on its header in "
           "every track colour, at rest, selected and shown below, dark and light")
{
    // Drawn in the header's ink, muted (TrackTint::markInk): a fixed grey read 1.7:1 on a dark blue header, and none can read
    // on every tint, as a bright one turns the header's ink dark.
    phazite::ui::LookAndFeel lookAndFeel;
    PlaylistScreen screen;
    screen.window.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window.setLookAndFeel (nullptr); } };

    // Every track muted, its switch's key out; the second and third with an instrument, so that their record signs show, one of them
    // off (MIDI keyboards arm one track that plays an instrument).
    for (const auto& type : phazite::getDeviceTypes (screen.context))
        if (type.identity.identifier == "phaziteSynth")
            for (const auto track : { screen.tracks[1], screen.tracks[2] })
                phazite::chooseInstrument (screen.context, track, type);

    for (const auto track : screen.tracks)
        phazite::toggleMute (screen.context, track);

    phazite::test::dispatchPendingMessages();

    for (const auto theme :
         { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light, phazite::ui::ThemeName::porcelainDark,
           phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark, phazite::ui::ThemeName::slateLight })
    {
        lookAndFeel.setTheme (theme);
        screen.window.sendLookAndFeelChange();

        for (const auto& colour : phazite::getTrackColours())
        {
            CAPTURE (static_cast<int> (theme));
            CAPTURE (colour.word);
            phazite::setTrackColours (screen.context, screen.tracks, colour.key);
            phazite::test::dispatchPendingMessages();
            auto offArms = 0;

            // Each header at each of its tints: at rest, selected, and shown below (its devices in the lower panel).
            for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            {
                const auto row = phazite::getTrackRow (screen.context, header->getTrack());
                REQUIRE (row.has_value());

                for (const auto& [isSelected, isShownBelow] :
                     { std::pair (false, false), std::pair (true, false), std::pair (false, true) })
                {
                    CAPTURE (isSelected);
                    CAPTURE (isShownBelow);
                    header->update (*row, isSelected, isShownBelow);

                    const auto switches = phazite::test::findAll<phazite::ui::TrackSwitch> (*header);
                    REQUIRE (switches.size() == 1);
                    CHECK (phazite::test::getMarkContrast (*header, *switches.getFirst()) >= 3.0);

                    for (auto* arm : phazite::test::findAll<phazite::ui::ArmButton> (*header))
                    {
                        if (arm->isVisible() && ! arm->getToggleState())
                        {
                            CHECK (phazite::test::getMarkContrast (*header, *arm) >= 3.0);
                            ++offArms;
                        }
                    }
                }
            }

            CHECK (offArms >= 3);
        }
    }
}

TEST_CASE ("A track header's lit switch, playing or soloed, and its lit arm read at least 3:1 on its header in every track "
           "colour, at rest, selected and shown below, in every look, dark and light")
{
    // A lit switch is its key filled in its colour, made to read SwitchTint::litContrast on the key at rest and on what it
    // sits on, a selected header's wash too (ui::getSwitchLitFill(), TrackSwitch::setGround()); a lit arm a disc in its
    // colour, in the light mode edged a pixel inside it in its own deeper hue (SwitchTint::litEdge). Measured on their own
    // painted pixels (WCAG 2.2, 1.4.11): enough of the disc in the middle reads 3:1 on the header beside it (readLitLight()),
    // so that a soft pixel or a soloed key's ring can't carry it.
    phazite::ui::LookAndFeel lookAndFeel;
    PlaylistScreen screen;
    screen.window.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window.setLookAndFeel (nullptr); } };

    // Every track with an instrument, so that its record sign shows, the first armed for the keyboard; every track playing,
    // then every track soloed (none silenced by another's solo, whose light is faint on purpose).
    for (const auto& type : phazite::getDeviceTypes (screen.context))
        if (type.identity.identifier == "phaziteSynth")
            for (const auto track : screen.tracks)
                phazite::chooseInstrument (screen.context, track, type);

    phazite::setMidiArmed (screen.context, screen.tracks[0], true);
    phazite::test::dispatchPendingMessages();

    for (const auto soloed : { false, true })
    {
        if (soloed)
            for (const auto track : screen.tracks)
                phazite::toggleSolo (screen.context, track);

        phazite::test::dispatchPendingMessages();

        for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light, phazite::ui::ThemeName::porcelainDark,
                                  phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark,
                                  phazite::ui::ThemeName::slateLight, phazite::ui::ThemeName::highContrast })
        {
            lookAndFeel.setTheme (theme);
            screen.window.sendLookAndFeelChange();

            for (const auto& colour : phazite::getTrackColours())
            {
                CAPTURE (soloed);
                CAPTURE (static_cast<int> (theme));
                CAPTURE (colour.word);
                phazite::setTrackColours (screen.context, screen.tracks, colour.key);
                phazite::test::dispatchPendingMessages();
                auto armed = 0;

                for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
                {
                    const auto row = phazite::getTrackRow (screen.context, header->getTrack());
                    REQUIRE (row.has_value());

                    for (const auto& [isSelected, isShownBelow] :
                         { std::pair (false, false), std::pair (true, false), std::pair (false, true) })
                    {
                        CAPTURE (isSelected);
                        CAPTURE (isShownBelow);
                        header->update (*row, isSelected, isShownBelow);

                        const auto switches = phazite::test::findAll<phazite::ui::TrackSwitch> (*header);
                        REQUIRE (switches.size() == 1);
                        const auto light = phazite::test::readLitLight (*header, *switches.getFirst());
                        CAPTURE (light.readable);
                        CHECK (light.readable >= light.needed);

                        for (auto* arm : phazite::test::findAll<phazite::ui::ArmButton> (*header))
                        {
                            if (arm->isVisible() && arm->getToggleState())
                            {
                                const auto armLight = phazite::test::readLitLight (*header, *arm);
                                CAPTURE (armLight.readable);
                                CHECK (armLight.readable >= armLight.needed);
                                ++armed;
                            }
                        }
                    }
                }

                CHECK (armed >= 3);
            }
        }
    }
}

TEST_CASE ("A track's header is on the panel's surface with its colour as one mark; selected, a wash of its colour with no "
           "outline; shown below, half that wash")
{
    // The owner, 2026-12-17: eight blocks of colour down the playlist were the loudest thing in the window. The header's
    // pixels away from its mark and its level strip are the surface's; its mark's are its colour, inset from its top and its
    // foot; a selected header's are the wash, with nothing along its edges; one shown below, half the wash.
    namespace TrackStrip = phazite::ui::TrackStrip;
    phazite::ui::LookAndFeel lookAndFeel;
    PlaylistScreen screen;
    screen.window.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window.setLookAndFeel (nullptr); } };
    phazite::setTrackColours (screen.context, screen.tracks, phazite::TrackColourKey::blue);
    phazite::test::dispatchPendingMessages();

    for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::porcelainDark, phazite::ui::ThemeName::porcelainLight,
                              phazite::ui::ThemeName::slateDark })
    {
        CAPTURE (static_cast<int> (theme));
        lookAndFeel.setTheme (theme);
        screen.window.sendLookAndFeelChange();
        const auto& p = lookAndFeel.getPalette();
        const auto hue = phazite::ui::getTrackHue (phazite::TrackColourKey::blue, theme);

        phazite::ui::TrackHeader* header = nullptr;

        for (auto* each : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (each->getTrack() == screen.tracks[1])
                header = each;

        REQUIRE (header != nullptr);
        const auto row = phazite::getTrackRow (screen.context, screen.tracks[1]);
        REQUIRE (row.has_value());
        const auto height = header->getHeight();
        const auto markX = TrackStrip::margin + TrackStrip::width / 2;
        const auto stripsEnd = phazite::ui::getTrackStripsWidth (*row);
        const auto blank = juce::Point<int> (header->getWidth() / 2, height - 1 - TrackStrip::inset - 2); // under the name
        const auto washEnd = header->getWidth() - phazite::ui::PeakBarTint::width - 1;

        for (const auto& [isSelected, isShownBelow] : { std::pair (false, false), std::pair (true, false), std::pair (false, true) })
        {
            CAPTURE (isSelected);
            CAPTURE (isShownBelow);
            header->update (*row, isSelected, isShownBelow);
            const auto image = header->createComponentSnapshot (header->getLocalBounds(), true, 1.0f);

            // Its mark, in its colour, inset from its top and its foot; the surface left of it and between it and the wash.
            CHECK (image.getPixelAt (markX, height / 2) == hue);
            CHECK (image.getPixelAt (markX, 1) == p.surface);
            CHECK (image.getPixelAt (markX, height - 2) == p.surface);
            CHECK (image.getPixelAt (1, height / 2) == p.surface);
            CHECK (image.getPixelAt (stripsEnd + 1, height / 2) == p.surface);

            // Away from its marks: the surface, or lighter, or less so; nothing along its edges.
            const auto under = isSelected     ? phazite::ui::getLiftedSurface (p.surface, theme, phazite::ui::Lift::selected)
                               : isShownBelow ? phazite::ui::getLiftedSurface (p.surface, theme, phazite::ui::Lift::shown)
                                              : p.surface;
            CHECK (image.getPixelAt (blank.x, blank.y) == under);
            CHECK (image.getPixelAt (header->getWidth() / 2, 1) == p.surface);
            CHECK (image.getPixelAt (washEnd, height / 2) == p.surface);
            CHECK (image.getPixelAt (header->getWidth() / 2, height - 2) == p.surface);
        }
    }
}

TEST_CASE ("A folder's rail runs from its header to its last track's foot as one mark, and a track's mark on down its lanes")
{
    namespace TrackStrip = phazite::ui::TrackStrip;
    phazite::ui::LookAndFeel lookAndFeel;
    lookAndFeel.setTheme (phazite::ui::ThemeName::porcelainDark);
    PlaylistScreen screen;
    screen.window.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window.setLookAndFeel (nullptr); } };

    // The first track, then a folder of the other two, the last with a lane of its volume.
    const auto folder = phazite::groupIntoFolder (screen.getSong(), { screen.tracks[1], screen.tracks[2] }, nullptr);
    REQUIRE (folder.isValid());
    phazite::setTrackColours (screen.context, { folder }, phazite::TrackColourKey::orange);
    phazite::setTrackColours (screen.context, { screen.tracks[0], screen.tracks[1], screen.tracks[2] }, phazite::TrackColourKey::blue);
    phazite::showAutomationLane (screen.context, phazite::getVolume (screen.context, screen.tracks[2]).getRef());
    phazite::test::dispatchPendingMessages();

    const auto areaOf = [&screen] (phazite::TrackID track)
    {
        for (auto* each : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (each->getTrack() == track)
                return screen.playlist.getLocalArea (each, each->getLocalBounds());

        FAIL ("no header for the track");
        return juce::Rectangle<int>();
    };

    const auto first = areaOf (screen.tracks[0]), folderRow = areaOf (folder), inside = areaOf (screen.tracks[1]),
               last = areaOf (screen.tracks[2]);
    juce::Rectangle<int> lane;

    // The lane's header: what lies under the last track's header, as wide, in the header column.
    for (auto* each : phazite::test::findAll<juce::Component> (screen.playlist))
    {
        const auto area = screen.playlist.getLocalArea (each, each->getLocalBounds());

        if (each->isShowing() && dynamic_cast<phazite::ui::TrackHeader*> (each) == nullptr && area.getX() == last.getX()
            && area.getY() == last.getBottom() && area.getWidth() == last.getWidth())
            lane = area;
    }

    REQUIRE_FALSE (lane.isEmpty());

    const auto image = screen.playlist.createComponentSnapshot (screen.playlist.getLocalBounds(), true, 1.0f);
    const auto& p = lookAndFeel.getPalette();
    const auto orange = phazite::ui::getTrackHue (phazite::TrackColourKey::orange, phazite::ui::ThemeName::porcelainDark);
    const auto blue = phazite::ui::getTrackHue (phazite::TrackColourKey::blue, phazite::ui::ThemeName::porcelainDark);
    const auto left = first.getX();
    const auto railX = left + TrackStrip::margin + TrackStrip::width / 2;
    const auto ownX = railX + TrackStrip::indent;

    // The folder's rail: from its header's top, less the inset, to the foot of its last track's lane, less the inset, every row
    // of it in its colour, across the rows' lines; nothing above or below.
    // (Its round ends aside, whose first rows a curve covers only in part.)
    const auto end = TrackStrip::inset + TrackStrip::width;

    for (auto y = folderRow.getY() + end; y < lane.getBottom() - 1 - end; ++y)
    {
        CAPTURE (y);
        REQUIRE (image.getPixelAt (railX, y) == orange);
    }

    CHECK (image.getPixelAt (railX, folderRow.getY() + 1) == p.surface);
    CHECK (image.getPixelAt (railX, lane.getBottom() - 2) == p.surface);
    CHECK (image.getPixelAt (left + TrackStrip::margin + TrackStrip::width / 2, first.getBottom() - 2) == p.surface);

    // The last track's own mark runs on down its lane as one; the track above it ends its own before its line.
    for (auto y = last.getY() + end; y < lane.getBottom() - 1 - end; ++y)
    {
        CAPTURE (y);
        REQUIRE (image.getPixelAt (ownX, y) == blue);
    }

    CHECK (image.getPixelAt (ownX, inside.getBottom() - 2) == p.surface);
    CHECK (image.getPixelAt (ownX, last.getY() + 1) == p.surface);
}

TEST_CASE ("Under a folder's rows its rail's column has no line, and the line under its last track closes it: a folder in a folder")
{
    // The folders' rails run on from row to row, so the line under a row starts after the columns that run on into the row
    // below: none crosses a rail, and under a folder's last track the line runs under its rail, as a bracket closing it.
    namespace TrackStrip = phazite::ui::TrackStrip;
    phazite::ui::LookAndFeel lookAndFeel;
    lookAndFeel.setTheme (phazite::ui::ThemeName::porcelainDark);
    PlaylistScreen screen;
    screen.window.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window.setLookAndFeel (nullptr); } };

    // An outer folder of an inner folder (of the first two tracks) and the third track.
    const auto inner = phazite::groupIntoFolder (screen.getSong(), { screen.tracks[0], screen.tracks[1] }, nullptr);
    REQUIRE (inner.isValid());
    const auto outer = phazite::groupIntoFolder (screen.getSong(), { inner, screen.tracks[2] }, nullptr);
    REQUIRE (outer.isValid());
    phazite::test::dispatchPendingMessages();

    const auto areaOf = [&screen] (phazite::TrackID track)
    {
        for (auto* each : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (each->getTrack() == track)
                return screen.playlist.getLocalArea (each, each->getLocalBounds());

        FAIL ("no header for the track");
        return juce::Rectangle<int>();
    };

    const auto image = screen.playlist.createComponentSnapshot (screen.playlist.getLocalBounds(), true, 1.0f);
    const auto& p = lookAndFeel.getPalette();

    // Whether the line under a row is drawn in a column: at the column's left, beside its mark.
    const auto lineIn = [&] (phazite::TrackID track, int column)
    {
        const auto area = areaOf (track);
        return image.getPixelAt (area.getX() + column * TrackStrip::indent + 1, area.getBottom() - 1) != p.surface;
    };

    // The outer folder's header, the inner one's, its first track: no line under them in the columns whose rails run on.
    CHECK_FALSE (lineIn (outer, 0));
    CHECK_FALSE (lineIn (inner, 0));
    CHECK_FALSE (lineIn (inner, 1));
    CHECK_FALSE (lineIn (screen.tracks[0], 0));
    CHECK_FALSE (lineIn (screen.tracks[0], 1));
    CHECK (lineIn (screen.tracks[0], 2));

    // The inner folder's last track: its line closes the inner folder's rail, not the outer one's, which runs on.
    CHECK_FALSE (lineIn (screen.tracks[1], 0));
    CHECK (lineIn (screen.tracks[1], 1));

    // The outer folder's last track, the last row: its line closes the outer folder's rail too.
    CHECK (lineIn (screen.tracks[2], 0));
    CHECK (lineIn (screen.tracks[2], 1));
}

TEST_CASE ("A click near a track header's left edge opens its colour menu, its mark lit under the pointer; further in, it selects")
{
    namespace TrackStrip = phazite::ui::TrackStrip;
    const phazite::test::ScopedDisplay display;
    PlaylistScreen screen;
    auto* header = phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist).getFirst();
    REQUIRE (header != nullptr);
    phazite::test::Mouse mouse (*header);
    const auto middle = header->getHeight() / 2;
    auto* modals = juce::ModalComponentManager::getInstance();

    mouse.moveTo ({ TrackStrip::hitWidth - 1, middle });
    CHECK (header->isColourStripLit());
    CHECK (header->getTooltip().isNotEmpty());
    mouse.moveTo ({ TrackStrip::hitWidth + 4, middle });
    CHECK_FALSE (header->isColourStripLit());

    // Pressed, the colour menu shows.
    mouse.press ({ TrackStrip::hitWidth - 1, middle });
    CHECK (phazite::test::isMenuShown());
    juce::PopupMenu::dismissAllActiveMenus();
    mouse.release();
    phazite::test::dispatchPendingMessages();
    CHECK (modals->getNumModalComponents() == 0);
}

TEST_CASE ("The lanes' grid as painted: Slate's lines fade by one ratio a level from its bar's, its step's no fainter than "
           "Classic's; every other look paints Classic's lines")
{
    // The lanes as the window paints them (ui/timeline/TimelineEditor.cpp: paintGridLines()), a quarter beat's grid zoomed in
    // so that its steps show: a bar's line, a beat's and a step's read from the picture, against the lane's ground between
    // them. Slate's (ui/theme/Materials.h: getGridInk()): a beat's contrast with the ground the bar's times Slate::gridFade, a
    // step's the beat's times it again, as a fern's leaflets shrink, and the step's at least Classic's step's in the same
    // palette. Classic's lines, which Slate's bar keeps and every other look draws: a bar the border mixed 30 % toward the
    // muted text, a beat the border, a step the border at half its alpha.
    phazite::ui::LookAndFeel lookAndFeel;
    PlaylistScreen screen;
    screen.window.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window.setLookAndFeel (nullptr); } };

    phazite::GridSettings grid;
    grid.adaptive = false;
    grid.fixedLevel = 7; // a quarter beat
    screen.playlist.setGrid (grid);
    screen.playlist.zoomTo ({ beats (0.0), beats (16.0) });
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.playlist.getView().pixelsPerBeat / 4.0 >= phazite::ui::TimelineGrid::minLineSpacing); // the steps drawn

    // Within a level a channel: JUCE blends a line's colour over the ground in whole levels.
    const auto nearly = [] (juce::Colour a, juce::Colour b)
    {
        return std::abs (a.getRed() - b.getRed()) <= 1 && std::abs (a.getGreen() - b.getGreen()) <= 1
               && std::abs (a.getBlue() - b.getBlue()) <= 1;
    };

    // A line's contrast with the ground as painted, as the range a pixel blended in whole levels allows: between the contrasts
    // of the pixel a level darker and a level lighter a channel.
    struct Strength
    {
        double low = 1.0, high = 1.0;
    };

    const auto strengthOf = [] (juce::Colour line, juce::Colour ground)
    {
        const auto shifted = [&line] (int by)
        {
            const auto channel = [by] (juce::uint8 value) { return (juce::uint8) juce::jlimit (0, 255, (int) value + by); };
            return juce::Colour (channel (line.getRed()), channel (line.getGreen()), channel (line.getBlue()));
        };
        const auto darker = phazite::ui::getContrastRatio (shifted (-1), ground),
                   lighter = phazite::ui::getContrastRatio (shifted (1), ground);
        return Strength { std::min (darker, lighter), std::max (darker, lighter) };
    };

    // Its second track's middle, at a bar's line (beat 4), a beat's (5), a step's (5.25), and halfway to the next step.
    const auto& view = screen.playlist.getView();
    const auto y = screen.at (5.0, 1).y;
    const auto columnOf = [&view] (double beat) { return view.beatToColumn (beats (beat)); };
    const auto groundColumn = (columnOf (5.25) + columnOf (5.5)) / 2;
    REQUIRE (groundColumn > columnOf (5.25));

    for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light, phazite::ui::ThemeName::porcelainDark,
                              phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark, phazite::ui::ThemeName::slateLight,
                              phazite::ui::ThemeName::highContrast })
    {
        CAPTURE (static_cast<int> (theme));
        lookAndFeel.setTheme (theme);
        screen.window.sendLookAndFeelChange();
        const auto& p = lookAndFeel.getPalette();
        const auto picture = screen.window.paintEverything (juce::SoftwareImageType());
        const auto pixelAt = [&] (int column)
        {
            const auto at = screen.window.getLocalPoint (screen.lanes, juce::Point (column, y));
            return picture.getPixelAt (at.x, at.y);
        };

        const auto ground = pixelAt (groundColumn);
        const auto bar = pixelAt (columnOf (4.0)), beat = pixelAt (columnOf (5.0)), step = pixelAt (columnOf (5.25));
        const auto classicStep = ground.overlaidWith (p.border.withMultipliedAlpha (0.5f));
        CHECK (ground == p.background);
        CHECK (nearly (bar, ground.overlaidWith (p.border.interpolatedWith (p.textMuted, 0.3f))));

        if (phazite::ui::getLook (theme) != phazite::ui::Look::slate)
        {
            CHECK (nearly (beat, ground.overlaidWith (p.border)));
            CHECK (nearly (step, classicStep));
            continue;
        }

        const auto barStrength = strengthOf (bar, ground), beatStrength = strengthOf (beat, ground),
                   stepStrength = strengthOf (step, ground);
        MESSAGE ("Slate " << (static_cast<int> (theme)) << ": bar " << phazite::ui::getContrastRatio (bar, ground) << ", beat "
                          << phazite::ui::getContrastRatio (beat, ground) << ", step " << phazite::ui::getContrastRatio (step, ground)
                          << " (Classic's step " << phazite::ui::getContrastRatio (classicStep, ground) << ")");
        CHECK (beatStrength.low / barStrength.high <= phazite::ui::Slate::gridFade);
        CHECK (beatStrength.high / barStrength.low >= phazite::ui::Slate::gridFade);
        CHECK (stepStrength.low / beatStrength.high <= phazite::ui::Slate::gridFade);
        CHECK (stepStrength.high / beatStrength.low >= phazite::ui::Slate::gridFade);
        CHECK (stepStrength.high >= phazite::ui::getContrastRatio (classicStep, ground));
    }
}

TEST_CASE ("The playlist zoomed in far draws an audio clip's waveform from its file's samples, read in the background")
{
    // Known bug 224: zoomed in past 256 of its file's samples a pixel, a clip's waveform drew a step a level wide.
    phazite::test::TemporaryFolder temp;
    phazite::Song::Ptr song = phazite::createSong(); // 120 BPM
    const auto tracks = phazite::ensureTracks (*song, 1);
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    phazite::ui::Playlist playlist { commands, context, &waveforms };
    phazite::test::TestWindow window { playlist, 1000, 400 };
    const auto file = phazite::test::writeSound (temp.folder.getChildFile ("Tone.wav"), 2.0, 220.5, 0.9f);
    const auto clips = phazite::importFiles (context, { file.getFullPathName() }, tracks[0], phazite::BeatPosition());
    REQUIRE (clips.size() == 1);
    phazite::test::dispatchPendingMessages();

    // Its levels read, at a zoom where a pixel is many levels: nothing more read.
    const auto before = waveforms.countFiles();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            window.paintEverything();
            const auto files = waveforms.countFiles();
            return files.opens > before.opens && files.readersAlive == 0;
        }));
    window.paintEverything();
    phazite::test::dispatchPendingMessages();
    CHECK (waveforms.countFiles().sampleReads == before.sampleReads);

    // Zoomed in as far as it goes, about a beat in: a pixel is 21 samples, and the samples are read, once, on a thread of
    // their own, and the playlist told to paint again.
    playlist.zoomTo ({ phazite::BeatPosition::fromBeats (1.0), phazite::BeatPosition::fromBeats (1.5) });
    REQUIRE (playlist.getView().pixelsPerBeat == doctest::Approx (phazite::ui::TimelineView::maxPixelsPerBeat));
    window.paintEverything();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return waveforms.countFiles().sampleReads == before.sampleReads + 1; }));
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            window.paintEverything();
            return waveforms.countFiles().sampleReadersAlive == 0;
        }));
    window.paintEverything();
    CHECK (waveforms.countFiles().sampleReads == before.sampleReads + 1);
    CHECK (waveforms.countFiles().opensOnMessageThread == before.opensOnMessageThread);

    setSong (context, nullptr);
}
