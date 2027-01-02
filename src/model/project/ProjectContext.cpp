// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ProjectContext.h"
#include "PlayerMaker.h"
#include "internal/ProjectContext.h"
#include "internal/ProjectPlayer.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/AudioWork.h"
#include "model/arrangement/internal/ClipRenders.h"
#include "model/arrangement/internal/Clipboard.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/SongRange.h"
#include "model/arrangement/internal/SongSelection.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/arrangement/internal/Transients.h"
#include "model/automation/internal/Automation.h"
#include "model/base/BackgroundJobs.h"
#include "model/base/MainThread.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongHistory.h"
#include "model/base/internal/SongOwnArea.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/TracksArea.h"
#include "model/devices/internal/DeviceFiles.h"
#include "model/engine/AudioFiles.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/scripting/internal/AssistantEdits.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Tempo.h"
#include "model/versions/internal/VersionHistory.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <juce_events/juce_events.h>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    //==============================================================================
    // Listens to the open song and tells the context's listeners which groups changed, once per turn of the message loop. A
    // plug-in that stopped or was loaded again changes what its device shows, as the song's player tells (pluginsChanged()).
    struct SongWatcher : private SongValues::Listener,
                         private juce::AsyncUpdater
    {
        explicit SongWatcher (juce::ListenerList<ProjectContext::Listener>& l)
            : listeners (l)
        {
        }

        ~SongWatcher() override { setSong (nullptr); }

        void setSong (Song* newSong)
        {
            if (song != nullptr)
                song->getValues()->removeListener (this);

            cancelPendingUpdate();
            pending = {};
            notesChanged.clear();
            masterDevices = masterModulators = false;
            loopChanged = punchChanged = false;
            ++version;
            song = newSong;
            tellLoop (readLoop());

            if (song != nullptr)
                song->getValues()->addListener (this);
        }

        int getVersion() const noexcept { return version; }

        // The plug-ins of the open song's devices may have changed (ProjectPlayer.h: PlayerListener).
        void pluginsChanged()
        {
            if (song != nullptr)
            {
                pending.deviceChannels.any = true; // which plug-ins' channels isn't said
                add (pending.devices);
            }
        }

        // ProjectContext::tellChangesNow(): what the turn would tell, now, but while the history moves or the views are told. What
        // the song's writers would write at the turn (Song::writePending(): the freeze keeper's unfreeze) is written first, so
        // that this telling tells it with the edit it follows.
        void tellNow()
        {
            if (telling || (song != nullptr && song->getHistory().isMoving()))
                return;

            if (song != nullptr)
                song->writePending();

            handleUpdateNowIfNeeded();
        }

    private:
        juce::ListenerList<ProjectContext::Listener>& listeners;
        juce::WeakReference<Song> song; // which may go before it lets go of it
        SongChanges pending;
        std::vector<ClipID> notesChanged; // named as the changes are delivered, with their tracks
        bool masterDevices = false;       // the master's devices changed: its channel named as the changes are delivered
        bool masterModulators = false;    // the master's modulators or its containers' macros changed: alike
        int version = 0;                  // ProjectContext::getSongVersion()
        bool telling = false;             // the listeners are being told (tellNow() tells nothing then)

        // The loop, as the views were told of it last (SongChanges::loop): where it is while it is on (the song's end where it
        // follows the song), whether Record punches into it, and where it was, while it is off, where a range was looped on
        // purpose (getLoopSetAside()); compared with it as the changes are delivered
        // after one of what the song holds outside its history (songOutsideChanged()), and, where the loop follows the song,
        // after a change of the tempo or of a clip that ends, or ended, in the song's last bar as told (the song's end is the
        // end of the bar its last clip ends in: model/transport/internal/Playhead.h, getSongEnd()), which alone can move it.
        struct ShownLoop
        {
            std::optional<BeatRange> range;
            bool punch = false;
            std::optional<BeatRange> setAside {};

            bool operator== (const ShownLoop&) const = default;
        };

        ShownLoop toldLoop;
        bool loopChanged = false;           // the loop's own values (songOutsideChanged()'s plays: its four, and the metronome)
        bool punchChanged = false;          // another of the song's own values outside its history, punch among them
        BeatPosition lastBarStart;          // where the loop follows the song: the start of its last bar, as told,
        std::vector<ClipID> clipsInLastBar; // and the clips that end in it then

        ShownLoop readLoop() const
        {
            if (song == nullptr)
                return {};

            return { getLoop (*song), isPunchOn (*song) && canPunch (*song), getLoopSetAside (*song) };
        }

        void tellLoop (const ShownLoop& now)
        {
            toldLoop = now;
            clipsInLastBar.clear();

            if (song == nullptr || ! now.range.has_value() || ! doesLoopFollowSong (*song))
                return;

            const auto bars = getBars (*song);
            lastBarStart = bars.getBarStart (bars.getBarAt (now.range->getEnd()) - 1);

            for (const auto clip : getAllClips (*song))
                if (getClipRange (*song, clip).getEnd() >= lastBarStart)
                    clipsInLastBar.push_back (clip);
        }

        // Whether the changes pending can have moved the song's end, as the loop following it is told.
        bool mayMoveSongEnd() const
        {
            if (pending.tempo || pending.changedClips.any)
                return true;

            for (const auto clip : pending.changedClips.named)
            {
                if (std::find (clipsInLastBar.begin(), clipsInLastBar.end(), clip) != clipsInLastBar.end())
                    return true;

                if (song->getValues()->findClip (clip) != nullptr && getClipRange (*song, clip).getEnd() >= lastBarStart)
                    return true;
            }

            return false;
        }

        // What the song holds outside its history (SongValues.h): the loop, punch, where playback starts, the grids...
        void songOutsideChanged (bool plays) override
        {
            (plays ? loopChanged : punchChanged) = true;
            triggerAsyncUpdate();
        }

        // A clip's notes and controllers' values (SongValues.h): a change in the clip.
        void clipNotesChanged (const std::vector<ClipID>& clips) override
        {
            notesChanged.insert (notesChanged.end(), clips.begin(), clips.end());
            add (pending.clips);
        }

        // Clips added, taken out, moved or changed (SongValues.h): each named, with the track it was on and the one it is on,
        // as the change says them. Not a track's clips in another order, which changes nothing a view shows (their places in
        // time are their own).
        void clipsChanged (const std::vector<SongValues::ClipChange>& clips, const std::vector<TrackID>&) override
        {
            if (clips.empty())
                return;

            for (const auto& clip : clips)
            {
                name (pending.changedClips, clip.id);

                for (const auto track : { clip.before, clip.after })
                    if (track.isValid())
                        name (pending.clipTracks, track);
            }

            add (pending.clips);
        }

        // The tempo map (SongValues.h): its group.
        void tempoMapChanged() override { add (pending.tempo); }

        // The chord lane (SongValues.h): its group, a lane placed or taken away too.
        void chordLaneChanged() override { add (pending.chords); }

        // The curves (SongValues.h): the automation's group, naming each parameter whose curve changed.
        void curvesChanged (const std::vector<ParameterRef>& parameters) override
        {
            for (const auto& parameter : parameters)
                name (pending.changedCurves, parameter);

            if (parameters.empty())
                pending.changedCurves.any = true;

            add (pending.automation);
        }

        // The MIDI links (SongValues.h): their group.
        void midiLinksChanged() override { add (pending.midiLinks); }

        // The sections (SongValues.h): their group, naming each section added, taken out or changed; any section for a change of
        // their order alone, which names none.
        void sectionsChanged (const std::vector<SectionID>& sections) override
        {
            for (const auto section : sections)
                name (pending.changedSections, section);

            if (sections.empty())
                pending.changedSections.any = true;

            add (pending.sections);
        }

        // The modulators and macros (SongValues.h): their group, for one added, taken out or come to another place, and for any
        // part of one but a value set by hand, its first or its last, and a macro's value, which no view shows as a change
        // (controls read values as they show them); nothing for their order alone, which views show nowhere as a change. A track
        // or a container that comes or goes with modulators or macros in it (added, removed, duplicated, moved into a folder,
        // brought back by an Undo) tells them added or taken out, so their group comes beside the tracks' or the devices' (the
        // devices' view shows its modulator slots again), which the area can't tell from a modulator added or removed by itself.
        // Each such one named, with the channels it was on and is on (the master's named by its ID as the changes are delivered).
        void modulationChanged (const std::vector<SongValues::ModulationChange>& modulators, const std::vector<ModulatorPlace>&) override
        {
            using Change = SongValues::ModulationChange;
            constexpr auto values = (std::uint16_t) (Change::valuesSetByHand | Change::valuesAppeared | Change::macroValue);
            auto changed = false;

            const auto nameChannel = [this] (const ModulatorPlace& place)
            {
                if (place.onMaster)
                    masterModulators = true;
                else
                    name (pending.modulatorChannels, place.track);
            };

            for (const auto& modulator : modulators)
            {
                if (modulator.wasThere && modulator.isThere && (modulator.parts & ~values) == 0)
                    continue;

                name (pending.changedModulators, modulator.id);

                if (modulator.wasThere)
                    nameChannel (modulator.before);

                if (modulator.isThere)
                    nameChannel (modulator.after);

                changed = true;
            }

            if (changed)
                add (pending.modulation);
        }

        // The sends (SongValues.h): the devices' group, naming the tracks each was on and is on and the channels it went to and
        // goes to (whose strips say what comes in); and, for one added, taken out, come to another track or
        // sent to another channel, which changes where sound can go, any channel (what each channel can be joined to
        // follows the whole routing, as devicesChanged() says of a device's sidechain). Not a level alone, a parameter's
        // value, which no view shows as a change (controls read values as they show them). A track whose sends came in
        // another order: its channel. A track that comes or goes with sends on it (added, removed, duplicated, moved into a
        // folder, brought back by an Undo) tells them added or taken out, so the devices' group and any channel come beside
        // the tracks' (every strip shows its sends again), which the area can't tell from a send added or removed by
        // itself.
        void sendsChanged (const std::vector<SongValues::SendChange>& sends, const std::vector<TrackID>& reordered,
                           const SongSends&) override
        {
            using Change = SongValues::SendChange;
            auto changed = false;

            for (const auto& send : sends)
            {
                if (! send.has (Change::made) && ! send.has (Change::route))
                    continue;

                if (send.has (Change::made) || send.toBefore != send.toAfter)
                    pending.deviceChannels.any = true;

                for (const auto track : { send.fromBefore, send.fromAfter, send.toBefore, send.toAfter })
                    if (track.isValid())
                        name (pending.deviceChannels, track);

                changed = true;
            }

            for (const auto track : reordered)
            {
                name (pending.deviceChannels, track);
                changed = true;
            }

            if (changed)
                add (pending.devices);
        }

        // The devices, containers and chains (SongValues.h): the devices' group, naming the channel each was on and is on, for
        // one whose settings, mix, sounds or notes shown changed, and for one added, taken out or moved; and any channel where
        // what sound can reach changed (what a channel can be joined to follows the whole routing, as a send that would make a
        // loop isn't offered): a sidechain set or cleared, or carried by one that came, went or moved, and a value that
        // switches what a sidechain hears (a compressor's mode: DeviceChange::sidechainSwitched). No group for a parameter's
        // value alone (its values set by hand, its first or last of them), nor a chain's volume, pan or crossover: controls
        // read values as they show them, and a knob's drag makes one at each move (docs/archive/performance-audit.md, U1). The
        // master's channel is named by its ID as the changes are delivered (a listener of the values reads nothing of the
        // song). A track that comes or goes with devices in it (added, removed, duplicated, moved into a folder, brought back
        // by an Undo) tells them added or taken out, and a track given another ID in place (a merge's renumbering) tells them
        // come to another place, so the devices' group comes beside the tracks' (and any channel, where one of them listens to
        // a sidechain), which the area can't tell from a device added, removed or moved by itself. And the tracks' group, any
        // track, where an instrument came, went or has another sound, as a track without a name of its own is called by it.
        void devicesChanged (const std::vector<SongValues::DeviceChange>& devices, const std::vector<DevicePlace>& reordered,
                             const SongDevices&) override
        {
            using Change = SongValues::DeviceChange;
            auto changed = false, tracksRenamed = false;

            const auto nameChannel = [this] (const DevicePlace& place)
            {
                if (place.onMaster)
                    masterDevices = true;
                else
                    name (pending.deviceChannels, place.track);
            };

            const auto listens = [] (const DeviceValue* value) { return value != nullptr && value->sidechain.isValid(); };

            // What a track without a name of its own is called by (TrackNames.h): its instrument, or one in a container.
            const auto findTrackSound = [] (const DeviceValue* value)
            { return value != nullptr && value->isInstrument() ? getSoundName (*value) : juce::String(); };

            for (const auto& device : devices)
            {
                auto shown = false;

                if (! device.wasThere || ! device.isThere || device.has (Change::made) || device.has (Change::place))
                {
                    shown = true;

                    if (listens (device.was) || listens (device.now))
                        pending.deviceChannels.any = true;

                    if (findTrackSound (device.was).isNotEmpty() || findTrackSound (device.now).isNotEmpty())
                        tracksRenamed = true;
                }
                else
                {
                    const auto& was = *device.was;
                    const auto& now = *device.now;

                    if (device.has (Change::settings) && was.sidechain != now.sidechain)
                        pending.deviceChannels.any = true;

                    if (device.has (Change::sidechainSwitched))
                        pending.deviceChannels.any = true;

                    if (device.has (Change::settings) && findTrackSound (device.was) != findTrackSound (device.now))
                        tracksRenamed = true;

                    // The notes a chain plays show; its crossover is a parameter's value, as its volume and pan.
                    const auto rangeShown = device.has (Change::chainRange) && (was.keys != now.keys || was.velocities != now.velocities);
                    shown = device.has (Change::settings) || device.has (Change::mix) || device.has (Change::sounds)
                            || device.has (Change::sidechainSwitched) || rangeShown;
                }

                if (! shown)
                    continue;

                if (device.wasThere)
                    nameChannel (device.before);

                if (device.isThere)
                    nameChannel (device.after);

                changed = true;
            }

            for (const auto& owner : reordered)
            {
                nameChannel (owner);
                changed = true;
                tracksRenamed = tracksRenamed || owner.container.isValid(); // whose first instrument may be another
            }

            // Any track then, as those called alike are numbered among one another.
            if (tracksRenamed)
            {
                pending.changedTracks.any = true;
                add (pending.tracks);
            }

            if (changed)
                add (pending.devices);
        }

        // The devices' store (SongValues.h): the devices' group, naming the channel of the item, for a plug-in's state,
        // program, format ID or version and a chain's mute or solo; nothing for a plug-in's value set by hand, its first or its
        // last (a parameter's value is no change that views show), nor for an item the song doesn't hold (an answer of a
        // plug-in a step took away).
        void deviceStoreChanged (const std::vector<SongValues::DeviceStoreChange>& entries, const DeviceStore&) override
        {
            using Kind = SongValues::DeviceStoreChange::Kind;
            auto changed = false;

            for (const auto& entry : entries)
            {
                if (entry.kind == Kind::pluginValue || ! entry.changesSong || ! entry.isInSong)
                    continue;

                if (entry.place.onMaster)
                    masterDevices = true;
                else
                    name (pending.deviceChannels, entry.place.track);

                changed = true;
            }

            if (changed)
                add (pending.devices);
        }

        // Each clip whose notes changed named, on its track, as the song holds it now (a listener of the values reads nothing
        // of the song as it is told: this is later); one gone since was named as it was taken off its track.
        void nameNotesChanged()
        {
            const auto changed = std::exchange (notesChanged, {});

            if (song == nullptr)
                return;

            for (const auto clip : changed)
            {
                if (const auto* value = song->getValues()->findClip (clip))
                {
                    name (pending.changedClips, clip);
                    name (pending.clipTracks, value->track);
                }
            }
        }

        //==============================================================================
        // Where the changes were (SongChanges' items): an item without an ID could be any. A drag changes one item many times
        // in a row, named once; the lists are made exact as they are delivered.
        template <typename ID>
        static void name (ChangedItems<ID>& items, const ID& id)
        {
            if (! id.isValid())
                items.any = true;
            else if (items.named.empty() || items.named.back() != id)
                items.named.push_back (id);
        }

        template <typename ID>
        static void makeExact (ChangedItems<ID>& items)
        {
            std::sort (items.named.begin(), items.named.end());
            items.named.erase (std::unique (items.named.begin(), items.named.end()), items.named.end());
        }

        // Parameters, in the order of their devices and then their own IDs.
        static void makeExact (ChangedItems<ParameterRef>& items)
        {
            std::sort (items.named.begin(), items.named.end(), [] (const ParameterRef& a, const ParameterRef& b)
                       { return a.device != b.device ? a.device < b.device : a.parameter.compare (b.parameter) < 0; });
            items.named.erase (std::unique (items.named.begin(), items.named.end()), items.named.end());
        }

        void add (bool& group)
        {
            group = true;
            ++version;
            triggerAsyncUpdate();
        }

        void handleAsyncUpdate() override
        {
            // The loop: its own values changed, or, where it follows the song, a change that can move the song's end; else
            // punch, which needs no walk of the song. No change of the song's version: nothing kept by it depends on the loop.
            const auto loopValues = std::exchange (loopChanged, false);
            const auto punchValue = std::exchange (punchChanged, false);
            const auto follows = song != nullptr && toldLoop.range.has_value() && doesLoopFollowSong (*song);
            auto now = toldLoop;
            const auto readWhole = loopValues || (follows && (pending.clips || pending.tempo) && mayMoveSongEnd());

            if (readWhole)
                now = readLoop();
            else if (punchValue && song != nullptr)
                now.punch = isPunchOn (*song) && canPunch (*song);

            if (! (now == toldLoop))
                pending.loop = true;

            // Read whole, the clips in the song's last bar are found again too, whether or not the loop moved.
            if (readWhole || pending.loop)
                tellLoop (now);

            // Nothing that the views are told of (another of the song's own values outside its history changed).
            if (! pending.any())
                return;

            nameNotesChanged();

            // The master's devices' channel and its modulators', by the ID the master has now.
            if (std::exchange (masterDevices, false) && song != nullptr)
                name (pending.deviceChannels, getMasterID (*song));

            if (std::exchange (masterModulators, false) && song != nullptr)
                name (pending.modulatorChannels, getMasterID (*song));

            makeExact (pending.changedClips);
            makeExact (pending.clipTracks);
            makeExact (pending.deviceChannels);
            makeExact (pending.changedTracks);
            makeExact (pending.changedCurves);
            makeExact (pending.changedModulators);
            makeExact (pending.modulatorChannels);
            makeExact (pending.changedSections);
            auto changes = std::exchange (pending, {});
            changes.version = version;
            const juce::ScopedValueSetter<bool> told (telling, true);
            listeners.call ([&changes] (ProjectContext::Listener& l) { l.songChanged (changes); });
        }

        // What the song holds of its own (SongValues.h): the notes' group, for the project's notes. Nothing else of it names a
        // group: the views ask the outline and a merge waiting as they show them. (The loop and punch are what the song holds
        // outside its history, songOutsideChanged(); the key set last is its standing, songStandingChanged().)
        void songOwnChanged (const SongOwnChange& change) override
        {
            if (change.has (SongOwnChange::notes))
                add (pending.notes);
        }

        // The song's standing (SongValues.h): the chords' group for the key set last on a track, which a chord lane without a
        // key of its own at the song's start is in (model/chords/ChordModel.h), whose chords' names and notes change with it.
        void songStandingChanged (bool lastKey, bool) override
        {
            if (lastKey)
                add (pending.chords);
        }

        // The tracks (SongValues.h): their group,
        // as a change of a TRACK's or the MASTER's own property, a TRACK added, taken out or moved past another were; nothing
        // for a channel's volume and pan alone, which no view shows as a change (controls read values as they show them). A
        // track given another ID in place is told as one taken out and another added, its group's alike. Each such track named;
        // any track for tracks in another order (the lists are told, not which tracks moved in them), for one renamed, added or
        // taken out, which others are called by (TrackNames.h), and for the master given another ID (what named it by the one
        // before is out of date).
        void tracksChanged (const std::vector<TrackChange>& tracks, const std::vector<TrackID>& reordered, const SongTracks&) override
        {
            auto changed = ! reordered.empty();

            if (changed)
                pending.changedTracks.any = true;

            for (const auto& track : tracks)
            {
                if (track.wasThere && track.isThere && track.parts == TrackChange::mixer)
                    continue;

                // Another name can change what those called alike are called (TrackNames.h).
                if (track.has (TrackChange::newID) || track.has (TrackChange::name) || track.has (TrackChange::made))
                    pending.changedTracks.any = true;

                name (pending.changedTracks, track.id);
                changed = true;
            }

            if (changed)
                add (pending.tracks);
        }

        // The switches: the tracks' group, as a TRACK's switch was, the track named, and any track for a solo, which changes
        // whether every other track is heard; a track frozen or played live again changes what its devices show too (their
        // controls are off while frozen): the devices' group, its channel named by its ID. The master's automation mode: the
        // tracks' group, as the MASTER's own property was, the master named by its ID.
        void trackSwitchesChanged (const std::vector<TrackSwitchChange>& switches, const TrackSwitches&) override
        {
            for (const auto& change : switches)
            {
                if (change.field == TrackSwitchChange::Field::solo)
                    pending.changedTracks.any = true;
                else
                    name (pending.changedTracks, change.track);

                if (change.field == TrackSwitchChange::Field::frozen)
                {
                    name (pending.deviceChannels, change.track);
                    add (pending.devices);
                }
            }

            if (! switches.empty())
                add (pending.tracks);
        }

        // How the tracks show (view state, Schema.h; not the song): the view's group, the master's row's too. None for a write of
        // the view that changes nothing of it.
        void tracksViewChanged (const std::vector<TrackID>&, bool) override { add (pending.view); }
    };

    //==============================================================================
    std::function<void()> filesLookSeam;    // setFilesLookSeam()
    std::atomic<int> filesLooksEnded { 0 }; // countFilesLooksEnded()

    // The sound files a song plays, each once: its audio clips' files and those the sounds of Phazite's own devices name, as
    // their paths lead (AudioClips.h: findAudioFilePaths(); DeviceFiles.h: findProjectFile()). Asks the disk nothing.
    std::vector<juce::File> getFilesPlayed (const Song& song)
    {
        std::vector<juce::File> played;

        for (const auto& path : findAudioFilePaths (song))
            if (const auto file = findProjectFile (song, path); file != juce::File())
                played.push_back (file);

        return played;
    }

    // The look at the files a song plays (lookAgainAtFiles()), one at a time: their identities read on a thread of its own,
    // which owns what it reads, is left behind as the look goes with its project, and stops reading then; and taken on the
    // message thread, where the thread finds the look again through a weak reference, if it is still there.
    class FilesLook
    {
    public:
        explicit FilesLook (const Song& s)
            : song (s)
        {
        }

        ~FilesLook()
        {
            dropped->store (true);
            masterReference.clear();
        }

        bool isLooking() const noexcept { return looking; }

        void start()
        {
            if (looking)
                return;

            auto toRead = getFilesPlayed (song);

            if (toRead.empty())
                return;

            // The tests' seam copied here, on the message thread, for the thread to call.
            looking = runLeftBehind (
                "Phazite files' look", // not user text: a thread's name
                [files = std::move (toRead), look = juce::WeakReference<FilesLook> (this), stop = dropped, seam = filesLookSeam]
                {
                    if (seam != nullptr)
                        seam();

                    std::vector<std::pair<juce::File, FoundIdentity>> read;

                    for (const auto& file : files)
                    {
                        if (stop->load())
                            break;

                        read.emplace_back (file, findFileIdentity (file));
                    }

                    if (! stop->load())
                        runOnMainThread (
                            [look, found = std::move (read)]
                            {
                                if (auto* whose = look.get())
                                    whose->take (found);
                            });

                    ++filesLooksEnded;
                });
        }

    private:
        const Song& song;
        bool looking = false;
        const std::shared_ptr<std::atomic<bool>> dropped = std::make_shared<std::atomic<bool>> (false); // the look went

        // Each identity read taken as an ask of the disk takes it, trusted from when it was read (AudioFiles.h:
        // takeFileIdentity()): one found changed tells what follows its file.
        void take (const std::vector<std::pair<juce::File, FoundIdentity>>& found)
        {
            looking = false;

            for (const auto& [file, identity] : found)
                takeFileIdentity (file, identity);
        }

        JUCE_DECLARE_WEAK_REFERENCEABLE (FilesLook)
        JUCE_DECLARE_NON_COPYABLE (FilesLook)
    };
} // namespace

