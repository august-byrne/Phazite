// SPDX-License-Identifier: AGPL-3.0-or-later
// The responses the Reverb's Impulse space plays (Reverb.h), made off the audio thread: a sound file's (a recording of a
// room, or any sound), or one of two shapes the reverb makes itself, the same every time on every system.
//
// - A sound file is taken in once for the engine's rate: read between its samples to that rate (dsp/SincReader.h), its
//   silence at the start trimmed (up to its first sample within 60 dB of its loudest), its first longestSeconds kept (a
//   longer one fades out over its last cutFadeSeconds), and its level made even: its sides' energy, the sum of their
//   squares, made the target's, by a gain of mostGain at the most, so that a loud and a quiet recording give about the same
//   wet level. Mono plays the same on both sides; stereo the left to the left and the right to the right.
// - Its Size reads it faster or slower, from twice as fast at 0 (a room half as large) to half as fast at 1 (one twice as
//   large), its energy kept; then the Decay is where it ends: it fades out over the last quarter of the time to there, and
//   a sound shorter than that plays whole.
// - Reverse: noise that swells by 60 dB over the Decay's time, from nothing to its peak, and stops, its last 2 ms faded:
//   the reverse reverb. Gate: noise at an even level for the Decay's time, then cut off over 5 ms: the gated reverb of the
//   1980s' drums. Each side's noise from a seed of its own, so the sides are uncorrelated, and its energy the target's.
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <functional>
#include <vector>

namespace phazite::devices::impulse
{
// The response's source: a sound file, or a shape the reverb makes. In the order of the Reverb's Source.
enum class Source
{
    sound,
    reverse,
    gate
};

inline constexpr double longestSeconds = 10.0; // the most of a response that plays
inline constexpr double cutFadeSeconds = 0.5;  // a sound cut at longestSeconds fades out over so long
inline constexpr double decayFadeShare = 0.25; // the Decay's fade, over this much of the time to it
inline constexpr double reverseFadeSeconds = 0.002, gateFadeSeconds = 0.005;
inline constexpr double trimDecibels = -60.0; // the silence trimmed at a sound's start: under its loudest by so much

// Each side's energy (the sum of its taps' squares) as a response's level is made even: what the Room gives white noise at
// its defaults (its response's energy, measured through the same cuts: tests/ReverbImpulseTests.cpp), so that an Impulse
// is about as loud as the Room at the same Mix.
inline constexpr double targetEnergy = 0.29;
inline constexpr double mostGain = 100.0; // 40 dB: a recording all but silent is not made as loud

// A sound file's samples as read, one or two channels, at its own rate.
struct Sound
{
    juce::AudioBuffer<float> audio;
    double sampleRate = 44100.0;
};

// A response's taps, one side (both alike) or two, at a rate.
struct Taps
{
    std::array<std::vector<float>, 2> sides;
    int numSides = 0;
    double sampleRate = 48000.0;

    int getLength() const noexcept { return numSides > 0 ? (int) sides[0].size() : 0; }
    double getSeconds() const noexcept { return sampleRate > 0.0 ? getLength() / sampleRate : 0.0; }
};

// How much faster a Size reads a sound: from 2 at 0 to 0.5 at 1, 1 at its middle (a larger Size, a larger space).
double getSizeSpeed (double size) noexcept;

// Asked after each part of the work that makes a response (a few thousand samples read or made): false gives it up at once,
// and what it was making is nothing. None: it goes on to the end.
using KeepGoing = std::function<bool()>;
inline constexpr int partSamples = 4096; // the samples of a part, between two asks

// A sound taken in at a rate, as above: read between its samples where its rate isn't the engine's, an octave at a time
// first (dsp::SincReader::halve()) while that would step over more than 8 of its samples, the most the reader's kernel
// takes away the aliasing of. Nothing for a sound with no samples, or one all silence, or given up. Allocates.
Taps takeIn (const Sound&, double sampleRate, const KeepGoing& = {});

// The response a sound taken in plays at a Decay (in seconds) and a Size (from 0 to 1). Nothing if given up. Allocates.
Taps shapeSound (const Taps& takenIn, double decaySeconds, double size, const KeepGoing& = {});

// Reverse or Gate (none for Source::sound), as long as the Decay (in seconds, up to longestSeconds), at a rate. Nothing if
// given up. Allocates.
Taps makeShape (Source, double decaySeconds, double sampleRate, const KeepGoing& = {});

// How long a sound taken in at any rate plays at a Size, in seconds, before a Decay ends it: from its first sample the trim
// keeps (soundSeconds counts from there), read at the Size's speed, up to longestSeconds. What the editor's picture draws to.
double getSoundEndSeconds (double soundSeconds, double size) noexcept;

// Each side's energy, the mean of the sides'.
double getEnergy (const Taps&) noexcept;

// The gain on a sound's taps at a time (seconds from its start) for the Decay's fade: 1 until the fade, then down to none
// at the Decay along a raised cosine. For the editor's picture too.
double getDecayFade (double seconds, double decaySeconds) noexcept;
} // namespace phazite::devices::impulse
