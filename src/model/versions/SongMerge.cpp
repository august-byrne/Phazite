// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SongMerge.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/TrackNames.h"
#include "model/base/Numbers.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ElementTree.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/SongValues.h"
#include "model/mixer/internal/Mixer.h"

#include <PhaziteText/model-arrangement.h>
#include <PhaziteText/model-versions.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::versions;
namespace trackNames = ::phazite::text::model::arrangement::names;

namespace
{
    std::atomic<MergeReference> mergeReference { nullptr };

    // The same value as a file holds it (model/base/internal/SongText.h), none the same as none only.
    bool isSameValueOrNone (const juce::var& a, const juce::var& b)
    {
        if (a.isVoid() || b.isVoid())
            return a.isVoid() && b.isVoid();

        return isSameValue (a, b);
    }

    juce::String keyOf (const ElementTree& element)
    {
        return element.getType().toString() + ":" + schema::getElementKey (element);
    }

    // A merge's element as a clash keeps it (SongMerge.h: MergeClash), a copy of it; none for none.
    ElementTree toClashElement (const ElementTree& element)
    {
        return element.isValid() ? element.createCopy() : ElementTree();
    }

    //==============================================================================
    // Two elements compared as the versions' differences compare what a file would hold (SongDiff.h): the same type, the same
    // counted properties (each as its file would hold it), and the same counted children: those with keys by their types and
    // keys, the keys of those in an order in that order, the others by their types in their order. Not counted among the
    // differences' comparisons (SongDiff.h: countElementsCompared()), which no gate reads around a merge.
    juce::Array<juce::Identifier> findChangedProperties (const ElementTree& a, const ElementTree& b)
    {
        juce::Array<juce::Identifier> changed;

        for (int i = 0; i < a.getNumProperties(); ++i)
        {
            const auto name = a.getPropertyName (i);

            if (schema::isUncountedProperty (a.getType(), name))
                continue;

            if (const auto* other = b.getPropertyPointer (name); other == nullptr || ! isSameValue (a.getValue (name), *other))
                changed.add (name);
        }

        for (int i = 0; i < b.getNumProperties(); ++i)
            if (const auto name = b.getPropertyName (i); ! schema::isUncountedProperty (b.getType(), name) && ! a.hasProperty (name))
                changed.add (name);

        return changed;
    }

    struct ComparedChildren
    {
        std::map<juce::String, ElementTree> keyed;
        std::map<juce::String, juce::StringArray> orders;
        std::map<juce::String, std::vector<ElementTree>> unkeyed;
    };

    ComparedChildren getComparedChildren (const ElementTree& element)
    {
        ComparedChildren children;

        for (const auto child : element)
        {
            if (schema::isUncountedElement (element.getType(), child.getType()))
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

            if (const auto group = schema::getOrderGroup (child.getType()); group.isNotEmpty())
                children.orders[group].add (name);
        }

        return children;
    }

    bool holdTheSame (const ElementTree& a, const ElementTree& b);

    bool holdTheSameChildren (const ComparedChildren& a, const ComparedChildren& b)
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

    bool holdTheSame (const ElementTree& a, const ElementTree& b)
    {
        return a.getType() == b.getType() && findChangedProperties (a, b).isEmpty()
               && holdTheSameChildren (getComparedChildren (a), getComparedChildren (b));
    }

    //==============================================================================
    // A song's tracks, top to bottom, a folder's before those in it; a track's name as the window shows it; and the IDs that
    // a track's automation can name: its fader's and VCA's, its devices', containers', chains', sends', modulators' and macros'
    // (as SongDiff.h reads them of a state: getTrackNameIn(), getAutomatableIDs()).
    void addTracks (const ElementTree& parent, std::vector<ElementTree>& tracks)
    {
        for (const auto child : parent)
        {
            if (child.hasType (schema::TRACK))
            {
                tracks.push_back (child);
                addTracks (child, tracks);
            }
        }
    }

    std::vector<ElementTree> getTrackElements (const ElementTree& song)
    {
        std::vector<ElementTree> tracks;
        addTracks (song.getChildWithName (schema::TRACKS), tracks);
        return tracks;
    }

    // What the tracks of a song are called, made once for many lines: those without a name of their own after the instrument
    // on them (TrackNames.h), else by their number.
    class TrackNamesIn
    {
    public:
        explicit TrackNamesIn (const ElementTree& song)
        {
            const auto devices = readDevicesFields (song);
            std::vector<TrackToName> toName;
            auto number = 0;

            for (const auto& track : getTrackElements (song))
            {
                const auto id = TrackID::fromRaw (readID (track.getValue (schema::trackID)));
                const auto folder = isFolder (track);
                numbers.emplace (id.getRaw(), folder ? 0 : ++number);
                toName.push_back (
                    { id, track.getValue (schema::trackName).toString(), folder ? juce::String() : getTrackSound (devices, id) });
            }

            byInstrument = makeTrackNames (std::move (toName));
        }

        juce::String getName (const ElementTree& track) const
        {
            if (track.hasType (schema::MASTER))
                return trackNames::master;

            if (const auto name = track.getValue (schema::trackName).toString(); name.isNotEmpty())
                return name;

            if (isFolder (track))
                return trackNames::folder;

            const auto id = TrackID::fromRaw (readID (track.getValue (schema::trackID)));

            if (const auto* name = byInstrument.find (id))
                return *name;

            const auto number = numbers.find (id.getRaw());
            return trackNames::trackNumbered (number != numbers.end() ? number->second : 0);
        }

    private:
        TrackNames byInstrument;
        std::map<std::uint64_t, int> numbers;

        static bool isFolder (const ElementTree& t) { return t.getValue (schema::trackKind).toString() == schema::trackIsFolder; }
    };

    void addAutomatableIDs (const ElementTree& element, std::set<std::uint64_t>& ids)
    {
        for (const auto child : element)
        {
            if (child.hasType (schema::TRACK) || child.hasType (schema::CLIP))
                continue;

            for (const auto* type :
                 { &schema::DEVICE, &schema::CONTAINER, &schema::CHAIN, &schema::SEND, &schema::MODULATOR, &schema::MACRO })
                if (child.hasType (*type))
                    ids.insert (readID (child.getValue (schema::deviceID)));

            addAutomatableIDs (child, ids);
        }
    }

    std::set<std::uint64_t> getAutomatableIDs (const ElementTree& track)
    {
        std::set<std::uint64_t> ids;

        for (const auto* property : { &schema::channelFader, &schema::channelVCA })
            if (track.hasProperty (*property))
                ids.insert (readID (track.getValue (*property)));

        addAutomatableIDs (track, ids);
        return ids;
    }

    //==============================================================================
    // An element's place from the song down, as a clash names it.
    juce::StringArray getPath (const ElementTree& element)
    {
        juce::StringArray path;

        for (auto e = element; e.isValid() && e.getParent().isValid(); e = e.getParent())
            path.insert (0, keyOf (e));

        return path;
    }

    // What merges whole: a curve with its points, the chord lane, the key set last, and a MIDI link (a controller's, which
    // both sides linked to different parameters, is this side's: never one side's device with the other's parameter).
    bool mergesWhole (const ElementTree& element)
    {
        return element.hasType (schema::CURVE) || element.hasType (schema::CHORDLANE) || element.hasType (schema::LASTKEY)
               || element.hasType (schema::MIDILINK);
    }

    // A track by its ID; never the master, which is matched by its type, whatever its ID on each side (Schema.h:
    // getElementKey(): a MASTER's key is its type), so that a master whose ID differs between the songs (one the loader gave
    // a new ID, its own damaged) is never taken for a track, nor a track for the master.
    ElementTree findTrack (const ElementTree& song, std::uint64_t id)
    {
        for (const auto& track : getTrackElements (song))
            if (readID (track.getValue (schema::trackID)) == id)
                return track;

        return {};
    }

    ElementTree findTrackParent (const ElementTree& song, const ElementTree& parentThere)
    {
        if (parentThere.hasType (schema::TRACK))
            if (const auto folder = findTrack (song, readID (parentThere.getValue (schema::trackID))); folder.isValid())
                return folder;

        return song.getChildWithName (schema::TRACKS);
    }

    // Whether two tracks hold the same but for the tracks in them (a folder's, lines of their own).
    bool holdTheSameOwn (const ElementTree& a, const ElementTree& b)
    {
        const auto withoutTracks = [] (const ElementTree& track)
        {
            auto copy = track.createCopy();

            for (int i = copy.getNumChildren(); --i >= 0;)
                if (copy.getChild (i).hasType (schema::TRACK))
                    copy.removeChild (i);

            return copy;
        };

        return holdTheSame (withoutTracks (a), withoutTracks (b));
    }

    // A copy of one of the other side's tracks, a folder's, without the tracks in it, however deep, that the song has
    // somewhere already: each track is in the song once.
    void removeTracksHeld (ElementTree copy, const ElementTree& song)
    {
        for (int i = copy.getNumChildren(); --i >= 0;)
        {
            auto child = copy.getChild (i);

            if (! child.hasType (schema::TRACK))
                continue;

            if (findTrack (song, readID (child.getValue (schema::trackID))).isValid())
                copy.removeChild (i);
            else
                removeTracksHeld (child, song);
        }
    }

