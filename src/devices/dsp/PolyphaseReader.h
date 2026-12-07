// SPDX-License-Identifier: AGPL-3.0-or-later
// A recording read between its samples by a Kaiser-windowed sinc worked out ahead at many places between two samples (a
// polyphase table), each read as the two places either side of it weigh: for voices that play recordings near their own pitch,
// as an instrument of many recordings does (each within a few semitones of the key it was recorded on). The taps are fixed, so
// a read costs a run of multiplications and no work for the kernel's shape.
//
// With 16 zero crossings either side and the window's beta at 8 (about 80 dB down past its band), 13 tables cut a semitone
// apart from the recording's Nyquist frequency down to half of it. A voice takes the widest whose band, with its fall, ends
// where nothing it passes folds back under 20 kHz at the engine's rate and the voice's step (choose()). Read faster than the
// narrowest allows (pitched up, or a recording at a higher rate than the engine's), it stretches the table over 2 or 4 times as
// many taps, which narrows its band and its fall as much (a sinc's shape at a wider spacing): so far, nothing folds back up to a
// step of about 6.6 at 44.1 kHz, 7 at 48 kHz and 9.5 at 96 kHz (two octaves up and more), each stretch costing that many
// times the work. Beyond, it reads through the narrowest table stretched 4 times, whose band is an eighth of the
// recording's Nyquist frequency: what lies within it reads as cleanly as ever, and what lies above it may fold back into the
// audible band, the more of it the faster it is read. tests/SamplerInstrumentTests.cpp
// measures what it adds beside a tone, at each engine's rate from recordings at each rate, under 80 dB at every step it
// plays. Real-time safe once the tables are made: the first reader makes them, off the audio thread.
#pragma once

namespace phazite::devices::dsp
{
class PolyphaseReader
{
public:
    static constexpr int zeroCrossings = 16;
    static constexpr int taps = 2 * zeroCrossings; // the samples one read weighs, unstretched
    static constexpr int phases = 256;             // places worked out between two samples
    static constexpr int numTables = 13;           // the band whole, then a semitone less each, to half of it
    static constexpr int mostStretch = 4;
    static constexpr int mostTaps = taps * mostStretch;

    // How a voice reads: through which table, stretched over how many times its taps (1, 2 or 4).
    struct Choice
    {
        int table = 0;
        int stretch = 1;
    };

    PolyphaseReader();

    // For a voice that reads its recording step samples apart (pitched up, or at a higher rate than the engine's) at an
    // engine's rate: the least stretch whose narrowest table folds nothing back under 20 kHz, and the widest table that
    // doesn't at that stretch. Past the most stretch's narrowest, that, which lets some fold back.
    static Choice choose (double step, double sampleRate) noexcept;

    // The samples one read weighs at a stretch, and how many of them come before the sample the place follows: a read at a
    // place weighs from floor (place) - getTapsBefore() on.
    static constexpr int getTaps (int stretch) noexcept { return taps * stretch; }
    static constexpr int getTapsBefore (int stretch) noexcept { return zeroCrossings * stretch - 1; }

    // Reads one or two channels at a place fraction (0 to 1) past the sample at getTapsBefore() of the getTaps() samples given
    // from first (and second, the other channel's), as chosen.
    void read (const float* first, const float* second, float fraction, Choice, float& left, float& right) const noexcept;
    float read (const float* samples, float fraction, Choice) const noexcept;

private:
    const float* kernels = nullptr; // numTables tables of phases + 1 rows of taps weights, made once
};
} // namespace phazite::devices::dsp
