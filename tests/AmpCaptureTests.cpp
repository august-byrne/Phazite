// SPDX-License-Identifier: AGPL-3.0-or-later
// An amp's capture as its file is taken in (src/devices/amp/CaptureFile.h): what it says of itself; the networks that play,
// their weights as many as their settings need; and everything else refused, with why, before the library that plays them
// sees any of it. The library's own example models play in the Amp as the library alone plays them, but for the constant
// each gives for silence, which the Amp takes out, so that it is silent in silence and rests: to a hundred thousandth at the
// capture's rate, and at another rate the same levels, within a tenth of a decibel, at the capture's harmonics.
#include "DspProbe.h"
#include "TestCaptures.h"
#include "TestHelpers.h"
#include "devices/amp/Amp.h"
#include "devices/amp/Capture.h"
#include "devices/amp/CaptureFile.h"
#include "devices/core/Processor.h"
#include "devices/dsp/DcBlocker.h"
#include "engine/nodes/DeviceRunner.h"
#include "model/base/Json.h"
#include "model/devices/internal/AmpSound.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// NeuralAmpModelerCore's and Eigen's code is third-party: its warnings are off (NamCapture.cpp).
#if defined(_MSC_VER)
 #pragma warning(push, 0)
#endif

#include <NAM/activations.h>
#include <NAM/dsp.h>
#include <NAM/get_dsp.h>

#if defined(_MSC_VER)
 #pragma warning(pop)
#endif

namespace
{
namespace amp = phazite::devices::amp;
namespace probe = phazite::test::probe;
using amp::CaptureProblem;
using phazite::devices::Amp;
using phazite::test::makeCaptureText;
using phazite::test::makeLayersText;
using phazite::test::makeLinearText;
using phazite::test::makeLstmText;
using phazite::test::makeSequentialText;
using phazite::test::makeWaveNetText;
using phazite::test::withConditioner;

amp::CheckedCapture check (const juce::String& text)
{
    return amp::checkCapture (phazite::parseJson (text));
}

// A capture's file with one of its texts changed: it must hold it.
juce::String withChange (const juce::String& text, const juce::String& from, const juce::String& to)
{
    REQUIRE (text.contains (from));
    return text.replace (from, to);
}
} // namespace

TEST_CASE ("A capture's file says who made it, of what, and at which rate; its texts on one line, no longer than an editor shows")
{
    const auto checked = check (makeWaveNetText (phazite::test::waveNetWeights,
                                                 "{ \"name\": \"Clean\\nChannel\", \"modeled_by\": \"Ada\", \"gear_make\": \"Works\", "
                                                 "\"gear_model\": \"Mark I\", \"tone_type\": \"crunch\", \"loudness\": -18.5 }"));
    REQUIRE (checked.problem == CaptureProblem::none);
    CHECK (checked.details.name == juce::String ("Clean Channel"));
    CHECK (checked.details.author == juce::String ("Ada"));
    CHECK (checked.details.gear == juce::String ("Works Mark I"));
    CHECK (checked.details.tone == juce::String ("crunch"));
    CHECK (checked.details.architecture == juce::String ("WaveNet"));
    CHECK (checked.details.sampleRate == doctest::Approx (48000.0));
    REQUIRE (checked.details.loudness.has_value());
    CHECK (*checked.details.loudness == doctest::Approx (-18.5));

    // Without any of it: 48 kHz, and nothing said.
    const auto withoutRate = withChange (makeLstmText(), ", \"sample_rate\": 48000", "");
    const auto plain = check (withoutRate);
    REQUIRE (plain.problem == CaptureProblem::none);
    CHECK (plain.details.sampleRate == doctest::Approx (48000.0));
    CHECK (plain.details.name.isEmpty());

    // An amp at several sizes may say its rate for them all.
    const auto sizes = "{ \"submodels\": [{ \"max_value\": 1.0, \"model\": " + withoutRate + " }] }";
    const auto container = check (makeCaptureText ("SlimmableContainer", sizes, 0, "44100"));
    REQUIRE (container.problem == CaptureProblem::none);
    CHECK (container.details.sampleRate == doctest::Approx (44100.0));
    CHECK ((double) container.model["sample_rate"] == doctest::Approx (44100.0));
    CHECK (plain.details.gear.isEmpty());
    CHECK_FALSE (plain.details.loudness.has_value());

    // Metadata of the wrong kinds says nothing, and refuses nothing.
    const auto wrong = check (makeWaveNetText (phazite::test::waveNetWeights, "{ \"name\": 5, \"loudness\": \"loud\" }"));
    CHECK (wrong.problem == CaptureProblem::none);
    CHECK (wrong.details.name.isEmpty());
    CHECK (check (makeWaveNetText (phazite::test::waveNetWeights, "[1, 2]")).problem == CaptureProblem::none);

    const auto longName = juce::String::repeatedString ("a", 5000);
    CHECK (check (makeLinearText ("48000", "{ \"name\": \"" + longName + "\" }")).details.name.length() <= 200);
}