    // Puts a copy of one of the other side's tracks into the song where it is there: in its folder there, if the song has
    // it, after the track before it there that the song has; with the tracks in it that the song hasn't.
    ElementTree addTrackCopy (ElementTree song, const ElementTree& theirs)
    {
        auto copy = theirs.createCopy();
        removeTracksHeld (copy, song);
        auto parent = findTrackParent (song, theirs.getParent());
        auto index = 0;

        for (auto before = theirs.getSibling (-1); before.isValid(); before = before.getSibling (-1))
        {
            if (const auto place = parent.indexOf (findTrack (song, readID (before.getValue (schema::trackID)))); place >= 0)
            {
                index = place + 1;
                break;
            }
        }

        parent.addChild (copy, index);
        return copy;
    }

    // Takes a track out of the song, a folder without the tracks in it: lines of their own, they stay where it was, in
    // their order, as ungrouping a folder leaves them.
    void removeTrackOwn (ElementTree track)
    {
        auto parent = track.getParent();
        auto place = parent.indexOf (track) + 1;

        for (int i = 0; i < track.getNumChildren();)
        {
            if (auto child = track.getChild (i); child.hasType (schema::TRACK))
            {
                track.removeChild (child);
                parent.addChild (child, place++);
            }
            else
            {
                ++i;
            }
        }

        parent.removeChild (track);
    }

    // What can be somewhere else on one side than in the base: an item among its parent's (a clip on another track, a device
    // in a container), by its type and ID. Not a track, which the tracks' order places, nor a note, whose ID is its clip's own.
    using Items = std::map<juce::String, ElementTree>;

    bool canMove (const ElementTree& element)
    {
        return ! element.hasType (schema::NOTE) && ! element.hasType (schema::TRACK) && ! element.hasType (schema::MASTER)
               && element.hasProperty (schema::trackID) && schema::holdsID (element.getType(), schema::trackID);
    }

    void collectMovable (const ElementTree& tree, Items& items)
    {
        for (const auto child : tree)
        {
            if (child.hasType (schema::NOTE))
                continue;

            if (canMove (child))
                items.emplace (keyOf (child), child);

            collectMovable (child, items);
        }
    }

    ElementTree findItem (const Items& items, const juce::String& name)
    {
        const auto found = items.find (name);
        return found != items.end() ? found->second : ElementTree();
    }

    //==============================================================================
    // A copy of the other side's song, what it added since the base given IDs anew, and what names them renamed to match.
    struct Renumbered
    {
        ElementTree song;
        CopiedIDs ids;                                                           // old to new
        std::map<std::pair<juce::String, std::uint64_t>, std::uint64_t> noteIDs; // by clip (its group) and old, the new
    };

    // A clip's notes' group, by which their IDs given anew are kept: its alias group's, or its own.
    juce::String getNoteGroup (const ElementTree& clip)
    {
        // not user text: the group's key, never shown
        return clip.hasProperty (schema::clipLink) ? "link " + clip.getValue (schema::clipLink).toString()
                                                   : "clip " + clip.getValue (schema::clipID).toString(); // not user text: as above
    }

    void collectIDs (const ElementTree& tree, std::set<std::uint64_t>& ids)
    {
        for (const auto child : tree)
        {
            if (! child.hasType (schema::NOTE))
                for (const auto* property : { &schema::trackID, &schema::channelFader, &schema::channelVCA, &schema::clipLink })
                    if (child.hasProperty (*property) && schema::holdsID (child.getType(), *property))
                        ids.insert (readID (child.getValue (*property)));

            collectIDs (child, ids);
        }
    }

    void collectClips (const ElementTree& tree, std::map<std::uint64_t, ElementTree>& clips)
    {
        for (const auto child : tree)
        {
            if (child.hasType (schema::CLIP))
                clips.emplace (readID (child.getValue (schema::clipID)), child);
            else
                collectClips (child, clips);
        }
    }

    void collectItems (const ElementTree& tree, std::map<std::uint64_t, ElementTree>& items)
    {
        for (const auto child : tree)
        {
            if (! child.hasType (schema::NOTE) && child.hasProperty (schema::trackID) && schema::holdsID (child.getType(), schema::trackID))
                items.emplace (readID (child.getValue (schema::trackID)), child);

            collectItems (child, items);
        }
    }

    Renumbered renumberAdditions (const ElementTree& base, const ElementTree& ours, const ElementTree& theirs,
                                  const std::function<std::uint64_t()>& makeID)
    {
        Renumbered result { theirs.createCopy(), {}, {} };
        std::set<std::uint64_t> inBase, inOurs;
        collectIDs (base, inBase);
        collectIDs (ours, inOurs);
        std::map<std::uint64_t, ElementTree> ourItems;
        collectItems (ours, ourItems);

        // The base's master's ID names no item of the base's: the master is matched by its type (findTrack()), so an item of
        // the other side's with that ID (one the loader left it, giving the master a new one) is one it added, which gets a
        // new ID where this side has that one (its master's).
        if (const auto master = base.getChildWithName (schema::MASTER); master.isValid())
            inBase.erase (readID (master.getValue (schema::trackID)));

        const auto newID = [&result, &makeID] (std::uint64_t old)
        {
            auto [found, isNew] = result.ids.emplace (old, 0);

            if (isNew)
                found->second = makeID();

            return found->second;
        };

        // What the other side added since the base (items, channels' faders and VCAs, alias groups) keeps its ID where this side
        // has nothing with it; where this side has something else with it (both counted on from the same place), it gets a new
        // one. An item this side has too, the same and in the same place, is the same: added on both sides, or taken into both.
        // Inside what the other side added, nothing is this side's. The master is never added, and its ID is never given anew:
        // the master is matched by its type, and keeps this side's ID (Merger::mergeProperties()). A lambda handed itself, not
        // a std::function that holds it, which would allocate on libstdc++ for its references.
        const auto renumber = [&inBase, &inOurs, &ourItems, &newID] (const auto& self, const ElementTree& tree, bool insideAdded) -> void
        {
            for (auto child : tree)
            {
                if (child.hasType (schema::NOTE))
                    continue;

                auto added = insideAdded;
                const auto isMaster = child.hasType (schema::MASTER);

                if (! isMaster && child.hasProperty (schema::trackID) && schema::holdsID (child.getType(), schema::trackID))
                {
                    const auto id = readID (child.getValue (schema::trackID));

                    if (inBase.count (id) == 0)
                    {
                        if (const auto found = ourItems.find (id);
                            ! insideAdded && found != ourItems.end() && found->second.getType() == child.getType()
                            && keyOf (found->second.getParent()) == keyOf (tree) && holdTheSame (found->second, child))
                            continue;

                        added = true;
                    }
                }

                for (const auto* property : { &schema::trackID, &schema::channelFader, &schema::channelVCA, &schema::clipLink })
                    if ((! isMaster || property != &schema::trackID) && child.hasProperty (*property)
                        && schema::holdsID (child.getType(), *property))
                        if (const auto old = readID (child.getValue (*property)); inBase.count (old) == 0 && inOurs.count (old) > 0)
                            child.setProperty (*property, (juce::int64) newID (old));

                self (self, child, added);
            }
        };

        renumber (renumber, result.song, false);

        // Notes added to clips the base has: a new ID where this side's clip has another note with it, the same in each clip of an
        // alias group. A clip the other side added keeps its notes' IDs, its own.
        std::map<std::uint64_t, ElementTree> baseClips, ourClips, theirClips;
        collectClips (base, baseClips);
        collectClips (ours, ourClips);
        collectClips (result.song, theirClips);
        auto& noteIDs = result.noteIDs;

        for (auto& [id, clip] : theirClips)
        {
            const auto inBaseClip = baseClips.find (id);

            if (inBaseClip == baseClips.end())
                continue;

            std::set<std::uint64_t> baseNotes;

            for (const auto note : inBaseClip->second)
                if (note.hasType (schema::NOTE))
                    baseNotes.insert (readID (note.getValue (schema::noteID)));

            const auto group = getNoteGroup (clip);

            std::map<std::uint64_t, ElementTree> ourNotes;

            if (const auto ourClip = ourClips.find (id); ourClip != ourClips.end())
                for (const auto note : ourClip->second)
                    if (note.hasType (schema::NOTE))
                        ourNotes.emplace (readID (note.getValue (schema::noteID)), note);

            for (auto note : clip)
            {
                if (! note.hasType (schema::NOTE) || baseNotes.count (readID (note.getValue (schema::noteID))) > 0)
                    continue;

                if (const auto ourNote = ourNotes.find (readID (note.getValue (schema::noteID)));
                    ourNote == ourNotes.end() || holdTheSame (ourNote->second, note))
                    continue;

                auto [found, isNew] = noteIDs.emplace (std::make_pair (group, readID (note.getValue (schema::noteID))), 0);

                if (isNew)
                    found->second = makeID();

                note.setProperty (schema::noteID, (juce::int64) found->second);
            }
        }

        // What names an item given a new ID: a send's channel, a track's output, a sidechain, a lane's, a curve's and a
        // modulation's device. A lambda handed itself, as above.
        const auto rename = [&result] (const auto& self, const ElementTree& tree) -> void
        {
            for (auto child : tree)
            {
                for (int i = 0; i < child.getNumProperties(); ++i)
                    if (const auto property = child.getPropertyName (i); schema::namesID (child.getType(), property))
                        if (const auto found = result.ids.find (readID (child.getValue (property))); found != result.ids.end())
                            child.setProperty (property, writeIDLike (child.getValue (property), found->second));

                self (self, child);
            }
        };

        rename (rename, result.song);
        return result;
    }

