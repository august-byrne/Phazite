// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's own instruments, kept as measurements of real ones (devices/sampler/MeasuredInstrument.h) in files beside the app
// (song/devices/MeasuredInstrumentFile.h): each file that comes with Phazite is read, and a damaged one refused; a note made
// of its numbers has the pitches, the levels and the noise they say, at a rate that holds them, and is the same every time;
// its regions play every key at every velocity, without a jump in loudness; and a song names one as a pack's, on every
// computer. How a note is held is tests/HeldNoteTests.cpp's, and that a sampler loads and plays an instrument
// tests/SamplerInstrumentModelTests.cpp's.
#include "TestHelpers.h"
#include "TestPacks.h"
#include "devices/sampler/MeasuredInstrument.h"
#include "devices/sampler/SampleAnalysis.h"
#include "engine/nodes/LoudnessMeter.h"
#include "song/devices/MeasuredInstrumentFile.h"
#include "song/devices/SamplerInstrumentModel.h"
#include "song/devices/internal/InstrumentPaths.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
namespace devices = phazite::devices;
using devices::MeasuredInstrument;

// One note at A4 with a partial of its own pitch, steady for a second and then falling, and no noise to hear.
MeasuredInstrument makePlain()
{
    MeasuredInstrument plain { .times = { 0.0f, 0.5f, 1.0f, 1.5f },
                               .noiseEdges = { 1000.0f, 2000.0f },
                               .noiseTimes = { 0.0f, 1.0f },
                               .release = 0.25f };
    plain.layers.push_back (
        { .notes = { { .key = 69, .partials = { { 1.0, 0.75, { 0.0f, 0.0f, 0.0f, -40.0f } } }, .noise = { { -200.0f, -200.0f } } } } });
    return plain;
}

// A note made, and the rate it was made at.
struct Made
{
    const juce::AudioBuffer<float>& audio;
    double rate;

    double getSeconds() const { return audio.getNumSamples() / rate; }
};

Made getNote (const devices::SamplerInstrument& instrument, size_t source)
{
    const auto* samples = dynamic_cast<const devices::SamplesInMemory*> (instrument.getSources()[source].get());
    REQUIRE (samples != nullptr);
    return { samples->getAudio(), samples->getSampleRate() };
}

// The level of a stretch, in decibels.
double getLevel (const Made& note, double from, double to)
{
    const auto start = (int) (from * note.rate), length = (int) ((to - from) * note.rate);
    return juce::Decibels::gainToDecibels ((double) note.audio.getRMSLevel (0, start, length), -200.0);
}

// A note's loudest 400 ms in its first second and a half, in LUFS.
double getLoudness (const Made& note)
{
    const auto length = (int) (0.1 * note.rate), numChannels = note.audio.getNumChannels();
    phazite::engine::LoudnessMeter meter;
    meter.prepare (note.rate, length);
    juce::AudioBuffer<float> start (numChannels, 15 * length);
    start.clear();

    for (int channel = 0; channel < numChannels; ++channel)
        start.copyFrom (channel, 0, note.audio, channel, 0, std::min (start.getNumSamples(), note.audio.getNumSamples()));

    auto loudest = -200.0;

    for (int from = 0; from < start.getNumSamples(); from += length)
    {
        const float* sides[] = { start.getReadPointer (0, from), start.getReadPointer (numChannels - 1, from) };
        meter.process (sides, 2, length);

        if (const auto momentary = meter.getReadings().momentary)
            loudest = std::max (loudest, (double) *momentary);
    }

    return loudest;
}

// How much of a note's power lies between two frequencies, from 0 to 1.
double getShare (const Made& note, double low, double high)
{
    constexpr int order = 16, size = 1 << order;
    std::vector<float> data ((size_t) size * 2, 0.0f);
    std::copy_n (note.audio.getReadPointer (0), std::min (size, note.audio.getNumSamples()), data.begin());
    juce::dsp::FFT (order).performFrequencyOnlyForwardTransform (data.data());
    auto within = 0.0, all = 0.0;

    for (int bin = 1; bin < size / 2; ++bin)
    {
        const auto power = (double) data[(size_t) bin] * data[(size_t) bin];
        const auto hertz = bin * note.rate / size;
        all += power;
        within += hertz >= low && hertz <= high ? power : 0.0;
    }

    return within / all;
}

