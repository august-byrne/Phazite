// SPDX-License-Identifier: AGPL-3.0-or-later
// The playlist's automation lanes (docs/design.md, section 10): each lane's header, under its track's header, and its
// curve, under its track's clips, which the tools edit through the model (model/automation/AutomationModel.h).
#include "PlaylistParts.h"
#include "TrackHeights.h"
#include "model/base/Numbers.h"
#include "model/mixer/MixerModel.h"
#include "ui/components/ParameterText.h"
#include "ui/components/ValueText.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::playlistAutomation;

namespace
{
    constexpr int resizeEdgeHeight = 4;       // a lane header's bottom edge, which resizes the lane when dragged
    constexpr int modeButtonWidth = 52;       // "Touch", "Latch"
    constexpr int pixelsPerValue = 2;         // how finely a lane's line is drawn
    constexpr float bendPerLaneHeight = 1.0f; // a drag half the lane's height bends a line from straight to the most it bends
    constexpr float fineFactor = 0.2f;        // Shift moves a value a fifth as far

    // A line narrower than this has no bend handle: in its middle, the handle would be within reach of its points.
    constexpr float minimumBendWidth = 3.0f * LaneTint::grabDistance;

    juce::String getShapeName (AutomationShape shape)
    {
        switch (shape)
        {
            case AutomationShape::line:
                return words::shapes::line;
            case AutomationShape::triangle:
                return words::shapes::triangle;
            case AutomationShape::square:
                return words::shapes::square;
            case AutomationShape::sawUp:
                return words::shapes::sawUp;
            case AutomationShape::sawDown:
                return words::shapes::sawDown;
            case AutomationShape::sine:
            default:
                return words::shapes::sine;
        }
    }

    // The same, as a sentence says it: "a saw up".
    juce::String getShapeInSentence (AutomationShape shape)
    {
        switch (shape)
        {
            case AutomationShape::line:
                return words::shapesInSentence::line;
            case AutomationShape::triangle:
                return words::shapesInSentence::triangle;
            case AutomationShape::square:
                return words::shapesInSentence::square;
            case AutomationShape::sawUp:
                return words::shapesInSentence::sawUp;
            case AutomationShape::sawDown:
                return words::shapesInSentence::sawDown;
            case AutomationShape::sine:
            default:
                return words::shapesInSentence::sine;
        }
    }

    // The lanes' names in menus and headers: "Volume", or "Synth: Cutoff" for a device's.
    juce::String describeTarget (const AutomationTarget& target)
    {
        return target.mixerControl ? target.name : juce::String (words::target (target.deviceName, target.name));
    }

    // Where a position along the parameter's control's travel is in a lane's curve area, from the bottom up: evenly, so that
    // the line drawn is the line that plays, an even turn of the knob straight.
    float getYOf (float position, juce::Rectangle<float> area)
    {
        return area.getBottom() - juce::jlimit (0.0f, 1.0f, position) * area.getHeight();
    }

    // A line of dashes from x to x2 at a height, in the colour set, its dashes where the song's own pixels put them (dash on,
    // dash off, from the song's start), so that a repaint of a part of it (under the playhead, at each frame) draws the dashes
    // the rest has, and they move with the song as it scrolls. Started where a repaint started, the line went solid where the
    // playhead had been, and its dashes stood still while the grid glided past them.
    void paintDashes (juce::Graphics& g, float x, float x2, float y, double songPixelOfZero)
    {
        constexpr double dash = 4.0;
        const auto phase = std::fmod (std::fmod (songPixelOfZero + (double) x, 2.0 * dash) + 2.0 * dash, 2.0 * dash);
        juce::Path dashes;

        for (auto left = (double) x - phase; left < (double) x2; left += 2.0 * dash)
            dashes.addRectangle ((float) left, y - 0.5f, (float) dash, 1.0f);

        g.fillPath (dashes);
    }
} // namespace

//==============================================================================
// An automation lane's drags (ui/timeline/TimelineGesture.h). What they share: the lane, the press, and the points as the
// mouse went down (or as a point pulled from the line left them). Each but a bend scrolls the view at its edges, as the
// playlist's own drags do, and goes on from the press's beat, wherever the view has scrolled or zoomed since.
struct Playlist::AutomationLaneView::PointsDrag : public TimelineDrag
{
    PointsDrag (AutomationLaneView& l, juce::Point<float> pressedAt)
        : lane (l),
          gesture (*l.gesture),
          pressPosition (pressedAt),
          pressBeat (l.xToBeat (pressedAt.x)),
          before (l.points)
    {
    }

    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::sideways;
    }

    AutomationLaneView& lane;
    TimelineGesture& gesture;
    const juce::Point<float> pressPosition;
    const BeatPosition pressBeat; // the beat under the press, which the view scrolling or zooming leaves where it is
    const std::vector<AutomationPoint> before;
};

// The pressed point, with the others selected in the lane: where the mouse takes it, by the grid's steps from where it was
// unless Alt is held (TimelineEditor::snapMove(): a point off the grid stays as far off it, and a drag up or down alone moves
// it nothing in time, known bug 19 until 2026-11-14), and up or down, each move a fifth as far while Shift is held: Shift
// pressed in the middle of a drag scales what follows, not the whole way from the press, which made the value jump (known bug
// 56 until 2026-11-14). The points are held by their places in the lane: if something else added or took one away meanwhile,
// those pressed may be others now, and the drag stops. The hint bar says where the pressed point is: "-6.0 dB at 17.3.1".
struct Playlist::AutomationLaneView::MovePoints : public PointsDrag
{
    MovePoints (AutomationLaneView& l, juce::Point<float> pressedAt, int point)
        : PointsDrag (l, pressedAt),
          pressed (point),
          lastDragY (pressedAt.y)
    {
    }

    bool start (const juce::MouseEvent&) override
    {
        // The pressed point with the others selected in this lane.
        const auto selected = lane.playlist.selection.getSelectedAutomationPoints();
        moving = selected.parameter == lane.parameter ? selected.indices : std::vector<int>();

        if (std::find (moving.begin(), moving.end(), pressed) == moving.end())
            moving = { pressed };

        lane.clickSelectsAlone = false;
        gesture.beginStep (lane.playlist.context, words::steps::movePoints); // or, for a point pulled from the line, its step
        return true;
    }

    bool move (const juce::MouseEvent& e) override
    {
        if (! juce::isPositiveAndBelow (pressed, (int) before.size()))
            return true;

        lane.refreshPoints();

        if (lane.points.size() != before.size())
            return false;

        const auto& from = before[(size_t) pressed];
        const auto target =
            lane.limitBeat (from.beat + lane.playlist.snapMove (from.beat, lane.xToBeat (e.position.x) - pressBeat, e.mods));
        valueDrag += (e.position.y - lastDragY) * (e.mods.isShiftDown() ? fineFactor : 1.0f);
        lastDragY = e.position.y;
        const auto moved = lane.yToPosition (lane.positionToY (from.position) + valueDrag);

        if (juce::isPositiveAndBelow (pressed, (int) lane.points.size()))
        {
            const auto& now = lane.points[(size_t) pressed];
            moveAutomationPoints (lane.playlist.context, lane.parameter, moving, target - now.beat, moved - now.position);
            lane.refreshPoints();
        }

        return true;
    }

    juce::String describe() const override
    {
        if (! juce::isPositiveAndBelow (pressed, (int) lane.points.size()))
            return {};

        const auto& point = lane.points[(size_t) pressed];
        return words::view::valueAt (lane.getValueText (point.position), lane.playlist.describePlace (point.beat));
    }

    const int pressed;
    std::vector<int> moving; // the points that move
    float valueDrag = 0.0f;  // how far it has moved the points up or down, in pixels
    float lastDragY = 0.0f;  // and where the drag was last
};

// The Smart Tool's handle in the middle of a line: dragging up bows the line up, whichever way it goes: a curve below 0 is
// quick at first, which bows a rising line up and a falling one down. It stops where the line still runs from point to point:
// bent further, it would hold at an end.
struct Playlist::AutomationLaneView::BendLine : public PointsDrag
{
    BendLine (AutomationLaneView& l, juce::Point<float> pressedAt, int bent)
        : PointsDrag (l, pressedAt),
          line (bent)
    {
    }

    bool start (const juce::MouseEvent&) override
    {
        gesture.beginStep (lane.playlist.context, words::steps::bend);
        return true;
    }

    // Up and down alone: it bends a line where it is, which has no place in time to take along.
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override { return std::nullopt; }