    //==============================================================================
    juce::String describeTrackProperty (const juce::Identifier& property)
    {
        namespace changes = words::changes;
        return property == schema::trackName                                           ? juce::String (changes::name)
               : property == schema::trackColour                                       ? juce::String (changes::color)
               : property == schema::trackMute                                         ? juce::String (changes::mute)
               : property == schema::trackSolo                                         ? juce::String (changes::solo)
               : property == schema::channelVolume                                     ? juce::String (changes::volume)
               : property == schema::channelPan                                        ? juce::String (changes::pan)
               : property == schema::trackAutomationMode                               ? juce::String (changes::automationMode)
               : property == schema::keyRoot || property == schema::keyScale           ? juce::String (changes::key)
               : property == schema::trackInput || property == schema::trackMonitoring ? juce::String (changes::input)
               : property == schema::trackPadDevice || property == schema::trackPad    ? juce::String (changes::pad)
               : property == schema::trackOutput                                       ? juce::String (changes::output)
                                                                                       : property.toString();
    }

    // What a clash or a note is about, in Phazite's own words: an element, or one of its properties.
    juce::String describeClash (const ElementTree& element, const juce::Identifier& property)
    {
        const auto withProperty = [&property] (const juce::String& thing)
        { return property.isValid() ? thing + ": " + property.toString() : thing; };

        if (element.hasType (schema::TRACK) || element.hasType (schema::MASTER))
            return property.isValid() ? describeTrackProperty (property) : juce::String (words::merging::theTrack);

        if (element.hasType (schema::VALUES))
            return withProperty (getDeviceName (element.getParent()));

        if (element.hasType (schema::DEVICE) || element.hasType (schema::CONTAINER))
            return property == schema::pluginState       ? juce::String (words::merging::deviceSettings (getDeviceName (element)))
                   : property == schema::deviceSoundName ? juce::String (words::merging::deviceSoundName (getDeviceName (element)))
                                                         : withProperty (getDeviceName (element));

        // A container's chain, by its container's name and its own ("Container: Chain 2").
        if (element.hasType (schema::CHAIN))
            return withProperty (getDeviceName (element.getParent()) + ": " + element.getValue (schema::chainName).toString());

        if (element.hasType (schema::VALUE))
            return getDeviceName (element.getParent()) + ": " + element.getValue (schema::valueParameter).toString();

        if (element.hasType (schema::SEND))
            return property == schema::sendLevel ? juce::String (words::merging::sendLevel) : withProperty (words::merging::send);

        if (element.hasType (schema::CLIP))
        {
            // A clip without a name of its own is called after its track.
            auto name = element.getValue (schema::clipName).toString();
            name = name.isNotEmpty() ? name : element.getParent().getValue (schema::trackName).toString();
            return withProperty (name.isNotEmpty() ? juce::String (words::merging::namedClip (name))
                                                   : juce::String (words::merging::aClip));
        }

        if (element.hasType (schema::NOTE))
            return property.isValid() ? juce::String (words::merging::notesProperty (property.toString()))
                                      : juce::String (words::merging::aNote);

        if (element.hasType (schema::CURVE))
            return words::merging::automationOf (element.getValue (schema::curveParameter).toString());

        if (element.hasType (schema::CHORDLANE))
            return words::changes::chords;

        if (element.hasType (schema::LASTKEY))
            return words::changes::key;

        if (element.hasType (schema::TEMPO))
            return words::changes::tempo;

        if (element.hasType (schema::TIMESIGNATURE))
            return words::changes::timeSignature;

        if (element.hasType (schema::SECTION))
            return withProperty (words::merging::section (element.getValue (schema::sectionName).toString()));

        if (element.hasType (schema::MODULATOR) || element.hasType (schema::MACRO) || element.hasType (schema::MODULATES))
            return words::changes::modulation;

        if (element.hasType (schema::MIDILINK))
            return words::merging::midiLink (element.getValue (schema::midiLinkNumber).toString());

        return property.isValid() ? property.toString() : element.getType().toString().toLowerCase();
    }

    // What Phazite doesn't know at a song's root (SongOwnValue.h: isKnownRootProperty(), isKnownRootElement(), the rule the
    // song drops it by as it opens) taken out of the merged song, which so holds none of it, from either side: the root's
    // merge (Merger::mergeProperties(), and the song's own elements by their types in mergeSongs()) compares and takes none
    // of it from the base or the other side either. The song can't hold it, so a clash of it would have no choice that did
    // anything.
    void leaveOutUnknownAtRoot (ElementTree song)
    {
        for (auto i = song.getNumProperties(); --i >= 0;)
            if (const auto name = song.getPropertyName (i); ! isKnownRootProperty (name))
                song.removeProperty (name);

        for (auto i = song.getNumChildren(); --i >= 0;)
            if (! isKnownRootElement (song.getChild (i).getType()))
                song.removeChild (i);
    }

    // Gives a clip (to) another's notes and controllers' values (from's, its alias group's keeper), in the same order and with
    // the same IDs, where its own were: an alias group's clips hold the same (Schema.h: clipLink). Only what differs is written.
    void giveClipEvents (const ElementTree& from, ElementTree to)
    {
        const auto eventsOf = [] (const ElementTree& clip)
        {
            std::vector<ElementTree> events;

            for (const auto child : clip)
                if (child.hasType (schema::NOTE) || child.hasType (schema::CONTROL))
                    events.push_back (child);

            return events;
        };

        const auto theirs = eventsOf (from);
        const auto mine = eventsOf (to);

        // The same kinds of event in the same order: each that differs takes the other's properties, in its place.
        if (theirs.size() == mine.size()
            && std::equal (theirs.begin(), theirs.end(), mine.begin(),
                           [] (const ElementTree& a, const ElementTree& b) { return a.getType() == b.getType(); }))
        {
            for (size_t i = 0; i < theirs.size(); ++i)
                if (! theirs[i].isEquivalentTo (mine[i]))
                    ElementTree (mine[i]).copyPropertiesAndChildrenFrom (theirs[i]);

            return;
        }

        // Otherwise all of them, copies, where its first event was (or after all it holds).
        auto place = mine.empty() ? to.getNumChildren() : to.indexOf (mine.front());

        for (const auto& event : mine)
            to.removeChild (event);

        place = juce::jmin (place, to.getNumChildren());

        for (const auto& event : theirs)
            to.addChild (event.createCopy(), place++);
    }

    //==============================================================================
    // A merge's result while it is worked out: the merged song as the merge's tree, and what it found.
    using Merging = MergedElements;

    struct Merger
    {
        Merging& result;
        juce::String line;
        std::uint64_t trackID = 0;

        // What can be somewhere else on one side (canMove()): the base's, the other side's, and this side's as the merge
        // began, each of which is in the result where the merge has it now, unless the merge took it away.
        const Items& baseItems;
        const Items& theirItems;
        const Items& ourItems;

        void note (const juce::String& text) { result.notes.addIfNotAlreadyThere (line + ": " + text); }

        // This side's item of that type and ID, wherever it is in the result now; none for none.
        ElementTree findOurs (const ElementTree& item) const
        {
            if (! canMove (item))
                return {};

            const auto mine = findItem (ourItems, keyOf (item));
            return mine.isAChildOf (result.song) ? mine : ElementTree();
        }

        // Whether this side left an item where the base has it (was): among the same parent's.
        static bool isWhereItWas (const ElementTree& mine, const ElementTree& was)
        {
            return was.isValid() && keyOf (mine.getParent()) == keyOf (was.getParent());
        }

        // What a copy of the other side's, just put into the result, holds that this side has somewhere else: what the other
        // side moved into something it added (a device into a new container, a clip onto a new track), or what this side
        // moved out of something it took away. This side's takes its place in the copy where this side left it where the
        // base has it, and stays where this side put it otherwise; either way with the other side's changes, and in the
        // result once.
        void takeOurs (ElementTree copy)
        {
            for (int i = 0; i < copy.getNumChildren(); ++i)
            {
                auto child = copy.getChild (i);

                if (child.hasType (schema::NOTE))
                    continue;

                auto mine = findOurs (child);

                if (! mine.isValid())
                {
                    // Moved there into what this copy is, and taken away here: back, where the other side moved it.
                    if (const auto was = canMove (child) ? findItem (baseItems, keyOf (child)) : ElementTree();
                        was.isValid() && keyOf (copy) != keyOf (was.getParent()) && ! findItem (ourItems, keyOf (child)).isValid())
                        note (words::merging::takenHereMovedThere (describeClash (child, {})));

                    takeOurs (child);
                    continue;
                }

                const auto was = findItem (baseItems, keyOf (child));
                copy.removeChild (i);

                if (isWhereItWas (mine, was))
                {
                    mine.getParent().removeChild (mine);
                    copy.addChild (mine, i);
                }
                else
                {
                    if (was.isValid() && keyOf (copy) != keyOf (was.getParent()))
                        note (words::merging::movedOnBoth (describeClash (mine, {})));

                    --i;
                }

                merge (was, mine, child);
            }
        }

