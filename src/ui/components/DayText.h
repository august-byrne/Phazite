// SPDX-License-Identifier: AGPL-3.0-or-later
// A day as the window writes it where the year may matter, "28 Jan 2027", and a time of day, "14:05", both where the user is:
// when a song shared by a link ends, and when a listener wrote a note.
#pragma once

#include <juce_core/juce_core.h>

namespace phazite::ui
{
juce::String describeDay (juce::Time);
juce::String describeTimeOfDay (juce::Time);
} // namespace phazite::ui
