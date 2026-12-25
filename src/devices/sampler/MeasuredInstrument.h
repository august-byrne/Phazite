// SPDX-License-Identifier: AGPL-3.0-or-later
// An instrument kept as measurements of a real one, which the sampler plays in its Instrument mode (SamplerInstrument.h): so
// Phazite has a guitar and a marimba without shipping a recording (docs/design/devices/sampler.md, "Phazite's own
// instruments"). A note that is struck or plucked is its partials, each at a pitch that stays and at a level that falls in a
// way of its own, and what is left beside them, the finger's or the mallet's noise. So of each note measured are kept its
// partials' pitches, where in its turn each starts (which a low note's partials, meeting once in each swing of the string,
// are heard by), their levels at a few times, close together as the note starts and far apart as it rings, and the levels
// of what is left in bands of frequency at a few times (tools/instruments, which measures recordings). Its notes are made
// of these again once, as it loads.
#pragma once

#include "SamplerInstrument.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace phazite::devices
{
struct MeasuredInstrument
{
    // Every level is in decibels, over the loudness the notes share: all of a note together, as it starts.
    struct Partial
    {
        double ratio = 1.0;        // its pitch, over the note's
        double phase = 0.0;        // where in its turn it starts, from 0 to 1 (0 at its height)
        std::vector<float> levels; // at each of the instrument's times
    };

    struct Note
    {
        int key = 60; // the key it was measured on
        std::vector<Partial> partials {};
        std::vector<std::vector<float>> noise {}; // for each band, its level at each of the noise's times
    };

    // The notes that a range of velocities plays, from low to high, each on the keys nearest its own.
    struct Layer
    {
        int lowVelocity = 1, highVelocity = 127;
        std::vector<Note> notes {};
    };

    std::vector<float> times {};      // when the partials' levels were measured: seconds from the note's start, rising from 0
    std::vector<float> noiseEdges {}; // the noise's bands: hertz, rising, one more than there are bands
    std::vector<float> noiseTimes {}; // when the noise's levels were measured, as times
    std::vector<Layer> layers {};
    float release = 0.1f; // how long a note rings on once its key comes up, in seconds
    float spread = 0.0f;  // how far to the left its lowest note sits and to the right its highest, from 0 to 1
};

// The bytes of samples makeInstrument() would make of it, worked out without making any, for a loader to judge first.
std::int64_t getBytesMade (const MeasuredInstrument&);

// The instrument the sampler plays: each note made of its numbers in one channel, at the lowest rate that holds all of it
// that is heard (16, 24 or 48 kHz), until it is 60 dB under its start or for 10 s, the same every time. Nullptr once stopped,
// which it asks between two notes. Not on the audio thread: the largest, a piano of 66 notes, takes some tenths of a second,
// and 50 MB.
std::shared_ptr<const SamplerInstrument> makeInstrument (const MeasuredInstrument&, const std::function<bool()>& stopped = {});
} // namespace phazite::devices