        void clashOn (const ElementTree& element, const juce::Identifier& property, const juce::var& base, const juce::var& ours,
                      const juce::var& theirs)
        {
            MergeClash clash;
            clash.line = line;
            clash.trackID = trackID;
            clash.path = getPath (element);
            clash.property = property;
            clash.base = base;
            clash.ours = ours;
            clash.theirs = theirs;
            clash.what = describeClash (element, property);
            result.clashes.push_back (std::move (clash));
        }

        void clashOnElement (const ElementTree& parent, const ElementTree& base, const ElementTree& ours, const ElementTree& theirs)
        {
            MergeClash clash;
            clash.line = line;
            clash.trackID = trackID;
            const auto& any = ours.isValid() ? ours : theirs.isValid() ? theirs : base;
            clash.path = getPath (parent);
            clash.path.add (keyOf (any));
            clash.baseElement = toClashElement (base);
            clash.oursElement = toClashElement (ours);
            clash.theirsElement = toClashElement (theirs);
            clash.what = describeClash (any, {});
            result.clashes.push_back (std::move (clash));
        }

        // The base's element, this side's in the result (r) and the other side's: their changes into r. A track's own leaves out
        // the tracks in it (withTracks off).
        void merge (const ElementTree& b, ElementTree r, const ElementTree& t, bool withTracks = true)
        {
            mergeProperties (b, r, t);
            mergeChildren (b, r, t, withTracks);
        }

        void mergeProperties (const ElementTree& b, ElementTree r, const ElementTree& t)
        {
            juce::StringArray names;
            const ElementTree& ours = r;

            // At the song's root, what Phazite doesn't know there is neither merged nor compared (leaveOutUnknownAtRoot()). The
            // master's ID is this side's: the master is matched by its type, whatever its ID on each side (findTrack()).
            const auto isRoot = r.hasType (schema::PHAZITE);
            const auto isMaster = r.hasType (schema::MASTER);
            const auto isMerged = [&r, isRoot, isMaster] (const juce::Identifier& name)
            {
                return ! schema::isUncountedProperty (r.getType(), name) && (! isRoot || isKnownRootProperty (name))
                       && (! isMaster || name != schema::trackID);
            };

            for (const auto* tree : { &b, &ours, &t })
                if (tree->isValid())
                    for (int i = 0; i < tree->getNumProperties(); ++i)
                        if (const auto name = tree->getPropertyName (i); isMerged (name))
                            names.addIfNotAlreadyThere (name.toString());

            for (const auto& text : names)
            {
                const juce::Identifier name (text);
                const auto vb = b.isValid() ? b.getValue (name) : juce::var();
                const auto vo = r.getValue (name);
                const auto vt = t.getValue (name);

                if (isSameValueOrNone (vt, vb) || isSameValueOrNone (vo, vt))
                    continue;

                if (isSameValueOrNone (vo, vb))
                {
                    if (vt.isVoid())
                        r.removeProperty (name);
                    else
                        r.setProperty (name, vt);

                    continue;
                }

                clashOn (r, name, vb, vo, vt);
            }
        }

        // An element's counted children with keys, by their types and keys; and those without, by their types, in their order.
        struct Children
        {
            std::map<juce::String, ElementTree> keyed;
            std::map<juce::String, std::vector<ElementTree>> lists;
        };

        static Children getChildren (const ElementTree& element, bool withTracks)
        {
            Children children;

            if (! element.isValid())
                return children;

            for (const auto child : element)
            {
                if (schema::isUncountedElement (element.getType(), child.getType()) || (! withTracks && child.hasType (schema::TRACK)))
                    continue;

                if (schema::getElementKey (child).isEmpty() || children.keyed.count (keyOf (child)) > 0)
                    children.lists[child.getType().toString()].push_back (child);
                else
                    children.keyed.emplace (keyOf (child), child);
            }

            return children;
        }

        static bool listsHoldTheSame (const std::vector<ElementTree>& a, const std::vector<ElementTree>& b)
        {
            if (a.size() != b.size())
                return false;

            for (size_t i = 0; i < a.size(); ++i)
                if (! holdTheSame (a[i], b[i]))
                    return false;

            return true;
        }

        // Puts an element in r where the other side's child is there: after the child before it there that r has.
        static void placeAfterBefore (ElementTree r, const ElementTree& element, const ElementTree& theirs,
                                      const std::map<juce::String, ElementTree>& keyed)
        {
            auto index = -1;

            for (auto before = theirs.getSibling (-1); before.isValid(); before = before.getSibling (-1))
            {
                if (const auto found = keyed.find (keyOf (before)); found != keyed.end() && found->second.getParent() == r)
                {
                    index = r.indexOf (found->second) + 1;
                    break;
                }
            }

            // The first of an order goes before the others of it; anything else after them all.
            if (const auto group = schema::getOrderGroup (theirs.getType()); index < 0 && group.isNotEmpty())
            {
                for (int i = 0; i < r.getNumChildren(); ++i)
                {
                    if (schema::getOrderGroup (r.getChild (i).getType()) == group)
                    {
                        index = i;
                        break;
                    }
                }
            }

            r.addChild (element, index);
        }

        // Puts a copy of the other side's child in r, where it is there; what it holds that this side has somewhere else is
        // this side's (takeOurs()).
        ElementTree addTheirs (ElementTree r, const ElementTree& theirs, const std::map<juce::String, ElementTree>& keyed)
        {
            auto copy = theirs.createCopy();
            placeAfterBefore (r, copy, theirs, keyed);
            takeOurs (copy);
            return copy;
        }

        void mergeWhole (ElementTree r, const ElementTree& cb, const ElementTree& co, const ElementTree& ct,
                         std::map<juce::String, ElementTree>& keyed)
        {
            const auto same = [] (const ElementTree& a, const ElementTree& b)
            { return a.isValid() == b.isValid() && (! a.isValid() || holdTheSame (a, b)); };

            if (same (ct, cb) || same (co, ct))
                return;

            if (same (co, cb))
            {
                // Theirs, in the place of this side's.
                const auto index = co.isValid() ? r.indexOf (co) : -1;

                if (co.isValid())
                    r.removeChild (co);

                if (ct.isValid())
                {
                    auto copy = ct.createCopy();
                    r.addChild (copy, index);
                    keyed[keyOf (ct)] = copy;
                }

                return;
            }

            clashOnElement (r, cb, co, ct);
        }

