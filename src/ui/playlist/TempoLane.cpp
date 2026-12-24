// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TempoLane.h"
#include "model/arrangement/TimelineModel.h"
#include "model/project/ProjectContext.h"
#include "ui/components/TypedField.h"
#include "ui/components/ValueText.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::tempoLane;
namespace readouts = ::phazite::text::ui::playlist::playlistDrags::readouts;

namespace
{
    constexpr int pixelsPerValue = 2;         // how finely the line is drawn
    constexpr float bendPerLaneHeight = 1.0f; // a drag half the lane's height bends a ramp from straight to the most it bends
    constexpr float maxBend = 0.5f;           // bent further, a ramp would hold at an end (TempoChange::curve)
    constexpr float fineFactor = 0.2f;        // Shift moves a tempo a fifth as far
    constexpr double minimumGap = 1.0 / 64.0; // in beats, between a dragged tempo and those beside it

    // A ramp narrower than this has no bend handle: in its middle, the handle would be within reach of its points.
    constexpr float minimumBendWidth = 3.0f * LaneTint::grabDistance;

    // Made once, not at each move of the mouse.
    const juce::String laneHint (words::hints::lane);
    const juce::String handleHint (words::hints::handle);
    const juce::String lineHint (words::hints::line);

    bool isRamp (float curve)
    {
        return std::abs (curve) < 1.0f;
    }

    bool isSameBeat (BeatPosition a, BeatPosition b)
    {
        return std::abs ((a - b).inBeats()) < 1.0e-6;
    }

    // The tempos a lane shows: the song's, with room above and below.
    juce::Range<double> fitTempos (const std::vector<TempoChange>& tempos)
    {
        auto low = tempos.front().bpm, high = low;

        for (const auto& tempo : tempos)
        {
            low = std::min (low, tempo.bpm);
            high = std::max (high, tempo.bpm);
        }

        const auto room = std::max (TempoTint::minimumRoom, (high - low) * TempoTint::room);
        return { std::max (minTempo, low - room), std::min (maxTempo, high + room) };
    }

} // namespace

//==============================================================================
// A tempo change dragged: on the grid unless Alt is held, and up and down in whole beats per minute, or tenths with Shift.
struct TempoLane::MoveTempoChange : public TimelineDrag
{
    MoveTempoChange (TempoLane& l, int index, juce::Point<float> pressedAt)
        : lane (l),
          pressed (index),
          before (l.tempos),
          pressPosition (pressedAt)
    {
    }

    bool start (const juce::MouseEvent&) override
    {
        lane.gesture->beginStep (lane.context, words::steps::moveTempoChange); // or, for a tempo change pulled from the line, its step
        lane.beginDragAutoRepeat (TimelineEditor::autoRepeatInterval); // the time line goes on scrolling while the mouse rests past an edge
        return true;
    }

    bool move (const juce::MouseEvent&) override;

    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::sideways;
    }

    juce::String describe() const override
    {
        if (! juce::isPositiveAndBelow (pressed, (int) lane.tempos.size()))
            return {};

        const auto& tempo = lane.tempos[(size_t) pressed];
        return readouts::tempoAt (formatTempo (tempo.bpm), lane.editor.describePlace (tempo.beat));
    }

    TempoLane& lane;
    const int pressed;
    const std::vector<TempoChange> before; // the tempos as the mouse went down
    const juce::Point<float> pressPosition;
};

