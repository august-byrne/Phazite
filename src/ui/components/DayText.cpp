// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DayText.h"

namespace phazite::ui
{
juce::String describeDay (juce::Time time)
{
    return time.formatted ("%d %b %Y"); // not user text: a day's format
}

juce::String describeTimeOfDay (juce::Time time)
{
    return time.formatted ("%H:%M"); // not user text: a time's format
}
} // namespace phazite::ui
