// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TimelineGrid.h"
#include "ui/theme/DesignTokens.h"

namespace phazite::ui
{
TimelineGrid::TimelineGrid (const SongTempoMap& map, const EditorView& editorView)
    : tempoMap (map),
      view (editorView)
{
}

const TimelineGrid::Kept& TimelineGrid::getKept() const
{
    const auto origin = view.getOrigin();
    const auto pixelsPerBeat = view.get().pixelsPerBeat;

    if (! kept.has_value() || ! (kept->map == tempoMap) || kept->origin != origin
        || ! juce::exactlyEqual (kept->pixelsPerBeat, pixelsPerBeat) || kept->settings != settings)
    {
        const auto& bars = tempoMap.getBars();
        const GridLines lines (settings, bars, origin, pixelsPerBeat, minGridSpacing);
        kept.emplace (Kept { tempoMap, origin, pixelsPerBeat, settings, lines, lines.withSpacing (pixelsPerBeat, minLineSpacing),
                             GridLines (GridSettings {}, bars, origin, pixelsPerBeat, RulerTint::tickSpacing) });
    }

    return *kept;
}

GridStep TimelineGrid::getStep() const
{
    return getLines().getStepAt (view.get().start);
}

bool TimelineGrid::snaps (juce::ModifierKeys mods) const
{
    return settings.snap && ! mods.isAltDown();
}

BeatPosition TimelineGrid::snap (BeatPosition beat, juce::ModifierKeys mods) const
{
    return snaps (mods) ? getLines().snap (beat) : beat;
}

BeatPosition TimelineGrid::snapDown (BeatPosition beat, juce::ModifierKeys mods) const
{
    return snaps (mods) ? getLines().snapDown (beat) : beat;
}
} // namespace phazite::ui