    bool move (const juce::MouseEvent& e) override
    {
        if (! juce::isPositiveAndBelow (line + 1, (int) before.size()))
            return true;

        const auto& first = before[(size_t) line];
        const auto rising = before[(size_t) line + 1].position > first.position;
        const auto up = (pressPosition.y - e.position.y) / std::max (1.0f, lane.getCurveArea().getHeight());
        const auto bend = first.curve + (rising ? -up : up) * bendPerLaneHeight;
        setAutomationCurve (lane.playlist.context, lane.parameter, line,
                            juce::jlimit (-AutomationPoint::maxBend, AutomationPoint::maxBend, bend));
        lane.refreshPoints();
        return true;
    }

    const int line;
};

// What Draw and Paint share: what either drew before, outside what it draws now, goes back to the points that were there.
struct Playlist::AutomationLaneView::ReplacePoints : public PointsDrag
{
    using PointsDrag::PointsDrag;

    void replaceDrawn (BeatRange drawnRange, std::vector<AutomationPoint> newPoints)
    {
        const auto replaced = drawn.has_value() ? drawn->getUnionWith (drawnRange) : drawnRange;

        for (const auto& point : before)
            if (point.beat >= replaced.getStart() && point.beat <= replaced.getEnd()
                && (point.beat < drawnRange.getStart() || point.beat > drawnRange.getEnd()))
                newPoints.push_back (point);

        std::stable_sort (newPoints.begin(), newPoints.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; });
        replaceAutomationPoints (lane.playlist.context, lane.parameter, replaced, newPoints);
        drawn = replaced;
        lane.refreshPoints();
    }

    std::optional<BeatRange> drawn; // what it has replaced so far
};

// Draw: steps on the grid, or a free line with Alt, from the press.
struct Playlist::AutomationLaneView::DrawPoints : public ReplacePoints
{
    using ReplacePoints::ReplacePoints;

    bool move (const juce::MouseEvent& e) override
    {
        const auto beat = lane.limitBeat (lane.xToBeat (e.position.x));
        const auto drawnPosition = lane.yToPosition (e.position.y);
        std::vector<AutomationPoint> drawnPoints;
        auto& editor = lane.playlist;

        if (editor.getGrid().snap && ! e.mods.isAltDown())
        {
            // A step for each grid cell the mouse passes, at the value it had there: a point at the cell's start, and one at
            // its end, where the next cell's value jumps in.
            const auto cell = editor.snapDown (beat, e.mods);
            steps[cell.inBeats()] = drawnPosition;
            const auto endOf = [&editor] (double cellStart)
            { return editor.getNextGridLine (BeatPosition::fromBeats (cellStart)).inBeats(); };

            // Cells the mouse went past too fast keep the value of the cell before them.
            constexpr double sameLine = 1.0e-6; // in beats

            for (auto i = steps.begin(); i != steps.end() && std::next (i) != steps.end(); ++i)
                for (auto gap = endOf (i->first); gap < std::next (i)->first - sameLine; gap = endOf (gap))
                    i = steps.emplace (gap, i->second).first;

            for (const auto& [cellStart, cellPosition] : steps)
            {
                drawnPoints.push_back ({ lane.limitBeat (BeatPosition::fromBeats (cellStart)), cellPosition });
                drawnPoints.push_back ({ lane.limitBeat (BeatPosition::fromBeats (endOf (cellStart))), cellPosition });
            }
        }
        else
        {
            // A free line: a point wherever the mouse has been, a few pixels apart, by beat.
            const auto minimumGap = BeatDuration::fromBeats (3.0 / editor.getView().pixelsPerBeat);
            stroke.erase (std::remove_if (stroke.begin(), stroke.end(), [beat, minimumGap] (const AutomationPoint& p)
                                          { return std::abs ((p.beat - beat).inBeats()) < minimumGap.inBeats(); }),
                          stroke.end());
            stroke.push_back ({ beat, drawnPosition });
            std::sort (stroke.begin(), stroke.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; });
            drawnPoints = stroke;
        }

        if (drawnPoints.empty())
            return true;

        const BeatRange drawnRange { drawnPoints.front().beat, drawnPoints.back().beat }; // before the points move into the call
        replaceDrawn (drawnRange, std::move (drawnPoints));
        return true;
    }

    std::map<double, float> steps;       // each grid cell's position, by its start in beats
    std::vector<AutomationPoint> stroke; // with Alt: the free line, by beat
};

// Paint: the shape chosen, from where the drag began to the mouse, on the grid unless Alt is held, a cycle a grid step long.
struct Playlist::AutomationLaneView::PaintShape : public ReplacePoints
{
    using ReplacePoints::ReplacePoints;

    bool move (const juce::MouseEvent& e) override
    {
        auto& editor = lane.playlist;
        const auto from = lane.limitBeat (editor.snap (pressBeat, e.mods));
        const auto to = lane.limitBeat (editor.snap (lane.xToBeat (e.position.x), e.mods));
        const auto drawnRange = BeatRange::between (from, to);
        const auto cycle = editor.getGridStepAt (drawnRange.getStart());
        auto shape = drawnRange.isEmpty() ? std::vector<AutomationPoint> { { from, lane.yToPosition (pressPosition.y) } }
                                          : makeAutomationShape (editor.paintShape, drawnRange, cycle, lane.yToPosition (pressPosition.y),
                                                                 lane.yToPosition (e.position.y));
        replaceDrawn (drawnRange, std::move (shape));
        return true;
    }
};

// Select, and the Smart Tool's drag on empty space: the points in a rectangle, with Ctrl added to those selected in the lane
// as it began.
struct Playlist::AutomationLaneView::SelectPoints : public PointsDrag
{
    SelectPoints (AutomationLaneView& l, juce::Point<float> pressedAt, std::vector<int> alreadySelected)
        : PointsDrag (l, pressedAt),
          selectedBefore (std::move (alreadySelected))
    {
    }

    bool move (const juce::MouseEvent& e) override
    {
        lane.rubberBand = juce::Rectangle<float> ({ lane.beatToX (pressBeat), pressPosition.y }, e.position);
        auto inside = e.mods.isCommandDown() ? selectedBefore : std::vector<int>();

        for (int i = 0; i < (int) lane.points.size(); ++i)
            if (lane.rubberBand.contains (lane.beatToX (lane.points[(size_t) i].beat), lane.positionToY (lane.points[(size_t) i].position)))
                inside.push_back (i);

        lane.playlist.selection.selectAutomationPoints (lane.parameter, inside);
        lane.repaint();
        return true;
    }

    const std::vector<int> selectedBefore;
};

// Delete (and right-click, in FL Studio's keymap): the points the pointer passes.
struct Playlist::AutomationLaneView::ErasePoints : public PointsDrag
{
    using PointsDrag::PointsDrag;

    bool move (const juce::MouseEvent& e) override
    {
        lane.refreshPoints();

        if (const auto point = lane.getPointAt (e.position))
        {
            deleteAutomationPoints (lane.playlist.context, lane.parameter, { *point });
            lane.refreshPoints();
        }

        return true;
    }
};

// Zoom: the playlist's own tool, which the lane hands the mouse to.
struct Playlist::AutomationLaneView::ForwardToPlaylist : public TimelineDrag
{
    explicit ForwardToPlaylist (AutomationLaneView& l)
        : lane (l)
    {
    }

    bool move (const juce::MouseEvent& e) override
    {
        lane.playlist.lanesMouseDrag (e.getEventRelativeTo (lane.playlist.lanes.get()));
        return true;
    }

    void finish (const juce::MouseEvent& e) override { lane.playlist.lanesMouseUp (e.getEventRelativeTo (lane.playlist.lanes.get())); }

    AutomationLaneView& lane;
};

//==============================================================================
Playlist::AutomationLaneView::AutomationLaneView (Playlist& p, TrackID t, const ParameterRef& shown)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 10.0),
      playlist (p),
      track (t),
      parameter (shown)
{
    setTitle (words::view::title);
    setOpaque (false); // the playlist's grid shows through
    refreshPoints();
}

void Playlist::AutomationLaneView::tick()
{
    if (! points.empty())
        return;

    if (const auto value = handle.getValue(); ! juce::exactlyEqual (value, shownValue))
    {
        shownValue = value;
        repaint();
    }
}

void Playlist::AutomationLaneView::lookAndFeelChanged()
{
    colour = getTrackHue (colourKey, *this);
    repaint();
}

