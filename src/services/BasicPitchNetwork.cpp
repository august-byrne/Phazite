// SPDX-License-Identifier: AGPL-3.0-or-later
// The steps are those the model's file lists, written in C++ for Phazite; Basic Pitch's basic_pitch/models.py and
// basic_pitch/layers (Copyright 2022 Spotify AB, Apache-2.0) say what each is for.
#include "BasicPitchNetwork.h"
#include "devices/core/AudioThreads.h"

#include <PhaziteText/services.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite::basicPitch
{
namespace words = ::phazite::text::services;

namespace
{
    // The filter bank's: nine octaves of pitches a third of a semitone apart, from the lowest A up. The lowest octave begins
    // fifteen pitches below that A, which nothing reads.
    constexpr int numOctaves = 9, octavePitches = 36, pitchesBelow = 15;
    constexpr int numPitches = numOctaves * octavePitches - pitchesBelow;
    constexpr int kernelLength = 256; // in samples, as its low-pass's
    constexpr int frameHop = 256;     // samples from one frame to the next

    //==============================================================================
    // Numbers in channels, each of so many rows (a window's frames) of so many columns (pitches, the lowest first). A sound is
    // one row of samples.
    struct Grid
    {
        Grid (int c, int r, int w)
            : channels (c),
              rows (r),
              columns (w),
              values ((std::size_t) c * (std::size_t) r * (std::size_t) w)
        {
        }

        float* getRow (int channel, int row) { return values.data() + getPlace (channel, row); }
        const float* getRow (int channel, int row) const { return values.data() + getPlace (channel, row); }

        int channels, rows, columns;
        std::vector<float> values;

    private:
        std::size_t getPlace (int channel, int row) const
        {
            return ((std::size_t) channel * (std::size_t) rows + (std::size_t) row) * (std::size_t) columns;
        }
    };

    // A convolution's numbers: for each channel it makes a bias, and for each channel it reads a kernel of rows and columns.
    struct Convolution
    {
        Convolution (int o, int i, int r, int c)
            : outputs (o),
              inputs (i),
              rows (r),
              columns (c),
              biases ((std::size_t) o)
        {
        }

        const float* getRow (int output, int input, int row) const
        {
            return kernels.data() + (std::size_t) ((output * inputs + input) * rows + row) * (std::size_t) columns;
        }

        int outputs, inputs, rows, columns;
        std::vector<float> kernels {}, biases;
    };

    // What the whole network is made of. Each number of the answer is its channel's bias and the sum of the input's numbers under
    // the kernel, each times the kernel's own there. The kernel moves by `step` columns from one number to the next, beginning
    // `before` columns to the left of the input, and has as many rows above a number's own as below it. Around the input all is 0.
    //
    // The innermost loop adds a row of the input, times one number of a kernel, to a row of the answer: JUCE does that several
    // numbers at a time. So that it holds for any step, each row is first dealt out into `step` rows of every step-th column.
    Grid convolve (const Grid& input, const Convolution& layer, int step, int before, int columns)
    {
        Grid dealt (input.channels * step, input.rows, (layer.columns - 1) / step + columns);

        for (int channel = 0; channel < dealt.channels; ++channel)
        {
            for (int row = 0; row < dealt.rows; ++row)
            {
                const auto* from = input.getRow (channel / step, row);
                auto* to = dealt.getRow (channel, row);

                for (int i = 0; i < dealt.columns; ++i)
                    if (const auto column = i * step + channel % step - before; juce::isPositiveAndBelow (column, input.columns))
                        to[i] = from[column];
            }
        }

        Grid answer (layer.outputs, input.rows, columns);

        for (int output = 0; output < answer.channels; ++output)
        {
            for (int row = 0; row < answer.rows; ++row)
            {
                auto* sums = answer.getRow (output, row);
                juce::FloatVectorOperations::fill (sums, layer.biases[(std::size_t) output], columns);

                for (int channel = 0; channel < layer.inputs; ++channel)
                {
                    for (int kernelRow = 0; kernelRow < layer.rows; ++kernelRow)
                    {
                        const auto inputRow = row + kernelRow - layer.rows / 2;

                        if (! juce::isPositiveAndBelow (inputRow, input.rows))
                            continue;

                        const auto* kernel = layer.getRow (output, channel, kernelRow);

                        for (int i = 0; i < layer.columns; ++i)
                            juce::FloatVectorOperations::addWithMultiply (
                                sums, dealt.getRow (channel * step + i % step, inputRow) + i / step, kernel[i], columns);
                    }
                }
            }
        }

        return answer;
    }

    // The same with the kernel in the middle of each number's place: one for each of the input's columns, or every step-th.
    Grid convolve (const Grid& input, const Convolution& layer, int step = 1)
    {
        return convolve (input, layer, step, (layer.columns - step) / 2, input.columns / step);
    }

    //==============================================================================
    struct FilterBank
    {
        Convolution sines { octavePitches, 1, 1, kernelLength }, cosines { octavePitches, 1, 1, kernelLength };
        Convolution lowPass { 1, 1, 1, kernelLength };
        std::vector<float> gains {}; // a pitch's, the higher the lower it is
    };

    // The sound with some of itself turned round at each end, for the kernels that reach past its first and last samples.
    Grid reflect (const Grid& sound)
    {
        constexpr auto reach = kernelLength / 2;
        Grid padded (1, 1, sound.columns + 2 * reach);
        const auto* from = sound.getRow (0, 0);
        auto* to = padded.getRow (0, 0) + reach;
        std::copy_n (from, sound.columns, to);

        for (int i = 1; i <= reach; ++i)
        {
            to[-i] = from[i];
            to[sound.columns - 1 + i] = from[sound.columns - 1 - i];
        }

        return padded;
    }

    // The power of each pitch in each frame: a constant-Q transform, which listens to each for as many of its own periods. The
    // kernels are the highest octave's. The octave below is heard by the same ones in the sound at half its rate, and so on down.
    Grid hearPitches (const FilterBank& bank, std::span<const float> samples)
    {
        Grid sound (1, 1, windowSamples);
        std::copy_n (samples.begin(), std::min (samples.size(), sound.values.size()), sound.values.begin());
        Grid powers (1, windowFrames, numPitches);

        for (int octave = numOctaves - 1; octave >= 0; --octave)
        {
            const auto padded = reflect (sound);
            const auto hop = frameHop >> (numOctaves - 1 - octave);
            const auto sines = convolve (padded, bank.sines, hop, 0, windowFrames);
            const auto cosines = convolve (padded, bank.cosines, hop, 0, windowFrames);

            for (int i = 0; i < octavePitches; ++i)
            {
                const auto pitch = octave * octavePitches + i - pitchesBelow;

                if (pitch < 0)
                    continue;

                const auto* sine = sines.getRow (i, 0);
                const auto* cosine = cosines.getRow (i, 0);
                const auto gain = bank.gains[(std::size_t) pitch];

                for (int frame = 0; frame < windowFrames; ++frame)
                    powers.getRow (0, frame)[pitch] = (sine[frame] * sine[frame] + cosine[frame] * cosine[frame]) * gain * gain;
            }

            if (octave > 0)
                sound = convolve (sound, bank.lowPass, 2);
        }

        return powers;
    }

    // The powers in decibels, from 0 for the quietest in the window to 1 for the loudest (all 0 where they are alike, as in
    // silence), then brought to the scale the network learned with.
    void toLevels (Grid& powers, float scale, float offset)
    {
        for (auto& each : powers.values)
            each = 10.0f * std::log10 (each + 1.0e-10f);

        const auto range = juce::FloatVectorOperations::findMinAndMax (powers.values.data(), (int) powers.values.size());

        for (auto& each : powers.values)
            each = (range.isEmpty() ? 0.0f : (each - range.getStart()) / range.getLength()) * scale + offset;
    }

    // Each pitch with what sounds along with it: a channel for each of these times its frequency, 0 above the highest pitch heard
    // and below the lowest.
    Grid stackHarmonics (const Grid& levels)
    {
        constexpr std::array harmonics { 0.5, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0 };
        Grid stacked ((int) harmonics.size(), levels.rows, NoteActivations::pitchesWide);

        for (int channel = 0; channel < stacked.channels; ++channel)
        {
            const auto above = juce::roundToInt (octavePitches * std::log2 (harmonics[(std::size_t) channel]));

            for (int row = 0; row < stacked.rows; ++row)
                for (int pitch = 0; pitch < stacked.columns; ++pitch)
                    if (juce::isPositiveAndBelow (pitch + above, levels.columns))
                        stacked.getRow (channel, row)[pitch] = levels.getRow (0, row)[pitch + above];
        }

        return stacked;
    }

    //==============================================================================
    // What goes between two convolutions (a rectifier) and after the last (the logistic function, from 0 to 1).
    Grid rectified (Grid grid)
    {
        for (auto& each : grid.values)
            each = std::max (0.0f, each);

        return grid;
    }

    Grid asChances (Grid grid)
    {
        for (auto& each : grid.values)
            each = 1.0f / (1.0f + std::exp (-each));

        return grid;
    }

    // The channels of one, then the other's.
    Grid join (const Grid& first, const Grid& second)
    {
        Grid both (first.channels + second.channels, first.rows, first.columns);
        std::copy (second.values.begin(), second.values.end(), std::copy (first.values.begin(), first.values.end(), both.values.begin()));
        return both;
    }

    //==============================================================================
    // The model's file is ONNX's (https://onnx.ai): one message of Protocol Buffers
    // (https://protobuf.dev/programming-guides/encoding), which is fields one after another, each with its number and what it
    // holds: a whole number, or bytes, which may be a message again. Only the tables of numbers in it are read.
    using Bytes = std::span<const std::uint8_t>;

    struct Field
    {
        std::uint64_t number = 0;
        std::uint64_t value = 0; // of a field that holds a whole number
        Bytes bytes {};          // of any other
    };

    // The fields read here, by their numbers in ONNX's definition (onnx.proto), and its number for a table of floats.
    constexpr std::uint64_t modelGraph = 7, graphTable = 5, tableSize = 1, tableType = 2, tableName = 8, tableBytes = 9, floatType = 1;

    // The whole number a message begins with, taken off it: seven bits a byte, the lowest first, all bytes but the last with
    // their highest bit set. None where the message ends before it does.
    std::optional<std::uint64_t> takeNumber (Bytes& message)
    {
        std::uint64_t number = 0;

        for (std::size_t i = 0; i < std::min (message.size(), (std::size_t) 10); ++i)
        {
            number |= (std::uint64_t) (message[i] & 0x7f) << (7 * i);

            if (message[i] < 0x80)
            {
                message = message.subspan (i + 1);
                return number;
            }
        }

        return std::nullopt;
    }

    // The field a message begins with, taken off it: none at its end, nor where what is left of it isn't one.
    std::optional<Field> takeField (Bytes& message)
    {
        const auto key = takeNumber (message);

        if (! key.has_value())
            return std::nullopt;

        Field field { .number = *key >> 3 };
        std::optional<std::uint64_t> length;

        switch (*key & 7)
        {
            case 0:
                if (const auto value = takeNumber (message))
                {
                    field.value = *value;
                    return field;
                }

                return std::nullopt;

            case 1:
                length = 8;
                break;
            case 2:
                length = takeNumber (message);
                break;
            case 5:
                length = 4;
                break;
            default:
                return std::nullopt;
        }

        if (! length.has_value() || *length > message.size())
            return std::nullopt;

        field.bytes = message.first ((std::size_t) *length);
        message = message.subspan ((std::size_t) *length);
        return field;
    }

    // The table of floats of this name and this shape in the network's graph; empty where there is none. The file joins with
    // semicolons the names of all the steps a table was made of: the last of them is looked for.
    std::vector<float> findTable (Bytes graph, std::string_view name, const std::vector<std::uint64_t>& shape)
    {
        while (const auto part = takeField (graph))
        {
            if (part->number != graphTable)
                continue;

            std::string_view names;
            std::vector<std::uint64_t> sizes;
            std::uint64_t type = 0;
            Bytes bytes;

            for (auto table = part->bytes; const auto field = takeField (table);)
            {
                if (field->number == tableSize)
                    sizes.push_back (field->value);
                else if (field->number == tableType)
                    type = field->value;
                else if (field->number == tableName)
                    names = { reinterpret_cast<const char*> (field->bytes.data()), field->bytes.size() };
                else if (field->number == tableBytes)
                    bytes = field->bytes;
            }

            if (names.substr (names.rfind (';') + 1) != name)
                continue;

            std::size_t count = 1;

            for (const auto size : shape)
                count *= (std::size_t) size;

            if (type != floatType || sizes != shape || bytes.size() != count * sizeof (float))
                return {};

            std::vector<float> values (count);

            for (std::size_t i = 0; i < count; ++i)
                values[i] = std::bit_cast<float> (juce::ByteOrder::littleEndianInt (bytes.data() + i * sizeof (float)));

            return values;
        }

        return {};
    }
} // namespace

//==============================================================================
struct Network::Numbers
{
    FilterBank bank {};
    float scale = 1.0f, offset = 0.0f; // toLevels()'s

    // Two convolutions for each of the three answers.
    Convolution contourParts { 8, 8, 3, 39 }, contours { 1, 8, 5, 5 };
    Convolution noteParts { 32, 1, 7, 7 }, notes { 1, 32, 7, 3 };
    Convolution onsetParts { 32, 8, 5, 5 }, onsets { 1, 33, 3, 3 };
};

Network::Network (std::unique_ptr<const Numbers> learned)
    : numbers (std::move (learned))
{
}

Network::~Network() = default;

std::unique_ptr<const Network> Network::read (const juce::MemoryBlock& file)
{
    Bytes model { static_cast<const std::uint8_t*> (file.getData()), file.getSize() }, graph;

    while (const auto field = takeField (model))
        if (field->number == modelGraph)
            graph = field->bytes;

    auto made = std::make_unique<Numbers>();
    auto whole = true;

    const auto readTable = [&graph, &whole] (std::string_view name, const std::vector<std::uint64_t>& shape)
    {
        auto table = findTable (graph, name, shape);
        whole = whole && ! table.empty();
        return table;
    };

    const auto readKernels = [&readTable] (Convolution& layer, std::string_view name)
    {
        layer.kernels = readTable (name, { (std::uint64_t) layer.outputs, (std::uint64_t) layer.inputs, (std::uint64_t) layer.rows,
                                           (std::uint64_t) layer.columns });
    };

    const auto readBiases = [&readTable] (Convolution& layer, std::string_view name)
    { layer.biases = readTable (name, { (std::uint64_t) layer.outputs }); };

    readKernels (made->bank.sines, "const_fold_opt__664");
    readKernels (made->bank.cosines, "const_fold_opt__655");
    readKernels (made->bank.lowPass, "const_fold_opt__734");
    made->bank.gains = readTable ("model_1/cq_t2010v2_1/Sqrt", { (std::uint64_t) numPitches, 1, 1 });
    const auto scale = readTable ("model_1/batch_normalization/FusedBatchNormV3", { 1 });
    const auto offset = readTable ("model_1/batch_normalization/FusedBatchNormV31", { 1 });

    readKernels (made->contourParts, "const_fold_opt__727");
    readBiases (made->contourParts, "model_1/conv2d_1/Conv2D");
    readKernels (made->contours, "const_fold_opt__710");
    readBiases (made->contours, "model_1/contours-reduced/BiasAdd/ReadVariableOp");
    readKernels (made->noteParts, "const_fold_opt__738");
    readBiases (made->noteParts, "model_1/conv2d_2/BiasAdd/ReadVariableOp");
    readKernels (made->notes, "const_fold_opt__702");
    readBiases (made->notes, "model_1/conv2d_3/BiasAdd/ReadVariableOp");
    readKernels (made->onsetParts, "const_fold_opt__707");
    readBiases (made->onsetParts, "model_1/conv2d_4/Conv2D");
    readKernels (made->onsets, "const_fold_opt__680");
    readBiases (made->onsets, "model_1/conv2d_5/BiasAdd/ReadVariableOp");

    if (! whole)
        return nullptr;

    made->scale = scale.front();
    made->offset = offset.front();
    return std::unique_ptr<const Network> (new Network (std::move (made)));
}

juce::Result Network::run (std::span<const float> samples, NoteActivations& heard) const
{
    heard = {};

    if (devices::isOwnAudioThread() || juce::MessageManager::existsAndIsCurrentThread())
    {
        jassertfalse;
        return juce::Result::fail (words::models::wrongThread);
    }

    jassert (samples.size() == (std::size_t) windowSamples);
    const juce::ScopedNoDenormals noDenormals;

    auto levels = hearPitches (numbers->bank, samples);
    toLevels (levels, numbers->scale, numbers->offset);
    const auto harmonics = stackHarmonics (levels);

    // The notes are found in the contours, three pitches to a note, and the onsets in the harmonics with the notes beside them.
    auto contours = asChances (convolve (rectified (convolve (harmonics, numbers->contourParts)), numbers->contours));
    auto notes = asChances (convolve (rectified (convolve (contours, numbers->noteParts, 3)), numbers->notes));
    auto onsets = asChances (convolve (join (notes, rectified (convolve (harmonics, numbers->onsetParts, 3))), numbers->onsets));

    heard.frames = windowFrames;
    heard.contours = std::move (contours.values);
    heard.notes = std::move (notes.values);
    heard.onsets = std::move (onsets.values);
    return juce::Result::ok();
}
} // namespace phazite::basicPitch
