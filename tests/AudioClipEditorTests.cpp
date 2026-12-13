// SPDX-License-Identifier: AGPL-3.0-or-later
// The audio clip editor (src/ui/audioclip/AudioClipEditor.h), driven with the mouse as the user would: it shows the
// selected audio clip's whole audio, and stays on it; its edges trim the clip, its handles fade it and a drag moves the
// clip along its audio; its fields and switches change the clip's gain, pitch, direction and tempo; and every change is
// one undo step (the roadmap's step 2.6: a vocal clip trimmed, faded, turned up, pitched and stretched to the tempo). And
// the clip editor's tab, which shows the piano roll or the audio clip editor as the selection asks, named for what it
// shows.
#include "UiTestHelpers.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Selection.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/mixer/DevicesView.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/shell/Panels.h"
#include "ui/theme/DesignTokens.h"

namespace
{
using phazite::BeatPosition;

// An audio clip editor in a window, in a project at 120 BPM with a MIDI clip on track A from beat 4 to 8, and a "vocal"
// on track B from beat 4 to 12: a sine 4 seconds long.
struct EditorScreen
{
    EditorScreen()
    {
        const auto tracks = phazite::ensureTracks (*song, 2);
        a = tracks[0];
        b = tracks[1];
        setSong (context, song.get());

        midi = phazite::insertMidiClip (*song, a, { BeatPosition::fromBeats (4.0), BeatPosition::fromBeats (8.0) }, nullptr);
        REQUIRE (midi.isValid());

        const auto file = phazite::test::writeSound (temp.folder.getChildFile ("Vocal.wav"), 4.0);
        const auto imported = phazite::importFiles (context, { file.getFullPathName() }, b, BeatPosition::fromBeats (4.0));
        REQUIRE (imported.size() == 1);
        vocal = imported[0];
        context.getSongSelection().clear();
        song->getHistory().clear();

        phazite::addSelectionCommands (registry, getSelection (context), getRangeSelection (context), &context);
        phazite::ui::addTimelineCommands (registry, [this] { return &editor; });
        phazite::test::dispatchPendingMessages();
    }

    ~EditorScreen() { setSong (context, nullptr); }

    phazite::AudioClipInfo get() const
    {
        const auto info = phazite::getAudioClip (context, vocal);
        REQUIRE (info.has_value());
        return *info;
    }

    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    juce::Component& waveform() { return editor.getWaveformComponent(); }

    // Where a beat is across the waveform.
    int xOf (double beat) { return juce::roundToInt (editor.getView().beatToX (BeatPosition::fromBeats (beat))); }

    // One of its settings, in its tool row, which its area's tab row shows in the app: here in a window of its own.
    juce::Component& find (const juce::String& title)
    {
        auto* found = phazite::test::findComponentWithTitle (editor.getToolRow(), title);
        REQUIRE (found != nullptr);
        return *found;
    }

    // What it says of the clip's file, at the audio's foot; nothing while it says nothing.
    juce::String getFileText()
    {
        auto* label = dynamic_cast<juce::Label*> (phazite::test::findComponentWithTitle (editor, "Audio file"));
        REQUIRE (label != nullptr);
        return label->isVisible() ? label->getText() : juce::String();
    }

    phazite::test::TemporaryFolder temp;
    phazite::Song::Ptr song = phazite::createSong(); // 120 BPM, 4/4
    phazite::TrackID a, b;
    phazite::ClipID midi, vocal;
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::AudioClipEditor editor { commands, context };
    phazite::test::TestWindow window { editor, 1000, 400 };
    phazite::test::TestWindow toolsWindow { editor.getToolRow(), 700, 32 }; // wide enough for every setting
};
} // namespace

TEST_CASE ("The audio clip editor paints its clip in its track's colour as the song has it, after a change and after its Undo")
{
    // Its paint reads the colour it keeps (AudioClipEditor::trackColour), which hearing of the song's changes reads again.
    EditorScreen screen;

    // The hits in its audio first, which are found in the background and drawn along its top.
    REQUIRE (
        phazite::test::dispatchMessagesUntil ([&screen] { return phazite::getTransients (screen.context, screen.vocal).has_value(); }));
    screen.editor.showClip (screen.vocal);
    const auto paint = [&screen]
    {
        auto& waveform = screen.waveform();
        return waveform.createComponentSnapshot (waveform.getLocalBounds(), true);
    };

    const auto differing = [] (const juce::Image& a, const juce::Image& b)
    {
        auto count = 0;

        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                count += a.getPixelAt (x, y) != b.getPixelAt (x, y) ? 1 : 0;

        return count;
    };

    const auto before = paint();
    phazite::setTrackColours (screen.context, { screen.b }, phazite::TrackColourKey::bluishGreen);
    phazite::test::dispatchPendingMessages();
    CHECK (differing (before, paint()) > 0);
    phazite::undo (*screen.song);
    phazite::test::dispatchPendingMessages();
    CHECK (differing (before, paint()) == 0);
}

