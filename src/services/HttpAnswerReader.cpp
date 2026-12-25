// SPDX-License-Identifier: AGPL-3.0-or-later
#include "HttpAnswerReader.h"

#include <algorithm>

namespace phazite
{
namespace
{
    // A line as text. HTTP's own words are ASCII: any other byte, which no header Phazite reads has, reads as "?".
    juce::String toLine (std::string bytes)
    {
        for (auto& c : bytes)
            c = c == '\t' ? ' ' : (c < 0x20 || c >= 0x7f ? '?' : c);

        return bytes;
    }

    // Whether a text is a number of bytes: at most 15 digits, as many as no body has.
    bool isCount (const juce::String& text, const char* digits)
    {
        return text.isNotEmpty() && text.length() <= 15 && text.containsOnly (digits);
    }
} // namespace

bool HttpAnswerReader::read (std::string_view bytes, const TakeBody& takeBody)
{
    while (! bytes.empty() && part != Part::over)
    {
        if (part == Part::counted || part == Part::untilClosed || part == Part::chunk)
        {
            const auto isCounted = part != Part::untilClosed;
            const auto body = isCounted ? bytes.substr (0, (std::size_t) std::min ((std::uint64_t) bytes.size(), left)) : bytes;
            bytes.remove_prefix (body.size());

            if (isCounted)
                left -= body.size();

            if (isCounted && left == 0)
                part = part == Part::chunk ? Part::chunkEnd : Part::over;

            if (! takeBody (body))
                part = Part::over;

            continue;
        }

        const auto end = bytes.find ('\n');
        line.append (bytes.substr (0, end));

        if (line.size() > maxLineBytes)
            part = Part::over;

        if (end == std::string_view::npos || part == Part::over)
            break;

        bytes.remove_prefix (end + 1);

        if (! line.empty() && line.back() == '\r')
            line.pop_back();

        readLine (toLine (std::exchange (line, {})));
    }

    return part != Part::over;
}

juce::String HttpAnswerReader::getHeader (const juce::String& name) const
{
    const auto found =
        std::find_if (headers.begin(), headers.end(), [&name] (const auto& header) { return header.first.equalsIgnoreCase (name); });
    return found != headers.end() ? found->second : juce::String();
}

void HttpAnswerReader::readLine (const juce::String& text)
{
    const auto isHeadLine = part == Part::statusLine || part == Part::headers || part == Part::trailers;

    if (isHeadLine && ++headLines > maxHeadLines)
        part = Part::over;
    else if (part == Part::statusLine)
        readStatusLine (text);
    else if (part == Part::headers && text.isEmpty())
        finishHead();
    else if (part == Part::headers)
        headers.emplace_back (text.upToFirstOccurrenceOf (":", false, false).trim(), text.fromFirstOccurrenceOf (":", false, false).trim());
    else if (part == Part::chunkSize)
        readChunkSize (text);
    else if (part == Part::chunkEnd)
        part = text.isEmpty() ? Part::chunkSize : Part::over;
    else if (part == Part::trailers && text.isEmpty())
        part = Part::over;
}

void HttpAnswerReader::readStatusLine (const juce::String& text)
{
    // "HTTP/1.1 200 OK", whose last words some servers leave out.
    const auto words = juce::StringArray::fromTokens (text, " ", "");
    const auto isHttp = words.size() >= 2 && words[0].startsWith ("HTTP/1.") && words[1].length() == 3
                        && words[1].containsOnly ("0123456789") && words[1].getIntValue() >= 100;
    said = words[1].getIntValue();
    part = isHttp ? Part::headers : Part::over;
}

void HttpAnswerReader::finishHead()
{
    // One that says to go on ("100 Continue"): the answer itself comes after it.
    if (said < 200 && said != 101)
    {
        headers.clear();
        part = Part::statusLine;
        return;
    }

    const auto isChunked = getHeader ("transfer-encoding").endsWithIgnoreCase ("chunked");
    const auto length = getHeader ("content-length");
    const auto hasLength = ! isChunked && length.isNotEmpty();

    if (hasLength && ! isCount (length, "0123456789"))
    {
        part = Part::over;
        return;
    }

    status = said;
    left = hasLength ? (std::uint64_t) length.getLargeIntValue() : 0;

    if (status == 101 || status == 204 || status == 304 || (hasLength && left == 0)) // which have no body
        part = Part::over;
    else if (isChunked)
        part = Part::chunkSize;
    else
        part = hasLength ? Part::counted : Part::untilClosed;
}

void HttpAnswerReader::readChunkSize (const juce::String& text)
{
    // In hexadecimal, before anything more a server says of the chunk ("5;name=value").
    const auto size = text.upToFirstOccurrenceOf (";", false, false).trim();

    if (! isCount (size, "0123456789abcdefABCDEF"))
    {
        part = Part::over;
        return;
    }

    left = (std::uint64_t) size.getHexValue64();
    part = left > 0 ? Part::chunk : Part::trailers;
}
} // namespace phazite
