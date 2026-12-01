// SPDX-License-Identifier: AGPL-3.0-or-later
// The time line as the editors reach it, in Phazite's beats (src/model/arrangement/TimelineModel.h), and a drag's undo
// step for the open project (src/model/commands/SongGesture.h).
#include "TestHelpers.h"
#include "model/arrangement/TimelineModel.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/commands/SongGesture.h"
#include "model/commands/internal/Undo.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/SongTempoMap.h"
#include "model/transport/internal/Playback.h"
#include "model/transport/internal/Tempo.h"

using phazite::BeatPosition;

namespace
{
BeatPosition beat (double beats)
{
    return BeatPosition::fromBeats (beats);
}
} // namespace

TEST_CASE ("The time line's bars follow the time signature, and the grid snaps in beats")
{
    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };

    // With no project open, a new song's 4/4.
    CHECK (phazite::getBarLength (context, beat (0.0)).inBeats() == doctest::Approx (4.0));
    CHECK (phazite::getBeatLength (context, beat (0.0)).inBeats() == doctest::Approx (1.0));
    CHECK (phazite::getBarStart (context, 2).inBeats() == doctest::Approx (8.0));
    CHECK (phazite::snapToGrid (context, beat (2.7), { 9, false }).inBeats() == doctest::Approx (2.7)); // nothing to snap to

    setSong (context, song.get());
    phazite::setTimeSignature (*song, { 3, 4 });
    CHECK (phazite::getBarLength (context, beat (0.0)).inBeats() == doctest::Approx (3.0));
    CHECK (phazite::getBarAt (context, beat (7.0)) == 2);
    CHECK (phazite::getBarStart (context, 2).inBeats() == doctest::Approx (6.0));

    // A beat's grid, and a bar's.
    const phazite::GridStep beatStep { 9, false }, barStep { 10, false };
    CHECK (phazite::getStepInBeats (context, beatStep, beat (0.0)) == doctest::Approx (1.0));
    CHECK (phazite::getStepInBeats (context, barStep, beat (0.0)) == doctest::Approx (3.0));
    CHECK (phazite::snapToGrid (context, beat (2.7), beatStep).inBeats() == doctest::Approx (3.0));
    CHECK (phazite::snapDownToGrid (context, beat (2.7), beatStep).inBeats() == doctest::Approx (2.0));
    CHECK (phazite::snapToGrid (context, beat (4.0), barStep).inBeats() == doctest::Approx (3.0));
    CHECK (phazite::describeGridStep (beatStep) == juce::String ("Beat"));

    // The lines in a range, in order: bars, beats and what is between them.
    std::vector<std::pair<double, phazite::GridLineType>> lines;
    phazite::forEachGridLine (context, beatStep, { beat (0.0), beat (4.0) },
                              [&lines] (BeatPosition at, phazite::GridLineType type) { lines.emplace_back (at.inBeats(), type); });
    REQUIRE (lines.size() >= 4);
    CHECK (lines[0].first == doctest::Approx (0.0));
    CHECK (lines[0].second == phazite::GridLineType::bar);
    CHECK (lines[1].second == phazite::GridLineType::beat);
    CHECK (std::is_sorted (lines.begin(), lines.end(), [] (const auto& a, const auto& b) { return a.first < b.first; }));

    // An adaptive grid is coarser when zoomed out.
    phazite::GridSettings grid;
    const auto zoomedIn = phazite::getGridStep (context, grid, beat (0.0), 200.0, 20.0);
    const auto zoomedOut = phazite::getGridStep (context, grid, beat (0.0), 2.0, 20.0);
    CHECK (zoomedOut.level > zoomedIn.level);
    grid.adaptive = false;
    grid.fixedLevel = 7;
    CHECK (phazite::getGridStep (context, grid, beat (0.0), 2.0, 20.0).level == 7);
    setSong (context, nullptr);
}

TEST_CASE ("The playhead and the loop by beats, through the project's context")
{
    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };

    CHECK (phazite::getPlayheadBeat (context).inBeats() == doctest::Approx (0.0));
    CHECK_FALSE (phazite::getLoop (context).has_value());
    phazite::loopRange (context, { beat (4.0), beat (8.0) }); // no project: nothing to loop

    setSong (context, song.get());
    phazite::movePlayhead (context, beat (6.0));
    CHECK (phazite::getPlayheadBeat (context).inBeats() == doctest::Approx (6.0));
    CHECK (phazite::getPlayStartBeat (*song).inBeats() == doctest::Approx (6.0));

    if (phazite::getLoop (context).has_value())
        phazite::toggleLoop (context); // off, to begin with

    CHECK_FALSE (phazite::getLoop (context).has_value());
    phazite::loopRange (context, { beat (4.0), beat (8.0) });
    REQUIRE (phazite::getLoop (context).has_value());
    CHECK (phazite::getLoop (context)->getStart().inBeats() == doctest::Approx (4.0));
    CHECK (phazite::getLoop (context)->getEnd().inBeats() == doctest::Approx (8.0));

    phazite::toggleLoop (context);
    CHECK_FALSE (phazite::getLoop (context).has_value());
    phazite::loopSong (context);
    CHECK (phazite::getLoop (context).has_value());
    setSong (context, nullptr);
}

