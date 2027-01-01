// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Capture.h"
#include "devices/dsp/DcBlocker.h"

// NeuralAmpModelerCore's and Eigen's code is third-party, so its warnings are off: every warning a build prints stays
// Phazite's own. GCC and Clang take their folders as system ones (CMakeLists.txt).
#if defined(_MSC_VER)
 #pragma warning(push, 0)
#endif

#include <Eigen/Core>
#include <NAM/activations.h>
#include <NAM/dsp.h>
#include <NAM/get_dsp.h>
#include <NAM/linear.h>
#include <NAM/lstm.h>
#include <NAM/model_config.h>
#include <NAM/sequential.h>
#include <NAM/wavenet/model.h>

#if defined(_MSC_VER)
 #pragma warning(pop)
#endif

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <cstdint>
#include <exception>
#include <string>
#include <type_traits>
#include <utility>

namespace phazite::devices::amp
{
namespace
{
    // Its samples are doubles, as the Amp hands them to it (NAM_SAMPLE_FLOAT isn't defined).
    static_assert (std::is_same_v<NAM_SAMPLE, double>);

    // A function between a network's layers, worked out by Eigen four numbers at a time: as exact as the library's own, which
    // takes them one by one, in a quarter of the time. A standard capture spent half of its time there.
    class FastFunction final : public nam::activations::Activation
    {
    public:
        using Values = Eigen::Map<Eigen::ArrayXf>;
        using Work = void (*) (Values);
        using nam::activations::Activation::apply;

        explicit FastFunction (Work workToDo)
            : work (workToDo)
        {
        }

        void apply (float* data, long size) override { work (Values (data, size)); }

        // In place of the library's own of that name, for every model made from then on.
        static void use (const char* name, Work work) { _activations[name] = std::make_shared<FastFunction> (work); }

    private:
        Work work;
    };

    // Once, before the library makes its first model. Its networks register themselves as the program starts, from files that
    // a linker leaves out of a static library where nothing names them: naming their functions here keeps them, and registers
    // any that is missing.
    void prepareLibrary()
    {
        [[maybe_unused]] static const auto prepared = []
        {
            auto& registry = nam::ConfigParserRegistry::instance();

            // not user text in the block below: the networks' names, as a capture's file has them
            const std::pair<const char*, nam::ConfigParserFunction> networks[] = { { "WaveNet", nam::wavenet::create_config },
                                                                                   { "LSTM", nam::lstm::create_config },
                                                                                   { "Linear", nam::linear::create_config },
                                                                                   { "Sequential", nam::sequential::create_config } };

            for (const auto& [name, parser] : networks)
                if (! registry.has (name))
                    registry.registerParser (name, parser);

            // not user text in the block below: the functions' names, as a capture's file has them
            const std::pair<const char*, FastFunction::Work> functions[] = {
                { "Tanh", [] (FastFunction::Values values) { values = values.tanh(); } },
                { "Sigmoid", [] (FastFunction::Values values) { values = values.logistic(); } },
                { "SiLU", [] (FastFunction::Values values) { values *= values.logistic(); } },
            };

            for (const auto& [name, work] : functions)
                FastFunction::use (name, work);

            return true;
        }();
    }

    // What was checked as the library's own JSON. It is no deeper than JUCE's reader of JSON goes, 256 levels.
    nlohmann::json toJson (const juce::var& value)
    {
        if (const auto* list = value.getArray())
        {
            auto json = nlohmann::json::array();

            for (const auto& each : *list)
                json.push_back (toJson (each));

            return json;
        }

        if (auto* object = value.getDynamicObject())
        {
            auto json = nlohmann::json::object();

            for (const auto& [name, each] : object->getProperties())
                json[name.toString().toStdString()] = toJson (each);

            return json;
        }

        if (value.isBool())
            return nlohmann::json ((bool) value);

        if (value.isInt() || value.isInt64())
            return nlohmann::json ((std::int64_t) (juce::int64) value);

        if (value.isDouble())
            return nlohmann::json ((double) value);

        if (value.isString())
            return nlohmann::json (value.toString().toStdString());

        return nlohmann::json (nullptr);
    }

    // One of the library's models, warmed up. A network gives a constant for silence, the library's standard example -58 dB
    // of it. Left in, it would take its room in the mix, and the Amp would never rest, as it rests only in silence. So it is
    // taken out here, at 5 Hz, as Neural Amp Modeler's own plug-in does.
    class NamModel final : public Model
    {
    public:
        NamModel (std::unique_ptr<nam::DSP> warmModel, double sampleRate, double silence)
            : network (std::move (warmModel))
        {
            const auto offset = (float) silence;
            blocker.prepare (sampleRate);
            blocker.settleAt (std::isfinite (offset) ? offset : 0.0f);
        }

        void process (const double* in, double* out, int numSamples) noexcept override
        {
            jassert (numSamples <= maxModelFrames);

            // It reads its input without changing it.
            double* ins[] = { const_cast<double*> (in) };
            double* outs[] = { out };
            network->process (ins, outs, numSamples);

            for (int i = 0; i < numSamples; ++i)
            {
                // What is no number would stay in the filter for ever.
                const auto sample = (float) out[i];
                out[i] = std::isfinite (sample) ? (double) blocker.process (sample) : 0.0;
            }
        }

    private:
        std::unique_ptr<nam::DSP> network;
        dsp::DcBlocker blocker;
    };

    class NamCapture final : public Capture
    {
    public:
        NamCapture (CaptureDetails readDetails, nlohmann::json checkedModel)
            : details (std::move (readDetails)),
              model (std::move (checkedModel))
        {
        }

        const CaptureDetails& getDetails() const noexcept override { return details; }

        std::unique_ptr<Model> makeModel() const override
        {
            // As it plays (Amp::process()): numbers too small for a float's full precision take many times as long to multiply.
            const juce::ScopedNoDenormals noDenormals;

            // It says what it can't take by throwing.
            try
            {
                auto dsp = nam::get_dsp (model, nam::DspLoadOptions { .prewarm = false });

                if (dsp == nullptr || dsp->NumInputChannels() != 1 || dsp->NumOutputChannels() != 1)
                    return nullptr;

                // Warmed up by hand, which says what it gives for silence.
                NAM_SAMPLE silence = 0.0;
                dsp->SetPrewarmOnReset (false);
                dsp->Reset (details.sampleRate, maxModelFrames);
                dsp->prewarm (nullptr, &silence);
                return std::make_unique<NamModel> (std::move (dsp), details.sampleRate, silence);
            }
            catch (const std::exception&)
            {
                return nullptr;
            }
        }

    private:
        const CaptureDetails details;
        const nlohmann::json model;
    };
} // namespace

ReadCapture readCapture (const juce::var& json)
{
    auto checked = checkCapture (json);

    if (checked.problem != CaptureProblem::none)
        return { .capture = {}, .problem = checked.problem };

    prepareLibrary();
    auto capture = std::make_shared<const NamCapture> (std::move (checked.details), toJson (checked.model));

    // Made once here, so that a file the check lets through and the library doesn't is refused as it is loaded.
    if (capture->makeModel() == nullptr)
        return { .capture = {}, .problem = CaptureProblem::damaged };

    return { .capture = std::move (capture), .problem = CaptureProblem::none };
}
} // namespace phazite::devices::amp
