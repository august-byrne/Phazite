// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SongText.h"
#include "internal/ElementSink.h"
#include "internal/SchemaDescription.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace phazite
{
namespace
{
    // What XML 1.0 can't hold, not even as a character reference: a control character but a tab and line ends, a surrogate
    // (which a juce::String can hold alone, and the reader would read as U+FFFD), U+FFFE and U+FFFF.
    bool isForbiddenInXml (juce::juce_wchar c) noexcept
    {
        return (c < 0x20 && c != 0x09 && c != 0x0a && c != 0x0d) || (c >= 0xd800 && c <= 0xdfff) || c == 0xfffe || c == 0xffff;
    }

    juce::String withoutForbidden (const juce::String& text)
    {
        for (auto p = text.getCharPointer(); ! p.isEmpty();)
        {
            if (isForbiddenInXml (p.getAndAdvance()))
            {
                juce::String kept;

                for (auto q = text.getCharPointer(); ! q.isEmpty();)
                    if (const auto c = q.getAndAdvance(); ! isForbiddenInXml (c))
                        kept += juce::String::charToString (c);

                return kept;
            }
        }

        return text;
    }

    bool holdsForbidden (const juce::String& text)
    {
        for (auto p = text.getCharPointer(); ! p.isEmpty();)
            if (isForbiddenInXml (p.getAndAdvance()))
                return true;

        return false;
    }

} // namespace

std::string_view writeNumber (double number, NumberText& text)
{
    if (! std::isfinite (number))
        return std::isnan (number) ? "nan" : (number > 0 ? "inf" : "-inf");

    const auto begin = text.data(), end = text.data() + text.size();

    // A whole number in its digits (as far as a double holds whole numbers exactly).
    if (juce::exactlyEqual (number, std::trunc (number)) && std::abs (number) < 1.0e15)
        return { begin, (size_t) (std::to_chars (begin, end, (juce::int64) number).ptr - begin) };

    // A float's value in the fewest digits that read back as that float; any other in 15 significant digits, as C's
    // "%.15g" writes it, so that what arithmetic leaves past them ("8.000000000000004") is no change.
    const auto isFloats =
        std::abs (number) <= (double) std::numeric_limits<float>::max() && juce::exactlyEqual ((double) (float) number, number);
    const auto written =
        isFloats ? std::to_chars (begin, end, (float) number) : std::to_chars (begin, end, number, std::chars_format::general, 15);
    return { begin, (size_t) (written.ptr - begin) };
}

namespace
{
    // The text writeValue() writes for a switch or a number, into a buffer of the caller's; nothing for any other value.
    std::optional<std::string_view> writeNumberOrSwitch (const juce::var& value, NumberText& text)
    {
        if (value.isBool())
            return (bool) value ? "1" : "0";

        if (value.isInt() || value.isInt64())
            return std::string_view { text.data(), (size_t) (std::to_chars (text.data(), text.data() + text.size(), (juce::int64) value).ptr
                                                             - text.data()) };

        if (value.isDouble())
            return writeNumber ((double) value, text);

        return std::nullopt;
    }

} // namespace

juce::String writeValue (const juce::var& value)
{
    NumberText text;

    if (const auto written = writeNumberOrSwitch (value, text))
        return juce::String (written->data(), written->size());

    return withoutForbidden (value.toString());
}

std::optional<double> readValueNumber (const juce::var& value)
{
    if (value.isInt() || value.isInt64() || value.isDouble() || value.isBool())
        return (double) value;

    if (! value.isString())
        return std::nullopt;

    const auto read = [] (std::string_view text) -> std::optional<double>
    {
        double number = 0.0;
        const auto result = std::from_chars (text.data(), text.data() + text.size(), number);

        if (result.ec == std::errc::result_out_of_range)
            return std::numeric_limits<double>::infinity();

        if (text.empty() || result.ec != std::errc() || result.ptr != text.data() + text.size())
            return std::nullopt;

        return number;
    };

    const auto string = value.toString();
    const auto isVisible = [] (char c) { return c > ' ' && c < 127; };

    // Its own UTF-8 where trimming takes nothing off (it starts and ends with a visible ASCII character), as nearly every
    // number does: no copy made for each of a song's numbers. Its bytes as they are, up to their end: a text from a file
    // anyone wrote needn't be UTF-8, and the count JUCE works out from its characters (getNumBytesAsUTF8()) is then not the
    // count it holds.
    if (const std::string_view text (string.toRawUTF8()); ! text.empty() && isVisible (text.front()) && isVisible (text.back()))
        return read (text);

    return read (string.trim().toStdString());
}

double readDescribed (const juce::var& held, const schema::PropertyDescription& property)
{
    return readDescribed (Held::ofVar (held), property);
}

double readDescribed (const Held& held, const schema::PropertyDescription& property)
{
    const auto& range = property.getRange();
    const auto number = held.number();

    if (! number.has_value() || ! std::isfinite (*number))
        return range.has_value() ? range->fallback.value_or (0.0) : 0.0;

    return keepDescribed (*number, property);
}

double readDescribed (const juce::ValueTree& element, const schema::PropertyDescription& property)
{
    return readDescribed (element[property], property);
}

double keepRanged (double number, const schema::Range& range)
{
    auto kept = juce::jlimit (range.low, range.high, range.whole ? std::round (number) : number);

    if (range.powersOfTwo)
        kept = std::exp2 (std::round (std::log2 (kept)));

    return juce::exactlyEqual (kept, 0.0) ? 0.0 : kept; // no value read is -0
}

bool isOutsideRange (double number, const schema::Range& range)
{
    const auto kept = range.whole ? std::round (number) : number;
    return kept < range.low || kept > range.high;
}

double keepDescribed (double number, const schema::PropertyDescription& property)
{
    const auto& range = property.getRange();
    return range.has_value() ? keepRanged (number, *range) : number;
}

BeatPosition keepDescribed (BeatPosition beat, const schema::PropertyDescription& property)
{
    return BeatPosition::fromBeats (keepDescribed (beat.inBeats(), property));
}

BeatDuration keepDescribed (BeatDuration beats, const schema::PropertyDescription& property)
{
    return BeatDuration::fromBeats (keepDescribed (beats.inBeats(), property));
}

BeatDuration keepDistanceDescribed (BeatDuration distance, BeatPosition earliest, BeatPosition latest,
                                    const schema::PropertyDescription& property)
{
    // Each end only as far as the range lets it go, or not at all where it is past it already (nothing moves it farther).
    if (const auto& range = property.getRange(); range.has_value())
    {
        distance = std::min (distance, BeatDuration::fromBeats (std::max (0.0, range->high - latest.inBeats())));
        distance = std::max (distance, BeatDuration::fromBeats (std::min (0.0, range->low - earliest.inBeats())));
    }

    return distance;
}

bool isSameValue (const juce::var& a, const juce::var& b)
{
    // What writeValue() writes, compared without making a String of either: the comparison with a project's saved copy and
    // the loader's checks compare every number of a song (a String each made them 30 times slower).
    if (a.isDouble() && b.isDouble() && juce::exactlyEqual ((double) a, (double) b))
        return true; // the same number writes the same text (0 and -0 too); others may yet, past 15 digits

    NumberText bufferA, bufferB;
    const auto numberA = writeNumberOrSwitch (a, bufferA), numberB = writeNumberOrSwitch (b, bufferB);

    if (numberA.has_value() && numberB.has_value())
        return *numberA == *numberB;

    if (numberA.has_value() || numberB.has_value())
    {
        // A number and text: the text as it is, unless it holds what writeValue() leaves out.
        if (const auto text = (numberA.has_value() ? b : a).toString(); ! holdsForbidden (text))
        {
            const auto number = numberA.has_value() ? *numberA : *numberB;
            return std::string_view (text.toRawUTF8()) == std::string_view (number.data(), number.size()); // its bytes as they are
        }
    }
    else if (const auto textA = a.toString(), textB = b.toString(); textA == textB)
    {
        return true;
    }
    else if (! holdsForbidden (textA) && ! holdsForbidden (textB))
    {
        return false;
    }

    return writeValue (a) == writeValue (b);
}

bool isSameValue (const Held& a, const juce::var& b)
{
    // A file's text and a number, compared without a String made of the text, by isSameValue()'s rule: the text's bytes as
    // they are against the number's, unless the text holds what writeValue() leaves out.
    std::optional<std::string> buffer;
    NumberText number;

    if (const auto text = a.unescaped (buffer), written = writeNumberOrSwitch (b, number); text.has_value() && written.has_value())
    {
        const auto holdsForbiddenBytes = [] (std::string_view bytes)
        {
            for (size_t i = 0; i < bytes.size(); ++i)
            {
                const auto c = (unsigned char) bytes[i];

                if ((c < 0x20 && c != 0x09 && c != 0x0a && c != 0x0d)
                    || (c == 0xef && i + 2 < bytes.size() && (unsigned char) bytes[i + 1] == 0xbf
                        && ((unsigned char) bytes[i + 2] & 0xfe) == 0xbe))
                    return true;
            }

            return false;
        };

        if (! holdsForbiddenBytes (*text))
            return *text == *written;
    }

    return isSameValue (a.toVar(), b);
}

juce::String writeBytes (const juce::MemoryBlock& bytes)
{
    return juce::Base64::toBase64 (bytes.getData(), bytes.getSize());
}

std::optional<juce::MemoryBlock> readBytes (const juce::String& text)
{
    juce::MemoryOutputStream bytes;

    if (! juce::Base64::convertFromBase64 (bytes, text))
        return std::nullopt;

    return bytes.getMemoryBlock();
}

void writeEscaped (juce::OutputStream& out, const juce::String& text)
{
    for (auto p = text.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance();

        switch (c)
        {
            case '&':
                out << "&amp;";
                break;
            case '<':
                out << "&lt;";
                break;
            case '>':
                out << "&gt;";
                break;
            case '"':
                out << "&quot;";
                break;
            case '\t':
                out << "&#9;";
                break;
            case '\n':
                out << "&#10;";
                break;
            case '\r':
                out << "&#13;";
                break;
            default:
                if (! isForbiddenInXml (c))
                {
                    char utf8[8] = {};
                    juce::CharPointer_UTF8 end (utf8);
                    end.write (c);
                    out.write (utf8, (size_t) (end.getAddress() - utf8));
                }

                break;
        }
    }
}

void appendEscaped (std::string& into, const juce::String& text)
{
    // The same characters as writeEscaped() writes, its UTF-8 bytes as they are where nothing is escaped or left out.
    const auto* bytes = text.toRawUTF8();
    const auto size = text.getNumBytesAsUTF8();
    const auto plain = std::all_of (bytes, bytes + size,
                                    [] (char c)
                                    {
                                        const auto byte = (unsigned char) c;
                                        return byte >= 0x20 && byte < 0x80 && c != '&' && c != '<' && c != '>' && c != '"';
                                    });

    if (plain)
    {
        into.append (bytes, size);
        return;
    }

    juce::MemoryOutputStream out;
    writeEscaped (out, text);
    into.append (static_cast<const char*> (out.getData()), out.getDataSize());
}

PropertyTexts getPropertyTexts (const juce::ValueTree& element)
{
    PropertyTexts properties;
    properties.reserve ((size_t) element.getNumProperties());

    for (int i = 0; i < element.getNumProperties(); ++i)
    {
        const auto name = element.getPropertyName (i);
        properties.emplace_back (name.toString(), writeValue (element[name]));
    }

    return properties;
}

void sortByName (PropertyTexts& properties)
{
    std::sort (properties.begin(), properties.end(), [] (const auto& a, const auto& b) { return a.first.compare (b.first) < 0; });
}

void writeStartTag (juce::OutputStream& out, const juce::String& type, const PropertyTexts& sortedProperties)
{
    out << '<' << type;

    for (const auto& [name, value] : sortedProperties)
    {
        out << ' ' << name << "=\"";
        writeEscaped (out, value);
        out << '"';
    }
}

void writeProjectText (juce::OutputStream& out, const juce::ValueTree& element)
{
    writeProjectText (out, TreeView (element));
}

} // namespace phazite
