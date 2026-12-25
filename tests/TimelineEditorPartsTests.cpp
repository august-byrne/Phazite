// SPDX-License-Identifier: AGPL-3.0-or-later
// The parts a time line editor holds, each on its own, without a window (src/ui/timeline/: EditorView.h, ZoomHistory.h,
// ToolChoice.h, TimelineGrid.h, PlayheadFollow.h, TimelineScrolls.h, and KeptSong.h with a project). What they do together in
// the editors, and the parts that hold little logic of their own (TimelineParts' shift, the overview), are tested through the
// editors (PlaylistTests.cpp, PianoRollTests.cpp, ScrollingFrameTests.cpp, EditorToolTests.cpp).
#include "EditorScreens.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "model/commands/internal/Undo.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Tempo.h"
#include "ui/timeline/EditorView.h"
#include "ui/timeline/KeptSong.h"
#include "ui/timeline/PlayheadFollow.h"
#include "ui/timeline/TimelineGrid.h"
#include "ui/timeline/TimelineScrolls.h"
#include "ui/timeline/ToolChoice.h"
#include "ui/timeline/ZoomHistory.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

using phazite::BeatDuration;
using phazite::BeatPosition;
using phazite::ui::EditorView;

namespace
{
BeatPosition at (double beats)
{
    return BeatPosition::fromBeats (beats);
}
} // namespace

TEST_CASE ("An editor's view starts on a whole step of the screen's pixels, from its origin, and no later than a view goes")
{
    // The fewest of the editor's pixels that make whole screen pixels at a display's scale.
    CHECK (EditorView::getWholeStep (1.0) == 1);
    CHECK (EditorView::getWholeStep (2.0) == 1);
    CHECK (EditorView::getWholeStep (1.5) == 2);
    CHECK (EditorView::getWholeStep (1.25) == 4);
    CHECK (EditorView::getWholeStep (1.75) == 4);
    CHECK (EditorView::getWholeStep (1.1) == 1); // no few pixels fit

    EditorView view;
    view.setPixelsPerBeat (10.0);
    CHECK (view.setStep (2));
    CHECK_FALSE (view.setStep (2));

    // On a whole step: 1.33 beats is 13.3 pixels, nearest 14, a step of two.
    view.setStart (at (1.33));
    CHECK (view.get().start.inBeats() == doctest::Approx (1.4));
    CHECK (view.getWholeStart (at (1.29)).inBeats() == doctest::Approx (1.2));

    // Not before the origin's whole step, which is the nearest to it (2.05 beats: 20.5 pixels, nearest step 20).
    view.setOrigin (at (2.05));
    CHECK (view.getEarliestStart().inBeats() == doctest::Approx (2.0));
    CHECK (view.getWholeStart (at (0.0)).inBeats() == doctest::Approx (2.0));
    CHECK (view.getWholeStart (at (1.0e9)).inBeats() <= phazite::ui::TimelineView::latestStart);

    // An origin before the song's start is its start.
    view.setOrigin (at (-4.0));
    CHECK (view.getOrigin() == BeatPosition());

    // The zoom within its limits; a range fitted across a width.
    view.fitRange (BeatDuration::fromBeats (8.0), 800);
    CHECK (view.get().pixelsPerBeat == doctest::Approx (100.0));
    view.setPixelsPerBeat (1.0e9);
    CHECK (view.get().pixelsPerBeat == doctest::Approx (phazite::ui::TimelineView::maxPixelsPerBeat));
    view.fitRange (BeatDuration::fromBeats (8.0), 0); // no room: a pixel's
    CHECK (view.get().pixelsPerBeat == doctest::Approx (phazite::ui::TimelineView::minPixelsPerBeat));

    view.reset();
    CHECK (view.get().start == BeatPosition());
    CHECK (view.get().pixelsPerBeat == doctest::Approx (phazite::ui::TimelineView::defaultPixelsPerBeat));
    CHECK (view.getStep() == 2); // the display's, which a new project doesn't change
}

TEST_CASE ("Zoom Back goes back through the zooms remembered, the latest first, the most recent sixteen")
{
    phazite::ui::ZoomHistory history;
    CHECK_FALSE (history.canGoBack());
    CHECK_FALSE (history.takeLatest().has_value());

    for (int i = 0; i < 20; ++i)
        history.remember ({ 10.0 + i, at (i) });

    for (int i = 19; i >= 4; --i)
    {
        const auto zoom = history.takeLatest();
        REQUIRE (zoom.has_value());
        CHECK (zoom->pixelsPerBeat == doctest::Approx (10.0 + i));
        CHECK (zoom->start == at (i));
    }

    CHECK_FALSE (history.canGoBack());

    history.remember ({ 5.0, at (1.0) });
    history.clear();
    CHECK_FALSE (history.canGoBack());
}

