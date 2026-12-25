// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Freeze.h"
#include "FreezeModel.h"
#include "internal/Containers.h"
#include "internal/Mixer.h"
#include "internal/Sidechain.h"
#include "model/arrangement/internal/ClipRenders.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/DeviceStoreValue.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/SongHistory.h"
#include "model/base/internal/TrackSwitchesValue.h"
#include "model/base/internal/TracksArea.h"
#include "model/base/internal/WholeState.h"
#include "model/modulation/internal/Modulation.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"

#include <algorithm>
#include <functional>
#include <set>
#include <utility>

namespace phazite
{
namespace
{
    constexpr const char* frozenFilePrefix = "Frozen "; // not user text: frozen files are found again by their names

    // Whether a device on a channel, or a device in a container on it, listens to another track through its sidechain: by
    // their IDs, among the channel's outline (Mixer.h: getDeviceOutline()).
    bool listensToSidechain (const Song& song, const std::vector<DeviceOutline>& outline, const DeviceOutline& device)
    {
        if (getSidechainSource (song, device.id).isValid())
            return true;

        return device.form == DeviceValue::Form::container
               && std::any_of (outline.begin(), outline.end(),
                               [&song, &device] (const DeviceOutline& inside)
                               {
                                   return inside.container == device.id && inside.form != DeviceValue::Form::chain
                                          && getSidechainSource (song, inside.id).isValid();
                               });
    }

    // Whether a device, a container or a chain sounds now as it did as its track was frozen: alike in all the devices' value
    // covers but its place (DevicesValue.h: DeviceValue::operator==(), each map by identity first), what the elements it was
    // compared as before held (a window's place is no part of the value, and a plug-in's state is the store's: below).
    bool isSameSound (const DeviceValue& now, const DeviceValue& then)
    {
        if (now.isSameAs (then))
            return true;

        auto placed = now;
        placed.place = then.place;
        return placed == then;
    }

    // Whether the store holds the same now of an item as the values kept as it was frozen: a plug-in's values set by hand,
    // program, format ID and version, a chain's mute and solo; not a plug-in's state, which every save stores again.
    bool holdSameStoreOf (const DeviceStore& now, const DeviceStore& then, DeviceID id)
    {
        const auto withoutState = [] (DeviceStore entries)
        {
            entries.states = {};
            return entries;
        };

        return withoutState (takeEntriesOf (now, id)) == withoutState (takeEntriesOf (then, id));
    }

    // What a container holds (its chains) or a chain (its devices), in their order; none for anything else.
    const ValueList<DeviceID>* findInside (const SongDevices& devices, const DeviceValue& value)
    {
        if (value.form == DeviceValue::Form::container)
            return devices.chains.find (value.id.getRaw());

        return value.form == DeviceValue::Form::chain ? devices.chainDevices.find (value.id.getRaw()) : nullptr;
    }

    // Whether a frozen part (a device, or a container with its chains and their devices) sounds now as it did as its track
    // was frozen, by the song's devices and store now and as they were kept then (Holds::values): each item alike
    // (isSameSound()) with the store's entries of a device and a chain (holdSameStoreOf(), skipped where the whole store is
    // the same value), and what it holds the same IDs in the same order, each alike in turn. Nothing written, nothing read
    // into a value: looks in the two values by ID.
    bool soundsAsFrozen (const SongDevices& now, const DeviceStore& storeNow, const SongState& then, DeviceID id)
    {
        const auto* is = now.find (id);
        const auto* was = then.devices.find (id);

        if (is == nullptr || was == nullptr)
            return false;

        if (! isSameSound (*is, *was))
            return false;

        if (is->form != DeviceValue::Form::container && ! storeNow.isSameAs (then.deviceStore)
            && ! holdSameStoreOf (storeNow, then.deviceStore, id))
            return false;

        const auto* listNow = findInside (now, *is);
        const auto* listThen = findInside (then.devices, *was);

        if (listNow == nullptr || listThen == nullptr)
            return listNow == listThen;

        if (listNow->identity() != listThen->identity() && ! (*listNow == *listThen))
            return false;

        return std::all_of (listNow->begin(), listNow->end(),
                            [&now, &storeNow, &then] (DeviceID inside) { return soundsAsFrozen (now, storeNow, then, inside); });
    }

