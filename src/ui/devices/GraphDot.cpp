// SPDX-License-Identifier: AGPL-3.0-or-later
#include "GraphDot.h"

namespace phazite::ui
{
namespace
{
    juce::Rectangle<float> makeCircle (juce::Point<float> centre, float radius)
    {
        return juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (centre);
    }
} // namespace

GraphDot::GraphDot (juce::Component& g, std::function<juce::Point<float>()> centre)
    : graph (g),
      getCentre (std::move (centre))
{
    graph.setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    graph.addMouseListener (this, false);
    drag.onCancelled = [this]
    {
        if (moved != nullptr)
            moved();
    };
    drag.makeHandles = [this] { return makeHandles(); };
    drag.cursorElsewhere = juce::MouseCursor::DraggingHandCursor; // the hand all over it, with or without its values

    // The dot moved, or the wheel turns another (a chorus's rate or its note value as its Sync is switched).
    drag.handlesMoved = [this]
    {
        const auto now = getCentre();
        return ! juce::exactlyEqual (now.x, declaredPlace.x) || ! juce::exactlyEqual (now.y, declaredPlace.y)
               || (wheel != nullptr ? wheel() : nullptr) != declaredWheel;
    };
}

GraphDot::~GraphDot()
{
    graph.removeMouseListener (this);
}

void GraphDot::setDrag (Value newAcross, Value newUp, std::function<void()> onMoved)
{
    across = std::move (newAcross);
    up = std::move (newUp);
    moved = std::move (onMoved);
    drag.handlesChanged();
}

void GraphDot::setWheel (std::function<ParameterHandle*()> turned)
{
    wheel = std::move (turned);
    drag.handlesChanged();
}

// The graph's one handle, anywhere on it: both values, and what the wheel turns; lit within reach of the dot, or dragged.
std::vector<graph::Handle> GraphDot::makeHandles()
{
    declaredPlace = getCentre();
    declaredWheel = wheel != nullptr ? wheel() : nullptr;

    if (across.handle == nullptr || up.handle == nullptr)
        return {};

    const graph::Handle dot { .id = onDot,
                              .parameters = { across.handle, up.handle },
                              .wheel = declaredWheel,
                              .at = declaredPlace,
                              .reach = GraphTint::grabDistance,
                              .rank = 1,
                              .cursor = juce::MouseCursor::DraggingHandCursor };
    auto elsewhere = dot;
    elsewhere.id = offDot;
    elsewhere.reach = std::numeric_limits<float>::max();
    elsewhere.rank = 0;
    return { dot, elsewhere };
}

bool GraphDot::isLit() const
{
    return drag.getDragged().has_value() || drag.getHovered() == onDot;
}

// Each value from its start, at the place the pointer has moved its own axis to; one the pointer hasn't moved along is its start,
// exactly (a round trip through the pixels may not give it back).
void GraphDot::moveBy (juce::Point<float> offset)
{
    const auto moveAxis = [this] (size_t index, const Value& value, float from, float by)
    { drag.set (index, juce::exactlyEqual (by, 0.0f) ? drag.getStart (index) : value.valueAt (from + by)); };

    moveAxis (0, across, startPlace.x, offset.x);
    moveAxis (1, up, startPlace.y, offset.y);

    if (moved != nullptr)
        moved();
}

void GraphDot::paint (juce::Graphics& g, const Palette& p, juce::Colour tint) const
{
    const auto centre = getCentre();
    g.setColour (tint);
    g.fillEllipse (makeCircle (centre, GraphTint::dotRadius));

    if (isLit())
    {
        paintLitRing (g, p, centre, GraphTint::dotRadius);
        return;
    }

    g.setColour (p.text);
    g.drawEllipse (makeCircle (centre, GraphTint::dotRadius), GraphTint::handleOutline);
}

// Anywhere on the graph, the press takes the dot from where its values set by hand put it, and changes nothing: a press beside
// the dot doesn't move it there. The drag takes it along. A right-click is the drag's (its menu).
void GraphDot::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;

    if (const auto* handle = drag.findAt (e.position))
    {
        drag.take (*handle);
        startPlace = { across.placeOf (drag.getStart (0)), up.placeOf (drag.getStart (1)) };
    }
}

void GraphDot::mouseDrag (const juce::MouseEvent& e)
{
    if (drag.isTaken())
        moveBy (drag.getMoved (e));
}

void GraphDot::mouseUp (const juce::MouseEvent&)
{
    drag.end();
}

void paintLitRing (juce::Graphics& g, const Palette& p, juce::Point<float> centre, float radius)
{
    g.setColour (p.text);
    g.drawEllipse (makeCircle (centre, radius).expanded (GraphTint::litGap), GraphTint::litWidth);
}

void paintLitRing (juce::Graphics& g, const Palette& p, juce::Rectangle<float> bar, float cornerSize)
{
    g.setColour (p.text);
    g.drawRoundedRectangle (bar.expanded (GraphTint::litGap), cornerSize + GraphTint::litGap, GraphTint::litWidth);
}
} // namespace phazite::ui
