// SPDX-License-Identifier: AGPL-3.0-or-later
// A capture's model played at the engine's rate. A capture knows only the rate it was trained at (48 kHz, nearly always), at
// which its network was taught: at another, what comes in is brought to that rate and what it makes is brought back, by
// r8brain-free-src, as an audio file at another rate is (engine/audio/Resampler.h). At the same rate the model plays as it
// is, sample for sample.
//
// The two resamplers cost time: they give nothing until they have heard enough, and then in lumps. What they made waits in
// a queue that starts with as many zeros as they are ever behind (getLatency()), so that a block always has its samples;
// r8brain takes its filters' own delay out, so that number is the whole delay: about 4.6 ms (some 200 samples) for a 48 kHz
// capture in an engine at 44.1 kHz, which the engine makes up for on the other tracks, as for any device's latency.
//
// Its filters keep 85 % of the lower rate's band (to 18.7 kHz at 44.1 kHz), 100 dB down past it: gentler than an audio
// file's, whose delay is several times as long. An amp makes next to nothing up there, and a cabinet lets none of it
// through, while everyone who plays through it hears the delay.
#pragma once

#include "Capture.h"

#include <memory>
#include <vector>

namespace phazite::devices::amp
{
class RateMatch
{
public:
    // Any thread but the audio thread's: it allocates.
    RateMatch (std::unique_ptr<Model>, double captureRate, double sampleRate);
    ~RateMatch();

    RateMatch (const RateMatch&) = delete;
    RateMatch& operator= (const RateMatch&) = delete;

    // Audio thread: up to maxModelFrames samples at the engine's rate, in to out, which are apart. Real-time safe.
    void process (const double* in, double* out, int numSamples) noexcept;

    // How many samples of the engine's it is behind; 0 at the same rate. Worked out the first time a pair of rates is asked
    // for, in some milliseconds, and kept. Any thread but the audio thread's: it locks and allocates.
    static int getLatency (double captureRate, double sampleRate);

private:
    struct Resamplers;

    const std::unique_ptr<Model> model;
    std::unique_ptr<Resamplers> resamplers; // none at the same rate
    std::vector<double> modelOut, waiting;  // what the model makes, a part at a time; what waits to be played, around a ring
    int readAt = 0, numWaiting = 0;

    void push (const double* samples, int count) noexcept;
};
} // namespace phazite::devices::amp
