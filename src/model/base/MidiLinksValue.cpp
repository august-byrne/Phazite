// SPDX-License-Identifier: AGPL-3.0-or-later
#include "model/base/internal/MidiLinksValue.h"
#include "model/base/Numbers.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"

#include <cmath>
#include <optional>
#include <set>
#include <utility>

namespace phazite
{
namespace
{
    // A link's controller number as the MIDI links' code has always read one (readMidiLinksValue()): its text read as the song
    // reads a number (SongText.h: readValueNumber()), truncated to a whole one, 0 where it has none.
    int readWholeOrZero (const Held& held)
    {
        const auto number = held.number();
        return number.has_value() && std::isfinite (*number) ? toWhole<int> (*number) : 0;
    }

    // A link's controller number as the song holds one (readHeldMidiLinks()): by its description, made whole, within its
    // range; none where it is absent, no finite number, or outside (the description's goingOutside(): the link goes).
    template <ElementView View>
    std::optional<int> readHeldController (const View& link, const schema::PropertyDescription& property)
    {
        const auto number = link[property].number();
        const auto& range = property.getRange();

        if (! number.has_value() || ! std::isfinite (*number) || ! range.has_value() || isOutsideRange (*number, *range))
            return std::nullopt;

        return roundToWhole<int> (keepRanged (*number, *range));
    }

    // The rule of keepOneLinkEach(), a link at a time in the links' order: whether it is the first of its controller and the
    // first of its parameter.
    struct OneLinkEach
    {
        std::set<std::pair<int, int>> controllers;
        std::set<std::pair<std::uint64_t, juce::String>> parameters;

        bool keeps (const MidiLinkEntry& link)
        {
            const std::pair<int, int> byController { link.channel, link.number };
            std::pair<std::uint64_t, juce::String> byParameter { link.device, link.parameter };

            if (controllers.contains (byController) || parameters.contains (byParameter))
                return false;

            controllers.insert (byController);
            parameters.insert (std::move (byParameter));
            return true;
        }
    };
} // namespace

bool MidiLinkEntry::operator== (const MidiLinkEntry& other) const noexcept
{
    return channel == other.channel && number == other.number && device == other.device && parameter == other.parameter;
}

template <ElementView View>
MidiLinkEntry readMidiLinkEntry (const View& link)
{
    return { readWholeOrZero (link[schema::midiLinkChannel]), readWholeOrZero (link[schema::midiLinkNumber]),
             link[schema::midiLinkDevice].id(), link[schema::midiLinkParameter].text() };
}

template <ElementView View>
MidiLinksValue readMidiLinksValue (const View& midiLinks)
{
    auto links = immer::flex_vector<MidiLinkEntry>().transient();

    for (const auto link : midiLinks)
        if (link.hasType (schema::MIDILINK))
            links.push_back (readMidiLinkEntry (link));

    return { links.persistent() };
}

template MidiLinkEntry readMidiLinkEntry (const NodeView&);
template MidiLinkEntry readMidiLinkEntry (const TreeView&);
template MidiLinkEntry readMidiLinkEntry (const ElementTree&);
template MidiLinksValue readMidiLinksValue (const NodeView&);
template MidiLinksValue readMidiLinksValue (const TreeView&);
template MidiLinksValue readMidiLinksValue (const ElementTree&);

template <ElementView View>
std::optional<MidiLinkEntry> readHeldMidiLink (const View& link)
{
    if (! link.hasType (schema::MIDILINK))
        return std::nullopt;

    const auto channel = readHeldController (link, schema::midiLinkChannel);
    const auto number = readHeldController (link, schema::midiLinkNumber);
    MidiLinkEntry entry { channel.value_or (0), number.value_or (0), link[schema::midiLinkDevice].id(),
                          link[schema::midiLinkParameter].text() };

    if (! channel.has_value() || ! number.has_value() || entry.device == 0 || entry.parameter.isEmpty())
        return std::nullopt;

    return entry;
}

template <ElementView View>
MidiLinksValue readHeldMidiLinks (const View& midiLinks)
{
    auto links = immer::flex_vector<MidiLinkEntry>().transient();

    for (const auto link : midiLinks)
        if (auto entry = readHeldMidiLink (link))
            links.push_back (std::move (*entry));

    return keepOneLinkEach ({ links.persistent() });
}

template std::optional<MidiLinkEntry> readHeldMidiLink (const NodeView&);
template std::optional<MidiLinkEntry> readHeldMidiLink (const TreeView&);
template std::optional<MidiLinkEntry> readHeldMidiLink (const ElementTree&);
template MidiLinksValue readHeldMidiLinks (const NodeView&);
template MidiLinksValue readHeldMidiLinks (const TreeView&);
template MidiLinksValue readHeldMidiLinks (const ElementTree&);

MidiLinksValue keepOneLinkEach (const MidiLinksValue& value)
{
    OneLinkEach rule;
    auto kept = immer::flex_vector<MidiLinkEntry>().transient();
    auto dropped = false;

    for (const auto& link : value.links)
    {
        if (rule.keeps (link))
            kept.push_back (link);
        else
            dropped = true;
    }

    return dropped ? MidiLinksValue { kept.persistent() } : value;
}

bool holdsOneLinkEach (const MidiLinksValue& value)
{
    return keepOneLinkEach (value).isSameAs (value);
}

template <ElementSink Sink>
void writeMidiLink (Sink& out, const MidiLinkEntry& link)
{
    out.begin (schema::MIDILINK);
    out.set (schema::midiLinkChannel, link.channel);
    out.set (schema::midiLinkNumber, link.number);
    out.set (schema::midiLinkDevice, juce::String ((juce::int64) link.device));
    out.set (schema::midiLinkParameter, link.parameter);
    out.end();
}

template <ElementSink Sink>
void writeMidiLinkEntries (Sink& out, const MidiLinksValue& value)
{
    immer::for_each (value.links, [&out] (const MidiLinkEntry& link) { writeMidiLink (out, link); });
}

juce::ValueTree writeMidiLinkElement (const MidiLinkEntry& link)
{
    TreeSink sink;
    writeMidiLink (sink, link);
    return sink.take();
}

void writeMidiLinks (const MidiLinksValue& value, juce::ValueTree& midiLinks)
{
    jassert (midiLinks.hasType (schema::MIDILINKS));
    TreeSink into (midiLinks);
    writeMidiLinkEntries (into, value);
}

template void writeMidiLinkEntries (TextSink&, const MidiLinksValue&);
template void writeMidiLinkEntries (TreeSink&, const MidiLinksValue&);
template void writeMidiLinkEntries (VirtualSink&, const MidiLinksValue&);
template void writeMidiLinkEntries (ElementListSink&, const MidiLinksValue&);
} // namespace phazite
