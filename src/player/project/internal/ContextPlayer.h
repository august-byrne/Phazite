// SPDX-License-Identifier: AGPL-3.0-or-later
// The app's player of a project context (ProjectPlayer.h), which the engine context makes (player/engine/EngineContext.h): the
// playback session of the song the context holds (player/playback/internal/PlaybackSession.h), made as the context takes the song
// and gone as it lets go of it. It hears the plug-in host for the context: a plug-in whose helper went, or that was loaded again,
// changes what its device shows. Its renders are exports (Export.h, DawProjectExport.h). It also keeps the latest check of the
// song's mix, which another song's coming forgets. Message thread only.
#pragma once

#include "model/project/internal/ProjectPlayer.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <vector>

namespace phazite
{
class MixCheck;
class PlaybackHost;
class PlaybackSession;
class ProjectContext;

class ContextPlayer final : public ProjectPlayer,
                            private juce::ChangeListener
{
public:
    // On the engine's host, which outlives it.
    ContextPlayer (PlaybackHost&, PlayerListener&);
    ~ContextPlayer() override;

    void setSong (Song*) override;
    std::vector<PluginIdentity> getKnownPlugins() const override;
    std::unique_ptr<ProgressItem> renderBounce (Song&, const juce::File&, const juce::String& title,
                                                std::function<void (const juce::Result&)> onFinished) override;
    std::unique_ptr<ProgressItem> exportDawProject (Song&, const juce::File&, const juce::String& title, const juce::String& comment,
                                                    std::function<void (const juce::Result&)> onFinished) override;

    // The latest check of the song's mix (player/mixer/internal/MixCheck.h: findMixCheck()), of the context that holds this,
    // made as it is first asked for.
    MixCheck& getMixCheck (const ProjectContext&);

private:
    PlaybackHost& host;
    PlayerListener& listener;
    std::unique_ptr<PlaybackSession> session; // of the song it was given, or none
    std::shared_ptr<MixCheck> mixCheck;       // none until it is asked for; its render finds it gone

    bool isGiven (const Song&) const; // whether it is that song
    void changeListenerCallback (juce::ChangeBroadcaster*) override { listener.pluginsChanged(); }

    JUCE_DECLARE_NON_COPYABLE (ContextPlayer)
};
} // namespace phazite
