// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SongDiff.h"
#include "model/base/Numbers.h"
#include "model/base/internal/ChordLaneValue.h"
#include "model/base/internal/ClipNotesValue.h"
#include "model/base/internal/ClipsValue.h"
#include "model/base/internal/CurveValues.h"
#include "model/base/internal/DevicesArea.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ElementSink.h"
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

#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <type_traits>
#include <utility>

namespace phazite
{
namespace
{
    // While findTrackChange() works out a line of the Changes list with PluginValues::reported: the properties left out, a
    // plug-in's state where the plug-in didn't say it changed and no knob of it moved. Each thread's own, set for the call.
    using PropertyRule = std::function<bool (const juce::ValueTree&, const juce::Identifier&)>;
    thread_local const PropertyRule* leftOut = nullptr;

    bool isLeftOut (const juce::ValueTree& element, const juce::Identifier& property)
    {
        return schema::isUncountedProperty (element, property) || (leftOut != nullptr && (*leftOut) (element, property));
    }

    // The counted properties that two elements don't hold the same of.
    juce::Array<juce::Identifier> findChangedProperties (const juce::ValueTree& a, const juce::ValueTree& b)
    {
        juce::Array<juce::Identifier> changed;

        for (int i = 0; i < a.getNumProperties(); ++i)
        {
            const auto name = a.getPropertyName (i);

            if (isLeftOut (a, name))
                continue;

            if (const auto* other = b.getPropertyPointer (name); other == nullptr || ! isSameValue (a[name], *other))
                changed.add (name);
        }

        for (int i = 0; i < b.getNumProperties(); ++i)
            if (const auto name = b.getPropertyName (i); ! isLeftOut (b, name) && ! a.hasProperty (name))
                changed.add (name);

        return changed;
    }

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

    // An element's counted children: those with keys by their types and keys, the keys of those in an order in that order,
    // and the others, by their types, in their order.
    struct Children
    {
        std::map<juce::String, juce::ValueTree> keyed;
        std::map<juce::String, juce::StringArray> orders;
        std::map<juce::String, std::vector<juce::ValueTree>> unkeyed;
    };

    std::atomic<juce::int64> elementsCompared { 0 }, elementsComparedOnMessageThread { 0 };

    Children getChildren (const juce::ValueTree& element)
    {
        Children children;
        elementsCompared.fetch_add (element.getNumChildren(), std::memory_order_relaxed);

        if (juce::MessageManager::existsAndIsCurrentThread())
            elementsComparedOnMessageThread.fetch_add (element.getNumChildren(), std::memory_order_relaxed);

        for (const auto& child : element)
        {
            if (schema::isUncountedElement (element, child))
                continue;

            const auto type = child.getType().toString();
            const auto key = schema::getElementKey (child);
            const auto name = type + ":" + key;

            if (key.isEmpty() || children.keyed.count (name) > 0)
            {
                children.unkeyed[type].push_back (child);
                continue;
            }

            children.keyed.emplace (name, child);

            if (const auto group = schema::getOrderGroup (child); group.isNotEmpty())
                children.orders[group].add (name);
        }

        return children;
    }

    bool holdTheSameChildren (const Children& a, const Children& b)
    {
        if (a.keyed.size() != b.keyed.size() || a.unkeyed.size() != b.unkeyed.size() || a.orders != b.orders)
            return false;

        for (const auto& [name, child] : a.keyed)
            if (const auto found = b.keyed.find (name); found == b.keyed.end() || ! holdTheSame (child, found->second))
                return false;

        for (const auto& [type, list] : a.unkeyed)
        {
            const auto found = b.unkeyed.find (type);

            if (found == b.unkeyed.end() || found->second.size() != list.size())
                return false;

            for (size_t i = 0; i < list.size(); ++i)
                if (! holdTheSame (list[i], found->second[i]))
                    return false;
        }

        return true;
    }

    // Whether two elements of the song's, either of which it may not have, hold the same: one it doesn't have holds
    // nothing.
    bool holdTheSameOrNothing (const juce::ValueTree& a, const juce::ValueTree& b)
    {
        if (a.isValid() && b.isValid())
            return holdTheSame (a, b);

        const auto& other = a.isValid() ? a : b;
        return ! other.isValid()
               || (findChangedProperties (other, juce::ValueTree (other.getType())).isEmpty() && getChildren (other).keyed.empty()
                   && getChildren (other).unkeyed.empty());
    }

