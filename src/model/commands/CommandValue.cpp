// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CommandValue.h"

#include <PhaziteText/model-commands.h>
#include <charconv>
#include <cmath>
#include <limits>
#include <string>
#include <system_error>
#include <unordered_set>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::commands;

CommandValue::CommandValue (bool value)
    : kind (Kind::boolean),
      boolean (value)
{
}

CommandValue::CommandValue (int value)
    : kind (Kind::integer),
      integer (value)
{
}

CommandValue::CommandValue (std::int64_t value)
    : kind (Kind::integer),
      integer (value)
{
}

CommandValue::CommandValue (std::uint64_t value)
    : kind (Kind::integer),
      integer (value > (std::uint64_t) std::numeric_limits<std::int64_t>::max() ? std::numeric_limits<std::int64_t>::max()
                                                                                : (std::int64_t) value)
{
}

CommandValue::CommandValue (double value)
{
    if (std::isfinite (value))
    {
        kind = Kind::number;
        number = value;
    }
}

CommandValue::CommandValue (const juce::String& value)
    : kind (Kind::text),
      text (value)
{
}

CommandValue::CommandValue (const char* utf8)
    : kind (Kind::text),
      text (juce::String::fromUTF8 (utf8 != nullptr ? utf8 : ""))
{
}

CommandValue CommandValue::makeList()
{
    CommandValue value;
    value.kind = Kind::list;
    return value;
}

CommandValue CommandValue::makeRecord()
{
    CommandValue value;
    value.kind = Kind::record;
    return value;
}

std::optional<bool> CommandValue::asBoolean() const
{
    return kind == Kind::boolean ? std::optional<bool> (boolean) : std::nullopt;
}

std::optional<std::int64_t> CommandValue::asInteger() const
{
    if (kind == Kind::integer)
        return integer;

    // 2^63 is the first double past std::int64_t's greatest; -2^63 is its least, and a double.
    if (kind == Kind::number && juce::exactlyEqual (number, std::floor (number)) && number >= -9223372036854775808.0
        && number < 9223372036854775808.0)
        return (std::int64_t) number;

    return std::nullopt;
}

std::optional<double> CommandValue::asNumber() const
{
    if (kind == Kind::number)
        return number;

    if (kind == Kind::integer)
        return (double) integer;

    return std::nullopt;
}

std::optional<juce::String> CommandValue::asText() const
{
    return kind == Kind::text ? std::optional<juce::String> (text) : std::nullopt;
}

const CommandValue& CommandValue::operator[] (int index) const
{
    static const CommandValue none;
    return juce::isPositiveAndBelow (index, size()) ? items[(size_t) index] : none;
}

juce::String CommandValue::getName (int index) const
{
    return kind == Kind::record && juce::isPositiveAndBelow (index, names.size()) ? names[index] : juce::String();
}

const CommandValue* CommandValue::find (const juce::String& name) const
{
    if (kind != Kind::record)
        return nullptr;

    const auto index = names.indexOf (name);
    return index >= 0 ? &items[(size_t) index] : nullptr;
}

void CommandValue::add (CommandValue item)
{
    if (kind == Kind::none)
        kind = Kind::list;

    if (kind != Kind::list)
    {
        jassertfalse; // only a list takes items
        return;
    }

    items.push_back (std::move (item));
}

void CommandValue::set (const juce::String& name, CommandValue value)
{
    if (kind == Kind::none)
        kind = Kind::record;

    if (kind != Kind::record)
    {
        jassertfalse; // only a record has members
        return;
    }

    if (const auto index = names.indexOf (name); index >= 0)
    {
        items[(size_t) index] = std::move (value);
        return;
    }

    names.add (name);
    items.push_back (std::move (value));
}

bool CommandValue::operator== (const CommandValue& other) const
{
    if (kind != other.kind)
        return false;

    switch (kind)
    {
        case Kind::none:
            return true;
        case Kind::boolean:
            return boolean == other.boolean;
        case Kind::integer:
            return integer == other.integer;
        case Kind::number:
            return juce::exactlyEqual (number, other.number); // equal as numbers: 0 and -0 alike
        case Kind::text:
            return text == other.text;
        case Kind::list:
            return items == other.items;
        case Kind::record:
            return names == other.names && items == other.items;
    }

    return false;
}

