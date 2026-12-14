// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ApplySong.h"
#include "internal/AreaClashes.h"
#include "internal/SongDiff.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/CurveValues.h"
#include "model/base/internal/DeviceStoreValue.h"
#include "model/base/internal/DevicesOutside.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementTree.h"
#include "model/base/internal/IDsHeld.h"
#include "model/base/internal/ModulationValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/SongHistory.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/TrackSwitchesValue.h"
#include "model/base/internal/TracksOutside.h"
#include "model/base/internal/TracksValue.h"
#include "model/chords/internal/Chords.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/mixer/internal/Mixer.h"
#include "model/mixer/internal/Sidechain.h"
#include "model/modulation/internal/Modulation.h"
#include "model/notes/NoteValues.h"
#include "model/notes/internal/Notes.h"
#include "model/plugins/internal/DeviceStore.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    // Which of an element's parts making it like another takes: what is counted, or everything (switching in place).
    enum class Taken
    {
        counted,
        everything
    };

    //==============================================================================
    // The comparison the tests make of every call (ApplySong.h: setApplyReference()): the form they compare with, and whether a
    // call is the comparison's own, which is told nothing and counts no store writes. The calls are the message thread's; the
    // flag is the thread's own all the same.
    std::atomic<ApplyReference> applyReference { nullptr };
    thread_local bool comparing = false;

    // A call told to the comparison before it changes anything, and after, with what it answered.
    class Told
    {
    public:
        Told (const Song& song, const ApplyCall& call)
        {
            if (const auto reference = applyReference.load(); reference != nullptr && ! comparing)
            {
                const juce::ScopedValueSetter<bool> inComparison (comparing, true);
                afterwards = reference (song, call);
            }
        }

        void tell (const Song& song, bool answered)
        {
            if (afterwards != nullptr)
            {
                const juce::ScopedValueSetter<bool> inComparison (comparing, true);
                afterwards (song, answered);
            }
        }

    private:
        std::function<void (const Song&, bool)> afterwards;
    };

    //==============================================================================
    // A stand-in's name as the elements of a song name one ("DEVICE:44": its type and key).
    juce::String nameOf (const StandIn& standIn)
    {
        return standIn.type.toString() + ":" + standIn.key;
    }

    // Whether a name in a stand-in's path ("TRACK:12") is of an element of this type, and of this ID where one is given.
    bool isNamed (const juce::String& name, const juce::Identifier& type, std::optional<std::uint64_t> id = std::nullopt)
    {
        const auto colon = name.indexOfChar (':');

        if (colon < 0 || name.substring (0, colon) != type.toString())
            return false;

        return ! id.has_value() || (std::uint64_t) name.substring (colon + 1).getLargeIntValue() == *id;
    }

    // Where a list of what the other song holds (its IDs, or its entries) and the stand-ins its version couldn't read among them
    // go together: each a place of the list (held) or a stand-in, in the order the other's elements had them. A stand-in's
    // place counts those of its order before it, stand-ins too, so that each put in at its place, in the order of their places,
    // lands where it was.
    struct Slot
    {
        std::size_t held = 0;
        const StandIn* standIn = nullptr;
    };

    std::vector<Slot> makeSlots (std::size_t heldCount, const std::vector<const StandIn*>& standIns)
    {
        std::vector<Slot> slots;
        slots.reserve (heldCount + standIns.size());

        for (std::size_t i = 0; i < heldCount; ++i)
            slots.push_back ({ i, nullptr });

        for (const auto* standIn : standIns)
        {
            const auto at = std::min ((std::size_t) std::max (0, standIn->place), slots.size());
            slots.insert (slots.begin() + (std::ptrdiff_t) at, Slot { 0, standIn });
        }

        return slots;
    }

    //==============================================================================
    // The other song as the passes read it: its state, and what its version couldn't read (StandIns.h), each where it was.
    // Its tracks in the order of their elements (each folder before the tracks in it, the stand-ins among them), each folder's
    // list of them, and the master; the stand-ins found by their parents. The names of the stand-ins (names) where the
    // passes take them (the whole song made like a version's, a line put back); none where the other is the same song in
    // place or a copy of the song, which never kept what stood in for what its version couldn't read by its name alone.
    class Other
    {
    public:
        struct Track
        {
            TrackID id {};
            TrackID folder {};                 // the folder it is in there; none for the track list and the master
            const StandIn* standIn = nullptr;  // where its version couldn't read it
            const TrackValue* value = nullptr; // as the other holds it; none for a stand-in
        };

        Other (const SongState& s, const StandIns& given, bool namesTaken)
            : state (s),
              standIns (given)
        {
            for (const auto& each : standIns.all)
            {
                if (each.path.isEmpty() && each.type == schema::MASTER.getName())
                    master.standIn = &each;

                if (namesTaken)
                    standInNames.insert (nameOf (each));
            }

            // A state without its master (none a version reads: the loader gives every song one) leaves the song's master whole,
            // as one whose master couldn't be read: its fields, its devices, its modulators, its switches and its view, by
            // every pass and the master's line.
            if (master.standIn == nullptr && ! state.tracks.master.id.isValid())
            {
                jassertfalse; // a state without its master: the song's master stays as it is
                master.standIn = &absentMaster;
            }

            master.id = master.standIn != nullptr ? TrackID::fromRaw (master.standIn->id) : state.tracks.master.id;
            master.value = master.standIn == nullptr && state.tracks.master.id.isValid() ? &state.tracks.master : nullptr;
            hasMaster = master.standIn != nullptr || master.value != nullptr;
            addList ({});

            // One allocation for all, in place of a node each: a line's restore makes one of these.
            byID.reserve (tracks.size());

            for (std::size_t i = 0; i < tracks.size(); ++i)
                byID.emplace_back (tracks[i].id.getRaw(), i);

            std::sort (byID.begin(), byID.end()); // by ID, then by place: the first of an ID first
        }

        const SongState& state;
        const StandIns& standIns;
        std::vector<Track> tracks;
        Track master;
        bool hasMaster = false;
        std::set<juce::String> standInNames;

        // What stands in for the master where the state has none (above).
        StandIn absentMaster { .type = schema::MASTER.getName() };

        // A track by its ID (the first of it), never the master, or nullptr.
        const Track* findTrack (TrackID id) const
        {
            const auto found = std::lower_bound (byID.begin(), byID.end(), id.getRaw(),
                                                 [] (const auto& entry, std::uint64_t raw) { return entry.first < raw; });
            return found != byID.end() && found->first == id.getRaw() ? &tracks[found->second] : nullptr;
        }

        // A folder's tracks there (the track list's for none), the stand-ins among them.
        const std::vector<TrackID>& getList (TrackID folder) const
        {
            static const std::vector<TrackID> none;
            const auto found = lists.find (folder.getRaw());
            return found != lists.end() ? found->second : none;
        }

        // The stand-ins whose parent is an element of this type (and of this ID, where one is given), of an order (StandIns.h:
        // orderOf()), by their places.
        std::vector<const StandIn*> findChildren (const juce::Identifier& parentType, std::optional<std::uint64_t> parentID,
                                                  const juce::String& order) const
        {
            std::vector<const StandIn*> found;

            for (const auto& each : standIns.all)
                if (! each.path.isEmpty() && isNamed (each.getParentName(), parentType, parentID)
                    && orderOf (parentType, each.type) == order)
                    found.push_back (&each);

            std::stable_sort (found.begin(), found.end(), [] (const StandIn* a, const StandIn* b) { return a->place < b->place; });
            return found;
        }

        std::vector<const StandIn*> findChildrenOfType (const juce::Identifier& parentType, std::optional<std::uint64_t> parentID,
                                                        const juce::Identifier& type) const
        {
            return findChildren (parentType, parentID, orderOf (parentType, type));
        }

        // Whether one of the song's own children stands in whole (a TEMPOMAP, an AUTOMATION...), and whether anything in it does.
        bool standsInWhole (const juce::Identifier& songChild) const
        {
            return std::any_of (standIns.all.begin(), standIns.all.end(),
                                [&songChild] (const StandIn& each) { return each.path.isEmpty() && each.type == songChild; });
        }

        bool holdsStandInIn (const juce::Identifier& songChild) const
        {
            return std::any_of (standIns.all.begin(), standIns.all.end(),
                                [&songChild] (const StandIn& each) { return each.isIn (songChild); });
        }

        // A track's clips there, in its order, each with the stand-in it is where its version couldn't read it.
        std::vector<std::pair<ClipID, const StandIn*>> getClips (const Track& track) const
        {
            std::vector<std::pair<ClipID, const StandIn*>> clips;

            if (track.standIn != nullptr)
                return clips;

            const auto* held = state.clips.tracks.find (track.id.getRaw());

            for (const auto& slot : makeSlots (held != nullptr ? held->size() : 0,
                                               findChildrenOfType (schema::TRACK.getName(), track.id.getRaw(), schema::CLIP.getName())))
                clips.emplace_back (slot.standIn != nullptr ? ClipID::fromRaw (slot.standIn->id) : (*held)[slot.held], slot.standIn);

            return clips;
        }

        // The other's notes of a clip it holds, none where it holds none.
        ClipNotes getNotes (ClipID clip) const
        {
            const auto* found = state.notes.find (clip);
            return found != nullptr ? *found : ClipNotes {};
        }

    private:
        std::map<std::uint64_t, std::vector<TrackID>> lists;     // by the folder's ID, the track list's under 0
        std::vector<std::pair<std::uint64_t, std::size_t>> byID; // each track's place in tracks by its ID, the first of an ID first

        void addList (TrackID folder)
        {
            const auto& parentType = folder.isValid() ? schema::TRACK.getName() : schema::TRACKS.getName();
            const auto parentID = folder.isValid() ? std::optional (folder.getRaw()) : std::nullopt;
            const auto* held = state.tracks.findList (folder);
            auto& list = lists[folder.getRaw()];

            for (const auto& slot :
                 makeSlots (held != nullptr ? held->size() : 0, findChildrenOfType (parentType, parentID, schema::TRACK.getName())))
            {
                Track track;
                track.folder = folder;

                if (slot.standIn != nullptr)
                {
                    track.id = TrackID::fromRaw (slot.standIn->id);
                    track.standIn = slot.standIn;
                }
                else
                {
                    track.id = (*held)[slot.held];
                    track.value = state.tracks.find (track.id);
                }

                list.push_back (track.id);
                tracks.push_back (track);

                if (track.value != nullptr && (track.value->isFolder() || state.tracks.findList (track.id) != nullptr))
                    addList (track.id);
            }
        }

        // Neither copied nor moved: the master may stand in by a member of its own (absentMaster), which a copy would point back at.
        Other (const Other&) = delete;
        Other (Other&&) = delete;
        Other& operator= (const Other&) = delete;
        Other& operator= (Other&&) = delete;
    };

    // The other song's count of IDs, as a song made of it would count: past its own count, every ID its state holds and every
    // ID what its version couldn't read held.
    std::uint64_t findNextID (const Other& other)
    {
        auto next = std::max (other.state.nextID, findLargestIDHeld (other.state) + 1);

        for (const auto& each : other.standIns.all)
            next = std::max (next, each.largestID + 1);

        return next;
    }

    // Whether the song holds a track (a folder, a return; not the master) of this ID, and whether it holds a folder of it, as
    // the tracks' area holds them (Tracks.h: findHeldTrack(): no element read).
    bool holdsTrack (const Song& song, TrackID id)
    {
        const auto held = findHeldTrack (song, id);
        return held.has_value() && ! held->isMaster();
    }

    bool holdsFolder (const Song& song, TrackID id)
    {
        const auto held = findHeldTrack (song, id);
        return held.has_value() && held->isFolder();
    }

    // A track's index in a folder's list of the song's (the top list for none), -1 where the list holds none of it.
    int findIndexIn (const SongTracks& tracks, TrackID folder, TrackID id)
    {
        if (const auto* list = tracks.findList (folder))
            for (size_t i = 0; i < list->size(); ++i)
                if ((*list)[i] == id)
                    return (int) i;

        return -1;
    }

    // The place a track goes in a folder's list of the song's (the top list for none: Tracks.h, setTrackPlace()), to be where
    // the other song has it among the tracks there (`there`: the other's track, in its folder's list there): right after the
    // nearest track before it there that the list holds, the track itself left out of the list; else first.
    int findTrackPlaceLike (const SongTracks& tracks, TrackID folder, TrackID track, const Other& other, const Other::Track& there)
    {
        const auto* list = tracks.findList (folder);

        if (list == nullptr)
            return 0;

        const auto& siblings = other.getList (there.folder);
        const auto self = std::find (siblings.begin(), siblings.end(), there.id);

        for (auto before = self; before != siblings.begin();)
        {
            const auto id = *--before;
            auto index = 0;

            for (const auto each : *list)
            {
                if (each == track)
                    continue;

                if (each == id)
                    return index + 1;

                ++index;
            }
        }

        return 0;
    }

    // A track's own fields (TracksValue.h: what writeTrackElementTree() writes of a TRACK's, or of the MASTER's) whose description
    // says they count as no change (Schema.h: isUncountedProperty()): what a pass of what is counted leaves as the song holds
    // them (keepUncounted()). Read from the descriptions, once: the properties a value with every field set writes, each asked.
    const std::vector<juce::Identifier>& getUncountedFields (bool master)
    {
        static const auto read = [] (bool ofMaster)
        {
            auto full = ofMaster ? TrackValue::makeMaster() : TrackValue {};
            full.id = TrackID::fromRaw (1);
            full.kind = ofMaster ? TrackValue::Kind::master : TrackValue::Kind::folder;
            full.name = juce::String ("Name"); // not user text: a value to find the fields by, never shown
            full.colour = TrackColourKey::blue;
            full.bus = true;
            full.volume = -1.0f;
            full.pan = 0.5f;
            full.fader = DeviceID::fromRaw (2);
            full.vca = DeviceID::fromRaw (3);
            full.key = Key {};
            full.input = "1";
            full.monitoring = TrackValue::Monitoring::always;
            full.padDevice = DeviceID::fromRaw (4);
            full.pad = 36;

            const auto element = writeTrackElementTree (full);
            std::vector<juce::Identifier> names;

            for (int i = 0; i < element.getNumProperties(); ++i)
                if (schema::isUncountedProperty (element.getType(), element.getPropertyName (i)))
                    names.push_back (element.getPropertyName (i));

            return names;
        };

        static const auto ofTracks = read (false), ofMaster = read (true);
        return master ? ofMaster : ofTracks;
    }

    // The other's value of a track with what it doesn't count (getUncountedFields(): none, as the descriptions stand) as the
    // song holds it, where what is counted is taken.
    void keepUncounted (TrackValue& theirs, const TrackValue& held, Taken taken)
    {
        if (taken != Taken::counted)
            return;

        const auto& names = getUncountedFields (theirs.isMaster());

        if (names.empty())
            return;

        const auto written = writeTrackElementTree (held);

        for (const auto& name : names)
            setTrackProperty (theirs, name, written.getValue (name));
    }

    //==============================================================================
    // Whether two numbers write the same text in the song (SongText.h: isSameValue()): alike but past the digits written,
    // which the song takes for the same, so that what arithmetic leaves past them (a length of 4.000000000000001 against
    // the other's 4) is no change.
    bool writeAlike (double a, double b)
    {
        return isSameValue (juce::var (a), juce::var (b));
    }

    // What an audio clip plays as the other song holds it, each number that writes as the song's clip writes it kept as the
    // song holds it (writeAlike()), its markers too, each by its place.
    ClipSound keepWhatWritesAlike (const ClipSound& held, ClipSound sound)
    {
        if (writeAlike (held.tempo, sound.tempo))
            sound.tempo = held.tempo;

        if (writeAlike (held.pitch, sound.pitch))
            sound.pitch = held.pitch;

        auto warps = immer::flex_vector<WarpValue>().transient();

        for (size_t i = 0; i < sound.warps.size(); ++i)
        {
            auto warp = sound.warps[i];

            if (i < held.warps.size())
            {
                if (writeAlike (held.warps[i].time, warp.time))
                    warp.time = held.warps[i].time;

                if (writeAlike (held.warps[i].playsAt, warp.playsAt))
                    warp.playsAt = held.warps[i].playsAt;
            }

            warps.push_back (warp);
        }

        sound.warps = warps.persistent();

        if (sound.warps == held.warps)
            sound.warps = held.warps; // the song's own, shared

        return sound;
    }

    // A clip's value as the other song holds it, each number that writes as the song's clip writes it kept as the song holds
    // it (writeAlike()).
    ClipValue keepWhatWritesAlike (const ClipValue& held, ClipValue value)
    {
        const auto keepBeats = [] (const auto& heldBeats, auto& beats)
        {
            if (writeAlike (heldBeats.inBeats(), beats.inBeats()))
                beats = heldBeats;
        };

        const auto keep = [] (auto heldNumber, auto& number)
        {
            if (writeAlike ((double) heldNumber, (double) number))
                number = heldNumber;
        };

        keepBeats (held.start, value.start);
        keepBeats (held.length, value.length);
        keepBeats (held.offset, value.offset);
        keep (held.fileStart, value.fileStart);
        keep (held.fileEnd, value.fileEnd);
        keep (held.gain, value.gain);
        keep (held.fadeIn.seconds, value.fadeIn.seconds);
        keep (held.fadeIn.bend, value.fadeIn.bend);
        keep (held.fadeOut.seconds, value.fadeOut.seconds);
        keep (held.fadeOut.bend, value.fadeOut.bend);
        keep (held.takeLength, value.takeLength);
        value.sound = keepWhatWritesAlike (held.sound, value.sound);
        return value;
    }

    //==============================================================================
    // The song's tracks' clips made like the other's in a pass of their own, once the rest of what is made like the other's
    // is (the tracks there, each where the other has it), through the clips' functions (model/arrangement/internal/Clips.h)
    // by the song and the clips' IDs and values (the song's clips' area: model/base/internal/SongValues.h). For each track it
    // makes like the other's: the clips the track holds that the other hasn't there taken away (or left for the track the
    // other has them on, or sent there); each the other holds there set as the other holds it (one on another track now is
    // moved, keeping what it is: its selection too) or added with its ID; and the track's clips put in the other's order.
    // Then each alias group given its notes as one value (Notes.h: setClipNotesValue()) and its audio clips' sound, its clips
    // on tracks the pass doesn't make like the other's too (known bug 234). What the other's version couldn't read (a stand-in)
    // stays as the song has it. Each write only where the song differs, in the history's step in progress, or outside it while
    // the song is written outside it (Song::OutsideHistory), as the clips' functions write.
    class ClipPass
    {
    public:
        // What the pass does with a clip of a track it makes like the other's that the other holds on another track: leaves it
        // for that track, which the pass makes like the other's too (the whole song made like the other), or sends it there as
        // it is now, among that track's clips where the other has it (one track's line, which leaves the other tracks as they
        // are). Where the song hasn't that track, or the pass doesn't make it like the other's, it goes.
        enum class Elsewhere
        {
            leftForItsTrack,
            sentThere
        };

        // standInsStay: whether a clip the other holds as a stand-in on another track stays where the song has it (the whole
        // song made like a version, as its other parts' stand-ins stay), or goes (another branch's song, a copy of the song).
        ClipPass (Song& s, const Other& o, Elsewhere e, bool standInsStay)
            : song (s),
              other (o),
              elsewhere (e),
              standInsStayWhereTheyAre (standInsStay)
        {
            // The other's tracks and clips, read once.
            for (const auto& track : other.tracks)
            {
                otherTracks.emplace (track.id.getRaw(), &track);
                otherOrder.push_back (track.id);
                auto& clipsThere = otherTrackClips[track.id.getRaw()];

                for (const auto& [clip, standIn] : other.getClips (track))
                {
                    otherClips.emplace (clip.getRaw(), OtherClip { track.id, standIn != nullptr });
                    clipsThere.push_back (clip);
                }
            }
        }

        // A track whose clips the pass makes like the other's: one both have, which the other's version could read.
        void addTrack (TrackID track)
        {
            const auto there = otherTracks.find (track.getRaw());

            if (there != otherTracks.end() && there->second->standIn == nullptr && hasTrack (song, track)
                && passed.insert (track.getRaw()).second)
                tracks.emplace_back (track, there->second);
        }

        // Every track both have, in the other's order.
        void addEveryTrack()
        {
            for (const auto track : otherOrder)
                addTrack (track);
        }

        // The tracks' clips made like the other's, as the class says. How many writes it made.
        int run()
        {
            for (const auto& track : tracks)
                takeAway (track.first);

            putBackLinks();

            for (const auto& [track, there] : tracks)
                makeTrackClipsLike (track, *there);

            giveGroupsTheirNotes();
            giveGroupsTheirSounds();
            return writes;
        }

        // A track that is to go: its clips that the other holds on another track that the song has sent there, as they are
        // now; the rest go with it. How many writes it made.
        int sendHome (TrackID track)
        {
            for (const auto& clip : getClipValues (song, track))
                if (const auto found = otherClips.find (clip.id.getRaw());
                    found != otherClips.end() && found->second.track != track && holdsClips (found->second.track))
                    sendTo (clip, found->second.track);

            return writes;
        }

    private:
        // A clip of the other song: the track it is on there, and whether it stands in for what the other's version couldn't
        // read.
        struct OtherClip
        {
            TrackID track;
            bool standIn = false;
        };

        // A clip the pass gave the other's value: its ID, and that value.
        struct Given
        {
            ClipID id;
            ClipValue value;
        };

        Song& song;
        const Other& other;
        const Elsewhere elsewhere;
        const bool standInsStayWhereTheyAre;
        std::map<std::uint64_t, const Other::Track*> otherTracks;     // by their IDs
        std::vector<TrackID> otherOrder;                              // the other's tracks, in their order there
        std::map<std::uint64_t, OtherClip> otherClips;                // by their IDs
        std::map<std::uint64_t, std::vector<ClipID>> otherTrackClips; // each of the other's tracks' clips, in its order there
        std::vector<std::pair<TrackID, const Other::Track*>> tracks;
        std::set<std::uint64_t> passed; // the tracks' IDs
        std::vector<std::pair<ClipID, std::uint64_t>> unlinked;
        std::map<std::uint64_t, ClipID> groupMembers; // a clip of the song in each alias group the pass has seen, by its link
        std::vector<Given> given;
        int writes = 0;

        // Whether a track of the song holds clips: a track's, not a folder's, a return's or the master's (as the tracks'
        // area holds it: no element read).
        bool holdsClips (TrackID track) const
        {
            const auto held = findHeldTrack (song, track);
            return held.has_value() && held->holdsClips();
        }

        // Whether the pass gives a clip the other's value: one the other holds, which its version could read, on a track the
        // pass makes like the other's.
        bool isMadeLikeTheOthers (ClipID clip) const
        {
            const auto found = otherClips.find (clip.getRaw());
            return found != otherClips.end() && ! found->second.standIn && passed.count (found->second.track.getRaw()) > 0;
        }

        void setOrder (TrackID track, const std::vector<ClipID>& order)
        {
            if (order != getClips (song, track))
            {
                setTrackClipOrder (song, track, order);
                ++writes;
            }
        }

        // The track's clips that the other hasn't there: gone, unless the other holds one as a stand-in (which stays where the
        // song has it, where the other's version could read the rest: standInsStayWhereTheyAre) or on another track (where it
        // goes: Elsewhere). Before any clip is set, so that one the pass adds to an alias group never leaves it again as the
        // last of the group but one goes.
        void takeAway (TrackID track)
        {
            for (const auto& clip : getClipValues (song, track))
            {
                const auto found = otherClips.find (clip.id.getRaw());

                if (found != otherClips.end() && found->second.track == track)
                {
                    noteMember (clip);
                    continue;
                }

                if (found == otherClips.end())
                    erase (clip);
                else if (elsewhere == Elsewhere::sentThere && holdsClips (found->second.track))
                    sendTo (clip, found->second.track);
                else if (elsewhere == Elsewhere::sentThere)
                    erase (clip);
                else if (found->second.standIn ? ! standInsStayWhereTheyAre : passed.count (found->second.track.getRaw()) == 0)
                    erase (clip);
                else
                    noteMember (clip);
            }
        }

        void noteMember (const ClipValue& clip)
        {
            if (clip.link != 0)
                groupMembers.emplace (clip.link, clip.id);
        }

        // A clip taken out of the song. The last clip but this one of its alias group leaves the group as it goes (eraseClip()),
        // which the other may not say: put back after, unless the pass gives that clip the other's value (putBackLinks()).
        void erase (const ClipValue& clip)
        {
            if (clip.link != 0)
                if (const auto group = getAliasClips (song, clip.id); group.size() == 2)
                    unlinked.emplace_back (group[1], clip.link);

            eraseClip (song, clip.id);
            ++writes;
        }

        void putBackLinks()
        {
            for (const auto& [clip, link] : unlinked)
            {
                if (isMadeLikeTheOthers (clip))
                    continue;

                if (const auto held = getClipValue (song, clip); held.has_value() && held->link != link)
                {
                    setClipLink (song, clip, link);
                    ++writes;
                }
            }
        }

        // A clip sent to the track the other holds it on, as it is now, among that track's clips in the other's order, whatever
        // else the track holds: after the nearest clip before it there that the track holds; where there is none, before the
        // nearest clip after it there that the track holds; where there is none either, after them all.
        void sendTo (const ClipValue& clip, TrackID track)
        {
            auto moved = clip;
            moved.track = track;
            setClip (song, clip, moved);
            ++writes;

            auto order = getClips (song, track);
            order.erase (std::remove (order.begin(), order.end(), clip.id), order.end());
            std::map<ClipID, std::size_t> held; // the track's clips, by their places in its order
            auto at = order.size();

            for (std::size_t i = 0; i < order.size(); ++i)
                held.emplace (order[i], i);

            if (const auto found = otherTrackClips.find (track.getRaw()); found != otherTrackClips.end())
            {
                const auto& there = found->second;
                const auto self = std::find (there.begin(), there.end(), clip.id);
                auto placed = false;

                for (auto before = self; before != there.begin() && ! placed;)
                {
                    if (const auto heldBefore = held.find (*--before); heldBefore != held.end())
                    {
                        at = heldBefore->second + 1;
                        placed = true;
                    }
                }

                if (self != there.end())
                {
                    for (auto after = std::next (self); after != there.end() && ! placed; ++after)
                    {
                        if (const auto heldAfter = held.find (*after); heldAfter != held.end())
                        {
                            at = heldAfter->second;
                            placed = true;
                        }
                    }
                }
            }

            order.insert (order.begin() + (std::ptrdiff_t) at, clip.id);
            setOrder (track, order);
        }

        // The track's clips as the other holds them there, in its order: what its version couldn't read where the song has it,
        // and a clip the song holds as the other kind under the other's ID taken away and the other's added in its place.
        void makeTrackClipsLike (TrackID track, const Other::Track& otherTrack)
        {
            std::vector<ClipID> theirs; // in the other's order

            for (const auto& [id, standIn] : other.getClips (otherTrack))
            {
                theirs.push_back (id);

                if (standIn != nullptr)
                    continue;

                const auto* stored = other.state.clips.find (id);

                if (stored == nullptr)
                    continue;

                auto value = *stored;
                value.track = track;

                if (const auto held = getClipValue (song, id); held.has_value() && held->kind != value.kind)
                    eraseForAnotherKind (*held);

                if (const auto held = getClipValue (song, id))
                {
                    value = keepWhatWritesAlike (*held, value);

                    if (! (*held == value))
                    {
                        setClip (song, *held, value); // on another track: moved here
                        ++writes;
                    }
                }
                else
                {
                    add (value);
                }

                if (value.link != 0)
                    groupMembers[value.link] = id;

                given.push_back ({ id, value });
            }

            // The other's order, then what else the track holds (what the other's version couldn't read of another track, or
            // what the pass moves to another track after) in the order it holds it.
            const auto now = getClips (song, track);
            const std::set<ClipID> holds (now.begin(), now.end());
            std::vector<ClipID> order;
            std::set<ClipID> placed;

            for (const auto id : theirs)
                if (holds.count (id) > 0 && placed.insert (id).second)
                    order.push_back (id);

            for (const auto id : now)
                if (placed.count (id) == 0)
                    order.push_back (id);

            setOrder (track, order);
        }

        // A clip of one kind in the song that the other holds as the other kind under its ID (MIDI and audio: two computers can
        // make the same ID), taken out of the song for the other's to be added in its place, with nothing of the kind it was
        // left on it. The clip of its alias group that is left alone keeps the group, as the other's clip would leave it.
        void eraseForAnotherKind (const ClipValue& clip)
        {
            std::optional<std::pair<ClipID, std::uint64_t>> left; // the clip left alone in its group, and the link it holds

            if (clip.link != 0)
                if (const auto group = getAliasClips (song, clip.id); group.size() == 2)
                    if (const auto alone = getClipValue (song, group[1]))
                        left.emplace (alone->id, alone->link);

            eraseClip (song, clip.id);
            ++writes;

            if (left.has_value())
            {
                setClipLink (song, left->first, left->second);
                ++writes;
            }
        }

        // A clip the song hasn't, added with its ID as given (addClipAsGiven(): its track's devices come later); a MIDI clip
        // with its notes and controllers' values, those of its alias group where a clip of the group in the song holds them
        // alike, as one value.
        void add (const ClipValue& value)
        {
            ClipNotes notes;

            if (value.isMidi())
            {
                notes = other.getNotes (value.id);

                if (const auto member = groupMembers.find (value.link); value.link != 0 && member != groupMembers.end())
                    if (const auto held = getClipValue (song, member->second);
                        held.has_value() && held->link == value.link && held->isMidi())
                        if (const auto groups = getClipNotesValue (song, member->second); groups == notes)
                            notes = groups;
            }

            [[maybe_unused]] const auto added = addClipAsGiven (song, value, value.isMidi() ? &notes : nullptr);
            jassert (added == value.id); // the song had no clip of its ID
            ++writes;
        }

        // Each alias group's notes, and each MIDI clip's in none, the other's: one value for the group, its clips on other
        // tracks too, the one a clip of it holds where it is the other's already (Notes.h: makeClipNotesLike() for one clip).
        void giveGroupsTheirNotes()
        {
            std::set<std::uint64_t> groups;

            for (const auto& [id, value] : given)
            {
                if (! value.isMidi() || (value.link != 0 && ! groups.insert (value.link).second))
                    continue;

                const auto notes = other.getNotes (id);
                std::vector<ClipNotes> held;

                for (const auto member : getAliasClips (song, value.id))
                    if (isMidiClip (song, member))
                        held.push_back (getClipNotesValue (song, member));

                auto one = notes;

                for (const auto& each : held)
                {
                    if (each == notes)
                    {
                        one = each;
                        break;
                    }
                }

                if (std::any_of (held.begin(), held.end(), [&one] (const ClipNotes& each) { return ! each.isSameAs (one); }))
                {
                    setClipNotesValue (song, value.id, one);
                    ++writes;
                }
            }
        }

        // What each audio alias group's clips share (AudioClips.h: shareTheSound()), as a clip of it the pass gave the other's
        // value holds it, given to every clip of the group in the song, those on other tracks too.
        void giveGroupsTheirSounds()
        {
            std::set<std::uint64_t> groups;

            for (const auto& [id, value] : given)
            {
                if (! value.isAudio() || value.link == 0)
                    continue;

                const auto* values = song.getValues();
                const auto* stored = values->findClip (value.id); // until the clips change: copied

                if (stored == nullptr || ! groups.insert (value.link).second)
                    continue;

                // The very sound the clip holds, so that the group holds one (ClipsValue.h: ClipSound).
                const auto sound = stored->sound;

                for (const auto member : getAliasClips (song, value.id))
                {
                    if (member == value.id)
                        continue;

                    const auto held = getClipValue (song, member);

                    if (! held.has_value() || ! held->isAudio())
                        continue;

                    auto next = *held;
                    next.sound = sound;

                    if (! next.sound.isSameAs (held->sound))
                    {
                        setClip (song, *held, next);
                        ++writes;
                    }
                }
            }
        }
    };

    // A tempo map as the song holds one: a kind the other holds no entry of (a state made empty) holds the one a song without
    // a map plays, 120 BPM in 4/4, as a TEMPOMAP without entries of it is read (TempoMapValue.h: readHeldTempoMap()).
    TempoMapValue asHeld (TempoMapValue map)
    {
        if (map.tempos.empty() || map.signatures.empty())
        {
            const auto standard = makeDefaultTempoMap();

            if (map.tempos.empty())
                map.tempos = standard.tempos;

            if (map.signatures.empty())
                map.signatures = standard.signatures;
        }

        return map;
    }

    // The song's tempo map made the other song's (its state's, as the song holds a map: asHeld()), through the tempo map's one
    // setter, in the mode of the moment (SongValues.h: setTempoMap(), which writes nothing for the map the song holds already).
    // The rule for what the other's version couldn't read (a stand-in: the TEMPOMAP or an entry of it, which only a piece that
    // isn't Phazite's can make): a map that holds what could not be read is left as the song has it, whole. A map's entries have
    // no identity of their own (two at one beat are told apart only by their order), so there is no entry of the song's to keep
    // in the stand-in's place, nor a place to put the rest around it. Whether it wrote.
    bool makeTempoMapLike (Song& song, const Other& other)
    {
        if (other.holdsStandInIn (schema::TEMPOMAP.getName()))
            return false;

        auto* values = song.getValues();
        const auto before = values->tempoMap.get();
        values->setTempoMap (song, asHeld (other.state.tempoMap));
        return ! values->tempoMap.get().isSameAs (before);
    }

    // The song's chord lane made the other song's: a lane or none, as the other has one (ChordLaneValue.h: placed), through the
    // chord lane's code, which adds or takes away the song's lane and sets its value, in the mode of the moment
    // (model/chords/internal/Chords.h: makeChordLaneAs(), which writes nothing for the lane the song holds already). The rule for
    // what the other's version couldn't read, as the tempo map's (makeTempoMapLike()): a lane that holds what could not be read
    // is left as the song has it, whole, its being there too (a lane's chords and keys have no identity of their own to keep in
    // the stand-in's place). Whether it wrote.
    bool makeChordLaneLike (Song& song, const Other& other)
    {
        if (other.holdsStandInIn (schema::CHORDLANE.getName()))
            return false;

        return makeChordLaneAs (song, other.state.chordLane);
    }

    // A MIDI link's key as the link's element is keyed (Schema.h: getElementKey(): its controller, "channel/number").
    juce::String getLinkKey (const MidiLinkEntry& link)
    {
        return juce::String (link.channel) + "/" + juce::String (link.number);
    }

    // The song's MIDI links made the other song's: links or none, as the other has them (MidiLinksValue.h), through the MIDI
    // links' code, which sets its value, in the mode of the moment (model/midi/internal/MidiLinks.h: makeMidiLinksAs(), which
    // writes nothing for the links the song holds already). The rule for what the other's version couldn't read: a MIDILINKS
    // that stands in for what could not be read is left as the song has it, whole, its being there too; a link that does keeps
    // the song's link of its controller (a link's key) in its place, or none where the song has none, and the rest are the
    // other's, one of each controller and of each parameter (keepOneLinkEach()), as a song's links are read. Whether it wrote.
    // Only for the whole song (makeSongLike(), makeSongTheSame(), makeSongAsCopied()): no line's restore gives the song
    // another's links.
    bool makeMidiLinksLike (Song& song, const Other& other)
    {
        if (other.standsInWhole (schema::MIDILINKS.getName()))
            return false;

        const auto standIns = other.findChildrenOfType (schema::MIDILINKS.getName(), std::nullopt, schema::MIDILINK.getName());

        if (standIns.empty())
            return makeMidiLinksAs (song, other.state.midiLinks);

        const auto live = getMidiLinksValue (song);
        const auto& theirs = other.state.midiLinks.links;
        auto links = immer::flex_vector<MidiLinkEntry>().transient();

        for (const auto& slot : makeSlots (theirs.size(), standIns))
        {
            if (slot.standIn == nullptr)
            {
                links.push_back (theirs[slot.held]);
                continue;
            }

            for (const auto& link : live.links)
            {
                if (getLinkKey (link) == slot.standIn->key)
                {
                    links.push_back (link);
                    break;
                }
            }
        }

        MidiLinksValue next;
        next.links = links.persistent();
        return makeMidiLinksAs (song, keepOneLinkEach (next));
    }

    // The song's sections made the other song's: sections or none, as the other has them (SectionsValue.h), through the
    // sections' code, which sets its value, in the mode of the moment (model/arrangement/internal/Sections.h: makeSectionsAs(),
    // which writes nothing for the sections the song holds already). The rule for what the other's version couldn't read: a
    // SECTIONS that stands in for what could not be read is left as the song has it, whole, its being there too; a section that
    // does keeps the song's section of its ID (a section's key) in its place, or none where the song has none, and the rest are
    // the other's, kept as a song's sections are read (keepSectionsHeld()). Whether it wrote. For the whole song (makeSongLike(),
    // makeSongTheSame(), makeSongAsCopied()) and the song's own line (makeSongOwnLikeIn()), whose restore gives the song
    // another's sections as it gives its tempo map.
    bool makeSectionsLike (Song& song, const Other& other)
    {
        if (other.standsInWhole (schema::SECTIONS.getName()))
            return false;

        const auto standIns = other.findChildrenOfType (schema::SECTIONS.getName(), std::nullopt, schema::SECTION.getName());

        if (standIns.empty())
            return makeSectionsAs (song, other.state.sections);

        const auto live = getSectionsValue (song);
        const auto& theirs = other.state.sections.sections;
        auto sections = immer::flex_vector<SectionValue>().transient();

        for (const auto& slot : makeSlots (theirs.size(), standIns))
        {
            if (slot.standIn == nullptr)
            {
                sections.push_back (theirs[slot.held]);
                continue;
            }

            for (const auto& section : live.sections)
            {
                if (section.id.getRaw() == slot.standIn->id)
                {
                    sections.push_back (section);
                    break;
                }
            }
        }

        SectionsValue next;
        next.sections = sections.persistent();
        return makeSectionsAs (song, keepSectionsHeld (next));
    }

    // Which of the song's curves a curves pass makes like the other's, by the parameters they automate.
    using CurvesTaken = std::function<bool (const ParameterRef&)>;

    // The song's curves that which takes made like the other song's, by their parameters, in one set of the curves' area, in
    // the mode of the moment (SongValues.h: setCurves()): each the song has that the other hasn't taken out; each the other has
    // made the song's, one the song has keeping its place and its points' keys by their places, one it hasn't added after the
    // others; what the other's version couldn't read (a curve that stands in for itself, a run of its points lost, or the
    // other's AUTOMATION a stand-in) left as the song has it, there or not. The whole song's (wholeSong): then its curves in
    // the other's order. A line's: the curves the song has keep their places, those it hasn't are added in the order of their
    // key texts ("1042/cutoff": CurveValues.h, getCurveKeyText()), as they always were. How many writes it made: one, or none
    // for curves alike to the song's.
    int makeCurvesLike (Song& song, const Other& other, const CurvesTaken& which, bool wholeSong)
    {
        if (other.standsInWhole (schema::AUTOMATION.getName()))
            return 0;

        // The other's curves which takes, each parameter's once (the first), in its order, each with the stand-in it is where
        // its version couldn't read it.
        struct Theirs
        {
            ParameterRef parameter {};
            const StandIn* standIn = nullptr;
        };

        std::vector<Theirs> theirs;
        const auto isTheirs = [&theirs] (const ParameterRef& parameter)
        { return std::any_of (theirs.begin(), theirs.end(), [&parameter] (const Theirs& each) { return each.parameter == parameter; }); };

        const auto& order = other.state.curves.order;

        for (const auto& slot :
             makeSlots (order.size(), other.findChildrenOfType (schema::AUTOMATION.getName(), std::nullopt, schema::CURVE.getName())))
        {
            const auto parameter = slot.standIn != nullptr ? slot.standIn->parameter.value_or (ParameterRef {}) : order[slot.held];

            if (which (parameter) && ! isTheirs (parameter))
                theirs.push_back ({ parameter, slot.standIn });
        }

        // The song's curves worked out whole, then set once (SongValues.h: setCurves(), which writes nothing for curves alike to
        // those the song holds): those it has that the other hasn't taken out; the other's given the keys of the song's points
        // by their places (keyByPlace()), in place or after the others; for the whole song, in the other's order.
        auto* values = song.getValues();

        const auto before = values->curves.get();
        auto next = before;

        for (const auto& parameter : before.order)
            if (which (parameter) && ! isTheirs (parameter))
                next = withoutCurve (next, parameter);

        auto given = theirs;

        if (! wholeSong)
        {
            const auto keyOf = [] (const Theirs& each)
            { return each.standIn != nullptr ? each.standIn->key : getCurveKeyText (each.parameter); };
            std::stable_sort (given.begin(), given.end(), [&keyOf] (const Theirs& a, const Theirs& b) { return keyOf (a) < keyOf (b); });
        }

        // A curve alike to the song's (keys aside) left as the song holds it, so that what hears the curves change hears of
        // those that changed alone.
        for (const auto& each : given)
        {
            const auto* read = each.standIn == nullptr ? other.state.curves.find (each.parameter) : nullptr;

            if (read == nullptr)
                continue;

            if (const auto* held = before.find (each.parameter); held == nullptr || ! (*read == *held))
                next = withCurve (next, each.parameter, values->keyByPlace (held, *read));
        }

        if (wholeSong)
        {
            std::vector<ParameterRef> curveOrder;

            for (const auto& each : theirs)
                curveOrder.push_back (each.parameter);

            next = withCurveOrder (next, curveOrder);
        }

        values->setCurves (song, std::move (next));
        return values->curves.get().isSameAs (before) ? 0 : 1;
    }

    // Every curve of the song made like the other's (makeCurvesLike()), once the rest of the song is: how many writes it made.
    int makeAllCurvesLike (Song& song, const Other& other)
    {
        return makeCurvesLike (song, other, [] (const ParameterRef&) { return true; }, true);
    }

    //==============================================================================
    // An owner of modulators and macros (ModulationValue.h: ModulatorPlace) as a key: a container's by its ID, a track's by
    // its own, the master's by none.
    using OwnerKey = std::pair<int, std::uint64_t>;

    OwnerKey getOwnerKey (const ModulatorPlace& place)
    {
        if (place.container.isValid())
            return { 2, place.container.getRaw() };

        return place.onMaster ? OwnerKey { 1, 0 } : OwnerKey { 0, place.track.getRaw() };
    }

    // The other song's modulation as the modulation pass reads it: each owner's modulators and macros in its order (each
    // channel's own, then those of the containers in its list, the tracks' in the other's order, then the master's), as its
    // state holds them; and what the other's version couldn't read: each owner that stands in for it (a track's, a container's
    // in a channel's list), and each modulator or macro that does, which an owner's order names in its place, unread.
    struct OtherModulation
    {
        struct Owner
        {
            ModulatorPlace place {};
            immer::flex_vector<ModulatorID> order {};
        };

        std::vector<Owner> owners {};
        std::map<std::uint64_t, ModulatorValue> modulators {}; // by their IDs, those read
        std::set<OwnerKey> standInOwners {};
        std::set<std::uint64_t> standInModulators {};

        explicit OtherModulation (const Other& other)
        {
            for (const auto& track : other.tracks)
            {
                const ModulatorPlace place { .track = track.id };

                if (track.standIn != nullptr)
                    standInOwners.insert (getOwnerKey (place));
                else
                    readChannel (other, place, schema::TRACK.getName(), track.id.getRaw());
            }

            if (other.master.standIn != nullptr)
                standInOwners.insert (getOwnerKey ({ .onMaster = true }));
            else if (other.hasMaster)
                readChannel (other, { .onMaster = true }, schema::MASTER.getName(), std::nullopt);
        }

        // A channel's own, then those of each container in its list; and the containers there that stand in.
        void readChannel (const Other& other, const ModulatorPlace& place, const juce::Identifier& type, std::optional<std::uint64_t> id)
        {
            read (other, place, type, id);
            const auto& devices = other.state.devices;

            if (const auto* list = devices.findList ({ .track = place.track, .onMaster = place.onMaster }))
            {
                for (const auto device : *list)
                {
                    if (const auto* value = devices.find (device); value != nullptr && value->form == DeviceValue::Form::container)
                    {
                        const ModulatorPlace inside { .track = place.track, .onMaster = place.onMaster, .container = device };
                        read (other, inside, schema::CONTAINER.getName(), device.getRaw());
                    }
                }
            }

            for (const auto* standIn : other.findChildrenOfType (type, id, schema::CONTAINER.getName()))
                if (standIn->type == schema::CONTAINER.getName())
                    standInOwners.insert ({ 2, standIn->id });
        }

        void read (const Other& other, const ModulatorPlace& place, const juce::Identifier& type, std::optional<std::uint64_t> id)
        {
            const auto& modulation = other.state.modulation;
            const auto* list = modulation.findList (place);
            auto order = immer::flex_vector<ModulatorID>().transient();

            for (const auto& slot :
                 makeSlots (list != nullptr ? list->size() : 0, other.findChildrenOfType (type, id, schema::MODULATOR.getName())))
            {
                if (slot.standIn != nullptr)
                {
                    standInModulators.insert (slot.standIn->id);
                    order.push_back (ModulatorID::fromRaw (slot.standIn->id));
                    continue;
                }

                const auto modulator = (*list)[slot.held];

                if (const auto* value = modulation.find (modulator); value != nullptr && modulators.count (modulator.getRaw()) == 0)
                {
                    auto taken = *value;
                    taken.place = place;
                    order.push_back (modulator);
                    modulators.emplace (modulator.getRaw(), std::move (taken));
                }
            }

            owners.push_back ({ place, order.persistent() });
        }

        // Whether the song's modulator or macro of this value is one the other's version couldn't read: its owner there (or its
        // container's channel) a stand-in, or itself one there.
        bool standsIn (const ModulatorValue& value) const
        {
            const ModulatorPlace channel { .track = value.place.track, .onMaster = value.place.onMaster };
            return standInModulators.count (value.id.getRaw()) > 0 || standInOwners.count (getOwnerKey (value.place)) > 0
                   || standInOwners.count (getOwnerKey (channel)) > 0;
        }
    };

    // Which of the song's modulators and macros a modulation pass makes like the other's, by its value (the song's, and the
    // other's).
    using ModulatorsTaken = std::function<bool (const ModulatorValue&)>;

    // The song's modulators and macros that which takes made like the other song's, once the tracks' and the devices' passes put
    // each owner (a track, the master, a container) where the other has it, through modulation's setters by their IDs, in the
    // mode of the moment (model/modulation/internal/Modulation.h: setAllModulation(), which writes nothing for what the song
    // holds already): each the song has that the other hasn't taken out; each the other has (OtherModulation) set as it holds
    // it, at its place in its owner's order there (one the song has keeping its place, one it hasn't added there), on the owner
    // it names there; then each owner's in the other's order. What the other's version couldn't read (an owner that stands in
    // for it, a modulator or a macro that does) is left as the song has it, there or not, in its place. The whole song's: every
    // modulator and macro. A line's: those of its channel and of the containers on it (in the song now, or in the other). How
    // many writes it made.
    int makeModulationLike (Song& song, const Other& other, const ModulatorsTaken& which)
    {
        // The song's next modulation worked out whole, then set once (modulation's area tells it once).
        const OtherModulation theirs (other);
        const auto ours = getModulationValue (song);
        auto next = ours;
        auto writes = 0;

        for (const auto& [id, value] : ours.modulators)
        {
            if (which (value) && theirs.modulators.count (id) == 0 && ! theirs.standsIn (value))
            {
                next = withoutModulator (next, value.id);
                ++writes;
            }
        }

        for (const auto& owner : theirs.owners)
        {
            // The place the owner's take in the song: a container's macros on the channel the song's container is on, as
            // setModulator() gives them (the passes put it where the other has it, but where they leave it elsewhere, its
            // macros stay with it).
            const auto place = findOwnerPlace (song, owner.place);

            if (! place.has_value())
                continue;

            auto taken = false;

            for (size_t i = 0; i < owner.order.size(); ++i)
            {
                const auto found = theirs.modulators.find (owner.order[i].getRaw());

                if (found == theirs.modulators.end() || ! which (found->second))
                    continue;

                taken = true;
                auto value = found->second;
                value.place = *place;

                // One held as the other kind replaced whole at its place, as setModulator() replaces it.
                const auto* held = next.find (value.id);

                if (held != nullptr && held->isMacro() != value.isMacro())
                    next = withoutModulator (next, value.id);
                else if (held != nullptr && *held == value)
                    continue;

                next = withHeldModulator (next, std::move (value), (int) i);
                ++writes;
            }

            if (! taken)
                continue;

            // Each owner's in the other's order: those named first, in their order, the others after them in theirs.
            if (const auto* list = next.findList (owner.place))
            {
                std::vector<ModulatorID> wanted;
                const auto isWanted = [&wanted] (ModulatorID id) { return std::find (wanted.begin(), wanted.end(), id) != wanted.end(); };

                for (const auto id : owner.order)
                    if (std::find (list->begin(), list->end(), id) != list->end() && ! isWanted (id))
                        wanted.push_back (id);

                for (const auto id : *list)
                    if (! isWanted (id))
                        wanted.push_back (id);

                if (const immer::flex_vector<ModulatorID> order (wanted.begin(), wanted.end()); ! (order == *list))
                {
                    next = withOwnerOrder (next, owner.place, order);
                    ++writes;
                }
            }
        }

#if JUCE_DEBUG
        // Every container's macro on the channel its container is on in the song.
        for (const auto& [id, value] : next.modulators)
            if (value.place.container.isValid())
                if (const auto place = findOwnerPlace (song, value.place))
                    jassert (*place == value.place);
#endif

        setAllModulation (song, std::move (next));
        return writes;
    }

    // Every modulator and macro of the song made like the other's (makeModulationLike()), once the rest of the song is: how
    // many writes it made.
    int makeAllModulationLike (Song& song, const Other& other)
    {
        return makeModulationLike (song, other, [] (const ModulatorValue&) { return true; });
    }

    //==============================================================================
    // The other song's sends as the sends pass reads them: each track's sends in its order (the tracks' in the other's order),
    // as its state holds them, the first of an ID; and what the other's version couldn't read: each track that stands in for
    // it, and each send that does, which its track's order names in its place, unread.
    struct OtherSends
    {
        struct Track
        {
            TrackID id {};
            std::vector<DeviceID> order {};
        };

        std::vector<Track> tracks {};
        std::map<std::uint64_t, SendValue> sends {}; // by their IDs, those read
        std::set<std::uint64_t> standInTracks {}, standInSends {};

        explicit OtherSends (const Other& other)
        {
            const auto& held = other.state.sends;

            for (const auto& track : other.tracks)
            {
                if (track.standIn != nullptr)
                {
                    standInTracks.insert (track.id.getRaw());
                    continue;
                }

                Track listed { track.id, {} };
                const auto* list = held.tracks.find (track.id.getRaw());

                for (const auto& slot :
                     makeSlots (list != nullptr ? list->size() : 0,
                                other.findChildrenOfType (schema::TRACK.getName(), track.id.getRaw(), schema::SEND.getName())))
                {
                    if (slot.standIn != nullptr)
                    {
                        if (slot.standIn->id == 0)
                            continue;

                        standInSends.insert (slot.standIn->id);
                        listed.order.push_back (DeviceID::fromRaw (slot.standIn->id));
                        continue;
                    }

                    const auto send = (*list)[slot.held];

                    if (const auto* value = held.find (send); value != nullptr && sends.count (send.getRaw()) == 0)
                    {
                        listed.order.push_back (send);
                        sends.emplace (send.getRaw(), *value);
                    }
                }

                tracks.push_back (std::move (listed));
            }
        }

        const Track* findTrack (TrackID id) const
        {
            const auto found = std::find_if (tracks.begin(), tracks.end(), [id] (const Track& each) { return each.id == id; });
            return found != tracks.end() ? &*found : nullptr;
        }

        // Whether the song's send of this value is one the other's version couldn't read: its track there a stand-in, or itself
        // one there.
        bool standsIn (const SendValue& ours) const
        {
            return standInSends.count (ours.id.getRaw()) > 0 || standInTracks.count (ours.from.getRaw()) > 0;
        }
    };

    // Where a send goes among a track's sends to be where the other song has it there, as the devices pass places an item in
    // a list (findDevicePlaceLike()): after the one before it there that the track holds; else first.
    int findSendPlaceLike (const SongSends& sends, const OtherSends& theirs, TrackID track, DeviceID send)
    {
        const auto* list = sends.tracks.find (track.getRaw());

        if (list == nullptr)
            return -1;

        if (const auto* there = theirs.findTrack (track))
        {
            const auto at = std::find (there->order.begin(), there->order.end(), send);

            for (auto before = at; before != there->order.begin();)
            {
                --before;

                if (const auto found = std::find (list->begin(), list->end(), *before); found != list->end())
                    return (int) std::distance (list->begin(), found) + 1;
            }
        }

        return 0;
    }

    // Which of the song's sends a sends pass makes like the other's, by the track it is on (the song's, and the other's).
    using SendTracksTaken = std::function<bool (TrackID)>;

    // The song's sends that which takes made like the other song's, once the tracks' pass put each track where the other has it,
    // in one set of the sends' area, in the mode of the moment (SongValues.h: setAllSends(), which writes nothing for sends alike
    // to those the song holds): each the song has on a track taken that the other holds on no track taken, taken out, or sent, as
    // it is now, to the track the other holds it on where the song has that track (placed as the other has it:
    // findSendPlaceLike()); each the other has on a track taken that the song has (OtherSends) set as it holds it, on that track,
    // from wherever the song holds it now; then each track taken's in the other's order, those it holds that the other doesn't
    // name after them. A send to a return the song hasn't is set too, and goes as what names the gone does
    // (removeBrokenReferences()). What the other's version couldn't read (a track that stands in for it, a send that does) is
    // left as the song has it, there or not, in its place. The whole song's: every track. A line's: its track, and those that
    // come back with it (a folder's, gone since). How many writes it made.
    int makeSendsLike (Song& song, const Other& other, const SendTracksTaken& which)
    {
        auto* values = song.getValues();

        const OtherSends theirs (other);
        const auto ours = values->sends.get();
        auto next = ours;
        auto writes = 0;
        const auto isSongTrack = [&song] (TrackID track) { return holdsTrack (song, track); };

        for (const auto& [key, send] : ours.sends)
        {
            if (! which (send.from) || theirs.standsIn (send))
                continue;

            const auto found = theirs.sends.find (key);
            const auto there = found != theirs.sends.end() ? found->second.from : TrackID();

            if (there.isValid() && isSongTrack (there))
            {
                if (which (there))
                    continue; // set below, from there

                auto moved = send;
                moved.from = there;
                next = withSend (next, std::move (moved), findSendPlaceLike (next, theirs, there, send.id));
                ++writes;
                continue;
            }

            next = withoutSend (next, send.id);
            ++writes;
        }

        for (const auto& track : theirs.tracks)
        {
            if (! which (track.id) || ! isSongTrack (track.id))
                continue;

            for (const auto id : track.order)
            {
                const auto found = theirs.sends.find (id.getRaw());

                if (found == theirs.sends.end())
                    continue; // a stand-in: the song's of its ID left as it is

                if (const auto* held = next.find (id); held != nullptr && *held == found->second)
                    continue;

                next = withSend (next, found->second);
                ++writes;
            }

            if (const auto* list = next.tracks.find (track.id.getRaw()))
            {
                std::vector<DeviceID> wanted;
                const auto isWanted = [&wanted] (DeviceID id) { return std::find (wanted.begin(), wanted.end(), id) != wanted.end(); };

                for (const auto id : track.order)
                    if (std::find (list->begin(), list->end(), id) != list->end() && ! isWanted (id))
                        wanted.push_back (id);

                for (const auto id : *list)
                    if (! isWanted (id))
                        wanted.push_back (id);

                if (const immer::flex_vector<DeviceID> order (wanted.begin(), wanted.end()); ! (order == *list))
                {
                    next = withTrackSendOrder (next, track.id, order);
                    ++writes;
                }
            }
        }

        values->setAllSends (song, std::move (next));
        return writes;
    }

    // Every send of the song made like the other's (makeSendsLike()), once the rest of the song is: how many writes it made.
    int makeAllSendsLike (Song& song, const Other& other)
    {
        return makeSendsLike (song, other, [] (TrackID) { return true; });
    }

    //==============================================================================
    // A channel by a place on it (DevicePlace): the master's, or a track's by its ID.
    using ChannelKey = std::pair<bool, std::uint64_t>;

    ChannelKey getChannelKey (const DevicePlace& place)
    {
        return { place.onMaster, place.onMaster ? 0 : place.track.getRaw() };
    }

    // The place of the list of what an item holds: a container's chains, a chain's devices.
    DevicePlace getInsidePlace (const DeviceValue& item)
    {
        auto place = item.place;

        if (item.form == DeviceValue::Form::container)
            place.container = item.id;
        else
            place.chain = item.id;

        return place;
    }

    bool holdsItems (const DeviceValue& item)
    {
        return item.form == DeviceValue::Form::container || item.form == DeviceValue::Form::chain;
    }

    // Whether two forms are of one kind of item: a device (one of Phazite's own, a plug-in), a container, a chain.
    bool isOfOneKind (DeviceValue::Form a, DeviceValue::Form b)
    {
        const auto kind = [] (DeviceValue::Form form) { return form == DeviceValue::Form::plugin ? DeviceValue::Form::own : form; };
        return kind (a) == kind (b);
    }

    // An item's name as a stand-in's element is named (nameOf()): "DEVICE:44", "CONTAINER:40", "CHAIN:41".
    juce::String nameOfItem (const DeviceValue& item)
    {
        const auto& type = item.form == DeviceValue::Form::container ? schema::CONTAINER
                           : item.form == DeviceValue::Form::chain   ? schema::CHAIN
                                                                     : schema::DEVICE;
        return type.getName().toString() + ":" + juce::String ((juce::int64) item.id.getRaw());
    }

    // Which channels' devices a devices pass makes like the other's, by a place on one (the song's, and the other's).
    using DeviceChannelsTaken = std::function<bool (const DevicePlace&)>;

    // The other song's devices as the devices pass reads them: each channel's devices and containers, each container's
    // chains and each chain's devices, the first of an ID, each owner before what it holds (a channel's list, then its
    // containers' chains, then their devices), the tracks' in the other's order, then the master's; each owner's list in its
    // order; and what the other's version couldn't read: each channel that stands in for it (a track's piece), and each item
    // that does (a device's or a container's piece, or a plug-in's state lost), which its owner's list names in its place,
    // unread. Of the channels the pass takes (which: every one for the whole song; a line's own), each item as its state holds
    // it, and what the store holds of it and its window's place there (DeviceStoreValue.h: takeEntriesOf(); DevicesOutside.h).
    // Of the others, only what the pass may need: each item's form, kept by its ID (holds()), and, where the song holds its ID
    // on a channel the pass takes (held: the song's devices), the item itself and its owner's list, for the pass to send the
    // song's there as it is now.
    struct OtherDevices
    {
        struct List
        {
            DevicePlace owner {};
            std::vector<DeviceID> order {};
        };

        const Other& other;
        std::vector<DeviceValue> items {};
        std::map<std::uint64_t, DeviceValue::Form> forms {}; // the items' forms, by their IDs
        std::vector<List> lists {};
        std::map<std::uint64_t, DevicePlace> standIns {}; // each item that stands in, with the place of the list naming it
        std::set<ChannelKey> standInChannels {};

        OtherDevices (const Other& o, const DeviceChannelsTaken& which, const SongDevices& held)
            : other (o)
        {
            // Whether the song holds an item of this ID on a channel the pass takes.
            const std::function<bool (DeviceID)> isHeldThere = [&which, &held] (DeviceID id)
            {
                const auto* found = held.find (id);
                return found != nullptr && which (found->place);
            };

            for (const auto& track : other.tracks)
            {
                const DevicePlace place { .track = track.id };

                if (track.standIn != nullptr)
                    standInChannels.insert (getChannelKey (place));
                else
                    readList (place, schema::TRACK.getName(), track.id.getRaw(), which (place), isHeldThere);
            }

            const DevicePlace master { .onMaster = true };

            if (other.master.standIn != nullptr)
                standInChannels.insert (getChannelKey (master));
            else if (other.hasMaster)
                readList (master, schema::MASTER.getName(), std::nullopt, which (master), isHeldThere);
        }

        // An owner's list, and those of what it holds: whole, of a channel taken; else the items alone the song holds there.
        void readList (const DevicePlace& place, const juce::Identifier& ownerType, std::optional<std::uint64_t> ownerID, bool whole,
                       const std::function<bool (DeviceID)>& isHeldThere)
        {
            const auto& devices = other.state.devices;
            const auto* held = devices.findList (place);
            const auto& listed = ownerType == schema::CONTAINER.getName() ? schema::CHAIN.getName() : schema::DEVICE.getName();
            List list;
            list.owner = place;
            auto kept = whole; // a list of a channel not taken is kept only where it names an item the song holds on one taken
            std::vector<DeviceValue> inside;

            for (const auto& slot : makeSlots (held != nullptr ? held->size() : 0, other.findChildrenOfType (ownerType, ownerID, listed)))
            {
                const auto id = slot.standIn != nullptr ? DeviceID::fromRaw (slot.standIn->id) : (*held)[slot.held];

                if (! id.isValid() || forms.count (id.getRaw()) > 0 || standIns.count (id.getRaw()) > 0)
                    continue;

                if (slot.standIn != nullptr)
                {
                    standIns.emplace (id.getRaw(), place);
                    list.order.push_back (id);
                    continue;
                }

                const auto* value = devices.find (id);

                if (value == nullptr)
                    continue;

                forms.emplace (id.getRaw(), value->form);
                list.order.push_back (id);

                if (holdsItems (*value))
                    inside.push_back (*value);

                if (! whole)
                {
                    if (isHeldThere (id))
                    {
                        kept = true;
                        items.push_back (*value);
                    }

                    continue;
                }

                items.push_back (*value);
            }

            if (kept && ! list.order.empty())
                lists.push_back (std::move (list));

            for (const auto& item : inside)
                readList (getInsidePlace (item),
                          item.form == DeviceValue::Form::container ? schema::CONTAINER.getName() : schema::CHAIN.getName(),
                          item.id.getRaw(), whole, isHeldThere);
        }

        const List* findList (const DevicePlace& owner) const
        {
            const auto found = std::find_if (lists.begin(), lists.end(), [&owner] (const List& each) { return each.owner == owner; });
            return found != lists.end() ? &*found : nullptr;
        }

        // Whether the other holds an item of this ID, of this kind, read.
        bool holds (DeviceID id, DeviceValue::Form form) const
        {
            const auto found = forms.find (id.getRaw());
            return found != forms.end() && isOfOneKind (found->second, form);
        }

        // Whether the song's item of this ID at a place is one the other's version couldn't read: on a channel that stands in
        // for it, in a container or a chain that does, or one the list it is in there names as one that does.
        bool standsIn (DeviceID id, const DevicePlace& place) const
        {
            if (standInChannels.count (getChannelKey (place)) > 0)
                return true;

            for (const auto owner : { place.container, place.chain })
                if (owner.isValid() && standIns.count (owner.getRaw()) > 0)
                    return true;

            const auto found = standIns.find (id.getRaw());
            return found != standIns.end() && found->second == place;
        }

        // What the store holds of an item there, and its window's place there.
        DeviceStore getStoreOf (DeviceID id) const { return takeEntriesOf (other.state.deviceStore, id); }
        std::optional<WindowPlace> getWindowOf (DeviceID id) const { return other.state.devicesOutside.findWindow (id); }
    };

    // Whether the song holds what holds what is at a place: its chain (in its container, on its channel), its container (on
    // its channel), or its channel (a track's, or the master).
    bool holdsPlace (const Song& song, const SongDevices& now, const DevicePlace& place)
    {
        const auto isOnChannel = [&place] (const DeviceValue* item)
        { return item != nullptr && getChannelKey (item->place) == getChannelKey (place); };

        if (place.chain.isValid())
        {
            const auto* chain = now.find (place.chain);
            return isOnChannel (chain) && chain->form == DeviceValue::Form::chain && chain->place.container == place.container;
        }

        if (place.container.isValid())
        {
            const auto* container = now.find (place.container);
            return isOnChannel (container) && container->form == DeviceValue::Form::container;
        }

        return place.onMaster || holdsTrack (song, place.track);
    }

    // Where an item goes in its list to be where the other song has it there: after the one before it there that the song's
    // list holds; else first; -1 (after the others) for a list the song hasn't.
    int findDevicePlaceLike (const SongDevices& now, const OtherDevices& theirs, const DeviceValue& item)
    {
        const auto* list = now.findList (item.place);
        const auto* there = theirs.findList (item.place);

        if (list == nullptr)
            return -1;

        if (there != nullptr)
        {
            const auto at = std::find (there->order.begin(), there->order.end(), item.id);

            for (auto before = at; before != there->order.begin();)
            {
                --before;

                for (size_t i = 0; i < list->size(); ++i)
                    if ((*list)[i] == *before)
                        return (int) i + 1;
            }
        }

        return 0;
    }

    // The song's devices, containers and chains that which takes made like the other's (OtherDevices), through the devices'
    // setters by their IDs and places, in the mode of the moment (model/mixer/internal/Mixer.h: setDevice(), setNewDevices(),
    // eraseDevice(), setDeviceListOrder(), each of which writes nothing for what the song holds already), once the tracks' pass
    // put each channel where the other has it. In three rounds, so that what moves is the same element, a plug-in keeping its
    // instance, its values, its state and its window's place (a device moved into a container on another track by a version comes
    // home without being loaded again; a container taken apart since gets its devices back from the channel, one made since gives
    // them back to it):
    //   - each the other holds (its owners before what they hold), on a channel taken there or held by the song on one taken
    //     here: set as the other holds it, at its place there (after the one before it there that the song's list holds),
    //     which moves one the song holds in another list as the same element with all it holds; one the song hasn't (or holds
    //     as another form of a device: a plug-in for one of Phazite's own) made with what the store holds of it, its state and
    //     values, and its window's place, in the one action that puts it in (setNewDevices()); one the song holds as
    //     another kind of item under its ID (a device for a chain: two computers can make the same ID) taken out first,
    //     wherever the song holds it: on a line's restore, even on a track outside the line (a known limit, not a fault: it
    //     needs two computers that made the same ID, and a merge gives what it adds IDs of its own). One the song holds on a
    //     channel taken that the other holds on one not taken (a line's: what the line's track holds that the other holds on
    //     another track) sent there as it is now where the song holds what holds it there, else taken out; one whose place
    //     there the song holds nothing to hold (a track the song hasn't) left where it is;
    //   - each the song holds on a channel taken that the other holds none of (of its kind) taken out with what it holds,
    //     but one the other's version couldn't read (OtherDevices::standsIn(), or one the other holds as a stand-in somewhere
    //     else that standInNames names): left as the song has it;
    //   - each list the other holds on a channel taken put in its order there, those it doesn't name (what the other's version
    //     couldn't read) after them in theirs.
    // What the store holds of each the other holds is its pass's (makeDeviceStoreLike()). The whole song's: every channel. A
    // line's: its track's, and those of the tracks that come back with it (a folder's, gone since); the master's line the
    // master's. A setter's refusal is none the pass can meet: it writes only where holdsPlace() found what holds the item,
    // and erases only what the song holds where now says, so that each is asserted (the assertion net and the fuzz fail on
    // a song that reaches one). How many writes it made.
    int makeDeviceItemsLike (Song& song, const OtherDevices& theirs, const DeviceChannelsTaken& which,
                             const std::set<juce::String>& standInNames, SongDevices& now)
    {
        auto writes = 0;
        std::set<std::uint64_t> going; // sent where the song holds nothing to hold it: taken out

        for (const auto& wanted : theirs.items)
        {
            const auto id = wanted.id;
            const auto* found = now.find (id);
            auto held = found != nullptr ? std::optional (*found) : std::nullopt;
            const auto takenThere = which (wanted.place);

            if (! takenThere && ! (held.has_value() && which (held->place)))
                continue;

            if (held.has_value() && ! isOfOneKind (held->form, wanted.form))
            {
                if (! takenThere)
                    continue; // the song's, which the other holds none of: taken out below

                const auto erased = eraseDevice (song, id, held->place);
                jassert (erased); // held where now says
                writes += erased ? 1 : 0;
                now = withoutDevice (now, id);
                held.reset();
            }

            auto next = wanted;

            if (! takenThere)
            {
                next = *held; // sent home as it is now
                next.place = wanted.place;
            }

            if (! holdsPlace (song, now, next.place))
            {
                if (! takenThere)
                    going.insert (id.getRaw());

                continue;
            }

            const auto index = findDevicePlaceLike (now, theirs, next);

            if (held.has_value() && held->form == next.form)
            {
                if (*held == next)
                    continue;

                // Refused only where the song holds the ID as another kind (taken out above) or hasn't what holds its place
                // (holdsPlace()); and what differs is written.
                const auto set = setDevice (song, next, index);
                jassert (set);
                writes += set ? 1 : 0;
                now = withDevice (now, std::move (next), index);
                continue;
            }

            if (held.has_value())
            {
                const auto erased = eraseDevice (song, id, held->place);
                jassert (erased); // held where now says
                writes += erased ? 1 : 0;
                now = withoutDevice (now, id);
            }

            MadeDevices made;
            made.devices.push_back (next);
            made.store = theirs.getStoreOf (id);

            // Refused only for nothing made or a place the song hasn't what holds (holdsPlace()).
            const auto added = setNewDevices (song, made, index);
            jassert (added);

            if (! added)
                continue;

            ++writes;
            now = withDevice (now, std::move (next), index);

            if (const auto window = theirs.getWindowOf (id))
                setWindowPlace (song, id, *window);
        }

        // Each the song holds on a channel taken that the other holds none of, top down: a container with what it holds. A
        // lambda handed itself, not a std::function that holds it, which would allocate on libstdc++ for its references.
        const auto takeOutIn = [&] (const auto& self, const DevicePlace& owner) -> void
        {
            const auto* list = now.findList (owner);

            if (list == nullptr)
                return;

            const std::vector<DeviceID> ids (list->begin(), list->end());

            for (const auto id : ids)
            {
                const auto* found = now.find (id);

                if (found == nullptr)
                    continue;

                const auto item = *found;

                if (going.count (id.getRaw()) > 0
                    || (which (item.place) && ! theirs.holds (id, item.form) && ! theirs.standsIn (id, item.place)
                        && standInNames.count (nameOfItem (item)) == 0))
                {
                    const auto erased = eraseDevice (song, id, item.place);
                    jassert (erased); // held where now says
                    writes += erased ? 1 : 0;
                    now = withoutDevice (now, id);
                }
                else if (holdsItems (item))
                {
                    self (self, getInsidePlace (item));
                }
            }
        };

        std::vector<DevicePlace> channels;

        for (const auto& channel : now.channels)
            channels.push_back (channel.first == 0 ? DevicePlace { .onMaster = true }
                                                   : DevicePlace { .track = TrackID::fromRaw (channel.first) });

        for (const auto& channel : channels)
            takeOutIn (takeOutIn, channel);

        // Each list the other holds on a channel taken in its order there: those it names first, in their order, the others
        // after them in theirs.
        for (const auto& list : theirs.lists)
        {
            const auto* held = which (list.owner) ? now.findList (list.owner) : nullptr;

            if (held == nullptr)
                continue;

            std::vector<DeviceID> wanted;
            const auto isWanted = [&wanted] (DeviceID id) { return std::find (wanted.begin(), wanted.end(), id) != wanted.end(); };

            for (const auto id : list.order)
                if (std::find (held->begin(), held->end(), id) != held->end() && ! isWanted (id))
                    wanted.push_back (id);

            for (const auto id : *held)
                if (! isWanted (id))
                    wanted.push_back (id);

            if (const immer::flex_vector<DeviceID> order (wanted.begin(), wanted.end()); ! (order == *held))
            {
                // The list's own IDs, each once, in another order: refused never, and moved.
                const auto ordered = setDeviceListOrder (song, list.owner, order);
                jassert (ordered);
                writes += ordered ? 1 : 0;
                now = withListOrder (now, list.owner, order);
            }
        }

        return writes;
    }

    // What the store holds of the devices and chains the other holds on a channel which takes, made what the other holds of
    // them, once the devices pass put each where the other has it (now: the song's devices as it left them), through the
    // store's functions by their IDs, in the mode of the moment (model/plugins/internal/DeviceStore.h: setStoreEntries(),
    // which writes nothing where the song holds the same): a plug-in's state, program, format ID and version and its values
    // set by hand, and a chain's mute and solo; and with taken everything, a window's place too (view state, which a version
    // applied in the history leaves as it is). Each item's entries a look in the store by its ID (getStoreOf()), compared
    // before anything is written, so that the store's writer is asked only where something differs. What the other's version
    // couldn't read (a stand-in) left as the song has it. How many writes it made.
    int makeDeviceStoreLike (Song& song, const OtherDevices& theirs, const DeviceChannelsTaken& which, Taken taken, const SongDevices& now)
    {
        auto writes = 0;

        for (const auto& item : theirs.items)
        {
            const auto* ours = now.find (item.id);
            const auto isStored = item.form == DeviceValue::Form::plugin || item.form == DeviceValue::Form::chain;

            if (! which (item.place) || ours == nullptr || ! (ours->place == item.place) || (! isStored && taken == Taken::counted))
                continue;

            if (isStored)
            {
                const auto wanted = theirs.getStoreOf (item.id);

                if (! (getStoreOf (song, item.id) == wanted) && setStoreEntries (song, item.id, wanted))
                    ++writes;
            }

            if (taken != Taken::everything)
                continue;

            const auto window = getWindowPlace (song, item.id);
            const auto windowThere = theirs.getWindowOf (item.id);

            if (window == windowThere)
                continue;

            if (windowThere.has_value())
                setWindowPlace (song, item.id, *windowThere);
            else
                forgetWindowPlace (song, item.id);

            ++writes;
        }

        return writes;
    }

    // The song's devices, containers and chains, and what the store holds of them, made like the other song's, through the
    // devices' pass (makeDeviceItemsLike()) and then the store's (makeDeviceStoreLike()): the song's devices as its area
    // holds them (none read), the other's as its state holds them, of the channels which takes alone (OtherDevices); for those
    // channels, in the mode of the moment, what the other's version couldn't read left as the song has it. After the tracks'
    // pass, and before modulation's pass (a container's macros need their container) and the curves'. How many writes each made:
    // the devices' (written in the undo history alone, but as a song opens), and the store's (written outside it too: a
    // plug-in's own window, its state stored as the song saves, a chain soloed, a window moved).
    struct DeviceWrites
    {
        int items = 0;
        int store = 0;
    };

    std::atomic<std::uint64_t> storePassWrites { 0 }; // countDeviceStorePassWrites(): a count alone, which orders nothing

    DeviceWrites makeDevicesLike (Song& song, const Other& other, const DeviceChannelsTaken& which,
                                  const std::set<juce::String>& standInNames, Taken taken)
    {
        auto now = getDevicesValue (song);
        const OtherDevices theirs (other, which, now);
        DeviceWrites writes;
        writes.items = makeDeviceItemsLike (song, theirs, which, standInNames, now);
        writes.store = makeDeviceStoreLike (song, theirs, which, taken, now);

        if (! comparing)
            storePassWrites.fetch_add ((std::uint64_t) writes.store, std::memory_order_relaxed);

        return writes;
    }

    // Every track's clips made like the other's, once the rest of the song is: how many writes it made.
    int makeClipsLike (Song& song, const Other& other, bool standInsStay)
    {
        ClipPass clips (song, other, ClipPass::Elsewhere::leftForItsTrack, standInsStay);
        clips.addEveryTrack();
        return clips.run();
    }

    // The areas the song holds as values made like the other's, once the rest of the song is (its tracks first: makeTracksLike(),
    // whose tracks the clip pass gives their clips), each through its pass, a line each, in this order: the clips with their
    // notes (makeClipsLike()), then the devices with what the store holds of them (makeDevicesLike(), every channel's: before
    // modulation's pass, which gives a container's macros their container, and the curves'), then the tempo map
    // (makeTempoMapLike()), then the chord lane (makeChordLaneLike()), then the MIDI links (makeMidiLinksLike()), then the curves
    // (makeAllCurvesLike()), then the sections (makeSectionsLike()), then modulation (makeAllModulationLike()), then the sends
    // (makeAllSendsLike()), none of which reads another's but modulation's the devices'. Taken and the stand-ins' names as the
    // tracks' pass has them (the devices' store and a window's place; what the other's version couldn't read that stays where the
    // song has it). How many writes they made (the tempo map's one, where it wrote; the chord lane's one, where it wrote), of what
    // the undo history alone writes: not the devices' store's, which is written outside it too, and which a song made as copied
    // takes back (makeSongAsCopied()).
    int makeValuesLike (Song& song, const Other& other, bool standInsStay, Taken taken)
    {
        auto writes = makeClipsLike (song, other, standInsStay);
        writes += makeDevicesLike (song, other, [] (const DevicePlace&) { return true; }, other.standInNames, taken).items;
        writes += makeTempoMapLike (song, other) ? 1 : 0;
        writes += makeChordLaneLike (song, other) ? 1 : 0;
        writes += makeMidiLinksLike (song, other) ? 1 : 0; // the MIDI links' one, where it wrote
        writes += makeAllCurvesLike (song, other);
        writes += makeSectionsLike (song, other) ? 1 : 0; // the sections' one, where it wrote
        writes += makeAllModulationLike (song, other);
        writes += makeAllSendsLike (song, other);
        return writes;
    }

    // The song's count of IDs brought past every ID it holds now and past the other's count: what it took from the other
    // can hold IDs past its own count (a song opened again as it was saved before they were given), and the next item it
    // makes gets an ID that nothing of either has. The other's IDs counted in its state and its stand-ins (findNextID()). Not an
    // undo step, as the count never is.
    void countIDsPast (Song& song, const Other& other)
    {
        countIDsFrom (song, std::max (findNextID (song), findNextID (other)));
    }

    // The tracks both songs have put where the other has them: each in the folder the other has it in, where the song holds
    // that folder (else in the track list), right after the track before it there that the song holds there
    // (findTrackPlaceLike()), in the other's order (depth first: a folder put in its place before the tracks in it, so that
    // none goes into a folder in itself), each as the same element (Tracks.h: setTrackPlace(), which writes nothing for one
    // where it goes already). One the other's version couldn't read (a stand-in) too: the song's, in its place among the
    // other's. How many it moved. The song's own line's (makeSongOwnLikeIn()), and the whole song's (makeTracksLike()).
    int makeTrackOrderLike (Song& song, const Other& other)
    {
        auto writes = 0;

        for (const auto& there : other.tracks)
        {
            if (! holdsTrack (song, there.id))
                continue;

            auto folder = there.folder;

            if (folder.isValid() && ! holdsFolder (song, folder))
                folder = {};

            const auto tracks = getHeldTracks (song);

            if (setTrackPlace (song, there.id, folder, findTrackPlaceLike (tracks, folder, there.id, other, there)))
                ++writes;
        }

        return writes;
    }

    // The tracks that came into the song in an apply: each a track of the other's that the song didn't hold (an ID it didn't
    // hold before the apply: newToSong), put in the song as an element of its own (elements), which the switches' and the
    // view's pass gives the other's switches and view (makeTrackLeavesLike()). A track a version moves to another folder, and
    // the tracks inside a folder a version moves, which the song held, are none of them: where the song kept no row for one,
    // it keeps the default view.
    struct TracksCameIn
    {
        std::set<std::uint64_t> elements {};
        std::set<std::uint64_t> newToSong {};
    };

    // What the tracks' pass did: how many writes it made, and the tracks it brought into the song; and what the song's tracks
    // are to be once the whole song's passes are done (holdsTracksAsRead()): the other's as the pass read them (the read, in
    // their order, and the master), but those it couldn't read (standingIn: a stand-in's ID, the master's a stand-in).
    struct TracksMade
    {
        int writes = 0;
        TracksCameIn cameIn {};
        std::vector<TrackValue> read {};
        std::optional<TrackValue> master {};
        std::set<std::uint64_t> standingIn {};
    };

    // The IDs the other holds of items that aren't tracks: those its state's areas hold but the tracks' (IDsHeld.h:
    // forEachItemIDHeldButTracks()), and those its stand-ins held. What the tracks' pass asks before it puts a track in the song
    // whose ID the song holds as another area's item (makeTracksLike()).
    std::set<std::uint64_t> findItemIDsButTracks (const Other& other)
    {
        std::set<std::uint64_t> ids;
        forEachItemIDHeldButTracks (other.state, [&ids] (std::uint64_t id) { ids.insert (id); });

        for (const auto& each : other.standIns.all)
            ids.insert (each.itemIDs.begin(), each.itemIDs.end());

        return ids;
    }

    // The whole song's tracks, folders, returns and master made like the other's (their own fields, which folder each is in
    // and its place there: TracksValue.h, TrackValue), through the tracks' setters (model/arrangement/internal/Tracks.h:
    // setTrack(), setNewTracks(), setTrackPlace(), eraseTrack()), in the mode of the moment, each writing nothing where the
    // song holds what it would set: the first of the passes of what the song holds, as a track must be in the
    // song before the clip pass gives it its clips (ClipPass: addTrack()). The song's tracks as its area holds them
    // (findHeldTrack(), getHeldTracks(): none read), the other's as its state holds them. In this order, so that what goes frees
    // its IDs before what comes takes them (a merge gives IDs anew):
    //   1. a track of both made a folder, where the other has it as one;
    //   2. a track of both in a folder the other hasn't put at the end of the track list, as the same element, so that it
    //      stays as the folder goes (it goes where the other has it in step 6);
    //   3. each the other hasn't (a folder with what is left in it) taken away, what it holds in the song's areas erased first
    //      (Tracks.h: eraseTrackHoldings()); but one in a folder the other's version couldn't read (a stand-in), whose piece
    //      held the tracks in it, which stays as it is;
    //   4. each of both given the other's fields (setTrack()), in the folder it is in now, and the master its fields, its ID
    //      too (a version may give the master another);
    //   5. each the song hasn't added at its place (findTrackPlaceLike()), a new folder with the new tracks in it, in one
    //      action (setNewTracks()), bare: its clips, devices, modulators, sends, switches and view are the later passes' to
    //      give. One whose ID the song holds as another area's item (a device of the same number, which two lines that
    //      counted their IDs on from the same place can each have made) is put in all the same (IDsHeldElsewhere::
    //      goWithTheirAreas) where the other holds no item but tracks under any of the group's IDs (findItemIDsButTracks()):
    //      that area's pass, later, makes it the other's, which hasn't that item, so the song holds the ID twice only
    //      meanwhile. What the passes in between look up by an ID takes no item of one kind for another's: the clips' pass
    //      finds a clip by its ID among the clips and a track among the tracks; the devices' pass a device among the devices
    //      and its channel among the tracks, and the store's entries by a device's ID; the curves', the MIDI links' and the
    //      sections' passes set their values whole from the other's, finding no parameter's owner; modulation's an owner by
    //      its kind and ID (OwnerKey); and the switches' and the view's keys, the tracks', are read after every pass;
    //   6. the tracks both have put where the other has them (makeTrackOrderLike()), each as the same element, with all it
    //      holds: a plug-in on it keeps its instance;
    //   7. step 4 again for what the song couldn't hold until now (a folder made a track once the tracks in it went).
    // What the other's version couldn't read (a stand-in, or one its stand-ins' names name) stays as the song holds it, in its
    // place among the other's (step 6); and where what is counted is taken, a field the descriptions count as no change
    // (getUncountedFields(): none) stays the song's. What it wrote, and the tracks it brought in, each new to the song.
    TracksMade makeTracksLike (Song& song, const Other& other, Taken taken)
    {
        struct Theirs
        {
            TrackID id {};
            const Other::Track* there = nullptr;
            std::optional<TrackValue> value {}; // none for a stand-in
        };

        std::vector<Theirs> theirs;
        std::set<std::uint64_t> inOther, standingIn;

        for (const auto& track : other.tracks)
        {
            const auto id = track.id;

            if (! id.isValid() || ! inOther.insert (id.getRaw()).second)
                continue;

            Theirs read { .id = id, .there = &track };

            if (track.standIn != nullptr
                || other.standInNames.count (schema::TRACK.getName().toString() + ":" + juce::String ((juce::int64) id.getRaw())) > 0)
                standingIn.insert (id.getRaw());
            else if (track.value != nullptr && track.value->id == id)
                read.value = *track.value;

            theirs.push_back (std::move (read));
        }

        TracksMade made;
        const auto held = getHeldTracks (song);

        // Step 3's tracks, as the song holds them now: each the other hasn't in the track list or in a folder the other has (a
        // folder the other hasn't takes what is left in it); and step 2's, each of both in a folder the other hasn't: none in a
        // stand-in.
        std::vector<TrackID> gone, inGone;

        for (const auto& [raw, value] : held.tracks)
        {
            auto inStandIn = false;

            for (auto folder = value.parent; folder.isValid() && ! inStandIn;)
            {
                inStandIn = standingIn.count (folder.getRaw()) > 0;
                const auto* above = held.tracks.find (folder.getRaw());
                folder = above != nullptr ? above->parent : TrackID();
            }

            const auto inFolderGone = value.parent.isValid() && inOther.count (value.parent.getRaw()) == 0;

            if (inStandIn)
                continue;

            if (inOther.count (raw) == 0 && ! inFolderGone)
                gone.push_back (value.id);
            else if (inOther.count (raw) > 0 && inFolderGone)
                inGone.push_back (value.id);
        }

        const auto byID = [] (TrackID a, TrackID b) { return a.getRaw() < b.getRaw(); };
        std::sort (gone.begin(), gone.end(), byID);
        std::sort (inGone.begin(), inGone.end(), byID);

        // Each of both given the other's fields where they differ, in the folder it is in now; of those alone that the other has
        // as a folder and the song hasn't (kindsAlone: step 1). How many it wrote.
        const auto setFields = [&song, &theirs, taken] (bool kindsAlone)
        {
            auto writes = 0;

            for (auto& each : theirs)
            {
                const auto now = each.value.has_value() ? findHeldTrack (song, each.id) : std::nullopt;

                if (! now.has_value() || now->isMaster() || (kindsAlone && (! each.value->isFolder() || now->isFolder())))
                    continue;

                keepUncounted (*each.value, *now, taken);
                auto value = *each.value;
                value.parent = now->parent;

                if (setTrack (song, std::move (value)))
                    ++writes;
            }

            return writes;
        };

        // 1. A track of both the other has as a folder.
        made.writes += setFields (true);

        // 2. A track of both in a folder the other hasn't, out of it.
        for (const auto id : inGone)
            if (setTrackPlace (song, id, {}, -1))
                ++made.writes;

        // 3. Each the other hasn't.
        eraseTrackHoldings (song, gone);

        for (const auto id : gone)
            if (eraseTrack (song, id))
                ++made.writes;

        // 4. Each of both given the other's fields; and the master.
        made.writes += setFields (false);

        if (other.master.value != nullptr && other.master.value->isMaster())
        {
            auto value = *other.master.value;
            keepUncounted (value, getHeldTracks (song).master, taken);
            made.master = value;

            if (setTrack (song, std::move (value)))
                ++made.writes;
        }

        // 5. Each the song hasn't, at its place, with the tracks in it that the song hasn't either; put in where the song holds
        // one of their IDs as another area's item, where the other holds none of them but as tracks (the other's IDs found once,
        // as the first group comes).
        std::optional<std::set<std::uint64_t>> otherItems;

        const auto whereHeldElsewhere = [&otherItems, &other] (const std::vector<TrackValue>& group)
        {
            if (! otherItems.has_value())
                otherItems = findItemIDsButTracks (other);

            for (const auto& value : group)
                for (const auto id : { value.id.getRaw(), value.fader.getRaw(), value.vca.getRaw() })
                    if (id != 0 && otherItems->count (id) > 0)
                        return IDsHeldElsewhere::refused;

            return IDsHeldElsewhere::goWithTheirAreas;
        };

        for (size_t i = 0; i < theirs.size(); ++i)
        {
            const auto& each = theirs[i];

            if (! each.value.has_value() || made.cameIn.newToSong.count (each.id.getRaw()) > 0 || hasTrack (song, each.id))
                continue;

            const auto folder = each.value->parent;

            if (folder.isValid() && ! holdsTrack (song, folder))
                continue; // in a folder the song couldn't hold: not there

            std::vector<TrackValue> group { *each.value };
            std::set<std::uint64_t> inGroup { each.id.getRaw() };

            for (auto j = i + 1; j < theirs.size(); ++j)
            {
                if (const auto& inside = theirs[j];
                    inside.value.has_value() && inGroup.count (inside.value->parent.getRaw()) > 0 && ! hasTrack (song, inside.id))
                {
                    group.push_back (*inside.value);
                    inGroup.insert (inside.id.getRaw());
                }
            }

            const auto tracks = getHeldTracks (song);

            if (! setNewTracks (song, group, findTrackPlaceLike (tracks, folder, each.id, other, *each.there), whereHeldElsewhere (group)))
                continue;

            ++made.writes;

            for (const auto id : inGroup)
            {
                made.cameIn.elements.insert (id);
                made.cameIn.newToSong.insert (id);
            }
        }

        // 6. Where the other has each; 7. what the song couldn't hold before.
        made.writes += makeTrackOrderLike (song, other);
        made.writes += setFields (false);

        // What the song's tracks are to be once the passes are done.
        made.standingIn = std::move (standingIn);

        for (auto& each : theirs)
        {
            if (each.value.has_value())
                made.read.push_back (std::move (*each.value));
            else
                made.standingIn.insert (each.id.getRaw()); // and one it couldn't read
        }

        return made;
    }

    // Whether the song holds the tracks the tracks' pass read of the other (TracksMade), once the whole song's passes are done:
    // each the song holds as it read it (its folder too), the master too, and no other but one the other's version couldn't
    // read (a stand-in), or one in a folder that is one. What the whole song's passes assert, so that no track the setters
    // refused is left unseen (makeSongLike(), makeSongTheSame(), makeSongAsCopied()).
    [[maybe_unused]] bool holdsTracksAsRead (const Song& song, const TracksMade& made)
    {
        const auto tracks = getHeldTracks (song);

        if (made.master.has_value() && ! (tracks.master == *made.master))
            return false;

        std::set<std::uint64_t> read;

        for (const auto& value : made.read)
        {
            const auto* held = tracks.find (value.id);

            if (held == nullptr || ! (*held == value))
                return false;

            read.insert (value.id.getRaw());
        }

        for (const auto& [raw, value] : tracks.tracks)
        {
            auto accounted = read.count (raw) > 0;

            for (auto each = value.id; each.isValid() && ! accounted;)
            {
                accounted = made.standingIn.count (each.getRaw()) > 0;
                const auto* above = tracks.find (each);
                each = above != nullptr ? above->parent : TrackID();
            }

            if (! accounted)
                return false;
        }

        return true;
    }

    // The switches the other holds of one track (by its ID) or of the master (by 0) given to the switches (TrackSwitchesValue.h):
    // a track's mute, solo and frozen switch each set where it is on there and taken away where it isn't; the mode, the
    // master's too, set as it is there, or taken away.
    void takeSwitchesOf (const TrackSwitches& theirs, std::uint64_t key, bool track, TrackSwitches& switches)
    {
        if (track)
        {
            switches = withMute (switches, key, theirs.mutes.find (key) != nullptr);
            switches = withSolo (switches, key, theirs.solos.find (key) != nullptr);
            switches = withFrozen (switches, key, theirs.frozen.find (key) != nullptr);
        }

        const auto* mode = theirs.modes.find (key);
        switches = withAutomationMode (switches, key, mode != nullptr ? std::optional (*mode) : std::nullopt);
    }

    // A track's view as the other keeps it, the default where it keeps none.
    TrackView getViewOf (const Other& other, TrackID track)
    {
        const auto* view = other.state.tracksOutside.tracks.find (track.getRaw());
        return view != nullptr ? *view : TrackView {};
    }

    // The tracks' switches and view made like the other's (TrackSwitchesValue.h, TracksOutside.h), once the tracks' pass put
    // the tracks where the other has them (makeTracksLike()), for the tracks a pass takes (which: by their IDs) and the master's
    // where a pass takes it: each of them the song holds and the other holds, not a stand-in (what the other's version
    // couldn't read stays as the song has it). The other's switches of each (takeSwitchesOf()) and its view replacing the song's
    // of its key; through their setters, each value set once, nothing where they hold the same. Where everything is taken
    // (switching in place, the song as copied), the switches in the mode of the moment (outside the history: the song is written
    // outside it) and the view whole, the master's too. Where what is counted is taken (a version applied in the history, a line
    // put back):
    //   - the switches in the step (its Undo puts back what the song held), but those of a track new to the song (cameIn:
    //     its ID not in the song before the apply) that the switches hold no entry of (TrackSwitchesValue.h:
    //     holdsSwitchesOf()), which are written outside the history, as a maker gives a new item's (a duplicate's copy:
    //     model/arrangement/Tracks.cpp, copyTrackLeaves()): the step's Undo takes the track away and its Redo brings it back
    //     with what was written for it since (unmuted by hand). A track a step took away that kept an entry gets them in the
    //     step: written outside, that step's Undo would bring the old track back with the version's switches.
    //   - the view of a track that came into the song (cameIn: a track the pass put in as an element of its own) where the
    //     song keeps none of its ID; one it keeps (the track was in the song before: its row as it last was) stays, and so
    //     does every other track's and the master's.
    // Whether it wrote (no write the history alone holds: the switches are written outside it too).
    bool makeTrackLeavesLike (Song& song, const Other& other, const std::function<bool (std::uint64_t)>& which, bool master, Taken taken,
                              const TracksCameIn& cameIn)
    {
        auto* values = song.getValues();

        // The tracks it takes, each new one without an entry in the switches first, outside the history.
        std::vector<std::uint64_t> inStep, outsideHistory;
        const auto held = values->trackSwitches.get();
        auto outside = values->tracksOutside.get();

        for (const auto& then : other.tracks)
        {
            const auto id = then.id.getRaw();

            if (! which (id) || then.standIn != nullptr || ! holdsTrack (song, then.id))
                continue;

            const auto isNew = taken == Taken::counted && cameIn.newToSong.count (id) > 0 && ! holdsSwitchesOf (held, id);
            (isNew ? outsideHistory : inStep).push_back (id);

            if (taken == Taken::everything || (cameIn.elements.count (id) > 0 && values->tracksOutside.get().tracks.find (id) == nullptr))
                outside = withTrackView (outside, id, getViewOf (other, then.id));
        }

        const auto masterTaken = master && other.hasMaster && other.master.standIn == nullptr;

        if (masterTaken && taken == Taken::everything)
            outside = withMasterView (outside, other.state.tracksOutside.master);

        const auto& theirs = other.state.trackSwitches;
        auto newSwitches = held;

        for (const auto id : outsideHistory)
            takeSwitchesOf (theirs, id, true, newSwitches);

        const auto wroteNew = values->setSwitchesOutsideHistory (song, std::move (newSwitches));
        auto switches = values->trackSwitches.get();

        for (const auto id : inStep)
            takeSwitchesOf (theirs, id, true, switches);

        if (masterTaken)
            takeSwitchesOf (theirs, 0, false, switches);

        const auto wroteSwitches = values->setSwitches (song, std::move (switches));
        const auto wroteView = values->setTracksOutside (std::move (outside));
        return wroteNew || wroteSwitches || wroteView;
    }

    bool isEveryTrack (std::uint64_t)
    {
        return true;
    }

    // Whether the song's own pass takes the merge waiting too: the whole song's (a merge's, a version restored, Cancel Merge's
    // song before it, and switching in place: a version's song holds none, so the song's goes), not the song's own line's,
    // which always left it as it is.
    enum class MergingTaken
    {
        taken,
        left
    };

    // What the song holds of its own (SongOwnValue.h) made like the other's, as its state holds it, through its setters, in the
    // mode of the moment (the step in progress, or outside the history while the song is written outside it): what is counted
    // (Taken::counted) its own value (the outline, the notes, the numbering of IDs, patterns' speed; a merge waiting where it is
    // taken) and the key set last, the other's or none, a LASTKEY the other's version couldn't read (a stand-in) leaving the
    // song's as it is; where everything is taken, the versions' names and what it keeps of how it plays and shows besides, each
    // set once. Its count of IDs is no part of it (the callers count it). How many times its own value was written, which only a
    // step writes otherwise (SongOwnValue.h): 1, or 0 where it was the other's.
    int makeSongOwnValuesLike (Song& song, const Other& other, Taken taken, MergingTaken merging)
    {
        const auto& theirs = other.state.songOwn;
        const auto& theirStanding = other.state.songStanding;
        auto own = getSongOwn (song);
        own.outline = theirs.outline;
        own.notes = theirs.notes;
        own.idNumbering = theirs.idNumbering;
        own.patternsKeepTheirSpeed = theirs.patternsKeepTheirSpeed;

        if (merging == MergingTaken::taken)
            own.merging = theirs.merging;

        auto standing = getSongStanding (song);

        if (! other.standsInWhole (schema::LASTKEY.getName()))
            standing.lastKey = theirStanding.lastKey;

        if (taken == Taken::everything)
        {
            standing.versionsBranch = theirStanding.versionsBranch;
            standing.versionsBase = theirStanding.versionsBase;
        }

        const auto ownWrites = own == getSongOwn (song) ? 0 : 1;
        setSongOwn (song, std::move (own));
        setSongStanding (song, std::move (standing));

        if (taken == Taken::everything)
            setSongOutside (song, other.state.songOutside);

        return ownWrites;
    }

    const StandIns& noStandIns()
    {
        static const StandIns none;
        return none;
    }
} // namespace

