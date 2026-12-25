// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ContextPlayer.h"
#include "model/playback/internal/PlaybackHost.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/plugins/internal/PluginHost.h"

#include <memory>
#include <vector>

namespace phazite
{
ContextPlayer::ContextPlayer (PlaybackHost& h, PlayerListener& l)
    : host (h),
      listener (l)
{
    host.getPluginHost().addChangeListener (this);
}

ContextPlayer::~ContextPlayer()
{
    host.getPluginHost().removeChangeListener (this);
}

void ContextPlayer::setSong (Song* song)
{
    session = nullptr;

    if (song == nullptr)
        return;

    session = std::make_unique<PlaybackSession> (*song, host);
    session->onProblem = [this] (const juce::String& title, const juce::String& message) { listener.playerHasProblem (title, message); };
    session->onMidiController = [this] (int channel, int number, int value) { listener.controllerMoved (channel, number, value); };
}

std::vector<PluginIdentity> ContextPlayer::getKnownPlugins() const
{
    return host.getPluginHost().getIdentities();
}
} // namespace phazite