TEST_CASE ("The audio clip editor shows the selected audio clip, in the song's bars")
{
    EditorScreen screen;
    auto& selection = screen.context.getSongSelection();
    CHECK_FALSE (screen.editor.getClip().isValid());
    CHECK_FALSE (screen.find ("Gain").isEnabled());

    // A track that holds audio shows its clip at the playhead, or the nearest one.
    selection.add (screen.b);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.editor.getClip() == screen.vocal);

    // Selecting a clip in the playlist shows it, with all of it in view.
    screen.editor.showClip ({});
    CHECK_FALSE (screen.editor.getClip().isValid());
    selection.selectOnly (screen.vocal);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.editor.getClip() == screen.vocal);
    CHECK (screen.xOf (4.0) > 0);
    CHECK (screen.xOf (12.0) < screen.waveform().getWidth());

    // Its controls show how it plays, and its text what it plays.
    CHECK (screen.getFileText().contains ("Vocal.wav"));
    CHECK (screen.find ("Gain").isEnabled());
    CHECK_FALSE (screen.find ("Clip tempo").isEnabled()); // until it follows the tempo

    // A MIDI clip selected leaves it showing (the dock shows the piano roll then).
    selection.selectOnly (screen.midi);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.editor.getClip() == screen.vocal);

    // Once the clip is gone, nothing shows.
    phazite::deleteClips (screen.context, { screen.vocal }, false);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (screen.editor.getClip().isValid());
    CHECK_FALSE (screen.find ("Gain").isEnabled());
}

TEST_CASE ("In the audio clip editor, a double-click along the top pins the audio with a warp marker, which drags, each change one "
           "undo step")
{
    // As Ableton Live's warp markers (docs/archive/recording-audit.md): the vocal from beat 4 to 12, half of it at beat 8.
    EditorScreen screen;
    screen.editor.showClip (screen.vocal);
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (screen.waveform());
    const auto stripY = phazite::ui::AudioClipTint::warpStrip / 2;
    const auto markers = [&screen] { return phazite::getWarpMarkers (screen.context, screen.vocal); };

    // A double-click at beat 8: a marker on the audio there, the clip following the tempo, nothing moved.
    mouse.doubleClick ({ screen.xOf (8.0), stripY });
    CHECK (screen.describeUndo() == "Undo Add Warp Marker");
    REQUIRE (markers().size() == 1);
    CHECK (markers()[0].beat.inBeats() == doctest::Approx (8.0).epsilon (0.01));
    CHECK (screen.get().followsTempo);
    CHECK (screen.get().clip.range.getEnd().inBeats() == doctest::Approx (12.0));

    // Dragged to beat 9: the audio from the clip's start stretches to fit, held there by a marker of its own, and the clip
    // ends a beat later, the audio after the marker as it was.
    const auto from = juce::Point<int> (screen.xOf (markers()[0].beat.inBeats()), stripY);
    mouse.press (from);
    mouse.dragTo ({ screen.xOf (8.5), stripY });
    mouse.dragTo ({ screen.xOf (9.0), stripY });
    mouse.release();
    CHECK (screen.describeUndo() == "Undo Move Warp Marker");
    REQUIRE (markers().size() == 2);
    CHECK (markers()[0].beat.inBeats() == doctest::Approx (4.0));
    CHECK (markers()[1].beat.inBeats() == doctest::Approx (9.0));
    CHECK (screen.get().clip.range.getStart().inBeats() == doctest::Approx (4.0));
    CHECK (screen.get().clip.range.getEnd().inBeats() == doctest::Approx (13.0).epsilon (0.01));

    // A double-click on it takes it away; one undo brings it back.
    mouse.doubleClick ({ screen.xOf (9.0), stripY });
    CHECK (screen.describeUndo() == "Undo Delete Warp Marker");
    CHECK (markers().size() == 1);
    phazite::undo (*screen.song);
    CHECK (markers().size() == 2);
}

