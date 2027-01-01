// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CaptureFile.h"
#include "Capture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <utility>

namespace phazite::devices::amp
{
namespace
{
    constexpr int mostModelsDeep = 4;     // a network in a network's settings (condition_dsp, submodels, models)
    constexpr int mostListed = 256;       // the layers, dilations or models of a list
    constexpr int longestKernel = 1024;   // the taps of a convolution
    constexpr int mostWeights = 1048576;  // 4 MB of them; the trainer's own networks have some thousands
    constexpr int longestShownText = 200; // of a name or an author, shown in the editor
    constexpr double leastRate = 8000.0, mostRate = 384000.0;

    // The most a network may ask for, with the networks inside it. A standard capture asks for about a thirtieth of each.
    constexpr auto mostWork = std::int64_t { 1 } << 20;      // a sample's multiplications: at 48 kHz, some ten cores' work
    constexpr auto mostWarmingUp = std::int64_t { 1 } << 32; // the same over the samples it is warmed up with: a second or two
    constexpr auto mostRoom = std::int64_t { 1 } << 24;      // the numbers it keeps as it plays: 64 MB

    // The slowest activation takes about as long as so many multiplications.
    constexpr int activationWork = 64;

    // The library warms an LSTM up over half a second.
    constexpr double lstmWarmUpSeconds = 0.5;

    // A Linear's taps are multiplied one by one up to so many, and by an FFT, which takes less, past them. The library keeps
    // about so many numbers for each, and for a Linear, however short, so many blocks: the last it heard and what it gives.
    constexpr int mostTapsOneByOne = 1024, linearRoom = 40, linearBlocks = 33;

    // What a network takes in and gives out, how far back it listens, and what it asks for, once checked.
    struct Shape
    {
        int in = 1, out = 1;
        std::int64_t memory = 1;
        std::int64_t weights = 0;        // in its own list: the networks inside it have theirs
        std::int64_t work = 0, room = 0; // with the networks inside it (mostWork, mostRoom)
        double sampleRate = CaptureDetails {}.sampleRate;
        juce::String architecture {};
    };

    // A convolution of a network, its taps so far apart.
    struct Convolution
    {
        int from = 1, to = 1, kernel = 1, spacing = 1, groups = 1;
        bool bias = false;
    };

    bool isNumber (const juce::var& value)
    {
        return value.isInt() || value.isInt64() || value.isDouble();
    }

    // A number a float can hold, as the library takes it.
    bool isFinite (const juce::var& value)
    {
        return isNumber (value) && std::abs ((double) value) <= (double) std::numeric_limits<float>::max();
    }

    // Reads a network's settings, keeping the first problem it meets. After one it goes on only as far as is safe: what its
    // functions return then is within their ranges, and means nothing.
    class Checker
    {
    public:
        CaptureProblem problem = CaptureProblem::none;

        bool isFine() const noexcept { return problem == CaptureProblem::none; }

        void fail (CaptureProblem found = CaptureProblem::damaged) noexcept
        {
            if (isFine())
                problem = found;
        }

        // A network: its model as the library is given it, and its shape. Where it says no rate, it has the rate of the
        // network it is in.
        juce::var readModel (const juce::var& model, int depth, double outerRate, Shape& shape)
        {
            const auto otherwise = depth == 0 ? CaptureProblem::notACapture : CaptureProblem::damaged;

            if (depth > mostModelsDeep || model.getDynamicObject() == nullptr)
            {
                fail (otherwise);
                return {};
            }

            const auto architecture = model["architecture"];
            const auto config = model["config"];

            if (! architecture.isString() || config.getDynamicObject() == nullptr || ! model["version"].isString())
            {
                fail (otherwise);
                return {};
            }

            const auto version = readVersion (model["version"].toString());

            if (! isFine())
                return {};

            const auto name = architecture.toString();

            // One amp at several sizes: the largest, which is the last, plays.
            if (name == "SlimmableContainer")
            {
                const auto* sizes = getList (config, "submodels");
                const auto rate = readRate (model, outerRate);
                return sizes != nullptr ? readModel (sizes->getReference (sizes->size() - 1)["model"], depth + 1, rate, shape)
                                        : juce::var();
            }

            shape.sampleRate = readRate (model, outerRate);
            shape.architecture = name;
            juce::var read;

            if (name == "WaveNet")
                read = readWaveNet (config, depth, shape);
            else if (name == "LSTM")
                read = readLstm (config, shape);
            else if (name == "Linear")
                read = readLinear (config, shape);
            else if (name == "Sequential")
                read = readSequential (config, depth, model["sample_rate"].isVoid(), shape);
            else
                fail (CaptureProblem::unsupported);

            const auto weights = readWeights (model["weights"], shape.weights);

            if (! isFine() || ! require (shape.memory <= longestMemory && shape.work * shape.memory <= mostWarmingUp))
                return {};

            auto* checked = new juce::DynamicObject();
            juce::var result (checked);
            checked->setProperty ("version", version);
            checked->setProperty ("architecture", name);
            checked->setProperty ("config", read);
            checked->setProperty ("weights", weights);
            checked->setProperty ("sample_rate", shape.sampleRate);
            return result;
        }