    bool hasTypeOf (const juce::String& name, std::initializer_list<const schema::Element*> types)
    {
        for (const auto* type : types)
            if (name.startsWith (type->toString() + ":"))
                return true;

        return false;
    }

    juce::String count (int number, const char* one, const char* many)
    {
        return juce::String (number) + " " + (number == 1 ? one : many);
    }

    // The word for a track's (or the master's) own property that changed, and for one of the song's own (one Phazite knows:
    // SongOwnValue.h, isKnownRootProperty()).
    const char* getTrackWord (const juce::Identifier& property)
    {
        return property == schema::trackName                                                                         ? "name"
               : property == schema::trackColour                                                                     ? "color"
               : property == schema::trackMute                                                                       ? "mute"
               : property == schema::trackSolo                                                                       ? "solo"
               : property == schema::channelVolume                                                                   ? "volume"
               : property == schema::channelPan                                                                      ? "pan"
               : property == schema::trackAutomationMode                                                             ? "automation mode"
               : property == schema::keyRoot || property == schema::keyScale                                         ? "key"
               : property == schema::trackInput || property == schema::trackMonitoring                               ? "input"
               : property == schema::trackFrozen                                                                     ? "freeze"
               : property == schema::trackPadDevice || property == schema::trackPad                                  ? "pad"
               : property == schema::trackOutput                                                                     ? "output"
               : property == schema::folderBus || property == schema::channelFader || property == schema::channelVCA ? "bus"
                                                                                                                     : "settings";
    }

    const char* getSongWord (const juce::Identifier& property)
    {
        return property == schema::outline                  ? "song outline"
               : property == schema::patternsKeepTheirSpeed ? "pattern speed"
               : property == schema::idNumbering            ? "items numbered anew"
                                                            : "settings";
    }

    // The words for a track's (or the master's) own properties that changed.
    void describeTrackProperties (const juce::ValueTree& before, const juce::ValueTree& after, juce::StringArray& what)
    {
        for (const auto& property : findChangedProperties (before, after))
            what.addIfNotAlreadyThere (getTrackWord (property));
    }

    // How many notes of a clip were added, taken away or changed.
    int countNoteChanges (const Children& before, const Children& after)
    {
        int changed = 0;

        for (const auto& [name, note] : after.keyed)
            if (name.startsWith (schema::NOTE.toString() + ":"))
                if (const auto found = before.keyed.find (name); found == before.keyed.end() || ! holdTheSame (found->second, note))
                    ++changed;

        for (const auto& [name, note] : before.keyed)
            if (name.startsWith (schema::NOTE.toString() + ":") && after.keyed.count (name) == 0)
                ++changed;

        return changed;
    }

    void describeClips (const Children& before, const Children& after, juce::StringArray& what)
    {
        int added = 0, removed = 0, changedClips = 0, notes = 0;
        bool controls = false;
        std::set<juce::String> notesCounted; // alias groups, whose clips hold the same notes, counted once

        for (const auto& [name, clip] : after.keyed)
        {
            if (! name.startsWith (schema::CLIP.toString() + ":"))
                continue;

            const auto found = before.keyed.find (name);

            if (found == before.keyed.end())
            {
                ++added;
                continue;
            }

            if (holdTheSame (found->second, clip))
                continue;

            if (! findChangedProperties (found->second, clip).isEmpty())
                ++changedClips;

            const auto clipBefore = getChildren (found->second), clipAfter = getChildren (clip);

            if (const auto link = clip[schema::clipLink].toString(); link.isEmpty() || notesCounted.insert (link).second)
                notes += countNoteChanges (clipBefore, clipAfter);

            controls = controls || ! holdTheSameChildren ({ {}, {}, clipBefore.unkeyed }, { {}, {}, clipAfter.unkeyed });
        }

        for (const auto& [name, clip] : before.keyed)
            if (name.startsWith (schema::CLIP.toString() + ":") && after.keyed.count (name) == 0)
                ++removed;

        if (added > 0)
            what.add (count (added, "clip added", "clips added"));

        if (removed > 0)
            what.add (count (removed, "clip removed", "clips removed"));

        if (changedClips > 0)
            what.add (count (changedClips, "clip changed", "clips changed"));

        if (notes > 0)
            what.add (count (notes, "note", "notes"));

        if (controls)
            what.add ("controller events");
    }

