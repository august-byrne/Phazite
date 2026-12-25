// SPDX-License-Identifier: AGPL-3.0-or-later
// What the mixer's meters show while Phazite's engine plays the project (docs/design.md, sections 8 and 20): each channel's
// level and the time its devices take, the master's level and its loudness, and how long the song's sound waits for its
// latest device. Each function takes the open project's context, and gives nothing to measure while the engine doesn't play
// the project, or for an ID of something that is gone. What the channels are and hold is MixerModel.h's.
#pragma once

#include "LevelSource.h"
#include "model/base/IDs.h"

#include <juce_core/juce_core.h>

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
class ProjectContext;

// A channel's level, after its fader, for its meter: nothing to measure for a plain folder, which has no sound of its own.
LevelSource getLevel (ProjectContext&, TrackID);

// What the master plays, after its fader.
LevelSource getMasterLevel (ProjectContext&);

//==============================================================================
// How much of each block's time a channel's devices take to process, from 0 to 1, each device's (its containers' devices
// included): what a strip's CPU meter shows, as Phazite's engine plays them (0 while it doesn't play the project). Read
// it from a timer.
float getCpuLoad (const ProjectContext&, TrackID);

// The channels whose devices take the most of it now, the master's among them, the most first: so many at most, each a percent
// at least. So that the track to freeze is found (the CPU's item in the status bar names them).
struct ChannelLoad
{
    juce::String name;
    float load = 0.0f;
};

std::vector<ChannelLoad> getHeaviestChannels (const ProjectContext&, size_t most);

//==============================================================================
// The master's loudness as streaming services measure it (EBU R 128), each reading until there is enough to measure.
struct Loudness
{
    std::optional<float> momentary, shortTerm, integrated; // LUFS
    std::optional<float> truePeak;                         // dBTP
};

std::optional<Loudness> getLoudness (const ProjectContext&); // nothing while Phazite's engine doesn't play the project
void resetLoudness (ProjectContext&);

//==============================================================================
// Delay compensation (docs/design.md, section 20): how long all of the song's sound waits so that every track's comes out
// with the latest device's, what is played live too; none while low latency is on, which turns it off. And the devices
// that look ahead, switched on, latest first, each named with its channel ("Limiter on Master") and its latency.
struct DelayCompensation
{
    double seconds = 0.0;
    std::vector<std::pair<juce::String, double>> devices;
};

DelayCompensation getDelayCompensation (const ProjectContext&);

// The seconds alone, as the engine has them while it plays the project (none otherwise, and none with low latency),
// without the song gone through: what a display that looks many times a second asks, to work the whole out again only
// once this has changed (a plug-in that said its latency late, Low Latency switched).
double getEngineDelaySeconds (const ProjectContext&);
} // namespace phazite
