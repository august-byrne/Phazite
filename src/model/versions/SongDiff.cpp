// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SongDiff.h"
#include "model/arrangement/internal/TrackNames.h"
#include "model/base/Numbers.h"
#include "model/base/internal/ChordLaneValue.h"
#include "model/base/internal/ClipNotesValue.h"
#include "model/base/internal/ClipsValue.h"
#include "model/base/internal/CurveValues.h"
#include "model/base/internal/DevicesArea.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementTree.h"
#include "model/base/internal/MapChanges.h"
#include "model/base/internal/MidiLinksValue.h"
#include "model/base/internal/ModulationValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SectionsValue.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/TempoMapValue.h"
#include "model/mixer/internal/Mixer.h"

#include <PhaziteText/model-arrangement.h>
#include <PhaziteText/model-versions.h>
#include <PhaziteText/units.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::versions::changes;
namespace trackNames = ::phazite::text::model::arrangement::names;

namespace
{
    // Whether any knob of a plug-in moved between its values then and now (both known).
    bool haveKnobsMoved (std::uint64_t device, const PluginValues& values)
    {
        if (values.before == nullptr || values.after == nullptr)
            return false;

        const auto before = values.before->find (device), after = values.after->find (device);

        if (before == values.before->end() || after == values.after->end())
            return false;

        std::map<juce::String, float> then;

        for (const auto& parameter : before->second)
            then.emplace (parameter.id, parameter.value);

        return std::any_of (after->second.begin(), after->second.end(),
                            [&then] (const PluginParameterValue& parameter)
                            {
                                const auto found = then.find (parameter.id);
                                return found != then.end() && std::abs (found->second - parameter.value) > 0.0005f;
                            });
    }

    // The entries compared (countElementsCompared()).
    std::atomic<juce::int64> elementsCompared { 0 }, elementsComparedOnMessageThread { 0 };

    // The word for a track's (or the master's) own property that changed, and for one of the song's own (one Phazite knows:
    // SongOwnValue.h, isKnownRootProperty()).
    text::Text getTrackWord (const juce::Identifier& property)
    {
        return property == schema::trackName                                                                         ? words::name
               : property == schema::trackColour                                                                     ? words::color
               : property == schema::trackMute                                                                       ? words::mute
               : property == schema::trackSolo                                                                       ? words::solo
               : property == schema::channelVolume                                                                   ? words::volume
               : property == schema::channelPan                                                                      ? words::pan
               : property == schema::trackAutomationMode                                                             ? words::automationMode
               : property == schema::keyRoot || property == schema::keyScale                                         ? words::key
               : property == schema::trackInput || property == schema::trackMonitoring                               ? words::input
               : property == schema::trackFrozen                                                                     ? words::freeze
               : property == schema::trackPadDevice || property == schema::trackPad                                  ? words::pad
               : property == schema::trackOutput                                                                     ? words::output
               : property == schema::folderBus || property == schema::channelFader || property == schema::channelVCA ? words::bus
                                                                                                                     : words::settings;
    }

    text::Text getSongWord (const juce::Identifier& property)
    {
        return property == schema::outline                  ? words::songOutline
               : property == schema::patternsKeepTheirSpeed ? words::patternSpeed
               : property == schema::idNumbering            ? words::numberedAnew
                                                            : words::settings;
    }

    juce::String describeValue (float value)
    {
        return ::phazite::text::units::percent (roundToNearestInt (value * 100.0f)); // a plug-in's value, which may be no number
    }

    // The knobs of a plug-in that moved, by their names: "Cutoff 40% → 55%", and how many more; nothing for none, or
    // without both its values then and now.
    juce::String describeMovedParameters (std::uint64_t device, const PluginValues& values)
    {
        if (values.before == nullptr || values.after == nullptr)
            return {};

        const auto before = values.before->find (device), after = values.after->find (device);

        if (before == values.before->end() || after == values.after->end())
            return {};

        std::map<juce::String, float> then;

        for (const auto& parameter : before->second)
            then.emplace (parameter.id, parameter.value);

        juce::StringArray moved;

        for (const auto& parameter : after->second)
            if (const auto found = then.find (parameter.id); found != then.end() && std::abs (found->second - parameter.value) > 0.0005f)
                moved.add (words::moved (parameter.name, describeValue (found->second), describeValue (parameter.value)));

        if (moved.size() <= 1)
            return moved.joinIntoString ({});

        return words::andMore (moved[0], moved.size() - 1);
    }
} // namespace

juce::int64 countElementsCompared()
{
    return elementsCompared.load();
}

juce::int64 countElementsComparedOnMessageThread()
{
    return elementsComparedOnMessageThread.load();
}

void nameAutomation (SongChange& change)
{
    if (! std::exchange (change.automationChanged, true))
        change.what.add (words::automation);
}

juce::String describeNumberedOtherwise (const juce::String& version)
{
    return words::numberedOtherwise (version);
}

SongChange makeNumberedOtherwiseLine()
{
    SongChange line;
    line.name = ::phazite::text::model::versions::names::song;
    line.what.add (describeNumberedOtherwise (words::theVersion));
    return line;
}

bool isNumberedOtherwiseLine (const SongChange& change)
{
    return change == makeNumberedOtherwiseLine();
}

