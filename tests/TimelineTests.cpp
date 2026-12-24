// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestHelpers.h"
#include "model/arrangement/internal/Grid.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/project/internal/Project.h"

namespace
{
using phazite::BeatPosition;
using phazite::GridLineType;

BeatPosition at (double beat)
{
    return BeatPosition::fromBeats (beat);
}

struct Line
{
    double beat;
    GridLineType type;
};

std::vector<Line> getGridLines (const phazite::Bars& bars, int level, phazite::BeatRange range, bool triplets = false)
{
    std::vector<Line> lines;
    phazite::forEachGridLine (bars, { level, triplets }, range,
                              [&lines] (BeatPosition beat, GridLineType type) { lines.push_back ({ beat.inBeats(), type }); });
    return lines;
}

void checkLines (const std::vector<Line>& lines, std::initializer_list<Line> expected)
{
    REQUIRE (lines.size() == expected.size());

    for (size_t i = 0; i < lines.size(); ++i)
    {
        CAPTURE (i);
        CHECK (lines[i].beat == doctest::Approx (std::data (expected)[i].beat));
        CHECK (lines[i].type == std::data (expected)[i].type);
    }
}
} // namespace

TEST_CASE ("The song's bars follow its time signatures, each change starting a bar")
{
    // 4/4 throughout, before the song's start too.
    const phazite::Bars plain;
    CHECK (plain.getBarAt (at (7.9)) == 1);
    CHECK (plain.getBarAt (at (8.0)) == 2);
    CHECK (plain.getBarAt (at (-1.0)) == -1);
    CHECK (plain.getBarStart (3).inBeats() == doctest::Approx (12.0));
    CHECK (plain.getBarsAt (at (10.0)) == doctest::Approx (2.5));

    // Two bars of 4/4, then 3/4 from beat 8; and 6/8 from beat 13, a beat into the second bar of 3/4, which ends there: its
    // bars three quarter notes, its beats eighths.
    const phazite::Bars changing ({ { at (0.0), { 4, 4 } }, { at (8.0), { 3, 4 } }, { at (13.0), { 6, 8 } } });
    CHECK (changing.getBarStart (2).inBeats() == doctest::Approx (8.0));
    CHECK (changing.getBarStart (3).inBeats() == doctest::Approx (11.0));
    CHECK (changing.getBarStart (4).inBeats() == doctest::Approx (13.0));
    CHECK (changing.getBarStart (5).inBeats() == doctest::Approx (16.0));
    CHECK (changing.getBarStart (6).inBeats() == doctest::Approx (19.0));
    CHECK (changing.getBarAt (at (10.9)) == 2);
    CHECK (changing.getBarAt (at (12.5)) == 3);
    CHECK (changing.getBarAt (at (13.0)) == 4);
    CHECK (changing.getBarAt (at (16.0)) == 5);
    CHECK (changing.getBarLength (at (6.0)).inBeats() == doctest::Approx (4.0));
    CHECK (changing.getBarLength (at (9.0)).inBeats() == doctest::Approx (3.0));
    CHECK (changing.getBeatLength (at (9.0)).inBeats() == doctest::Approx (1.0));
    CHECK (changing.getBarLength (at (20.0)).inBeats() == doctest::Approx (3.0));
    CHECK (changing.getBeatLength (at (20.0)).inBeats() == doctest::Approx (0.5));
    CHECK (changing.getBarsAt (at (17.5)) == doctest::Approx (5.5));

    for (int bar = -2; bar < 8; ++bar)
        CHECK (changing.getBarAt (changing.getBarStart (bar)) == bar);
}

