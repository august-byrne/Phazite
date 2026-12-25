// SPDX-License-Identifier: AGPL-3.0-or-later
// What plays the song open in a project context (ProjectContext.h), as the context holds it: it is given each song the context
// opens, knows the plug-ins on this computer, and tells the context what happens as it plays. The app's is a ContextPlayer,
// which the engine context makes (PlayerMaker.h). What editing asks of a song's playing, it asks of the song
// (model/base/internal/Playing.h). Message thread only.
#pragma once

#include "model/base/PluginIdentity.h"
#include "model/base/Song.h"

#include <juce_core/juce_core.h>

#include <vector>

namespace phazite
{
// What a player tells the context that holds it.
struct PlayerListener
{
    virtual ~PlayerListener() = default;

    // A problem with what it plays or records that the user is to be told of (ProjectContext.h: setProblemReporter()): a title
    // and a message.
    virtual void playerHasProblem (const juce::String& title, const juce::String& message) = 0;

    // A controller of a MIDI input moved: one that the song links to a parameter, or any while a parameter learns (Playing.h:
    // setMidiLearning()). By its channel (1 to 16), number (0 to 119) and value (0 to 127).
    virtual void controllerMoved (int channel, int number, int value) = 0;

    // The plug-ins known changed, or one that a song holds stopped or was loaded again: which isn't said.
    virtual void pluginsChanged() = 0;
};

class ProjectPlayer
{
public:
    virtual ~ProjectPlayer() = default;

    // The song the context holds from now on, stopped, its playhead where playback starts; none as the context lets go of the
    // one before, whose playing ends there, and a recording under way with it. The context gives none before each song.
    virtual void setSong (Song*) = 0;

    // The plug-ins known on this computer, those scanning found, as a song names them, in their order.
    virtual std::vector<PluginIdentity> getKnownPlugins() const = 0;
};
} // namespace phazite