TEST_CASE ("A capture's weights are as many as its settings need, or it is damaged")
{
    CHECK (check (makeWaveNetText()).problem == CaptureProblem::none);
    CHECK (check (makeLstmText()).problem == CaptureProblem::none);
    CHECK (check (makeLinearText()).problem == CaptureProblem::none);

    for (const auto off : { -1, 1 })
    {
        CHECK (check (makeWaveNetText (phazite::test::waveNetWeights + off)).problem == CaptureProblem::damaged);
        CHECK (check (makeLstmText (phazite::test::lstmWeights + off)).problem == CaptureProblem::damaged);
        CHECK (check (makeCaptureText ("Linear", "{ \"receptive_field\": 8, \"bias\": false }", 8 + off)).problem
               == CaptureProblem::damaged);
    }

    CHECK (check (makeCaptureText ("Linear", "{ \"receptive_field\": 8, \"bias\": true }", 9)).problem == CaptureProblem::none);

    // What the library is given is made of what was checked alone.
    const auto model = check (makeWaveNetText (phazite::test::waveNetWeights, "{ \"name\": \"Clean\" }")).model;
    REQUIRE (model.getDynamicObject() != nullptr);
    CHECK_FALSE (model.hasProperty ("metadata"));
    CHECK (model["weights"].size() == phazite::test::waveNetWeights);
    CHECK (model["sample_rate"].isDouble());
}