    private:
        bool require (bool holds) noexcept
        {
            if (! holds)
                fail();

            return holds;
        }

        // A part of a network's work and room, which ends the reading at the most of either.
        void addCost (Shape& shape, std::int64_t work, std::int64_t room) noexcept
        {
            shape.work += work;
            shape.room += room;
            require (shape.work <= mostWork && shape.room <= mostRoom);
        }

        // A convolution, added to its network. Its weights are a matrix in each of its groups, but the library keeps one of all
        // its channels, with zeros between the groups, and multiplies it whole; only with a group for each channel has it one
        // weight a channel, and no matrix. That matrix is one side of a product, which it works out off the heap only up to
        // 128 KB (Capture.h). What it keeps besides is a block of what it gives, and of what it hears twice as far as it
        // listens back.
        void addConvolution (Shape& shape, const Convolution& added)
        {
            const auto [from, to, kernel, spacing, groups, bias] = added;

            if (! require (groups >= 1 && from % groups == 0 && to % groups == 0 && from * to <= 2 * mostChannels * mostChannels))
                return;

            const auto matrix = (std::int64_t) from * to;
            const auto biases = bias ? to : 0;
            const auto multiplied = (groups == from && from == to ? from : matrix) * kernel + biases;
            const auto reach = (std::int64_t) spacing * (kernel - 1);
            shape.weights += matrix / groups * kernel + biases;
            shape.memory += reach;
            addCost (shape, multiplied, multiplied + from * (2 * reach + maxModelFrames) + to * maxModelFrames);
        }

        // The version, as the library reads it; only the ones it knows, 0.5.0 to 0.7.x.
        juce::String readVersion (const juce::String& text)
        {
            const auto parts = juce::StringArray::fromTokens (text, ".", {});
            std::array<int, 3> numbers {};
            auto isKnown = parts.size() == (int) numbers.size();

            for (size_t i = 0; i < numbers.size() && isKnown; ++i)
            {
                const auto& part = parts[(int) i];
                isKnown = part.isNotEmpty() && part.length() <= 4 && part.containsOnly ("0123456789");
                numbers[i] = isKnown ? part.getIntValue() : 0;
            }

            if (! isKnown || numbers[0] != 0 || numbers[1] < 5 || numbers[1] > 7)
                fail (CaptureProblem::otherVersion);

            return juce::String (numbers[0]) + "." + juce::String (numbers[1]) + "." + juce::String (numbers[2]);
        }

        double readRate (const juce::var& model, double otherwise)
        {
            const auto rate = model["sample_rate"];

            if (rate.isVoid())
                return otherwise;

            return require (isFinite (rate) && (double) rate >= leastRate && (double) rate <= mostRate) ? (double) rate : otherwise;
        }

        juce::var readWeights (const juce::var& weights, std::int64_t needed)
        {
            const auto* list = weights.getArray();

            if (! require (list != nullptr && needed <= mostWeights && (std::int64_t) list->size() == needed))
                return {};

            for (const auto& weight : *list)
                if (! require (isFinite (weight)))
                    return {};

            return weights;
        }

        // A whole number within a range; the least, once something is wrong, so that what is worked out from it stays small.
        int readWhole (const juce::var& value, int least, int most)
        {
            const auto number = isNumber (value) ? (double) value : least - 1.0;
            const auto holds = number >= least && number <= most && juce::exactlyEqual (number, std::floor (number));
            return require (holds) ? (int) number : least;
        }

