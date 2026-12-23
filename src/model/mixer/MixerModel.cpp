// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MixerModel.h"
#include "engine/nodes/Channel.h"
#include "internal/Containers.h"
#include "internal/Freeze.h"
#include "internal/LevelSource.h"
#include "internal/MixHandle.h"
#include "internal/Mixer.h"
#include "internal/Sidechain.h"
#include "internal/SoundLoops.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/ClipsValue.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/TracksValue.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Devices.h"
#include "model/devices/internal/ParameterHandle.h"
#include "model/devices/internal/SamplerSound.h"
#include "model/engine/EngineContext.h"
#include "model/engine/internal/EngineContext.h"
#include "model/engine/internal/LiveInput.h"
#include "model/playback/internal/PlaybackHost.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/plugins/internal/PluginInstances.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"

#include <PhaziteText/model-devices.h>
#include <PhaziteText/model-mixer.h>
#include <PhaziteText/model-plugins.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::mixer;
namespace deviceSteps = ::phazite::text::model::devices::steps; // a parameter's, as its handle's steps are called
namespace plugins = ::phazite::text::model::plugins;

namespace
{
    // A track of the playlist's: a track or a folder.
    bool isTrack (const Song& song, TrackID id)
    {
        const auto kind = getTrackKind (song, id);
        return kind.has_value() && *kind != TrackValue::Kind::master;
    }

    // Whether a track is in a folder, directly or in a folder in it, by its folders up.
    bool isInFolder (const Song& song, TrackID track, TrackID folder)
    {
        for (auto parent = getParentFolder (song, track); parent.isValid(); parent = getParentFolder (song, parent))
            if (parent == folder)
                return true;

        return false;
    }

    std::vector<DeviceSlot> makeSlots (const ProjectContext& context, const std::vector<DeviceID>& devices)
    {
        std::vector<DeviceSlot> slots;

        for (const auto device : devices)
            slots.push_back (makeDeviceSlot (context, device));

        return slots;
    }

    // A track's colour, its own or its row's in the palette: by the tracks' order kept (Tracks.h: getTrackPlace()), a look, not
    // a walk of the tracks for each strip.
    TrackColourKey getColour (const Song& song, TrackID track)
    {
        return getTrackColour (song, track, getTrackPlace (song, track).index);
    }

    // Whether one channel's sound reaches another's: through a send to it, or by playing into it (Mixer.h:
    // getOutput(): a bus it is in, a track or a bus its saved output names, and on from there to the master).
    bool reaches (const Song& song, TrackID from, TrackID to)
    {
        if (findSendFromTo (song, from, to).isValid())
            return true;

        auto steps = getTrackOrder (song).order.size(); // the song holds no loop (SoundLoops.h: forgetSoundLoops()), and this ends anyway

        for (auto next = getOutput (song, from); next.isValid() && steps-- > 0; next = getOutput (song, next))
            if (next == to)
                return true;

        return false;
    }

    bool contains (const std::vector<TrackID>& tracks, TrackID track)
    {
        return std::find (tracks.begin(), tracks.end(), track) != tracks.end();
    }

    // How late a device's sound comes out, in seconds: as Phazite's engine plays it while it plays the device's project;
    // otherwise a plug-in's, as its helper last told it; none for a device that is off. While Low Latency is on, one that
    // looks ahead further than its limit is bypassed (PlaybackHost.h).
    double getLatencySeconds (const Song& song, DeviceID id, const PlaybackHost& host)
    {
        if (! isDeviceOn (song, id))
            return 0.0;

        auto latency = 0.0;

        if (auto* session = findPlayingSession (song))
        {
            auto* node = session->getPlayer().findDevice ((std::int64_t) id.getRaw());
            latency = node != nullptr && node->isOn()
                          ? (double) node->getRunner().getLatencySamples() / session->getEngine().getSampleRate()
                          : 0.0;
        }
        else if (auto* instance = findPluginInstance (song, id); instance != nullptr && instance->getPreparedRate() > 0.0)
        {
            latency = (double) instance->getRemote().getLatencySamples() / instance->getPreparedRate();
        }

        return host.isLowLatency() && latency > lowLatencyLimitSeconds ? 0.0 : latency;
    }

    // The track a slot shows its device listening to: its sidechain's, or for a container, the first of its devices' that
    // hears one, in their order; none for none.
    SidechainChoice describeHeard (const Song& song, DeviceID id)
    {
        if (hearsSidechain (song, id))
            return describeSidechainSource (song, id);

        if (isContainer (song, id))
            for (const auto inside : getContainerDevices (song, id))
                if (hearsSidechain (song, inside))
                    return describeSidechainSource (song, inside);

        return {};
    }
} // namespace

DeviceSlot makeDeviceSlot (const ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);

    if (song == nullptr)
        return { .id = id };

    const auto* windows = getDeviceWindows (context);
    const auto didntLoad = getPluginStatus (*song, id) == PluginInstances::Status::failedToLoad;

    return { .id = id,
             .name = getDeviceName (*song, id),
             .isOn = isDeviceOn (*song, id),
             .hasMix = hasMix (*song, id),
             .latencySeconds = getLatencySeconds (*song, id, getPlaybackHost (getEngineContext (context))),
             .isContainer = isContainer (*song, id),
             .isInstrument = isInstrument (*song, id),
             .opensWindow = opensWindow (*song, id),
             .popsOut = popsOut (*song, id),
             .windowOpen = popsOut (*song, id) && windows != nullptr && windows->isOpen (id),
             .frozen = isFrozenDevice (*song, id),
             .crashed = hasCrashed (*song, id),
             .loading = getPluginStatus (*song, id) == PluginInstances::Status::loading,
             .didntLoad = didntLoad,
             .whyNotLoaded = didntLoad ? getPluginError (*song, id) : juce::String(),
             .hasSidechain = hasSidechain (*song, id),
             .sidechain = describeHeard (*song, id) };
}

