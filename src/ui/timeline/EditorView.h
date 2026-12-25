// SPDX-License-Identifier: AGPL-3.0-or-later
// The view a time line editor shows (TimelineEditor.h): which beats show and at what zoom (TimelineView.h, with the
// beat-to-pixel functions), the time origin it doesn't scroll back past, and the whole step of pixels its start goes by.
#pragma once

#include "TimelineView.h"
#include "model/base/Beats.h"

#include <algorithm>

namespace phazite::ui
{
class EditorView
{
public:
    const TimelineView& get() const noexcept { return view; }

    // Where the ruler and the grid count from: the playlist's is the start of the song, the piano roll's the start of its
    // clip. The view doesn't scroll back past it.
    BeatPosition getOrigin() const noexcept { return origin; }
    void setOrigin (BeatPosition newOrigin) noexcept { origin = BeatPosition::max (BeatPosition(), newOrigin); }

    // The whole pixels the view's start goes by: one where the display's scale makes each of the editor's pixels a whole
    // number of the screen's (100 %, 200 %), and otherwise the fewest that do (two at 150 %, four at 125 % and 175 %), so that
    // what is drawn on the screen's own pixels (TimelineView::beatToEdge()) is sharp in every view, as what is drawn on the
    // editor's columns is; one at a scale that no few pixels fit. Started on one of the editor's pixels, notes' edges came out
    // half a screen pixel off in every other view at 150 % (known bug 17 until 2026-11-11). Scrolling continuously moves the
    // parts that draw the time line by less than a step (TimelineParts::getShift()), so that the song glides under the
    // playhead rather than stepping a pixel at a time (docs/archive/performance-audit.md, section 16, option 15). setStep()
    // returns whether it changed.
    int getStep() const noexcept { return step; }
    bool setStep (int pixels) noexcept;
    static int getWholeStep (double scale);

    // The start a view has that is given this one: on a whole step of the song's pixels, from the earliest start, and no later
    // than a view goes, however it is scrolled (TimelineView::latestStart).
    BeatPosition getWholeStart (BeatPosition) const;

    // Where the view starts when it starts at the time origin: the whole step nearest it, which puts the origin's line in the
    // view's first column (TimelineView::beatToColumn()) at 100 %, or within half a step of it. A view kept so many pixels
    // from the origin counts them from here.
    BeatPosition getEarliestStart() const;

    // Starts the view at the whole start nearest a beat (getWholeStart()).
    void setStart (BeatPosition start) { view.start = getWholeStart (start); }

    // How far the view zooms out and in, in pixels per beat: TimelineView::minPixelsPerBeat to maxPixelsPerBeat unless the
    // editor sets others (TimelineEditor::getZoomLimits()). Set, the zoom is kept within them, the start left where it is;
    // returns whether the zoom changed.
    bool setZoomLimits (double least, double most);
    double getLeastPixelsPerBeat() const noexcept { return leastPixelsPerBeat; }
    double getMostPixelsPerBeat() const noexcept { return mostPixelsPerBeat; }

    // The zoom, within its limits, the start left where it is: as given, or as much as shows a range across a width of
    // pixels.
    void setPixelsPerBeat (double pixelsPerBeat);
    void fitRange (BeatDuration length, int width) { setPixelsPerBeat (std::max (1, width) / length.inBeats()); }
    void zoomAbout (BeatPosition anchor, double x, double factor) // the start then given to setStart()
    {
        view.zoomAbout (anchor, x, factor, leastPixelsPerBeat, mostPixelsPerBeat);
    }

    // Back to the song's start at the default zoom and its limits, from the song's start.
    void reset() noexcept;

private:
    TimelineView view;
    BeatPosition origin;
    int step = 1;
    double leastPixelsPerBeat = TimelineView::minPixelsPerBeat, mostPixelsPerBeat = TimelineView::maxPixelsPerBeat;
};
} // namespace phazite::ui