    juce::String describeValue (float value)
    {
        return juce::String (roundToNearestInt (value * 100.0f)) + "%"; // a plug-in's value, which may be no number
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
                moved.add (parameter.name + " " + describeValue (found->second) + juce::String::fromUTF8 (" \xe2\x86\x92 ")
                           + describeValue (parameter.value));

        if (moved.size() <= 1)
            return moved.joinIntoString ({});

        return moved[0] + " and " + juce::String (moved.size() - 1) + " more";
    }

    // The same of a device in a track's chain: a plug-in's own; a container's, those of the plug-ins in its chains (and in
    // the containers in them), each after its plug-in's name ("Test Effect: Gain 40% → 55%"), as a knob turned in the window
    // of one in a container moves no part of the song until its state is stored (a save), and is a change all the same.
    juce::String describeMovedIn (const juce::ValueTree& device, const PluginValues& values)
    {
        if (! device.hasType (schema::CONTAINER))
            return describeMovedParameters (readID (device[schema::deviceID]), values);

        juce::StringArray moved;

        for (const auto& chain : device)
        {
            if (! chain.hasType (schema::CHAIN))
                continue;

            for (const auto& inside : chain)
            {
                if (const auto knobs = describeMovedIn (inside, values); knobs.isNotEmpty())
                    moved.add (inside.hasType (schema::CONTAINER) ? knobs : getDeviceName (inside) + ": " + knobs);
            }
        }

        return moved.joinIntoString ("; ");
    }

    void describeTrackChildren (const juce::ValueTree& before, const juce::ValueTree& after, const PluginValues& values,
                                juce::StringArray& what)
    {
        const auto a = getChildren (before), b = getChildren (after);
        const auto chainBefore = a.orders.find ("chain"), chainAfter = b.orders.find ("chain");

        // Its devices, by their names, in their order: added, taken away or changed (a plug-in's moved knobs named), and
        // their order.
        if (chainAfter != b.orders.end())
        {
            for (const auto& name : chainAfter->second)
            {
                const auto& device = b.keyed.at (name);

                if (const auto found = a.keyed.find (name); found == a.keyed.end())
                {
                    what.add ("+ " + getDeviceName (device));
                }
                else if (const auto moved = describeMovedIn (device, values); moved.isNotEmpty() || ! holdTheSame (found->second, device))
                {
                    // An update of the plug-in that made its state, then the knobs that moved.
                    juce::StringArray details;
                    const auto versionThen = found->second[schema::pluginVersion].toString();
                    const auto versionNow = device[schema::pluginVersion].toString();

                    if (versionThen.isNotEmpty() && versionNow.isNotEmpty() && versionThen != versionNow)
                        details.add ("updated " + versionThen + juce::String::fromUTF8 (" \xe2\x86\x92 ") + versionNow);

                    if (moved.isNotEmpty())
                        details.add (moved);

                    what.add (getDeviceName (device) + (details.isEmpty() ? juce::String() : ": " + details.joinIntoString ("; ")));
                }
            }
        }

        if (chainBefore != a.orders.end())
            for (const auto& name : chainBefore->second)
                if (b.keyed.count (name) == 0)
                    what.add ("- " + getDeviceName (a.keyed.at (name)));

        if (chainBefore != a.orders.end() && chainAfter != b.orders.end() && chainBefore->second.size() == chainAfter->second.size()
            && chainBefore->second != chainAfter->second)
            what.add ("device order");

        // Its sends, and its modulators and macros, each as a whole.
        const auto differ = [&a, &b] (std::initializer_list<const schema::Element*> types, const char* order)
        {
            for (const auto* children : { &a, &b })
            {
                const auto& other = children == &a ? b : a;

                for (const auto& [name, child] : children->keyed)
                    if (hasTypeOf (name, types))
                        if (const auto found = other.keyed.find (name); found == other.keyed.end() || ! holdTheSame (found->second, child))
                            return true;
            }

            const auto orderBefore = a.orders.find (order), orderAfter = b.orders.find (order);
            return (orderBefore != a.orders.end()) != (orderAfter != b.orders.end())
                   || (orderBefore != a.orders.end() && orderBefore->second != orderAfter->second);
        };

        if (differ ({ &schema::SEND }, "SEND"))
            what.add ("sends");

        if (differ ({ &schema::MODULATOR }, "MODULATOR") || differ ({ &schema::MACRO }, "MACRO"))
            what.add ("modulation");

        describeClips (a, b, what);

        // Anything else it holds, but its tracks (lines of their own).
        const auto isOther = [] (const juce::String& name)
        {
            return ! hasTypeOf (name, { &schema::TRACK, &schema::DEVICE, &schema::CONTAINER, &schema::SEND, &schema::MODULATOR,
                                        &schema::MACRO, &schema::CLIP });
        };

        for (const auto* children : { &a, &b })
        {
            const auto& other = children == &a ? b : a;

            for (const auto& [name, child] : children->keyed)
            {
                if (isOther (name))
                {
                    if (const auto found = other.keyed.find (name); found == other.keyed.end() || ! holdTheSame (found->second, child))
                    {
                        what.addIfNotAlreadyThere ("settings");
                        return;
                    }
                }
            }
        }
    }

