// SPDX-License-Identifier: AGPL-3.0-or-later
// The chord lane's area of the song's values (SongValues.h, whose recipe this follows): its parts, each
// of which a list of SongValues.h's or WholeState.h's asks in turn, a line for each area. Its value and the conversion of its
// elements are ChordLaneValue.h's. It holds no IDs (IDsHeld.h). Message thread, but for whole state's parts, which read only
// the values they are given.
#pragma once

#include "model/base/internal/ChordLaneValue.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/WholeState.h"

#include <juce_data_structures/juce_data_structures.h>

namespace phazite
{
class Song;

// What the values' listeners are told of the chord lane (Listener::chordLaneChanged()): once for each change of its value. It
// listens to the chord lane's area from its making to its end.
struct SongValues::ChordLaneTeller final : ValueArea<ChordLaneValue>::Listener
{
    ChordLaneTeller (ValueArea<ChordLaneValue>&, juce::ListenerList<SongValues::Listener>&);
    ~ChordLaneTeller() override;

    ValueArea<ChordLaneValue>& area;
    juce::ListenerList<SongValues::Listener>& listeners;

    void valueAreaChanged (const ChordLaneValue& before, const ChordLaneValue& after) override;

    JUCE_DECLARE_NON_COPYABLE (ChordLaneTeller)
};

// The chord lane's reader of a song's elements (SongState.h: readSongElements(), a line of it): its CHORDLANE into the state, as the
// song holds it, placed where the tree has one (ChordLaneValue.h); no tree changed. Any thread.
template <ElementView View>
void readHeldChordLaneIn (const View& song, SongState&);
extern template void readHeldChordLaneIn (const NodeView&, SongState&);
extern template void readHeldChordLaneIn (const TreeView&, SongState&);
extern template void readHeldChordLaneIn (const ElementTree&, SongState&);
} // namespace phazite
