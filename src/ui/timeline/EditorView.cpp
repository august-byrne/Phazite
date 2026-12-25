// SPDX-License-Identifier: AGPL-3.0-or-later
#include "EditorView.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>

namespace phazite::ui
{
bool EditorView::setStep (int pixels) noexcept
{
    if (pixels == step)
        return false;

    step = pixels;
    return true;
}

int EditorView::getWholeStep (double scale)
{
    for (int pixels = 1; pixels <= 8; ++pixels)
        if (const auto screenPixels = scale * pixels; std::abs (screenPixels - std::round (screenPixels)) < 1.0e-3)
            return pixels;

    return 1;
}

BeatPosition EditorView::getWholeStart (BeatPosition start) const
{
    const auto earliest = getEarliestStart();
    const auto latest = BeatPosition::max (earliest, BeatPosition::fromBeats (TimelineView::latestStart));
    const auto steps = std::round (BeatPosition::min (BeatPosition::max (start, earliest), latest).inBeats() * view.pixelsPerBeat / step);
    return BeatPosition::min (BeatPosition::max (BeatPosition::fromBeats (steps * step / view.pixelsPerBeat), earliest), latest);
}

BeatPosition EditorView::getEarliestStart() const
{
    const auto steps = std::round (origin.inBeats() * view.pixelsPerBeat / step);
    return BeatPosition::fromBeats (steps * step / view.pixelsPerBeat);
}

bool EditorView::setZoomLimits (double least, double most)
{
    leastPixelsPerBeat = least;
    mostPixelsPerBeat = std::max (least, most);
    const auto before = view.pixelsPerBeat;
    setPixelsPerBeat (before);
    return ! juce::exactlyEqual (before, view.pixelsPerBeat);
}

void EditorView::setPixelsPerBeat (double pixelsPerBeat)
{
    view.pixelsPerBeat = juce::jlimit (leastPixelsPerBeat, mostPixelsPerBeat, pixelsPerBeat);
}

void EditorView::reset() noexcept
{
    view = {};
    origin = {};
    leastPixelsPerBeat = TimelineView::minPixelsPerBeat;
    mostPixelsPerBeat = TimelineView::maxPixelsPerBeat;
}
} // namespace phazite::ui
