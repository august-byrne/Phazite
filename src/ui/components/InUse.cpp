// SPDX-License-Identifier: AGPL-3.0-or-later
#include "InUse.h"

#include <utility>

namespace phazite::ui
{
InUseWatcher::InUseWatcher (juce::Component& watched, std::function<void()> onPointer)
    : component (watched),
      pointerCameOrWent (std::move (onPointer))
{
    component.addMouseListener (this, true);
}

InUseWatcher::~InUseWatcher()
{
    component.removeMouseListener (this);
}

bool InUseWatcher::isInUse()
{
    const auto menuOpen = inUse && juce::Component::getCurrentlyModalComponent() != nullptr;
    inUse = component.isMouseOverOrDragging (true) || (reachedByKeys && component.hasKeyboardFocus (true)) || menuOpen;
    return inUse;
}

void InUseWatcher::focusChanged (juce::Component::FocusChangeType cause)
{
    if (cause != juce::Component::focusChangedDirectly)
        reachedByKeys = cause == juce::Component::focusChangedByTabKey && component.hasKeyboardFocus (true);
}
} // namespace phazite::ui
