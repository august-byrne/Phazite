// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ListenerNoteText.h"

#include "text/Text.h"
#include "ui/components/DayText.h"

#include <PhaziteText/ui-components.h>

#include <cmath>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::components::listenerNote;

namespace
{
    juce::StringArray getParts (const ListenerNote& note)
    {
        // A bar's start as the server works it out may be a little before it.
        juce::StringArray parts;
        parts.add (words::atBar ((int) std::floor (note.bar + 1.0e-6)));
        parts.add (note.name.isNotEmpty() ? note.name : juce::String (words::noName));

        if (note.version.isNotEmpty())
            parts.add (note.version);

        return parts;
    }
} // namespace

juce::String describeListenerNote (const ListenerNote& note)
{
    return getParts (note).joinIntoString (juce::String (words::separator));
}

juce::String describeListenerNoteWithTime (const ListenerNote& note)
{
    auto parts = getParts (note);

    if (note.made != juce::Time())
        parts.add (words::written (describeDay (note.made), describeTimeOfDay (note.made)));

    return parts.joinIntoString (juce::String (words::separator));
}

juce::String getWordsOnOneLine (const ListenerNote& note, int mostLetters)
{
    // Its lines are clean and no longer than a note is; an empty one between two says nothing here.
    auto lines = juce::StringArray::fromLines (note.text);
    lines.removeEmptyStrings();
    const auto line = lines.joinIntoString (" ");
    return line.length() > mostLetters ? line.substring (0, mostLetters).trimEnd() + juce::String::charToString (0x2026) : line;
}
} // namespace phazite::ui