//==============================================================================
std::vector<TrackID> getMixerChannels (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr ? getTrackIDs (*song) : std::vector<TrackID>();
}

std::optional<Channel> getChannel (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);

    if (song == nullptr || ! isTrack (*song, id))
        return {};

    Channel channel;
    channel.id = id;
    channel.name = getTrackName (*song, id);
    channel.colour = getColour (*song, id);
    channel.hasEffects = ! getEffects (*song, id).empty();
    channel.needsInstrument = needsInstrument (*song, id);
    channel.hasOutput = hasSound (*song, id) && ! hasNoOutput (*song, id);

    if (isFolder (*song, id))
    {
        channel.kind = isBus (*song, id) ? ChannelKind::bus : ChannelKind::plainFolder;
        const auto inside = getTracksInFolder (*song, id);
        channel.tracksInside =
            (int) std::count_if (inside.begin(), inside.end(), [song] (TrackID each) { return ! isFolder (*song, each); });
    }

    // Its sound goes into the channel its saved output names, or the nearest bus it is in, or else to the master (Mixer.h:
    // getOutput()).
    if (const auto output = getOutput (*song, id); output.isValid())
    {
        channel.output = getTrackName (*song, output);
        channel.outputColour = getColour (*song, output);
    }

    return channel;
}

bool feeds (const ProjectContext& context, TrackID from, TrackID to)
{
    auto* song = findSong (context);
    return song != nullptr && isTrack (*song, from) && isTrack (*song, to) && reaches (*song, from, to);
}

TrackID getInspectedChannel (const ProjectContext& context)
{
    auto* song = findSong (context);

    if (song == nullptr)
        return {};

    if (const auto selected = getSelectedTracks (getSelection (context)); ! selected.empty())
        return selected.front();

    // The track of the selected clips, notes or devices, or else the one live MIDI plays.
    if (const auto selected = getSelectedTrack (getSelection (context)); selected.isValid())
        return selected;

    if (const auto live = getLiveMidiTrack (*song); live.isValid())
        return live;

    // The first track that holds clips, which the clip editor can show too, or else the first.
    if (const auto tracks = getTrackIDsOfKind (*song, TrackValue::Kind::track); ! tracks.empty())
        return tracks.front();

    const auto tracks = getTrackIDs (*song);
    return tracks.empty() ? TrackID() : tracks.front();
}

std::optional<TrackID> getSelectedChannel (const ProjectContext& context)
{
    if (findSong (context) == nullptr)
        return {};

    // A selected device's channel first: the master's and a bus's too, which no selected track names.
    const auto& selection = context.getSongSelection();

    if (const auto devices = selection.getDevices(); ! devices.empty())
        return getDeviceChannel (context, devices.front());

    if (const auto tracks = selection.getTracks(); ! tracks.empty())
        return tracks.front();

    // The master's strip selected: the playlist's order of the tracks leaves it out.
    if (selection.isSelected (getMasterID (*findSong (context))))
        return TrackID();

    return {};
}

namespace
{
    // The track of the clip the clip editor edits of the clips selected, as it picks its editor (model/arrangement/AudioClipModel.h:
    // getClipTypeToEdit(), getAudioClipToEdit()): with any MIDI clip selected, the piano roll's, whose clip new notes go into
    // (the clip it was told of, where that is one of these MIDI clips, else the first MIDI clip); with none, the audio clip
    // editor's (the clip it was told of, where that is one of these, else the first audio clip). First in the playlist's order:
    // by the track's place, then from the earliest. One pass over the clips, and over the tracks' order where they are several.
    std::optional<TrackID> findEditedClipTrack (const Song& song, const std::vector<ClipID>& clips, ClipID target)
    {
        std::unordered_map<std::uint64_t, size_t> rows;

        if (clips.size() > 1)
        {
            const auto order = getTrackIDs (song);

            for (size_t i = 0; i < order.size(); ++i)
                rows[order[i].getRaw()] = i;
        }

        struct First
        {
            size_t row = 0;
            BeatPosition start {};
            TrackID track {};
        };

        std::optional<First> firstMidi, firstAudio;
        std::optional<ClipValue> targetValue;

        for (const auto id : clips)
        {
            const auto clip = getClipValue (song, id);

            if (! clip.has_value())
                continue;

            const auto found = rows.find (clip->track.getRaw());
            const First here { found != rows.end() ? found->second : rows.size(), clip->start, clip->track };
            auto& first = clip->isAudio() ? firstAudio : firstMidi;

            if (! first.has_value() || here.row < first->row || (here.row == first->row && here.start < first->start))
                first = here;

            if (id == target)
                targetValue = clip;
        }

        if (targetValue.has_value() && (targetValue->isMidi() || ! firstMidi.has_value()))
            return targetValue->track;

        if (firstMidi.has_value())
            return firstMidi->track;

        if (firstAudio.has_value())
            return firstAudio->track;

        return {};
    }