juce::String summarise (const std::vector<SongChange>& changes)
{
    // As a commit's message is written: in the imperative, what was added, updated and removed, a few names each; against a
    // version numbered otherwise, what the song's own line said of a numbering that changed.
    juce::StringArray added, updated, removed;

    for (const auto& change : changes)
    {
        if (isNumberedOtherwiseLine (change))
            updated.add (words::numberedAnew);
        else if (change.where == SongChange::Where::song)
            updated.addArray (change.what); // "tempo", "sections"
        else
            (change.kind == SongChange::Kind::added     ? added
             : change.kind == SongChange::Kind::removed ? removed
                                                        : updated)
                .add (change.name);
    }

    if (added.isEmpty() && updated.isEmpty() && removed.isEmpty())
        return words::noChanges;

    // At most a few, then how many more; the last after "and".
    const auto list = [] (juce::StringArray names)
    {
        constexpr int mostShown = 3;

        if (names.size() > mostShown + 1)
        {
            const auto more = names.size() - mostShown;
            names.removeRange (mostShown, more);
            names.add (words::howManyMore (more));
        }

        return juce::String (text::joinList (names));
    };

    namespace message = words::message;
    const auto adds = ! added.isEmpty(), updates = ! updated.isEmpty(), removes = ! removed.isEmpty();

    if (adds && updates && removes)
        return message::addUpdateRemove (list (added), list (updated), list (removed));

    if (adds && updates)
        return message::addUpdate (list (added), list (updated));

    if (adds && removes)
        return message::addRemove (list (added), list (removed));

    if (updates && removes)
        return message::updateRemove (list (updated), list (removed));

    return adds      ? juce::String (message::add (list (added)))
           : updates ? juce::String (message::update (list (updated)))
                     : juce::String (message::remove (list (removed)));
}

//==============================================================================
// Two songs' states compared by what their file would hold of each part, found of the values a whole copy would write it
// from (WholeState.h), each area, list and entry the two share passed over unread.
namespace
{
    using Properties = PropertySink::Properties;

    const juce::var* findIn (const Properties& properties, const juce::Identifier& name)
    {
        for (const auto& property : properties)
            if (property.first == name)
                return &property.second;

        return nullptr;
    }

    // The counted properties (of an element of the type given) that two lists don't hold the same of, as
    // findChangedProperties() finds them of two elements: the first's in its order, then those the second alone holds.
    juce::Array<juce::Identifier> findChangedIn (const Properties& a, const Properties& b, const juce::Identifier& type)
    {
        juce::Array<juce::Identifier> changed;

        for (const auto& property : a)
        {
            if (schema::isUncountedProperty (type, property.first))
                continue;

            if (const auto* other = findIn (b, property.first); other == nullptr || ! isSameValue (property.second, *other))
                changed.add (property.first);
        }

        for (const auto& property : b)
            if (! schema::isUncountedProperty (type, property.first) && findIn (a, property.first) == nullptr)
                changed.add (property.first);

        return changed;
    }

    // Whether two parts of a state (an item, an entry) write the same elements as their file holds them: the same types at the
    // same depths in the same order, each with the same counted properties (findChangedIn()). What the comparison of two
    // values asks where they aren't equal: two numbers that differ past the digits a file holds of them write the same text,
    // as a song saved and read back holds them (SongText.h: isSameValue()).
    using Written = std::vector<ElementListSink::Element>;

    bool writeTheSame (const Written& a, const Written& b)
    {
        if (a.size() != b.size())
            return false;

        for (size_t i = 0; i < a.size(); ++i)
        {
            const auto& x = a[i];
            const auto& y = b[i];

            if (x.type != y.type || x.depth != y.depth)
                return false;

            if (x.type.isNull() ? ! (x.properties.empty() && y.properties.empty())
                                : ! findChangedIn (x.properties, y.properties, x.type).isEmpty())
                return false;
        }

        return true;
    }

    template <typename Value, typename Write>
    bool writeTheSame (const Value& a, const Value& b, Write&& write)
    {
        ElementListSink first, second;
        write (first, a);
        write (second, b);
        return writeTheSame (first.get(), second.get());
    }

    // Each kind of part written as a whole state writes it (WholeState.h), alone.
    void writeNote (ElementListSink& sink, const NoteValues& note)
    {
        writeClipEvents (sink, makeClipNotes ({ note }));
    }

    void writeClipAlone (ElementListSink& sink, const ClipValue& clip)
    {
        writeClip (sink, clip, nullptr);
    }

    void writeControls (ElementListSink& sink, const immer::flex_vector<ControlValues>& controls)
    {
        writeClipEvents (sink, ClipNotes { {}, {}, controls });
    }

    void writeDeviceAlone (ElementListSink& sink, const DeviceValue& device)
    {
        sink.begin (getDeviceElementType (device));
        writeDeviceProperties (sink, device);
        writeDeviceSounds (sink, device);
        sink.end();
    }

    void writeModulatorAlone (ElementListSink& sink, const ModulatorValue& modulator)
    {
        writeModulator (sink, modulator);
    }

    void writeSendAlone (ElementListSink& sink, const SendValue& send)
    {
        writeSend (sink, send);
    }

    // Two values alike as their file holds them: equal, or writing the same.
    template <typename Value, typename Write>
    bool holdAlike (const Value& a, const Value& b, Write&& write)
    {
        return a == b || writeTheSame (a, b, std::forward<Write> (write));
    }

    // A parameter's curves alike as their file holds them: shared, equal, or writing the same CURVE.
    bool holdAlikeCurves (const ParameterRef& parameter, const CurveValue& a, const CurveValue& b)
    {
        return a.isSameAs (b)
               || holdAlike (a, b, [&parameter] (ElementListSink& sink, const CurveValue& curve)
                             { writeCurveEntries (sink, withCurve ({}, parameter, curve)); });
    }