    // A frozen track's modulators and macros as values (Modulation.h: getOwnedModulators()): its own, in their order, then
    // each frozen container's macros, in the frozen devices' order.
    std::vector<ModulatorValue> getFrozenModulators (const Song& song, TrackID track)
    {
        const ModulatorPlace channel { .track = track };
        auto modulators = getOwnedModulators (song, channel);

        for (const auto id : getFrozenDevices (song, track))
        {
            if (! isContainer (song, id))
                continue;

            const auto macros = getOwnedModulators (song, { .track = track, .container = id });
            modulators.insert (modulators.end(), macros.begin(), macros.end());
        }

        return modulators;
    }

    // What a frozen track's file plays the automation of, by the IDs its curves name (Automation.h): its frozen devices, the
    // devices in its frozen containers, and their chains, whose volume, pan and crossover are automated by their IDs; and
    // the macros the freeze holds (getFrozenModulators()), whose values are automated by their IDs.
    std::set<DeviceID> getFrozenCurveOwners (const Song& song, TrackID track)
    {
        std::set<DeviceID> devices;
        const auto outline = getDeviceOutline (song, track);

        // Each frozen device, and what is in a frozen container: its chains and their devices (Mixer.h: getDeviceOutline()).
        for (const auto id : getFrozenDevices (song, track))
        {
            devices.insert (id);

            for (const auto& inside : outline)
                if (inside.container == id)
                    devices.insert (inside.id);
        }

        for (const auto& modulator : getFrozenModulators (song, track))
            if (modulator.isMacro())
                devices.insert (DeviceID::fromRaw (modulator.id.getRaw()));

        return devices;
    }

    // The curves of what a frozen track's file plays the automation of, as values (Automation.h: getCurveValue()), in the
    // song's order of its curves.
    SongCurves getFrozenCurves (const Song& song, TrackID track)
    {
        const auto owners = getFrozenCurveOwners (song, track);
        SongCurves curves;

        for (const auto& parameter : getCurveKeys (song))
            if (owners.contains (parameter.device))
                if (auto curve = getCurveValue (song, parameter))
                    curves = withCurve (curves, parameter, std::move (*curve));

        return curves;
    }

    FreezeKeeper::Holds copyWhatTheFreezeHolds (const Song& song, TrackID track)
    {
        return { .parts = getFrozenDevices (song, track),
                 .values = getSongState (song),
                 .tempos = getTempoMapValue (song).tempos,
                 .curves = getFrozenCurves (song, track),
                 .modulators = getFrozenModulators (song, track) };
    }