TEST_CASE ("A capture's settings outside their ranges, and what is no capture, are refused, with why")
{
    const auto waveNet = makeWaveNetText();

    // No capture at all.
    for (const auto* text : { "", "{}", "[]", "5", "\"WaveNet\"", "{ \"version\": \"0.5.4\" }", "{ \"architecture\": \"WaveNet\" }" })
    {
        CAPTURE (text);
        CHECK (check (text).problem == CaptureProblem::notACapture);
    }

    // A version the library doesn't know, or none.
    for (const auto* version : { "0.4.0", "0.8.0", "1.0.0", "0.5", "", "0.5.x", "-0.5.4" })
    {
        CAPTURE (version);
        CHECK (check (withChange (waveNet, "0.5.4", version)).problem == CaptureProblem::otherVersion);
    }

    // A network the Amp doesn't play.
    CHECK (check (withChange (waveNet, "\"WaveNet\"", "\"ConvNet\"")).problem == CaptureProblem::unsupported);
    CHECK (check (withChange (waveNet, "\"WaveNet\"", "\"Transformer\"")).problem == CaptureProblem::unsupported);

    // Settings no network has, more than the Amp works out in a block, or that don't fit one another.
    const std::vector<std::pair<const char*, const char*>> changes {
        { "\"channels\": 2", "\"channels\": 0" },
        { "\"channels\": 2", "\"channels\": 129" },
        { "\"channels\": 2", "\"channels\": 1.5" },
        { "\"channels\": 2", "\"channels\": \"2\"" },
        { "\"channels\": 2", "\"channels\": -2" },
        { "\"channels\": 2", "\"channels\": 1e300" },
        { "\"kernel_size\": 2", "\"kernel_size\": 100000" },
        { "\"kernel_size\": 2, ", "" },
        { "[1, 2]", "[]" },
        { "[1, 2]", "[1, 0]" },
        { "[1, 2]", "[1, 268435456]" },
        { "[1, 2]", "2" },
        { "\"Tanh\"", "\"Unknown\"" },
        { "\"Tanh\"", "7" },
        { "\"input_size\": 1", "\"input_size\": 2" },
        { "\"condition_size\": 1", "\"condition_size\": 2" },
        { "\"gated\": false", "\"gated\": \"no\"" },
        { "\"gated\": false", "\"gating_mode\": \"sometimes\"" },
        { "\"head_scale\": 0.5", "\"head_scale\": null" },
        { "\"head_scale\": 0.5", "\"head_scale\": 1e300" },
        { "\"sample_rate\": 48000", "\"sample_rate\": 0" },
        { "\"sample_rate\": 48000", "\"sample_rate\": -48000" },
        { "\"sample_rate\": 48000", "\"sample_rate\": \"fast\"" },
        { "\"weights\": [", "\"weights\": [\"a\", " },
        { "\"weights\": [", "\"other\": [" },
    };

    for (const auto& change : changes)
    {
        CAPTURE (change.second);
        const auto checked = check (withChange (waveNet, change.first, change.second));
        CHECK (checked.problem == CaptureProblem::damaged);
        CHECK (checked.model.isVoid());
    }

    // Longer than the Amp listens back, by its layers together: each within its range.
    juce::StringArray dilations;

    for (int i = 0; i < 40; ++i)
        dilations.add ("8192");

    // 2 into it, 18 a layer, 2 out and its scale.
    CHECK (check (withChange (makeWaveNetText (2 + 40 * 18 + 3), "[1, 2]", "[" + dilations.joinIntoString (", ") + "]")).problem
           == CaptureProblem::damaged);

    // More than one channel.
    CHECK (check (makeCaptureText (
                      "LSTM", "{ \"num_layers\": 1, \"hidden_size\": 2, \"input_size\": 1, \"in_channels\": 1, \"out_channels\": 2 }", 42))
               .problem
           == CaptureProblem::unsupported);

    // A network in a network in a network, without end.
    auto nested = makeLinearText();

    for (int i = 0; i < 12; ++i)
        nested =
            "{ \"version\": \"0.5.4\", \"architecture\": \"Sequential\", \"config\": { \"models\": [" + nested + "] }, \"weights\": [] }";

    CHECK (check (nested).problem == CaptureProblem::damaged);
}

