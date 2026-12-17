// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SongPlaceText.h"
#include "model/arrangement/TimelineModel.h"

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

    // A count of beats to a hundredth, without zeros after its point: "1", "1.5", "0.25".
    juce::String formatBeats (double beats)
    {
        auto text = juce::String (std::round (beats * 100.0) / 100.0, 2);

        if (text.containsChar ('.'))
            text = text.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");

        return text;
    }
} // namespace

juce::String formatBarPosition (const ProjectContext& context, BeatPosition place)
{
    const auto bar = getBarAt (context, place);
    const auto barStart = getBarStart (context, bar);
    const auto beatLength = getBeatLength (context, barStart).inBeats();
    const auto intoBar = std::max (0.0, (place - barStart).inBeats());
    const auto beat = (int) std::floor (intoBar / beatLength + edge);
    const auto intoBeat = std::max (0.0, intoBar - beat * beatLength);
    const auto sixteenth = (int) std::floor (intoBeat / sixteenthBeats + edge);
    return formatBarPosition (bar, beat, sixteenth);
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
    auto parts = juce::StringArray::fromTokens (text.retainCharacters ("0123456789. ").replaceCharacter (' ', '.'), ".", {});
    parts.removeEmptyStrings();

    if (parts.isEmpty() || parts[0].getIntValue() < 1)
        return {};

    const auto barStart = getBarStart (context, parts[0].getIntValue() - 1);
    const auto beat = parts.size() > 1 ? std::max (1, parts[1].getIntValue()) : 1;
    const auto sixteenths = parts.size() > 2 ? std::max (1, parts[2].getIntValue()) : 1;
    return barStart + getBeatLength (context, barStart) * (double) (beat - 1) + BeatDuration::fromBeats (sixteenthBeats * (sixteenths - 1));
}

juce::String formatSongLength (const ProjectContext& context, BeatPosition start, BeatDuration length)
{
    const auto barLength = getBarLength (context, start).inBeats();
    const auto beatLength = getBeatLength (context, start).inBeats();
    const auto beats = std::max (0.0, length.inBeats());
    const auto bars = barLength > 0.0 ? (int) std::floor (beats / barLength + edge) : 0;
    const auto rest = beatLength > 0.0 ? std::max (0.0, beats - bars * barLength) / beatLength : 0.0;
    const auto restText = formatBeats (rest);

    // The beats after the bars: "1 beat" for exactly one, "1.5 beats" and "0.5 beats" otherwise.
    const auto beatsText = restText == "1" ? juce::String (units::beats::whole (1)) : juce::String (units::beats::decimal (restText));

    if (bars == 0)
        return beatsText;

    if (restText == "0")
        return units::beats::bars (bars);

    return words::songPlaceText::barsAndBeats (units::beats::bars (bars), beatsText);
}
} // namespace phazite::ui