//==============================================================================
struct ProjectContext::Impl final : public PlayerListener
{
    explicit Impl (const ProjectContext& c)
        : context (c),
          songSelection (createSongSelection (selection)),
          songRange (createSongRange (rangeSelection, selection)),
          songWatcher (std::make_unique<SongWatcher> (listeners))
    {
    }

    const ProjectContext& context; // whose these are
    Song::Ptr song;
    Selection selection;                          // what is selected, by IDs
    std::unique_ptr<SongSelection> songSelection; // the UI's view of selection
    RangeSelection rangeSelection { selection };
    std::unique_ptr<SongRange> songRange; // a view of rangeSelection, by IDs
    juce::ListenerList<Listener> listeners;
    std::unique_ptr<FreezeKeeper> freezes;         // unfreezes a frozen track whose clips or frozen devices change
    std::unique_ptr<ClipRenders> clipRenders;      // renders what the clips play stretched, pitched or reversed
    std::unique_ptr<AutomationWatcher> automation; // the parameter touched last
    std::unique_ptr<MidiLinker> midiLinks;         // what learns and turns its MIDI links
    std::unique_ptr<ProjectPlayer> player;         // what plays the song, made with the context, or none
    std::unique_ptr<VersionHistory> versions;      // the project's versions, beside its file
    std::unique_ptr<FilesLook> filesLook;          // the look at the files the song plays (lookAgainAtFiles())
    DeviceWindowHost* windows = nullptr;           // what shows the devices' windows, the app's
    ProblemReporter problems;                      // what tells the user of a problem with the song, the app's
    Clipboard clipboard;                           // what Cut and Copy keep for Paste
    LowerPanelChoice lowerPanel;                   // what the lower panel shows its track by
    std::unique_ptr<AssistantEdits> assistant;     // the AI clients' sessions, forgotten as another project opens