bool TempoLane::MoveTempoChange::move (const juce::MouseEvent& e)
{
    if (! juce::isPositiveAndBelow (pressed, (int) before.size()))
        return true;

    // The tempo changes are held by their places in the song's list: if something else added or took one away meanwhile, the
    // one pressed may be another now, and the drag stops.
    lane.refresh();

    if (lane.tempos.size() != before.size())
        return false;

    const auto& from = before[(size_t) pressed];
    auto beat = BeatPosition();

    // The first stays at the song's start; the others go where the mouse takes them, by the grid's steps from where they were
    // unless Alt is held (TimelineEditor::snapMove(): a tempo change off the grid stays as far off it, and a drag up or down
    // alone moves it nothing in time, known bug 19 until 2026-11-14), between the tempos before and after them, which keep
    // their order.
    if (pressed > 0)
    {
        const auto target =
            (from.beat + lane.editor.snapMove (from.beat, lane.xToBeat (e.position.x) - lane.gesture->startBeat, e.mods)).inBeats();
        const auto earliest = before[(size_t) pressed - 1].beat.inBeats() + minimumGap;
        const auto latest = pressed + 1 < (int) before.size() ? before[(size_t) pressed + 1].beat.inBeats() - minimumGap
                                                              : std::numeric_limits<double>::max();
        beat = BeatPosition::fromBeats (juce::jlimit (earliest, std::max (earliest, latest), target));
    }

    // Up and down in whole beats per minute, or a fifth as far in tenths with Shift.
    const auto fine = e.mods.isShiftDown();
    const auto dy = (e.position.y - pressPosition.y) * (fine ? fineFactor : 1.0f);
    const auto step = fine ? 0.1 : 1.0;
    const auto change = std::round ((lane.yToTempo (lane.tempoToY (from.bpm) + dy) - from.bpm) / step) * step;
    moveTempoChange (lane.context, pressed, beat, juce::jlimit (minTempo, maxTempo, from.bpm + change));
    lane.refresh();
    return true;
}

//==============================================================================
// A ramp bent by its handle: dragging up bows it up, whichever way it goes, as an automation lane's line bows.
struct TempoLane::BendTempoRamp : public TimelineDrag
{
    BendTempoRamp (TempoLane& l, int bent, juce::Point<float> pressedAt)
        : lane (l),
          line (bent),
          before (l.tempos),
          pressPosition (pressedAt)
    {
    }

    bool start (const juce::MouseEvent&) override
    {
        lane.gesture->beginStep (lane.context, words::steps::bendRamp);
        return true;
    }

    bool move (const juce::MouseEvent& e) override
    {
        if (! juce::isPositiveAndBelow (line + 1, (int) before.size()))
            return true;

        // A curve below 0 is quick at first, which bows a rising ramp up and a falling one down.
        const auto& first = before[(size_t) line];
        const auto rising = before[(size_t) line + 1].bpm > first.bpm;
        const auto up = (pressPosition.y - e.position.y) / std::max (1.0f, lane.getLineArea().getHeight());
        const auto bend = first.curve + (rising ? -up : up) * bendPerLaneHeight;
        setTempoCurve (lane.context, line, juce::jlimit (-maxBend, maxBend, bend));
        lane.refresh();
        return true;
    }

    TempoLane& lane;
    const int line;
    const std::vector<TempoChange> before; // the tempos as the mouse went down
    const juce::Point<float> pressPosition;
};

//==============================================================================
TempoLane::TempoLane (TimelineEditor& e)
    : editor (e),
      context (e.getContext())
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::title);
    setDescription (laneHint);
    refresh();
}

void TempoLane::showProject()
{
    gesture = nullptr;
    selected = hovered = -1;
    refresh();
}

void TempoLane::tempoChanged()
{
    refresh();
}

bool TempoLane::isHeld() const
{
    return gesture != nullptr && gesture->isActive();
}

int TempoLane::getLineBent() const
{
    const auto* bend = isHeld() ? dynamic_cast<const BendTempoRamp*> (gesture->getDrag()) : nullptr;
    return bend != nullptr ? bend->line : -1;
}

bool TempoLane::cancelDrag()
{
    if (! isHeld())
        return false;

    gesture->cancel (context);
    gesture = nullptr;
    editor.setDragReadout ({});
    refresh();
    return true;
}

void TempoLane::refresh()
{
    // Its points, and the editor's map (KeptSong::getTempoMap()), which its line is drawn from, as the song has them now.
    editor.getKeptSong().readTempoMap();
    tempos = getTempoChanges (context);

    if (tempos.empty())
        tempos.push_back ({});

    if (! isHeld())
        shown = fitTempos (tempos);

    if (selected >= (int) tempos.size())
        selected = -1;

    repaint();
}

