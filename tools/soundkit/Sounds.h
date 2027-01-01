// SPDX-License-Identifier: AGPL-3.0-or-later
// A sound as the sound tool works on it (SoundKit.cpp): read from a recording at the pack's rate, tuned, mixed into another,
// cut to its shape, made to repeat, and written.
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <cmath>

namespace phazite::soundkit
{
inline constexpr double rate = 44100.0; // the pack's
using Buffer = juce::AudioBuffer<float>;

// Says what is wrong, and ends the program.
[[noreturn]] void fail (const juce::String& message);

inline int toSamples (double seconds)
{
    return (int) std::lround (seconds * rate);
}

// A recording at the pack's rate, its first two channels at most (one, where both are the same).
Buffer readSound (const juce::File&);

// A sound at another rate, through the engine's own resampler; and one tuned by so many semitones, as a tape played faster
// or slower is.
Buffer resample (const Buffer&, double fromRate, double toRate = rate);
Buffer tune (const Buffer&, double semitones);

// Silence, and a sound on two channels, whatever it had.
Buffer makeSilence (int length, int channels = 2);
Buffer inStereo (Buffer);

float getPeak (const Buffer&);
void normalize (Buffer&, float peakDecibels = -1.0f);

// Its loudest 50 ms, in decibels of its mean power: what a hit's strength is known by.
double getHitLevel (const Buffer&);

// The part from start on, silence after its end.
Buffer slice (const Buffer&, int start, int length);
void fadeIn (Buffer&, double seconds);
void fadeOut (Buffer&, double seconds);

// Adds a sound into another from a place on, longer than it if it has to be: at a gain, and between left (-1) and right (1),
// a sound in the middle as loud on both sides as it is.
void add (Buffer& into, const Buffer&, int at, double gain, double pan = 0.0);

// How a one-shot is shaped once it is made.
struct Shape
{
    double maxSeconds = 0.0;      // 0: as long as it rings, down to -60 dB
    double fadeOutSeconds = 0.01; // at its end
    double fadeInSeconds = 0.0;   // more than the fifth of a millisecond every sound has
    double startDecibels = -40.0; // under its peak: where it starts, close enough to be played in time
    bool reverse = false;
    bool keepLength = false; // as long as its layers are, untrimmed: an effect as long as its bars
};

// Trimmed from where it is first heard to where it fades under -60 dB, shortened, turned round, faded and normalized.
Buffer shape (Buffer, const Shape&);

// What a sound goes on with after its end, faded into its start over so many seconds, so that it can repeat without a seam:
// the sound is as long as given, and holds that much more. Where the two are alike, as two rounds of a loop are, the fade
// adds their levels; where they aren't, as in noise, their powers.
Buffer closeLoop (const Buffer&, int length, double crossfadeSeconds, bool alike);

// The seed of a sound's own chances (its dither, a loop's looseness), from its path in the pack: it comes out as the same
// bytes every time, whatever the recipes add, remove or reorder around it.
juce::int64 getSeed (const juce::String& path);

// FLAC, 16 bits with triangular dither, at the best compression.
void writeSound (const Buffer&, const juce::File&, juce::int64 seed);
} // namespace phazite::soundkit
