// SPDX-License-Identifier: AGPL-3.0-or-later
#include "EdgeHold.h"

#include <algorithm>
#include <cmath>

namespace phazite::ui
{
double EdgeHold::getSpeed (double position, double size) noexcept
{
    // How deep in the zone along each edge, from 0 where it begins to 1 at the edge, squared: most of the zone is for slow
    // scrolls, and a small space keeps most of its room for what doesn't scroll it.
    const auto zone = std::min (widestZone, size * zoneShare);

    if (zone <= 0.0)
        return 0.0;

    const auto toStart = std::clamp (1.0 - position / zone, 0.0, 1.0);
    const auto toEnd = std::clamp (1.0 - (size - position) / zone, 0.0, 1.0);
    return std::clamp (size * screensPerSecond, slowestAtEdge, fastestAtEdge) * (toEnd * toEnd - toStart * toStart);
}

int EdgeHold::getDirection (double position, double size) noexcept
{
    const auto speed = getSpeed (position, size);
    return speed < 0.0 ? -1 : speed > 0.0 ? 1 : 0;
}

double EdgeHold::take (double position, double size, double seconds, int step) noexcept
{
    const auto now = getDirection (position, size);

    if (now != direction)
    {
        letGo();
        direction = now;
    }

    if (direction == 0)
        return 0.0;

    // By the time since the frame before: the first frame of a hold only starts the clock.
    const auto elapsed = std::clamp (seconds - lastFrame.value_or (seconds), 0.0, longestFrame);
    lastFrame = seconds;
    held += elapsed;
    const auto share = std::min (1.0, held / secondsToFull);
    return takeWholeSteps (getSpeed (position, size) * share * share, elapsed, step, rest);
}

double takeWholeSteps (double speed, double seconds, int stepPixels, double& rest) noexcept
{
    if (! (speed < 0.0 || speed > 0.0))
    {
        rest = 0.0;
        return 0.0;
    }

    const auto pixels = speed * seconds + rest;
    const auto whole = std::trunc (pixels / stepPixels) * stepPixels;
    rest = pixels - whole;
    return whole;
}
} // namespace phazite::ui
