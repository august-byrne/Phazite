// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TimelineOverview.h"
#include "TimelineEditor.h"
#include "ui/theme/LookAndFeel.h"

namespace phazite::ui
{
namespace
{
    constexpr float edgeGrab = 5.0f;   // how near the thumb's end a press grabs it, to zoom
    constexpr double leastBeats = 1.0; // the least the thumb shrinks to, zooming
} // namespace

TimelineOverview::TimelineOverview (TimelineEditor& e)
    : editor (e)
{
    setTitle ("Overview");
    setDescription ("All of it in miniature, with the part in view over it: drag that part to scroll, either of its ends to "
                    "zoom, or press elsewhere to go there");
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
}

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

TimelineOverview::Drag TimelineOverview::getDragAt (juce::Point<float> position) const
{
    const auto thumb = getThumbArea();

    if (std::abs (position.x - thumb.getX()) <= edgeGrab)
        return Drag::start;

    if (std::abs (position.x - thumb.getRight()) <= edgeGrab)
        return Drag::end;

    return thumb.contains (position) ? Drag::move : Drag::none;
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
        const auto right = std::max (left + 1.0f, (float) ((mark.end - drawnRange.getStart()) / drawnRange.getLength() * wide));
        const auto y = top + mark.top * tall, bottom = std::max (y + 1.0f, top + mark.bottom * tall);
        g.setColour (mark.colour.withAlpha (mark.faint ? OverviewTint::muted : OverviewTint::clip));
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
    const auto lit = drag != Drag::none || hovered != Drag::none;
    g.setColour (p.text.withAlpha (lit ? OverviewTint::thumbLit : OverviewTint::thumb));
    g.fillRoundedRectangle (thumb, cornerRadius);
    g.setColour (p.text.withAlpha (OverviewTint::thumbEdge));
    g.drawRoundedRectangle (thumb.reduced (0.5f), cornerRadius, 1.0f);
}

void TimelineOverview::mouseMove (const juce::MouseEvent& e)
{
    if (const auto at = getDragAt (e.position); at != hovered)
    {
        hovered = at;
        setMouseCursor (at == Drag::start || at == Drag::end ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void TimelineOverview::mouseExit (const juce::MouseEvent&)
{
    hovered = Drag::none;
    repaint();
}

void TimelineOverview::mouseDown (const juce::MouseEvent& e)
{
    if (! editor.hasProject())
        return;

    // Away from the thumb, that part comes into view, centred where the time line has room, and the drag goes on from
    // there.
    drag = getDragAt (e.position);

    if (drag == Drag::none)
    {
        const auto whole = getRange();
        const auto length = getViewRange().getLength();
        const auto latest = std::max (whole.getStart(), whole.getEnd() - length);
        editor.pauseFollowing();
        editor.scrollViewTo (
            BeatPosition::fromBeats (juce::jlimit (whole.getStart(), latest, beatAt (e.position.x, whole) - length / 2.0)));
        drag = Drag::move;
    }

    rangeAtDragStart = getRange();
    viewAtDragStart = getViewRange();
    beatAtDragStart = beatAt (e.position.x, rangeAtDragStart);
    repaint();
}

void TimelineOverview::mouseDrag (const juce::MouseEvent& e)
{
    if (drag == Drag::none)
        return;

    // Over the time line as the drag began, and within it. The view grows the time line as it moves past its end, so a
    // pointer read over the time line as it is now went further with each move: carried far past the strip's end, it
    // took the view out to beats too far to draw, and Phazite froze (the owner, 2026-11-06). The view goes where the
    // pointer has taken its part of the overview at the display's next frame, gliding, and zooms there
    // (TimelineEditor::scrollViewTo(), zoomViewTo()): once a frame, however often the mouse reports.
    const auto whole = rangeAtDragStart;
    const auto moved = beatAt (e.position.x, whole) - beatAtDragStart;
    editor.pauseFollowing();

    if (drag == Drag::move)
    {
        const auto latest = std::max (whole.getStart(), whole.getEnd() - viewAtDragStart.getLength());
        editor.scrollViewTo (BeatPosition::fromBeats (juce::jlimit (whole.getStart(), latest, viewAtDragStart.getStart() + moved)));
        return;
    }

    // An end dragged zooms, the other end staying where it was, as far as the time line's ends.
    auto start = viewAtDragStart.getStart(), end = viewAtDragStart.getEnd();

    if (drag == Drag::start)
        start = juce::jlimit (whole.getStart(), std::max (whole.getStart(), end - leastBeats), start + moved);
    else
        end = juce::jlimit (start + leastBeats, std::max (start + leastBeats, whole.getEnd()), end + moved);

    editor.zoomViewTo ({ BeatPosition::fromBeats (start), BeatPosition::fromBeats (end) });
}

void TimelineOverview::mouseUp (const juce::MouseEvent&)
{
    drag = Drag::none;
    repaint();
}

void TimelineOverview::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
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