TEST_CASE ("The adaptive grid follows the zoom, and the settings change its size")
{
    const phazite::Bars bars; // 4/4
    const auto levelAt = [&bars] (const phazite::GridSettings& grid, double pixelsPerBeat)
    { return phazite::getGridStep (grid, bars, at (0.0), pixelsPerBeat, 20.0).level; };

    // Lines at least 20 pixels apart.
    phazite::GridSettings grid;
    CHECK (levelAt (grid, 24.0) == 9); // beats, 24 pixels apart
    CHECK (levelAt (grid, 96.0) == 7); // quarter beats
    CHECK (levelAt (grid, 4.0) == 11); // a bar is 16 pixels, so every 2 bars

    grid.makeFiner();
    CHECK (levelAt (grid, 24.0) == 8); // half beats
    grid.makeCoarser();
    grid.makeCoarser();
    CHECK (levelAt (grid, 24.0) == 10); // bars

    for (int i = 0; i < 10; ++i)
        grid.makeFiner();

    CHECK (grid.adaptiveOffset == -phazite::GridSettings::maxAdaptiveOffset);

    // A fixed grid is the same size at any zoom.
    grid.adaptive = false;
    grid.fixedLevel = 7;
    CHECK (levelAt (grid, 4.0) == 7);
    CHECK (levelAt (grid, 500.0) == 7);

    for (int i = 0; i < 20; ++i)
        grid.makeCoarser();

    CHECK (grid.fixedLevel == phazite::GridSettings::maxFixedLevel);

    // Zoomed all the way out, a line every 1,024 bars at most.
    CHECK (phazite::getAdaptiveGridStep (bars, at (0.0), 1.0e-6, false, 20.0).level == phazite::GridSettings::maxLevel);
    CHECK (phazite::getStepInBeats ({ phazite::GridSettings::maxLevel }, bars, at (0.0)) == doctest::Approx (4096.0));
}

TEST_CASE ("The grid's sizes: parts of a beat, straight or in triplets, a beat, a bar and bars")
{
    const phazite::Bars bars ({ { at (0.0), { 3, 4 } } });
    const auto sizeOf = [&bars] (int level, bool triplets = false)
    { return phazite::getStepInBeats ({ level, triplets }, bars, at (0.0)); };

    CHECK (sizeOf (3) == doctest::Approx (1.0 / 64.0));
    CHECK (sizeOf (7) == doctest::Approx (0.25));
    CHECK (sizeOf (8) == doctest::Approx (0.5));
    CHECK (sizeOf (5, true) == doctest::Approx (1.0 / 24.0));
    CHECK (sizeOf (8, true) == doctest::Approx (1.0 / 3.0));
    CHECK (sizeOf (9, true) == doctest::Approx (1.0)); // triplets only divide beats
    CHECK (sizeOf (10) == doctest::Approx (3.0));
    CHECK (sizeOf (12) == doctest::Approx (12.0));

    CHECK (phazite::describeGridStep ({ 7 }) == juce::String ("1/4 beat"));
    CHECK (phazite::describeGridStep ({ 3 }) == juce::String ("1/64 beat"));
    CHECK (phazite::describeGridStep ({ 7, true }) == juce::String ("1/6 beat"));
    CHECK (phazite::describeGridStep ({ 3, true }) == juce::String ("1/96 beat"));
    CHECK (phazite::describeGridStep ({ 9 }) == juce::String ("Beat"));
    CHECK (phazite::describeGridStep ({ 10 }) == juce::String ("Bar"));
    CHECK (phazite::describeGridStep ({ 11 }) == juce::String ("2 bars"));
    CHECK (phazite::describeGridStep ({ 20 }) == juce::String ("1024 bars"));
}

TEST_CASE ("Positions snap to the nearest grid line")
{
    const phazite::Bars bars; // 4/4
    const auto snap = [&bars] (double beat, int level, bool triplets = false)
    { return phazite::snapToGrid (at (beat), { level, triplets }, bars).inBeats(); };

    CHECK (snap (1.3, 9) == doctest::Approx (1.0));
    CHECK (snap (1.6, 9) == doctest::Approx (2.0));
    CHECK (snap (1.3, 7) == doctest::Approx (1.25));
    CHECK (snap (5.9, 10) == doctest::Approx (4.0)); // bars of 4 beats
    CHECK (snap (6.1, 10) == doctest::Approx (8.0));
    CHECK (snap (0.3, 8, true) == doctest::Approx (1.0 / 3.0)); // with triplets, level 8 is a third of a beat
    CHECK (snap (21.0, 11) == doctest::Approx (24.0));          // every two bars from the song's start

    // Down: the line at or before it, the line itself where it is on one.
    CHECK (phazite::snapDownToGrid (at (1.99), { 9 }, bars).inBeats() == doctest::Approx (1.0));
    CHECK (phazite::snapDownToGrid (at (2.0), { 9 }, bars).inBeats() == doctest::Approx (2.0));

    // Parts of a beat count from their bar's start, which a change of time signature part of the way through a bar moves.
    const phazite::Bars changing ({ { at (0.0), { 4, 4 } }, { at (6.5), { 3, 4 } } });
    CHECK (phazite::snapToGrid (at (7.4), { 9 }, changing).inBeats() == doctest::Approx (7.5));
    CHECK (phazite::snapToGrid (at (7.4), { 10 }, changing).inBeats() == doctest::Approx (6.5));
}

