// SPDX-License-Identifier: AGPL-3.0-or-later
// What the notes of a measured instrument (MeasuredInstrument.h) are made with, whether they are struck or held
// (HeldNote.h): a level measured at a few times, and noise in bands of frequency. A note is made a block at a time, within
// which every level moves in a straight line.
#pragma once

#include "devices/dsp/Math.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace phazite::devices::measured
{
inline constexpr int blockSize = 32;     // samples: at most 2 ms
inline constexpr double shareHeld = 0.4; // of a rate: what reads a note (dsp::PolyphaseReader) passes so much of it whole
inline constexpr double rise = 0.0015;   // seconds in which a note begins to sound
inline constexpr float headroom = -9.0f; // decibels: a note's partials meet about so far over their loudness together
inline constexpr int noiseOrder = 16;    // the noise's loops: 2^16 samples, 1.4 s at 48 kHz

inline int toSamples (double seconds, double rate) noexcept
{
    return (int) std::lround (seconds * rate);
}

inline float toGain (double decibels) noexcept
{
    return dsp::decibelsToGain ((float) decibels);
}

// A level measured at a few times, asked at times that rise: a straight line in decibels from one to the next, and past the
// last on as it fell over the last three, or, held, at the last.
class Level
{
public:
    enum class After
    {
        falls,
        holds
    };

    Level (std::span<const float> times, std::span<const float> levels, After = After::falls);

    double at (double seconds) noexcept;

    // When it is under a level for good, in seconds. Of one that falls.
    double getEnd (double under) const noexcept;

private:
    std::span<const float> times, levels;
    double fall; // decibels a second, past the last
    size_t next = 1;
};

// Noise in bands, at one rate: for each band a loop of 2^noiseOrder samples at an RMS of 1, with its first block again after
// its end, so that a block read from anywhere in it is in one piece.
using Noise = std::vector<std::vector<float>>;

// Of the bands between these edges, those the rate holds.
Noise makeNoise (std::span<const float> edges, double rate);

// Adds one band's to a note, read from a place in its loop on.
void addNoise (std::span<float> note, double rate, const std::vector<float>& loop, size_t from, Level);

// A note's first samples risen from nothing.
void fadeIn (std::span<float> note, double rate) noexcept;
} // namespace phazite::devices::measured