    // Two states compared: which areas the two share (the same without a look inside), and how many entries were compared by
    // what they hold, counted as the comparison ends (countElementsCompared()).
    struct Pair
    {
        Pair (const SongState& a, const SongState& b, const PluginValues& v)
            : before (a),
              after (b),
              values (v),
              sameSwitches (a.trackSwitches.isSameAs (b.trackSwitches)),
              sameClips (a.clips.isSameAs (b.clips)),
              sameNotes (a.notes.isSameAs (b.notes)),
              sameDevices (a.devices.isSameAs (b.devices)),
              sameStore (a.deviceStore.isSameAs (b.deviceStore)),
              sameModulation (a.modulation.isSameAs (b.modulation)),
              sameSends (a.sends.isSameAs (b.sends))
        {
        }

        ~Pair()
        {
            if (looked == 0)
                return;

            elementsCompared.fetch_add (looked, std::memory_order_relaxed);

            if (juce::MessageManager::existsAndIsCurrentThread())
                elementsComparedOnMessageThread.fetch_add (looked, std::memory_order_relaxed);
        }

        Pair (const Pair&) = delete;
        Pair& operator= (const Pair&) = delete;

        const SongState& before;
        const SongState& after;
        const PluginValues values;
        const bool sameSwitches, sameClips, sameNotes, sameDevices, sameStore, sameModulation, sameSends;
        juce::int64 looked = 0;
    };

    // A channel's value in a state: a track's by its ID, or the master's, where the state has one (its ID).
    const TrackValue* findChannel (const SongState& state, TrackID id, bool master)
    {
        if (master)
            return state.tracks.master.id.isValid() ? &state.tracks.master : nullptr;

        return state.tracks.tracks.find (id.getRaw());
    }

    // A channel's own properties as its element holds them: a track's or the master's own (TracksValue.h), then its switches
    // (TrackSwitchesValue.h: a track's where it holds any, the master's mode always), as whole state writes them.
    Properties writeChannelProperties (const SongState& state, const TrackValue& track, bool master)
    {
        PropertySink sink;
        writeTrackProperties (sink, track);
        const auto key = master ? std::uint64_t (0) : track.id.getRaw();
        const auto& switches = state.trackSwitches;

        if (master || switches.mutes.find (key) != nullptr || switches.solos.find (key) != nullptr || switches.frozen.find (key) != nullptr
            || switches.modes.find (key) != nullptr)
            writeSwitches (sink, switches, key, ! master);

        return sink.get();
    }

    void describeChannelProperties (Pair& pair, const TrackValue& then, const TrackValue& now, bool master, juce::StringArray& what)
    {
        const auto key = master ? std::uint64_t (0) : now.id.getRaw();

        if ((&then == &now || then == now)
            && (pair.sameSwitches || holdSameSwitchesOf (pair.before.trackSwitches, pair.after.trackSwitches, key)))
            return;

        ++pair.looked;
        const auto& type = master ? schema::MASTER : schema::TRACK;

        for (const auto& property : findChangedIn (writeChannelProperties (pair.before, then, master),
                                                   writeChannelProperties (pair.after, now, master), type.getName()))
            what.addIfNotAlreadyThere (getTrackWord (property));
    }

    // An item of a channel's, a container's or a chain's list as the file keys it: whether it is a container (CONTAINER, else
    // DEVICE or CHAIN), and its ID; those in a list that the devices hold, in its order.
    using ListItem = std::pair<bool, DeviceID>;

    std::vector<ListItem> getListItems (const SongDevices& devices, const immer::flex_vector<DeviceID>* list)
    {
        std::vector<ListItem> items;

        if (list != nullptr)
            for (const auto id : *list)
                if (const auto* value = devices.find (id))
                    items.emplace_back (value->form == DeviceValue::Form::container, id);

        return items;
    }

    // What the store holds of a plug-in or a chain in two states, as its element holds it: a plug-in's state left out where
    // the plug-ins that said they changed are given and it isn't one of them, nor one whose knobs moved (PluginValues).
    bool holdSameStoreOf (Pair& pair, DeviceID id, bool plugin)
    {
        ++pair.looked;
        const auto raw = id.getRaw();
        const auto& values = pair.values;

        if (plugin && values.reported != nullptr && values.reported->count (raw) == 0 && ! haveKnobsMoved (raw, values))
        {
            auto withStateThen = pair.after.deviceStore;

            if (const auto* state = pair.before.deviceStore.states.find (raw))
                withStateThen.states = withStateThen.states.set (raw, *state);
            else
                withStateThen.states = withStateThen.states.erase (raw);

            return holdSameEntriesOf (pair.before.deviceStore, withStateThen, id);
        }

        return holdSameEntriesOf (pair.before.deviceStore, pair.after.deviceStore, id);
    }

    // An owner's modulators and macros (a channel's, a container's), as its element holds them: the modulators in their order
    // and the macros in theirs, each kind an order of its own.
    std::pair<std::vector<ModulatorID>, std::vector<ModulatorID>> getModulatorKinds (const SongModulation& modulation,
                                                                                     const ModulatorPlace& owner)
    {
        std::pair<std::vector<ModulatorID>, std::vector<ModulatorID>> kinds;

        if (const auto* list = modulation.findList (owner))
            for (const auto id : *list)
                if (const auto* value = modulation.find (id))
                    (value->isMacro() ? kinds.second : kinds.first).push_back (id);

        return kinds;
    }

