// SPDX-License-Identifier: AGPL-3.0-or-later
// The audio clip editor (src/ui/audioclip/AudioClipEditor.h), driven with the mouse as the user would: it opens the
// selected audio clip on its whole audio, and zooms and scrolls in it; its edges trim the clip, its handles fade it and a
// drag slips the audio under the clip; its fields and switches change the clip's gain, pitch, direction and tempo; with
// Snap on, a drag goes onto the clip's edges, its warp markers and the hits in its audio; and every change is one undo step
// (the roadmap's step 2.6: a vocal clip trimmed, faded, turned up, pitched and stretched to the tempo; and S5.12: a hit in a
// four-minute file placed to the millisecond). And the clip editor's tab, which shows the piano roll or the audio clip
// editor as the selection asks, named for what it shows.
#include "EditorScreens.h"
#include "TestEngine.h"
#include "UiTestHelpers.h"
#include "devices/core/Clock.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Selection.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/transport/internal/Playback.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/mixer/DevicesView.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/shell/Panels.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <vector>

namespace
{
using phazite::BeatPosition;
using phazite::test::beatAt;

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

    // The audio under the clip, dragged a beat later, as the playlist's Slip tool drags it: the clip stays where it is in the
    // song and plays from a beat earlier in its audio, which starts a beat later there, under the pointer.
    mouse.pause();
    const auto audioStartX = screen.xOf (screen.get().content.getStart().inBeats());
    const auto pressX = screen.xOf (8.0), beatWidth = screen.xOf (9.0) - pressX;
    mouse.press ({ pressX, middleY });
    mouse.dragTo ({ pressX + beatWidth / 2, middleY });
    mouse.dragTo ({ pressX + beatWidth, middleY });
    mouse.release();
    CHECK (screen.get().content.getStart().inBeats() == doctest::Approx (5.0));
    CHECK (screen.get().clip.range.getStart().inBeats() == doctest::Approx (5.0));
    CHECK (screen.describeUndo() == juce::String ("Undo Slip Clip"));
    // Zoomed out as far as it goes, the view shows the whole audio as it is now: where it was on the screen.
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

TEST_CASE ("The audio clip editor opens a clip on its whole audio, and keeps the view where it was put across an edit, an Undo "
           "and a resize; another clip opens on its whole audio again")
{
    phazite::test::AudioClipScreen screen;
    auto& editor = screen.editor;
    auto& waveform = screen.waveform();

    // The audio, from beat 4 to 12, fills the width, but for a narrow margin either side for the edges' grips.
    const auto fills = [&]
    {
        const auto content = screen.get().content;
        const auto left = screen.xOf (content.getStart().inBeats()), right = screen.xOf (content.getEnd().inBeats());
        return left > 0 && left < waveform.getWidth() / 20 && right < waveform.getWidth() && right > waveform.getWidth() * 19 / 20;
    };

    CHECK (fills());

    // Zoomed in on beat 6, with the zoom command; then the clip's gain changed, undone, and the editor made wider: the view
    // stays where it was put, by beats, at its zoom.
    editor.zoomTo ({ beatAt (6.0), beatAt (7.0) });
    const auto start = editor.getView().start;
    const auto zoom = editor.getView().pixelsPerBeat;
    const auto kept = [&] { return editor.getView().start == start && juce::exactlyEqual (editor.getView().pixelsPerBeat, zoom); };
    phazite::setClipGain (screen.context, screen.clip, -6.0f);
    phazite::test::dispatchPendingMessages();
    CHECK (kept());
    phazite::undo (screen.getSong());
    phazite::test::dispatchPendingMessages();
    CHECK (kept());
    screen.window.setSize (1200, 400);
    CHECK (kept());

    // Trimmed, so that the audio after the clip shrinks: the view stays within it.
    phazite::trimClipEnd (screen.context, screen.clip, beatAt (10.0));
    phazite::test::dispatchPendingMessages();
    CHECK (kept());

    // Another clip opens on its whole audio, and the first again too.
    const auto file = phazite::test::writeSound (screen.temp.folder.getChildFile ("Other.wav"), 2.0);
    const auto other = phazite::importFiles (screen.context, { file.getFullPathName() }, screen.tracks[1], beatAt (20.0));
    REQUIRE (other.size() == 1);
    editor.showClip (other[0]);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.xOf (20.0) > 0);
    CHECK (screen.xOf (24.0) < waveform.getWidth());
    CHECK (screen.xOf (24.0) > waveform.getWidth() * 9 / 10);
    editor.showClip (screen.clip);
    phazite::test::dispatchPendingMessages();
    CHECK (fills());

