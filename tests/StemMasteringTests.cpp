// SPDX-License-Identifier: AGPL-3.0-or-later
// The stems of a share link with the sound that the master gives the song (src/player/project/internal/StemMastering.h).
// Here the master is made up, so that what it makes of each stem alone is known: the stems must come out near to that, and
// must be the song together, whatever it does. How near they come on music, docs/design/sharing.md says.
#include "DspProbe.h"
#include "TestHelpers.h"
#include "engine/core/Workers.h"
#include "player/project/internal/StemMastering.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace probe = phazite::test::probe;
using phazite::StemMastering;
using probe::Sound;

namespace
{
constexpr double testRate = 48000.0;
constexpr int songLength = 4 * 48000; // what the songs here have, in samples

// Each sample of a sound, by its channel and its place.
Sound makeSound (const std::function<double (int channel, int at)>& make)
{
    Sound sound (2, songLength);

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < songLength; ++i)
            sound.setSample (channel, i, (float) make (channel, i));

    return sound;
}

double turn (double hertz, int at)
{
    return std::sin (juce::MathConstants<double>::twoPi * hertz * at / testRate);
}

// Three stems that share much of the sound: a bass and its overtones, chords with something else on either side, and drums,
// half a second apart.
std::vector<Sound> makeBand()
{
    const auto noise = probe::makeNoise (songLength, 7, 1.0f);
    const auto hit = [] (int at) { return std::exp (-(at % 24000) / 2000.0); };
    return { makeSound ([] (int, int at)
                        { return 0.25 * turn (55.0, at) + 0.12 * turn (110.0, at) + 0.06 * turn (165.0, at) + 0.03 * turn (220.0, at); }),
             makeSound (
                 [] (int channel, int at)
                 { return 0.08 * (turn (220.0, at) + turn (277.18, at) + turn (channel == 0 ? 329.63 : 440.0, at) + turn (1760.0, at)); }),
             makeSound ([&] (int channel, int at)
                        { return 0.25 * hit (at) * (noise.getSample (channel, at) + turn (60.0, at % 24000)); }) };
}

Sound addUp (const std::vector<Sound>& stems)
{
    Sound sum (2, songLength);
    sum.clear();

    for (const auto& stem : stems)
        for (int channel = 0; channel < 2; ++channel)
            sum.addFrom (channel, 0, stem, channel, 0, songLength);

    return sum;
}

// The stems as the song has them, in their places, worked out on so many threads.
std::vector<Sound> masterStems (const Sound& song, const std::vector<Sound>& stems, int numThreads = 2)
{
    constexpr int blockSize = StemMastering::blockSize, latency = StemMastering::latency;
    phazite::engine::Workers workers;
    workers.setNumThreads (numThreads, phazite::engine::Workers::Use::render);
    StemMastering mastering ((int) stems.size());
    Sound songBlock (2, blockSize);
    std::vector<Sound> blocks (stems.size(), songBlock), made (stems.size(), Sound (2, songLength));

    for (int at = 0; at < songLength + latency; at += blockSize)
    {
        // Silence after the end.
        const auto count = std::clamp (songLength - at, 0, blockSize);
        const auto take = [at, count] (const Sound& sound, Sound& block)
        {
            block.clear();

            for (int channel = 0; channel < 2 && count > 0; ++channel)
                block.copyFrom (channel, 0, sound, channel, at, count);
        };

        take (song, songBlock);

        for (size_t i = 0; i < stems.size(); ++i)
            take (stems[i], blocks[i]);

        mastering.process (songBlock, blocks, workers);

        const auto first = std::max (0, latency - at), end = std::min (blockSize, songLength + latency - at);

        for (size_t i = 0; i < stems.size(); ++i)
            for (int channel = 0; channel < 2; ++channel)
                made[i].copyFrom (channel, at + first - latency, blocks[i], channel, first, end - first);
    }

    return made;
}

