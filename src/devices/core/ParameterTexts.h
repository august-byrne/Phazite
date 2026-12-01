// SPDX-License-Identifier: AGPL-3.0-or-later
// The IDs and names of the parameters of a part a device has several of (an EQ's bands, a drum sampler's pads), made as the
// program compiles, so that they have the static storage a ParameterInfo's views of them need: each a prefix, the part's
// number, a separator and its field's own text ("band1On" and "Band 1 On", "pad36Level" and "Pad 36 Level"). The IDs are
// saved in projects.
#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace phazite::devices
{
// Called only where a text can't be made: not constexpr, so that the program that asks for it doesn't compile.
inline void textCantBeMade()
{
}

// A short text made as the program compiles (only then: its appenders are consteval). One longer than it holds, or with a
// number below 0, doesn't compile.
struct FixedText
{
    // A plain array: these loops run at compile time for thousands of texts, and a subscript of std::array is a call each,
    // which counts toward the compiler's limit on the steps of one constant (Clang's: about a million).
    static constexpr std::size_t capacity = 32;
    char chars[capacity] {};
    std::size_t size = 0;

    consteval void append (std::string_view text)
    {
        if (text.size() > capacity - size)
            textCantBeMade();

        const auto* from = text.data();

        for (std::size_t i = 0; i < text.size(); ++i)
            chars[size++] = from[i];
    }

    // A number of 0 or more, without a 0 before it.
    consteval void append (int number)
    {
        if (number < 0)
            textCantBeMade();

        char digits[10] {};
        std::size_t count = 0;

        do
        {
            digits[count++] = (char) ('0' + number % 10);
            number /= 10;
        } while (number > 0);

        if (count > capacity - size)
            textCantBeMade();

        while (count > 0)
            chars[size++] = digits[--count];
    }

    constexpr std::string_view view() const { return { chars, size }; }
};

// The texts of numParts parts, numbered from firstNumber, each with every field in order: part p's field f at
// p * numFields + f, as a device lays out the parameters of its parts. Made as the program compiles, only.
template <int numParts, std::size_t numFields>
consteval auto makePartTexts (std::string_view prefix, int firstNumber, std::string_view separator,
                              const std::string_view (&fields)[numFields])
{
    std::array<FixedText, (std::size_t) numParts * numFields> made {};

    for (int part = 0; part < numParts; ++part)
    {
        for (std::size_t field = 0; field < numFields; ++field)
        {
            auto& text = made[(std::size_t) part * numFields + field];
            text.append (prefix);
            text.append (firstNumber + part);
            text.append (separator);
            text.append (fields[field]);
        }
    }

    return made;
}
} // namespace phazite::devices
