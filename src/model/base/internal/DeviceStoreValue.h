// SPDX-License-Identifier: AGPL-3.0-or-later
// What the song stores of its devices that is written both in its undo history and outside it, as a keyed value (ValueArea.h,
// KeyedAreaValue): a plug-in's values set by hand (Schema.h: its VALUE children) by its device and the plug-in's own ID of the
// parameter, its state, program, format ID and version (pluginState, pluginProgram, pluginFormatID, pluginVersion), and a chain's
// mute and solo (chainMute, chainSolo), each an entry by its own key, so that an Undo puts back only the entries its step
// changed: a value the plug-in's own window set, a state a save stored and a chain soloed after a step all survive that step's
// Undo (the devices' plain value, DevicesValue.h, covers the rest of a device; a window's place is outside the history alone,
// DevicesOutside.h). A plug-in's state and its values set by hand are its settings together: the Undo of a step that changed
// the state puts back the values beside it too (DeviceStoreChanges, below). With the conversion between those properties and
// children of a DEVICE and a CHAIN and the store.
//
// The song holds the store as an area (SongValues.h: deviceStore, keyed; DeviceStoreArea.h).
// The functions by ID that read and write it are in model/plugins/internal/DeviceStore.h. Its own header, beside the other
// areas' (one header for each area's values); immer is the model's alone (tools/check-architecture.sh: immer-outside-model).
#pragma once

