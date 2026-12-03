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
    constexpr double dragFrame = 1.0 / 60.0;         // the time a drag's first scroll counts, as a frame
    constexpr double longestDragStep = 1.0 / 20.0;   // the most time a drag's scroll counts between two of its steps

    // How far a drag past an edge scrolls in so many seconds at a speed, by whole steps, as the view starts on one, and the rows
    // by whole pixels, the rest kept for the next: a pointer just past the margin scrolls a quarter of a pixel a frame.
    double takeWholeSteps (double speed, double seconds, int stepPixels, double& rest)
    {
        if (juce::exactlyEqual (speed, 0.0))
        {
            rest = 0.0;
            return 0.0;
        }

        const auto pixels = speed * seconds + rest;
        const auto whole = std::trunc (pixels / stepPixels) * stepPixels;
        rest = pixels - whole;
        return whole;
    }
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
    const auto elapsed = (e.eventTime - lastDragTime).inSeconds();
    const auto seconds = elapsed >= 0.0 && elapsed <= longestDragStep ? elapsed : dragFrame;
    lastDragTime = e.eventTime;
    const auto speed = getDragScrollSpeeds (e.getPosition(), area, sideways, upAndDown);
    return { takeWholeSteps (speed.x, seconds, step, dragRest), takeWholeSteps (speed.y, seconds, 1, dragRestY) };
}

juce::Point<double> TimelineScrolls::getDragScrollSpeeds (juce::Point<int> position, juce::Rectangle<int> area, bool sideways,
                                                          bool upAndDown)
{
    return { sideways ? getDragScrollSpeed (position.x - area.getX(), area.getWidth()) : 0.0,
             upAndDown ? getDragScrollSpeed (position.y - area.getY(), area.getHeight()) : 0.0 };
}

void TimelineScrolls::holdAtEdge (juce::Point<double> pixelsPerSecond) noexcept
{
    edgeSpeed = pixelsPerSecond;
}

void TimelineScrolls::letGoOfEdge() noexcept
{
    edgeSpeed = {};
    lastEdgeFrame.reset();
    dragRest = dragRestY = 0.0;
}

juce::Point<double> TimelineScrolls::takeEdgeScroll (double seconds, int step)
{
    // The frame's time since the one before, the first counting as a frame, a late one as longestDragStep at most.
    const auto elapsed = lastEdgeFrame.has_value() ? juce::jlimit (0.0, longestDragStep, seconds - *lastEdgeFrame) : dragFrame;
    lastEdgeFrame = seconds;
    return { takeWholeSteps (edgeSpeed.x, elapsed, step, dragRest), takeWholeSteps (edgeSpeed.y, elapsed, 1, dragRestY) };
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