void Playlist::AutomationLaneView::update (TrackColourKey newColour, bool isCollapsed)
{
    colourKey = newColour;
    colour = getTrackHue (colourKey, *this);
    collapsed = isCollapsed;
    handle = getParameter (playlist.context, parameter);
    travel = handle.getRange();
    shownValue = handle.getValue();

    if (const auto target = getAutomationTarget (playlist.context, parameter))
    {
        kind = target->kind;
        setTitle (words::view::of (describeTarget (*target)));
    }

    refreshPoints();
}

void Playlist::AutomationLaneView::refreshPoints()
{
    readPoints();
    repaint();
}

void Playlist::AutomationLaneView::readPoints()
{
    points = getAutomationPoints (playlist.context, parameter);
    ++playlist.laneReads;

    // The points selected are the playlist's, read once for a pass over the lanes and after this lane's own events
    // (readSelectedPointsIfMoved()), never here for each lane: each read walks the selection and the song's items.
}

//==============================================================================
juce::Rectangle<float> Playlist::AutomationLaneView::getCurveArea() const
{
    // Room for the points' dots at the top and the bottom, above the line under a lane; a collapsed lane shows no points.
    return getLocalBounds().toFloat().withTrimmedBottom (1.0f).reduced (0.0f, collapsed ? 2.0f : LaneTint::selectedPointRadius + 1.0f);
}

float Playlist::AutomationLaneView::positionToY (float position) const
{
    return getYOf (position, getCurveArea());
}

float Playlist::AutomationLaneView::yToPosition (float y) const
{
    // On the parameter's steps (a choice's, a switch's), where it has them.
    const auto area = getCurveArea();
    const auto position = juce::jlimit (0.0f, 1.0f, (area.getBottom() - y) / std::max (1.0f, area.getHeight()));
    return travel.interval > 0.0f ? toControlPosition (travel, fromControlPosition (travel, position)) : position;
}

float Playlist::AutomationLaneView::beatToX (BeatPosition beat) const
{
    return (float) (playlist.getView().beatToX (beat) - getViewOffset());
}

int Playlist::AutomationLaneView::getViewOffset() const
{
    return playlist.lanes->getLocalPoint (this, juce::Point<int>()).x;
}

BeatPosition Playlist::AutomationLaneView::xToBeat (float x) const
{
    return playlist.getView().xToBeat (x + (float) playlist.lanes->getLocalPoint (this, juce::Point<int>()).x);
}

BeatPosition Playlist::AutomationLaneView::limitBeat (BeatPosition beat) const
{
    return BeatPosition::max (BeatPosition(), beat);
}

std::optional<int> Playlist::AutomationLaneView::getPointAt (juce::Point<float> position) const
{
    // The nearest within reach.
    std::optional<int> nearest;
    auto best = LaneTint::grabDistance;

    for (int i = 0; i < (int) points.size(); ++i)
    {
        const auto& point = points[(size_t) i];

        if (const auto distance = position.getDistanceFrom ({ beatToX (point.beat), positionToY (point.position) }); distance <= best)
        {
            best = distance;
            nearest = i;
        }
    }

    return nearest;
}

std::optional<float> Playlist::AutomationLaneView::getPositionAt (BeatPosition beat) const
{
    // On the line as it is drawn, from the points shown.
    const auto values = getAutomationPositions (points, { beat });

    if (values.empty())
        return {};

    return values.front();
}

bool Playlist::AutomationLaneView::isOnLine (juce::Point<float> position) const
{
    // The line as the engine plays it, where the pointer is: it holds the first point's value before it, and the last
    // one's after it. A lane without points shows where its parameter is, which isn't automation.
    if (points.empty())
        return false;

    const auto value = getPositionAt (xToBeat (position.x));
    return value.has_value() && std::abs (positionToY (*value) - position.y) <= LaneTint::grabDistance;
}

int Playlist::AutomationLaneView::getLineUnder (float x) const
{
    for (int i = 0; i + 1 < (int) points.size(); ++i)
        if (x > beatToX (points[(size_t) i].beat) && x < beatToX (points[(size_t) i + 1].beat))
            return i;

    return -1;
}

std::optional<juce::Point<float>> Playlist::AutomationLaneView::getHandle (int line) const
{
    // In the middle of the line, on it as the engine plays it. A flat line doesn't bend, and a collapsed lane edits nothing.
    if (collapsed || line < 0 || line + 1 >= (int) points.size())
        return {};

    const auto& first = points[(size_t) line];
    const auto& second = points[(size_t) line + 1];
    const auto left = beatToX (first.beat), right = beatToX (second.beat);

    if (right - left < minimumBendWidth || std::abs (positionToY (first.position) - positionToY (second.position)) < 1.0f)
        return {};

    const auto x = (left + right) / 2.0f;

    if (const auto value = getPositionAt (xToBeat (x)))
        return juce::Point<float> (x, positionToY (*value));

    return {};
}

std::optional<int> Playlist::AutomationLaneView::getHandleAt (juce::Point<float> position) const
{
    // The Smart Tool's: the handle of the line across the pointer, within reach.
    if (playlist.getTool() != Tool::smart)
        return {};

    const auto line = getLineUnder (position.x);

    if (const auto centre = getHandle (line); centre.has_value() && centre->getDistanceFrom (position) <= LaneTint::grabDistance)
        return line;

    return {};
}

void Playlist::AutomationLaneView::setHovered (int line)
{
    if (line != hovered)
    {
        hovered = line;
        repaint();
    }
}

juce::String Playlist::AutomationLaneView::getValueText (float position) const
{
    return formatParameterText (handle, kind, fromControlPosition (handle.getRange(), position));
}

void Playlist::AutomationLaneView::typeValue (int index)
{
    const juce::ScopeGuard readAfter { [this] { playlist.readSelectedPointsIfMoved(); } }; // the points it selected, shown at once

    refreshPoints();

    if (collapsed || ! juce::isPositiveAndBelow (index, (int) points.size()))
        return;

    auto* parent = TypedField::findParent (*this);

    if (parent == nullptr)
        return;

    // The point selected, alone unless it is one of those selected, which all take the value typed.
    auto& songSelection = playlist.selection;

    if (! songSelection.isSelected (parameter, index))
        songSelection.selectAutomationPoints (parameter, { index });

    const auto indices = songSelection.getSelectedAutomationPoints().indices;
    const auto point = points[(size_t) index];
    const auto centre = juce::Point<int> (roundToNearestInt (beatToX (point.beat)), roundToNearestInt (positionToY (point.position)));

    // Over the point, as wide as the parameter's texts, following the lane as it scrolls. One that has finished, hidden, goes
    // now.
    valueField = std::make_unique<TypedField> (*this);
    const auto target = getAutomationTarget (playlist.context, parameter);
    valueField->setTitle (words::view::valueOf (target.has_value() ? describeTarget (*target) : juce::String()));
    valueField->getTarget = [this, centre] (const juce::Component& in)
    { return in.getLocalArea (this, juce::Rectangle<int> (TypedField::getMinimumWidth(), controlHeight).withCentre (centre)); };
    valueField->getTexts = [this] { return juce::StringArray { getValueText (0.0f), getValueText (1.0f) }; };
    // Typed in the parameter's own units, as its control shows them. A plug-in's value as the plug-in reads it, once its
    // helper has (known bug 166): the lane shows the points as they were meanwhile.
    valueField->onApply = [this, indices] (const juce::String& text)
    {
        parseParameterText (*this, handle, kind, text,
                            [safeThis = juce::Component::SafePointer<AutomationLaneView> (this), typedFor = parameter, indices,
                             project = playlist.context.getProjectNumber()] (std::optional<float> value)
                            {
                                if (safeThis != nullptr && value.has_value() && safeThis->parameter == typedFor
                                    && safeThis->playlist.context.getProjectNumber() == project)
                                    setAutomationPointPositions (safeThis->playlist.context, typedFor, indices,
                                                                 toControlPosition (safeThis->handle.getRange(), *value));
                            });
    };
    valueField->onFinished = [safeThis = juce::Component::SafePointer<AutomationLaneView> (this)]
    {
        juce::MessageManager::callAsync (
            [safeThis]
            {
                if (safeThis != nullptr && safeThis->valueField != nullptr && safeThis->valueField->isFinished())
                    safeThis->valueField = nullptr;
            });
    };

    parent->addAndMakeVisible (*valueField);
    valueField->show (getValueText (point.position));
}

