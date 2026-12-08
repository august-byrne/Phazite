// SPDX-License-Identifier: AGPL-3.0-or-later
// What of a version's song couldn't be read, kept beside the song's state, which holds none of it. A song joined of its pieces
// as much as can be read (SongPieces.h: joinSongInPart()) holds a stand-in where a piece, a run of it or its bytes couldn't
// be (Schema.h: schema::versions::missing): the element's type and key, in its place. The stand-ins are taken out before the
// song is read as a state, and each is kept here by where it was, so that making the song like the version (ApplySong.h)
// leaves what each stands for as the song holds it now. Plain values, for any thread.
#pragma once

#include "model/base/internal/ElementView.h"
#include "model/devices/ParameterRef.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace phazite
{
// One stand-in: what it is, where it was among the elements of the song, and the IDs it held, each as the passes that make a
// song like another ask them of an element (model/versions/ApplySong.cpp).
struct StandIn
{
    juce::Identifier type {};

    // Its key (Schema.h: getElementKey()); and, where it is an item, its ID ("id"; 0 for none).
    juce::String key {};
    std::uint64_t id = 0;

    // The elements it is in, each by its type and key ("TRACK:12"), from the song's own child down to its parent; none for a
    // child of the song itself.
    juce::StringArray path {};

    // Its place among its parent's elements of its order (orderOf()): how many of them came before it, stand-ins too, as the
    // joined song holds them. The passes put it back by that count among what the other's state lists there (ApplySong.cpp:
    // makeSlots()), so it lands where it was as long as the state lists every element of its order the joined song held
    // before it; where an area's reader left out such an element before it (one the loader's checks let through), it lands a
    // place later for each, among the same elements, what it stands for kept whole. The damaged versions' test
    // (tests/ApplyAlikeTests.cpp) compares the places with the tree form given the joined tree.
    int place = 0;

    // The largest ID it holds, its own and those of what is in it, as a song's count of IDs counts them (Schema.h:
    // findLargestID()); 0 for none.
    std::uint64_t largestID = 0;

    // The IDs of the items it is or holds but tracks and notes (an item's own, but a TRACK's and the MASTER's, and an alias
    // group's): what a track that comes in asks of the other song, which holds an item under its ID.
    std::vector<std::uint64_t> itemIDs {};

    // The IDs of what automation names that it is or holds, as the versions' differences read a track's (SongDiff.h:
    // getAutomatableIDs()): a device's, a container's, a chain's, a send's, a modulator's and a macro's, none in a track or a clip.
    std::vector<std::uint64_t> automatable {};

    // A curve's parameter, for a CURVE.
    std::optional<ParameterRef> parameter {};

    // Its own properties as its element held them, each as text, for the tests alone: filled only while they compare the
    // calls that make a song like another (ApplySong.h: setApplyReference()), empty otherwise. What tests/ApplyAlike.h:
    // writeWithStandIns() writes the stand-in back into a tree with, for the tree form where no tree is given. It stays
    // here because the stand-ins the tests compare are those the versions themselves read (SongPieces.h), whose element is
    // gone by the time a call is compared.
    juce::NamedValueSet properties {};

    // Its parent's type and key, from its path: none for a child of the song itself.
    juce::String getParentName() const { return path.isEmpty() ? juce::String() : path[path.size() - 1]; }

    // Whether it is, or is in, an element of the song's own of this type (TEMPOMAP, CHORDLANE, MIDILINKS...).
    bool isIn (const juce::Identifier& songChild) const;
};

// The order of an element among its parent's, which a stand-in's place counts in: a TRACK among the TRACKs; a channel's
// devices and containers, a container's chains, a chain's devices (DevicesValue.h: readDeviceList() lists the same); a
// MODULATOR and a MACRO together; any other among those of its type.
juce::String orderOf (const juce::Identifier& parentType, const juce::Identifier& type);

// A song's stand-ins, in the order the song's elements hold them (each parent before what it holds, each child in its order).
// Those inside another's never: the outer one stands in for all of it. One inside a MODULATOR or a MACRO is kept as that
// element itself, which the modulation pass leaves whole as the song holds it.
struct StandIns
{
    std::vector<StandIn> all {};

    bool empty() const noexcept { return all.empty(); }
};

// The stand-ins of a song, a joined Document's (a NodeView of its root) or the model's tree's (ElementTree.h), and the
// elements they are, in the same order, for the caller to take out before the song is read as a state. An element is a
// stand-in where it holds schema::versions::missing.
template <ElementView View>
StandIns findStandIns (const View& song, std::vector<View>* elements = nullptr);
extern template StandIns findStandIns (const NodeView&, std::vector<NodeView>*);
extern template StandIns findStandIns (const ElementTree&, std::vector<ElementTree>*);
} // namespace phazite
