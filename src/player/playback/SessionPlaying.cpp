// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SessionPlaying.h"
#include "devices/drums/DrumSampler.h"
#include "engine/nodes/Comparison.h"
#include "engine/nodes/DeviceNode.h"
#include "internal/PlaybackSession.h"
#include "model/base/ParameterRef.h"
#include "model/base/internal/TempoMapValue.h"
#include "model/transport/internal/Playhead.h"
#include "player/plugins/internal/PluginInstances.h"
#include "player/transport/internal/Playback.h"
#include "player/transport/internal/Take.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

namespace phazite
{
SessionPlaying::SessionPlaying (PlaybackSession& s)
    : session (s)
{
}

bool SessionPlaying::isPlaying() const
{
    return session.isPlayingProject() && session.isPlaying();
}

BeatPosition SessionPlaying::getPlayhead() const
{
    return session.isPlayingProject() ? session.getPlayhead() : getPlayStartBeat (session.getSong());
}

bool SessionPlaying::isRecording() const
{
    return session.isRecording();
}

bool SessionPlaying::isRendering() const
{
    return session.isLentToRender();
}

std::optional<float> SessionPlaying::getPlayedValue (const ParameterRef& parameter, bool withModulation) const
{
    if (! session.isPlayingProject() || ! session.getPlayer().isMoved (parameter))
        return {};

    return session.getPlayer().getPlayedValue (parameter, withModulation);
}

double SessionPlaying::getLatencySeconds (DeviceID device) const
{
    return session.getLatencySeconds (device);
}

TrackID SessionPlaying::getLiveTrack() const
{
    return session.getLiveTrack();
}

LoadedPlugins& SessionPlaying::getPlugins()
{
    return session.getPlugins();
}

void SessionPlaying::movePlayhead (BeatPosition position)
{
    if (! session.isPlayingProject())
        return;

    if (! session.isRecording())
    {
        session.locate (position);
        return;
    }

    // While it records, recording goes on from there, as Ableton Live's does after a jump: what was recorded so far is kept
    // as Stop keeps it, a Record step of its own (after the drag under way, if there is one, which its Escape would otherwise
    // take back), and another take starts where the playhead lands.
    session.locateWhileRecording (position,
                                  [this] (std::unique_ptr<Take> take)
                                  {
                                      take->end();
                                      session.placeTake (std::move (take));
                                  });
}

void SessionPlaying::play()
{
    if (! session.isPlayingProject())
        return;

    session.locate (getPlayStartBeat (session.getSong()));
    session.play();
}

void SessionPlaying::stop()
{
    stopAndReturn (session.getSong());
}

void SessionPlaying::chaseControls()
{
    session.chaseControls();
}

bool SessionPlaying::playNotes (TrackID track, const std::vector<int>& pitches, int velocity, int channel)
{
    if (! session.isPlayingProject())
        return false;

    session.playGuideNotes ((std::int64_t) track.getRaw(), pitches, velocity, channel);
    return true;
}

void SessionPlaying::stopNotes (TrackID track)
{
    session.stopGuideNotes ((std::int64_t) track.getRaw());
}

void SessionPlaying::playPad (DeviceID drumSampler, int pad)
{
    if (! session.isPlayingProject())
        return;

    if (auto* node = session.getPlayer().findDevice ((std::int64_t) drumSampler.getRaw()))
        if (auto* drums = dynamic_cast<devices::DrumSampler*> (&node->getRunner().getProcessor()))
            drums->audition (pad, 1.0f);
}

void SessionPlaying::setMidiLearning (bool learning)
{
    session.setMidiLearning (learning);
}

void SessionPlaying::followMidiLinks()
{
    session.followMidiLinks();
}

void SessionPlaying::setBounceBeside (const juce::File& bounce, const TempoMapValue& tempo)
{
    session.getPlayer().setComparison (SongPlayer::Comparison { bounce, tempo });
    session.update();
}

void SessionPlaying::clearBounceBeside()
{
    session.getPlayer().setComparison (std::nullopt);
    session.update();
}

void SessionPlaying::hearBounce (bool heard)
{
    if (auto* comparison = session.getPlayer().getComparisonState())
        comparison->hear (heard);
}

void SessionPlaying::endComparison()
{
    if (auto* comparison = session.getPlayer().getComparisonState())
        comparison->end();
}
} // namespace phazite