    // The channel the selection names for the lower panel: a device's; with clips, the track of the clip the clip editor edits;
    // a track; nothing for notes, automation points, sections or nothing. Read at each change of the song while the views
    // follow the panel (a fader's drag makes many): the clips looked at once each, and the playlist's order of the tracks, which
    // goes through every track, asked for only where several clips are selected, or tracks.
    std::optional<TrackID> findNamedChannel (const ProjectContext& context, const Song& song)
    {
        const auto& selected = getSelection (context);

        if (const auto devices = selected.getDevices(); ! devices.empty())
            return getDeviceChannel (context, devices.front());

        if (const auto clips = selected.getClips(); ! clips.empty())
            if (const auto track = findEditedClipTrack (song, clips, getLowerPanelChoice (context).target))
                return track;

        // A track alone needs no order; the master, which the playlist's order leaves out, is its empty ID.
        const auto tracks = selected.getTracks();

        if (tracks.size() == 1)
            return getTrackKind (song, tracks.front()) == TrackValue::Kind::master ? TrackID() : tracks.front();

        if (! tracks.empty())
            if (const auto ordered = context.getSongSelection().getTracks(); ! ordered.empty())
                return ordered.front();

        return {};
    }

    // Whether the selection names a device or a track, which choose the lower panel's track over what the clip editor did.
    bool namesChannel (const ProjectContext& context)
    {
        const auto& selected = getSelection (context);
        return ! selected.getDevices().empty() || ! selected.getTracks().empty();
    }

    void keep (LowerPanelChoice& choice, std::optional<TrackID> kept, ClipID target)
    {
        if (choice.kept != kept || choice.target != target)
        {
            choice.kept = kept;
            choice.target = target;
            ++choice.writes;
        }
    }
} // namespace

void rememberNamedChannel (const ProjectContext& context)
{
    auto* song = findSong (context);

    if (song == nullptr || getSelection (context).getSong() != song)
        return;

    auto& choice = getLowerPanelChoice (context);

    if (const auto named = findNamedChannel (context, *song))
    {
        keep (choice, named, choice.target);

        // And what a read works out now (getChosenChannel(): what the selection names first), for the reads that follow until
        // the selection, the song or the choice changes: the views that the same message tells read it without a walk.
        choice.lastRead =
            LowerPanelChoice::Read { context.getSongSelection().getChangeCount(), context.getSongVersion(), choice.writes, named };
    }
}

std::optional<TrackID> getChosenChannel (const ProjectContext& context)
{
    auto* song = findSong (context);

    if (song == nullptr)
        return {};

    // Read again only where the selection, the song or what was kept changed since it was read last (the cache is no state:
    // what it holds follows from those).
    auto& choice = getLowerPanelChoice (context);
    const auto selectionChanges = context.getSongSelection().getChangeCount();
    const auto songVersion = context.getSongVersion();

    if (const auto& last = choice.lastRead;
        last.has_value() && last->selectionChanges == selectionChanges && last->songVersion == songVersion && last->writes == choice.writes)
        return last->chosen;

    // What the selection names now; else the track chosen last, while it is there (the master, an empty ID, always is).
    auto chosen = findNamedChannel (context, *song);

    if (! chosen.has_value() && choice.kept.has_value() && (! choice.kept->isValid() || getTrackKind (*song, *choice.kept).has_value()))
        chosen = choice.kept;

    choice.lastRead = LowerPanelChoice::Read { selectionChanges, songVersion, choice.writes, chosen };
    return chosen;
}

std::optional<TrackID> getShownChannel (const ProjectContext& context)
{
    if (findSong (context) == nullptr)
        return {};

    if (const auto chosen = getChosenChannel (context))
        return chosen;

    return getInspectedChannel (context);
}

void followClipEditor (ProjectContext& context, ClipID clip)
{
    auto* song = findSong (context);
    const auto value = song != nullptr ? getClipValue (*song, clip) : std::nullopt;

    if (! value.has_value() || getTrackKind (*song, value->track) != TrackValue::Kind::track)
        return;

    // The clip it edits, and its track as the one chosen last, unless the selection names a device or a track, which choose it
    // as long as they are selected.
    const auto before = getShownChannel (context);
    auto& choice = getLowerPanelChoice (context);
    keep (choice, namesChannel (context) ? choice.kept : std::optional (value->track), clip);

    // Nothing in the selection changed, but what its listeners show of it did: they read it again.
    if (getShownChannel (context) != before)
        getSelection (context).sendChangeMessage();
}

//==============================================================================
float faderPositionToDecibels (float position)
{
    return engine::faderPositionToDecibels (position);
}

float decibelsToFaderPosition (float decibels)
{
    return engine::decibelsToFaderPosition (decibels);
}

ParameterHandle getVolume (ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);

    if (song == nullptr || ! isTrack (*song, id))
        return {};

    return makeParameterHandle (*song, { getFader (*song, id), getVolumeParameterID (*song, id) });
}

ParameterHandle getPan (ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);

    if (song == nullptr || ! isTrack (*song, id) || getPanParameterID (*song, id).isEmpty())
        return {};

    return makeParameterHandle (*song, { getFader (*song, id), getPanParameterID (*song, id) });
}

namespace
{
    // A channel's meter (a track's by its ID, the master's by 0) in Phazite's engine, while it plays the project: nullptr
    // for a plain folder, which has no sound of its own.
    engine::LevelMeter* findMeter (const ProjectContext& context, std::int64_t id)
    {
        auto* song = findSong (context);

        // A track's while it is the song's (the engine may play one deleted a moment ago), the master's always.
        if (auto* session = song != nullptr ? findPlayingSession (*song) : nullptr)
            if (id == 0 || hasTrack (*song, TrackID::fromRaw ((std::uint64_t) id)))
                if (auto* strip = session->getPlayer().findStrip (id))
                    return &strip->getChannel().getMeter();

        return nullptr;
    }
} // namespace

