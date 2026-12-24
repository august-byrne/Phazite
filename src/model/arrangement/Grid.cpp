// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Grid.h"
#include "model/base/internal/SongOwnValue.h"

#include <utility>

namespace phazite
{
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
} // namespace phazite
