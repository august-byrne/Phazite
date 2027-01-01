// SPDX-License-Identifier: AGPL-3.0-or-later
// Captures for the Amp's tests (devices/amp/): one whose model is made here, so that a test of what the Amp does around a
// capture knows what the capture does to each sample; the texts of small capture files of each network the Amp plays, and of
// a WaveNet as large as a test wants, their weights as many as their settings need; and an Amp on a song's track.
#pragma once

#include "DspProbe.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "devices/amp/Amp.h"
#include "devices/amp/Capture.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace phazite::test
{
// A capture of what a function does to each sample, from it and the sample 64 before it (at the capture's rate), so that what a
// model remembers shows. It counts the models made of it.
class TestCapture final : public devices::amp::Capture
{
public:
    static constexpr int memory = 64;
    using Shape = std::function<double (double now, double before)>;

    TestCapture (Shape what, double rate)
        : shape (std::move (what))
    {
        details.name = "Test Amp";
        details.author = "A Tester";
        details.gear = "Test Works Mark I";
        details.architecture = "Test";
        details.sampleRate = rate;
    }

    const devices::amp::CaptureDetails& getDetails() const noexcept override { return details; }

    std::unique_ptr<devices::amp::Model> makeModel() const override
    {
        ++made;
        return std::make_unique<Player> (shape);
    }

    int getModelsMade() const noexcept { return made.load(); }

private:
    class Player final : public devices::amp::Model
    {
    public:
        explicit Player (Shape what)
            : played (std::move (what))
        {
        }

        void process (const double* in, double* out, int numSamples) noexcept override
        {
            for (int i = 0; i < numSamples; ++i)
            {
                auto& held = heard[(size_t) at];
                out[i] = played (in[i], held);
                held = in[i];
                at = (at + 1) % memory;
            }
        }

    private:
        Shape played;
        std::array<double, (size_t) memory> heard {};
        int at = 0;
    };

    Shape shape;
    devices::amp::CaptureDetails details {};
    mutable std::atomic<int> made { 0 };
};

// Its sound passed as it is; and a small amp: driven into a soft curve, a quarter of what came 64 samples before added.
inline std::shared_ptr<const TestCapture> makePassingCapture (double rate = 48000.0)
{
    return std::make_shared<const TestCapture> ([] (double now, double) { return now; }, rate);
}

inline std::shared_ptr<const TestCapture> makeDrivenCapture (double rate = 48000.0, double drive = 2.0)
{
    return std::make_shared<const TestCapture> ([drive] (double now, double before) { return std::tanh (drive * (now + 0.25 * before)); },
                                                rate);
}

// A sound played through an amp in place, in blocks of a size: as a render, which makes its models as it needs them, or live.
inline void playAmp (devices::Amp& amp, std::span<const float> values, probe::Sound& sound, int blockSize, bool rendering = true)
{
    for (int start = 0; start < sound.getNumSamples(); start += blockSize)
    {
        std::array<float*, 2> channels { sound.getWritePointer (0, start),
                                         sound.getNumChannels() > 1 ? sound.getWritePointer (1, start) : nullptr };
        devices::ProcessContext block;
        block.channels = channels.data();
        block.numChannels = std::min (2, sound.getNumChannels());
        block.numSamples = std::min (blockSize, sound.getNumSamples() - start);
        block.parameters = values;
        block.isRendering = rendering;
        amp.process (block);
    }
}

//==============================================================================
// A capture's file as text: its network's settings as JSON, so many weights, small and all different, and its rate.
inline juce::String makeCaptureText (const juce::String& architecture, const juce::String& config, int numWeights,
                                     const juce::String& rate = "48000", const juce::String& metadata = "{}")
{
    juce::StringArray weights;

    for (int i = 0; i < numWeights; ++i)
        weights.add (juce::String (0.35 * std::sin (1.7 * i + 0.4), 5));

    return "{ \"version\": \"0.5.4\", \"architecture\": \"" + architecture + "\", \"config\": " + config + ", \"weights\": ["
           + weights.joinIntoString (", ") + "], \"sample_rate\": " + rate + ", \"metadata\": " + metadata + " }";
}

// A response of eight taps.
inline juce::String makeLinearText (const juce::String& rate = "48000", const juce::String& metadata = "{}")
{
    return makeCaptureText ("Linear", "{ \"receptive_field\": 8, \"bias\": false }", 8, rate, metadata);
}

// One layer of two cells: 4 * 2 * (1 + 2) + 4 * 2 of its gates, 2 * 2 it starts from, and 2 + 1 of its head.
inline constexpr int lstmWeights = 39;

inline juce::String makeLstmText (int numWeights = lstmWeights)
{
    return makeCaptureText ("LSTM", "{ \"num_layers\": 1, \"hidden_size\": 2, \"input_size\": 1 }", numWeights);
}

// One array of two layers of two channels: 2 into it, twice (10 + 2 + 6), 2 out of it, and its scale.
inline constexpr int waveNetWeights = 41;

inline juce::String makeWaveNetText (int numWeights = waveNetWeights, const juce::String& metadata = "{}")
{
    return makeCaptureText ("WaveNet",
                            "{ \"layers\": [{ \"input_size\": 1, \"condition_size\": 1, \"channels\": 2, \"kernel_size\": 2, "
                            "\"dilations\": [1, 2], \"activation\": \"Tanh\", \"gated\": false, \"head_size\": 1, \"head_bias\": false }], "
                            "\"head\": null, \"head_scale\": 0.5 }",
                            numWeights, "48000", metadata);
}

// A WaveNet of one array of layers alike, each handing what it makes straight to the next.
struct Layers
{
    int count = 1, channels = 2, kernel = 2, spacing = 1, groups = 1;
    bool isGated = false;
};

inline juce::String makeLayersText (const Layers& layers)
{
    const auto wide = layers.isGated ? 2 * layers.channels : layers.channels;
    juce::StringArray spacings;

    for (int i = 0; i < layers.count; ++i)
        spacings.add (juce::String (layers.spacing));

    // Into it; each layer's convolution, its bias and what conditions it; out of it, and its scale.
    const auto weights =
        layers.channels + layers.count * (layers.channels * wide / layers.groups * layers.kernel + 2 * wide) + layers.channels + 1;
    return makeCaptureText ("WaveNet",
                            "{ \"layers\": [{ \"input_size\": 1, \"condition_size\": 1, \"channels\": " + juce::String (layers.channels)
                                + ", \"kernel_size\": " + juce::String (layers.kernel) + ", \"dilations\": ["
                                + spacings.joinIntoString (", ") + "], \"activation\": \"Tanh\", \"gated\": "
                                + (layers.isGated ? "true" : "false") + ", \"groups_input\": " + juce::String (layers.groups)
                                + ", \"layer1x1\": { \"active\": false, \"groups\": 1 }, \"head_size\": 1, \"head_bias\": false }], "
                                  "\"head\": null, \"head_scale\": 0.5 }",
                            weights);
}

// Networks one after another, as one; and a WaveNet's file (makeWaveNetText()) with a network that conditions its layers.
inline juce::String makeSequentialText (const juce::StringArray& models)
{
    return makeCaptureText ("Sequential", "{ \"models\": [" + models.joinIntoString (", ") + "] }", 0);
}

inline juce::String withConditioner (const juce::String& waveNet, const juce::String& conditioner)
{
    return waveNet.replaceFirstOccurrenceOf ("\"head\": null", "\"condition_dsp\": " + conditioner + ", \"head\": null");
}

//==============================================================================
// An amp on a project's first track, with nothing to undo.
struct AmpScreen
{
    AmpScreen()
    {
        amp = addOwnDevice (getSong(), song.firstTrack, devices::Amp::typeID);
        REQUIRE (amp.isValid());
        getSong().getHistory().clear();
    }

    Song& getSong() const { return *findSong (song.context); }
    DeviceHandle getHandle() const { return makeDeviceHandle (getSong(), amp); }

    // What Phazite's engine plays, once its plan is up to date.
    devices::Amp& getPlayed() const
    {
        getSession (song.context)->update();
        auto* played = phazite::findProcessor<devices::Amp> (getHandle());
        REQUIRE (played != nullptr);
        return *played;
    }

    // A capture's file outside the project.
    juce::File writeCapture (const juce::String& name, const juce::String& text) const
    {
        const auto file = temp.folder.getChildFile (name);
        REQUIRE (file.replaceWithText (text));
        return file;
    }

    TemporaryFolder temp;
    TestSong song;
    DeviceID amp;
};
} // namespace phazite::test