TEST_CASE ("Grid lines are bars, beats and the steps between them")
{
    const phazite::Bars bars; // 4/4
    const auto bar = GridLineType::bar, beat = GridLineType::beat, step = GridLineType::subdivision;

    checkLines (getGridLines (bars, 9, { at (0.0), at (8.0) }),
                { { 0, bar }, { 1, beat }, { 2, beat }, { 3, beat }, { 4, bar }, { 5, beat }, { 6, beat }, { 7, beat }, { 8, bar } });
    checkLines (getGridLines (bars, 8, { at (0.0), at (2.0) }), { { 0, bar }, { 0.5, step }, { 1, beat }, { 1.5, step }, { 2, beat } });
    checkLines (getGridLines (bars, 8, { at (0.0), at (1.0) }, true),
                { { 0, bar }, { 1.0 / 3.0, step }, { 2.0 / 3.0, step }, { 1, beat } });
    checkLines (getGridLines (bars, 12, { at (0.0), at (40.0) }), { { 0, bar }, { 16, bar }, { 32, bar } }); // every 4 bars
    checkLines (getGridLines (bars, 9, { at (5.5), at (7.5) }), { { 6, beat }, { 7, beat } });

    // In 3/4 after two bars of 4/4: bars of three beats.
    const phazite::Bars changing ({ { at (0.0), { 4, 4 } }, { at (8.0), { 3, 4 } } });
    checkLines (getGridLines (changing, 10, { at (0.0), at (14.0) }), { { 0, bar }, { 4, bar }, { 8, bar }, { 11, bar }, { 14, bar } });
}

TEST_CASE ("A bar that a change of the time signature cuts short ends on a line of the grid, whatever its step")
{
    // 4/4 from beat 3.5, whose eighth bar has half a beat, up to 3/4 from beat 32.
    const phazite::Bars bars ({ { at (0.0), { 7, 8 } }, { at (3.5), { 4, 4 } }, { at (32.0), { 3, 4 } } });
    CHECK (bars.getBarStart (8) == at (31.5));

    for (const auto level : { 9, 10 }) // a beat, and a bar
    {
        CAPTURE (level);
        CHECK (phazite::snapToGrid (at (31.6), { level }, bars) == at (31.5));
        CHECK (phazite::snapToGrid (at (31.9), { level }, bars) == at (32.0)); // the nearest: not as far as a whole step
        CHECK (phazite::snapDownToGrid (at (31.9), { level }, bars) == at (31.5));
        CHECK (phazite::getNextGridLine (at (31.5), { level }, bars) == at (32.0));
        CHECK (phazite::getNextGridLine (at (31.9), { level }, bars) == at (32.0));
    }

    CHECK (phazite::getNextGridLine (at (30.5), { 9 }, bars) == at (31.5));
    CHECK (phazite::getNextGridLine (at (32.0), { 9 }, bars) == at (33.0));
    CHECK (phazite::getNextGridLine (at (32.0), { 10 }, bars) == at (35.0));

    // A hair short of a line is on it.
    CHECK (phazite::snapDownToGrid (at (32.0 - 1.0e-9), { 10 }, bars) == at (32.0));
    CHECK (phazite::getNextGridLine (at (32.0 - 1.0e-9), { 10 }, bars) == at (35.0));
}

