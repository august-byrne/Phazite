// SPDX-License-Identifier: AGPL-3.0-or-later
// What the editors' tools share while the mouse is down (src/ui/timeline/TimelineGesture.h): the press, which drives the drag
// it makes, and the drag's undo step.
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/timeline/TimelineGesture.h"

#include <memory>
#include <vector>

using phazite::BeatPosition;

namespace
{
// A drag that writes down what the gesture asks of it.
struct RecordedDrag : public phazite::ui::TimelineDrag
{
    RecordedDrag (std::vector<juce::String>& l, bool finds)
        : log (l),
          findsSomething (finds)
    {
    }

    bool start (const juce::MouseEvent& e) override
    {
        log.push_back ("start at " + e.getPosition().toString());
        return findsSomething;
    }

    bool move (const juce::MouseEvent& e) override
    {
        log.push_back ("move to " + e.getPosition().toString());
        return e.getPosition().x < 100; // what it drags is gone past there
    }
    void finish (const juce::MouseEvent&) override { log.push_back ("finish"); }
    void cancel() override { log.push_back ("cancel"); }

    std::optional<phazite::ui::TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return phazite::ui::TimelineEditor::ScrollDirections::sideways;
    }

    juce::String describe() const override { return "Here"; }

    std::vector<juce::String>& log;
    const bool findsSomething;
};

// A component whose presses make a drag as an editor's do, and hand the mouse's events on to the gesture: a drag that runs
// from the press, a candidate (which finds something to drag or not), or none.
struct Pad : public juce::Component
{
    enum class Press
    {
        running,
        candidate,
        candidateFindingNothing,
        none
    };

    void mouseDown (const juce::MouseEvent&) override
    {
        gesture = {};

        switch (press)
        {
            case Press::running:
                gesture.begin (std::make_unique<RecordedDrag> (log, true));
                break;
            case Press::candidate:
            case Press::candidateFindingNothing:
                gesture.propose (std::make_unique<RecordedDrag> (log, press == Press::candidate));
                break;
            case Press::none:
            default:
                break;
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! gesture.startIfFarEnough (e))
            return;

        if (gesture.getAutoScrollDirections().has_value())
            log.push_back ("scrolls");

        gesture.move (e);
        readout = gesture.describe();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (gesture.isPending())
            log.push_back ("click");
        else
            gesture.finish (e);
    }

    Press press = Press::candidate;
    phazite::ui::TimelineGesture gesture;
    std::vector<juce::String> log;
    juce::String readout;
};

using Log = std::vector<juce::String>;
} // namespace

TEST_CASE ("A press makes its drag: a candidate starts once the mouse has moved far enough, and until then the press is a click")
{
    Pad pad;
    phazite::test::TestWindow window (pad, 200, 100);
    phazite::test::Mouse mouse (pad);

    SUBCASE ("A candidate the mouse takes far enough starts there, and moves, scrolls and says where it is from then on")
    {
        mouse.press ({ 10, 10 });
        mouse.dragTo ({ 12, 10 }); // not far enough
        CHECK (pad.log.empty());
        CHECK (pad.gesture.isPending());
        CHECK (pad.gesture.describe().isEmpty());
        CHECK_FALSE (pad.gesture.getAutoScrollDirections().has_value());

        mouse.dragTo ({ 20, 10 });
        CHECK_FALSE (pad.gesture.isPending());
        CHECK (pad.readout == "Here");
        mouse.dragTo ({ 11, 10 }); // back near the press: a drag still
        mouse.release();
        CHECK (pad.log == Log { "start at 20, 10", "scrolls", "move to 20, 10", "scrolls", "move to 11, 10", "finish" });
    }

    SUBCASE ("A drag that can go no further does nothing more until the mouse goes up")
    {
        mouse.press ({ 10, 10 });
        mouse.dragTo ({ 120, 10 }); // what it drags is gone there
        CHECK (pad.readout == "");
        mouse.dragTo ({ 20, 10 });
        mouse.release();
        CHECK (pad.log == Log { "start at 120, 10", "scrolls", "move to 120, 10" });
        CHECK_FALSE (pad.gesture.isPending());
    }

    SUBCASE ("A press whose mouse never goes far enough is a click")
    {
        mouse.press ({ 10, 10 });
        mouse.dragTo ({ 12, 11 });
        mouse.release();
        CHECK (pad.log == Log { "click" });
    }

    SUBCASE ("A drag that runs from the press moves at once, and is no click")
    {
        pad.press = Pad::Press::running;
        mouse.press ({ 10, 10 });
        CHECK_FALSE (pad.gesture.isPending());
        mouse.dragTo ({ 11, 10 });
        mouse.release();
        CHECK (pad.log == Log { "scrolls", "move to 11, 10", "finish" });
    }

    SUBCASE ("A candidate that finds nothing to drag, or no candidate, does nothing once the mouse goes far enough")
    {
        pad.press = Pad::Press::candidateFindingNothing;
        mouse.press ({ 10, 10 });
        mouse.dragTo ({ 30, 10 });
        mouse.dragTo ({ 40, 10 });
        mouse.release();
        CHECK (pad.log == Log { "start at 30, 10" });
        CHECK (pad.readout.isEmpty());

        pad.log.clear();
        pad.press = Pad::Press::none;
        mouse.pause();
        mouse.press ({ 10, 10 });
        mouse.dragTo ({ 30, 10 });
        mouse.release();
        CHECK (pad.log.empty());

        mouse.pause();
        mouse.click ({ 10, 10 });
        CHECK (pad.log == Log { "click" });
    }
}

