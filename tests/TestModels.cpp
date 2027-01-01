// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestModels.h"
#include "TestHelpers.h"
#include "services/BasicPitchNetwork.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <utility>

namespace phazite::test
{
namespace
{
    // What a message of Protocol Buffers is made of, as BasicPitchNetwork.cpp reads it: a whole number, seven bits a byte, and
    // fields that hold one, or bytes.
    void writeNumber (juce::OutputStream& out, std::uint64_t number)
    {
        for (; number > 0x7f; number >>= 7)
            out.writeByte ((char) ((number & 0x7f) | 0x80));

        out.writeByte ((char) number);
    }

    void writeField (juce::OutputStream& out, std::uint64_t field, std::uint64_t number)
    {
        writeNumber (out, field << 3);
        writeNumber (out, number);
    }

    void writeField (juce::OutputStream& out, std::uint64_t field, const void* bytes, std::size_t size)
    {
        writeNumber (out, (field << 3) | 2);
        writeNumber (out, size);
        out.write (bytes, size);
    }

    // The next number from minus the reach to the reach. What std::minstd_rand gives is laid down by the C++ standard; what a
    // distribution makes of it isn't.
    double takeBetween (std::minstd_rand& random, double reach)
    {
        return ((double) random() / (double) std::minstd_rand::modulus * 2.0 - 1.0) * reach;
    }
} // namespace

juce::MemoryBlock makeModelFile (const std::vector<ModelTable>& tables)
{
    juce::MemoryOutputStream graph, file;

    for (const auto& each : tables)
    {
        juce::MemoryOutputStream table, values;

        for (const auto size : each.sizes)
            writeField (table, 1, (std::uint64_t) size);

        for (const auto value : each.values)
            values.writeFloat (value); // the lowest byte first, as ONNX has them

        writeField (table, 2, 1); // floats
        writeField (table, 8, each.name.data(), each.name.size());
        writeField (table, 9, values.getData(), values.getDataSize());
        writeField (graph, 5, table.getData(), table.getDataSize());
    }

    writeField (file, 7, graph.getData(), graph.getDataSize());
    return file.getMemoryBlock();
}

std::vector<ModelTable> makeStandInTables()
{
    struct Description
    {
        const char* name;
        std::vector<int> sizes;
        double reach; // its numbers are between minus this and this
    };

    // Named as in Basic Pitch's file, where some have the names of all the steps they came from (two of those shortened here).
    const std::vector<Description> descriptions {
        { "const_fold_opt__664", { 36, 1, 1, 256 }, 0.02 },
        { "const_fold_opt__655", { 36, 1, 1, 256 }, 0.02 },
        { "const_fold_opt__734", { 1, 1, 1, 256 }, 0.1 },
        { "model_1/cq_t2010v2_1/Sqrt;model_1/cq_t2010v2_1/Sqrt", { 309, 1, 1 }, 100.0 },
        { "model_1/batch_normalization/FusedBatchNormV3;model_1/batch_normalization/FusedBatchNormV3", { 1 }, 2.5 },
        { "model_1/batch_normalization/FusedBatchNormV3;model_1/batch_normalization/FusedBatchNormV31", { 1 }, 1.5 },
        { "const_fold_opt__727", { 8, 8, 3, 39 }, 0.06 },
        { "model_1/re_lu_1/Relu;model_1/conv2d_1/BiasAdd;model_1/conv2d_1/Conv2D", { 8 }, 1.0 },
        { "const_fold_opt__710", { 1, 8, 5, 5 }, 0.4 },
        { "model_1/contours-reduced/BiasAdd/ReadVariableOp;model_1/contours-reduced/BiasAdd/ReadVariableOp", { 1 }, 0.5 },
        { "const_fold_opt__738", { 32, 1, 7, 7 }, 0.5 },
        { "model_1/conv2d_2/BiasAdd/ReadVariableOp;model_1/conv2d_2/BiasAdd/ReadVariableOp", { 32 }, 1.0 },
        { "const_fold_opt__702", { 1, 32, 7, 3 }, 0.1 },
        { "model_1/conv2d_3/BiasAdd/ReadVariableOp;model_1/conv2d_3/BiasAdd/ReadVariableOp", { 1 }, 0.5 },
        { "const_fold_opt__707", { 32, 8, 5, 5 }, 0.2 },
        { "model_1/re_lu_3/Relu;model_1/conv2d_2/Conv2D;model_1/conv2d_4/Conv2D", { 32 }, 1.0 },
        { "const_fold_opt__680", { 1, 33, 3, 3 }, 0.15 },
        { "model_1/conv2d_5/BiasAdd/ReadVariableOp;model_1/conv2d_5/BiasAdd/ReadVariableOp", { 1 }, 0.5 },
    };

    std::minstd_rand random;
    std::vector<ModelTable> tables;

    for (const auto& each : descriptions)
    {
        auto count = 1;

        for (const auto size : each.sizes)
            count *= size;

        ModelTable table { .name = each.name, .sizes = each.sizes };

        for (int i = 0; i < count; ++i)
            table.values.push_back ((float) takeBetween (random, each.reach));

        tables.push_back (std::move (table));
    }

    return tables;
}

std::vector<float> makeSoundForModel()
{
    constexpr auto turnsPerSample = 440.0 / basicPitch::sampleRate;
    std::minstd_rand random;
    std::vector<float> sound;

    for (int i = 0; i < basicPitch::windowSamples; ++i)
    {
        const auto swell = 0.4 * i / basicPitch::windowSamples;
        const auto noise = takeBetween (random, 0.05);
        sound.push_back ((float) (swell * std::sin (juce::MathConstants<double>::twoPi * turnsPerSample * i) + noise));
    }

    return sound;
}

juce::File findRealModels()
{
    if (const auto folder = juce::SystemStats::getEnvironmentVariable ("PHAZITE_TEST_MODELS", {}); folder.isNotEmpty())
        return juce::File (folder);

    MESSAGE ("skipped: PHAZITE_TEST_MODELS names no folder with basic-pitch/nmp.onnx in it");
    return {};
}
} // namespace phazite::test
