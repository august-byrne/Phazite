// SPDX-License-Identifier: AGPL-3.0-or-later
// The model's colour (src/model/base/RgbColour.h) and its text as a DAWproject has it: how Phazite writes one, and what it reads
// of any text another program wrote there.
#include "TestHelpers.h"
#include "model/base/RgbColour.h"

#include <cstdint>

namespace
{
using phazite::RgbColour;

// A constant, compared by its three numbers, and black where none is given.
static_assert (RgbColour { 0xe6, 0x9f, 0x00 } == RgbColour { 0xe6, 0x9f, 0x00 });
static_assert (RgbColour { 1, 2, 3 } != RgbColour { 0, 2, 3 } && RgbColour { 1, 2, 3 } != RgbColour { 1, 0, 3 }
               && RgbColour { 1, 2, 3 } != RgbColour { 1, 2, 0 });
static_assert (RgbColour {} == RgbColour { 0, 0, 0 });

// What is read of a text (in UTF-8), as Phazite writes that colour; "none" for no colour.
juce::String readAndWrite (const char* text)
{
    const auto colour = phazite::readColourText (juce::String::fromUTF8 (text));
    return colour.has_value() ? phazite::toColourText (*colour) : juce::String ("none");
}
} // namespace

TEST_CASE ("A colour is written as six hexadecimal digits in small letters, and reads back as it was")
{
    CHECK (phazite::toColourText ({ 0x56, 0xb4, 0xe9 }) == "#56b4e9");
    CHECK (phazite::toColourText ({ 0x00, 0x0a, 0x00 }) == "#000a00"); // the zeros in front too
    CHECK (phazite::toColourText ({ 0xff, 0xff, 0xff }) == "#ffffff");
    CHECK (phazite::toColourText ({}) == "#000000");

    // Every value of each part.
    for (int value = 0; value < 256; ++value)
    {
        CAPTURE (value);
        const RgbColour colour { (std::uint8_t) value, (std::uint8_t) (255 - value), (std::uint8_t) (value ^ 0x55) };
        CHECK (phazite::readColourText (phazite::toColourText (colour)) == colour);
    }
}

TEST_CASE ("A colour's text is read as six digits, or as eight whose opaque end is the alpha; any other is no colour")
{
    struct Reading
    {
        const char* text;
        const char* colour;
    };

    const Reading readings[] {
        // DAWproject's own form, in small letters or capitals, with a "#" or without, and with blanks around it.
        { "#ff80ab", "#ff80ab" },
        { "#FF80AB", "#ff80ab" },
        { "#fF80Ab", "#ff80ab" },
        { "ff80ab", "#ff80ab" },
        { "  #ff80ab \t", "#ff80ab" },
        { "#000000", "#000000" },

        // Eight digits: the alpha is the end that is "ff", whichever it is.
        { "#ff56b4e9", "#56b4e9" },
        { "#FF56B4E9", "#56b4e9" },
        { "ff56b4e9", "#56b4e9" },
        { "#56b4e9ff", "#56b4e9" },
        { "#56B4E9FF", "#56b4e9" },
        { "#ff000000", "#000000" },
        { "#000000ff", "#000000" },

        // None where that doesn't tell, or where the colour is seen through.
        { "#ff8000ff", "none" },
        { "#ffffffff", "none" },
        { "#80ff8000", "none" },
        { "#00345678", "none" },
        { "#34567800", "none" },
        { "#00000000", "none" },

        // Any other number of digits.
        { "", "none" },
        { "#", "none" },
        { "#1", "none" },
        { "#fff", "none" },
        { "#ffff", "none" },
        { "#12345", "none" },
        { "#1234567", "none" },
        { "#ff1234567", "none" },
        { "#ff123456ff", "none" },

        // Anything that is no digit, but for one "#" in front and the blanks around it.
        { "##ff80ab", "none" },
        { "#ff 80 ab", "none" },
        { "#ff80ab;", "none" },
        { "#ff80gg", "none" },
        { "#ff\xc3\xa9 80ab", "none" },
        { "0xff80ab", "none" },
        { "#-f80ab", "none" },
        { "   ", "none" },

        // Words and other forms, with digits among their letters: six in "cadetblue", seven in the last.
        { "none", "none" },
        { "red", "none" },
        { "cadetblue", "none" },
        { "transparent", "none" },
        { "rgb(255, 0, 0)", "none" },
        { "rgb(255, 128, 0)", "none" },
    };

    for (const auto& reading : readings)
    {
        CAPTURE (reading.text);
        CHECK (readAndWrite (reading.text) == reading.colour);
    }
}