//==============================================================================
juce::Rectangle<float> TempoLane::getLineArea() const
{
    // Room for the points' dots at the top and the bottom, above the line under the lane.
    return getLocalBounds().toFloat().withTrimmedBottom (1.0f).reduced (0.0f, LaneTint::selectedPointRadius + 1.0f);
}

float TempoLane::tempoToY (double bpm) const
{
    const auto area = getLineArea();
    const auto proportion = shown.getLength() > 0.0 ? (bpm - shown.getStart()) / shown.getLength() : 0.5;
    return area.getBottom() - (float) proportion * area.getHeight();
}

double TempoLane::yToTempo (float y) const
{
    const auto area = getLineArea();
    const auto proportion = area.getHeight() > 0.0f ? (area.getBottom() - y) / area.getHeight() : 0.5f;
    return juce::jlimit (minTempo, maxTempo, shown.getStart() + (double) proportion * shown.getLength());
}

float TempoLane::beatToX (BeatPosition beat) const
{
    return (float) editor.getView().beatToX (beat);
}

BeatPosition TempoLane::xToBeat (float x) const
{
    return editor.getView().xToBeat ((double) x);
}

juce::Point<float> TempoLane::getPointPosition (int index) const
{
    // On the line, in its beat's column (TimelineView::getLineSamples()).
    const auto& tempo = tempos[(size_t) juce::jlimit (0, (int) tempos.size() - 1, index)];
    return { TimelineView::getColumnMiddle (editor.getView().beatToColumn (tempo.beat)), tempoToY (tempo.bpm) };
}

std::optional<int> TempoLane::getPointAt (juce::Point<float> position) const
{
    // The nearest within reach.
    std::optional<int> found;
    auto nearest = LaneTint::grabDistance;

    for (int i = 0; i < (int) tempos.size(); ++i)
    {
        if (const auto distance = getPointPosition (i).getDistanceFrom (position); distance <= nearest)
        {
            found = i;
            nearest = distance;
        }
    }

    return found;
}

int TempoLane::getLineUnder (float x) const
{
    for (int i = 0; i + 1 < (int) tempos.size(); ++i)
        if (x > beatToX (tempos[(size_t) i].beat) && x < beatToX (tempos[(size_t) i + 1].beat))
            return i;

    return -1;
}

std::optional<juce::Point<float>> TempoLane::getHandle (int line) const
{
    // In the middle of a ramp, on it as the engine plays it. A step, or a ramp between two tempos alike, doesn't bend.
    if (line < 0 || line + 1 >= (int) tempos.size() || ! isRamp (tempos[(size_t) line].curve))
        return {};

    const auto& first = tempos[(size_t) line];
    const auto& second = tempos[(size_t) line + 1];
    const auto left = beatToX (first.beat), right = beatToX (second.beat);

    if (right - left < minimumBendWidth || std::abs (tempoToY (first.bpm) - tempoToY (second.bpm)) < 1.0f)
        return {};

    const auto x = (left + right) / 2.0f;
    return juce::Point<float> (x, tempoToY (editor.getKeptSong().getTempoMap().getTempoAt (xToBeat (x))));
}

std::optional<int> TempoLane::getHandleAt (juce::Point<float> position) const
{
    const auto line = getLineUnder (position.x);

    if (const auto centre = getHandle (line); centre.has_value() && centre->getDistanceFrom (position) <= LaneTint::grabDistance)
        return line;

    return {};
}

bool TempoLane::isOnLine (juce::Point<float> position) const
{
    return context.hasProject()
           && std::abs (tempoToY (editor.getKeptSong().getTempoMap().getTempoAt (xToBeat (position.x))) - position.y)
                  <= LaneTint::grabDistance;
}

juce::String TempoLane::describeHere (juce::Point<float> position) const
{
    if (const auto point = getPointAt (position))
    {
        const auto tempo = formatTempo (tempos[(size_t) *point].bpm);

        return *point == 0 ? words::hints::firstTempo (tempo) : words::hints::tempoChange (tempo);
    }

    if (getHandleAt (position).has_value())
        return handleHint;

    if (isOnLine (position))
        return lineHint;

    return laneHint;
}