// How loud what two sounds differ by is next to the second of them, in decibels.
double getDifference (const Sound& sound, const Sound& expected)
{
    auto difference = sound;
    auto apart = 0.0, whole = 0.0;

    for (int channel = 0; channel < 2; ++channel)
    {
        difference.addFrom (channel, 0, expected, channel, 0, songLength, -1.0f);
        apart += std::pow (probe::getRms (difference, channel), 2.0);
        whole += std::pow (probe::getRms (expected, channel), 2.0);
    }

    return probe::inDecibels (std::sqrt (apart / whole));
}

// A band and a master of which it is known what it makes of each stem alone, as it makes no more of them together.
std::vector<double> getDifferences (const std::function<Sound (const Sound&)>& playMaster)
{
    const auto band = makeBand();
    const auto made = masterStems (playMaster (addUp (band)), band);
    std::vector<double> differences;

    for (size_t i = 0; i < band.size(); ++i)
        differences.push_back (getDifference (made[i], playMaster (band[i])));

    return differences;
}
} // namespace

TEST_CASE ("Where the master changes nothing, each stem of a link is what reaches the master, sample by sample")
{
    for (const auto difference : getDifferences ([] (const Sound& sound) { return sound; }))
        CHECK (difference < -50.0);
}

TEST_CASE ("A stem of a link has what the master's equalizer and its compressor make of the song")
{
    // Bright and thin, through a filter that turns the phase as well.
    const auto equalize = [] (const Sound& sound)
    {
        auto filtered = sound;

        for (int channel = 0; channel < 2; ++channel)
        {
            juce::dsp::IIR::Filter<float> high (juce::dsp::IIR::Coefficients<float>::makeHighShelf (testRate, 2000.0f, 0.7f, 2.0f));
            juce::dsp::IIR::Filter<float> low (juce::dsp::IIR::Coefficients<float>::makeHighPass (testRate, 80.0f, 0.7f));

            for (int i = 0; i < songLength; ++i)
                filtered.setSample (channel, i, low.processSample (high.processSample (filtered.getSample (channel, i))));
        }

        return filtered;
    };

    for (const auto difference : getDifferences (equalize))
        CHECK (difference < -25.0);

    // Louder and quieter by 6 dB, and back, in each second.
    const auto press = [] (const Sound& sound)
    { return makeSound ([&sound] (int channel, int at) { return sound.getSample (channel, at) * (1.0 + 0.33 * turn (1.0, at)); }); };

    for (const auto difference : getDifferences (press))
        CHECK (difference < -25.0);
}

TEST_CASE ("The stems of a link are the song together, whatever the master does, and one that is silent stays so")
{
    auto band = makeBand();
    band.push_back (probe::makeSilence (songLength));
    const auto sum = addUp (band);

    // Pressed hard, with overtones that no stem has, upside down, and with a sound of its own.
    const auto hum = probe::makeNoise (songLength, 3, 0.001f);
    const auto song =
        makeSound ([&] (int channel, int at) { return hum.getSample (channel, at) - std::tanh (3.0 * sum.getSample (channel, at)); });
    const auto made = masterStems (song, band);
    CHECK (getDifference (addUp (made), song) < -100.0);
    CHECK (probe::getPeak (made[3]) < 1.0e-6);

    // No stem is louder than the song by much, nor silent.
    for (size_t i = 0; i < 3; ++i)
    {
        CHECK (probe::getRms (made[i], 0) < 1.1 * probe::getRms (song, 0));
        CHECK (probe::getRms (made[i], 0) > 0.05 * probe::getRms (song, 0));
    }
}