void makeSongLike (Song& song, const SongState& state, const StandIns& standIns)
{
    Told told (song, { .kind = ApplyKind::songLike, .other = &state, .standIns = &standIns });
    const Other other (state, standIns, true);
    const auto tracks = makeTracksLike (song, other, Taken::counted);
    makeSongOwnValuesLike (song, other, Taken::counted, MergingTaken::taken);
    makeValuesLike (song, other, true, Taken::counted);
    makeTrackLeavesLike (song, other, isEveryTrack, true, Taken::counted, tracks.cameIn);
    countIDsPast (song, other);

    // The song's tracks the other's, and no ID held twice: what the tracks' pass put in beside another area's item of its ID
    // (makeTracksLike()), that area's pass took out.
    jassert (holdsTracksAsRead (song, tracks));
    jassert (findIDHeldTwice (song) == 0);
    told.tell (song, true);
}

void makeSongTheSame (Song& song, const SongState& state, const StandIns& standIns)
{
    Told told (song, { .kind = ApplyKind::songTheSame, .other = &state, .standIns = &standIns });

    {
        // Outside the history (Song::OutsideHistory). What the other's version couldn't read stays where it is, but not by the
        // stand-ins' names alone: a song switched to in place is that song, never one kept beside it.
        const Song::OutsideHistory outside (song);
        const Other other (state, standIns, false);

        // Its count of IDs the larger of the two: what either branch made keeps an ID of its own.
        const auto next = std::max (findNextID (song), findNextID (other));
        [[maybe_unused]] const auto tracks = makeTracksLike (song, other, Taken::everything);
        makeSongOwnValuesLike (song, other, Taken::everything, MergingTaken::taken);
        makeValuesLike (song, other, false, Taken::everything);
        makeTrackLeavesLike (song, other, isEveryTrack, true, Taken::everything, {});
        countIDsFrom (song, next);
        song.getHistory().clear();
        jassert (holdsTracksAsRead (song, tracks)); // as makeSongLike()'s
        jassert (findIDHeldTwice (song) == 0);
    }

    told.tell (song, true);
}