    bool holdSameOwned (Pair& pair, const ModulatorPlace& owner)
    {
        if (pair.sameModulation)
            return true;

        const auto& then = pair.before.modulation;
        const auto& now = pair.after.modulation;
        const auto kinds = getModulatorKinds (then, owner);

        if (kinds != getModulatorKinds (now, owner))
            return false;

        for (const auto* ids : { &kinds.first, &kinds.second })
        {
            for (const auto id : *ids)
            {
                const auto* a = then.find (id);
                const auto* b = now.find (id);

                if (a != b && ! a->isSameAs (*b))
                {
                    ++pair.looked;

                    if (! holdAlike (*a, *b, writeModulatorAlone))
                        return false;
                }
            }
        }

        return true;
    }

    bool holdSameItem (Pair&, DeviceID);

    // The items of two lists (a container's chains, a chain's devices), none for none: the same in the same order, each the same.
    bool holdSameItemsOf (Pair& pair, const immer::flex_vector<DeviceID>* a, const immer::flex_vector<DeviceID>* b)
    {
        const auto shared = a == b || (a != nullptr && b != nullptr && a->identity() == b->identity());

        if (! shared && getListItems (pair.before.devices, a) != getListItems (pair.after.devices, b))
            return false;

        if (a != nullptr)
            for (const auto id : *a)
                if (pair.before.devices.find (id) != nullptr && ! holdSameItem (pair, id))
                    return false;

        return true;
    }

    // A device, a container or a chain in two states, as its element holds it whole: its own value, what the store holds of
    // it, a container's chains and macros, a chain's devices.
    bool holdSameItem (Pair& pair, DeviceID id)
    {
        if (pair.sameDevices && pair.sameStore && pair.sameModulation)
            return true;

        const auto& then = pair.before.devices;
        const auto& now = pair.after.devices;
        const auto* a = then.find (id);
        const auto* b = now.find (id);

        if (a == nullptr || b == nullptr)
            return a == b;

        if (a != b && ! a->isSameAs (*b))
        {
            ++pair.looked;

            if (! holdAlike (*a, *b, writeDeviceAlone))
                return false;
        }

        using Form = DeviceValue::Form;

        if ((a->form == Form::plugin || a->form == Form::chain) && ! pair.sameStore
            && ! holdSameStoreOf (pair, id, a->form == Form::plugin))
            return false;

        if (a->form == Form::container)
            return holdSameItemsOf (pair, then.chains.find (id.getRaw()), now.chains.find (id.getRaw()))
                   && holdSameOwned (pair, { .track = a->place.track, .onMaster = a->place.onMaster, .container = id });

        if (a->form == Form::chain)
            return holdSameItemsOf (pair, then.chainDevices.find (id.getRaw()), now.chainDevices.find (id.getRaw()));

        return true;
    }

    // The knobs that moved of a device in a state (describeMovedIn() of its element): a plug-in's; a container's, those of the
    // plug-ins in its chains, each after its plug-in's name.
    juce::String describeMovedIn (const SongState& state, DeviceID id, const PluginValues& values)
    {
        if (values.before == nullptr || values.after == nullptr)
            return {};

        const auto& devices = state.devices;

        if (const auto* device = devices.find (id); device == nullptr || device->form != DeviceValue::Form::container)
            return describeMovedParameters (id.getRaw(), values);

        juce::StringArray moved;

        if (const auto* chains = devices.chains.find (id.getRaw()))
        {
            for (const auto chain : *chains)
            {
                const auto* inside = devices.find (chain) != nullptr ? devices.chainDevices.find (chain.getRaw()) : nullptr;

                if (inside == nullptr)
                    continue;

                for (const auto item : *inside)
                {
                    const auto* value = devices.find (item);

                    if (value == nullptr)
                        continue;

                    if (const auto knobs = describeMovedIn (state, item, values); knobs.isNotEmpty())
                        moved.add (value->form == DeviceValue::Form::container
                                       ? knobs
                                       : juce::String (words::device::moved (getDeviceName (*value), knobs)));
                }
            }
        }

        return moved.joinIntoString ("; ");
    }

    // A plug-in's version as the store holds it, empty for none and for what isn't a plug-in.
    juce::String getPluginVersion (const SongState& state, const DeviceValue& device)
    {
        if (device.form != DeviceValue::Form::plugin)
            return {};

        const auto* version = state.deviceStore.versions.find (device.id.getRaw());
        return version != nullptr ? *version : juce::String();
    }

    // A channel's devices and containers, by their names, in their order: added, taken away or changed (a plug-in's moved
    // knobs named, and an update of it), and their order.
    void describeChannelDevices (Pair& pair, const DevicePlace& channel, juce::StringArray& what)
    {
        const auto& values = pair.values;

        if (pair.sameDevices && pair.sameStore && pair.sameModulation && (values.before == nullptr || values.after == nullptr))
            return;

        const auto& then = pair.before.devices;
        const auto& now = pair.after.devices;
        const auto itemsThen = getListItems (then, then.findList (channel));
        const auto itemsNow = getListItems (now, now.findList (channel));
        const auto isIn = [] (const std::vector<ListItem>& items, const ListItem& item)
        { return std::find (items.begin(), items.end(), item) != items.end(); };

        for (const auto& item : itemsNow)
        {
            const auto& device = *now.find (item.second);

            if (! isIn (itemsThen, item))
            {
                what.add ("+ " + getDeviceName (device));
                continue;
            }

            const auto moved = describeMovedIn (pair.after, item.second, values);

            if (moved.isEmpty() && holdSameItem (pair, item.second))
                continue;

            // An update of the plug-in that made its state, then the knobs that moved.
            const auto versionThen = getPluginVersion (pair.before, *then.find (item.second));
            const auto versionNow = getPluginVersion (pair.after, device);
            const auto name = getDeviceName (device);

            if (versionThen.isNotEmpty() && versionNow.isNotEmpty() && versionThen != versionNow)
                what.add (moved.isEmpty() ? juce::String (words::device::updated (name, versionThen, versionNow))
                                          : juce::String (words::device::updatedAndMoved (name, versionThen, versionNow, moved)));
            else
                what.add (moved.isEmpty() ? name : juce::String (words::device::moved (name, moved)));
        }

        for (const auto& item : itemsThen)
            if (! isIn (itemsNow, item))
                what.add ("- " + getDeviceName (*then.find (item.second)));

        if (! itemsThen.empty() && ! itemsNow.empty() && itemsThen.size() == itemsNow.size() && itemsThen != itemsNow)
            what.add (words::deviceOrder);
    }