LevelSource getLevel (ProjectContext& context, TrackID id)
{
    if (findSong (context) == nullptr || ! id.isValid())
        return {};

    // Found again at each refresh: the strip comes and goes as the engine plays another plan.
    return makeLevelSource ([&context, id] { return findMeter (context, (std::int64_t) id.getRaw()); });
}

namespace
{
    ParameterHandle getHandle (ProjectContext& context, TrackID id, TrackProperty property)
    {
        return property == TrackProperty::volume ? getVolume (context, id) : getPan (context, id);
    }

    // Each of the tracks that has the property given what is worked out from its own value, as one step.
    void setEachTrack (ProjectContext& context, const std::vector<TrackID>& ids, TrackProperty property,
                       const std::function<double (double own)>& valueOf)
    {
        auto* song = findSong (context);

        if (song == nullptr)
            return;

        const UndoStep step (*song, property == TrackProperty::volume ? deviceSteps::changeVolume : deviceSteps::changePan);

        for (const auto id : ids)
        {
            const auto own = getTrackProperty (context, id, property);
            auto handle = getHandle (context, id, property);

            if (! own.has_value())
                continue;

            const auto value = valueOf (*own);
            handle.setValue (property == TrackProperty::volume ? decibelsToFaderPosition ((float) value)
                                                               : (float) juce::jlimit (-1.0, 1.0, value));
        }
    }
} // namespace

std::optional<double> getTrackProperty (ProjectContext& context, TrackID id, TrackProperty property)
{
    const auto handle = getHandle (context, id, property);

    if (! handle.isValid())
        return {};

    const auto value = handle.getBaseValue();
    return property == TrackProperty::volume ? (double) faderPositionToDecibels (value) : (double) value;
}

void changeTracks (ProjectContext& context, const std::vector<TrackID>& ids, TrackProperty property, double amount)
{
    if (! std::isfinite (amount)) // typed: what is no finite number changes nothing (known bug 148)
        return;

    if (property == TrackProperty::pan)
    {
        setEachTrack (context, ids, property, [amount] (double own) { return own + amount; });
        return;
    }

    // Of volumes: a silent track has no part in the others' balance, and none is turned down to silence, which it wouldn't come
    // back from.
    static constexpr double silence = LevelSource::silenceDb, quietest = silence + 0.1;
    const auto someHeard = std::any_of (ids.begin(), ids.end(), [&context] (TrackID id)
                                        { return getTrackProperty (context, id, TrackProperty::volume).value_or (silence) > silence; });

    setEachTrack (context, ids, property,
                  [amount, someHeard] (double own)
                  {
                      if (own > silence)
                          return std::max (quietest, own + amount);

                      return someHeard ? own : own + amount;
                  });
}

void setTracksTo (ProjectContext& context, const std::vector<TrackID>& ids, TrackProperty property, double value)
{
    if (std::isfinite (value)) // typed: what is no finite number changes nothing (known bug 148)
        setEachTrack (context, ids, property, [value] (double) { return value; });
}

ParameterHandle getMasterVolume (ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr ? makeParameterHandle (*song, { getFader (*song, {}), getVolumeParameterID (*song, {}) }) : ParameterHandle();
}

LevelSource getMasterLevel (ProjectContext& context)
{
    return makeLevelSource ([&context] { return findMeter (context, 0); });
}

std::optional<MuteSolo> getMuteSolo (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);

    if (song == nullptr || ! isTrack (*song, id))
        return {};

    return MuteSolo { isTrackMuted (*song, id, false), isTrackSoloed (*song, id), isSilencedBySolo (*song, id) };
}

void toggleMute (ProjectContext& context, TrackID id)
{
    if (auto* song = findSong (context))
        toggleTracksMuted (*song, { id });
}

void toggleSolo (ProjectContext& context, TrackID id)
{
    if (auto* song = findSong (context))
        toggleTracksSoloed (*song, { id });
}

void toggleSoloAlone (ProjectContext& context, TrackID id)
{
    if (auto* song = findSong (context); song != nullptr && isTrack (*song, id))
        toggleSoloAlone (*song, id);
}

void setMixedAsBus (ProjectContext& context, TrackID id, bool bus)
{
    if (auto* song = findSong (context))
        setMixedAsBus (*song, id, bus);
}

//==============================================================================
bool DeviceSlot::operator== (const DeviceSlot& other) const noexcept
{
    return id == other.id && name == other.name && isOn == other.isOn && hasMix == other.hasMix
           && juce::exactlyEqual (latencySeconds, other.latencySeconds) && isContainer == other.isContainer
           && isInstrument == other.isInstrument && opensWindow == other.opensWindow && popsOut == other.popsOut
           && windowOpen == other.windowOpen && frozen == other.frozen && crashed == other.crashed && loading == other.loading
           && didntLoad == other.didntLoad && whyNotLoaded == other.whyNotLoaded && hasSidechain == other.hasSidechain
           && sidechain == other.sidechain;
}

std::optional<DeviceSlot> getInstrument (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);
    const auto instrument = song != nullptr && isTrack (*song, id) ? getInstrument (*song, id) : DeviceID();

    if (! instrument.isValid())
        return {};

    return makeDeviceSlot (context, instrument);
}

std::vector<DeviceSlot> getEffects (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);
    return song != nullptr ? makeSlots (context, getEffects (*song, id)) : std::vector<DeviceSlot>();
}

bool canHoldInstrument (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);
    return song != nullptr && getTrackKind (*song, id) == TrackValue::Kind::track;
}

bool takesInstrumentDropped (const ProjectContext& context, TrackID id)
{
    // As placeDevice() places one: by its rule (internal/Mixer.h).
    auto* song = findSong (context);
    return song != nullptr && takesInstrument (*song, id);
}

