// SPDX-License-Identifier: AGPL-3.0-or-later
// A time line editor's scrolls by hand (TimelineEditor.h: scrollViewTo(), scrollRowsTo(), zoomViewTo()): where the view,
// the rows and the zoom are on their way to, which the display's next frame takes, once for all the mouse reported since,
// the view gliding there over a few frames; whether the display's frames come to wait for; a drag held at an edge, which the
// frames scroll; the parts of a step the wheel and a drag past an edge have scrolled by, kept until they make a whole one; and
// how long its time line is in its scroll bar
// for where its content ends (KeptSong.h).
#pragma once

#include "model/base/Beats.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>
#include <utility>

namespace phazite::ui
{
class TimelineScrolls
{
public:
    // Whether scrolls by hand wait for the display's frames: from the first frame the display gives, until none came between
    // two of the editor's ticks (a display asleep; what waits goes at once then). A test that gives the frames itself says so
    // (setAtFrames()), which no tick takes back.
    bool isAtFrames() const noexcept { return framesComing; }
    void setAtFrames (bool atFrames) noexcept { framesComing = framesSaid = atFrames; }
    void displayFrameCame() noexcept { framesComing = true; }
    void frameShown() noexcept { frameSinceTick = true; }
    bool tickFoundNoFrame() noexcept; // at the editor's tick: true where scrolls stop waiting for frames now

    // Where the view, the rows and the zoom are going, each taken by the frame that puts them there or dropped by what puts
    // them elsewhere. The view's start is a whole step within its limits (EditorView::getWholeStart()).
    const std::optional<BeatPosition>& getViewTarget() const noexcept { return viewTarget; }
    bool glides() const noexcept { return gliding; }
    void aimView (BeatPosition start, bool glide) noexcept
    {
        viewTarget = start;
        gliding = glide;
    }
    std::optional<BeatPosition> takeViewTarget() noexcept { return std::exchange (viewTarget, std::nullopt); }
    void dropViewAim() noexcept { viewTarget.reset(); }

    const std::optional<int>& getRowsTarget() const noexcept { return rowsTarget; }
    void aimRows (int y) noexcept { rowsTarget = y; }
    std::optional<int> takeRowsTarget() noexcept { return std::exchange (rowsTarget, std::nullopt); }
    void dropRowsAim() noexcept { rowsTarget.reset(); }

    void aimZoom (BeatRange range) noexcept { zoomTarget = range; }
    std::optional<BeatRange> takeZoomTarget() noexcept { return std::exchange (zoomTarget, std::nullopt); }
    void dropZoomAim() noexcept { zoomTarget.reset(); }

    // The time since the frame before (seconds by juce::Time::getMillisecondCounterHiRes()), a frame that came late counting
    // as longestGlideFrame at most.
    double takeFrameTime (double seconds) noexcept;

    // A share of the way from a place to where the view glides, in the song's pixels, by the time a frame took: what is left of
    // it falls to 1/e in glideSeconds, so that it is nearly there (95 %) in three times it, about seven frames at 60 Hz, as
    // long at any rate of frames. Nothing once it is there (less than glideEnd of a pixel left).
    static std::optional<double> glide (double from, double target, double elapsed);
    static constexpr double glideSeconds = 0.04, longestGlideFrame = 0.05, glideEnd = 0.5;

    // The whole pixels, by whole steps, the wheel scrolls the view by as it turns (so many notches, parts of one from a
    // trackpad), later in the song for a turn down; the rest is kept for its next turn.
    double takeWheelPixels (double notches, int step) noexcept;
    static constexpr double pixelsPerNotch = 48.0;

    // A drag near or past an area's edge: how far it scrolls the view sideways, by whole steps, and the rows, by whole pixels,
    // toward that edge, faster the further out the pointer is, by the time since the drag before (the events' own times), so
    // that the speed doesn't depend on how often the mouse reports; the parts of a step are kept for the next drag. Only the
    // ways asked for scroll; 0 for the others.
    juce::Point<double> takeDragScroll (const juce::MouseEvent&, juce::Rectangle<int> area, int step, bool sideways, bool upAndDown);

    // How fast a drag at a position along an area scrolls it, in pixels a second: toward the edge it is near or past
    // (negative toward the start), or not at all; and both ways at a point in an area, those not asked for not at all.
    static double getDragScrollSpeed (int position, int size);
    static juce::Point<double> getDragScrollSpeeds (juce::Point<int>, juce::Rectangle<int> area, bool sideways, bool upAndDown);

    // A drag held near or past an edge while the display's frames come (TimelineEditor::autoScroll()): how fast it scrolls the
    // view sideways and the rows up and down, from the mouse's last report, in pixels a second; and how far each frame takes
    // them (takeEdgeScroll()), by whole steps and whole pixels, by the time since the frame before (the first counting as a
    // frame), so that the speed is the same however often the mouse reports, and the parts of a step are kept for the next.
    // Let go, nothing more.
    void holdAtEdge (juce::Point<double> pixelsPerSecond) noexcept;
    void letGoOfEdge() noexcept;
    bool isHeldAtEdge() const noexcept { return ! (juce::exactlyEqual (edgeSpeed.x, 0.0) && juce::exactlyEqual (edgeSpeed.y, 0.0)); }
    juce::Point<double> takeEdgeScroll (double seconds, int step);

    // How long the time line is in the scroll bar, from its origin, for where the content ends (KeptSong::getContentEnd()) and
    // where the view ends, in beats: the content and some room after it, and as far as the view goes, rounded up to 16 bars of
    // 4/4, so that a view followed past the content's end grows it now and then, not at every frame.
    static double getTimelineEnd (double contentEnd, double viewEnd, double origin);

private:
    std::optional<BeatPosition> viewTarget;
    bool gliding = false;
    std::optional<int> rowsTarget;
    std::optional<BeatRange> zoomTarget;
    bool framesComing = false, framesSaid = false, frameSinceTick = false;
    double lastFrameSeconds = 0.0;
    double wheelRest = 0.0;                 // the part of a step the wheel has turned the view by
    juce::Time lastDragTime;                // the drag's before (juce::MouseEvent::eventTime)
    double dragRest = 0.0, dragRestY = 0.0; // the part of a step a drag past an edge has scrolled, sideways and up or down
    juce::Point<double> edgeSpeed;          // a drag held at an edge, while the frames scroll it (holdAtEdge())
    std::optional<double> lastEdgeFrame;    // the frame before that scrolled it
};
} // namespace phazite::ui
