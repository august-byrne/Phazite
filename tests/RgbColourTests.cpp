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

TEST_CASE ("A colour's text is read by its hexadecimal digits alone, and is no colour where they are too few or its alpha is 0")
{
    // Worked out by hand from juce::CharacterFunctions::HexParser, which juce::Colour::fromString() reads with, given "ff" and
    // the text: each hexadecimal digit moves those before it up by four of 32 bits, so that the ninth from the end is gone, and
    // any other character is passed over. The upper eight bits are the alpha.
    struct Reading
    {
        const char* text;
        const char* colour;
    };

    const Reading readings[] {
        // By how many digits there are: four or fewer leave the alpha 0, five give it "0f", six the "ff", seven an "f" and the
        // first of them, and eight or more two of their own.
        { "", "none" },
        { "#", "none" },
        { "#1", "none" },
        { "#12", "none" },
        { "#123", "none" },
        { "#1234", "none" },
        { "#12345", "#f12345" },
        { "#123456", "#123456" },
        { "#1234567", "#234567" },
        { "#12345678", "#345678" },
        { "#123456789", "#456789" },
        { "#123456789a", "#56789a" },

        // Of eight or more, an alpha of 0 is no colour, and any other counts for nothing. Black is a colour.
        { "#00345678", "none" },
        { "#100345678", "none" },
        { "#1200345678", "none" },
        { "#00000000", "none" },
        { "#01345678", "#345678" },
        { "#ff000000", "#000000" },
        { "#0123456", "#123456" },
        { "#000000", "#000000" },
        { "#00000", "#f00000" },

        // With the alpha in front ("#aarrggbb") the colour is the text's; with it at the end ("#rrggbbaa") the red is taken for
        // the alpha and the alpha for the blue.
        { "#ffff8000", "#ff8000" },
        { "#80ff8000", "#ff8000" },
        { "#ff8000ff", "#8000ff" },
        { "#00ff80ff", "none" },

        // Capitals as small letters, with a "#" or without; and what is no hexadecimal digit passed over wherever it stands:
        // blanks, the characters beside "0" to "9", "A" to "F" and "a" to "f", one of two bytes in UTF-8.
        { "#FF80AB", "#ff80ab" },
        { "#fF80Ab", "#ff80ab" },
        { "ff80ab", "#ff80ab" },
        { "##ff80ab", "#ff80ab" },
        { "  #ff80ab  ", "#ff80ab" },
        { "#ff 80 ab", "#ff80ab" },
        { "#ff\t80\nab;", "#ff80ab" },
        { "#/:@G`gff80ab", "#ff80ab" },
        { "#ff\xc3\xa9 80ab", "#ff80ab" },
        { "0xff80ab", "#ff80ab" },
        { "0xffff80ab", "#ff80ab" },
        { "   ", "none" },
        { "#ghijkl", "none" },
        { "#ff80gg", "none" },

        // Words and other forms, by the digits among their letters: "red" has two, "cadetblue" six, "rgb" one before its numbers.
        { "none", "none" },
        { "red", "none" },
        { "blue", "none" },
        { "transparent", "none" },
        { "cadetblue", "#cadebe" },
        { "rgb(255, 0, 0)", "#b25500" },
        { "rgb(255, 128, 0)", "#551280" },
    };

    for (const auto& reading : readings)
    {
        CAPTURE (reading.text);
        CHECK (readAndWrite (reading.text) == reading.colour);
    }
}