TEST_CASE ("The grid's lines have a step of their own in each time signature, which starts with one, and count from a clip's start")
{
    const auto bar = GridLineType::bar, beat = GridLineType::beat, step = GridLineType::subdivision;
    const auto linesOf = [] (const phazite::GridLines& grid, phazite::BeatRange range)
    {
        std::vector<Line> lines;
        grid.forEach (range, [&lines] (BeatPosition place, GridLineType type) { lines.push_back ({ place.inBeats(), type }); });
        return lines;
    };

    // Adaptive, at 24 pixels a quarter note, lines at least 20 apart: beats in 4/4, and in 6/8, whose beats are 12 apart, bars.
    const phazite::Bars bars ({ { at (0.0), { 4, 4 } }, { at (6.0), { 6, 8 } } }); // bar 2 cut to two beats
    const phazite::GridLines grid (phazite::GridSettings {}, bars, {}, 24.0, 20.0);
    CHECK (grid.getStepAt (at (5.9)).level == phazite::GridSettings::beatLevel);
    CHECK (grid.getStepAt (at (6.0)).level == phazite::GridSettings::barLevel);
    CHECK (grid.getStepLengthAt (at (1.0)).inBeats() == doctest::Approx (1.0));
    CHECK (grid.getStepLengthAt (at (7.0)).inBeats() == doctest::Approx (3.0));
    checkLines (linesOf (grid, { at (3.0), at (12.0) }), { { 3, beat }, { 4, bar }, { 5, beat }, { 6, bar }, { 9, bar }, { 12, bar } });
    CHECK (grid.snap (at (5.6)) == at (6.0));
    CHECK (grid.snap (at (7.4)) == at (6.0));
    CHECK (grid.snap (at (7.6)) == at (9.0));
    CHECK (grid.snapDown (at (8.9)) == at (6.0));
    CHECK (grid.snap (at (-3.0)) == at (0.0));
    CHECK (grid.getNextLine (at (5.0)) == at (6.0));
    CHECK (grid.getNextLine (at (6.0)) == at (9.0));

    // A step later or earlier keeps the distance from the lines; before the first, as far as another would be.
    CHECK (grid.getStepFrom (at (5.25), 1).inBeats() == doctest::Approx (6.25));
    CHECK (grid.getStepFrom (at (6.25), 1).inBeats() == doctest::Approx (9.25));
    CHECK (grid.getStepFrom (at (6.25), -1).inBeats() == doctest::Approx (5.25));
    CHECK (grid.getStepFrom (at (9.0), -1).inBeats() == doctest::Approx (6.0));
    CHECK (grid.getStepFrom (at (0.25), -1).inBeats() == doctest::Approx (-0.75));

    // Every four bars, counted from the song's start; each time signature starts with a line all the same.
    const phazite::Bars long3 ({ { at (0.0), { 4, 4 } }, { at (24.0), { 3, 4 } } }); // from bar 7
    const phazite::GridLines four ({ phazite::GridSettings::barLevel + 2 }, long3);
    checkLines (linesOf (four, { at (0.0), at (44.0) }), { { 0, bar }, { 16, bar }, { 24, bar }, { 30, bar }, { 42, bar } });
    CHECK (four.snap (at (21.0)) == at (24.0));
    CHECK (four.snap (at (26.0)) == at (24.0));
    CHECK (four.getNextLine (at (24.0)) == at (30.0));
    CHECK (four.getNextLine (at (16.0)) == at (24.0));

    // From a clip that starts at beat 5, in bar 2: its bar 1 is one beat long, up to where 6/8 starts.
    const phazite::GridLines fromClip ({ phazite::GridSettings::beatLevel - 1 }, bars, at (5.0));
    CHECK (fromClip.getOrigin() == at (5.0));
    CHECK (fromClip.getBars().getBarStart (1) == at (1.0));
    checkLines (linesOf (fromClip, { at (5.0), at (7.0) }),
                { { 5, bar }, { 5.5, step }, { 6, bar }, { 6.25, step }, { 6.5, beat }, { 6.75, step }, { 7, beat } });
    CHECK (fromClip.snap (at (2.0)) == at (5.0)); // no line before it

    // Where they are drawn, no closer than they can show: each time signature's by its own.
    const auto drawn = fromClip.withSpacing (12.0, 6.0); // half beats 6 pixels apart in 4/4, 3 in 6/8
    CHECK (drawn.getStepAt (at (5.0)).level == phazite::GridSettings::beatLevel - 1);
    CHECK (drawn.getStepAt (at (6.0)).level == phazite::GridSettings::beatLevel);

    // Which line of its time signature one is.
    CHECK (fromClip.getLineNumber (at (5.5)) == 1);
    CHECK (fromClip.getLineNumber (at (6.0)) == 0);
    CHECK (fromClip.getLineNumber (at (9.25)) == 13);
}