    void addTracks (const juce::ValueTree& parent, std::vector<juce::ValueTree>& tracks)
    {
        for (const auto& child : parent)
        {
            if (child.hasType (schema::TRACK))
            {
                tracks.push_back (child);
                addTracks (child, tracks);
            }
        }
    }

    void addAutomatableIDs (const juce::ValueTree& element, std::set<std::uint64_t>& ids)
    {
        for (const auto& child : element)
        {
            if (child.hasType (schema::TRACK) || child.hasType (schema::CLIP))
                continue;

            for (const auto* type :
                 { &schema::DEVICE, &schema::CONTAINER, &schema::CHAIN, &schema::SEND, &schema::MODULATOR, &schema::MACRO })
                if (child.hasType (*type))
                    ids.insert (readID (child[schema::deviceID]));

            addAutomatableIDs (child, ids);
        }
    }

    // The order of the tracks two songs both have: each one's folder and place, top to bottom.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> getTrackOrder (const juce::ValueTree& song, const std::set<std::uint64_t>& both)
    {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> order;

        for (const auto& track : getTrackElements (song))
            if (const auto id = readID (track[schema::trackID]); both.count (id) > 0)
                order.emplace_back (track.getParent().hasType (schema::TRACK) ? readID (track.getParent()[schema::trackID]) : 0, id);

        return order;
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

bool holdTheSame (const juce::ValueTree& a, const juce::ValueTree& b)
{
    return a.getType() == b.getType() && findChangedProperties (a, b).isEmpty() && holdTheSameChildren (getChildren (a), getChildren (b));
}

std::vector<juce::ValueTree> getTrackElements (const juce::ValueTree& song)
{
    std::vector<juce::ValueTree> tracks;
    addTracks (song.getChildWithName (schema::TRACKS), tracks);
    return tracks;
}

juce::String getTrackNameIn (const juce::ValueTree& song, const juce::ValueTree& track)
{
    if (track.hasType (schema::MASTER))
        return "Master";

    const auto isFolder = [] (const juce::ValueTree& t) { return t[schema::trackKind].toString() == schema::trackIsFolder; };

    if (const auto name = track[schema::trackName].toString(); name.isNotEmpty())
        return name;

    if (isFolder (track))
        return "Folder";

    auto number = 1;

    for (const auto& other : getTrackElements (song))
    {
        if (other == track)
            break;

        if (! isFolder (other))
            ++number;
    }

    return "Track " + juce::String (number);
}

std::set<std::uint64_t> getAutomatableIDs (const juce::ValueTree& track)
{
    std::set<std::uint64_t> ids;

    for (const auto* property : { &schema::channelFader, &schema::channelVCA })
        if (track.hasProperty (*property))
            ids.insert (readID (track[*property]));

    addAutomatableIDs (track, ids);
    return ids;
}

SongChange findTrackChange (const juce::ValueTree& before, const juce::ValueTree& after, const juce::ValueTree& songBefore,
                            const juce::ValueTree& songAfter, const PluginValues& values)
{
    // With the plug-ins that said they changed given: a plug-in's state that differs only counts for those, or for one whose
    // knobs moved (PluginValues).
    const PropertyRule rule = [&values] (const juce::ValueTree& element, const juce::Identifier& property)
    {
        if (property != schema::pluginState || ! element.hasType (schema::DEVICE))
            return false;

        const auto device = readID (element[schema::deviceID]);
        return values.reported->count (device) == 0 && ! haveKnobsMoved (device, values);
    };

    const juce::ScopedValueSetter<const PropertyRule*> leaving (leftOut, values.reported != nullptr ? &rule : leftOut);

    SongChange change;
    const auto& element = after.isValid() ? after : before;
    change.where = element.hasType (schema::MASTER) ? SongChange::Where::master : SongChange::Where::track;
    change.trackID = readID (element[schema::trackID]);
    change.name = getTrackNameIn (after.isValid() ? songAfter : songBefore, element);

    if (! before.isValid() || ! after.isValid())
    {
        change.kind = before.isValid() ? SongChange::Kind::removed : SongChange::Kind::added;
        return change;
    }

    describeTrackProperties (before, after, change.what);
    describeTrackChildren (before, after, values, change.what);
    return change;
}

SongChange findSongChange (const juce::ValueTree& songBefore, const juce::ValueTree& songAfter)
{
    SongChange change;
    change.name = "Song";
    auto& what = change.what;

    // What Phazite doesn't know at the root is no change: the song can't hold it (SongOwnValue.h: isKnownRootProperty(), the
    // rule a merge leaves it out by). The root's elements it doesn't know are never compared here.
    for (const auto& property : findChangedProperties (songBefore, songAfter))
        if (isKnownRootProperty (property))
            what.addIfNotAlreadyThere (getSongWord (property));

    // The tempo map's tempos and time signatures.
    const auto mapBefore = getChildren (songBefore.getChildWithName (schema::TEMPOMAP));
    const auto mapAfter = getChildren (songAfter.getChildWithName (schema::TEMPOMAP));
    const auto mapDiffers = [&mapBefore, &mapAfter] (const juce::Identifier& type)
    {
        const auto take = [&type] (const Children& children)
        {
            Children only;

            for (const auto& [name, child] : children.keyed)
                if (name.startsWith (type.toString() + ":"))
                    only.keyed.emplace (name, child);

            return only;
        };

        return ! holdTheSameChildren (take (mapBefore), take (mapAfter));
    };

    if (mapDiffers (schema::TEMPO))
        what.add ("tempo");

    if (mapDiffers (schema::TIMESIGNATURE))
        what.add ("time signature");

    if (! holdTheSameOrNothing (songBefore.getChildWithName (schema::SECTIONS), songAfter.getChildWithName (schema::SECTIONS)))
        what.add ("sections");

    if (! holdTheSameOrNothing (songBefore.getChildWithName (schema::CHORDLANE), songAfter.getChildWithName (schema::CHORDLANE)))
        what.add ("chords");

    if (! holdTheSameOrNothing (songBefore.getChildWithName (schema::MIDILINKS), songAfter.getChildWithName (schema::MIDILINKS)))
        what.add ("MIDI links");

    // The order of the tracks both have.
    std::set<std::uint64_t> inBefore, both;

    for (const auto& track : getTrackElements (songBefore))
        inBefore.insert (readID (track[schema::trackID]));

    for (const auto& track : getTrackElements (songAfter))
        if (const auto id = readID (track[schema::trackID]); inBefore.count (id) > 0)
            both.insert (id);

    if (getTrackOrder (songBefore, both) != getTrackOrder (songAfter, both))
        what.add ("track order");

    return change;
}

std::set<std::uint64_t> findAutomatedDevicesChanged (const juce::ValueTree& songBefore, const juce::ValueTree& songAfter)
{
    const auto before = getChildren (songBefore.getChildWithName (schema::AUTOMATION));
    const auto after = getChildren (songAfter.getChildWithName (schema::AUTOMATION));
    std::set<std::uint64_t> devices;

    for (const auto& [name, curve] : after.keyed)
        if (const auto found = before.keyed.find (name); found == before.keyed.end() || ! holdTheSame (found->second, curve))
            devices.insert (readID (curve[schema::curveDevice]));

    for (const auto& [name, curve] : before.keyed)
        if (after.keyed.count (name) == 0)
            devices.insert (readID (curve[schema::curveDevice]));

    return devices;
}

std::vector<SongChange> findChanges (const juce::ValueTree& songBefore, const juce::ValueTree& songAfter, const PluginValues& values)
{
    std::vector<SongChange> changes;
    const auto automated = findAutomatedDevicesChanged (songBefore, songAfter);

    const auto add = [&] (SongChange change, const juce::ValueTree& before, const juce::ValueTree& after)
    {
        if (change.kind == SongChange::Kind::changed)
        {
            auto ids = getAutomatableIDs (before);
            ids.merge (getAutomatableIDs (after));

            for (const auto id : ids)
            {
                if (automated.count (id) > 0)
                {
                    change.what.add ("automation");
                    break;
                }
            }
        }

        if (change.kind != SongChange::Kind::changed || ! change.what.isEmpty())
            changes.push_back (std::move (change));
    };

    std::map<std::uint64_t, juce::ValueTree> tracksBefore;

    for (const auto& track : getTrackElements (songBefore))
        tracksBefore.emplace (readID (track[schema::trackID]), track);

    std::set<std::uint64_t> seen;

    for (const auto& track : getTrackElements (songAfter))
    {
        const auto id = readID (track[schema::trackID]);
        const auto found = tracksBefore.find (id);
        const auto before = found != tracksBefore.end() ? found->second : juce::ValueTree();
        seen.insert (id);
        add (findTrackChange (before, track, songBefore, songAfter, values), before, track);
    }

    for (const auto& track : getTrackElements (songBefore))
        if (seen.count (readID (track[schema::trackID])) == 0)
            add (findTrackChange (track, {}, songBefore, songAfter), track, {});

    if (const auto masterBefore = songBefore.getChildWithName (schema::MASTER), masterAfter = songAfter.getChildWithName (schema::MASTER);
        masterBefore.isValid() && masterAfter.isValid())
        add (findTrackChange (masterBefore, masterAfter, songBefore, songAfter, values), masterBefore, masterAfter);

    if (auto song = findSongChange (songBefore, songAfter); ! song.what.isEmpty())
        changes.push_back (std::move (song));

    return changes;
}

juce::String describeNumberedOtherwise (const juce::String& version)
{
    return version
           + " and the song number their tracks and clips differently (one of them is from before the song's items were "
             "numbered anew as it opened), so Phazite can't tell which track is which.";
}

SongChange makeNumberedOtherwiseLine()
{
    SongChange line;
    line.name = "Song";
    line.what.add (describeNumberedOtherwise ("The version"));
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
            updated.add ("items numbered anew");
        else if (change.where == SongChange::Where::song)
            updated.addArray (change.what); // "tempo", "sections"
        else
            (change.kind == SongChange::Kind::added     ? added
             : change.kind == SongChange::Kind::removed ? removed
                                                        : updated)
                .add (change.name);
    }

    if (added.isEmpty() && updated.isEmpty() && removed.isEmpty())
        return "No changes";

    // At most a few, then how many more; the last after "and".
    const auto list = [] (juce::StringArray names)
    {
        constexpr int mostShown = 3;

        if (names.size() > mostShown + 1)
        {
            const auto more = names.size() - mostShown;
            names.removeRange (mostShown, more);
            names.add (juce::String (more) + " more");
        }

        const auto last = names[names.size() - 1];
        names.remove (names.size() - 1);
        return names.isEmpty() ? last : names.joinIntoString (", ") + " and " + last;
    };

    juce::StringArray parts;

    if (! added.isEmpty())
        parts.add ("add " + list (added));

    if (! updated.isEmpty())
        parts.add ("update " + list (updated));

    if (! removed.isEmpty())
        parts.add ("remove " + list (removed));

    const auto message = parts.joinIntoString ("; ");
    return message.substring (0, 1).toUpperCase() + message.substring (1);
}

//==============================================================================
// The same of two songs' states: what each part of the trees' comparison above finds of two elements, found of the values a
// whole copy would write them from (WholeState.h), each area, list and entry the two share passed over unread.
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
                        moved.add (value->form == DeviceValue::Form::container ? knobs : getDeviceName (*value) + ": " + knobs);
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
            juce::StringArray details;
            const auto versionThen = getPluginVersion (pair.before, *then.find (item.second));
            const auto versionNow = getPluginVersion (pair.after, device);

