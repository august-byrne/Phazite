// SPDX-License-Identifier: AGPL-3.0-or-later
#include "UsageWatch.h"
#include "ui/input/AppInFront.h"

#include <utility>

namespace phazite::ui
{
namespace
{
    UsageWatch::Sight seeScreen()
    {
        auto& desktop = juce::Desktop::getInstance();
        const auto pointer = juce::Desktop::getMousePosition();
        return { .isInFront = isAppInFront(),
                 .pointer = pointer,
                 .isPressed = juce::Component::isMouseButtonDownAnywhere(),
                 .under = desktop.findComponentAt (pointer) };
    }
} // namespace

UsageWatch::UsageWatch (UsageNumbers& n, CommandRegistry& r, FindPart find, IsRepeating repeats)
    : see (&seeScreen),
      getTime ([] { return juce::Time::getMillisecondCounterHiRes() / 1000.0; }),
      numbers (n),
      registry (r),
      findPart (std::move (find)),
      isRepeating (std::move (repeats))
{
    numbers.addChangeListener (this);
    follow();
}

UsageWatch::~UsageWatch()
{
    registry.removeListener (this);
    numbers.removeChangeListener (this);
}

void UsageWatch::follow()
{
    if (numbers.isOn() == isTimerRunning())
        return;

    if (numbers.isOn())
    {
        registry.addListener (this);
        startTimer (1000);
    }
    else
    {
        registry.removeListener (this);
        stopTimer();
    }

    usedAt.reset();
    pointer.reset();
}

void UsageWatch::commandInvoked (const Command& command)
{
    if (! isRepeating())
        numbers.countCommand (command.id);

    hasRun = true;
}

void UsageWatch::timerCallback()
{
    const auto sight = see();
    const auto before = std::exchange (pointer, sight.pointer);
    const auto hasMoved = before.has_value() && *before != sight.pointer;
    const auto isUsed = std::exchange (hasRun, false) || (sight.under != nullptr && (hasMoved || sight.isPressed));

    if (! sight.isInFront)
    {
        usedAt.reset();
        return;
    }

    if (! isUsed)
        return;

    // The time since the sign before is that part's, where the use went on.
    const auto now = getTime();

    if (const auto last = std::exchange (usedAt, now); last.has_value() && part.has_value() && now - *last < longestPause)
        numbers.countTime (*part, now - *last);

    if (const auto found = sight.under != nullptr ? findPart (*sight.under) : std::nullopt; found.has_value())
        part = found;
}
} // namespace phazite::ui
