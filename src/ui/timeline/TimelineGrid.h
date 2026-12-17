// SPDX-License-Identifier: AGPL-3.0-or-later
// A time line editor's grid (TimelineEditor.h): its settings (model/arrangement/GridSettings.h), its size at the view's
// zoom over the bars of the tempo map the editor keeps, positions snapped to it, and the lines drawn of it. It counts from
// the view's time origin, as the ruler does.
#pragma once

#include "EditorView.h"
#include "model/arrangement/GridSettings.h"
#include "model/transport/SongTempoMap.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
class TimelineGrid
{
public:
    // Over the tempo map and the view the editor keeps, which outlive it.
    TimelineGrid (const SongTempoMap&, const EditorView&);

    const GridSettings& getSettings() const noexcept { return settings; }
    void setSettings (const GridSettings& newSettings) { settings = newSettings; }

    GridStep getStep() const; // its size at the view's zoom: an adaptive grid's lines at least minGridSpacing apart
    double getStepInBeats() const;

    bool snaps (juce::ModifierKeys) const;                          // Snap on, and Alt not held
    BeatPosition snap (BeatPosition, juce::ModifierKeys) const;     // to the nearest line; Alt, or snapping off, places freely
    BeatPosition snapDown (BeatPosition, juce::ModifierKeys) const; // to the line at or before it

    // The lines its picture draws: its own steps, unless they would be closer than minLineSpacing, then as fine as are that
    // far apart. Chosen where the view starts, whatever part of it is being painted: chosen where the painting starts, a part
    // repainted alone (under the playhead, at each frame) could take another step than the rest where the time signature
    // changes.
    GridStep getLineStep() const;

    static constexpr double minLineSpacing = 6.0;  // grid lines closer than this many pixels aren't drawn
    static constexpr double minGridSpacing = 20.0; // adaptive grid lines at least this far apart, in pixels

private:
    const SongTempoMap& tempoMap;
    const EditorView& view;
    GridSettings settings;
};
} // namespace phazite::ui
