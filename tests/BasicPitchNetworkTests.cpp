// SPDX-License-Identifier: AGPL-3.0-or-later
// Basic Pitch's network as Phazite works it out (src/services/BasicPitchNetwork.h): what it answers to a window of sound, where
// it refuses to run, and which files it is read from (damaged ones are FuzzTests.cpp's). The windows a longer sound is cut into
// and the notes made of the answers are BasicPitchNotesTests.cpp's, and all of it together AudioToMidiTests.cpp's.
//
// The answers expected here are ONNX's own, worked out once in Python by onnx 1.24.0's onnx.reference.ReferenceEvaluator, which
// does the steps a model's file lists: on Basic Pitch's file with the numbers of the stand-in (TestModels.h) in place of its own,
// and on the file as it is. That one isn't in the repository: its test needs PHAZITE_TEST_MODELS (TestModels.h).
#include "TestHelpers.h"
#include "TestModels.h"
#include "devices/core/AudioThreads.h"
#include "services/BasicPitchNetwork.h"
#include "services/ModelStore.h"

#include <cstddef>
#include <memory>
#include <numeric>
#include <thread>
#include <vector>

namespace
{
using phazite::NoteActivations;
using phazite::basicPitch::Network;
namespace basicPitch = phazite::basicPitch;

std::unique_ptr<const Network> readStandIn()
{
    return Network::read (phazite::test::makeModelFile (phazite::test::makeStandInTables()));
}

// What the network answers, on a thread that may wait for it.
NoteActivations listen (const Network& network, const std::vector<float>& sound)
{
    NoteActivations heard;
    auto result = juce::Result::ok();
    std::thread ([&] { result = network.run (sound, heard); }).join();
    INFO (result.getErrorMessage());
    REQUIRE (result.wasOk());
    REQUIRE (heard.frames == basicPitch::windowFrames);
    REQUIRE (heard.isWhole());
    return heard;
}

struct Expected
{
    int frame, column;
    double answer;
};

// Numbers here and there in one of the answers, and the mean of them all, held to a tenth of the tolerance.
void check (const std::vector<float>& answer, const std::vector<Expected>& places, double mean, double tolerance)
{
    const auto columns = answer.size() / (std::size_t) basicPitch::windowFrames;

    for (const auto& each : places)
    {
        INFO ("frame " << each.frame << ", column " << each.column);
        CHECK (answer[(std::size_t) each.frame * columns + (std::size_t) each.column] == doctest::Approx (each.answer).epsilon (tolerance));
    }

    const auto sum = std::accumulate (answer.begin(), answer.end(), 0.0);
    CHECK (sum / (double) answer.size() == doctest::Approx (mean).epsilon (tolerance / 10.0));
}
} // namespace

TEST_CASE ("Basic Pitch's network answers a sound, and silence, as ONNX's own evaluator does")
{
    const auto network = readStandIn();
    REQUIRE (network != nullptr);

    SUBCASE ("a sound")
    {
        const auto heard = listen (*network, phazite::test::makeSoundForModel());
        check (heard.contours,
               { { 0, 0, 0.60205 },
                 { 0, 263, 0.39843 },
                 { 1, 100, 0.52224 },
                 { 60, 31, 0.27834 },
                 { 86, 150, 0.28891 },
                 { 120, 260, 0.27292 },
                 { 171, 0, 0.12023 },
                 { 171, 263, 0.68052 } },
               0.288484, 0.0001);
        check (heard.notes,
               { { 0, 0, 0.53415 },
                 { 0, 87, 0.48186 },
                 { 1, 40, 0.48485 },
                 { 60, 10, 0.66850 },
                 { 86, 50, 0.66341 },
                 { 120, 85, 0.64964 },
                 { 171, 0, 0.60368 },
                 { 171, 87, 0.73788 } },
               0.658826, 0.0001);
        check (heard.onsets,
               { { 0, 0, 0.48321 },
                 { 0, 87, 0.58753 },
                 { 1, 40, 0.66379 },
                 { 60, 10, 0.53089 },
                 { 86, 50, 0.45975 },
                 { 120, 85, 0.43236 },
                 { 171, 0, 0.25479 },
                 { 171, 87, 0.58664 } },
               0.461503, 0.0001);
    }

    SUBCASE ("silence, where no pitch is louder than another")
    {
        const auto heard = listen (*network, std::vector<float> ((std::size_t) basicPitch::windowSamples));
        check (heard.contours, { { 0, 0, 0.57061 }, { 86, 150, 0.31205 }, { 171, 263, 0.63475 } }, 0.298856, 0.0001);
        check (heard.notes, { { 0, 0, 0.52581 }, { 86, 50, 0.67147 }, { 171, 87, 0.72646 } }, 0.662441, 0.0001);
        check (heard.onsets, { { 0, 0, 0.46643 }, { 86, 50, 0.47217 }, { 171, 87, 0.58906 } }, 0.478938, 0.0001);
    }
}