TEST_CASE ("A tool's key springs back after a hold that used the mouse, and a tool chosen during a drag waits for it to end")
{
    using phazite::ui::Tool;
    phazite::ui::ToolChoice tools;
    CHECK (tools.get() == Tool::smart);

    // Chosen for good; chosen again, nothing changes.
    CHECK (tools.choose (Tool::draw) == Tool::draw);
    CHECK_FALSE (tools.choose (Tool::draw).has_value());

    // A tap of a key keeps its tool.
    tools.keyPressed();
    CHECK (tools.choose (Tool::slice) == Tool::slice);
    CHECK_FALSE (tools.keyReleased().has_value());
    CHECK (tools.get() == Tool::slice);

    // A hold while the mouse was used springs back as the key goes up.
    tools.keyPressed();
    CHECK (tools.choose (Tool::erase) == Tool::erase);
    tools.mouseWentDown();
    CHECK_FALSE (tools.mouseWentUp().has_value());
    CHECK (tools.keyReleased() == Tool::slice);

    // Let go during a drag: back once the mouse goes up.
    CHECK (tools.choose (Tool::slice) == Tool::slice); // the editor chooses the tool sprung back to
    tools.keyPressed();
    CHECK (tools.choose (Tool::mute) == Tool::mute);
    tools.mouseWentDown();
    CHECK (tools.isMouseDown());
    CHECK_FALSE (tools.keyReleased().has_value());
    CHECK (tools.mouseWentUp() == Tool::slice);

    // Chosen while the mouse is down: what the mouse does goes on with the tool it began with, the chosen one after it.
    CHECK (tools.choose (Tool::slice) == Tool::slice);
    tools.mouseWentDown();
    CHECK_FALSE (tools.choose (Tool::paint).has_value());
    CHECK (tools.get() == Tool::slice);
    CHECK (tools.mouseWentUp() == Tool::paint);

    // Chosen during a drag and then the one in use again: nothing waits.
    tools.mouseWentDown();
    CHECK_FALSE (tools.choose (Tool::paint).has_value());
    CHECK_FALSE (tools.choose (Tool::slice).has_value());
    CHECK_FALSE (tools.mouseWentUp().has_value());
}

TEST_CASE ("The grid snaps from the view's origin, and draws its lines no closer than it can show")
{
    const phazite::SongTempoMap map; // 120 BPM in 4/4
    EditorView view;
    view.setPixelsPerBeat (40.0);
    phazite::ui::TimelineGrid grid (map, view);

    auto settings = grid.getSettings();
    settings.adaptive = false;
    settings.fixedLevel = phazite::GridSettings::beatLevel;
    grid.setSettings (settings);
    CHECK (grid.getStep().level == phazite::GridSettings::beatLevel);
    CHECK (grid.getLines().getStepLengthAt ({}).inBeats() == doctest::Approx (1.0));

    const juce::ModifierKeys none, alt (juce::ModifierKeys::altModifier);
    CHECK (grid.snap (at (1.4), none).inBeats() == doctest::Approx (1.0));
    CHECK (grid.snap (at (1.6), none).inBeats() == doctest::Approx (2.0));
    CHECK (grid.snapDown (at (1.9), none).inBeats() == doctest::Approx (1.0));
    CHECK (grid.snap (at (1.4), alt).inBeats() == doctest::Approx (1.4)); // Alt places freely
    CHECK (grid.snap (at (-3.0), none).inBeats() == doctest::Approx (0.0));

    // From the origin: a clip's start half a beat in.
    view.setOrigin (at (0.5));
    CHECK (grid.snap (at (1.4), none).inBeats() == doctest::Approx (1.5));
    CHECK (grid.snapDown (at (2.4), none).inBeats() == doctest::Approx (1.5));
    view.setOrigin ({});

    // Snapping off: free.
    settings.snap = false;
    grid.setSettings (settings);
    CHECK (grid.snap (at (1.4), none).inBeats() == doctest::Approx (1.4));

    // The lines: the grid's own while they are far enough apart, coarser where they would crowd.
    CHECK (grid.getDrawnLines().getStepAt ({}) == grid.getStep());
    settings.fixedLevel = phazite::GridSettings::minFixedLevel;
    grid.setSettings (settings);
    view.setPixelsPerBeat (1.0);
    const auto& lines = grid.getDrawnLines();
    CHECK (lines.getStepAt ({}).level > grid.getStep().level);
    CHECK (lines.getStepLengthAt ({}).inBeats() * view.get().pixelsPerBeat >= phazite::ui::TimelineGrid::minLineSpacing);
}