TEST_CASE ("In 6/8 and 7/8 a bar is three and three and a half quarter notes, its beat an eighth; in 2/2 four, its beat a half")
{
    const auto bar = GridLineType::bar, beat = GridLineType::beat, step = GridLineType::subdivision;

    // 6/8: a bar line every three quarter notes, a beat's line every eighth, half a beat a sixteenth.
    const phazite::Bars sixEight ({ { at (0.0), { 6, 8 } } });
    CHECK (phazite::TimeSignature { 6, 8 }.getBarLength().inBeats() == doctest::Approx (3.0));
    CHECK (phazite::TimeSignature { 6, 8 }.getBeatLength().inBeats() == doctest::Approx (0.5));
    CHECK (phazite::TimeSignature { 7, 8 }.getBarLength().inBeats() == doctest::Approx (3.5));
    CHECK (phazite::TimeSignature { 2, 2 }.getBeatLength().inBeats() == doctest::Approx (2.0));
    CHECK (sixEight.getBarLength (at (1.0)).inBeats() == doctest::Approx (3.0));
    CHECK (sixEight.getBeatLength (at (1.0)).inBeats() == doctest::Approx (0.5));
    CHECK (sixEight.getBarStart (1).inBeats() == doctest::Approx (3.0));
    CHECK (sixEight.getBarStart (3).inBeats() == doctest::Approx (9.0));
    CHECK (sixEight.getBarAt (at (2.9)) == 0);
    CHECK (sixEight.getBarAt (at (3.0)) == 1);
    CHECK (sixEight.getBarsAt (at (4.5)) == doctest::Approx (1.5));
    checkLines (getGridLines (sixEight, 10, { at (0.0), at (9.0) }), { { 0, bar }, { 3, bar }, { 6, bar }, { 9, bar } });
    checkLines (getGridLines (sixEight, 9, { at (0.0), at (3.0) }),
                { { 0, bar }, { 0.5, beat }, { 1, beat }, { 1.5, beat }, { 2, beat }, { 2.5, beat }, { 3, bar } });
    checkLines (getGridLines (sixEight, 8, { at (0.0), at (1.0) }),
                { { 0, bar }, { 0.25, step }, { 0.5, beat }, { 0.75, step }, { 1, beat } });
    CHECK (phazite::getStepInBeats ({ 10 }, sixEight, at (0.0)) == doctest::Approx (3.0));
    CHECK (phazite::getStepInBeats ({ 9 }, sixEight, at (0.0)) == doctest::Approx (0.5));
    CHECK (phazite::getStepInBeats ({ 7 }, sixEight, at (0.0)) == doctest::Approx (0.125)); // a quarter of a beat: a 32nd
    CHECK (phazite::snapToGrid (at (1.3), { 9 }, sixEight).inBeats() == doctest::Approx (1.5));
    CHECK (phazite::snapToGrid (at (4.4), { 10 }, sixEight).inBeats() == doctest::Approx (3.0));
    CHECK (phazite::snapToGrid (at (21.0), { 11 }, sixEight).inBeats() == doctest::Approx (24.0)); // every two bars from the start

    // 7/8: seven eighths, three and a half quarter notes, a bar.
    const phazite::Bars sevenEight ({ { at (0.0), { 7, 8 } } });
    checkLines (getGridLines (sevenEight, 10, { at (0.0), at (7.0) }), { { 0, bar }, { 3.5, bar }, { 7, bar } });
    CHECK (getGridLines (sevenEight, 9, { at (0.0), at (3.4) }).size() == 7); // the bar's line and six more beats
    CHECK (sevenEight.getBarAt (at (3.4)) == 0);
    CHECK (phazite::getStepInBeats ({ 10 }, sevenEight, at (0.0)) == doctest::Approx (3.5));

    // 2/2: two half notes a bar, four quarter notes; half a beat a quarter note.
    const phazite::Bars cut ({ { at (0.0), { 2, 2 } } });
    checkLines (getGridLines (cut, 9, { at (0.0), at (8.0) }), { { 0, bar }, { 2, beat }, { 4, bar }, { 6, beat }, { 8, bar } });
    checkLines (getGridLines (cut, 8, { at (0.0), at (2.0) }), { { 0, bar }, { 1, step }, { 2, beat } });
    CHECK (phazite::getStepInBeats ({ 9 }, cut, at (0.0)) == doctest::Approx (2.0));

    // The zoom is in pixels a quarter note: at 48, 6/8's eighths are 24 pixels apart, far enough to show; at 24 they would
    // be 12, too close, and the grid is its bars, 72 apart.
    CHECK (phazite::getAdaptiveGridStep (sixEight, at (0.0), 48.0, false, 20.0).level == 9);
    CHECK (phazite::getAdaptiveGridStep (sixEight, at (0.0), 24.0, false, 20.0).level == 10);
}