    // Moved far later in the song, where the view would show none of it: all of it again.
    editor.zoomTo ({ beatAt (6.0), beatAt (7.0) });
    phazite::moveClip (screen.context, screen.clip, beatAt (80.0), screen.tracks[1]);
    phazite::test::dispatchPendingMessages();
    CHECK (fills());

    // Zoom to Fit, after a zoom in: all of it.
    editor.zoomTo ({ beatAt (82.0), beatAt (83.0) });
    REQUIRE_FALSE (fills());
    screen.registry.invoke ("view.zoomToFit");
    CHECK (fills());
}

TEST_CASE ("Ctrl and the wheel zoom the audio clip editor about the pointer, in until a sample is four pixels wide and out to all "
           "of its audio")
{
    phazite::test::AudioClipScreen screen;
    auto& editor = screen.editor;
    phazite::test::Mouse mouse (screen.waveform());
    const auto fitted = editor.getView().pixelsPerBeat;

    // Out: no further than all of the audio, as it opened.
    mouse.wheel (screen.onAudio (8.0), -0.5f, juce::ModifierKeys::commandModifier);
    CHECK (editor.getView().pixelsPerBeat == doctest::Approx (fitted));

    // In about the pointer: the beat under it stays under it.
    const auto pointer = screen.onAudio (7.3);
    const auto under = screen.beatOf (pointer.x);

    for (int notch = 0; notch < 6; ++notch)
        mouse.wheel (pointer, 0.5f, juce::ModifierKeys::commandModifier);

    CHECK (editor.getView().pixelsPerBeat > fitted * 2.0);
    CHECK (std::abs (screen.xOf (under) - pointer.x) <= 1);

    // In as far as it goes: a sample of the audio (44.1 kHz, two beats a second) four pixels wide, past the piano roll's
    // deepest zoom; and no further.
    const auto deepest = 4.0 * 44100.0 / 2.0;
    CHECK (phazite::getMostSamplesPerBeat (screen.context, screen.clip) == doctest::Approx (44100.0 / 2.0));

    for (int notch = 0; notch < 80; ++notch)
        mouse.wheel (pointer, 0.5f, juce::ModifierKeys::commandModifier);

    CHECK (editor.getView().pixelsPerBeat == doctest::Approx (deepest));
    CHECK (editor.getView().pixelsPerBeat > phazite::ui::TimelineView::maxPixelsPerBeat);
    CHECK (std::abs (screen.xOf (under) - pointer.x) <= 1);

    // The zoom commands act on it too.
    screen.registry.invoke ("view.zoomOut");
    CHECK (editor.getView().pixelsPerBeat < deepest);
    screen.registry.invoke ("view.zoomToFit");
    CHECK (editor.getView().pixelsPerBeat == doctest::Approx (fitted));
}

TEST_CASE ("The wheel scrolls the audio clip editor along time within its audio, and the overview's part in view drags it")
{
    phazite::test::AudioClipScreen screen;
    auto& editor = screen.editor;
    editor.zoomTo ({ beatAt (6.0), beatAt (8.0) });
    phazite::test::Mouse mouse (screen.waveform());

    // The wheel up or down moves it along time, as the wheel sideways does: it has no rows.
    const juce::Point<int> pointer (screen.waveform().getWidth() / 2, screen.waveform().getHeight() / 2);
    auto start = editor.getView().start;
    mouse.wheel (pointer, -0.5f);
    CHECK (editor.getView().start > start);
    start = editor.getView().start;
    mouse.scroll (pointer, 0.5f, 0.0f);
    CHECK (editor.getView().start < start);

    // As far as the audio's end, and no further, however far it is turned.
    for (int notch = 0; notch < 200; ++notch)
        mouse.wheel (pointer, -0.5f);

    const auto end = screen.get().content.getEnd();
    CHECK (editor.getView().xToBeat (screen.waveform().getWidth()) >= end);
    CHECK (editor.getView().xToBeat (screen.waveform().getWidth()) < end + phazite::BeatDuration::fromBeats (0.5));

    // The overview spans all of the audio: its part in view, dragged to its left end, shows the audio's start.
    auto* overview = phazite::test::findComponentWithTitle (editor, "Overview");
    REQUIRE (overview != nullptr);
    phazite::test::Mouse overviewMouse (*overview);
    const auto bounds = editor.getViewBounds();
    REQUIRE (bounds.has_value());
    CHECK (bounds->getStart() < screen.get().content.getStart());
    const auto middle = editor.getView().xToBeat (screen.waveform().getWidth() / 2.0);
    const auto thumbX = juce::roundToInt ((middle - bounds->getStart()).inBeats() / bounds->getLength().inBeats() * overview->getWidth());
    overviewMouse.press ({ thumbX, overview->getHeight() / 2 });
    overviewMouse.dragTo ({ thumbX - overview->getWidth() / 2, overview->getHeight() / 2 });
    overviewMouse.dragTo ({ thumbX - overview->getWidth(), overview->getHeight() / 2 });
    overviewMouse.release();
    CHECK (editor.getView().start <= screen.get().content.getStart());
    CHECK (screen.xOf (screen.get().content.getStart().inBeats()) >= 0);
}

