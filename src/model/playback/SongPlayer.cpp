// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SongPlayer.h"
#include "devices/drums/DrumSampler.h"
#include "devices/reverb/Reverb.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "engine/automation/Curve.h"
#include "internal/PlaybackHost.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/Numbers.h"
#include "model/base/internal/DevicesArea.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Immer.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongHistory.h"
#include "model/base/internal/TrackSwitchesValue.h"
#include "model/base/internal/TracksArea.h"
#include "model/base/internal/TracksValue.h"
#include "model/devices/internal/DeviceFiles.h"
#include "model/devices/internal/Devices.h"
#include "model/devices/internal/DrumKit.h"
#include "model/devices/internal/Parameters.h"
#include "model/devices/internal/ReverbSound.h"
#include "model/devices/internal/SamplerInstruments.h"
#include "model/devices/internal/SamplerSound.h"
#include "model/devices/internal/Wavetables.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/internal/Modulation.h"
#include "model/notes/internal/NoteElements.h"
#include "model/notes/internal/Notes.h"
#include "model/plugins/internal/PluginInstances.h"
#include "model/plugins/internal/SandboxedProcessor.h"
#include "model/transport/internal/AudioRecorder.h"
#include "model/transport/internal/Metronome.h"
#include "model/transport/internal/Playback.h"
#include "model/transport/internal/Tempo.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <set>
#include <string_view>
#include <vector>

namespace phazite
{
namespace
{
    using EventType = devices::NoteEvent::Type;

    // A channel's ID as the plans key it: a track's raw ID (the master's is 0, which no track's is).
    std::int64_t getChannelKey (const TrackValue& channel)
    {
        return channel.isMaster() ? 0 : (std::int64_t) channel.id.getRaw();
    }

    // A device's, a container's or a chain's ID as the plans key it.
    std::int64_t getDeviceKey (const DeviceValue& value)
    {
        return (std::int64_t) value.id.getRaw();
    }

    // Whether a value is a device's, of Phazite's own or a plug-in (not a container nor a chain).
    bool isDeviceForm (const DeviceValue& value)
    {
        return value.form == DeviceValue::Form::own || value.form == DeviceValue::Form::plugin;
    }

    // The place of what a channel holds (a track's by its ID, the master's by its flag), as the devices' area lists it.
    DevicePlace getChannelPlaceOf (const TrackValue& channel)
    {
        return makeChannelPlace (channel.id, channel.isMaster());
    }

    // Each item of a channel's list in the devices' values, in its order (a device, or a container, which holds the rest).
    template <typename Each>
    void forEachOnChannel (const SongDevices& all, const TrackValue& channel, Each&& each)
    {
        if (const auto* list = all.findList (getChannelPlaceOf (channel)))
            for (const auto id : *list)
                if (const auto* value = all.find (id))
                    each (*value);
    }

    // What a container holds (its chains) or a chain (its devices), in their order, each as the values hold it.
    template <typename Each>
    void forEachInside (const SongDevices& all, const DeviceValue& owner, Each&& each)
    {
        const auto* list = owner.form == DeviceValue::Form::container ? all.chains.find (owner.id.getRaw())
                           : owner.form == DeviceValue::Form::chain   ? all.chainDevices.find (owner.id.getRaw())
                                                                      : nullptr;

        if (list != nullptr)
            for (const auto id : *list)
                if (const auto* value = all.find (id))
                    each (*value);
    }

    // A note's or a controller's MIDI channel, as the engine takes it: the song's 1 to 16 as 0 to 15.
    std::uint8_t toEngineChannel (int channel)
    {
        return (std::uint8_t) (juce::jlimit (1, 16, channel) - 1);
    }

    // A number mixed into what tells a strip's instrument from another (engine::Plan::Strip::instrument), FNV-1a's way.
    std::uint64_t mixInto (std::uint64_t mixed, std::uint64_t number) noexcept
    {
        constexpr std::uint64_t basis = 14695981039346656037ull, prime = 1099511628211ull;
        return ((mixed == 0 ? basis : mixed) ^ number) * prime;
    }

    // What a track's MIDI clips play: each clip's notes and controller events where the clip is, cut to it (a note that
    // started before the clip's start plays from it, one that goes past its end stops there), each on its channel; none of a
    // muted clip or note. The clips in the order the track holds them (Clips.h: getClipValues()), which ties between their
    // events keep.
    std::shared_ptr<const engine::NoteSequence> compileNotes (const Song& song, const TrackValue& track)
    {
        std::vector<engine::NoteSequence::Note> notes;
        std::vector<engine::NoteSequence::Control> controls;

        for (const auto& clip : getClipValues (song, track.id))
        {
            if (! clip.isMidi() || clip.muted)
                continue;

            const auto start = clip.start.inBeats();
            const auto end = start + clip.length.inBeats();
            const auto contentStart = start - clip.offset.inBeats();

            forEachEvent (
                getClipNotesValue (song, clip.id),
                [&] (const NoteValues& note)
                {
                    if (note.muted)
                        return;

                    const auto from = contentStart + note.start.inBeats();
                    const auto to = from + note.length.inBeats();

                    if (const auto playedFrom = std::max (from, start), playedTo = std::min (to, end); playedTo > playedFrom)
                        notes.push_back ({ playedFrom, playedTo, note.pitch, (float) note.velocity / 127.0f, note.slide, note.portamento,
                                           toEngineChannel (note.channel) });
                },
                [&] (const ControlValues& control)
                {
                    const auto beat = contentStart + control.beat;

                    if (beat < start || beat >= end)
                        return;

                    const auto value = control.value;
                    const auto channel = toEngineChannel (control.channel);

                    switch (control.kind)
                    {
                        case ControlKind::controller:
                            controls.push_back ({ beat, EventType::controller, control.number, (float) value / 127.0f, channel });
                            break;
                        case ControlKind::pitchWheel:
                            controls.push_back ({ beat, EventType::pitchBend, 0, (float) (value - 8192) / 8192.0f, channel });
                            break;
                        case ControlKind::channelPressure:
                            controls.push_back (
                                { beat, EventType::channelPressure, 0, (float) juce::jlimit (0, 127, value) / 127.0f, channel });
                            break;
                        case ControlKind::aftertouch:
                            controls.push_back (
                                { beat, EventType::aftertouch, control.number, (float) juce::jlimit (0, 127, value) / 127.0f, channel });
                            break;
                        case ControlKind::programChange:
                            controls.push_back ({ beat, EventType::programChange, juce::jlimit (0, 127, value), 0.0f, channel });
                            break;
                    }
                });
        }

        if (notes.empty() && controls.empty())
            return nullptr;

        return std::make_shared<const engine::NoteSequence> (std::move (notes), std::move (controls));
    }

    // A file's samples as JUCE's formats read them, for the engine's reading thread (or a render's).
    class FormatReader final : public engine::SampleReader
    {
    public:
        explicit FormatReader (std::unique_ptr<juce::AudioFormatReader> formatReader)
            : reader (std::move (formatReader))
        {
        }

        int getNumChannels() const override { return (int) reader->numChannels; }
        double getSampleRate() const override { return reader->sampleRate; }
        std::int64_t getLength() const override { return reader->lengthInSamples; }

        bool read (juce::AudioBuffer<float>& buffer, std::int64_t start, int numSamples) override
        {
            return reader->read (&buffer, 0, numSamples, start, true, true);
        }

        // JUCE's WAV, AIFF and FLAC readers give a place read again exactly as before (without loss, sought to the sample),
        // and so does its Ogg Vorbis reader, whose decoder seeks to the sample and gives the same to the bit however the
        // place is reached (tests/ExportTests.cpp); its MP3 reader starts decoding again from a frame before the place, and
        // Windows Media's seeks by time: not those.
        bool readsAgainTheSame() const override
        {
            const auto& name = reader->getFormatName();
            return name == "WAV file" || name == "AIFF file" || name == "FLAC file" || name == "Ogg-Vorbis file";
        }

    private:
        std::unique_ptr<juce::AudioFormatReader> reader;
    };

    // A device's values set by hand, in its description's order, as its node has them now (SongPlayer::readValues() reads
    // the song's).
    std::vector<float> readValuesSetByHand (const engine::DeviceNode& node)
    {
        std::vector<float> values;

        for (int i = 0; i < (int) node.getDeviceInfo().parameters.size(); ++i)
            values.push_back (node.getValue (i));

        return values;
    }

    // The second half of the key of a device's own sound held back for its sidechain (Plan::Device::inputDelay): no track,
    // chain or part has it.
    constexpr std::int64_t ownSound = -1;

    // The room a path's ring has besides its delay: a third of a second at a rate, as a power of two (16,384 samples at 44.1
    // and 48 kHz, 65,536 at 192 kHz).
    int getRingRoom (double sampleRate)
    {
        auto room = 1;

        while (room < toWhole<int> (std::ceil (sampleRate / 3.0)))
            room *= 2;

        return room;
    }