    // A track's sends, in their order, each the same.
    std::vector<DeviceID> getSendIDs (const SongSends& sends, TrackID track)
    {
        std::vector<DeviceID> ids;

        if (const auto* list = sends.tracks.find (track.getRaw()))
            for (const auto id : *list)
                if (sends.find (id) != nullptr)
                    ids.push_back (id);

        return ids;
    }

    bool holdSameSends (Pair& pair, TrackID track)
    {
        if (pair.sameSends)
            return true;

        const auto ids = getSendIDs (pair.before.sends, track);

        if (ids != getSendIDs (pair.after.sends, track))
            return false;

        for (const auto id : ids)
        {
            const auto* a = pair.before.sends.find (id);
            const auto* b = pair.after.sends.find (id);

            if (a != b)
            {
                ++pair.looked;

                if (! holdAlike (*a, *b, writeSendAlone))
                    return false;
            }
        }

        return true;
    }

    // A clip's notes and controllers' values in a state, none for a clip without (an audio clip's).
    const ClipNotes& getNotesOf (const SongState& state, ClipID clip)
    {
        static const ClipNotes none;
        const auto* notes = state.notes.find (clip);
        return notes != nullptr ? *notes : none;
    }

    // How many notes of a clip were added, taken away or changed, by their IDs.
    int countNoteChanges (Pair& pair, ClipID clip)
    {
        const auto& then = getNotesOf (pair.before, clip);
        const auto& now = getNotesOf (pair.after, clip);

        if (&then == &now || then.notes.identity() == now.notes.identity())
            return 0;

        int changed = 0;

        for (const auto& note : now.notes)
        {
            ++pair.looked;

            if (const auto* was = then.find (note.id); was == nullptr || ! holdAlike (*was, note, writeNote))
                ++changed;
        }

        for (const auto& note : then.notes)
            if (now.find (note.id) == nullptr)
                ++changed;

        return changed;
    }

    // A track's clips: how many were added, taken away and changed (their own properties), how many of their notes changed
    // (an alias group's counted once) and whether their controllers' values or warp markers did.
    void describeChannelClips (Pair& pair, TrackID track, juce::StringArray& what)
    {
        if (pair.sameClips && pair.sameNotes)
            return;

        const auto& then = pair.before.clips;
        const auto& now = pair.after.clips;
        const auto isOnTrack = [track] (const ClipValue* clip) { return clip != nullptr && clip->track == track; };
        int added = 0, removed = 0, changedClips = 0, notes = 0;
        auto controls = false;
        std::vector<ClipID> inBoth;

        if (const auto* list = now.tracks.find (track.getRaw()))
        {
            for (const auto id : *list)
            {
                const auto* clip = now.find (id);

                if (clip == nullptr)
                    continue;

                const auto* was = then.find (id);

                if (! isOnTrack (was))
                    ++added;
                else if (was != clip || pair.before.notes.find (id) != pair.after.notes.find (id))
                    inBoth.push_back (id);
            }
        }

        if (const auto* list = then.tracks.find (track.getRaw()))
            for (const auto id : *list)
                if (then.find (id) != nullptr && ! isOnTrack (now.find (id)))
                    ++removed;

        // In the order the file's keys sort them in ("12" before "9"), as one clip of an alias group counts the group's notes.
        std::sort (inBoth.begin(), inBoth.end(),
                   [] (ClipID x, ClipID y) { return std::to_string (x.getRaw()) < std::to_string (y.getRaw()); });
        std::set<std::uint64_t> notesCounted;

        for (const auto id : inBoth)
        {
            ++pair.looked;
            const auto& clipThen = *then.find (id);
            const auto& clipNow = *now.find (id);
            const auto& notesThen = getNotesOf (pair.before, id);
            const auto& notesNow = getNotesOf (pair.after, id);
            const auto noteChanges = countNoteChanges (pair, id);
            const auto& warpsThen = clipThen.sound.warps;
            const auto& warpsNow = clipNow.sound.warps;
            const auto warpsDiffer = [&clipThen, &warpsThen, &warpsNow]
            {
                if (warpsThen.identity() == warpsNow.identity() || warpsThen == warpsNow)
                    return false;

                auto withWarpsNow = clipThen;
                withWarpsNow.sound.warps = warpsNow;
                return ! writeTheSame (clipThen, withWarpsNow, writeClipAlone);
            };
            const auto controlsDiffer = warpsDiffer()
                                        || ! (notesThen.controls.identity() == notesNow.controls.identity()
                                              || holdAlike (notesThen.controls, notesNow.controls, writeControls));

            // Its own properties: its value but its track (which the file holds it in) and its warp markers (elements of its own).
            auto alike = clipNow;
            alike.track = clipThen.track;
            alike.sound.warps = warpsThen;
            const auto propertiesDiffer = ! holdAlike (clipThen, alike, writeClipAlone);

            if (noteChanges == 0 && ! controlsDiffer && ! propertiesDiffer)
                continue;

            if (propertiesDiffer)
                ++changedClips;

            if (clipNow.link == 0 || notesCounted.insert (clipNow.link).second)
                notes += noteChanges;

            controls = controls || controlsDiffer;
        }

        if (added > 0)
            what.add (words::clipsAdded (added));

        if (removed > 0)
            what.add (words::clipsRemoved (removed));

        if (changedClips > 0)
            what.add (words::clipsChanged (changedClips));

        if (notes > 0)
            what.add (words::noteCount (notes));

        if (controls)
            what.add (words::controllerEvents);
    }

