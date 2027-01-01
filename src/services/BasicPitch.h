// SPDX-License-Identifier: AGPL-3.0-or-later
// Runs the Basic Pitch model (services/ModelStore.h: basicPitchModel) over a sound of any length: in windows of two seconds that
// overlap, whose answers (services/BasicPitchNetwork.h works them out) are put together into one (services/BasicPitchNotes.h
// makes notes of it).
//
// Ported from Basic Pitch (https://github.com/spotify/basic-pitch, commit fa5997a, Copyright 2022 Spotify AB, Apache-2.0:
// docs/third-party.md), the functions of basic_pitch/inference.py that BasicPitch.cpp names, with the same constants.
#pragma once

#include "services/BasicPitchNetwork.h"
#include "services/BasicPitchNotes.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <span>
#include <vector>

namespace phazite::basicPitch
{
// What answers one window: its samples (windowSamples of them) into a whole answer of windowFrames frames.
using RunWindow = std::function<juce::Result (const std::vector<float>& samples, NoteActivations&)>;

// Every window of a sound at sampleRate answered, and the answers put together: as many frames as the sound is long. It asks
// whether to stop between two windows, and then gives what it has; it tells how far it is, from 0 to 1. For its tests, which
// answer the windows themselves; the model's is below.
juce::Result runInWindows (std::span<const float> samples, const RunWindow&, NoteActivations&, const std::function<bool()>& shouldStop,
                           const std::function<void (double)>& progress);

// The same with the network that the model's file holds, on a thread it may take its time on (Network::run()).
juce::Result run (const juce::MemoryBlock& modelFile, std::span<const float> samples, NoteActivations&,
                  const std::function<bool()>& shouldStop, const std::function<void (double)>& progress);
} // namespace phazite::basicPitch