juce::Array<juce::File> getOwnFiles()
{
    auto files = phazite::getOwnInstrumentsFolder().findChildFiles (juce::File::findFiles, false,
                                                                    juce::String ("*") + phazite::measuredInstrumentExtension);
    files.sort();
    return files;
}
} // namespace

TEST_CASE ("Each of Phazite's own instruments is read, and plays every key at every velocity with a note measured near it")
{
    const auto files = getOwnFiles();
    REQUIRE (! files.isEmpty());

    for (const auto& file : files)
    {
        CAPTURE (file.getFileName().toStdString());
        const auto measured = phazite::readMeasuredInstrument (file.loadFileAsString().toStdString());
        REQUIRE (measured.has_value());
        const auto instrument = devices::makeInstrument (*measured);
        REQUIRE (instrument != nullptr);
        std::int64_t samples = 0;

        for (const auto& source : instrument->getSources())
            samples += source->getLength() * source->getNumChannels();

        CHECK (samples * (std::int64_t) sizeof (float) < 64 << 20); // what one keeps in memory: at most 64 MB
        auto lowest = 127, highest = 0;

        for (const auto& region : instrument->getRegions())
        {
            lowest = std::min (lowest, region.rootKey);
            highest = std::max (highest, region.rootKey);
        }

        for (int key = 0; key < 128; ++key)
        {
            std::set<int> velocities;

            for (const auto index : instrument->getRegionsOn (key, devices::SamplerInstrument::Trigger::keyDown))
            {
                const auto& region = instrument->getRegions()[index];

                for (auto velocity = region.lowVelocity; velocity <= region.highVelocity; ++velocity)
                    CHECK (velocities.insert (velocity).second); // one note at a time

                if (key >= lowest && key <= highest)
                    CHECK (std::abs (region.rootKey - key) <= 6);
            }

            CHECK (velocities.size() == 127);
        }

        // Every note as loud as the others over its first 50 ms, within 6 dB (a held one over the first second it holds, as a
        // section's players beat against each other), and none peaking far past full scale, from which its preset's level brings it
        // down: a note measured from too early did by 36 dB.
        for (const auto& region : instrument->getRegions())
        {
            const auto isHeld = measured->held.has_value();
            const auto note = getNote (*instrument, (size_t) region.source);
            const auto from = isHeld ? (double) region.loopStart / note.rate : 0.0;
            CHECK (note.audio.getMagnitude (0, note.audio.getNumSamples()) < 3.0f);
            CHECK (std::abs (getLevel (note, from, std::min (from + (isHeld ? 1.0 : 0.05), note.getSeconds())) + 12.0) < 6.0);
        }
    }
}

TEST_CASE ("No key of Phazite's own instruments jumps in loudness from the key beside it, or where a harder key plays another layer")
{
    // The loudest 400 ms of each note as the loudness meter hears them, but for what velocity does to the level. An acoustic
    // guitar's E5 that was damped where it was plucked softly played 6.6 dB louder from velocity 69 to 70 (2027-01-02).
    for (const auto& file : getOwnFiles())
    {
        CAPTURE (file.getFileName().toStdString());
        const auto measured = phazite::readMeasuredInstrument (file.loadFileAsString().toStdString());
        REQUIRE (measured.has_value());
        const auto instrument = devices::makeInstrument (*measured);
        REQUIRE (instrument != nullptr);
        std::vector<double> loudness;

        for (const auto& region : instrument->getRegions())
            loudness.push_back (getLoudness (getNote (*instrument, (size_t) region.source)));

        const auto findRegion = [&] (int key, int velocity)
        {
            for (const auto index : instrument->getRegionsOn (key, devices::SamplerInstrument::Trigger::keyDown))
                if (instrument->getRegions()[index].lowVelocity <= velocity && velocity <= instrument->getRegions()[index].highVelocity)
                    return (size_t) index;

            FAIL ("no note");
            return (size_t) 0;
        };
        auto mostBetweenKeys = 0.0, mostBetweenLayers = 0.0;

        for (const auto& layer : measured->layers)
        {
            for (int key = layer.notes.front().key; key < layer.notes.back().key; ++key)
            {
                CAPTURE (key);
                CAPTURE (layer.highVelocity);
                const auto here = loudness[findRegion (key, layer.highVelocity)];
                const auto toNextKey = loudness[findRegion (key + 1, layer.highVelocity)] - here;
                const auto toNextLayer = layer.highVelocity < 127 ? loudness[findRegion (key, layer.highVelocity + 1)] - here : 0.0;
                mostBetweenKeys = std::max (mostBetweenKeys, std::abs (toNextKey));
                mostBetweenLayers = std::max (mostBetweenLayers, std::abs (toNextLayer));
                CHECK (std::abs (toNextKey) < 5.0);
                CHECK (std::abs (toNextLayer) < 5.0);
            }
        }

        MESSAGE (file.getFileName().toStdString()
                 << ": " << mostBetweenKeys << " dB between keys, " << mostBetweenLayers << " between layers");
    }
}