juce::String Playlist::AutomationLaneView::describeHere (juce::Point<float> position) const
{
    if (collapsed)
        return words::hints::collapsed;

    if (const auto point = getPointAt (position))
        return words::hints::point (getValueText (points[(size_t) *point].position));

    switch (playlist.getTool())
    {
        case Tool::smart:
            if (getHandleAt (position).has_value())
                return words::hints::handle;

            if (isOnLine (position))
                return words::hints::line;

            return words::hints::smart;
        case Tool::draw:
            return words::hints::draw;
        case Tool::paint:
            return words::hints::paint (getShapeInSentence (playlist.paintShape));
        case Tool::erase:
            return words::hints::erase;
        case Tool::select:
            return words::hints::select;
        case Tool::zoom:
            return describeTool (Tool::zoom);
        case Tool::slice:
        case Tool::slip:
        case Tool::mute:
        default:
            return words::hints::toolNotHere (describeTool (playlist.getTool()));
    }
}

//==============================================================================
void Playlist::AutomationLaneView::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);

    // A background of its own, over the playlist's grid.
    {
        auto area = getLocalBounds();
        g.setColour (p.surface.withAlpha (LaneTint::background));
        g.fillRect (area);
        g.setColour (p.border);
        g.fillRect (area.removeFromBottom (1));
    }

    // Its dots and its line from the points shown, which its own edits read again at once and the playlist reads again as it
    // hears of the song's changes (Playlist::curvesChanged()): a frame painted before it hears of a change draws both as they
    // were. Where positions are, the curve's area worked out once for the whole paint.
    const auto clip = g.getClipBounds();
    const auto curveArea = getCurveArea();
    const auto yOf = [&curveArea] (float position) { return getYOf (position, curveArea); };
    const auto& timeline = playlist.getView();
    const auto offset = getViewOffset();

    if (points.empty())
    {
        // Without automation, where the parameter is now (as the timer read it), dashed.
        g.setColour (colour.withAlpha (LaneTint::idleLine));
        paintDashes (g, (float) clip.getX(), (float) clip.getRight(), yOf (toControlPosition (travel, shownValue)),
                     std::round (timeline.start.inBeats() * timeline.pixelsPerBeat) + offset);
    }
    else
    {
        // The line as the engine plays it, across what shows, with a wash under it: worked out along the song's own
        // pixels and drawn in the columns that move with the song (TimelineView::getLineSamples()), so that it keeps its
        // shape as the view scrolls, its jumps straight up their beats' columns.
        std::vector<BeatPosition> pointBeats;
        pointBeats.reserve (points.size());

        for (const auto& point : points)
            pointBeats.push_back (point.beat);

        const auto samples = timeline.getLineSamples (clip.getX() + offset, clip.getRight() + offset, pixelsPerValue, pointBeats);
        std::vector<BeatPosition> beats;
        beats.reserve (samples.size());

        for (const auto& sample : samples)
            beats.push_back (sample.beat);

        const auto values = getAutomationPositions (points, beats);
        juce::Path line;

        for (size_t i = 0; i < values.size() && i < samples.size(); ++i)
        {
            const juce::Point<float> at (TimelineView::getColumnMiddle (samples[i].column - offset), yOf (values[i]));

            if (i == 0)
                line.startNewSubPath (at);
            else
                line.lineTo (at);
        }

        // The wash goes down to the line under the lane, past the room kept for the points' dots, so that the lane is filled
        // as a clip fills its row.
        const auto washBottom = (float) getHeight() - 1.0f;
        const auto left = line.getBounds().getX(), right = line.getBounds().getRight();
        auto wash = line;
        wash.lineTo (right, washBottom);
        wash.lineTo (left, washBottom);
        wash.closeSubPath();
        g.setColour (colour.withAlpha (LaneTint::wash));
        g.fillPath (wash);
        g.setColour (colour);
        g.strokePath (line, juce::PathStrokeType (GraphTint::curveWidth));

        if (collapsed)
            return;

        // The points: selected ones larger, in the text color with an accent ring, which every track's color shows; selected as
        // the playlist read the selection last (Playlist::selectedPoints).
        const auto& selected = playlist.selectedPoints;
        const auto isSelected = [&selected, this] (int index)
        {
            return selected.parameter == parameter
                   && std::find (selected.indices.begin(), selected.indices.end(), index) != selected.indices.end();
        };

        for (int i = 0; i < (int) points.size(); ++i)
        {
            // On the line, in its point's column; those far from what is being painted, skipped first.
            const auto column = timeline.beatToColumn (points[(size_t) i].beat) - offset;

            if (const auto reach = (int) std::ceil (LaneTint::selectedPointRadius) + 1;
                column < clip.getX() - reach || column > clip.getRight() + reach)
                continue;

            const juce::Point<float> centre (TimelineView::getColumnMiddle (column), yOf (points[(size_t) i].position));
            const auto chosen = isSelected (i);
            const auto radius = chosen ? LaneTint::selectedPointRadius : LaneTint::pointRadius;
            const auto dot = juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (centre);

            if (! dot.intersects (clip.toFloat()))
                continue;

            g.setColour (chosen ? p.text : colour);
            g.fillEllipse (dot);
            g.setColour (chosen ? p.accent : p.background);
            g.drawEllipse (dot, chosen ? LaneTint::selectedRing : 1.0f);
        }

        // The Smart Tool's bend handle, on the line under the mouse: hollow, and filled while it bends the line.
        const auto bent = getLineBent();
        const auto bending = bent >= 0;

        if (playlist.getTool() == Tool::smart && (bending || ! isHeld()))
        {
            if (const auto centre = getHandle (bending ? bent : hovered))
            {
                const auto ring =
                    juce::Rectangle<float> (LaneTint::handleRadius * 2.0f, LaneTint::handleRadius * 2.0f).withCentre (*centre);
                g.setColour (bending ? colour : p.background);
                g.fillEllipse (ring);
                g.setColour (colour);
                g.drawEllipse (ring, GraphTint::curveWidth);
            }
        }
    }

    if (! rubberBand.isEmpty())
    {
        g.setColour (p.accent.withAlpha (0.15f));
        g.fillRect (rubberBand);
        g.setColour (p.accent);
        g.drawRect (rubberBand, 1.0f);
    }
}

//==============================================================================
void Playlist::AutomationLaneView::mouseMove (const juce::MouseEvent& e)
{
    if (collapsed)
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        setDescription (describeHere (e.position));
        setTooltip ({});
        return;
    }

    // The Smart Tool shows the handle of the line under the mouse; a point, or the line, can be grabbed.
    const auto smart = playlist.getTool() == Tool::smart;
    const auto point = getPointAt (e.position);
    setHovered (smart ? getLineUnder (e.position.x) : -1);
    const auto onHandle = smart && ! point.has_value() && getHandleAt (e.position).has_value();
    const auto onLine = smart && ! point.has_value() && ! onHandle && isOnLine (e.position);
    setMouseCursor (point.has_value() || onLine ? juce::MouseCursor::DraggingHandCursor
                    : onHandle                  ? juce::MouseCursor::UpDownResizeCursor
                    : smart                     ? juce::MouseCursor::NormalCursor
                                                : juce::MouseCursor::CrosshairCursor);
    setDescription (describeHere (e.position));
    setTooltip (point.has_value() ? getValueText (points[(size_t) *point].position) : juce::String());
}

void Playlist::AutomationLaneView::mouseExit (const juce::MouseEvent&)
{
    setHovered (-1);
}