    // A track's line or the master's, unnamed: added, removed, or what changed of it (its own properties, its devices, its
    // sends, its modulation, its clips), as findTrackChange() finds it of its elements.
    SongChange compareChannel (Pair& pair, TrackID id, bool master)
    {
        SongChange change;
        change.where = master ? SongChange::Where::master : SongChange::Where::track;
        const auto* then = findChannel (pair.before, id, master);
        const auto* now = findChannel (pair.after, id, master);
        change.trackID = now != nullptr ? now->id.getRaw() : then != nullptr ? then->id.getRaw() : id.getRaw();

        if (then == nullptr && now == nullptr)
            return change;

        if (then == nullptr || now == nullptr)
        {
            change.kind = then != nullptr ? SongChange::Kind::removed : SongChange::Kind::added;
            return change;
        }

        auto& what = change.what;
        describeChannelProperties (pair, *then, *now, master, what);
        describeChannelDevices (pair, makeChannelPlace (id, master), what);

        if (! master && ! holdSameSends (pair, id))
            what.add (words::sends);

        if (! holdSameOwned (pair, { .track = master ? TrackID() : id, .onMaster = master }))
            what.add (words::modulation);

        if (! master)
            describeChannelClips (pair, id, what);

        return change;
    }

    // The IDs of a list's items and of what is in them (a container's chains and macros, a chain's devices).
    void addModulatorIDs (const SongState& state, const ModulatorPlace& owner, std::set<std::uint64_t>& ids)
    {
        if (const auto* list = state.modulation.findList (owner))
            for (const auto id : *list)
                if (state.modulation.find (id) != nullptr)
                    ids.insert (id.getRaw());
    }

    void addItemIDs (const SongState& state, const immer::flex_vector<DeviceID>* list, std::set<std::uint64_t>& ids)
    {
        if (list == nullptr)
            return;

        for (const auto id : *list)
        {
            const auto* value = state.devices.find (id);

            if (value == nullptr)
                continue;

            ids.insert (id.getRaw());

            if (value->form == DeviceValue::Form::container)
            {
                addItemIDs (state, state.devices.chains.find (id.getRaw()), ids);
                addModulatorIDs (state, { .track = value->place.track, .onMaster = value->place.onMaster, .container = id }, ids);
            }
            else if (value->form == DeviceValue::Form::chain)
            {
                addItemIDs (state, state.devices.chainDevices.find (id.getRaw()), ids);
            }
        }
    }

    std::set<std::uint64_t> getChannelAutomatableIDs (const SongState& state, const TrackValue& track, bool master)
    {
        std::set<std::uint64_t> ids;

        for (const auto device : { track.fader, track.vca })
            if (device.isValid())
                ids.insert (device.getRaw());

        addItemIDs (state, state.devices.findList (makeChannelPlace (track.id, master)), ids);
        addModulatorIDs (state, { .track = master ? TrackID() : track.id, .onMaster = master }, ids);

        if (! master)
            for (const auto id : getSendIDs (state.sends, track.id))
                ids.insert (id.getRaw());

        return ids;
    }

    // Entries of a list by a key (a beat's, an ID, a controller), the first of each key, as the file keys their elements; and
    // those after it of a key already taken, in their order (Schema.h: getElementKey()). Two lists hold the same where both
    // hold the same entry under each key (equal, or writing the same element: write (sink, entry) writes one alone), and, where
    // repeats count, the same repeats in the same order.
    template <typename Entry, typename KeyOf, typename Write>
    bool holdSameKeyed (Pair& pair, const immer::flex_vector<Entry>& a, const immer::flex_vector<Entry>& b, KeyOf keyOf, Write write,
                        bool repeatsCount)
    {
        if (a.identity() == b.identity())
            return true;

        using Key = std::decay_t<decltype (keyOf (std::declval<const Entry&>()))>;

        struct Keyed
        {
            std::map<Key, const Entry*> first;
            std::vector<const Entry*> repeats;
        };

        const auto key = [&pair, &keyOf] (const immer::flex_vector<Entry>& list)
        {
            Keyed keyed;

            for (const auto& entry : list)
            {
                ++pair.looked;

                if (! keyed.first.emplace (keyOf (entry), &entry).second)
                    keyed.repeats.push_back (&entry);
            }

            return keyed;
        };

        const auto then = key (a), now = key (b);

        if (then.first.size() != now.first.size())
            return false;

        for (const auto& [entryKey, entry] : then.first)
            if (const auto found = now.first.find (entryKey); found == now.first.end() || ! holdAlike (*entry, *found->second, write))
                return false;

        return ! repeatsCount
               || std::equal (then.repeats.begin(), then.repeats.end(), now.repeats.begin(), now.repeats.end(),
                              [&write] (const Entry* x, const Entry* y) { return holdAlike (*x, *y, write); });
    }

