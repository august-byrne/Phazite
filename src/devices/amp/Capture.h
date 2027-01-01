// SPDX-License-Identifier: AGPL-3.0-or-later
// A capture as the Amp plays it: a neural network that Neural Amp Modeler trained to sound as an amp or a pedal does,
// played by its own library, NeuralAmpModelerCore (MIT), which NamCapture.cpp alone includes. A test gives the Amp captures
// of its own through the same two classes.
//
// What the library allocates, and how the Amp keeps that off the audio thread:
// - A model's memory is allocated as it is made and as its Reset() is called; its warming up, which runs it over silence
//   until its memory of what came before is full of it, allocates too. All of that happens in makeModel(), so that the first
//   block is like every other; a model is never reset, but another made in its place (CaptureStage.h).
// - Eigen, whose matrices the library works with, packs a product's sides into memory it takes from the stack up to 128 KB
//   and from the heap past that. A block of maxModelFrames frames of mostChannels channels (CaptureFile.h) is 128 KB, and
//   so is its largest matrix, from mostChannels to twice as many (a gated layer's): it refuses a larger one.
// - ConvNet's block allocates, and slimming a network swaps a shared pointer with a lock. Neither is played
//   (CaptureFile.h).
#pragma once

#include "CaptureFile.h"

#include <juce_core/juce_core.h>

#include <memory>

namespace phazite::devices::amp
{
inline constexpr int maxModelFrames = 256; // the most samples a model takes at once

// A capture playing one sound: it remembers what it heard. For silence it gives silence, so that the Amp can rest.
class Model
{
public:
    virtual ~Model() = default;

    // Audio thread: up to maxModelFrames samples at the capture's rate, in to out, which are apart. Real-time safe.
    virtual void process (const double* in, double* out, int numSamples) noexcept = 0;
};

// What a file holds, read once and shared by every device that plays it.
class Capture
{
public:
    virtual ~Capture() = default;

    // Any thread.
    virtual const CaptureDetails& getDetails() const noexcept = 0;

    // A model of it that has heard silence, ready to play; nullptr if it can't be made. It takes some milliseconds, a second
    // or two for the largest network that plays, and allocates. Any thread but the audio thread's.
    virtual std::unique_ptr<Model> makeModel() const = 0;
};

struct ReadCapture
{
    std::shared_ptr<const Capture> capture {}; // none where there is a problem
    CaptureProblem problem = CaptureProblem::notACapture;
};

// A capture's JSON (CaptureFile.h) as a capture to play. Any thread; it allocates.
ReadCapture readCapture (const juce::var& json);
} // namespace phazite::devices::amp
