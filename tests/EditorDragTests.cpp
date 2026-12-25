// SPDX-License-Identifier: AGPL-3.0-or-later
// The editors' drags while the song changes under them, and what ends them: between a press and its release, Ctrl+Z and a
// command's key (which run nothing then: ui/input/InputGate.h), the item dragged deleted through the model, another project
// opened, and the window's hold beginning; Escape, which takes a drag back in every editor (TimelineEditor::keyPressed()); and
// the copies of a Ctrl+drag that comes back to its start. Each ends with the song as the model says, every undo step exact
// (UndoCheck.h). And the wheel, turned by the parts of a notch a trackpad sends, over each place it acts; and automation and
// tempo points off the grid, which keep their offset from it as they are dragged.
#include "AppScreen.h"
#include "EditorScreens.h"
#include "EnginePlayback.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "TestSongTrees.h"
#include "app/InputHold.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/TimelineModel.h"
#include "model/chords/ChordModel.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/transport/TempoModel.h"
#include "model/transport/TransportModel.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Playhead.h"
#include "player/transport/internal/Playback.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/components/Controls.h"
#include "ui/input/Keymap.h"
#include "ui/mixer/StripParts.h"
#include "ui/playlist/ChordLane.h"
#include "ui/playlist/SectionsStrip.h"
#include "ui/theme/DesignTokens.h"

#include <cmath>
#include <vector>

namespace
{
using phazite::BeatPosition;
using phazite::test::beatAt;
using phazite::test::getKey;
using phazite::test::Mouse;
using phazite::test::PianoRollScreen;
using phazite::test::PlaylistScreen;
using phazite::test::SongPart;
using phazite::test::UndoCheck;
using phazite::test::writeSong;
using phazite::ui::Tool;

const auto ctrl = juce::ModifierKeys (juce::ModifierKeys::commandModifier);
const auto escape = juce::KeyPress (juce::KeyPress::escapeKey);

// Keys pressed and let go, as the keymap describes them.
void pressKeys (phazite::test::TestWindow& window, std::initializer_list<const char*> keys)
{
    for (const auto* key : keys)
    {
        window.keyGoesDown();
        window.pressKey (getKey (key));
        window.releaseKeys();
    }
}

// The keys that change the song, pressed and let go in the middle of a drag: Undo, Redo, and Delete, which would delete what
// is dragged (it is selected). None runs while the mouse is down.
void pressSongKeys (phazite::test::TestWindow& window)
{
    pressKeys (window, { "command + Z", "command + shift + Z", "delete" });
}

// The playlist with the volume's automation lane of its first track shown, and the tempo's lane, both with the model's
// points on them.
struct LanesScreen : PlaylistScreen
{
    LanesScreen()
    {
        volume = phazite::getVolume (context, tracks[0]).getRef();
        phazite::showAutomationLane (phazite::getVolume (context, tracks[0]));
        phazite::addTempoChange (context, beatAt (8.0), 140.0);
        getSong().getHistory().clear();
        phazite::test::dispatchPendingMessages();

        lane = phazite::test::findComponentWithTitle (playlist, "Automation of Volume");
        tempoLane = dynamic_cast<phazite::ui::TempoLane*> (phazite::test::findComponentWithTitle (playlist, "Tempo"));
        REQUIRE (lane != nullptr);
        REQUIRE (tempoLane != nullptr);
        REQUIRE (tempoLane->isVisible());
    }

    // Where a beat and a value are in the volume's lane, values from 0 to 1, as the lane draws them: in the playlist, which a
    // test's mouse uses, as the lane goes when another project opens.
    juce::Point<int> inLane (double beat, float value) const
    {
        const auto area =
            lane->getLocalBounds().toFloat().withTrimmedBottom (1.0f).reduced (0.0f, phazite::ui::LaneTint::selectedPointRadius + 1.0f);
        return playlist.getLocalPoint (lane, juce::Point<int> (xOf (beat), juce::roundToInt (area.getBottom() - value * area.getHeight())));
    }

    std::vector<phazite::AutomationPoint> getPoints() const { return phazite::getAutomationPoints (context, volume); }
    std::vector<phazite::TempoChange> getTempos() const { return phazite::getTempoChanges (context); }
    juce::Point<int> tempoPoint (int index) const { return tempoLane->getPointPosition (index).roundToInt(); }

    phazite::ParameterRef volume;
    juce::Component* lane = nullptr;
    phazite::ui::TempoLane* tempoLane = nullptr;
};

// An audio clip editor in a window, showing a sine of 4 seconds from beat 4 to 12, with the keys and commands the app gives it.
struct AudioScreen
{
    AudioScreen()
    {
        track = phazite::ensureTracks (*song, 1)[0];
        setSong (context, song.get());
        const auto file = phazite::test::writeSound (temp.folder.getChildFile ("Vocal.wav"), 4.0);
        const auto imported = phazite::importFiles (context, { file.getFullPathName() }, track, beatAt (4.0));
        REQUIRE (imported.size() == 1);
        clip = imported[0];
        song->getHistory().clear();

        phazite::addUndoCommands (registry, phazite::getSelection (context));
        phazite::addSelectionCommands (registry, phazite::getSelection (context), phazite::getRangeSelection (context), &context);
        phazite::ui::addTimelineCommands (registry, [this] { return &editor; });
        phazite::test::deliverChanges();
        window.addKeyListener (&keys);
        editor.setGrid (phazite::test::getBeatGrid());
        editor.showClip (clip);
        phazite::test::dispatchPendingMessages();
    }

    ~AudioScreen()
    {
        window.removeKeyListener (&keys);
        setSong (context, nullptr);
    }

    phazite::AudioClipInfo get() const
    {
        const auto info = phazite::getAudioClip (context, clip);
        REQUIRE (info.has_value());
        return *info;
    }

    juce::Component& waveform() { return editor.getWaveformComponent(); }
    int xOf (double beat) { return juce::roundToInt (editor.getView().beatToX (beatAt (beat))); }
    juce::Point<int> trimStartGrip() { return editor.getHandleBounds (phazite::ui::AudioClipEditor::Handle::trimStart).getCentre(); }

    phazite::test::TemporaryFolder temp;
    phazite::Song::Ptr song = phazite::createSong(); // 120 BPM, 4/4
    phazite::TrackID track;
    phazite::ClipID clip;
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::KeyDispatcher keys { commands, phazite::ui::getUsLayout() };
    phazite::ui::AudioClipEditor editor { commands, context };
    phazite::test::TestWindow window { editor, 1000, 400 };
};

// How much of a notch each of a trackpad's moves is, here: a part that adds up to whole notches exactly.
float partOfNotch (int parts)
{
    return (float) phazite::ui::wheelNotch / (float) parts;
}
} // namespace

