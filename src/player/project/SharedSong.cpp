// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SharedSong.h"
#include "internal/Export.h"
#include "internal/SharedSong.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"
#include "model/versions/VersionsModel.h"

#include <PhaziteText/player-project.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::player::project;

namespace
{
    // As exact as anyone hears or sees, a tenth of a millisecond, and short to write.
    double roundSeconds (double seconds)
    {
        return std::round (seconds * 10000.0) / 10000.0;
    }

    // White space, as the server has it, which takes it off both ends of a name: more than JUCE says everywhere, such as the
    // space that keeps a line together and the one as wide as a Japanese letter.
    bool isSpace (juce::juce_wchar letter)
    {
        const auto code = (std::uint32_t) letter;
        return code == ' ' || (code >= 0x09 && code <= 0x0d) || code == 0xa0 || code == 0x1680 || (code >= 0x2000 && code <= 0x200a)
               || code == 0x2028 || code == 0x2029 || code == 0x202f || code == 0x205f || code == 0x3000 || code == 0xfeff;
    }

    // Whether a letter shows nothing by itself, as the server has it, which takes no name of such letters alone: white space,
    // what Unicode calls Default_Ignorable_Code_Point, Braille's blank, and its blocks of marks that go over another letter
    // (a single script's own marks aside, of which no name is made).
    bool showsNothing (juce::juce_wchar letter)
    {
        static constexpr std::pair<std::uint32_t, std::uint32_t> ranges[] {
            { 0x00ad, 0x00ad }, { 0x0300, 0x036f },   { 0x061c, 0x061c },   { 0x115f, 0x1160 },   { 0x17b4, 0x17b5 }, { 0x180b, 0x180f },
            { 0x1ab0, 0x1aff }, { 0x1dc0, 0x1dff },   { 0x200b, 0x200f },   { 0x202a, 0x202e },   { 0x2060, 0x206f }, { 0x20d0, 0x20ff },
            { 0x2800, 0x2800 }, { 0x3164, 0x3164 },   { 0xfe00, 0xfe0f },   { 0xfe20, 0xfe2f },   { 0xfeff, 0xfeff }, { 0xffa0, 0xffa0 },
            { 0xfff0, 0xfff8 }, { 0x1bca0, 0x1bca3 }, { 0x1d173, 0x1d17a }, { 0xe0000, 0xe0fff },
        };
        const auto code = (std::uint32_t) letter;
        return isSpace (letter)
               || std::any_of (std::begin (ranges), std::end (ranges),
                               [code] (const auto& range) { return code >= range.first && code <= range.second; });
    }

    std::vector<SharedSong::Stem> describeStems (const Song& song)
    {
        std::vector<SharedSong::Stem> stems;

        for (const auto track : getStemChannels (song))
        {
            const auto isTaken = [&stems] (const juce::String& name)
            { return std::any_of (stems.begin(), stems.end(), [&name] (const auto& stem) { return stem.name == name; }); };
            const auto given = toSharedText (getTrackName (song, track), maxSharedName);
            const auto base = given.isNotEmpty() ? given : juce::String (words::exports::unnamedStem);
            auto name = base;

            for (int number = 2; isTaken (name); ++number)
            {
                const auto ending = " " + juce::String (number);
                name = toSharedText (base, maxSharedName - ending.length()) + ending;
            }

            stems.push_back ({ name, getTrackColour (song, track, getTrackPlace (song, track).index), track });
        }

        return stems;
    }
} // namespace

juce::String toSharedText (const juce::String& text, int maxLetters)
{
    juce::String cut;
    auto letters = 0, numCut = 0, numKept = 0; // in the server's letters; and in the text's, with the white space at its end and without
    auto shows = false;

    for (const auto c : toOneLineName (text, maxLetters))
    {
        if (cut.isEmpty() && isSpace (c))
            continue;

        letters += c > 0xffff ? 2 : 1;

        if (letters > maxLetters)
            break;

        cut << c;
        ++numCut;
        numKept = isSpace (c) ? numKept : numCut;
        shows = shows || ! showsNothing (c);
    }

    return shows ? cut.substring (0, numKept) : juce::String();
}