TEST_CASE ("The audio clip editor follows the playhead while Follow is on, within its audio")
{
    phazite::test::AudioClipScreen screen;
    auto& editor = screen.editor;
    editor.zoomTo ({ beatAt (4.0), beatAt (6.0) });
    editor.setFollowingPlayback (true);
    phazite::playOrStop (screen.getSong());
    auto* session = phazite::findPlayingSession (screen.getSong());
    REQUIRE (session != nullptr);

    // Played on to beat 9, past the view's end: the next frame turns the page there.
    session->locate (beatAt (9.0));
    editor.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0);
    CHECK (editor.getView().start <= beatAt (9.0));
    CHECK (editor.getView().xToBeat (screen.waveform().getWidth()) > beatAt (9.0));

    // Off, it stays.
    editor.setFollowingPlayback (false);
    const auto start = editor.getView().start;
    session->locate (beatAt (11.5));
    editor.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0 + 0.1);
    CHECK (editor.getView().start == start);
    phazite::playOrStop (screen.getSong());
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
    CHECK (screen.waveform().getParentComponent()->getWidth() == screen.editor.getWidth()); // the audio's window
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
    phazite::ui::ViewArea area { { phazite::ui::Panel::editor, 0 }, { playlist, mixer, clipEditor, devices, screen.context } };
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

    // A track's, at the playhead: of either kind, and as it was for a track without any.
    clipEditor.openClipAtPlayhead (screen.b);
    CHECK (clipEditor.showsAudioClip());
    CHECK (audioEditor.getClip() == screen.vocal);
    clipEditor.openClipAtPlayhead (screen.a);
    CHECK_FALSE (clipEditor.showsAudioClip());
    CHECK (pianoRoll.getClips() == std::vector<phazite::ClipID> { screen.midi });
    clipEditor.openClipAtPlayhead (phazite::ensureTracks (*screen.song, 3).back());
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

namespace
{
// A sound 4 seconds long with hits off the grid's beats: at 120 BPM from beat 4, at beats 5.2, 6.6, 8.3 and 10.1.
juce::File writeOffBeatHits (const juce::File& folder)
{
    return phazite::test::writeHits (folder.getChildFile ("Hits.wav"), 4.0, { 0.6, 1.3, 2.15, 3.05 });
}

// The hit nearest a beat.
phazite::WarpMarker nearestHit (const std::vector<phazite::WarpMarker>& hits, double beat)
{
    REQUIRE_FALSE (hits.empty());
    return *std::min_element (hits.begin(), hits.end(), [beat] (const auto& a, const auto& b)
                              { return std::abs (a.beat.inBeats() - beat) < std::abs (b.beat.inBeats() - beat); });
}
} // namespace

