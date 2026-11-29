// SPDX-License-Identifier: AGPL-3.0-or-later
// A property's value as an element view gives it (ElementView.h): none, a text of a song's file (a view into its bytes, its
// entities unescaped as it is read, XmlReader.h), a juce::var of a tree's, or a value a loader's pass set (a switch, a whole
// number, a number). Each reading below is the one rule for reading a song's value, whichever view gave it: what juce::var's
// conversions give for the same value (a text as a juce::String held in a var), so that a song reads the same from its
// file and from a tree. Any thread; a Held of a text or a var is valid as long as what it points into.
#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace phazite
{
class Held
{
public:
    Held() noexcept = default; // none

    // A file's text, as its bytes are between the quotes (escaped: holding entities, unescaped as it is read), or a text as
    // it is (escaped false). The bytes are UTF-8 and hold no NUL (XmlReader.h checks both).
    static Held ofText (std::string_view raw, bool escaped) noexcept;

    // A tree's value, which the tree keeps.
    static Held ofVar (const juce::var&) noexcept;

    explicit Held (bool) noexcept;
    explicit Held (int) noexcept;
    explicit Held (std::int64_t) noexcept;
    explicit Held (double) noexcept;

    bool isNone() const noexcept;
    bool isText() const noexcept;   // as juce::var::isString()
    bool isSwitch() const noexcept; // as isBool()
    bool isWhole() const noexcept;  // as isInt() || isInt64()
    bool isNumber() const noexcept; // as isDouble()

    // A number as the song reads one (SongText.h: readValueNumber()): a number's own, a switch's as 1 or 0, text that is a
    // number and nothing else, trimmed; infinity for text past a double; none for anything else.
    std::optional<double> number() const;

    // An ID (Schema.h: readID()): the text's leading whole number as juce::String::getLargeIntValue() reads it.
    std::uint64_t id() const;

    // A switch, as juce::var reads one: a whole number not 0, or the text "true" or "yes" in any case.
    bool isOn() const;

    // A whole number, as juce::var's int and int64 conversions read one (a text's leading digits).
    int whole() const;
    std::int64_t wholeLarge() const;

    // A number as juce::var's double conversion reads one (a text by juce::String::getDoubleValue()): for the few readers
    // that read one so.
    double toDouble() const;

    // The text, unescaped (a number's as juce::var writes it).
    juce::String text() const;

    // Whether its text is this, compared without a juce::String made where it is a file's text without entities.
    bool equalsText (std::string_view) const;

    // As a juce::var holds it: a text as a string, a switch, a whole number, a number; void for none.
    juce::var toVar() const;

    // Whether two values are the same juce::var (juce::var's ==).
    bool isSameVar (const Held&) const;

    // A file's text without its entities: its bytes as they are where it holds none, or what they say unescaped into a string
    // made in the buffer given (none made for the many without an entity); nothing for another kind of value.
    std::optional<std::string_view> unescaped (std::optional<std::string>& buffer) const;

    // A file's text as its bytes are, entities and all, and whether it holds any; nothing for another kind of value.
    std::optional<std::string_view> getRaw() const noexcept;
    bool isEscaped() const noexcept;

private:
    enum class Kind : std::uint8_t
    {
        none,
        text,
        escapedText,
        var,
        boolean,
        int32,
        int64,
        number
    };

    Kind kind = Kind::none;
    std::string_view raw {};
    const juce::var* var = nullptr;
    std::int64_t whole64 = 0;
    double real = 0.0;
};

namespace xml
{
    // A value's text with its entities (the five named ones and character references, which XmlReader.h checked as it read)
    // as the characters they stand for, appended to the string given. A reference to what is no character (0, a surrogate,
    // past U+10FFFF, or digits past any character) is U+FFFD, as a byte that isn't UTF-8 is.
    void appendUnescaped (std::string_view raw, std::string& into);

    // The character a reference's digits (decimal, or hexadecimal) stand for, with any count of leading zeros; none for what
    // is no character. The one reading of a reference, the reader's and appendUnescaped()'s.
    std::optional<std::uint32_t> readCharacterReference (std::string_view digits, bool hex) noexcept;
    bool isCharacterReference (std::string_view digits, bool hex) noexcept;
} // namespace xml
} // namespace phazite