void makeSongAsCopied (Song& song, const SongState& now)
{
    Told told (song, { .kind = ApplyKind::songAsCopied, .other = &now, .standIns = &noStandIns() });

    {
        const Song::OutsideHistory outside (song);
        const Other other (now, noStandIns(), false);

        // Everything, outside the history, and its count of IDs as the state's: what the history holds is the state's already,
        // so that only what changed without it differs (a property set without a step, view state, the count of IDs). Its
        // clips, its tempo map, its chord lane, its curves and its devices among what the history holds: every change of one is
        // an undo step, so none differs (an Undo of a step below would lose what was written of one here: ValueArea.h); the
        // passes write nothing of them, nor of the tracks' own fields and places, which only a step changes. What the devices'
        // store holds (a plug-in's state stored, a chain soloed) and a window's place are written outside the history too, and
        // taken back here as they differ.
        [[maybe_unused]] const auto tracks = makeTracksLike (song, other, Taken::everything);
        // Of the song's own, what changed outside the history: its names, the key set last, the loop; never its own value.
        [[maybe_unused]] const auto ownWrites = makeSongOwnValuesLike (song, other, Taken::everything, MergingTaken::taken);
        [[maybe_unused]] const auto valueWrites = makeValuesLike (song, other, false, Taken::everything);
        jassert (tracks.writes + valueWrites + ownWrites == 0);

        // The tracks' switches and view, the devices' store and windows' places, which the song writes outside the history
        // too and keeps of items it no longer holds for an Undo that may bring one back, put back whole as they were when the
        // state was taken, outside the history: so what the passes wrote of a track or a device the song doesn't hold now (a
        // version's track of an ID Now deleted, which an Undo brings back with its own) is gone, and so is all a version's
        // kept under IDs past the state's count. Then its count of IDs the state's, as it was: never a change.
        auto* values = song.getValues();
        values->setSwitchesOutsideHistory (song, now.trackSwitches);
        values->setTracksOutside (now.tracksOutside);
        values->storeOutsideHistory (song, now.deviceStore);
        values->devicesOutside.set (now.devicesOutside);
        countIDsFrom (song, now.nextID);
        jassert (holdsTracksAsRead (song, tracks)); // as makeSongLike()'s
        jassert (findIDHeldTwice (song) == 0);
    }

    told.tell (song, true);
}

