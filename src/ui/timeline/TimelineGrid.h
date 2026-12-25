// SPDX-License-Identifier: AGPL-3.0-or-later
// A time line editor's grid (TimelineEditor.h): its settings (model/arrangement/GridSettings.h), its lines at the view's
// zoom over the bars of the tempo map the editor keeps, and positions snapped to them. It counts from the view's time origin,
// as the ruler does.
#pragma once

#include "EditorView.h"
#include "model/arrangement/GridSettings.h"
#include "model/transport/SongTempoMap.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace phazite::ui
{
class TimelineGrid
{
public:
    // Over the tempo map and the view the editor keeps, which outlive it.
    TimelineGrid (const SongTempoMap&, const EditorView&);

    const GridSettings& getSettings() const noexcept { return settings; }
    void setSettings (const GridSettings& newSettings) { settings = newSettings; }

    // The song's bars as the ruler counts them, from the view's origin: the piano roll's bar 1 is its clip's start, its time
    // signature the song's there.
    const Bars& getBars() const { return getLines().getBars(); }

    // The lines positions snap to: an adaptive grid's at least minGridSpacing apart. Those of them that are drawn: all, unless
    // they would be closer than minLineSpacing, then as fine as are that far apart. And the ruler's ticks, for bars and beats.
    // Each time signature's are chosen for it alone, wherever the view starts and whatever part of it is being painted, so that
    // the lines of a stretch of the song stay as they are while it scrolls by.
    const GridLines& getLines() const { return getKept().lines; }
    const GridLines& getDrawnLines() const { return getKept().drawn; }
    const GridLines& getTicks() const { return getKept().ticks; }

    GridStep getStep() const; // the grid's size where the view starts, which its button names

    bool snaps (juce::ModifierKeys) const;                          // Snap on, and Alt not held
    BeatPosition snap (BeatPosition, juce::ModifierKeys) const;     // to the nearest line; Alt, or snapping off, places freely
    BeatPosition snapDown (BeatPosition, juce::ModifierKeys) const; // to the line at or before it

    static constexpr double minLineSpacing = 6.0;  // grid lines closer than this many pixels aren't drawn
    static constexpr double minGridSpacing = 20.0; // adaptive grid lines at least this far apart, in pixels

private:
    const SongTempoMap& tempoMap;
    const EditorView& view;
    GridSettings settings;

    // The lines, worked out once for the tempo map, the view's zoom and origin and the settings they are of.
    struct Kept
    {
        SongTempoMap map;
        BeatPosition origin;
        double pixelsPerBeat;
        GridSettings settings;
        GridLines lines, drawn, ticks;
    };

    mutable std::optional<Kept> kept;
    const Kept& getKept() const;
};
} // namespace phazite::ui