//==============================================================================
void TempoLane::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surface);
    g.setColour (p.border);
    g.fillRect (getLocalBounds().removeFromBottom (1));

    if (! context.hasProject())
        return;

    // The line as the engine plays it, across what shows, with a wash under it: worked out along the song's own pixels and
    // drawn in the columns that move with the song (TimelineView::getLineSamples()), so that it keeps its shape as the view
    // scrolls, its jumps straight up their beats' columns.
    const auto clip = g.getClipBounds();
    std::vector<BeatPosition> pointBeats;
    pointBeats.reserve (tempos.size());

    for (const auto& tempo : tempos)
        pointBeats.push_back (tempo.beat);

    const auto samples = editor.getView().getLineSamples (clip.getX(), clip.getRight(), pixelsPerValue, pointBeats);
    std::vector<BeatPosition> beats;
    beats.reserve (samples.size());

    for (const auto& sample : samples)
        beats.push_back (sample.beat);

    const auto values = editor.getKeptSong().getTempoMap().getTempoValues (beats);
    juce::Path line;

    for (size_t i = 0; i < values.size() && i < samples.size(); ++i)
    {
        const juce::Point<float> at (TimelineView::getColumnMiddle (samples[i].column), tempoToY (values[i]));

        if (i == 0)
            line.startNewSubPath (at);
        else
            line.lineTo (at);
    }

    const auto washBottom = (float) getHeight() - 1.0f;
    const auto left = line.getBounds().getX(), right = line.getBounds().getRight();
    auto wash = line;
    wash.lineTo (right, washBottom);
    wash.lineTo (left, washBottom);
    wash.closeSubPath();
    g.setColour (p.accent.withAlpha (TempoTint::wash));
    g.fillPath (wash);
    g.setColour (p.accent);
    g.strokePath (line, juce::PathStrokeType (GraphTint::curveWidth));

    // The points, each with its tempo right of it, above it unless the lane's top is too near, while there is room before
    // the next.
    const juce::Font font { juce::FontOptions (TextSize::small) };
    g.setFont (font);

    for (int i = 0; i < (int) tempos.size(); ++i)
    {
        const auto centre = getPointPosition (i);
        const auto chosen = i == selected;
        const auto radius = chosen ? LaneTint::selectedPointRadius : LaneTint::pointRadius;

        // Its dot and its label, which ends before the next point, in columns as the line's are: none reach what is being
        // painted from a point right of it, or from one whose next point and dot are left of it (a song read from a MIDI file
        // can hold hundreds of tempos, each label measured as it is drawn).
        if (centre.x - radius > (float) clip.getRight())
            break;

        const auto next = i + 1 < (int) tempos.size() ? getPointPosition (i + 1).x : std::numeric_limits<float>::max();

        if (std::max (next, centre.x + radius) < (float) clip.getX())
            continue;

        // The label keeps clear of the selected dot's size whether or not this one is selected, so that selecting a point
        // doesn't move its tempo.
        const auto text = formatTempoValue (tempos[(size_t) i].bpm); // its number alone: "111", "98.5"
        const auto textWidth = juce::GlyphArrangement::getStringWidth (font, text) + (float) Space::xs;
        const auto labelGap = LaneTint::selectedPointRadius;

        if (next - centre.x > textWidth + labelGap * 2.0f)
        {
            const auto textHeight = TextSize::small + 2.0f;
            const auto above = centre.y - labelGap - textHeight >= 0.0f;
            const juce::Rectangle<float> box (centre.x + labelGap, above ? centre.y - labelGap - textHeight : centre.y + 1.0f, textWidth,
                                              textHeight);

            if (box.intersects (clip.toFloat()))
            {
                g.setColour (p.textMuted);
                g.drawText (text, box, juce::Justification::centredLeft, false);
            }
        }

        const auto dot = juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (centre);

        if (! dot.intersects (clip.toFloat()))
            continue;

        g.setColour (chosen ? p.text : p.accent);
        g.fillEllipse (dot);
        g.setColour (chosen ? p.accent : p.background);
        g.drawEllipse (dot, chosen ? LaneTint::selectedRing : 1.0f);
    }

    // The bend handle of the ramp under the mouse: hollow, and filled while it bends the ramp.
    const auto bent = getLineBent();
    const auto bending = bent >= 0;

    if (bending || ! isHeld())
    {
        if (const auto centre = getHandle (bending ? bent : hovered))
        {
            const auto ring = juce::Rectangle<float> (LaneTint::handleRadius * 2.0f, LaneTint::handleRadius * 2.0f).withCentre (*centre);
            g.setColour (bending ? p.accent : p.background);
            g.fillEllipse (ring);
            g.setColour (p.accent);
            g.drawEllipse (ring, GraphTint::curveWidth);
        }
    }
}

