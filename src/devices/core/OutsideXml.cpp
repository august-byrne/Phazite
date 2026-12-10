// SPDX-License-Identifier: AGPL-3.0-or-later
#include "OutsideXml.h"

#include <algorithm>
#include <cstddef>

namespace phazite::devices
{
bool holdsOpenCharacterReference (std::string_view text) noexcept
{
    const auto size = text.size();

    for (auto at = text.find ("&#"); at != std::string_view::npos; at = text.find ("&#", at + 1))
    {
        auto digit = at + 2;
        const auto hex = digit < size && (text[digit] == 'x' || text[digit] == 'X');

        if (hex)
            ++digit;

        const auto isDigit = [hex] (char c)
        { return hex ? juce::CharacterFunctions::getHexDigitValue ((juce::juce_wchar) (unsigned char) c) >= 0 : (c >= '0' && c <= '9'); };
        auto end = digit;

        while (end < size && isDigit (text[end]))
            ++end;

        if (end == digit || end >= size || text[end] != ';')
            return true;
    }

    return false;
}

bool holdsDocumentType (std::string_view text) noexcept
{
    constexpr std::string_view declared ("<!DOCTYPE"); // not user text: XML's own word

    for (auto at = text.find ("<!"); at != std::string_view::npos; at = text.find ("<!", at + 1))
    {
        if (text.size() - at < declared.size())
            return false;

        if (std::equal (
                declared.begin(), declared.end(), text.begin() + (std::ptrdiff_t) at, [] (char wanted, char c)
                { return (juce::juce_wchar) wanted == juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) (unsigned char) c); }))
            return true;
    }

    return false;
}

std::unique_ptr<juce::XmlElement> parseOutsideXml (const juce::String& text)
{
    // The text's bytes as it holds them, up to their end (not by the count its characters would take as UTF-8, which is more
    // than it holds where it isn't UTF-8).
    if (const std::string_view bytes (text.toRawUTF8()); holdsOpenCharacterReference (bytes) || holdsDocumentType (bytes))
        return nullptr;

    return juce::parseXML (text);
}
} // namespace phazite::devices
