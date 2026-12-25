// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PlayedLevels.h"
#include "internal/LevelSource.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/internal/ProjectContext.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"

#include <PhaziteText/model-mixer.h>
#include <PhaziteText/player-mixer.h>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::player::mixer;
namespace outputs = ::phazite::text::model::mixer::outputs; // the master, as the mixer names it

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

LevelSource getMasterLevel (ProjectContext& context)
{
    return makeLevelSource ([&context] { return findMeter (context, 0); });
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

    add ({}, outputs::master);
    std::stable_sort (loads.begin(), loads.end(), [] (const ChannelLoad& a, const ChannelLoad& b) { return a.load > b.load; });
    loads.resize (std::min (loads.size(), most));
    return loads;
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
    auto* session = getSession (context);

    if (session == nullptr || ! session->isPlayingProject() || session->getHost().isLowLatency())
        return 0.0;

    const auto* plan = session->getEngine().getPlan();
    return plan != nullptr ? engine::Engine::getOutputLatency (*plan) / session->getEngine().getSampleRate() : 0.0;
}

DelayCompensation getDelayCompensation (const ProjectContext& context)
{
    DelayCompensation compensation;
    auto* song = findSong (context);
    auto* session = getSession (context);

    if (song == nullptr || session == nullptr)
        return compensation;

    // Each device's, as Phazite's engine plays it, while it plays the project: the master's first, then the channels'.
    std::vector<TrackID> channels { TrackID() };

    for (const auto track : getTrackIDs (*song))
        channels.push_back (track);

    for (const auto channel : channels)
    {
        const auto on = channel.isValid() ? getTrackName (*song, channel) : juce::String (outputs::master);

        for (const auto device : getDevices (*song, channel))
        {
            if (const auto latency = session->getLatencySeconds (device); latency > 0.0)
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
    if (! session->getHost().isLowLatency())
    {
        if (session->isPlayingProject() && session->getEngine().getPlan() != nullptr)
            compensation.seconds = getEngineDelaySeconds (context);
        else if (! compensation.devices.empty())
            compensation.seconds = compensation.devices.front().second;
    }

    return compensation;
}
} // namespace phazite