    // Whether a frozen track's file holds what it plays now; its curves left out where they are known to (compareCurves
    // false: FreezeKeeper::curvesAsFrozen), and its modulators and macros the same (compareModulators false:
    // FreezeKeeper::modulatorsAsFrozen).
    bool holdsWhatWasFrozen (const Song& song, TrackID track, const FreezeKeeper::Holds& frozen, bool compareCurves, bool compareModulators)
    {
        // Nor one that other channels play into or send to now, whose sound comes in before its effects (it can't be frozen
        // so).
        if (getFrozenDevices (song, track) != frozen.parts || ! getFeeders (song, track).empty())
            return false;

        // Each as it is in the song, against what copyWhatTheFreezeHolds() kept: as values, since this runs at every change in
        // a frozen track (a fader dragged): its frozen devices, the same IDs in the same order, each alike in the song's
        // devices' value now and as kept then (the same value at once: nothing compared), never written into elements; its
        // clips with their notes as values, the same values or ones alike; the song's tempos, the same value or one alike (a
        // tempo changed and changed back compares as the same); and its frozen devices' curves, the same curves in the same
        // order, each alike, and its modulators and macros, read into values only where asked. Its parts first: what its
        // curves are of (getFrozenCurveOwners()) and the containers whose macros it holds are in them, so curves and macros
        // left out are of the same owners as before.
        const auto& devices = song.getValues()->devices.get();
        const auto& store = song.getValues()->deviceStore.get();

        if (! (devices.isSameAs (frozen.values.devices) && store.isSameAs (frozen.values.deviceStore)))
            for (const auto id : frozen.parts)
                if (! soundsAsFrozen (devices, store, frozen.values, id))
                    return false;

        if (const auto tempos = getTempoMapValue (song).tempos;
            tempos.identity() != frozen.tempos.identity() && ! (tempos == frozen.tempos))
            return false;

        if (compareCurves && ! (getFrozenCurves (song, track) == frozen.curves))
            return false;

        if (compareModulators && getFrozenModulators (song, track) != frozen.modulators)
            return false;

        return holdSameTrackClips (getSongState (song), frozen.values, track);
    }
} // namespace

//==============================================================================
bool canRender (const Song& song, TrackID track)
{
    return getTrackKind (song, track) == TrackValue::Kind::track;
}

std::vector<DeviceID> getFrozenDevices (const Song& song, TrackID track)
{
    std::vector<DeviceID> devices;

    if (! canRender (song, track))
        return devices;

    // Its devices and containers on its channel, by their IDs (Mixer.h: getDeviceOutline()), up to the first that listens to
    // another track.
    const auto outline = getDeviceOutline (song, track);

    for (const auto& device : outline)
    {
        if (device.container.isValid())
            continue;

        if (listensToSidechain (song, outline, device))
            break;

        devices.push_back (device.id);
    }

    return devices;
}

juce::File getFrozenFile (const Song& song, TrackID track)
{
    return song.getCacheFolder().getChildFile (frozenFilePrefix + juce::String ((juce::int64) track.getRaw()) + ".wav");
}

void freezeFromFile (Song& song, TrackID track, const juce::File& rendered, bool inHistory)
{
    if (! canRender (song, track))
        return;

    // The rendered file takes the place of an earlier one.
    const auto file = getFrozenFile (song, track);
    file.getParentDirectory().createDirectory();

    if (rendered != file && ! rendered.moveFileTo (file) && ! rendered.copyFileTo (file))
        return;

    // Its plug-ins stored as the render left them: on the program its clips' program changes put each on, with the values that
    // sets, which the next save would store, and the freeze take for a change made since.
    song.storeDeviceStates (track.getRaw());
    setTrackFrozen (song, track, true, inHistory); // in the caller's step where it says so (Bounce in Place), else outside

    // What the track holds as it is frozen, taken here by what keeps the song's frozen tracks (FreezeKeeper, the song's
    // writer of what is pending), not in its listener, which reads nothing of the song (SongValues.h): so what
    // changes after it, in the same turn too, unfreezes it.
    song.writePending();
}

void unfreeze (Song& song, TrackID track)
{
    setTrackFrozen (song, track, false); // outside the history
}

bool isFrozenDevice (const Song& song, DeviceID id)
{
    // On a frozen track's channel (not the master's), by its ID and its place there (Mixer.h: getDeviceOutline()).
    const auto channel = getDeviceChannel (song, id);

    if (! isTrackFrozen (song, channel))
        return false;

    // A device in a container is frozen with its container.
    const auto outline = getDeviceOutline (song, channel);
    const auto found = std::find_if (outline.begin(), outline.end(), [id] (const DeviceOutline& each) { return each.id == id; });

    if (found == outline.end())
        return false;

    const auto device = found->container.isValid() ? found->container : id;
    const auto frozen = getFrozenDevices (song, channel);
    return std::find (frozen.begin(), frozen.end(), device) != frozen.end();
}

std::vector<TrackID> getFrozenTracks (const Song& song)
{
    std::vector<TrackID> frozen;

    // Each frozen switch the switches hold of a track the song holds (one a step took away keeps its entry, for an Undo), in
    // the song's order: one walk of the order where any is frozen, a look in the map for each, and none where none is.
    const auto switches = getTrackSwitches (song).frozen;

    if (switches.empty())
        return frozen;

    for (const auto id : getTrackIDs (song))
        if (switches.find (id.getRaw()) != nullptr)
            frozen.push_back (id);

    return frozen;
}

//==============================================================================
void forgetMissingFrozenFiles (Song& song)
{
    // The loader's (model/project/internal/Project.h: makeSong()), on the switches, outside the history, as the song is made.
    for (const auto track : getFrozenTracks (song))
        if (! getFrozenFile (song, track).existsAsFile())
            unfreeze (song, track);
}

void purgeCache (Song& song)
{
    purgeClipRenders (song);

    // The frozen files of tracks that aren't frozen, or are gone, and what a freeze left half rendered.
    std::set<juce::String> used;

    for (const auto track : getFrozenTracks (song))
        used.insert (getFrozenFile (song, track).getFileName());

    if (const auto folder = song.getCacheFolder(); folder.isDirectory())
        for (const auto& entry : juce::RangedDirectoryIterator (folder, false, juce::String (frozenFilePrefix) + "*.wav"))
            if (! used.contains (entry.getFile().getFileName()))
                entry.getFile().deleteFile();
}

//==============================================================================
FreezeKeeper::FreezeKeeper (Song& s)
    : song (s)
{
    takeFrozenTracks();

    song.getValues()->addListener (this);
    song.addPendingWriter (this);
}

FreezeKeeper::~FreezeKeeper()
{
    cancelPendingUpdate();
    song.removePendingWriter (this);

    song.getValues()->removeListener (this);
}

void FreezeKeeper::writePending()
{
    if (! song.getHistory().isMoving())
        compareMarked();
}

void FreezeKeeper::clipNotesChanged (const std::vector<ClipID>& clips)
{
    if (frozen.empty())
        return;

    notesChanged.insert (notesChanged.end(), clips.begin(), clips.end());
    triggerAsyncUpdate();
}

void FreezeKeeper::clipsChanged (const std::vector<SongValues::ClipChange>& clips, const std::vector<TrackID>& reordered)
{
    // The frozen tracks among those the clips were on and are on, and those whose clips came in another order (a track's
    // notes play in its clips' order where they meet): this one's own knowledge, nothing of the song's.
    const auto mark = [this] (TrackID track)
    {
        if (frozen.contains (track))
            clipTracks.insert (track);
    };

    for (const auto& clip : clips)
    {
        mark (clip.before);
        mark (clip.after);
    }

    for (const auto track : reordered)
        mark (track);

    if (! clipTracks.empty())
        triggerAsyncUpdate();
}

void FreezeKeeper::tempoMapChanged()
{
    // Any frozen track's file holds the song's tempos: every one compared at the later moment (as check() takes a change),
    // but what this changes itself (unfreezing) and what keepThrough() compares as it applies.
    if (checking)
        return;

    waiting.all = true;
    triggerAsyncUpdate();
}

void FreezeKeeper::curvesChanged (const std::vector<ParameterRef>& parameters)
{
    // The devices the curves are of: which frozen tracks' files hold them is worked out at the later moment (compareMarked()),
    // which reads the song. But what this changes itself (unfreezing) and what keepThrough() compares as it applies, and
    // anything while no track is frozen.
    if (checking || frozen.empty())
        return;

    for (const auto& parameter : parameters)
        curveOwners.insert (parameter.device);

    triggerAsyncUpdate();
}

void FreezeKeeper::modulationChanged (const std::vector<SongValues::ModulationChange>& modulators,
                                      const std::vector<ModulatorPlace>& reordered)
{
    // The frozen tracks among the channels they were on and are on (none is the master), this one's own knowledge: compared at
    // the later moment, as check() takes a change in a frozen track. But what this changes itself (unfreezing) and what
    // keepThrough() compares as it applies, and anything while no track is frozen.
    if (checking || frozen.empty())
        return;

    const auto mark = [this] (const ModulatorPlace& place)
    {
        if (! place.onMaster && frozen.contains (place.track))
            modulatorTracks.insert (place.track);
    };

    for (const auto& modulator : modulators)
    {
        if (modulator.wasThere)
            mark (modulator.before);

        if (modulator.isThere)
            mark (modulator.after);
    }

    for (const auto& place : reordered)
        mark (place);

    if (! modulatorTracks.empty())
        triggerAsyncUpdate();
}

void FreezeKeeper::devicesChanged (const std::vector<SongValues::DeviceChange>& devices, const std::vector<DevicePlace>& reordered,
                                   const SongDevices&)
{
    // The frozen tracks among the channels they were on and are on (none is the master), this one's own knowledge: compared at
    // the later moment, as check() takes a change in a frozen track. But what this changes itself (unfreezing) and what
    // keepThrough() compares as it applies, and anything while no track is frozen.
    if (checking || frozen.empty())
        return;

    auto marked = false;
    const auto mark = [this, &marked] (const DevicePlace& place)
    {
        if (! place.onMaster && frozen.contains (place.track))
        {
            waiting.tracks.insert (place.track);
            marked = true;
        }
    };

    for (const auto& device : devices)
    {
        if (device.wasThere)
            mark (device.before);

        if (device.isThere)
            mark (device.after);
    }

    for (const auto& place : reordered)
        mark (place);

    if (marked)
        triggerAsyncUpdate();
}

void FreezeKeeper::deviceStoreChanged (const std::vector<SongValues::DeviceStoreChange>& entries, const DeviceStore&)
{
    if (checking || frozen.empty())
        return;

    auto marked = false;

    for (const auto& entry : entries)
    {
        if (entry.kind == SongValues::DeviceStoreChange::Kind::state || ! entry.changesSong || ! entry.isInSong || entry.place.onMaster
            || ! frozen.contains (entry.place.track))
            continue;

        waiting.tracks.insert (entry.place.track);
        marked = true;
    }

    if (marked)
        triggerAsyncUpdate();
}

void FreezeKeeper::tracksChanged (const std::vector<TrackChange>& tracks, const std::vector<TrackID>& reordered, const SongTracks&)
{
    // But what this changes itself (unfreezing) and what keepThrough() compares as it applies. A track changed in place is
    // compared, as check() took a change of a TRACK; one added or taken out (or come to another folder) has the frozen
    // tracks noted again, and the folder it went from or came to compared, as a TRACK added to its parent or taken out of
    // it did.
    if (checking)
        return;

    for (const auto& track : tracks)
    {
        if (track.onMaster)
            continue;

        // A channel that plays into a track now (Schema.h: trackOutput): that track compared too, which its frozen file
        // doesn't hold what comes in of (holdsWhatWasFrozen()).
        if (track.now != nullptr && track.now->output.isValid() && (track.has (TrackChange::output) || ! track.wasThere))
            markTrack (track.now->output, false, false);

        if (track.wasThere && track.isThere && ! track.has (TrackChange::made) && ! track.has (TrackChange::place))
        {
            markTrack (track.id, false, false); // in place: the same tracks are frozen as before
            continue;
        }

        const auto cameIn = track.isThere;

        if (track.wasThere)
            markTrack (track.parentBefore, false, true);

        if (track.isThere)
            markTrack (track.parentAfter, cameIn, true);
    }

    for (const auto folder : reordered)
        markTrack (folder, false, true);

    if (! tracks.empty() || ! reordered.empty())
        triggerAsyncUpdate();
}

void FreezeKeeper::sendsChanged (const std::vector<SongValues::SendChange>& sends, const std::vector<TrackID>&, const SongSends&)
{
    // A send that goes into a frozen track now: that track compared, whose frozen file doesn't hold what comes in
    // (holdsWhatWasFrozen()).
    if (checking || frozen.empty())
        return;

    auto marked = false;

    for (const auto& send : sends)
    {
        if (frozen.contains (send.toAfter) && (send.has (SongValues::SendChange::made) || send.has (SongValues::SendChange::route)))
        {
            waiting.tracks.insert (send.toAfter);
            marked = true;
        }
    }

    if (marked)
        triggerAsyncUpdate();
}

void FreezeKeeper::trackSwitchesChanged (const std::vector<TrackSwitchChange>& switches, const TrackSwitches&)
{
    // A track frozen or played live again, muted, soloed or of another automation mode: as a TRACK's property was (but what
    // this changes itself, unfreezing).
    if (checking)
        return;

    for (const auto& change : switches)
        if (! change.onMaster)
            markTrack (change.track, false, change.field == TrackSwitchChange::Field::frozen);

    if (! switches.empty())
        triggerAsyncUpdate();
}

void FreezeKeeper::markTrack (TrackID track, bool cameIn, bool mayChangeFrozen)
{
    // The track compared at the later moment (none for the track list), and the frozen tracks noted again then: during an
    // undo or a redo taken again then (takeFrozenTracks()), else noted (noteFrozenTracks()), as if come in where one came.
    // Noted only where the change can make another set of tracks the frozen ones (a track came, went or moved, or one was
    // frozen or played live again): a fader moved or a track renamed leaves them the tracks they were, and noting them walks
    // every track of the song.
    if (track.isValid())
        waiting.tracks.insert (track);

    if (song.getHistory().isMoving())
    {
        waiting.takeTracks = true;
    }
    else if (mayChangeFrozen)
    {
        waiting.noteTracks = true;
        waiting.cameIn = waiting.cameIn || cameIn;
    }
}

void FreezeKeeper::compareMarked()
{
    if (checking)
        return;

    // The frozen tracks noted again first, as a change of the tracks asked (markTrack()), from the song as it is now.
    if (std::exchange (waiting.noteTracks, false))
        noteFrozenTracks (std::exchange (waiting.cameIn, false));

    auto wait = std::exchange (waiting, {});
    auto tracks = std::exchange (wait.tracks, {});

    if (! wait.takeTracks && ! wait.all && tracks.empty() && notesChanged.empty() && clipTracks.empty() && toTake.empty()
        && curveOwners.empty() && modulatorTracks.empty())
        return;

    const juce::ScopedValueSetter<bool> busy (checking, true);

    // The tracks frozen in a step since (noteFrozenTracks()), each with what it holds now, if it is still frozen.
    for (const auto track : std::exchange (toTake, {}))
    {
        if (frozen.contains (track) || ! isTrackFrozen (song, track))
            continue;

        const auto holds = copyWhatTheFreezeHolds (song, track);
        frozen[track] = holds;
        files[track] = holds;
        curvesAsFrozen.erase (track);
        modulatorsAsFrozen.erase (track);
    }

    // A track frozen or played live again, or tracks added, removed or moved by the undo or the redo (as check() takes them).
    // One that came back frozen meanwhile is compared with what its file holds (files): what it was as it came back is gone
    // by now where the steps after it (a walk of undos and redos) changed it.
    if (wait.takeTracks)
        for (const auto track : takeFrozenTracks (true))
            tracks.insert (track);

    // Each frozen track one of whose clips, or of whose clips' notes, changed: compared whole now (a clip gone is one its
    // track's clips changed by, which clipsChanged() heard).
    for (const auto clip : std::exchange (notesChanged, {}))
        if (const auto track = getClipTrack (song, clip); frozen.contains (track))
            tracks.insert (track);

    tracks.merge (clipTracks);
    clipTracks.clear();

    // Each frozen track a modulator or a macro of which changed: its modulators compared too.
    for (const auto track : std::exchange (modulatorTracks, {}))
    {
        tracks.insert (track);
        modulatorsAsFrozen.erase (track);
    }

    // Each frozen track whose file plays the automation of a device whose curve changed: its curves compared too.
    if (const auto owners = std::exchange (curveOwners, {}); ! owners.empty())
    {
        for (const auto& entry : frozen)
        {
            if (const auto held = getFrozenCurveOwners (song, entry.first);
                std::any_of (owners.begin(), owners.end(), [&held] (DeviceID device) { return held.contains (device); }))
            {
                tracks.insert (entry.first);
                curvesAsFrozen.erase (entry.first);
            }
        }
    }

    if (wait.all)
        for (const auto& entry : frozen)
            tracks.insert (entry.first);

    for (const auto track : tracks)
        compare (track);
}

void FreezeKeeper::forgetMarked()
{
    notesChanged.clear();
    clipTracks.clear();
    toTake.clear();
    curveOwners.clear();
    modulatorTracks.clear();
    waiting = {};
}

void FreezeKeeper::noteFrozenTracks (bool cameIn)
{
    // Which tracks are frozen now, from the tree alone: one known as it was; one whose holdings wait for the later moment
    // still waits; one that came into the song frozen (cameIn: a track moved, which JUCE takes out and puts in again, or
    // brought back) with what its file was kept with, if this kept it, compared at the later moment; any other (frozen in
    // place, by freezeFromFile(), which has it taken at once, or by a version applied) waits for the later moment to take
    // what it holds.
    std::map<TrackID, Holds> now;
    std::set<TrackID> later, known;

    for (const auto track : getFrozenTracks (song))
    {
        if (const auto kept = frozen.find (track); kept != frozen.end())
        {
            now[track] = kept->second;
            known.insert (track);
        }
        else if (const auto file = files.find (track); cameIn && ! toTake.contains (track) && file != files.end())
        {
            now[track] = file->second;
            waiting.tracks.insert (track);
        }
        else
        {
            later.insert (track);
        }
    }

    frozen = std::move (now);
    toTake = std::move (later);
    keepAsFrozen (known);

    for (const auto& [track, holds] : frozen)
        files[track] = holds;
}

void FreezeKeeper::keepAsFrozen (const std::set<TrackID>& known)
{
    // A track whose holdings were taken again (from its file, or anew) is compared whole at its next comparison.
    const auto taken = [&known] (TrackID track) { return ! known.contains (track); };
    std::erase_if (curvesAsFrozen, taken);
    std::erase_if (modulatorsAsFrozen, taken);
}

std::vector<TrackID> FreezeKeeper::takeFrozenTracks (bool fromFiles)
{
    // The tracks that are frozen now, each with what its file holds, kept from before if it was frozen then; one frozen
    // since, a copy of what it holds now, or (fromFiles) what its file was kept with, if it was: those returned.
    std::map<TrackID, Holds> now;
    std::vector<TrackID> fromFile;
    std::set<TrackID> known;

    for (const auto track : getFrozenTracks (song))
    {
        if (const auto kept = frozen.find (track); kept != frozen.end())
        {
            now[track] = kept->second;
            known.insert (track);
        }
        else if (const auto file = files.find (track); fromFiles && file != files.end())
        {
            now[track] = file->second;
            fromFile.push_back (track);
        }
        else
            now[track] = copyWhatTheFreezeHolds (song, track);
    }

    frozen = std::move (now);
    keepAsFrozen (known);

    for (const auto& [track, holds] : frozen)
        files[track] = holds;

    return fromFile;
}

bool FreezeKeeper::keepThrough (const std::function<bool()>& apply)
{
    compareMarked(); // what changed before

    const juce::ScopedValueSetter<bool> busy (checking, true); // what it changes, and the unfreezing, aren't checked

    if (! apply())
        return false;

    forgetMarked(); // what apply changed: compared below

    // A frozen track stays frozen where its file holds what it plays now, its curves and its modulators compared too (what
    // apply changed of them was told while this checked nothing).
    frozen.clear();
    curvesAsFrozen.clear();
    modulatorsAsFrozen.clear();

    for (const auto track : getFrozenTracks (song))
    {
        if (const auto file = files.find (track);
            file != files.end() && getFrozenFile (song, track).existsAsFile() && holdsWhatWasFrozen (song, track, file->second, true, true))
        {
            frozen[track] = file->second;
            curvesAsFrozen.insert (track);
            modulatorsAsFrozen.insert (track);
        }
        else
        {
            unfreeze (song, track);
        }
    }

    return true;
}

void FreezeKeeper::compare (TrackID track)
{
    // What the freeze holds changed, or its file is gone (a Redo of Bounce in Place after the cache let go of it): the track
    // plays it live again. Its curves are read and compared only where they may differ from its file's: at its first
    // comparison with these holdings, or once one of them was told changed since (curvesAsFrozen); else they are as they
    // compared last, a fader dragged on it reading none of them. Its modulators and macros the same (modulatorsAsFrozen).
    const auto known = frozen.find (track);

    if (known == frozen.end())
        return;

    if (getFrozenFile (song, track).existsAsFile()
        && holdsWhatWasFrozen (song, track, known->second, ! curvesAsFrozen.contains (track), ! modulatorsAsFrozen.contains (track)))
    {
        curvesAsFrozen.insert (track);
        modulatorsAsFrozen.insert (track);
        return;
    }

    frozen.erase (known);
    curvesAsFrozen.erase (track);
    modulatorsAsFrozen.erase (track);
    unfreeze (song, track);
}

//==============================================================================
bool isFrozen (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);
    return song != nullptr && id.isValid() && isTrackFrozen (*song, id);
}

bool isFrozenDevice (const ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);
    return song != nullptr && isFrozenDevice (*song, id);
}

void unfreezeTrack (ProjectContext& context, TrackID id)
{
    if (auto* song = findSong (context); song != nullptr && isFrozen (context, id))
        unfreeze (*song, id);
}
} // namespace phazite