void Playlist::AutomationLaneView::mouseDown (const juce::MouseEvent& e)
{
    const juce::ScopeGuard readAfter { [this] { playlist.readSelectedPointsIfMoved(); } }; // the points it selected, shown at once
    const SongSelection::ByPointer byPointer (playlist.selection);

    gesture = nullptr;
    refreshPoints();
    pressed = -1;
    clickSelectsAlone = clickAddsPoint = false;

    // Of clicks in a row on one spot, only the first adds a point, which stays known until another press: the double-click, and
    // JUCE calls a third click one too, leaves it.
    const auto isFirst = e.getNumberOfClicks() < 2;

    if (isFirst)
        addedByClick.reset();

    rubberBand = {};

    if (! playlist.context.hasProject())
        return;

    beginDragAutoRepeat (TimelineEditor::autoRepeatInterval); // the time line goes on scrolling while the mouse rests past an edge

    // A collapsed lane only shows its line: its menu, or a double-click to expand it.
    if (collapsed)
    {
        if (e.mods.isPopupMenu())
            playlist.showLaneMenu (track, parameter);

        return;
    }

    gesture = std::make_unique<TimelineGesture>();
    gesture->startPosition = e.getPosition();
    gesture->startBeat = xToBeat (e.position.x);
    gesture->selectionAtPress = SelectionAtPress::take (playlist.context);
    const auto& atPress = gesture->selectionAtPress->points;
    auto selectedBefore = atPress.parameter == parameter ? atPress.indices : std::vector<int>(); // for Select with Ctrl
    const auto point = getPointAt (e.position);

    if (e.mods.isPopupMenu())
    {
        // In FL Studio's keymap, right-click deletes, as it deletes clips: this point and those the mouse moves on to (and
        // Shift+right-click shows the menu).
        if (playlist.getCommands().getKeymap().rightClickDeletes && ! e.mods.isShiftDown() && point.has_value())
        {
            gesture->beginStep (playlist.context, words::steps::deletePoints);
            gesture->begin (std::make_unique<ErasePoints> (*this, e.position));
            gesture->move (e);
            return;
        }

        gesture = nullptr;

        if (point.has_value())
        {
            // A point's menu, its value typed first, as Ableton Live's Edit Value and FL Studio's Type in value... are: the
            // point selected first (alone, unless it is one of those selected), as a clip's menu selects its clip.
            if (! playlist.selection.isSelected (parameter, *point))
                playlist.selection.selectAutomationPoints (parameter, { *point });

            playlist.pointPressed = std::pair (parameter, *point);
            playlist.showLaneMenu (track, parameter, true);
        }
        else
        {
            playlist.showLaneMenu (track, parameter);
        }

        return;
    }

    switch (playlist.getTool())
    {
        case Tool::erase:
            gesture->beginStep (playlist.context, words::steps::deletePoints);
            gesture->begin (std::make_unique<ErasePoints> (*this, e.position));
            gesture->move (e);
            return;
        case Tool::select:
            gesture->begin (std::make_unique<SelectPoints> (*this, e.position, std::move (selectedBefore)));
            return;
        case Tool::paint:
            gesture->beginStep (playlist.context, words::steps::draw);
            gesture->begin (std::make_unique<PaintShape> (*this, e.position));
            gesture->move (e);
            return;
        case Tool::zoom:
            gesture->begin (std::make_unique<ForwardToPlaylist> (*this));
            playlist.lanesMouseDown (e.getEventRelativeTo (playlist.lanes.get()));
            return;
        case Tool::slice:
        case Tool::slip:
        case Tool::mute:
            gesture = nullptr;
            return;
        case Tool::smart:
        case Tool::draw:
        default:
            break;
    }

    if (point.has_value())
    {
        pressPoint (*point, e);
        return;
    }

    if (playlist.getTool() == Tool::smart)
    {
        // The handle in the middle of the line bends it; a press on the line puts a point there; anywhere else, a click
        // adds a point and a drag selects.
        if (const auto line = getHandleAt (e.position))
        {
            gesture->propose (std::make_unique<BendLine> (*this, e.position, *line));
            repaint();
        }
        else if (isFirst && isOnLine (e.position))
        {
            pullPointFrom (e);
        }
        else
        {
            clickAddsPoint = isFirst;
            gesture->propose (std::make_unique<SelectPoints> (*this, e.position, std::move (selectedBefore)));
        }

        return;
    }

    // Draw: steps on the grid, or a free line with Alt, from here.
    gesture->beginStep (playlist.context, words::steps::draw);
    gesture->begin (std::make_unique<DrawPoints> (*this, e.position));
    gesture->move (e);
}

bool Playlist::AutomationLaneView::isHeld() const
{
    return gesture != nullptr && gesture->isActive();
}

int Playlist::AutomationLaneView::getLineBent() const
{
    const auto* bend = isHeld() ? dynamic_cast<const BendLine*> (gesture->getDrag()) : nullptr;
    return bend != nullptr ? bend->line : -1;
}

void Playlist::AutomationLaneView::pressPoint (int index, const juce::MouseEvent& e)
{
    // Selected (Ctrl adds it to those selected, or takes it out), and moved with the others selected once it drags.
    const auto& mods = e.mods;
    auto& songSelection = playlist.selection;
    const auto alreadySelected = songSelection.isSelected (parameter, index);

    if (mods.isCommandDown())
    {
        auto indices = songSelection.getSelectedAutomationPoints().indices;

        if (songSelection.getSelectedAutomationPoints().parameter != parameter)
            indices.clear();

        if (alreadySelected)
            indices.erase (std::remove (indices.begin(), indices.end(), index), indices.end());
        else
            indices.push_back (index);

        songSelection.selectAutomationPoints (parameter, indices);
    }
    else if (! alreadySelected)
    {
        songSelection.selectAutomationPoints (parameter, { index });
    }
    else
    {
        clickSelectsAlone = true;
    }

    pressed = index;
    playlist.pointPressed = std::pair (parameter, index); // the one Type a Value... types over
    gesture->propose (std::make_unique<MovePoints> (*this, e.position, index));
}

void Playlist::AutomationLaneView::pullPointFrom (const juce::MouseEvent& e)
{
    // A new point, as Studio One's arrow makes one: on the grid unless Alt is held, at the line's value there, so that
    // nothing changes until it moves. With a point already there on the grid, the press takes that one instead.
    const auto beat = limitBeat (playlist.snap (xToBeat (e.position.x), e.mods));

    for (int i = (int) points.size(); --i >= 0;)
    {
        if (std::abs ((points[(size_t) i].beat - beat).inBeats()) < 1.0e-6)
        {
            pressPoint (i, e);
            return;
        }
    }

    gesture->beginStep (playlist.context, words::steps::addPoint);
    const auto index =
        addAutomationPoint (playlist.context, parameter, { beat, getPositionAt (beat).value_or (yToPosition (e.position.y)) });
    refreshPoints();

    if (index < 0)
    {
        gesture->begin (nullptr); // none was added: the press does nothing more
        return;
    }

    playlist.selection.selectAutomationPoints (parameter, { index });
    pressed = addedByClick.emplace (index);
    gesture->propose (std::make_unique<MovePoints> (*this, e.position, index));
}

void Playlist::AutomationLaneView::mouseDrag (const juce::MouseEvent& e)
{
    const juce::ScopeGuard readAfter { [this] { playlist.readSelectedPointsIfMoved(); } }; // the points it selected, shown at once
    const SongSelection::ByPointer byPointer (playlist.selection);

    if (gesture == nullptr || ! gesture->startIfFarEnough (e))
        return;

    // Then where what it moves is now, for the hint bar; the playlist's own tools say theirs.
    const auto moveDrag = [this] (const juce::MouseEvent& at)
    {
        if (gesture == nullptr)
            return;

        gesture->move (at);

        if (const auto readout = gesture->describe(); readout.isNotEmpty())
            playlist.setDragReadout (readout);
    };

    // Past an edge of what shows of the lane, the time line scrolls along, and the drag goes on from what is under the pointer
    // then (while the display's frames come, a frame scrolls, and moves the drag again), as the playlist's own drags do.
    if (const auto directions = gesture->getAutoScrollDirections())
        playlist.autoScroll (e, getShownTimeline (*this).toNearestInt(), *directions,
                             [this, moveDrag] (const juce::MouseEvent* again)
                             {
                                 if (again != nullptr)
                                 {
                                     const juce::ScopeGuard readAgain { [this] { playlist.readSelectedPointsIfMoved(); } };
                                     const SongSelection::ByPointer byPointerAgain (playlist.selection);
                                     moveDrag (*again);
                                 }

                                 return gesture != nullptr && gesture->getAutoScrollDirections().has_value();
                             });

    moveDrag (e);
}

void Playlist::AutomationLaneView::mouseUp (const juce::MouseEvent& e)
{
    const juce::ScopeGuard readAfter { [this] { playlist.readSelectedPointsIfMoved(); } }; // the points it selected, shown at once
    const SongSelection::ByPointer byPointer (playlist.selection);

    if (gesture != nullptr && gesture->isPending())
    {
        if (clickAddsPoint)
            addPointAt (e.position, e.mods); // a click on empty space
        else if (clickSelectsAlone && pressed >= 0)
            playlist.selection.selectAutomationPoints (parameter, { pressed });
    }
    else if (gesture != nullptr)
    {
        gesture->finish (e); // Zoom: the playlist's mouse goes up
    }

    gesture = nullptr; // its step is done
    rubberBand = {};
    playlist.setDragReadout ({});
    refreshPoints();
    setHovered (playlist.getTool() == Tool::smart && getLocalBounds().contains (e.getPosition()) ? getLineUnder (e.position.x) : -1);
}