juce::String findWhyNotShared (const SharedSong& song)
{
    if (! song.bars.empty() && song.bars.back() > maxSharedSeconds)
        return words::sharing::tooLong ((int) (maxSharedSeconds / 60.0));

    return (int) song.bars.size() - 1 > maxSharedBars ? juce::String (words::sharing::tooManyBars (maxSharedBars)) : juce::String();
}

juce::String findWhyNoStems (const SharedSong& song)
{
    const auto numStems = (int) song.stems.size();

    if (numStems < 2)
        return words::sharing::tooFewStems;

    if (numStems > maxSharedStems)
        return words::sharing::tooManyStems (maxSharedStems, numStems);

    const auto seconds = song.bars.empty() ? 0.0 : song.bars.back();
    return numStems * seconds > maxSharedStemSeconds ? juce::String (words::sharing::stemsTooLarge) : juce::String();
}

TrackID findTrackOfStem (const ProjectContext& context, const juce::String& name)
{
    const auto* song = findSong (context);
    const auto stems = song != nullptr ? describeStems (*song) : std::vector<SharedSong::Stem>();
    const auto found = std::find_if (stems.begin(), stems.end(), [&name] (const auto& stem) { return stem.name == name; });
    return found != stems.end() ? found->track : TrackID();
}

SharedSong describeForLink (const Song& song)
{
    SharedSong described;
    const auto bars = getBars (song);
    const auto numBars = bars.getBarAt (getExportRange (song).getEnd()); // which is a bar's line

    for (int bar = 0; bar <= numBars; ++bar)
        described.bars.push_back (roundSeconds (toSeconds (song, bars.getBarStart (bar))));

    auto& sections = described.sections;

    for (const auto& section : getSections (song))
    {
        const auto bar = std::max (0, juce::roundToInt (bars.getBarsAt (section.range.getStart())));

        if (bar >= numBars)
            break;

        if (! sections.empty() && sections.back().bar == bar + 1)
            sections.pop_back();

        if ((int) sections.size() == maxSharedSections)
            break;

        const auto name = toSharedText (section.name, maxSharedName);
        sections.push_back ({ name.isNotEmpty() ? name : juce::String (words::sharing::unnamedSection), bar + 1, section.colour });
    }

    described.stems = describeStems (song);
    return described;
}

std::vector<unsigned char> measureWaveform (juce::AudioFormatReader& sound, const std::vector<double>& bars,
                                            const std::function<bool()>& shouldStop)
{
    const auto numBars = std::max<int> (1, (int) bars.size() - 1);
    const auto numSlices = std::clamp (maxWaveformBytes / numBars, 1, waveformSlices);
    std::vector<double> levels;
    juce::AudioBuffer<float> part (2, 8192);

    for (size_t bar = 1; bar < bars.size(); ++bar)
    {
        if (shouldStop())
            return {};

        const auto start = bars[bar - 1], length = bars[bar] - start;
        const auto findSlice = [&] (int slice)
        { return (juce::int64) std::llround ((start + length * slice / numSlices) * sound.sampleRate); };

        for (int slice = 0; slice < numSlices; ++slice)
        {
            const auto first = findSlice (slice), end = findSlice (slice + 1);
            auto squares = 0.0;

            for (auto position = first; position < end; position += part.getNumSamples())
            {
                const auto numSamples = (int) std::min<juce::int64> (part.getNumSamples(), end - position);
                sound.read (&part, 0, numSamples, position, true, true); // silence, after its end
                const auto* const left = part.getReadPointer (0);
                const auto* const right = part.getReadPointer (1);

                for (int i = 0; i < numSamples; ++i)
                {
                    const auto both = 0.5 * ((double) left[i] + (double) right[i]);
                    squares += std::isfinite (both) ? both * both : 0.0;
                }
            }

            levels.push_back (std::sqrt (squares / (double) std::max<juce::int64> (1, end - first)));
        }
    }

    const auto loudest = levels.empty() ? 0.0 : *std::max_element (levels.begin(), levels.end());
    std::vector<unsigned char> waveform (levels.size(), 0);

    if (loudest > 0.0)
        std::transform (levels.begin(), levels.end(), waveform.begin(),
                        [loudest] (double level) { return (unsigned char) juce::roundToInt (255.0 * level / loudest); });

    return waveform;
}
} // namespace phazite