namespace
{
    // A line's track as each song holds it, and what the line gives the song of the other's tracks, worked out before anything
    // is written (makeTrackLike()): the line's track where both hold it (its value, the master's for the master's line), or
    // where the song hasn't it, the line's track with the tracks in it the song holds nowhere, in the other's order (tracks);
    // nothing where the other hasn't it, or couldn't read it (a stand-in).
    struct LineTracks
    {
        TrackID id {};
        std::optional<TrackValue> live {};
        const Other::Track* then = nullptr; // the other's, the master's for the master's line
        bool thenIsMaster = false;
        std::vector<TrackValue> given {};
        std::vector<TrackID> tracks {};
    };

    LineTracks readLineTracks (const Song& song, ChannelRef channel, const Other& other)
    {
        LineTracks line;

        if (channel.onMaster)
        {
            // The master's line by its kind: the master in each song, whatever its ID there (a version may give the master
            // another), never taken for one the other hasn't, added since and taken away, or gone since and added beside it.
            line.live = getHeldTracks (song).master;
            line.then = other.hasMaster ? &other.master : nullptr;
            line.thenIsMaster = true;
            line.id = line.live->id;
        }
        else
        {
            // A track's line by its ID, among the tracks alone in each song: the song's as the tracks' area holds it (no element
            // read), the other's as its state holds it; never the master, whose ID in either song a track of the other can hold
            // (another computer's version, or one whose master was given a new ID as its damaged one was read).
            line.id = channel.track;

            if (auto live = findHeldTrack (song, channel.track); live.has_value() && ! live->isMaster())
                line.live = std::move (live);

            line.then = other.findTrack (channel.track);
        }

        if (line.then == nullptr || line.then->standIn != nullptr)
            return line;

        if (line.live.has_value())
        {
            if (const auto* value = line.then->value; value != nullptr && value->isMaster() == line.live->isMaster())
                line.given.push_back (*value);

            return line;
        }

        // Gone since: the tracks it held that the song holds nowhere now come back with it (one it holds stays where it is,
        // with what is in it); not what the other's version couldn't read (a stand-in), which isn't in the song now either. A
        // lambda handed itself, not a std::function that holds it, which would allocate on libstdc++ for its references.
        const auto collect = [&line, &song, &other] (const auto& self, const Other::Track& track) -> void
        {
            if (track.value == nullptr || track.value->isMaster())
                return;

            line.given.push_back (*track.value);
            line.tracks.push_back (track.id);

            for (const auto child : other.getList (track.id))
                if (const auto* inside = other.findTrack (child);
                    inside != nullptr && inside->standIn == nullptr && ! hasTrack (song, child))
                    self (self, *inside);
        };

        collect (collect, *line.then);
        return line;
    }

