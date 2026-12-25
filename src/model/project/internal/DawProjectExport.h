// SPDX-License-Identifier: AGPL-3.0-or-later
// A song's export as a DAWproject (DawProject.h), as a job with its progress. It alone of the DAWproject's parts needs what
// plays the song. For a project context's player (ContextPlayer.h), which the versions' commands ask for it, and the tests.
#pragma once

#include "model/base/Song.h"

#include <functional>
#include <juce_core/juce_core.h>
#include <memory>

namespace phazite
{
class PluginHost;
class ProgressItem;

// A song exported as a DAWproject into a file, as a ProgressItem (its progress window's): its bounces rendered by Phazite's
// engine on a thread of its own, with the song's session's plug-ins (which it lends them, playback stopped for it), or for a
// song that no session plays (an old version's) with plug-in instances of its own in the plug-in host, in the background;
// then the zip written. It calls back on the message thread, once, unless it is deleted first, which cancels it. Message
// thread; the song must outlive it.
std::unique_ptr<ProgressItem> startDawProjectExport (Song&, PluginHost*, const juce::File&, const juce::String& title,
                                                     const juce::String& comment, std::function<void (const juce::Result&)> onFinished);
} // namespace phazite