TEST_CASE ("In the audio clip editor, the clip's edges trim it and its handles fade it, each drag one undo step")
{
    EditorScreen screen;
    screen.editor.showClip (screen.vocal);
    phazite::test::dispatchPendingMessages();
    auto& waveform = screen.waveform();
    phazite::test::Mouse mouse (waveform);
    using Handle = phazite::ui::AudioClipEditor::Handle;
    const auto middleY = waveform.getHeight() / 2;

    // The start's grip, dragged a beat and a bit later: on the grid.
    mouse.press (screen.editor.getHandleBounds (Handle::trimStart).getCentre());
    mouse.dragTo ({ screen.xOf (5.1), middleY });
    mouse.release();
    CHECK (screen.get().clip.range.getStart().inBeats() == doctest::Approx (5.0));
    CHECK (screen.get().content.getStart().inBeats() == doctest::Approx (4.0)); // the audio stays where it was
    CHECK (screen.describeUndo() == juce::String ("Undo Trim Clip Start"));

    // The end's, earlier.
    mouse.press (screen.editor.getHandleBounds (Handle::trimEnd).getCentre());
    mouse.dragTo ({ screen.xOf (10.9), middleY });
    mouse.release();
    CHECK (screen.get().clip.range.getEnd().inBeats() == doctest::Approx (11.0));
    CHECK (screen.describeUndo() == juce::String ("Undo Trim Clip End"));

    // Each drag was one step.
    phazite::undo (*screen.song);
    CHECK (screen.get().clip.range.getEnd().inBeats() == doctest::Approx (12.0));
    CHECK (screen.get().clip.range.getStart().inBeats() == doctest::Approx (5.0));
    phazite::redo (*screen.song);

    // The fade-in's handle, from the clip's top left corner to two beats in; a double-click on it takes the fade away.
    const auto fadeIn = screen.editor.getHandleBounds (Handle::fadeIn).getCentre();
    mouse.pause();
    mouse.press (fadeIn);
    mouse.dragTo ({ screen.xOf (7.0), fadeIn.y });
    mouse.release();
    CHECK (screen.get().clip.fadeIn == doctest::Approx (2.0 / 6.0).epsilon (0.01)); // of its six beats, to the pixel: fades aren't snapped
    CHECK (screen.describeUndo() == juce::String ("Undo Fade In"));

    mouse.pause();
    mouse.doubleClick (screen.editor.getHandleBounds (Handle::fadeIn).getCentre());
    CHECK (screen.get().clip.fadeIn == doctest::Approx (0.0));
    CHECK (screen.describeUndo() == juce::String ("Undo Remove Fade In"));

    // The fade-out's, a beat in from the end.
    const auto fadeOut = screen.editor.getHandleBounds (Handle::fadeOut).getCentre();
    mouse.pause();
    mouse.press (fadeOut);
    mouse.dragTo ({ screen.xOf (10.0), fadeOut.y });
    mouse.release();
    CHECK (screen.get().clip.fadeOut == doctest::Approx (1.0 / 6.0).epsilon (0.01));
    CHECK (screen.describeUndo() == juce::String ("Undo Fade Out"));

    // The clip, dragged a beat later along its audio: it plays from a beat later in it, and stays where it is in the song,
    // so its audio starts a beat earlier there. The audio stays where it was on the screen.
    mouse.pause();
    const auto audioStartX = screen.xOf (screen.get().content.getStart().inBeats());
    const auto pressX = screen.xOf (8.0), beatWidth = screen.xOf (9.0) - pressX;
    mouse.press ({ pressX, middleY });
    mouse.dragTo ({ pressX + beatWidth / 2, middleY });
    mouse.dragTo ({ pressX + beatWidth, middleY });
    mouse.release();
    CHECK (screen.get().content.getStart().inBeats() == doctest::Approx (3.0));
    CHECK (screen.get().clip.range.getStart().inBeats() == doctest::Approx (5.0));
    CHECK (screen.describeUndo() == juce::String ("Undo Slip Clip"));
    CHECK (std::abs (screen.xOf (screen.get().content.getStart().inBeats()) - audioStartX) <= 1);
}

