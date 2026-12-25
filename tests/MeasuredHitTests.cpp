// SPDX-License-Identifier: AGPL-3.0-or-later
// Real drums and percussion kept as measurements (devices/drums/MeasuredHits.h), which the drum sampler's acoustic sounds are
// made of: each file compiled into the program is read, and each hit of it made as loud and as long as it was measured; a hit
// of numbers a test gives has their pitch, their phase, their levels and their noise, its spectrum finely; the same drum
// tuned rings as long; and a damaged file is refused.
#include "TestHelpers.h"
#include "devices/drums/MeasuredHits.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace
{
namespace drums = phazite::devices::drums;
using drums::MeasuredHits;

constexpr double rate = 48000.0;

// A mode of a second and a half at 440 Hz, steady for a second and then falling, with no noise.
MeasuredHits makePlain()
{
    MeasuredHits plain { .times = { 0.0f, 0.5f, 1.0f, 1.5f }, .bands = { 1000.0f, 2000.0f }, .sideBands = { 1000.0f, 2000.0f } };
    MeasuredHits::Hit hit { .modes = { { .hertz = 440.0, .levels = { 0.0f, 0.0f, 0.0f, -40.0f } } },
                            .noise = { {} },
                            .side = { {} },
                            .spectrum = std::vector<float> (1000, 1.0f) };
    plain.drums["Drum"] = { hit };
    return plain;
}

drums::Sound make (const MeasuredHits& hits, double pitch = 1.0)
{
    return drums::makeHit (hits, hits.drums.at ("Drum")[0], rate, 1, pitch);
}

// The level of a stretch, both sides together, in decibels.
double getLevel (const drums::Sound& sound, double from, double to)
{
    const auto start = (int) (from * rate), length = (int) ((to - from) * rate);
    const auto left = (double) sound.getRMSLevel (0, start, length), right = (double) sound.getRMSLevel (1, start, length);
    return 10.0 * std::log10 (0.5 * (left * left + right * right) + 1.0e-20);
}

// How much of a stretch's power lies between two frequencies, from 0 to 1.
double getShare (const drums::Sound& sound, double low, double high, double from = 0.0)
{
    constexpr int order = 15, size = 1 << order;
    const auto start = (int) (from * rate);
    std::vector<float> data ((size_t) size * 2, 0.0f);
    const auto count = std::min (size, sound.getNumSamples() - start);

    for (int i = 0; i < count; ++i) // under a window, so that a sine's power stays by it
        data[(size_t) i] =
            sound.getSample (0, start + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) count));

    juce::dsp::FFT (order).performFrequencyOnlyForwardTransform (data.data());
    auto within = 0.0, all = 0.0;

    for (int bin = 1; bin < size / 2; ++bin)
    {
        const auto power = (double) data[(size_t) bin] * data[(size_t) bin];
        const auto hertz = bin * rate / size;
        all += power;
        within += hertz >= low && hertz <= high ? power : 0.0;
    }

    return within / all;
}
} // namespace

TEST_CASE ("Each measured drum that comes with Phazite is made as loud as it was hit, only numbers, and dies away once")
{
    for (const std::string kit : { "Acoustic", "Percussion" })
    {
        CAPTURE (kit.c_str());
        const auto& hits = drums::getMeasuredHits (kit);
        CHECK (hits.drums.size() >= 12);

        for (const auto& [name, strengths] : hits.drums)
        {
            CAPTURE (name.c_str());
            REQUIRE (! strengths.empty());

            for (size_t strength = 0; strength < strengths.size(); ++strength)
            {
                CAPTURE (strength);
                const auto sound = drums::makeHit (hits, strengths[strength], rate, 7);
                const auto seconds = sound.getNumSamples() / rate;
                size_t last = 0; // of the times it was heard at

                for (const auto& mode : strengths[strength].modes)
                    last = std::max (last, mode.levels.size());

                for (const auto* rows : { &strengths[strength].noise, &strengths[strength].side })
                    for (const auto& row : *rows)
                        last = std::max (last, row.size());

                CHECK (seconds == doctest::Approx (hits.times[std::min (last, hits.times.size() - 1)]).epsilon (0.001));
                CHECK (seconds > 0.1);

                // About as loud as it was measured, whose loudest 10 ms were at 0 dB (what is all grains, a shaker, is less even than
                // its levels say); and from its first fifth of a second on it never gets much louder again, as one cut with the next
                // hit in it would.
                auto loudest = -200.0, quietest = 0.0;

                for (auto at = 0.0; at + 0.01 < seconds; at += 0.005)
                    loudest = std::max (loudest, getLevel (sound, at, at + 0.01));

                CHECK (loudest > -10.0);
                CHECK (loudest < 4.0);

                for (auto at = 0.2; at + 0.05 < seconds; at += 0.05)
                {
                    const auto level = std::max (getLevel (sound, at, at + 0.05), -60.0);
                    quietest = std::min (quietest, level);
                    CHECK (level - quietest < 20.0);
                }

                for (int i = 0; i < sound.getNumSamples(); i += 7)
                    REQUIRE (std::isfinite (sound.getSample (0, i)));

                CHECK (juce::exactlyEqual (sound.getSample (0, sound.getNumSamples() - 1), 0.0f));
            }
        }
    }
}