    // The selection's changes as it tells them, a message later: what it names then, kept for the lower panel
    // (rememberNamedChannel()), as what it names can go from the song without a change of the selection (deleted).
    struct SelectionHeard : public juce::ChangeListener
    {
        std::function<void()> onChange;
        void changeListenerCallback (juce::ChangeBroadcaster*) override { onChange(); }
    };

    SelectionHeard selectionHeard;
    std::unique_ptr<SongWatcher> songWatcher;
    Transients transients;                // the hits found in audio files, whichever project plays them
    std::unique_ptr<AudioWork> audioWork; // what reads much of an audio file for a command, in the background
    int projectNumber = 0;

    // What its player tells (ProjectPlayer.h).
    void playerHasProblem (const juce::String& title, const juce::String& message) override
    {
        if (problems != nullptr)
            problems (title, message);
    }

    // Not while the window is held for work, when no command that changes the project runs either (holdForWork()): the value
    // goes, and learning waits for the next one. Under a card or a dialog, a knob turns its parameter, as a hardware control
    // does.
    void controllerMoved (int channel, int number, int value) override
    {
        if (midiLinks != nullptr && ! context.isHoldingForWork())
            midiLinks->take ({ channel, number }, value);
    }

    void pluginsChanged() override
    {
        if (songWatcher != nullptr)
            songWatcher->pluginsChanged();
    }