#include "model/base/IDs.h"
#include "model/base/internal/DevicesOutside.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Immer.h"
#include "model/base/internal/MapChanges.h"
#include "model/base/internal/ValueArea.h"

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace phazite
{
// A plug-in's parameter by its device and the plug-in's own ID for it (Schema.h: VALUE, valueParameter), hashed for immer.
struct PluginValueKey
{
    DeviceID device {};
    juce::String parameter {};

    bool operator== (const PluginValueKey&) const = default;
};

struct PluginValueKeyHash
{
    std::size_t operator() (const PluginValueKey&) const noexcept;
};

// A plug-in's value set by hand (VALUE: valueSetByHand, 0 to 1), the song's; or, not the song's (isSongs false), what the
// plug-in held as the song first set that parameter, kept so that an Undo of that first set gives it back to the plug-in:
// never written, compared as the song's or shown.
struct PluginValueEntry
{
    float value = 0.0f;
    bool isSongs = true;

    // Written out, not defaulted: a defaulted one would compare the value with a floating-point ==, which GCC's -Wfloat-equal
    // refuses. The value compared exactly, as it is saved.
    bool operator== (const PluginValueEntry&) const noexcept;
};

// A plug-in's stored bytes (pluginState), shared between the values that hold them: compared by identity first, then by
// their content. None (no bytes) for none.
struct PluginBytes
{
    std::shared_ptr<const juce::MemoryBlock> bytes {};

    // The bytes, an empty block for none.
    const juce::MemoryBlock& get() const noexcept;

    bool operator== (const PluginBytes&) const noexcept;
};

// The plug-ins' values set by hand, each by its key.
using PluginValueMap = immer::map<PluginValueKey, PluginValueEntry, PluginValueKeyHash>;

// The rules the song's area keeps (DeviceStoreArea.h):
// (a) A plug-in's held value (an entry with isSongs false) is written outside the history (a parameter's first value set by
//     hand: model/plugins/internal/DeviceStore.h, setPluginValueSetByHand()), but for the one a value set back to its default
//     leaves in the step that takes the song's away (removePluginValueSetByHand()), so that a Redo of that step gives the
//     plug-in the step's value; and a write outside the history is compared with what the area holds by isSameAs(), never by
//     == (which sees the song's entries alone, and decides what counts as a change: a held entry written is none, but must
//     not be lost as one equal). It is for its own step's Undo or Redo alone, which has it among the step's changes: those
//     the store holds go before another step gives the plug-in settings (withoutHeldValuesOf()), whose Undo would bring back
//     one from long before and give it to the plug-in over the settings it had. Nor does a move through several steps at once
//     give one, as a version opened or left is (model/plugins/internal/LoadedPlugins.h: PluginsGivenOnce).
// (b) A removal keeps the removed device's entries: an answer written by ID for a device a step took away is there again
//     after the step's Undo (tests/DeviceStoreValueTests.cpp, sequence e).
// (c) What hears it hears it from the values' listener (SongValues.h: Listener::deviceStoreChanged()), the plug-ins'
//     instances among them (player/plugins/internal/PluginInstances.h: takeFromSong(), takeValueFromSong()).
// (d) What a file loses at its first save from the store (keepStoreAsHeld(), below): VALUEs in an order not sorted by their
//     parameters (written sorted), a chain's switch written off (mute="0", solo="0": none), a state that is not base 64 and
//     an empty format ID or version (none of either), a store's property or a VALUE on a device that isn't a plug-in, and a
//     window's place without its left (none).
// (e) PluginInstances::takeAnswers() tells the song's device an answer is for by the identity of the store's state entry as
//     it was when the answer was asked for (PluginBytes, compared by its pointer): the Undo of the device's removal brings
//     back that same entry, a version applied brings other bytes. Never an instance check (an answer that comes after a
//     removal and its Undo would be lost: the Undo opens another instance), nor an ID check (an old answer would overwrite
//     the settings a version brought in under the same ID).
//
// What the song stores of its devices, in the history and outside it, each entry by its own key: a plug-in's values set by
// hand, by device and parameter (the plug-in's held ones too: PluginValueEntry); and by a device's ID its state (none for
// none: no empty one), its program (for a plug-in with programs), its format ID and its version (none for none: no empty
// text); and by a chain's ID its mute and its solo (true alone: none for off). Entries of items the song doesn't hold (a
// device a step took away, which its Undo may bring back, and which an answer of its plug-in's may have been written for)
// are kept, and never written into a song that doesn't hold the item (writeStoreInto() writes one item's).
struct DeviceStore
{
    static constexpr bool undoesByEntry = true;

    PluginValueMap pluginValues {};                       // VALUE
    immer::map<std::uint64_t, PluginBytes> states {};     // pluginState
    immer::map<std::uint64_t, int> programs {};           // pluginProgram
    immer::map<std::uint64_t, juce::String> formatIDs {}; // pluginFormatID
    immer::map<std::uint64_t, juce::String> versions {};  // pluginVersion
    immer::map<std::uint64_t, bool> chainMutes {};        // chainMute
    immer::map<std::uint64_t, bool> chainSolos {};        // chainSolo

    // The same maps without a look inside (ValueArea.h); and the same song's entries, compared (a plug-in's held values,
    // which aren't the song's, left out) by the entries that differ alone (immer's diff, which skips what the two share): a
    // write that changes one entry of a big store compares that one.
    bool isSameAs (const DeviceStore&) const noexcept;
    bool operator== (const DeviceStore&) const;
};

// The entries that differ between two stores, a list for each map (MapChanges.h); and a store with exactly those moved back
// or forward; and what the changes hold beyond themselves: the keyed value's functions (ValueArea.h).
//
// A plug-in whose state is moved comes to all the values it had at that end, and no others, the held ones too: its state and
// the values set by hand over it are its settings together. A save writes the values set by hand of what automation moves
// outside the history: written after a preset, one stayed over the settings that the preset's Undo gave back. So where any
// state differs, the plug-ins' values at both ends are kept whole (shared with the stores they are from).
struct DeviceStoreChanges
{
    std::vector<MapChange<PluginValueKey, PluginValueEntry>> pluginValues {};
    std::vector<MapChange<std::uint64_t, PluginBytes>> states {};
    std::vector<MapChange<std::uint64_t, int>> programs {};
    std::vector<MapChange<std::uint64_t, juce::String>> formatIDs {};
    std::vector<MapChange<std::uint64_t, juce::String>> versions {};
    std::vector<MapChange<std::uint64_t, bool>> chainMutes {};
    std::vector<MapChange<std::uint64_t, bool>> chainSolos {};
    PluginValueMap valuesBefore {}, valuesAfter {}; // of the states that differ
};

DeviceStoreChanges findChanges (const DeviceStore& before, const DeviceStore& after);
DeviceStore withChanges (DeviceStore now, const DeviceStoreChanges&, ChangeDirection);
std::size_t sizeOfChanges (const DeviceStoreChanges&);

// A plug-in's held value as the song first set the parameter (PluginValueEntry, not the song's), and a value of the song's.
PluginValueEntry makeHeldPluginValue (float value);
PluginValueEntry makeSongsPluginValue (float value);

// How many of the stores' entries the comparisons of the song's entries looked at (DeviceStore's ==, holdSameEntriesOf(): each
// entry that differs between the two), by every song since the program started: for the tests (tests/PerformanceGateTests.cpp),
// which check that a plug-in's report from its window and a drag event of a plug-in's control compare as many on a song of many
// plug-ins as on one of few. Any thread.
std::uint64_t countStoreEntriesCompared() noexcept;

//==============================================================================
// One item's entries (a plug-in's, a chain's, by its ID), each a look in the maps (a plug-in's values a walk of the values,
// which a song holds few of):
//   - findPluginValue(): a plug-in's value of a parameter, the song's alone (none for a held one), and findPluginEntry(),
//     its entry whatever it is (a held one too);
//   - isChainMutedIn(), isChainSoloedIn(): a chain's switches;
//   - takeEntriesOf(): a store of one item's entries alone (the song's alone, or the held values too);
//   - withEntriesOf(): a store with one item's entries made what entries hold of it (of that item alone: those of others
//     left out), the song's values replaced, a held value kept where the entries set none of its parameter; the very store
//     where it holds them so;
//   - withoutHeldValuesOf(): a store without a plug-in's held values; the very store where it holds none;
//   - holdSameEntriesOf(): whether two stores hold the same of one item, the song's entries alone (held values aside), its
//     plug-in's values by those that differ between the two (immer's diff), no walk;
//   - copyEntriesTo(): a store with what another holds of the items copied (by ID before, copied: by ID after), under their
//     copies' IDs, the song's alone (none of a held value).
std::optional<float> findPluginValue (const DeviceStore&, DeviceID, const juce::String& parameter);
const PluginValueEntry* findPluginEntry (const DeviceStore&, DeviceID, const juce::String& parameter);
bool isChainMutedIn (const DeviceStore&, DeviceID chain);
bool isChainSoloedIn (const DeviceStore&, DeviceID chain);
DeviceStore takeEntriesOf (const DeviceStore&, DeviceID, bool heldToo = false);
DeviceStore withEntriesOf (const DeviceStore&, DeviceID, const DeviceStore& entries);
DeviceStore withoutHeldValuesOf (const DeviceStore&, DeviceID);
bool holdSameEntriesOf (const DeviceStore&, const DeviceStore&, DeviceID);

template <typename CopiedMap>
DeviceStore copyEntriesTo (DeviceStore into, const DeviceStore& from, const CopiedMap& copied)
{
    // Each map's entries of an item copied, under its copy's ID.
    const auto copy = [&copied] (const auto& entries, auto& to)
    {
        for (const auto& [key, entry] : entries)
            if (const auto found = copied.find (key); found != copied.end())
                to = to.set (found->second, entry);
    };

    copy (from.states, into.states);
    copy (from.programs, into.programs);
    copy (from.formatIDs, into.formatIDs);
    copy (from.versions, into.versions);
    copy (from.chainMutes, into.chainMutes);
    copy (from.chainSolos, into.chainSolos);

    for (const auto& [key, entry] : from.pluginValues)
    {
        if (const auto found = copied.find (key.device.getRaw()); found != copied.end() && entry.isSongs)
        {
            auto renamed = key;
            renamed.device = DeviceID::fromRaw (found->second);
            into.pluginValues = into.pluginValues.set (renamed, entry);
        }
    }

    return into;
}

//==============================================================================
// The conversion: the one place that reads and writes the store's properties and a plug-in's VALUE children by name. Numbers
// as the song reads one (SongText.h: readValueNumber(), readDescribed()).

// What a plug-in's DEVICE or a CHAIN holds of the store, put into a store under its own ID (DevicesValue.h:
// readDeviceElementID()), as Phazite's code always read it (player/plugins/PluginInstances.cpp, model/devices/Parameters.cpp,
// model/mixer/Containers.cpp): its state's bytes from base 64 (none for none, text that isn't base 64 and no bytes); its
// program as an int reads it, none for none (one below 0 kept as it is: what reads it takes it as 0); its format ID and
// version as their text, none for none and an empty one; each VALUE by its parameter's text, its value as a float reads it
// (0 for none), the first of two of one parameter (which the loader leaves none of), each the song's; a chain's mute and
// solo each where it reads as true. Nothing for any other element, nor for one without an ID. For the tests alone, against
// readHeldStoreOf() (tests/DeviceStoreValueTests.cpp); here, as the store's reading is this area's own.
void readStoreOf (const ElementTree& element, DeviceStore&);

// The same as the song holds it, which everything that enters the store will read (a file's as the song is made of its state, a
// version's devices and a merge's choice): the same as readStoreOf() but each VALUE's value by its description (Schema.h:
// valueSetByHand, within 0 and 1, 0 for what is no finite number).
template <ElementView View>
void readHeldStoreOf (const View& element, DeviceStore&);
extern template void readHeldStoreOf (const NodeView&, DeviceStore&);
extern template void readHeldStoreOf (const ElementTree&, DeviceStore&);

// The store's entries of one item written into its element, which holds none of them (DevicesValue.h:
// writeDeviceElementTree() writes one so), as Phazite's writers write them (player/plugins/PluginInstances.cpp: write();
// model/devices/Parameters.cpp; model/mixer/Containers.cpp): of a DEVICE, its state in base 64 (none for none), its format
// ID, its version and its program, each only where the store holds one, then its VALUEs, each the song's alone (never a
// held one), sorted by their parameters (numbers as numbers: "2" before "10"), each made with its parameter, then its
// value; of a CHAIN, its mute and solo, each only while on. Nothing for an element of another type, nor for an item the
// store holds nothing of.
void writeStoreInto (const ElementTree& element, const DeviceStore&, DeviceID);

// The same into any sink (ElementSink.h), in two parts, as whole state writes an item: the properties, in the element begun
// last (a CHAIN's mute and solo, or a plug-in's DEVICE's state, format ID, version and program); and a plug-in's VALUEs.
template <ElementSink Sink>
void writeStoreProperties (Sink&, const DeviceStore&, DeviceID, bool chain);
template <ElementSink Sink>
void writeStoreValues (Sink&, const DeviceStore&, DeviceID);
extern template void writeStoreProperties (TextSink&, const DeviceStore&, DeviceID, bool);
extern template void writeStoreProperties (VirtualSink&, const DeviceStore&, DeviceID, bool);
extern template void writeStoreValues (TextSink&, const DeviceStore&, DeviceID);
extern template void writeStoreValues (VirtualSink&, const DeviceStore&, DeviceID);

// A plug-in's VALUE children's parameters in the order writeStoreInto() writes them: whether one goes before another. By
// their text's natural order (juce::String::compareNatural(): the numbers in it as numbers, "2" before "10", "a9" before
// "a10"), and where that finds two the same ("02" and "2"), by their text. A minus sign is text there, not a number's
// sign: "-2" goes before "-10", as "x2" before "x10". An order all the same: strict and total, no two different parameters
// the same both ways (tests/DeviceStoreValueTests.cpp).
bool isPluginParameterBefore (const juce::String& a, const juce::String& b);

// A device's window's place as its element holds it (Schema.h: deviceWindowX, deviceWindowY): its left and top as whole
// numbers, a top of 0 for none; none for an element without a left. And written into an element (both, as whole numbers).
template <ElementView View>
std::optional<WindowPlace> readWindowPlaceOf (const View& device);
extern template std::optional<WindowPlace> readWindowPlaceOf (const NodeView&);
extern template std::optional<WindowPlace> readWindowPlaceOf (const ElementTree&);

void writeWindowPlaceInto (const ElementTree& device, WindowPlace);
template <ElementSink Sink>
void writeWindowPlace (Sink&, WindowPlace);
extern template void writeWindowPlace (TextSink&, WindowPlace);
extern template void writeWindowPlace (VirtualSink&, WindowPlace);

// A DEVICE's or a CHAIN's store and window's place taken out of it (keepStoreAsHeld(), before it writes them back): the
// store's properties and the window's of a DEVICE and its VALUE children, a CHAIN's mute and
// solo. Nothing for another element.
void takeStoreOutOf (ElementTree element);

// A DEVICE or a CHAIN made to hold what the song holds of the store and the window's place, as Phazite writes it (the one
// rule, readHeldStoreOf()'s): what it holds read as the song holds it, taken out and written back (writeStoreInto(),
// writeWindowPlaceInto()), the store's under its own ID. So a plug-in's VALUEs come sorted by their parameters after its
// other children, a chain's switch written off goes, a state that isn't base 64 of some bytes and an empty format ID or
// version go, and nothing of the store stays on a device that isn't a plug-in. An element written so already, as every file
// Phazite wrote holds them, is left as it is, found so without an allocation (isStoreWrittenAsHeld()). Whether it changed
// it. For the tests' tree form alone (tests/TestSongTrees.cpp: makeConsistent()), with takeStoreOutOf(), writeStoreInto()
// and writeWindowPlaceInto() above, which only it calls of the model's code: the loader keeps no element, and reads a file's
// store as the song holds it (readHeldStoreOf()).
bool keepStoreAsHeld (ElementTree element);
bool isStoreWrittenAsHeld (const ElementTree& element);
} // namespace phazite