TEST_CASE ("In the audio clip editor, the handle in a fade's middle bends it up or down, and a double-click straightens it")
{
    EditorScreen screen;
    screen.editor.showClip (screen.vocal);
    phazite::test::dispatchPendingMessages();
    auto& waveform = screen.waveform();
    phazite::test::Mouse mouse (waveform);
    using Handle = phazite::ui::AudioClipEditor::Handle;
    const auto height = waveform.getHeight();

    // Without a fade, there is nothing to bend; a fade in over two beats has the handle half way along it, half way up.
    CHECK (screen.editor.getHandleBounds (Handle::bendIn).isEmpty());
    phazite::fadeClipTo (screen.context, screen.vocal, true, BeatPosition::fromBeats (6.0));
    phazite::test::dispatchPendingMessages();
    const auto straight = screen.editor.getHandleBounds (Handle::bendIn).getCentre();
    REQUIRE_FALSE (screen.editor.getHandleBounds (Handle::bendIn).isEmpty());
    CHECK (std::abs (straight.x - screen.xOf (5.0)) <= 1);
    CHECK (std::abs (straight.y - height / 2) <= 1);
    CHECK (screen.editor.getHandleBounds (Handle::bendOut).isEmpty());

    // Dragged up a quarter of the height, the curve bends half way to convex, as one undo step, and its handle goes up with it.
    mouse.press (straight);
    mouse.dragTo (straight - juce::Point<int> (0, height / 8));
    mouse.dragTo (straight - juce::Point<int> (0, height / 4));
    mouse.release();
    mouse.pause();
    const auto bent = screen.get().clip.fadeInCurve;
    CHECK (bent.shape == phazite::FadeShape::curve);
    CHECK (bent.bend == doctest::Approx (0.5f).epsilon (0.03));
    CHECK (screen.describeUndo() == juce::String ("Undo Bend Fade In"));
    CHECK (screen.editor.getHandleBounds (Handle::bendIn).getCentreY() < straight.y - height / 20);
    CHECK (screen.get().clip.fadeOutCurve == phazite::linearFade); // the other fade is as it was

    // Down past straight, as far as it goes: concave.
    const auto up = screen.editor.getHandleBounds (Handle::bendIn).getCentre();
    mouse.press (up);
    mouse.dragTo (up + juce::Point<int> (0, height / 2));
    mouse.dragTo (up + juce::Point<int> (0, height));
    mouse.release();
    mouse.pause();
    CHECK (screen.get().clip.fadeInCurve == phazite::concaveFade);
    CHECK (screen.editor.getHandleBounds (Handle::bendIn).getCentreY() > straight.y + height / 20);

    // A double-click on it straightens it, as one undo step.
    mouse.doubleClick (screen.editor.getHandleBounds (Handle::bendIn).getCentre());
    CHECK (screen.get().clip.fadeInCurve == phazite::linearFade);
    CHECK (screen.describeUndo() == juce::String ("Undo Change Fade Shape"));
    phazite::undo (*screen.song);
    CHECK (screen.get().clip.fadeInCurve == phazite::concaveFade);

    // An S-curve bends by the same handle, which stays half way up: dragged down, it turns quick at both ends.
    phazite::setFadeCurve (screen.context, screen.vocal, true, phazite::sCurveFade);
    phazite::test::dispatchPendingMessages();
    const auto s = screen.editor.getHandleBounds (Handle::bendIn).getCentre();
    CHECK (std::abs (s.y - height / 2) <= 1);
    mouse.press (s);
    mouse.dragTo (s + juce::Point<int> (0, height / 2));
    mouse.dragTo (s + juce::Point<int> (0, height));
    mouse.release();
    CHECK (screen.get().clip.fadeInCurve == phazite::FadeCurve { phazite::FadeShape::sCurve, -1.0f });
}

