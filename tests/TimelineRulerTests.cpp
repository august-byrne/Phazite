// SPDX-License-Identifier: AGPL-3.0-or-later
// What a ruler shows of where playback goes, and its drags (src/ui/timeline/TimelineEditor.h: TimelineRuler; the audit of the
// time line, 2026-12-23): a loop switched off, where Stop goes back to, the bars' numbers beside the playhead, and what the
// hint bar says while a loop, a time range, a section, a chord or a tempo change is dragged. A playlist's, as every editor's
// ruler is the same.
#include "AppScreen.h"
#include "EditorScreens.h"
#include "EnginePlayback.h"
#include "TestEngine.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/TimelineModel.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Selection.h"
#include "model/chords/ChordModel.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TempoModel.h"
#include "model/transport/TransportModel.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "player/transport/internal/Playback.h"
#include "ui/playlist/ChordLane.h"
#include "ui/playlist/SectionsStrip.h"
#include "ui/playlist/TempoLane.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace phazite::test
{
namespace
{
    constexpr auto ctrl = juce::ModifierKeys::commandModifier;

    // A playlist from the song's start, a beat 20 pixels wide, and its ruler, with the mouse on it.
    struct RulerScreen
    {
        RulerScreen()
        {
            screen.playlist.zoomTo ({ beatAt (0.0), beatAt (screen.lanes->getWidth() / 20.0) });
            deliverChanges();
            ruler = dynamic_cast<ui::TimelineRuler*> (findComponentWithTitle (screen.playlist, "Timeline"));
            REQUIRE (ruler != nullptr);
        }

        juce::Point<int> inLane (double beat) const { return { screen.xOf (beat), ui::LoopTint::laneHeight / 2 }; }
        juce::Point<int> below (double beat) const { return { screen.xOf (beat), ruler->getHeight() - 4 }; }

        void drag (juce::Point<int> from, juce::Point<int> to, juce::ModifierKeys mods = {})
        {
            Mouse mouse (*ruler);
            mouse.press (from, mods);
            mouse.dragTo (from + (to - from) / 2);
            mouse.dragTo (to);
            mouse.release();
            mouse.pause();
            deliverChanges();
        }

        juce::Image paint()
        {
            juce::Image image (juce::Image::ARGB, ruler->getWidth(), ruler->getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (image);
            ruler->paintEntireComponent (g, false);
            return image;
        }

        // The loop as it is, on or off: "8 to 16", "8 to 16, off", or "the song".
        juce::String loop() const
        {
            const auto state = getLoopState (screen.context);
            const auto range = juce::String (state.range.getStart().inBeats()) + " to " + juce::String (state.range.getEnd().inBeats());
            return (state.followsSong ? juce::String ("the song") : range) + (state.on ? "" : ", off");
        }

        double start() const { return getPlayStart (screen.context).inBeats(); }

        PlaylistScreen screen;
        ui::TimelineRuler* ruler = nullptr;
    };

    // The time line's scroll bar, whose range the overview spans.
    juce::ScrollBar* findTimeBar (juce::Component& editor)
    {
        for (auto* bar : findAll<juce::ScrollBar> (editor))
            if (! bar->isVertical())
                return bar;

        return nullptr;
    }
} // namespace

TEST_CASE ("A loop switched off stays in the ruler as an outline, where a click loops it again and a drag moves or stretches it")
{
    RulerScreen s;
    auto& context = s.screen.context;
    const auto& p = ui::getPalette (*s.ruler);
    const auto inside = s.inLane (12.0), edge = s.inLane (8.0);

    // The song's own loop leaves no outline, on or off.
    loopSong (context);
    toggleLoop (context);
    deliverChanges();
    CHECK_FALSE (s.screen.playlist.getKeptSong().getLoopSetAside().has_value());
    CHECK (s.paint().getPixelAt (edge.x, edge.y) == p.surfaceRaised);

    // A range looped on purpose, on: filled. Off, as the loop command switches it: its edges alone, told as the song's change.
    loopRange (context, { beatAt (8.0), beatAt (16.0) });
    deliverChanges();
    CHECK (s.paint().getPixelAt (inside.x, inside.y) != p.surfaceRaised);
    toggleLoop (context);
    deliverChanges();
    REQUIRE (s.screen.playlist.getKeptSong().getLoopSetAside().has_value());
    auto painted = s.paint();
    CHECK (painted.getPixelAt (inside.x, inside.y) == p.surfaceRaised);
    CHECK (painted.getPixelAt (edge.x, edge.y) != p.surfaceRaised);
    CHECK (painted.getPixelAt (s.screen.xOf (16.0) - 1, edge.y) != p.surfaceRaised);
    CHECK (painted.getPixelAt (inside.x, ui::LoopTint::laneHeight - 1) != p.surfaceRaised);        // its foot
    CHECK (painted.getPixelAt (s.screen.xOf (13.5), s.ruler->getHeight() - 6) == p.surfaceRaised); // no wash under it

    // A click loops it again, and another sets it aside again.
    Mouse mouse (*s.ruler);
    mouse.click (inside);
    deliverChanges();
    CHECK (s.loop() == juce::String ("8 to 16"));
    CHECK_FALSE (s.screen.playlist.getKeptSong().getLoopSetAside().has_value());
    mouse.pause();
    mouse.click (inside);
    deliverChanges();
    CHECK (s.loop() == juce::String ("8 to 16, off"));
    mouse.pause();

    // Its middle dragged moves it, and its end stretches it, looping it; beside it, a drag makes another.
    s.drag (inside, s.inLane (16.0));
    CHECK (s.loop() == juce::String ("12 to 20"));
    toggleLoop (context);
    deliverChanges();
    s.drag (s.inLane (20.0), s.inLane (24.0));
    CHECK (s.loop() == juce::String ("12 to 24"));
    toggleLoop (context);
    deliverChanges();
    s.drag (s.inLane (2.0), s.inLane (6.0));
    CHECK (s.loop() == juce::String ("2 to 6"));

    // Another range while looping is off, as Escape puts one back: told, and shown.
    setLoopState (context, { .range = { beatAt (4.0), beatAt (8.0) }, .followsSong = false, .on = false });
    deliverChanges();
    setLoopState (context, { .range = { beatAt (20.0), beatAt (28.0) }, .followsSong = false, .on = false });
    deliverChanges();
    REQUIRE (s.screen.playlist.getKeptSong().getLoopSetAside().has_value());
    CHECK (s.screen.playlist.getKeptSong().getLoopSetAside()->getStart() == beatAt (20.0));

    CHECK_FALSE (s.screen.getSong().getHistory().canUndo()); // a loop is no undo step
}

TEST_CASE ("A loop made while the song is stopped is played from its start, which goes along as the loop is moved with it")
{
    RulerScreen s;
    auto& context = s.screen.context;
    s.screen.addMidiClip (0, 0.0, 48.0);
    movePlayhead (context, beatAt (4.0));

    // Drawn: Play starts there, and the playhead is there at once.
    s.drag (s.inLane (8.0), s.inLane (16.0));
    CHECK (s.loop() == juce::String ("8 to 16"));
    CHECK (s.start() == doctest::Approx (8.0));
    CHECK (getPlayheadBeat (context) == beatAt (8.0));
    CHECK (std::abs (s.screen.playlist.getPlayheadX() - s.screen.playlist.getView().beatToX (beatAt (8.0))) < 0.01);

    // Moved with playback starting at its start: that goes along. Its end dragged leaves it.
    s.drag (s.inLane (12.0), s.inLane (20.0));
    CHECK (s.loop() == juce::String ("16 to 24"));
    CHECK (s.start() == doctest::Approx (16.0));
    s.drag (s.inLane (24.0), s.inLane (32.0));
    CHECK (s.loop() == juce::String ("16 to 32"));
    CHECK (s.start() == doctest::Approx (16.0));

    // Put before it, to hear what leads into it: it stays there as the loop is moved or stretched.
    movePlayhead (context, beatAt (12.0));
    s.drag (s.inLane (24.0), s.inLane (28.0));
    CHECK (s.loop() == juce::String ("20 to 36"));
    CHECK (s.start() == doctest::Approx (12.0));
    s.drag (s.inLane (20.0), s.inLane (22.0));
    CHECK (s.loop() == juce::String ("22 to 36"));
    CHECK (s.start() == doctest::Approx (12.0));

    // A press that loops nothing: neither.
    const auto before = s.loop();
    s.drag (s.inLane (2.0), s.inLane (2.0).translated (5, 0));
    CHECK (s.loop() == before);
    CHECK (s.start() == doctest::Approx (12.0));

    // Escape in the middle of drawing one: the loop, and where playback starts, as they were.
    {
        Mouse mouse (*s.ruler);
        mouse.press (s.inLane (2.0));
        mouse.dragTo (s.inLane (6.0));
        REQUIRE (s.loop() == juce::String ("2 to 6"));
        s.screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        mouse.release();
        mouse.pause();
        deliverChanges();
        CHECK (s.loop() == before);
        CHECK (s.start() == doctest::Approx (12.0));
    }

    // Punched into: the bars before it are heard first.
    setPunchOn (context, true);
    REQUIRE (isPunchOn (context));
    s.drag (s.inLane (2.0), s.inLane (6.0));
    CHECK (s.loop() == juce::String ("2 to 6"));
    CHECK (s.start() == doctest::Approx (12.0));
    setPunchOn (context, false);

    // While the song plays it goes on, and Stop goes back to where it was started.
    {
        EnginePlayback playback;
        playOrStop (s.screen.getSong());
        playback.play (0.25);
        REQUIRE (isPlaying (context));
        s.drag (s.inLane (24.0), s.inLane (28.0));
        CHECK (s.loop() == juce::String ("24 to 28"));
        CHECK (s.start() == doctest::Approx (12.0));
        stopAndReturn (s.screen.getSong());
    }

    CHECK_FALSE (isPlaying (context));
}

TEST_CASE ("Loop Selection and Loop Section play what they loop from its start, and Loop the Song leaves where playback starts")
{
    auto song = createSong();
    const auto tracks = ensureTracks (*song, 1);
    ProjectContext context { getEngineContext() };
    setSong (context, song.get());
    movePlayhead (*song, beatAt (2.0));

    auto& range = getRangeSelection (context);
    range.set ({ beatAt (8.0), beatAt (12.0) }, tracks);
    loopSelection (*song, range);
    CHECK (getLoop (*song)->getStart() == beatAt (8.0));
    CHECK (getPlayStartBeat (*song) == beatAt (8.0));

    range.clear();
    loopSelection (*song, range); // the song
    CHECK (isLoopingSong (*song));
    CHECK (getPlayStartBeat (*song) == beatAt (8.0));
    CHECK_FALSE (startAtLoop (*song));

    const auto section = insertSection (*song, beatAt (16.0), { .name = "Chorus", .length = BeatDuration::fromBeats (16.0) });
    REQUIRE (section.isValid());
    loopSections (*song, getSections (*song));
    CHECK (getPlayStartBeat (*song) == beatAt (16.0));

    // Set aside while looping is off, and none for the song's own.
    CHECK_FALSE (getLoopSetAside (*song).has_value());
    toggleLoop (*song);
    REQUIRE (getLoopSetAside (*song).has_value());
    CHECK (getLoopSetAside (*song)->getStart() == beatAt (16.0));
    CHECK_FALSE (startAtLoop (*song)); // nothing loops
    loopSong (*song);
    toggleLoop (*song);
    CHECK_FALSE (getLoopSetAside (*song).has_value());
    setSong (context, nullptr);
}

TEST_CASE ("While the playhead is elsewhere, a hollow marker in the ruler says where Stop goes back to")
{
    RulerScreen s;
    auto& context = s.screen.context;
    s.screen.addMidiClip (0, 0.0, 48.0);
    auto& ruler = *s.ruler;
    const auto rulerHint = ruler.getDescription();
    s.screen.playlist.movePlayheadTo (beatAt (8.0));
    CHECK_FALSE (ruler.getStartShown().has_value()); // the playhead stands on it
    CHECK (ruler.getStartMarker().isEmpty());

    EnginePlayback playback;
    playOrStop (s.screen.getSong());
    playback.play (1.0); // two beats
    s.screen.playlist.tickNow();
    REQUIRE (ruler.getStartShown().has_value());
    CHECK (*ruler.getStartShown() == beatAt (8.0));

    // In the playhead's own box, on its beat's column, its ground inside and the playhead's colour around it.
    const auto marker = ruler.getStartMarker();
    CHECK (marker.getCentreX() == s.screen.playlist.getView().beatToColumn (beatAt (8.0)));
    CHECK (marker.getBottom() == ruler.getHeight());
    const auto& p = ui::getPalette (ruler);
    const auto painted = s.paint();
    CHECK (painted.getPixelAt (marker.getCentreX(), marker.getY() + 4) == p.surfaceRaised);
    CHECK (painted.getPixelAt (marker.getX(), marker.getY() + 4) != p.surfaceRaised);

    // The hint bar says what it is under the pointer.
    Mouse mouse (ruler);
    mouse.moveTo (marker.getCentre());
    CHECK (ruler.getDescription().startsWith ("Where playback starts"));
    mouse.moveTo (s.below (20.0));
    CHECK (ruler.getDescription() == rulerHint);
    mouse.moveTo (marker.getCentre());
    mouse.moveTo ({ -20, -20 });
    CHECK (ruler.getDescription() == rulerHint);

    // It stays put, and repaints nothing, while the playhead goes on.
    s.screen.window.takeRepaintedArea();
    playback.play (0.25);
    s.screen.playlist.tickNow();
    CHECK_FALSE (s.screen.window.takeRepaintedArea().intersectsRectangle (s.screen.window.getLocalArea (&ruler, marker)));

    // Moved while it plays, as a press on the ruler does: there.
    s.screen.playlist.movePlayheadTo (beatAt (20.0));
    CHECK (*ruler.getStartShown() == beatAt (20.0));

    // Paused on its way, the playhead isn't where Play starts either; stopped there, it is.
    playback.play (0.5);
    playOrPause (s.screen.getSong());
    playback.play (0.1);
    s.screen.playlist.tickNow();
    REQUIRE_FALSE (isPlaying (context));
    REQUIRE (getPlayheadBeat (context) != beatAt (20.0));
    CHECK (ruler.getStartShown().has_value());
    stopAndReturn (s.screen.getSong());
    s.screen.playlist.tickNow();
    CHECK_FALSE (ruler.getStartShown().has_value());

    // No project: nothing.
    playOrStop (s.screen.getSong());
    s.screen.playlist.tickNow();
    REQUIRE (ruler.getStartShown().has_value());
    playOrStop (s.screen.getSong());
    setSong (context, nullptr);
    deliverChanges();
    CHECK_FALSE (ruler.getStartShown().has_value());
}

TEST_CASE ("Once the song has stopped where it started, no hollow marker shows under the playhead, whatever the tempo")
{
    // A stop just after the playhead was put elsewhere waits for the jump's fade, and the song then stands on a whole sample,
    // which at most tempos is a little off the beat.
    constexpr auto block = 64;

    for (const auto tempo : { 120.0, 133.0, 97.3 })
    {
        for (const auto jumps : { false, true })
        {
            CAPTURE (tempo);
            CAPTURE (jumps);
            RulerScreen s;
            setTempo (s.screen.getSong(), tempo);
            s.screen.addMidiClip (0, 0.0, 48.0);
            s.screen.playlist.movePlayheadTo (beatAt (4.0));

            EnginePlayback playback (EnginePlayback::Input::silence, EnginePlayback::Timing::realTime, EnginePlayback::sampleRate, block);
            playOrStop (s.screen.getSong());
            playback.play (1.0);

            if (jumps)
            {
                s.screen.playlist.movePlayheadTo (beatAt (20.0));
                playback.play (block / EnginePlayback::sampleRate);
            }

            s.screen.playlist.tickNow();
            REQUIRE (s.ruler->getStartShown().has_value());
            playOrStop (s.screen.getSong());
            playback.play (0.5);
            s.screen.playlist.tickNow();
            REQUIRE_FALSE (isPlaying (s.screen.context));
            CHECK (std::abs (getPlayheadBeat (s.screen.context).inBeats() - (jumps ? 20.0 : 4.0)) < 0.001);
            CHECK_FALSE (s.ruler->getStartShown().has_value());
        }
    }
}

TEST_CASE ("With FL Studio's keymap, Escape while time is selected puts the loop back as it was, and the range's message leaves it so")
{
    RulerScreen s;
    auto& context = s.screen.context;
    auto& range = context.getSongRange();
    s.screen.commands.setKeymap (*ui::Keymap::findBuiltIn ("FL Studio"));
    const auto clip = s.screen.addMidiClip (0, 0.0, 16.0);
    const BeatRange selected (beatAt (4.0), beatAt (12.0)), drawn (beatAt (20.0), beatAt (24.0));
    range.set (selected, s.screen.tracks);
    deliverChanges();
    REQUIRE (getLoop (context) == selected);

    // Presses, drags until another range loops, and Escape.
    const auto dragThenEscape = [&] (juce::Component& on, juce::Point<int> from, juce::Point<int> to, juce::ModifierKeys mods)
    {
        const auto loopBefore = getLoop (context);
        Mouse mouse (on);
        mouse.press (from, mods);
        mouse.dragTo (to);
        deliverChanges();
        REQUIRE_FALSE (range.isEmpty());
        REQUIRE (getLoop (context) == range.getRange());
        REQUIRE (getLoop (context) != loopBefore);
        s.screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        mouse.release();
        mouse.pause();
        deliverChanges();
    };

    SUBCASE ("Along the ruler, looping switched off since the range was selected")
    {
        toggleLoop (context);
        dragThenEscape (*s.ruler, s.below (28.0), s.below (32.0), ctrl);
        CHECK (range.getRange() == selected);
        CHECK (s.loop() == juce::String ("4 to 12, off"));
    }

    SUBCASE ("Along the ruler, another loop drawn since")
    {
        loopRange (context, drawn);
        dragThenEscape (*s.ruler, s.below (28.0), s.below (32.0), ctrl);
        CHECK (range.getRange() == selected);
        CHECK (s.loop() == juce::String ("20 to 24"));

        // Unselected, the range that no longer loops leaves that loop.
        range.clear();
        deliverChanges();
        CHECK (s.loop() == juce::String ("20 to 24"));
    }

    SUBCASE ("From a clip's upper half, a loop drawn and nothing selected")
    {
        range.clear();
        loopRange (context, drawn);
        deliverChanges();
        dragThenEscape (*s.screen.lanes, s.screen.upper (4.0, 0), s.screen.upper (8.0, 0), {});
        CHECK (range.isEmpty());
        CHECK (s.loop() == juce::String ("20 to 24"));
    }

    SUBCASE ("A clip pressed, which unselects the range, looping switched off since")
    {
        toggleLoop (context);
        Mouse mouse (*s.screen.lanes);
        mouse.press (s.screen.lower (6.0, 0));
        deliverChanges();
        REQUIRE (range.isEmpty());
        s.screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        mouse.release();
        deliverChanges();
        CHECK (range.getRange() == selected);
        CHECK (s.loop() == juce::String ("4 to 12, off"));
        CHECK (s.screen.has (clip));
    }

    SUBCASE ("The range as it looped: it loops still, and the song again once it is unselected")
    {
        dragThenEscape (*s.ruler, s.below (28.0), s.below (32.0), ctrl);
        CHECK (range.getRange() == selected);
        CHECK (s.loop() == juce::String ("4 to 12"));
        range.clear();
        deliverChanges();
        CHECK (s.loop() == juce::String ("the song"));
    }

    SUBCASE ("The same time selected again, looping switched off since: it loops")
    {
        toggleLoop (context);
        s.drag (s.below (4.0), s.below (12.0), ctrl);
        CHECK (range.getRange() == selected);
        CHECK (s.loop() == juce::String ("4 to 12"));
    }
}

TEST_CASE ("With FL Studio's keymap, Ctrl and a drag along the ruler of a song without tracks loops that time")
{
    const auto empty = createSong(); // outlives the screen, which shows it at the end
    deleteTracks (*empty, getTrackIDs (*empty), nullptr);
    RulerScreen s;
    s.screen.commands.setKeymap (*ui::Keymap::findBuiltIn ("FL Studio"));
    setSong (s.screen.context, empty.get());
    deliverChanges();
    REQUIRE (getAllPlaylistTracks (s.screen.context).empty());
    s.drag (s.below (8.0), s.below (16.0), ctrl);
    CHECK (s.loop() == juce::String ("8 to 16"));
    CHECK (s.start() == doctest::Approx (8.0));
}

TEST_CASE ("Escape on the ruler puts back what was selected without scrolling the tracks to it")
{
    RulerScreen s;
    s.screen.commands.setKeymap (*ui::Keymap::findBuiltIn ("FL Studio"));
    const auto tracks = ensureTracks (s.screen.getSong(), 40);
    deliverChanges();
    juce::ScrollBar* rows = nullptr;

    for (auto* bar : findAll<juce::ScrollBar> (s.screen.playlist))
        if (bar->isVertical() && bar->getParentComponent() == &s.screen.playlist)
            rows = bar;

    REQUIRE (rows != nullptr);

    // The last track, selected with a key, comes into view; then the rows go back to the top.
    s.screen.selection().selectOnly (tracks.back());
    deliverChanges();
    REQUIRE (rows->getCurrentRangeStart() > 0.0);
    rows->setCurrentRangeStart (0.0, juce::sendNotificationSync);
    deliverChanges();
    REQUIRE (juce::exactlyEqual (rows->getCurrentRangeStart(), 0.0));

    Mouse mouse (*s.ruler);
    mouse.press (s.below (8.0), ctrl);
    mouse.dragTo (s.below (16.0));
    deliverChanges();
    REQUIRE_FALSE (s.screen.selection().isSelected (tracks.back()));
    s.screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    mouse.release();
    deliverChanges();
    CHECK (s.screen.selection().isSelected (tracks.back()));
    CHECK (juce::exactlyEqual (rows->getCurrentRangeStart(), 0.0));
}

TEST_CASE ("The number of the bar the playhead stands on stands clear of the playhead's marker")
{
    RulerScreen s;
    s.paint();
    const auto& labels = s.ruler->getLabelsPainted();
    REQUIRE (labels.size() > 2);

    for (const auto& label : labels)
    {
        CAPTURE (label.text.toStdString());
        const auto bar = s.screen.playlist.getView().beatToColumn (beatAt (4.0 * (label.text.getIntValue() - 1)));
        CHECK (label.x >= (float) bar + (float) ui::PlayheadTint::markerWidth / 2.0f + 1.0f);
    }
}

TEST_CASE ("The hint bar says where a loop, a time range, a section, a chord or a tempo change is while it is dragged")
{
    RulerScreen s;
    auto& playlist = s.screen.playlist;
    auto& context = s.screen.context;
    const auto readout = [&playlist] { return playlist.getDragReadout(); };

    SUBCASE ("A loop drawn, and Escape")
    {
        Mouse mouse (*s.ruler);
        mouse.press (s.inLane (8.0));
        CHECK (readout().isEmpty());
        mouse.dragTo (s.inLane (12.0));
        mouse.dragTo (s.inLane (16.0));
        CHECK (readout() == juce::String ("Loops 3.1.1 to 5.1.1, 2 bars long"));
        mouse.release();
        CHECK (readout().isEmpty());
        mouse.pause();
        mouse.press (s.inLane (12.0));
        mouse.dragTo (s.inLane (20.0));
        CHECK (readout() == juce::String ("Loops 5.1.1 to 7.1.1, 2 bars long"));
        s.screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        CHECK (readout().isEmpty());
        mouse.release();
    }

    SUBCASE ("The playhead, whose place the transport bar shows")
    {
        Mouse mouse (*s.ruler);
        mouse.press (s.below (8.0));
        mouse.dragTo (s.below (12.0));
        CHECK (readout().isEmpty());
        mouse.release();
    }

    SUBCASE ("A time range")
    {
        Mouse mouse (*s.screen.lanes);
        mouse.press (s.screen.at (4.0, 0));
        mouse.dragTo (s.screen.at (8.0, 1));
        mouse.dragTo (s.screen.at (10.0, 1));
        CHECK (readout() == juce::String ("Selects 2.1.1 to 3.3.1, 1 bar 2 beats long"));
        mouse.release();
        CHECK (readout().isEmpty());
    }

    SUBCASE ("A section moved, and made longer")
    {
        const auto first = insertSection (s.screen.getSong(), {}, { .name = "Verse", .length = BeatDuration::fromBeats (8.0) });
        const auto second = insertSection (s.screen.getSong(), beatAt (8.0), { .name = "Chorus", .length = BeatDuration::fromBeats (8.0) });
        REQUIRE (first.isValid());
        REQUIRE (second.isValid());
        deliverChanges();
        auto* strip = findAll<ui::SectionsStrip> (playlist).getFirst();
        REQUIRE (strip != nullptr);
        const auto at = [&s, strip] (double beat) { return juce::Point<int> (s.screen.xOf (beat), strip->getHeight() / 2); };
        Mouse mouse (*strip);
        mouse.press (at (2.0));
        mouse.dragTo (at (15.5));
        CHECK (readout() == juce::String ("Goes to 5.1.1"));
        s.screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        CHECK (readout().isEmpty());
        mouse.release();
        mouse.pause();

        mouse.press (at (16.0).translated (-2, 0));
        mouse.dragTo (at (20.0));
        CHECK (readout() == juce::String ("Ends at 6.1.1, 3 bars long"));
        mouse.release();
        CHECK (readout().isEmpty());
    }

    SUBCASE ("A chord moved, and made longer")
    {
        addLaneChord (context, { beatAt (4.0), beatAt (8.0) }, { 1, 0, ChordType::major, 0 });
        deliverChanges();
        auto* lane = dynamic_cast<ui::ChordLane*> (findComponentWithTitle (playlist, "Chords"));
        REQUIRE (lane != nullptr);
        const auto at = [&s, lane] (double beat) { return juce::Point<int> (s.screen.xOf (beat), lane->getHeight() / 2); };
        Mouse mouse (*lane);
        mouse.press (at (5.0));
        mouse.dragTo (at (13.0));
        CHECK (readout() == juce::String ("Starts at 4.1.1, 1 bar long"));
        mouse.release();
        CHECK (readout().isEmpty());
        mouse.pause();
        mouse.press (at (16.0).translated (-2, 0));
        mouse.dragTo (at (18.0));
        CHECK (readout() == juce::String ("Ends at 5.3.1, 1 bar 2 beats long"));
        s.screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        CHECK (readout().isEmpty());
        mouse.release();
    }

    SUBCASE ("A tempo change")
    {
        addTempoChange (context, beatAt (8.0));
        deliverChanges();
        auto* lane = dynamic_cast<ui::TempoLane*> (findComponentWithTitle (playlist, "Tempo"));
        REQUIRE (lane != nullptr);
        const auto point = lane->getPointPosition (1).roundToInt();
        Mouse mouse (*lane);
        mouse.press (point);
        mouse.dragTo (point.translated (s.screen.xOf (4.0) - s.screen.xOf (0.0), 0));
        CHECK (readout() == juce::String ("120 BPM at 4.1.1"));
        s.screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        CHECK (readout().isEmpty());
        mouse.release();
    }
}

TEST_CASE ("The overview of a song with sections shows them along its top, in their colours, over its tracks' clips")
{
    PlaylistScreen screen;
    screen.addMidiClip (0, 0.0, 16.0);
    deliverChanges();
    auto* overview = findComponentWithTitle (screen.playlist, "Overview");
    auto* timeline = findTimeBar (screen.playlist);
    REQUIRE (overview != nullptr);
    REQUIRE (timeline != nullptr);

    // A pixel of it, at a beat and a share of the height its marks have.
    const auto pixelAt = [&] (double beat, float part)
    {
        juce::Image image (juce::Image::ARGB, overview->getWidth(), overview->getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        overview->paintEntireComponent (g, false);
        const auto whole = timeline->getRangeLimit();
        const auto x = juce::roundToInt ((beat - whole.getStart()) / whole.getLength() * overview->getWidth());
        return image.getPixelAt (x, 2 + juce::roundToInt (part * (float) (overview->getHeight() - 4)));
    };

    // The part in view covers the song, so what shows is over one ground.
    screen.playlist.zoomTo ({ beatAt (0.0), beatAt (64.0) });
    constexpr auto band = 0.05f, firstTrack = 0.45f; // in the sections' band, and in the first of three tracks' rows under it
    const auto ground = pixelAt (60.0, 0.5f);
    CHECK (pixelAt (8.0, band) != ground); // the clip's track fills the top while the song has no sections
    CHECK (pixelAt (24.0, band) == ground);

    REQUIRE (
        insertSection (screen.getSong(), {}, { .name = "Verse", .length = BeatDuration::fromBeats (16.0), .role = "verse" }).isValid());
    REQUIRE (
        insertSection (screen.getSong(), beatAt (16.0), { .name = "Chorus", .length = BeatDuration::fromBeats (16.0), .role = "chorus" })
            .isValid());
    deliverChanges();
    const auto verse = pixelAt (8.0, band), chorus = pixelAt (24.0, band);
    CHECK (verse != ground);
    CHECK (chorus != ground);
    CHECK (verse != chorus);
    CHECK (pixelAt (40.0, band) == ground);
    CHECK (pixelAt (8.0, firstTrack) != ground);  // its clip
    CHECK (pixelAt (24.0, firstTrack) == ground); // no clip there

    // Painted again as a section's colour changes, and as an Undo takes that back.
    const auto sections = getSongSections (screen.context);
    REQUIRE (sections.size() == 2);
    setSectionColour (screen.context, sections[0].id, sections[1].colour);
    deliverChanges();
    CHECK (pixelAt (8.0, band) == chorus);
    phazite::undo (screen.getSong());
    deliverChanges();
    CHECK (pixelAt (8.0, band) == verse);
}

TEST_CASE ("The overview's part in view has a grip near either end, stronger under the pointer, while there is room for them")
{
    namespace OverviewTint = ui::OverviewTint;
    PlaylistScreen screen;
    screen.playlist.zoomTo ({ beatAt (0.0), beatAt (32.0) });
    deliverChanges();
    auto* overview = findComponentWithTitle (screen.playlist, "Overview");
    auto* timeline = findTimeBar (screen.playlist);
    REQUIRE (overview != nullptr);
    REQUIRE (timeline != nullptr);

    // How much the overview's text colour shows at a place, in the middle of its height: no clips are in the way.
    const auto inkAt = [&] (int x)
    {
        juce::Image image (juce::Image::ARGB, overview->getWidth(), overview->getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        overview->paintEntireComponent (g, false);
        return image.getPixelAt (x, overview->getHeight() / 2).getPerceivedBrightness();
    };
    const auto ends = [&]
    {
        const auto whole = timeline->getRangeLimit(), shown = timeline->getCurrentRange();
        const auto xOf = [&] (double beat)
        { return juce::roundToInt ((beat - whole.getStart()) / whole.getLength() * overview->getWidth()); };
        return std::pair { xOf (shown.getStart()), xOf (shown.getEnd()) };
    };

    const auto [left, right] = ends();
    REQUIRE (right - left > 3 * (int) OverviewTint::gripsFrom);
    const auto middle = inkAt ((left + right) / 2);
    const auto gripAtStart = left + (int) OverviewTint::gripInset,
               gripAtEnd = right - (int) (OverviewTint::gripInset + OverviewTint::gripWidth);
    CHECK (std::abs (inkAt (gripAtStart) - middle) > 0.2f);
    CHECK (std::abs (inkAt (gripAtEnd) - middle) > 0.2f);

    // The one under the pointer is stronger than the thumb's own light makes the other.
    const auto atRest = inkAt (gripAtEnd);
    Mouse mouse (*overview);
    mouse.moveTo ({ right - 1, overview->getHeight() / 2 });
    CHECK (std::abs (inkAt (gripAtEnd) - inkAt (gripAtStart)) > 0.05f);
    CHECK (inkAt (gripAtEnd) != doctest::Approx (atRest));
    mouse.moveTo ({ -20, -20 });

    // Each pixel across a grip, and one past it, takes its end: a drag inwards zooms in, the other end staying where it is.
    const auto y = overview->getHeight() / 2;

    for (int across = -1; across <= (int) OverviewTint::gripWidth; ++across)
        for (const auto atStart : { true, false })
        {
            CAPTURE (across);
            CAPTURE (atStart);
            screen.playlist.zoomTo ({ beatAt (0.0), beatAt (32.0) });
            deliverChanges();
            const auto [from, to] = ends();
            const auto inset = (int) OverviewTint::gripInset + across;
            const auto x = atStart ? from + inset : to - 1 - inset;
            const auto way = atStart ? 1 : -1;
            const auto before = timeline->getCurrentRange();
            mouse.press ({ x, y });
            mouse.dragTo ({ x + 10 * way, y });
            mouse.dragTo ({ x + 40 * way, y });
            mouse.release();
            mouse.pause();
            deliverChanges();
            const auto after = timeline->getCurrentRange();
            CHECK (after.getLength() < before.getLength() * 0.95);
            CHECK ((atStart ? after.getEnd() - before.getEnd() : after.getStart() - before.getStart())
                   == doctest::Approx (0.0).epsilon (0.01));
        }

    // Between them it scrolls.
    screen.playlist.zoomTo ({ beatAt (0.0), beatAt (32.0) });
    deliverChanges();
    const auto length = timeline->getCurrentRange().getLength();
    const auto [first, last] = ends();
    mouse.press ({ (first + last) / 2, y });
    mouse.dragTo ({ (first + last) / 2 + 40, y });
    mouse.release();
    mouse.pause();
    deliverChanges();
    CHECK (timeline->getCurrentRange().getLength() == doctest::Approx (length).epsilon (0.01));
    CHECK (timeline->getCurrentRange().getStart() > 0.0);

    // Of a long song so little that it is less wide than they need, though they would fit in it, it has none.
    screen.addMidiClip (0, 0.0, 4000.0);
    deliverChanges();

    for (int i = 0; i < 2; ++i) // the time line reaches to the clip's end once the view has moved
    {
        const auto narrow = 16.0 / overview->getWidth() * timeline->getRangeLimit().getLength();
        screen.playlist.zoomTo ({ beatAt (2000.0), beatAt (2000.0 + narrow) });
        deliverChanges();
    }

    const auto [from, to] = ends();
    REQUIRE (to - from < (int) OverviewTint::gripsFrom);
    REQUIRE (to - from > 2 * (int) (OverviewTint::gripInset + OverviewTint::gripWidth));
    CHECK (inkAt (from + (int) OverviewTint::gripInset) == doctest::Approx (inkAt ((from + to) / 2)));
}

TEST_CASE ("Ctrl and the wheel over the overview zoom, around the beat under the pointer, and the wheel alone scrolls")
{
    RulerScreen s;
    s.screen.addMidiClip (0, 0.0, 200.0);
    deliverChanges();
    auto& playlist = s.screen.playlist;
    playlist.zoomTo ({ beatAt (40.0), beatAt (120.0) });
    auto* overview = findComponentWithTitle (playlist, "Overview");
    auto* timeline = findTimeBar (playlist);
    REQUIRE (overview != nullptr);
    REQUIRE (timeline != nullptr);
    const auto whole = timeline->getRangeLimit();
    const auto over = [&] (double beat)
    { return juce::Point<int> (juce::roundToInt ((beat - whole.getStart()) / whole.getLength() * overview->getWidth()), 10); };
    const auto& view = playlist.getView();
    const auto notch = (float) ui::wheelNotch;
    Mouse mouse (*overview);

    // Around the beat under the pointer, a quarter of the way along: it stays where it is in the view.
    const auto zoom = view.pixelsPerBeat;
    const auto beatsPerPixel = whole.getLength() / overview->getWidth();
    const auto x = view.beatToX (beatAt (60.0));
    mouse.wheel (over (60.0), notch, ctrl);
    CHECK (view.pixelsPerBeat > zoom * 1.2);
    CHECK (std::abs (view.beatToX (beatAt (60.0)) - x) <= beatsPerPixel * view.pixelsPerBeat + 1.0);

    // Out again by the same.
    mouse.wheel (over (60.0), -notch, ctrl);
    CHECK (view.pixelsPerBeat == doctest::Approx (zoom).epsilon (0.001));

    // Off the part in view, around its nearer end.
    const auto startBefore = view.start.inBeats();
    mouse.wheel (over (4.0), notch, ctrl);
    CHECK (view.pixelsPerBeat > zoom * 1.2);
    CHECK (view.start.inBeats() == doctest::Approx (startBefore).epsilon (0.01));

    // Without Ctrl, a scroll.
    const auto zoomed = view.pixelsPerBeat;
    const auto from = view.start.inBeats();
    mouse.wheel (over (60.0), -notch);
    CHECK (view.pixelsPerBeat == doctest::Approx (zoomed));
    CHECK (view.start.inBeats() > from);
}

TEST_CASE ("The ruler's menu offers Punch In beside the loop, which Record punches into")
{
    AppScreen screen;
    screen.session.openAtStartup();
    dispatchPendingMessages();
    auto& context = screen.session.getContext();
    REQUIRE (context.hasProject());
    auto* strip = findAll<ui::SectionsStrip> (screen.shell).getFirst(); // whose menu the playlist's ruler shows
    REQUIRE (strip != nullptr);
    const auto offers = [strip]
    {
        const auto menu = strip->getMenuAt (beatAt (4.0)); // kept while its item is read
        const auto* item = findMenuItem (menu, { "Punch In" });
        REQUIRE (item != nullptr);
        return std::pair (item->isEnabled, item->isTicked);
    };

    // As in Record's menu: while a range is looped on purpose, and ticked while it is on.
    CHECK_FALSE (offers().first);
    loopRange (context, { beatAt (4.0), beatAt (8.0) });
    CHECK (offers() == std::pair (true, false));
    REQUIRE (screen.registry.invoke ("transport.punch"));
    CHECK (isPunchOn (context));
    CHECK (offers() == std::pair (true, true));
}

TEST_CASE ("The view goes along where Home, End, Page Up and Page Down take the playhead while the song is stopped")
{
    phazite::test::PlaylistScreen screen;
    auto& song = screen.getSong();
    phazite::addTransportCommands (screen.registry, getSelection (screen.context),
                                   phazite::getPlaybackHost (phazite::test::getEngineContext()));
    screen.addMidiClip (0, 0.0, 400.0);

    for (const auto start : { 0.0, 200.0, 300.0 })
        REQUIRE (phazite::insertSection (song, phazite::test::beatAt (start), {}).isValid());

    screen.playlist.zoomTo ({ phazite::test::beatAt (0.0), phazite::test::beatAt (40.0) });
    phazite::test::dispatchPendingMessages();
    const auto shows = [&] (double beat)
    {
        const auto x = screen.playlist.getView().beatToX (phazite::test::beatAt (beat));
        return x >= 0.0 && x < screen.lanes->getWidth();
    };
    const auto before = screen.playlist.getView().start;

    // In view already: the view stays.
    phazite::movePlayhead (song, phazite::test::beatAt (20.0));
    REQUIRE (screen.registry.invoke ("transport.goToStart"));
    CHECK (screen.playlist.getView().start == before);
    REQUIRE (screen.registry.invoke ("transport.nextSection"));
    CHECK (shows (200.0));
    CHECK_FALSE (shows (20.0));
    REQUIRE (screen.registry.invoke ("transport.nextSection"));
    CHECK (shows (300.0));
    REQUIRE (screen.registry.invoke ("transport.goToEnd"));
    CHECK (shows (400.0));
    REQUIRE (screen.registry.invoke ("transport.previousSection"));
    CHECK (shows (300.0));
    REQUIRE (screen.registry.invoke ("transport.goToStart"));
    CHECK (shows (0.0));

    // Another command leaves it where it is.
    screen.playlist.setViewStart (phazite::test::beatAt (100.0));
    REQUIRE (screen.registry.invoke ("track.add"));
    CHECK (screen.playlist.getView().start.inBeats() == doctest::Approx (100.0).epsilon (0.01));
}
} // namespace phazite::test
