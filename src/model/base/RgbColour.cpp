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
    auto written = text.trim();

    if (written.startsWithChar ('#'))
        written = written.substring (1);

    // An alpha, opaque: at the one end that is "ff".
    if (written.length() == 8)
    {
        const auto first = written.startsWithIgnoreCase ("ff"), last = written.endsWithIgnoreCase ("ff");

        if (first == last)
            return std::nullopt;

        written = first ? written.substring (2) : written.dropLastCharacters (2);
    }

    if (written.length() != 6 || ! written.containsOnly ("0123456789abcdefABCDEF"))
        return std::nullopt;

    const auto digits = written.getHexValue32();
    return RgbColour { (std::uint8_t) (digits >> 16), (std::uint8_t) (digits >> 8), (std::uint8_t) digits };
}
} // namespace phazite