//==============================================================================
void TempoLane::mouseMove (const juce::MouseEvent& e)
{
    const auto point = getPointAt (e.position);

    if (const auto line = getLineUnder (e.position.x); line != hovered)
    {
        hovered = line;
        repaint();
    }

    const auto onHandle = ! point.has_value() && getHandleAt (e.position).has_value();
    const auto onLine = ! point.has_value() && ! onHandle && isOnLine (e.position);
    setMouseCursor (point.has_value() || onLine ? juce::MouseCursor::DraggingHandCursor
                    : onHandle                  ? juce::MouseCursor::UpDownResizeCursor
                                                : juce::MouseCursor::NormalCursor);
    setDescription (describeHere (e.position));
    setTooltip (point.has_value() ? formatTempo (tempos[(size_t) *point].bpm) : juce::String());
}

void TempoLane::mouseExit (const juce::MouseEvent&)
{
    hovered = -1;
    setDescription (laneHint);
    repaint();
}

void TempoLane::mouseDown (const juce::MouseEvent& e)
{
    gesture = nullptr;
    clickAdds = false;

    // Of clicks in a row on one spot, only the first adds a tempo change, which stays known until another press: the
    // double-click, and JUCE calls a third click one too, leaves it.
    const auto isFirst = e.getNumberOfClicks() < 2;

    if (isFirst)
        addedByClick.reset();

    if (! context.hasProject())
        return;

    refresh();

    if (e.mods.isPopupMenu())
    {
        getMenuAt (e.position).showMenuAsync (juce::PopupMenu::Options());
        return;
    }

    gesture = std::make_unique<TimelineGesture>();
    gesture->startPosition = e.getPosition();
    gesture->startBeat = xToBeat (e.position.x);

    // A point drags; the handle in a ramp's middle bends it; a press on the line puts a tempo change there; anywhere else, a
    // click adds one.
    if (const auto point = getPointAt (e.position))
    {
        pressPoint (*point, e.position);
    }
    else if (const auto line = getHandleAt (e.position))
    {
        gesture->propose (std::make_unique<BendTempoRamp> (*this, *line, e.position));
        repaint();
    }
    else if (isFirst && isOnLine (e.position))
    {
        pullPointFrom (e);
    }
    else
    {
        clickAdds = isFirst;
    }
}

void TempoLane::pressPoint (int index, juce::Point<float> pressedAt)
{
    selected = index;
    gesture->propose (std::make_unique<MoveTempoChange> (*this, index, pressedAt));
    repaint();
}

void TempoLane::pullPointFrom (const juce::MouseEvent& e)
{
    // A tempo change on the grid unless Alt is held, at the line's tempo there, so that nothing changes until it moves. With
    // one already there on the grid, the press takes that one instead.
    const auto beat = BeatPosition::max (BeatPosition(), editor.snap (xToBeat (e.position.x), e.mods));

    for (int i = 0; i < (int) tempos.size(); ++i)
    {
        if (isSameBeat (tempos[(size_t) i].beat, beat))
        {
            pressPoint (i, e.position);
            return;
        }
    }

    gesture->beginStep (context, words::steps::addTempoChange);
    const auto index = addTempoChange (context, beat);
    refresh();

    if (index >= 0)
    {
        pressPoint (index, e.position);
        addedByClick = index;
    }
    else
    {
        gesture->begin (nullptr); // none was added: the press does nothing more
    }
}