TEST_CASE ("A measured hit's mode sounds at its pitch and its levels, and as far ahead as its turns say; tuned, it rings as long")
{
    auto plain = makePlain();
    const auto sound = make (plain);
    CHECK (sound.getNumSamples() == doctest::Approx (1.5 * rate).epsilon (0.001));
    CHECK (getLevel (sound, 0.1, 0.9) == doctest::Approx (0.0).epsilon (0.1));
    CHECK (getLevel (sound, 1.24, 1.26) == doctest::Approx (-20.0).epsilon (0.02));
    CHECK (getShare (sound, 436.0, 444.0) > 0.98);
    CHECK (std::memcmp (sound.getReadPointer (0), sound.getReadPointer (1), sizeof (float) * (size_t) sound.getNumSamples())
           == 0); // in the middle

    // Five turns ahead by the end of each half second is 10 Hz more.
    plain.drums["Drum"][0].modes[0].turns = { 0.0f, 5.0f, 10.0f, 15.0f };
    CHECK (getShare (make (plain), 446.0, 454.0) > 0.98);

    // An octave up, the modes and how far they get ahead are at twice the pitch, and the hit is as long.
    const auto tuned = make (plain, 2.0);
    CHECK (tuned.getNumSamples() == sound.getNumSamples());
    CHECK (getShare (tuned, 895.0, 905.0) > 0.98);
    CHECK (getLevel (tuned, 1.24, 1.26) == doctest::Approx (-20.0).epsilon (0.02));
}

TEST_CASE ("A measured hit's noise keeps to its bands and their levels, has the spectrum given within them, and is the same each time")
{
    auto noisy = makePlain();
    auto& hit = noisy.drums["Drum"][0];
    hit.modes.clear();
    hit.noise = { { -10.0f, -10.0f, -30.0f } };
    const auto even = make (noisy);
    CHECK (getLevel (even, 0.05, 0.45) == doctest::Approx (-10.0).epsilon (0.06));
    CHECK (getLevel (even, 0.7, 0.8) == doctest::Approx (-20.0).epsilon (0.08));
    CHECK (getShare (even, 1000.0, 2000.0) > 0.75);
    CHECK (getShare (even, 1480.0, 1530.0) < 0.12);

    // The same noise over a line at 1.5 kHz, 40 dB over what is round it: at the same level, and most of it there.
    std::fill (hit.spectrum.begin(), hit.spectrum.end(), 1.0e-4f);
    hit.spectrum[1504 / 16] = 1.0f;
    const auto line = make (noisy);
    CHECK (getLevel (line, 0.05, 0.45) == doctest::Approx (-10.0).epsilon (0.15));
    CHECK (getShare (line, 1480.0, 1530.0) > 0.9);

    // To the sides alone, it is as loud on each, and nothing in the middle.
    std::swap (hit.noise, hit.side);
    const auto wide = make (noisy);
    CHECK (getLevel (wide, 0.05, 0.45) == doctest::Approx (-10.0).epsilon (0.15));

    for (int i = 0; i < wide.getNumSamples(); i += 97)
        CHECK (juce::exactlyEqual (wide.getSample (0, i), -wide.getSample (1, i)));

    const auto again = make (noisy);
    CHECK (std::memcmp (wide.getReadPointer (0), again.getReadPointer (0), sizeof (float) * (size_t) wide.getNumSamples()) == 0);
}