        void mergeChildren (const ElementTree& b, ElementTree r, const ElementTree& t, bool withTracks)
        {
            const auto cb = getChildren (b, withTracks), cr = getChildren (r, withTracks), ct = getChildren (t, withTracks);
            auto keyed = cr.keyed;

            // The other side's children in its order first, for what it added to go after what it followed, then the others;
            // each once, known by a set (a clip's thousands of notes made this quadratic).
            std::vector<juce::String> names;
            std::set<juce::String> listed;

            for (const auto child : t)
                if (const auto name = keyOf (child); ct.keyed.count (name) > 0 && listed.insert (name).second)
                    names.push_back (name);

            for (const auto* children : { &cb, &cr })
                for (const auto& [name, child] : children->keyed)
                    if (listed.insert (name).second)
                        names.push_back (name);

            for (const auto& name : names)
            {
                const auto findIn = [&name] (const Children& children)
                {
                    const auto found = children.keyed.find (name);
                    return found != children.keyed.end() ? found->second : ElementTree();
                };

                const auto inBase = findIn (cb), theirs = findIn (ct);
                auto ours = findIn (cr);

                // Not here any more, where the merge took it to where the other side moved it (takeOurs()).
                if (ours.isValid() && ours.getParent() != r)
                    ours = {};

                const auto& any = theirs.isValid() ? theirs : ours.isValid() ? ours : inBase;

                if (mergesWhole (any))
                {
                    mergeWhole (r, inBase, ours, theirs, keyed);
                    continue;
                }

                if (! inBase.isValid())
                {
                    // Not here in the base: added; or, an item the base has somewhere else, moved here.
                    const auto was = canMove (any) ? findItem (baseItems, name) : ElementTree();

                    if (theirs.isValid() && ours.isValid())
                    {
                        // Moved here on both sides; or added on both under one key: a parameter's value, a tempo at a beat.
                        if (! holdTheSame (ours, theirs))
                            merge (was, ours, theirs);
                    }
                    else if (auto mine = theirs.isValid() ? findOurs (theirs) : ElementTree(); mine.isValid())
                    {
                        // Moved here there, and this side has it somewhere else: it comes here where this side left it where
                        // the base has it, and stays where this side moved it otherwise, with the other side's changes.
                        if (isWhereItWas (mine, was))
                        {
                            mine.getParent().removeChild (mine);
                            placeAfterBefore (r, mine, theirs, keyed);
                            keyed[name] = mine;
                        }
                        else
                        {
                            note (words::merging::movedOnBoth (describeClash (mine, {})));
                        }

                        merge (was, mine, theirs);
                    }
                    else if (theirs.isValid())
                    {
                        keyed[name] = addTheirs (r, theirs, keyed); // theirs, added

                        // Or moved here there from where the base has it, and taken away here: back, as a removal on one
                        // side and a change on the other always is, with a note.
                        if (was.isValid() && ! findItem (ourItems, name).isValid())
                            note (words::merging::takenHereMovedThere (describeClash (theirs, {})));
                    }

                    continue;
                }

                if (ours.isValid() && theirs.isValid())
                {
                    merge (inBase, ours, theirs);

                    // Values set back to their defaults, some on each side, can leave none: the song keeps no VALUES without
                    // values (model/mixer/internal/Mixer.h: setDeviceValue(), and modulation's writers of its own values).
                    if (ours.hasType (schema::VALUES) && ours.getNumProperties() == 0 && ours.getNumChildren() == 0)
                    {
                        r.removeChild (ours);
                        keyed.erase (name);
                    }
                }
                else if (ours.isValid())
                {
                    // Somewhere else there (a clip moved onto another track), it isn't taken away: the line it went to there
                    // takes it from here, as it is here, and without that line it stays, rather than be on neither. Taken
                    // away there: it goes, unless it changed here.
                    const auto movedThere = canMove (ours) && findItem (theirItems, name).isValid();

                    if (! movedThere && holdTheSame (inBase, ours))
                    {
                        r.removeChild (ours);
                        keyed.erase (name);
                    }
                    else if (! movedThere)
                    {
                        note (words::merging::changedHereTakenThere (describeClash (ours, {})));
                    }
                }
                else if (auto mine = theirs.isValid() ? findOurs (theirs) : ElementTree(); mine.isValid())
                {
                    // Somewhere else here, where this side moved it: what changed there goes to it there.
                    if (! holdTheSame (inBase, theirs))
                        merge (inBase, mine, theirs);
                }
                else if (theirs.isValid() && ! holdTheSame (inBase, theirs))
                {
                    // Taken away here, changed there: back, as it changed.
                    keyed[name] = addTheirs (r, theirs, keyed);
                    note (words::merging::takenHereChangedThere (describeClash (theirs, {})));
                }
                else if (! theirs.isValid() && canMove (inBase) && findOurs (inBase).isValid() && ! findItem (theirItems, name).isValid())
                {
                    // Moved somewhere else here, and taken away there: it stays where this side moved it, with a note.
                    note (words::merging::movedHereTakenThere (describeClash (inBase, {})));
                }
            }

            // Children without keys (a clip's controller events), as a whole, kind by kind.
            for (const auto& [type, theirList] : ct.lists)
            {
                const auto empty = std::vector<ElementTree>();
                const auto& baseList = cb.lists.count (type) > 0 ? cb.lists.at (type) : empty;
                const auto& ourList = cr.lists.count (type) > 0 ? cr.lists.at (type) : empty;

                if (listsHoldTheSame (theirList, baseList) || listsHoldTheSame (ourList, theirList))
                    continue;

                if (listsHoldTheSame (ourList, baseList))
                {
                    for (const auto& child : ourList)
                        r.removeChild (child);

                    for (const auto& child : theirList)
                        r.appendChild (child.createCopy());
                }
                else
                {
                    note (words::merging::changedOnBoth (type.toLowerCase()));
                }
            }

            mergeOrders (b, r, t, keyed, withTracks);
        }

        // Each order (a chain's devices, sends, modulators...): the other side's moves, where this side made none.
        static void mergeOrders (const ElementTree& b, ElementTree r, const ElementTree& t,
                                 const std::map<juce::String, ElementTree>& keyed, bool withTracks)
        {
            std::set<juce::String> groups;

            for (const auto child : t)
                if (const auto group = schema::getOrderGroup (child.getType());
                    group.isNotEmpty() && (withTracks || ! child.hasType (schema::TRACK)))
                    groups.insert (group);

            for (const auto& group : groups)
            {
                const auto orderOf = [&group] (const ElementTree& tree, const std::function<bool (const juce::String&)>& include)
                {
                    juce::StringArray order;

                    for (const auto child : tree)
                        if (schema::getOrderGroup (child.getType()) == group && include (keyOf (child)))
                            order.add (keyOf (child));

                    return order;
                };

                // The children all three have, in each one's order.
                const auto inAll = [&] (const juce::String& name)
                {
                    const auto has = [&name] (const ElementTree& tree)
                    {
                        for (const auto child : tree)
                            if (keyOf (child) == name)
                                return true;

                        return false;
                    };

                    return has (b) && has (r) && has (t);
                };

                const auto orderBase = orderOf (b, inAll), orderOurs = orderOf (r, inAll), orderTheirs = orderOf (t, inAll);

                if (orderTheirs == orderBase || orderOurs != orderBase)
                    continue;

                // Theirs, with what it added: each in turn after the one before it there.
                const auto all = orderOf (t, [&keyed] (const juce::String& name) { return keyed.count (name) > 0; });

                for (int i = 1; i < all.size(); ++i)
                {
                    const auto previous = keyed.find (all[i - 1]), child = keyed.find (all[i]);

                    if (previous == keyed.end() || child == keyed.end() || previous->second.getParent() != r
                        || child->second.getParent() != r)
                        continue;

                    auto from = r.indexOf (child->second), to = r.indexOf (previous->second) + 1;

                    if (from < to)
                        --to;

                    if (from != to)
                        r.moveChild (from, to);
                }
            }
        }
    };

    // The automation of a line's devices, curve by curve, each a whole.
    void mergeCurves (const ElementTree& base, ElementTree song, const ElementTree& theirs, const std::set<std::uint64_t>& devices,
                      Merger& merger)
    {
        const auto curvesOf = [&devices] (const ElementTree& tree)
        {
            std::map<juce::String, ElementTree> curves;

            for (const auto curve : tree.getChildWithName (schema::AUTOMATION))
                if (curve.hasType (schema::CURVE) && devices.count (readID (curve.getValue (schema::curveDevice))) > 0)
                    curves.emplace (keyOf (curve), curve);

            return curves;
        };

        const auto baseCurves = curvesOf (base), ourCurves = curvesOf (song), theirCurves = curvesOf (theirs);
        std::set<juce::String> names;

        for (const auto* curves : { &baseCurves, &ourCurves, &theirCurves })
            for (const auto& [name, curve] : *curves)
                names.insert (name);

        if (names.empty())
            return;

        auto automation = song.getChildWithName (schema::AUTOMATION);

        if (! automation.isValid())
        {
            automation = ElementTree (schema::AUTOMATION);
            song.appendChild (automation);
        }

        auto keyed = ourCurves;

        for (const auto& name : names)
        {
            const auto find = [&name] (const std::map<juce::String, ElementTree>& curves)
            {
                const auto found = curves.find (name);
                return found != curves.end() ? found->second : ElementTree();
            };

            merger.mergeWhole (automation, find (baseCurves), find (ourCurves), find (theirCurves), keyed);
        }
    }

    // Where the other side's tracks went (into another folder, another place), where this side moved none of them: the tracks
    // all three have, by their folders and places. Whether this side moved any is told by its own song (ours), as the merge
    // itself moves tracks in the result (song): out of a folder the other side took away.
    void mergeTrackOrder (const ElementTree& base, const ElementTree& ours, ElementTree song, const ElementTree& theirs)
    {
        const auto placesOf = [] (const ElementTree& tree, const std::set<std::uint64_t>& only)
        {
            std::vector<std::pair<std::uint64_t, std::uint64_t>> places; // folder (0 for none), track

            for (const auto& track : getTrackElements (tree))
                if (const auto id = readID (track.getValue (schema::trackID)); only.count (id) > 0)
                    places.emplace_back (
                        track.getParent().hasType (schema::TRACK) ? readID (track.getParent().getValue (schema::trackID)) : 0, id);

            return places;
        };

        std::set<std::uint64_t> inBase, inAll, inOurs;

        for (const auto& track : getTrackElements (base))
            inBase.insert (readID (track.getValue (schema::trackID)));

        for (const auto& track : getTrackElements (song))
            if (const auto id = readID (track.getValue (schema::trackID)); inBase.count (id) > 0 && findTrack (theirs, id).isValid())
                inAll.insert (id);

        for (const auto& track : getTrackElements (ours))
            if (const auto id = readID (track.getValue (schema::trackID)); inAll.count (id) > 0)
                inOurs.insert (id);

        if (placesOf (theirs, inAll) == placesOf (base, inAll) || placesOf (ours, inOurs) != placesOf (base, inOurs))
            return;

        // Each track the other side placed, after the track before it there, in its folder there.
        for (const auto& track : getTrackElements (theirs))
        {
            const auto id = readID (track.getValue (schema::trackID));

            if (inAll.count (id) == 0)
                continue;

            auto live = findTrack (song, id);
            auto parent = findTrackParent (song, track.getParent());

            if (live.getParent() != parent)
            {
                live.getParent().removeChild (live);
                parent.addChild (live, -1);
            }

            auto index = 0;

            for (auto before = track.getSibling (-1); before.isValid(); before = before.getSibling (-1))
            {
                if (const auto found = parent.indexOf (findTrack (song, readID (before.getValue (schema::trackID)))); found >= 0)
                {
                    index = found + 1;
                    break;
                }
            }

            if (const auto current = parent.indexOf (live); current != index && current != index - 1)
                parent.moveChild (current, current < index ? index - 1 : index);
        }
    }