TEST_CASE ("In the audio clip editor, with Snap on, a drag goes onto a hit, a warp marker or the clip's edge near the pointer "
           "before the grid, a line showing where; Alt frees it")
{
    phazite::test::AudioClipScreen screen (writeOffBeatHits);
    const auto hits = screen.getHits();
    const auto hit = nearestHit (hits, 8.3);
    REQUIRE (std::abs (hit.beat.inBeats() - 8.3) < 0.05);
    phazite::test::Mouse mouse (screen.waveform());
    using Handle = phazite::ui::AudioClipEditor::Handle;
    const auto middleY = screen.waveform().getHeight() / 2;
    const auto clipRange = [&screen] { return screen.get().clip.range; };

    // The clip's end, trimmed to three pixels short of the hit: onto it, the line there while the mouse is down.
    mouse.press (screen.editor.getHandleBounds (Handle::trimEnd).getCentre());
    mouse.dragTo ({ screen.xOf (10.0), middleY });
    mouse.dragTo ({ screen.xOf (hit.beat.inBeats()) - 3, middleY });
    REQUIRE (screen.editor.getSnappedBeat().has_value());
    CHECK (screen.editor.getSnappedBeat()->inBeats() == doctest::Approx (hit.beat.inBeats()));
    mouse.release();
    CHECK (clipRange().getEnd().inBeats() == doctest::Approx (hit.beat.inBeats()));
    CHECK_FALSE (screen.editor.getSnappedBeat().has_value());
    phazite::undo (screen.getSong());
    phazite::test::dispatchPendingMessages();

    // Far from any, onto the grid's beat.
    mouse.pause();
    mouse.press (screen.editor.getHandleBounds (Handle::trimEnd).getCentre());
    mouse.dragTo ({ screen.xOf (10.0), middleY });
    mouse.dragTo ({ screen.xOf (9.6), middleY });
    CHECK_FALSE (screen.editor.getSnappedBeat().has_value());
    mouse.release();
    CHECK (clipRange().getEnd().inBeats() == doctest::Approx (10.0));
    phazite::undo (screen.getSong());
    phazite::test::dispatchPendingMessages();

    // With Alt, where the pointer is, near the hit or not.
    mouse.pause();
    const auto x = screen.xOf (hit.beat.inBeats()) - 3;
    mouse.press (screen.editor.getHandleBounds (Handle::trimEnd).getCentre(), juce::ModifierKeys::altModifier);
    mouse.dragTo ({ screen.xOf (10.0), middleY });
    mouse.dragTo ({ x, middleY });
    CHECK_FALSE (screen.editor.getSnappedBeat().has_value());
    mouse.release();
    CHECK (clipRange().getEnd().inBeats() == doctest::Approx (screen.beatOf (x)).epsilon (1.0e-6));
    phazite::undo (screen.getSong());
    phazite::test::dispatchPendingMessages();

    // A fade, which goes onto no grid, onto the hit at 6.6.
    const auto early = nearestHit (hits, 6.6);
    mouse.pause();
    const auto fadeIn = screen.editor.getHandleBounds (Handle::fadeIn).getCentre();
    mouse.press (fadeIn);
    mouse.dragTo ({ screen.xOf (6.0), fadeIn.y });
    mouse.dragTo ({ screen.xOf (early.beat.inBeats()) + 4, fadeIn.y });
    mouse.release();
    const auto fadeEnd = clipRange().getStart().inBeats() + screen.get().clip.fadeIn * clipRange().getLength().inBeats();
    CHECK (fadeEnd == doctest::Approx (early.beat.inBeats()).epsilon (1.0e-6));
    CHECK (screen.describeUndo() == "Undo Fade In");

    // A hit dragged, as the marker it becomes, onto the clip's end.
    const auto last = nearestHit (hits, 10.1);
    const auto end = clipRange().getEnd().inBeats(); // which the audio's stretch moves as the hit is dragged
    mouse.pause();
    mouse.press (screen.onStrip (last.beat.inBeats()));
    mouse.dragTo (screen.onStrip (last.beat.inBeats() + 0.5));
    mouse.dragTo ({ screen.xOf (end) - 2, screen.onStrip (0.0).y });
    mouse.release();
    const auto markers = phazite::getWarpMarkers (screen.context, screen.clip);
    const auto moved =
        std::find_if (markers.begin(), markers.end(), [&] (const auto& m) { return std::abs (m.time - last.time) < 1.0e-6; });
    REQUIRE (moved != markers.end());
    CHECK (moved->beat.inBeats() == doctest::Approx (12.0));
    CHECK (screen.describeUndo() == "Undo Move Warp Marker");
}

