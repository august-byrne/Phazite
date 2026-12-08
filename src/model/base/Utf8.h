// SPDX-License-Identifier: AGPL-3.0-or-later
// A std::string_view of UTF-8 made a juce::String: a text of the strings table taken as a view (a device's name, a
// parameter's, a choice), an ID, or text a reader kept as UTF-8. juce::String (view.data(), view.size()) and
// juce::String (view.data()) read their bytes as ASCII, which asserts in a debug build on the first "°" or "…" and shows
// each byte past ASCII as a character of its own (mojibake); the second also reads past the view to a terminator it may
// not have. tools/check-architecture.sh counts both (utf8-views).
#pragma once

#include <juce_core/juce_core.h>

#include <string_view>

namespace phazite
{
inline juce::String toString (std::string_view utf8)
{
    return juce::String::fromUTF8 (utf8.data(), static_cast<int> (utf8.size()));
}
} // namespace phazite
