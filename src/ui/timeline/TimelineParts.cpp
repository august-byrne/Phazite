// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TimelineParts.h"

namespace phazite::ui
{
TimelinePartWindow::TimelinePartWindow (juce::Component& shown)
    : part (&shown)
{
    // The part takes the clicks, through its own transform; the window only clips it.
    setInterceptsMouseClicks (false, true);
    addAndMakeVisible (shown);
    shown.addComponentListener (this);
    componentVisibilityChanged (shown);
}

TimelinePartWindow::~TimelinePartWindow()
{
    if (part != nullptr)
        part->removeComponentListener (this);
}

void TimelinePartWindow::setOverhang (int pixels)
{
    if (pixels != overhang)
    {
        overhang = pixels;
        resized();
    }
}

void TimelinePartWindow::resized()
{
    if (part != nullptr)
        part->setBounds (0, 0, getWidth() + overhang, getHeight());
}

void TimelinePartWindow::componentVisibilityChanged (juce::Component& shown)
{
    setOpaque (shown.isVisible() && shown.isOpaque());
}

void TimelinePartWindow::componentBeingDeleted (juce::Component&)
{
    setOpaque (false);
}

juce::Rectangle<float> getShownTimeline (const juce::Component& component)
{
    for (auto* parent = component.getParentComponent(); parent != nullptr; parent = parent->getParentComponent())
        if (auto* window = dynamic_cast<TimelinePartWindow*> (parent))
            return component.getLocalArea (window, window->getLocalBounds().toFloat());

    return component.getLocalBounds().toFloat();
}

//==============================================================================
TimelinePartWindow& TimelineParts::add (juce::Component& part)
{
    jassert (find (part) == nullptr);
    return *windows.emplace_back (std::make_unique<TimelinePartWindow> (part));
}

void TimelineParts::place (const juce::Component& part, juce::Rectangle<int> area)
{
    if (auto* window = find (part))
        window->setBounds (area);
}

juce::Rectangle<int> TimelineParts::getArea (const juce::Component& part) const
{
    const auto* window = find (part);
    return window != nullptr ? window->getBounds() : juce::Rectangle<int>();
}

TimelinePartWindow* TimelineParts::find (const juce::Component& part) const
{
    for (const auto& window : windows)
        if (window->getPart() == &part)
            return window.get();

    return nullptr;
}

bool TimelineParts::holds (const juce::Component* component) const
{
    for (const auto& window : windows)
        if (component != nullptr && (component == window.get() || window->isParentOf (component)))
            return true;

    return false;
}

void TimelineParts::setOverhang (int pixels)
{
    for (const auto& window : windows)
        window->setOverhang (pixels);
}

void TimelineParts::setShift (float newShift)
{
    if (juce::exactlyEqual (newShift, shift))
        return;

    // Their windows keep them to whole pixels.
    shift = newShift;
    const auto transform =
        juce::exactlyEqual (newShift, 0.0f) ? juce::AffineTransform() : juce::AffineTransform::translation (-newShift, 0.0f);

    for (const auto& window : windows)
        if (auto* part = window->getPart())
            part->setTransform (transform);
}
} // namespace phazite::ui