TEST_CASE ("The audio clip editor shows the clip's whole audio and stays on it: no scrolling or zooming, wherever the clip goes")
{
    // The owner (2026-10-30): it scrolled like a playlist, so the clip could be lost in it, and selecting the clip again
    // didn't bring it back.
    EditorScreen screen;
    screen.editor.showClip (screen.vocal);
    phazite::test::dispatchPendingMessages();
    auto& waveform = screen.waveform();

    // The audio, from beat 4 to 12, fills the width, but for a narrow margin either side for the edges' grips.
    const auto fills = [&]
    {
        const auto content = screen.get().content;
        const auto left = screen.xOf (content.getStart().inBeats()), right = screen.xOf (content.getEnd().inBeats());
        return left > 0 && left < waveform.getWidth() / 20 && right < waveform.getWidth() && right > waveform.getWidth() * 19 / 20;
    };

    CHECK (fills());

    // The wheel, with or without Ctrl, and the zoom and centre commands, leave it.
    phazite::test::Mouse mouse (waveform);
    const auto start = screen.editor.getView().start;
    mouse.wheel (waveform.getLocalBounds().getCentre(), -0.5f);
    mouse.wheel (waveform.getLocalBounds().getCentre(), 0.5f, juce::ModifierKeys::commandModifier);
    screen.editor.zoom (2.0);
    screen.editor.centreOnPlayhead();
    CHECK (screen.editor.getView().start == start);
    CHECK (fills());

    // Moved later in the song, it still fills the width.
    phazite::moveClip (screen.context, screen.vocal, BeatPosition::fromBeats (40.0), screen.b);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.get().content.getStart().inBeats() == doctest::Approx (40.0));
    CHECK (fills());

    // A narrower editor too.
    screen.window.setSize (600, 400);
    CHECK (fills());
}

TEST_CASE ("In the audio clip editor, a vocal is turned up, pitched, reversed and stretched to the tempo, each change one undo step")
{
    EditorScreen screen;
    screen.editor.showClip (screen.vocal);
    phazite::test::dispatchPendingMessages();

    // Turned up: a drag up the gain field moves it half a decibel every two pixels.
    auto& gain = screen.find ("Gain");
    phazite::test::Mouse gainMouse (gain);
    const auto gainCentre = gain.getLocalBounds().getCentre();
    gainMouse.press (gainCentre);
    gainMouse.dragTo (gainCentre.translated (0, -6));
    gainMouse.dragTo (gainCentre.translated (0, -12));
    gainMouse.release();
    CHECK (screen.get().gain == doctest::Approx (3.0f));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Clip Gain"));
    phazite::undo (*screen.song); // the whole drag
    CHECK (screen.get().gain == doctest::Approx (0.0f));
    phazite::redo (*screen.song);

    // Pitched: two semitones up, then 30 cents down.
    auto& pitch = screen.find ("Pitch");
    phazite::test::Mouse pitchMouse (pitch);
    const auto pitchCentre = pitch.getLocalBounds().getCentre();
    pitchMouse.press (pitchCentre);
    pitchMouse.dragTo (pitchCentre.translated (0, -4));
    pitchMouse.release();
    CHECK (screen.get().pitch == doctest::Approx (2.0f));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Clip Pitch"));

    auto& fine = screen.find ("Fine tuning");
    phazite::test::Mouse fineMouse (fine);
    const auto fineCentre = fine.getLocalBounds().getCentre();
    fineMouse.press (fineCentre);
    fineMouse.dragTo (fineCentre.translated (0, 60));
    fineMouse.release();
    CHECK (screen.get().pitch == doctest::Approx (1.7f));
    CHECK (screen.get().clip.range.getEnd().inBeats() == doctest::Approx (12.0)); // the same length

    // Reversed, and forwards again.
    auto* reverse = dynamic_cast<juce::Button*> (&screen.find ("Reverse"));
    REQUIRE (reverse != nullptr);
    phazite::test::Mouse reverseMouse (*reverse);
    reverseMouse.click (reverse->getLocalBounds().getCentre());
    CHECK (screen.get().reversed);
    CHECK (screen.describeUndo() == juce::String ("Undo Reverse Clip"));
    reverseMouse.pause();
    reverseMouse.click (reverse->getLocalBounds().getCentre());
    CHECK_FALSE (screen.get().reversed);

    // Stretched to the tempo: it follows the song's, from the song's own, and then from the 60 BPM it was sung at, it plays
    // twice as fast.
    auto* follow = dynamic_cast<juce::Button*> (&screen.find ("Follow Tempo"));
    REQUIRE (follow != nullptr);
    phazite::test::Mouse followMouse (*follow);
    followMouse.click (follow->getLocalBounds().getCentre());
    CHECK (screen.get().followsTempo);
    CHECK (screen.describeUndo() == juce::String ("Undo Follow Tempo"));
    phazite::test::dispatchPendingMessages();

    auto& tempo = screen.find ("Clip tempo");
    CHECK (tempo.isEnabled());
    phazite::test::Mouse tempoMouse (tempo);
    const auto tempoCentre = tempo.getLocalBounds().getCentre();
    tempoMouse.press (tempoCentre);
    tempoMouse.dragTo (tempoCentre.translated (0, 60));
    tempoMouse.dragTo (tempoCentre.translated (0, 120));
    tempoMouse.release();
    CHECK (screen.get().tempo == doctest::Approx (60.0));
    CHECK (screen.get().clip.range.getStart().inBeats() == doctest::Approx (4.0));
    CHECK (screen.get().clip.range.getEnd().inBeats() == doctest::Approx (8.0));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Clip Tempo"));

    phazite::undo (*screen.song); // the whole drag
    CHECK (screen.get().tempo == doctest::Approx (120.0));
    CHECK (screen.get().clip.range.getEnd().inBeats() == doctest::Approx (12.0));
}

