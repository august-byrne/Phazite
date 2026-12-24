// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TimelineOverview.h"
#include "TimelineEditor.h"
#include "TimelineGesture.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <memory>

#include <PhaziteText/ui-timeline.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::timeline;

namespace
{
    constexpr float edgeGrab = 5.0f;   // how near the thumb's end a press grabs it, to zoom
    constexpr float pastGrip = 2.0f;   // and how far past the end's grip, on a thumb that has them
    constexpr double leastBeats = 1.0; // the least the thumb shrinks to, zooming

    bool hasGrips (juce::Rectangle<float> thumb)
    {
        return thumb.getWidth() >= OverviewTint::gripsFrom;
    }
} // namespace

//==============================================================================
// The overview's drags (TimelineGesture.h), each from the press, over the time line as the drag began, and within it. The
// view grows the time line as it moves past its end, so a pointer read over the time line as it is now went further with each
// move: carried far past the strip's end, it took the view out to beats too far to draw, and Phazite froze (the owner,
// 2026-11-06). The view goes where the pointer has taken its part of the overview at the display's next frame, gliding, and
// zooms there (TimelineEditor::scrollViewTo(), zoomViewTo()): once a frame, however often the mouse reports. Neither changes
// the song; following the playhead pauses.
struct TimelineOverview::ViewDrag : public TimelineDrag
{
    ViewDrag (TimelineOverview& o, const juce::MouseEvent& e)
        : overview (o),
          range (o.getRange()),
          view (o.getViewRange()),
          beatAtPress (o.beatAt (e.position.x, range))
    {
    }

    // How far the pointer has gone since the press, in beats of the time line as it was then.
    double getMoved (const juce::MouseEvent& e) const { return overview.beatAt (e.position.x, range) - beatAtPress; }

    TimelineOverview& overview;
    const juce::Range<double> range, view; // the time line's and the part in view, as the drag began
    const double beatAtPress;
};

// The part in view, to scroll.
struct TimelineOverview::MoveView : public ViewDrag
{
    using ViewDrag::ViewDrag;

    bool move (const juce::MouseEvent& e) override
    {
        auto& timeline = overview.editor;
        timeline.pauseFollowing();
        const auto latest = std::max (range.getStart(), range.getEnd() - view.getLength());
        timeline.scrollViewTo (BeatPosition::fromBeats (juce::jlimit (range.getStart(), latest, view.getStart() + getMoved (e))));
        return true;
    }
};

// An end of it, to zoom, the other end staying where it was, as far as the time line's ends.
struct TimelineOverview::ZoomView : public ViewDrag
{
    ZoomView (TimelineOverview& o, const juce::MouseEvent& e, bool movesStart)
        : ViewDrag (o, e),
          startMoves (movesStart)
    {
    }

    bool move (const juce::MouseEvent& e) override
    {
        auto& timeline = overview.editor;
        timeline.pauseFollowing();
        const auto moved = getMoved (e);
        auto first = view.getStart(), last = view.getEnd();

        if (startMoves)
            first = juce::jlimit (range.getStart(), std::max (range.getStart(), last - leastBeats), first + moved);
        else
            last = juce::jlimit (first + leastBeats, std::max (first + leastBeats, range.getEnd()), last + moved);

        timeline.zoomViewTo ({ BeatPosition::fromBeats (first), BeatPosition::fromBeats (last) });
        return true;
    }

    const bool startMoves;
};

//==============================================================================
TimelineOverview::TimelineOverview (TimelineEditor& e)
    : editor (e)
{
    setTitle (words::timelineOverview::title);
    setDescription (words::timelineOverview::description);
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
}

TimelineOverview::~TimelineOverview() = default;

juce::Range<double> TimelineOverview::getRange() const
{
    return editor.horizontalScrollBar.getRangeLimit();
}

juce::Range<double> TimelineOverview::getViewRange() const
{
    return editor.horizontalScrollBar.getCurrentRange(); // TimelineEditor::scrollViewTo() puts it where the view is going
}