            if (versionThen.isNotEmpty() && versionNow.isNotEmpty() && versionThen != versionNow)
                details.add ("updated " + versionThen + juce::String::fromUTF8 (" \xe2\x86\x92 ") + versionNow);

            if (moved.isNotEmpty())
                details.add (moved);

            what.add (getDeviceName (device) + (details.isEmpty() ? juce::String() : ": " + details.joinIntoString ("; ")));
        }

        for (const auto& item : itemsThen)
            if (! isIn (itemsNow, item))
                what.add ("- " + getDeviceName (*then.find (item.second)));

        if (! itemsThen.empty() && ! itemsNow.empty() && itemsThen.size() == itemsNow.size() && itemsThen != itemsNow)
            what.add ("device order");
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
            what.add (count (added, "clip added", "clips added"));

        if (removed > 0)
            what.add (count (removed, "clip removed", "clips removed"));

        if (changedClips > 0)
            what.add (count (changedClips, "clip changed", "clips changed"));

        if (notes > 0)
            what.add (count (notes, "note", "notes"));

        if (controls)
            what.add ("controller events");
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
            what.add ("sends");

        if (! holdSameOwned (pair, { .track = master ? TrackID() : id, .onMaster = master }))
            what.add ("modulation");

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
        change.name = "Song";
        auto& what = change.what;
        const auto& then = pair.before;
        const auto& now = pair.after;