TEST_CASE ("A gesture's changes are one undo step, the first one's, however many steps it begins; Escape takes all back")
{
    auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song).front();
    const auto name = phazite::getTrackName (*song, track);
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    setSong (context, song.get());
    song->getHistory().clear();

    SUBCASE ("Kept")
    {
        {
            phazite::ui::TimelineGesture gesture;
            gesture.beginStep (context, "Add Note");
            phazite::setTrackName (*song, track, "Added");
            gesture.beginStep (context, "Move Notes"); // the drag after the click
            phazite::setTrackName (*song, track, "Moved");
        }

        CHECK (song->getHistory().getUndoName() == juce::String ("Add Note"));
        phazite::undo (*song);
        CHECK (phazite::getTrackName (*song, track) == name);
        CHECK_FALSE (song->getHistory().canUndo());
    }

    SUBCASE ("Taken back by Escape, with what was selected and what the drag changed beside the song")
    {
        Log log;
        auto& selection = context.getSongSelection();
        selection.selectOnly (track);

        phazite::ui::TimelineGesture gesture;
        gesture.selectionAtPress = phazite::ui::SelectionAtPress::take (context);
        gesture.begin (std::make_unique<RecordedDrag> (log, true));
        gesture.beginStep (context, "Add Note");
        phazite::setTrackName (*song, track, "Added");
        selection.clear();

        gesture.cancel (context);
        CHECK (phazite::getTrackName (*song, track) == name);
        CHECK_FALSE (song->getHistory().canUndo());
        CHECK_FALSE (song->getHistory().canRedo());
        CHECK (selection.getTracks() == std::vector { track });
        CHECK (log == Log { "cancel" });
    }

    SUBCASE ("A candidate that never started has nothing of its own to take back")
    {
        Log log;
        phazite::ui::TimelineGesture gesture;
        gesture.propose (std::make_unique<RecordedDrag> (log, true));
        gesture.beginStep (context, "Add Note");
        phazite::setTrackName (*song, track, "Added");

        gesture.cancel (context);
        CHECK (phazite::getTrackName (*song, track) == name);
        CHECK (log.empty());
    }

    setSong (context, nullptr);
}

TEST_CASE ("A drag does each thing once, and a gesture finds where it began after the content scrolled")
{
    phazite::ui::OncePerDrag passed;
    const phazite::NoteRef first { phazite::ClipID::fromRaw (1), phazite::NoteID::fromRaw (1) };
    const phazite::NoteRef second { phazite::ClipID::fromRaw (1), phazite::NoteID::fromRaw (2) };
    CHECK_FALSE (passed.hasDoneAny());
    CHECK (passed.doOnce (first));
    CHECK_FALSE (passed.doOnce (first));
    CHECK (passed.doOnce (second));
    CHECK (passed.doOnce (phazite::ClipID::fromRaw (1))); // a clip, not a note of it
    CHECK_FALSE (passed.doOnce (phazite::ClipID::fromRaw (1)));
    CHECK (passed.hasDoneAny());

    phazite::ui::TimelineGesture gesture;
    phazite::ui::TimelineView view;
    view.pixelsPerBeat = 10.0;
    gesture.startBeat = BeatPosition::fromBeats (2.0);
    gesture.startPosition = { 20, 100 };
    gesture.startScrollY = 30;

    // The rows scrolled 20 pixels further down since: where the mouse went down is 20 pixels higher now.
    CHECK (gesture.getStart (view, 50) == juce::Point<int> (20, 80));

    // Unless it went down in a band at the top that doesn't scroll.
    CHECK (gesture.getStart (view, 50, 120) == juce::Point<int> (20, 100));

    // The time line scrolled sideways: the beat it went down on is where it is now.
    view.start = BeatPosition::fromBeats (1.0);
    CHECK (gesture.getStart (view, 50).x == 10);
}
