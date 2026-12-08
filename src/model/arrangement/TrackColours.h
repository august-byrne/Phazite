// SPDX-License-Identifier: AGPL-3.0-or-later
// The palette tracks get their colors from, which sections, song outlines and imported files use too.
#pragma once

#include "text/Text.h"

#include <juce_graphics/juce_graphics.h>

#include <array>
#include <optional>

namespace phazite
{
// The palette's keys, which code and song outlines find a color by (findTrackColour()), in any case: never shown.
namespace trackColourKeys
{
    inline constexpr const char* orange = "Orange";                // not user text: a color's key
    inline constexpr const char* skyBlue = "Sky blue";             // not user text: a color's key
    inline constexpr const char* bluishGreen = "Bluish green";     // not user text: a color's key
    inline constexpr const char* yellow = "Yellow";                // not user text: a color's key
    inline constexpr const char* blue = "Blue";                    // not user text: a color's key
    inline constexpr const char* vermilion = "Vermilion";          // not user text: a color's key
    inline constexpr const char* reddishPurple = "Reddish purple"; // not user text: a color's key
    inline constexpr const char* gray = "Gray";                    // not user text: a color's key
} // namespace trackColourKeys

// The colors tracks get, in turn: Okabe and Ito's palette (2008), which color-blind users can tell
// apart, with grey instead of black so it shows on dark backgrounds.
struct TrackColour
{
    juce::Colour colour;
    const char* key; // what code and song outlines find it by ("Sky blue"), never shown
    text::Text name; // for menus and screen readers, from the strings table
};

const std::array<TrackColour, 8>& getTrackColours();

// The palette's color of this key ("Sky blue", "Vermilion"...), whatever its case; nothing if there is none.
std::optional<juce::Colour> findTrackColour (const juce::String& key);
} // namespace phazite