TEST_CASE ("In the audio clip editor, the audio dragged under the clip slips with the pointer, a hit onto the clip's start near it")
{
    phazite::test::AudioClipScreen screen (writeOffBeatHits);
    const auto hits = screen.getHits();
    const auto hit = nearestHit (hits, 5.2);
    phazite::test::Mouse mouse (screen.waveform());
    const auto middleY = screen.waveform().getHeight() / 2;
    const auto contentStart = [&screen] { return screen.get().content.getStart().inBeats(); };

    // The clip trimmed to beats 5 to 11, which leaves its audio room to slip; then the audio dragged a beat to the right: it
    // goes a beat later under the clip, which stays where it is in the song.
    phazite::trimClipStart (screen.context, screen.clip, beatAt (5.0));
    phazite::trimClipEnd (screen.context, screen.clip, beatAt (11.0));
    screen.getSong().getHistory().clear();
    phazite::test::dispatchPendingMessages();
    mouse.press ({ screen.xOf (8.0), middleY });
    mouse.dragTo ({ screen.xOf (8.5), middleY });
    mouse.dragTo ({ screen.xOf (9.0), middleY });
    mouse.release();
    CHECK (contentStart() == doctest::Approx (5.0));
    CHECK (screen.get().clip.range.getStart().inBeats() == doctest::Approx (5.0));
    CHECK (screen.describeUndo() == "Undo Slip Clip");
    phazite::undo (screen.getSong());
    phazite::test::dispatchPendingMessages();

    // Left until the hit at 5.2 comes a few pixels short of the clip's start at 5: it goes onto it, the line there.
    mouse.pause();
    const auto distance = hit.beat.inBeats() - 5.0;
    mouse.press ({ screen.xOf (8.0), middleY });
    mouse.dragTo ({ screen.xOf (7.9), middleY });
    mouse.dragTo ({ screen.xOf (8.0 - distance) + 3, middleY });
    REQUIRE (screen.editor.getSnappedBeat().has_value());
    CHECK (screen.editor.getSnappedBeat()->inBeats() == doctest::Approx (5.0));
    mouse.release();
    CHECK (contentStart() == doctest::Approx (4.0 - distance).epsilon (1.0e-4));
}

TEST_CASE ("In the audio clip editor, a warp marker dragged past the view's edge scrolls the view, the marker under the pointer")
{
    phazite::test::AudioClipScreen screen;
    auto& editor = screen.editor;
    REQUIRE (phazite::addWarpMarker (screen.context, screen.clip, 1.0)); // at beat 6
    screen.getSong().getHistory().clear();
    editor.zoomTo ({ beatAt (5.0), beatAt (7.0) });
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (screen.waveform());
    const auto edge = juce::Point<int> (screen.waveform().getWidth() + 20, screen.onStrip (0.0).y);
    const auto before = editor.getView().start;

    mouse.press (screen.onStrip (6.0));
    mouse.dragTo (screen.onStrip (6.2));
    mouse.dragTo (edge);

    for (int report = 0; report < 60; ++report)
        mouse.dragTo (edge.translated (0, report % 2));

    CHECK (editor.getView().start > before);
    const auto markers = phazite::getWarpMarkers (screen.context, screen.clip);
    const auto moved = std::find_if (markers.begin(), markers.end(), [] (const auto& m) { return std::abs (m.time - 1.0) < 1.0e-6; });
    REQUIRE (moved != markers.end());
    CHECK (std::abs (moved->beat.inBeats() - screen.beatOf (edge.x)) <= 0.5); // on the grid's beat nearest the pointer
    CHECK (moved->beat.inBeats() > 7.0);
    mouse.release();
    CHECK (screen.describeUndo() == "Undo Move Warp Marker");
}

