// SPDX-License-Identifier: AGPL-3.0-or-later
// Modulation's area of the song's values (SongValues.h, whose recipe this follows): its parts, each of
// which a list of SongValues.h's, WholeState.h's or IDsHeld.h's asks in turn, a line for each area. Its value and the
// conversion of its elements are ModulationValue.h's. It holds IDs (each modulator's and macro's). Message thread, but for
// whole state's parts, which read only the values they are given.
//
// An area under two kinds of owner, each named by its ID: a channel (a track, the master), and a container on a channel, the
// devices' area's (DevicesArea.h); so nothing of it follows an owner as it moves. A container that comes to another channel
// does so by a version's pass (ApplySong.cpp), which gives its macros their place. A container's macros keep their channel
// beside their container (ModulatorPlace), so that what is told of them names it without reading anything.
#pragma once

#include "model/base/IDs.h"
#include "model/base/internal/ModulationValue.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/WholeState.h"

#include <juce_data_structures/juce_data_structures.h>

#include <cstdint>

namespace phazite
{
class Song;

// What the values' listeners are told of modulation (Listener::modulationChanged()): once for each change of its value, each
// modulator and macro whose value differs between the two (immer's diff, which skips what the two share; one whose value is
// another alike, none), with where it was and is, the parts of it that changed and its value after; and each owner whose list
// holds those it held before in another order. It listens to modulation's area from its making to its end.
struct SongValues::ModulationTeller final : ValueArea<SongModulation>::Listener
{
    ModulationTeller (ValueArea<SongModulation>&, juce::ListenerList<SongValues::Listener>&);
    ~ModulationTeller() override;

    ValueArea<SongModulation>& area;
    juce::ListenerList<SongValues::Listener>& listeners;

    void valueAreaChanged (const SongModulation& before, const SongModulation& after) override;

    JUCE_DECLARE_NON_COPYABLE (ModulationTeller)
};

// Modulation's reader of a song's elements (SongState.h: readSongElements(), a line of it): every modulator and macro of its tracks,
// its master and their containers into the state, as the song holds them; no tree changed. Any thread.
template <ElementView View>
void readHeldModulationIn (const View& song, SongState&);
extern template void readHeldModulationIn (const NodeView&, SongState&);
extern template void readHeldModulationIn (const TreeView&, SongState&);
extern template void readHeldModulationIn (const ElementTree&, SongState&);
} // namespace phazite
