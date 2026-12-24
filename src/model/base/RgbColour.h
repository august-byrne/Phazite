// SPDX-License-Identifier: AGPL-3.0-or-later
// A colour as the model holds one (a track colour's exchange colour: model/arrangement/TrackColours.h), and its text as a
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

// The colour of a text another program wrote, or nothing for one that is no colour. Its hexadecimal digits alone count, small
// letters or capitals, wherever they stand, read behind the "ff" of an opaque alpha: the last eight of them all are alpha, red,
// green and blue, and an alpha of 0 is no colour. So "#rrggbb" and "#aarrggbb" are their colours, and a text of four digits or
// fewer ("", "#fff", "red") is none. One of five, seven or more than eight digits, or with its alpha last ("#rrggbbaa"), gives
// a colour too, though not the one it means.
std::optional<RgbColour> readColourText (const juce::String&);
} // namespace phazite
