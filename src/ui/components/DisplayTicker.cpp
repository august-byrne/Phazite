// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DisplayTicker.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace phazite::ui
{
int DisplayTicker::getTicksApart (double timesPerSecond)
{
    if (! (timesPerSecond < (double) ticksPerSecond)) // as quick as the ticker, or quicker (or no number)
        return 1;

    if (! (timesPerSecond > 0.0))
    {
        jassertfalse; // a display that would never be ticked: no rate is 0 or less
        return std::numeric_limits<int>::max();
    }

    // The whole numbers either side of the ticks between its ticks, and of those the one whose rate is nearer to it.
    const auto apart = (double) ticksPerSecond / timesPerSecond;

    if (! (apart < (double) std::numeric_limits<int>::max()))
        return std::numeric_limits<int>::max();

    const auto fewer = std::max (1.0, std::floor (apart)), more = fewer + 1.0;
    const auto rateOf = [] (double ticksBetween) { return (double) ticksPerSecond / ticksBetween; };
    return (int) (rateOf (fewer) - timesPerSecond <= timesPerSecond - rateOf (more) ? fewer : more);
}

//==============================================================================
DisplayTicker::Display::Display (juce::Component& shown, double timesPerSecond)
    : shownBy (shown),
      ticksApart (getTicksApart (timesPerSecond))
{
    ticker->add (*this);
}

DisplayTicker::Display::~Display()
{
    ticker->remove (*this);
}

void DisplayTicker::Display::setTimesPerSecond (double timesPerSecond)
{
    ticksApart = getTicksApart (timesPerSecond);
}

//==============================================================================
DisplayTicker::~DisplayTicker()
{
    stopTimer();
}

void DisplayTicker::add (Display& display)
{
    displays.push_back (&display);
    ++registered;

    if (! isTimerRunning())
        startTimerHz (ticksPerSecond);
}

void DisplayTicker::remove (Display& display)
{
    if (const auto found = std::find (displays.begin(), displays.end(), &display); found != displays.end())
    {
        --registered;

        // During a walk its place stays, empty, so that the walk's indices hold; it goes once the walk is over.
        if (walks > 0)
        {
            *found = nullptr;
            hasGaps = true;
        }
        else
        {
            displays.erase (found);
        }
    }

    if (registered == 0)
        stopTimer();
}

void DisplayTicker::tickNow()
{
    walk (true);
}

void DisplayTicker::tickOnce()
{
    ++ticks;
    walk (false);
}

void DisplayTicker::walk (bool everyDisplay)
{
    // A tick may add or remove displays (an editor that rebuilds a part of itself): those added wait for the next tick, and
    // those removed leave a gap.
    ++walks;
    const auto count = displays.size();

    for (size_t i = 0; i < count; ++i)
    {
        auto* display = displays[i];

        // Gone, or not its turn: nothing, not even whether it shows.
        if (display == nullptr || (! everyDisplay && ticks % (juce::uint64) display->ticksApart != 0))
            continue;

        if (! display->shownBy.isShowing())
        {
            display->showed = false;
            continue;
        }

        // Shown again since its last tick: afresh first, as nothing read its sound meanwhile.
        if (! display->showed)
        {
            display->showed = true;
            display->shownAgain();

            if (displays[i] != display) // gone as it started afresh
                continue;
        }

        display->tick();
    }

    if (--walks == 0 && std::exchange (hasGaps, false))
        displays.erase (std::remove (displays.begin(), displays.end(), nullptr), displays.end());
}

//==============================================================================
bool DrawnNumbers::changed (std::vector<float> numbers)
{
    const auto same =
        numbers.size() == last.size()
        && std::equal (numbers.begin(), numbers.end(), last.begin(), [] (float a, float b) { return juce::exactlyEqual (a, b); });
    last = std::move (numbers);
    return ! same;
}
} // namespace phazite::ui
