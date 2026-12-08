// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/TempoMapArea.h"
#include "Song.h"
#include "internal/Schema.h"

#include <utility>

namespace phazite
{
//==============================================================================
SongValues::TempoMapTeller::TempoMapTeller (ValueArea<TempoMapValue>& a, juce::ListenerList<SongValues::Listener>& l)
    : area (a),
      listeners (l)
{
    area.addListener (this);
}

SongValues::TempoMapTeller::~TempoMapTeller()
{
    area.removeListener (this);
}

void SongValues::TempoMapTeller::valueAreaChanged (const TempoMapValue& before, const TempoMapValue& after)
{
    if (! before.isSameAs (after))
        listeners.call ([] (SongValues::Listener& listener) { listener.tempoMapChanged(); });
}

//==============================================================================
template <ElementView View>
void readHeldTempoMapIn (const View& song, SongState& into)
{
    // The tempo map the loader made consistent, each entry as the song reads one (TempoMapValue.h: readHeldTempoMap()), and a
    // tempo and a time signature at the song's start where it has none of a kind (an empty TEMPOMAP's where it has none).
    into.tempoMap = readHeldTempoMap (song.getChildWithName (schema::TEMPOMAP));
}

template void readHeldTempoMapIn (const NodeView&, SongState&);
template void readHeldTempoMapIn (const TreeView&, SongState&);
template void readHeldTempoMapIn (const ElementTree&, SongState&);

//==============================================================================
void SongValues::setTempoMap (Song& song, TempoMapValue next)
{
    JUCE_ASSERT_MESSAGE_THREAD
    jassert (song.getValues() == this);
    jassert (! next.tempos.empty() && ! next.signatures.empty()); // at least one of each (TempoMapValue.h)

    if (next.tempos.empty() || next.signatures.empty() || next == tempoMap.get())
        return;

    if (song.isWritingOutsideHistory())
        tempoMap.setOutsideHistory (std::move (next));
    else
        tempoMap.set (std::move (next));
}

//==============================================================================
bool holdSameTempoMap (const SongState& kept, const SongState& otherKept)
{
    return kept.tempoMap.isSameAs (otherKept.tempoMap) || kept.tempoMap == otherKept.tempoMap;
}
} // namespace phazite