    // The song's own properties as its root holds them (SongOwnValue.h), without its count of IDs, which is no change.
    Properties writeOwnProperties (const SongState& state)
    {
        PropertySink sink;
        writeSongOwnProperties (sink, state.songOwn, state.songStanding, state.songOutside);
        return sink.get();
    }

    // Each track in the song's order (each folder before the tracks in it) with its folder (0 for the top), as the file nests
    // its elements.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> getNesting (const SongTracks& tracks)
    {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> nesting;

        const auto add = [&tracks, &nesting] (const auto& self, TrackID folder) -> void
        {
            if (const auto* list = tracks.findList (folder))
            {
                for (const auto id : *list)
                {
                    if (tracks.tracks.find (id.getRaw()) == nullptr)
                        continue;

                    nesting.emplace_back (folder.getRaw(), id.getRaw());
                    self (self, id);
                }
            }
        };

        add (add, TrackID());
        return nesting;
    }

    SongChange describeSong (Pair& pair)
    {
        SongChange change;
        change.name = ::phazite::text::model::versions::names::song;
        auto& what = change.what;
        const auto& then = pair.before;
        const auto& now = pair.after;

        // Its own properties that Phazite knows (SongOwnValue.h: isKnownRootProperty()).
        if (! (then.songOwn == now.songOwn && then.songStanding == now.songStanding && then.songOutside == now.songOutside))
        {
            ++pair.looked;

            for (const auto& property : findChangedIn (writeOwnProperties (then), writeOwnProperties (now), schema::PHAZITE.getName()))
                if (isKnownRootProperty (property))
                    what.addIfNotAlreadyThere (getSongWord (property));
        }

        // The tempo map's tempos and time signatures, each by its beat's key, the first of a key alone.
        const auto byBeat = [] (const auto& entry) { return schema::getBeatKey (entry.beat.inBeats()); };

        if (! then.tempoMap.isSameAs (now.tempoMap))
        {
            const auto writeTempo = [] (ElementListSink& sink, const TempoEntry& tempo)
            {
                TempoMapValue alone;
                alone.tempos = alone.tempos.push_back (tempo);
                writeTempoMapEntries (sink, alone);
            };
            const auto writeSignature = [] (ElementListSink& sink, const SignatureEntry& signature)
            {
                TempoMapValue alone;
                alone.signatures = alone.signatures.push_back (signature);
                writeTempoMapEntries (sink, alone);
            };

            if (! holdSameKeyed (pair, then.tempoMap.tempos, now.tempoMap.tempos, byBeat, writeTempo, false))
                what.add (words::tempo);

            if (! holdSameKeyed (pair, then.tempoMap.signatures, now.tempoMap.signatures, byBeat, writeSignature, false))
                what.add (words::timeSignature);
        }

        // The sections by their IDs, the chord lane's chords and keys by their starts' keys, the MIDI links by their
        // controllers: none is none, whether the song holds their place or not.
        const auto writeSection = [] (ElementListSink& sink, const SectionValue& section)
        {
            SectionsValue alone;
            alone.sections = alone.sections.push_back (section);
            writeSectionEntries (sink, alone);
        };

        if (! holdSameKeyed (
                pair, then.sections.sections, now.sections.sections, [] (const SectionValue& section) { return section.id.getRaw(); },
                writeSection, true))
            what.add (words::sections);

        const auto byStart = [] (const auto& entry) { return schema::getBeatKey (entry.start.inBeats()); };
        const auto writeChord = [] (ElementListSink& sink, const ChordEntry& chord)
        {
            ChordLaneValue alone;
            alone.chords = alone.chords.push_back (chord);
            writeChordLaneEntries (sink, alone);
        };
        const auto writeKey = [] (ElementListSink& sink, const KeyEntry& keyChange)
        {
            ChordLaneValue alone;
            alone.keys = alone.keys.push_back (keyChange);
            writeChordLaneEntries (sink, alone);
        };

        if (! holdSameKeyed (pair, then.chordLane.chords, now.chordLane.chords, byStart, writeChord, true)
            || ! holdSameKeyed (pair, then.chordLane.keys, now.chordLane.keys, byStart, writeKey, true))
            what.add (words::chords);

        const auto writeLink = [] (ElementListSink& sink, const MidiLinkEntry& link)
        {
            MidiLinksValue alone;
            alone.links = alone.links.push_back (link);
            writeMidiLinkEntries (sink, alone);
        };

        if (! holdSameKeyed (
                pair, then.midiLinks.links, now.midiLinks.links,
                [] (const MidiLinkEntry& link) { return std::pair (link.channel, link.number); }, writeLink, true))
            what.add (words::midiLinks);

        // The order of the tracks both have: each one's folder and place, top to bottom.
        if (then.tracks.lists.identity() != now.tracks.lists.identity() || then.tracks.tracks.identity() != now.tracks.tracks.identity())
        {
            auto orderThen = getNesting (then.tracks);
            auto orderNow = getNesting (now.tracks);
            std::set<std::uint64_t> inThen, inNow;

            for (const auto& entry : orderThen)
                inThen.insert (entry.second);

            for (const auto& entry : orderNow)
                inNow.insert (entry.second);

            std::erase_if (orderThen, [&inNow] (const auto& entry) { return inNow.count (entry.second) == 0; });
            std::erase_if (orderNow, [&inThen] (const auto& entry) { return inThen.count (entry.second) == 0; });

            if (orderThen != orderNow)
                what.add (words::trackOrder);
        }

        return change;
    }

    const PluginValues noPluginValues;
} // namespace

const std::shared_ptr<const SongState>& getSongOfNothing()
{
    static const auto nothing = std::make_shared<const SongState> (readElementTree (ElementTree (schema::PHAZITE)));
    return nothing;
}