TEST_CASE ("None of Phazite's own notes strikes twice, and each sounds at its key's pitch")
{
    // Each was cut from a recording, some from a scale's: a cut that took the next note in with it struck again a second on, up
    // to 79 dB louder; and a note named after another's key played out of tune.
    for (const auto& file : getOwnFiles())
    {
        CAPTURE (file.getFileName().toStdString());
        const auto measured = phazite::readMeasuredInstrument (file.loadFileAsString().toStdString());
        REQUIRE (measured.has_value());
        const auto instrument = devices::makeInstrument (*measured);
        REQUIRE (instrument != nullptr);
        size_t source = 0;

        for (const auto& layer : measured->layers)
        {
            for (const auto& note : layer.notes)
            {
                CAPTURE (note.key);
                CAPTURE (layer.lowVelocity);
                const auto made = getNote (*instrument, source++);
                auto quietest = 0.0;

                // Past its first fifth of a second a note rises by its partials' beating alone, of which a piano's have most.
                for (auto at = 0.15; at + 0.05 < made.getSeconds(); at += 0.05)
                {
                    const auto level = std::max (getLevel (made, at, at + 0.05), -70.0);
                    quietest = std::min (quietest, level);
                    CHECK (level - quietest < 20.0);
                }

                // The loudest of its partials within most of an octave of its pitch, where it has one to speak of: a piano's lowest
                // strings have none.
                const auto levelOf = [&measured] (const MeasuredInstrument::Partial& partial)
                {
                    auto sum = 0.0;
                    auto count = 0;

                    for (size_t i = 0; i < measured->times.size(); ++i)
                    {
                        if (measured->times[i] >= 0.008f && measured->times[i] <= 0.12f)
                        {
                            sum += std::pow (10.0, partial.levels[i] / 10.0);
                            ++count;
                        }
                    }

                    return 10.0 * std::log10 (sum / std::max (1, count));
                };

                const MeasuredInstrument::Partial* loudest = nullptr;

                for (const auto& partial : note.partials)
                    if (partial.ratio > 0.55 && partial.ratio < 1.9 && (loudest == nullptr || levelOf (partial) > levelOf (*loudest)))
                        loudest = &partial;

                if (loudest != nullptr && levelOf (*loudest) > -30.0)
                    CHECK (std::abs (1200.0 * std::log2 (loudest->ratio)) < 35.0);
            }
        }
    }
}

