// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SongPlaceText.h"
#include "model/arrangement/TimelineModel.h"
#include "model/base/Json.h"
#include "model/base/UnitText.h"
#include "model/notes/NoteValues.h"

#include <algorithm>
#include <cmath>

#include <PhaziteText/ui-timeline.h>
#include <PhaziteText/units.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::timeline;
namespace units = ::phazite::text::units;

namespace
{
    constexpr double edge = 1.0e-9; // what rounding leaves short of a whole beat or sixteenth still counts as it

    // A place's bar, beat and sixteenth, each from 0, and how far past that it is, as a part of a sixteenth.
    struct BarPlace
    {
        int bar = 0, beat = 0, sixteenth = 0;
        double past = 0.0;
    };

    BarPlace findBarPlace (const ProjectContext& context, BeatPosition place)
    {
        BarPlace found { .bar = getBarAt (context, place) };
        const auto barStart = getBarStart (context, found.bar);
        const auto beatLength = getBeatLength (context, barStart).inBeats();
        const auto intoBar = std::max (0.0, (place - barStart).inBeats());
        found.beat = (int) std::floor (intoBar / beatLength + edge);
        const auto intoBeat = std::max (0.0, intoBar - found.beat * beatLength);
        found.sixteenth = (int) std::floor (intoBeat / sixteenthBeats + edge);
        found.past = std::max (0.0, intoBeat / sixteenthBeats - found.sixteenth);
        return found;
    }

    // The first number in a text, commas and spaces before it or not (", 2.5 beats": 2.5).
    std::optional<double> readNumber (const juce::String& text)
    {
        juce::StringArray numbers;
        numbers.addTokens (text.retainCharacters ("0123456789.-, ").replaceCharacter (',', ' '), " ", {});
        numbers.removeEmptyStrings();
        return numbers.isEmpty() ? std::nullopt : readFiniteDouble (numbers[0]);
    }

    // The words a count is written with ("bar", "bars"), in lower case, the longest first.
    juce::StringArray getEndings (text::Text one, text::Text other)
    {
        auto endings = getUnitEndings (one);
        endings.addArray (getUnitEndings (other));
        std::sort (endings.begin(), endings.end(), [] (const juce::String& a, const juce::String& b) { return a.length() > b.length(); });
        return endings;
    }
} // namespace

juce::String formatBarPosition (const ProjectContext& context, BeatPosition place)
{
    const auto found = findBarPlace (context, place);
    return formatBarPosition (found.bar, found.beat, found.sixteenth);
}

juce::String formatExactBarPosition (const ProjectContext& context, BeatPosition place)
{
    const auto found = findBarPlace (context, place);
    const auto hundredths = (int) std::lround (found.past * 100.0);

    // A place less than half a hundredth short of a sixteenth is on it.
    if (hundredths >= 100)
        return formatBarPosition (context, place + BeatDuration::fromBeats ((1.0 - found.past) * sixteenthBeats));

    const auto text = formatBarPosition (found.bar, found.beat, found.sixteenth);
    return hundredths == 0 ? text : text + "." + juce::String (hundredths).paddedLeft ('0', 2);
}

juce::String formatBarPosition (int bar, int beat, int sixteenth)
{
    return formatBarBeat (bar, beat) + "." + juce::String (sixteenth + 1);
}

juce::String formatBarBeat (int bar, int beat)
{
    return juce::String (bar + 1) + "." + juce::String (beat + 1);
}

std::optional<BeatPosition> parseBarPosition (const ProjectContext& context, const juce::String& text)
{
    constexpr int mostDigits = 7; // no song has a bar, or a bar a beat, of so high a number

    if (! text.containsOnly ("0123456789. "))
        return {};

    auto parts = juce::StringArray::fromTokens (text.replaceCharacter (' ', '.'), ".", {});
    parts.removeEmptyStrings();

    if (parts.isEmpty() || parts[0].getIntValue() < 1
        || std::any_of (parts.begin(), parts.end(), [] (const juce::String& part) { return part.length() > mostDigits; }))
        return {};

    const auto barStart = getBarStart (context, parts[0].getIntValue() - 1);
    const auto beat = parts.size() > 1 ? std::max (1, parts[1].getIntValue()) : 1;
    const auto sixteenths = parts.size() > 2 ? std::max (1, parts[2].getIntValue()) : 1;
    const auto past = parts.size() > 3 ? ("0." + parts[3]).getDoubleValue() : 0.0;
    return barStart + getBeatLength (context, barStart) * (double) (beat - 1)
           + BeatDuration::fromBeats (sixteenthBeats * (sixteenths - 1 + past));
}

juce::String formatSongLength (const ProjectContext& context, BeatPosition start, BeatDuration length)
{
    constexpr double nothing = 0.0005; // of a beat: less than a length's text tells apart
    const auto barLength = getBarLength (context, start).inBeats();
    const auto beatLength = getBeatLength (context, start).inBeats();
    const auto beats = std::max (0.0, length.inBeats());
    const auto bars = barLength > 0.0 ? (int) std::floor (beats / barLength + edge) : 0;
    const auto rest = beatLength > 0.0 ? std::max (0.0, beats - bars * barLength) / beatLength : 0.0; // in the signature's beats

    if (rest < nothing)
        return bars > 0 ? juce::String (units::beats::bars (bars)) : juce::String (units::beats::whole (0));

    const auto beatsText = describeNoteLength (BeatDuration::fromBeats (rest));
    return bars > 0 ? juce::String (words::songPlaceText::barsAndBeats (units::beats::bars (bars), beatsText)) : beatsText;
}

std::optional<BeatDuration> parseSongLength (const ProjectContext& context, const juce::String& text, BeatPosition start)
{
    // What is no finite number ("inf/inf", "1e999/1") is no length.
    const auto finite = [] (BeatDuration length) { return std::isfinite (length.inBeats()) ? std::optional (length) : std::nullopt; };
    const auto lower = text.toLowerCase();
    const auto beat = getBeatLength (context, start);

    // The bars, where it names them, and then the beats, after them or alone.
    auto bars = std::optional (0.0);
    auto beatsText = lower;
    auto namesBars = false;

    for (const auto& ending : getEndings (units::beats::bars_one, units::beats::bars_other))
    {
        if (const auto at = lower.indexOf (ending); at >= 0)
        {
            namesBars = true;
            bars = readNumber (lower.substring (0, at));
            beatsText = lower.substring (at + ending.length()).trimCharactersAtStart (" ,");
            break;
        }
    }

    if (! bars.has_value())
        return {};

    const auto before = getBarLength (context, start) * *bars;

    if (! beatsText.containsChar ('/'))
    {
        const auto beats = readNumber (beatsText);
        return beats.has_value() || namesBars ? finite (before + beat * beats.value_or (0.0)) : std::nullopt;
    }

    // A part of a beat, as it is written ("1/4 beat"), or where nothing says of what, a note value.
    const auto over = readFiniteDouble (beatsText.upToFirstOccurrenceOf ("/", false, false));
    const auto under = readFiniteDouble (beatsText.fromFirstOccurrenceOf ("/", false, false));

    if (! over.has_value() || ! under.has_value() || *over <= 0.0 || *under <= 0.0)
        return {};

    const auto beatEndings = getEndings (units::beats::whole_one, units::beats::whole_other);
    const auto namesBeats = std::any_of (beatEndings.begin(), beatEndings.end(),
                                         [&beatsText] (const juce::String& ending) { return beatsText.contains (ending); });
    const auto whole = namesBars || namesBeats ? beat : BeatDuration::fromBeats (4.0);
    return finite (before + whole * (*over / *under));
}
} // namespace phazite::ui