TEST_CASE ("Following the playhead: when a page turns, where scrolling continuously puts the view, and what pauses it")
{
    phazite::ui::PlayheadFollow follow;
    CHECK (follow.wouldFollow (true));
    CHECK_FALSE (follow.wouldFollow (false)); // stopped
    CHECK (follow.getButtonState (true) == 1);

    // A scroll while it plays pauses it; playback started again follows again.
    follow.notePlaying (true);
    follow.pause();
    CHECK_FALSE (follow.wouldFollow (true));
    CHECK (follow.getButtonState (true) == 2);
    CHECK (follow.getButtonState (false) == 1);
    follow.notePlaying (true); // still playing: still paused
    CHECK (follow.isPaused());
    follow.notePlaying (false);
    follow.notePlaying (true);
    CHECK_FALSE (follow.isPaused());
    CHECK (follow.wouldFollow (true));

    follow.pause();
    follow.setOn (false);
    CHECK_FALSE (follow.isPaused()); // on or off anew, not paused
    CHECK_FALSE (follow.wouldFollow (true));
    CHECK (follow.getButtonState (true) == 0);

    // Turning pages: nothing while the playhead is in view; a little before it once it passes the right edge or jumps back out.
    phazite::ui::TimelineView view;
    view.start = at (8.0);
    view.pixelsPerBeat = 10.0;
    CHECK_FALSE (phazite::ui::PlayheadFollow::turnPage (at (50.0), view, 500).has_value());
    const auto page = phazite::ui::PlayheadFollow::turnPage (at (58.0), view, 500); // 500 pixels in, past 496
    REQUIRE (page.has_value());
    CHECK (page->inBeats() == doctest::Approx (58.0 - 2.5)); // 5 % of the width before it
    CHECK (phazite::ui::PlayheadFollow::turnPage (at (4.0), view, 500).has_value());

    // Scrolling continuously: the playhead in the middle's column, the view by whole steps, the rest a shift left of a step.
    EditorView editorView;
    editorView.setPixelsPerBeat (10.0);
    editorView.setStep (2);
    const auto width = 501; // the middle is column 250
    const auto place = phazite::ui::PlayheadFollow::placeContinuously (at (100.33), editorView, width);
    CHECK (place.holdsPlayhead);
    CHECK (place.shift >= 0.0f);
    CHECK (place.shift < 2.0f);
    CHECK (std::fmod (place.start.inBeats() * 10.0, 2.0) == doctest::Approx (0.0).epsilon (1.0e-9));
    CHECK (place.start.inBeats() * 10.0 + place.shift + 250.0 == doctest::Approx (1003.3));

    // Near the song's start the playhead crosses to the middle first, the view at its earliest, nothing held.
    const auto early = phazite::ui::PlayheadFollow::placeContinuously (at (3.0), editorView, width);
    CHECK_FALSE (early.holdsPlayhead);
    CHECK (early.start == editorView.getEarliestStart());
    CHECK (early.shift == 0.0f);
}