TEST_CASE ("A capture the library would read or write past the end of, or that asks for more work or memory than any needs, is refused")
{
    // A gate splits a layer's channels in two and gives each its own slope of a PReLU, which the library reads whether it is
    // there or not. Gated, the two layers need 20 + 4 + 6 weights each.
    constexpr int gatedWeights = 2 + 2 * 30 + 3;
    const auto gated = withChange (makeWaveNetText (gatedWeights), "\"gated\": false", "\"gated\": true");
    CHECK (check (gated).problem == CaptureProblem::none);
    CHECK (check (withChange (gated, "\"Tanh\"", "{ \"type\": \"PReLU\", \"negative_slopes\": [0.1, 0.2] }")).problem
           == CaptureProblem::none);

    for (const auto* slopes : { "\"PReLU\"", "{ \"type\": \"PReLU\", \"negative_slope\": 0.1 }",
                                "{ \"type\": \"PReLU\", \"negative_slope\": 0.1, \"negative_slopes\": [0.1, 0.2] }",
                                "{ \"type\": \"PReLU\", \"negative_slopes\": [0.1] }" })
    {
        CAPTURE (slopes);
        CHECK (check (withChange (gated, "\"Tanh\"", slopes)).problem == CaptureProblem::damaged);
    }

    // Without a gate one slope serves them all.
    CHECK (check (withChange (makeWaveNetText(), "\"Tanh\"", "{ \"type\": \"PReLU\", \"negative_slope\": 0.1 }")).problem
           == CaptureProblem::none);

    // An LSTM starts over half a second of silence: one large layer may, two take more work than any capture needs. Its
    // weights: 4 * 128 * (1 + 128) + 6 * 128 of the first layer, 4 * 128 * 256 + 6 * 128 of the second, 128 + 1 of its head.
    CHECK (check (makeCaptureText ("LSTM", "{ \"num_layers\": 1, \"hidden_size\": 128, \"input_size\": 1 }", 66816 + 129)).problem
           == CaptureProblem::none);
    CHECK (check (makeCaptureText ("LSTM", "{ \"num_layers\": 2, \"hidden_size\": 128, \"input_size\": 1 }", 66816 + 131840 + 129)).problem
           == CaptureProblem::damaged);

    // A file of few weights may ask for much. In groups the library multiplies the whole matrix, unless each channel is a
    // group of its own, which a gate undoes; an activation is work without a weight; and so far apart, two taps of a channel
    // are a long memory.
    const std::pair<phazite::test::Layers, phazite::test::Layers> pairs[] {
        { { .channels = 128, .kernel = 100, .groups = 128 }, { .channels = 128, .kernel = 100, .groups = 128, .isGated = true } },
        { { .count = 64, .channels = 128, .kernel = 1, .groups = 128 }, { .count = 200, .channels = 128, .kernel = 1, .groups = 128 } },
        { { .channels = 8, .spacing = 200000, .groups = 8 }, { .channels = 128, .spacing = 200000, .groups = 128 } },
    };

    for (const auto& pair : pairs)
    {
        CAPTURE (pair.second.count);
        CAPTURE (pair.second.spacing);
        CHECK (check (makeLayersText (pair.first)).problem == CaptureProblem::none);
        CHECK (check (makeLayersText (pair.second)).problem == CaptureProblem::damaged);
    }

    // However short, each Linear keeps the last blocks it heard: thousands of them in a row would take gigabytes.
    juce::StringArray shortest;

    for (int i = 0; i < 256; ++i)
        shortest.add (makeCaptureText ("Linear", "{ \"receptive_field\": 1, \"bias\": false }", 1));

    juce::StringArray rows;

    for (int i = 0; i < 7; ++i)
        rows.add (makeSequentialText (shortest));

    CHECK (check (makeSequentialText (rows)).problem == CaptureProblem::none);
    rows.add (rows[0]);
    CHECK (check (makeSequentialText (rows)).problem == CaptureProblem::damaged);

    // The library gives the networks of a Sequential no room where it conditions a WaveNet: they would play past their ends.
    const auto waveNet = makeWaveNetText();
    const auto sequential = makeSequentialText ({ waveNet, makeLstmText() });
    CHECK (check (sequential).problem == CaptureProblem::none);
    CHECK (check (withConditioner (waveNet, sequential)).problem == CaptureProblem::unsupported);
    CHECK (check (withConditioner (waveNet,
                                   makeCaptureText ("SlimmableContainer", "{ \"submodels\": [{ \"model\": " + sequential + " }] }", 0)))
               .problem
           == CaptureProblem::unsupported);
}

TEST_CASE ("The networks inside a network play: whatever conditions a WaveNet, and a Sequential in another")
{
    const auto waveNet = makeWaveNetText(), lstm = makeLstmText();
    const std::pair<juce::String, juce::String> texts[] {
        { "a WaveNet conditions it", withConditioner (waveNet, waveNet) },
        { "an LSTM", withConditioner (waveNet, lstm) },
        { "a Linear", withConditioner (waveNet, makeLinearText()) },
        { "a WaveNet that an LSTM conditions", withConditioner (waveNet, withConditioner (waveNet, lstm)) },
        { "a Sequential in another", makeSequentialText ({ makeSequentialText ({ waveNet, lstm }), waveNet }) },
    };

    for (const auto& text : texts)
    {
        CAPTURE (text.first);
        const auto read = phazite::decodeCapture (juce::MemoryBlock (text.second.toRawUTF8(), text.second.getNumBytesAsUTF8()));
        REQUIRE (read.problem == CaptureProblem::none);
        const auto model = read.capture->makeModel();
        REQUIRE (model != nullptr);
        auto loudest = 0.0;

        // In blocks as long as a model takes, and shorter ones.
        for (const auto size : { amp::maxModelFrames, 1, 100, amp::maxModelFrames })
        {
            std::vector<double> in ((size_t) size), out ((size_t) size);

            for (int i = 0; i < size; ++i)
                in[(size_t) i] = 0.5 * std::sin (0.1 * i);

            model->process (in.data(), out.data(), size);

            for (const auto sample : out)
            {
                REQUIRE (std::isfinite (sample));
                loudest = std::max (loudest, std::abs (sample));
            }
        }

        CHECK (loudest > 1.0e-6);
    }
}

