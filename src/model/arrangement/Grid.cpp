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
    constexpr double tiny = 1.0e-6;         // in beats, for rounding errors
    constexpr double betweenLines = 1.0e-4; // in beats: less than any two of a grid's lines are apart

    // The bar a beat is in, one a rounding error short of a bar line in the bar that starts there.
    int findBar (const Bars& bars, BeatPosition beat)
    {
        return bars.getBarAt (beat + BeatDuration::fromBeats (tiny));
    }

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

    // Which step of a level of a bar or coarser a bar is in, rounded down (before the song's start too).
    int getStepOfBar (int bar, int level)
    {
        const auto barsPerStep = getBarsPerStep (level);
        return bar >= 0 ? bar / barsPerStep : -((barsPerStep - 1 - bar) / barsPerStep);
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

BeatPosition snapDownToGrid (BeatPosition beat, GridStep step, const Bars& bars)
{
    const auto level = clampLevel (step.level);
    const auto bar = findBar (bars, beat);

    if (level >= barLevel)
        return bars.getBarStart (getStepOfBar (bar, level) * getBarsPerStep (level));

    const auto barStart = bars.getBarStart (bar);
    const auto size = getStepInBeats (step, bars, barStart);
    return barStart + BeatDuration::fromBeats (size * std::floor ((beat - barStart).inBeats() / size + tiny));
}

BeatPosition getNextGridLine (BeatPosition beat, GridStep step, const Bars& bars)
{
    const auto level = clampLevel (step.level);
    const auto bar = findBar (bars, beat);

    if (level >= barLevel)
        return bars.getBarStart (std::min (Bars::maxBars, (getStepOfBar (bar, level) + 1) * getBarsPerStep (level)));

    const auto barStart = bars.getBarStart (bar), nextBar = bars.getBarStart (bar + 1);
    const auto size = getStepInBeats (step, bars, barStart);
    const auto next = barStart + BeatDuration::fromBeats (size * (std::floor ((beat - barStart).inBeats() / size + tiny) + 1.0));
    return next < nextBar - BeatDuration::fromBeats (tiny) ? next : nextBar;
}

BeatPosition snapToGrid (BeatPosition beat, GridStep step, const Bars& bars)
{
    const auto before = snapDownToGrid (beat, step, bars), after = getNextGridLine (before, step, bars);
    return beat - before < after - beat ? before : after;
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

//==============================================================================
GridLines::GridLines (GridStep step, const Bars& ofSong, BeatPosition from)
    : bars (ofSong.startingAt (from)),
      origin (from > BeatPosition() ? from - BeatPosition() : BeatDuration()),
      steps (bars.getTimeSignatures().size(), step)
{
}

GridLines::GridLines (const GridSettings& settings, const Bars& ofSong, BeatPosition from, double widthPerBeat, double minLineSpacing)
    : GridLines (GridStep {}, ofSong, from)
{
    for (size_t i = 0; i < steps.size(); ++i)
        steps[i] = getGridStep (settings, bars, bars.getTimeSignatures()[i].beat, widthPerBeat, minLineSpacing);
}

GridLines GridLines::withSpacing (double widthPerBeat, double minLineSpacing) const
{
    auto spaced = *this;

    for (size_t i = 0; i < steps.size(); ++i)
        if (const auto where = bars.getTimeSignatures()[i].beat; getStepInBeats (steps[i], bars, where) * widthPerBeat < minLineSpacing)
            spaced.steps[i] = getAdaptiveGridStep (bars, where, widthPerBeat, steps[i].triplets, minLineSpacing);

    return spaced;
}

BeatPosition GridLines::fromOrigin (BeatPosition place) const
{
    const auto from = place - origin;
    return from < BeatPosition() ? BeatPosition() : from;
}

size_t GridLines::findStep (BeatPosition place) const
{
    return bars.findTimeSignatureAt (place + BeatDuration::fromBeats (tiny));
}

BeatPosition GridLines::findLineBefore (BeatPosition place) const
{
    // Bars by several count from the origin; a time signature's start is a line whether or not it is on their count.
    const auto index = findStep (place);
    const auto start = bars.getTimeSignatures()[index].beat, line = snapDownToGrid (place, steps[index], bars);
    return BeatPosition::max (line, start);
}

BeatPosition GridLines::findLineAfter (BeatPosition place) const
{
    const auto& signatures = bars.getTimeSignatures();
    const auto index = findStep (place);
    const auto line = getNextGridLine (place, steps[index], bars);
    return index + 1 < signatures.size() && signatures[index + 1].beat < line ? signatures[index + 1].beat : line;
}

GridStep GridLines::getStepAt (BeatPosition place) const
{
    return steps[findStep (fromOrigin (place))];
}

BeatDuration GridLines::getStepLengthAt (BeatPosition place) const
{
    const auto index = findStep (fromOrigin (place));
    return BeatDuration::fromBeats (getStepInBeats (steps[index], bars, bars.getTimeSignatures()[index].beat));
}

BeatPosition GridLines::snapDown (BeatPosition place) const
{
    return findLineBefore (fromOrigin (place)) + origin;
}

BeatPosition GridLines::getNextLine (BeatPosition place) const
{
    return findLineAfter (fromOrigin (place)) + origin;
}

BeatPosition GridLines::snap (BeatPosition place) const
{
    const auto beat = fromOrigin (place), before = findLineBefore (beat), after = findLineAfter (before);
    return (beat - before < after - beat ? before : after) + origin;
}

BeatPosition GridLines::getStepFrom (BeatPosition place, int direction) const
{
    const auto line = snapDown (place);

    if (direction > 0)
        return place + (getNextLine (line) - line);

    // Before the first line, as far as another would be.
    const auto earlier = line - BeatDuration::fromBeats (betweenLines);
    return earlier < getOrigin() ? place - getStepLengthAt (line) : place - (line - snapDown (earlier));
}

int GridLines::getLineNumber (BeatPosition line) const
{
    const auto beat = fromOrigin (line);
    const auto index = findStep (beat);
    const auto level = clampLevel (steps[index].level);
    const auto start = bars.getTimeSignatures()[index].beat;

    if (level >= barLevel)
        return getStepOfBar (findBar (bars, beat), level) - getStepOfBar (findBar (bars, start), level);

    return toWhole<int> (std::round ((beat - start).inBeats() / getStepInBeats (steps[index], bars, start)));
}

void GridLines::forEach (BeatRange range, const std::function<void (BeatPosition, GridLineType)>& callback) const
{
    const auto& signatures = bars.getTimeSignatures();
    const auto start = range.getStart() - origin, end = range.getEnd() - origin;
    const auto call = [this, &callback] (BeatPosition line, GridLineType type) { callback (line + origin, type); };

    for (auto i = findStep (start); i < signatures.size() && signatures[i].beat <= end; ++i)
    {
        // Its own lines, up to where the next one starts with a line of its own.
        const auto from = signatures[i].beat;
        const auto isLast = i + 1 >= signatures.size() || signatures[i + 1].beat > end;
        const auto to = isLast ? end : signatures[i + 1].beat - BeatDuration::fromBeats (tiny);

        if (from >= start && findBar (bars, from) % getBarsPerStep (clampLevel (steps[i].level)) != 0)
            call (from, GridLineType::bar);

        forEachGridLine (bars, steps[i], { BeatPosition::max (from, start), to }, call);
    }
}
} // namespace phazite