    void dropSong()
    {
        filesLook = nullptr; // its thread left to end, its look taken by no one
        versions = nullptr;  // a version being written is finished first
        midiLinks = nullptr; // its burst kept, its learning ended, before the song's player lets go of it

        if (player != nullptr)
            player->setSong (nullptr);

        automation = nullptr;
        clipRenders = nullptr; // its renders stopped
        freezes = nullptr;
        song = nullptr;
    }
};

ProjectContext::ProjectContext (PlayerMaker& maker)
    : ProjectContext()
{
    impl->player = maker.makePlayer (*impl);
}

ProjectContext::ProjectContext()
    : impl (std::make_unique<Impl> (*this))
{
    impl->audioWork = std::make_unique<AudioWork> (*this);
    impl->assistant = std::make_unique<AssistantEdits> (*this);
    // What the selection names, for the lower panel's track: as it goes from the selection, and as each change is told.
    impl->selection.setBeforeItemsGo ([this] { rememberNamedChannel (*this); });
    impl->selectionHeard.onChange = [this] { rememberNamedChannel (*this); };
    impl->selection.addChangeListener (&impl->selectionHeard);
}

ProjectContext::~ProjectContext()
{
    impl->assistant = nullptr;                  // what an AI had waiting refused, before anything it acts on goes
    impl->selection.setBeforeItemsGo (nullptr); // what follows changes no lower panel
    impl->selection.removeChangeListener (&impl->selectionHeard);
    impl->audioWork = nullptr; // what it reads stopped, changing nothing
    impl->songWatcher = nullptr;
    impl->dropSong();
}