//==============================================================================
// What a reader of JSON does with what anyone may have written: each refusal says why, with the byte it is at. Outside the
// anonymous namespace, as CommandValue's friend: it adds a record's members, each name checked once against the names
// before it in a set beside the record, without CommandValue::set()'s search.
class JsonReader
{
public:
    JsonReader (std::string_view source, const JsonLimits& limitsToKeep)
        : text (source),
          limits (limitsToKeep)
    {
    }

    JsonRead read()
    {
        if (text.size() > limits.maxBytes)
            return refuse (words::json::tooLong ((juce::int64) limits.maxBytes));

        skipSpace();
        auto value = readValue (0);

        if (! error.isEmpty())
            return refuse (error);

        skipSpace();

        if (at < text.size())
            return refuse (words::json::afterValue ((juce::int64) at));

        return { std::move (value), {} };
    }

private:
    std::string_view text;
    const JsonLimits& limits;
    std::size_t at = 0;
    int itemsRead = 0; // of every list and record so far, which limits.maxItems bounds
    juce::String error;

    static JsonRead refuse (const juce::String& why) { return { std::nullopt, why }; }

    CommandValue fail (const juce::String& why)
    {
        if (error.isEmpty())
            error = why;

        return {};
    }

    bool failed() const noexcept { return error.isNotEmpty(); }
    bool atEnd() const noexcept { return at >= text.size(); }
    char peek() const noexcept { return atEnd() ? '\0' : text[at]; }