bool takesInstrumentOn (const ProjectContext& context, DeviceID id)
{
    // A Sampler, whichever track it is on, a frozen one's too, whose freeze its new instrument then ends (Freeze.h).
    auto* song = findSong (context);
    return song != nullptr && isSampler (*song, id);
}

std::vector<ParameterHandle> getKeyControls (ProjectContext& context, DeviceID id, int maximum)
{
    std::vector<ParameterHandle> handles;

    if (auto* song = findSong (context))
        for (const auto& parameterID : phazite::getKeyControls (*song, id, maximum))
            handles.push_back (makeParameterHandle (*song, { id, parameterID }));

    return handles;
}

MixHandle getMix (ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);
    return song != nullptr && holdsDevice (*song, id) ? makeMixHandle (*song, id) : MixHandle();
}

void setDeviceOn (ProjectContext& context, DeviceID id, bool on)
{
    auto* song = findSong (context);

    if (song == nullptr || ! holdsDevice (*song, id))
        return;

    // An instrument stays on: its track's switch mutes it (the owner, 2026-11-01: with one instrument a track, its own switch
    // was a second way to silence the track).
    if (! on && getInstrument (*song, getDeviceChannel (*song, id)) == id)
        return;

    setDeviceOn (*song, id, on);
}

void moveEffect (ProjectContext& context, DeviceID id, int places)
{
    auto* song = findSong (context);

    if (song == nullptr || ! holdsDevice (*song, id))
        return;

    const auto indexOf = [] (const std::vector<DeviceID>& devices, DeviceID device)
    { return (int) std::distance (devices.begin(), std::find (devices.begin(), devices.end(), device)); };

    // Among its chain's devices, in a container (after its instrument, in an instrument container's).
    if (const auto chain = findChainOf (*song, id); chain.isValid())
    {
        const auto devices = getChainDevices (*song, chain);
        const auto first = getChainInstrument (*song, chain).isValid() ? 1 : 0;
        const auto target = indexOf (devices, id) + places;

        if (target >= first && target < (int) devices.size() && id != getChainInstrument (*song, chain))
        {
            const UndoStep step (*song, words::steps::moveDevice);
            moveInChain (*song, id, target);
        }

        return;
    }

    // Among the channel's effects, which follow its instrument among all its devices.
    const auto channel = getDeviceChannel (*song, id);
    const auto effects = getEffects (*song, channel);
    const auto all = getDevices (*song, channel);
    const auto target = indexOf (effects, id) + places;

    if (indexOf (effects, id) < (int) effects.size() && juce::isPositiveAndBelow (target, (int) effects.size()))
        moveDevice (*song, id, indexOf (all, effects[(size_t) target]));
}

void removeDevice (ProjectContext& context, DeviceID id)
{
    if (auto* song = findSong (context))
        removeDevice (*song, id);
}

void replaceEffect (ProjectContext& context, DeviceID id, const DeviceType& type)
{
    auto* song = findSong (context);

    if (song == nullptr || type.isInstrument || ! holdsDevice (*song, id) || isInstrument (*song, id))
        return;

    const UndoStep step (*song, words::steps::replaceDevice (getDeviceName (*song, id), type.name));
    auto replacement = makeDevice (*song, type);
    const auto indexOf = [] (const std::vector<DeviceID>& devices, DeviceID device)
    { return (int) std::distance (devices.begin(), std::find (devices.begin(), devices.end(), device)); };

    // The new one where the old one is, then the old one out (a bus keeps a device all along).
    if (const auto chain = findChainOf (*song, id); chain.isValid())
        insertIntoChain (*song, chain, std::move (replacement), indexOf (getChainDevices (*song, chain), id));
    else if (const auto channel = getDeviceChannel (*song, id); channel.isValid())
        insertDevice (*song, channel, std::move (replacement), indexOf (getDevices (*song, channel), id));

    removeDevice (*song, id);
}

void removeDeviceWithPluginStates (ProjectContext& context, DeviceID id)
{
    const auto* song = findSong (context);
    context.withPluginStates (song != nullptr && holdsPluginWithin (*song, id),
                              [&context, id] (bool go)
                              {
                                  if (go)
                                      removeDevice (context, id);
                              });
}

void replaceEffectWithPluginStates (ProjectContext& context, DeviceID id, const DeviceType& type)
{
    const auto* song = findSong (context);
    context.withPluginStates (song != nullptr && holdsPluginWithin (*song, id),
                              [&context, id, type] (bool go)
                              {
                                  if (go)
                                      replaceEffect (context, id, type);
                              });
}

void reloadDevice (ProjectContext& context, DeviceID id, std::function<void (std::optional<juce::String>)> then)
{
    auto* song = findSong (context);

    if (song == nullptr || ! needsReload (*song, id))
        return;

    reloadPlugin (*song, id,
                  [then = std::move (then)] (bool reloaded, const juce::String& error)
                  {
                      if (then != nullptr)
                          then (reloaded ? std::nullopt
                                         : std::optional (error.isNotEmpty() ? error : juce::String (plugins::loading::didntLoad)));
                  });
}

bool wasReloadedFromProject (ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);
    auto* session = song != nullptr ? findSession (*song) : nullptr;
    return session != nullptr && session->getPlugins().wasReloadedFromSong (id);
}

void showDeviceWindow (ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);
    auto* windows = getDeviceWindows (context);

    if (song != nullptr && windows != nullptr && (opensWindow (*song, id) || popsOut (*song, id)) && ! isFrozenDevice (*song, id))
        windows->show (id);
}

