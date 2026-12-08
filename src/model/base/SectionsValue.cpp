// SPDX-License-Identifier: AGPL-3.0-or-later
#include "model/base/internal/SectionsValue.h"
#include "model/base/Song.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/SongValues.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <set>
#include <utility>

namespace phazite
{
namespace
{
    std::atomic<std::uint64_t> sectionsRead { 0 }; // countSectionsRead(): a count alone, which orders nothing

    // Whether an ID is one the song can count on from (Schema.h: schema::maxID), as every item's is once the song is loaded.
    bool isHeldID (SectionID id)
    {
        return id.isValid() && id.getRaw() < schema::maxID;
    }

    // A section's energy as the song holds it: its number as the song reads one, within 0 to 1; its description's default
    // where it has none, or what it has is no finite number (the loader takes that away: model/project/internal/Project.h).
    float readHeldEnergy (const Held& held)
    {
        const auto number = held.number();
        const auto& fallback = schema::sectionEnergy.getDefault();

        if (! number.has_value() || ! std::isfinite (*number))
            return fallback.isVoid() ? 0.5f : (float) static_cast<double> (fallback);

        return (float) juce::jlimit (0.0, 1.0, *number);
    }
} // namespace

bool SectionValue::operator== (const SectionValue& other) const noexcept
{
    return id == other.id && start == other.start && length == other.length && name == other.name && role == other.role && tip == other.tip
           && juce::exactlyEqual (energy, other.energy) && colour == other.colour;
}

const SectionValue* SectionsValue::find (SectionID id) const
{
    for (const auto& section : sections)
        if (section.id == id)
            return &section;

    return nullptr;
}

SectionsValue getSectionsValue (const Song& song)
{
    return song.getValues()->sections.get();
}

bool holdsSection (const Song& song, SectionID id)
{
    if (! id.isValid())
        return false;

    // A look in the area's value as it is held, nothing copied: a paint asks this of each section in view.
    for (const auto& section : song.getValues()->sections.get().sections)
        if (section.id == id)
            return true;

    return false;
}

template <ElementView View>
std::optional<SectionValue> readHeldSection (const View& element)
{
    if (! element.hasType (schema::SECTION))
        return std::nullopt;

    SectionValue section;
    section.id = SectionID::fromRaw (element[schema::sectionID].id());

    if (! isHeldID (section.id))
        return std::nullopt;

    section.start = BeatPosition::fromBeats (readDescribed (element, schema::sectionStart));
    section.length = BeatDuration::fromBeats (readDescribed (element, schema::sectionLength));
    section.name = element[schema::sectionName].text();
    section.role = element[schema::sectionRole].text();
    section.tip = element[schema::sectionTip].text();
    section.energy = readHeldEnergy (element[schema::sectionEnergy]);

    if (const auto colour = element[schema::sectionColour]; ! colour.isNone())
        section.colour = colour.text();

    return section;
}

template <ElementView View>
SectionsValue readHeldSections (const View& sectionsElement)
{
    auto sections = immer::flex_vector<SectionValue>().transient();

    for (const auto child : sectionsElement)
        if (auto section = readHeldSection (child))
            sections.push_back (std::move (*section));

    sectionsRead.fetch_add (sections.size(), std::memory_order_relaxed);
    return keepSectionsHeld ({ sections.persistent() });
}

template std::optional<SectionValue> readHeldSection (const NodeView&);
template std::optional<SectionValue> readHeldSection (const TreeView&);
template std::optional<SectionValue> readHeldSection (const ElementTree&);
template SectionsValue readHeldSections (const NodeView&);
template SectionsValue readHeldSections (const TreeView&);
template SectionsValue readHeldSections (const ElementTree&);

SectionsValue keepSectionsHeld (const SectionsValue& value)
{
    std::set<SectionID> ids;
    auto kept = immer::flex_vector<SectionValue>().transient();
    auto changed = false; // a section dropped, or one kept within its ranges

    for (const auto& section : value.sections)
    {
        if (isHeldID (section.id) && ids.insert (section.id).second)
        {
            // Its start and its length within their descriptions' ranges (SongText.h: keepDescribed()), as the readers keep them.
            auto held = section;
            held.start = keepDescribed (section.start, schema::sectionStart);
            held.length = keepDescribed (section.length, schema::sectionLength);
            changed = changed || held.start != section.start || held.length != section.length;
            kept.push_back (std::move (held));
        }
        else
        {
            changed = true;
        }
    }

    return changed ? SectionsValue { kept.persistent() } : value;
}

bool holdsSectionsHeld (const SectionsValue& value)
{
    return keepSectionsHeld (value).isSameAs (value);
}

std::uint64_t countSectionsRead() noexcept
{
    return sectionsRead.load (std::memory_order_relaxed);
}

bool setSectionProperty (SectionValue& section, const juce::Identifier& property, const juce::var& value)
{
    if (property == schema::sectionID)
        section.id = SectionID::fromRaw ((std::uint64_t) (juce::int64) value);
    else if (property == schema::sectionStart)
        section.start = BeatPosition::fromBeats ((double) value);
    else if (property == schema::sectionLength)
        section.length = BeatDuration::fromBeats ((double) value);
    else if (property == schema::sectionName)
        section.name = value.toString();
    else if (property == schema::sectionRole)
        section.role = value.toString();
    else if (property == schema::sectionTip)
        section.tip = value.toString();
    else if (property == schema::sectionEnergy)
        section.energy = juce::jlimit (0.0f, 1.0f, value.isVoid() ? 0.5f : (float) static_cast<double> (value));
    else if (property == schema::sectionColour)
        section.colour = value.isVoid() ? std::nullopt : std::optional<juce::String> (value.toString());
    else
        return false;

    return true;
}

template <ElementSink Sink>
void writeSection (Sink& out, const SectionValue& section)
{
    out.begin (schema::SECTION);
    out.set (schema::sectionID, (std::int64_t) section.id.getRaw());
    out.set (schema::sectionStart, section.start.inBeats());
    out.set (schema::sectionLength, section.length.inBeats());
    out.set (schema::sectionName, section.name);

    if (section.role.isNotEmpty())
        out.set (schema::sectionRole, section.role);

    if (section.tip.isNotEmpty())
        out.set (schema::sectionTip, section.tip);

    out.set (schema::sectionEnergy, section.energy); // a float, as the value holds it: its fewest digits

    if (section.colour.has_value())
        out.set (schema::sectionColour, *section.colour);

    out.end();
}

template <ElementSink Sink>
void writeSectionEntries (Sink& out, const SectionsValue& value)
{
    immer::for_each (value.sections, [&out] (const SectionValue& section) { writeSection (out, section); });
}

juce::ValueTree writeSectionElement (const SectionValue& section)
{
    TreeSink sink;
    writeSection (sink, section);
    return sink.take();
}

template void writeSectionEntries (TextSink&, const SectionsValue&);
template void writeSectionEntries (TreeSink&, const SectionsValue&);
template void writeSectionEntries (VirtualSink&, const SectionsValue&);
template void writeSectionEntries (ElementListSink&, const SectionsValue&);

void writeSections (const SectionsValue& value, juce::ValueTree& sectionsCopy)
{
    jassert (sectionsCopy.hasType (schema::SECTIONS));
    immer::for_each (value.sections,
                     [&sectionsCopy] (const SectionValue& section) { sectionsCopy.appendChild (writeSectionElement (section), nullptr); });
}
} // namespace phazite
