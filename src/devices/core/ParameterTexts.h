// SPDX-License-Identifier: AGPL-3.0-or-later
// The IDs and names of the parameters of a part a device has several of (an EQ's bands, a drum sampler's pads), made as the
// program compiles, so that they have the static storage a ParameterInfo's views of them need: an ID a prefix, the part's
// number, a separator and its field's own ID ("band1On", "pad36Level"), saved in projects; a name a text of the strings
// table with the part's number and its field's name put in ("Pad {{number}} {{field}}": "Pad 36 Level").
#pragma once

#include <array>
#include <cstddef>
#include <initializer_list>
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

//==============================================================================
// A part put into a text of the table as the program compiles: a text, or a number of 0 or more.
struct FixedPart
{
    std::string_view name;
    std::string_view text {};
    int number = -1;
};

// A text of the strings table with parts ("Pad {{number}} {{field}}", src/text/README.md) split once at its parts: the
// texts between them, and the name of each part, in order. One with more parts than it holds, or a {{ without its }},
// doesn't compile.
struct FixedPattern
{
    static constexpr std::size_t maxParts = 4;
    std::string_view between[maxParts + 1] {};
    std::string_view parts[maxParts] {};
    std::size_t numParts = 0;

    consteval explicit FixedPattern (std::string_view pattern)
    {
        for (;;)
        {
            const auto open = pattern.find ("{{");

            if (open == std::string_view::npos)
            {
                between[numParts] = pattern;
                return;
            }

            const auto close = pattern.find ("}}", open + 2);

            if (close == std::string_view::npos || numParts == maxParts)
                textCantBeMade();

            between[numParts] = pattern.substr (0, open);
            parts[numParts++] = pattern.substr (open + 2, close - open - 2);
            pattern = pattern.substr (close + 2);
        }
    }

    // The text with each part put in, from those given by name. A part the pattern names but isn't given doesn't compile.
    consteval FixedText fill (std::initializer_list<FixedPart> given) const
    {
        FixedText made;

        for (std::size_t i = 0; i <= numParts; ++i)
        {
            made.append (between[i]);

            if (i == numParts)
                break;

            const FixedPart* found = nullptr;

            for (const auto& part : given)
                if (part.name == parts[i])
                    found = &part;

            if (found == nullptr)
                textCantBeMade();
            else if (found->number >= 0)
                made.append (found->number);
            else
                made.append (found->text);
        }

        return made;
    }
};

// The names of numParts parts, numbered from firstNumber, each with every field in order, from a text of the table that
// puts in a part's {{number}} and its {{field}} ("Pad {{number}} {{field}}"): part p's field f at p * numFields + f, as
// makePartTexts() lays them out. Made as the program compiles, only.
template <int numParts, std::size_t numFields>
consteval auto makePartNames (std::string_view pattern, int firstNumber, const std::string_view (&fields)[numFields])
{
    const FixedPattern split { pattern };
    std::array<FixedText, (std::size_t) numParts * numFields> made {};

    for (int part = 0; part < numParts; ++part)
        for (std::size_t field = 0; field < numFields; ++field)
            made[(std::size_t) part * numFields + field] =
                split.fill ({ { .name = "number", .number = firstNumber + part }, { .name = "field", .text = fields[field] } });

    return made;
}
} // namespace phazite::devices