TEST_CASE ("Scrolls by hand glide there over frames, the wheel and drags past an edge keep the parts of a step they scrolled")
{
    using phazite::ui::TimelineScrolls;

    // A glide nears its target by a share at each frame, the same over the same time at any rate of frames, and is there
    // once less than half a pixel is left.
    auto place = 0.0;
    auto frames = 0;

    while (const auto next = TimelineScrolls::glide (place, 1000.0, 1.0 / 60.0))
    {
        CHECK (*next > place);
        place = *next;
        REQUIRE (++frames < 100);
    }

    CHECK (frames > 3);
    CHECK (std::abs (1000.0 - place) < 50.0);
    const auto oneLongFrame = TimelineScrolls::glide (0.0, 1000.0, 2.0 / 60.0);
    auto twoFrames = *TimelineScrolls::glide (0.0, 1000.0, 1.0 / 60.0);
    twoFrames = *TimelineScrolls::glide (twoFrames, 1000.0, 1.0 / 60.0);
    REQUIRE (oneLongFrame.has_value());
    CHECK (*oneLongFrame == doctest::Approx (twoFrames));

    // A frame that came late counts as longestGlideFrame at most.
    TimelineScrolls scrolls;
    scrolls.takeFrameTime (10.0);
    CHECK (scrolls.takeFrameTime (10.01) == doctest::Approx (0.01));
    CHECK (scrolls.takeFrameTime (12.0) == doctest::Approx (TimelineScrolls::longestGlideFrame));

    // The wheel: whole steps, the rest kept for its next turn; a turn down scrolls later in the song.
    CHECK (scrolls.takeWheelPixels (-0.25, 2) == doctest::Approx (12.0));
    CHECK (scrolls.takeWheelPixels (-0.01, 2) == doctest::Approx (0.0)); // 0.48 pixels, with nothing left before
    CHECK (scrolls.takeWheelPixels (-0.04, 2) == doctest::Approx (2.0)); // and 1.92 more
    CHECK (scrolls.takeWheelPixels (1.0, 1) == doctest::Approx (-47.0)); // a notch up, 47.6 pixels with the 0.4 left

    // A drag scrolls only near or past an edge, faster further out, up to a limit.
    CHECK (TimelineScrolls::getDragScrollSpeed (500, 1000) == 0.0);
    CHECK (TimelineScrolls::getDragScrollSpeed (10, 1000) < 0.0);
    CHECK (TimelineScrolls::getDragScrollSpeed (995, 1000) > 0.0);
    CHECK (TimelineScrolls::getDragScrollSpeed (-50, 1000) < TimelineScrolls::getDragScrollSpeed (0, 1000));
    CHECK (TimelineScrolls::getDragScrollSpeed (-100000, 1000) == doctest::Approx (-3000.0));
    CHECK (TimelineScrolls::getDragScrollSpeed (30, 100) == 0.0); // a small area's margin is a quarter of it

    // Frames: waited for from the first the display gives until a tick found none since the one before; said by a test, always.
    CHECK_FALSE (scrolls.isAtFrames());
    scrolls.displayFrameCame();
    scrolls.frameShown();
    CHECK_FALSE (scrolls.tickFoundNoFrame());
    CHECK (scrolls.isAtFrames());
    CHECK (scrolls.tickFoundNoFrame());
    CHECK_FALSE (scrolls.isAtFrames());
    scrolls.setAtFrames (true);
    CHECK_FALSE (scrolls.tickFoundNoFrame());
    CHECK (scrolls.isAtFrames());

    // Where each is going, taken once.
    scrolls.aimView (at (4.0), true);
    scrolls.aimRows (30);
    scrolls.aimZoom ({ at (0.0), at (8.0) });
    CHECK (scrolls.glides());
    CHECK (scrolls.takeViewTarget() == at (4.0));
    CHECK_FALSE (scrolls.getViewTarget().has_value());
    CHECK (scrolls.takeRowsTarget() == 30);
    CHECK (scrolls.takeZoomTarget().has_value());
    CHECK_FALSE (scrolls.takeZoomTarget().has_value());

    // The time line in the scroll bar: the content and room after it, as far as the view goes by 64 beats, from the origin.
    CHECK (TimelineScrolls::getTimelineEnd (100.0, 50.0, 0.0) == doctest::Approx (256.0));
    CHECK (TimelineScrolls::getTimelineEnd (300.0, 50.0, 0.0) == doctest::Approx (364.0));
    CHECK (TimelineScrolls::getTimelineEnd (10.0, 400.0, 0.0) == doctest::Approx (448.0));
}

