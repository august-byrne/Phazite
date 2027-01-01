// SPDX-License-Identifier: AGPL-3.0-or-later
// Basic Pitch's network (services/ModelStore.h: basicPitchModel), worked out on this computer's processor by Phazite's own code:
// what it learned is read from the model's file, and its steps are written out in BasicPitchNetwork.cpp for this one network, so
// that Phazite needs no library that runs models.
//
// The steps are Basic Pitch's (https://github.com/spotify/basic-pitch, commit fa5997a, Copyright 2022 Spotify AB, Apache-2.0:
// docs/third-party.md), as its file lists them.
#pragma once

#include "services/BasicPitchNotes.h"

#include <juce_core/juce_core.h>

#include <memory>
#include <span>

namespace phazite::basicPitch
{
inline constexpr double sampleRate = 22050.0; // what the network listens at, in one channel
inline constexpr int windowSamples = 43844;   // two seconds less 256 samples: what it takes at once
inline constexpr int windowFrames = 172;      // what it answers for them

class Network final
{
public:
    // The network with what the model's file (nmp.onnx) holds; none from any other file.
    static std::unique_ptr<const Network> read (const juce::MemoryBlock& file);
    ~Network();

    // What is heard in a window: windowSamples samples into windowFrames frames. It takes tens of milliseconds and allocates, so
    // it refuses, with an assertion, on the message thread and on Phazite's audio threads.
    juce::Result run (std::span<const float> samples, NoteActivations&) const;

private:
    struct Numbers;
    explicit Network (std::unique_ptr<const Numbers>);
    const std::unique_ptr<const Numbers> numbers;

    JUCE_DECLARE_NON_COPYABLE (Network)
};
} // namespace phazite::basicPitch