void TempoLane::mouseDrag (const juce::MouseEvent& e)
{
    if (gesture == nullptr || ! gesture->startIfFarEnough (e))
        return;

    // Past an edge of what shows of it, the time line scrolls along.
    if (const auto directions = gesture->getAutoScrollDirections())
        editor.autoScroll (e, getShownTimeline (*this).toNearestInt(), *directions,
                           [this] (const juce::MouseEvent* again)
                           {
                               if (again != nullptr && gesture != nullptr)
                                   moveDrag (*again);

                               return gesture != nullptr && gesture->getAutoScrollDirections().has_value();
                           });

    moveDrag (e);
}

void TempoLane::moveDrag (const juce::MouseEvent& e)
{
    gesture->move (e);
    editor.setDragReadout (gesture->describe());
}

void TempoLane::mouseUp (const juce::MouseEvent& e)
{
    // A click on empty space: a tempo change there, on the grid unless Alt is held, at the whole tempo clicked.
    if (gesture != nullptr && gesture->isPending() && clickAdds && context.hasProject())
    {
        gesture->beginStep (context, words::steps::addTempoChange);
        const auto beat = BeatPosition::max (BeatPosition(), editor.snap (xToBeat (e.position.x), e.mods));
        selected = addTempoChange (context, beat, std::round (yToTempo (e.position.y)));

        if (selected >= 0)
            addedByClick = selected;
    }
    else if (gesture != nullptr)
    {
        gesture->finish (e);
    }

    gesture = nullptr; // its step is done
    editor.setDragReadout ({});
    refresh();
}

void TempoLane::mouseDoubleClick (const juce::MouseEvent& e)
{
    // The press that came with it does nothing more when the mouse goes up.
    gesture = nullptr;
    refresh();

    // A tempo change goes (never the first); a bent ramp straightens at its handle. A double-click on empty space, or on the
    // line, adds a tempo change, as its first click did: it doesn't take away what that click added, as in the automation lanes.
    if (const auto point = getPointAt (e.position); point.has_value() && point == addedByClick)
    {
        // the click's tempo change stays, selected
    }
    else if (point.has_value() && *point > 0)
    {
        deleteTempoChange (context, *point);
        selected = -1;
    }
    else if (const auto line = getHandleAt (e.position))
    {
        setTempoCurve (context, *line, tempoRamp);
    }

    refresh();
}

//==============================================================================
juce::PopupMenu TempoLane::getMenuAt (juce::Point<float> position)
{
    juce::PopupMenu menu;

    if (! context.hasProject())
        return menu;

    refresh();
    auto& ctx = context;

    if (const auto point = getPointAt (position))
    {
        const auto index = *point;
        const auto& tempo = tempos[(size_t) index];
        menu.addSectionHeader (words::menu::tempoFromBar (formatTempo (tempo.bpm), getBarAt (context, tempo.beat) + 1));

        // Its tempo typed, first, as an automation point's value is.
        menu.addItem (::phazite::text::ui::playlist::commands::automation::typeValue::name,
                      [safeThis = juce::Component::SafePointer<TempoLane> (this), index]
                      {
                          if (safeThis != nullptr)
                              safeThis->typeTempo (index);
                      });
        menu.addSeparator();

        if (index + 1 < (int) tempos.size())
            addLineMenu (menu, index);

        menu.addItem (words::menu::deleteTempoChange, index > 0, false, [&ctx, index] { deleteTempoChange (ctx, index); });
    }
    else
    {
        if (const auto line = getLineUnder (position.x); line >= 0)
        {
            menu.addSectionHeader (
                words::menu::tempoToTempo (formatTempo (tempos[(size_t) line].bpm), formatTempo (tempos[(size_t) line + 1].bpm)));
            addLineMenu (menu, line);
            menu.addSeparator();
        }

        const auto beat = BeatPosition::max (BeatPosition(), editor.snap (xToBeat (position.x), {}));
        menu.addItem (words::menu::addTempoChange, [&ctx, beat] { addTempoChange (ctx, beat); });
    }

    menu.addSeparator();
    addCommandItem (menu, editor.getCommands(), "transport.removeTempoChanges");
    return menu;
}

