// SPDX-License-Identifier: AGPL-3.0-or-later
// The app's player of a project context (ProjectPlayer.h), which the engine context makes (model/engine/EngineContext.h): the
// playback session of the song the context holds (model/playback/internal/PlaybackSession.h), made as the context takes the song
// and gone as it lets go of it. It hears the plug-in host for the context: a plug-in whose helper went, or that was loaded again,
// changes what its device shows. Message thread only.
#pragma once

#include "ProjectPlayer.h"

#include <juce_events/juce_events.h>

#include <memory>
#include <vector>

namespace phazite
{
class PlaybackHost;
class PlaybackSession;

class ContextPlayer final : public ProjectPlayer,
                            private juce::ChangeListener
{
public:
    // On the engine's host, which outlives it.
    ContextPlayer (PlaybackHost&, PlayerListener&);
    ~ContextPlayer() override;

    void setSong (Song*) override;
    std::vector<PluginIdentity> getKnownPlugins() const override;

private:
    PlaybackHost& host;
    PlayerListener& listener;
    std::unique_ptr<PlaybackSession> session; // of the song it was given, or none

    void changeListenerCallback (juce::ChangeBroadcaster*) override { listener.pluginsChanged(); }

    JUCE_DECLARE_NON_COPYABLE (ContextPlayer)
};
} // namespace phazite