bool ProjectContext::hasProject() const noexcept
{
    return impl->song != nullptr;
}

void ProjectContext::withPluginStates (std::function<void (bool)> then)
{
    if (pluginStatesGate != nullptr)
        pluginStatesGate (std::move (then));
    else
        then (true);
}

void ProjectContext::withPluginStates (bool reads, std::function<void (bool)> then)
{
    if (reads)
        withPluginStates (std::move (then));
    else
        then (true);
}

std::unique_ptr<ProjectContext::WorkHold> ProjectContext::holdForWork (const juce::String& title, Cancel cancel, Progress progress)
{
    // Counted while it lives, the input held (the input holder's, the one set as it goes), and the app's wait in it.
    struct Counted final : WorkHold
    {
        Counted (std::shared_ptr<Held> h, std::unique_ptr<WorkHold> w)
            : held (std::move (h)),
              wait (std::move (w))
        {
            ++held->count;

            if (held->holder != nullptr)
                held->holder->holdInput();
        }

        ~Counted() override
        {
            wait = nullptr;
            --held->count;

            if (held->holder != nullptr)
                held->holder->releaseInput();
        }

        std::shared_ptr<Held> held;
        std::unique_ptr<WorkHold> wait;
    };

    return std::make_unique<Counted> (held, workHolder != nullptr ? workHolder (title, std::move (cancel), std::move (progress)) : nullptr);
}

