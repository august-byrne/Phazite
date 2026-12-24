// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RgbColour.h"

namespace phazite
{
juce::String toColourText (RgbColour colour)
{
    const auto digits = (colour.red << 16) | (colour.green << 8) | colour.blue;
    return "#" + juce::String::toHexString (digits).paddedLeft ('0', 6);
}

std::optional<RgbColour> readColourText (const juce::String& text)
{
    // The last eight digits, an alpha's two first: "ff" for a text that has none of its own.
    std::uint32_t digits = 0xff;

    for (auto rest = text.getCharPointer(); ! rest.isEmpty();)
        if (const auto digit = juce::CharacterFunctions::getHexDigitValue (rest.getAndAdvance()); digit >= 0)
            digits = (digits << 4) | (std::uint32_t) digit;

    if ((digits >> 24) == 0)
        return std::nullopt;

    return RgbColour { (std::uint8_t) (digits >> 16), (std::uint8_t) (digits >> 8), (std::uint8_t) digits };
}
} // namespace phazite
