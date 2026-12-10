// SPDX-License-Identifier: AGPL-3.0-or-later
// A std::string_view of UTF-8 made a juce::String: a text of the strings table taken as a view (a device's name, a
// parameter's, a choice), an ID, or text a reader kept as UTF-8. juce::String (view.data(), view.size()) and
// juce::String (view.data()) read their bytes as ASCII, which asserts in a debug build on the first "°" or "…" and shows
// each byte past ASCII as a character of its own (mojibake); the second also reads past the view to a terminator it may
// not have. tools/check-architecture.sh counts both (utf8-views).
// And a juce::String's bytes as it holds them, for what writes or compares them.
#pragma once

#include <juce_core/juce_core.h>

#include <string_view>

namespace phazite
{
inline juce::String toString (std::string_view utf8)
{
    return juce::String::fromUTF8 (utf8.data(), static_cast<int> (utf8.size()));
}

// A text's bytes as it holds them, up to their end, for as long as it lives unchanged. A juce::String made of bytes with
// their count (String::fromUTF8 (bytes, size), MemoryBlock::toString(), a damaged file's) holds them as they are, UTF-8 or
// not, and getNumBytesAsUTF8() counts what its characters would need: three for each byte, or start of a character cut
// short, that is no character (U+FFFD, as JUCE reads it), so more than the text holds, and a read of toRawUTF8() by that
// count reads past the text. Every place that writes or compares a text's bytes takes them here.
inline std::string_view getBytes (const juce::String& text) noexcept
{
    return std::string_view (text.toRawUTF8());
}
} // namespace phazite