        int getWhole (const juce::var& object, const char* name, int least, int most) { return readWhole (object[name], least, most); }

        int getWhole (const juce::var& object, const char* name, int least, int most, int otherwise)
        {
            return object.hasProperty (name) ? getWhole (object, name, least, most) : otherwise;
        }

        bool getSwitch (const juce::var& object, const char* name)
        {
            const auto value = object[name];
            return require (value.isBool()) && (bool) value;
        }

        bool getSwitch (const juce::var& object, const char* name, bool otherwise)
        {
            return object.hasProperty (name) ? getSwitch (object, name) : otherwise;
        }

        juce::var getNumber (const juce::var& object, const char* name)
        {
            auto value = object[name];
            require (isFinite (value));
            return value;
        }

        // A list with something in it, not too long; nullptr, and a problem, otherwise.
        const juce::Array<juce::var>* getList (const juce::var& object, const char* name)
        {
            const auto* list = object[name].getArray();
            return require (list != nullptr && ! list->isEmpty() && list->size() <= mostListed) ? list : nullptr;
        }

        // An activation, a name or an object with one: applied to so many channels, all at once, or, where a gate splits a
        // layer's channels in two, to each alone. A PReLU's slopes are one for each channel: behind a gate the library reads
        // as many as there are channels, whether it has them or not, and it has one where the file gives a slope for all.
        juce::var readActivation (const juce::var& activation, int channels, bool eachAlone)
        {
            // not user text in the block below: the activations' names, as a capture's file has them
            constexpr std::array<std::string_view, 12> known { "Tanh",      "Hardtanh",      "Fasttanh",      "ReLU",
                                                               "LeakyReLU", "PReLU",         "Sigmoid",       "SiLU",
                                                               "Hardswish", "LeakyHardtanh", "LeakyHardTanh", "Softsign" };

            const auto type = activation.isString() ? activation : activation["type"];

            if (! require (type.isString()))
                return {};

            const auto name = type.toString().toStdString();

            if (! require (std::find (known.begin(), known.end(), std::string_view (name)) != known.end()))
                return {};

            auto* checked = new juce::DynamicObject();
            juce::var result (checked);
            checked->setProperty ("type", type);

            for (const auto* setting : { "negative_slope", "min_val", "max_val", "min_slope", "max_slope" })
                if (activation.hasProperty (setting))
                    checked->setProperty (setting, getNumber (activation, setting));

            if (activation.hasProperty ("negative_slopes"))
            {
                const auto* slopes = getList (activation, "negative_slopes");

                if (slopes == nullptr || ! require (eachAlone ? slopes->size() == channels : channels % slopes->size() == 0))
                    return {};

                for (const auto& slope : *slopes)
                    require (isFinite (slope));

                checked->setProperty ("negative_slopes", activation["negative_slopes"]);
            }

            // not user text: the activation's name, as a capture's file has it
            if (eachAlone && channels > 1 && name == "PReLU")
                require (activation.hasProperty ("negative_slopes") && ! activation.hasProperty ("negative_slope"));

            return result;
        }

        // How what conditions a layer changes its sum at one of its places (a FiLM), added to its network, with its settings put
        // into what is checked; nothing where the file has none there, or has it switched off.
        void readFilm (const juce::var& layers, const char* name, int condition, int channels, juce::DynamicObject& checked, Shape& shape)
        {
            const auto film = layers[name];

            if (! layers.hasProperty (name) || (film.isBool() && ! (bool) film))
                return;

            if (! require (film.getDynamicObject() != nullptr) || ! getSwitch (film, "active", true))
                return;

            const auto shift = getSwitch (film, "shift", true);
            const auto groups = getWhole (film, "groups", 1, 2 * mostChannels, 1);
            auto* settings = new juce::DynamicObject();
            const juce::var held (settings);
            settings->setProperty ("active", true);
            settings->setProperty ("shift", shift);
            settings->setProperty ("groups", groups);
            checked.setProperty (name, held);
            addConvolution (shape, { .from = condition, .to = (shift ? 2 : 1) * channels, .groups = groups, .bias = true });
            addCost (shape, channels, channels * maxModelFrames);
        }