TEST_CASE ("A measured instrument's file is refused where a name is missing, a number is out of range or a line has the wrong length")
{
    const std::string good =
        R"({ "name": "One", "source": "", "release": 0.1, "spread": 0, "times": [0, 3, 6.5], "noiseBands": [60, 200, 900],
        "noiseTimes": [0, 5], "layers": [ { "velocities": [1, 127], "notes": [ { "key": 60, "level": 4, "partials": ["1.0000 0.5 ABz", "2.0010 0 CDE"],
        "noise": ["ZZ", "za"] }, { "key": 64, "level": -3.5, "partials": ["1.0000 1.00 AAA"], "noise": ["AB", "CD"] } ] } ] })";
    const auto read = phazite::readMeasuredInstrument (good);
    REQUIRE (read.has_value());
    CHECK (read->times == std::vector { 0.0f, 0.003f, 0.0065f });
    CHECK (read->noiseEdges == std::vector { 60.0f, 200.0f, 900.0f });
    REQUIRE (read->layers.size() == 1);
    REQUIRE (read->layers[0].notes.size() == 2);
    const auto& note = read->layers[0].notes[0];
    CHECK (note.key == 60);
    CHECK (note.partials[1].ratio == doctest::Approx (2.001));
    CHECK (note.partials[0].phase == 0.5);
    CHECK (note.partials[0].levels == std::vector { 4.0f, 2.0f, -98.0f }); // A, B and z: 0, 2 and 102 dB under 4
    CHECK (note.noise[1] == std::vector { -98.0f, -48.0f });               // z and a: 102 and 52

    // What each part of the good one is changed to, one at a time.
    const std::vector<std::pair<std::string, std::string>> changes { { R"("release": 0.1)", R"("release": "0.1")" },
                                                                     { R"("release": 0.1)", R"("release": -1)" },
                                                                     { R"("spread": 0,)", "" },
                                                                     { "[0, 3, 6.5]", "[0, 3, 3]" },
                                                                     { "[0, 3, 6.5]", "[1, 3, 6.5]" },
                                                                     { "[0, 3, 6.5]", "[0]" },
                                                                     { "[0, 3, 6.5]", "[0, 3, 1e999]" },
                                                                     { "[60, 200, 900]", "[60, 200]" },
                                                                     { "[60, 200, 900]", "[200, 60, 900]" },
                                                                     { R"("velocities": [1, 127])", R"("velocities": [0, 127])" },
                                                                     { R"("velocities": [1, 127])", R"("velocities": [90, 80])" },
                                                                     { R"("key": 64)", R"("key": 60)" },
                                                                     { R"("key": 64)", R"("key": 64.5)" },
                                                                     { R"("key": 64)", R"("key": 128)" },
                                                                     { "ABz", "AB" },
                                                                     { "ABz", "AB0" },
                                                                     { "1.0000 0.5 ABz", "1.0000 ABz" },
                                                                     { "2.0010 0 CDE", "0 0 CDE" },
                                                                     { "2.0010 0 CDE", "nan 0 CDE" },
                                                                     { "2.0010 0 CDE", "2.0010 1.5 CDE" },
                                                                     { "2.0010 0 CDE", "2.0010 0 0 CDE" },
                                                                     { R"("ZZ", )", "" },
                                                                     { R"("ZZ")", R"("ZZZ")" },
                                                                     { R"("partials": ["1.0000 1.00 AAA"])", R"("partials": [])" },
                                                                     { R"("layers")", R"("layer")" },
                                                                     { " } ] } ] }", "" },
                                                                     { R"("source": "")", "\"source\": \"\xff\"" } };

    for (const auto& [from, to] : changes)
    {
        CAPTURE (from);
        CAPTURE (to);
        const auto at = good.find (from);
        REQUIRE (at != std::string::npos);
        auto changed = good;
        CHECK_FALSE (phazite::readMeasuredInstrument (changed.replace (at, from.size(), to)).has_value());
    }

    for (const auto* text : { "", "{}", "[]", "null", "12", "\"text\"" })
        CHECK_FALSE (phazite::readMeasuredInstrument (text).has_value());

    // More names than an instrument can have, which JUCE's reader would look through one after another at each.
    auto names = good;
    names.insert (1,
                  []
                  {
                      std::string many;

                      for (int i = 0; i < 5000; ++i)
                          many += "\"" + std::to_string (i) + "\": 0,";

                      return many;
                  }());
    CHECK_FALSE (phazite::readMeasuredInstrument (names).has_value());
}

TEST_CASE ("A note made of its measurements has their pitch and their levels, and ends 60 dB under its start")
{
    const auto instrument = devices::makeInstrument (makePlain());
    REQUIRE (instrument != nullptr);
    REQUIRE (instrument->getRegions().size() == 1);
    const auto& region = instrument->getRegions()[0];
    CHECK (region.rootKey == 69);
    CHECK (region.release == 0.25f);
    CHECK (region.pan == 0.0f);
    const auto note = getNote (*instrument, 0);
    CHECK (note.audio.getNumChannels() == 1);

    // A sine at 9 dB under its level of 0 dB, whose RMS is 3 dB less; 40 dB less over the half second after its first.
    CHECK (getLevel (note, 0.1, 0.9) == doctest::Approx (-12.0).epsilon (0.01));
    CHECK (getLevel (note, 1.24, 1.26) == doctest::Approx (-32.0).epsilon (0.02));
    const auto pitch = devices::detectPitch (note.audio, note.rate);
    REQUIRE (pitch.has_value());
    CHECK (*pitch == doctest::Approx (69.0).epsilon (0.0005));

    // On down at the slope of the last levels, 40 dB in 1.5 s, to 60 dB under: 0.75 s more.
    CHECK (note.getSeconds() == doctest::Approx (2.25).epsilon (0.01));
    CHECK (note.audio.getSample (0, 0) == 0.0f);
    CHECK (std::abs (note.audio.getSample (0, note.audio.getNumSamples() - 1)) < 1.0e-4f);
}