bool isDeviceWindowOpen (const ProjectContext& context, DeviceID id)
{
    auto* windows = getDeviceWindows (context);
    return windows != nullptr && windows->isOpen (id);
}

bool isDeviceWindowOpening (const ProjectContext& context, DeviceID id)
{
    auto* windows = getDeviceWindows (context);
    return windows != nullptr && windows->isOpening (id);
}

DeviceHandle getDeviceHandle (ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);
    return song != nullptr ? makeDeviceHandle (*song, id) : DeviceHandle();
}

std::optional<TrackID> getDeviceChannel (const ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);

    if (song == nullptr || ! holdsDevice (*song, id))
        return {};

    // A container's devices are on its channel (containers don't nest); the master's, which the mixer calls the master, by
    // an empty ID.
    const auto channel = getDeviceChannel (*song, id);
    return channel == getMasterID (*song) ? TrackID() : channel;
}

std::vector<DeviceType> getDeviceTypes (const ProjectContext& context)
{
    return getEngineContext (context).getDeviceTypes();
}

void chooseInstrument (ProjectContext& context, TrackID id, const DeviceType& type)
{
    if (auto* song = findSong (context); song != nullptr && canHoldInstrument (context, id))
        chooseInstrument (*song, id, type);
}

void chooseInstrumentWithPluginStates (ProjectContext& context, TrackID id, const DeviceType& type)
{
    const auto* song = findSong (context);
    context.withPluginStates (song != nullptr && holdsPluginWithin (*song, getInstrument (*song, id)),
                              [&context, id, type] (bool go)
                              {
                                  if (go)
                                      chooseInstrument (context, id, type);
                              });
}

void addEffect (ProjectContext& context, TrackID id, const DeviceType& type)
{
    if (auto* song = findSong (context); song != nullptr && (! id.isValid() || isTrack (*song, id)))
        addEffect (*song, id, type);
}

bool addDeviceTo (ProjectContext& context, TrackID id, const DeviceType& type)
{
    auto* song = findSong (context);

    if (song == nullptr || (id.isValid() && ! isTrack (*song, id)))
        return false;

    return addDeviceTo (*song, id, type, &getSelection (context)).isValid(); // selects a track made for it
}

//==============================================================================
std::vector<Feeder> getFeeders (const ProjectContext& context, TrackID id)
{
    std::vector<Feeder> feeders;
    auto* song = findSong (context);

    if (song == nullptr)
        return feeders;

    const auto tracks = getTracksValue (*song); // a copy, which shares what it holds

    for (const auto& each : getFeeders (*song, id))
    {
        // By its output: one saved, not the folder it is in.
        if (! each.send.isValid())
            if (const auto* from = tracks.tracks.find (each.from.getRaw()); from == nullptr || from->output != id)
                continue;

        feeders.push_back ({ .from = each.from, .name = getTrackName (*song, each.from), .send = each.send });
    }

    return feeders;
}

juce::String getPadSourceName (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);
    const auto pad = song != nullptr ? getTrackPad (*song, id) : std::nullopt;
    return pad.has_value() ? getTrackName (*song, getDeviceChannel (*song, pad->sampler)) : juce::String();
}

std::vector<Send> getSends (const ProjectContext& context, TrackID id)
{
    std::vector<Send> sends;

    if (auto* song = findSong (context))
        for (const auto& send : getSendValues (*song, id))
            sends.push_back ({ .id = send.id,
                               .to = send.to,
                               .name = getTrackName (*song, send.to),
                               .colour = getColour (*song, send.to),
                               .preFader = send.preFader });

    return sends;
}

ParameterHandle getSendLevel (ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);
    return song != nullptr ? makeParameterHandle (*song, { id, schema::sendLevelParameter }) : ParameterHandle();
}

void setPreFader (ProjectContext& context, DeviceID id, bool preFader)
{
    if (auto* song = findSong (context))
        setPreFader (*song, id, preFader);
}

void removeSend (ProjectContext& context, DeviceID id)
{
    if (auto* song = findSong (context))
        removeSend (*song, id);
}

std::vector<ConnectionChoice> getSendChoices (const ProjectContext& context, TrackID from)
{
    std::vector<ConnectionChoice> choices;
    auto* song = findSong (context);

    if (song == nullptr || ! hasSound (*song, from))
        return choices;

    // Those whose sound comes into it already, once for all of them: a send to one would bring its own back.
    const auto feeding = getTracksFeeding (*song, from);
    std::vector<ConnectionChoice> others;

    for (const auto to : getTrackIDs (*song))
    {
        if (to == from || ! hasSound (*song, to))
            continue;

        const auto feeders = getFeeders (*song, to);
        const auto isSentTo = std::any_of (feeders.begin(), feeders.end(), [] (const auto& each) { return each.send.isValid(); });
        ConnectionChoice choice { .channel = to,
                                  .name = getTrackName (*song, to),
                                  .colour = getColour (*song, to),
                                  .connected = findSendFromTo (*song, from, to).isValid() };

        if (contains (feeding, to))
            choice.whyNot = words::outputs::goesInto (getTrackName (*song, from));

        (isSentTo ? choices : others).push_back (std::move (choice));
    }

    choices.insert (choices.end(), others.begin(), others.end());
    return choices;
}

