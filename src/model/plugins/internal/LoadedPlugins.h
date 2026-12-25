// SPDX-License-Identifier: AGPL-3.0-or-later
// A song's hosted plug-ins as they are loaded, which only what plays the song has (model/base/internal/Playing.h): what each
// says of its parameters, how it plays and why not, and what it keeps of its own, stored into the song and given back. A song
// that nobody plays has none loaded: its plug-ins go by what it stores of them (DeviceStore.h), their parameters by the
// plug-ins' own IDs, from 0 to 1. Message thread.
#pragma once

#include "model/base/IDs.h"
#include "model/plugins/PluginState.h"
#include "sandbox/core/PluginInfo.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <optional>
#include <vector>

namespace phazite
{
class Song;

// One of them, for as long as it is loaded.
class LoadedPlugin
{
public:
    virtual ~LoadedPlugin() = default;

    // Its parameters, by their places in the plug-in's list, as it told them as it opened: their own IDs, names, steps and
    // defaults. One's place by its own ID, -1 for none; and one's value now, from 0 to 1.
    virtual const std::vector<sandbox::ParameterInfo>& getParameterInfos() const noexcept = 0;
    virtual int findParameter (const juce::String& ownID) const = 0;
    virtual float getParameterValue (int parameter) const = 0;

    // How a value reads, as the plug-in writes it, and the value that a text reads as, as the plug-in reads it, each asked of
    // it without waiting. A value's text comes at once where the plug-in wrote it before; else the value as a number, and
    // whenKnown is called once as the answer comes, or doesn't in time, for what shows it to ask again. What a text reads as
    // is told once the plug-in has read it: none where it reads as no number, or where the plug-in goes first.
    virtual juce::String describeValue (int parameter, float value, std::function<void()> whenKnown) = 0;
    virtual void readValue (int parameter, const juce::String& text, std::function<void (std::optional<float>)> then) = 0;

    // Whether it has an input for a sidechain, beside its main ones.
    virtual bool hasSidechain() const = 0;
};

// All of them, each by its device's ID.
class LoadedPlugins
{
public:
    virtual ~LoadedPlugins() = default;

    // One, or none while it isn't loaded and for a device that is no plug-in.
    virtual LoadedPlugin* findPlugin (DeviceID) = 0;

    // How one plays, none for a device that is no plug-in; why one that isn't loaded didn't load, empty while it loads; and
    // those that still load, by the names the song gives them.
    virtual std::optional<PluginState> getState (DeviceID) = 0;
    virtual juce::String getError (DeviceID) const = 0;
    virtual juce::StringArray getLoading() const = 0;

    // What one keeps of its own (its settings, its program): stored into the song as it gave it last, outside the undo
    // history; and given to it as the song holds it, though the song may have held the same before.
    virtual void store (DeviceID) = 0;
    virtual void giveSongState (DeviceID) = 0;

    // Their states asked for without waiting, every one's or those that may have changed since. askStates(): whether each
    // answer is in, or given up on, now; none is asked twice while its answer is to come. whenStatesIn(): called back once,
    // with true as they are in, or with false where the wait is given up or the song goes first. getOlderStates(): those
    // whose states in the song are older than their own, by name.
    virtual bool askStates (bool all) = 0;
    virtual void whenStatesIn (bool all, std::function<void (bool allIn)>) = 0;
    virtual juce::StringArray getOlderStates() const = 0;
};

// A song's plug-ins as what plays it has them loaded, or nullptr while nobody plays it; and one of them.
LoadedPlugins* findLoadedPlugins (const Song&);
LoadedPlugin* findLoadedPlugin (const Song&, DeviceID);

// What LoadedPlugins says, asked of the song: while nobody plays it, no error, none loading nor older, and every state is in
// (what waits for them is called at once).
juce::String getPluginError (const Song&, DeviceID);
juce::StringArray getPluginsLoading (const Song&);
juce::StringArray getPluginsWithOlderStates (const Song&);
bool askPluginStates (const Song&, bool all);
void whenPluginStatesIn (const Song&, bool all, std::function<void (bool allIn)>);

// The song's plug-ins that aren't installed here (PluginState::missing), by the names the song gives them, each once: none
// while nobody plays it.
juce::StringArray getPluginsMissing (const Song&);
} // namespace phazite