bool Playlist::AutomationLaneView::cancelDrag()
{
    const juce::ScopeGuard readAfter { [this] { playlist.readSelectedPointsIfMoved(); } }; // the points it selected, shown at once

    if (! isHeld())
        return false;

    if (dynamic_cast<const ForwardToPlaylist*> (gesture->getDrag()) != nullptr)
    {
        gesture = nullptr;
        return false; // the playlist's own gesture, which it takes back
    }

    gesture->cancel (playlist.context); // whatever was selected, a device or clips as much as points, as it was
    gesture = nullptr;
    clickSelectsAlone = false;
    rubberBand = {};
    playlist.setDragReadout ({});
    refreshPoints();
    return true;
}

void Playlist::AutomationLaneView::addPointAt (juce::Point<float> position, const juce::ModifierKeys& mods)
{
    if (! playlist.context.hasProject())
        return;

    {
        const SongGesture step (playlist.context, words::steps::addPoint);
        const auto beat = limitBeat (playlist.snap (xToBeat (position.x), mods));
        const auto index = addAutomationPoint (playlist.context, parameter, { beat, yToPosition (position.y) });

        if (index >= 0)
        {
            playlist.selection.selectAutomationPoints (parameter, { index });
            addedByClick = index;
        }
    }

    refreshPoints();
}

void Playlist::AutomationLaneView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const juce::ScopeGuard readAfter { [this] { playlist.readSelectedPointsIfMoved(); } }; // the points it selected, shown at once
    const SongSelection::ByPointer byPointer (playlist.selection);

    if (collapsed)
    {
        playlist.setLaneCollapsed (track, parameter, false);
        return;
    }

    if (playlist.getTool() != Tool::smart && playlist.getTool() != Tool::draw)
        return;

    // The press that came with it does nothing more when the mouse goes up.
    gesture = nullptr;
    clickSelectsAlone = false;

    // A point goes; a bent line straightens at its handle. A double-click on empty space, or on the line, adds a point, as its
    // first click did: it doesn't take away what that click added, which made two undo steps for nothing (known bug 56 until
    // 2026-11-14).
    refreshPoints();

    if (const auto point = getPointAt (e.position); point.has_value() && point == addedByClick)
    {
        // the click's point stays, selected
    }
    else if (point.has_value())
    {
        deleteAutomationPoints (playlist.context, parameter, { *point });
        playlist.selection.selectAutomationPoints (parameter, {});
    }
    else if (const auto line = getHandleAt (e.position))
    {
        const SongGesture step (playlist.context, words::steps::straighten);
        setAutomationCurve (playlist.context, parameter, *line, 0.0f);
    }

    refreshPoints();
}

//==============================================================================
Playlist::AutomationLaneHeader::AutomationLaneHeader (Playlist& p, TrackID t, const ParameterRef& shown)
    : playlist (p),
      track (t),
      parameter (shown)
{
    // It fills itself in opaque colours (paint()), so that what is behind it needn't repaint with it.
    setOpaque (true);
    setDescription (words::header::description);

    // The header handles clicks on the name.
    nameLabel.setFont (juce::FontOptions (TextSize::body));
    nameLabel.setInterceptsMouseClicks (false, false);
    parameterButton.setTooltip (words::header::parameterTip);
    parameterButton.onClick = [this] { showParameterMenu(); };
    modeButton.setTooltip (words::header::modeTip);
    modeButton.onClick = [this] { showModeMenu(); };

    for (auto* c : std::initializer_list<juce::Component*> { &parameterButton, &modeButton })
    {
        c->setMouseClickGrabsKeyboardFocus (false);
        addAndMakeVisible (c);
    }

    addAndMakeVisible (nameLabel);
}

void Playlist::AutomationLaneHeader::setStripRuns (StripRuns newRuns)
{
    if (std::exchange (runs, newRuns) != newRuns)
        repaint();
}

void Playlist::AutomationLaneHeader::update (const TrackRow& shown, const LaneRow& lane)
{
    row = shown;
    runs = lane.runs;
    collapsed = lane.collapsed;
    const auto target = getAutomationTarget (playlist.context, parameter);
    automated = target.has_value() && target->automated;
    const auto name = target.has_value() ? describeTarget (*target) : juce::String (words::header::noTarget);
    nameLabel.setText (name, juce::dontSendNotification);
    nameLabel.setVisible (automated);
    parameterButton.setButtonText (name);
    parameterButton.setTitle (words::header::parameterTitle (name));
    parameterButton.setVisible (! automated);
    setTitle (words::header::laneTitle (name));

    const auto mode = getAutomationMode (playlist.context, track);
    modeButton.setButtonText (getAutomationModeName (mode));
    modeButton.setTitle (words::header::modeTitle (getAutomationModeName (mode)));
    updateColours();
    resized();
    repaint();
}

void Playlist::AutomationLaneHeader::updateColours()
{
    // A mode that writes stands out, as an armed track does.
    const auto& p = getPalette (*this);
    const auto mode = getAutomationMode (playlist.context, track);
    modeButton.setColour (juce::TextButton::textColourOffId, mode == AutomationMode::read ? p.textMuted : p.danger);
    nameLabel.setColour (juce::Label::textColourId, p.text);
}

void Playlist::AutomationLaneHeader::paint (juce::Graphics& g)
{
    // On the panel's surface, as its track's header, its line after the columns whose marks run on into the row below, and
    // the track's mark and its folders' rails running on down its left.
    const auto& p = getPalette (*this);
    g.fillAll (p.surface);
    g.setColour (p.border);
    g.fillRect (getLocalBounds().withTrimmedLeft (runs.intoBelow * TrackStrip::indent).removeFromBottom (1));
    paintTrackStrips (g, *this, row, runs);
}

void Playlist::AutomationLaneHeader::resized()
{
    // Its name lined up with its track's; a collapsed lane has room for its name only.
    auto area = getLocalBounds()
                    .withTrimmedLeft (getTrackStripsWidth (row) + Space::s)
                    .withTrimmedRight (Space::xs)
                    .withTrimmedBottom (resizeEdgeHeight);
    auto top = area.removeFromTop (std::min (area.getHeight(), controlHeight));
    modeButton.setVisible (! collapsed);

    if (! collapsed)
    {
        modeButton.setBounds (top.removeFromRight (modeButtonWidth).reduced (0, 2));
        top.removeFromRight (Space::xs);
    }

    nameLabel.setBounds (top);

    // The button only as wide as its text, so that the rest of the header takes double-clicks.
    const auto buttonArea = top.reduced (0, 2);
    parameterButton.changeWidthToFitText (buttonArea.getHeight());
    parameterButton.setBounds (buttonArea.withWidth (std::min (buttonArea.getWidth(), parameterButton.getWidth())));
}

bool Playlist::AutomationLaneHeader::isOnResizeEdge (juce::Point<int> position) const
{
    return position.y >= getHeight() - resizeEdgeHeight;
}