        // A layer's gate, by its place in the list or of all alike: its name, and the second half's activation.
        struct Gate
        {
            juce::var mode { "none" }, second {};
            bool isOn = false;
        };

        Gate readGate (const juce::var& layers, int index, int count, int bottleneck)
        {
            Gate gate;
            auto isOlder = false; // "gated", whose second half is a Sigmoid whatever else the file says

            if (layers.hasProperty ("gating_mode"))
            {
                const auto modes = layers["gating_mode"];
                const auto* list = modes.getArray();

                if (list != nullptr && ! require (list->size() == count))
                    return gate;

                gate.mode = list != nullptr ? list->getReference (index) : modes;
            }
            else if (getSwitch (layers, "gated", false))
            {
                gate.mode = "gated";
                isOlder = true;
            }

            const auto mode = gate.mode.toString();

            if (! require (gate.mode.isString() && (mode == "none" || mode == "gated" || mode == "blended")))
                return gate;

            gate.isOn = mode != "none";

            if (gate.isOn)
            {
                const auto seconds = isOlder ? juce::var() : layers["secondary_activation"];
                const auto* list = seconds.getArray();

                if (list != nullptr && ! require (list->size() == count))
                    return gate;

                const auto second = list != nullptr ? list->getReference (index) : seconds;

                // not user text: an activation's name, as a capture's file has it
                gate.second = readActivation (second.isVoid() ? juce::var ("Sigmoid") : second, bottleneck, true);
            }

            return gate;
        }

