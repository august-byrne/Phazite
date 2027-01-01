// SPDX-License-Identifier: AGPL-3.0-or-later
// Export's insides (player/project/Export.h), for the app and tests: the time an export covers, whether the song can be
// exported, the channels its stems are, and starting one. Not for the UI.
#pragma once

#include "model/base/Beats.h"
#include "model/base/IDs.h"
#include "model/base/Song.h"

#include <functional>
#include <memory>
#include <vector>

namespace phazite
{
struct ExportReport;
struct ExportSettings;
class PluginHost;
class SongExport;

// The song's time that an export covers: from its start to its end (model/transport/internal/Playhead.h: getSongEnd()).
BeatRange getExportRange (const Song&);

// Whether the song can be exported: it has clips, and isn't recording.
bool canExport (const Song&);

// The channels that an export of stems writes a file for, by their tracks' IDs, in the mixer's order: each channel that
// plays into the master (model/mixer/internal/Mixer.h: getOutput(); one without an output doesn't), a track outside a bus,
// a bus with the tracks in it, a track with the channels that play into it (Schema.h: trackOutput) as a bus is, that the
// song plays (not muted, nor left silent by a solo) and that has something to play (clips, a channel with clips playing
// into it or sending to it). A plain folder has no sound of its own: its tracks are stems; a channel that plays into a bus
// or a track is in that one's stem.
std::vector<TrackID> getStemChannels (const Song&);

// A stem's file name: its number in that order and its channel's name, with the format's suffix (Export.h:
// getFileSuffix()): "01 Kick.wav".
juce::String getStemFileName (int index, const juce::String& channelName, const juce::String& suffix);

// Starts rendering the song to a file, or with settings.stems its stems into a folder, or for Opus both, the stems into one
// file beside the song's (Export.h's SongExport says how), through Phazite's engine with the plug-ins of the song's session
// (player/playback/internal/PlaybackSession.h), which it lends them while it renders. Make it on the message thread; the song
// must outlive it.
std::unique_ptr<SongExport> startExport (Song&, const juce::File&, const ExportSettings&,
                                         std::function<void (const ExportReport&)> onFinished);

// The same of a song that no project's session plays (an old version's song: model/versions/), into a file, with plug-in
// instances of its own in the plug-in host, made as it starts, in the background: at a low priority, on one thread, while
// the open song plays on.
std::unique_ptr<SongExport> startBackgroundExport (Song&, PluginHost&, const juce::File&, const ExportSettings&,
                                                   std::function<void (const ExportReport&)> onFinished);
} // namespace phazite
