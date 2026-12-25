// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's engine with nothing above it: a test of phazite_engine_tests, which links the engine and what is below it (the
// devices, the text, JUCE), every file of the layers', and no layer above (CMakeLists.txt: phazite_link_whole()). A call from
// one of them to a layer above doesn't link there; this shows that what links also plays. The engine's own tests are in
// EngineTests.cpp.
#include "AudioThreadMonitor.h"
#include "TestBasics.h"
#include "devices/synth/Synth.h"
#include "engine/core/Engine.h"
#include "engine/core/Plan.h"
#include "engine/core/TempoMap.h"
#include "engine/nodes/DeviceNode.h"
#include "engine/nodes/NoteSequence.h"
#include "engine/nodes/Strip.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace
{
namespace dev = phazite::devices;
namespace engine = phazite::engine;
using phazite::test::AudioThreadMonitor;
constexpr double rate = 48000.0;
constexpr int blockSize = 256;

// A strip with nothing on it yet: a track by its ID, or the master, 0.
engine::Plan::Strip makeStrip (std::int64_t id)
{
    engine::Plan::Strip strip;
    strip.id = id;
    strip.state = std::make_shared<engine::StripState>();
    strip.state->prepare (rate, blockSize);
    return strip;
}

// The frequency of a tone between two samples, by its rising zero crossings; 0 for one without two of them.
double measureFrequency (const juce::AudioBuffer<float>& sound, int from, int to)
{
    const auto* samples = sound.getReadPointer (0);
    auto first = 0, last = 0, crossings = 0;

    for (int i = from + 1; i < to; ++i)
    {
        if (samples[i - 1] < 0.0f && samples[i] >= 0.0f)
        {
            if (crossings++ == 0)
                first = i;

            last = i;
        }
    }

    return crossings > 1 ? (crossings - 1) * rate / (last - first) : 0.0;
}
} // namespace

TEST_CASE ("With nothing above the engine, Phazite's synth plays a note on its sample and at its pitch through a track and the master")
{
    // The synth as it comes, on its table's sine, whose cycles cross zero once each way.
    auto synth = std::make_shared<engine::DeviceNode> (dev::Synth::info, std::make_unique<dev::Synth>());
    synth->getRunner().prepare (rate, blockSize);
    synth->setValue (dev::Synth::osc1Position, 0.0f);

    // The A of 440 Hz from the song's second beat to its third: at 120 BPM a beat is 24000 samples.
    auto track = makeStrip (1);
    track.notes = std::make_shared<const engine::NoteSequence> (std::vector<engine::NoteSequence::Note> { { 1.0, 2.0, 69, 0.8f } },
                                                                std::vector<engine::NoteSequence::Control> {});
    track.latency = synth->getRunner().getLatencySamples();
    track.devices.push_back ({ std::move (synth), {} });
    track.hasInstrument = true;

    auto master = makeStrip (0);
    master.inputs.push_back ({ 0, nullptr });
    master.latency = track.latency;

    auto plan = std::make_unique<engine::Plan>();
    plan->tempo = engine::TempoMap ({ { 0.0, 120.0 } }, { { 0.0, 4, 4 } }, rate);
    plan->maximumBlockSize = blockSize;
    plan->strips.push_back (std::move (track));
    plan->strips.push_back (std::move (master));
    const auto noteStart = 24000 + engine::Engine::getOutputLatency (*plan); // as late as the song's sound comes out

    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (std::move (plan));
    player.play();

    // A second of it, a block at a time, as an audio device asks for it.
    constexpr int numBlocks = 188;
    juce::AudioBuffer<float> sound (2, numBlocks * blockSize);
    sound.clear();
    AudioThreadMonitor::reset();

    for (int block = 0; block < numBlocks; ++block)
    {
        float* channels[] = { sound.getWritePointer (0, block * blockSize), sound.getWritePointer (1, block * blockSize) };
        const AudioThreadMonitor::ScopedAudioThread audioThread;
        player.process (channels, 2, blockSize);
    }

    const auto counts = AudioThreadMonitor::getCounts();

    CHECK (sound.getMagnitude (0, noteStart) == 0.0f);
    CHECK (sound.getMagnitude (noteStart, 240) > 0.05f); // two cycles of the note
    CHECK (measureFrequency (sound, noteStart + 2400, noteStart + 21600) == doctest::Approx (440.0).epsilon (0.002));

    // And its audio thread allocated nothing and took no lock, where the monitor counts them (AudioThreadMonitor.h).
    INFO (AudioThreadMonitor::describeCallSites().joinIntoString ("\n").toStdString());
    CHECK (counts.allocations + counts.frees == 0);
    CHECK (counts.locks == 0);
}
