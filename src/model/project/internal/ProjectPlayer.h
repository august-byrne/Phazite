// SPDX-License-Identifier: AGPL-3.0-or-later
// What plays the song open in a project context (ProjectContext.h), as the context holds it: it is given each song the context
// opens, knows the plug-ins on this computer, renders songs for the versions, and tells the context what happens as it plays.
// The app's is a ContextPlayer, which the engine context makes (PlayerMaker.h). What editing asks of a song's playing, it asks
// of the song (model/base/internal/Playing.h). Message thread only.
#pragma once

#include "model/base/PluginIdentity.h"
#include "model/base/Song.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <vector>

namespace phazite
{
class ProgressItem;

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

    // A song rendered into a file for the versions (model/versions/VersionsModel.h), as something in progress
    // (model/base/Progress.h), under way as it is returned. The song the context holds is rendered with the plug-ins it plays
    // with, stopped meanwhile; any other, an old version's, with plug-in instances of its own, in the background, while the open
    // one plays on. The song must outlive it. onFinished is told once how it ended, on the message thread, later than the call
    // that started it, and may delete it; deleting it before cancels it, and nothing is told.
    //
    // A version's bounce, of this title: the song as Export Song renders it (player/project/Export.h), whole or not at all, as
    // FLAC of 16 bits, dithered, at the rate the song plays at if an export offers it (the comparison then plays the bounce as it
    // is), or else 48 kHz.
    virtual std::unique_ptr<ProgressItem> renderBounce (Song&, const juce::File&, const juce::String& title,
                                                        std::function<void (const juce::Result&)> onFinished) = 0;

    // The same of a DAWproject (DawProject.h), with this title and comment in it.
    virtual std::unique_ptr<ProgressItem> exportDawProject (Song&, const juce::File&, const juce::String& title,
                                                            const juce::String& comment,
                                                            std::function<void (const juce::Result&)> onFinished) = 0;
};
} // namespace phazite
