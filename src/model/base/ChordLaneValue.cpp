// SPDX-License-Identifier: AGPL-3.0-or-later
#include "model/base/internal/ChordLaneValue.h"
#include "model/base/Numbers.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    // As the song holds them (readHeldChordLane()): each number by its description, a whole one made whole.
    template <ElementView View>
    int readWhole (const View& element, const schema::PropertyDescription& property)
    {
        return roundToWhole<int> (readDescribed (element, property));
    }

    template <ElementView View>
    ChordEntry readHeldChord (const View& chord)
    {
        ChordEntry entry;
        entry.start = BeatPosition::fromBeats (readDescribed (chord, schema::chordStart));
        entry.length = BeatDuration::fromBeats (readDescribed (chord, schema::chordLength));
        entry.degree = readWhole (chord, schema::chordDegree);
        entry.accidental = readWhole (chord, schema::chordAccidental);
        entry.inversion = readWhole (chord, schema::chordInversion);
        entry.type = chord[schema::chordType].text();
        return entry;
    }

    template <ElementView View>
    KeyEntry readHeldKey (const View& key)
    {
        // A root that is no finite number the loader takes away (its description gives no fallback): none.
        const auto root = key[schema::keyRoot].number();
        return { BeatPosition::fromBeats (readDescribed (key, schema::chordStart)),
                 root.has_value() && std::isfinite (*root) ? readWhole (key, schema::keyRoot) : -1, key[schema::keyScale].text() };
    }

    // A value of these entries, placed or not (its members set by name).
    ChordLaneValue makeLane (immer::flex_vector<ChordEntry> chords, immer::flex_vector<KeyEntry> keys, bool placed)
    {
        ChordLaneValue lane;
        lane.chords = std::move (chords);
        lane.keys = std::move (keys);
        lane.placed = placed;
        return lane;
    }

    template <ElementView View>
    ChordLaneValue readLane (const View& lane)
    {
        auto chords = immer::flex_vector<ChordEntry>().transient();
        auto keys = immer::flex_vector<KeyEntry>().transient();

        for (const auto child : lane)
        {
            if (child.hasType (schema::CHORD))
                chords.push_back (readHeldChord (child));
            else if (child.hasType (schema::CHORDKEY))
                keys.push_back (readHeldKey (child));
        }

        return makeLane (chords.persistent(), keys.persistent(), lane.isValid());
    }
} // namespace

bool ChordEntry::operator== (const ChordEntry& other) const noexcept
{
    return start == other.start && length == other.length && degree == other.degree && accidental == other.accidental
           && inversion == other.inversion && type == other.type;
}

bool KeyEntry::operator== (const KeyEntry& other) const noexcept
{
    return start == other.start && root == other.root && scale == other.scale;
}

bool ChordLaneValue::isSameAs (const ChordLaneValue& other) const noexcept
{
    return chords.identity() == other.chords.identity() && keys.identity() == other.keys.identity() && placed == other.placed;
}

bool ChordLaneValue::operator== (const ChordLaneValue& other) const
{
    return placed == other.placed && chords == other.chords && keys == other.keys;
}

template <ElementView View>
ChordLaneValue readHeldChordLane (const View& lane)
{
    return keepChordsApart (readLane (lane));
}

template ChordLaneValue readHeldChordLane (const NodeView&);
template ChordLaneValue readHeldChordLane (const TreeView&);
template ChordLaneValue readHeldChordLane (const ElementTree&);

ChordLaneValue keepChordsApart (const ChordLaneValue& lane)
{
    const auto near = BeatDuration::fromBeats (chordLaneNear);

    // The chords with a length of their own, by their starts, two at one start in the lane's order.
    std::vector<size_t> order;
    order.reserve (lane.chords.size());

    for (size_t i = 0; i < lane.chords.size(); ++i)
        if (lane.chords[i].length > near)
            order.push_back (i);

    std::stable_sort (order.begin(), order.end(), [&lane] (size_t a, size_t b) { return lane.chords[a].start < lane.chords[b].start; });

    // From the last: each cut at the start of the next one kept, or gone where nothing of it would be left.
    auto chords = lane.chords;
    std::vector<bool> gone (lane.chords.size(), false);
    std::optional<BeatPosition> next;
    auto changed = false;

    for (auto each = order.rbegin(); each != order.rend(); ++each)
    {
        const auto& chord = lane.chords[*each];

        if (next.has_value() && chord.start + chord.length > *next + near)
        {
            changed = true;

            if (*next - chord.start <= near)
            {
                gone[*each] = true;
                continue;
            }

            auto cut = chord;
            cut.length = *next - chord.start;
            chords = chords.set (*each, cut);
        }

        next = chord.start;
    }

    if (! changed)
        return lane;

    auto kept = immer::flex_vector<ChordEntry>().transient();

    for (size_t i = 0; i < chords.size(); ++i)
        if (! gone[i])
            kept.push_back (chords[i]);

    return makeLane (kept.persistent(), lane.keys, lane.placed);
}

bool holdsChordsApart (const ChordLaneValue& lane)
{
    return keepChordsApart (lane) == lane;
}

template <ElementSink Sink>
void writeChordLaneEntries (Sink& out, const ChordLaneValue& value)
{
    immer::for_each (value.chords,
                     [&out] (const ChordEntry& chord)
                     {
                         out.begin (schema::CHORD);
                         out.set (schema::chordStart, chord.start.inBeats());
                         out.set (schema::chordLength, chord.length.inBeats());
                         out.set (schema::chordDegree, chord.degree);

                         if (chord.accidental != 0)
                             out.set (schema::chordAccidental, chord.accidental);

                         if (chord.type.isNotEmpty())
                             out.set (schema::chordType, chord.type);

                         if (chord.inversion != 0)
                             out.set (schema::chordInversion, chord.inversion);

                         out.end();
                     });

    immer::for_each (value.keys,
                     [&out] (const KeyEntry& key)
                     {
                         out.begin (schema::CHORDKEY);
                         out.set (schema::chordStart, key.start.inBeats());

                         if (key.root >= 0)
                             out.set (schema::keyRoot, key.root);

                         if (key.scale.isNotEmpty())
                             out.set (schema::keyScale, key.scale);

                         out.end();
                     });
}

void writeChordLane (const ChordLaneValue& value, juce::ValueTree& lane)
{
    jassert (lane.hasType (schema::CHORDLANE));
    TreeSink into (lane);
    writeChordLaneEntries (into, value);
}

template void writeChordLaneEntries (TextSink&, const ChordLaneValue&);
template void writeChordLaneEntries (TreeSink&, const ChordLaneValue&);
template void writeChordLaneEntries (VirtualSink&, const ChordLaneValue&);
template void writeChordLaneEntries (ElementListSink&, const ChordLaneValue&);
} // namespace phazite
