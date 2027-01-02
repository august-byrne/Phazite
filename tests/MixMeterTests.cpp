// SPDX-License-Identifier: AGPL-3.0-or-later
// What a mix check measures of a sound as it streams past (src/engine/analysis/MixMeter.h): the windows a song is cut into,
// each one's peaks and bands, and the loudness range.
#include "TestHelpers.h"
#include "engine/analysis/MixMeter.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <juce_audio_basics/juce_audio_basics.h>
#include <memory>
#include <utility>
#include <vector>

using phazite::engine::MixMeasure;
using phazite::engine::MixMeter;
using phazite::engine::MixWindows;
using phazite::engine::StereoPower;

namespace
{
constexpr double rate = 48000.0;

// Two bars of a second each.
std::shared_ptr<const MixWindows> makeTwoBars()
{
    return std::make_shared<const MixWindows> (phazite::engine::makeMixWindows ({ 0, 48000, 96000 }, rate));
}

float sine (int sample, double frequency, float amplitude, double phase = 0.0)
{
    return amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * frequency * sample / rate + phase);
}

// Two seconds of a sound, given a sample at a time (left, right), measured in blocks of so many samples.
MixMeasure measure (const std::function<std::pair<float, float> (int)>& sound, int blockSize = 512)
{
    const auto windows = makeTwoBars();
    MixMeter meter (windows, { .truePeak = true, .lows = true });
    const auto length = (int) windows->starts.back();
    juce::AudioBuffer<float> audio (2, length);

    for (int i = 0; i < length; ++i)
    {
        const auto [left, right] = sound (i);
        audio.setSample (0, i, left);
        audio.setSample (1, i, right);
    }

    for (int start = 0; start < length; start += blockSize)
    {
        const float* const channels[] { audio.getReadPointer (0, start), audio.getReadPointer (1, start) };
        meter.process (channels, 2, std::min (blockSize, length - start));
    }

    return meter.finish();
}

// Which of a window's bands is the strongest.
int findStrongest (const MixMeasure::Window& window)
{
    const auto strongest = std::max_element (window.bands.begin(), window.bands.end(),
                                             [] (const StereoPower& a, const StereoPower& b) { return a.getPower() < b.getPower(); });
    return (int) std::distance (window.bands.begin(), strongest);
}
} // namespace

TEST_CASE ("A mix's windows cut each bar into equal ones of at most a tenth of a second, and none lies over a bar line")
{
    // A bar of 1 s, one of 0.25 s and one of no length.
    const auto windows = phazite::engine::makeMixWindows ({ 0, 48000, 60000, 60000 }, rate);
    REQUIRE (windows.getNumBars() == 3);
    REQUIRE (windows.getNumWindows() == 13);
    CHECK (windows.firstOfBar == std::vector<int> { 0, 10, 13, 13 });
    CHECK (windows.starts[10] == 48000);
    CHECK (windows.starts.back() == 60000);

    for (int window = 0; window < windows.getNumWindows(); ++window)
        CHECK (windows.getLength (window) == (window < 10 ? 4800 : 4000));

    CHECK (phazite::engine::makeMixWindows ({}, rate).getNumWindows() == 0);
}

TEST_CASE ("A mix meter puts a tone's power in its own band, in every window")
{
    const std::pair<double, int> tones[] { { 40.0, 0 },  { 85.0, 1 },   { 180.0, 2 },  { 350.0, 3 },
                                           { 700.0, 4 }, { 1400.0, 5 }, { 3000.0, 6 }, { 9000.0, 7 } };

    for (const auto& [frequency, band] : tones)
    {
        CAPTURE (frequency);
        const auto measured = measure (
            [tone = frequency] (int i)
            {
                const auto value = sine (i, tone, 0.5f);
                return std::pair { value, value };
            });

        // From the second window on, once the crossovers have settled.
        for (std::size_t window = 1; window < measured.windows.size(); ++window)
            CHECK (findStrongest (measured.windows[window]) == band);

        // Half its amplitude's square, less what lies in the bands beside it.
        CHECK (measured.windows[5].bands[(std::size_t) band].getPower() > 0.04f);
        CHECK (measured.windows[5].bands[(std::size_t) band].getPower() < 0.13f);
    }
}

TEST_CASE ("A mix meter tells what two sides lose in mono, and what they hold at the sides")
{
    const auto alike = measure (
        [] (int i)
        {
            const auto value = sine (i, 700.0, 0.5f);
            return std::pair { value, value };
        });
    const auto opposite = measure (
        [] (int i)
        {
            const auto value = sine (i, 700.0, 0.5f);
            return std::pair { value, -value };
        });

    const auto& same = alike.windows[5].bands[4];
    CHECK (same.getMono() == doctest::Approx (same.getPower()));
    CHECK (same.getSide() == doctest::Approx (0.0f));

    const auto& against = opposite.windows[5].bands[4];
    CHECK (against.getMono() == doctest::Approx (0.0f));
    CHECK (against.getSide() == doctest::Approx (against.getPower()));

    // The low trace is the mono sum below 120 Hz.
    const auto low = measure (
        [] (int i)
        {
            const auto value = sine (i, 50.0, 0.5f);
            return std::pair { value, value };
        });
    const auto lowAgainst = measure (
        [] (int i)
        {
            const auto value = sine (i, 50.0, 0.5f);
            return std::pair { value, -value };
        });
    REQUIRE (low.lows.size() == 2000); // one a millisecond
    CHECK (*std::max_element (low.lows.begin() + 200, low.lows.end()) > 0.4f);
    CHECK (*std::max_element (lowAgainst.lows.begin(), lowAgainst.lows.end()) == doctest::Approx (0.0f));
}

