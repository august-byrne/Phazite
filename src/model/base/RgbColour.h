// SPDX-License-Identifier: AGPL-3.0-or-later
// A colour as the model holds one (a track colour's exchange colour: model/base/TrackColours.h), and its text as a
// DAWproject has it. The model draws nothing and doesn't include juce_graphics, so it is no juce::Colour: the window makes one
// of it with ui::toColour() (ui/theme/DesignTokens.h).
#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <optional>

namespace phazite
{
// Red, green and blue in sRGB, each from 0 to 255. No alpha: a colour here is opaque.
struct RgbColour
{
    std::uint8_t red = 0, green = 0, blue = 0;

    constexpr bool operator== (const RgbColour&) const noexcept = default;
};

// The colour as text, as DAWproject writes one: "#rrggbb", in small letters.
juce::String toColourText (RgbColour);

// The colour of a text another program wrote: "#rrggbb", as DAWproject has it, in small letters or capitals, and without the
// "#" too. One of eight digits has an alpha at one end or the other ("#aarrggbb", "#rrggbbaa"): the end that is "ff", as a
// DAW's colours are opaque. Nothing for any other text ("#fff", "rgb(255, 0, 0)", "red"), nor for eight digits of which both
// ends are "ff" or neither: no colour rather than one the text doesn't mean.
std::optional<RgbColour> readColourText (const juce::String&);
} // namespace phazite
