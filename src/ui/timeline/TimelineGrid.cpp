// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TimelineGrid.h"

#include <algorithm>

namespace phazite::ui
{
namespace
{
    // How far a place is from the song's start, as a length: the time origin's, which the grid counts from.
    BeatDuration fromSongStart (BeatPosition position)
    {
        return position - BeatPosition();
    }
} // namespace

TimelineGrid::TimelineGrid (const SongTempoMap& map, const EditorView& editorView)
    : tempoMap (map),
      view (editorView)
{
}

GridStep TimelineGrid::getStep() const
{
    return tempoMap.getGridStep (settings, view.get().start, view.get().pixelsPerBeat, minGridSpacing);
}

double TimelineGrid::getStepInBeats() const
{
    return tempoMap.getStepInBeats (getStep(), view.get().start);
}

BeatPosition TimelineGrid::snap (BeatPosition beat, juce::ModifierKeys mods) const
{
    if (! settings.snap || mods.isAltDown())
        return beat;

    const auto origin = fromSongStart (view.getOrigin());
    return tempoMap.snapToGrid (std::max (BeatPosition(), beat - origin), getStep()) + origin;
}

BeatPosition TimelineGrid::snapDown (BeatPosition beat, juce::ModifierKeys mods) const
{
    if (! settings.snap || mods.isAltDown())
        return beat;

    const auto origin = fromSongStart (view.getOrigin());
    return tempoMap.snapDownToGrid (std::max (BeatPosition(), beat - origin), getStep()) + origin;
}

GridStep TimelineGrid::getLineStep() const
{
    const auto viewStart = view.get().start - fromSongStart (view.getOrigin());
    auto step = getStep();

    if (tempoMap.getStepInBeats (step, viewStart) * view.get().pixelsPerBeat < minLineSpacing)
        step = tempoMap.getAdaptiveGridStep (viewStart, view.get().pixelsPerBeat, step.triplets, minLineSpacing);

    return step;
}
} // namespace phazite::ui