    // Whether a line would give a track an ID (its own, its fader's or its VCA's) that the song holds now for another item than
    // the line's track as it is: another track, a fader or a VCA, a device, a container or a chain, a send, a modulator or a
    // macro, a clip, a section (IDsHeld.h: forEachItemIDHeld()). Such an item stays where the line's passes don't reach it (a
    // device on another track), and the song would hold the ID twice; refused whether the line's passes would take that item
    // away or not, which only the whole song's passes can tell (makeTracksLike()). Two lines that counted their IDs on from the
    // same place make it (another computer's branch switched to or restored). Nothing walked where the line gives the song's
    // own IDs alone (a track of both, its fader and VCA as they are).
    bool givesIDsHeldElsewhere (const Song& song, const LineTracks& line)
    {
        std::set<std::uint64_t> own, wanted;

        if (line.live.has_value())
            own = { line.live->id.getRaw(), line.live->fader.getRaw(), line.live->vca.getRaw() };

        for (const auto& value : line.given)
            for (const auto id : { value.id.getRaw(), value.fader.getRaw(), value.vca.getRaw() })
                if (id != 0 && own.count (id) == 0)
                    wanted.insert (id);

        if (wanted.empty())
            return false;

        auto held = false;
        forEachItemIDHeld (song, [&wanted, &held] (std::uint64_t id) { held = held || wanted.count (id) > 0; });
        return held;
    }

