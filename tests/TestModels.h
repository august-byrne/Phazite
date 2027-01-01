// SPDX-License-Identifier: AGPL-3.0-or-later
// Files for the tests of the models Phazite downloads when asked, as the repository holds no model: ONNX files of any tables
// of numbers, and a stand-in for Basic Pitch's, which src/services/BasicPitchNetwork.h reads as it reads the real one: the same
// tables by name and size, with numbers made here in place of what Basic Pitch learned.
#pragma once

#include <juce_core/juce_core.h>

#include <string>
#include <vector>

namespace phazite::test
{
// A table of floats in a model's file: its name, its sizes, and its numbers, those of the last size side by side.
struct ModelTable
{
    std::string name {};
    std::vector<int> sizes {};
    std::vector<float> values {};
};

// An ONNX file that holds these tables and no steps.
juce::MemoryBlock makeModelFile (const std::vector<ModelTable>&);

// The stand-in's tables. Their numbers, and the sound's below, are the same on every system: BasicPitchNetworkTests.cpp expects
// what was worked out once from the same ones.
std::vector<ModelTable> makeStandInTables();

// As long a sound as Basic Pitch's network takes at once: an A that swells, and noise.
std::vector<float> makeSoundForModel();

// The folder of real models that the environment variable PHAZITE_TEST_MODELS names, laid out as the app's Models folder
// (<settings folder>/Models: basic-pitch/nmp.onnx in it). Without it, none, and the test's output says that it was skipped.
juce::File findRealModels();
} // namespace phazite::test
