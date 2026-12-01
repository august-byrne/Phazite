// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TimelineScrolls.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::ui
{
namespace
{
    constexpr int dragScrollMargin = 16;             // pixels inside an edge where a drag starts to scroll
    constexpr double dragScrollSpeedPerPixel = 15.0; // pixels per second for each pixel nearer the edge, or past it
    constexpr double maxDragScrollSpeed = 3000.0;    // pixels per second
} // namespace

bool TimelineScrolls::tickFoundNoFrame() noexcept
{
    if (std::exchange (frameSinceTick, false) || ! framesComing || framesSaid)
        return false;

    framesComing = false;
    return true;
}

double TimelineScrolls::takeFrameTime (double seconds) noexcept
{
    const auto elapsed = juce::jlimit (0.0, longestGlideFrame, seconds - lastFrameSeconds);
    lastFrameSeconds = seconds;
    return elapsed;
}

std::optional<double> TimelineScrolls::glide (double from, double target, double elapsed)
{
    const auto next = from + (target - from) * (1.0 - std::exp (-elapsed / glideSeconds));

    if (std::abs (target - next) < glideEnd)
        return std::nullopt;

    return next;
}

double TimelineScrolls::takeWheelPixels (double notches, int step) noexcept
{
    // By whole steps, as the view starts on one (a pixel at 100 %): a trackpad's moves can be parts of a pixel.
    const auto pixels = -notches * pixelsPerNotch + wheelRest;
    const auto whole = std::trunc (pixels / step) * step;
    wheelRest = pixels - whole;
    return whole;
}

juce::Point<double> TimelineScrolls::takeDragScroll (const juce::MouseEvent& e, juce::Rectangle<int> area, int step, bool sideways,
                                                     bool upAndDown)
{
    // The drags' auto-repeat comes 60 times a second while the mouse is still, a moving mouse up to a thousand. Counted as at
    // least a frame each, as before, they scrolled two to sixteen times as fast while the hand moved. The first drag after a
    // pause counts as a frame.
    constexpr double frame = 1.0 / 60.0, longest = 1.0 / 20.0;
    const auto elapsed = (e.eventTime - lastDragTime).inSeconds();
    const auto seconds = elapsed >= 0.0 && elapsed <= longest ? elapsed : frame;
    lastDragTime = e.eventTime;
    const auto position = e.getPosition();

    // By whole steps, as the view starts on one, and the rows by whole pixels, the rest kept for the next drag: a pointer just
    // past the margin scrolls a quarter of a pixel a frame.
    const auto takeWholeSteps = [seconds] (double speed, int stepPixels, double& rest)
    {
        const auto pixels = speed * seconds + rest;
        const auto whole = std::trunc (pixels / stepPixels) * stepPixels;
        rest = juce::exactlyEqual (speed, 0.0) ? 0.0 : pixels - whole;
        return juce::exactlyEqual (speed, 0.0) ? 0.0 : whole;
    };

    juce::Point<double> pixels;

    if (sideways)
        pixels.x = takeWholeSteps (getDragScrollSpeed (position.x - area.getX(), area.getWidth()), step, dragRest);

    if (upAndDown)
        pixels.y = takeWholeSteps (getDragScrollSpeed (position.y - area.getY(), area.getHeight()), 1, dragRestY);

    return pixels;
}

double TimelineScrolls::getDragScrollSpeed (int position, int size)
{
    const auto margin = std::min (dragScrollMargin, size / 4); // a small area keeps most of its room for dragging

    if (const auto pastStart = margin - position; pastStart > 0)
        return -std::min (maxDragScrollSpeed, pastStart * dragScrollSpeedPerPixel);

    if (const auto pastEnd = position - (size - margin); pastEnd > 0)
        return std::min (maxDragScrollSpeed, pastEnd * dragScrollSpeedPerPixel);

    return 0.0;
}

double TimelineScrolls::getTimelineEnd (double content, double viewEnd, double origin)
{
    constexpr double growth = 64.0;
    return std::max ({ content + 64.0, std::ceil (viewEnd / growth) * growth, origin + 256.0 });
}
} // namespace phazite::ui