    // What automation names in a channel of the other's (a track's by its ID, or the master's), as the versions' differences
    // read it (SongDiff.h: getAutomatableIDs()), and what its stand-ins held of it: each whose nearest channel is that one, and
    // none in a clip.
    std::set<std::uint64_t> getAutomatableIDsOf (const Other& other, TrackID track, bool master)
    {
        auto ids = master ? getMasterAutomatableIDs (other.state) : getAutomatableIDs (other.state, track);

        for (const auto& standIn : other.standIns.all)
        {
            for (int i = standIn.path.size(); --i >= 0;)
            {
                const auto& name = standIn.path[i];

                if (isNamed (name, schema::CLIP.getName()))
                    break;

                if (isNamed (name, schema::TRACK.getName()) || isNamed (name, schema::MASTER.getName()))
                {
                    if (master ? isNamed (name, schema::MASTER.getName()) : isNamed (name, schema::TRACK.getName(), track.getRaw()))
                        ids.insert (standIn.automatable.begin(), standIn.automatable.end());

                    break;
                }
            }
        }

        return ids;
    }

    // The names of the stand-ins in a channel of the other's, or in what is in it (a folder's tracks): a track's by its ID, or
    // the master's.
    std::set<juce::String> findStandInNamesIn (const Other& other, TrackID track, bool master)
    {
        std::set<juce::String> found;

        for (const auto& standIn : other.standIns.all)
        {
            for (const auto& name : standIn.path)
            {
                if (master ? isNamed (name, schema::MASTER.getName()) : isNamed (name, schema::TRACK.getName(), track.getRaw()))
                {
                    found.insert (nameOf (standIn));
                    break;
                }
            }
        }

        return found;
    }