const std::shared_ptr<const SongState>& getNoSong()
{
    static const auto none = std::make_shared<const SongState>();
    return none;
}

std::vector<SongChange> findChanges (const SongState& before, const SongState& after, const PluginValues& values)
{
    std::vector<SongChange> changes;
    const auto automated = findAutomatedDevicesChanged (before, after);
    Pair pair (before, after, values);

    // A changed line names its automation where a curve of what its channel holds (then or now) changed.
    const auto touchesAutomation = [&automated, &before, &after] (TrackID id, bool master)
    {
        if (automated.empty())
            return false;

        for (const auto* state : { &before, &after })
            if (const auto* track = findChannel (*state, id, master))
                for (const auto device : getChannelAutomatableIDs (*state, *track, master))
                    if (automated.count (device) > 0)
                        return true;

        return false;
    };

    const auto add = [&changes, &touchesAutomation] (SongChange change, TrackID id, bool master)
    {
        if (change.kind == SongChange::Kind::changed && touchesAutomation (id, master))
            nameAutomation (change);

        if (change.kind != SongChange::Kind::changed || ! change.what.isEmpty())
            changes.push_back (std::move (change));
    };

    // Its tracks in the song's order, then those it hasn't any more, the master (where both have one), then the song's own.
    const auto orderThen = makeTrackOrder (before.tracks), orderNow = makeTrackOrder (after.tracks);
    const auto namesThen = makeTrackNames (before.tracks, before.devices), namesNow = makeTrackNames (after.tracks, after.devices);

    for (const auto id : orderNow.order)
    {
        if (after.tracks.tracks.find (id.getRaw()) == nullptr)
            continue;

        auto change = compareChannel (pair, id, false);
        change.name = getTrackNameIn (after.tracks, orderNow, namesNow, id);
        add (std::move (change), id, false);
    }

    for (const auto id : orderThen.order)
    {
        if (before.tracks.tracks.find (id.getRaw()) == nullptr || after.tracks.tracks.find (id.getRaw()) != nullptr)
            continue;

        auto change = compareChannel (pair, id, false);
        change.name = getTrackNameIn (before.tracks, orderThen, namesThen, id);
        add (std::move (change), id, false);
    }

    if (before.tracks.master.id.isValid() && after.tracks.master.id.isValid())
    {
        auto change = compareChannel (pair, {}, true);
        change.name = trackNames::master;
        add (std::move (change), {}, true);
    }

    if (auto song = describeSong (pair); ! song.what.isEmpty())
        changes.push_back (std::move (song));

    return changes;
}

SongChange findTrackChange (const SongState& before, const SongState& after, TrackID id, const PluginValues& values)
{
    Pair pair (before, after, values);
    return compareChannel (pair, id, false);
}

SongChange findMasterChange (const SongState& before, const SongState& after, const PluginValues& values)
{
    if (! before.tracks.master.id.isValid() || ! after.tracks.master.id.isValid())
    {
        SongChange none;
        none.where = SongChange::Where::master;
        return none;
    }

    Pair pair (before, after, values);
    return compareChannel (pair, {}, true);
}

SongChange findSongChange (const SongState& before, const SongState& after)
{
    Pair pair (before, after, noPluginValues);
    return describeSong (pair);
}

std::set<std::uint64_t> findAutomatedDevicesChanged (const SongState& before, const SongState& after)
{
    std::set<std::uint64_t> devices;

    for (const auto& parameter : findCurvesChanged (before, after))
        devices.insert (parameter.device.getRaw());

    return devices;
}

std::vector<ParameterRef> findCurvesChanged (const SongState& before, const SongState& after)
{
    std::vector<ParameterRef> changed;

    if (before.curves.curves.identity() == after.curves.curves.identity())
        return changed;

    Pair pair (before, after, noPluginValues);

    for (const auto& change : findMapChanges (before.curves.curves, after.curves.curves))
    {
        ++pair.looked;

        if (! change.before.has_value() || ! change.after.has_value() || ! holdAlikeCurves (change.key, *change.before, *change.after))
            changed.push_back (change.key);
    }

    return changed;
}

bool holdSameCurveAsWritten (const SongState& before, const SongState& after, const ParameterRef& parameter)
{
    const auto* then = before.curves.find (parameter);
    const auto* now = after.curves.find (parameter);
    return then == nullptr || now == nullptr ? then == now : holdAlikeCurves (parameter, *then, *now);
}

std::set<std::uint64_t> getAutomatableIDs (const SongState& state, TrackID id)
{
    const auto* track = state.tracks.tracks.find (id.getRaw());
    return track != nullptr ? getChannelAutomatableIDs (state, *track, false) : std::set<std::uint64_t>();
}

std::set<std::uint64_t> getMasterAutomatableIDs (const SongState& state)
{
    return state.tracks.master.id.isValid() ? getChannelAutomatableIDs (state, state.tracks.master, true) : std::set<std::uint64_t>();
}

juce::String getTrackNameIn (const SongTracks& tracks, const TrackOrder& order, const TrackNames& names, TrackID id)
{
    const auto* track = tracks.tracks.find (id.getRaw());

    if (track == nullptr)
        return id.isValid() && id == tracks.master.id ? juce::String (trackNames::master) : juce::String();

    if (const auto name = track->getOwnName(); name.isNotEmpty())
        return name;

    if (track->isFolder())
        return trackNames::folder;

    const auto* name = names.find (id);
    return name != nullptr ? *name : juce::String (trackNames::trackNumbered (order.getPlace (id).number));
}
} // namespace phazite
