// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Held.h"
#include "internal/SongText.h"

#include <charconv>
#include <cmath>
#include <limits>
#include <system_error>

namespace phazite
{
namespace
{
    bool isDigit (char c) noexcept
    {
        return c >= '0' && c <= '9';
    }

    // A text's leading whole number as juce::String's getIntValue() and getLargeIntValue() read one, for a text that starts with
    // a digit, or a minus and a digit, of fewer digits than the type can overflow by (none for any other: its reading is
    // juce::String's own, which holds a number past the type's range at its end): the digits up to the first character that
    // isn't one.
    template <typename Int>
    std::optional<Int> readLeadingWhole (std::string_view text) noexcept
    {
        const auto negative = ! text.empty() && text.front() == '-';
        const auto start = negative ? (size_t) 1 : (size_t) 0;
        constexpr size_t mostDigits = std::numeric_limits<Int>::digits10;

        if (text.size() <= start || ! isDigit (text[start]))
            return std::nullopt;

        Int value = 0;
        auto i = start;

        for (; i < text.size() && isDigit (text[i]); ++i)
        {
            if (i - start >= mostDigits)
                return std::nullopt;

            value = (Int) (value * 10 + (text[i] - '0'));
        }

        return negative ? (Int) -value : value;
    }

    bool isVisible (char c) noexcept
    {
        return c > ' ' && c < 127;
    }

    void appendCodePoint (std::uint32_t c, std::string& into)
    {
        if (c < 0x80)
        {
            into += (char) c;
        }
        else if (c < 0x800)
        {
            into += (char) (0xc0 | (c >> 6));
            into += (char) (0x80 | (c & 0x3f));
        }
        else if (c < 0x10000)
        {
            into += (char) (0xe0 | (c >> 12));
            into += (char) (0x80 | ((c >> 6) & 0x3f));
            into += (char) (0x80 | (c & 0x3f));
        }
        else
        {
            into += (char) (0xf0 | (c >> 18));
            into += (char) (0x80 | ((c >> 12) & 0x3f));
            into += (char) (0x80 | ((c >> 6) & 0x3f));
            into += (char) (0x80 | (c & 0x3f));
        }
    }
} // namespace

namespace xml
{
    void appendUnescaped (std::string_view raw, std::string& into)
    {
        for (size_t i = 0; i < raw.size();)
        {
            const auto end = raw[i] == '&' ? raw.find (';', i) : std::string_view::npos;

            if (end == std::string_view::npos)
            {
                into += raw[i++];
                continue;
            }

            const auto entity = raw.substr (i + 1, end - i - 1);
            i = end + 1;

            if (entity == "amp")
                into += '&';
            else if (entity == "lt")
                into += '<';
            else if (entity == "gt")
                into += '>';
            else if (entity == "quot")
                into += '"';
            else if (entity == "apos")
                into += '\'';
            else if (entity.size() > 1 && entity.front() == '#')
            {
                const auto hex = entity[1] == 'x' || entity[1] == 'X';
                appendCodePoint (readCharacterReference (entity.substr (hex ? 2 : 1), hex).value_or (0xfffd), into);
            }
        }
    }

