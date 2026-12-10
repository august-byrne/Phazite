// SPDX-License-Identifier: AGPL-3.0-or-later
// The text a user reads, as the strings table gives it (resources/strings/en/*.json, made into a header an area,
// PhaziteText/<area>.h in the build's folder, by cmake/Strings.cmake). A text of the table is a Text: a constant that a
// constexpr table takes as a std::string_view and the window as a juce::String. A text with parts put in ({{name}}) is a
// function of its parts, and a text that counts ("1 note", "2 notes") a function of its count; each returns a Built, which
// converts to a juce::String as a Text does. This layer includes nothing of the others and no JUCE: every layer may
// include it (src/text/README.md).
#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace phazite::text
{
// A type of string that is made from UTF-8, as juce::String::fromUTF8 (text, bytes) makes one: what a Text and a Built
// convert to, without this layer naming JUCE.
template <typename String>
concept MadeFromUtf8 = requires (const char* utf8, int bytes) {
    { String::fromUTF8 (utf8, bytes) } -> std::same_as<String>;
};

// A type of string whose UTF-8 can be read where it is, ended by a null, as juce::String's toRawUTF8(): what a part of a
// sentence can be. Its bytes are read to the null, as it holds them: a juce::String made of bytes that aren't UTF-8 counts
// three for each in getNumBytesAsUTF8(), more than it holds (known bug 268).
template <typename String>
concept ReadAsUtf8 = requires (const String& text) {
    { text.toRawUTF8() } -> std::convertible_to<const char*>;
};

// A whole number, which a sentence takes as a part and a plural counts: any integer type but bool and the characters.
template <typename Number>
concept WholeNumber =
    std::integral<Number> && ! std::same_as<std::remove_cv_t<Number>, bool> && ! std::same_as<std::remove_cv_t<Number>, char>
    && ! std::same_as<std::remove_cv_t<Number>, wchar_t> && ! std::same_as<std::remove_cv_t<Number>, char8_t>
    && ! std::same_as<std::remove_cv_t<Number>, char16_t> && ! std::same_as<std::remove_cv_t<Number>, char32_t>;

//==============================================================================
// An area of the table: one file of resources/strings/en, made into one header, with its count of texts.
struct Area
{
    std::string_view name {}; // the file's name without .json: "devices-delay"
    int count = 0;
};

// One text of the table, in UTF-8, with its place there: its area and its number in it, in the order of its keys' names (a
// number stable within a build), by which another language's table could be laid over the English one without a caller
// changing.
class Text
{
public:
    constexpr Text() noexcept = default;

    constexpr Text (const char* utf8, std::size_t bytes, const Area* area, int entry) noexcept
        : text (utf8),
          size (bytes),
          place (area),
          number (entry)
    {
    }

    constexpr std::string_view view() const noexcept { return { text, size }; }
    constexpr operator std::string_view() const noexcept { return view(); }

    // As a juce::String (or any string made from UTF-8), wherever one is taken.
    template <MadeFromUtf8 String>
    operator String() const
    {
        return String::fromUTF8 (text, static_cast<int> (size));
    }

    constexpr bool isEmpty() const noexcept { return size == 0; }

    // Its area, or nullptr for an empty Text made by default; and its number there, -1 for that one.
    constexpr const Area* getArea() const noexcept { return place; }
    constexpr int getEntry() const noexcept { return number; }

private:
    const char* text = "";
    std::size_t size = 0;
    const Area* place = nullptr;
    int number = -1;
};

//==============================================================================
// A text with its parts put in, or a list joined: made as it is asked for, and converted to a juce::String (or any string
// made from UTF-8) wherever one is taken. A text with nothing to put in (a plural's form that doesn't say its count:
// "Move Track") is the table's own text, copied nowhere, so that it costs what a literal did.
class Built
{
public:
    explicit Built (std::string utf8) noexcept
        : made (std::move (utf8))
    {
    }

    explicit Built (Text text) noexcept
        : table (text.view())
    {
    }

    std::string_view view() const noexcept { return made.has_value() ? std::string_view (*made) : table; }

    template <MadeFromUtf8 String>
    operator String() const
    {
        const auto utf8 = view();
        return String::fromUTF8 (utf8.data(), static_cast<int> (utf8.size()));
    }

private:
    std::string_view table;
    std::optional<std::string> made; // empty for the table's text, so that no string is made (a debug build's allocates)
};

// A count, which picks a plural's form and is put in where its text says {{count}}.
struct Count
{
    template <WholeNumber Number>
    constexpr Count (Number count) noexcept
        : value (static_cast<std::int64_t> (count))
    {
    }

    std::int64_t value = 0;
};

// What is put into a text where it says {{name}}: a text of the table, another text built from it, a juce::String (or any
// string whose UTF-8 can be read), a std::string_view, or a whole number. A number with decimals or a unit is made text
// by its formatter first. It views what it was made from, so it lives only as an argument, for the call it is passed to.
class Part
{
public:
    constexpr Part (Text part) noexcept
        : text (part.view())
    {
    }
    constexpr Part (std::string_view part) noexcept
        : text (part)
    {
    }
    Part (const Built& part) noexcept
        : text (part.view())
    {
    }

    template <ReadAsUtf8 String>
    Part (const String& part) noexcept
        : text (part.toRawUTF8())
    {
    }

    template <WholeNumber Number>
    Part (Number number) noexcept
        : Part (Count (number))
    {
    }

    Part (Count) noexcept;

    std::string_view view() const noexcept { return digitCount > 0 ? std::string_view (digits, digitCount) : text; }

private:
    std::string_view text;
    char digits[24] {};
    std::size_t digitCount = 0;
};

// A part with the name its text gives it: what a generated function hands fill().
struct Named
{
    std::string_view name;
    Part part;
};

// A text with each {{name}} in it replaced by the part of that name. The generated functions call it; a name a text has
// that no part has stays as it is written.
Built fill (Text, std::initializer_list<Named>);

//==============================================================================
// The forms a text that counts has. English has two, one (1) and other (0, 2, 3...); a language with more forms adds
// them here and its rule to getPluralForm().
enum class PluralForm
{
    one,
    other
};

// The form a count takes: English's rule, the one a second language's table would replace.
PluralForm getPluralForm (Count) noexcept;

//==============================================================================
// Items joined into a list as a sentence lists them, with the table's words: "A", "A and B", "A, B and C".
Built joinList (std::span<const Part>);

inline Built joinList (std::initializer_list<Part> items)
{
    return joinList (std::span<const Part> (items.begin(), items.size()));
}

// Whole texts shown as paragraphs, a blank line between each and the next: what went wrong, then what is asked. The one
// join of whole texts that layout makes, so that no text has to end in a full stop for the next to read right, and none
// holds a line break (the table refuses one). Empty texts are left out.
Built joinParagraphs (std::span<const Part>);

inline Built joinParagraphs (std::initializer_list<Part> paragraphs)
{
    return joinParagraphs (std::span<const Part> (paragraphs.begin(), paragraphs.size()));
}

// Any range of what a Part takes, such as a juce::StringArray.
template <typename Range>
    requires (! std::convertible_to<const Range&, std::span<const Part>>)
Built joinList (const Range& items)
{
    std::vector<Part> parts;

    for (const auto& item : items)
        parts.emplace_back (item);

    return joinList (std::span<const Part> (parts));
}
} // namespace phazite::text