TEST_CASE ("In the audio clip editor, Normalize beside the gain sets it from the clip's loudest peak, as one undo step")
{
    EditorScreen screen;
    screen.editor.showClip (screen.vocal);
    phazite::test::dispatchPendingMessages();

    // In the row, at the gain's right.
    auto& gain = screen.find ("Gain");
    auto* normalize = dynamic_cast<juce::Button*> (&screen.find ("Normalize"));
    REQUIRE (normalize != nullptr);
    CHECK (normalize->isEnabled());
    CHECK (normalize->getBounds().getCentreY() == gain.getBounds().getCentreY());
    CHECK (normalize->getX() > gain.getRight());
    CHECK (normalize->getTooltip().contains ("-1 dB"));

    // The vocal peaks at a quarter of full scale (-12 dB): clicked, its gain goes up by 11 dB, which the field shows.
    phazite::test::Mouse mouse (*normalize);
    mouse.click (normalize->getLocalBounds().getCentre());
    phazite::test::waitForAudioWork (screen.context); // its peak is read in the background (known bug 123)
    const auto expected = phazite::normalizedPeak - juce::Decibels::gainToDecibels (0.25f);
    CHECK (screen.get().gain == doctest::Approx (expected).epsilon (0.001));
    CHECK (screen.describeUndo() == juce::String ("Undo Normalize Clip"));
    phazite::test::dispatchPendingMessages();
    auto* gainField = dynamic_cast<juce::Slider*> (&gain);
    REQUIRE (gainField != nullptr);
    CHECK (gainField->getValue() == doctest::Approx (expected).epsilon (0.001));

    phazite::undo (*screen.song);
    CHECK (screen.get().gain == doctest::Approx (0.0f));

    // With no clip to show, there is nothing to normalize.
    screen.editor.showClip ({});
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (normalize->isEnabled());
}

TEST_CASE ("The audio clip editor's settings are in its tool row; one that doesn't fit is in the More menu, a field to type in")
{
    // The owner, 2026-12-04: the settings down the editor's left took a quarter of the audio's width. In the row, the audio is
    // as wide as the editor.
    EditorScreen screen;
    screen.editor.showClip (screen.vocal);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.waveform().getWidth() == screen.editor.getWidth());
    auto& row = screen.editor.getToolRow();

    // Each in the row, left to right, where the row is wide enough for them all: no More button.
    auto lastRight = 0;

    for (const auto* title : { "Gain", "Normalize", "Pitch", "Fine tuning", "Reverse", "Follow Tempo", "Clip tempo" })
    {
        CAPTURE (title);
        auto& control = screen.find (title);
        CHECK (row.isInRow (control));
        CHECK (control.getX() >= lastRight);
        lastRight = control.getRight();
    }

    CHECK_FALSE (row.getMoreButton().isVisible());

    // Narrower, the fine tuning leaves first, for the More menu: its item says its value, and opens a field over the More
    // button, where a value typed is set as one typed in the field itself, one undo step.
    auto width = row.getWidth();

    while (row.isInRow (screen.find ("Fine tuning")) && width > 0)
        screen.toolsWindow.setSize (--width, 32);

    REQUIRE (width > 0);
    CHECK (row.isInRow (screen.find ("Gain")));
    CHECK (row.getMoreButton().isVisible());
    const auto item =
        juce::String ("Fine tuning: ") + dynamic_cast<juce::Slider&> (screen.find ("Fine tuning")).getTextFromValue (0.0) + "...";
    REQUIRE (phazite::test::runMenuItem (row.getMoreMenu(), { item }));
    auto* typing = phazite::test::findAll<juce::TextEditor> (screen.toolsWindow).getFirst();
    REQUIRE (typing != nullptr);
    typing->setText ("25", false);
    typing->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK (screen.get().pitch == doctest::Approx (0.25f));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Clip Pitch"));
    phazite::test::dispatchPendingMessages(); // the field goes
}