    // Where both sides changed clips of a track: their beats, for a note that a merge can't hear whether they go together.
    juce::String findClipsChangedOnBoth (const ElementTree& base, const ElementTree& ours, const ElementTree& theirs)
    {
        const auto changedRanges = [&base] (const ElementTree& side)
        {
            std::vector<juce::Range<double>> ranges;
            std::map<juce::String, ElementTree> baseClips;

            for (const auto clip : base)
                if (clip.hasType (schema::CLIP))
                    baseClips.emplace (keyOf (clip), clip);

            const auto add = [&ranges] (const ElementTree& clip)
            {
                const auto start = (double) clip.getValue (schema::clipStart);
                ranges.push_back ({ start, start + juce::jmax (1.0, (double) clip.getValue (schema::clipLength)) });
            };

            for (const auto clip : side)
            {
                if (! clip.hasType (schema::CLIP))
                    continue;

                const auto found = baseClips.find (keyOf (clip));

                if (found == baseClips.end() || ! holdTheSame (found->second, clip))
                    add (clip);

                if (found != baseClips.end())
                    baseClips.erase (found);
            }

            for (const auto& [name, clip] : baseClips) // taken away
                add (clip);

            return ranges;
        };

        for (const auto& a : changedRanges (ours))
            for (const auto& b : changedRanges (theirs))
                if (const auto both = a.getIntersectionWith (b); ! both.isEmpty())
                {
                    // The whole beats that hold it, counted from 1; a hundredth past a beat's line is still on it.
                    constexpr double onTheLine = 0.01;
                    const auto from = std::floor (both.getStart() + onTheLine), to = std::ceil (both.getEnd() - onTheLine);
                    return words::merging::clipsChangedOnBoth (juce::String (roundToNearestInt (from) + 1),
                                                               juce::String (roundToNearestInt (to) + 1));
                }

        return {};
    }

    // A song's clips in alias groups (schema::clipLink), by their groups, each group's in the song's order.
    void collectLinkedClips (const ElementTree& tree, std::map<std::uint64_t, std::vector<ElementTree>>& groups)
    {
        for (const auto child : tree)
        {
            if (child.hasType (schema::CLIP))
            {
                if (child.hasProperty (schema::clipLink))
                    groups[readID (child.getValue (schema::clipLink))].push_back (child);
            }
            else if (child.hasType (schema::TRACKS) || child.hasType (schema::TRACK))
            {
                collectLinkedClips (child, groups);
            }
        }
    }

    // An audio clip of an alias group given what its group's keeper shares with it (AudioClips.h: shareTheSound(): its file,
    // tempo, pitch, direction and warp markers), as it is given the keeper's notes: an alias one side added, which kept the
    // file the group played there, plays the one the other side located anew; and a clash in one of those properties of its
    // own is the keeper's, which has it too (on each side the group held the same), and is listed once, for the keeper.
    void keepSharedSound (Merging& result, const ElementTree& keeper, ElementTree clip)
    {
        if (! isAudioState (keeper) || ! isAudioState (clip))
            return;

        const auto path = getPath (clip);
        std::erase_if (result.clashes,
                       [&path] (const MergeClash& clash) { return clash.path == path && isSharedInAliasGroup (clash.property); });

        giveSharedSound (keeper, clip);
    }

    // Each alias group of the merged song holding together: its clips' notes and controllers' values are one thing, which
    // the merge treats as one, and so is what audio clips of a group share (keepSharedSound()). They are its keeper's:
    // the first clip of the group, in the song's order, that the parting and
    // both sides all hold in that group, whose own were merged three ways, each side's edits in (on each side the group held
    // the same, so an edit made there through any of its clips reached the keeper too); failing that, the first both sides
    // hold in it, the first both sides hold at all (a clip one side linked to a new alias), or the first. Every other clip of
    // the group takes the keeper's (an alias one side added gets what the other side changed), and a clash in them is the
    // keeper's alone. A group left with one clip (its other clips deleted on one side) loses its link, as deleting a clip
    // unlinks the last one of its group. The IDs given anew to notes (renumbered, by the clip's group) stay right: the
    // keeper's notes are every clip's.
    void keepAliasGroups (Merging& result, const ElementTree& base, const ElementTree& ours, const ElementTree& theirs)
    {
        std::map<std::uint64_t, std::vector<ElementTree>> groups;
        collectLinkedClips (result.song, groups);

        if (groups.empty())
            return;

        std::map<std::uint64_t, ElementTree> baseClips, ourClips, theirClips;
        collectClips (base, baseClips);
        collectClips (ours, ourClips);
        collectClips (theirs, theirClips);

        for (auto& group : groups)
        {
            const auto groupLink = group.first;
            auto& clips = group.second;

            if (clips.size() == 1)
            {
                clips.front().removeProperty (schema::clipLink);
                continue;
            }

            // Whether a song holds the clip (its ID), in this group or at all.
            const auto holds = [groupLink] (const std::map<std::uint64_t, ElementTree>& songClips, const ElementTree& clip, bool inGroup)
            {
                const auto found = songClips.find (readID (clip.getValue (schema::clipID)));

                return found != songClips.end()
                       && (! inGroup
                           || (found->second.hasProperty (schema::clipLink)
                               && readID (found->second.getValue (schema::clipLink)) == groupLink));
            };

            const auto findFirst = [&clips] (const std::function<bool (const ElementTree&)>& is)
            {
                for (const auto& clip : clips)
                    if (is (clip))
                        return clip;

                return ElementTree();
            };

            auto keeper =
                findFirst ([&] (const ElementTree& clip)
                           { return holds (baseClips, clip, true) && holds (ourClips, clip, true) && holds (theirClips, clip, true); });

            if (! keeper.isValid())
                keeper =
                    findFirst ([&] (const ElementTree& clip) { return holds (ourClips, clip, true) && holds (theirClips, clip, true); });

            if (! keeper.isValid())
                keeper =
                    findFirst ([&] (const ElementTree& clip) { return holds (ourClips, clip, false) && holds (theirClips, clip, false); });

            if (! keeper.isValid())
                keeper = clips.front();

            for (auto& clip : clips)
            {
                if (clip == keeper)
                    continue;

                // A clash in what the clip holds (a note's value) is the keeper's, whose events it now holds.
                const auto step = keyOf (clip);
                std::erase_if (result.clashes,
                               [&step] (const MergeClash& clash)
                               {
                                   const auto at = clash.path.indexOf (step);
                                   return at >= 0 && at < clash.path.size() - 1;
                               });

                giveClipEvents (keeper, clip);
                keepSharedSound (result, keeper, clip);
            }
        }
    }