std::vector<ConnectionChoice> getSourceChoices (const ProjectContext& context, TrackID to)
{
    std::vector<ConnectionChoice> choices;
    auto* song = findSong (context);

    if (song == nullptr || ! hasSound (*song, to))
        return choices;

    // Those its own sound goes into, once for all of them: a send from one would bring it back.
    const auto fed = getTracksSoundFedBy (*song, to);
    const auto name = getTrackName (*song, to);

    for (const auto from : getTrackIDs (*song))
    {
        if (from == to || ! hasSound (*song, from))
            continue;

        const auto sends = findSendFromTo (*song, from, to).isValid();
        const auto playsInto = getOutput (*song, from) == to;
        ConnectionChoice choice { .channel = from,
                                  .name = getTrackName (*song, from),
                                  .colour = getColour (*song, from),
                                  .connected = sends || playsInto };

        if (contains (fed, from))
            choice.whyNot = words::sidechains::comesFrom (name);
        else if (playsInto && ! sends)
            choice.whyNot = words::outputs::playsInto (name);

        choices.push_back (std::move (choice));
    }

    return choices;
}

void addSendTo (ProjectContext& context, TrackID from, TrackID to)
{
    if (auto* song = findSong (context))
        addSendTo (*song, from, to);
}

TrackID addSendToNewTrack (ProjectContext& context, TrackID from)
{
    auto* song = findSong (context);
    return song != nullptr ? addSendToNewTrack (*song, from) : TrackID();
}

TrackID addSendToNewTrackWith (ProjectContext& context, TrackID from, const DeviceType& type)
{
    auto* song = findSong (context);
    return song != nullptr ? addSendToNewTrackWith (*song, from, type) : TrackID();
}

//==============================================================================
std::vector<OutputChoice> getOutputChoices (const ProjectContext& context, TrackID id)
{
    std::vector<OutputChoice> choices;
    auto* song = findSong (context);

    if (song == nullptr || ! canChooseOutput (context, id))
        return choices;

    using Kind = OutputChoice::Kind;
    const auto current = getOutput (*song, id);
    const auto none = hasNoOutput (*song, id);
    choices.push_back ({ {}, juce::String (words::outputs::master), Kind::master, ! current.isValid() && ! none });

    // The buses, in the playlist's order: not the channel itself, nor a folder inside it; then, under
    // them, every track but itself. Each greyed where its sound would come back to the channel (Mixer.h: getWhyNotOutput()):
    // into a bus, a track or a bus goes into its folder, its sound into the bus as a saved output's would.
    for (const auto other : getTrackIDs (*song))
        if (other != id && isBus (*song, other) && ! isInFolder (*song, other, id))
            choices.push_back ({ other, getTrackName (*song, other), Kind::bus, other == current, getWhyNotOutput (*song, id, other),
                                 getColour (*song, other) });

    for (const auto other : getTrackIDs (*song))
        if (other != id && getTrackKind (*song, other) == TrackValue::Kind::track)
            choices.push_back ({ other, getTrackName (*song, other), Kind::track, other == current, getWhyNotOutput (*song, id, other),
                                 getColour (*song, other) });

    choices.push_back ({ {}, juce::String (words::outputs::none), Kind::none, none });
    return choices;
}

bool canChooseOutput (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);
    return song != nullptr && hasSound (*song, id);
}

void setOutput (ProjectContext& context, TrackID id, TrackID output)
{
    auto* song = findSong (context);

    if (song == nullptr || ! canChooseOutput (context, id) || (getOutput (*song, id) == output && ! hasNoOutput (*song, id))
        || getWhyNotOutput (*song, id, output).isNotEmpty())
        return;

    const auto isBusOutput = output.isValid() && isBus (*song, output);

    if (isBusOutput && isInFolder (*song, output, id))
        return;

    const UndoStep step (*song, words::steps::changeOutput);

    // Into a track: its saved output, where it is.
    if (output.isValid() && ! isBusOutput)
    {
        setSavedOutput (*song, id, output);
        return;
    }

    // Into a bus or to the master: where it is in the folders, without a saved output. The field cleared
    // first with no look for loops, the track moved, and the loops looked for once where it ends: its sound falling back to
    // the bus it leaves, for a moment, could close a loop that the move then opens again, and another channel's output
    // would go for nothing.
    setTrackFields (*song, id, [] (TrackValue& value) { value.setOutput ({}); });

    if (isBusOutput)
    {
        if (getOutput (*song, id) != output)
            moveTrackIntoFolder (*song, id, output);
    }
    else
    {
        // Out of its buses, after the outermost: a plain folder around them keeps it.
        TrackID outermost;

        for (auto parent = getParentFolder (*song, id); parent.isValid(); parent = getParentFolder (*song, parent))
            if (isBus (*song, parent))
                outermost = parent;

        if (outermost.isValid())
            moveTracksAfter (*song, { id }, outermost);
    }

    forgetSoundLoops (*song);
}

void setNoOutput (ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);

    if (song == nullptr || ! canChooseOutput (context, id) || hasNoOutput (*song, id))
        return;

    const UndoStep step (*song, words::steps::changeOutput);
    setSavedOutputNone (*song, id);
}

//==============================================================================
bool hasSidechain (const ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);
    return song != nullptr && hasSidechain (*song, id);
}

std::vector<SidechainChoice> getSidechainChoices (const ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);
    return song != nullptr ? describeSidechainChoices (*song, id) : std::vector<SidechainChoice>();
}

TrackID getSidechainSource (const ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);
    return song != nullptr ? getSidechainSource (*song, id) : TrackID();
}

void setSidechainSource (ProjectContext& context, DeviceID id, TrackID source)
{
    if (auto* song = findSong (context))
        setSidechainSource (*song, id, source);
}

std::vector<SidechainChoice> getDuckUnderChoices (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);
    return song != nullptr && hasSound (*song, id) ? describeTracksToListenTo (*song, id) : std::vector<SidechainChoice>();
}