        // One array of a WaveNet's layers, added to it; `channelsIn` comes as the channels it is handed and leaves as its own,
        // and `headIn` as those of the sum it is handed (0 for the first array) and leaves as those of the one it hands on.
        juce::var readLayers (const juce::var& layers, int condition, int& channelsIn, int& headIn, Shape& shape)
        {
            const auto* dilations = getList (layers, "dilations");

            if (dilations == nullptr)
                return {};

            const auto count = dilations->size();
            const auto channels = getWhole (layers, "channels", 1, mostChannels);
            const auto bottleneck = getWhole (layers, "bottleneck", 1, mostChannels, channels);
            const auto groupsInput = getWhole (layers, "groups_input", 1, mostChannels, 1);
            const auto groupsMixin = getWhole (layers, "groups_input_mixin", 1, mostChannels, 1);
            require (getWhole (layers, "input_size", 1, mostChannels) == channelsIn);
            require (getWhole (layers, "condition_size", 1, mostChannels) == condition);

            auto* checked = new juce::DynamicObject();
            juce::var result (checked);
            checked->setProperty ("input_size", channelsIn);
            checked->setProperty ("condition_size", condition);
            checked->setProperty ("channels", channels);
            checked->setProperty ("bottleneck", bottleneck);
            checked->setProperty ("groups_input", groupsInput);
            checked->setProperty ("groups_input_mixin", groupsMixin);

            // The two small matrices after each layer: to the next layer, and to the head.
            auto layerOut = true, headOut = false;
            auto layerGroups = 1, headGroups = 1, headChannels = bottleneck;

            if (layers.hasProperty ("layer1x1"))
            {
                const auto settings = layers["layer1x1"];
                layerOut = getSwitch (settings, "active");
                layerGroups = getWhole (settings, "groups", 1, mostChannels);
            }

            if (layers.hasProperty ("head1x1"))
            {
                const auto settings = layers["head1x1"];
                headOut = getSwitch (settings, "active");
                headGroups = getWhole (settings, "groups", 1, mostChannels);
                const auto wanted = getWhole (settings, "out_channels", 1, mostChannels);
                headChannels = headOut ? wanted : bottleneck;
            }

            require (layerOut || bottleneck == channels);
            require (headIn == 0 || (headIn == headChannels && headIn == channels));
            setMatrix (*checked, "layer1x1", layerOut, layerGroups, 0);
            setMatrix (*checked, "head1x1", headOut, headGroups, headChannels);

            // The layers.
            addConvolution (shape, { .from = channelsIn, .to = channels });
            juce::Array<juce::var> kernels, spacings, activations, modes, seconds;

            for (int i = 0; i < count && isFine(); ++i)
            {
                const auto spacing = readWhole (dilations->getReference (i), 1, longestMemory);
                const auto kernel = readKernel (layers, i, count);
                const auto gate = readGate (layers, i, count, bottleneck);
                const auto wide = gate.isOn ? 2 * bottleneck : bottleneck;
                const auto activation = layers["activation"];
                const auto* list = activation.getArray();

                if (list != nullptr && ! require (list->size() == count))
                    return {};

                kernels.add (kernel);
                spacings.add (spacing);
                activations.add (readActivation (list != nullptr ? list->getReference (i) : activation, bottleneck, gate.isOn));
                modes.add (gate.mode);
                seconds.add (gate.second);
                addConvolution (
                    shape, { .from = channels, .to = wide, .kernel = kernel, .spacing = spacing, .groups = groupsInput, .bias = true });
                addConvolution (shape, { .from = condition, .to = wide, .groups = groupsMixin });

                if (layerOut)
                    addConvolution (shape, { .from = bottleneck, .to = channels, .groups = layerGroups, .bias = true });

                if (headOut)
                    addConvolution (shape, { .from = bottleneck, .to = headChannels, .groups = headGroups, .bias = true });

                // Its activations; its sum, and what it hands to the next layer and to the head.
                addCost (shape, wide * activationWork, (wide + channels + headChannels) * maxModelFrames);
                readFilm (layers, "conv_pre_film", condition, channels, *checked, shape);
                readFilm (layers, "conv_post_film", condition, wide, *checked, shape);
                readFilm (layers, "input_mixin_pre_film", condition, condition, *checked, shape);
                readFilm (layers, "input_mixin_post_film", condition, wide, *checked, shape);
                readFilm (layers, "activation_pre_film", condition, wide, *checked, shape);
                readFilm (layers, "activation_post_film", condition, bottleneck, *checked, shape);
                readFilm (layers, "layer1x1_post_film", condition, channels, *checked, shape);
                readFilm (layers, "head1x1_post_film", condition, headChannels, *checked, shape);
                require (layerOut || ! checked->hasProperty ("layer1x1_post_film"));
                require (headOut || ! checked->hasProperty ("head1x1_post_film"));
            }

            checked->setProperty ("dilations", spacings);
            checked->setProperty ("kernel_sizes", kernels);
            checked->setProperty ("activation", activations);
            checked->setProperty ("gating_mode", modes);
            checked->setProperty ("secondary_activation", seconds);

            // Its head: "head" in newer files, "head_size" and "head_bias" in older ones.
            const auto head = layers["head"];
            const auto isNew = ! head.isVoid();
            const auto headSize =
                isNew ? getWhole (head, "out_channels", 1, mostChannels) : getWhole (layers, "head_size", 1, mostChannels);
            const auto headKernel = isNew ? getWhole (head, "kernel_size", 1, longestKernel) : 1;
            const auto headSpacing = isNew ? getWhole (head, "head_dilation", 1, longestMemory, 1) : 1;
            const auto headBias = isNew ? getSwitch (head, "bias") : getSwitch (layers, "head_bias");
            auto* headSettings = new juce::DynamicObject();
            const juce::var headHeld (headSettings);
            headSettings->setProperty ("out_channels", headSize);
            headSettings->setProperty ("kernel_size", headKernel);
            headSettings->setProperty ("head_dilation", headSpacing);
            headSettings->setProperty ("bias", headBias);
            checked->setProperty ("head", headHeld);
            addConvolution (shape,
                            { .from = headChannels, .to = headSize, .kernel = headKernel, .spacing = headSpacing, .bias = headBias });
            channelsIn = channels;
            headIn = headSize;
            return result;
        }

        int readKernel (const juce::var& layers, int index, int count)
        {
            if (! layers.hasProperty ("kernel_sizes"))
                return getWhole (layers, "kernel_size", 1, longestKernel);

            const auto* sizes = getList (layers, "kernel_sizes");

            if (sizes == nullptr || ! require (sizes->size() == count && ! layers.hasProperty ("kernel_size")))
                return 1;

            return readWhole (sizes->getReference (index), 1, longestKernel);
        }