TEST_CASE ("A mix meter finds a peak in its own window, and one between the samples, whatever the blocks")
{
    // A single sample over full scale in the 11th window; and, in the 16th, a sine at a quarter of the rate whose samples
    // lie at 0.707 of its peaks.
    const auto sound = [] (int i)
    {
        const auto value = i == 50000                ? 1.5f
                           : i >= 72000 && i < 76800 ? sine (i, rate / 4.0, 1.2f, juce::MathConstants<double>::pi / 4.0)
                                                     : 0.0f;
        return std::pair { 0.0f, value };
    };

    const auto measured = measure (sound);
    CHECK (measured.windows[10].peak == doctest::Approx (1.5f));
    CHECK (measured.windows[10].truePeak >= 1.5f);
    CHECK (measured.windows[9].peak == doctest::Approx (0.0f));
    CHECK (measured.windows[15].peak == doctest::Approx (1.2f * 0.7071f).epsilon (0.001));
    CHECK (measured.windows[15].truePeak == doctest::Approx (1.2f).epsilon (0.12)); // the burst's edges ring a little over it

    // Blocks of an odd size measure the same, the bands but for what single precision rounds.
    const auto again = measure (sound, 37);
    REQUIRE (again.windows.size() == measured.windows.size());

    for (std::size_t window = 0; window < measured.windows.size(); ++window)
    {
        CHECK (juce::exactlyEqual (again.windows[window].peak, measured.windows[window].peak));
        CHECK (juce::exactlyEqual (again.windows[window].truePeak, measured.windows[window].truePeak));

        for (std::size_t band = 0; band < measured.windows[window].bands.size(); ++band)
            CHECK (again.windows[window].bands[band].right == doctest::Approx (measured.windows[window].bands[band].right));
    }
}

TEST_CASE ("A sound shorter than its windows leaves the rest silent, and what comes after them is dropped")
{
    const auto windows = makeTwoBars();
    juce::AudioBuffer<float> audio (1, 48000);

    for (int i = 0; i < audio.getNumSamples(); ++i)
        audio.setSample (0, i, sine (i, 440.0, 0.5f));

    MixMeter half (windows, {});
    half.process (audio.getArrayOfReadPointers(), 1, audio.getNumSamples());
    const auto measured = half.finish();
    REQUIRE (measured.windows.size() == 20);
    CHECK (measured.windows[9].peak > 0.49f);
    CHECK (juce::exactlyEqual (measured.windows[10].peak, 0.0f));
    CHECK (juce::exactlyEqual (measured.windows[10].loudness, MixMeasure::silent));
    CHECK (measured.lows.empty()); // not asked for

    MixMeter longer (windows, {});

    for (int i = 0; i < 3; ++i)
        longer.process (audio.getArrayOfReadPointers(), 1, audio.getNumSamples());

    CHECK (longer.finish().windows.size() == 20);
}

TEST_CASE ("A sound without lows keeps no trace of them, and one whose lows come later a silent one up to there")
{
    const auto toBoth = [] (float value) { return std::pair (value, value); };

    // Faded in, as what starts all at once has lows for a moment.
    const auto high = [&toBoth] (int sample) { return toBoth (sine (sample, 1000.0, 0.5f * std::min (1.0f, (float) sample / 4800.0f))); };
    CHECK (measure (high).lows.empty());

    const auto later = measure ([&toBoth] (int sample) { return toBoth (sample < 48000 ? 0.0f : sine (sample, 50.0, 0.5f)); });
    REQUIRE (later.lows.size() == 2000); // one a millisecond
    CHECK (std::all_of (later.lows.begin(), later.lows.begin() + 1000, [] (float value) { return std::abs (value) < 1.0e-6f; }));
    CHECK (*std::max_element (later.lows.begin() + 1200, later.lows.end()) == doctest::Approx (0.5f).epsilon (0.05));
}

TEST_CASE ("The loudness range runs from the 10th to the 95th percentile, without what the gates leave out")
{
    CHECK_FALSE (phazite::engine::getLoudnessRange ({}).has_value());
    CHECK_FALSE (phazite::engine::getLoudnessRange (std::vector<float> (50, -80.0f)).has_value()); // under -70 LUFS

    // Half quiet, half loud: EBU Tech 3342's first test signal, two tones 10 dB apart.
    std::vector<float> steps (100, -30.0f);
    std::fill (steps.begin() + 50, steps.end(), -20.0f);
    CHECK (phazite::engine::getLoudnessRange (steps).value_or (0.0f) == doctest::Approx (10.0f));

    // A long intro 40 LU down is under the gate: it says nothing of the range.
    std::vector<float> intro (100, -60.0f);
    std::fill (intro.begin() + 50, intro.end(), -20.0f);
    CHECK (phazite::engine::getLoudnessRange (intro).value_or (-1.0f) == doctest::Approx (0.0f));
}