TEST_CASE ("What a reverb of the master's still plays after the stems is in the stem that it is of")
{
    // A low tone and a high one that end after a second, and a stem that plays nothing; and the master plays what reached it
    // two seconds before once more, at a third.
    constexpr int end = 48000, delay = 96000;
    const auto sounds = [] (int at) { return at < end ? std::min (1.0, std::min (at, end - at) / 480.0) : 0.0; };
    const std::vector<Sound> stems { makeSound ([&] (int, int at) { return 0.3 * sounds (at) * turn (200.0, at); }),
                                     makeSound ([&] (int, int at) { return 0.2 * sounds (at) * turn (3000.0, at); }),
                                     probe::makeSilence (songLength) };
    const auto sum = addUp (stems);
    const auto made =
        masterStems (makeSound ([&] (int channel, int at)
                                { return sum.getSample (channel, at) + (at < delay ? 0.0 : sum.getSample (channel, at - delay) / 3.0); }),
                     stems);
    const auto getLevel = [&] (size_t stem, double hertz)
    { return probe::getToneLevel (made[stem], 0, hertz, testRate, delay + 12000, 24000); };

    CHECK (getLevel (0, 200.0) == doctest::Approx (0.1).epsilon (0.02));
    CHECK (getLevel (0, 3000.0) < 0.001);
    CHECK (getLevel (1, 3000.0) == doctest::Approx (0.2 / 3.0).epsilon (0.02));
    CHECK (getLevel (1, 200.0) < 0.001);
    CHECK (probe::getPeak (made[2]) < 1.0e-5);
}

TEST_CASE ("Stems that cancel each other out at the master come out no louder than they are, nor much louder where that has its own sound")
{
    const auto noise = probe::makeNoise (songLength, 11, 0.5f);

    for (const auto own : { 0.0f, 0.05f })
    {
        for (const auto opposite : { -1.0f, -0.99f, -0.9f })
        {
            CAPTURE (own);
            CAPTURE (opposite);
            auto other = noise;
            other.applyGain (opposite);
            const auto song = addUp ({ noise, other, probe::makeNoise (songLength, 12, own) });
            const auto made = masterStems (song, { noise, other });
            const auto loudest = own > 0.0f ? 1.0 : 0.6;
            CHECK (probe::getPeak (made[0]) < loudest);
            CHECK (probe::getPeak (made[1]) < loudest);
            CHECK (probe::getLargestDifference (addUp (made), song) < 1.0e-5);
        }
    }
}

TEST_CASE ("A sound of the master's own is shared out among the stems, and changes little else of them")
{
    // Three noises as loud as one another: two stems, and what the master adds, of which each gets half. Were they compared for
    // less than a tenth of a second, more of it would pass for what the master makes of the two.
    const auto one = probe::makeNoise (songLength, 21, 0.2f), other = probe::makeNoise (songLength, 22, 0.2f),
               own = probe::makeNoise (songLength, 23, 0.2f);
    const auto made = masterStems (addUp ({ one, other, own }), { one, other });
    CHECK (getDifference (made[0], one) < -3.0); // 4.5 dB under it
    CHECK (getDifference (made[1], other) < -3.0);
}

TEST_CASE ("The stems of a link are the same on any number of threads")
{
    const auto band = makeBand();
    auto song = addUp (band);
    song.applyGain (0.7f);
    const auto alone = masterStems (song, band, 1);

    for (const auto numThreads : { 2, 5 })
    {
        const auto made = masterStems (song, band, numThreads);

        for (size_t i = 0; i < band.size(); ++i)
            CHECK (probe::getLargestDifference (made[i], alone[i]) == 0.0);
    }
}

TEST_CASE ("A sample that is no number, or louder than any, is gone from a link's stems a moment later")
{
    const auto band = makeBand();
    const auto song = addUp (band);
    const auto right = masterStems (song, band);

    // In a stem alone, and in the song: a plug-in of the master's that went wrong.
    for (const auto isInSong : { false, true })
    {
        CAPTURE (isInSong);
        auto wildSong = song;
        auto wildBand = band;
        auto& wild = isInSong ? wildSong : wildBand[1];
        const auto infinity = std::numeric_limits<float>::infinity();

        for (const auto& [at, sample] : { std::pair (30000, std::numeric_limits<float>::quiet_NaN()), std::pair (40000, infinity),
                                          std::pair (40001, infinity), std::pair (60000, -infinity), std::pair (70000, 1.0e30f) })
            wild.setSample (0, at, sample);

        const auto made = masterStems (wildSong, wildBand);

        for (size_t i = 0; i < band.size(); ++i)
        {
            CHECK (probe::isFinite (made[i]));
            CHECK (probe::getLargestDifference (made[i], right[i], 80000) < 1.0e-4);
        }
    }
}
