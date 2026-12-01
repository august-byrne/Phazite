// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SongTempoMap.h"
#include "engine/core/TempoMap.h"
#include "model/base/internal/TempoMapValue.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <mutex>
#include <optional>
#include <utility>

namespace phazite
{
// The song's value, its bars, and the engine's map of it at a sample rate of 1 (seconds), as the song's own reads play it
// (Tempo.h: getTempoAt()), made the first time a tempo is asked for.
struct SongTempoMap::Impl
{
    explicit Impl (TempoMapValue madeOf)
        : value (std::move (madeOf)),
          bars (getBars (value))
    {
    }

    const engine::TempoMap& getPlayed() const
    {
        std::call_once (playedMade, [this] { played.emplace (getTempoMap (value, 1.0)); });
        return *played;
    }

    const TempoMapValue value;
    const Bars bars;

private:
    mutable std::once_flag playedMade;
    mutable std::optional<engine::TempoMap> played;
};

SongTempoMap::SongTempoMap()
    : impl (std::make_shared<const Impl> (makeDefaultTempoMap()))
{
}

SongTempoMap::SongTempoMap (std::shared_ptr<const Impl> held)
    : impl (std::move (held))
{
    jassert (impl != nullptr);
}

BeatDuration SongTempoMap::getBarLength (BeatPosition where) const
{
    return impl->bars.getBarLength (where);
}

BeatDuration SongTempoMap::getBeatLength (BeatPosition where) const
{
    return impl->bars.getBeatLength (where);
}

int SongTempoMap::getBarAt (BeatPosition where) const
{
    return impl->bars.getBarAt (where);
}

BeatPosition SongTempoMap::getBarStart (int bar) const
{
    return impl->bars.getBarStart (bar);
}

GridStep SongTempoMap::getAdaptiveGridStep (BeatPosition where, double widthPerBeat, bool triplets, double minLineSpacing) const
{
    return phazite::getAdaptiveGridStep (impl->bars, where, widthPerBeat, triplets, minLineSpacing);
}

GridStep SongTempoMap::getGridStep (const GridSettings& grid, BeatPosition where, double widthPerBeat, double minLineSpacing) const
{
    return phazite::getGridStep (grid, impl->bars, where, widthPerBeat, minLineSpacing);
}

double SongTempoMap::getStepInBeats (GridStep step, BeatPosition where) const
{
    return phazite::getStepInBeats (step, impl->bars, where);
}

BeatPosition SongTempoMap::snapToGrid (BeatPosition beat, GridStep step) const
{
    return phazite::snapToGrid (beat, step, impl->bars);
}

BeatPosition SongTempoMap::snapDownToGrid (BeatPosition beat, GridStep step) const
{
    return phazite::snapDownToGrid (beat, step, impl->bars);
}

void SongTempoMap::forEachGridLine (GridStep step, BeatRange range, const std::function<void (BeatPosition, GridLineType)>& callback) const
{
    phazite::forEachGridLine (impl->bars, step, range, callback);
}

double SongTempoMap::getTempoAt (BeatPosition beat) const
{
    return impl->getPlayed().getTempoAt (beat.inBeats());
}

std::vector<double> SongTempoMap::getTempoValues (const std::vector<BeatPosition>& beats) const
{
    const auto& played = impl->getPlayed();
    std::vector<double> values;
    values.reserve (beats.size());

    for (const auto beat : beats)
        values.push_back (played.getTempoAt (beat.inBeats()));

    return values;
}

std::vector<double> SongTempoMap::getTempoValues (BeatRange range, int count) const
{
    count = std::max (2, count);
    const auto& played = impl->getPlayed();
    std::vector<double> values;
    values.reserve ((size_t) count);

    for (int i = 0; i < count; ++i)
        values.push_back (played.getTempoAt (range.getStart().inBeats() + range.getLength().inBeats() * i / (count - 1)));

    return values;
}

bool SongTempoMap::operator== (const SongTempoMap& other) const
{
    return impl == other.impl || impl->value.isSameAs (other.impl->value) || impl->value == other.impl->value;
}

//==============================================================================
SongTempoMap getSongTempoMap (const Song& song)
{
    return SongTempoMap (std::make_shared<const SongTempoMap::Impl> (getTempoMapValue (song)));
}

SongTempoMap getSongTempoMap (const ProjectContext& context)
{
    const auto* song = findSong (context);
    return song != nullptr ? getSongTempoMap (*song) : SongTempoMap();
}
} // namespace phazite
