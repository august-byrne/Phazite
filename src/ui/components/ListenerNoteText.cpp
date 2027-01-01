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
        juce::StringArray parts { describePlace (note), describeWriter (note) };

        if (note.version.isNotEmpty())
            parts.add (note.version);

        if (! note.replies.empty())
            parts.add (words::replies ((int) note.replies.size()));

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
        parts.add (describeWhen (note.made));

    return parts.joinIntoString (juce::String (words::separator));
}

juce::String describePlace (const ListenerNote& note)
{
    // A bar's start as the server works it out may be a little before it.
    const juce::String bar = words::atBar ((int) std::floor (note.bar + 1.0e-6));
    return note.stem.isNotEmpty() ? bar + juce::String (words::separator) + note.stem : bar;
}

juce::String describeWriter (const ListenerNote& note)
{
    return note.name.isNotEmpty() ? note.name : juce::String (words::noName);
}

juce::String describeWriter (const ListenerReply& reply)
{
    return reply.isFromOwner ? juce::String (words::you) : reply.name.isNotEmpty() ? reply.name : juce::String (words::noName);
}

juce::String describeWhen (juce::Time written)
{
    return words::written (describeDay (written), describeTimeOfDay (written));
}

juce::String getWordsOnOneLine (const juce::String& text, int mostLetters)
{
    // Its lines are clean and no longer than a note is; an empty one between two says nothing here.
    auto lines = juce::StringArray::fromLines (text);
    lines.removeEmptyStrings();
    const auto line = lines.joinIntoString (" ");
    return line.length() > mostLetters ? line.substring (0, mostLetters).trimEnd() + juce::String::charToString (0x2026) : line;
}
} // namespace phazite::ui