DeviceID duckUnder (ProjectContext& context, TrackID ducked, TrackID key)
{
    auto* song = findSong (context);
    return song != nullptr && hasSound (*song, ducked) && hasSound (*song, key) ? duckUnder (*song, ducked, key) : DeviceID();
}

//==============================================================================
float getCpuLoad (const ProjectContext& context, TrackID channel)
{
    // As Phazite's engine plays them, while it plays the project: a container is a mix around its devices, which play as
    // the channel's other devices do.
    const auto* song = findSong (context);
    const auto* session = song != nullptr ? findPlayingSession (*song) : nullptr;

    if (session == nullptr)
        return 0.0f;

    auto load = 0.0f;

    const auto add = [&] (DeviceID id)
    {
        if (const auto* node = session->getPlayer().findDevice ((std::int64_t) id.getRaw()))
            load += node->getLoad();
    };

    for (const auto id : getDevices (*song, channel))
    {
        add (id);

        if (isContainer (*song, id))
            for (const auto inside : getContainerDevices (*song, id))
                add (inside);
    }

    return load;
}

std::vector<ChannelLoad> getHeaviestChannels (const ProjectContext& context, size_t most)
{
    std::vector<ChannelLoad> loads;
    const auto* song = findSong (context);

    if (song == nullptr)
        return loads;

    const auto add = [&] (TrackID channel, const juce::String& name)
    {
        if (const auto load = getCpuLoad (context, channel); load >= 0.01f)
            loads.push_back ({ name, load });
    };

    for (const auto track : getTrackIDs (*song))
        add (track, getTrackName (*song, track));

    add ({}, words::outputs::master);
    std::stable_sort (loads.begin(), loads.end(), [] (const ChannelLoad& a, const ChannelLoad& b) { return a.load > b.load; });
    loads.resize (std::min (loads.size(), most));
    return loads;
}

//==============================================================================
std::vector<Connection> getConnections (const ProjectContext& context)
{
    std::vector<Connection> connections;
    auto* song = findSong (context);

    if (song == nullptr)
        return connections;

    for (const auto track : getTrackIDs (*song))
    {
        // A plain folder has no sound of its own to send anywhere, and a channel without an output sends it by its sends alone.
        if (hasSound (*song, track) && ! hasNoOutput (*song, track))
            connections.push_back ({ Connection::Kind::output, track, getOutput (*song, track), {} });

        for (const auto& send : getSendValues (*song, track))
            connections.push_back ({ Connection::Kind::send, track, send.to, send.id });

        // Its devices', in its containers' chains too.
        for (const auto& device : getDeviceOutline (*song, track))
            if (hearsSidechain (*song, device.id))
                connections.push_back ({ Connection::Kind::sidechain, getSidechainSource (*song, device.id), track, device.id });
    }

    return connections;
}

//==============================================================================
std::optional<Loudness> getLoudness (const ProjectContext& context)
{
    // Phazite's engine's own meter of what goes out, while it plays the project.
    auto* song = findSong (context);
    auto* session = song != nullptr ? findPlayingSession (*song) : nullptr;

    if (session == nullptr)
        return {};

    const auto readings = session->getEngine().getLoudnessMeter().getReadings();
    return Loudness { readings.momentary, readings.shortTerm, readings.integrated, readings.truePeak };
}

void resetLoudness (ProjectContext& context)
{
    if (auto* song = findSong (context))
        if (auto* session = findPlayingSession (*song))
            session->getEngine().getLoudnessMeter().reset();
}

//==============================================================================
double getEngineDelaySeconds (const ProjectContext& context)
{
    auto* song = findSong (context);

    if (song == nullptr || getPlaybackHost (getEngineContext (context)).isLowLatency())
        return 0.0;

    auto* session = findPlayingSession (*song);
    const auto* plan = session != nullptr ? session->getEngine().getPlan() : nullptr;
    return plan != nullptr ? engine::Engine::getOutputLatency (*plan) / session->getEngine().getSampleRate() : 0.0;
}

DelayCompensation getDelayCompensation (const ProjectContext& context)
{
    DelayCompensation compensation;
    auto* song = findSong (context);

    if (song == nullptr)
        return compensation;

    // Each device's, as Phazite's engine plays it, while it plays the project: the master's first, then the channels'.
    auto& host = getPlaybackHost (getEngineContext (context));
    std::vector<TrackID> channels { TrackID() };

    for (const auto track : getTrackIDs (*song))
        channels.push_back (track);

    for (const auto channel : channels)
    {
        const auto on = channel.isValid() ? getTrackName (*song, channel) : juce::String (words::outputs::master);

        for (const auto device : getDevices (*song, channel))
        {
            if (const auto latency = getLatencySeconds (*song, device, host); latency > 0.0)
            {
                // Its name alone on a track called by it.
                const auto name = getDeviceName (*song, device);
                compensation.devices.push_back ({ on == name ? name : juce::String (words::latencyOn (name, on)), latency });
            }
        }
    }

    std::stable_sort (compensation.devices.begin(), compensation.devices.end(),
                      [] (const auto& a, const auto& b) { return a.second > b.second; });

    // What the engine waits for, the longest of its paths; the latest device while it plays nothing. None while Low Latency
    // is on, which turns delay compensation off.
    if (! host.isLowLatency())
    {
        auto* session = findPlayingSession (*song);

        if (session != nullptr && session->getEngine().getPlan() != nullptr)
            compensation.seconds = getEngineDelaySeconds (context);
        else if (! compensation.devices.empty())
            compensation.seconds = compensation.devices.front().second;
    }

    return compensation;
}
} // namespace phazite
