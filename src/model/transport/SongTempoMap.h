// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's tempo map and time signatures as a value that a view keeps, and takes again as it is told they changed
// (ProjectContext.h: SongChanges::tempo), so that it paints from what it keeps: the song's bars, and its tempo at any beat as
// the engine plays it. Taking one is cheap: it shares the song's value of them, which never changes, with what is worked out
// of it. Two are equal when they hold the same value or equal ones. A new song's while no project is open: 120 BPM in 4/4.
// The time line's functions that take the open project's context (TimelineModel.h, TempoModel.h) are worked out through the
// open song's.
#pragma once

#include "model/base/Beats.h"
#include "model/base/TempoValues.h"

#include <memory>
#include <vector>

namespace phazite
{
class ProjectContext;

class SongTempoMap
{
public:
    SongTempoMap(); // a new song's

    // Its bars, as its time signatures lay them out, which a grid's lines are counted over (GridSettings.h: GridLines).
    const Bars& getBars() const noexcept;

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