void TempoLane::typeTempo (int index)
{
    refresh();

    if (! context.hasProject() || ! juce::isPositiveAndBelow (index, (int) tempos.size()))
        return;

    auto* parent = TypedField::findParent (*this);

    if (parent == nullptr)
        return;

    // Over its point, as wide as the tempos' texts, following the lane as it scrolls. One that has finished, hidden, goes now.
    selected = index;
    repaint();
    const auto centre = getPointPosition (index).roundToInt();
    tempoField = std::make_unique<TypedField> (*this);
    tempoField->setTitle (words::title);
    tempoField->getTarget = [this, centre] (const juce::Component& in)
    { return in.getLocalArea (this, juce::Rectangle<int> (TypedField::getMinimumWidth(), controlHeight).withCentre (centre)); };
    tempoField->getTexts = [] { return juce::StringArray { formatTempo (minTempo), formatTempo (maxTempo) }; };
    tempoField->onApply = [this, index] (const juce::String& text)
    {
        if (const auto bpm = parseTempo (text))
            setTempoChangeBpm (context, index, *bpm);
    };
    tempoField->onFinished = [safeThis = juce::Component::SafePointer<TempoLane> (this)]
    {
        juce::MessageManager::callAsync (
            [safeThis]
            {
                if (safeThis != nullptr && safeThis->tempoField != nullptr && safeThis->tempoField->isFinished())
                    safeThis->tempoField = nullptr;
            });
    };

    parent->addAndMakeVisible (*tempoField);
    tempoField->show (formatTempo (tempos[(size_t) index].bpm));
}

juce::TextEditor* TempoLane::getTempoField() const
{
    return tempoField != nullptr && ! tempoField->isFinished() ? tempoField.get() : nullptr;
}

void TempoLane::addLineMenu (juce::PopupMenu& menu, int line)
{
    // How the tempo goes on to the next: a ramp, which keeps its bend, or a step.
    auto& ctx = context;
    const auto ramps = isRamp (tempos[(size_t) line].curve);
    menu.addItem (words::menu::rampToNext, true, ramps,
                  [&ctx, line, ramps]
                  {
                      if (! ramps)
                          setTempoCurve (ctx, line, tempoRamp);
                  });
    menu.addItem (words::menu::holdUntilNext, true, ! ramps, [&ctx, line] { setTempoCurve (ctx, line, tempoJump); });
}

//==============================================================================
TempoLaneHeader::TempoLaneHeader (TimelineEditor& e)
    : editor (e),
      context (e.getContext()),
      nameLabel ({}, words::title)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::header::title);
    nameLabel.setFont (juce::FontOptions (TextSize::small, juce::Font::bold));
    addAndMakeVisible (nameLabel);

    setButtonIntent (moreButton, ButtonIntent::open);
    moreButton.setTitle (words::header::menuTitle);
    moreButton.setTooltip (words::header::menuTip);
    moreButton.onClick = [this] { getMoreMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&moreButton)); };
    addAndMakeVisible (moreButton);

    update();
}

void TempoLaneHeader::update()
{
    moreButton.setEnabled (context.hasProject());
}

juce::PopupMenu TempoLaneHeader::getMoreMenu()
{
    juce::PopupMenu menu;
    addCommandItems (menu, editor.getCommands(), { "transport.addTempoChange", "transport.removeTempoChanges" });
    return menu;
}

void TempoLaneHeader::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surface);
    g.setColour (p.border);
    g.fillRect (getLocalBounds().removeFromBottom (1));
    g.fillRect (getLocalBounds().removeFromRight (1));
}

void TempoLaneHeader::resized()
{
    // Its name and button in a row along its top, as the chord lane's header has them.
    auto area = getLocalBounds().reduced (Space::s, 1).removeFromTop (ChordTint::laneHeight);
    moreButton.setBounds (area.removeFromRight (area.getHeight() + Space::xs));
    area.removeFromRight (Space::xs);
    nameLabel.setBounds (area);
}
} // namespace phazite::ui