float TimelineOverview::xFor (double beat) const
{
    const auto whole = getRange();
    return whole.getLength() > 0.0 ? (float) ((beat - whole.getStart()) / whole.getLength() * getWidth()) : 0.0f;
}

double TimelineOverview::beatAt (float x, juce::Range<double> over) const
{
    return over.getStart() + (double) x / std::max (1, getWidth()) * over.getLength();
}

juce::Rectangle<float> TimelineOverview::getThumbArea() const
{
    const auto shown = getViewRange();
    const auto left = xFor (shown.getStart()), right = std::max (left + 4.0f, xFor (shown.getEnd()));
    return juce::Rectangle<float>::leftTopRightBottom (left, 1.0f, right, (float) getHeight() - 1.0f);
}

TimelineOverview::Place TimelineOverview::getPlaceAt (juce::Point<float> position) const
{
    const auto thumb = getThumbArea();
    const auto inside = hasGrips (thumb) ? OverviewTint::gripInset + OverviewTint::gripWidth + pastGrip : edgeGrab;

    if (position.x >= thumb.getX() - edgeGrab && position.x <= thumb.getX() + inside)
        return Place::start;

    if (position.x >= thumb.getRight() - inside && position.x <= thumb.getRight() + edgeGrab)
        return Place::end;

    return thumb.contains (position) ? Place::thumb : Place::away;
}

void TimelineOverview::contentChanged()
{
    marks = editor.getOverviewMarks();
    picture = {};
    repaint();
}

void TimelineOverview::drawPicture (float scale)
{
    // The marks, each a sliver at least a pixel wide, faint while muted: drawn once for a range and a size, so that
    // scrolling only moves the thumb over them.
    const auto wide = juce::roundToInt ((float) getWidth() * scale), high = juce::roundToInt ((float) getHeight() * scale);
    picture = juce::Image (juce::Image::ARGB, std::max (1, wide), std::max (1, high), true);
    drawnRange = getRange();
    drawnScale = scale;

    if (marks.empty() || drawnRange.getLength() <= 0.0)
        return;

    juce::Graphics g (picture);
    const auto top = 2.0f * scale, tall = (float) high - 4.0f * scale;

    for (const auto& mark : marks)
    {
        const auto left = (float) ((mark.start - drawnRange.getStart()) / drawnRange.getLength() * wide);
        const auto end = (float) ((mark.end - drawnRange.getStart()) / drawnRange.getLength() * wide);
        const auto right = std::max (left + 1.0f, mark.apart ? end - scale : end);
        const auto y = top + mark.top * tall, bottom = std::max (y + 1.0f, top + mark.bottom * tall);
        g.setColour (getTrackHue (mark.colour, *this).withAlpha (mark.faint ? OverviewTint::muted : OverviewTint::clip));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (left, y, right, bottom));
    }
}

void TimelineOverview::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surfaceRaised); // the time bar's, as the ruler under it is

    const auto scale = g.getInternalContext().getPhysicalPixelScaleFactor();

    if (picture.isNull() || drawnRange != getRange() || ! juce::approximatelyEqual (drawnScale, scale)
        || picture.getWidth() != juce::roundToInt ((float) getWidth() * scale))
        drawPicture (scale);

    g.drawImageTransformed (picture, juce::AffineTransform::scale (1.0f / scale));

    // The part in view: a see-through thumb, brighter under the pointer and while it is dragged, as FL Studio's. On the
    // screen's whole pixels, as wide as the zoom makes it wherever it is: between pixels, its outline went sharp and soft by
    // turns as following the playhead slid it along, and its two ends apart, so that it seemed to breathe.
    const auto exact = getThumbArea();
    const auto toPixels = [scale] (float x) { return std::round (x * scale) / scale; };
    const auto thumb = exact.withX (toPixels (exact.getX())).withWidth (std::max (1.0f / scale, toPixels (exact.getWidth())));
    const auto lit = gesture != nullptr || hovered != Place::away;
    g.setColour (p.text.withAlpha (lit ? OverviewTint::thumbLit : OverviewTint::thumb));
    g.fillRoundedRectangle (thumb, cornerRadius);
    g.setColour (p.text.withAlpha (OverviewTint::thumbEdge));
    g.drawRoundedRectangle (thumb.reduced (0.5f), cornerRadius, 1.0f);

    // A grip at either end, as dragging it zooms, which only the pointer's shape said once it was there.
    if (! hasGrips (exact))
        return;

    for (const auto end : { Place::start, Place::end })
    {
        const auto x = end == Place::start ? thumb.getX() + OverviewTint::gripInset
                                           : thumb.getRight() - OverviewTint::gripInset - OverviewTint::gripWidth;
        const auto grip =
            juce::Rectangle<float> (OverviewTint::gripWidth, OverviewTint::gripHeight).withCentre (thumb.getCentre()).withX (toPixels (x));
        g.setColour (hovered == end ? p.text : p.text.withAlpha (OverviewTint::grip));
        g.fillRoundedRectangle (grip, OverviewTint::gripWidth / 2.0f);
    }
}