TEST_CASE ("A capture's bytes that are no text, or none, or cut short, are no capture; a whole file's are one")
{
    const juce::MemoryBlock none, zeros (64, true);
    CHECK (phazite::decodeCapture (none).problem == CaptureProblem::notACapture);
    CHECK (phazite::decodeCapture (zeros).problem == CaptureProblem::notACapture);
    CHECK (phazite::decodeCapture (juce::File()).capture == nullptr);

    const auto text = makeLinearText();
    juce::MemoryBlock cut (text.toRawUTF8(), text.getNumBytesAsUTF8() / 2);
    CHECK (phazite::decodeCapture (cut).problem == CaptureProblem::notACapture);

    const auto read = phazite::decodeCapture (juce::MemoryBlock (text.toRawUTF8(), text.getNumBytesAsUTF8()));
    CHECK (read.problem == CaptureProblem::none);
    CHECK (read.capture != nullptr);
}

namespace
{
juce::Array<juce::File> getExamples()
{
    auto files = juce::File (juce::String (PHAZITE_NAM_EXAMPLES)).findChildFiles (juce::File::findFiles, false, "*.nam");
    files.sort();
    return files;
}

// While it lives the library makes its models with its own functions between the layers, not with the Amp's (NamCapture.cpp).
class OwnFunctions final : public nam::activations::Activation
{
public:
    OwnFunctions()
    {
        _activations["Tanh"] = std::make_shared<nam::activations::ActivationTanh>();
        _activations["Sigmoid"] = std::make_shared<nam::activations::ActivationSigmoid>();
        _activations["SiLU"] = std::make_shared<nam::activations::ActivationSwish>();
    }

    ~OwnFunctions() override { _activations = before; }

    using nam::activations::Activation::apply;
    void apply (float*, long) override {}

private:
    const std::unordered_map<std::string, Ptr> before = _activations;
};

double getRate (const nam::DSP& dsp)
{
    return dsp.GetExpectedSampleRate() > 0.0 ? dsp.GetExpectedSampleRate() : 48000.0;
}

// The library's own model of a file, of one that holds an amp at several sizes the largest, warmed up; and what it then
// gives for silence.
struct Reference
{
    std::unique_ptr<nam::DSP> dsp;
    double silence = 0.0;
};

Reference makeReference (const juce::File& file, int blockSize)
{
    auto json = nlohmann::json::parse (file.loadFileAsString().toStdString());

    if (json["architecture"] == "SlimmableContainer")
    {
        const nlohmann::json largest = json["config"]["submodels"].back()["model"];
        json = largest;
    }

    const OwnFunctions own;
    Reference made { .dsp = nam::get_dsp (json, nam::DspLoadOptions { .prewarm = false }) };
    REQUIRE (made.dsp != nullptr);
    made.dsp->SetPrewarmOnReset (false);
    made.dsp->Reset (getRate (*made.dsp), blockSize);
    made.dsp->prewarm (nullptr, &made.silence);
    return made;
}

// What it makes of a sound's left side, its constant taken out as the devices take one out.
std::vector<double> playReference (Reference& reference, const probe::Sound& sound, int blockSize)
{
    std::vector<double> in, out ((size_t) sound.getNumSamples());

    for (int i = 0; i < sound.getNumSamples(); ++i)
        in.push_back ((double) sound.getSample (0, i));

    for (int done = 0; done < sound.getNumSamples(); done += blockSize)
    {
        double* ins[] = { in.data() + done };
        double* outs[] = { out.data() + done };
        reference.dsp->process (ins, outs, std::min (blockSize, sound.getNumSamples() - done));
    }

    phazite::devices::dsp::DcBlocker blocker;
    blocker.prepare (getRate (*reference.dsp));
    blocker.settleAt ((float) reference.silence);

    for (auto& sample : out)
        sample = (double) blocker.process ((float) sample);

    return out;
}
} // namespace