    std::optional<std::uint32_t> readCharacterReference (std::string_view digits, bool hex) noexcept
    {
        while (! digits.empty() && digits.front() == '0')
            digits.remove_prefix (1);

        // Past seven digits, either way, no character (U+10FFFF is 1114111 and 10FFFF).
        if (digits.empty() || digits.size() > 7)
            return std::nullopt;

        std::uint32_t code = 0;
        const auto read = std::from_chars (digits.data(), digits.data() + digits.size(), code, hex ? 16 : 10);

        if (read.ec != std::errc() || read.ptr != digits.data() + digits.size() || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
            return std::nullopt;

        return code;
    }

    bool isCharacterReference (std::string_view digits, bool hex) noexcept
    {
        return readCharacterReference (digits, hex).has_value();
    }
} // namespace xml

Held Held::ofText (std::string_view raw, bool escaped) noexcept
{
    Held held;
    held.kind = escaped ? Kind::escapedText : Kind::text;
    held.raw = raw;
    return held;
}

Held Held::ofVar (const juce::var& value) noexcept
{
    Held held;

    if (! value.isVoid())
    {
        held.kind = Kind::var;
        held.var = &value;
    }

    return held;
}

Held::Held (bool value) noexcept
    : kind (Kind::boolean),
      whole64 (value ? 1 : 0)
{
}

Held::Held (int value) noexcept
    : kind (Kind::int32),
      whole64 (value)
{
}

Held::Held (std::int64_t value) noexcept
    : kind (Kind::int64),
      whole64 (value)
{
}

Held::Held (double value) noexcept
    : kind (Kind::number),
      real (value)
{
}

bool Held::isNone() const noexcept
{
    return kind == Kind::none;
}

bool Held::isText() const noexcept
{
    return kind == Kind::text || kind == Kind::escapedText || (kind == Kind::var && var->isString());
}

bool Held::isSwitch() const noexcept
{
    return kind == Kind::boolean || (kind == Kind::var && var->isBool());
}

bool Held::isWhole() const noexcept
{
    return kind == Kind::int32 || kind == Kind::int64 || (kind == Kind::var && (var->isInt() || var->isInt64()));
}

bool Held::isNumber() const noexcept
{
    return kind == Kind::number || (kind == Kind::var && var->isDouble());
}

std::optional<std::string_view> Held::getRaw() const noexcept
{
    if (kind == Kind::text || kind == Kind::escapedText)
        return raw;

    return std::nullopt;
}

bool Held::isEscaped() const noexcept
{
    return kind == Kind::escapedText;
}

std::optional<std::string_view> Held::unescaped (std::optional<std::string>& buffer) const
{
    if (kind == Kind::text)
        return raw;

    if (kind != Kind::escapedText)
        return std::nullopt;

    auto& unescapedText = buffer.emplace();
    xml::appendUnescaped (raw, unescapedText);
    return std::string_view (unescapedText);
}

std::optional<double> Held::number() const
{
    switch (kind)
    {
        case Kind::none:
            return std::nullopt;
        case Kind::boolean:
        case Kind::int32:
        case Kind::int64:
            return (double) whole64;
        case Kind::number:
            return real;
        case Kind::var:
            return readValueNumber (*var);
        case Kind::text:
        case Kind::escapedText:
            break;
    }

    std::optional<std::string> buffer;
    const auto text = *unescaped (buffer);

    // Text that starts and ends with a visible character, as nearly every number does, read as readValueNumber() reads it,
    // without a juce::String made; any other through it.
    if (text.empty() || ! isVisible (text.front()) || ! isVisible (text.back()))
        return readValueNumber (toVar());

    double read = 0.0;
    const auto result = std::from_chars (text.data(), text.data() + text.size(), read);

    if (result.ec == std::errc::result_out_of_range)
        return std::numeric_limits<double>::infinity();

    if (result.ec != std::errc() || result.ptr != text.data() + text.size())
        return std::nullopt;

    return read;
}

std::uint64_t Held::id() const
{
    if (kind == Kind::text)
        if (const auto read = readLeadingWhole<std::int64_t> (raw))
            return (std::uint64_t) *read;

    if (kind == Kind::int32 || kind == Kind::int64)
        return (std::uint64_t) whole64;

    return (std::uint64_t) toVar().toString().getLargeIntValue();
}

std::int64_t Held::wholeLarge() const
{
    if (kind == Kind::text)
        if (const auto read = readLeadingWhole<std::int64_t> (raw))
            return *read;

    return (juce::int64) toVar();
}

int Held::whole() const
{
    if (kind == Kind::text)
        if (const auto read = readLeadingWhole<int> (raw))
            return *read;

    return (int) toVar();
}

bool Held::isOn() const
{
    if (kind == Kind::text && raw.size() == 1 && (raw.front() == '1' || raw.front() == '0'))
        return raw.front() == '1';

    return (bool) toVar();
}

double Held::toDouble() const
{
    return (double) toVar();
}

juce::String Held::text() const
{
    switch (kind)
    {
        case Kind::none:
            return {};
        case Kind::text:
            return juce::String::fromUTF8 (raw.data(), (int) raw.size());
        case Kind::escapedText:
        {
            std::string buffer;
            xml::appendUnescaped (raw, buffer);
            return juce::String::fromUTF8 (buffer.data(), (int) buffer.size());
        }
        case Kind::var:
            return var->toString();
        case Kind::boolean:
        case Kind::int32:
        case Kind::int64:
        case Kind::number:
            break;
    }

    return toVar().toString();
}

bool Held::equalsText (std::string_view text) const
{
    std::optional<std::string> buffer;

    if (const auto own = unescaped (buffer))
        return *own == text;

    // A tree's text compared by its own UTF-8, nothing made of either.
    if (kind == Kind::var && var->isString())
    {
        const auto string = var->toString();
        return std::string_view (string.toRawUTF8(), string.getNumBytesAsUTF8()) == text;
    }

    return this->text() == juce::String::fromUTF8 (text.data(), (int) text.size());
}

juce::var Held::toVar() const
{
    switch (kind)
    {
        case Kind::none:
            return {};
        case Kind::text:
        case Kind::escapedText:
            return text();
        case Kind::var:
            return *var;
        case Kind::boolean:
            return whole64 != 0;
        case Kind::int32:
            return (int) whole64;
        case Kind::int64:
            return (juce::int64) whole64;
        case Kind::number:
            return real;
    }

    return {};
}

bool Held::isSameVar (const Held& other) const
{
    // Two texts of a file's compared by their bytes, unescaped, as juce::var compares two strings: nothing made of them.
    std::optional<std::string> mine, others;

    if (const auto a = unescaped (mine), b = other.unescaped (others); a.has_value() && b.has_value())
        return *a == *b;

    return toVar() == other.toVar();
}
} // namespace phazite