        static void setMatrix (juce::DynamicObject& checked, const char* name, bool active, int groups, int channels)
        {
            auto* settings = new juce::DynamicObject();
            const juce::var held (settings);
            settings->setProperty ("active", active);
            settings->setProperty ("groups", groups);

            if (channels > 0)
                settings->setProperty ("out_channels", channels);

            checked.setProperty (name, held);
        }

        juce::var readWaveNet (const juce::var& config, int depth, Shape& shape)
        {
            const auto* arrays = getList (config, "layers");

            if (arrays == nullptr)
                return {};

            auto* checked = new juce::DynamicObject();
            juce::var result (checked);
            shape.in = getWhole (config, "in_channels", 1, mostChannels, 1);
            checked->setProperty ("in_channels", shape.in);
            auto condition = shape.in;

            // A network of its own that hears the same sound, and conditions the layers with what it makes of it.
            if (const auto conditioner = config["condition_dsp"]; ! conditioner.isVoid())
            {
                Shape conditionShape;
                checked->setProperty ("condition_dsp", readModel (conditioner, depth + 1, shape.sampleRate, conditionShape));
                require (conditionShape.in == shape.in && juce::exactlyEqual (conditionShape.sampleRate, shape.sampleRate));

                // The library makes no room for the networks inside a Sequential here: they would play into none.
                if (conditionShape.architecture == "Sequential")
                    fail (CaptureProblem::unsupported);

                condition = conditionShape.out;
                shape.memory += conditionShape.memory;
                addCost (shape, conditionShape.work, conditionShape.room);
            }

            juce::Array<juce::var> layers;
            auto channels = shape.in, headChannels = 0;

            for (const auto& array : *arrays)
            {
                if (! isFine())
                    return {};

                layers.add (readLayers (array, condition, channels, headChannels, shape));
            }

            checked->setProperty ("layers", layers);
            checked->setProperty ("head_scale", getNumber (config, "head_scale"));
            shape.out = headChannels;

            // What follows the layers, if anything does.
            if (const auto head = config["head"]; ! head.isVoid())
                checked->setProperty ("head", readHead (head, shape));

            ++shape.weights; // the head's scale again, last of all
            return result;
        }

        juce::var readHead (const juce::var& head, Shape& shape)
        {
            const auto* sizes = getList (head, "kernel_sizes");

            if (sizes == nullptr)
                return {};

            const auto channels = getWhole (head, "channels", 1, mostChannels);
            const auto channelsOut = getWhole (head, "out_channels", 1, mostChannels);
            require (head["in_channels"].isVoid() || getWhole (head, "in_channels", 1, mostChannels) == shape.out);
            juce::Array<juce::var> kernels;
            juce::var activation;
            auto from = shape.out;

            for (int i = 0; i < sizes->size() && isFine(); ++i)
            {
                const auto kernel = readWhole (sizes->getReference (i), 1, longestKernel);
                const auto to = i + 1 == sizes->size() ? channelsOut : channels;
                activation = readActivation (head["activation"], from, false); // the same one, before each
                addCost (shape, from * activationWork, 0);
                addConvolution (shape, { .from = from, .to = to, .kernel = kernel, .bias = true });
                kernels.add (kernel);
                from = to;
            }

            auto* checked = new juce::DynamicObject();
            juce::var result (checked);
            checked->setProperty ("channels", channels);
            checked->setProperty ("out_channels", channelsOut);
            checked->setProperty ("activation", activation);
            checked->setProperty ("kernel_sizes", kernels);
            shape.out = channelsOut;
            return result;
        }

        juce::var readLstm (const juce::var& config, Shape& shape)
        {
            const auto layers = getWhole (config, "num_layers", 1, mostListed);
            const auto hidden = getWhole (config, "hidden_size", 1, mostChannels);
            const auto input = getWhole (config, "input_size", 1, mostChannels);
            shape.in = getWhole (config, "in_channels", 1, mostChannels, 1);
            shape.out = getWhole (config, "out_channels", 1, mostChannels, 1);
            require (input == shape.in);
            auto from = (std::int64_t) input;

            for (int i = 0; i < layers; ++i)
            {
                // Its four gates' matrix and bias, and the two states it starts with; and five activations a cell.
                const auto held = 4 * hidden * (from + hidden) + 4 * hidden + 2 * hidden;
                shape.weights += held;
                addCost (shape, held + 5 * hidden * activationWork, held);
                from = hidden;
            }

            const auto head = shape.out * hidden + shape.out;
            shape.weights += head;
            addCost (shape, head, head);
            shape.memory = (std::int64_t) std::ceil (lstmWarmUpSeconds * shape.sampleRate);
            auto* checked = new juce::DynamicObject();
            juce::var result (checked);
            checked->setProperty ("num_layers", layers);
            checked->setProperty ("hidden_size", hidden);
            checked->setProperty ("input_size", input);
            checked->setProperty ("in_channels", shape.in);
            checked->setProperty ("out_channels", shape.out);
            return result;
        }