TEST_CASE ("The functions between a capture's layers are as exact as the library's own, at the ends of what a number can be too")
{
    REQUIRE (phazite::decodeCapture (getExamples().getFirst()).problem == CaptureProblem::none);

    constexpr auto largest = std::numeric_limits<float>::max(), endless = std::numeric_limits<float>::infinity();
    std::vector<float> values { 0.0f, 1.0e-30f, -1.0e-30f, 100.0f, -100.0f, largest, -largest, endless, -endless };

    for (int i = -4000; i <= 4000; ++i)
        values.push_back (0.005f * (float) i);

    const auto logistic = [] (double x) { return 1.0 / (1.0 + std::exp (-x)); };
    const auto compare = [&] (const char* name, auto&& exact)
    {
        CAPTURE (juce::String (name));
        const auto function = nam::activations::Activation::get_activation (std::string (name));
        REQUIRE (function != nullptr);
        auto made = values;
        function->apply (made.data(), (long) made.size());

        for (size_t i = 0; i < values.size(); ++i)
        {
            CAPTURE (values[i]);
            const auto wanted = exact ((double) values[i]);

            if (std::isfinite (wanted) && std::abs (wanted) < (double) largest)
            {
                CHECK (std::abs ((double) made[i] - wanted) <= 1.0e-6 * std::max (1.0, std::abs (wanted)));
            }
            else
            {
                const auto isOrdinary = std::isfinite (made[i]) && std::abs (made[i]) < 0.9f * largest;
                CHECK_FALSE (isOrdinary);
            }
        }
    };

    compare ("Tanh", [] (double x) { return std::tanh (x); });
    compare ("Sigmoid", logistic);
    compare ("SiLU", [&] (double x) { return x * logistic (x); });
}

TEST_CASE ("At its capture's rate, with nothing else on, the Amp plays the library's example models as the library does, to a hundred "
           "thousandth, but for the constant each gives for silence")
{
    const auto files = getExamples();
    REQUIRE (files.size() >= 9);

    for (const auto& file : files)
    {
        CAPTURE (file.getFileName());
        const auto read = phazite::decodeCapture (file);
        REQUIRE (read.problem == CaptureProblem::none);
        const auto rate = read.capture->getDetails().sampleRate;

        auto device = std::make_unique<Amp>();
        device->setCapture (read.capture);
        device->prepare (rate, 512);
        CHECK (device->getLatencySamples() == 0);

        // The same on both sides, whose mean the capture hears.
        auto sound = probe::makeNoiseBelow (8000.0, 4096, rate, 0xa3b, 0.25f);
        sound.copyFrom (1, 0, sound, 0, 0, sound.getNumSamples());
        auto played = sound;
        phazite::test::playAmp (*device, probe::getDefaultValues (Amp::info), played, 512);

        auto reference = makeReference (file, amp::maxModelFrames);
        const auto expected = playReference (reference, sound, amp::maxModelFrames);
        auto furthest = 0.0, loudest = 0.0;

        for (int i = 0; i < played.getNumSamples(); ++i)
        {
            const auto same = expected[(size_t) i];
            loudest = std::max (loudest, std::abs (same));
            furthest = std::max (
                { furthest, std::abs ((double) played.getSample (0, i) - same), std::abs ((double) played.getSample (1, i) - same) });
        }

        CHECK (loudest > 1.0e-4); // it plays something
        CHECK (furthest <= 1.0e-5 * std::max (1.0, loudest));
    }
}