void ProjectContext::setInputHolder (InputHolder* holder)
{
    // The holds alive taken over by the new holder: let go of on the old one, held on the new.
    for (int i = 0; i < held->count; ++i)
    {
        if (held->holder != nullptr)
            held->holder->releaseInput();

        if (holder != nullptr)
            holder->holdInput();
    }

    held->holder = holder;
    getAudioWork (*this).setInputHolder (holder); // the audio files' work holds the same one
}

int ProjectContext::getProjectNumber() const noexcept
{
    return impl->projectNumber;
}

int ProjectContext::getSongVersion() const noexcept
{
    return impl->songWatcher->getVersion();
}

SongHistory* ProjectContext::getSongHistory() const noexcept
{
    return impl->song != nullptr ? &impl->song->getHistory() : nullptr;
}

SongSelection& ProjectContext::getSongSelection() noexcept
{
    return *impl->songSelection;
}

const SongSelection& ProjectContext::getSongSelection() const noexcept
{
    return *impl->songSelection;
}

SongRange& ProjectContext::getSongRange() noexcept
{
    return *impl->songRange;
}

const SongRange& ProjectContext::getSongRange() const noexcept
{
    return *impl->songRange;
}

void ProjectContext::addListener (Listener* listener)
{
    impl->listeners.add (listener);
}

