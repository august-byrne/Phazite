// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ReloadedPlugins.h"
#include "internal/PluginInstances.h"
#include "model/project/internal/ProjectContext.h"
#include "player/playback/internal/PlaybackSession.h"

#include <PhaziteText/player-plugins.h>
#include <functional>
#include <optional>
#include <utility>

namespace phazite
{
namespace plugins = ::phazite::text::player::plugins;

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
} // namespace phazite
