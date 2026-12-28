// SPDX-License-Identifier: AGPL-3.0-or-later
// How fast a space that scrolls does so while something is held near one of its edges to be dropped (the owner, 2026-12-28:
// files, the browser's items, modulators, effects), one way of it, along or down. What is held can't go past the edge, as a
// drag of an editor's own can (ui/timeline/TimelineScrolls.h), since what lies past it takes the drop: so the whole range of
// speeds is inside, slow where the pointer comes into the zone along the edge, a screen and a half a second at the edge
// itself. And it takes a moment to get there: what is dragged in over an edge, or past it on its way elsewhere, scrolls next
// to nothing.
#pragma once

#include <optional>

namespace phazite::ui
{
class EdgeHold
{
public:
    // Which way a space scrolls with the pointer at a position along it, so many pixels long: toward its start (-1) or its end
    // (1), or neither. Before the start or past the end counts as at the edge.
    static int getDirection (double position, double size) noexcept;

    // And how far it scrolls at a frame of the display, by the frames' own time in seconds: whole pixels, by whole steps, the
    // rest kept for the next frame; toward the start below 0. A frame that came late counts as longestFrame at most.
    double take (double position, double size, double seconds, int step = 1) noexcept;

    // Held there no more: the next hold starts slowly again.
    void letGo() noexcept { *this = {}; }

    static constexpr double widestZone = 32.0, zoneShare = 1.0 / 6.0;    // pixels from an edge, and at most of the space
    static constexpr double screensPerSecond = 1.5;                      // at the edge, by the space's own length,
    static constexpr double slowestAtEdge = 240.0, fastestAtEdge = 1500; // within these, in pixels a second
    static constexpr double secondsToFull = 0.5, longestFrame = 0.05;

private:
    int direction = 0;               // the edge it is held at
    double held = 0.0, rest = 0.0;   // for how long, in seconds, and the part of a step not scrolled yet
    std::optional<double> lastFrame; // the frame before, in seconds

    static double getSpeed (double position, double size) noexcept; // once at full speed, in pixels a second
};

// How far something that scrolls by whole steps goes in so many seconds, at a speed in pixels a second: whole steps, the rest
// kept for the next time (a slow scroll is a quarter of a pixel a frame). Nothing at no speed, which drops the rest.
double takeWholeSteps (double speed, double seconds, int stepPixels, double& rest) noexcept;
} // namespace phazite::ui