    // Whether these values set by hand would make a device's sound come later or sooner than the latency it was prepared
    // with (the compressor looks ahead only while it ducks: devices/core/Processor.h).
    bool changesLatency (const engine::DeviceNode& node, std::span<const float> values)
    {
        const auto latency = node.getRunner().getProcessor().getLatencySamplesFor (values);
        return latency >= 0 && latency != node.getRunner().getLatencySamples();
    }
} // namespace

struct SongPlayer::HeldTracks
{
    SongTracks tracks {};
    TrackSwitches switches {};
};

SongPlayer::SongPlayer (Song& s, PluginInstances* p)
    : song (s),
      plugins (p),
      heldTracks (std::make_unique<HeldTracks>())
{
    holdTracks();
    holdDevices();
    song.getValues()->addListener (this);
}

SongPlayer::~SongPlayer()
{
    song.getValues()->removeListener (this);
}

void SongPlayer::sendsChanged (const std::vector<SongValues::SendChange>&, const std::vector<TrackID>&, const SongSends& now)
{
    heldSends = now; // what updateAudibility() reads, as the song holds it now
}

void SongPlayer::devicesChanged (const std::vector<SongValues::DeviceChange>& changed, const std::vector<DevicePlace>&, const SongDevices&)
{
    using Change = SongValues::DeviceChange;

    for (const auto& device : changed)
    {
        const auto id = (std::int64_t) device.id.getRaw();

        // Its sounds, which a node read again loads again: those of one that came; and those set in place, its first that came
        // and its last that went among them, unless its session loaded them at once (takeDevice(), which says so: soundsTaken).
        if (device.isThere && device.has (Change::made))
            changes.sounds.insert (id);
        else if (device.isThere && (device.has (Change::sounds) || device.has (Change::soundsAppeared)))
            changes.soundsSet.insert (id);

        // What decides what is heard: its sidechain's track and its channel, as the song holds them now.
        if (device.now != nullptr && device.now->form != DeviceValue::Form::chain && device.now->form != DeviceValue::Form::container)
            heldDevices[device.id.getRaw()] = { .sidechain = (std::int64_t) device.now->sidechain.getRaw(),
                                                .channel = device.after.onMaster ? 0 : (std::int64_t) device.after.track.getRaw() };
        else if (! device.isThere)
            heldDevices.erase (device.id.getRaw());
    }
}

void SongPlayer::deviceStoreChanged (const std::vector<SongValues::DeviceStoreChange>&, const DeviceStore& now)
{
    heldStore = now; // what updateChainAudibility() reads, as the song holds it now
}

void SongPlayer::tracksChanged (const std::vector<TrackChange>&, const std::vector<TrackID>&, const SongTracks& now)
{
    heldTracks->tracks = now; // what updateAudibility() reads, as the song holds it now
}

void SongPlayer::trackSwitchesChanged (const std::vector<TrackSwitchChange>&, const TrackSwitches& now)
{
    // Mute and solo are played at once (takeTrackSwitches()), a frozen switch and an automation mode by the next plan, which
    // reads them.
    heldTracks->switches = now;
}

bool SongPlayer::takeTracks (const std::vector<TrackChange>& changed, const SongTracks& now)
{
    heldTracks->tracks = now;
    auto taken = false;

    // A plain folder's VCA turns the tracks in it, those in its folders too, from the lists handed. A lambda handed itself,
    // not a std::function that holds it, which would allocate on libstdc++ for its three references.
    const auto turn = [this, &now] (const auto& self, TrackID folder) -> void
    {
        if (const auto* list = now.findList (folder))
        {
            for (const auto id : *list)
            {
                if (const auto* track = now.tracks.find (id.getRaw()))
                {
                    setChannelFrom (now, *track);
                    self (self, id);
                }
            }
        }
    };

    for (const auto& track : changed)
    {
        if (! track.has (TrackChange::mixer) || track.has (TrackChange::made) || track.now == nullptr)
            continue;

        taken = true;

        if (track.now->isFolder() && ! track.now->fader.isValid())
            turn (turn, track.id);
        else
            setChannelFrom (now, *track.now);
    }

    return taken;
}

bool SongPlayer::takeTrackSwitches (const std::vector<TrackSwitchChange>& changed, const TrackSwitches& now)
{
    heldTracks->switches = now;

    // A track muted or soloed: what is heard, and which sends send, from what the player holds.
    const auto heard =
        std::any_of (changed.begin(), changed.end(), [] (const TrackSwitchChange& change)
                     { return change.field == TrackSwitchChange::Field::mute || change.field == TrackSwitchChange::Field::solo; });

    if (heard)
        updateAudibility();

    return heard;
}

void SongPlayer::holdTracks()
{
    // As the tracks' and the switches' areas hold them, so that what is held here and what tracksChanged() and
    // trackSwitchesChanged() keep up to date never disagree.
    heldTracks->tracks = getTracksValue (song);
    heldTracks->switches = song.getValues()->trackSwitches.get();
}

void SongPlayer::holdDevices()
{
    // Each device (its own or a plug-in, its containers' chains' too) by its ID: its sidechain's track and its channel, from
    // the song's devices' area (SongValues.h: devices), which tells what devicesChanged() keeps up to date: so the two never
    // disagree. Not in a callback: as the player is made.
    heldDevices.clear();
    const auto* values = song.getValues();

    for (const auto& [id, device] : values->devices.get().devices)
        if (device.form == DeviceValue::Form::own || device.form == DeviceValue::Form::plugin)
            heldDevices[id] = { .sidechain = (std::int64_t) device.sidechain.getRaw(),
                                .channel = device.place.onMaster ? 0 : (std::int64_t) device.place.track.getRaw() };
}

namespace
{
    std::atomic<std::uint64_t> devicesRead { 0 }, curvesRead { 0 }, filesAsked { 0 }, soundLoads { 0 }, travelsWorkedOut { 0 },
        clipsLooked { 0 };
} // namespace

std::uint64_t SongPlayer::countDevicesRead() noexcept
{
    return devicesRead;
}

std::uint64_t SongPlayer::countCurvesRead() noexcept
{
    return curvesRead;
}

std::uint64_t SongPlayer::countFilesAsked() noexcept
{
    return filesAsked;
}

std::uint64_t SongPlayer::countSoundLoads() noexcept
{
    return soundLoads;
}

//==============================================================================
std::uint64_t SongPlayer::countTravelsWorkedOut() noexcept
{
    return travelsWorkedOut;
}

std::uint64_t SongPlayer::countClipsLooked() noexcept
{
    return clipsLooked;
}

//==============================================================================
void SongPlayer::findTracksChanged()
{
    // The clips' and the notes' areas now against those the last compile read, by immer's own difference of two maps, which
    // follows what the two share and so costs what changed: the tracks a clip that came, went or changed was on and is on,
    // those whose list of clips changed (another order), and the tracks of the clips whose notes changed (as the clips' areas
    // hold them, before and now). Every other track's clips, and their notes, are those its kept parts were compiled from.
    const auto* values = song.getValues();
    const auto& clipsNow = values->clips.get();
    const auto& notesNow = values->notes.get();
    clipsChangedOn.clear();
    notesChangedOn.clear();

    const auto onTrack = [] (std::set<std::int64_t>& tracks, TrackID track)
    {
        if (track.isValid())
            tracks.insert ((std::int64_t) track.getRaw());
    };

    if (! clipsNow.isSameAs (clipsRead))
    {
        const auto clip = [&] (const auto& entry) { onTrack (clipsChangedOn, entry.second.track); };

        immer::diff (clipsRead.clips, clipsNow.clips, clip, clip,
                     [&] (const auto& was, const auto& now)
                     {
                         onTrack (clipsChangedOn, was.second.track);
                         onTrack (clipsChangedOn, now.second.track);
                     });

        const auto list = [&] (const auto& entry) { onTrack (clipsChangedOn, TrackID::fromRaw (entry.first)); };
        immer::diff (clipsRead.tracks, clipsNow.tracks, list, list, [&] (const auto& was, const auto&) { list (was); });
    }

    if (! notesNow.isSameAs (notesRead))
    {
        const auto notesOf = [&] (const auto& entry)
        {
            const auto id = ClipID::fromRaw (entry.first);

            for (const auto* clips : std::array<const SongClips*, 2> { &clipsRead, &clipsNow })
                if (const auto* clip = clips->find (id))
                    onTrack (notesChangedOn, clip->track);
        };

        immer::diff (notesRead.clips, notesNow.clips, notesOf, notesOf, [&] (const auto& was, const auto&) { notesOf (was); });
    }

    clipsRead = clipsNow;
    notesRead = notesNow;
}

std::vector<SongPlayer::NotesClip> SongPlayer::readNotesFrom (TrackID track) const
{
    // What compileNotes() reads of the track's clips, from the two areas as this compile read them: each MIDI clip in the
    // track's order, and its notes (none for a clip the notes' area has none of, as getClipNotesValue() gives them).
    std::vector<NotesClip> from;

    if (const auto* list = clipsRead.tracks.find (track.getRaw()))
    {
        for (const auto id : *list)
        {
            if (const auto* clip = clipsRead.find (id); clip != nullptr && clip->isMidi())
            {
                const auto* held = notesRead.find (id);
                from.push_back ({ id, clip->start, clip->length, clip->offset, clip->muted, held != nullptr ? *held : ClipNotes() });
            }
        }
    }

    return from;
}

bool SongPlayer::holdsNotesFrom (TrackID track, const std::vector<NotesClip>& from) const
{
    // Clip by clip, in place, until one differs: nothing made, no notes' value copied.
    static const ClipNotes none;
    size_t index = 0;

    if (const auto* list = clipsRead.tracks.find (track.getRaw()))
    {
        for (const auto id : *list)
        {
            const auto* clip = clipsRead.find (id);

            if (clip == nullptr || ! clip->isMidi())
                continue;

            clipsLooked.fetch_add (1, std::memory_order_relaxed);

            if (index >= from.size())
                return false;

            const auto& was = from[index++];
            const auto* held = notesRead.find (id);

            if (was.id != id || was.start != clip->start || was.length != clip->length || was.offset != clip->offset
                || was.muted != clip->muted || ! (held != nullptr ? *held : none).isSameAs (was.notes))
                return false;
        }
    }

    return index == from.size();
}

std::shared_ptr<const engine::NoteSequence> SongPlayer::getNotes (const TrackValue& trackState)
{
    const auto id = getChannelKey (trackState);
    usedNotes.insert (id);
    const auto found = notes.find (id);

    // Kept while none of the track's clips, nor their notes, differ from those the last compile read (which compiled or kept
    // every track's notes held here from them: findTracksChanged()), or, on a track where one does, while what its notes read
    // of them is the same.
    if (found != notes.end())
    {
        const auto changedOn = clipsChangedOn.contains (id) || notesChangedOn.contains (id);

        if (! changedOn || holdsNotesFrom (trackState.id, found->second.from))
            return found->second.sequence;
    }

    auto compiled = compileNotes (song, trackState);
    notes[id] = { compiled, readNotesFrom (trackState.id) };
    return compiled;
}

bool SongPlayer::soundFileChanged (const juce::File& file)
{
    // Of the devices it plays, those of Phazite's own whose sounds name the file, as the song holds them now: walked only as a
    // file is found written again, which is rare, so that no plan keeps which files each device names.
    auto named = false;

    for (const auto& sound : getDeviceSoundFiles (song))
    {
        if (const auto id = (std::int64_t) sound.device.getRaw(); devices.contains (id) && findProjectFile (song, sound.path) == file)
        {
            changes.filesWritten.insert (id);
            named = true;
        }
    }

    return named;
}

bool SongPlayer::playsFile (const juce::File& file) const
{
    return fileKeys.contains (file.getFullPathName());
}

void SongPlayer::letGoOfPlugins()
{
    for (const auto& [id, node] : devices)
        if (auto* processor = dynamic_cast<SandboxedProcessor*> (&node->getRunner().getProcessor()))
            processor->getInstance().setMovedByEngine (std::span<const int>());
}

void SongPlayer::releaseUnused()
{
    for (const auto& [id, node] : devices)
        node->getRunner().getProcessor().releaseUnused();
}

void SongPlayer::makePluginsAnew()
{
    std::erase_if (devices, [] (const auto& device)
                   { return dynamic_cast<SandboxedProcessor*> (&device.second->getRunner().getProcessor()) != nullptr; });
}

std::unique_ptr<engine::Plan> SongPlayer::compile (double sampleRate, int maximumBlockSize, const std::optional<Live>& live,
                                                   const std::optional<RenderOf>& of)
{
    // What changed since the plan before, taken whole as the compile starts: a change heard while it compiles is the next
    // plan's.
    compiling = std::exchange (changes, {});

    // The clips and the notes as this compile reads them, and the tracks where they differ from the last compile's
    // (getNotes(), addAudio()).
    findTracksChanged();

    // Another rate or block size: everything that plays is made anew for it.
    if (! juce::exactlyEqual (sampleRate, preparedRate) || maximumBlockSize != preparedBlockSize)
    {
        devices.clear();
        deviceFrom.clear();
        strips.clear();
        delays.clear();
        pathLengths.clear();
        pathDestinations.clear();
        leftInto.clear();
        taps.clear();
        modulators.clear();
        containers.clear();
        chains.clear();
        audio.clear();
        preparedRate = sampleRate;
        preparedBlockSize = maximumBlockSize;
    }

    // The tracks' audio placed again, every one, with its files found in other folders (the project saved somewhere else).
    if (const auto folders = song.getFile().getFullPathName() + "|" + song.getCacheFolder().getFullPathName(); folders != audioFolders)
    {
        audio.clear();
        fileKeys.clear();
        audioFolders = folders;
    }

    askedForPlan.clear();
    filesChangedForPlan = false;
    trustedForPlan.clear();
    std::optional<ClipTempo> clipTempo; // read once, if a track's audio is placed again

    auto plan = std::make_unique<engine::Plan>();
    plan->maximumBlockSize = preparedBlockSize;

    // The tempo map, with its ramps, the loop and the metronome.
    plan->tempo = getTempoMap (song, sampleRate);

    if (const auto loop = live.has_value() ? getLoop (song) : std::nullopt)
        plan->loop = engine::Plan::BeatRange { loop->getStart().inBeats(), loop->getEnd().inBeats() };

    plan->metronome = live.has_value() && isMetronomeOn (song);

    // Each track that holds clips, through its devices.
    lowLatency = live.has_value() && live->lowLatency;
    armed = live.has_value() ? live->armed : std::set<TrackID>();
    rendered = of;
    used.clear();
    usedFiles.clear();
    usedSources.clear();
    usedRegions.clear();
    usedNotes.clear();
    usedModulators.clear();
    usedSends.clear();
    usedContainers.clear();
    usedChains.clear();
    modulated.clear();
    sendModulation.clear();
    readCurves();

    // The song's channels, each a strip: its tracks, its buses (folders with faders of their own: a plain folder's VCA
    // turns its tracks) and its returns, in an order in which each comes after what it takes in.
    usedDelays.clear();
    tappedPaths.clear();
    tapParts.clear();
    compilingAfresh = pathLengths.empty(); // the first plan, or the first for another rate or block size: no path is new
    compilingLive = live.has_value();
    const auto songSends = getSendsValue (song); // the song's sends, read once for every channel's (getChannels())

    // The devices' store, read once for every container's chains (updateChainAudibility()), and each container's chains as
    // this plan finds them.
    heldStore = song.getValues()->deviceStore.get();

    containerChains.clear();
    const auto songTracks = getTracksValue (song); // the song's tracks, read once (a copy, which shares what it holds)
    const auto channels = getChannels (songTracks, songSends);
    std::map<std::int64_t, int> places; // each channel's strip, by its ID

    // The pads on mixer channels of their own, by their samplers, which play each into an output of its own.
    separatedPads.clear();
    partLatencies.clear();
    usedPartOutputs.clear();

    for (const auto& channel : channels)
        if (channel.pad >= 0 && channel.padSource != 0 && ! channel.refuses (channel.padSource))
            separatedPads[channel.padDevice].insert (channel.pad);

    // The song's modulators and macros, read once for every channel's (addModulation()).
    const auto songModulation = getModulationValue (song);

    // The strips in order of depth (engine::Plan::strips), each depth in the channels' order. Each adds up what it takes in
    // in the channels' order, whatever their places, so that its sum is the same to the last bit however the strips are
    // placed.
    auto deepest = 0;

    for (const auto& channel : channels)
        deepest = std::max (deepest, channel.depth);

    for (auto depth = 0; depth <= deepest; ++depth)
        for (const auto& channel : channels)
        {
            if (channel.depth != depth)
                continue;

            engine::Plan::Strip strip;
            strip.id = channel.id;
            strip.state = getStrip (strip.id);

            // A bus adds up its tracks; a return what is sent to it.
            std::vector<engine::Plan::Input> inputs;
            const auto isReturn = channel.value.isReturn();

            for (const auto& other : channels)
            {
                if (! places.contains (other.id) || channel.refuses (other.id))
                    continue;

                if (! isReturn)
                {
                    if (other.output == channel.id)
                        inputs.push_back ({ places[other.id], nullptr });

                    continue;
                }

                for (const auto& send : other.sends)
                {
                    if ((std::int64_t) send.to.getRaw() == channel.id)
                    {
                        // After the fader, the track's sound before its mute: the send's cut says whether it sends
                        // (updateAudibility()), so that a track soloed out still sends to a return that is soloed. Its level
                        // follows its automation and its track's modulators (addModulation(), as the track was compiled).
                        const auto beforeFader = send.preFader;
                        const auto sendID = (std::int64_t) send.id.getRaw();
                        const auto modulation = sendModulation.find (sendID);
                        inputs.push_back ({ places[other.id], nullptr, beforeFader, getSendLevel (send), nullptr, ! beforeFader,
                                            findCurve ((std::uint64_t) sendID, schema::sendLevelParameter),
                                            modulation != sendModulation.end() ? modulation->second : std::vector<engine::Plan::Route>() });
                        plan->strips[(size_t) places[other.id]].feedsBeforeFader |= beforeFader;
                        plan->strips[(size_t) places[other.id]].feedsBeforeMute |= ! beforeFader;
                    }
                }
            }

            // A pad track adds up its sampler's pad, as the sampler plays it into an output of its own (whose track plays while it
            // is muted, as every track does), so that the pad follows its own track's mute.
            if (channel.pad >= 0 && places.contains (channel.padSource) && ! channel.refuses (channel.padSource))
                if (const auto output = partOutputs.find ({ channel.padDevice, channel.pad });
                    output != partOutputs.end() && usedPartOutputs.contains (output->first))
                    inputs.push_back ({ places[channel.padSource], nullptr, false, nullptr, output->second });

            // A bus or a return adds them up before its devices; a track others play into (Schema.h: trackOutput), after its own
            // sound (its instrument's or its instrument container's, its clips', what it hears live) and before its effects, its
            // own sound held back to meet the latest of them (Plan::Strip::inputsAt, ownSoundDelay: keyed by the strip's ID and
            // ownSound, which no other path has, and never a path that comes or goes, as a device's own sound held back isn't).
            const auto addsAfterOwnSound =
                channel.value.holdsClips()
                && std::any_of (inputs.begin(), inputs.end(), [] (const engine::Plan::Input& input) { return input.part == nullptr; });
            std::function<void()> ownSoundDone;

            if (addsAfterOwnSound)
            {
                ownSoundDone = [this, &plan, &strip, &inputs]
                {
                    const auto ownLatency = strip.latency;
                    strip.inputsAt = (int) strip.devices.size();
                    addInputs (*plan, strip, std::move (inputs));
                    strip.ownSoundDelay = getDelay ({ strip.id, ownSound }, strip.latency - ownLatency, std::nullopt, {}, false);
                };
            }
            else
            {
                addInputs (*plan, strip, std::move (inputs));
            }

            // A frozen track plays its frozen file, through the devices after its freeze point; any other its clips.
            auto frozen = false;

            if (channel.value.holdsClips())
            {
                frozen = addFrozenFile (strip, channel.value);

                if (! frozen)
                {
                    strip.notes = getNotes (channel.value);
                    addAudio (strip, channel.value, clipTempo);
                }
            }

            const auto* only = of.has_value() && channel.id == of->channel && of->devices.has_value() ? &*of->devices : nullptr;
            const auto deviceIDs = addDevices (*plan, places, channel, strip, channel.value, frozen, only, ownSoundDone);

            if (live.has_value() && ! strip.hasInstrument && channel.value.holdsClips())
                strip.inputChannels = getHeardInput (channel.value);

            strip.holdsClips = channel.value.holdsClips();
            strip.armed = armed.contains (channel.value.id);
            addFaderAutomation (strip, channel.value, false);
            addModulation (strip, songModulation, channel.value, deviceIDs);
            tellWhatMoves (strip);
            setChannelFrom (songTracks, channel.value);
            places[channel.id] = (int) plan->strips.size();
            plan->strips.push_back (std::move (strip));
        }

    // A file this plan found changed after it kept the audio of a track that plays it, or made it from what it trusted of
    // the file (a later track's clips changed, and asked about it again): that track's audio made again, so that every
    // track plays the file as it is now. One whose audio isn't kept whole (a render not made yet) made again in any case.
    if (filesChangedForPlan)
        for (const auto& [id, track] : std::exchange (trustedForPlan, {}))
            if (const auto kept = audio.find (id); kept == audio.end() || ! kept->second.whole || ! isOnDiskAsKept (kept->second))
                addAudio (plan->strips[(size_t) places[id]], track, clipTempo);

    // The song's sends as this plan read them (getChannels()), which sendsChanged() brings up to date until the next plan, for
    // what decides which send sends.
    heldSends = songSends;
    holdTracks(); // and the tracks and their switches as their areas told them (heldTracks)
    updateAudibility();

    // The master adds up what goes to it: the tracks and buses in no bus, and the returns; or what a render plays of the
    // song alone, as it is.
    engine::Plan::Strip master;
    master.state = getStrip (0);
    std::vector<engine::Plan::Input> inputs;

    if (! of.has_value())
    {
        for (const auto& channel : channels)
            if (channel.output == 0 && places.contains (channel.id))
                inputs.push_back ({ places[channel.id], nullptr });
    }
    else if (places.contains (of->channel))
    {
        inputs.push_back ({ places[of->channel], nullptr, of->beforeFader });
        plan->strips[(size_t) places[of->channel]].feedsBeforeFader |= of->beforeFader;
    }

    addInputs (*plan, master, std::move (inputs));

    if (! of.has_value())
    {
        const auto& masterValue = songTracks.master;
        const auto masterDeviceIDs = addDevices (*plan, places, {}, master, masterValue);
        addFaderAutomation (master, masterValue, true);
        addModulation (master, songModulation, masterValue, masterDeviceIDs);
        tellWhatMoves (master);
        setChannelFrom (songTracks, masterValue);
    }

    plan->strips.push_back (std::move (master));

    // A version's bounce compared with the song, while it plays live.
    if (live.has_value() && comparison.has_value())
        addComparison (*plan, sampleRate);

    // What the song doesn't hold any more goes with the last plan that plays it (a plug-in told that nothing of it moves
    // now, as it lives on in its track's freeze, or in the undo history).
    std::set<std::int64_t> tracks;

    for (const auto& strip : plan->strips)
        tracks.insert (strip.id);

    for (const auto& [id, node] : devices)
        if (auto* processor = dynamic_cast<SandboxedProcessor*> (&node->getRunner().getProcessor());
            processor != nullptr && ! used.contains (id))
            processor->getInstance().setMovedByEngine (std::span<const int>());

    std::erase_if (devices, [this] (const auto& device) { return used.count (device.first) == 0; });
    std::erase_if (deviceFrom, [this] (const auto& device) { return ! devices.contains (device.first); });
    std::erase_if (modulators, [this] (const auto& modulator) { return usedModulators.count (modulator.first) == 0; });
    std::erase_if (files, [this] (const auto& file) { return usedFiles.count (file.first) == 0; });
    std::erase_if (fileKeys,
                   [this] (const auto& file) { return ! usedFiles.contains (file.second) && ! usedSources.contains (file.first); });
    std::erase_if (regions, [this] (const auto& region) { return usedRegions.count (region.first) == 0; });
    std::erase_if (notes, [this] (const auto& track) { return usedNotes.count (track.first) == 0; });
    std::erase_if (audio, [this] (const auto& track) { return usedNotes.count (track.first) == 0; });
    std::erase_if (strips, [&tracks] (const auto& strip) { return tracks.count (strip.first) == 0; });
    // A path gone (a track deleted or moved to another bus, a send taken away or switched before or after its fader): its
    // delay marked as going with this plan, which the engine fades it out alone across, nothing else changing (a path that
    // comes fades in itself); with the plans' departures, numbered (engine::Plan::departures). (A render's path with no
    // delay has none, and a render's plans don't fade.)
    auto departs = false;

    for (const auto& [key, delay] : delays)
    {
        if (usedDelays.count (key) != 0 || delay == nullptr)
            continue;

        // A device's own sound held back for its sidechain never leaves: its strip plays on without it. Where it waited
        // (its sidechain taken away, its key's track or the device deleted), the sound comes that much earlier from this
        // plan on, which the plans' alignment moves on for, whether or not another path's delay changed with it (a song of
        // the two tracks alone: the master's latency fell as much as the strip's, and no other path moved).
        if (key.second == ownSound)
        {
            realigned = realigned || delay->getLength() > 0;
            continue;
        }

        delay->setDeparture (departures + 1);
        departs = true;

        // What it went into holds what it added as it faded (markWhatReadsLeaving()).
        if (const auto into = pathDestinations.find (key); into != pathDestinations.end())
            leftInto[into->second] = juce::Time::getMillisecondCounter();
    }

    if (departs)
        ++departures;

    plan->departures = departures;
    std::erase_if (delays, [this] (const auto& delay) { return usedDelays.count (delay.first) == 0; });
    std::erase_if (pathLengths, [this] (const auto& path) { return usedDelays.count (path.first) == 0; });
    std::erase_if (pathDestinations, [this] (const auto& path) { return usedDelays.count (path.first) == 0; });

    // Its delay compensation, numbered (engine::Plan::alignment): it moves on when a path that plays on was lined up
    // otherwise in the plan before (the compensation really moved), and the engine fades what goes out across it. Any such
    // path: whether its sound is heard can't be told here for sure (a track unmuted between this and the audio thread
    // taking the plan), and a path from a channel that isn't heard can be through what listens to it (a send before a muted
    // track's fader, a soloed return, a sidechain), where its read point's jump would be heard; a 6 ms dip for a change
    // nobody hears is the lesser fault (the review of known bug 167).
    if (std::exchange (realigned, false))
        ++alignment;

    plan->alignment = alignment;

    // A render leaves out what it can't hear; then the rings what is left reads are made, on the strips that write them.
    if (! live.has_value())
        leaveOutWhatIsNotHeard (*plan);

    finishRings (*plan);

    if (live.has_value())
        markWhatReadsLeaving (*plan);

    std::erase_if (sendLevels, [this] (const auto& level) { return usedSends.count (level.first) == 0; });
    std::erase_if (containers, [this] (const auto& container) { return usedContainers.count (container.first) == 0; });
    std::erase_if (chains, [this] (const auto& chain) { return usedChains.count (chain.first) == 0; });
    std::erase_if (itemTracks,
                   [this] (const auto& item)
                   {
                       const auto id = item.first;
                       return ! used.contains (id) && ! usedModulators.contains (id) && ! usedContainers.contains (id)
                              && ! usedChains.contains (id);
                   });
    std::erase_if (partOutputs, [this] (const auto& output) { return ! usedPartOutputs.contains (output.first); });
    return plan;
}

std::shared_ptr<engine::StripState> SongPlayer::getStrip (std::int64_t id)
{
    auto& strip = strips[id];

    if (strip == nullptr)
    {
        strip = std::make_shared<engine::StripState>();
        strip->prepare (preparedRate, preparedBlockSize);
    }

    return strip;
}

std::shared_ptr<engine::DeviceNode> SongPlayer::getDevice (const DeviceValue& deviceState)
{
    // A plug-in: its instance in its helper (model/plugins/internal/PluginInstances.h), which a render holds while it
    // plays a block, the engine skipping it then (SandboxedProcessor.h).
    if (deviceState.isPlugin())
        return getPluginDevice (deviceState);

    // Phazite's own devices.
    const auto* info = findOwnDevice (std::string_view (deviceState.type.toRawUTF8()));

    if (info == nullptr)
        return nullptr;

    // Its node found by its ID, as a plug-in's is (getPluginDevice()): the same node in each plan, on the same track. A
    // device moves only within its track (moveDevices()). One moved to another track keeping its ID would play there in the
    // new plan while a worker may still play the track it left ahead under the plan before (render-ahead,
    // engine/core/Engine.h): two threads in one node at once. It would need a node of its own on its new track.
    const auto id = getDeviceKey (deviceState);
    auto& node = devices[id];
    used.insert (id);

    // One whose node was set from what the song holds of it now plays on as it is: reading every device's values again for
    // each plan was most of a big song's compile (known bug 145). Its sounds loaded again where a file they name was found
    // written again in its place (soundFileChanged()), which read it as it is now.
    const auto fileWritten = compiling.filesWritten.contains (id);

    if (const auto from = deviceFrom.find (id);
        node != nullptr && &node->getDeviceInfo() == info && from != deviceFrom.end() && from->second == deviceState)
    {
        if (fileWritten)
            loadSounds (*node, deviceState);

        return node;
    }

    const auto values = readValues (*info, deviceState);
    ++devicesRead;

    // Made anew for another kind of device, and for values set by hand that make its sound come later or sooner (the
    // compressor looks ahead only while it ducks): its runner takes the latency as it is prepared, as a plug-in's does.
    if (node == nullptr || &node->getDeviceInfo() != info || changesLatency (*node, values))
    {
        auto processor = createOwnDevice (info->typeID);
        processor->takeValuesBeforePrepare (values);
        node = std::make_shared<engine::DeviceNode> (*info, std::move (processor));
        node->getRunner().prepare (preparedRate, preparedBlockSize);
        loadSounds (*node, deviceState);
    }
    else if (fileWritten || compiling.sounds.contains (id) || (compiling.soundsSet.contains (id) && ! compiling.soundsTaken.contains (id)))
    {
        // Its sounds changed since the plan before: as the song holds them now. Not a sound set by hand that its session loaded
        // at once (takeValue()): read again, every pad's or oscillator's, a sound file's comes back as a new sound, and every hit
        // of it still ringing fades out. Sounds that came whole (an undo, a song applied), and a player's without a session (a
        // render's), are loaded here.
        loadSounds (*node, deviceState);
    }

    // Those set by hand, the others at their defaults; and what they were set from.
    for (size_t i = 0; i < values.size(); ++i)
        node->setValue ((int) i, values[i]);

    node->setOn (! deviceState.off);
    deviceFrom[id] = deviceState;
    return node;
}

std::vector<float> SongPlayer::readValues (const devices::DeviceInfo& info, const DeviceValue& deviceState)
{
    // Each by its index, a look in the device's values' map (DevicesValue.h: getParameterValue()), the parameter's default for
    // one it holds none of.
    std::vector<float> values;
    values.reserve (info.parameters.size());

    for (size_t i = 0; i < info.parameters.size(); ++i)
    {
        const auto* held = deviceState.values.find ((std::uint32_t) i);
        values.push_back (held != nullptr ? *held : info.parameters[i].defaultValue);
    }

    return values;
}

std::shared_ptr<engine::DeviceNode> SongPlayer::getPluginDevice (const DeviceValue& deviceState)
{
    // One that is loaded (not one missing on this computer), in its helper, kept by its ID while the song's instances keep
    // the same instance: through its channel, with its mix as the engine's.
    const auto sandboxed = plugins != nullptr ? plugins->find (deviceState.id) : nullptr;
    const auto id = getDeviceKey (deviceState);

    if (sandboxed == nullptr)
    {
        // One still loading as its project opened: silence in its place (an effect that can't play is silent, never dry),
        // until it has, then its sound fades in (model/plugins/internal/SandboxedProcessor.h: LoadingPlugin).
        if (plugins == nullptr || ! plugins->isLoading (deviceState.id))
            return nullptr;

        auto& loading = devices[id];

        if (loading == nullptr || dynamic_cast<const LoadingPlugin*> (&loading->getRunner().getProcessor()) == nullptr)
        {
            auto processor = std::make_unique<LoadingPlugin> (deviceState.plugin.instrument);
            const auto& info = processor->getInfo();
            loading = std::make_shared<engine::DeviceNode> (info, std::move (processor));
            loading->getRunner().prepare (preparedRate, preparedBlockSize);
        }

        loading->setOn (! deviceState.off);
        used.insert (id);
        return loading;
    }

    auto& node = devices[id];
    const auto* playing = node != nullptr ? dynamic_cast<const SandboxedProcessor*> (&node->getRunner().getProcessor()) : nullptr;

    // Made anew for another instance, and for a latency the plug-in changed (its look-ahead set longer in its own window): its
    // runner takes it as it is prepared, for its strip's and its mix's delays. A render's prepares the plug-in for the
    // render's rate, apart from the live one (SandboxedProcessor.h).
    if (playing == nullptr || &playing->getInstance() != sandboxed.get() || playing->isForRender() == compilingLive
        || playing->getLatencySamples() != node->getRunner().getLatencySamples())
    {
        auto processor = std::make_unique<SandboxedProcessor> (sandboxed, ! compilingLive);
        const auto* made = processor.get();
        node = std::make_shared<engine::DeviceNode> (made->getInfo(), std::move (processor));
        node->getRunner().prepare (preparedRate, preparedBlockSize);

        // Its parameters' values set by hand, which its modulation moves from (takeValueSetByHand() keeps them).
        for (int i = 0; i < (int) sandboxed->getParameterInfos().size(); ++i)
            node->setValue (i, sandboxed->getParameterValue (i));
    }

    if (const auto mix = devices::findParameter (node->getDeviceInfo(), devices::mixParameterID); mix >= 0)
        node->setValue (mix, deviceState.mix);

    node->setOn (! deviceState.off);
    used.insert (id);
    return node;
}

std::vector<std::int64_t> SongPlayer::addDevices (engine::Plan& plan, const std::map<std::int64_t, int>& places, const ChannelInfo& channel,
                                                  engine::Plan::Strip& strip, const TrackValue& channelState, bool skipFrozen,
                                                  const std::set<std::int64_t>* only, const std::function<void()>& ownSoundDone)
{
    std::vector<std::int64_t> ids;

    // Where the strip's own sound is whole, once: before the first of its devices that isn't its instrument (or its instrument
    // container), of those it plays, or after them all.
    auto ownSoundPending = ownSoundDone != nullptr;
    auto atTop = true;
    const auto ownSoundBefore = [&] (bool isInstrument)
    {
        if (ownSoundPending && atTop && (! strip.devices.empty() || ! isInstrument))
        {
            ownSoundPending = false;
            ownSoundDone();
        }
    };

    // While Low Latency is on, a device that looks ahead lets the sound through as it comes (PlaybackHost.h).
    const auto lowLatencyLimit = toWhole<int> (lowLatencyLimitSeconds * preparedRate);

    // A frozen track's devices before its freeze point are in its frozen file.
    const auto isFrozen = [this, skipFrozen] (const DeviceValue& state) { return skipFrozen && isFrozenDevice (song, state.id); };

    // The song's devices as its area holds them now (a copy, which shares what it holds: what the compile reads stays while it
    // reads it, whatever opens meanwhile).
    const auto all = getDevicesValue (song);

    const auto add = [&] (const DeviceValue& deviceState)
    {
        if (isFrozen (deviceState))
            return;

        auto node = getDevice (deviceState);

        if (node == nullptr)
            return;

        const auto latency = node->isOn() ? node->getRunner().getLatencySamples() : 0;

        if (lowLatency && latency > lowLatencyLimit)
            return;

        ownSoundBefore (node->getDeviceInfo().kind == devices::DeviceKind::instrument);

        if (strip.devices.empty() && node->getDeviceInfo().kind == devices::DeviceKind::instrument)
            strip.hasInstrument = true;

        engine::Plan::Device device { std::move (node) };
        const auto id = deviceState.id.getRaw();

        // What tells an instrument from the one before in its place, from plan to plan: its device, and a plug-in's instance
        // with the times it was loaded again after a crash (one still loading, silent meanwhile, is another).
        if (device.node->getDeviceInfo().kind == devices::DeviceKind::instrument)
        {
            strip.instrument = mixInto (strip.instrument, (std::uint64_t) id);

            if (const auto* sandboxed = dynamic_cast<const SandboxedProcessor*> (&device.node->getRunner().getProcessor()))
            {
                strip.instrument = mixInto (strip.instrument, (std::uint64_t) reinterpret_cast<std::uintptr_t> (&sandboxed->getInstance()));
                strip.instrument =
                    mixInto (strip.instrument, (std::uint64_t) (plugins != nullptr ? plugins->getGeneration (deviceState.id) : 0));
            }
        }

        // What its sidechain listens to, lined up with its sound. One that comes later than the device's own sound (a kick
        // through a linear-phase EQ keying a compressor on a bass) holds back what comes into the device by as much, so that
        // the duck meets its kick: the strip's sound waits for the key, and comes out as much later (its latency counts the
        // wait, which what is after it follows). The key's delay then needs none. The delay of its own is keyed by the
        // device's ID and ownSound (-1), which no other path has: a sidechain's is keyed by the device's ID and the track's (an ID,
        // never negative), a chain's and an input's by a chain's or a strip's ID, which no device has (the song gives each
        // item an ID of its own: Song::makeID()). Live, a device with a sidechain keeps one, as every path keeps a ring
        // (getDelay()), so that a wait that comes has its past. It is the strip's own sound, which goes on with or without it:
        // never a path that comes (it doesn't fade in as its sidechain is chosen) or leaves (compile() marks it with no
        // departure: with the sidechain taken away, the next plan plays the sound as it comes, across the realigning dip
        // where it had waited). An instrument's sound isn't held back (it takes notes): its
        // sidechain is lined up where it can be, a later track not heard earlier; nor is one that is off, which doesn't play
        // and so isn't waited for, as its latency isn't.
        if (const auto source = (std::int64_t) deviceState.sidechain.getRaw();
            source != 0 && places.contains (source) && ! channel.refuses (source))
        {
            auto& heard = plan.strips[(size_t) places.at (source)];
            heard.feedsSidechain = true;
            device.sidechain = places.at (source);

            if (device.node->getDeviceInfo().kind != devices::DeviceKind::instrument)
            {
                const auto wait = device.node->isOn() ? std::max (0, heard.latency - strip.latency) : 0;
                device.inputDelay = getDelay ({ (std::int64_t) id, ownSound }, wait, std::nullopt, {}, false);
                strip.latency += wait;
            }

            device.sidechainDelay = getDelay ({ (std::int64_t) id, source }, strip.latency - heard.latency,
                                              TapKey { source, engine::Plan::Strip::TapPoint::beforeMute });
        }

        // Its parameters' automation, as late as its sound comes (after a wait for its sidechain too): the song's curves of
        // the device (a plug-in can have thousands of parameters, few automated).
        device.latency = strip.latency;

        for (auto curve = curves.lower_bound ({ id, juce::String() }); curve != curves.end() && curve->first.first == id; ++curve)
            if (const auto index = findParameter (*device.node, curve->first.second); index >= 0)
                device.automation.push_back ({ index, curve->second });

        // Its pads on mixer channels of their own, each played into an output of its own, as late as the device's sound comes.
        if (const auto pads = separatedPads.find ((std::int64_t) id); pads != separatedPads.end())
        {
            for (const auto pad : pads->second)
            {
                const std::pair key ((std::int64_t) id, pad);
                auto& output = partOutputs[key];

                if (output == nullptr || output->getMaximumBlockSize() != preparedBlockSize)
                    output = std::make_shared<engine::PartOutput> (pad, preparedBlockSize);

                usedPartOutputs.insert (key);
                partLatencies[output.get()] = strip.latency + latency;
                device.partOutputs.push_back (output);
                device.parts.push_back (output->describe());
            }
        }

        strip.latency += latency;
        strip.devices.push_back (std::move (device));
        ids.push_back ((std::int64_t) id);
        itemTracks[(std::int64_t) id] = strip.id;
    };

    forEachOnChannel (all, channelState,
                      [&] (const DeviceValue& deviceState)
                      {
                          // A render of some of them (a freeze's): the others left out.
                          if (only != nullptr && ! only->contains (getDeviceKey (deviceState)))
                              return;

                          if (isDeviceForm (deviceState))
                          {
                              add (deviceState);
                          }
                          else if (deviceState.form == DeviceValue::Form::container && ! deviceState.off && ! isFrozen (deviceState))
                          {
                              ownSoundBefore (deviceState.instrument);
                              atTop = false;
                              addContainer (strip, deviceState, all, add);
                              atTop = true;
                          }
                      });

    if (ownSoundPending)
        ownSoundDone();

    return ids;
}

void SongPlayer::addContainer (engine::Plan::Strip& strip, const DeviceValue& containerState, const SongDevices& all,
                               const std::function<void (const DeviceValue&)>& add)
{
    // Its chains side by side, each its devices from the sound as it comes in, as late as it comes there, lined up with the
    // latest; then its mix of what they put out with what came in, delayed as much. An instrument container is its strip's
    // instrument.
    engine::Plan::Container container;
    container.first = (int) strip.devices.size();
    container.instrument = containerState.instrument;

    switch (containerState.split)
    {
        case ContainerSplit::bands:
            container.split = engine::Split::bands;
            break;
        case ContainerSplit::midSide:
            container.split = engine::Split::midSide;
            break;
        case ContainerSplit::leftRight:
            container.split = engine::Split::leftRight;
            break;
        case ContainerSplit::layers:
            container.split = engine::Split::layers;
            break;
    }

    const auto latencyBefore = strip.latency;
    auto latest = 0;

    if (container.instrument && container.first == 0)
        strip.hasInstrument = true;

    std::vector<DeviceValue> chainValues;
    forEachInside (all, containerState, [&chainValues] (const DeviceValue& each) { chainValues.push_back (each); });

    for (const auto& chainState : chainValues)
    {
        if ((int) container.chains.size() == engine::maximumChains)
            break;

        engine::Plan::Container::Chain chain;
        chain.id = getDeviceKey (chainState);
        chain.first = (int) strip.devices.size();
        strip.latency = latencyBefore;

        forEachInside (all, chainState,
                       [&add] (const DeviceValue& inside)
                       {
                           if (isDeviceForm (inside))
                               add (inside);
                       });

        chain.count = (int) strip.devices.size() - chain.first;
        chain.latency = strip.latency;
        latest = std::max (latest, strip.latency - latencyBefore);
        chain.state = getChain (chainState, all);
        itemTracks[chain.id] = strip.id;
        chain.volume = findCurve ((std::uint64_t) chain.id, schema::chainVolumeParameter);
        chain.pan = findCurve ((std::uint64_t) chain.id, schema::chainPanParameter);
        chain.crossover = findCurve ((std::uint64_t) chain.id, schema::crossoverParameter);
        container.chains.push_back (std::move (chain));
    }

    for (auto& chain : container.chains)
    {
        chain.delay = getDelay ({ chain.id, 0 }, latencyBefore + latest - chain.latency);
        pathDestinations[{ chain.id, 0 }] = strip.id;
    }

    strip.latency = latencyBefore + latest;
    container.count = (int) strip.devices.size() - container.first;

    const auto id = getDeviceKey (containerState);
    auto& kept = containers[id];

    if (kept == nullptr || kept->getLatency() != latest)
        kept = std::make_shared<engine::ContainerState> (preparedBlockSize, latest);

    kept->setMix (containerState.mix);
    container.state = kept;
    usedContainers.insert (id);
    itemTracks[id] = strip.id;

    // Its chains, each by its ID, which what is heard is worked out over.
    auto& listed = containerChains[id];
    listed.clear();

    for (const auto& chainState : chainValues)
        listed.push_back (getDeviceKey (chainState));

    updateChainAudibility (id);
    strip.containers.push_back (std::move (container));
}

std::shared_ptr<engine::ChainState> SongPlayer::getChain (const DeviceValue& chainState, const SongDevices& all)
{
    const auto id = getDeviceKey (chainState);
    auto& chain = chains[id];

    if (chain == nullptr)
    {
        chain = std::make_shared<engine::ChainState>();
        chain->prepare (preparedRate, preparedBlockSize);
    }

    setChainValues (*chain, chainState, all);
    usedChains.insert (id);
    return chain;
}

void SongPlayer::setChainValues (engine::ChainState& chain, const DeviceValue& value, const SongDevices& all)
{
    // As the song's values told it (takeDevice()): its fader's volume and pan; its crossover, the default for its place among
    // its container's chains (as the song's devices handed whole say it) where it has none of its own; and the notes it plays.
    auto& fader = chain.getFader();
    fader.setVolume (std::max (value.volume, engine::Channel::silenceDb));
    fader.setPan (value.pan);

    auto index = 0, count = 1;

    if (const auto* siblings = all.findList (getDeviceListPlace (value.place, value.form)))
    {
        count = (int) siblings->size();

        for (size_t i = 0; i < siblings->size(); ++i)
            if ((*siblings)[i] == value.id)
                index = (int) i;
    }

    chain.setCrossover (value.crossover.value_or (getDefaultCrossover (index, count)));
    chain.setNotes (value.keys.low, value.keys.high, value.velocities.low, value.velocities.high);
}

void SongPlayer::updateChainAudibility (std::int64_t container)
{
    // A chain is heard unless it is muted, or another of its container's chains is soloed and it isn't: each read from the
    // store the player holds (heldStore), by the chain's ID.
    const auto listed = containerChains.find (container);

    if (listed == containerChains.end())
        return;

    const auto isSoloed = [this] (std::int64_t chain) { return isChainSoloedIn (heldStore, DeviceID::fromRaw ((std::uint64_t) chain)); };
    const auto anySoloed = std::any_of (listed->second.begin(), listed->second.end(), isSoloed);

    for (const auto chain : listed->second)
        if (const auto found = chains.find (chain); found != chains.end())
            found->second->getFader().setAudible (! isChainMutedIn (heldStore, DeviceID::fromRaw ((std::uint64_t) chain))
                                                  && (! anySoloed || isSoloed (chain)));
}

engine::ChainState* SongPlayer::findChain (std::int64_t id) const
{
    const auto found = chains.find (id);
    return found != chains.end() ? found->second.get() : nullptr;
}

std::vector<SongPlayer::ChannelInfo> SongPlayer::getChannels (const SongTracks& songTracks, const SongSends& songSends) const
{
    // Each track's, bus's and return's: where it goes (the channel it plays into, a track or the bus it is in, or the master:
    // TracksValue.h, findOutput()), and what it takes in.
    std::vector<ChannelInfo> infos;
    const auto& all = getDevicesValue (song);

    for (const auto id : getTrackOrder (song).order)
    {
        const auto* value = songTracks.tracks.find (id.getRaw());

        if (value == nullptr || (value->isFolder() && ! value->fader.isValid()))
            continue; // a plain folder's VCA turns its tracks (setChannelFrom())

        ChannelInfo info;
        info.value = *value;
        info.id = getChannelKey (*value);

        if (const auto* output = songTracks.tracks.find (findOutput (songTracks, *value).getRaw()))
            info.output = getChannelKey (*output);

        if (const auto* list = songSends.tracks.find ((std::uint64_t) info.id))
            for (const auto sendID : *list)
                if (const auto* send = songSends.find (sendID))
                    info.sends.push_back (*send);

        // A pad track plays its drum sampler's pad, after the sampler's track.
        if (value->pad.has_value())
        {
            info.padDevice = (std::int64_t) value->padDevice.getRaw();
            info.pad = *value->pad;
            info.padSource = (std::int64_t) getDeviceChannel (song, DeviceID::fromRaw ((std::uint64_t) info.padDevice)).getRaw();
        }

        infos.push_back (std::move (info));
    }

    for (auto& info : infos)
    {
        const auto isReturn = info.value.isReturn();

        for (const auto& other : infos)
        {
            if (other.output == info.id)
                info.needs.push_back (other.id);

            if (isReturn)
                for (const auto& send : other.sends)
                    if ((std::int64_t) send.to.getRaw() == info.id)
                        info.needs.push_back (other.id);
        }

        // A lambda handed itself, not a std::function that holds it, which would allocate on libstdc++ for its three
        // references.
        const auto addSidechains = [&info, &all] (const auto& self, const DeviceValue& device) -> void
        {
            if (isDeviceForm (device))
            {
                if (const auto source = (std::int64_t) device.sidechain.getRaw(); source != 0)
                    info.needs.push_back (source);
            }
            else
            {
                forEachInside (all, device, [&self] (const DeviceValue& inside) { self (self, inside); });
            }
        };

        forEachOnChannel (all, info.value, [&addSidechains] (const DeviceValue& device) { addSidechains (addSidechains, device); });

        if (info.padSource != 0)
            info.needs.push_back (info.padSource);
    }

    // In an order in which each comes after what it takes in; what would feed itself (a sidechain or a send round a loop)
    // is refused.
    std::vector<ChannelInfo> ordered;
    std::map<std::int64_t, int> marks; // 1 while visiting, 2 once placed
    std::map<std::int64_t, size_t> indices;

    for (size_t i = 0; i < infos.size(); ++i)
        indices[infos[i].id] = i;

    const auto visit = [&] (size_t index, auto& visitNext) -> void
    {
        auto& info = infos[index];
        marks[info.id] = 1;

        for (const auto need : info.needs)
        {
            if (! indices.contains (need))
                continue;

            if (marks[need] == 1)
                info.refused.insert (need);
            else if (marks[need] == 0)
                visitNext (indices[need], visitNext);
        }

        // Its depth, from what it takes in, each placed before it now.
        for (const auto need : info.needs)
            if (indices.contains (need) && ! info.refuses (need))
                info.depth = std::max (info.depth, infos[indices[need]].depth + 1);

        marks[info.id] = 2;
        ordered.push_back (info);
    };

    for (size_t i = 0; i < infos.size(); ++i)
        if (marks[infos[i].id] == 0)
            visit (i, visit);

    return ordered;
}

void SongPlayer::addInputs (engine::Plan& plan, engine::Plan::Strip& strip, std::vector<engine::Plan::Input> inputs)
{
    // How late each comes: a strip's sound after its devices; a device's part as late as the device's sound comes out of it.
    const auto getLatency = [this, &plan] (const engine::Plan::Input& input)
    {
        if (input.part != nullptr)
            if (const auto found = partLatencies.find (input.part.get()); found != partLatencies.end())
                return found->second;

        return plan.strips[(size_t) input.strip].latency;
    };

    // Each lined up with the latest (delay compensation): the strip's own sound comes in as late as that, which a send's
    // automation follows the song as late as.
    for (const auto& input : inputs)
        strip.latency = std::max (strip.latency, getLatency (input));

    for (auto& input : inputs)
    {
        input.latency = strip.latency;
        const auto& from = plan.strips[(size_t) input.strip];
        using Point = engine::Plan::Strip::TapPoint;
        const auto part = input.part != nullptr ? -1 - (from.id * engine::maximumParts + input.part->getPart()) : 0;
        const auto key =
            input.part != nullptr ? std::pair (strip.id, part) : std::pair (strip.id, from.id * 2 + (input.beforeFader ? 1 : 0));
        const auto point = input.part != nullptr ? Point::part
                           : input.beforeFader   ? Point::beforeFader
                           : input.beforeMute    ? Point::beforeMute
                                                 : Point::output;
        input.delay = getDelay (key, strip.latency - getLatency (input), TapKey { from.id, point, part }, input.part);
        pathDestinations[key] = strip.id;
        strip.inputs.push_back (std::move (input));
    }
}

std::shared_ptr<engine::Delay> SongPlayer::getDelay (std::pair<std::int64_t, std::int64_t> key, int length, std::optional<TapKey> tap,
                                                     std::shared_ptr<engine::PartOutput> part, bool comesAndGoes)
{
    // A path the last plan lined up otherwise (a device's latency changed, or one with latency came or went): the plans'
    // alignment moves on (compile()). A new path isn't one: its delay plays nothing until it holds as much of the past as it
    // reaches back, and fades in then. Nor is one that doesn't come and go with what the song routes (a device's own sound held back
    // for its sidechain): it never fades in as a path new to a song that plays does.
    const auto samples = std::max (0, length);

    const auto found = pathLengths.find (key);
    const auto isNew = comesAndGoes && found == pathLengths.end() && ! compilingAfresh;

    if (found != pathLengths.end() && found->second != samples)
        realigned = true;

    pathLengths[key] = samples;
    usedDelays.insert (key);
    auto& kept = delays[key];

    // A render plays the song once, as it is: a path with no delay needs none, and one with a delay a ring as long and no
    // longer (finishRings()), so that what a render keeps is what its delays reach back, however many paths it has.
    if (! compilingLive && samples == 0)
    {
        kept = nullptr;
        return nullptr;
    }

    // Live, every path keeps a ring, delayed or not, and keeps it when its delay goes back to none, so that one that comes
    // to need a delay has its past (known bug 167: the first latency on a sum silenced every other path for as long): room
    // for a third of a second more than its delay at the device's rate (16,384 samples at 48 kHz), so that a change within
    // that never goes silent; past it, a longer ring that reads the past from this one. The paths from one point of a strip
    // (a track's sends to its returns, a sidechain listening to it) share one, its tap, which it writes once a stretch, as
    // long as the longest of them needs and the stretch it writes; the others' (a container's chains) have their own.
    // Made empty: a render's plan may leave out the path (finishRings() makes the room of those it plays).
    const auto room = compilingLive ? getRingRoom (preparedRate) : 0;
    const auto fade = std::max (1, roundToWhole<int> (engine::Engine::fadeSeconds * preparedRate));

    if (tap.has_value())
    {
        tappedPaths[key] = { *tap, isNew };

        if (part != nullptr)
            tapParts[*tap] = std::move (part);

        auto& ring = taps[*tap];
        const auto needed = samples + preparedBlockSize;

        if (ring == nullptr || ring->getCapacity() < needed)
            ring = std::make_shared<engine::DelayLine> (needed + room, ring, false);

        if (kept == nullptr || ! kept->isTapped() || kept->getLength() != samples || kept->getLine() != ring)
            replace (kept, std::make_shared<engine::Delay> (ring, samples, fade, isNew, true));

        return kept;
    }

    if (kept == nullptr || kept->isTapped() || kept->getLength() != samples)
    {
        auto line = kept != nullptr && ! kept->isTapped() ? kept->getLine() : nullptr;

        if (line == nullptr || line->getCapacity() < samples || (! compilingLive && line->getCapacity() != samples))
            line = std::make_shared<engine::DelayLine> (samples + room, std::move (line), false);

        replace (kept, std::make_shared<engine::Delay> (std::move (line), samples, fade, isNew));
    }

    return kept;
}

void SongPlayer::replace (std::shared_ptr<engine::Delay>& kept, std::shared_ptr<engine::Delay> by) const
{
    // Live, the delay it takes the place of is held for the engine to see how much further back it reads, while that one
    // hasn't played (engine/core/PlanSwitch.h: the hold across a leave); a render's plans don't fade.
    if (compilingLive)
        by->takePlaceOf (std::move (kept));

    kept = std::move (by);
}

void SongPlayer::finishRings (engine::Plan& plan)
{
    // The delays the plan plays (a render's, those of what it doesn't leave out).
    std::set<const engine::Delay*> played;

    const auto forEachDelay = [&plan] (auto&& take)
    {
        for (auto& strip : plan.strips)
        {
            for (auto& input : strip.inputs)
                take (input.delay);

            take (strip.ownSoundDelay);

            for (auto& device : strip.devices)
            {
                take (device.sidechainDelay);
                take (device.inputDelay);
            }

            for (auto& container : strip.containers)
                for (auto& chain : container.chains)
                    take (chain.delay);
        }
    };

    forEachDelay (
        [&played] (const std::shared_ptr<engine::Delay>& delay)
        {
            if (delay != nullptr)
                played.insert (delay.get());
        });

    // Each tap as long as the longest path it plays needs and the stretch its strip writes (a render's no longer: one that
    // was made longer for a path the render left out is made again, holding nothing yet); one nothing the plan plays reads
    // let go of.
    std::map<TapKey, int> needed;

    for (const auto& [key, path] : tappedPaths)
        if (const auto& delay = delays[key]; delay != nullptr && played.contains (delay.get()))
            needed[path.tap] = std::max (needed[path.tap], delay->getLength() + preparedBlockSize);

    std::erase_if (taps, [&needed] (const auto& tap) { return ! needed.contains (tap.first); });

    for (auto& [tap, ring] : taps)
        if (! compilingLive && ring->getCapacity() != needed[tap])
            ring = std::make_shared<engine::DelayLine> (needed[tap], ring, false);

    // The paths that read a tap made again since their delays were (a longer path from the same point came after them):
    // each a delay of the same length reading the new one.
    std::map<const engine::Delay*, std::shared_ptr<engine::Delay>> repointed;
    const auto fade = std::max (1, roundToWhole<int> (engine::Engine::fadeSeconds * preparedRate));

    for (const auto& [key, path] : tappedPaths)
    {
        auto& delay = delays[key];

        if (delay != nullptr && played.contains (delay.get()) && delay->getLine() != taps.at (path.tap))
        {
            const auto* was = delay.get();
            replace (delay, std::make_shared<engine::Delay> (taps.at (path.tap), delay->getLength(), fade, path.isNew, true));
            repointed[was] = delay;
        }
    }

    forEachDelay (
        [&repointed] (std::shared_ptr<engine::Delay>& delay)
        {
            if (delay != nullptr)
            {
                if (const auto found = repointed.find (delay.get()); found != repointed.end())
                    delay = found->second;

                delay->getLine()->allocate();
            }
        });

    // Each tap on the strip that writes it, its room made.
    std::map<std::int64_t, engine::Plan::Strip*> byID;

    for (auto& strip : plan.strips)
        byID[strip.id] = &strip;

    for (const auto& [tap, ring] : taps)
    {
        const auto strip = byID.find (tap.strip);

        if (strip == byID.end())
        {
            jassertfalse; // a path the plan plays comes from a strip it plays
            continue;
        }

        ring->allocate();
        const auto part = tapParts.find (tap);
        strip->second->taps.push_back ({ ring, tap.point, part != tapParts.end() ? part->second : nullptr });
    }

    // The rings the rings took the place of, and the delays the delays did, let go of once they are done with them.
    for (const auto& [tap, ring] : taps)
        ring->letGoOfTheOld();

    for (const auto& [key, delay] : delays)
    {
        if (delay != nullptr)
        {
            delay->letGoOfThePrevious();

            if (delay->getLine() != nullptr)
                delay->getLine()->letGoOfTheOld();
        }
    }
}

void SongPlayer::markWhatReadsLeaving (engine::Plan& plan)
{
    // The strips a path that left went into (a return a send went to, a bus, a strip a container's chain was in) hold what
    // it added as it faded, and so does what they go into: a path that reads one of them, its delay grown, would play
    // that again after the engine's dip, which it holds the mix silent across for as long (engine/core/PlanSwitch.h:
    // the hold across a leave). The others' growth plays again only what is there now, as any change of the compensation does, under
    // the dip. A second after such a path left, the engine has taken its plan long since: what it went into is no longer
    // counted (whose rings hold a third of a second more than their delays).
    const auto now = juce::Time::getMillisecondCounter();
    std::erase_if (leftInto, [now] (const auto& into) { return now - into.second > 1000; });

    if (leftInto.empty())
        return;

    std::set<std::int64_t> holding;

    for (const auto& [id, when] : leftInto)
        holding.insert (id);

    // In the plan's order, each after what it takes in.
    for (auto& strip : plan.strips)
    {
        for (auto& input : strip.inputs)
        {
            if (holding.contains (plan.strips[(size_t) input.strip].id))
            {
                if (input.delay != nullptr)
                    input.delay->markReadsLeaving();

                holding.insert (strip.id);
            }
        }

        for (auto& device : strip.devices)
        {
            if (device.sidechain >= 0 && device.sidechainDelay != nullptr && holding.contains (plan.strips[(size_t) device.sidechain].id))
                device.sidechainDelay->markReadsLeaving();

            // What a device holds back for its sidechain is its strip's own sound.
            if (device.inputDelay != nullptr && holding.contains (strip.id))
                device.inputDelay->markReadsLeaving();
        }

        // So is what a track others play into holds back for them (a chain of its instrument container that left).
        if (strip.ownSoundDelay != nullptr && holding.contains (strip.id))
            strip.ownSoundDelay->markReadsLeaving();

        if (holding.contains (strip.id))
            for (auto& container : strip.containers)
                for (auto& chain : container.chains)
                    if (chain.delay != nullptr)
                        chain.delay->markReadsLeaving();
    }
}

void SongPlayer::leaveOutWhatIsNotHeard (engine::Plan& plan)
{
    // A render plays the song as it is, once, nothing unmuted meanwhile: what it can't hear is left out, so that it costs
    // nothing (a muted track's instrument plays on live, for when it is heard again). From the master back, in the plan's
    // order reversed (each strip after what it takes in), a strip is heard if one heard takes it in: after its fader while
    // its channel is heard, through a send that sends (a muted track's sends before its fader go on), as a sidechain one
    // listens to, or as the sampler a pad's track adds a part of.
    if (plan.strips.empty())
        return;

    std::vector<bool> heard (plan.strips.size(), false);
    heard.back() = true;

    for (auto i = plan.strips.size(); i-- > 0;)
    {
        if (! heard[i])
            continue;

        const auto& strip = plan.strips[i];

        for (const auto& input : strip.inputs)
        {
            auto& from = *plan.strips[(size_t) input.strip].state;
            const auto sends = input.level != nullptr ? ! input.level->isCut()
                                                      : input.part != nullptr || input.beforeFader || from.getChannel().isAudible();
            if (sends)
                heard[(size_t) input.strip] = true;
        }

        for (const auto& device : strip.devices)
            if (device.sidechain >= 0)
                heard[(size_t) device.sidechain] = true;
    }

    // The others left out, what they fed with them, and what points at a strip by its place moved with it.
    std::vector<int> places (plan.strips.size(), -1);
    std::vector<engine::Plan::Strip> kept;

    for (size_t i = 0; i < plan.strips.size(); ++i)
    {
        if (heard[i])
        {
            places[i] = (int) kept.size();
            kept.push_back (std::move (plan.strips[i]));
        }
    }

    for (auto& strip : kept)
    {
        std::erase_if (strip.inputs, [&places] (const auto& input) { return places[(size_t) input.strip] < 0; });

        for (auto& input : strip.inputs)
            input.strip = places[(size_t) input.strip];

        for (auto& device : strip.devices)
            if (device.sidechain >= 0)
                device.sidechain = places[(size_t) device.sidechain];
    }

    plan.strips = std::move (kept);
}

std::shared_ptr<engine::SendLevel> SongPlayer::getSendLevel (const SendValue& send)
{
    const auto id = (std::int64_t) send.id.getRaw();
    auto& kept = sendLevels[id];

    if (kept == nullptr)
        kept = std::make_shared<engine::SendLevel>();

    kept->setDecibels (send.level);
    usedSends.insert (id);
    return kept;
}

//==============================================================================
std::shared_ptr<engine::ModulatorNode> SongPlayer::getModulator (const ModulatorValue& value)
{
    // A macro, or a modulator of one of the six kinds, kept by its ID. (A song has few: their values are read again for
    // each plan.)
    const auto id = (std::int64_t) value.id.getRaw();
    auto& node = modulators[id];

    if (node == nullptr || node->getKind() != value.kind)
    {
        node = value.kind.has_value() ? std::make_shared<engine::ModulatorNode> (*value.kind) : std::make_shared<engine::ModulatorNode>();
        node->prepare (preparedRate, preparedBlockSize, (std::uint32_t) id);
    }

    setModulatorValues (*node, value);
    usedModulators.insert (id);
    return node;
}

void SongPlayer::setModulatorValues (engine::ModulatorNode& node, const ModulatorValue& value)
{
    if (node.isMacro())
    {
        node.setMacroValue (value.value);
        return;
    }

    // Those set by hand, the others at their defaults (devices/modulation/Modulators.h); its steps; and its switch. (Its
    // value is of the node's kind: one of another kind makes a new node, getModulator().)
    const auto parameters = devices::getModulatorParameters (*node.getKind());
    const auto sameKind = value.kind == node.getKind();

    for (size_t i = 0; i < parameters.size(); ++i)
        node.setParameter ((int) i, sameKind ? value.getParameterValue ((int) i) : parameters[i].defaultValue);

    for (int i = 0; i < devices::Modulator::maxSteps; ++i)
        node.setStep (i, (size_t) i < value.steps.size() ? value.steps[(size_t) i] : 0.0f);

    node.setOn (! value.off);
}

void SongPlayer::addModulation (engine::Plan::Strip& strip, const SongModulation& modulation, const TrackValue& channelState,
                                const std::vector<std::int64_t>& deviceIDs)
{
    // Its modulators and macros, in their order, then its containers' macros, and what each moves: its devices' parameters
    // (a container's macros those in it), its fader and its sends' levels (which the strips they go to take, by the sends'
    // IDs: compile()). Each owner's from the song's modulation (ModulationValue.h): the channel's by its track's ID, the
    // master's under 0, a container's by its ID.
    std::vector<const ModulatorValue*> sources;
    std::shared_ptr<std::vector<std::shared_ptr<const engine::Curve>>> macroCurves; // made for its first automated macro

    const auto addSources = [this, &strip, &sources, &modulation, &macroCurves] (const immer::flex_vector<ModulatorID>* list)
    {
        if (list == nullptr)
            return;

        for (const auto& id : *list)
        {
            if (const auto* value = modulation.find (id))
            {
                strip.modulators.push_back (getModulator (*value));
                itemTracks[(std::int64_t) id.getRaw()] = strip.id;
                sources.push_back (value);

                // A macro with its value's automation: the curve of its one parameter, named by its ID (as its handle names
                // it), looked up by the ID first, so that no name is made for a macro without one.
                std::shared_ptr<const engine::Curve> curve;

                if (value->isMacro())
                    if (const auto found = curves.lower_bound ({ id.getRaw(), juce::String() });
                        found != curves.end() && found->first.first == id.getRaw() && found->first.second == juce::String (id.getRaw()))
                        curve = found->second;

                if (curve != nullptr && macroCurves == nullptr)
                    macroCurves = std::make_shared<std::vector<std::shared_ptr<const engine::Curve>>> (strip.modulators.size() - 1);

                if (macroCurves != nullptr)
                    macroCurves->push_back (std::move (curve));
            }
        }
    };

    const auto isMaster = channelState.isMaster();
    const auto channel = isMaster ? TrackID() : channelState.id;
    addSources (modulation.channels.find (isMaster ? 0 : channel.getRaw()));

    forEachOnChannel (getDevicesValue (song), channelState,
                      [&addSources, &modulation] (const DeviceValue& child)
                      {
                          if (child.form == DeviceValue::Form::container)
                              addSources (modulation.containers.find (child.id.getRaw()));
                      });

    strip.modulatorCurves = std::move (macroCurves);

    const auto fader = (std::int64_t) channelState.fader.getRaw();
    std::optional<std::vector<DeviceID>> sends;

    for (size_t source = 0; source < sources.size(); ++source)
    {
        for (const auto& modulates : sources[source]->modulations)
        {
            const auto& target = modulates.parameter;
            const auto amount = modulates.amount;
            const auto device = (std::int64_t) target.device.getRaw();
            modulated.insert ({ target.device.getRaw(), target.parameter });

            if (device == fader)
            {
                if (target.parameter == "volume" || target.parameter == "master volume")
                    strip.volumeModulation.push_back ({ (int) source, amount });
                else if (target.parameter == "pan" || target.parameter == "master pan")
                    strip.panModulation.push_back ({ (int) source, amount });

                continue;
            }

            // A send of this channel's (Mixer.h: its sends, read once; the master has none).
            if (target.parameter == schema::sendLevelParameter)
            {
                if (! sends.has_value())
                    sends = isMaster ? std::vector<DeviceID>() : getSends (song, channel);

                if (std::find (sends->begin(), sends->end(), target.device) != sends->end())
                    sendModulation[device].push_back ({ (int) source, amount });

                continue;
            }

            // A container's chain's volume, pan or crossover.
            if (auto* chain = findPlannedChain (strip, device))
            {
                if (target.parameter == schema::chainVolumeParameter)
                    chain->volumeModulation.push_back ({ (int) source, amount });
                else if (target.parameter == schema::chainPanParameter)
                    chain->panModulation.push_back ({ (int) source, amount });
                else if (target.parameter == schema::crossoverParameter)
                    chain->crossoverModulation.push_back ({ (int) source, amount });

                continue;
            }

            const auto place = std::find (deviceIDs.begin(), deviceIDs.end(), device);

            if (place == deviceIDs.end())
                continue;

            auto& entry = strip.devices[(size_t) (place - deviceIDs.begin())];
            const auto& info = entry.node->getDeviceInfo();
            const auto index = findParameter (*entry.node, target.parameter);

            if (index < 0)
                continue;

            if (entry.modulation == nullptr)
            {
                entry.modulation = std::make_shared<engine::Modulation>();
                entry.modulation->sources.resize (sources.size());
                entry.modulation->isModulated.assign (info.parameters.size(), false);
            }

            entry.modulation->routes.push_back ({ index, (int) source, amount });

            // An automated macro's values, read as late as the sound comes into the device: room for each source's on a
            // block's control points (as many as the engine finds for blocks this long: Engine::prepare()).
            if (const auto* automated = strip.modulatorCurves.get();
                automated != nullptr && (*automated)[source] != nullptr && entry.modulation->late == nullptr)
                entry.modulation->late =
                    std::make_shared<std::vector<float>> (sources.size() * (size_t) (preparedBlockSize / engine::controlPointSpacing + 3));

            if (! entry.modulation->isModulated[(size_t) index])
            {
                entry.modulation->isModulated[(size_t) index] = true;
                entry.modulation->modulated.push_back (index);
            }
        }
    }
}

engine::Plan::Container::Chain* SongPlayer::findPlannedChain (engine::Plan::Strip& strip, std::int64_t id)
{
    for (auto& container : strip.containers)
        for (auto& chain : container.chains)
            if (chain.id == id)
                return &chain;

    return nullptr;
}

void SongPlayer::tellWhatMoves (const engine::Plan::Strip& strip)
{
    for (const auto& device : strip.devices)
    {
        auto* processor = dynamic_cast<SandboxedProcessor*> (&device.node->getRunner().getProcessor());

        if (processor == nullptr)
            continue;

        moved.clear();

        for (const auto& automated : device.automation)
            if (! device.node->isWriting (automated.parameter))
                moved.push_back (automated.parameter);

        if (device.modulation != nullptr)
            for (const auto& route : device.modulation->routes)
                moved.push_back (route.parameter);

        processor->getInstance().setMovedByEngine (moved);
    }
}

int SongPlayer::findParameter (const engine::DeviceNode& node, const juce::String& id)
{
    // A plug-in's by its place, at once; one of Phazite's own devices' by its ID.
    if (auto* processor = dynamic_cast<const SandboxedProcessor*> (&node.getRunner().getProcessor()))
        return processor->findParameter (id);

    return devices::findParameter (node.getDeviceInfo(), id.toStdString());
}

void SongPlayer::takeValueSetByHand (const ParameterRef& parameter, float value)
{
    // Only a plug-in in a helper: Phazite's own devices take theirs from the song (takeValue()).
    auto* node = findDevice ((std::int64_t) parameter.device.getRaw());

    if (node == nullptr || dynamic_cast<const SandboxedProcessor*> (&node->getRunner().getProcessor()) == nullptr)
        return;

    if (const auto index = findParameter (*node, parameter.parameter); index >= 0)
        node->setValue (index, value);
}

void SongPlayer::countMoveByHand (std::int64_t item)
{
    if (const auto track = itemTracks.find (item); track != itemTracks.end())
        if (auto* strip = findStrip (track->second))
            strip->countMoveByHand();
}

engine::ModulatorNode* SongPlayer::findModulator (std::int64_t id) const
{
    const auto found = modulators.find (id);
    return found != modulators.end() ? found->second.get() : nullptr;
}

bool SongPlayer::isMoved (const ParameterRef& parameter) const
{
    return findCurve (parameter) != nullptr || modulated.count ({ parameter.device.getRaw(), parameter.parameter }) > 0;
}

bool SongPlayer::CurveOwner::isSameAs (const CurveOwner& other) const noexcept
{
    return kind == other.kind && form == other.form && type == other.type && instance == other.instance && modulator == other.modulator
           && fader == other.fader && send == other.send;
}

void SongPlayer::readFaderKinds()
{
    // Each track's fader and VCA, and the master's, as findChannelOfFader() finds a channel by one: walked once for a value of
    // the tracks (the song gives no ID twice among them: TracksValue.h).
    const auto& tracks = getTracksValue (song);

    if (fadersRead && tracks.isSameAs (fadersOf))
        return;

    using Fader = CurveOwner::Fader;
    faderKinds.clear();

    for (const auto& [id, track] : tracks.tracks)
    {
        if (track.fader.isValid())
            faderKinds.emplace_back (track.fader.getRaw(), Fader::track);

        if (track.vca.isValid())
            faderKinds.emplace_back (track.vca.getRaw(), Fader::vca);
    }

    if (tracks.master.fader.isValid())
        faderKinds.emplace_back (tracks.master.fader.getRaw(), Fader::master);

    if (tracks.master.vca.isValid())
        faderKinds.emplace_back (tracks.master.vca.getRaw(), Fader::masterVCA);

    std::sort (faderKinds.begin(), faderKinds.end()); // for a binary search by ID (findCurveOwner())
    fadersOf = tracks;
    fadersRead = true;
}

SongPlayer::CurveOwner SongPlayer::findCurveOwner (const ParameterRef& parameter) const
{
    // A look in the devices' area and in modulation's by the ID (getControlTravel() looks the same up, a modulator first, and
    // the song's IDs are each one item's); else in the sends' area and among the faders.
    CurveOwner owner;
    const auto* values = song.getValues();

    if (const auto* device = values->devices.get().find (parameter.device))
    {
        owner.kind = CurveOwner::Kind::device;
        owner.form = device->form;
        owner.type = device->type;

        if (device->isPlugin())
            owner.instance = getPluginSerial (song, parameter.device);

        return owner;
    }

    if (const auto* modulator = values->modulation.get().find (ModulatorID::fromRaw (parameter.device.getRaw())))
    {
        owner.kind = CurveOwner::Kind::modulator;
        owner.modulator = modulator->kind;
        return owner;
    }

    owner.send = values->sends.get().find (parameter.device) != nullptr;

    const auto id = parameter.device.getRaw();

    if (const auto found = std::lower_bound (faderKinds.begin(), faderKinds.end(), id,
                                             [] (const auto& entry, std::uint64_t key) { return entry.first < key; });
        found != faderKinds.end() && found->first == id)
        owner.fader = found->second;

    return owner;
}

void SongPlayer::readCurves()
{
    // Each parameter's curve kept from the plan before while the song holds the same points for it, along the same travel
    // (known bug 124: every plan read all the song's automation again); the others read from the song's curves as values, in
    // place (Automation.h: getCurvesValue(), which holds one curve for a parameter).
    using Points = std::vector<engine::CurvePoint>;

    const auto toPoints = [] (const CurveValue& curve)
    {
        Points points;
        points.reserve (curve.points.size());

        for (const auto& point : curve.points)
            points.push_back ({ point.beat.inBeats(), point.position, point.curve });

        return points;
    };

    const auto sameTravel = [] (const std::optional<devices::Travel>& a, const std::optional<devices::Travel>& b)
    {
        return a.has_value() == b.has_value()
               && (! a.has_value()
                   || (juce::exactlyEqual (a->minimum, b->minimum) && juce::exactlyEqual (a->maximum, b->maximum)
                       && juce::exactlyEqual (a->skew, b->skew) && juce::exactlyEqual (a->step, b->step)
                       && a->logarithmic == b->logarithmic));
    };

    const auto& songCurves = getCurvesValue (song); // nothing sets it while the plan is compiled
    auto before = std::exchange (curves, {});
    auto fromBefore = std::exchange (curvesFrom, {});
    faders.clear();
    readFaderKinds();

    for (const auto& parameter : songCurves.order)
    {
        const CurveKey key { parameter.device.getRaw(), parameter.parameter };
        const auto* held = songCurves.find (parameter);

        CurveFrom from;
        from.points = held != nullptr ? *held : CurveValue();
        from.owner = findCurveOwner (parameter);

        const auto keptFrom = fromBefore.find (key);
        const auto samePoints = keptFrom != fromBefore.end() && keptFrom->second.points.isSameAs (from.points);

        // Its points are positions along its parameter's control's travel, which the engine turns into the parameter's
        // units (engine/automation/Curve.h). One of a parameter the song hasn't (one its device doesn't have) plays from 0 to
        // 1 until it has. Worked out again only where what decides it differs.
        if (keptFrom != fromBefore.end() && keptFrom->second.owner.isSameAs (from.owner))
            from.travel = keptFrom->second.travel;
        else
        {
            from.travel = getControlTravel (song, parameter);
            ++travelsWorkedOut;
        }

        if (samePoints && sameTravel (keptFrom->second.travel, from.travel))
        {
            if (const auto kept = before.find (key); kept != before.end())
                curves[key] = kept->second;

            curvesFrom[key] = std::move (from);
            continue;
        }

        ++curvesRead;

        if (auto points = toPoints (from.points); ! points.empty())
            curves[key] = std::make_shared<const engine::Curve> (std::move (points), from.travel.value_or (devices::Travel()));

        curvesFrom[key] = std::move (from);
    }
}

std::shared_ptr<const engine::Curve> SongPlayer::findCurve (std::uint64_t device, const juce::String& parameter) const
{
    const auto found = curves.find ({ device, parameter });
    return found != curves.end() ? found->second : nullptr;
}

void SongPlayer::addFaderAutomation (engine::Plan::Strip& strip, const TrackValue& channelState, bool isMaster)
{
    // The fader's volume and pan, by its parameters' IDs (the master's are its own).
    const auto fader = channelState.fader.getRaw();
    faders[fader] = strip.id;
    strip.volume = findCurve (fader, isMaster ? "master volume" : "volume"); // not user text: the parameters' saved IDs
    strip.pan = findCurve (fader, isMaster ? "master pan" : "pan");          // not user text: the parameters' saved IDs
}

void SongPlayer::loadSounds (engine::DeviceNode& node, const DeviceValue& deviceState)
{
    // What a drum sampler's pads, a synth's oscillators, a sampler and a reverb's Impulse space play: the song's SOUNDS name it as the
    // plug-in's state does.
    soundLoads.fetch_add (1, std::memory_order_relaxed);
    auto& processor = node.getRunner().getProcessor();
    const auto type = node.getDeviceInfo().typeID;

    if (type == devices::DrumSampler::typeID)
        for (int pad = 0; pad < devices::DrumSampler::numPads; ++pad)
            loadPadSound (static_cast<devices::DrumSampler&> (processor), song, deviceState, pad);

    if (type == devices::Synth::typeID)
        for (int osc = 0; osc < devices::Synth::numOscillators; ++osc)
            loadOscillatorTable (static_cast<devices::Synth&> (processor), song, deviceState, osc);

    // A sampler's instrument the one loaded already (a session's loads, or a render's own), never read here.
    if (type == devices::Sampler::typeID)
    {
        loadSamplerSound (static_cast<devices::Sampler&> (processor), song, deviceState);
        loadSamplerSlices (static_cast<devices::Sampler&> (processor), deviceState);
        giveInstrument (static_cast<devices::Sampler&> (processor),
                        findLoadedInstrument (song, getDeviceSound (deviceState, schema::samplerInstrument), false));
    }

    // The reverb's sound file, for its Impulse space.
    if (type == devices::Reverb::typeID)
        loadReverbSound (static_cast<devices::Reverb&> (processor), song, deviceState);
}

void SongPlayer::takeInstrument (const juce::File& file, std::shared_ptr<const devices::SamplerInstrument> instrument)
{
    for (const auto& [id, node] : devices)
        if (node != nullptr && node->getDeviceInfo().typeID == devices::Sampler::typeID)
            if (const auto* device = phazite::findDevice (song, DeviceID::fromRaw ((std::uint64_t) id));
                device != nullptr && findSamplerInstrument (song, *device) == file)
                giveInstrument (static_cast<devices::Sampler&> (node->getRunner().getProcessor()), instrument);
}

void SongPlayer::giveInstrument (devices::Sampler& sampler, std::shared_ptr<const devices::SamplerInstrument> instrument)
{
    // Live, its recordings read from disk by the engine's reading thread from now on; in a render, read on the render's
    // threads by copies of its own, made once for every sampler it plays on.
    if (instrument != nullptr && reader != nullptr && blocks != nullptr)
    {
        playInstrumentLive (*instrument, *reader, *blocks);
    }
    else if (instrument != nullptr)
    {
        auto& copy = renderInstruments[instrument];

        if (copy == nullptr)
            copy = makeRenderInstrument (instrument);

        instrument = copy;
    }

    sampler.setInstrument (std::move (instrument));
}

void SongPlayer::letGoOfUnreadRecordings()
{
    for (const auto& [loaded, copy] : renderInstruments)
        if (copy != nullptr && copy != loaded)
            phazite::letGoOfUnreadRecordings (*copy);
}

void SongPlayer::setChannelFrom (const SongTracks& tracks, const TrackValue& channel)
{
    if (auto* strip = findStrip (channel.isMaster() ? 0 : (std::int64_t) channel.id.getRaw()))
    {
        // Its fader, turned by the VCAs of the plain folders it is in (the master's -3 dB where it has none: TracksValue.h),
        // from the values handed: the compile's, and what tracksChanged() tells.
        auto volume = channel.volume;

        if (! channel.isMaster())
            for (const auto* parent = tracks.tracks.find (channel.parent.getRaw()); parent != nullptr;
                 parent = tracks.tracks.find (parent->parent.getRaw()))
                if (parent->isFolder() && ! parent->fader.isValid())
                    volume += parent->volume;

        auto& faderChannel = strip->getChannel();
        faderChannel.setVolume (std::max (volume, engine::Channel::silenceDb));
        faderChannel.setPan (channel.pan);
    }
}

void SongPlayer::updateAudibility()
{
    // A track is heard unless it is muted, or something that covers it is (a folder it is in, a channel its sound plays
    // into: model/base/internal/TracksValue.h: ChannelsCovering), or other tracks are soloed and no solo keeps it heard
    // (its own, a covering channel's, or one whose sound it carries, its own sound cut then: TracksValue.h,
    // SongRouting; a return is never silenced by a solo); a pad's track, as its sampler's track is too. The one notion
    // the mixer shows too (model/arrangement/internal/Tracks.h: isTrackMuted(), isSilencedBySolo()). A render before a
    // channel's fader (a freeze, a bounce: RenderOf) hears that channel whatever its mute switch says, and what feeds
    // it whatever other tracks' solos say: it plays the channel alone already. From the tracks and their switches the
    // player holds (heldTracks: never the song's, as this runs as the song's values tell a track muted or soloed,
    // takeTrackSwitches()).
    const auto& tracks = heldTracks->tracks;
    const auto& held = heldTracks->switches;
    const auto beforeFader = rendered.has_value() && rendered->beforeFader;

    const auto isOn = [] (const immer::map<std::uint64_t, bool>& map, const TrackValue& track)
    {
        const auto* on = map.find (track.id.getRaw());
        return on != nullptr && *on;
    };

    const auto findHeld = [&tracks] (TrackID id) { return tracks.tracks.find (id.getRaw()); };
    const auto anySoloed = ! beforeFader
                           && std::any_of (tracks.tracks.begin(), tracks.tracks.end(),
                                           [&isOn, &held] (const auto& entry) { return isOn (held.solos, entry.second); });

    // What the song's sidechains listen to, the master's and those in containers too, from the devices the player holds
    // (heldDevices: never the song's).
    std::set<std::int64_t> keys;

    for (const auto& [id, device] : heldDevices)
        if (device.sidechain != 0)
            keys.insert (device.sidechain);

    // A pad's track goes with its sampler's track, whose mute and solo cover its pads on tracks of their own (its sampler's
    // channel as the player holds it; none on the master).
    const SamplerOf samplerOf = [this] (const TrackValue& pad)
    {
        const auto found = heldDevices.find (pad.padDevice.getRaw());
        return found != heldDevices.end() && found->second.channel != 0 ? TrackID::fromRaw ((std::uint64_t) found->second.channel)
                                                                        : TrackID();
    };

    // What covers a track (model/base/internal/TracksValue.h: ChannelsCovering), worked out as it is asked, allocating nothing
    // (a mute's click asks it of every track).
    const auto getCovering = [&tracks, &samplerOf] (const TrackValue& track) { return ChannelsCovering (tracks, track.id, samplerOf); };
    const auto isSoloedID = [&isOn, &held, &findHeld] (TrackID each)
    {
        const auto* value = findHeld (each);
        return value != nullptr && isOn (held.solos, *value);
    };

    // Whether a solo keeps a track heard (TracksValue.h: SongRouting, the same rule, of the tracks the player holds): a
    // channel that covers it is soloed, or it carries a soloed channel's or a return's sound (it covers that one), as
    // the master does. Those carried, sorted, only while something is soloed (no list made otherwise: an empty one
    // allocates in MSVC's Debug build).
    std::optional<std::vector<std::uint64_t>> carried;

    if (anySoloed)
    {
        carried.emplace();

        for (const auto& entry : tracks.tracks)
            if (entry.second.isReturn() || isOn (held.solos, entry.second))
            {
                // What its sound passes through: never a pad's sampler's track (none given).
                const ChannelsCovering covering (tracks, entry.second.id, {});

                for (size_t i = 0; i < covering.size(); ++i)
                    carried->push_back (covering[i].getRaw());
            }

        std::sort (carried->begin(), carried->end());
    }

    const auto isKept = [&] (const TrackValue& track)
    {
        return (carried.has_value() && std::binary_search (carried->begin(), carried->end(), track.id.getRaw()))
               || getCovering (track).any (isSoloedID);
    };

    // Whether a mute in a track's covering is on, but for those that cover the channel given too (the channel a track plays
    // on into: its own mute, and what covers it, don't count).
    const auto isMutedBelow = [&] (const TrackValue& track, const TrackValue* below)
    {
        const auto belowCovering = below != nullptr ? std::optional (getCovering (*below)) : std::nullopt;
        return getCovering (track).any (
            [&] (TrackID each)
            {
                const auto* value = findHeld (each);
                return value != nullptr && isOn (held.mutes, *value) && ! (belowCovering.has_value() && belowCovering->contains (each));
            });
    };

    const auto isMuted = [&] (const TrackValue& track) { return isMutedBelow (track, nullptr); };
    const auto isRendered = [&] (const TrackValue& track) { return beforeFader && (std::int64_t) track.id.getRaw() == rendered->channel; };
    const auto isSoloedOut = [&] (const TrackValue& track)
    { return ! isRendered (track) && anySoloed && ! track.isReturn() && ! isKept (track); };
    const auto isHeard = [&] (const TrackValue& track) { return isRendered (track) || (! isMuted (track) && ! isSoloedOut (track)); };

    // A return that is soloed hears what is sent to it, from tracks its solo silences too, as a soloed return does in
    // Ableton Live, Logic Pro and Cubase: else soloing a return, to hear an effect alone, would play silence.
    const auto isSoloedReturn = [&] (std::int64_t id)
    {
        const auto* target = findHeld (TrackID::fromRaw ((std::uint64_t) id));

        if (target == nullptr || ! target->isReturn() || ! isHeard (*target))
            return false;

        return getCovering (*target).any (isSoloedID);
    };

    // Whether a send of a channel goes on. Mute silences a channel's output only (the owner's decision;
    // docs/design/decisions.md): its sends before its fader go on, and those after it are silent with it. What another
    // track's solo silences sends nothing; but a track that only a solo silences (not its mute) still sends to a return
    // that is soloed.
    const auto sendGoesOn = [&] (const TrackValue& track, const SendValue& send)
    {
        const auto heard = isHeard (track);
        return heard || (send.preFader && ! isSoloedOut (track))
               || (! heard && ! isMuted (track) && isSoloedReturn ((std::int64_t) send.to.getRaw()));
    };

    // A track's sends, by its ID, as the player holds them (heldSends: never the song's), each in turn until `each` returns
    // true; whether one did.
    const auto anySendOf = [this] (const TrackValue& track, const std::function<bool (const SendValue&)>& each)
    {
        if (const auto* list = heldSends.tracks.find (track.id.getRaw()))
            for (const auto id : *list)
                if (const auto* send = heldSends.find (id); send != nullptr && each (*send))
                    return true;

        return false;
    };

    // Whether something still listens to a channel that isn't heard: a sidechain keyed from it, or a send of it that goes on
    // (one before its fader, while it is muted).
    const auto isListenedTo = [&] (const TrackValue& channel)
    {
        return keys.contains ((std::int64_t) channel.id.getRaw())
               || anySendOf (channel, [&] (const SendValue& send) { return sendGoesOn (channel, send); });
    };

    // A track that isn't heard plays on into a channel downstream (a bus, or a track it plays into: findOutput(), to the
    // master) that something still listens to while that one isn't heard either (soloed out, or muted: a muted bus feeds its
    // key, as a muted track does, and its sends before its fader), unless it is muted below that one, a pad on a track of its
    // own by its sampler's track too (known bug 18): that one's own mute or solo, and what covers it, silences it after it has
    // taken it in, and what else it sends, after its fader, is silent meanwhile. A bus that is heard plays its tracks as they
    // are heard, so a track soloed in it plays alone (the owner, 2026-11-13: soloing a drum in the Drums bus played the bus's
    // other drums).
    const auto playsForListener = [&] (const TrackValue& track)
    {
        auto steps = tracks.tracks.size(); // a loop never reaches the plan (Sidechain.h: findOutputLoopsIn()), and this ends anyway

        for (const auto* next = findHeld (findOutput (tracks, track)); next != nullptr && steps-- > 0;
             next = findHeld (findOutput (tracks, *next)))
            if (! isHeard (*next) && isListenedTo (*next))
                return ! isMutedBelow (track, next);

        return false;
    };

    for (const auto& entry : tracks.tracks)
    {
        const auto& track = entry.second;
        auto* strip = findStrip ((std::int64_t) entry.first);

        if (strip == nullptr)
            continue;

        // A track plays on, its devices too, whether it is heard or not; each of its sends as it goes on.
        anySendOf (track,
                   [&] (const SendValue& send)
                   {
                       if (const auto found = sendLevels.find ((std::int64_t) send.id.getRaw()); found != sendLevels.end())
                           found->second->setCut (! sendGoesOn (track, send));

                       return false;
                   });

        strip->getChannel().setAudible (isHeard (track) || playsForListener (track));

        // A track kept heard only as it carries what a solo keeps (it covers a soloed channel or a return, and no channel
        // that covers it is soloed): what comes into it plays, its own sound is cut ahead of that, its instrument playing on
        // underneath as a muted track's does (TracksValue.h: SongRouting's carriers, the mixer's same rule). A render of
        // the track itself hears all of it.
        const auto carries = carried.has_value() && ! isRendered (track) && track.kind == TrackValue::Kind::track
                             && std::binary_search (carried->begin(), carried->end(), track.id.getRaw())
                             && ! getCovering (track).any (isSoloedID);
        strip->getChannel().setOwnSoundAudible (! carries);
    }
}

void SongPlayer::takeModulator (ModulatorID id, const ModulatorValue& value)
{
    if (auto* node = findModulator ((std::int64_t) id.getRaw()))
    {
        setModulatorValues (*node, value);
        countMoveByHand ((std::int64_t) id.getRaw());
    }
}

void SongPlayer::takeSendLevel (DeviceID id, float decibels)
{
    if (const auto found = sendLevels.find ((std::int64_t) id.getRaw()); found != sendLevels.end())
        found->second->setDecibels (decibels);
}

bool SongPlayer::takeStoreEntry (const SongValues::DeviceStoreChange& change)
{
    using Kind = SongValues::DeviceStoreChange::Kind;

    switch (change.kind)
    {
        case Kind::pluginValue:
        {
            // A plug-in's value set by hand, by its own ID; its settings and program its instance takes
            // (model/plugins/internal/PluginInstances.h).
            if (! change.valueToGive.has_value())
                return false;

            if (auto* node = findDevice ((std::int64_t) change.item.getRaw()))
                if (const auto index = findParameter (*node, change.parameter); index >= 0)
                    node->setValue (index, *change.valueToGive);

            // An Undo's or a Redo's, set by hand; one set by a control the session counts as it is told it, and one the
            // plug-in told only within its window's gesture (PlaybackSession::valueSetByHand()).
            if (song.getHistory().isMoving())
                countMoveByHand ((std::int64_t) change.item.getRaw());

            return true;
        }

        case Kind::chainMute:
        case Kind::chainSolo:
        {
            // A container's chain's mute and solo, its container's chains heard as the store holds them now.
            for (const auto& [container, listed] : containerChains)
                if (std::find (listed.begin(), listed.end(), (std::int64_t) change.item.getRaw()) != listed.end())
                    updateChainAudibility (container);

            countMoveByHand ((std::int64_t) change.item.getRaw());
            return true;
        }

        case Kind::state:
        case Kind::program:
        case Kind::formatID:
        case Kind::version:
            break;
    }

    return false;
}

SongPlayer::DeviceTaken SongPlayer::takeDevice (const SongValues::DeviceChange& change, const SongDevices& all)
{
    using Change = SongValues::DeviceChange;
    using Form = DeviceValue::Form;
    DeviceTaken taken;

    if (change.was == nullptr || change.now == nullptr || change.has (Change::made) || change.has (Change::place))
        return taken;

    const auto& was = *change.was;
    const auto& now = *change.now;
    const auto id = (std::int64_t) change.id.getRaw();
    auto* node = (now.form == Form::own || now.form == Form::plugin) ? findDevice (id) : nullptr;

    // Whatever it sets on the node, the node holds no longer what it was set from by the plan before: the next compile reads
    // the device's values again (getDevice()).
    deviceFrom.erase (id);

    // Its settings: a device switched plays at once, and needs a new plan for the delays that line the tracks up, which its
    // latency changes; a container's or a chain's name alone changes nothing that plays; anything else (a sidechain, a type,
    // which plug-in, a container's switch, split or kind) needs a plan.
    if (change.has (Change::settings))
    {
        const auto nameAlone = was.form == now.form && was.off == now.off && was.sidechain == now.sidechain && was.type == now.type
                               && was.plugin == now.plugin && was.split == now.split && was.instrument == now.instrument;

        if (nameAlone)
        {
            taken.atOnce = true;
        }
        else
        {
            if (node != nullptr && was.off != now.off)
            {
                node->setOn (! now.off);
                countMoveByHand (id);
            }

            taken.needsPlan = true;
        }
    }

    // A container's mix at once; a plug-in's in a new plan.
    if (change.has (Change::mix))
    {
        if (now.form == Form::container)
        {
            if (const auto found = containers.find (id); found != containers.end())
            {
                found->second->setMix (now.mix);
                countMoveByHand (id);
            }

            taken.atOnce = true;
        }
        else
        {
            taken.needsPlan = true;
        }
    }

    // Phazite's own device's values that differ, each at once (the parameter's default for one set back to it); in a new plan,
    // with the device made anew (getDevice()), if they make its sound come later or sooner.
    if (change.has (Change::values))
    {
        if (node != nullptr && now.form == Form::own)
        {
            const auto set = [node, &now] (std::uint32_t index) { node->setValue ((int) index, now.getParameterValue ((int) index)); };

            immer::diff (
                was.values, now.values, [&set] (const auto& entry) { set (entry.first); },
                [&set] (const auto& entry) { set (entry.first); }, [&set] (const auto& entry, const auto&) { set (entry.first); });

            taken.changesLatency = changesLatency (*node, readValuesSetByHand (*node));
            countMoveByHand (id);
        }

        taken.atOnce = taken.atOnce || ! taken.changesLatency; // one that waits for its plan was taken at once in part only
    }

    // Its sounds that differ: loaded now into the node the next plan keeps, which doesn't load them again. Its first sound
    // and its last too (soundsAppeared), which make a plan as well: what asks the node for its sound right after the sound
    // was set (an editor's picture of it) finds it there, and the plan that follows doesn't load it a second time.
    if (change.has (Change::sounds) || change.has (Change::soundsAppeared))
    {
        if (node != nullptr && now.form == Form::own)
        {
            loadSoundsChanged (*node, was, now);
            changes.soundsTaken.insert (id);
        }

        taken.atOnce = true;
    }

    // A container's chain's volume, pan and crossover and the notes it plays, at once.
    if (change.has (Change::chainFader) || change.has (Change::chainRange))
    {
        if (const auto found = chains.find (id); found != chains.end())
        {
            setChainValues (*found->second, now, all);
            countMoveByHand (id);
        }

        taken.atOnce = true;
    }

    return taken;
}

void SongPlayer::loadSoundsChanged (engine::DeviceNode& node, const DeviceValue& was, const DeviceValue& now)
{
    // Which sounds differ, by their indices among the type's (DevicesValue.h: getSoundPropertiesOf()).
    std::set<int> indices;
    const auto add = [&indices] (std::uint16_t index) { indices.insert ((int) index); };
    immer::diff (
        was.sounds, now.sounds, [&add] (const auto& entry) { add (entry.first); }, [&add] (const auto& entry) { add (entry.first); },
        [&add] (const auto& entry, const auto&) { add (entry.first); });

    if (indices.empty())
        return;

    soundLoads.fetch_add (1, std::memory_order_relaxed);

    // What a loader reads of the device's sounds: the value after, nothing of the song read (DrumKit.h, Wavetables.h,
    // SamplerSound.h, ReverbSound.h).
    auto& processor = node.getRunner().getProcessor();
    const auto type = node.getDeviceInfo().typeID;

    // A pad's layers' sounds and files, an oscillator's table and file: each pad or oscillator whose sound changed, once, as
    // Swap changes one at each sound it tries.
    if (type == devices::DrumSampler::typeID)
    {
        constexpr auto perPad = devices::DrumSampler::numLayers * 2;
        std::set<int> pads;

        for (const auto index : indices)
            pads.insert (index / perPad);

        for (const auto pad : pads)
            if (juce::isPositiveAndBelow (pad, devices::DrumSampler::numPads))
                loadPadSound (static_cast<devices::DrumSampler&> (processor), song, now, pad);
    }

    if (type == devices::Synth::typeID)
    {
        std::set<int> oscillators;

        for (const auto index : indices)
            oscillators.insert (index / 2);

        for (const auto osc : oscillators)
            if (juce::isPositiveAndBelow (osc, devices::Synth::numOscillators))
                loadOscillatorTable (static_cast<devices::Synth&> (processor), song, now, osc);
    }

    // A sampler's sound and its file (and with them its slices), or its slices by hand alone, which change as they are
    // dragged, without reading its sound again.
    if (type == devices::Sampler::typeID)
    {
        if (indices.contains (0) || indices.contains (1))
            loadSamplerSound (static_cast<devices::Sampler&> (processor), song, now);

        loadSamplerSlices (static_cast<devices::Sampler&> (processor), now);

        // Its instrument: the one loaded already, or none until it arrives (takeInstrument()).
        if (indices.contains (findSoundIndex (devices::Sampler::typeID, schema::samplerInstrument)))
            giveInstrument (static_cast<devices::Sampler&> (processor),
                            findLoadedInstrument (song, getDeviceSound (now, schema::samplerInstrument), false));
    }

    // The reverb's sound file, for its Impulse space.
    if (type == devices::Reverb::typeID)
        loadReverbSound (static_cast<devices::Reverb&> (processor), song, now);
}

//==============================================================================
void SongPlayer::readLive (engine::FileReader& fileReader, const std::atomic<std::uint64_t>& blocksPlayed)
{
    reader = &fileReader;
    blocks = &blocksPlayed;
    files.clear();
    fileKeys.clear();
    audio.clear(); // which plays them
}

juce::String SongPlayer::getFileKey (const juce::File& file, bool askAgain)
{
    // Its identity on the disk (model/engine/AudioFiles.h), the disk asked once for a plan at most, however many clips play
    // the file; for a file this player knows already, only if asked again, or once what was known of it is too old to trust
    // (known bug 124: every plan asked about each clip's file; known bug 198: one written again in its place played as it
    // was first read). A key that changed is a file this plan found written again (compile()).
    const auto path = file.getFullPathName();
    auto& known = fileKeys[path];

    if (! askedForPlan.contains (path))
    {
        auto asked = askAgain || known.isEmpty();
        const auto key = asked ? askFileIdentity (file) : getFileIdentity (file, &asked);

        if (asked)
        {
            askedForPlan.insert (path);
            ++filesAsked;
        }

        filesChangedForPlan = filesChangedForPlan || (known.isNotEmpty() && key != known);
        known = key;
    }

    return known;
}

bool SongPlayer::isOnDiskAsKept (const TrackAudio& kept)
{
    for (size_t i = 0; i < kept.played.size(); ++i)
        if (getFileKey (kept.played[i], false) != kept.files[i])
            return false;

    for (const auto& [source, key] : kept.sources)
        if (getFileKey (source, false) != key)
            return false;

    return true;
}

std::shared_ptr<engine::AudioFile> SongPlayer::getAudioFile (const juce::File& file, bool askAgain, juce::String* keyOut)
{
    const auto path = getFileKey (file, askAgain);

    if (keyOut != nullptr)
        *keyOut = path;

    auto& kept = files[path];

    if (kept == nullptr)
    {
        // A file that can't be read (gone, or a render not made yet) plays nothing until a plan finds it; nor one that says
        // it has no rate, or one beyond any sound's, or no length, as one from another program might (makeAudioReader():
        // where it plays would be no number, or its resampler's ratio thousands). Nor one the ask its key came from found not
        // there (AudioFiles.h: findWhenFoundGone()), though it came a moment later (a render a job made meanwhile): the plan
        // plays what its asks found, which the next plan's ask finds there.
        auto formatReader = findWhenFoundGone (file).has_value() ? nullptr : makeAudioReader (file);

        if (formatReader == nullptr)
        {
            files.erase (path);
            return nullptr;
        }

        kept = std::make_shared<engine::AudioFile> (makeSampleReader (std::move (formatReader)), blocks);
        kept->setOrigin (path); // its path and what was known of it then (tests/PlanCheck.h)

        if (reader != nullptr)
            reader->add (kept);
    }

    usedFiles.insert (path);
    return kept;
}

void SongPlayer::setComparison (std::optional<Comparison> next)
{
    const auto sameFile = comparison.has_value() && next.has_value() && comparison->file == next->file;
    comparison = std::move (next);

    if (! comparison.has_value())
    {
        comparisonState = nullptr; // freed with the last plan that plays it
        comparisonRegion = nullptr;
        return;
    }

    if (! sameFile)
        comparisonState = nullptr;

    prepareComparison (preparedRate > 0.0 ? preparedRate : 48000.0, preparedBlockSize > 0 ? preparedBlockSize : 512);
}

void SongPlayer::prepareComparison (double sampleRate, int maximumBlockSize)
{
    if (comparisonState != nullptr && juce::exactlyEqual (comparisonState->getSampleRate(), sampleRate)
        && comparisonState->getMaximumBlockSize() == maximumBlockSize)
        return;

    const auto hearing = comparisonState != nullptr && comparisonState->isHearingVersion();
    comparisonState = std::make_shared<engine::ComparisonState>();
    comparisonState->prepare (sampleRate, maximumBlockSize);
    comparisonRegion = nullptr; // made for the bounce's file (addComparison())

    if (hearing)
        comparisonState->hear (true);
}

void SongPlayer::addComparison (engine::Plan& plan, double sampleRate)
{
    auto file = getAudioFile (comparison->file, true);

    if (file == nullptr)
        return;

    prepareComparison (sampleRate, preparedBlockSize);

    if (comparisonRegion == nullptr || ! comparisonRegion->playsAt (*file, sampleRate))
        comparisonRegion = std::make_shared<engine::RegionState> (*file, sampleRate);

    // The whole bounce from the version's start, which the comparison plays at the song's beats.
    engine::AudioRegion bounce;
    bounce.file = file;
    bounce.state = comparisonRegion;
    bounce.length = toWhole<std::int64_t> (std::ceil ((double) file->getLength() * sampleRate / file->getSampleRate()));
    plan.comparison = engine::Plan::Comparison { std::move (bounce), getTempoMap (comparison->tempo, sampleRate), comparisonState };
}

engine::AudioRegion SongPlayer::makeRegion (std::int64_t id, std::shared_ptr<engine::AudioFile> file)
{
    engine::AudioRegion region;
    region.file = std::move (file);
    auto& state = regions[id];

    // Made anew for a file at another rate, or an engine at another (resampling the one where they differ).
    if (state == nullptr || ! state->playsAt (*region.file, preparedRate))
        state = std::make_shared<engine::RegionState> (*region.file, preparedRate);

    region.state = state;
    usedRegions.insert (id);
    return region;
}

void SongPlayer::placeRegion (engine::AudioRegion& region, const ClipValue& clip, const PlayedClip& played) const
{
    // Where it plays in samples, from where in its file, at its gain, with its fades (fitted: scaled down together where
    // they would overlap).
    region.start = roundToWhole<std::int64_t> (played.position.start * preparedRate);
    region.length = roundToWhole<std::int64_t> (played.position.end * preparedRate) - region.start;
    region.fileStart = played.position.offset * region.file->getSampleRate();
    region.gain = juce::Decibels::decibelsToGain (clip.gain);
    region.fadeIn = roundToWhole<int> (played.fadeIn * preparedRate);
    region.fadeOut = roundToWhole<int> (played.fadeOut * preparedRate);
    region.fadeInCurve = toEngineFade (getFadeCurve (clip.fadeIn));
    region.fadeOutCurve = toEngineFade (getFadeCurve (clip.fadeOut));
}

SongPlayer::TrackAudio SongPlayer::makeAudio (const TrackValue& trackState, std::optional<ClipTempo>& tempo, bool askAgain)
{
    TrackAudio made;

    // The track's clips in the order it holds them (Clips.h: getClipValues()).
    for (const auto& clip : getClipValues (song, trackState.id))
    {
        if (! clip.isAudio() || clip.muted)
            continue;

        // What plays for it: its file, or Phazite's render of it, where it plays in seconds, the song's tempo read once for
        // the plan (known bug 124). Its file asked about first, as a render is named for it as it is known (getRenderFile():
        // one written again asks for a render of its own).
        if (! tempo.has_value())
            tempo.emplace (song);

        const auto source = getClipFile (song, clip);
        const auto sourceKey = getFileKey (source, askAgain);
        const auto played = getPlayedClip (song, clip, *tempo);
        juce::String key;
        auto file = getAudioFile (played.file, askAgain, &key);

        if (file == nullptr)
        {
            made.whole = false;
            continue;
        }

        const auto id = (std::int64_t) clip.id.getRaw();
        auto region = makeRegion (id, file);
        placeRegion (region, clip, played);
        file->keep (toWhole<std::int64_t> (region.fileStart));
        made.regions.push_back (std::move (region));
        made.clips.push_back (id);
        made.files.push_back (key);
        made.played.push_back (played.file);

        if (played.file != source)
        {
            made.sources.emplace_back (source, sourceKey);
            usedSources.insert (source.getFullPathName());
        }
    }

    return made;
}

template <typename Each>
void SongPlayer::forEachAudioClip (TrackID track, Each&& each) const
{
    // What makeAudio() reads of the track's clips, from the clips' area as this compile read it: each audio clip in the
    // track's order.
    if (const auto* list = clipsRead.tracks.find (track.getRaw()))
        for (const auto id : *list)
            if (const auto* clip = clipsRead.find (id); clip != nullptr && clip->isAudio())
                each (*clip);
}

std::vector<ClipValue> SongPlayer::readAudioFrom (TrackID track) const
{
    std::vector<ClipValue> from;
    forEachAudioClip (track, [&from] (const ClipValue& clip) { from.push_back (clip); });
    return from;
}

bool SongPlayer::holdsAudioFrom (TrackID track, const std::vector<ClipValue>& from) const
{
    // Clip by clip, in place, until one differs: nothing made.
    size_t index = 0;

    if (const auto* list = clipsRead.tracks.find (track.getRaw()))
    {
        for (const auto id : *list)
        {
            const auto* clip = clipsRead.find (id);

            if (clip == nullptr || ! clip->isAudio())
                continue;

            clipsLooked.fetch_add (1, std::memory_order_relaxed);

            if (index >= from.size() || ! (*clip == from[index++]))
                return false;
        }
    }

    return index == from.size();
}

void SongPlayer::addAudio (engine::Plan::Strip& strip, const TrackValue& trackState, std::optional<ClipTempo>& tempo)
{
    // As the plan before played it, while its clips and the tempo map are the values it was placed from, and neither the
    // rate, the song's folders, its files on the disk nor the sources its renders are named for changed (each asked about
    // only once what was known of it is too old: getFileKey()); placed again otherwise, its files asked about again if its
    // clips changed, or it had none kept (a track new to the plans: its files may be known from another's, and are asked about
    // again as a changed track's are).
    const auto kept = audio.find (strip.id);
    const auto changedClips =
        kept == audio.end() || (clipsChangedOn.contains (strip.id) && ! holdsAudioFrom (trackState.id, kept->second.from));
    const auto sameTempo = kept != audio.end() && (kept->second.from.empty() || kept->second.tempo == getTempoMapValue (song));

    if (kept != audio.end() && kept->second.whole && ! changedClips && sameTempo && isOnDiskAsKept (kept->second))
    {
        for (size_t i = 0; i < kept->second.regions.size(); ++i)
        {
            usedRegions.insert (kept->second.clips[i]);
            usedFiles.insert (kept->second.files[i]);
        }

        for (const auto& source : kept->second.sources)
            usedSources.insert (source.first.getFullPathName());

        trustedForPlan.emplace_back (strip.id, trackState);
        strip.audio = kept->second.regions;
        return;
    }

    auto made = makeAudio (trackState, tempo, changedClips);
    strip.audio = made.regions;

    if (! changedClips)
        trustedForPlan.emplace_back (strip.id, trackState); // made from what was known of its files, not asked again

    // Kept with what it was placed from, also where it isn't whole (which the next plan makes again in any case), so that
    // the next plan knows whether its clips changed.
    made.from = readAudioFrom (trackState.id);
    made.tempo = getTempoMapValue (song);
    audio[strip.id] = std::move (made);
}

std::vector<int> SongPlayer::getHeardInput (const TrackValue& trackState) const
{
    const auto monitoring = trackState.monitoring;
    const auto isArmed = armed.contains (trackState.id);

    if (monitoring == TrackValue::Monitoring::always || (isArmed && monitoring == TrackValue::Monitoring::whileArmed))
        return getInputChannels (trackState.input);

    return {};
}

bool SongPlayer::addFrozenFile (engine::Plan::Strip& strip, const TrackValue& trackState)
{
    // Its frozen file (model/mixer/internal/Freeze.h) from the song's start, if it is there (its frozen switch by a look in the
    // switches: Tracks.h).
    if (! isTrackFrozen (song, trackState.id))
        return false;

    auto file = getAudioFile (getFrozenFile (song, trackState.id), true);

    if (file == nullptr)
        return false;

    auto region = makeRegion (strip.id, file);
    region.length = roundToWhole<std::int64_t> ((double) file->getLength() / file->getSampleRate() * preparedRate);
    file->keep (0);
    strip.audio.push_back (std::move (region));
    return true;
}

const engine::Curve* SongPlayer::findCurve (const ParameterRef& parameter) const
{
    return findCurve (parameter.device.getRaw(), parameter.parameter).get();
}

std::optional<float> SongPlayer::getPlayedValue (const ParameterRef& parameter, bool withModulation) const
{
    const auto id = (std::int64_t) parameter.device.getRaw();

    if (const auto* node = findDevice (id))
    {
        if (const auto index = findParameter (*node, parameter.parameter); index >= 0)
            return withModulation ? node->getPlayedValue (index) : node->getPlayedBaseValue (index);

        return {};
    }

    // A send's level, in the fader's positions, once it has played.
    if (const auto send = sendLevels.find (id); send != sendLevels.end())
    {
        if (const auto played = send->second->getPlayedPosition (withModulation);
            parameter.parameter == schema::sendLevelParameter && played >= 0.0f)
            return played;

        return {};
    }

    // A macro's value, as it played it last (nothing modulates it).
    if (const auto* macro = findModulator (id); macro != nullptr && macro->isMacro())
        return macro->getValue();

    // A container's chain's volume, pan and crossover.
    if (const auto* chain = findChain (id))
    {
        if (parameter.parameter == schema::chainVolumeParameter)
            return decibelsToFaderPosition (chain->getFader().getPlayedVolume (withModulation));

        if (parameter.parameter == schema::chainPanParameter)
            return chain->getFader().getPlayedPan (withModulation);

        if (parameter.parameter == schema::crossoverParameter)
            return chain->getPlayedCrossover (withModulation);

        return {};
    }

    const auto fader = faders.find (parameter.device.getRaw());
    auto* strip = fader != faders.end() ? findStrip (fader->second) : nullptr;

    if (strip == nullptr)
        return {};

    if (parameter.parameter == "volume" || parameter.parameter == "master volume")
        return decibelsToFaderPosition (strip->getChannel().getPlayedVolume (withModulation));

    if (parameter.parameter == "pan" || parameter.parameter == "master pan")
        return strip->getChannel().getPlayedPan (withModulation);

    return {};
}

void SongPlayer::setWriting (const ParameterRef& parameter, bool isWriting)
{
    const auto id = (std::int64_t) parameter.device.getRaw();
    countMoveByHand (id); // written by touch: set by hand

    if (auto* node = findDevice (id))
    {
        const auto index = findParameter (*node, parameter.parameter);
        node->setWriting (index, isWriting);

        // A plug-in's written by hand plays its value set by hand, which goes to it at once as it is set, unless modulated.
        if (auto* processor = dynamic_cast<SandboxedProcessor*> (&node->getRunner().getProcessor()))
            processor->getInstance().setMovedByEngine (index,
                                                       (! isWriting && findCurve (parameter) != nullptr)
                                                           || modulated.contains ({ parameter.device.getRaw(), parameter.parameter }));

        return;
    }

    if (const auto send = sendLevels.find (id); send != sendLevels.end())
    {
        if (parameter.parameter == schema::sendLevelParameter)
            send->second->setWriting (isWriting);

        return;
    }

    // A macro's value: written by hand, it plays its value set by hand, not its curve.
    if (auto* macro = findModulator (id); macro != nullptr && macro->isMacro())
    {
        macro->setWriting (isWriting);
        return;
    }

    if (auto* chain = findChain (id))
    {
        if (parameter.parameter == schema::chainVolumeParameter)
            chain->getFader().setVolumeWriting (isWriting);
        else if (parameter.parameter == schema::chainPanParameter)
            chain->getFader().setPanWriting (isWriting);
        else if (parameter.parameter == schema::crossoverParameter)
            chain->setCrossoverWriting (isWriting);

        return;
    }

    const auto fader = faders.find (parameter.device.getRaw());

    if (auto* strip = fader != faders.end() ? findStrip (fader->second) : nullptr)
    {
        if (parameter.parameter == "volume" || parameter.parameter == "master volume")
            strip->getChannel().setVolumeWriting (isWriting);
        else if (parameter.parameter == "pan" || parameter.parameter == "master pan")
            strip->getChannel().setPanWriting (isWriting);
    }
}

engine::DeviceNode* SongPlayer::findDevice (std::int64_t id) const
{
    const auto found = devices.find (id);
    return found != devices.end() ? found->second.get() : nullptr;
}

engine::StripState* SongPlayer::findStrip (std::int64_t id) const
{
    const auto found = strips.find (id);
    return found != strips.end() ? found->second.get() : nullptr;
}

std::unique_ptr<engine::SampleReader> makeSampleReader (std::unique_ptr<juce::AudioFormatReader> reader)
{
    return std::make_unique<FormatReader> (std::move (reader));
}
} // namespace phazite