TEST_CASE ("In a four-minute file in the audio clip editor, zoomed in, a hit dragged with snapping off lands within a millisecond "
           "of where the mouse puts it, as one undo step")
{
    // The roadmap's S5.12: a hit every three quarters of a second; the one at two minutes, from beat 244 at 120 BPM.
    phazite::test::AudioClipScreen screen (
        [] (const juce::File& folder)
        {
            std::vector<double> times;

            for (auto time = 0.75; time < 240.0; time += 0.75)
                times.push_back (time);

            return phazite::test::writeHits (folder.getChildFile ("Song.wav"), 240.0, times);
        });
    const auto hit = nearestHit (screen.getHits(), 244.0);
    REQUIRE (std::abs (hit.time - 120.0) < 0.01);
    auto& editor = screen.editor;
    auto grid = editor.getGrid();
    grid.snap = false;
    editor.setGrid (grid);
    phazite::test::Mouse mouse (screen.waveform());

    // Zoomed in on it with Ctrl and the wheel, the pointer on it, until a millisecond is many pixels wide.
    for (int notch = 0; notch < 200 && editor.getView().pixelsPerBeat < 20000.0; ++notch)
        mouse.wheel ({ screen.xOf (hit.beat.inBeats()), screen.waveform().getHeight() / 2 }, 0.5f, juce::ModifierKeys::commandModifier);

    REQUIRE (editor.getView().pixelsPerBeat >= 20000.0);
    const auto from = screen.onStrip (hit.beat.inBeats());
    REQUIRE (from.x > 0);
    REQUIRE (from.x < screen.waveform().getWidth());

    // Dragged 37 pixels later.
    const auto to = from.translated (37, 0);
    const auto aimed = screen.beatOf (to.x);
    mouse.press (from);
    mouse.dragTo (from.translated (12, 0));
    mouse.dragTo (to);
    mouse.release();

    const auto markers = phazite::getWarpMarkers (screen.context, screen.clip);
    const auto moved = std::find_if (markers.begin(), markers.end(), [&] (const auto& m) { return std::abs (m.time - hit.time) < 1.0e-6; });
    REQUIRE (moved != markers.end());
    const auto secondsOff = std::abs (moved->beat.inBeats() - aimed) * 0.5; // two beats a second
    CAPTURE (secondsOff);
    CHECK (secondsOff < 0.001);
    CHECK (screen.describeUndo() == "Undo Move Warp Marker");
    phazite::undo (screen.getSong());
    CHECK (phazite::getWarpMarkers (screen.context, screen.clip).empty());
}

TEST_CASE ("In the audio clip editor, a warp marker is a target the clip's edges snap to, and a hit dragged as a marker never "
           "snaps to where a hit its drag stretches was")
{
    phazite::test::AudioClipScreen screen (writeOffBeatHits);
    const auto hits = screen.getHits();

    // Markers at 0.3 and 3.2 seconds into the audio: beats 4.6 and 10.4, the hits at 5.2, 6.6, 8.3 and 10.1 between them.
    REQUIRE (phazite::addWarpMarker (screen.context, screen.clip, 0.3));
    REQUIRE (phazite::addWarpMarker (screen.context, screen.clip, 3.2));
    screen.getSong().getHistory().clear();
    screen.editor.showClip (screen.clip);
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (screen.waveform());
    using Handle = phazite::ui::AudioClipEditor::Handle;
    const auto middleY = screen.waveform().getHeight() / 2;

    // The clip's end trimmed to a few pixels past the marker at 10.4: onto it.
    mouse.press (screen.editor.getHandleBounds (Handle::trimEnd).getCentre());
    mouse.dragTo ({ screen.xOf (11.0), middleY });
    mouse.dragTo ({ screen.xOf (10.4) + 3, middleY });
    REQUIRE (screen.editor.getSnappedBeat().has_value());
    mouse.release();
    CHECK (screen.get().clip.range.getEnd().inBeats() == doctest::Approx (10.4).epsilon (1.0e-4));
    phazite::undo (screen.getSong());
    phazite::test::dispatchPendingMessages();

    // The hit at 8.3, between the markers, dragged to a few pixels short of where the hit at 6.6 was, which the drag stretches
    // along with it: no target, so onto the grid's nearest beat.
    const auto dragged = nearestHit (hits, 8.3);
    const auto passed = nearestHit (hits, 6.6);
    mouse.pause();
    mouse.press (screen.onStrip (dragged.beat.inBeats()));
    mouse.dragTo (screen.onStrip (dragged.beat.inBeats() - 0.5));
    mouse.dragTo ({ screen.xOf (passed.beat.inBeats()) + 3, screen.onStrip (0.0).y });
    CHECK_FALSE (screen.editor.getSnappedBeat().has_value());
    mouse.release();
    const auto markers = phazite::getWarpMarkers (screen.context, screen.clip);
    const auto moved =
        std::find_if (markers.begin(), markers.end(), [&] (const auto& m) { return std::abs (m.time - dragged.time) < 1.0e-6; });
    REQUIRE (moved != markers.end());
    CHECK (moved->beat.inBeats() == doctest::Approx (7.0));
}

