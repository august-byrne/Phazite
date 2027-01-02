// SPDX-License-Identifier: AGPL-3.0-or-later
// Export's insides (player/project/Export.h), for the app and tests: whether the song can be exported, and starting an export.
// What of the song it takes is ExportScope.h's. Not for the UI.
#pragma once

#include "ExportScope.h"
#include "model/base/Song.h"

#include <functional>
#include <memory>

namespace phazite
{
struct ExportReport;
struct ExportSettings;
class PluginHost;
class SongExport;

// Whether the song can be exported: it has clips, and isn't recording.
bool canExport (const Song&);

// A stem's file name: its number in the order of getStemChannels() and its channel's name, with the format's suffix (Export.h:
// getFileSuffix()): "01 Kick.wav".
juce::String getStemFileName (int index, const juce::String& channelName, const juce::String& suffix);

// Starts rendering the song to a file, or with settings.stems its stems into a folder, or for Opus both, the stems into one
// file beside the song's (Export.h's SongExport says how), through Phazite's engine with the plug-ins of the song's session
// (player/playback/internal/PlaybackSession.h), which it lends them while it renders; or, for MIDI, writes the song's notes into
// a file, with nothing rendered. Make it on the message thread; the song must outlive it.
std::unique_ptr<SongExport> startExport (Song&, const juce::File&, const ExportSettings&,
                                         std::function<void (const ExportReport&)> onFinished);

// The same of the sound of a song that no project's session plays (an old version's: model/versions/), into a file, with plug-in
// instances of its own in the plug-in host, made as it starts, in the background: at a low priority, on one thread, while
// the open song plays on.
std::unique_ptr<SongExport> startBackgroundExport (Song&, PluginHost&, const juce::File&, const ExportSettings&,
                                                   std::function<void (const ExportReport&)> onFinished);
} // namespace phazite