void Playlist::AutomationLaneHeader::mouseMove (const juce::MouseEvent& e)
{
    playlist.pointerMovedOnHeaders (e);
    setMouseCursor (isOnResizeEdge (e.getPosition()) ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
}

void Playlist::AutomationLaneHeader::mouseDown (const juce::MouseEvent& e)
{
    resizing = false;

    if (e.mods.isPopupMenu())
    {
        playlist.showLaneMenu (track, parameter);
        return;
    }

    if (isOnResizeEdge (e.getPosition()))
    {
        resizing = true;
        heightAtDragStart = getHeight();
    }
}

void Playlist::AutomationLaneHeader::mouseDrag (const juce::MouseEvent& e)
{
    if (! resizing)
        return;

    // View state, without undo steps; shown at once. Halfway between a collapsed row and the shortest lane, it snaps to
    // one or the other, as a track does (TrackHeights.h).
    const auto height = heightAtDragStart + e.getDistanceFromDragStartY();
    const auto collapse = height < (TrackHeight::collapsed + AutomationLane::minHeight) / 2;

    if (! collapse)
        setAutomationLaneHeight (playlist.context, parameter, height);

    if (collapse != collapsed)
        playlist.setLaneCollapsed (track, parameter, collapse);

    playlist.refreshLanes();
}

void Playlist::AutomationLaneHeader::mouseUp (const juce::MouseEvent&)
{
    resizing = false;
}

void Playlist::AutomationLaneHeader::focusOfChildComponentChanged (FocusChangeType cause)
{
    // The Tab key gave one of its buttons the keys: the lane scrolls into view (only those in view have components).
    if (cause == focusChangedByTabKey && hasKeyboardFocus (true))
        playlist.focusedByKeys (track, parameter);
}

void Playlist::AutomationLaneHeader::mouseDoubleClick (const juce::MouseEvent& e)
{
    // As a track's header: where the last one was, it is for the row that one was for; else the bottom edge resets the height,
    // and anywhere else the lane collapses or expands.
    if (playlist.putBackLastFolded (e))
        return;

    if (isOnResizeEdge (e.getPosition()))
    {
        setAutomationLaneHeight (playlist.context, parameter, AutomationLane::defaultHeight);
        playlist.refreshLanes();
    }
    else
    {
        playlist.setLaneCollapsed (track, parameter, ! collapsed);
    }
}

void Playlist::AutomationLaneHeader::showParameterMenu()
{
    // The track's parameters, a submenu for each of its devices (and in it, for each of its groups, such as a drum sampler's
    // pads), the one shown ticked. Choosing one shows it here.
    juce::PopupMenu menu;
    juce::PopupMenu devicePart, groupPart;
    juce::String device, group;
    auto groupShown = false;
    auto& projectContext = playlist.context;
    const auto shown = parameter;

    const auto addGroup = [&devicePart, &groupPart, &group, &groupShown]
    {
        if (groupPart.getNumItems() > 0)
            devicePart.addSubMenu (group, groupPart, true, nullptr, groupShown);

        groupPart = {};
        groupShown = false;
    };

    const auto addDevice = [&menu, &devicePart, &device, &addGroup]
    {
        addGroup();

        if (devicePart.getNumItems() > 0)
            menu.addSubMenu (device, devicePart);

        devicePart = {};
    };

    for (const auto& target : getAutomationTargets (projectContext, track))
    {
        if (target.deviceName != device)
        {
            addDevice();
            device = target.deviceName;
            group = {};
        }

        if (target.group != group)
        {
            addGroup();
            group = target.group;
        }

        const auto chosen = target.parameter;
        auto item = juce::PopupMenu::Item (target.name)
                        .setTicked (chosen == shown)
                        .setAction ([&projectContext, shown, chosen] { setAutomationLaneParameter (projectContext, shown, chosen); });

        if (group.isEmpty())
        {
            devicePart.addItem (std::move (item));
        }
        else
        {
            groupShown = groupShown || chosen == shown;
            groupPart.addItem (std::move (item));
        }
    }

    addDevice();
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&parameterButton));
}

void Playlist::AutomationLaneHeader::showModeMenu()
{
    juce::PopupMenu menu;
    auto& projectContext = playlist.context;
    const auto id = track;
    const auto current = getAutomationMode (projectContext, id);

    for (const auto mode : { AutomationMode::read, AutomationMode::touch, AutomationMode::latch, AutomationMode::write })
        menu.addItem (juce::PopupMenu::Item (getAutomationModeName (mode))
                          .setTicked (mode == current)
                          .setAction ([&projectContext, id, mode] { setAutomationMode (projectContext, id, mode); }));

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&modeButton));
}

//==============================================================================
void Playlist::showLaneMenu (TrackID track, const ParameterRef& parameter, bool onPoint)
{
    // At the mouse, and named as the playlist's, which the window it opens in is found by.
    makeLaneMenu (track, parameter, onPoint).showMenuAsync (getContextMenuOptions (*this));
}

juce::PopupMenu Playlist::makeLaneMenu (TrackID track, const ParameterRef& parameter, bool onPoint)
{
    auto& projectContext = context;
    const juce::Component::SafePointer<Playlist> safeThis (this);
    juce::PopupMenu menu;

    // On a point: its value typed, first, as Ableton Live's Edit Value and FL Studio's Type in value... are.
    if (onPoint)
    {
        addCommandItems (menu, getCommands(), { "automation.typeValue" });
        menu.addSeparator();
    }

    // Collapsing it, as its chevron does; and taking it away, with its automation if it has some (an undo brings both
    // back): automation never hides.
    auto collapsed = false;

    if (const auto row = getRowOf (track); row >= 0)
        for (const auto& lane : rows[(size_t) row].lanes)
            if (lane.lane.parameter == parameter)
                collapsed = lane.collapsed;

    menu.addItem (collapsed ? words::menu::expandLane : words::menu::collapseLane,
                  [safeThis, track, parameter, collapsed]
                  {
                      if (safeThis != nullptr)
                          safeThis->setLaneCollapsed (track, parameter, ! collapsed);
                  });
    menu.addItem (getAutomationPoints (projectContext, parameter).empty() ? words::menu::removeLane : words::menu::deleteAutomation,
                  [&projectContext, parameter] { removeAutomationLane (projectContext, parameter); });
    menu.addSeparator();

    // The shape Paint draws in every lane.
    juce::PopupMenu shapes;

    for (const auto shape : { AutomationShape::sine, AutomationShape::triangle, AutomationShape::square, AutomationShape::sawUp,
                              AutomationShape::sawDown, AutomationShape::line })
        shapes.addItem (juce::PopupMenu::Item (getShapeName (shape))
                            .setTicked (shape == paintShape)
                            .setAction (
                                [safeThis, shape]
                                {
                                    if (safeThis != nullptr)
                                        safeThis->paintShape = shape;
                                }));

    menu.addSubMenu (words::menu::shapeForPaint, shapes);

    juce::PopupMenu modes;
    const auto current = getAutomationMode (projectContext, track);

    for (const auto mode : { AutomationMode::read, AutomationMode::touch, AutomationMode::latch, AutomationMode::write })
        modes.addItem (juce::PopupMenu::Item (getAutomationModeName (mode))
                           .setTicked (mode == current)
                           .setAction ([&projectContext, track, mode] { setAutomationMode (projectContext, track, mode); }));

    menu.addSubMenu (words::menu::mode, modes);
    menu.addSeparator();
    addCommandItems (menu, getCommands(), { "edit.delete", "edit.duplicate" });
    return menu;
}

Playlist::AutomationLaneView* Playlist::findLaneView (const ParameterRef& parameter) const
{
    for (auto [key, lane] : shownLanes)
        if (key.parameter == parameter)
            return lane.view.get();

    return nullptr;
}

Playlist::AutomationLaneView* Playlist::findLaneView (TrackID track, const ParameterRef& parameter) const
{
    const auto* lane = shownLanes.find ({ track, parameter });
    return lane != nullptr ? lane->view.get() : nullptr;
}

std::size_t Playlist::LaneKeyHash::operator() (const LaneKey& key) const noexcept
{
    return std::hash<TrackID>() (key.track) ^ (std::hash<DeviceID>() (key.parameter.device) * 31u)
           ^ (std::size_t) key.parameter.parameter.hash();
}

std::optional<std::pair<TrackID, ParameterRef>> Playlist::findShownLaneOf (const ParameterRef& parameter) const
{
    // A lane of the parameter that shows, not hidden (Shrink Other Tracks) or collapsed to its line, in view or not.
    for (const auto& row : rows)
        for (const auto& lane : row.lanes)
            if (lane.lane.parameter == parameter && lane.height > 0 && ! lane.collapsed)
                return std::pair (row.track.id, parameter);

    return std::nullopt;
}

bool Playlist::canTypeAutomationValue() const
{
    // Points selected in a lane that shows them, not collapsed to its line; in view or not, as the field scrolls it into view.
    const auto selected = selection.getSelectedAutomationPoints();
    return isShowing() && ! selected.indices.empty() && findShownLaneOf (selected.parameter).has_value();
}

void Playlist::typeAutomationValue()
{
    if (! canTypeAutomationValue())
        return;

    // Over the point pressed or right-clicked last, if it is one of those selected, else the first of them.
    const auto selected = selection.getSelectedAutomationPoints();
    auto index = *std::min_element (selected.indices.begin(), selected.indices.end());

    if (pointPressed.has_value() && pointPressed->first == selected.parameter
        && std::find (selected.indices.begin(), selected.indices.end(), pointPressed->second) != selected.indices.end())
        index = pointPressed->second;

    // Its lane in view first: only the lanes in view have components (layOutLanes()).
    const auto lane = findShownLaneOf (selected.parameter);

    if (const auto row = getRowOf (lane->first); row >= 0)
        if (const auto* laneRow = findLaneRow (lane->first, lane->second))
            scrollToShowSpan (rows[(size_t) row], laneRow->top, laneRow->height);

    if (auto* laneView = findLaneView (lane->first, lane->second))
        laneView->typeValue (index);
}