TEST_CASE ("A warp marker dragged in the audio clip editor says where it is and how the audio either side of it is stretched")
{
    // As a trim says where the clip's edge is (the hint bar's readout).
    phazite::test::AudioClipScreen screen;
    REQUIRE (phazite::addWarpMarker (screen.context, screen.clip, 1.0)); // at beat 6
    screen.getSong().getHistory().clear();
    screen.editor.showClip (screen.clip);
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (screen.waveform());

    // Dragged from beat 6 to 7: the second of audio before it, two beats long played straight, takes three; after it, none
    // other: straight.
    CHECK (screen.editor.getDragReadout().isEmpty());
    mouse.press (screen.onStrip (6.0));
    mouse.dragTo (screen.onStrip (6.5));
    mouse.dragTo (screen.onStrip (7.0));
    CHECK (screen.editor.getDragReadout()
           == juce::String (juce::CharPointer_UTF8 ("Warp marker at 2.4.1: \xc3\x97"
                                                    "1.50 before it, \xc3\x97"
                                                    "1.00 after it")));
    mouse.release();
    CHECK (screen.editor.getDragReadout().isEmpty());
}

TEST_CASE ("At the audio clip editor's deepest zoom, the clip's part of its audio begins in the column of the clip's start, "
           "however far before the view its trimmed audio starts")
{
    // A clip two minutes into a long sound: the audio its start trims off begins more than twenty million pixels left of the
    // view, a place a float holds only to a few pixels.
    phazite::test::AudioClipScreen screen ([] (const juce::File& folder)
                                           { return phazite::test::writeSound (folder.getChildFile ("Long.wav"), 130.0, 55.125, 0.9f); });
    auto& editor = screen.editor;
    phazite::trimClipStart (screen.context, screen.clip, beatAt (244.0));
    screen.getSong().getHistory().clear();
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            screen.window.paintEverything();
            const auto files = screen.waveforms.countFiles();
            return files.opens > 0 && files.readersAlive == 0;
        }));

    // Whether a pixel is the clip's (the track's colour, more blue than red) or the trimmed audio's (grey).
    const auto isClips = [] (juce::Colour colour) { return colour.getBlue() > colour.getRed() + 40; };
    const auto& theme = phazite::ui::getPalette (static_cast<const juce::Component&> (screen.waveform()));
    const auto background = theme.background;

    // Zoomed in as far as it goes on the clip's start, its samples read (the levels' steps drawn until then).
    editor.zoomTo ({ beatAt (244.0) - phazite::BeatDuration::fromBeats (0.003), beatAt (244.003) });
    REQUIRE (editor.getView().pixelsPerBeat > 50000.0);
    const auto reads = screen.waveforms.countFiles().sampleReads;
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            editor.createComponentSnapshot (editor.getLocalBounds(), true);
            const auto files = screen.waveforms.countFiles();
            return files.sampleReads > reads && files.sampleReadersAlive == 0;
        }));
    phazite::test::dispatchPendingMessages();
    const auto start = editor.getView().start;

    // At each of a few pixels' starts of the view, the boundary between the two in the column of the clip's start.
    for (const auto offset : { 0, 1, 2, 3 })
    {
        CAPTURE (offset);
        editor.setViewStart (start - phazite::BeatDuration::fromBeats (offset / editor.getView().pixelsPerBeat));
        const auto image = editor.createComponentSnapshot (editor.getLocalBounds(), true);
        const auto boundary = editor.getView().beatToColumn (beatAt (244.0));
        const auto audioTop = editor.getLocalPoint (&screen.waveform(), juce::Point<int>()).y;
        const auto drawn = [&] (int x) -> std::optional<juce::Colour>
        {
            // The waveform's line in a column: its pixel furthest from the background, under the fade's handle at the top.
            std::optional<juce::Colour> found;
            auto most = 25;

            for (int y = audioTop + 17; y < audioTop + screen.waveform().getHeight() - 30; ++y)
            {
                const auto c = image.getPixelAt (x, y);
                const auto away = std::abs (c.getRed() - background.getRed()) + std::abs (c.getGreen() - background.getGreen())
                                  + std::abs (c.getBlue() - background.getBlue());

                if (away > most)
                {
                    most = away;
                    found = c;
                }
            }

            return found;
        };

        // Either side of the edge's line and its grip (eight pixels wide, in the middle of the edge).
        auto checked = 0;

        for (const auto x :
             { boundary - 12, boundary - 10, boundary - 8, boundary - 6, boundary + 6, boundary + 8, boundary + 10, boundary + 12 })
        {
            CAPTURE (x - boundary);

            if (const auto colour = drawn (x))
            {
                CHECK (isClips (*colour) == (x >= boundary));
                ++checked;
            }
        }

        CHECK (checked >= 6);
    }
}