TEST_CASE ("A measured note that rings on for longer than 10 s fades out over the last 3 of them")
{
    auto endless = makePlain();
    endless.times = { 0.0f, 5.0f, 10.0f, 15.0f };
    endless.layers[0].notes[0].partials[0].levels = { 0.0f, 0.0f, 0.0f, 0.0f };
    const auto instrument = devices::makeInstrument (endless);
    REQUIRE (instrument != nullptr);
    const auto note = getNote (*instrument, 0);
    CHECK (note.getSeconds() == doctest::Approx (10.0));
    CHECK (getLevel (note, 6.0, 6.9) == doctest::Approx (-12.0).epsilon (0.01));
    CHECK (getLevel (note, 8.45, 8.55) == doctest::Approx (-18.0).epsilon (0.01));
    CHECK (getLevel (note, 9.95, 10.0) < -42.0);
}

TEST_CASE ("A measured note's partials stand where their ratios put them, and its noise in its bands")
{
    auto bright = makePlain();
    auto& note = bright.layers[0].notes[0];
    note.partials.push_back ({ 2.756, 0.0, { -6.0f, -6.0f, -6.0f, -46.0f } });
    note.partials.push_back ({ 50.0, 0.0, { 0.0f, 0.0f, 0.0f, 0.0f } }); // 22 kHz, which no note holds
    const auto ringing = devices::makeInstrument (bright);
    REQUIRE (ringing != nullptr);
    CHECK (getShare (getNote (*ringing, 0), 435.0, 445.0) == doctest::Approx (0.8).epsilon (0.03));
    CHECK (getShare (getNote (*ringing, 0), 1207.0, 1218.0) == doctest::Approx (0.2).epsilon (0.03));

    // Noise alone, 10 dB under the notes' loudness: in its band, and at its level.
    auto noisy = makePlain();
    noisy.layers[0].notes[0].partials[0].levels = { -200.0f, -200.0f, -200.0f, -200.0f };
    noisy.layers[0].notes[0].noise[0] = { -10.0f, -10.0f };
    noisy.times = { 0.0f, 1.0f, 2.0f, 3.0f };
    const auto hiss = devices::makeInstrument (noisy);
    REQUIRE (hiss != nullptr);
    CHECK (getNote (*hiss, 0).getSeconds() == doctest::Approx (0.01)); // nothing of it rings
    noisy.layers[0].notes[0].partials[0].levels = { -59.0f, -59.0f, -59.0f, -59.0f };
    const auto longer = devices::makeInstrument (noisy);
    REQUIRE (longer != nullptr);
    CHECK (getLevel (getNote (*longer, 0), 0.1, 0.9) == doctest::Approx (-19.0).epsilon (0.03));
    CHECK (getShare (getNote (*longer, 0), 1000.0, 2000.0) > 0.75);
}

TEST_CASE ("A measured note is made at the lowest rate that holds all of it that is heard")
{
    // What makes a note need a rate: nothing past 6.4 kHz, a partial past it that is heard, and one that isn't, which is left
    // out; and the same of the noise.
    const auto rateWith = [] (double ratio, float level, float bandTop, float noise)
    {
        auto instrument = makePlain();
        auto& note = instrument.layers[0].notes[0];
        note.partials.push_back ({ ratio, 0.0, { level, level, level, level } });
        instrument.noiseEdges = { 1000.0f, bandTop };
        note.noise[0] = { noise, noise };
        const auto made = devices::makeInstrument (instrument);
        REQUIRE (made != nullptr);
        return getNote (*made, 0).rate;
    };

    CHECK (rateWith (2.0, 0.0f, 2000.0f, 0.0f) == 16000.0);
    CHECK (rateWith (18.0, -50.0f, 2000.0f, 0.0f) == 24000.0); // 7.9 kHz
    CHECK (rateWith (18.0, -60.0f, 2000.0f, 0.0f) == 16000.0);
    CHECK (rateWith (25.0, -50.0f, 2000.0f, 0.0f) == 48000.0); // 11 kHz
    CHECK (rateWith (2.0, 0.0f, 9000.0f, -50.0f) == 24000.0);
    CHECK (rateWith (2.0, 0.0f, 15000.0f, -50.0f) == 48000.0);
    CHECK (rateWith (2.0, 0.0f, 15000.0f, -60.0f) == 16000.0);
}