juce::TextEditor* Playlist::getAutomationValueField() const
{
    for (auto [key, lane] : shownLanes)
        if (lane.view->valueField != nullptr && ! lane.view->valueField->isFinished())
            return lane.view->valueField.get();

    return nullptr;
}

//==============================================================================
void Playlist::refreshLanes()
{
    for (auto& row : rows)
    {
        row.lanes.clear();

        for (const auto& lane : getAutomationLanes (context, row.track.id))
            row.lanes.push_back ({ lane });
    }

    rebuildLanes();
    layOutRows();
    updateLanes();
    updateCollapseAllButton();
    noteLanes();
}

void Playlist::curvesChanged (const ChangedItems<ParameterRef>& curves)
{
    // The lanes of the curves named read their points again, and no other. Which lanes show changes only where a curve came or
    // went (a parameter with automation always shows a lane, and a lane kept for none may go with its automation:
    // getAutomationLanes()), and where a lane's header shows automation where it showed none, or the other way: there the rows'
    // lanes are read again, as for a change of any curve.
    if (curves.any)
    {
        trackHeightChanged();
        return;
    }

    const auto hasLaneRow = [this] (const ParameterRef& parameter)
    {
        return std::any_of (rows.begin(), rows.end(),
                            [&parameter] (const Row& row)
                            {
                                return std::any_of (row.lanes.begin(), row.lanes.end(),
                                                    [&parameter] (const LaneRow& lane) { return lane.lane.parameter == parameter; });
                            });
    };

    auto lanesChanged = false;

    for (const auto& parameter : curves.named)
    {
        if (! hasLaneRow (parameter))
        {
            lanesChanged = true;
        }
        else if (auto* laneView = findLaneView (parameter))
        {
            const auto had = ! laneView->points.empty();
            laneView->refreshPoints();
            lanesChanged = lanesChanged || ! had || laneView->points.empty();
        }
        else if (getAutomationPoints (context, parameter).empty())
        {
            lanesChanged = true;
        }
    }

    // The points selected, by their keys in the curves, at other indices where a curve changed (an Undo, a point added or
    // deleted before one) though the selection didn't.
    readSelectedPointsIfMoved();

    if (lanesChanged)
        trackHeightChanged();
}

void Playlist::readLanesPoints()
{
    for (auto [key, lane] : shownLanes)
        lane.view->refreshPoints();

    readSelectedPointsIfMoved();
}

void Playlist::noteLanes()
{
    // A lane shown since the last time scrolls into view (as Automate shows one from a control in the mixer); the
    // lanes of a project just opened don't.
    std::vector<ParameterRef> now;
    std::optional<size_t> rowOfNewLane;

    for (size_t i = 0; i < rows.size(); ++i)
    {
        for (const auto& lane : rows[i].lanes)
        {
            now.push_back (lane.lane.parameter);

            if (knownLanes.has_value() && ! rowOfNewLane.has_value()
                && std::find (knownLanes->begin(), knownLanes->end(), lane.lane.parameter) == knownLanes->end())
                rowOfNewLane = i;
        }
    }

    knownLanes = std::move (now);
    std::vector<TrackID> shown;

    for (const auto& row : rows)
        shown.push_back (row.track.id);

    const auto rowsBefore = std::exchange (knownRows, std::move (shown));

    if (! rowOfNewLane.has_value())
        return;

    // On a track Shrink Other Tracks made small, that track is as tall as it was too, or the lane would have no height; not on
    // one that wasn't shown either, until its folder opened.
    if (const auto track = rows[*rowOfNewLane].track.id;
        isShrunk (track) && std::find (rowsBefore.begin(), rowsBefore.end(), track) != rowsBefore.end())
    {
        keptTall.push_back (track);
        layOutRowsInPlace();
    }

    scrollToShow ((int) *rowOfNewLane);
}

void Playlist::rebuildLanes()
{
    // The components of lanes that still show are kept, and those of lanes that went go, in use or not; layOutLanes() makes
    // those of the lanes that come into view.
    shownLanes.dropIf ([this] (const LaneKey& key, const ShownLane&) { return findLaneRow (key.track, key.parameter) == nullptr; });
}

const Playlist::LaneRow* Playlist::findLaneRow (TrackID track, const ParameterRef& parameter) const
{
    if (const auto row = getRowOf (track); row >= 0)
        for (const auto& lane : rows[(size_t) row].lanes)
            if (lane.lane.parameter == parameter)
                return &lane;

    return nullptr;
}

void Playlist::layOutLanes (const ItemsInView& inView)
{
    // Only the lanes in view have components, as the track headers (layOutHeaders()), and one more at either end; those of lanes
    // that left go, but not while they are in use: a value being typed over a point, a point dragged while the view scrolls.
    const auto isInView = [this, &inView] (const LaneKey& key)
    {
        const auto row = getRowOf (key.track);

        if (row < 0)
            return false;

        const auto& laneRows = rows[(size_t) row].lanes;

        for (size_t j = 0; j < laneRows.size(); ++j)
            if (laneRows[j].lane.parameter == key.parameter)
                return (bool) inView.lanes[(size_t) row][j];

        return false;
    };

    shownLanes.dropUnwanted (isInView,
                             [] (const LaneKey&, const ShownLane& lane)
                             {
                                 return lane.header->hasKeyboardFocus (true) || lane.header->isMouseButtonDown (true)
                                        || lane.view->hasKeyboardFocus (true) || lane.view->isMouseButtonDown (true);
                             });

    // A lane's made as it comes into view shows it as it is, and nothing of another.
    for (size_t r = 0; r < rows.size(); ++r)
    {
        const auto& row = rows[r];

        for (size_t j = 0; j < row.lanes.size(); ++j)
        {
            const auto& lane = row.lanes[j];

            if (! inView.lanes[r][j])
                continue;

            shownLanes.keepOrMake ({ row.track.id, lane.lane.parameter }, making,
                                   [&]
                                   {
                                       auto made = std::make_unique<ShownLane>();
                                       made->header = std::make_unique<AutomationLaneHeader> (*this, row.track.id, lane.lane.parameter);
                                       made->view = std::make_unique<AutomationLaneView> (*this, row.track.id, lane.lane.parameter);
                                       made->header->update (row.track, lane);
                                       made->view->update (row.track.colour, lane.collapsed);
                                       return made;
                                   });
        }
    }

    readSelectedPointsIfMoved();

    for (auto [key, shownLane] : shownLanes)
    {
        auto& header = *shownLane.header;
        auto& laneView = *shownLane.view;
        const auto* lane = findLaneRow (key.track, key.parameter);
        const auto shown = lane != nullptr && lane->height > 0;
        header.setVisible (shown);
        laneView.setVisible (shown);

        if (! shown)
            continue;

        // In the pinned band with a pinned track, or among the scrolling rows.
        const auto& row = rows[(size_t) getRowOf (key.track)];
        auto& headerParent = row.track.pinned ? pinnedHeaders : headerContent;
        auto& layer = row.track.pinned ? pinnedClips : scrollingClips;

        if (header.getParentComponent() != &headerParent)
            headerParent.addAndMakeVisible (header);

        if (laneView.getParentComponent() != &layer)
            layer.addAndMakeVisible (laneView);

        header.setBounds (0, row.top + lane->top, headerWidth, lane->height);
        header.setStripRuns (lane->runs);
        laneView.setBounds (juce::Rectangle<int> (0, getRowTop (row) + lane->top, lanes->getWidth(), lane->height) - layer.getPosition());
    }
}

void Playlist::updateLanes()
{
    for (auto [key, shown] : shownLanes)
    {
        if (const auto* lane = findLaneRow (key.track, key.parameter))
        {
            const auto& row = rows[(size_t) getRowOf (key.track)];
            shown.header->update (row.track, *lane);
            shown.view->update (row.track.colour, lane->collapsed);
        }
    }

    readSelectedPointsIfMoved();
}

void Playlist::setLaneCollapsed (TrackID track, const ParameterRef& parameter, bool collapse)
{
    setAutomationLaneCollapsed (context, parameter, collapse);

    // A lane expanded under a collapsed track opens the track, which kept it thin.
    if (const auto row = getTrackRow (context, track); ! collapse && row.has_value() && row->collapsed && row->kind != TrackType::folder)
        setCollapsed (context, track, false);
}
} // namespace phazite::ui