    void skipSpace() noexcept
    {
        while (! atEnd() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r'))
            ++at;
    }

    bool takeWord (std::string_view word) noexcept
    {
        if (text.substr (at, word.size()) != word)
            return false;

        at += word.size();
        return true;
    }

    CommandValue readValue (int depth)
    {
        if (atEnd())
            return fail (words::json::unexpectedEnd);

        switch (peek())
        {
            case '{':
                return readRecord (depth + 1);
            case '[':
                return readList (depth + 1);
            case '"':
            {
                auto value = readText();
                return failed() ? CommandValue() : CommandValue (value);
            }
            case 't':
                if (takeWord ("true"))
                    return CommandValue (true);
                break;
            case 'f':
                if (takeWord ("false"))
                    return CommandValue (false);
                break;
            case 'n':
                if (takeWord ("null"))
                    return {};
                break;
            default:
                if (peek() == '-' || (peek() >= '0' && peek() <= '9'))
                    return readNumber();
                break;
        }

        return fail (words::json::unexpected ((juce::int64) at));
    }

    CommandValue readRecord (int depth)
    {
        if (depth > limits.maxDepth)
            return fail (words::json::tooDeep (limits.maxDepth, (juce::int64) at));

        ++at; // the {
        auto record = CommandValue::makeRecord();
        std::unordered_set<std::string> names;
        skipSpace();

        if (peek() == '}')
        {
            ++at;
            return record;
        }

        for (;;)
        {
            skipSpace();

            if (peek() != '"')
                return atEnd() ? fail (words::json::unexpectedEnd) : fail (words::json::unexpected ((juce::int64) at));

            const auto nameAt = at;
            const auto name = readText();

            if (failed())
                return {};

            // Bounded before its name is hashed: the set's hash is no secret, so names made to collide cost at most this many.
            if (record.size() >= limits.maxMembers)
                return fail (words::json::tooManyMembers (limits.maxMembers, (juce::int64) nameAt));

            if (! names.insert (name.toStdString()).second)
                return fail (words::json::nameTwice (name, (juce::int64) nameAt));

            if (itemsRead >= limits.maxItems)
                return fail (words::json::tooMany (limits.maxItems, (juce::int64) nameAt));

            ++itemsRead;

            skipSpace();

            if (peek() != ':')
                return atEnd() ? fail (words::json::unexpectedEnd) : fail (words::json::unexpected ((juce::int64) at));

            ++at;
            skipSpace();
            auto value = readValue (depth);

            if (failed())
                return {};

            record.names.add (name);
            record.items.push_back (std::move (value));
            skipSpace();

            if (peek() == ',')
            {
                ++at;
                continue;
            }

            if (peek() == '}')
            {
                ++at;
                return record;
            }

            return atEnd() ? fail (words::json::unexpectedEnd) : fail (words::json::unexpected ((juce::int64) at));
        }
    }

    CommandValue readList (int depth)
    {
        if (depth > limits.maxDepth)
            return fail (words::json::tooDeep (limits.maxDepth, (juce::int64) at));

        ++at; // the [
        auto list = CommandValue::makeList();
        skipSpace();

        if (peek() == ']')
        {
            ++at;
            return list;
        }

        for (;;)
        {
            skipSpace();

            if (itemsRead >= limits.maxItems)
                return fail (words::json::tooMany (limits.maxItems, (juce::int64) at));

            ++itemsRead;

            auto item = readValue (depth);

            if (failed())
                return {};

            list.add (std::move (item));
            skipSpace();

            if (peek() == ',')
            {
                ++at;
                continue;
            }

            if (peek() == ']')
            {
                ++at;
                return list;
            }

            return atEnd() ? fail (words::json::unexpectedEnd) : fail (words::json::unexpected ((juce::int64) at));
        }
    }

    CommandValue readNumber()
    {
        const auto start = at;
        bool whole = true;

        if (peek() == '-')
            ++at;

        if (peek() == '0')
        {
            ++at;
        }
        else if (peek() >= '1' && peek() <= '9')
        {
            while (peek() >= '0' && peek() <= '9')
                ++at;
        }
        else
        {
            return fail (words::json::badNumber ((juce::int64) start));
        }

        if (peek() == '.')
        {
            whole = false;
            ++at;

            if (! (peek() >= '0' && peek() <= '9'))
                return fail (words::json::badNumber ((juce::int64) start));

            while (peek() >= '0' && peek() <= '9')
                ++at;
        }

        if (peek() == 'e' || peek() == 'E')
        {
            whole = false;
            ++at;

            if (peek() == '+' || peek() == '-')
                ++at;

            if (! (peek() >= '0' && peek() <= '9'))
                return fail (words::json::badNumber ((juce::int64) start));

            while (peek() >= '0' && peek() <= '9')
                ++at;
        }

        // A digit straight after a leading 0 ("01") is no number of JSON's.
        if (peek() >= '0' && peek() <= '9')
            return fail (words::json::badNumber ((juce::int64) start));

        const auto* first = text.data() + start;
        const auto* last = text.data() + at;

        if (whole)
        {
            std::int64_t value = 0;

            if (const auto [end, problem] = std::from_chars (first, last, value); problem == std::errc() && end == last)
                return CommandValue (value);
        }

        double value = 0.0;
        const auto [end, problem] = std::from_chars (first, last, value);

        if (problem == std::errc::result_out_of_range)
        {
            // Too small to hold is near enough to 0; too large to hold is refused.
            if (isTooSmallToHold (std::string_view (first, (size_t) (last - first))))
                return CommandValue (0.0);

            return fail (words::json::numberTooLarge ((juce::int64) start));
        }

        if (problem != std::errc() || end != last || ! std::isfinite (value))
            return fail (words::json::numberTooLarge ((juce::int64) start));

        return CommandValue (value);
    }

    // Whether a number of JSON's that a double can't hold is too near 0 rather than too far from it: the power of ten of
    // its first digit that isn't 0 (its digits before the point and its zeros after it, less one, plus its exponent) is
    // below 0. Its exponent is counted only as far as it can matter.
    static bool isTooSmallToHold (std::string_view number) noexcept
    {
        std::int64_t power = 0;
        bool seenDigit = false, afterPoint = false;
        std::size_t at = number.starts_with ('-') ? 1 : 0;

        for (; at < number.size() && number[at] != 'e' && number[at] != 'E'; ++at)
        {
            if (number[at] == '.')
            {
                afterPoint = true;
            }
            else if (! seenDigit)
            {
                if (number[at] != '0')
                    seenDigit = true;
                else if (afterPoint)
                    --power; // a zero after the point, before the first digit
                else
                    continue;

                if (seenDigit && afterPoint)
                    --power;
            }
            else if (! afterPoint)
            {
                ++power; // another digit before the point
            }
        }

        if (! seenDigit)
            return true;

        if (at < number.size())
        {
            ++at; // the e
            const auto negative = at < number.size() && number[at] == '-';

            if (at < number.size() && (number[at] == '-' || number[at] == '+'))
                ++at;

            std::int64_t exponent = 0;

            for (; at < number.size() && exponent < 100000; ++at)
                exponent = exponent * 10 + (number[at] - '0');

            power += negative ? -exponent : exponent;
        }

        return power < 0;
    }

    // Four hex digits after "\u", or none.
    std::optional<juce::juce_wchar> readHex4()
    {
        if (at + 4 > text.size())
            return std::nullopt;

        juce::juce_wchar value = 0;

        for (int i = 0; i < 4; ++i)
        {
            const auto c = text[at + (size_t) i];
            const auto digit = juce::CharacterFunctions::getHexDigitValue ((juce::juce_wchar) (unsigned char) c);

            if (digit < 0)
                return std::nullopt;

            value = (value << 4) | (juce::juce_wchar) digit;
        }

        at += 4;
        return value;
    }

    // One character of UTF-8 at the reader's place, valid, or U+FFFD for a byte that starts none or one cut short (each
    // byte of it that can't continue it read again as a start).
    juce::juce_wchar readUtf8Character()
    {
        const auto first = (unsigned char) text[at++];

        if (first < 0x80)
            return first;

        int more = 0;
        juce::juce_wchar value = 0, least = 0;

        if (first >= 0xc2 && first <= 0xdf)
        {
            more = 1;
            value = first & 0x1f;
            least = 0x80;
        }
        else if (first >= 0xe0 && first <= 0xef)
        {
            more = 2;
            value = first & 0x0f;
            least = 0x800;
        }
        else if (first >= 0xf0 && first <= 0xf4)
        {
            more = 3;
            value = first & 0x07;
            least = 0x10000;
        }
        else
        {
            return 0xfffd;
        }

        for (int i = 0; i < more; ++i)
        {
            if (atEnd() || ((unsigned char) text[at] & 0xc0) != 0x80)
                return 0xfffd;

            value = (value << 6) | ((unsigned char) text[at++] & 0x3f);
        }

        if (value < least || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
            return 0xfffd;

        return value;
    }

    juce::String readText()
    {
        ++at; // the opening quote
        std::vector<juce::juce_wchar> characters;

        for (;;)
        {
            if (atEnd())
            {
                fail (words::json::unexpectedEnd);
                return {};
            }

            const auto c = (unsigned char) text[at];

            if (c == '"')
            {
                ++at;
                break;
            }

            if (c < 0x20)
            {
                fail (words::json::controlInText ((juce::int64) at));
                return {};
            }

            if (c != '\\')
            {
                characters.push_back (readUtf8Character());
                continue;
            }

            const auto escapeAt = at;
            ++at;

            if (atEnd())
            {
                fail (words::json::unexpectedEnd);
                return {};
            }

            switch (text[at++])
            {
                case '"':
                    characters.push_back ((juce::juce_wchar) '"');
                    break;
                case '\\':
                    characters.push_back ((juce::juce_wchar) '\\');
                    break;
                case '/':
                    characters.push_back ((juce::juce_wchar) '/');
                    break;
                case 'b':
                    characters.push_back ((juce::juce_wchar) '\b');
                    break;
                case 'f':
                    characters.push_back ((juce::juce_wchar) '\f');
                    break;
                case 'n':
                    characters.push_back ((juce::juce_wchar) '\n');
                    break;
                case 'r':
                    characters.push_back ((juce::juce_wchar) '\r');
                    break;
                case 't':
                    characters.push_back ((juce::juce_wchar) '\t');
                    break;
                case 'u':
                {
                    auto unit = readHex4();

                    if (! unit.has_value())
                    {
                        fail (words::json::badEscape ((juce::int64) escapeAt));
                        return {};
                    }

                    auto character = *unit;

                    if (character >= 0xd800 && character <= 0xdbff)
                    {
                        // A high surrogate: its low one must follow, escaped, or it is no character.
                        const auto pairAt = at;

                        if (takeWord ("\\u"))
                        {
                            const auto low = readHex4();

                            if (! low.has_value())
                            {
                                fail (words::json::badEscape ((juce::int64) pairAt));
                                return {};
                            }

                            if (*low >= 0xdc00 && *low <= 0xdfff)
                            {
                                character = 0x10000 + ((character - 0xd800) << 10) + (*low - 0xdc00);
                            }
                            else
                            {
                                character = 0xfffd;
                                at = pairAt; // the escape after it is a character of its own
                            }
                        }
                        else
                        {
                            character = 0xfffd;
                        }
                    }
                    else if ((character >= 0xdc00 && character <= 0xdfff) || character == 0)
                    {
                        character = 0xfffd; // a low surrogate alone, or NUL, which a juce::String can't hold
                    }

                    characters.push_back (character);
                    break;
                }
                default:
                    fail (words::json::badEscape ((juce::int64) escapeAt));
                    return {};
            }
        }

        characters.push_back (0);
        return juce::String (juce::CharPointer_UTF32 (characters.data()));
    }
};

namespace
{
    void writeText (std::string& out, const juce::String& text)
    {
        out += '"';

        for (const auto* c = text.toRawUTF8(); *c != 0; ++c)
        {
            const auto byte = (unsigned char) *c;

            switch (byte)
            {
                case '"':
                    out += "\\\"";
                    break;
                case '\\':
                    out += "\\\\";
                    break;
                case '\n':
                    out += "\\n";
                    break;
                case '\r':
                    out += "\\r";
                    break;
                case '\t':
                    out += "\\t";
                    break;
                case '\b':
                    out += "\\b";
                    break;
                case '\f':
                    out += "\\f";
                    break;
                default:
                    if (byte < 0x20)
                    {
                        static constexpr char hex[] = "0123456789abcdef";
                        out += "\\u00";
                        out += hex[byte >> 4];
                        out += hex[byte & 15];
                    }
                    else
                    {
                        out += (char) byte;
                    }
                    break;
            }
        }

        out += '"';
    }

    void writeValue (std::string& out, const CommandValue& value)
    {
        switch (value.getKind())
        {
            case CommandValue::Kind::none:
                out += "null";
                return;
            case CommandValue::Kind::boolean:
                out += *value.asBoolean() ? "true" : "false";
                return;
            case CommandValue::Kind::integer:
            {
                char buffer[24];
                const auto [end, problem] = std::to_chars (buffer, buffer + sizeof (buffer), *value.asInteger());
                jassert (problem == std::errc());
                out.append (buffer, end);
                return;
            }
            case CommandValue::Kind::number:
            {
                // A number that is whole keeps a fraction, so that it reads back as a number, not a whole number.
                char buffer[32];
                const auto [end, problem] = std::to_chars (buffer, buffer + sizeof (buffer), *value.asNumber());
                jassert (problem == std::errc());
                out.append (buffer, end);

                if (std::string_view (buffer, (size_t) (end - buffer)).find_first_of (".eE") == std::string_view::npos)
                    out += ".0";

                return;
            }
            case CommandValue::Kind::text:
                writeText (out, *value.asText());
                return;
            case CommandValue::Kind::list:
            {
                out += '[';

                for (int i = 0; i < value.size(); ++i)
                {
                    if (i > 0)
                        out += ',';

                    writeValue (out, value[i]);
                }

                out += ']';
                return;
            }
            case CommandValue::Kind::record:
            {
                out += '{';

                for (int i = 0; i < value.size(); ++i)
                {
                    if (i > 0)
                        out += ',';

                    writeText (out, value.getName (i));
                    out += ':';
                    writeValue (out, value[i]);
                }

                out += '}';
                return;
            }
        }
    }
} // namespace

JsonRead readJson (std::string_view utf8, const JsonLimits& limits)
{
    return JsonReader (utf8, limits).read();
}

std::string writeJson (const CommandValue& value)
{
    std::string out;
    writeValue (out, value);
    return out;
}
} // namespace phazite
