// SPDX-License-Identifier: AGPL-3.0-or-later
// How a time line editor was zoomed before each Zoom to Selection and Zoom to Fit, the latest last, for Zoom Back, as Ableton
// Live's Z and X go back (TimelineEditor.h): the most recent few, forgotten when another project opens.
#pragma once

#include "model/base/Beats.h"

#include <optional>
#include <vector>

namespace phazite::ui
{
class ZoomHistory
{
public:
    struct Zoom
    {
        double pixelsPerBeat = 0.0;
        BeatPosition start;
    };

    static constexpr size_t mostRemembered = 16;

    void remember (Zoom zoom)
    {
        zooms.push_back (zoom);

        if (zooms.size() > mostRemembered)
            zooms.erase (zooms.begin());
    }

    bool canGoBack() const noexcept { return ! zooms.empty(); }

    // The latest, which it forgets: nothing if there is none.
    std::optional<Zoom> takeLatest()
    {
        if (zooms.empty())
            return std::nullopt;

        const auto latest = zooms.back();
        zooms.pop_back();
        return latest;
    }

    void clear() noexcept { zooms.clear(); }

private:
    std::vector<Zoom> zooms;
};
} // namespace phazite::ui
