// SPDX-License-Identifier: AGPL-3.0-or-later
#include "UnitText.h"
#include "Utf8.h"

#include <algorithm>

namespace phazite
{
juce::StringArray getUnitEndings (text::Text shown, text::Text typed)
{
    juce::StringArray endings;

    // The pattern without its parts ("{{value}}"): what the value is shown ending in.
    auto own = toString (shown.view());

    while (own.contains ("{{") && own.fromFirstOccurrenceOf ("{{", false, false).contains ("}}"))
        own = own.upToFirstOccurrenceOf ("{{", false, false) + own.fromFirstOccurrenceOf ("}}", false, false);

    endings.add (own.trim().toLowerCase());
    endings.addTokens (toString (typed.view()), ",", {});
    endings.trim();
    endings.removeEmptyStrings();
    endings.removeDuplicates (false);

    // Longest first, so that one ending inside another ("db" in "dbtp") never takes its place.
    std::stable_sort (endings.begin(), endings.end(),
                      [] (const juce::String& a, const juce::String& b) { return a.length() > b.length(); });
    return endings;
}

bool dropUnit (juce::String& text, text::Text shown, text::Text typed)
{
    for (const auto& ending : getUnitEndings (shown, typed))
    {
        if (text.endsWith (ending))
        {
            text = text.dropLastCharacters (ending.length()).trim();
            return true;
        }
    }

    return false;
}

bool cutAtUnit (juce::String& text, text::Text shown, text::Text typed)
{
    auto first = -1;

    for (const auto& ending : getUnitEndings (shown, typed))
        if (const auto at = text.indexOf (ending); at >= 0 && (first < 0 || at < first))
            first = at;

    if (first < 0)
        return false;

    text = text.substring (0, first).trim();
    return true;
}

bool isTypedWord (const juce::String& text, text::Text shown, text::Text typed)
{
    return getUnitEndings (shown, typed).contains (text);
}
} // namespace phazite