TEST_CASE ("A song gesture is one undo step for the open project, and nothing without one")
{
    auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song)[0];
    const auto name = phazite::getTrackName (*song, track);
    phazite::ProjectContext context { phazite::test::getEngineContext() };

    {
        phazite::SongGesture none (context, "Nothing");
        CHECK_FALSE (none.isOpen());
    }

    setSong (context, song.get());
    song->getHistory().clear();

    {
        phazite::SongGesture gesture (context, "Rename Twice");
        CHECK (gesture.isOpen());
        phazite::setTrackName (*song, track, "Once");
        phazite::setTrackName (*song, track, "Twice");
    }

    CHECK (song->getHistory().getUndoName() == juce::String ("Rename Twice"));
    phazite::undo (*song);
    CHECK (phazite::getTrackName (*song, track) == name);

    // Rolled back, it leaves the song as it was, and nothing to redo.
    {
        phazite::SongGesture gesture (context, "Rename");
        phazite::setTrackName (*song, track, "Gone");
        gesture.rollBack();
        CHECK_FALSE (gesture.isOpen());
    }

    CHECK (phazite::getTrackName (*song, track) == name);
    setSong (context, nullptr);
}

TEST_CASE ("The song's tempo map as a value works out its bars, grid and tempos to the bit as the song does, and is equal while the "
           "song's map is")
{
    // What a view keeps and paints from (SongTempoMap.h) against the song's own bars (Tempo.h: getBars(), with GridSettings.h's
    // functions of them) and its tempo as the engine plays it (getTempoAt()), on a map of tempo changes, ramps, a bent ramp
    // and changes of the time signature.
    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());

    {
        const phazite::UndoStep step (*song, "Map");
        phazite::setTempo (*song, 96.0);
        phazite::addTempoChange (*song, beat (8.0), 140.0);
        phazite::addTempoChange (*song, beat (16.0), 70.0);
        phazite::addTempoChange (*song, beat (30.0), 120.0);
        phazite::setTempoCurve (*song, 1, phazite::tempoRamp);
        phazite::setTempoCurve (*song, 2, 0.35f);
        phazite::setTimeSignatureChanges (*song, { { beat (0.0), { 4, 4 } }, { beat (12.0), { 7, 8 } }, { beat (19.0), { 3, 4 } } });
    }

    const auto map = phazite::getSongTempoMap (context);
    const auto bars = phazite::getBars (*song);
    const phazite::GridSettings grid;

    for (int i = -8; i <= 200; ++i)
    {
        const auto at = beat (i * 0.37);
        CAPTURE (i);
        CHECK (map.getBarAt (at) == bars.getBarAt (at));
        CHECK (map.getBarLength (at) == bars.getBarLength (at));
        CHECK (map.getBeatLength (at) == bars.getBeatLength (at));
        CHECK (juce::exactlyEqual (map.getTempoAt (at), phazite::getTempoAt (*song, at)));

        for (const auto step : { phazite::GridStep { 7, false }, phazite::GridStep { 9, true }, phazite::GridStep { 11, false } })
        {
            CHECK (juce::exactlyEqual (map.getStepInBeats (step, at), phazite::getStepInBeats (step, bars, at)));
            CHECK (map.snapToGrid (at, step) == phazite::snapToGrid (at, step, bars));
            CHECK (map.snapDownToGrid (at, step) == phazite::snapDownToGrid (at, step, bars));
        }

        CHECK (map.getAdaptiveGridStep (at, 13.0, false, 20.0) == phazite::getAdaptiveGridStep (bars, at, 13.0, false, 20.0));
        CHECK (map.getGridStep (grid, at, 31.0, 20.0) == phazite::getGridStep (grid, bars, at, 31.0, 20.0));
    }

    for (int bar = -3; bar < 30; ++bar)
        CHECK (map.getBarStart (bar) == bars.getBarStart (bar));

    std::vector<std::pair<BeatPosition, phazite::GridLineType>> fromMap, fromBars;
    map.forEachGridLine ({ 8, false }, { beat (0.0), beat (40.0) },
                         [&fromMap] (BeatPosition at, phazite::GridLineType type) { fromMap.emplace_back (at, type); });
    phazite::forEachGridLine (bars, { 8, false }, { beat (0.0), beat (40.0) },
                              [&fromBars] (BeatPosition at, phazite::GridLineType type) { fromBars.emplace_back (at, type); });
    CHECK (fromMap == fromBars);

    // The same values over a range as at each of its beats.
    const auto values = map.getTempoValues ({ beat (6.0), beat (32.0) }, 27);
    REQUIRE (values.size() == 27);

    for (int i = 0; i < 27; ++i)
        CHECK (juce::exactlyEqual (values[(size_t) i], phazite::getTempoAt (*song, beat (6.0 + 26.0 * i / 26.0))));

    // Equal while the song's map is; not once it changes; equal again after its Undo.
    CHECK (map == phazite::getSongTempoMap (context));
    phazite::setTempo (*song, 100.0);
    CHECK_FALSE (map == phazite::getSongTempoMap (context));
    phazite::undo (*song);
    CHECK (map == phazite::getSongTempoMap (context));

    // A new song's while no project is open.
    setSong (context, nullptr);
    CHECK (juce::exactlyEqual (phazite::getSongTempoMap (context).getTempoAt (beat (3.0)), 120.0));
    CHECK (phazite::getSongTempoMap (context).getBarLength (beat (0.0)).inBeats() == doctest::Approx (4.0));
}