void ProjectContext::removeListener (Listener* listener)
{
    impl->listeners.remove (listener);
}

void ProjectContext::tellChangesNow()
{
    impl->songWatcher->tellNow();
}

//==============================================================================
Song* findSong (const ProjectContext& context)
{
    return context.getImpl().song.get();
}

Selection& getSelection (ProjectContext& context)
{
    return context.getImpl().selection;
}

const Selection& getSelection (const ProjectContext& context)
{
    return context.getImpl().selection;
}

RangeSelection& getRangeSelection (ProjectContext& context)
{
    return context.getImpl().rangeSelection;
}

const RangeSelection& getRangeSelection (const ProjectContext& context)
{
    return context.getImpl().rangeSelection;
}

ProjectPlayer* getPlayer (const ProjectContext& context)
{
    return context.getImpl().player.get();
}

std::vector<PluginIdentity> getKnownPlugins (const ProjectContext& context)
{
    const auto* player = getPlayer (context);
    return player != nullptr ? player->getKnownPlugins() : std::vector<PluginIdentity>();
}

AutomationWatcher* getAutomationWatcher (const ProjectContext& context)
{
    return context.getImpl().automation.get();
}

ClipRenders* getClipRenders (const ProjectContext& context)
{
    return context.getImpl().clipRenders.get();
}