        juce::var readLinear (const juce::var& config, Shape& shape)
        {
            const auto length = getWhole (config, "receptive_field", 1, longestMemory);
            const auto bias = getSwitch (config, "bias");
            require (getWhole (config, "in_channels", 1, 1, 1) == 1 && getWhole (config, "out_channels", 1, 1, 1) == 1);
            shape.weights = length + (bias ? 1 : 0);
            shape.memory = length;
            addCost (shape, activationWork + std::min (length, mostTapsOneByOne),
                     (std::int64_t) linearRoom * length + linearBlocks * maxModelFrames);
            auto* checked = new juce::DynamicObject();
            juce::var result (checked);
            checked->setProperty ("receptive_field", length);
            checked->setProperty ("bias", bias);
            return result;
        }

        juce::var readSequential (const juce::var& config, int depth, bool takesFirstRate, Shape& shape)
        {
            const auto* models = getList (config, "models");

            if (models == nullptr)
                return {};

            juce::Array<juce::var> read;
            auto channels = 0;

            for (const auto& model : *models)
            {
                if (! isFine())
                    return {};

                Shape one;
                read.add (readModel (model, depth + 1, shape.sampleRate, one));

                if (channels == 0)
                {
                    shape.in = one.in;
                    shape.sampleRate = takesFirstRate ? one.sampleRate : shape.sampleRate;
                }

                require (channels == 0 || channels == one.in);
                require (juce::exactlyEqual (one.sampleRate, shape.sampleRate));
                channels = shape.out = one.out;
                shape.memory += one.memory;
                addCost (shape, one.work, one.room);
            }

            auto* checked = new juce::DynamicObject();
            juce::var result (checked);
            checked->setProperty ("models", read);
            return result;
        }
    };

    // A text of a capture's metadata, on one line and no longer than an editor shows; empty for what is no text.
    juce::String readText (const juce::var& metadata, const char* name)
    {
        const auto value = metadata[name];
        return value.isString() ? value.toString().replaceCharacters ("\r\n\t", "   ").trim().substring (0, longestShownText)
                                : juce::String();
    }

    CaptureDetails readDetails (const juce::var& json, const Shape& shape)
    {
        // The largest size's own metadata where a container gives itself no name: the trainer writes both.
        auto metadata = json["metadata"];

        if (const auto* sizes = json["config"]["submodels"].getArray(); sizes != nullptr && ! sizes->isEmpty())
            if (readText (metadata, "name").isEmpty())
                metadata = sizes->getReference (sizes->size() - 1)["model"]["metadata"];

        CaptureDetails details;
        details.name = readText (metadata, "name");
        details.author = readText (metadata, "modeled_by");
        details.gear = (readText (metadata, "gear_make") + " " + readText (metadata, "gear_model")).trim();
        details.tone = readText (metadata, "tone_type");
        details.architecture = shape.architecture;
        details.sampleRate = shape.sampleRate;

        if (const auto loudness = metadata["loudness"]; isFinite (loudness))
            details.loudness = (double) loudness;

        return details;
    }
} // namespace

CheckedCapture checkCapture (const juce::var& json)
{
    Checker checker;
    Shape shape;
    auto model = checker.readModel (json, 0, shape.sampleRate, shape);

    if (checker.isFine() && (shape.in != 1 || shape.out != 1))
        checker.fail (CaptureProblem::unsupported);

    if (! checker.isFine())
        return { .problem = checker.problem };

    return { .problem = CaptureProblem::none, .details = readDetails (json, shape), .model = std::move (model) };
}
} // namespace phazite::devices::amp
