// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/WholeState.h"
#include "Song.h"
#include "internal/ChordLaneArea.h"
#include "internal/ClipsArea.h"
#include "internal/CurvesArea.h"
#include "internal/DeviceStoreArea.h"
#include "internal/DevicesArea.h"
#include "internal/ElementSink.h"
#include "internal/MidiLinksArea.h"
#include "internal/ModulationArea.h"
#include "internal/Schema.h"
#include "internal/SectionsArea.h"
#include "internal/SendsArea.h"
#include "internal/SongOwnArea.h"
#include "internal/TempoMapArea.h"
#include "internal/TracksArea.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace phazite
{
namespace
{
    using Form = DeviceValue::Form;

    // The root's elements in the order the description gives them (Schema.h: those that go in PHAZITE, in the order they are
    // described), made once.
    const std::vector<juce::Identifier>& getRootOrder()
    {
        static const std::vector<juce::Identifier> order = []
        {
            std::vector<juce::Identifier> types;

            for (const auto* element : schema::getElements())
                if (element->goesIn (schema::PHAZITE))
                    types.push_back (*element);

            return types;
        }();

        return order;
    }

    // Whether a state's root holds an element of the places the areas write in (SongState.h): its TEMPOMAP, TRACKS and MASTER
    // always; its AUTOMATION, MIDILINKS and SECTIONS while they hold an entry; its CHORDLANE while the lane is placed. None for
    // the song's own elements (LASTKEY, PIANOROLL, MERGING), which its own writer writes where its values hold them.
    bool holdsPlace (const SongState& state, const juce::Identifier& type)
    {
        if (type == schema::TEMPOMAP || type == schema::TRACKS || type == schema::MASTER)
            return true;

        if (type == schema::AUTOMATION)
            return ! state.curves.order.empty();

        if (type == schema::MIDILINKS)
            return ! state.midiLinks.links.empty();

        if (type == schema::SECTIONS)
            return ! state.sections.sections.empty();

        if (type == schema::CHORDLANE)
            return state.chordLane.placed;

        return false;
    }

    // Whole songs written as trees (writeSongTree()), and those of them on the message thread; and as text: the counts.
    std::atomic<int> treesWritten { 0 }, treesWrittenOnMessageThread { 0 }, textsWritten { 0 }, textsWrittenOnMessageThread { 0 };

    template <ElementSink Sink>
    void writeDeviceItem (Sink& out, const SongState& state, DeviceID id);

    // An owner's modulators and macros (a channel's, a container's), each in its list's order.
    template <ElementSink Sink>
    void writeModulatorsOf (Sink& out, const SongState& state, const ModulatorPlace& owner)
    {
        if (const auto* list = state.modulation.findList (owner))
            for (const auto id : *list)
                if (const auto* value = state.modulation.find (id))
                    writeModulator (out, *value);
    }

    // The items of a list of the devices' (a channel's, a container's chains, a chain's devices), each whole.
    template <ElementSink Sink>
    void writeDeviceList (Sink& out, const SongState& state, const immer::flex_vector<DeviceID>* list)
    {
        if (list != nullptr)
            for (const auto id : *list)
                writeDeviceItem (out, state, id);
    }

    // A DEVICE, CONTAINER or CHAIN of the state whole: its own properties (DevicesValue.h), what the store holds of it as
    // properties (a plug-in's state, program, format ID and version; a chain's mute and solo: DeviceStoreValue.h) and a device's
    // window's place; then a device's SOUNDS and VALUES, a plug-in's VALUEs, a container's CHAINs with their DEVICEs and its
    // MACROs.
    template <ElementSink Sink>
    void writeDeviceItem (Sink& out, const SongState& state, DeviceID id)
    {
        const auto* value = state.devices.find (id);

        if (value == nullptr)
            return;

        out.begin (getDeviceElementType (*value));
        writeDeviceProperties (out, *value);

        if (value->form == Form::chain || value->form == Form::plugin)
            writeStoreProperties (out, state.deviceStore, id, value->form == Form::chain);

        if (value->form == Form::own || value->form == Form::plugin)
            if (const auto window = state.devicesOutside.findWindow (id))
                writeWindowPlace (out, *window);

        writeDeviceSounds (out, *value);

        if (value->form == Form::plugin)
            writeStoreValues (out, state.deviceStore, id);

        if (value->form == Form::container)
        {
            writeDeviceList (out, state, state.devices.chains.find (id.getRaw()));
            writeModulatorsOf (out, state, { .track = value->place.track, .onMaster = value->place.onMaster, .container = id });
        }
        else if (value->form == Form::chain)
        {
            writeDeviceList (out, state, state.devices.chainDevices.find (id.getRaw()));
        }

        out.end();
    }

    // A TRACK of the state whole: its own properties (TracksValue.h), its switches (TrackSwitchesValue.h) and its view's
    // (TracksOutside.h); then its clips with their notes, in the track's order (ClipsValue.h); its devices and containers; a
    // folder's TRACKs, each written the same (where `withTracksInside`); its LANES; its modulators and macros; its sends.
    template <ElementSink Sink>
    void writeTrack (Sink& out, const SongState& state, const TrackValue& track, bool withTracksInside = true)
    {
        const auto id = track.id.getRaw();
        const auto& switches = state.trackSwitches;
        const auto* view = state.tracksOutside.tracks.find (id);

        out.begin (schema::TRACK);
        writeTrackProperties (out, track);

        if (switches.mutes.find (id) != nullptr || switches.solos.find (id) != nullptr || switches.frozen.find (id) != nullptr
            || switches.modes.find (id) != nullptr)
            writeSwitches (out, switches, id, true);

        if (view != nullptr)
            writeViewProperties (out, *view);

        if (const auto* clips = state.clips.tracks.find (id))
            for (const auto clip : *clips)
                if (const auto* value = state.clips.find (clip))
                {
                    const auto* notes = state.notes.find (clip);

                    // A clip a cutter kept from the split before (SongPieces.h: SplitMemory) is given whole, unwritten.
                    if constexpr (std::is_same_v<Sink, VirtualSink>)
                        if (out.writeKeptClip (*value, notes))
                            continue;

                    writeClip (out, *value, notes);
                }

        writeDeviceList (out, state, state.devices.findList (makeChannelPlace (track.id, false)));

        if (const auto* list = withTracksInside ? state.tracks.findList (track.id) : nullptr)
            for (const auto inside : *list)
                if (const auto* value = state.tracks.tracks.find (inside.getRaw()))
                    writeTrack (out, state, *value);

        if (view != nullptr)
            writeLanes (out, *view);

        writeModulatorsOf (out, state, { .track = track.id });

        if (const auto* sends = state.sends.tracks.find (id))
            for (const auto send : *sends)
                if (const auto* value = state.sends.find (send))
                    writeSend (out, *value);

        out.end();
    }

    // The MASTER of the state whole: its own properties, its mode and its view's; its devices, its LANES, its modulators.
    template <ElementSink Sink>
    void writeMaster (Sink& out, const SongState& state)
    {
        out.begin (schema::MASTER);
        writeTrackProperties (out, state.tracks.master);
        writeSwitches (out, state.trackSwitches, 0, false);
        writeViewProperties (out, state.tracksOutside.master);
        writeDeviceList (out, state, state.devices.findList (makeChannelPlace ({}, true)));
        writeLanes (out, state.tracksOutside.master);
        writeModulatorsOf (out, state, { .onMaster = true });
        out.end();
    }

    // One of the root's places, where the state holds it: its TEMPOMAP, TRACKS, MASTER, AUTOMATION, MIDILINKS, SECTIONS and
    // CHORDLANE, each with what its area holds; and the song's own elements (LASTKEY, PIANOROLL, MERGING), where its values
    // hold them.
    template <ElementSink Sink>
    void writeRootPlace (Sink& out, const SongState& state, const juce::Identifier& type)
    {
        if (! holdsPlace (state, type))
        {
            writeSongOwnElement (out, type, state.songOwn, state.songStanding, state.songOutside);
            return;
        }

        if (type == schema::MASTER)
        {
            writeMaster (out, state);
            return;
        }

        out.begin (type);

        if (type == schema::TEMPOMAP)
        {
            writeTempoMapEntries (out, state.tempoMap);
        }
        else if (type == schema::TRACKS)
        {
            if (const auto* list = state.tracks.findList ({}))
                for (const auto id : *list)
                    if (const auto* track = state.tracks.tracks.find (id.getRaw()))
                        writeTrack (out, state, *track);
        }
        else if (type == schema::AUTOMATION)
        {
            writeCurveEntries (out, state.curves);
        }
        else if (type == schema::MIDILINKS)
        {
            writeMidiLinkEntries (out, state.midiLinks);
        }
        else if (type == schema::SECTIONS)
        {
            writeSectionEntries (out, state.sections);
        }
        else if (type == schema::CHORDLANE)
        {
            writeChordLaneEntries (out, state.chordLane);
        }

        out.end();
    }

    // The song whole, as its file holds it: its root with the song's own properties and its count of IDs (SongOwnValue.h), then
    // its places in the description's order (getRootOrder()), each where the state holds it.
    template <ElementSink Sink>
    void writeSong (Sink& out, const SongState& state)
    {
        out.begin (schema::PHAZITE);
        writeSongOwnProperties (out, state.songOwn, state.songStanding, state.songOutside);

        if (state.nextID != 0)
            out.set (schema::nextID, (std::int64_t) state.nextID);

        for (const auto& type : getRootOrder())
            writeRootPlace (out, state, type);

        out.end();
    }

    // Whether the message thread is the one asking (what the counts tell apart).
    bool isOnMessageThread()
    {
        return juce::MessageManager::existsAndIsCurrentThread();
    }
} // namespace

//==============================================================================
juce::ValueTree copyWholeSong (const Song& song)
{
    JUCE_ASSERT_MESSAGE_THREAD
    return writeSongTree (getSongState (song));
}

SongState getSongState (const Song& song)
{
    JUCE_ASSERT_MESSAGE_THREAD
    SongState state;

    // Each area's value as it is now, a line each: a copy that shares what it holds.
    const auto& values = *song.getValues();
    state.notes = values.notes.get();
    state.clips = values.clips.get();
    state.tempoMap = values.tempoMap.get();
    state.chordLane = values.chordLane.get();
    state.midiLinks = values.midiLinks.get();
    state.curves = values.curves.get();
    state.sections = values.sections.get();
    state.modulation = values.modulation.get();
    state.sends = values.sends.get();
    state.deviceStore = values.deviceStore.get();
    state.devicesOutside = values.devicesOutside.get();
    state.devices = values.devices.get();
    state.trackSwitches = values.trackSwitches.get();
    state.tracksOutside = values.tracksOutside.get();
    state.tracks = values.tracks.get();
    state.songOwn = values.songOwn.get();
    state.songStanding = values.songStanding.get();
    state.songOutside = values.songOutside.get();
    state.nextID = song.getIDCount();
    return state;
}

juce::ValueTree writeSongTree (const SongState& state)
{
    ++treesWritten;

    if (isOnMessageThread())
        ++treesWrittenOnMessageThread;

    TreeSink tree;
    writeSong (tree, state);
    return tree.take();
}

void writeSongInto (VirtualSink& sink, const SongState& state)
{
    writeSong (sink, state);
}

void writeProjectText (juce::OutputStream& out, const SongState& state)
{
    ++textsWritten;

    if (isOnMessageThread())
        ++textsWrittenOnMessageThread;

    TextSink text (out);
    writeSong (text, state);
}

juce::ValueTree writeSongPart (const SongState& state, const juce::Identifier& type)
{
    if (! holdsPlace (state, type))
        return {};

    TreeSink tree;
    writeRootPlace (tree, state, type);
    return tree.take();
}

SongState readSongTree (const juce::ValueTree& consistent)
{
    return readSongElements (TreeView (consistent));
}

template <ElementView View>
SongState readSongElements (const View& consistent)
{
    // Each area's reader, a line each, in the order of the areas, the song's own (with its count of IDs) first: each reads its
    // elements as the song holds them, and changes no tree (none reads another's).
    std::uint64_t nextPointKey = 1;
    SongState state;
    readHeldSongOwnIn (consistent, state);
    readHeldClipsIn (consistent, state);
    readHeldTempoMapIn (consistent, state);
    readHeldChordLaneIn (consistent, state);
    readHeldMidiLinksIn (consistent, state);
    readHeldCurvesIn (consistent, state, nextPointKey);
    readHeldSectionsIn (consistent, state);
    readHeldModulationIn (consistent, state);
    readHeldSendsIn (consistent, state);
    readHeldDeviceStoreIn (consistent, state);
    readHeldDevicesIn (consistent, state);
    readHeldTrackLeavesIn (consistent, state);
    readHeldTracksIn (consistent, state);
    return state;
}

template SongState readSongElements (const NodeView&);
template SongState readSongElements (const TreeView&);
template SongState readSongElements (const ElementTree&);

juce::ValueTree copyWholeClip (const Song& song, ClipID clip)
{
    const auto* values = song.getValues();

    if (const auto* value = values->findClip (clip))
        return writeClipElement (*value, values->findClipNotes (clip));

    return {};
}

juce::ValueTree writeDeviceTree (const SongState& state, DeviceID id)
{
    // Its element with what it holds and what the other areas hold of each (its store's, its window's place, a container's
    // macros), as whole state writes it into a song.
    TreeSink tree;
    writeDeviceItem (tree, state, id);
    return tree.take();
}

SongTreesWritten countSongTreesWritten()
{
    return { .all = treesWritten.load(), .onMessageThread = treesWrittenOnMessageThread.load() };
}

SongTreesWritten countSongTextsWritten()
{
    return { .all = textsWritten.load(), .onMessageThread = textsWrittenOnMessageThread.load() };
}

namespace
{
    // An owner's modulators and macros (a channel's, a container's) in two states: the same IDs in the same order, each the
    // same (ModulationArea.h's comparisons), as the file holds them under their owner's element.
    bool holdSameOwned (const SongState& a, const SongState& b, const ModulatorPlace& owner)
    {
        if (! holdSameModulatorOrder (a, b, owner))
            return false;

        const auto* list = a.modulation.findList (owner);
        return list == nullptr
               || std::all_of (list->begin(), list->end(), [&a, &b] (ModulatorID id) { return holdSameModulator (a, b, id); });
    }

    // A track's sends in two states: the same IDs in the same order, each the same (SendsArea.h's comparisons).
    bool holdSameTrackSends (const SongState& a, const SongState& b, TrackID track)
    {
        if (! holdSameTrackSendOrder (a, b, track))
            return false;

        const auto* list = a.sends.tracks.find (track.getRaw());
        return list == nullptr || std::all_of (list->begin(), list->end(), [&a, &b] (DeviceID id) { return holdSameSend (a, b, id); });
    }
} // namespace

bool holdSameChannels (const SongState& a, const SongState& b)
{
    // The tracks whole first (their values, lists and the master's): the same, both hold the same tracks.
    if (! holdSameTracks (a, b))
        return false;

    // Each area that shares its roots with the other state's the same without a look inside: none walked at all where every
    // one does (a session that changed none of them since the save).
    const auto sameClips = a.clips.isSameAs (b.clips) && a.notes.isSameAs (b.notes);
    const auto sameModulation = a.modulation.isSameAs (b.modulation);
    const auto sameSends = a.sends.isSameAs (b.sends);
    const auto sameDevices = a.devices.isSameAs (b.devices) && a.deviceStore.isSameAs (b.deviceStore);
    const auto sameSwitches = a.trackSwitches.isSameAs (b.trackSwitches);

    if (sameClips && sameModulation && sameSends && sameDevices && sameSwitches)
        return true;

    // A channel's (a track's, by its ID; the master's): what each area holds of it, a line each.
    const auto holdSameChannel = [&] (TrackID track, bool onMaster)
    {
        return (onMaster || sameClips || holdSameTrackClips (a, b, track))
               && (sameModulation || holdSameOwned (a, b, { .track = track, .onMaster = onMaster }))
               && (onMaster || sameSends || holdSameTrackSends (a, b, track))
               && (sameDevices || holdSameChannelDevices (a, b, makeChannelPlace (track, onMaster)))
               && (sameSwitches || holdSameSwitchesOf (a.trackSwitches, b.trackSwitches, onMaster ? 0 : track.getRaw()));
    };

    for (const auto& entry : a.tracks.tracks)
        if (! holdSameChannel (TrackID::fromRaw (entry.first), false))
            return false;

    if (! holdSameChannel ({}, true))
        return false;

    // Each container's macros (its owner's list: a channel's devices, the same in both, hold the same containers).
    if (! sameModulation)
        for (const auto& entry : a.devices.devices)
            if (const auto& device = entry.second; device.form == DeviceValue::Form::container)
                if (! holdSameOwned (a, b, { .track = device.place.track, .onMaster = device.place.onMaster, .container = device.id }))
                    return false;

    return true;
}

bool holdSameSong (const SongState& a, const SongState& b)
{
    // Each area in turn, a line each, in this order, the cheapest first: each by identity first.
    return holdSameSongOwn (a, b)      // the song's own value and its key set last
           && holdSameTempoMap (a, b)  // the tempo map, and its place
           && holdSameChordLane (a, b) // the chord lane, and whether the song has one
           && holdSameCurves (a, b)    // the curves, in their order
           && holdSameMidiLinks (a, b) // the MIDI links, and whether the song has their place
           && holdSameSections (a, b)  // the sections, and whether the song has their place
           && holdSameChannels (a, b); // the tracks and the master, with what each holds
}
} // namespace phazite