namespace phazite::test
{
TEST_CASE ("What an editor keeps of the song: the tempo map and the loop as told, and the content's end asked again once a change is")
{
    // The rule for what is kept by the song's version: read at or after the version told before, it holds at the version told
    // now; read before that, it is left to be read again.
    auto readAt = 5;
    ui::KeptSong::keepIfReadSince (readAt, 5, 9);
    CHECK (readAt == 9);
    readAt = 4;
    ui::KeptSong::keepIfReadSince (readAt, 5, 9);
    CHECK (readAt == 4);

    // A project and no window.
    auto song = createSong();
    ensureTracks (*song, 1);
    ProjectContext context { getEngineContext() };
    juce::Component loopShownIn;
    ui::KeptSong kept (context, loopShownIn);
    setSong (context, song.get());
    deliverChanges();

    CHECK (kept.getTempoMap().getTempoAt (BeatPosition()) == doctest::Approx (120.0));
    CHECK_FALSE (kept.getLoopShown().has_value());

    // The content's end, asked: kept until a change of the song is told, and said to have moved only when it did.
    CHECK (kept.isContentDue());
    CHECK (kept.contentAsked (16.0));
    CHECK_FALSE (kept.isContentDue());
    CHECK_FALSE (kept.contentAsked (16.0));
    CHECK (kept.getContentEnd() == doctest::Approx (16.0));
    CHECK (kept.getContentAsks() == 2);

    // The loop alone: shown as told, and no version moved, so the end asked holds.
    loopBeats (*song, { beatAt (4.0), beatAt (8.0) });
    deliverChanges();
    REQUIRE (kept.getLoopShown().has_value());
    CHECK (kept.getLoopShown()->getStart() == beatAt (4.0));
    CHECK (kept.getLoopShown()->getEnd() == beatAt (8.0));
    CHECK_FALSE (kept.getLoopSetAside().has_value());
    CHECK_FALSE (kept.isContentDue());

    // Off, the range set aside, which no version moves for either.
    toggleLoop (*song);
    deliverChanges();
    CHECK_FALSE (kept.getLoopShown().has_value());
    REQUIRE (kept.getLoopSetAside().has_value());
    CHECK (kept.getLoopSetAside()->getStart() == beatAt (4.0));
    CHECK_FALSE (kept.isContentDue());
    toggleLoop (*song);
    deliverChanges();

    // The tempo changed: the map taken as it is told, and the end due again, unless kept as asked by the rule.
    const auto told = context.getSongVersion();
    setTempo (*song, 90.0);
    deliverChanges();
    CHECK (kept.getTempoMap().getTempoAt (BeatPosition()) == doctest::Approx (90.0));
    CHECK (kept.isContentDue());
    kept.keepContentAsAsked (told, context.getSongVersion());
    CHECK_FALSE (kept.isContentDue());

    // No project: no loop.
    setSong (context, nullptr);
    deliverChanges();
    CHECK_FALSE (kept.getLoopShown().has_value());
    CHECK_FALSE (kept.getLoopSetAside().has_value());
}
} // namespace phazite::test