TEST_CASE ("Silence through the library's example models is silence from the first sample on, and after a sound the Amp rests")
{
    constexpr int blockSize = 256;
    auto withConstant = 0;

    for (const auto& file : getExamples())
    {
        CAPTURE (file.getFileName());
        const auto read = phazite::decodeCapture (file);
        REQUIRE (read.capture != nullptr);
        const auto rate = read.capture->getDetails().sampleRate;

        // The network alone isn't silent.
        if (std::abs (makeReference (file, amp::maxModelFrames).silence) > phazite::devices::Played::silence)
            ++withConstant;

        auto made = std::make_unique<Amp>();
        auto& device = *made;
        device.setCapture (read.capture);
        phazite::engine::DeviceRunner runner (Amp::info, std::move (made));
        runner.prepare (rate, blockSize);
        const auto values = probe::getDefaultValues (Amp::info);
        juce::AudioBuffer<float> buffer (2, blockSize);
        phazite::engine::DeviceRunner::Block block;
        block.values = values;
        auto sounded = 0;

        // So many blocks of a 220 Hz tone at a level, and the loudest sample of what comes out.
        const auto play = [&] (int blocks, float level)
        {
            auto loudest = 0.0f;

            for (int done = 0; done < blocks; ++done)
            {
                for (int i = 0; i < blockSize; ++i, ++sounded)
                    for (int side = 0; side < 2; ++side)
                        buffer.setSample (side, i, level * (float) std::sin (juce::MathConstants<double>::twoPi * 220.0 * sounded / rate));

                runner.process (buffer, 0, blockSize, block);
                loudest = std::max (loudest, buffer.getMagnitude (0, blockSize));
            }

            return loudest;
        };

        // Live: its model is made off the audio thread. Nothing plays meanwhile: with silence alone coming in, the Amp would
        // rest before a slow machine has made it, and take it only as sound comes (AmpTests.cpp).
        REQUIRE (phazite::test::runTimersUntil (
            [&]
            {
                device.releaseUnused();
                return device.getCaptureStage().hasPending();
            }));

        CHECK (play (200, 0.0f) < phazite::devices::Played::silence);
        CHECK (device.getCaptureStage().isSettled());
        CHECK (play (40, 0.25f) > 1.0e-4f);

        // Its memory of the sound and the filter's ring over, it isn't asked to play any more.
        play ((int) (2.0 * rate) / blockSize, 0.0f);
        const auto worked = runner.getBlocksWorked();
        CHECK (play (100, 0.0f) < phazite::devices::Played::silence);
        CHECK (runner.getBlocksWorked() == worked);
    }

    CHECK (withConstant >= 9);
}

TEST_CASE ("At another rate the Amp plays a capture as at its own: a tone's harmonics as loud, within a tenth of a decibel")
{
    const auto file = juce::File (juce::String (PHAZITE_NAM_EXAMPLES)).getChildFile ("wavenet_a1_standard.nam");
    const auto read = phazite::decodeCapture (file);
    REQUIRE (read.problem == CaptureProblem::none);

    // The same tone at each rate; its levels once the capture and the resamplers have heard it a while.
    const auto rate = read.capture->getDetails().sampleRate;
    constexpr double tone = 1000.0;
    constexpr double settling = 0.1, measured = 0.1;
    const auto getLevels = [&] (double sampleRate)
    {
        auto device = std::make_unique<Amp>();
        device->setCapture (read.capture);
        device->prepare (sampleRate, 512);
        auto sound = probe::makeSine (tone, juce::roundToInt ((settling + measured) * sampleRate), sampleRate, 0.25f);
        phazite::test::playAmp (*device, probe::getDefaultValues (Amp::info), sound, 512);
        std::vector<double> levels;

        for (const auto harmonic : { 1.0, 2.0, 3.0, 5.0 })
            levels.push_back (probe::getToneLevel (sound, 0, harmonic * tone, sampleRate, juce::roundToInt (settling * sampleRate)));

        return levels;
    };

    const auto expected = getLevels (rate);

    for (const auto other : { 44100.0, 96000.0 })
    {
        CAPTURE (other);
        const auto levels = getLevels (other);
        REQUIRE (levels.size() == expected.size());

        for (size_t i = 0; i < levels.size(); ++i)
            if (expected[i] > 1.0e-3 * expected[0]) // the ones there are
                CHECK (std::abs (probe::inDecibels (levels[i] / expected[i])) < 0.1);
    }
}