TEST_CASE ("Grid settings are kept in the project")
{
    phazite::GridSettings grid;
    grid.snap = false;
    grid.adaptive = false;
    grid.adaptiveOffset = -2;
    grid.fixedLevel = 10;
    grid.triplets = true;

    auto song = phazite::createSong();
    phazite::saveGridSettings (*song, phazite::GridOwner::playlist, grid);
    CHECK (phazite::loadGridSettings (*song, phazite::GridOwner::playlist) == grid);

    // The fixed size is saved by name, not as a level.
    auto state = phazite::test::copyWholeSong (*song);
    CHECK (state[phazite::schema::gridStep].toString() == juce::String ("1 bar"));

    for (int level = phazite::GridSettings::minFixedLevel; level <= phazite::GridSettings::maxFixedLevel; ++level)
        CHECK (phazite::findFixedGridLevel (phazite::getSavedGridStep (level)) == level);

    CHECK (phazite::getSavedGridStep (3) == juce::String ("1/16 beat")); // the nearest fixed size

    // A name that isn't a size reads the default, and so does a project that has none: a file's tree, as it is read.
    state.setProperty (phazite::schema::gridStep, "1/5 beat", nullptr);
    CHECK (phazite::loadGridSettings (phazite::readSavedGrid (state)).fixedLevel == 7);
    CHECK (phazite::loadGridSettings (phazite::readSavedGrid (juce::ValueTree())) == phazite::GridSettings());
}

TEST_CASE ("Each editor keeps its own grid in the project")
{
    auto song = phazite::createSong();
    song->getHistory().clear();

    // A project that has none reads the defaults, and reading adds nothing to it.
    CHECK (phazite::loadGridSettings (*song, phazite::GridOwner::pianoRoll) == phazite::GridSettings());
    CHECK (phazite::loadGridSettings (*song, phazite::GridOwner::playlist) == phazite::GridSettings());
    CHECK_FALSE (phazite::test::copyWholeSong (*song).getChildWithName (phazite::schema::PIANOROLL).isValid());
    CHECK_FALSE (phazite::test::copyWholeSong (*song).hasProperty (phazite::schema::gridSnap));

    // The piano roll's grid goes on its own child of the song's state, and the playlist's stays as it was.
    const phazite::GridSettings pianoRollGrid { .adaptive = false, .fixedLevel = 8, .triplets = true };
    phazite::saveGridSettings (*song, phazite::GridOwner::pianoRoll, pianoRollGrid);
    CHECK (phazite::loadGridSettings (*song, phazite::GridOwner::pianoRoll) == pianoRollGrid);
    CHECK (phazite::loadGridSettings (*song, phazite::GridOwner::playlist) == phazite::GridSettings());
    CHECK (phazite::loadGridSettings (
               phazite::readSavedGrid (phazite::test::copyWholeSong (*song).getChildWithName (phazite::schema::PIANOROLL)))
           == pianoRollGrid);

    const phazite::GridSettings playlistGrid { .snap = false, .adaptiveOffset = 1 };
    phazite::saveGridSettings (*song, phazite::GridOwner::playlist, playlistGrid);
    CHECK (phazite::loadGridSettings (*song, phazite::GridOwner::playlist) == playlistGrid);
    CHECK (phazite::loadGridSettings (*song, phazite::GridOwner::pianoRoll) == pianoRollGrid);

    // View settings: no undo steps.
    CHECK_FALSE (song->getHistory().canUndo());
}