TEST_CASE ("A ruler says where it is at every zoom: the bars' numbers, then the beats', then the sixteenths', and the number of "
           "the bar its left edge is in kept there, pushed aside by the next")
{
    // A playlist's, as every editor's ruler is the same (TimelineRuler); in 4/4 at 120 BPM.
    phazite::test::PlaylistScreen screen;
    auto& editor = screen.playlist;
    auto* ruler = dynamic_cast<phazite::ui::TimelineRuler*> (phazite::test::findComponentWithTitle (editor, "Timeline"));
    REQUIRE (ruler != nullptr);

    // The labels painted, left to right.
    const auto paint = [ruler]
    {
        juce::Image image (juce::Image::ARGB, ruler->getWidth(), ruler->getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        ruler->paintEntireComponent (g, false);
        return ruler->getLabelsPainted();
    };

    const auto texts = [] (const std::vector<phazite::ui::TimelineRuler::Label>& labels)
    {
        juce::StringArray all;

        for (const auto& label : labels)
            all.add (label.text);

        return all;
    };

    // A beat 12 pixels wide: bars' numbers alone.
    editor.zoomTo ({ phazite::test::beatAt (0.0), phazite::test::beatAt (screen.lanes->getWidth() / 12.0) });
    auto labels = paint();
    REQUIRE_FALSE (labels.empty());
    CHECK_FALSE (texts (labels).joinIntoString (" ").contains ("."));

    // A beat 60 pixels wide: each beat by its bar and beat.
    editor.zoomTo ({ phazite::test::beatAt (0.0), phazite::test::beatAt (screen.lanes->getWidth() / 60.0) });
    labels = paint();
    CHECK (texts (labels).contains ("1.2"));
    CHECK (texts (labels).contains ("1.4"));
    CHECK (texts (labels).contains ("2"));
    CHECK_FALSE (texts (labels).contains ("1.2.2"));

    // A sixteenth 70 pixels wide: each sixteenth too.
    editor.zoomTo ({ phazite::test::beatAt (0.0), phazite::test::beatAt (screen.lanes->getWidth() / 280.0) });
    labels = paint();
    CHECK (texts (labels).contains ("1.1.2"));
    CHECK (texts (labels).contains ("1.1.3"));
    CHECK_FALSE (texts (labels).contains ("1.2"));

    // Scrolled into bar 3, its start out of view: its number at the ruler's left, before any place's label, kept there.
    const auto pinnedOf = [] (const std::vector<phazite::ui::TimelineRuler::Label>& all) -> std::optional<phazite::ui::TimelineRuler::Label>
    {
        for (const auto& label : all)
            if (label.pinned)
                return label;

        return std::nullopt;
    };

    editor.setViewStart (phazite::test::beatAt (9.3));
    labels = paint();
    auto pinned = pinnedOf (labels);
    REQUIRE (pinned.has_value());
    CHECK (pinned->text == juce::String ("3"));
    const auto keptAt = pinned->x;

    for (const auto& label : labels)
        if (! label.pinned)
            CHECK (label.x > pinned->x);

    editor.setViewStart (phazite::test::beatAt (10.1));
    pinned = pinnedOf (paint());
    REQUIRE (pinned.has_value());
    CHECK (pinned->x == doctest::Approx (keptAt));

    // Bar 4's start nearing the left edge pushes it aside, left of where bar 4's number is: 2 pixels from it, nearer than the
    // kept number's place, so that a number of any width moves (at 10 pixels Linux's narrower "3" fitted where it was kept,
    // CI 2026-12-17).
    const auto ppb = editor.getView().pixelsPerBeat;
    editor.setViewStart (phazite::test::beatAt (12.0) - phazite::BeatDuration::fromBeats (2.0 / ppb));
    labels = paint();
    pinned = pinnedOf (labels);
    REQUIRE (pinned.has_value());
    CHECK (pinned->x < keptAt);
    const auto four = std::find_if (labels.begin(), labels.end(), [] (const auto& label) { return label.text == "4"; });
    REQUIRE (four != labels.end());
    CHECK (pinned->x < four->x);

    // A bar's start in view: nothing kept.
    editor.setViewStart (phazite::test::beatAt (0.0));
    CHECK_FALSE (pinnedOf (paint()).has_value());
}

TEST_CASE ("A ruler labels a bar's beats by that bar's own beat: a time signature that changes in view changes which bars' "
           "beats have room for their labels")
{
    phazite::test::PlaylistScreen screen;
    auto& editor = screen.playlist;
    auto& song = screen.getSong();
    auto* ruler = dynamic_cast<phazite::ui::TimelineRuler*> (phazite::test::findComponentWithTitle (editor, "Timeline"));
    REQUIRE (ruler != nullptr);

    // 4/4, then a bar of 7/16 from bar 2, then 4/4 again from bar 3.
    {
        const phazite::UndoStep step (song, "Change Time Signatures");
        phazite::setTimeSignatureChanges (song, { { phazite::test::beatAt (0.0), { 4, 4 } },
                                                  { phazite::test::beatAt (4.0), { 7, 16 } },
                                                  { phazite::test::beatAt (5.75), { 4, 4 } } });
    }

    phazite::test::dispatchPendingMessages();

    const auto texts = [ruler]
    {
        juce::Image image (juce::Image::ARGB, ruler->getWidth(), ruler->getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        ruler->paintEntireComponent (g, false);
        juce::StringArray all;

        for (const auto& label : ruler->getLabelsPainted())
            all.add (label.text);

        return all;
    };

    // A quarter 60 pixels wide: a beat of 4/4 has room for its label, a beat of 7/16 (a sixteenth, 15 pixels) hasn't.
    editor.zoomTo ({ phazite::test::beatAt (0.0), phazite::test::beatAt (screen.lanes->getWidth() / 60.0) });
    auto shown = texts();
    CHECK (shown.contains ("1.2"));
    CHECK (shown.contains ("2"));
    CHECK_FALSE (shown.contains ("2.2"));
    CHECK (shown.contains ("3.2"));

    // Seen from inside the bar of 7/16, the bar of 4/4 after it still has its beats' labels.
    editor.setViewStart (phazite::test::beatAt (4.5));
    shown = texts();
    CHECK_FALSE (shown.contains ("2.2"));
    CHECK (shown.contains ("3.2"));
    CHECK (shown.contains ("3.4"));
}
