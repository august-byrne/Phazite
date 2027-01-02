// SPDX-License-Identifier: AGPL-3.0-or-later
// What a mix check measures of a sound as it streams past (player/mixer/MixCheckModel.h): the master's, or a track's.
// The song is cut into windows, and each window keeps a few numbers of its sound, never the sound itself: 0.3 MB for each
// minute of a track, most of it its lows' (MixMeasure::lows), where its sound takes 23. Offline only: it allocates as it is
// made, and once more as the first lows come.
#pragma once

#include "devices/dsp/BandPowers.h"
#include "devices/dynamics/TruePeak.h"
#include "engine/nodes/LoudnessMeter.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::engine
{
// The windows a mix is measured in, the same for every sound of a check, so that they compare window by window: each bar
// cut into equal ones of at most 100 ms, so that no window lies over a bar line and what is found is at a bar. 100 ms is
// EBU R128's own step, short enough to tell a kick from the bass note after it, and holds four cycles of 40 Hz, enough to
// measure a bass's power by.
struct MixWindows
{
    static constexpr double longest = 0.1; // seconds

    double sampleRate = 48000.0;
    std::vector<std::int64_t> starts {}; // each window's first sample, and the end of the last
    std::vector<int> firstOfBar {};      // each bar's first window, and the end of the last bar's
    std::vector<int> firstLow {};        // each window's first value of the low trace (MixMeasure::lows), and the end
    int lowStep = 48;                    // the samples of one value of the low trace, about a millisecond

    int getNumWindows() const noexcept { return firstLow.empty() ? 0 : (int) firstLow.size() - 1; }
    int getNumBars() const noexcept { return firstOfBar.empty() ? 0 : (int) firstOfBar.size() - 1; }
    std::int64_t getLength (int window) const noexcept { return starts[(std::size_t) window + 1] - starts[(std::size_t) window]; }
};

// The windows of a song whose bars start at these samples, the last one the song's end; a bar of no length has none.
MixWindows makeMixWindows (const std::vector<std::int64_t>& barStarts, double sampleRate);

// The mean power of two channels in a band, and of their product, from which come the band's power in mono and at the
// sides without measuring them apart. All three are 0 to 1 for a sound within full scale (a sine at full scale: 0.5).
struct StereoPower
{
    float left = 0.0f, right = 0.0f, product = 0.0f;

    float getPower() const noexcept { return (left + right) / 2.0f; }                 // of a channel, the mean of the two
    float getMono() const noexcept { return (left + right + 2.0f * product) / 4.0f; } // of (left + right) / 2
    float getSide() const noexcept { return (left + right - 2.0f * product) / 4.0f; } // of (left - right) / 2

    StereoPower& operator+= (const StereoPower& other) noexcept
    {
        left += other.left;
        right += other.right;
        product += other.product;
        return *this;
    }
};

// What was measured of a sound.
struct MixMeasure
{
    // The bands: below 60 Hz (a kick's and a sub's body), 60 to 120, then up in octaves, but for 2 to 5 kHz, where the ear
    // is most sensitive (ISO 226), which is one band. Split by crossovers of 24 dB an octave.
    static constexpr std::array<double, devices::dsp::BandPowers::numSplits> splits { 60.0, 120.0, 250.0, 500.0, 1000.0, 2000.0, 5000.0 };
    static constexpr int numBands = (int) devices::dsp::BandPowers::numBands;
    static constexpr int numLowBands = 2;    // the first ones, below 120 Hz
    static constexpr int harshBand = 6;      // 2 to 5 kHz
    static constexpr float silent = -100.0f; // LUFS, where there is nothing to measure
    static constexpr float noLows = 1.0e-6f; // a power (-60 dB) that the lows of a hat or a pad stay under

    struct Window
    {
        float peak = 0.0f, truePeak = 0.0f; // of either channel, as magnitudes; truePeak only where it was asked for
        float loudness = silent;            // the momentary loudness (400 ms) as the window ends, in LUFS
        std::array<StereoPower, (std::size_t) numBands> bands {};
    };

    std::vector<Window> windows {};

    // The mono sum below 120 Hz, a value each MixWindows::lowStep samples, where it was asked for; empty for a sound whose lows
    // stay under noLows in every window, as it is the largest part of what is measured and most tracks have none.
    std::vector<float> lows {};
    std::optional<float> integrated {}, loudnessRange {}; // in LUFS and LU, none where there was too little to say
};

// A sound measured before a channel it goes through (a bus, the master), made what is heard of it past that channel, from what
// was measured of everything that comes into the channel and of everything that leaves it: in each window and band its middle
// and its sides turned as those of everything were, and moved to a side as everything was. So whatever the channel does
// counts: a fader that moves, lows cut by an EQ, a compressor that a kick ducks, a bass made mono. Sides that the channel
// makes, as a reverb, a chorus or a pan does, are shared out among the sounds.
//
// Exact for a fader, and near for the rest: a fast compressor turns the start of a window otherwise than its end, a steep EQ two
// pitches in a band, a saturator two sounds, and a device that widens only what is wide counts as a chorus. Not what it does
// to the phase of a sound's lows, as by turning them upside down, which powers don't tell. And what a channel plays once
// nothing comes in, a reverb's tail, is no sound's.
void hearThrough (MixMeasure& sound, const MixMeasure& into, const MixMeasure& outOf, const MixWindows&);

// EBU Tech 3342's loudness range, in LU, of the short-term loudnesses (3 s) taken at least ten times a second: from their
// 10th percentile to their 95th, what is under -70 LUFS and what is over 20 LU under the rest left out. None for none.
std::optional<float> getLoudnessRange (const std::vector<float>& shortTerm);

class MixMeter
{
public:
    // What it measures beyond what every sound needs: the true peak (the master's alone, as only what goes out must keep
    // under a ceiling), and the low trace (the tracks', which are held against each other).
    struct Wants
    {
        bool truePeak = false, lows = false;
    };

    MixMeter (std::shared_ptr<const MixWindows>, Wants);

    // The next samples of the sound, from the song's start. What comes after the last window is dropped.
    void process (const float* const* channels, int numChannels, int numSamples);

    // What it measured, once the sound has ended; the meter is done with. Windows the sound didn't reach are silent.
    MixMeasure finish();

private:
    struct Sums
    {
        double left = 0.0, right = 0.0, product = 0.0;
    };

    const std::shared_ptr<const MixWindows> windows;
    const Wants wants;
    MixMeasure measure;
    LoudnessMeter loudness;
    std::vector<float> shortTerm;
    devices::dsp::BandPowers bands;
    std::array<devices::TruePeak, 2> truePeaks;
    std::array<Sums, (std::size_t) MixMeasure::numBands> sums {}; // of the window being measured
    std::int64_t position = 0;                                    // the samples it has had
    int window = 0;                                               // the one being measured
    int pointWindow = 0;                                          // the one the true peak's points lie in, which come pointAge samples late
    double lowSum = 0.0;                                          // of the low trace's value being made
    int lowCount = 0;                                             // and its samples so far
    std::vector<float> windowLows;                                // the window's values of it, so far

    void takeBands (const float* left, const float* right, int numSamples);
    void takePoints (float left, float right, std::int64_t sample) noexcept;
    void finishWindow();
    void finishLow();
    void finishWindowLows();
};
} // namespace phazite::engine