TEST_CASE ("A measured instrument is the same each time it is made, and none once it is stopped")
{
    for (const auto* name : { "Nylon Guitar", "String Section" }) // one that rings out and one that is held
    {
        CAPTURE (name);
        const auto file = phazite::getOwnInstrumentsFolder().getChildFile (juce::String (name) + phazite::measuredInstrumentExtension);
        const auto measured = phazite::readMeasuredInstrument (file.loadFileAsString().toStdString());
        REQUIRE (measured.has_value());
        const auto first = devices::makeInstrument (*measured), second = devices::makeInstrument (*measured);
        REQUIRE (first != nullptr);
        REQUIRE (second != nullptr);
        REQUIRE (first->getSources().size() == second->getSources().size());

        for (size_t source = 0; source < first->getSources().size(); ++source)
        {
            const auto &a = getNote (*first, source).audio, &b = getNote (*second, source).audio;
            REQUIRE (a.getNumSamples() == b.getNumSamples());
            REQUIRE (a.getNumChannels() == b.getNumChannels());

            for (int channel = 0; channel < a.getNumChannels(); ++channel)
                CHECK (std::memcmp (a.getReadPointer (channel), b.getReadPointer (channel), sizeof (float) * (size_t) a.getNumSamples())
                       == 0);
        }

        auto asked = 0;
        CHECK (devices::makeInstrument (*measured, [&asked] { return ++asked == 3; }) == nullptr);
        CHECK (asked == 3);
    }
}

TEST_CASE ("One of Phazite's own instruments is named by its pack, found beside whichever Phazite reads it, and offered by none")
{
    const auto folder = phazite::getOwnInstrumentsFolder();
    const auto file = folder.getChildFile ("Nylon Guitar.phaziteinstrument");
    REQUIRE (file.existsAsFile());
    const juce::String path ("pack:Phazite/Nylon Guitar.phaziteinstrument");
    phazite::test::TemporaryFolder temp;
    const auto project = temp.folder.getChildFile ("Project");
    CHECK (phazite::isInstrumentFile (file));
    CHECK (phazite::writeInstrumentPath (file, project) == path);
    CHECK (phazite::readInstrumentPath (path, project) == file);
    CHECK (phazite::isPackInstrumentPath (path));
    CHECK (phazite::isOwnInstrumentPath (path));
    CHECK (phazite::findInstrumentInPack (path) == file.getFileName());
    CHECK (phazite::findInstrumentPack (path).isEmpty()); // every Phazite has it

    // Never one in the packs' folder, whatever it holds, and never out of its own.
    const auto packs = temp.folder.getChildFile ("Packs");
    const phazite::test::PacksFolderForTests set (packs);
    CHECK (phazite::readInstrumentPath (path, project) == file);
    CHECK_FALSE (phazite::isOwnInstrumentPath (phazite::test::pianoInstrumentPath));

    // One in a pack of the user's called as Phazite's own are is named where it is, never as one of those.
    const auto theirs = packs.getChildFile ("Phazite/Nylon Guitar.phaziteinstrument");
    const auto named = phazite::writeInstrumentPath (theirs, project);
    CHECK_FALSE (phazite::isInPackForm (named));
    CHECK (phazite::readInstrumentPath (named, project) == theirs);

    for (const auto* refused : { "pack:Phazite/../Nylon Guitar.phaziteinstrument", "pack:Phazite/C:/Nylon Guitar.phaziteinstrument",
                                 "pack:Phazite/Nylon Guitar.wav", "pack:Phazite", "PACK:Phazite/Nylon Guitar.phaziteinstrument" })
    {
        CAPTURE (refused);
        CHECK (phazite::readInstrumentPath (refused, project) == juce::File());
    }
}