Transients& getTransientFinder (const ProjectContext& context)
{
    return context.getImpl().transients;
}

AudioWork& getAudioWork (const ProjectContext& context)
{
    return *context.getImpl().audioWork;
}

Clipboard& getClipboard (ProjectContext& context)
{
    return context.getImpl().clipboard;
}

LowerPanelChoice& getLowerPanelChoice (const ProjectContext& context)
{
    return context.getImpl().lowerPanel;
}

VersionHistory* getVersionHistory (const ProjectContext& context)
{
    return context.getImpl().versions.get();
}

AssistantEdits& getAssistantEdits (const ProjectContext& context)
{
    return *context.getImpl().assistant;
}

void tellAssistantChanged (const ProjectContext& context)
{
    context.getImpl().listeners.call ([] (ProjectContext::Listener& l) { l.assistantChanged(); });
}

void tellMixCheckChanged (const ProjectContext& context)
{
    context.getImpl().listeners.call ([] (ProjectContext::Listener& l) { l.mixCheckChanged(); });
}

void setDeviceWindows (ProjectContext& context, DeviceWindowHost* windows)
{
    context.getImpl().windows = windows;
}

DeviceWindowHost* getDeviceWindows (const ProjectContext& context)
{
    return context.getImpl().windows;
}

void setProblemReporter (ProjectContext& context, ProblemReporter reporter)
{
    context.getImpl().problems = std::move (reporter);
}

void reportProblem (const ProjectContext& context, const juce::String& title, const juce::String& message)
{
    if (const auto& problems = context.getImpl().problems; problems != nullptr)
        problems (title, message);
}

void setSong (ProjectContext& context, Song* song)
{
    auto& impl = context.getImpl();

    // Another project: views forget what they showed, the clipboard what it held, which named its files, and the lower panel
    // the track it showed, whose ID the new project's tracks can have too (once the selection has let go of the previous's).
    const auto anotherProject = song != impl.song.get();

    if (anotherProject)
    {
        ++impl.projectNumber;
        impl.clipboard = {};
        impl.assistant->forgetAll(); // nothing saved: the closing project's autosave and Local History keep its song
    }

    // What reads audio for the project before stops at once (AudioWork.h), before its folder may go.
    impl.audioWork->songChanged (song);

    impl.songSelection->setNoteClips ({}); // the editors show the new project's clips, or none
    impl.rangeSelection.clear();
    impl.selection.setSong (song); // nothing of the previous one selected

    if (anotherProject)
        impl.lowerPanel = {};
    impl.dropSong(); // what played the previous one, any recording dropped
    impl.song = song;

    if (song != nullptr)
    {
        impl.freezes = std::make_unique<FreezeKeeper> (*song);
        impl.clipRenders = std::make_unique<ClipRenders> (*song);
        impl.automation = std::make_unique<AutomationWatcher> (*song);

        if (impl.player != nullptr)
            impl.player->setSong (song);

        impl.midiLinks = std::make_unique<MidiLinker> (*song);
        impl.midiLinks->onChange = [&impl] { impl.listeners.call ([] (ProjectContext::Listener& l) { l.midiLearnChanged(); }); };
        impl.versions = std::make_unique<VersionHistory> (
            *song,
            [&impl]
            {
                impl.assistant->versionsChanged(); // a version Stop saves waits for the song to be on its branch
                impl.listeners.call ([] (ProjectContext::Listener& l) { l.versionsChanged(); });
            });
        impl.filesLook = std::make_unique<FilesLook> (*song);
    }

    impl.songWatcher->setSong (song);
    impl.listeners.call ([] (ProjectContext::Listener& l) { l.projectChanged(); });
}

void lookAgainAtFiles (ProjectContext& context)
{
    if (auto* look = context.getImpl().filesLook.get())
        look->start();
}

bool isLookingAtFiles (const ProjectContext& context)
{
    const auto* look = context.getImpl().filesLook.get();
    return look != nullptr && look->isLooking();
}

void setFilesLookSeam (std::function<void()> seam)
{
    filesLookSeam = std::move (seam);
}

int countFilesLooksEnded() noexcept
{
    return filesLooksEnded.load();
}

bool switchSongInPlace (ProjectContext& context, const std::function<bool()>& apply)
{
    auto& impl = context.getImpl();

    if (impl.song == nullptr || impl.freezes == nullptr || ! impl.freezes->keepThrough (apply))
        return false;

    impl.songSelection->setNoteClips ({});
    impl.rangeSelection.clear();
    impl.selection.deselectAll();
    impl.automation = std::make_unique<AutomationWatcher> (*impl.song);
    return true;
}
} // namespace phazite
