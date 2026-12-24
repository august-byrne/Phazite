// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PlayheadFollow.h"

#include <algorithm>
#include <cmath>

namespace phazite::ui
{
PlayheadFollow::ContinuousPlace PlayheadFollow::placeContinuously (BeatPosition playhead, const EditorView& view, int width)
{
    // By whole pixels alone, the song stood still one frame in four at the owner's zoom (docs/archive/performance-audit.md,
    // section 16). The playhead stays on one column, the middle's, a whole pixel: a middle half a pixel in (a time line an odd
    // number of pixels wide) put the playhead, rounded, on one side of it or the other as the song moved on by parts of a
    // pixel, so that it jittered (the owner, 2026-11-07).
    const auto pixelsPerBeat = view.get().pixelsPerBeat;
    const auto step = view.getStep();
    const auto middle = width / 2;
    const auto exact = playhead.inBeats() * pixelsPerBeat;
    const auto startPixels = std::floor ((exact - middle) / step) * step;
    const auto earliest = view.getEarliestStart();
    ContinuousPlace place;
    place.start = BeatPosition::max (earliest, BeatPosition::fromBeats (startPixels / pixelsPerBeat));
    place.holdsPlayhead = place.start > earliest; // the view moves under it, rather than waiting at the song's start

    if (place.holdsPlayhead)
        place.shift = (float) (exact - middle - startPixels);

    return place;
}

std::optional<BeatPosition> PlayheadFollow::turnPage (BeatPosition playhead, const TimelineView& view, int width)
{
    if (const auto x = view.beatToX (playhead); x < 0.0 || x > width - 4.0)
        return playhead - BeatDuration::fromBeats (width * 0.05 / view.pixelsPerBeat);

    return std::nullopt;
}
} // namespace phazite::ui
