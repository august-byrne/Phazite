// SPDX-License-Identifier: AGPL-3.0-or-later
// Real drums and percussion kept as measurements, no recordings (resources/drums, compiled into the program), of which the
// drum sampler's acoustic sounds are made (FactoryDrums.h), as the sampler's own instruments are
// (devices/sampler/MeasuredInstrument.h). A hit needs more than a string's note (docs/design/devices/drum-sampler.md,
// "Drums made of measurements"):
// - a skin's few ringing modes, whose pitch falls as it settles and which beat against each other: of each its level and
//   how far its phase has come, at a few times;
// - what is left, the stick, the snares and all of a cymbal: noise whose level moves in each of some bands, and whose
//   spectrum is the sound's own finely, a level every few hertz: a cymbal is hundreds of narrow lines, and noise that is
//   even within its bands hisses where it should shimmer;
// - how wide it is: the same, for what of it isn't in the middle.
// Each drum is measured at a few strengths, as a softer hit is duller, not only quieter.
//
// A file is JSON, which tools/instruments/hits.py writes:
//   "name", "source"        what it is, and what it was measured from
//   "times"                 when levels were measured: milliseconds from a hit's start, rising from 0
//   "bands", "sideBands"    the edges of the bands of its noise, in the middle and to the sides: hertz, rising
//   "spectrumStep"          how far apart the levels of a hit's spectrum are, in hertz
//   "drums"                 each: its "name", and its "hits", from soft to hard, each with:
//     "level"               the decibels that an "A" stands for in it, over its loudest 10 ms
//     "modes"               a line for each: its pitch in hertz, its level at each of "times", and how far its phase is ahead
//                           of a steady sine at each, in hundredths of a turn, commas between them
//     "noise", "side"       a line for each band: its level at each of "times"
//     "spectrum"            a line: its level at each step, "A" its highest, the noise in all bands sharing it
// A level is a letter, "A" the highest, each letter after it 2 dB less ("B", ... "Z", "a", ... "z"). A line may end before the
// times do: from there on it is silent.
#pragma once

#include "DrumSynthesis.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phazite::devices::drums
{
struct MeasuredHits
{
    // Every level is in decibels over the hit's loudest 10 ms, for each of the times up to where it is silent.
    struct Mode
    {
        double hertz = 100.0;
        std::vector<float> levels {}, turns {}; // turns: how far its phase is ahead of a steady sine's
    };

    struct Hit
    {
        std::vector<Mode> modes {};
        std::vector<std::vector<float>> noise {}, side {}; // for each band, its levels
        std::vector<float> spectrum {};                    // the noise's power at each step, from 0 Hz up
    };

    std::vector<float> times {};                                   // seconds
    std::vector<float> bands {}, sideBands {};                     // hertz: one more than there are bands
    double spectrumStep = 16.0;                                    // hertz
    std::map<std::string, std::vector<Hit>, std::less<>> drums {}; // by its name, each drum's hits, from soft to hard
};

// The drums a file's text holds, or none for one that isn't such a file.
std::optional<MeasuredHits> readMeasuredHits (std::string_view json);

// One of the files compiled into the program, by its name ("Acoustic"), read once.
const MeasuredHits& getMeasuredHits (std::string_view name);

// A hit as it sounds, in stereo, at the levels measured, whose 0 dB is an RMS of 1; the same every time for the same seed. At a
// pitch over its own it is the same drum tuned, or a larger or smaller one: it rings as long, or for so many seconds at most.
// It takes some milliseconds: never on the audio thread.
Sound makeHit (const MeasuredHits&, const MeasuredHits::Hit&, double sampleRate, std::uint32_t seed, double pitch = 1.0,
               double longest = 100.0);
} // namespace phazite::devices::drums
