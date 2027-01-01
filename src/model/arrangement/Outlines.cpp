// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Outlines.h"
#include "internal/Outlines.h"
#include "internal/Sections.h"
#include "internal/Tracks.h"
#include "model/base/Json.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteData.h>
#include <PhaziteText/model-arrangement.h>
#include <PhaziteText/model-commands.h>

#include <algorithm>
#include <utility>

namespace phazite
{
namespace categories = ::phazite::text::model::commands::categories;
namespace words = ::phazite::text::model::arrangement;

namespace
{
    constexpr const char* outlineFileSuffix = ".outline.json"; // not user text: the end of an outline file's name
} // namespace

TrackColourKey Outline::Section::getColour() const
{
    return colour.value_or (getRoleColour (role));
}

int Outline::getLengthInBars() const
{
    auto bars = 0;

    for (const auto& section : sections)
        bars += section.bars;

    return bars;
}

double Outline::getLengthInSeconds() const
{
    return getLengthInBars() * 4 * 60.0 / std::max (1, tempo.usual);
}

std::optional<Outline> Outline::fromJSON (const juce::String& text)
{
    const auto json = parseJson (text);
    Outline outline;
    outline.id = json["id"].toString();
    outline.name = json["name"].toString();
    outline.description = json["description"].toString();
    outline.beat = json["beat"].toString(); // not user text: a key of the outline's file
    outline.bass = json["bass"].toString(); // not user text: a key of the outline's file
    outline.chords = json["chords"].toString();
    outline.sounds = json["sounds"].toString();

    if (outline.id.isEmpty() || outline.name.isEmpty())
        return {};

    if (const auto tempo = json["tempo"]; tempo.isObject())
        outline.tempo = { static_cast<int> (tempo["usual"]), static_cast<int> (tempo["slowest"]), static_cast<int> (tempo["fastest"]) };

    if (const auto* genres = json["progressionGenres"].getArray())
        for (const auto& genre : *genres)
            outline.progressionGenres.add (genre.toString());

    if (const auto* typical = json["typicalProgressions"].getArray())
        for (const auto& progressionID : *typical)
            outline.typicalProgressions.add (progressionID.toString());

    if (auto* entries = json["sections"].getArray())
    {
        for (const auto& entry : *entries)
        {
            Section section;
            section.name = entry["name"].toString();
            section.role = entry["role"].toString();
            section.tip = entry["tip"].toString();
            section.bars = static_cast<int> (entry["bars"]); // not user text: a key of the outline's file
            section.energy = juce::jlimit (0.0f, 1.0f, (float) static_cast<double> (entry.getProperty ("energy", 0.5)));
            section.colour = findTrackColourKey (entry["colour"].toString());

            if (section.name.isEmpty() || section.bars <= 0)
                return {};

            outline.sections.push_back (std::move (section));
        }
    }

    if (outline.sections.empty())
        return {};

    return outline;
}

const std::vector<Outline>& getBuiltInOutlines()
{
    // Every compiled-in file whose name ends in .outline.json.
    static const auto outlines = []
    {
        std::vector<Outline> found;

        for (int i = 0; i < PhaziteData::namedResourceListSize; ++i)
        {
            const auto* resource = PhaziteData::namedResourceList[i];

            if (! juce::String (PhaziteData::getNamedResourceOriginalFilename (resource)).endsWith (outlineFileSuffix))
                continue;

            int size = 0;

            if (const auto* data = PhaziteData::getNamedResource (resource, size))
                if (auto outline = Outline::fromJSON (juce::String::fromUTF8 (data, size)))
                    found.push_back (std::move (*outline));
        }

        std::sort (found.begin(), found.end(), [] (const Outline& a, const Outline& b) { return a.name.compareIgnoreCase (b.name) < 0; });
        return found;
    }();

    return outlines;
}

const Outline* findOutline (const juce::String& id)
{
    for (const auto& outline : getBuiltInOutlines())
        if (outline.id == id)
            return &outline;

    return nullptr;
}

void applyOutline (Song& song, const Outline& outline)
{
    removeSections (song);

    const auto bars = getBars (song);
    auto bar = 0;

    for (const auto& section : outline.sections)
    {
        const auto start = bars.getBarStart (bar);
        const auto end = bars.getBarStart (bar + section.bars);
        insertSection (song, start, { section.name, end - start, section.role, section.tip, section.energy, section.colour });
        bar += section.bars;
    }

    // In the caller's step.
    auto own = getSongOwn (song);
    own.outline = outline.id;
    setSongOwn (song, std::move (own));
}

bool applyOutline (Song& song, const juce::String& outlineID)
{
    const auto* outline = findOutline (outlineID);

    if (outline == nullptr)
        return false;

    applyOutline (song, *outline);
    return true;
}

juce::String getAppliedOutline (const Song& song)
{
    return getSongOwn (song).outline;
}

bool isOutlineApplied (const Song& song, const juce::String& outlineID)
{
    return getAppliedOutline (song) == outlineID && ! getSections (song).empty();
}

juce::String getOutlineCommandID (const juce::String& outlineID)
{
    return "section.outline." + outlineID; // not user text: a command's ID
}

const Outline* getAppliedOutline (const ProjectContext& context)
{
    const auto* song = findSong (context);
    return song != nullptr && ! getSections (*song).empty() ? findOutline (getAppliedOutline (*song)) : nullptr;
}

//==============================================================================
void addOutlineCommands (CommandRegistry& registry, Selection& selection)
{
    // One command for each outline, so the palette finds them by name.
    for (const auto& outline : getBuiltInOutlines())
    {
        const auto id = outline.id;
        registry.add ({ .id = getOutlineCommandID (id),
                        .name = words::commands::section::applyOutline::name (outline.name),
                        .category = categories::section,
                        .description = words::commands::section::applyOutline::description (outline.description, outline.getLengthInBars()),
                        .synonyms = phazite::splitSynonyms (words::commands::section::applyOutline::synonyms),
                        .perform = withSong (selection, [id] (Song& song) { applyOutline (song, id); }),
                        .isEnabled = [&selection] { return selection.getSong() != nullptr; },
                        .undoTarget = undoTargetOf (selection),
                        .isTicked = ifSong (selection, [id] (const Song& song) { return isOutlineApplied (song, id); }) });
    }
}
} // namespace phazite
