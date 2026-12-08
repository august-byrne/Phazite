// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Grid.h"
#include "model/base/Numbers.h"
#include "model/base/internal/SongOwnValue.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

#include <PhaziteText/units.h>

namespace phazite
{
namespace units = ::phazite::text::units;

namespace
{
    constexpr auto beatLevel = GridSettings::beatLevel, barLevel = GridSettings::barLevel;
    constexpr double tiny = 1.0e-6; // in beats, for rounding errors

    // The fixed grid sizes by the names projects save them by (never shown: describeGridStep()), from level 5
    // (GridSettings::minFixedLevel) to 13.
    constexpr const char* fixedGridStepIDs[] = { "1/16 beat", "1/8 beat", "1/4 beat", "1/2 beat", "1 beat",
                                                 "1 bar",     "2 bars",   "4 bars",   "8 bars" };
    static_assert (std::size (fixedGridStepIDs) == (size_t) (GridSettings::maxFixedLevel - GridSettings::minFixedLevel + 1));

    int clampLevel (int level)
    {
        return std::clamp (level, GridSettings::minLevel, GridSettings::maxLevel);
    }

    // A level finer than a beat (the time signature's: an eighth in 6/8), as a part of one: halved at each level down, and in
    // triplets two thirds of that.
    double getPartOfBeat (int level, bool triplets)
    {
        const auto straight = std::ldexp (1.0, level - beatLevel);
        return triplets ? straight * 2.0 / 3.0 : straight;
    }

    // A level of a bar or coarser, as a number of bars: doubled at each level up.
    int getBarsPerStep (int level)
    {
        return 1 << std::max (0, level - barLevel);
    }

