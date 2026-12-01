// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's tempo map and time signatures as a value that a view keeps, and takes again as it is told they changed
// (ProjectContext.h: SongChanges::tempo), so that it paints from what it keeps: the song's bars, the grid over them
// (GridSettings.h), and its tempo at any beat as the engine plays it. Taking one is cheap: it shares the song's value of
// them, which never changes, with what is worked out of it. Two are equal when they hold the same value or equal ones. A new
// song's while no project is open: 120 BPM in 4/4. The time line's functions that take the open project's context
// (TimelineModel.h, TempoModel.h) are worked out through the open song's.
#pragma once

#include "TempoValues.h"
#include "model/arrangement/GridSettings.h"
#include "model/base/Beats.h"

#include <functional>
#include <memory>
#include <vector>

namespace phazite
{
class ProjectContext;

class SongTempoMap
{
public:
    SongTempoMap(); // a new song's

    // Its bars, numbered from 0 (Bars): how long the bar there is and its time signature's beat, in quarter notes; the bar a
    // beat is in; and where a bar starts.
    BeatDuration getBarLength (BeatPosition) const;
    BeatDuration getBeatLength (BeatPosition) const;
    int getBarAt (BeatPosition) const;
    BeatPosition getBarStart (int bar) const;

    // The grid over its bars, as GridSettings.h's functions of a song's bars give it.
    GridStep getAdaptiveGridStep (BeatPosition where, double widthPerBeat, bool triplets, double minLineSpacing) const;
    GridStep getGridStep (const GridSettings&, BeatPosition where, double widthPerBeat, double minLineSpacing) const;
    double getStepInBeats (GridStep, BeatPosition where) const;
    BeatPosition snapToGrid (BeatPosition, GridStep) const;     // to the nearest line
    BeatPosition snapDownToGrid (BeatPosition, GridStep) const; // to the line at or before it
    void forEachGridLine (GridStep, BeatRange, const std::function<void (BeatPosition, GridLineType)>&) const;

    // The tempo at a beat as the engine plays it, at each of some beats, and at evenly spaced beats over a range, from its
    // start to its end (at least two values).
    double getTempoAt (BeatPosition) const;
    std::vector<double> getTempoValues (const std::vector<BeatPosition>&) const;
    std::vector<double> getTempoValues (BeatRange, int count) const;

    bool operator== (const SongTempoMap&) const;

    // What it holds: the song's value and what is worked out of it (SongTempoMap.cpp), made by the model alone
    // (model/transport/internal/Tempo.h: getSongTempoMap()).
    struct Impl;
    explicit SongTempoMap (std::shared_ptr<const Impl>);

private:
    std::shared_ptr<const Impl> impl;
};

// The open song's; a new song's while no project is open.
SongTempoMap getSongTempoMap (const ProjectContext&);
} // namespace phazite
