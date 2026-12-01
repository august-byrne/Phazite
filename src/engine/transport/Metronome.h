// SPDX-License-Identifier: AGPL-3.0-or-later
// The metronome as the engine plays it: its two clicks (Click.h); those to come, each at the engine's clock it starts on,
// as late as the song's sound comes out (its delay compensation), found on the time signature's beats while the song
// plays and on a count-in's; and the one playing, where it is. A click starts where the one before was, which it cuts. The
// audio thread's, but for prepare(); real-time safe.
#pragma once

#include "engine/core/TempoMap.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <cstdint>

namespace phazite::engine
{
// A count-in, while it lasts: its length and what is left of it in samples; the song's beat it starts on, a bar before the
// playhead, the first beat of the bar the playhead is in, and the time signature's bar and its beat there, in beats
// (quarter notes); and the samples of a beat there.
struct CountIn
{
    std::int64_t length = 0, left = 0;
    double firstBeat = 0.0, barStart = 0.0, barLength = 4.0, beatLength = 1.0;
    double samplesPerBeat = 1.0;
};

class Metronome
{
public:
    // Message thread, while no block plays: its clicks at the engine's rate, none to come and none playing.
    void prepare (double sampleRate);

    // The clicks to come forgotten (they were for where the song was: a stop, a jump, a count-in that starts); the one
    // playing rings on.
    void forget() noexcept { numClickStarts = 0; }

    // The clicks that start in a stretch of a part (from so far into it), the song playing from a sample on: each of the
    // time signature's beats at the first sample at or after it, a bar's first the accented one. The part starts at the
    // engine's clock, and the clicks come out as many samples later as the song's sound does.
    void findClicks (const TempoMap&, std::int64_t songSample, int offset, int numSamples, std::int64_t partClock, int latency) noexcept;

    // The clicks of a count-in in the start of a part, so many samples of it.
    void findCountInClicks (const CountIn&, int numSamples, std::int64_t partClock, int latency) noexcept;

    // The clicks that start in a part (at the engine's clock), or ring on into it, added to every output.
    void play (float* const* outputs, int numOutputs, std::int64_t partClock, int numSamples) noexcept;

private:
    struct ClickStart
    {
        std::int64_t clock = 0;
        bool accent = false;
    };

    juce::AudioBuffer<float> click, accentClick;
    std::array<ClickStart, 64> clickStarts {}; // in the order they come, a ring of them
    int firstClickStart = 0, numClickStarts = 0;
    const juce::AudioBuffer<float>* clicking = nullptr;
    int clickPosition = 0;

    void addClickStart (std::int64_t partClock, int start, int latency, bool accent) noexcept; // at a sample of the part
    void continueClick (float* const* outputs, int numOutputs, int from, int to) noexcept;
};
} // namespace phazite::engine