TEST_CASE ("The clip editor's tab shows the piano roll or the audio clip editor, as the selection asks, named for it")
{
    using phazite::ui::View;
    EditorScreen screen;
    phazite::ui::PianoRoll pianoRoll { screen.commands, screen.context };
    phazite::ui::AudioClipEditor audioEditor { screen.commands, screen.context };
    phazite::ui::DevicesView devices { screen.commands, screen.context };
    phazite::ui::ClipEditorView clipEditor { screen.context, pianoRoll, audioEditor };
    juce::Component playlist, mixer;
    phazite::ui::ViewArea area { { phazite::ui::Panel::editor, 0 }, { playlist, mixer, clipEditor, devices } };
    area.setViews ({ View::clipEditor, View::devices });
    clipEditor.onEditorChanged = [&area] { area.refreshTabs(); }; // as the shell does
    phazite::test::TestWindow window { area, 1000, 400 };
    auto& selection = screen.context.getSongSelection();
    CHECK (area.getTabNames()[0] == juce::String ("Piano roll"));
    CHECK (pianoRoll.isVisible());
    CHECK_FALSE (audioEditor.isVisible());

    selection.selectOnly (screen.vocal);
    phazite::test::dispatchPendingMessages();
    CHECK (clipEditor.showsAudioClip());
    CHECK (area.getTabNames()[0] == juce::String ("Audio clip"));
    CHECK (audioEditor.isVisible());
    CHECK_FALSE (pianoRoll.isVisible());
    CHECK (&clipEditor.getEditor() == &audioEditor);
    CHECK (audioEditor.getClip() == screen.vocal);

    selection.selectOnly (screen.midi);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (clipEditor.showsAudioClip());
    CHECK (area.getTabNames()[0] == juce::String ("Piano roll"));
    CHECK (pianoRoll.isVisible());
    CHECK (&clipEditor.getEditor() == &pianoRoll);

    // Opening a clip, as a double-click in the playlist does, shows it in its editor.
    selection.clear();
    phazite::test::dispatchPendingMessages();
    clipEditor.openClip (screen.vocal);
    CHECK (clipEditor.showsAudioClip());
    CHECK (audioEditor.getClip() == screen.vocal);
    clipEditor.openClip (screen.midi);
    CHECK_FALSE (clipEditor.showsAudioClip());
    CHECK (pianoRoll.getClips() == std::vector<phazite::ClipID> { screen.midi });
}

TEST_CASE ("The audio clip editor asks for its content again as its clip stops showing, for its scroll bar")
{
    // The review of the threading audit's fix, 2026-11-20: the time line asks for its content's end only as the song changes;
    // a clip no longer shown (another selected, another project) left the scroll bar at its end until the song next changed.
    EditorScreen screen;
    screen.editor.showClip (screen.vocal);
    phazite::test::dispatchPendingMessages();
    const auto asks = screen.editor.getKeptSong().getContentAsks();
    screen.editor.showClip ({});
    phazite::test::dispatchPendingMessages();
    CHECK (screen.editor.getKeptSong().getContentAsks() > asks);
}

TEST_CASE ("A field dragged in the audio clip editor reads the clip once for each step, not again as the step's change is told")
{
    // Its own edit reads the clip as it changes it, to show it in that frame; the change told after it, at the same version of
    // the song, shows nothing more.
    EditorScreen screen;
    screen.editor.showClip (screen.vocal);
    phazite::test::dispatchPendingMessages();

    auto& gain = screen.find ("Gain");
    phazite::test::Mouse mouse (gain);
    const auto centre = gain.getLocalBounds().getCentre();
    mouse.press (centre);
    std::vector<int> readsPerStep;

    for (int step = 1; step <= 4; ++step)
    {
        const auto before = screen.editor.countReads();
        mouse.dragTo (centre.translated (0, -6 * step));
        phazite::test::dispatchPendingMessages();
        readsPerStep.push_back (screen.editor.countReads() - before);
    }

    mouse.release();
    CHECK (screen.get().gain == doctest::Approx (6.0f));

    for (const auto reads : readsPerStep)
        CHECK (reads == 1);

    // A change made elsewhere is read as it is told.
    const auto before = screen.editor.countReads();
    phazite::setClipGain (screen.context, screen.vocal, 1.0f);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.editor.countReads() == before + 1);
}
