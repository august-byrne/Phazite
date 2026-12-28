// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DropScroll.h"

#include <algorithm>

namespace phazite::ui
{
juce::Component* findUnderDrag (juce::Point<int> onScreen)
{
    const auto& desktop = juce::Desktop::getInstance();

    // From the front. The image lets the mouse through, so it is not found itself.
    for (int i = desktop.getNumComponents(); --i >= 0;)
        if (auto* window = desktop.getComponent (i))
            if (auto* found = window->getComponentAt (window->getLocalPoint (nullptr, onScreen)))
                return found;

    return nullptr;
}

juce::Component* findCarrier (juce::Component* from)
{
    // JUCE's drag stays a moment longer than the button is down, and until it is up where what was pressed has gone, which
    // it heard the mouse through.
    const auto& mice = juce::Desktop::getInstance().getMouseSources();

    if (std::none_of (mice.begin(), mice.end(),
                      [] (const juce::MouseInputSource& mouse) { return mouse.isDragging() && mouse.getComponentUnderMouse() != nullptr; }))
        return nullptr;

    for (auto* c = from; c != nullptr; c = c->getParentComponent())
        if (auto* carrier = dynamic_cast<juce::DragAndDropContainer*> (c); carrier != nullptr && carrier->isDragAndDropActive())
            return c;

    return nullptr;
}

DropScroll::DropScroll()
    : readPointer (
          []
          {
              return Pointer { .position = juce::Desktop::getMousePosition(),
                               .isDown = juce::ComponentPeer::getCurrentModifiersRealtime().isAnyMouseButtonDown() };
          })
{
    juce::Desktop::getInstance().addGlobalMouseListener (this);
}

DropScroll::~DropScroll()
{
    letGo();
    juce::Desktop::getInstance().removeGlobalMouseListener (this);
}

void DropScroll::mouseDrag (const juce::MouseEvent& e)
{
    // What was pressed, or what it is in, carries something from it.
    auto* carrier = findCarrier (e.eventComponent);

    if (carrier == nullptr)
        return;

    const auto& drags = dynamic_cast<const juce::DragAndDropContainer&> (*carrier);
    container = carrier;
    item = drags.getDragDescriptionForIndex (drags.getNumCurrentDrags() - 1); // the last: one let go fades out
    mouse = e.source;
    files.clear();
    position = e.getScreenPosition();
    followFrames (*e.eventComponent);
}

void DropScroll::mouseUp (const juce::MouseEvent&)
{
    letGo();
}

void DropScroll::filesAreOver (juce::Component& c, const juce::StringArray& filesHeld)
{
    container = nullptr;
    item = juce::var();
    mouse.reset();
    files = filesHeld;
    followFrames (c);
}

void DropScroll::followFrames (juce::Component& c)
{
    auto* shownIn = c.getPeer();

    if (shownIn != window && juce::ComponentPeer::isValidPeer (window))
        window->removeVBlankListener (this);

    window = shownIn;

    if (window != nullptr)
        window->addVBlankListener (this); // once, however often
}

void DropScroll::letGo()
{
    if (juce::ComponentPeer::isValidPeer (window))
        window->removeVBlankListener (this);

    window = nullptr;
    container = nullptr;
    item = juce::var();
    mouse.reset();
    files.clear();

    for (auto* way : { &sideways, &upAndDown })
    {
        way->view = nullptr;
        way->hold.letGo();
    }
}

bool DropScroll::isStillHeld()
{
    if (! files.isEmpty())
    {
        const auto pointer = readPointer();
        position = pointer.position;
        return pointer.isDown;
    }

    // Escape, or what was pressed gone, ends a drag too.
    return container != nullptr && findCarrier (container) == container;
}

void DropScroll::onVBlank (double seconds)
{
    if (! isStillHeld())
    {
        letGo();
        return;
    }

    // Files are dragged by another program, which can have a window over this one's.
    auto* under = files.isEmpty() ? findUnderDrag (position) : juce::Desktop::getInstance().findComponentAt (position);

    if (under != nullptr && under->isCurrentlyBlockedByAnotherModalComponent())
        under = nullptr;

    const auto movedSideways = scroll (sideways, under, seconds);
    const auto movedUpOrDown = scroll (upAndDown, under, seconds);

    // What is under the pointer now is to show that it takes the item: JUCE looks for it at a drag of the mouse, and there is
    // none while the hand holds still. (Of files, the program that drags them tells it again, on Linux as the pointer moves.)
    if ((movedSideways || movedUpOrDown) && mouse.has_value())
        mouse->triggerFakeMove();
}

bool DropScroll::scroll (Way& way, juce::Component* under, double seconds)
{
    juce::Viewport* view = nullptr;

    for (auto* c = under; c != nullptr && view == nullptr; c = c->getParentComponent())
        if (auto* around = dynamic_cast<juce::Viewport*> (c); around != nullptr && canScroll (*around, way.isDown))
            view = around;

    // Another view starts slowly again.
    if (view != way.view.getComponent())
    {
        way.view = view;
        way.hold.letGo();
    }

    if (view == nullptr)
        return false;

    const auto at = view->getLocalPoint (nullptr, position);
    const auto before = view->getViewPosition();

    if (way.isDown)
        view->setViewPosition (before.translated (0, (int) way.hold.take (at.y, view->getHeight(), seconds)));
    else
        view->setViewPosition (before.translated ((int) way.hold.take (at.x, view->getWidth(), seconds), 0));

    return view->getViewPosition() != before;
}

bool DropScroll::canScroll (const juce::Viewport& view, bool down) const
{
    auto* content = view.getViewedComponent();

    // Only a way its bar goes, or nothing would bring it back.
    if (content == nullptr || ! (down ? view.isVerticalScrollBarShown() : view.isHorizontalScrollBarShown()))
        return false;

    const auto at = view.getLocalPoint (nullptr, position);
    const auto direction = down ? EdgeHold::getDirection (at.y, view.getHeight()) : EdgeHold::getDirection (at.x, view.getWidth());
    const auto shown = view.getViewArea();
    const auto goesOn = [down, direction, shown] (juce::Rectangle<int> area) // past the edge the pointer is at
    {
        const auto along = down ? area.getVerticalRange() : area.getHorizontalRange();
        const auto seen = down ? shown.getVerticalRange() : shown.getHorizontalRange();
        return ! area.isEmpty() && (direction < 0 ? along.getStart() < seen.getStart() : along.getEnd() > seen.getEnd());
    };

    // What takes it is asked last, as this is done at every frame.
    return direction != 0 && goesOn (content->getLocalBounds()) && goesOn (findTakers (*content));
}

juce::Rectangle<int> DropScroll::findTakers (juce::Component& c) const
{
    // What takes it does so all over, for whatever lies in it.
    if (takes (c))
        return c.getLocalBounds();

    juce::Rectangle<int> found;

    for (auto* child : c.getChildren())
        if (child->isVisible())
            if (const auto inside = findTakers (*child); ! inside.isEmpty())
                found = found.getUnion (c.getLocalArea (child, inside));

    // What lies past its edges doesn't show, wherever it is scrolled to: a view in this one scrolls that itself.
    return found.getIntersection (c.getLocalBounds());
}

bool DropScroll::takes (juce::Component& c) const
{
    if (! files.isEmpty())
    {
        auto* target = dynamic_cast<juce::FileDragAndDropTarget*> (&c);
        return target != nullptr && target->isInterestedInFileDrag (files);
    }

    auto* target = dynamic_cast<juce::DragAndDropTarget*> (&c);
    return target != nullptr && target->isInterestedInDragSource ({ item, container.getComponent(), {} });
}

bool FilesPassOver::isInterestedInFileDrag (const juce::StringArray& files)
{
    if (auto* component = dynamic_cast<juce::Component*> (this))
        dropScroll->filesAreOver (*component, files);

    return false;
}
} // namespace phazite::ui