    bool makeTrackLikeIn (Song& song, LineTracks line, const Other& other)
    {
        const auto id = line.id;
        const auto& live = line.live;
        const auto* then = line.then;

        if (! live.has_value() && then == nullptr)
            return false;

        // A track the other's version couldn't read stays as it is.
        if (then != nullptr && then->standIn != nullptr)
            return true;

        // Its devices' automation, of what either of them holds: its fader's and VCA's, its devices', its sends' levels', and its
        // modulators' and macros' (its containers' macros included), the song's read by its ID from where the song keeps each
        // (Tracks.h: getAutomatableIDs()), the other's from its state (getAutomatableIDsOf()); the master's line the master's.
        const auto isMaster = live.has_value() ? live->isMaster() : line.thenIsMaster;
        auto devices = getAutomatableIDs (song, id);

        if (then != nullptr)
            devices.merge (getAutomatableIDsOf (other, then->id, line.thenIsMaster));

        // Its clips, and those of the tracks that come back with it, in a pass of their own once the rest is done: what the
        // track holds that the other song holds on another track goes there, as it is now. And the tracks whose devices,
        // modulators, macros and sends the line carries (the devices pass's, the modulation pass's and the sends pass's,
        // below): its own, and those that come back with it; the master's line the master's.
        ClipPass clips (song, other, ClipPass::Elsewhere::sentThere, true);
        std::set<std::uint64_t> lineTracks { id.getRaw() };
        const auto isLineTrack = [&lineTracks] (TrackID track) { return lineTracks.count (track.getRaw()) > 0; };
        const auto isLineChannel = [isMaster, &lineTracks] (const DevicePlace& place)
        { return isMaster ? place.onMaster : ! place.onMaster && lineTracks.count (place.track.getRaw()) > 0; };
        const auto standInNames = then != nullptr ? findStandInNamesIn (other, then->id, line.thenIsMaster) : std::set<juce::String>();
        auto devicesDone = false;
        TracksCameIn cameBack; // the tracks that came back with it, new to the song: their switches and view from the other

        if (live.has_value() && then != nullptr)
        {
            // Its own fields, the other's (the master's ID too), through the tracks' setter (Tracks.h: setTrack()), which writes
            // nothing where they are the song's already; where it is (its folder, its place there) the song's own line's
            // (makeSongOwnLikeIn()), as a line always left it. What it held then that is somewhere else now (a device moved into
            // a container on another track) comes back from there, and what it holds now that the other song holds somewhere
            // else goes there, by the devices pass (below).
            if (! line.given.empty())
            {
                auto value = std::move (line.given.front());
                value.parent = live->parent;
                keepUncounted (value, *live, Taken::counted);
                setTrack (song, std::move (value));
            }

            clips.addTrack (id);
        }
        else if (live.has_value())
        {
            // Added since: taken away. The tracks in it (a folder's) are things of their own, which stay: where it was, in
            // their order, as ungrouping a folder leaves them, each as the same element (Tracks.h: setTrackPlace()). And what it
            // holds that the other song holds somewhere else (a clip moved onto it, a device moved into a container on another
            // track) goes there first; the rest of its devices with it.
            clips.sendHome (id);
            makeDevicesLike (song, other, isLineChannel, standInNames, Taken::counted);
            devicesDone = true;
            makeSendsLike (song, other, isLineTrack); // its sends the other holds on another track, sent there first

            // The song's tracks as they are now, a value of the pass's own: the list walked is its, which the moves below
            // don't free (each makes the song's next value, not this one).
            const auto tracks = getHeldTracks (song);
            auto place = findIndexIn (tracks, live->parent, id) + 1;

            if (const auto* inside = tracks.findList (id))
                for (const auto track : *inside)
                    setTrackPlace (song, track, live->parent, place++);

            // What it holds itself in the song's areas, its tracks out of it now, erased before it goes (Tracks.h:
            // eraseTrackHoldings()). Then a clip on another track left the only one of its alias group (an alias of one of its
            // clips) leaves the group, as deleteTracks() unlinks it.
            eraseTrackHoldings (song, { id });
            eraseTrack (song, id);
            unlinkLoneClips (song);
        }
        else
        {
            // Gone since: back where it was, after the track before it there, with the tracks it held that the song holds
            // nowhere now (one it holds stays where it is, with what is in it), in one action, bare (Tracks.h: setNewTracks()),
            // each as the other holds it (readLineTracks()); and what they held that is elsewhere now back from there (their
            // devices by the devices pass, below); without what the other's version couldn't read (a stand-in), which isn't in
            // the song now either.
            auto& made = line.given;

            if (! made.empty())
            {
                // In the folder the other has it in, where the song holds that folder; else in the track list.
                auto folder = then->folder;

                if (folder.isValid() && ! holdsFolder (song, folder))
                    folder = {};

                made.front().parent = folder;
                const auto tracks = getHeldTracks (song);
                setNewTracks (song, made, findTrackPlaceLike (tracks, folder, id, other, *then));
            }

            // Its clips, and those of the tracks in it that came back with it; and their devices, modulators and macros, which
            // the values put in hold none of; and their automation, as the other song holds what it is of.
            for (const auto track : line.tracks)
            {
                clips.addTrack (track);
                lineTracks.insert (track.getRaw());
                devices.merge (getAutomatableIDsOf (other, track, false));
            }

            cameBack.elements = lineTracks;
            cameBack.newToSong = lineTracks;
        }

        // Its devices, containers and chains and what the store holds of them, and those of the tracks that came back with it,
        // once the tracks are where the other has them, and before the curves' and modulation's passes (a container's macros
        // need their container): what it holds that the other holds on another track sent there as it is now.
        if (! devicesDone)
            makeDevicesLike (song, other, isLineChannel, standInNames, Taken::counted);

        clips.run();
        makeCurvesLike (
            song, other, [&devices] (const ParameterRef& parameter) { return devices.count (parameter.device.getRaw()) > 0; }, false);

        // Its modulators and macros, and those of the containers on it, and those of the tracks that came back with it (a
        // folder's, gone since): the master's line the master's.
        makeModulationLike (
            song, other, [isMaster, &lineTracks] (const ModulatorValue& value)
            { return isMaster ? value.place.onMaster : ! value.place.onMaster && lineTracks.count (value.place.track.getRaw()) > 0; });

        // Its sends, and those of the tracks that came back with it: the master's line none.
        if (! isMaster)
            makeSendsLike (song, other, isLineTrack);

        // Its switches, and those of the tracks that came back with it, with their view where the song keeps none: the
        // master's line the master's mode.
        makeTrackLeavesLike (
            song, other, [isMaster, &lineTracks] (std::uint64_t track) { return ! isMaster && lineTracks.count (track) > 0; }, isMaster,
            Taken::counted, cameBack);

        return true;
    }