TEST_CASE ("The real Basic Pitch answers a sound as ONNX's own evaluator has it answer")
{
    const auto models = phazite::test::findRealModels();

    if (models == juce::File())
        return;

    juce::MemoryBlock file;
    REQUIRE (models.getChildFile (phazite::basicPitchModel).getChildFile ("nmp.onnx").loadFileAsData (file));
    const auto network = Network::read (file);
    REQUIRE (network != nullptr);

    // Its numbers round off further than the stand-in's: two orders of adding the same up stand 0.0001 apart here.
    const auto heard = listen (*network, phazite::test::makeSoundForModel());
    check (heard.contours, { { 140, 145, 0.5029 }, { 139, 145, 0.4644 }, { 141, 145, 0.4490 }, { 122, 145, 0.4479 } }, 0.103081, 0.002);
    check (heard.notes, { { 121, 48, 0.5717 }, { 120, 48, 0.5675 }, { 122, 48, 0.5664 }, { 154, 48, 0.5425 } }, 0.104979, 0.002);
    check (heard.onsets, { { 169, 48, 0.3225 }, { 169, 50, 0.3207 }, { 168, 49, 0.3098 }, { 170, 50, 0.2954 } }, 0.102462, 0.002);
}

TEST_CASE ("Basic Pitch's network refuses to run on an audio thread and on the message thread")
{
    const auto network = readStandIn();
    REQUIRE (network != nullptr);
    const auto sound = phazite::test::makeSoundForModel();
    const phazite::test::ExpectedAssertion expected ("BasicPitchNetwork.cpp");
    NoteActivations heard;
    auto onAudio = juce::Result::ok();

    std::thread audio (
        [&]
        {
            const phazite::devices::ProAudioTask playing;
            onAudio = network->run (sound, heard);
        });
    audio.join();
    CHECK (onAudio.failed());
    CHECK (network->run (sound, heard).failed());
    CHECK (heard.frames == 0);
#if JUCE_DEBUG
    CHECK (expected.getCount() == 2);
#endif
}

TEST_CASE ("Basic Pitch's network is read only from a file with every one of its tables, each of its size")
{
    const auto isRead = [] (const juce::MemoryBlock& file) { return Network::read (file) != nullptr; };
    const auto tables = phazite::test::makeStandInTables();
    const auto whole = phazite::test::makeModelFile (tables);
    REQUIRE (isRead (whole));

    CHECK_FALSE (isRead ({}));
    CHECK_FALSE (isRead (juce::MemoryBlock ("not a model", 11)));
    CHECK_FALSE (isRead (juce::MemoryBlock (whole.getData(), whole.getSize() / 2)));
    CHECK_FALSE (isRead (juce::MemoryBlock (whole.getData(), whole.getSize() - 1)));

    for (std::size_t i = 0; i < tables.size(); ++i)
    {
        INFO (tables[i].name);
        auto missing = tables, reshaped = tables, shorter = tables;
        missing.erase (missing.begin() + (std::ptrdiff_t) i);
        reshaped[i].sizes.push_back (1); // of as many numbers
        shorter[i].values.pop_back();

        for (const auto& changed : { missing, reshaped, shorter })
            CHECK_FALSE (isRead (phazite::test::makeModelFile (changed)));
    }
}