void TimelineOverview::mouseMove (const juce::MouseEvent& e)
{
    if (const auto at = getPlaceAt (e.position); at != hovered)
    {
        hovered = at;
        setMouseCursor (at == Place::start || at == Place::end ? juce::MouseCursor::LeftRightResizeCursor
                                                               : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void TimelineOverview::mouseExit (const juce::MouseEvent&)
{
    hovered = Place::away;
    repaint();
}

void TimelineOverview::mouseDown (const juce::MouseEvent& e)
{
    if (! editor.hasProject())
        return;

    // Away from the thumb, that part comes into view, centred where the time line has room, and the drag goes on from
    // there, over the part in view as it is then.
    const auto place = getPlaceAt (e.position);

    if (place == Place::away)
    {
        const auto whole = getRange();
        const auto length = getViewRange().getLength();
        const auto latest = std::max (whole.getStart(), whole.getEnd() - length);
        editor.pauseFollowing();
        editor.scrollViewTo (
            BeatPosition::fromBeats (juce::jlimit (whole.getStart(), latest, beatAt (e.position.x, whole) - length / 2.0)));
    }

    gesture = std::make_unique<TimelineGesture>();

    if (place == Place::start || place == Place::end)
        gesture->begin (std::make_unique<ZoomView> (*this, e, place == Place::start));
    else
        gesture->begin (std::make_unique<MoveView> (*this, e));

    repaint();
}

void TimelineOverview::mouseDrag (const juce::MouseEvent& e)
{
    if (gesture != nullptr)
        gesture->move (e);
}

void TimelineOverview::mouseUp (const juce::MouseEvent&)
{
    gesture = nullptr;
    repaint();
}

void TimelineOverview::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // With Ctrl it zooms, as over the lanes: around the beat under the pointer where that is in view, or else around the end of
    // the part in view that is nearer.
    if (e.mods.isCommandDown())
    {
        const auto x = editor.getView().beatToX (BeatPosition::fromBeats (beatAt (e.position.x, getRange())));
        editor.zoomByWheel ((float) juce::jlimit (0.0, (double) editor.getTimelineArea().getWidth(), x), wheel.deltaY);
        return;
    }

    editor.scrollByWheel (std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY);
}

//==============================================================================
void TimelineEditor::overviewContentChanged()
{
    if (overview != nullptr)
        overview->contentChanged();
}

juce::Component& TimelineEditor::getOverview() noexcept
{
    if (overview == nullptr)
        overview = std::make_unique<TimelineOverview> (*this);

    return *overview;
}

void TimelineEditor::makeSeeThrough (juce::ScrollBar& bar)
{
    const auto& p = getPalette (bar);
    bar.setColour (juce::ScrollBar::thumbColourId, p.scrollThumb.withMultipliedAlpha (ScrollTint::overlayThumb));
    bar.setColour (juce::ScrollBar::trackColourId, p.text.withAlpha (ScrollTint::overlayTrack));
}
} // namespace phazite::ui