    void makeSongOwnLikeIn (Song& song, const Other& other)
    {
        // Its tempo map, through the tempo pass; its chord lane, through the lane pass; its sections, through the sections pass;
        // its own value and the key set last, through the song's own pass (a merge waiting left as it is, as the line always left
        // it; a LASTKEY the other's version couldn't read, a stand-in, which only a piece that isn't Phazite's can make, leaves
        // the song's as it is): each as the other has it, or none, in this order.
        makeTempoMapLike (song, other);
        makeChordLaneLike (song, other);
        makeSectionsLike (song, other);
        makeSongOwnValuesLike (song, other, Taken::counted, MergingTaken::left);

        // The tracks both have, in the other's order: in its folders, and in its order there, each as the same element.
        makeTrackOrderLike (song, other);
    }
} // namespace

bool makeTrackLike (Song& song, ChannelRef line, const SongState& state, const StandIns& standIns)
{
    Told told (song, { .kind = ApplyKind::trackLike, .other = &state, .standIns = &standIns, .line = line });
    const Other other (state, standIns, true);
    auto tracks = readLineTracks (song, line, other);
    auto done = false;

    // Refused before anything is written, the song's count of IDs too.
    if (! givesIDsHeldElsewhere (song, tracks))
    {
        done = makeTrackLikeIn (song, std::move (tracks), other);
        countIDsPast (song, other);
    }

    told.tell (song, done);
    return done;
}

bool givesTrackIDsHeldElsewhere (const Song& song, ChannelRef line, const SongState& state, const StandIns& standIns)
{
    Told told (song, { .kind = ApplyKind::trackIDsHeldElsewhere, .other = &state, .standIns = &standIns, .line = line });
    const Other other (state, standIns, true);
    const auto gives = givesIDsHeldElsewhere (song, readLineTracks (song, line, other));
    told.tell (song, gives);
    return gives;
}

void makeSongOwnLike (Song& song, const SongState& state, const StandIns& standIns)
{
    Told told (song, { .kind = ApplyKind::songOwnLike, .other = &state, .standIns = &standIns });
    const Other other (state, standIns, true);
    makeSongOwnLikeIn (song, other);
    countIDsPast (song, other);
    told.tell (song, true);
}

void setApplyReference (ApplyReference reference)
{
    applyReference.store (reference);
}

ApplyReference getApplyReference() noexcept
{
    return applyReference.load();
}

namespace
{
    // An element of a merge's side whose piece, or part of it, couldn't be read (SongPieces.h: joinSong()).
    bool isStandIn (const ElementTree& element)
    {
        return element.hasProperty (schema::versions::missing);
    }

    // The song's own as a PHAZITE of the file's form (ElementTree.h): its properties, then its LASTKEY, PIANOROLL and MERGING,
    // each where held, as whole state writes them (SongOwnValue.h).
    ElementTree writeSongOwnTree (const SongOwnValue& own, const SongStanding& standing, const SongOutside& outside)
    {
        return writeElementTreeOf (
            [&own, &standing, &outside] (VirtualSink& sink)
            {
                sink.begin (schema::PHAZITE);
                writeSongOwnProperties (sink, own, standing, outside);

                for (const auto* type : { &schema::LASTKEY, &schema::PIANOROLL, &schema::MERGING })
                    writeSongOwnElement (sink, type->getName(), own, standing, outside);

                sink.end();
            });
    }
} // namespace

AreaChoice chooseSongOwnClash (Song& song, const MergeClash& clash, int value, const MergeSides&)
{
    // A property of the song's own (PHAZITE's: a path of no element), or the song's LASTKEY, which merges whole
    // (SongMerge.cpp: mergesWhole()), or anything in one of its LASTKEY, PIANOROLL and MERGING.
    const auto isOwnProperty = clash.path.isEmpty() && clash.property.isValid() && isSongOwnProperty (clash.property);
    const auto isInOwnElement =
        ! clash.path.isEmpty()
        && (clash.path[0].startsWith (schema::LASTKEY.toString() + ":") || clash.path[0].startsWith (schema::PIANOROLL.toString() + ":")
            || clash.path[0].startsWith (schema::MERGING.toString() + ":"));

    if (! isOwnProperty && ! isInOwnElement)
        return AreaChoice::notTheArea;

    if (! juce::isPositiveAndBelow (value, 3))
        return AreaChoice::refused;

    const juce::var* values[] = { &clash.base, &clash.ours, &clash.theirs };
    const ElementTree* elements[] = { &clash.baseElement, &clash.oursElement, &clash.theirsElement };

    // The song's own as it holds it, with what the side chosen holds there in place of its own, read as the song holds it:
    // the property's value, or none where that side had none; the key set last whole, or none.
    auto chosen = writeSongOwnTree (getSongOwn (song), getSongStanding (song), getSongOutside (song));

    if (isOwnProperty)
    {
        // Only what is counted is merged (a merge reports nothing of the versions' names nor of how the song plays and shows):
        // the song's own value's properties.
        if (schema::isUncountedProperty (chosen.getType(), clash.property))
            return AreaChoice::refused;

        if (values[value]->isVoid())
            chosen.removeProperty (clash.property);
        else
            chosen.setProperty (clash.property, *values[value]);

        // Refused where the song can't hold the value as that side has it (a commit's song may come from anyone: a numbering
        // not of its digits), which the value read back would write otherwise.
        const auto own = readHeldSongOwn (chosen);
        const auto written = writeSongOwnTree (own, {}, {});
        const auto* held = written.getPropertyPointer (clash.property);

        if (values[value]->isVoid() ? held != nullptr : (held == nullptr || ! isSameValue (*held, *values[value])))
            return AreaChoice::refused;

        setSongOwn (song, own);
        return AreaChoice::chosen;
    }

    // The key set last, whole, the side chosen's or none: never a property of it, nor what is deeper, nor a merge waiting's
    // or the piano roll's grid (which no merge reports), nor one that stands in for what its version couldn't read.
    const auto& element = *elements[value];

    if (clash.property.isValid() || clash.path.size() != 1 || ! clash.path[0].startsWith (schema::LASTKEY.toString() + ":")
        || (element.isValid() && (! element.hasType (schema::LASTKEY) || isStandIn (element))))
        return AreaChoice::refused;

    // Set through the song's standing (whole state writes its LASTKEY after the root's other children: SongOwnArea.h).
    if (const auto held = chosen.getChildWithName (schema::LASTKEY); held.isValid())
        chosen.removeChild (held);

    if (element.isValid())
        chosen.appendChild (element.createCopy());

    auto standing = getSongStanding (song);
    standing.lastKey = readHeldSongStanding (chosen).lastKey;

    // Refused where the side's element holds no key the song can hold (no root: SongOwnValue.h, readHeldSongStanding()).
    if (element.isValid() && ! standing.lastKey.has_value())
        return AreaChoice::refused;

    setSongStanding (song, std::move (standing)); // in the choice's step, as a version applied sets it
    return AreaChoice::chosen;
}

int removeBrokenReferences (Song& song)
{
    // The IDs of what the song holds that something can name: its tracks' (each track's, its fader's and its VCA's, and the
    // master's), from what the tracks' area holds (no element read), and those its other areas hold (IDsHeld.h:
    // forEachNameableIDHeld(): a modulator's, a macro's, a send's and a device's).
    const auto held = getHeldTracks (song);
    std::set<std::uint64_t> items, tracks;
    forEachIDHeld (held, [&items] (std::uint64_t id) { items.insert (id); });

    for (const auto& entry : held.tracks)
        tracks.insert (entry.first);

    forEachNameableIDHeld (song, [&items] (std::uint64_t id) { items.insert (id); });
    std::vector<DeviceID> sidechains;

    for (const auto& [id, device] : getDevicesValue (song).devices)
        if (device.sidechain.isValid() && tracks.count (device.sidechain.getRaw()) == 0)
            sidechains.push_back (device.id);

    // A modulation of a parameter of an item the song hasn't, through modulation's code.
    const auto modulations = (size_t) forgetModulationsOf (song, [&items] (DeviceID device) { return items.count (device.getRaw()) == 0; });

    // A sidechain that listens to a track the song hasn't turned off through the devices' setter, by its device's ID
    // (Mixer.h: setDeviceFields()).
    for (const auto device : sidechains)
        setDeviceFields (song, device, [] (DeviceValue& value) { value.sidechain = {}; });

    // And what an edit takes away with what it names (model/mixer/internal/Mixer.h): a send to a return that is gone, with
    // what modulated it, and a pad's track whose drum sampler is gone; so that the song is as makeDocumentConsistent() leaves it.
    // Then a sidechain that would hear the device's own sound round a loop, which two lines' changes can make together (one
    // a sidechain, the other a send), as an edit that makes one lets it go (Sidechain.h: forgetSidechainLoops()).
    // The song's sends, as its area holds them (SendsValue.h: getSendsValue()).
    const auto countSends = [&song] { return (int) getSendsValue (song).sends.size(); };

    // The devices that listen to a sidechain, as the devices' area holds them.
    const auto countSidechains = [&song]
    {
        const auto& devices = getDevicesValue (song).devices;
        return (int) std::count_if (devices.begin(), devices.end(), [] (const auto& each) { return each.second.sidechain.isValid(); });
    };

    // The channels' saved outputs (Schema.h: trackOutput), which one naming what is gone or another kind of channel loses,
    // and one that two lines' changes make into a loop of sound (Sidechain.h: forgetOutputLoops(), the sidechains' after).
    const auto countOutputs = [&song]
    {
        const auto& all = getTracksValue (song).tracks;
        return (int) std::count_if (all.begin(), all.end(), [] (const auto& each) { return each.second.output.isValid(); });
    };

    // And returns sending to each other round a loop, which two lines' sends make together too (Sidechain.h: forgetSendLoops(),
    // which takes what names the sends it takes away), counted with the sends.
    const auto sendsBefore = countSends();
    const auto outputsBefore = countOutputs();
    forgetWhatNamesTheGone (song);
    forgetSendLoops (song);
    const auto sidechainsBefore = countSidechains();
    forgetOutputLoops (song);

    return (int) (modulations + sidechains.size()) + sendsBefore - countSends() + sidechainsBefore - countSidechains() + outputsBefore
           - countOutputs();
}

std::uint64_t countDeviceStorePassWrites() noexcept
{
    return storePassWrites.load (std::memory_order_relaxed);
}
} // namespace phazite