    //==============================================================================
    Merging mergeElements (const ElementTree& base, const ElementTree& ours, const ElementTree& theirs,
                           const std::vector<SongChange>& lines, const std::function<std::uint64_t()>& makeID)
    {
        // Every line the other side changed: its tracks (the other side's IDs), the master's (its ID there) and the song's own.
        std::set<std::uint64_t> lineTracks;
        std::optional<std::uint64_t> masterLine;
        auto songOwn = false;

        for (const auto& line : lines)
        {
            if (line.where == SongChange::Where::song)
                songOwn = true;
            else if (line.where == SongChange::Where::master)
                masterLine = line.trackID;
            else
                lineTracks.insert (line.trackID);
        }

        Merging result;
        result.song = ours.createCopy();
        leaveOutUnknownAtRoot (result.song);

        // New IDs past every ID either side holds: the other side may have counted further than this one.
        const auto floor = juce::jmax (findNextID (theirs), findNextID (ours));
        const std::function<std::uint64_t()> makeNewID = [&makeID, floor]
        {
            auto id = makeID();

            while (id < floor)
                id = makeID();

            return id;
        };

        const auto renumbered = renumberAdditions (base, ours, theirs, makeNewID);
        const auto& other = renumbered.song;

        // What it gave anew, which its commit keeps.
        for (const auto& [from, to] : renumbered.ids)
            result.renumbered.push_back ({ {}, from, to });

        for (const auto& [note, to] : renumbered.noteIDs)
            result.renumbered.push_back ({ note.first, note.second, to });

        // What can be somewhere else on one side than in the base, for each side's moves to be told from what it took away and
        // added: no item is in the result twice.
        Items baseItems, theirItems, ourItems;
        collectMovable (base, baseItems);
        collectMovable (other, theirItems);
        collectMovable (result.song, ourItems);

        // The lines' tracks in the other side's order, top to bottom, so that a folder it added is here before the tracks it
        // added in it, which go into it; then those it took away, and the master, by their IDs (the master by its ID there).
        // Each with the ID its line names (the other side's; the base's for a track the other side took away), which a track
        // the merge gave a new ID (renumberAdditions()) keeps for its clashes, as they are on its line (VersionsModel.cpp:
        // isOnLine()).
        std::set<std::uint64_t> wanted;
        std::map<std::uint64_t, std::uint64_t> lineIDs; // each line's track's ID here, to its line's

        for (const auto requested : lineTracks)
        {
            const auto found = renumbered.ids.find (requested);
            const auto id = found != renumbered.ids.end() ? found->second : requested;
            wanted.insert (id);
            lineIDs[id] = requested;
        }

        struct Line
        {
            std::uint64_t id = 0, lineID = 0;
            bool isMaster = false;
        };

        const auto lineOf = [&lineIDs] (std::uint64_t id) { return Line { .id = id, .lineID = lineIDs.at (id) }; };
        std::vector<Line> tracks;

        for (const auto& track : getTrackElements (other))
            if (const auto id = readID (track.getValue (schema::trackID)); wanted.erase (id) > 0)
                tracks.push_back (lineOf (id));

        std::vector<Line> left;

        for (const auto id : wanted)
            left.push_back (lineOf (id));

        if (masterLine.has_value())
            left.push_back ({ .id = *masterLine, .lineID = *masterLine, .isMaster = true });

        std::stable_sort (left.begin(), left.end(), [] (const Line& x, const Line& y) { return x.id < y.id; });
        tracks.insert (tracks.end(), left.begin(), left.end());
        const TrackNamesIn namesBefore (base), namesThere (other);

        for (const auto& each : tracks)
        {
            const auto id = each.id;

            if (each.isMaster)
            {
                // The master, one in every song, matched by its type, whatever its ID on each side (findTrack()): its changes
                // there merged into this side's, which keeps its ID (Merger::mergeProperties()). Its clashes are on its line,
                // by its ID there (VersionsModel.cpp: isOnLine()).
                const auto b = base.getChildWithName (schema::MASTER), t = other.getChildWithName (schema::MASTER);
                auto o = result.song.getChildWithName (schema::MASTER);
                Merger merger { result, trackNames::master, each.lineID, baseItems, theirItems, ourItems };

                auto devices = getAutomatableIDs (b);
                devices.merge (getAutomatableIDs (t));
                devices.merge (getAutomatableIDs (o));

                if (b.isValid() && t.isValid() && o.isValid())
                    merger.merge (b, o, t, false);

                mergeCurves (base, result.song, other, devices, merger);
                continue;
            }

            const auto b = findTrack (base, id), t = findTrack (other, id);
            auto o = findTrack (result.song, id);
            Merger merger { result,  t.isValid() ? namesThere.getName (t) : namesBefore.getName (b), each.lineID, baseItems, theirItems,
                            ourItems };

            auto devices = getAutomatableIDs (b);
            devices.merge (getAutomatableIDs (t));
            devices.merge (getAutomatableIDs (o));

            if (! b.isValid() && t.isValid() && ! o.isValid())
            {
                // Added there: here too, after the track before it there, with the tracks in it this side hasn't; what it holds
                // that this side has somewhere else (a clip moved onto it there) is this side's.
                merger.takeOurs (addTrackCopy (result.song, t));
            }
            else if (b.isValid() && ! t.isValid() && o.isValid())
            {
                // Taken away there: it goes, unless it changed here, by this side's own song (the merge may have taken from it
                // already what went somewhere else there). The tracks in it, a folder's, are lines of their own, and stay.
                const auto mine = findTrack (ours, id);

                if (holdTheSameOwn (b, mine.isValid() ? mine : o))
                    removeTrackOwn (o);
                else
                    merger.note (words::merging::trackChangedHereTakenThere);
            }
            else if (b.isValid() && t.isValid() && o.isValid())
            {
                merger.merge (b, o, t, false);

                if (const auto both = findClipsChangedOnBoth (b, findTrack (ours, id), t); both.isNotEmpty())
                    merger.note (both);
            }
            else if (b.isValid() && t.isValid() && ! holdTheSameOwn (b, t))
            {
                // Taken away here, changed there: back, where it is there, without the tracks in it that this side has somewhere
                // (a folder ungrouped here), and without what this side moved out of it, which stays where this side put it.
                merger.takeOurs (addTrackCopy (result.song, t));
                merger.note (words::merging::trackTakenHereChangedThere);
            }

            mergeCurves (base, result.song, other, devices, merger);
        }

        if (songOwn)
        {
            Merger merger { result, words::names::song, 0, baseItems, theirItems, ourItems };
            merger.mergeProperties (base, result.song, other);

            // Its tempo map's tempos and time signatures, its sections, its chord lane, the key set last and its MIDI links, by
            // their controllers, each whole (a second link of a parameter, one from each side, goes as the merge is applied:
            // forgetWhatNamesTheGone()).
            for (const auto* type : { &schema::TEMPOMAP, &schema::SECTIONS, &schema::CHORDLANE, &schema::LASTKEY, &schema::MIDILINKS })
            {
                const auto b = base.getChildWithName (*type), t = other.getChildWithName (*type);
                auto o = result.song.getChildWithName (*type);
                auto keyed = std::map<juce::String, ElementTree> {};

                if (mergesWhole (b.isValid() ? b : t.isValid() ? t : o))
                {
                    if (o.isValid())
                        keyed.emplace (keyOf (o), o);

                    merger.mergeWhole (result.song, b, o, t, keyed);
                }
                else if (t.isValid() && ! o.isValid())
                {
                    result.song.appendChild (t.createCopy());
                }
                else if (t.isValid() && o.isValid())
                {
                    merger.merge (b.isValid() ? b : ElementTree (*type), o, t);
                }
            }

            mergeTrackOrder (base, ours, result.song, other);
        }

        // Last, once every line's clips are where the merge puts them and each clip's notes were merged: a group's notes are its
        // keeper's, by the other side's song as renumbered (its clips' IDs and links as this side's), whose notes' IDs given anew
        // (result.renumbered, recorded above by the clip's group) the keeper holds and every clip of its group takes.
        keepAliasGroups (result, base, ours, other);
        return result;
    }
} // namespace

void setMergeReference (MergeReference reference)
{
    mergeReference.store (reference);
}

MergeReference getMergeReference() noexcept
{
    return mergeReference.load();
}

MergeWritten writeForMerge (const std::optional<SongState>& base, const SongState& ours, const SongState& theirs)
{
    return { base.has_value() ? writeElementTree (*base) : ElementTree (schema::PHAZITE), writeElementTree (ours),
             writeElementTree (theirs) };
}

MergedElements mergeElementTrees (const ElementTree& base, const ElementTree& ours, const ElementTree& theirs,
                                  const std::vector<SongChange>& lines, const std::function<std::uint64_t()>& makeID)
{
    return mergeElements (base, ours, theirs, lines, makeID);
}

namespace
{
    // The three states as written for the merge (the caller's, else written here: writeForMerge()), merged, and the merged
    // song read back into a state where it is wanted; in the tests, the merged tree checked before it is read, and the whole
    // compared with the merge of their trees.
    MergeResult mergeStates (const std::optional<SongState>& base, const SongState& ours, const SongState& theirs,
                             const std::vector<SongChange>& lines, bool linesGiven, const std::function<std::uint64_t()>& makeID,
                             const MergeWritten* given, MergeWants wants)
    {
        const auto written = given != nullptr ? *given : writeForMerge (base, ours, theirs);

        // The IDs makeID gave, in order, for the tests' comparison alone.
        const auto reference = getMergeReference();
        std::vector<std::uint64_t> idsMade;
        const std::function<std::uint64_t()> counted = [&makeID, &idsMade]
        {
            idsMade.push_back (makeID());
            return idsMade.back();
        };

        auto merging = mergeElements (written.base, written.ours, written.theirs, lines, reference != nullptr ? counted : makeID);

        MergeCall call { .base = base.has_value() ? &*base : nullptr,
                         .ours = &ours,
                         .theirs = &theirs,
                         .lines = linesGiven ? &lines : nullptr,
                         .written = &written,
                         .writtenGiven = given != nullptr,
                         .idsMade = &idsMade,
                         .merged = &merging.song,
                         .wants = wants };

        if (reference != nullptr)
            reference (call); // the merge's own tree, before any reader reads it

        MergeResult result;

        if (wants == MergeWants::wholeSong)
            result.song = readElementTree (merging.song);

        result.clashes = std::move (merging.clashes);
        result.notes = std::move (merging.notes);
        result.renumbered = std::move (merging.renumbered);

        if (reference != nullptr)
        {
            call.result = &result;
            reference (call);
        }

        return result;
    }
} // namespace

MergeResult mergeSongs (const SongState& base, const SongState& ours, const SongState& theirs, const std::function<std::uint64_t()>& makeID)
{
    return mergeStates (base, ours, theirs, findChanges (base, theirs), false, makeID, nullptr, MergeWants::wholeSong);
}