    // A position moved onto the grid by a rounding of how many steps it is from where they count.
    template <typename Rounding>
    BeatPosition moveOntoGrid (BeatPosition beat, GridStep step, const Bars& bars, Rounding rounding)
    {
        const auto level = clampLevel (step.level);

        if (level >= barLevel)
        {
            // Steps counted within the bars a time line has, before they are multiplied back into bars, which would overflow.
            const auto barsPerStep = getBarsPerStep (level);
            const auto maxSteps = Bars::maxBars / barsPerStep;
            return bars.getBarStart (barsPerStep
                                     * juce::jlimit (-maxSteps, maxSteps, toWhole<int> (rounding (bars.getBarsAt (beat) / barsPerStep))));
        }

        const auto barStart = bars.getBarStart (bars.getBarAt (beat));
        const auto beatLength = bars.getBeatLength (barStart).inBeats();
        const auto size = level < beatLevel ? getPartOfBeat (level, step.triplets) * beatLength : beatLength;
        return barStart + BeatDuration::fromBeats (size * rounding ((beat - barStart).inBeats() / size));
    }
} // namespace

//==============================================================================
void GridSettings::makeFiner()
{
    if (adaptive)
        adaptiveOffset = std::max (-maxAdaptiveOffset, adaptiveOffset - 1);
    else
        fixedLevel = std::max (minFixedLevel, fixedLevel - 1);
}

void GridSettings::makeCoarser()
{
    if (adaptive)
        adaptiveOffset = std::min (maxAdaptiveOffset, adaptiveOffset + 1);
    else
        fixedLevel = std::min (maxFixedLevel, fixedLevel + 1);
}

GridSettings loadGridSettings (const SavedGrid& saved)
{
    GridSettings grid;
    grid.snap = saved.snap;
    grid.adaptive = saved.adaptive;
    grid.adaptiveOffset = juce::jlimit (-GridSettings::maxAdaptiveOffset, GridSettings::maxAdaptiveOffset, saved.offset);
    grid.fixedLevel = findFixedGridLevel (saved.step).value_or (grid.fixedLevel);
    grid.triplets = saved.triplets;
    return grid;
}

juce::String getSavedGridStep (int fixedLevel)
{
    const auto level = juce::jlimit (GridSettings::minFixedLevel, GridSettings::maxFixedLevel, fixedLevel);
    return fixedGridStepIDs[(size_t) (level - GridSettings::minFixedLevel)];
}

std::optional<int> findFixedGridLevel (const juce::String& savedStep)
{
    for (size_t i = 0; i < std::size (fixedGridStepIDs); ++i)
        if (savedStep == fixedGridStepIDs[i])
            return GridSettings::minFixedLevel + (int) i;

    return std::nullopt;
}

GridSettings loadGridSettings (const Song& song, GridOwner owner)
{
    // Reading leaves the song as it is: a song that doesn't have the state yet reads the defaults.
    const auto outside = getSongOutside (song);
    const auto& saved = owner == GridOwner::pianoRoll ? outside.pianoRollGrid : outside.playlistGrid;
    return saved.has_value() ? loadGridSettings (*saved) : GridSettings();
}

SavedGrid makeSavedGrid (const GridSettings& grid)
{
    // Each of its settings, the fixed size by its saved word (getSavedGridStep()).
    SavedGrid saved;
    saved.snap = grid.snap;
    saved.adaptive = grid.adaptive;
    saved.offset = grid.adaptiveOffset;
    saved.step = getSavedGridStep (grid.fixedLevel);
    saved.triplets = grid.triplets;
    return saved;
}

void saveGridSettings (Song& song, GridOwner owner, const GridSettings& grid)
{
    // View state, outside the history: the playlist's on the song's own, the piano roll's in its PIANOROLL.
    auto outside = getSongOutside (song);
    (owner == GridOwner::pianoRoll ? outside.pianoRollGrid : outside.playlistGrid) = makeSavedGrid (grid);
    setSongOutside (song, std::move (outside));
}

//==============================================================================
double getStepInBeats (GridStep step, const Bars& bars, BeatPosition where)
{
    const auto level = clampLevel (step.level);

    if (level < beatLevel)
        return getPartOfBeat (level, step.triplets) * bars.getBeatLength (where).inBeats();

    if (level == beatLevel)
        return bars.getBeatLength (where).inBeats();

    return getBarsPerStep (level) * bars.getBarLength (where).inBeats();
}

GridStep getAdaptiveGridStep (const Bars& bars, BeatPosition where, double widthPerBeat, bool triplets, double minLineSpacing)
{
    GridStep step { GridSettings::minLevel, triplets };

    while (step.level < GridSettings::maxLevel && getStepInBeats (step, bars, where) * widthPerBeat < minLineSpacing)
        ++step.level;

    return step;
}

GridStep getGridStep (const GridSettings& grid, const Bars& bars, BeatPosition where, double widthPerBeat, double minLineSpacing)
{
    if (! grid.adaptive)
        return { clampLevel (grid.fixedLevel), grid.triplets };

    const auto adaptive = getAdaptiveGridStep (bars, where, widthPerBeat, grid.triplets, minLineSpacing);
    return { clampLevel (adaptive.level + grid.adaptiveOffset), grid.triplets };
}

BeatPosition snapToGrid (BeatPosition beat, GridStep step, const Bars& bars)
{
    return moveOntoGrid (beat, step, bars, [] (double steps) { return std::round (steps); });
}

BeatPosition snapDownToGrid (BeatPosition beat, GridStep step, const Bars& bars)
{
    return moveOntoGrid (beat, step, bars, [] (double steps) { return std::floor (steps + tiny); });
}

juce::String describeGridStep (GridStep step)
{
    const auto level = clampLevel (step.level);

    if (level < beatLevel)
    {
        const auto parts = (1 << (beatLevel - level)) * (step.triplets ? 3 : 2) / 2;
        return units::beats::fraction (1, parts);
    }

    if (level == beatLevel)
        return units::beats::beat;

    if (level == barLevel)
        return units::beats::bar;

    return units::beats::bars (getBarsPerStep (level));
}

void forEachGridLine (const Bars& bars, GridStep step, BeatRange range, const std::function<void (BeatPosition, GridLineType)>& callback)
{
    const auto level = clampLevel (step.level);
    const auto start = range.getStart(), end = range.getEnd();

    // Bar lines so many bars apart (one, at a bar or finer), from the song's start; and in each bar its time signature's
    // beats, and the lines inside each beat, so far apart as a part of it (none at a beat or coarser).
    const auto barsPerLine = getBarsPerStep (level);
    const auto partOfBeat = level < beatLevel ? getPartOfBeat (level, step.triplets) : 0.0;
    const auto partsPerBeat = partOfBeat > 0.0 ? (int) std::round (1.0 / partOfBeat) : 1;

    auto bar = std::max (0, bars.getBarAt (start));
    bar -= bar % barsPerLine;

    for (;; bar += barsPerLine)
    {
        const auto barStart = bars.getBarStart (bar);

        if (barStart > end)
            return;

        if (barStart >= start)
            callback (barStart, GridLineType::bar);

        if (level > beatLevel)
            continue;

        const auto barEnd = bars.getBarStart (bar + 1) - BeatDuration::fromBeats (tiny);
        const auto beatLength = bars.getBeatLength (barStart);
        const auto part = beatLength * partOfBeat;

        for (auto beat = barStart; beat < barEnd; beat += beatLength)
        {
            if (beat > end)
                return;

            if (beat > barStart && beat >= start)
                callback (beat, GridLineType::beat);

            for (int i = 1; i < partsPerBeat; ++i)
            {
                const auto line = beat + part * (double) i;

                if (line > end || line >= barEnd)
                    break;

                if (line >= start)
                    callback (line, GridLineType::subdivision);
            }
        }
    }
}
} // namespace phazite