//==============================================================================
TEST_CASE ("While a clip is dragged, Ctrl+Z, Redo and Delete run nothing, and the drag is one undo step; after it, Undo undoes it")
{
    PlaylistScreen screen;
    const auto clip = screen.addMidiClip (0, 0.0, 2.0), other = screen.addMidiClip (1, 0.0, 2.0);
    phazite::test::dispatchPendingMessages();
    screen.getSong().getHistory().clear();
    Mouse mouse (*screen.lanes);
    UndoCheck undo (screen.getSong());

    // A step before the drag, which an Undo in the drag would have taken back before the drag's first change.
    undo.check ("a move",
                [&]
                {
                    mouse.press (screen.lower (1.0, 1));
                    mouse.dragTo (screen.lower (2.0, 1));
                    mouse.dragTo (screen.lower (3.0, 1));
                    mouse.release();
                    mouse.pause();
                });
    phazite::test::deliverChanges();

    // Known bug 45 until 2026-11-14: Ctrl+Z before the drag's first change undid the step before, and in the middle of it the
    // drag's own step, the rest of the drag going into a step without a name.
    undo.check ("a move with Ctrl+Z pressed in it",
                [&]
                {
                    mouse.press (screen.lower (1.0, 0));
                    pressKeys (screen.window, { "command + Z" });
                    mouse.dragTo (screen.lower (2.0, 0));
                    mouse.dragTo (screen.lower (3.0, 0));
                    pressKeys (screen.window, { "command + Z" });
                    mouse.dragTo (screen.lower (3.0, 0).translated (1, 0));
                    mouse.release();
                    mouse.pause();
                });
    phazite::test::deliverChanges();

    CHECK (screen.get (clip).range.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (screen.get (other).range.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (screen.describeUndo() == "Undo Move Clip");

    undo.check ("a move with Ctrl+Z, Redo and Delete pressed in it",
                [&]
                {
                    mouse.press (screen.lower (3.0, 0));
                    pressSongKeys (screen.window);
                    mouse.dragTo (screen.lower (4.0, 0));
                    mouse.dragTo (screen.lower (5.0, 0));
                    pressSongKeys (screen.window);
                    mouse.dragTo (screen.lower (5.0, 0).translated (1, 0));
                    mouse.release();
                    mouse.pause();
                });
    phazite::test::deliverChanges();

    CHECK (screen.has (clip));
    CHECK (screen.get (clip).range.getStart().inBeats() == doctest::Approx (4.0));
    CHECK (screen.get (other).range.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (screen.describeUndo() == "Undo Move Clip");
    CHECK (undo.getNumSteps() == 3);

    // With the mouse up, the keys are the commands' again.
    undo.stepBackOrForth ("Ctrl+Z", [&] { screen.window.pressKey (getKey ("command + Z")); });
    phazite::test::deliverChanges();
    screen.window.releaseKeys();
    CHECK (screen.get (clip).range.getStart().inBeats() == doctest::Approx (2.0));
    undo.walkBackAndForth();
}

TEST_CASE ("A hold that begins in the middle of a clip's drag: the clip stays where the drag had it, one undo step, and the rest of "
           "the drag moves nothing")
{
    // The window's hold is a modal component (app/InputHold.h): the drag's events go nowhere from then on, its release ends it,
    // and what it moved stays as it was as the hold began, its step the drag's alone.
    PlaylistScreen screen;
    const auto clip = screen.addMidiClip (0, 0.0, 2.0);
    phazite::test::dispatchPendingMessages();
    screen.getSong().getHistory().clear();
    phazite::InputHold hold;
    hold.setWindow (&screen.playlist, nullptr, [] (const juce::KeyPress&) { return true; });
    screen.context.setInputHolder (&hold);
    const juce::ScopeGuard noHold { [&]
                                    {
                                        screen.context.setInputHolder (nullptr);
                                        hold.setWindow (nullptr, nullptr, nullptr);
                                    } };
    Mouse mouse (*screen.lanes);

    // Dragged two beats on, then held (a wait for work, as an import's or a read of the versions'), dragged on and let go.
    mouse.press (screen.lower (1.0, 0));
    mouse.dragTo (screen.lower (2.0, 0));
    mouse.dragTo (screen.lower (3.0, 0));
    REQUIRE (screen.get (clip).range.getStart().inBeats() == doctest::Approx (2.0));
    auto work = screen.context.holdForWork ("Waiting", [] (const juce::String&) {});
    REQUIRE (phazite::InputHold::isHold (juce::Component::getCurrentlyModalComponent()));
    mouse.dragTo (screen.lower (5.0, 0));
    mouse.dragTo (screen.lower (6.0, 0));
    CHECK (screen.get (clip).range.getStart().inBeats() == doctest::Approx (2.0));
    mouse.release();
    mouse.pause();
    CHECK (screen.get (clip).range.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (screen.describeUndo() == "Undo Move Clip");

    // Let go: nothing more, and Undo takes the drag back whole.
    work = nullptr;
    phazite::test::dispatchPendingMessages();
    CHECK (screen.get (clip).range.getStart().inBeats() == doctest::Approx (2.0));
    phazite::undo (screen.getSong());
    CHECK (screen.get (clip).range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (screen.describeUndo() == "Undo");

    // And the window takes a drag again, once the playlist has heard of the Undo (at the next turn of the message loop).
    phazite::test::dispatchPendingMessages();
    mouse.press (screen.lower (1.0, 0));
    mouse.dragTo (screen.lower (1.5, 0));
    mouse.dragTo (screen.lower (2.0, 0));
    mouse.release();
    mouse.pause();
    CHECK (screen.get (clip).range.getStart().inBeats() == doctest::Approx (1.0));
}

TEST_CASE ("While a note, an automation point, a tempo change, a velocity or an audio clip's edge is dragged, Ctrl+Z, Redo and "
           "Delete run nothing")
{
    SUBCASE ("A note")
    {
        PianoRollScreen screen;
        const auto note = screen.addNote (1.0);
        screen.getSong().getHistory().clear();
        Mouse mouse (*screen.notes);
        UndoCheck undo (screen.getSong());

        undo.check ("a note's move with the keys pressed in it",
                    [&]
                    {
                        mouse.press (screen.middleOf (note));
                        mouse.dragTo (screen.middleOf (note).translated (screen.widthOf (1.0), 0));
                        pressSongKeys (screen.window);
                        mouse.dragTo (screen.middleOf (note).translated (screen.widthOf (1.0), 0));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.has (note));
        CHECK (screen.get (note).start.inBeats() == doctest::Approx (3.0));
        CHECK (screen.describeUndo() == "Undo Move Notes");
        undo.walkBackAndForth();
    }

    SUBCASE ("A velocity")
    {
        PianoRollScreen screen;
        const auto note = screen.addNote (1.0);
        screen.getSong().getHistory().clear();
        Mouse mouse (*screen.velocity);
        UndoCheck undo (screen.getSong());
        const auto x = screen.xOf (1.0);

        undo.check ("a velocity drawn with the keys pressed in it",
                    [&]
                    {
                        mouse.press ({ x, 10 });
                        phazite::test::deliverChanges();
                        pressSongKeys (screen.window);
                        mouse.dragTo ({ x, screen.velocity->getHeight() - 3 });
                        phazite::test::deliverChanges();
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.has (note));
        CHECK (screen.get (note).velocity < 20);
        CHECK (screen.describeUndo() == "Undo Change Velocity");
        undo.walkBackAndForth();
    }

    SUBCASE ("An automation point, and a tempo change")
    {
        LanesScreen screen;
        phazite::addAutomationPoint (screen.context, screen.volume, { beatAt (4.0), 0.5f });
        phazite::test::deliverChanges();
        screen.getSong().getHistory().clear();
        phazite::test::dispatchPendingMessages();
        UndoCheck undo (screen.getSong());

        Mouse laneMouse (screen.playlist);
        undo.check ("a point's move with the keys pressed in it",
                    [&]
                    {
                        laneMouse.press (screen.inLane (4.0, 0.5f));
                        laneMouse.dragTo (screen.inLane (5.0, 0.5f));
                        pressSongKeys (screen.window);
                        laneMouse.dragTo (screen.inLane (6.0, 0.5f));
                        laneMouse.release();
                        laneMouse.pause();
                    });
        phazite::test::deliverChanges();

        REQUIRE (screen.getPoints().size() == 1);
        CHECK (screen.getPoints()[0].beat.inBeats() == doctest::Approx (6.0));
        CHECK (screen.describeUndo() == "Undo Move Automation Points");

        Mouse tempoMouse (*screen.tempoLane);
        undo.check ("a tempo change's move with the keys pressed in it",
                    [&]
                    {
                        const auto from = screen.tempoPoint (1);
                        tempoMouse.press (from);
                        tempoMouse.dragTo (from.translated (screen.widthOf (1.0), 0));
                        pressSongKeys (screen.window);
                        tempoMouse.dragTo (from.translated (screen.widthOf (2.0), 0));
                        tempoMouse.release();
                        tempoMouse.pause();
                    });
        phazite::test::deliverChanges();

        REQUIRE (screen.getTempos().size() == 2);
        CHECK (screen.getTempos()[1].beat.inBeats() == doctest::Approx (10.0));
        CHECK (screen.describeUndo() == "Undo Move Tempo Change");
        undo.walkBackAndForth();
    }

    SUBCASE ("An audio clip's start, in the audio clip editor")
    {
        AudioScreen screen;
        Mouse mouse (screen.waveform());
        UndoCheck undo (*screen.song);
        const auto middleY = screen.waveform().getHeight() / 2;

        undo.check ("a trim with the keys pressed in it",
                    [&]
                    {
                        mouse.press (screen.trimStartGrip());
                        mouse.dragTo ({ screen.xOf (4.6), middleY });
                        phazite::test::deliverChanges();
                        pressSongKeys (screen.window);
                        mouse.dragTo ({ screen.xOf (5.1), middleY });
                        phazite::test::deliverChanges();
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.get().clip.range.getStart().inBeats() == doctest::Approx (5.0));
        CHECK (phazite::describeUndo (screen.song.get()) == "Undo Trim Clip Start");
        undo.walkBackAndForth();
    }
}

//==============================================================================
TEST_CASE ("What a drag holds, deleted through the model in the middle of it, leaves the song as the model has it, in one step")
{
    SUBCASE ("A clip")
    {
        PlaylistScreen screen;
        const auto clip = screen.addMidiClip (0, 0.0, 2.0);
        phazite::test::dispatchPendingMessages();
        screen.getSong().getHistory().clear();
        Mouse mouse (*screen.lanes);
        UndoCheck undo (screen.getSong());

        undo.check ("a move whose clip goes",
                    [&]
                    {
                        mouse.press (screen.lower (1.0, 0));
                        mouse.dragTo (screen.lower (3.0, 0));
                        phazite::deleteClips (screen.context, { clip }, false);
                        phazite::test::dispatchPendingMessages();
                        mouse.dragTo (screen.lower (5.0, 1));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK_FALSE (screen.has (clip));
        CHECK (phazite::getClips (screen.context, screen.tracks[1]).empty());
        undo.walkBackAndForth();
    }

    SUBCASE ("A note")
    {
        PianoRollScreen screen;
        const auto note = screen.addNote (1.0);
        screen.getSong().getHistory().clear();
        Mouse mouse (*screen.notes);
        UndoCheck undo (screen.getSong());

        undo.check ("a move whose note goes",
                    [&]
                    {
                        const auto from = screen.middleOf (note);
                        mouse.press (from);
                        mouse.dragTo (from.translated (screen.widthOf (1.0), 0));
                        phazite::deleteNotes (screen.context, { note });
                        phazite::test::deliverChanges();
                        phazite::test::dispatchPendingMessages();
                        mouse.dragTo (from.translated (screen.widthOf (3.0), -screen.rowHeight()));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK_FALSE (screen.has (note));
        CHECK (screen.getAll().empty());
        undo.walkBackAndForth();
    }

    SUBCASE ("An automation point, and a tempo change: the one after it isn't dragged in its place")
    {
        LanesScreen screen;
        phazite::addAutomationPoint (screen.context, screen.volume, { beatAt (4.0), 0.5f });
        phazite::test::deliverChanges();
        phazite::addAutomationPoint (screen.context, screen.volume, { beatAt (12.0), 0.25f });
        phazite::test::deliverChanges();
        phazite::addTempoChange (screen.context, beatAt (16.0), 100.0);
        screen.getSong().getHistory().clear();
        phazite::test::dispatchPendingMessages();
        UndoCheck undo (screen.getSong());

        Mouse laneMouse (screen.playlist);
        undo.check ("a point's move whose point goes",
                    [&]
                    {
                        laneMouse.press (screen.inLane (4.0, 0.5f));
                        laneMouse.dragTo (screen.inLane (5.0, 0.5f));
                        phazite::deleteAutomationPoints (screen.context, screen.volume, { 0 });
                        phazite::test::deliverChanges();
                        phazite::test::dispatchPendingMessages();
                        laneMouse.dragTo (screen.inLane (7.0, 0.9f));
                        laneMouse.release();
                        laneMouse.pause();
                    });
        phazite::test::deliverChanges();

        REQUIRE (screen.getPoints().size() == 1);
        CHECK (screen.getPoints()[0].beat.inBeats() == doctest::Approx (12.0));
        CHECK (screen.getPoints()[0].position == doctest::Approx (0.25f));

        Mouse tempoMouse (*screen.tempoLane);
        undo.check ("a tempo change's move whose tempo change goes",
                    [&]
                    {
                        const auto from = screen.tempoPoint (1);
                        tempoMouse.press (from);
                        tempoMouse.dragTo (from.translated (screen.widthOf (1.0), 0));
                        phazite::deleteTempoChange (screen.context, 1);
                        phazite::test::dispatchPendingMessages();
                        tempoMouse.dragTo (from.translated (screen.widthOf (2.0), -8));
                        tempoMouse.release();
                        tempoMouse.pause();
                    });
        phazite::test::deliverChanges();

        REQUIRE (screen.getTempos().size() == 2);
        CHECK (screen.getTempos()[1].beat.inBeats() == doctest::Approx (16.0));
        CHECK (screen.getTempos()[1].bpm == doctest::Approx (100.0));
        undo.walkBackAndForth();
    }
}

//==============================================================================
TEST_CASE ("Another project opened in the middle of a drag ends it in the song it began in, and the new song, whose items have the "
           "same IDs, is left alone")
{
    // The new project is a copy of the song open, every ID the same: what a drag holds by its IDs would find its items there.
    const auto openCopy = [] (phazite::ProjectContext& context, phazite::Song& song)
    {
        auto copy = phazite::makeSong (phazite::test::copyWholeSong (song));
        const auto before = writeSong (*copy, SongPart::undoable);
        setSong (context, copy.get());
        phazite::test::dispatchPendingMessages();
        return std::pair (copy, before);
    };

    const auto checkLeftAlone = [] (const std::pair<phazite::Song::Ptr, juce::String>& opened)
    {
        CHECK (writeSong (*opened.first, SongPart::undoable) == opened.second);
        CHECK_FALSE (opened.first->getHistory().canUndo());
    };

    SUBCASE ("A clip, in the playlist")
    {
        std::pair<phazite::Song::Ptr, juce::String> opened;
        PlaylistScreen screen;
        const auto clip = screen.addMidiClip (0, 0.0, 2.0);
        phazite::test::dispatchPendingMessages();
        screen.getSong().getHistory().clear();
        const phazite::Song::Ptr song (&screen.getSong());
        Mouse mouse (*screen.lanes);
        UndoCheck undo (*song);

        undo.check ("a move, another project opened in it",
                    [&]
                    {
                        mouse.press (screen.lower (1.0, 0));
                        mouse.dragTo (screen.lower (3.0, 0));
                        opened = openCopy (screen.context, *song);
                        mouse.dragTo (screen.lower (7.0, 1));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        checkLeftAlone (opened);
        CHECK (phazite::getClipRange (*song, clip).getStart().inBeats() == doctest::Approx (2.0));
        undo.walkBackAndForth();
        setSong (screen.context, nullptr);
    }

    SUBCASE ("A note, and a velocity, in the piano roll")
    {
        std::pair<phazite::Song::Ptr, juce::String> opened;
        PianoRollScreen screen;
        const auto note = screen.addNote (1.0);
        screen.getSong().getHistory().clear();
        const phazite::Song::Ptr song (&screen.getSong());
        UndoCheck undo (*song);
        Mouse mouse (*screen.notes);

        undo.check ("a move, another project opened in it",
                    [&]
                    {
                        const auto from = screen.middleOf (note);
                        mouse.press (from);
                        mouse.dragTo (from.translated (screen.widthOf (1.0), 0));
                        opened = openCopy (screen.context, *song);
                        mouse.dragTo (from.translated (screen.widthOf (3.0), -screen.rowHeight()));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        checkLeftAlone (opened);
        CHECK (phazite::getClipNotes (*song, screen.clip).front().start.inBeats() == doctest::Approx (2.0));

        // The velocity lane's, back in the first song.
        setSong (screen.context, song.get());
        screen.selection().selectOnly (screen.clip);
        phazite::test::dispatchPendingMessages();
        Mouse laneMouse (*screen.velocity);
        const auto x = screen.xOf (2.0);
        undo.check ("a velocity drawn, another project opened in it",
                    [&]
                    {
                        laneMouse.press ({ x, 10 });
                        phazite::test::deliverChanges();
                        laneMouse.dragTo ({ x, 20 });
                        phazite::test::deliverChanges();
                        opened = openCopy (screen.context, *song);
                        laneMouse.dragTo ({ x, screen.velocity->getHeight() - 3 });
                        phazite::test::deliverChanges();
                        laneMouse.release();
                        laneMouse.pause();
                    });
        phazite::test::deliverChanges();

        checkLeftAlone (opened);
        undo.walkBackAndForth();
        setSong (screen.context, nullptr);
    }

    SUBCASE ("An automation point and a tempo change, in their lanes")
    {
        std::pair<phazite::Song::Ptr, juce::String> opened;
        LanesScreen screen;
        phazite::addAutomationPoint (screen.context, screen.volume, { beatAt (4.0), 0.5f });
        phazite::test::deliverChanges();
        screen.getSong().getHistory().clear();
        phazite::test::dispatchPendingMessages();
        const phazite::Song::Ptr song (&screen.getSong());
        UndoCheck undo (*song);

        Mouse laneMouse (screen.playlist);
        const auto later = screen.inLane (7.0, 0.9f); // found while the lane is there: another project's lanes are others

        undo.check ("a point's move, another project opened in it",
                    [&]
                    {
                        laneMouse.press (screen.inLane (4.0, 0.5f));
                        laneMouse.dragTo (screen.inLane (5.0, 0.5f));
                        opened = openCopy (screen.context, *song);
                        laneMouse.dragTo (later);
                        laneMouse.release();
                        laneMouse.pause();
                    });
        phazite::test::deliverChanges();

        checkLeftAlone (opened);

        setSong (screen.context, song.get());
        phazite::test::dispatchPendingMessages();
        screen.tempoLane = dynamic_cast<phazite::ui::TempoLane*> (phazite::test::findComponentWithTitle (screen.playlist, "Tempo"));
        REQUIRE (screen.tempoLane != nullptr);
        Mouse tempoMouse (*screen.tempoLane);
        undo.check ("a tempo change's move, another project opened in it",
                    [&]
                    {
                        const auto from = screen.tempoPoint (1);
                        tempoMouse.press (from);
                        tempoMouse.dragTo (from.translated (screen.widthOf (1.0), 0));
                        opened = openCopy (screen.context, *song);
                        tempoMouse.dragTo (from.translated (screen.widthOf (3.0), -8));
                        tempoMouse.release();
                        tempoMouse.pause();
                    });
        phazite::test::deliverChanges();

        checkLeftAlone (opened);
        undo.walkBackAndForth();
        setSong (screen.context, nullptr);
    }

    SUBCASE ("The loop, and the playhead, on a ruler, which goes on to be dragged, and Escape or not")
    {
        std::pair<phazite::Song::Ptr, juce::String> opened;
        PlaylistScreen screen;
        const phazite::Song::Ptr song (&screen.getSong());
        auto* ruler = phazite::test::findComponentWithTitle (screen.playlist, "Timeline");
        REQUIRE (ruler != nullptr);
        Mouse mouse (*ruler);

        for (const auto y : { 3, ruler->getHeight() - 4 })
        {
            for (const auto drags : { false, true })
            {
                for (const auto escapes : { false, true })
                {
                    CAPTURE (y);
                    CAPTURE (drags);
                    CAPTURE (escapes);
                    setSong (screen.context, song.get());
                    phazite::loopRange (screen.context, { beatAt (4.0), beatAt (8.0) });
                    phazite::movePlayhead (screen.context, beatAt (1.0));
                    phazite::test::deliverChanges();
                    mouse.press ({ screen.xOf (10.0), y });

                    if (drags)
                        mouse.dragTo ({ screen.xOf (12.0), y });

                    opened = openCopy (screen.context, *song);
                    phazite::loopRange (screen.context, { beatAt (2.0), beatAt (3.0) });
                    phazite::movePlayhead (screen.context, beatAt (2.0));
                    phazite::test::deliverChanges();
                    const auto loop = phazite::getLoopState (screen.context);

                    if (drags)
                        mouse.dragTo ({ screen.xOf (14.0), y });

                    if (escapes)
                        screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));

                    mouse.release();
                    mouse.pause();
                    phazite::test::deliverChanges();
                    checkLeftAlone (opened);
                    CHECK (phazite::getLoopState (screen.context) == loop);
                    CHECK (phazite::getPlayStart (screen.context) == beatAt (2.0));
                }
            }
        }

        setSong (screen.context, nullptr);
    }

    SUBCASE ("An audio clip's edge, in the audio clip editor")
    {
        std::pair<phazite::Song::Ptr, juce::String> opened;
        AudioScreen screen;
        UndoCheck undo (*screen.song);
        Mouse mouse (screen.waveform());
        const auto middleY = screen.waveform().getHeight() / 2;

        undo.check ("a trim, another project opened in it",
                    [&]
                    {
                        mouse.press (screen.trimStartGrip());
                        mouse.dragTo ({ screen.xOf (5.1), middleY });
                        phazite::test::deliverChanges();
                        opened = openCopy (screen.context, *screen.song);
                        mouse.dragTo ({ screen.xOf (7.1), middleY });
                        phazite::test::deliverChanges();
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        checkLeftAlone (opened);
        CHECK (phazite::getClipRange (*screen.song, screen.clip).getStart().inBeats() == doctest::Approx (5.0));
        undo.walkBackAndForth();
        setSong (screen.context, nullptr);
    }
}

//==============================================================================
TEST_CASE ("Escape in the middle of a drag takes back all it did in every editor, leaving nothing to undo or redo")
{
    const auto checkNothingLeft = [] (phazite::Song& song)
    {
        CHECK_FALSE (song.getHistory().canUndo());
        CHECK_FALSE (song.getHistory().canRedo());
    };

    SUBCASE ("Clips in the playlist: moved, copied, trimmed, and placed by the Draw tool")
    {
        PlaylistScreen screen;
        const auto clip = screen.addMidiClip (0, 0.0, 2.0);
        phazite::test::dispatchPendingMessages();
        screen.getSong().getHistory().clear();
        screen.selection().clear();
        Mouse mouse (*screen.lanes);
        UndoCheck undo (screen.getSong());

        for (const auto mods : { juce::ModifierKeys(), ctrl })
        {
            undo.check ("a move or a copy, then Escape",
                        [&]
                        {
                            mouse.press (screen.lower (1.0, 0), mods);
                            mouse.dragTo (screen.lower (3.0, 0));
                            mouse.dragTo (screen.lower (5.0, 1));
                            screen.window.pressKey (escape);
                            mouse.dragTo (screen.lower (7.0, 1)); // the mouse does nothing more until it goes up
                            mouse.release();
                            mouse.pause();
                        });
            phazite::test::deliverChanges();

            CHECK (screen.startsOn (0) == std::vector { 0.0 });
            phazite::test::deliverChanges();
            CHECK (screen.startsOn (1).empty());
            CHECK (screen.selection().getClips().empty()); // as it was when the mouse went down
        }

        undo.check ("a trim, then Escape",
                    [&]
                    {
                        const auto edge = screen.boundsOf (clip);
                        const juce::Point<int> grip (edge.getRight() - 2, edge.getBottom() - 4);
                        mouse.press (grip);
                        mouse.dragTo ({ screen.xOf (5.0), grip.y });
                        phazite::test::deliverChanges();
                        screen.window.pressKey (escape);
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.get (clip).range.getEnd().inBeats() == doctest::Approx (2.0));

        screen.playlist.setTool (Tool::draw);
        undo.check ("a clip placed, then Escape",
                    [&]
                    {
                        mouse.press (screen.lower (9.0, 0));
                        mouse.dragTo (screen.lower (11.0, 0));
                        screen.window.pressKey (escape);
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.startsOn (0) == std::vector { 0.0 });
        phazite::test::deliverChanges();
        CHECK (screen.playlist.getTool() == Tool::draw); // Escape took the drag back, and chose no tool
        CHECK (undo.getNumSteps() == 0);
        checkNothingLeft (screen.getSong());
    }

    SUBCASE ("Clips in the playlist: muted and deleted by their tools, faded, slipped, and selected in a rectangle; and the view "
             "panned by the middle button")
    {
        PlaylistScreen screen;
        const auto midi = screen.addMidiClip (0, 0.0, 2.0);
        const auto audio = screen.addAudioClip (1, 4.0, 2.0); // beats 4 to 8
        phazite::test::dispatchPendingMessages();
        screen.getSong().getHistory().clear();
        screen.selection().clear();
        const auto audioBefore = screen.get (audio);
        const auto offsetBefore = phazite::getSlipOffset (screen.context, audio);
        Mouse mouse (*screen.lanes);
        UndoCheck undo (screen.getSong());

        for (const auto tool : { Tool::mute, Tool::erase })
        {
            screen.playlist.setTool (tool);
            undo.check ("the Mute or the Delete tool over both clips, then Escape",
                        [&]
                        {
                            mouse.press (screen.lower (1.0, 0));
                            mouse.dragTo (screen.lower (5.0, 1));
                            screen.window.pressKey (escape);
                            mouse.release();
                            mouse.pause();
                        });
            phazite::test::deliverChanges();

            CHECK (screen.has (midi));
            CHECK (screen.has (audio));
            CHECK_FALSE (screen.get (midi).muted);
            CHECK_FALSE (screen.get (audio).muted);
        }

        screen.playlist.setTool (Tool::slip);
        undo.check ("the Slip tool, then Escape",
                    [&]
                    {
                        mouse.press (screen.lower (6.0, 1));
                        mouse.dragTo (screen.lower (7.0, 1));
                        phazite::test::deliverChanges();
                        screen.window.pressKey (escape);
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();
        CHECK (phazite::getSlipOffset (screen.context, audio) == doctest::Approx (offsetBefore));

        screen.playlist.setTool (Tool::smart);
        undo.check ("a fade in, then Escape",
                    [&]
                    {
                        const auto grip = screen.boundsOf (audio).getTopLeft().translated (4, 4);
                        mouse.press (grip);
                        mouse.dragTo (grip.translated (screen.widthOf (2.0), 0));
                        phazite::test::deliverChanges();
                        CHECK (screen.get (audio).fadeIn > 0.1); // the drag faded it, before Escape took it back
                        screen.window.pressKey (escape);
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();
        CHECK (screen.get (audio) == audioBefore);

        screen.playlist.setTool (Tool::select);
        undo.check ("the Select tool's rectangle, then Escape",
                    [&]
                    {
                        mouse.press (screen.at (9.0, 0).translated (0, -8));
                        mouse.dragTo (screen.at (0.5, 1));
                        CHECK (screen.selection().isSelected (midi));
                        CHECK (screen.selection().isSelected (audio));
                        screen.window.pressKey (escape);
                        mouse.release();
                        mouse.pause();
                    });
        CHECK (screen.selection().getClips().empty()); // as it was when the mouse went down

        const auto viewStart = screen.playlist.getView().start;
        mouse.press (screen.at (8.0, 1), juce::ModifierKeys::middleButtonModifier);
        mouse.dragTo (screen.at (4.0, 1));
        CHECK (screen.playlist.getView().start > viewStart);
        screen.window.pressKey (escape);
        mouse.release();
        CHECK (screen.playlist.getView().start == viewStart);

        CHECK (undo.getNumSteps() == 0);
        checkNothingLeft (screen.getSong());
    }

    SUBCASE ("A note in the piano roll, by the window's keys")
    {
        PianoRollScreen screen;
        const auto note = screen.addNote (1.0);
        screen.getSong().getHistory().clear();
        Mouse mouse (*screen.notes);
        UndoCheck undo (screen.getSong());

        undo.check ("a copy, then Escape",
                    [&]
                    {
                        const auto from = screen.middleOf (note);
                        mouse.press (from, ctrl);
                        mouse.dragTo (from.translated (screen.widthOf (2.0), 0));
                        screen.window.pressKey (escape);
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.getAll().size() == 1);
        CHECK (undo.getNumSteps() == 0);
        checkNothingLeft (screen.getSong());
    }

    SUBCASE ("Automation points and tempo changes in their lanes")
    {
        LanesScreen screen;
        phazite::addAutomationPoint (screen.context, screen.volume, { beatAt (4.0), 0.5f });
        phazite::test::deliverChanges();
        screen.getSong().getHistory().clear();
        phazite::test::dispatchPendingMessages();
        UndoCheck undo (screen.getSong());

        Mouse laneMouse (screen.playlist);
        undo.check ("a point's move, then Escape",
                    [&]
                    {
                        laneMouse.press (screen.inLane (4.0, 0.5f));
                        laneMouse.dragTo (screen.inLane (6.0, 0.8f));
                        screen.window.pressKey (escape);
                        laneMouse.dragTo (screen.inLane (8.0, 0.8f));
                        laneMouse.release();
                        laneMouse.pause();
                    });
        phazite::test::deliverChanges();

        REQUIRE (screen.getPoints().size() == 1);
        CHECK (screen.getPoints()[0].beat.inBeats() == doctest::Approx (4.0));

        // A point pulled from the line, which goes too.
        undo.check ("a point pulled from the line, then Escape",
                    [&]
                    {
                        laneMouse.press (screen.inLane (10.0, 0.5f));
                        laneMouse.dragTo (screen.inLane (10.0, 0.9f));
                        screen.window.pressKey (escape);
                        laneMouse.release();
                        laneMouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.getPoints().size() == 1);

        Mouse tempoMouse (*screen.tempoLane);
        undo.check ("a tempo change's move, then Escape",
                    [&]
                    {
                        const auto from = screen.tempoPoint (1);
                        tempoMouse.press (from);
                        tempoMouse.dragTo (from.translated (screen.widthOf (2.0), -10));
                        screen.window.pressKey (escape);
                        tempoMouse.release();
                        tempoMouse.pause();
                    });
        phazite::test::deliverChanges();

        REQUIRE (screen.getTempos().size() == 2);
        CHECK (screen.getTempos()[1].beat.inBeats() == doctest::Approx (8.0));
        CHECK (screen.getTempos()[1].bpm == doctest::Approx (140.0));
        CHECK (undo.getNumSteps() == 0);
        checkNothingLeft (screen.getSong());
    }

    SUBCASE ("An audio clip's edge in the audio clip editor")
    {
        AudioScreen screen;
        UndoCheck undo (*screen.song);
        Mouse mouse (screen.waveform());

        undo.check ("a trim, then Escape",
                    [&]
                    {
                        mouse.press (screen.trimStartGrip());
                        mouse.dragTo ({ screen.xOf (6.1), screen.waveform().getHeight() / 2 });
                        phazite::test::deliverChanges();
                        screen.window.pressKey (escape);
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.get().clip.range.getStart().inBeats() == doctest::Approx (4.0));
        CHECK (undo.getNumSteps() == 0);
        checkNothingLeft (*screen.song);
    }
}

//==============================================================================
namespace
{
bool isSameLoop (const phazite::LoopState& a, const phazite::LoopState& b)
{
    return a.range == b.range && a.followsSong == b.followsSong && a.on == b.on;
}

// Presses, drags (checking the drag did something), presses Escape, drags on and lets go.
template <typename DidSomething>
void dragThenEscape (phazite::test::TestWindow& window, Mouse& mouse, juce::Point<int> from, juce::Point<int> to, DidSomething didSomething,
                     juce::ModifierKeys mods = {})
{
    mouse.press (from, mods);
    mouse.dragTo (from.translated (to.x > from.x ? 10 : -10, 0));
    mouse.dragTo (to);
    CHECK (didSomething());
    window.pressKey (escape);
    mouse.dragTo (to.translated (40, 0)); // the mouse does nothing more until it goes up
    mouse.release();
    mouse.pause();
    phazite::test::deliverChanges();
}
} // namespace

TEST_CASE ("Escape in the middle of a drag of the ruler's loop or playhead, a section, a chord's edge or a control puts back what "
           "was there, leaving nothing to undo or redo (known bug 140)")
{
    const auto checkNothingLeft = [] (phazite::Song& song)
    {
        CHECK_FALSE (song.getHistory().canUndo());
        CHECK_FALSE (song.getHistory().canRedo());
    };

    PlaylistScreen screen;
    screen.playlist.zoomTo ({ beatAt (0.0), beatAt (16.0) });
    phazite::test::deliverChanges();

    SUBCASE ("The ruler: a loop made, moved and stretched, a click in its lane, and the playhead")
    {
        auto* ruler = phazite::test::findComponentWithTitle (screen.playlist, "Timeline");
        REQUIRE (ruler != nullptr);
        Mouse mouse (*ruler);
        const auto inLane = [&screen] (double beat) { return juce::Point<int> (screen.xOf (beat), 3); };
        const auto below = [&screen, ruler] (double beat) { return juce::Point<int> (screen.xOf (beat), ruler->getHeight() - 4); };

        phazite::loopRange (screen.context, { beatAt (4.0), beatAt (8.0) });
        const auto before = phazite::getLoopState (screen.context);
        const auto loopChanged = [&screen, &before] { return ! isSameLoop (phazite::getLoopState (screen.context), before); };

        dragThenEscape (screen.window, mouse, inLane (1.0), inLane (3.0), loopChanged, ctrl); // a new one
        CHECK (isSameLoop (phazite::getLoopState (screen.context), before));
        dragThenEscape (screen.window, mouse, inLane (6.0), inLane (10.0), loopChanged); // moved by its middle
        CHECK (isSameLoop (phazite::getLoopState (screen.context), before));
        dragThenEscape (screen.window, mouse, inLane (8.0), inLane (12.0), loopChanged); // its end
        CHECK (isSameLoop (phazite::getLoopState (screen.context), before));

        // A click in the lane turns looping off as the mouse goes up: Escape before that, nothing.
        mouse.press (inLane (6.0));
        screen.window.pressKey (escape);
        mouse.release();
        mouse.pause();
        CHECK (phazite::getLoopState (screen.context).on);

        // Looping off, a loop made: off again.
        phazite::toggleLoop (screen.context);
        const auto off = phazite::getLoopState (screen.context);
        REQUIRE_FALSE (off.on);
        dragThenEscape (screen.window, mouse, inLane (1.0), inLane (3.0), [&] { return phazite::getLoopState (screen.context).on; });
        CHECK (isSameLoop (phazite::getLoopState (screen.context), off));

        screen.playlist.movePlayheadTo (beatAt (2.0));
        dragThenEscape (screen.window, mouse, below (5.0), below (9.0),
                        [&screen] { return screen.playlist.getPlayheadBeat().inBeats() > 8.0; });
        CHECK (screen.playlist.getPlayheadBeat().inBeats() == doctest::Approx (2.0));

        // Playing from beat 2: the playhead goes on from where it was, and Stop still goes back to beat 2, not to where the drag
        // began, as moving the playhead back moved it there too (a reviewer, 2026-11-14).
        {
            phazite::test::EnginePlayback playback;
            phazite::playOrStop (screen.getSong());
            playback.play (0.5); // to beat 3
            REQUIRE (phazite::isSongPlaying (screen.getSong()));
            dragThenEscape (screen.window, mouse, below (5.0), below (9.0),
                            [&screen] { return phazite::getPlayStart (screen.context).inBeats() > 4.0; });
            CHECK (phazite::isSongPlaying (screen.getSong()));
            CHECK (phazite::getPlayStart (screen.context).inBeats() == doctest::Approx (2.0));
            phazite::stopAndReturn (screen.getSong());
            CHECK (screen.playlist.getPlayheadBeat().inBeats() == doctest::Approx (2.0));
        }

        checkNothingLeft (screen.getSong());
    }

    SUBCASE ("A section moved and stretched, and what was selected as the mouse went down")
    {
        const auto section = phazite::addSectionAt (screen.context, beatAt (4.0));
        REQUIRE (section.isValid());
        phazite::test::deliverChanges();
        const auto range = phazite::getSongSection (screen.context, section).value().range;
        screen.playlist.zoomTo ({ beatAt (0.0), range.getEnd() + phazite::BeatDuration::fromBeats (16.0) }); // all of it, and room
        const auto clip = screen.addMidiClip (0, 0.0, 2.0);
        screen.selection().selectOnly (clip);
        screen.getSong().getHistory().clear();
        phazite::test::deliverChanges();

        auto* strip = dynamic_cast<phazite::ui::SectionsStrip*> (phazite::test::findComponentWithTitle (screen.playlist, "Sections"));
        REQUIRE (strip != nullptr);
        Mouse mouse (*strip);
        const auto y = strip->getHeight() / 2;
        const auto middle = (range.getStart().inBeats() + range.getEnd().inBeats()) / 2.0;
        const auto dragging = [strip] { return strip->getDragTarget().has_value(); };

        dragThenEscape (screen.window, mouse, { screen.xOf (middle), y }, { screen.xOf (middle + 8.0), y }, dragging);
        dragThenEscape (screen.window, mouse, { screen.xOf (range.getEnd().inBeats()) - 1, y },
                        { screen.xOf (range.getEnd().inBeats() + 4.0), y }, dragging);

        CHECK (phazite::getSongSection (screen.context, section).value().range == range);
        CHECK_FALSE (strip->getDragTarget().has_value());
        CHECK (screen.selection().getClips() == std::vector { clip }); // not the section the press selected
        CHECK (screen.selection().getSections().empty());
        checkNothingLeft (screen.getSong());
    }

    SUBCASE ("A chord's edge")
    {
        phazite::addLaneChord (screen.context, { beatAt (0.0), beatAt (4.0) }, { 1, 0, phazite::ChordType::major, 0 });
        screen.getSong().getHistory().clear();
        phazite::test::deliverChanges();

        auto* lane = dynamic_cast<phazite::ui::ChordLane*> (phazite::test::findComponentWithTitle (screen.playlist, "Chords"));
        REQUIRE (lane != nullptr);
        REQUIRE (lane->isShowing());
        Mouse mouse (*lane);
        const auto y = lane->getHeight() / 2;

        dragThenEscape (screen.window, mouse, { screen.xOf (4.0) - 1, y }, { screen.xOf (8.0), y },
                        [lane] { return lane->getDragTarget().has_value(); });

        REQUIRE (phazite::getLaneChords (screen.context).size() == 1);
        CHECK (phazite::getLaneChords (screen.context)[0].range.getEnd().inBeats() == doctest::Approx (4.0));
        CHECK_FALSE (lane->getDragTarget().has_value());
        checkNothingLeft (screen.getSong());
    }

    SUBCASE ("A track's volume fader, as the mixer and the devices' knobs link theirs (ParameterAttachment)")
    {
        phazite::ui::Fader fader (phazite::ui::Fader::Direction::vertical, "Volume", 0.0);
        phazite::ui::ParameterAttachment attachment (fader);
        attachment.setParameter (phazite::getVolume (screen.context, screen.tracks[0]));
        phazite::test::TestWindow window (fader, 60, 300);
        const auto before = phazite::getVolume (screen.context, screen.tracks[0]).getValue();
        const auto shownBefore = fader.getValue();
        Mouse mouse (fader);
        const juce::Point<int> middle (30, 150);

        dragThenEscape (window, mouse, middle, middle.translated (0, -80), [&]
                        { return ! juce::approximatelyEqual (phazite::getVolume (screen.context, screen.tracks[0]).getValue(), before); });

        CHECK (phazite::getVolume (screen.context, screen.tracks[0]).getValue() == doctest::Approx (before));
        CHECK (fader.getValue() == doctest::Approx (shownBefore));
        checkNothingLeft (screen.getSong());

        // And a drag let go is one step, as before.
        mouse.press (middle);
        mouse.dragTo (middle.translated (0, -80));
        mouse.release();
        CHECK (screen.getSong().getHistory().canUndo());
    }

    SUBCASE ("A device's Mix knob; and a slider whose owner can't take its drag back, which Escape leaves alone")
    {
        // Every slider put its value back, while what the Mix knob controls stayed where it was dragged and its step was kept
        // (a reviewer, 2026-11-14).
        for (const auto& type : phazite::getDeviceTypes (screen.context))
            if (type.identity.identifier == juce::String ("phaziteReverb"))
                phazite::addEffect (screen.context, screen.tracks[0], type);

        const auto effects = phazite::getEffects (screen.context, screen.tracks[0]);
        REQUIRE_FALSE (effects.empty());
        const auto reverb = effects.back().id;
        screen.getSong().getHistory().clear();

        phazite::ui::Knob knob ("Mix", 1.0);
        phazite::ui::strip::MixAttachment attachment (knob, phazite::getMix (screen.context, reverb));
        phazite::test::TestWindow window (knob, 80, 80);
        const auto mixOf = [&] { return phazite::getMix (screen.context, reverb).getValue(); };
        const auto before = mixOf();
        Mouse mouse (knob);
        const juce::Point<int> centre (40, 40);

        dragThenEscape (window, mouse, centre, centre.translated (0, 60), [&] { return ! juce::approximatelyEqual (mixOf(), before); });
        CHECK (mixOf() == doctest::Approx (before));
        CHECK (knob.getValue() == doctest::Approx (before));
        checkNothingLeft (screen.getSong());

        phazite::ui::ValueSlider plain (juce::Slider::LinearHorizontal, "Plain", 0.0);
        plain.setRange (0.0, 1.0);
        plain.setValue (0.5, juce::dontSendNotification);
        auto heard = 0.5;
        plain.onValueChange = [&] { heard = plain.getValue(); };
        phazite::test::TestWindow plainWindow (plain, 200, 40);
        Mouse plainMouse (plain);
        dragThenEscape (plainWindow, plainMouse, { 100, 20 }, { 160, 20 }, [&] { return heard > 0.5; });
        CHECK (plain.getValue() == doctest::Approx (heard)); // what it shows is what its owner heard
    }
}

//==============================================================================
TEST_CASE ("The playlist's Paint tool and an automation lane's Delete tool, with the mouse: each drag one named undo step")
{
    SUBCASE ("Copies of the clip used last painted along a row, end to end from the grid line before the press")
    {
        PlaylistScreen screen;
        const auto clip = screen.addMidiClip (0, 0.0, 4.0);
        phazite::test::dispatchPendingMessages();
        screen.selection().selectOnly (clip); // the clip the Paint tool places copies of
        phazite::test::dispatchPendingMessages();
        screen.getSong().getHistory().clear();
        screen.playlist.setTool (Tool::paint);
        Mouse mouse (*screen.lanes);
        UndoCheck undo (screen.getSong());

        undo.check ("Paint Clips",
                    [&]
                    {
                        mouse.press (screen.at (8.1, 0));
                        mouse.dragTo (screen.at (12.5, 0));
                        mouse.dragTo (screen.at (17.0, 0));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.startsOn (0) == std::vector { 0.0, 8.0, 12.0, 16.0 });
        CHECK (screen.describeUndo() == "Undo Paint Clips");
        CHECK (undo.getNumSteps() == 1);
        undo.walkBackAndForth();
    }

    SUBCASE ("Points deleted by the Delete tool, and by right-click in FL Studio's keymap, each point the pointer passes")
    {
        LanesScreen screen;
        screen.playlist.zoomTo ({ beatAt (0.0), beatAt (16.0) });

        for (const auto beat : { 2.0, 4.0, 6.0 })
        {
            phazite::addAutomationPoint (screen.context, screen.volume, { beatAt (beat), 0.5f });
            phazite::test::deliverChanges();
        }

        screen.getSong().getHistory().clear();
        phazite::test::dispatchPendingMessages();
        Mouse mouse (screen.playlist);
        UndoCheck undo (screen.getSong());

        screen.playlist.setTool (Tool::erase);
        undo.check ("Delete Automation Points, by the Delete tool",
                    [&]
                    {
                        mouse.press (screen.inLane (2.0, 0.5f));
                        mouse.dragTo (screen.inLane (4.0, 0.5f));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        REQUIRE (screen.getPoints().size() == 1);
        CHECK (screen.getPoints()[0].beat.inBeats() == doctest::Approx (6.0));
        CHECK (screen.describeUndo() == "Undo Delete Automation Points");

        phazite::undo (screen.getSong());
        phazite::test::deliverChanges();
        REQUIRE (screen.getPoints().size() == 3);
        screen.playlist.setTool (Tool::smart);
        screen.commands.setKeymap (*phazite::ui::Keymap::findBuiltIn ("FL Studio"));
        undo.check ("Delete Automation Points, by right-click",
                    [&]
                    {
                        mouse.press (screen.inLane (4.0, 0.5f), juce::ModifierKeys::rightButtonModifier);
                        mouse.dragTo (screen.inLane (6.0, 0.5f));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        REQUIRE (screen.getPoints().size() == 1);
        CHECK (screen.getPoints()[0].beat.inBeats() == doctest::Approx (2.0));
        CHECK (screen.describeUndo() == "Undo Delete Automation Points");
        undo.walkBackAndForth();
    }
}

//==============================================================================
TEST_CASE ("Escape in the middle of each other kind of drag takes back all it did, leaving nothing to undo or redo and what was "
           "selected as it was")
{
    const auto checkNothingLeft = [] (phazite::Song& song)
    {
        CHECK_FALSE (song.getHistory().canUndo());
        CHECK_FALSE (song.getHistory().canRedo());
    };

    SUBCASE ("The playlist: a crossfade, the Paint tool, a time range and the Zoom tool's range")
    {
        PlaylistScreen screen;
        const auto first = screen.addAudioClip (1, 0.0, 4.0); // beats 0 to 8, split in two at beat 4
        const auto halves = phazite::splitClips (screen.context, { first }, beatAt (4.0));
        REQUIRE (halves.size() == 1);
        const auto second = halves[0];
        const auto midi = screen.addMidiClip (0, 0.0, 4.0);
        phazite::test::dispatchPendingMessages();
        screen.selection().selectOnly (midi); // the clip the Paint tool places copies of
        phazite::test::dispatchPendingMessages();
        screen.getSong().getHistory().clear();
        const auto firstBefore = screen.get (first), secondBefore = screen.get (second);
        Mouse mouse (*screen.lanes);
        UndoCheck undo (screen.getSong());

        // In the lower third of the second row, where the two meet.
        const juce::Point<int> meeting (screen.xOf (4.0), screen.heightOf (0) + screen.heightOf (1) - 8);
        undo.check ("a crossfade, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, meeting, { screen.xOf (5.0), meeting.y },
                                        [&] { return ! (screen.get (first) == firstBefore) || ! (screen.get (second) == secondBefore); });
                    });
        CHECK (screen.get (first) == firstBefore);
        CHECK (screen.get (second) == secondBefore);

        screen.playlist.setTool (Tool::paint);
        undo.check ("clips painted, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, screen.at (8.1, 0), screen.at (17.0, 0),
                                        [&] { return screen.startsOn (0).size() > 1; });
                    });
        CHECK (screen.startsOn (0) == std::vector { 0.0 });
        CHECK (screen.selection().getClips() == std::vector { midi });

        screen.playlist.setTool (Tool::smart);
        undo.check ("a time range, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, screen.at (10.0, 2), screen.at (14.0, 0),
                                        [&] { return ! screen.context.getSongRange().isEmpty(); });
                    });
        CHECK (screen.context.getSongRange().isEmpty());
        CHECK (screen.selection().getClips() == std::vector { midi });
        CHECK (screen.selection().getTracks().empty());

        const auto viewBefore = screen.playlist.getView();
        screen.playlist.setTool (Tool::zoom);
        undo.check ("the Zoom tool's range, then Escape",
                    [&] { dragThenEscape (screen.window, mouse, screen.at (2.0, 0), screen.at (6.0, 0), [] { return true; }); });
        CHECK (screen.playlist.getView().pixelsPerBeat == doctest::Approx (viewBefore.pixelsPerBeat));
        CHECK (screen.playlist.getView().start.inBeats() == doctest::Approx (viewBefore.start.inBeats()));

        CHECK (undo.getNumSteps() == 0);
        checkNothingLeft (screen.getSong());
    }

    SUBCASE ("The piano roll: a note resized, the Select tool's rectangle, notes painted, deleted and muted, and the view panned")
    {
        PianoRollScreen screen;
        const auto note = screen.addNote (1.0); // beats 1 to 2, on the middle row
        screen.getSong().getHistory().clear();
        const auto before = screen.get (note);
        const auto y = screen.yOf (before.pitch);
        Mouse mouse (*screen.notes);
        UndoCheck undo (screen.getSong());

        const auto isAsBefore = [&]
        {
            const auto all = screen.getAll();
            return all.size() == 1 && all[0].getRef() == note && all[0].start == before.start && all[0].length == before.length
                   && all[0].pitch == before.pitch && all[0].muted == before.muted;
        };

        undo.check ("a note's end, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, { screen.xOf (2.0) - 2, y }, { screen.xOf (4.0), y },
                                        [&] { return screen.get (note).length.inBeats() > 1.5; });
                    });
        CHECK (isAsBefore());

        screen.pianoRoll.setTool (Tool::select);
        undo.check ("the Select tool's rectangle, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, { screen.xOf (4.5), y - 3 * screen.rowHeight() },
                                        { screen.xOf (0.5), y + 2 * screen.rowHeight() },
                                        [&] { return screen.getSelected() == std::vector { note }; });
                    });
        CHECK (screen.getSelected().empty());

        screen.pianoRoll.setTool (Tool::paint);
        undo.check ("notes painted, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, { screen.xOf (4.1), y }, { screen.xOf (7.5), y },
                                        [&] { return screen.getAll().size() > 1; });
                    });
        CHECK (isAsBefore());
        CHECK (screen.getSelected().empty());

        for (const auto tool : { Tool::erase, Tool::mute })
        {
            screen.pianoRoll.setTool (tool);
            undo.check ("a note deleted or muted, then Escape",
                        [&]
                        {
                            dragThenEscape (screen.window, mouse, screen.middleOf (note), { screen.xOf (6.0), y },
                                            [&] { return ! screen.has (note) || screen.get (note).muted; });
                        });
            CHECK (isAsBefore());
        }

        screen.pianoRoll.setTool (Tool::smart);
        const auto viewStart = screen.pianoRoll.getView().start;
        const auto scrollY = screen.pianoRoll.getScrollY();
        undo.check ("the view panned, then Escape",
                    [&]
                    {
                        dragThenEscape (
                            screen.window, mouse, screen.at (6.0), screen.at (3.0).translated (0, 40),
                            [&] { return screen.pianoRoll.getView().start > viewStart; }, juce::ModifierKeys::middleButtonModifier);
                    });
        CHECK (screen.pianoRoll.getView().start == viewStart);
        CHECK (screen.pianoRoll.getScrollY() == scrollY);

        CHECK (undo.getNumSteps() == 0);
        checkNothingLeft (screen.getSong());
    }

    SUBCASE ("An automation lane: a line bent, drawn, painted, points selected and deleted; and the tempo lane's ramp bent")
    {
        LanesScreen screen;
        screen.playlist.zoomTo ({ beatAt (0.0), beatAt (16.0) });
        phazite::addAutomationPoint (screen.context, screen.volume, { beatAt (2.0), 0.2f });
        phazite::test::deliverChanges();
        phazite::addAutomationPoint (screen.context, screen.volume, { beatAt (6.0), 0.6f });
        phazite::test::deliverChanges();
        phazite::setTempoCurve (screen.context, 0, phazite::tempoRamp);
        phazite::test::deliverChanges();
        screen.getSong().getHistory().clear();
        phazite::test::dispatchPendingMessages();
        const auto before = screen.getPoints();
        Mouse mouse (screen.playlist);
        UndoCheck undo (screen.getSong());

        const auto isAsBefore = [&]
        {
            const auto now = screen.getPoints();

            if (now.size() != before.size())
                return false;

            for (size_t i = 0; i < now.size(); ++i)
                if (std::abs ((now[i].beat - before[i].beat).inBeats()) > 1.0e-6
                    || std::abs (now[i].position - before[i].position) > 1.0e-6f || std::abs (now[i].curve - before[i].curve) > 1.0e-6f)
                    return false;

            return true;
        };

        const auto pointsSelected = [&screen] { return screen.context.getSongSelection().getSelectedAutomationPoints().indices.size(); };

        // The handle in the middle of the line, halfway between the points.
        undo.check ("a line bent, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, screen.inLane (4.0, 0.4f), screen.inLane (4.0, 0.9f),
                                        [&] { return std::abs (screen.getPoints()[0].curve) > 0.01f; });
                    });
        CHECK (isAsBefore());

        screen.playlist.setTool (Tool::draw);
        undo.check ("steps drawn, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, screen.inLane (8.5, 0.25f), screen.inLane (10.5, 0.75f),
                                        [&] { return screen.getPoints().size() > 2; });
                    });
        CHECK (isAsBefore());

        screen.playlist.setTool (Tool::paint);
        undo.check ("a shape painted, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, screen.inLane (8.0, 0.2f), screen.inLane (12.0, 0.8f),
                                        [&] { return screen.getPoints().size() > 2; });
                    });
        CHECK (isAsBefore());

        screen.playlist.setTool (Tool::smart);
        undo.check ("points selected in a rectangle, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, screen.inLane (1.0, 0.95f), screen.inLane (7.0, 0.05f),
                                        [&] { return pointsSelected() == 2; });
                    });
        CHECK (pointsSelected() == 0);
        CHECK (isAsBefore());

        screen.playlist.setTool (Tool::erase);
        undo.check ("points deleted, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, screen.inLane (2.0, 0.2f), screen.inLane (6.0, 0.6f),
                                        [&] { return screen.getPoints().size() < 2; });
                    });
        CHECK (isAsBefore());

        const auto handle = screen.tempoLane->getHandle (0);
        REQUIRE (handle.has_value());
        Mouse tempoMouse (*screen.tempoLane);
        undo.check ("a tempo ramp bent, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, tempoMouse, handle->roundToInt(), handle->roundToInt().translated (0, -10),
                                        [&] { return std::abs (screen.getTempos()[0].curve - phazite::tempoRamp) > 0.01f; });
                    });
        CHECK (screen.getTempos()[0].curve == doctest::Approx (phazite::tempoRamp));

        CHECK (undo.getNumSteps() == 0);
        checkNothingLeft (screen.getSong());
    }

    SUBCASE ("The audio clip editor: a fade, a fade's bend and the audio slipped")
    {
        AudioScreen screen;
        using Handle = phazite::ui::AudioClipEditor::Handle;
        Mouse mouse (screen.waveform());

        // The clip trimmed to beats 5 to 11 of its audio, which leaves audio either side to slip into, and a fade in over a beat,
        // which has a handle to bend it.
        phazite::trimClipStart (screen.context, screen.clip, beatAt (5.0));
        phazite::trimClipEnd (screen.context, screen.clip, beatAt (11.0));
        phazite::fadeClipTo (screen.context, screen.clip, true, beatAt (6.0));
        phazite::test::dispatchPendingMessages();
        screen.song->getHistory().clear();
        const auto before = screen.get().clip;
        UndoCheck undo (*screen.song);
        const auto middleY = screen.waveform().getHeight() / 2;

        undo.check ("a fade, then Escape",
                    [&]
                    {
                        const auto grip = screen.editor.getHandleBounds (Handle::fadeIn).getCentre();
                        dragThenEscape (screen.window, mouse, grip, { screen.xOf (8.0), grip.y },
                                        [&] { return screen.get().clip.fadeIn > before.fadeIn + 0.1; });
                    });
        CHECK (screen.get().clip == before);

        undo.check ("a fade's bend, then Escape",
                    [&]
                    {
                        const auto grip = screen.editor.getHandleBounds (Handle::bendIn).getCentre();
                        dragThenEscape (screen.window, mouse, grip, grip.translated (0, -middleY / 2),
                                        [&] { return ! (screen.get().clip.fadeInCurve == before.fadeInCurve); });
                    });
        CHECK (screen.get().clip == before);

        undo.check ("the audio slipped, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, { screen.xOf (8.0), middleY }, { screen.xOf (9.0), middleY },
                                        [&] { return std::abs (screen.get().content.getStart().inBeats() - 4.0) > 0.5; });
                    });
        CHECK (screen.get().content.getStart().inBeats() == doctest::Approx (4.0));
        CHECK (screen.get().clip == before);

        CHECK (undo.getNumSteps() == 0);
        checkNothingLeft (*screen.song);
    }

    SUBCASE ("The audio clip editor: a warp marker moved")
    {
        AudioScreen screen;
        Mouse mouse (screen.waveform());
        const auto stripY = phazite::ui::AudioClipTint::warpStrip / 2;
        const auto markers = [&screen] { return phazite::getWarpMarkers (screen.context, screen.clip); };

        // A marker at beat 10, as a double-click along the top pins one.
        mouse.doubleClick ({ screen.xOf (10.0), stripY });
        mouse.pause();
        phazite::test::dispatchPendingMessages();
        REQUIRE (markers().size() == 1);
        screen.song->getHistory().clear();
        const auto before = screen.get().clip;
        const auto markerBeat = markers()[0].beat.inBeats();
        UndoCheck undo (*screen.song);

        undo.check ("a warp marker moved, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, { screen.xOf (markerBeat), stripY }, { screen.xOf (11.0), stripY },
                                        [&] { return markers().size() != 1 || std::abs (markers()[0].beat.inBeats() - markerBeat) > 0.5; });
                    });
        REQUIRE (markers().size() == 1);
        CHECK (markers()[0].beat.inBeats() == doctest::Approx (markerBeat));
        CHECK (screen.get().clip == before);

        CHECK (undo.getNumSteps() == 0);
        checkNothingLeft (*screen.song);
    }

    SUBCASE ("The velocity lane: the selected notes' velocities moved together, and a ramp drawn with the right button")
    {
        PianoRollScreen screen;
        const auto note = screen.addNote (1.0);
        const auto other = screen.addNote (3.0, 2);
        Mouse gridMouse (*screen.notes);
        gridMouse.click (screen.middleOf (note)); // selected alone
        gridMouse.pause();
        phazite::test::dispatchPendingMessages();
        REQUIRE (screen.getSelected() == std::vector { note });
        screen.getSong().getHistory().clear();
        Mouse mouse (*screen.velocity);
        UndoCheck undo (screen.getSong());
        const auto height = screen.velocity->getHeight();
        const auto velocities = [&] { return std::pair (screen.get (note).velocity, screen.get (other).velocity); };

        undo.check ("the selected notes' velocities moved, then Escape",
                    [&]
                    {
                        dragThenEscape (screen.window, mouse, { screen.xOf (1.0), 10 }, { screen.xOf (1.0), height - 10 },
                                        [&] { return screen.get (note).velocity < 90; });
                    });
        CHECK (velocities() == std::pair (100, 100));

        undo.check ("a ramp, then Escape",
                    [&]
                    {
                        dragThenEscape (
                            screen.window, mouse, { screen.xOf (0.5), 5 }, { screen.xOf (4.0), height - 5 },
                            [&] { return velocities() != std::pair (100, 100); }, juce::ModifierKeys::rightButtonModifier);
                    });
        CHECK (velocities() == std::pair (100, 100));
        CHECK (screen.getSelected() == std::vector { note });

        CHECK (undo.getNumSteps() == 0);
        checkNothingLeft (screen.getSong());
    }
}

//==============================================================================
TEST_CASE ("The song changed through the model while the mouse holds another kind of drag: the drag ends with the song as the model "
           "has it, in one step")
{
    SUBCASE ("A clip's end trimmed in the playlist, the clip deleted")
    {
        PlaylistScreen screen;
        const auto clip = screen.addMidiClip (0, 0.0, 2.0);
        phazite::test::dispatchPendingMessages();
        screen.getSong().getHistory().clear();
        Mouse mouse (*screen.lanes);
        UndoCheck undo (screen.getSong());

        undo.check ("a trim whose clip goes",
                    [&]
                    {
                        const auto edge = screen.boundsOf (clip);
                        const juce::Point<int> grip (edge.getRight() - 2, edge.getBottom() - 4);
                        mouse.press (grip);
                        mouse.dragTo ({ screen.xOf (3.0), grip.y });
                        phazite::deleteClips (screen.context, { clip }, false);
                        phazite::test::dispatchPendingMessages();
                        mouse.dragTo ({ screen.xOf (5.0), grip.y });
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK_FALSE (screen.has (clip));
        CHECK (screen.startsOn (0).empty());
        undo.walkBackAndForth();
    }

    SUBCASE ("A note's end in the piano roll, the note deleted; and its velocity drawn, the note deleted")
    {
        PianoRollScreen screen;
        const auto note = screen.addNote (1.0);
        const auto y = screen.yOf (screen.get (note).pitch);
        screen.getSong().getHistory().clear();
        Mouse mouse (*screen.notes);
        UndoCheck undo (screen.getSong());

        undo.check ("a resize whose note goes",
                    [&]
                    {
                        mouse.press ({ screen.xOf (2.0) - 2, y });
                        mouse.dragTo ({ screen.xOf (3.0), y });
                        phazite::deleteNotes (screen.context, { note });
                        phazite::test::deliverChanges();
                        phazite::test::dispatchPendingMessages();
                        mouse.dragTo ({ screen.xOf (5.0), y });
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();
        CHECK_FALSE (screen.has (note));
        CHECK (screen.getAll().empty());

        const auto second = screen.addNote (5.0);
        Mouse velocityMouse (*screen.velocity);
        undo.check ("a velocity drawn whose note goes",
                    [&]
                    {
                        velocityMouse.press ({ screen.xOf (5.0), 10 });
                        phazite::deleteNotes (screen.context, { second });
                        phazite::test::deliverChanges();
                        phazite::test::dispatchPendingMessages();
                        velocityMouse.dragTo ({ screen.xOf (5.0), screen.velocity->getHeight() - 5 });
                        velocityMouse.release();
                        velocityMouse.pause();
                    });
        phazite::test::deliverChanges();
        CHECK_FALSE (screen.has (second));
        undo.walkBackAndForth();
    }

    SUBCASE ("Points deleted by the Delete tool, another deleted through the model; and a tempo ramp bent, a tempo change deleted")
    {
        LanesScreen screen;
        screen.playlist.zoomTo ({ beatAt (0.0), beatAt (16.0) });

        for (const auto beat : { 2.0, 4.0, 6.0 })
        {
            phazite::addAutomationPoint (screen.context, screen.volume, { beatAt (beat), 0.5f });
            phazite::test::deliverChanges();
        }

        phazite::setTempoCurve (screen.context, 0, phazite::tempoRamp);
        phazite::addTempoChange (screen.context, beatAt (16.0), 100.0);
        phazite::test::deliverChanges();
        screen.getSong().getHistory().clear();
        phazite::test::dispatchPendingMessages();
        Mouse mouse (screen.playlist);
        UndoCheck undo (screen.getSong());

        screen.playlist.setTool (Tool::erase);
        undo.check ("points deleted while another goes",
                    [&]
                    {
                        mouse.press (screen.inLane (2.0, 0.5f));
                        phazite::deleteAutomationPoints (screen.context, screen.volume, { 1 }); // the one at beat 6, of two left
                        phazite::test::deliverChanges();
                        phazite::test::dispatchPendingMessages();
                        mouse.dragTo (screen.inLane (4.0, 0.5f));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();
        CHECK (screen.getPoints().empty());

        const auto handle = screen.tempoLane->getHandle (0);
        REQUIRE (handle.has_value());
        Mouse tempoMouse (*screen.tempoLane);
        undo.check ("a ramp bent while a tempo change goes",
                    [&]
                    {
                        tempoMouse.press (handle->roundToInt());
                        tempoMouse.dragTo (handle->roundToInt().translated (0, -5));
                        phazite::deleteTempoChange (screen.context, 2);
                        phazite::test::dispatchPendingMessages();
                        tempoMouse.dragTo (handle->roundToInt().translated (0, -10));
                        tempoMouse.release();
                        tempoMouse.pause();
                    });
        phazite::test::deliverChanges();
        REQUIRE (screen.getTempos().size() == 2);
        CHECK (screen.getTempos()[0].curve < phazite::tempoRamp - 0.01f);
        undo.walkBackAndForth();
    }

    SUBCASE ("A fade in in the audio clip editor, the fade out set through the model")
    {
        AudioScreen screen;
        using Handle = phazite::ui::AudioClipEditor::Handle;
        Mouse mouse (screen.waveform());
        UndoCheck undo (*screen.song);

        undo.check ("a fade in while the fade out changes",
                    [&]
                    {
                        const auto grip = screen.editor.getHandleBounds (Handle::fadeIn).getCentre();
                        mouse.press (grip);
                        mouse.dragTo ({ screen.xOf (6.0), grip.y });
                        phazite::fadeClipTo (screen.context, screen.clip, false, beatAt (10.0));
                        phazite::test::dispatchPendingMessages();
                        mouse.dragTo ({ screen.xOf (7.0), grip.y });
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.get().clip.fadeIn == doctest::Approx (3.0 / 8.0).epsilon (0.02));
        CHECK (screen.get().clip.fadeOut == doctest::Approx (2.0 / 8.0).epsilon (0.02));
        CHECK (undo.getNumSteps() == 1);
        undo.walkBackAndForth();
    }
}

//==============================================================================
TEST_CASE ("The copies of a Ctrl+drag go as soon as the drag comes back to where it began, and come again as it leaves")
{
    SUBCASE ("Clips")
    {
        PlaylistScreen screen;
        const auto clip = screen.addMidiClip (0, 0.0, 2.0);
        phazite::test::dispatchPendingMessages();
        screen.getSong().getHistory().clear();
        Mouse mouse (*screen.lanes);
        UndoCheck undo (screen.getSong());

        undo.check ("a copy dragged out, back and out again",
                    [&]
                    {
                        mouse.press (screen.lower (1.0, 0), ctrl);
                        mouse.dragTo (screen.lower (3.0, 0));
                        CHECK (screen.startsOn (0) == std::vector { 0.0, 2.0 });
                        phazite::test::deliverChanges();

                        // Known bug 21 until 2026-11-14: the copy lay on its original until the mouse went up.
                        mouse.dragTo (screen.lower (1.1, 0));
                        CHECK (screen.startsOn (0) == std::vector { 0.0 });
                        phazite::test::deliverChanges();
                        CHECK (screen.selection().getClips() == std::vector { clip });
                        phazite::test::deliverChanges();

                        mouse.dragTo (screen.lower (5.0, 0));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.startsOn (0) == std::vector { 0.0, 4.0 });
        phazite::test::deliverChanges();
        CHECK (screen.describeUndo() == "Undo Copy Clip");

        // Back where it began as the mouse goes up: nothing, and no step.
        undo.check ("a copy dragged out and back",
                    [&]
                    {
                        mouse.press (screen.lower (1.0, 0), ctrl);
                        mouse.dragTo (screen.lower (3.0, 0));
                        mouse.dragTo (screen.lower (1.0, 0));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        CHECK (screen.startsOn (0) == std::vector { 0.0, 4.0 });
        phazite::test::deliverChanges();
        CHECK (undo.getNumSteps() == 1);
        undo.walkBackAndForth();
    }

    SUBCASE ("Notes")
    {
        PianoRollScreen screen;
        const auto note = screen.addNote (1.0);
        screen.getSong().getHistory().clear();
        Mouse mouse (*screen.notes);
        UndoCheck undo (screen.getSong());
        const auto from = screen.middleOf (note);

        undo.check ("a copy dragged out, back and out again",
                    [&]
                    {
                        mouse.press (from, ctrl);
                        mouse.dragTo (from.translated (screen.widthOf (2.0), 0));
                        CHECK (screen.getAll().size() == 2);

                        // Known bug 21 until 2026-11-14.
                        mouse.dragTo (from.translated (2, 0));
                        CHECK (screen.getAll().size() == 1);
                        CHECK (screen.getSelected() == std::vector { note });
                        phazite::test::deliverChanges();

                        // A tool's key in the middle waits for the mouse to go up, the copy made again.
                        screen.window.pressKey (getKey ("T"));
                        screen.window.releaseKeys();
                        mouse.dragTo (from.translated (screen.widthOf (3.0), 0));
                        CHECK (screen.getAll().size() == 2);
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        REQUIRE (screen.getAll().size() == 2);
        CHECK (screen.getAll()[1].start.inBeats() == doctest::Approx (4.0));
        CHECK (screen.describeUndo() == "Undo Copy Notes");
        CHECK (screen.pianoRoll.getTool() == Tool::mute);
        undo.walkBackAndForth();
    }
}

//==============================================================================
TEST_CASE ("Automation points and tempo changes off the grid keep their offset from it as they are dragged (known bug 19)")
{
    LanesScreen screen;
    phazite::addAutomationPoint (screen.context, screen.volume, { beatAt (4.3), 0.5f });
    phazite::test::deliverChanges();
    phazite::moveTempoChange (screen.context, 1, beatAt (8.3), 140.0);
    screen.getSong().getHistory().clear();
    phazite::test::dispatchPendingMessages();
    UndoCheck undo (screen.getSong());

    Mouse laneMouse (screen.playlist);
    undo.check ("a point dragged up",
                [&]
                {
                    const auto from = screen.inLane (4.3, 0.5f);
                    laneMouse.press (from);
                    laneMouse.dragTo (from.translated (0, -8));
                    laneMouse.dragTo (from.translated (1, -20));
                    laneMouse.release();
                    laneMouse.pause();
                });
    phazite::test::deliverChanges();

    REQUIRE (screen.getPoints().size() == 1);
    CHECK (screen.getPoints()[0].beat.inBeats() == doctest::Approx (4.3));
    CHECK (screen.getPoints()[0].position > 0.55f);

    undo.check ("a point dragged two beats and a bit along",
                [&]
                {
                    const auto from = screen.inLane (4.3, screen.getPoints()[0].position);
                    laneMouse.press (from);
                    laneMouse.dragTo (from.translated (screen.widthOf (1.0), 0));
                    laneMouse.dragTo (from.translated (screen.widthOf (2.2), 0));
                    laneMouse.release();
                    laneMouse.pause();
                });
    phazite::test::deliverChanges();

    CHECK (screen.getPoints()[0].beat.inBeats() == doctest::Approx (6.3));

    Mouse tempoMouse (*screen.tempoLane);
    undo.check ("a tempo change dragged down",
                [&]
                {
                    const auto from = screen.tempoPoint (1);
                    tempoMouse.press (from);
                    tempoMouse.dragTo (from.translated (0, 6));
                    tempoMouse.dragTo (from.translated (1, 10));
                    tempoMouse.release();
                    tempoMouse.pause();
                });
    phazite::test::deliverChanges();

    REQUIRE (screen.getTempos().size() == 2);
    CHECK (screen.getTempos()[1].beat.inBeats() == doctest::Approx (8.3));
    CHECK (screen.getTempos()[1].bpm < 140.0);

    undo.check ("a tempo change dragged two beats and a bit along",
                [&]
                {
                    const auto from = screen.tempoPoint (1);
                    tempoMouse.press (from);
                    tempoMouse.dragTo (from.translated (screen.widthOf (1.0), 0));
                    tempoMouse.dragTo (from.translated (screen.widthOf (2.2), 0));
                    tempoMouse.release();
                    tempoMouse.pause();
                });
    phazite::test::deliverChanges();

    CHECK (screen.getTempos()[1].beat.inBeats() == doctest::Approx (10.3));
    undo.walkBackAndForth();
}

//==============================================================================
TEST_CASE ("A trackpad's parts of a notch add up over each place the wheel acts in the editors, as whole notches would")
{
    SUBCASE ("The velocity lane: whole notches' steps, a burst one undo step, and over no note a scroll")
    {
        PianoRollScreen screen;
        const auto note = screen.addNote (1.0, 0, 1.0, 60);
        const auto other = screen.addNote (5.0, 0, 1.0, 60);
        screen.selection().selectNotes ({ other });
        screen.getSong().getHistory().clear();
        phazite::test::deliverChanges();
        Mouse mouse (*screen.velocity);
        UndoCheck undo (screen.getSong());

        // Five notches in 80 parts: five steps of 4, one undo step for the burst. Taken by its direction, each part raised the
        // velocity a step and made an undo step of its own: to 127, in 80 steps; then each whole notch made one (known bug 55
        // until 2026-11-14).
        undo.check ("a trackpad's scroll",
                    [&]
                    {
                        for (int i = 0; i < 80; ++i)
                            mouse.scroll ({ screen.xOf (1.0), 20 }, 0.0f, partOfNotch (16));

                        mouse.moveTo ({ screen.xOf (1.0), -20 }); // the pointer leaves the lane: the burst ends
                    });
        phazite::test::deliverChanges();

        CHECK (screen.get (note).velocity == 80);
        CHECK (screen.describeUndo() == "Undo Change Velocity");

        // The next burst is a step of its own; so is one that a command's step interrupts.
        undo.check ("another burst, down",
                    [&]
                    {
                        mouse.wheel ({ screen.xOf (1.0), 20 }, -(float) phazite::ui::wheelNotch);
                        mouse.moveTo ({ screen.xOf (1.0), -20 });
                    });
        CHECK (screen.get (note).velocity == 76);

        undo.checkSeveral ("a burst, another note transposed in the middle of it (a step of its own), and the burst going on",
                           [&]
                           {
                               mouse.wheel ({ screen.xOf (1.0), 20 }, (float) phazite::ui::wheelNotch);
                               phazite::changeNotes (screen.context, { other }, phazite::NoteProperty::pitch, 1.0);
                               mouse.wheel ({ screen.xOf (1.0), 20 }, (float) phazite::ui::wheelNotch);
                               mouse.moveTo ({ screen.xOf (1.0), -20 });
                           });
        CHECK (screen.get (note).velocity == 84);
        CHECK (screen.getSong().getHistory().getUndoNames().joinIntoString (", ").toStdString()
               == "Change Velocity, Transpose Notes, Change Velocity, Change Velocity, Change Velocity");

        // Over no note's stem it scrolls, as over the notes: it changed the selected note's velocity, unseen.
        const auto scrollBefore = screen.pianoRoll.getScrollY();
        undo.check ("the wheel where no note is", [&] { mouse.wheel ({ screen.xOf (7.5), 20 }, (float) phazite::ui::wheelNotch); });
        CHECK (screen.get (other).velocity == 60);
        CHECK (screen.pianoRoll.getScrollY() == scrollBefore - 48);

        // A trackpad's momentum after the fingers lift, over the note: it changes nothing (it went on changing velocities).
        undo.check ("momentum over a note",
                    [&]
                    {
                        for (int i = 0; i < 16; ++i)
                            mouse.scroll ({ screen.xOf (1.0), 20 }, 0.0f, partOfNotch (4), {}, true);
                    });
        CHECK (screen.get (note).velocity == 84);
        CHECK (screen.getSong().getHistory().getUndoNames().joinIntoString (", ").toStdString()
               == "Change Velocity, Transpose Notes, Change Velocity, Change Velocity, Change Velocity");
        undo.walkBackAndForth();
    }

    SUBCASE ("The piano roll's rows: their height with Alt, scrolled without")
    {
        PianoRollScreen screen;
        Mouse mouse (*screen.notes);
        const auto rowsBefore = screen.rowHeight();

        for (int i = 0; i < 32; ++i)
            mouse.wheel (screen.at (2.0), partOfNotch (32), juce::ModifierKeys::altModifier);

        CHECK (screen.rowHeight() == rowsBefore + 1); // a pixel a notch

        const auto scrollBefore = screen.pianoRoll.getScrollY();

        for (int i = 0; i < 32; ++i)
            mouse.wheel (screen.at (2.0), partOfNotch (32));

        CHECK (screen.pianoRoll.getScrollY() == scrollBefore - 48); // a notch's 48 pixels, up

        const auto zoomBefore = screen.pianoRoll.getView().pixelsPerBeat;

        for (int i = 0; i < 16; ++i)
            mouse.wheel (screen.at (2.0), partOfNotch (16), juce::ModifierKeys::commandModifier);

        CHECK (screen.pianoRoll.getView().pixelsPerBeat == doctest::Approx (zoomBefore * 1.25));
        CHECK (screen.getAll().empty());
    }

    SUBCASE ("The playlist: the tracks' height with Alt, scrolled up and down, and sideways with Shift")
    {
        PlaylistScreen screen;
        phazite::ensureTracks (screen.getSong(), 24);
        screen.getSong().getHistory().clear();
        phazite::test::dispatchPendingMessages();
        Mouse mouse (*screen.lanes);
        UndoCheck undo (screen.getSong());

        // A quarter of a pixel at a time: rounded each on its own, nothing.
        undo.check ("Alt and the wheel",
                    [&]
                    {
                        for (int i = 0; i < 32; ++i)
                            mouse.wheel (screen.at (2.0, 0), partOfNotch (32), juce::ModifierKeys::altModifier);
                    });
        phazite::test::deliverChanges();

        CHECK (screen.heightOf (0) == phazite::ui::TrackHeight::standard + phazite::ui::TrackHeight::step / 2);
        CHECK (undo.getNumSteps() == 0); // how tall tracks show is no change to the song

        auto* rows = [&screen]() -> juce::ScrollBar*
        {
            for (auto* bar : phazite::test::findAll<juce::ScrollBar> (screen.playlist))
                if (bar->isVertical())
                    return bar;

            return nullptr;
        }();

        REQUIRE (rows != nullptr);

        // Down a notch, in parts of a pixel and a half each: rounded each on its own, two.
        for (int i = 0; i < 32; ++i)
            mouse.wheel (screen.at (2.0, 0), -partOfNotch (32));

        CHECK (rows->getCurrentRangeStart() == doctest::Approx (48.0));

        const auto startBefore = screen.playlist.getView().start.inBeats();

        for (int i = 0; i < 32; ++i)
            mouse.wheel (screen.at (2.0, 0), -partOfNotch (32), juce::ModifierKeys::shiftModifier);

        CHECK ((screen.playlist.getView().start.inBeats() - startBefore) * screen.playlist.getView().pixelsPerBeat
               == doctest::Approx (48.0));
    }
}

TEST_CASE ("A precision touchpad scrolls the editors by its own distance, either way, and its pinch zooms around the pointer "
           "(roadmap S1.14)")
{
    const auto notch = (float) phazite::ui::wheelNotch;

    SUBCASE ("The playlist: a small move and a large one, sideways and down, each by its distance, not by its count")
    {
        PlaylistScreen screen;
        phazite::ensureTracks (screen.getSong(), 24);
        phazite::test::dispatchPendingMessages();
        Mouse mouse (*screen.lanes);
        const auto pixelsPerBeat = screen.playlist.getView().pixelsPerBeat;
        const auto sideways = [&screen, pixelsPerBeat] { return screen.playlist.getView().start.inBeats() * pixelsPerBeat; };
        const auto down = [&screen]
        {
            for (auto* bar : phazite::test::findAll<juce::ScrollBar> (screen.playlist))
                if (bar->isVertical())
                    return bar->getCurrentRangeStart();

            return -1.0;
        };

        // Three notches in one move sideways (a fast swipe), then a quarter of one in each of four: 3 and 1 notches of 48
        // pixels, left to right, as the fingers moved.
        mouse.scroll (screen.at (2.0, 0), -3.0f * notch, 0.0f);
        CHECK (sideways() == doctest::Approx (144.0));

        for (int i = 0; i < 4; ++i)
            mouse.scroll (screen.at (2.0, 0), -0.25f * notch, 0.0f);

        CHECK (sideways() == doctest::Approx (192.0));

        mouse.scroll (screen.at (2.0, 0), 0.0f, -2.0f * notch);
        CHECK (down() == doctest::Approx (96.0));

        for (int i = 0; i < 8; ++i)
            mouse.scroll (screen.at (2.0, 0), 0.0f, -0.125f * notch);

        CHECK (down() == doctest::Approx (144.0));
    }

    SUBCASE ("The playlist and the piano roll: a pinch zooms by its factor, the beat under the pointer staying under it")
    {
        PlaylistScreen playlistScreen;
        PianoRollScreen pianoRollScreen;

        const auto check = [] (phazite::ui::TimelineEditor& editor, juce::Component& over, int x)
        {
            Mouse mouse (over);
            const auto before = editor.getView();
            const auto beatUnder = before.xToBeat (x).inBeats();
            mouse.pinch ({ x, over.getHeight() / 2 }, 1.25f);
            mouse.pinch ({ x, over.getHeight() / 2 }, 1.2f);
            CHECK (editor.getView().pixelsPerBeat == doctest::Approx (before.pixelsPerBeat * 1.5));
            CHECK (editor.getView().xToBeat (x).inBeats() == doctest::Approx (beatUnder).epsilon (0.01)); // within a pixel

            mouse.pinch ({ x, over.getHeight() / 2 }, 1.0f / 1.5f);
            CHECK (editor.getView().pixelsPerBeat == doctest::Approx (before.pixelsPerBeat));
        };

        check (playlistScreen.playlist, *playlistScreen.lanes, playlistScreen.xOf (6.0));
        check (pianoRollScreen.pianoRoll, *pianoRollScreen.notes, pianoRollScreen.xOf (3.0));
        CHECK (playlistScreen.getSong().getHistory().countChangesInOpenStep() == 0);
    }

    SUBCASE ("The audio clip editor: in by its factor, the beat under the pointer staying under it, and out no further than "
             "its whole audio, as Ctrl and the wheel zoom it")
    {
        AudioScreen screen;
        const auto before = screen.editor.getView();
        const auto x = screen.xOf (6.0);
        const auto beatUnder = before.xToBeat (x).inBeats();
        Mouse mouse (screen.waveform());
        mouse.pinch ({ x, screen.waveform().getHeight() / 2 }, 1.5f);
        CHECK (screen.editor.getView().pixelsPerBeat == doctest::Approx (before.pixelsPerBeat * 1.5));
        CHECK (screen.editor.getView().xToBeat (x).inBeats() == doctest::Approx (beatUnder).epsilon (0.01)); // within a pixel

        mouse.pinch ({ x, screen.waveform().getHeight() / 2 }, 1.0f / 3.0f);
        CHECK (screen.editor.getView().pixelsPerBeat == doctest::Approx (before.pixelsPerBeat));
        CHECK (screen.editor.getView().start == before.start);
    }
}

//==============================================================================
namespace
{
// The files under a folder, each with its size and when it was written, a line each; but for the autosaves kept for a
// crash (a project's Backups folder), which a timer writes whatever the keys do: where the keys take long (under MSVC's
// AddressSanitizer, the nightly run of 2026-11-15) one came due in the middle of them.
juce::String describeFiles (const juce::File& folder)
{
    juce::StringArray lines;

    for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
        if (entry.getFile().getParentDirectory().getFileName() != "Backups")
            lines.add (entry.getFile().getRelativePathFrom (folder) + " " + juce::String (entry.getFileSize()) + " "
                       + juce::String (entry.getModificationTime().toMilliseconds()));

    lines.sort (false);
    return lines.joinIntoString ("\n");
}

// What a song's undo history holds: its steps' names either way, and the changes in the step in progress (a drag's).
juce::String describeHistory (phazite::Song& song)
{
    const auto& history = song.getHistory();
    return history.getUndoNames().joinIntoString (", ") + " | " + history.getRedoNames().joinIntoString (", ") + " | "
           + juce::String (history.countChangesInOpenStep());
}

// The first of Phazite's own devices, on a track.
phazite::DeviceID addOwnDevice (phazite::ProjectContext& context, phazite::TrackID track)
{
    for (const auto& type : phazite::getDeviceTypes (context))
        if (type.isBuiltIn)
            return phazite::addDeviceTo (*phazite::findSong (context), track, type, nullptr);

    return {};
}
} // namespace

TEST_CASE ("While the mouse drags in the playlist or the piano roll, no command the app registers changes the song, its history or "
           "its files from its key")
{
    // The app's window, with every command it registers, as AppShellTests.cpp's catalogue lists them, and its keys on it, as
    // the main window's are (ui/input/WindowKeys.h). Each command in turn gets a key of its own, which is pressed in the
    // middle of a drag: whatever it is, the song, its undo history and the project's files are as they were. A command that
    // could change them waits for the mouse to go up (ui/input/InputGate.h): Capture and Consolidate, which begin undo
    // steps of their own, joined the drag's step, which Escape then took back with them (2026-11-14).
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    screen.window.addKeyListener (&screen.shortcutKeys);
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    const auto tracks = phazite::ensureTracks (song, 2);
    const auto clip = phazite::insertMidiClip (song, tracks[0], { beatAt (0.0), beatAt (8.0) }, nullptr);
    REQUIRE (clip.isValid());
    song.getHistory().clear();
    phazite::test::dispatchPendingMessages();
    const auto project = context.getProjectNumber();

    const auto projectFiles = [&screen]
    {
        return describeFiles (screen.temp.folder.getChildFile ("Projects")) + "\n"
               + describeFiles (screen.temp.folder.getChildFile ("Unsaved"));
    };

    const auto pressEveryCommandsKey = [&]
    {
        const auto key = juce::KeyPress (juce::KeyPress::F20Key);
        auto& mappings = screen.commands.getKeyMappings();
        REQUIRE (mappings.findCommandForKeyPress (key) == 0);

        for (int i = 0; i < screen.registry.getNumCommands(); ++i)
        {
            const auto id = screen.registry.getCommand (i)->id;
            CAPTURE (id.toStdString());
            const auto text = writeSong (song, SongPart::whole);
            const auto history = describeHistory (song);
            REQUIRE (phazite::test::waitForVersionHistory (context)); // what it began (its first commit, as the project opened) done
            const auto files = projectFiles();
            mappings.addKeyPress (screen.commands.getCommandID (id), key);
            screen.window.keyGoesDown();
            screen.window.pressKey (key);
            screen.window.releaseKeys();
            mappings.removeKeyPress (key);

            REQUIRE (phazite::findSong (context) == &song);
            REQUIRE (context.getProjectNumber() == project);
            CHECK (phazite::test::describeSongDifferences (text, writeSong (song, SongPart::whole)).isEmpty());
            CHECK (describeHistory (song) == history);
            CHECK (projectFiles() == files);
        }
    };

    // What the steps before a drag changed is auto saved first, a moment later, in the background: begun just before the drag
    // (or during one that holds no undo step open, which Auto Save waits for), it wrote the project in the middle of the keys.
    const auto autoSaved = [&projectFiles]
    {
        return phazite::test::dispatchMessagesUntil (
            [&projectFiles]
            {
                const auto before = projectFiles();
                phazite::test::dispatchMessagesUntil ([] { return false; }, 1500);
                return projectFiles() == before;
            });
    };

    UndoCheck undo (song);

    // A copy of a clip dragged in the playlist.
    {
        auto& playlist = screen.showView<phazite::ui::Playlist> ("view.playlist");
        auto* lanes = phazite::test::findComponentWithTitle (playlist, "Tracks");
        REQUIRE (lanes != nullptr);
        juce::Rectangle<int> bounds;

        for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (playlist))
            if (component->getClip() == clip)
                bounds = lanes->getLocalArea (component, component->getLocalBounds());

        REQUIRE_FALSE (bounds.isEmpty());
        Mouse mouse (*lanes);
        const auto grip = bounds.getCentre().translated (0, bounds.getHeight() / 4); // the lower half moves it

        REQUIRE (autoSaved());
        undo.check ("a copy dragged with every command's key pressed in it",
                    [&]
                    {
                        mouse.press (grip, ctrl);
                        mouse.dragTo (grip.translated (10, 0));
                        mouse.dragTo (grip.translated (juce::roundToInt (4.0 * playlist.getView().pixelsPerBeat), 0));
                        pressEveryCommandsKey();
                        mouse.dragTo (grip.translated (juce::roundToInt (4.0 * playlist.getView().pixelsPerBeat) + 1, 0));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        if (phazite::isPlaying (context))
            REQUIRE (screen.registry.invoke ("transport.playStop"));

        CHECK (phazite::getClips (context, tracks[0]).size() == 2);
    }

    // A loop dragged out along the playlist's ruler, and a section moved in its time bar (known bug 140's drags).
    {
        REQUIRE (autoSaved());
        auto& playlist = screen.showView<phazite::ui::Playlist> ("view.playlist");
        const auto x = [&playlist] (double beat) { return juce::roundToInt (playlist.getView().beatToX (beatAt (beat))); };
        auto* ruler = phazite::test::findComponentWithTitle (playlist, "Timeline");
        REQUIRE (ruler != nullptr);
        Mouse rulerMouse (*ruler);

        undo.check ("a loop dragged with every command's key pressed in it",
                    [&]
                    {
                        rulerMouse.press ({ x (1.0), 3 });
                        rulerMouse.dragTo ({ x (1.0) + 10, 3 });
                        rulerMouse.dragTo ({ x (6.0) + 10, 3 });
                        pressEveryCommandsKey();
                        rulerMouse.release();
                        rulerMouse.pause();
                    });

        const auto section = phazite::addSectionAt (context, beatAt (8.0));
        REQUIRE (section.isValid());
        phazite::test::dispatchPendingMessages();
        REQUIRE (autoSaved());
        const auto range = phazite::getSongSection (context, section).value().range;
        auto* strip = phazite::test::findComponentWithTitle (playlist, "Sections");
        REQUIRE (strip != nullptr);
        Mouse stripMouse (*strip);
        const auto middle = juce::Point<int> (x ((range.getStart().inBeats() + range.getEnd().inBeats()) / 2.0), strip->getHeight() / 2);

        undo.check ("a section dragged with every command's key pressed in it",
                    [&]
                    {
                        stripMouse.press (middle);
                        stripMouse.dragTo (middle.translated (10, 0));
                        stripMouse.dragTo (middle.translated (x (16.0) - x (0.0), 0));
                        pressEveryCommandsKey();
                        stripMouse.release();
                        stripMouse.pause();
                    });
        phazite::test::deliverChanges();

        if (phazite::isPlaying (context))
            REQUIRE (screen.registry.invoke ("transport.playStop"));
    }

    // A note dragged in the piano roll.
    {
        phazite::getSelection (context).selectOnly (clip);
        phazite::test::dispatchPendingMessages();
        auto& roll = screen.showView<phazite::ui::PianoRoll> ("view.pianoRoll");
        auto* notes = phazite::test::findComponentWithTitle (roll, "Notes");
        REQUIRE (notes != nullptr);
        Mouse mouse (*notes);
        const juce::Point<int> at (juce::roundToInt (roll.getView().beatToX (beatAt (1.1))), notes->getHeight() / 2);
        mouse.click (at); // a note
        phazite::test::deliverChanges();
        REQUIRE (phazite::getNotes (context, { clip }).size() == 1);

        REQUIRE (autoSaved());
        undo.check ("a note dragged with every command's key pressed in it",
                    [&]
                    {
                        mouse.press (at);
                        mouse.dragTo (at.translated (10, 0));
                        mouse.dragTo (at.translated (juce::roundToInt (2.0 * roll.getView().pixelsPerBeat), 0));
                        pressEveryCommandsKey();
                        mouse.dragTo (at.translated (juce::roundToInt (2.0 * roll.getView().pixelsPerBeat) + 1, 0));
                        mouse.release();
                        mouse.pause();
                    });
        phazite::test::deliverChanges();

        if (phazite::isPlaying (context))
            REQUIRE (screen.registry.invoke ("transport.playStop"));

        CHECK (phazite::getNotes (context, { clip }).size() == 1);
    }

    undo.walkBackAndForth();
    screen.window.removeKeyListener (&screen.shortcutKeys);
}

TEST_CASE ("Escape puts back exactly what was selected as the mouse went down, whatever it was: a device, notes, points or clips")
{
    SUBCASE ("In the playlist's lanes")
    {
        LanesScreen screen;
        const auto clip = screen.addMidiClip (1, 0.0, 2.0), other = screen.addMidiClip (1, 4.0, 2.0);
        const auto device = addOwnDevice (screen.context, screen.tracks[2]);
        REQUIRE (device.isValid());
        const auto note = phazite::addNote (screen.context, other, 60, beatAt (4.0), phazite::BeatDuration::fromBeats (1.0), 100);
        phazite::addAutomationPoint (screen.context, screen.volume, { beatAt (4.0), 0.5f });
        screen.getSong().getHistory().clear();
        phazite::test::dispatchPendingMessages();
        auto& selection = screen.selection();
        Mouse mouse (*screen.lanes);
        const auto onClip = screen.lower (1.0, 1).translated (0, phazite::AutomationLane::defaultHeight);

        const auto dragAndEscape = [&]
        {
            mouse.press (onClip);
            mouse.dragTo (onClip.translated (10, 0));
            mouse.dragTo (onClip.translated (screen.widthOf (2.0), 0));
            phazite::test::deliverChanges();
            screen.window.pressKey (escape);
            mouse.release();
            mouse.pause();
            phazite::test::deliverChanges();
            CHECK (screen.get (clip).range.getStart().inBeats() == doctest::Approx (0.0));
        };

        selection.selectOnly (device);
        dragAndEscape();
        CHECK (selection.getDevices() == std::vector { device });
        CHECK (selection.getClips().empty());

        selection.setNoteClips ({ other });
        selection.selectNotes ({ note });
        dragAndEscape();
        CHECK (selection.getNotes() == std::vector { note });

        selection.selectAutomationPoints (screen.volume, { 0 });
        dragAndEscape();
        CHECK (selection.getSelectedAutomationPoints().parameter == screen.volume);
        CHECK (selection.getSelectedAutomationPoints().indices == std::vector { 0 });

        // A point's drag in its lane, with a device selected.
        selection.selectOnly (device);
        Mouse laneMouse (screen.playlist);
        laneMouse.press (screen.inLane (4.0, 0.5f));
        laneMouse.dragTo (screen.inLane (6.0, 0.8f));
        screen.window.pressKey (escape);
        laneMouse.release();
        laneMouse.pause();
        phazite::test::deliverChanges();
        CHECK (selection.getDevices() == std::vector { device });
        CHECK (screen.getPoints()[0].beat.inBeats() == doctest::Approx (4.0));
        CHECK_FALSE (screen.getSong().getHistory().canUndo());
    }

    SUBCASE ("In the piano roll")
    {
        PianoRollScreen screen;
        const auto note = screen.addNote (1.0);
        const auto device = addOwnDevice (screen.context, screen.tracks[1]);
        REQUIRE (device.isValid());
        screen.getSong().getHistory().clear();
        phazite::test::dispatchPendingMessages();
        auto& selection = screen.selection();
        Mouse mouse (*screen.notes);

        const auto dragAndEscape = [&]
        {
            const auto from = screen.middleOf (note);
            mouse.press (from);
            mouse.dragTo (from.translated (screen.widthOf (2.0), 0));
            phazite::test::deliverChanges();
            screen.window.pressKey (escape);
            mouse.release();
            mouse.pause();
            phazite::test::deliverChanges();
            CHECK (screen.get (note).start.inBeats() == doctest::Approx (1.0));
        };

        // The clip, as the playlist selects it, and a device.
        selection.selectOnly (screen.clip);
        dragAndEscape();
        CHECK (selection.getClips() == std::vector { screen.clip });
        CHECK (selection.getNotes().empty());

        selection.selectOnly (device);
        dragAndEscape();
        CHECK (selection.getDevices() == std::vector { device });
        CHECK (selection.getNotes().empty());
        CHECK_FALSE (screen.getSong().getHistory().canUndo());
    }
}
//==============================================================================
namespace
{
juce::ScrollBar* findTimelineBar (phazite::ui::Playlist& playlist)
{
    for (auto* bar : phazite::test::findAll<juce::ScrollBar> (playlist))
        if (! bar->isVertical())
            return bar;

    return nullptr;
}

// The playlist's track headers, from the top: it keeps them by their tracks, in no order.
std::vector<phazite::ui::TrackHeader*> headersFromTop (PlaylistScreen& screen)
{
    auto headers = phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist);
    std::sort (headers.begin(), headers.end(), [] (const auto* a, const auto* b) { return a->getY() < b->getY(); });
    return { headers.begin(), headers.end() };
}
} // namespace

TEST_CASE ("The overview's drags: the part in view moved scrolls and an end zooms, Escape leaves them going, and neither the song "
           "changed nor another project opened changes where they take the view")
{
    PlaylistScreen screen;
    screen.addMidiClip (0, 0.0, 4.0);
    screen.addMidiClip (2, 32.0, 4.0);
    phazite::test::deliverChanges();
    screen.getSong().getHistory().clear();

    auto* overview = phazite::test::findComponentWithTitle (screen.playlist, "Overview");
    auto* timeline = findTimelineBar (screen.playlist);
    REQUIRE (overview != nullptr);
    REQUIRE (timeline != nullptr);
    Mouse mouse (*overview);
    const auto whole = timeline->getRangeLimit();
    const auto beatsPerPixel = whole.getLength() / overview->getWidth();
    const auto xFor = [&] (double beat) { return juce::roundToInt ((beat - whole.getStart()) / whole.getLength() * overview->getWidth()); };
    const auto middle = overview->getHeight() / 2;
    const auto start = [&screen] { return screen.playlist.getView().start.inBeats(); };
    const auto end = [timeline] { return timeline->getCurrentRange().getEnd(); };
    const auto pixel = [&screen] { return 1.0 / screen.playlist.getView().pixelsPerBeat + 1.0e-9; }; // the view starts on one
    const auto shown = timeline->getCurrentRange();
    const juce::Point<int> thumb (xFor (shown.getStart() + shown.getLength() / 2.0), middle);

    SUBCASE ("The part in view moved: the view goes as far as the pointer, and stays as the mouse goes up")
    {
        const auto before = start();
        mouse.press (thumb);
        CHECK (start() == doctest::Approx (before)); // a press on it moves nothing
        mouse.dragTo (thumb.translated (20, 0));
        CHECK (std::abs (start() - (before + 20.0 * beatsPerPixel)) <= pixel());
        mouse.release();
        CHECK (std::abs (start() - (before + 20.0 * beatsPerPixel)) <= pixel());
    }

    SUBCASE ("Its right end dragged zooms out, its start staying; its left end dragged zooms in, its end staying")
    {
        const auto before = start();
        const auto endBefore = end();
        const juce::Point<int> right (xFor (shown.getEnd()), middle);
        mouse.press (right);
        mouse.dragTo (right.translated (30, 0));
        mouse.release();
        mouse.pause();
        CHECK (start() == doctest::Approx (before));
        CHECK (end() > endBefore + 20.0 * beatsPerPixel);

        const auto zoomedEnd = end();
        const auto left = juce::Point<int> (xFor (timeline->getCurrentRange().getStart()), middle);
        mouse.press (left);
        mouse.dragTo (left.translated (10, 0));
        mouse.release();
        mouse.pause();
        CHECK (start() > before);
        CHECK (std::abs (end() - zoomedEnd) <= 2.0 * pixel());
    }

    SUBCASE ("A press away from the part in view brings that part into view, centred, and the drag goes on from there")
    {
        const auto length = shown.getLength();
        const juce::Point<int> away (xFor (48.0), middle);
        mouse.press (away);
        CHECK (std::abs (start() - (48.0 - length / 2.0)) <= length / 50.0);
        const auto centred = start();
        mouse.dragTo (away.translated (10, 0));
        CHECK (std::abs (start() - (centred + 10.0 * beatsPerPixel)) <= pixel());
        mouse.release();
    }

    SUBCASE ("Escape in the middle: the drag goes on as the mouse goes on")
    {
        const auto before = start();
        mouse.press (thumb);
        mouse.dragTo (thumb.translated (10, 0));
        screen.window.pressKey (escape);
        mouse.dragTo (thumb.translated (30, 0));
        CHECK (std::abs (start() - (before + 30.0 * beatsPerPixel)) <= pixel());
        mouse.release();
        mouse.pause();
        CHECK (std::abs (start() - (before + 30.0 * beatsPerPixel)) <= pixel());
    }

    SUBCASE ("The song changed in the middle: the drag goes on over the time line as it began, and changes nothing of the song")
    {
        const auto before = start();
        mouse.press (thumb);
        mouse.dragTo (thumb.translated (10, 0));
        screen.addMidiClip (1, 400.0, 4.0); // the time line grows, at the editor's next tick
        phazite::test::deliverChanges();
        screen.playlist.tickNow();
        REQUIRE (timeline->getRangeLimit().getEnd() > whole.getEnd());
        const auto songBefore = writeSong (screen.getSong(), SongPart::undoable);
        const auto undoBefore = screen.describeUndo();
        mouse.dragTo (thumb.translated (30, 0));
        CHECK (std::abs (start() - (before + 30.0 * beatsPerPixel)) <= pixel());
        mouse.release();
        CHECK (writeSong (screen.getSong(), SongPart::undoable) == songBefore);
        CHECK (screen.describeUndo() == undoBefore);
    }

    SUBCASE ("Another project opened in the middle: the drag goes on over the time line as it began, in the project open now, and "
             "changes neither song")
    {
        const auto before = start();
        mouse.press (thumb);
        mouse.dragTo (thumb.translated (10, 0));
        auto copy = phazite::makeSong (phazite::test::copyWholeSong (screen.getSong()));
        const auto copyBefore = writeSong (*copy, SongPart::undoable);
        setSong (screen.context, copy.get());
        phazite::test::deliverChanges();
        mouse.dragTo (thumb.translated (30, 0));
        CHECK (std::abs (start() - (before + 30.0 * beatsPerPixel)) <= pixel());
        mouse.release();
        CHECK (writeSong (*copy, SongPart::undoable) == copyBefore);
        CHECK_FALSE (copy->getHistory().canUndo());
        CHECK_FALSE (screen.getSong().getHistory().canUndo());
        setSong (screen.context, nullptr);
    }
}

TEST_CASE ("A track header's drags: the tracks moved, the track resized, Escape leaving either going, and the song changed or "
           "another project opened in the middle")
{
    PlaylistScreen screen;
    phazite::test::deliverChanges();
    const auto headers = headersFromTop (screen);
    REQUIRE (headers.size() == 3);
    REQUIRE (headers[0]->getTrack() == screen.tracks[0]);
    Mouse mouse (screen.playlist);
    const auto inPlaylist = [&screen] (phazite::ui::TrackHeader& header, juce::Point<int> p)
    { return screen.playlist.getLocalPoint (&header, p); };
    const auto standard = phazite::ui::TrackHeight::standard;
    const auto order = [&screen] { return phazite::getTrackIDs (screen.getSong()); };
    using Tracks = std::vector<phazite::TrackID>;
    const Tracks moved { screen.tracks[1], screen.tracks[2], screen.tracks[0] };
    const auto middleOf = [&] (phazite::ui::TrackHeader& header) { return inPlaylist (header, header.getLocalBounds().getCentre()); };
    const auto edgeOf = [&] (phazite::ui::TrackHeader& header)
    { return inPlaylist (header, { header.getWidth() / 2, header.getHeight() - 2 }); };
    const auto heightOf = [&screen] (int track) { return screen.heightOf (track); };

    SUBCASE ("Moved: a press selects it, a drag of a few pixels is still a click, past them the tracks follow, and the mouse let go "
             "moves them in one step")
    {
        const auto from = middleOf (*headers[0]);
        mouse.press (from);
        CHECK (phazite::getSelectedTracks (getSelection (screen.context)) == Tracks { screen.tracks[0] });
        mouse.dragTo (from.translated (0, 3));
        CHECK (headers[0]->getAlpha() == 1.0f); // not moving yet
        mouse.dragTo (from.translated (0, 2 * standard + 10));
        CHECK (headers[0]->getAlpha() < 1.0f);
        CHECK (order() == screen.tracks); // nothing moves until the mouse goes up
        mouse.release();
        mouse.pause();
        phazite::test::deliverChanges();
        CHECK (order() == moved);
        CHECK (screen.describeUndo() == "Undo Move Track");
        CHECK (headers[0]->getAlpha() == 1.0f);
    }

    SUBCASE ("Moved, Escape in the middle: the drag goes on, and the mouse let go moves them")
    {
        const auto from = middleOf (*headers[0]);
        mouse.press (from);
        mouse.dragTo (from.translated (0, standard));
        screen.window.pressKey (escape);
        mouse.dragTo (from.translated (0, 2 * standard + 10));
        mouse.release();
        mouse.pause();
        phazite::test::deliverChanges();
        CHECK (order() == moved);
    }

    SUBCASE ("Resized: its edge follows the mouse, as view state, no undo step; Escape in the middle leaves it going")
    {
        const auto edge = edgeOf (*headers[0]);
        mouse.press (edge);
        mouse.dragTo (edge.translated (0, 10));
        CHECK (heightOf (0) == standard + 10);
        screen.window.pressKey (escape);
        mouse.dragTo (edge.translated (0, 25));
        CHECK (heightOf (0) == standard + 25);
        mouse.release();
        mouse.pause();
        phazite::test::deliverChanges();
        CHECK (heightOf (0) == standard + 25);
        CHECK (order() == screen.tracks);
        CHECK_FALSE (screen.getSong().getHistory().canUndo());
    }

    SUBCASE ("The song changed in the middle of a move: a track added at the end, the tracks still go where the mouse is let go")
    {
        const auto from = middleOf (*headers[0]);
        mouse.press (from);
        mouse.dragTo (from.translated (0, standard));
        const auto added = phazite::ensureTracks (screen.getSong(), 4)[3];
        phazite::test::deliverChanges();
        mouse.dragTo (from.translated (0, 2 * standard + 10));
        mouse.release();
        mouse.pause();
        phazite::test::deliverChanges();
        CHECK (order() == Tracks { screen.tracks[1], screen.tracks[2], screen.tracks[0], added });
    }

    SUBCASE ("The track deleted in the middle of a resize: the song as the model has it")
    {
        const auto edge = edgeOf (*headers[0]);
        mouse.press (edge);
        mouse.dragTo (edge.translated (0, 10));
        {
            const phazite::UndoStep step (screen.getSong(), "Delete Track");
            phazite::deleteTracks (screen.getSong(), { screen.tracks[0] }, nullptr);
        }
        phazite::test::deliverChanges();
        mouse.dragTo (edge.translated (0, 25));
        mouse.release();
        mouse.pause();
        phazite::test::deliverChanges();
        CHECK (order() == Tracks { screen.tracks[1], screen.tracks[2] });
        CHECK (screen.describeUndo() == "Undo Delete Track");
    }

    SUBCASE ("Another project opened in the middle of a move or a resize: neither song changes")
    {
        auto copy = phazite::makeSong (phazite::test::copyWholeSong (screen.getSong()));
        const auto copyBefore = writeSong (*copy, SongPart::undoable);
        const auto songBefore = writeSong (screen.getSong(), SongPart::undoable);
        const auto resize = edgeOf (*headers[1]);
        const auto from = middleOf (*headers[0]);

        mouse.press (from);
        mouse.dragTo (from.translated (0, standard));
        setSong (screen.context, copy.get());
        phazite::test::deliverChanges();
        mouse.dragTo (from.translated (0, 2 * standard + 10));
        mouse.release();
        mouse.pause();
        phazite::test::deliverChanges();
        CHECK (writeSong (*copy, SongPart::undoable) == copyBefore);
        CHECK_FALSE (copy->getHistory().canUndo());

        setSong (screen.context, &screen.getSong());
        phazite::test::deliverChanges();
        mouse.press (resize);
        mouse.dragTo (resize.translated (0, 10));
        setSong (screen.context, copy.get());
        phazite::test::deliverChanges();
        mouse.dragTo (resize.translated (0, 25));
        mouse.release();
        mouse.pause();
        phazite::test::deliverChanges();
        CHECK (writeSong (*copy, SongPart::undoable) == copyBefore);
        CHECK_FALSE (copy->getHistory().canUndo());
        CHECK (writeSong (screen.getSong(), SongPart::undoable) == songBefore);
        CHECK_FALSE (screen.getSong().getHistory().canUndo());
        setSong (screen.context, nullptr);
    }
}

TEST_CASE ("With Snap on, a clip moved, trimmed or dropped catches the other clips' ends as it does the grid, and a line shows which")
{
    // A recording that ends off the grid, at beat 9.4, on the first track; the second track's clip is what is dragged.
    PlaylistScreen screen;
    screen.addMidiClip (0, 4.0, 5.4);
    const auto clip = screen.addMidiClip (1, 16.0, 4.0);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.playlist.getGrid().snap);
    const auto perBeat = screen.widthOf (1.0);
    REQUIRE (perBeat >= 20); // so that beat 9.4 is further than the reach from beat 9 and beat 10
    Mouse mouse (*screen.lanes);
    const auto startOf = [&] { return screen.get (clip).range.getStart().inBeats(); };
    const auto endOf = [&] { return screen.get (clip).range.getEnd().inBeats(); };
    const auto accent = phazite::ui::getPalette (*screen.lanes).accent;
    const auto isLineAt = [&] (double beat)
    {
        juce::Image image (juce::Image::ARGB, screen.lanes->getWidth(), screen.lanes->getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        screen.lanes->paintEntireComponent (g, false);
        return image.getPixelAt (screen.xOf (beat), screen.at (0.0, 2).y) == accent; // on the empty track under both
    };

    // Moved so that its start comes within the reach of the end: right after the recording, and a line there while it is held.
    const auto from = screen.lower (17.0, 1);
    const auto by = [&] (double beats) { return from.translated (juce::roundToInt (beats * perBeat), 0); };
    mouse.press (from);
    mouse.dragTo (from.translated (-5, 0));
    mouse.dragTo (by (-6.6).translated (3, 0));
    CHECK (startOf() == doctest::Approx (9.4));
    CHECK (isLineAt (9.4));

    // Nearer the grid's line, on that, and no line; and with Alt where the pointer is.
    mouse.dragTo (by (-7.0));
    CHECK (startOf() == doctest::Approx (9.0));
    CHECK_FALSE (isLineAt (9.4));
    mouse.dragTo (by (-6.6).translated (2, 0));
    CHECK (startOf() == doctest::Approx (9.4));
    mouse.release();
    mouse.pause();
    CHECK_FALSE (isLineAt (9.4));
    CHECK (screen.describeUndo() == juce::String ("Undo Move Clip"));
    phazite::undo (screen.getSong());
    phazite::test::dispatchPendingMessages();
    CHECK (startOf() == doctest::Approx (16.0));

    // Up to the recording's own track, or down to the next, the pointer slipping sideways on the way: where it was in time, though
    // the recording's end is that near.
    phazite::moveClip (screen.context, clip, beatAt (9.4 + 9.0 / perBeat), screen.tracks[1]);
    phazite::test::dispatchPendingMessages();
    const auto beside = startOf();
    const auto lifted = screen.lower (beside + 2.0, 1);
    mouse.press (lifted);
    mouse.dragTo (lifted.translated (0, 6));
    mouse.dragTo (screen.lower (beside + 2.0, 2).translated (-8, 0));
    CHECK (startOf() == doctest::Approx (beside));
    CHECK (screen.get (clip).track == screen.tracks[2]);
    CHECK_FALSE (isLineAt (9.4));
    screen.playlist.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    mouse.release();
    mouse.pause();
    phazite::test::dispatchPendingMessages();

    // By its end, to end where the recording starts or ends: moved off the grid's lines by the recording's own.
    phazite::moveClip (screen.context, clip, beatAt (4.9), screen.tracks[1]);
    phazite::test::dispatchPendingMessages();
    const auto grabbed = screen.lower (6.9, 1);
    mouse.press (grabbed);
    mouse.dragTo (grabbed.translated (5, 0));
    mouse.dragTo (grabbed.translated (juce::roundToInt (0.5 * perBeat) + 2, 0));
    CHECK (endOf() == doctest::Approx (9.4));
    CHECK (endOf() - startOf() == doctest::Approx (4.0));
    mouse.release();
    mouse.pause();
    phazite::test::dispatchPendingMessages();

    // With Alt, or with Snap off, anywhere.
    const auto held = screen.lower (startOf() + 2.0, 1);
    mouse.press (held, juce::ModifierKeys::altModifier);
    mouse.dragTo (held.translated (8, 0));
    mouse.dragTo (held.translated (3, 0));
    CHECK (endOf() == doctest::Approx (9.4 + 3.0 / perBeat).epsilon (0.01));
    CHECK_FALSE (isLineAt (9.4));
    mouse.release();
    mouse.pause();
    phazite::test::dispatchPendingMessages();

    // Its end trimmed to the recording's.
    phazite::moveClip (screen.context, clip, beatAt (4.0), screen.tracks[1]);
    phazite::test::dispatchPendingMessages();
    const auto edge = juce::Point<int> (screen.xOf (8.0) - 2, screen.lower (6.0, 1).y);
    mouse.press (edge);
    mouse.dragTo (edge.translated (6, 0));
    mouse.dragTo ({ screen.xOf (9.4) + 3, edge.y });
    CHECK (startOf() == doctest::Approx (4.0));
    CHECK (endOf() == doctest::Approx (9.4));
    CHECK (isLineAt (9.4));
    mouse.release();
    mouse.pause();
    CHECK (screen.describeUndo() == juce::String ("Undo Trim Clip End"));

    // Escape puts it back, and the line goes.
    phazite::test::dispatchPendingMessages();
    const auto start = juce::Point<int> (screen.xOf (4.0) + 2, screen.lower (6.0, 1).y);
    screen.addMidiClip (2, 5.4, 1.0);
    phazite::test::dispatchPendingMessages();
    mouse.press (start);
    mouse.dragTo (start.translated (6, 0));
    mouse.dragTo ({ screen.xOf (5.4) - 3, start.y });
    CHECK (startOf() == doctest::Approx (5.4));
    screen.playlist.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK (startOf() == doctest::Approx (4.0));
    mouse.release();
    mouse.pause();
    CHECK_FALSE (isLineAt (5.4));

    // A file dropped beside a clip's end starts there, also where the next of the grid's lines is nearer, as it would go to the one
    // before; further off, on that one.
    // And on a line of the grid's that an end can't be told from, a loop's a few milliseconds too long.
    screen.addMidiClip (0, 12.0, 1.8);
    screen.addMidiClip (0, 16.0, 2.006);
    phazite::test::dispatchPendingMessages();

    for (const auto& [x, expected] : { std::pair { screen.xOf (9.4) + 4, 9.4 }, std::pair { screen.xOf (14.0) - 2, 13.8 },
                                       std::pair { screen.xOf (14.5), 14.0 }, std::pair { screen.xOf (18.0) - 2, 18.0 } })
    {
        const auto file = phazite::test::writeSound (screen.temp.folder.getChildFile ("Dropped " + juce::String (x) + ".wav"), 0.5);
        const auto at = screen.playlist.getLocalPoint (screen.lanes, juce::Point<int> (x, screen.lower (0.0, 2).y));
        static_cast<juce::FileDragAndDropTarget&> (screen.playlist).filesDropped ({ file.getFullPathName() }, at.x, at.y);
        phazite::test::waitForAudioWork (screen.context);
        auto found = false;

        for (const auto track : phazite::getAllPlaylistTracks (screen.context))
            for (const auto& each : phazite::getClips (screen.context, track))
                found = found || (each.kind == phazite::ClipType::audio && std::abs (each.range.getStart().inBeats() - expected) < 1.0e-6);

        CAPTURE (expected);
        CHECK (found);
    }
}

TEST_CASE ("Clips moved together catch none of their own edges, a copy catches its original's, and what is out of view, or can't be "
           "told from the grid's line, catches nothing")
{
    PlaylistScreen screen;
    const auto recording = screen.addMidiClip (0, 4.0, 5.4); // to beat 9.4
    const auto first = screen.addMidiClip (1, 16.0, 2.3), second = screen.addMidiClip (1, 18.7, 1.0);
    phazite::test::dispatchPendingMessages();
    Mouse mouse (*screen.lanes);
    const auto startOf = [&] (phazite::ClipID clip) { return screen.get (clip).range.getStart().inBeats(); };
    const auto pressAt = [&] (juce::Point<int> place, juce::ModifierKeys mods = {})
    {
        mouse.press (place, mods);
        mouse.dragTo (place.translated (6, 0));
        return place;
    };
    const auto letGo = [&]
    {
        mouse.release();
        mouse.pause();
        phazite::test::dispatchPendingMessages();
    };

    // The second to where the first ends, 0.4 beats before it: the first goes along, so they go by the grid, back to where they were.
    screen.selection().selectOnly (first);
    screen.selection().add (second);
    auto from = pressAt (screen.lower (19.2, 1));
    mouse.dragTo (from.translated (-screen.widthOf (0.4), 0));
    CHECK (startOf (first) == doctest::Approx (16.0));
    CHECK (startOf (second) == doctest::Approx (18.7));

    // Onto the recording's end, by the clip under the pointer.
    mouse.dragTo (from.translated (screen.widthOf (9.4 - 18.7) + 3, 0));
    CHECK (startOf (first) == doctest::Approx (6.7));
    CHECK (startOf (second) == doctest::Approx (9.4));
    letGo();
    phazite::deleteClips (screen.context, { first, second }, false);
    phazite::test::dispatchPendingMessages();

    // A copy, right after what it is a copy of: at one place of the pointer one place, on the way out, when no copy is made yet, as
    // on the way back.
    from = pressAt (screen.lower (6.0, 0), juce::ModifierKeys::commandModifier);
    const auto isCopyAt = [&] (double start)
    {
        const auto starts = screen.startsOn (0);
        return starts.size() == 2 && std::abs (starts[0] - 4.0) < 1.0e-9 && std::abs (starts[1] - start) < 1.0e-9;
    };
    mouse.dragTo (from.translated (screen.widthOf (5.4) + 3, 0));
    CHECK (isCopyAt (9.4));
    mouse.dragTo (from.translated (screen.widthOf (6.0), 0));
    CHECK (isCopyAt (10.0));
    mouse.dragTo (from.translated (screen.widthOf (5.4) + 3, 0));
    CHECK (isCopyAt (9.4));
    letGo();
    CHECK (startOf (recording) == doctest::Approx (4.0));

    // The view from just after there: neither the recording's end, nor the start of its copy, which shows from further on.
    const auto late = screen.addMidiClip (2, 12.0, 8.0);
    screen.playlist.zoomTo ({ beatAt (9.5), beatAt (9.5 + screen.lanes->getWidth() / 20.0) });
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.widthOf (1.0) == 20);
    REQUIRE (screen.xOf (9.4) == -2);
    from = pressAt (screen.lower (18.0, 2));
    mouse.dragTo (from.translated (screen.widthOf (9.6 - 12.0), 0));
    CHECK (startOf (late) == doctest::Approx (10.0));
    letGo();

    // Less than half a pixel past beat 22, which it goes to.
    screen.addMidiClip (1, 20.0, 2.02);
    phazite::test::dispatchPendingMessages();
    from = pressAt (screen.lower (16.0, 2));
    mouse.dragTo (from.translated (screen.widthOf (12.0) + 2, 0));
    CHECK (startOf (late) == doctest::Approx (22.0).epsilon (1.0e-9));
    letGo();

    // Nor as little past where a clip off the grid goes by the grid's steps.
    const auto offGrid = screen.addMidiClip (0, 30.4, 4.0);
    screen.addMidiClip (1, 26.0, 5.42); // to beat 31.42
    phazite::test::dispatchPendingMessages();
    from = pressAt (screen.lower (32.0, 0));
    mouse.dragTo (from.translated (screen.widthOf (1.0) + 2, 0));
    CHECK (startOf (offGrid) == doctest::Approx (31.4).epsilon (1.0e-9));
    letGo();
}

TEST_CASE ("A clip on a row out of view catches nothing, and does once the row shows")
{
    PlaylistScreen screen;
    const auto clip = screen.addMidiClip (0, 16.0, 4.0);
    screen.addMidiClip (2, 4.0, 5.4); // to beat 9.4
    const auto drag = [&]
    {
        phazite::test::dispatchPendingMessages();
        Mouse mouse (*screen.lanes);
        const auto from = screen.lower (18.0, 0);
        mouse.press (from);
        mouse.dragTo (from.translated (6, 0));
        mouse.dragTo (from.translated (screen.widthOf (9.4 - 16.0) + 3, 0));
        const auto start = screen.get (clip).range.getStart().inBeats();
        screen.playlist.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        mouse.release();
        mouse.pause();
        return start;
    };

    // As tall as shows the first two rows, less a few pixels.
    const auto around = screen.window.getHeight() - screen.lanes->getHeight(), rows = screen.heightOf (0) + screen.heightOf (1);
    screen.window.setSize (screen.window.getWidth(), around + rows - 4);
    REQUIRE (screen.lanes->getHeight() == rows - 4);
    CHECK (drag() == doctest::Approx (10.0));
    screen.window.setSize (screen.window.getWidth(), around + rows + screen.heightOf (2));
    CHECK (drag() == doctest::Approx (9.4));
}

TEST_CASE ("A click on a clip, or on its edge, whose pointer slips takes it to no other clip's edge, nor a copy of it")
{
    // Another clip starts 0.1 beats after its end, and another ends as far before its start.
    PlaylistScreen screen;
    const auto clip = screen.addMidiClip (1, 16.0, 4.0);
    screen.addMidiClip (0, 20.1, 2.0);
    screen.addMidiClip (2, 12.0, 3.9);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.widthOf (0.1) < 4); // nearer than any of the slips
    Mouse mouse (*screen.lanes);
    const auto middle = screen.lower (18.0, 1);
    const auto end = juce::Point<int> (screen.xOf (20.0) - 2, middle.y), start = juce::Point<int> (screen.xOf (16.0) + 2, middle.y);

    for (const auto slip : { -6, -4, 4, 6 })
        for (const auto& [place, mods] :
             { std::pair { middle, juce::ModifierKeys() }, std::pair { middle, juce::ModifierKeys (juce::ModifierKeys::commandModifier) },
               std::pair { start, juce::ModifierKeys() }, std::pair { end, juce::ModifierKeys() } })
        {
            CAPTURE (slip);
            CAPTURE (place.x - middle.x);
            CAPTURE (mods.isCommandDown());
            mouse.press (place, mods);
            mouse.dragTo (place.translated (slip, 0));
            mouse.release();
            mouse.pause();
            phazite::test::dispatchPendingMessages();
            CHECK (screen.startsOn (1).size() == 1);
            CHECK (screen.get (clip).range.getStart().inBeats() == doctest::Approx (16.0));
            CHECK (screen.get (clip).range.getEnd().inBeats() == doctest::Approx (20.0));
        }

    // Further, it is a drag.
    mouse.press (middle);
    mouse.dragTo (middle.translated (7, 0));
    CHECK (screen.get (clip).range.getEnd().inBeats() == doctest::Approx (20.1));
    mouse.release();
    mouse.pause();
}

TEST_CASE ("Audio that keeps its speed is caught by where its end would be, where the tempo falls and where it rises, wherever the drag "
           "came from")
{
    struct Change
    {
        double before, after;        // the tempos up to beat 12 and from there
        double seconds, edge, start; // how long the audio is, where another clip ends, and where the audio starts to end there
    };

    // Two seconds of 120 BPM, and what is left at 60; and at 60 all the way to the change, which the edge is at.
    for (const auto& [before, after, seconds, edge, expected] :
         { Change { 120.0, 60.0, 4.0, 14.4, 8.8 }, Change { 60.0, 120.0, 3.7, 12.0, 8.3 } })
    {
        CAPTURE (before);
        PlaylistScreen screen;
        auto& song = screen.getSong();
        const auto audio = screen.addAudioClip (1, 24.0, seconds);
        phazite::setClipFollowsTempo (screen.context, audio, false);
        phazite::setTempo (song, before);
        phazite::addTempoChange (song, beatAt (12.0), after);
        phazite::moveClip (screen.context, audio, beatAt (8.0), screen.tracks[1]);
        screen.addMidiClip (0, edge - 4.4, 4.4);
        phazite::test::dispatchPendingMessages();
        REQUIRE (phazite::getClipEndFrom (screen.context, audio, beatAt (expected)).has_value());
        CHECK (phazite::getClipEndFrom (screen.context, audio, beatAt (expected))->inBeats() == doctest::Approx (edge));

        // Dragged on from beat 8 a pixel at a time and back, each place of the pointer puts it at one place, whichever way it came.
        Mouse mouse (*screen.lanes);
        const auto from = screen.lower (10.0, 1);
        const auto startNow = [&] { return screen.get (audio).range.getStart().inBeats(); };
        std::vector<double> starts;
        mouse.press (from);
        mouse.dragTo (from.translated (-6, 0));

        for (int pixels = 0; pixels <= screen.widthOf (1.0); ++pixels)
        {
            mouse.dragTo (from.translated (pixels, 0));
            starts.push_back (startNow());
        }

        for (int pixels = screen.widthOf (1.0); pixels >= 0; --pixels)
        {
            CAPTURE (pixels);
            mouse.dragTo (from.translated (pixels, 0));
            CHECK (startNow() == doctest::Approx (starts[(size_t) pixels]));
        }

        CHECK (starts.front() == doctest::Approx (8.0));
        CHECK (starts[(size_t) screen.widthOf (expected - 8.0)] == doctest::Approx (expected));
        CHECK (starts.back() == doctest::Approx (9.0));
        mouse.release();
        mouse.pause();
    }
}