        // Its own properties that Phazite knows (as findSongChange() of the trees).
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
                what.add ("tempo");

            if (! holdSameKeyed (pair, then.tempoMap.signatures, now.tempoMap.signatures, byBeat, writeSignature, false))
                what.add ("time signature");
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
            what.add ("sections");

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
            what.add ("chords");

        const auto writeLink = [] (ElementListSink& sink, const MidiLinkEntry& link)
        {
            MidiLinksValue alone;
            alone.links = alone.links.push_back (link);
            writeMidiLinkEntries (sink, alone);
        };

        if (! holdSameKeyed (
                pair, then.midiLinks.links, now.midiLinks.links,
                [] (const MidiLinkEntry& link) { return std::pair (link.channel, link.number); }, writeLink, true))
            what.add ("MIDI links");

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
                what.add ("track order");
        }

        return change;
    }

    const PluginValues noPluginValues;
} // namespace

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
            change.what.add ("automation");

        if (change.kind != SongChange::Kind::changed || ! change.what.isEmpty())
            changes.push_back (std::move (change));
    };

    // Its tracks in the song's order, then those it hasn't any more, the master (where both have one), then the song's own.
    const auto orderThen = makeTrackOrder (before.tracks);
    const auto orderNow = makeTrackOrder (after.tracks);

    for (const auto id : orderNow.order)
    {
        if (after.tracks.tracks.find (id.getRaw()) == nullptr)
            continue;

        auto change = compareChannel (pair, id, false);
        change.name = getTrackNameIn (after.tracks, orderNow, id);
        add (std::move (change), id, false);
    }

    for (const auto id : orderThen.order)
    {
        if (before.tracks.tracks.find (id.getRaw()) == nullptr || after.tracks.tracks.find (id.getRaw()) != nullptr)
            continue;

        auto change = compareChannel (pair, id, false);
        change.name = getTrackNameIn (before.tracks, orderThen, id);
        add (std::move (change), id, false);
    }

    if (before.tracks.master.id.isValid() && after.tracks.master.id.isValid())
    {
        auto change = compareChannel (pair, {}, true);
        change.name = "Master";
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

juce::String getTrackNameIn (const SongTracks& tracks, const TrackOrder& order, TrackID id)
{
    const auto* track = tracks.tracks.find (id.getRaw());

    if (track == nullptr)
        return id.isValid() && id == tracks.master.id ? juce::String ("Master") : juce::String();

    if (const auto name = track->getOwnName(); name.isNotEmpty())
        return name;

    if (track->isFolder())
        return "Folder";

    return "Track " + juce::String (order.getPlace (id).number);
}
} // namespace phazite