TEST_CASE ("A measured hit's bands add up: all of them at once are as loud, and as even, as the noise they were measured from")
{
    // A quarter of an octave each, as a drum's are, at levels that make flat noise of them: 3 dB more for twice the width.
    auto flat = makePlain();
    auto& hit = flat.drums["Drum"][0];
    hit.modes.clear();
    hit.noise.clear();
    flat.bands = { 500.0f };

    while (flat.bands.back() < 8000.0f)
    {
        flat.bands.push_back (flat.bands.back() * 1.189207f);
        const auto level = 10.0f * std::log10 (flat.bands.back() - flat.bands[flat.bands.size() - 2]) - 40.0f;
        hit.noise.push_back ({ level, level, level, level });
    }

    const auto sound = make (flat);
    CHECK (getLevel (sound, 0.1, 1.3) == doctest::Approx (10.0 * std::log10 (7500.0) - 40.0).epsilon (0.15)); // -1.2 dB
    CHECK (getShare (sound, 1000.0, 1100.0) == doctest::Approx (100.0 / 7500.0).epsilon (0.25));
    CHECK (getShare (sound, 1170.0, 1210.0) == doctest::Approx (40.0 / 7500.0).epsilon (0.35)); // where two meet
    CHECK (getShare (sound, 2350.0, 2410.0) == doctest::Approx (60.0 / 7500.0).epsilon (0.35));
}

TEST_CASE ("A file of measured drums is read as it is written, and refused where it isn't one")
{
    const std::string good = R"({ "name": "One", "source": "", "times": [0, 10, 25], "bands": [100, 200, 400], "sideBands": [100, 400],
        "spectrumStep": 16, "drums": [ { "name": "Drum", "hits": [ { "level": 4, "modes": ["82.5 ABz 25,30,30"], "noise": ["AB", ""], "side": ["C"],
        "spectrum": "ABA" } ] } ] })";
    const auto read = drums::readMeasuredHits (good);
    REQUIRE (read.has_value());
    REQUIRE (read->times.size() == 3);
    CHECK (read->times[2] == doctest::Approx (0.025));
    REQUIRE (read->drums.count ("Drum") == 1);
    const auto& hit = read->drums.at ("Drum")[0];
    REQUIRE (hit.modes.size() == 1);
    CHECK (hit.modes[0].hertz == 82.5);
    CHECK (hit.modes[0].levels == std::vector { 4.0f, 2.0f, -98.0f }); // A, B and z: 0, 2 and 102 dB under 4
    REQUIRE (hit.modes[0].turns.size() == 3);
    CHECK (hit.modes[0].turns[0] == doctest::Approx (0.25));
    CHECK (hit.modes[0].turns[2] == doctest::Approx (0.3));
    CHECK (hit.noise[0] == std::vector { 4.0f, 2.0f });
    CHECK (hit.noise[1].empty());
    CHECK (hit.spectrum[0] == doctest::Approx (1.0));
    CHECK (hit.spectrum[1] == doctest::Approx (0.631).epsilon (0.01)); // 2 dB less

    const std::vector<std::pair<std::string, std::string>> changes {
        { "[0, 10, 25]", "[0, 10, 10]" },
        { "[100, 200, 400]", "[100, 200]" },
        { "\"spectrumStep\": 16", "\"spectrumStep\": 0" },
        { "82.5 ABz", "ABz" },
        { "\"AB\"", "\"ABCD\"" },
        { "\"ABA\"", "\"\"" },
        { "\"drums\"", "\"drum\"" },
    };

    for (const auto& [from, to] : changes)
    {
        CAPTURE (from);
        CAPTURE (to);
        auto changed = good;
        const auto at = changed.find (from);
        REQUIRE (at != std::string::npos);
        CHECK_FALSE (drums::readMeasuredHits (changed.replace (at, from.size(), to)).has_value());
    }

    CHECK_FALSE (drums::readMeasuredHits ("").has_value());
    CHECK_FALSE (drums::readMeasuredHits ("[]").has_value());
}
