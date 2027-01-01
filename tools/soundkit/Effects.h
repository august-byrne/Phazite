// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's own effects as the sound tool puts a sound through them (SoundKit.cpp), each played as the engine plays it in a
// render. A recipe names one as a preset's file does its settings: its device, by its presets' folder ("EQ",
// "Compressor"), and its parameters by their IDs, a choice by the name presets save it by; those left out are at their
// defaults.
#pragma once

#include "Sounds.h"

#include "devices/core/DeviceInfo.h"
#include "devices/core/Processor.h"

#include <memory>
#include <vector>

namespace phazite::soundkit
{
struct Effect
{
    const devices::DeviceInfo* info = nullptr;
    std::unique_ptr<devices::Processor> (*make)() = nullptr;
    std::vector<float> values; // each parameter's
};

// The effects a recipe lists, in their order; none where it has none. Ends the program at a device or a parameter it
// doesn't know, and at a value out of its range.
std::vector<Effect> readEffects (const juce::var& list);

// A sound through them, one after another, as it would play at the start of a song at that tempo, with what rings on after
// it (until it is gone, at most tailSeconds). In stereo, and as early as it came in: an effect that plays late is waited for.
Buffer playThrough (Buffer, const std::vector<Effect>&, double bpm, double tailSeconds = 8.0);

// The same for a loop: it is played round and round until the effects sound as they do for good, and one round of that is
// kept, as long as it was, closed so that it repeats without a seam (an effect that wobbles in its own time would leave one).
Buffer playRound (const Buffer& loop, const std::vector<Effect>&, double bpm);

// What they are, each once, for the list of where each sound came from: "EQ", "Compressor".
juce::StringArray getNames (const std::vector<Effect>&);
} // namespace phazite::soundkit
