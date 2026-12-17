// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WheelBurst.h"

#include <utility>

namespace phazite::ui
{
WheelBurst::WheelBurst (juce::Component& turnedComponent)
    : turned (turnedComponent)
{
}

WheelBurst::~WheelBurst()
{
    end();
}

void WheelBurst::turn (const std::function<void()>& onBegin, std::function<void()> onEnd)
{
    if (! isOpen())
    {
        // A turn on another control is a step of its own; the turn of the wheel it is part of goes on (WheelLatch).
        if (open != nullptr)
            open->end();

        open = this;
        ending = std::move (onEnd);
        listen (true);

        if (onBegin != nullptr)
            onBegin();
    }

    startTimer (restMilliseconds);
}

void WheelBurst::end()
{
    if (! isOpen())
        return;

    stopTimer();
    listen (false);
    open = nullptr;

    // Taken out first: what it runs may turn the wheel again, or end every burst.
    if (const auto finish = std::exchange (ending, nullptr))
        finish();
}

void WheelBurst::endAll()
{
    WheelLatch::end();

    if (open != nullptr)
        open->end();
}

void WheelBurst::listen (bool shouldListen)
{
    if (shouldListen)
    {
        turned.addComponentListener (this);
        turned.addMouseListener (this, true);
    }
    else
    {
        turned.removeComponentListener (this);
        turned.removeMouseListener (this);
    }
}

void WheelBurst::componentVisibilityChanged (juce::Component& component)
{
    if (! component.isVisible())
        end();
}

void WheelBurst::mouseExit (const juce::MouseEvent& e)
{
    // Out of what it turns, not into one of its children.
    if (! turned.getLocalBounds().contains (e.getEventRelativeTo (&turned).getPosition()))
        end();
}
} // namespace phazite::ui