MergeResult mergeSongs (const std::optional<SongState>& base, const SongState& ours, const SongState& theirs,
                        const std::vector<SongChange>& lines, const std::function<std::uint64_t()>& makeID, const MergeWritten* written)
{
    return mergeStates (base, ours, theirs, lines, true, makeID, written, MergeWants::wholeSong);
}

MergeClashes findMergeClashes (const std::optional<SongState>& base, const SongState& ours, const SongState& theirs,
                               const std::vector<SongChange>& lines, const std::function<std::uint64_t()>& makeID,
                               const MergeWritten* written)
{
    auto merged = mergeStates (base, ours, theirs, lines, true, makeID, written, MergeWants::clashesAlone);
    return { .clashes = std::move (merged.clashes), .notes = std::move (merged.notes), .renumbered = std::move (merged.renumbered) };
}

void translateIDs (const ElementTree& song, const std::vector<RenumberedID>& renumbered)
{
    CopiedIDs items;
    std::map<std::pair<juce::String, std::uint64_t>, std::uint64_t> notes;

    for (const auto& id : renumbered)
    {
        if (id.clip.isEmpty())
            items[id.from] = id.to;
        else
            notes[{ id.clip, id.from }] = id.to;
    }

    if (items.empty() && notes.empty())
        return;

    // Items first, what holds an ID and what names one, so that a clip's alias group is numbered as this side's; then each
    // clip's notes, by that group.
    const std::function<void (const ElementTree&)> translateItems = [&] (const ElementTree& tree)
    {
        for (auto child : tree)
        {
            for (int i = 0; i < child.getNumProperties(); ++i)
            {
                const auto property = child.getPropertyName (i);

                if ((schema::holdsID (child.getType(), property) && ! child.hasType (schema::NOTE))
                    || schema::namesID (child.getType(), property))
                    if (const auto found = items.find (readID (child.getValue (property))); found != items.end())
                        child.setProperty (property, writeIDLike (child.getValue (property), found->second));
            }

            translateItems (child);
        }
    };

    const std::function<void (const ElementTree&)> translateNotes = [&] (const ElementTree& tree)
    {
        for (auto child : tree)
        {
            if (! child.hasType (schema::CLIP))
            {
                translateNotes (child);
                continue;
            }

            const auto group = getNoteGroup (child);

            for (auto note : child)
                if (note.hasType (schema::NOTE))
                    if (const auto found = notes.find ({ group, readID (note.getValue (schema::noteID)) }); found != notes.end())
                        note.setProperty (schema::noteID, (juce::int64) found->second);
        }
    };

    translateItems (song);
    translateNotes (song);
}

std::vector<RenumberedID> findLatestWords (const std::vector<RenumberedID>& recorded)
{
    // The later record's word for each ID; then, left out, what isn't one to one: an ID 0, and every ID two IDs were given.
    std::map<std::pair<juce::String, std::uint64_t>, std::uint64_t> latest;

    for (const auto& id : recorded)
        latest[{ id.clip, id.from }] = id.to;

    std::map<std::pair<juce::String, std::uint64_t>, int> targets;

    for (const auto& [from, to] : latest)
        ++targets[{ from.first, to }];

    std::vector<RenumberedID> words;

    for (const auto& [from, to] : latest)
        if (from.second != 0 && to != 0 && targets[{ from.first, to }] == 1)
            words.push_back ({ from.first, from.second, to });

    return words;
}

bool areOneToOne (const std::vector<RenumberedID>& ids)
{
    std::set<std::pair<juce::String, std::uint64_t>> froms, tos;

    for (const auto& id : ids)
        if (id.from == 0 || id.to == 0 || ! froms.insert ({ id.clip, id.from }).second || ! tos.insert ({ id.clip, id.to }).second)
            return false;

    return true;
}

PluginParameterValues translateKnobs (PluginParameterValues knobs, const std::vector<RenumberedID>& renumbered)
{
    CopiedIDs items;

    for (const auto& id : renumbered)
        if (id.clip.isEmpty())
            items[id.from] = id.to;

    PluginParameterValues translated;

    for (auto& [device, values] : knobs)
    {
        const auto to = items.find (device);
        translated[to != items.end() ? to->second : device] = std::move (values);
    }

    return translated;
}

Translation findTranslation (const ElementTree& base, const ElementTree& theirs, const std::vector<RenumberedID>& recorded,
                             const std::function<std::uint64_t()>& makeID, const std::vector<RenumberedID>& crossed)
{
    // What was recorded, the later merge's word for an ID over an earlier's, without what isn't one to one (a record of a
    // history another wrote, damaged), which would make two items one.
    CopiedIDs items;
    std::map<std::pair<juce::String, std::uint64_t>, std::uint64_t> notes;

    for (const auto& id : findLatestWords (recorded))
    {
        if (id.clip.isEmpty())
            items[id.from] = id.to;
        else
            notes[{ id.clip, id.from }] = id.to;
    }

    // The items' IDs the parting holds, alone: what the other line made since is no item a merge numbered. Of the other
    // side's, not those it was translated to first (crossed), each the item this side has under that ID already.
    std::set<std::uint64_t> held, inEither, theirIDs;
    collectIDs (base, held);
    collectIDs (base, inEither);
    collectIDs (theirs, theirIDs);
    std::set<std::pair<juce::String, std::uint64_t>> crossedTo;

    for (const auto& id : crossed)
        crossedTo.insert ({ id.clip, id.to });

    for (const auto id : theirIDs)
        if (crossedTo.count ({ {}, id }) == 0)
            inEither.insert (id);

    std::erase_if (items, [&held] (const auto& entry) { return held.count (entry.first) == 0; });

    Translation result;
    std::set<std::uint64_t> targets;

    for (const auto& [from, to] : items)
        targets.insert (to);

    for (const auto id : inEither)
        if (targets.count (id) > 0 && items.count (id) == 0)
            result.givenAnew.push_back ({ {}, id, makeID() });

    for (const auto& id : result.givenAnew)
        items[id.from] = id.to;

    // The notes, by their clips' groups as the songs are numbered once their items are translated (getNoteGroup()).
    using NoteKey = std::pair<juce::String, std::uint64_t>;

    const auto collectNotes = [&items] (const ElementTree& song, std::set<NoteKey>& found)
    {
        const auto translated = [&items] (const juce::var& value)
        {
            const auto id = readID (value);
            const auto to = items.find (id);
            return juce::String ((juce::uint64) (to != items.end() ? to->second : id));
        };

        std::map<std::uint64_t, ElementTree> clips;
        collectClips (song, clips);

        for (const auto& [id, clip] : clips)
        {
            // not user text: the group's key, as getNoteGroup() makes it
            const auto group = clip.hasProperty (schema::clipLink)
                                   ? "link " + translated (clip.getValue (schema::clipLink)) // not user text: as above
                                   : "clip " + translated (clip.getValue (schema::clipID));  // not user text: as above

            for (const auto& note : clip)
                if (note.hasType (schema::NOTE))
                    found.insert ({ group, readID (note.getValue (schema::noteID)) });
        }
    };

    std::set<NoteKey> heldNotes, notesInEither, theirNotes;
    collectNotes (base, heldNotes);
    collectNotes (base, notesInEither);
    collectNotes (theirs, theirNotes);

    // The notes the other side's song was translated to first, keyed by their clips as these songs are numbered then: as
    // translated here.
    std::set<NoteKey> notesCrossedTo;

    for (const auto& id : crossed)
    {
        if (const auto space = id.clip.lastIndexOfChar (' '); space >= 0)
        {
            const auto to = items.find ((std::uint64_t) id.clip.substring (space + 1).getLargeIntValue());
            notesCrossedTo.insert (
                { to != items.end() ? id.clip.substring (0, space + 1) + juce::String ((juce::uint64) to->second) : id.clip, id.to });
        }
    }

    for (const auto& note : theirNotes)
        if (notesCrossedTo.count (note) == 0)
            notesInEither.insert (note);
    std::erase_if (notes, [&heldNotes] (const auto& entry) { return heldNotes.count (entry.first) == 0; });

    std::set<NoteKey> noteTargets;

    for (const auto& [note, to] : notes)
        noteTargets.insert ({ note.first, to });

    std::vector<RenumberedID> notesGivenAnew;

    for (const auto& note : notesInEither)
        if (noteTargets.count (note) > 0 && notes.count (note) == 0)
            notesGivenAnew.push_back ({ note.first, note.second, makeID() });

    for (const auto& id : notesGivenAnew)
        notes[{ id.clip, id.from }] = id.to;

    result.givenAnew.insert (result.givenAnew.end(), notesGivenAnew.begin(), notesGivenAnew.end());

    for (const auto& [from, to] : items)
        result.all.push_back ({ {}, from, to });

    for (const auto& [note, to] : notes)
        result.all.push_back ({ note.first, note.second, to });

    return result;
}

ElementTree findByPath (const ElementTree& song, const juce::StringArray& path)
{
    auto element = song;

    for (const auto& step : path)
    {
        ElementTree next;

        for (const auto& child : element)
        {
            if (keyOf (child) == step)
            {
                next = child;
                break;
            }
        }

        if (! next.isValid())
            return {};

        element = next;
    }

    return element;
}
} // namespace phazite
