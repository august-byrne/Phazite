// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/LoadedPlugins.h"
#include "model/base/Song.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Playing.h"
#include "model/mixer/internal/Mixer.h"

#include <utility>

namespace phazite
{
LoadedPlugins* findLoadedPlugins (const Song& song)
{
    auto* playing = song.getPlaying();
    return playing != nullptr ? &playing->getPlugins() : nullptr;
}

LoadedPlugin* findLoadedPlugin (const Song& song, DeviceID id)
{
    auto* plugins = findLoadedPlugins (song);
    return plugins != nullptr ? plugins->findPlugin (id) : nullptr;
}

PluginsGivenOnce::PluginsGivenOnce (const Song& song)
    : plugins (findLoadedPlugins (song))
{
    if (plugins != nullptr)
        plugins->beginGivingOnce();
}

PluginsGivenOnce::~PluginsGivenOnce()
{
    end();
}

bool PluginsGivenOnce::end()
{
    auto* held = std::exchange (plugins, nullptr);
    return held != nullptr && held->endGivingOnce();
}

juce::String getPluginError (const Song& song, DeviceID id)
{
    const auto* plugins = findLoadedPlugins (song);
    return plugins != nullptr ? plugins->getError (id) : juce::String();
}

juce::StringArray getPluginsLoading (const Song& song)
{
    const auto* plugins = findLoadedPlugins (song);
    return plugins != nullptr ? plugins->getLoading() : juce::StringArray();
}

juce::StringArray getPluginsWithOlderStates (const Song& song)
{
    const auto* plugins = findLoadedPlugins (song);
    return plugins != nullptr ? plugins->getOlderStates() : juce::StringArray();
}

bool askPluginStates (const Song& song, bool all)
{
    auto* plugins = findLoadedPlugins (song);
    return plugins == nullptr || plugins->askStates (all);
}

void whenPluginStatesIn (const Song& song, bool all, std::function<void (bool)> then)
{
    if (auto* plugins = findLoadedPlugins (song))
        plugins->whenStatesIn (all, std::move (then));
    else
        then (true);
}

juce::StringArray getPluginsMissing (const Song& song)
{
    juce::StringArray missing;

    if (auto* plugins = findLoadedPlugins (song))
        for (const auto& device : getSongDeviceOutline (song))
            if (device.form == DeviceValue::Form::plugin && plugins->getState (device.id) == PluginState::missing)
                missing.addIfNotAlreadyThere (device.plugin.name);

    return missing;
}
} // namespace phazite
