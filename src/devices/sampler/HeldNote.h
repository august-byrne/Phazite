// SPDX-License-Identifier: AGPL-3.0-or-later
// A note of a measured instrument that is bowed or blown (MeasuredInstrument::Held), made of its numbers: its start as it was
// measured, and a round of the sound it holds, which repeats without a seam for as long as its key is down.
//
// What a held note is heard by is what never stays still in it. Its harmonics are locked together, so each player reads one
// wave, whose shape goes from one measured time to the next; and the vibrato, the wandering of the pitch and of the level,
// and in a section every player's own pitch, are all periodic in the round, by whole turns.
#pragma once

#include "MeasuredInstrument.h"
#include "MeasuredNote.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstdint>

namespace phazite::devices::measured
{
struct HeldNote
{
    juce::AudioBuffer<float> audio {}; // two channels where a section sits across the sides, else one
    int loopStart = 0;                 // from here to its end it repeats
    float tune = 0.0f;                 // cents, which put it at its key's pitch: a round holds whole turns alone
};

// How many samples it takes at a rate, all its channels together.
std::int64_t countHeldSamples (const MeasuredInstrument&, double rate);

// The noise is the rate's (makeNoise()); the seed draws what its players do.
HeldNote makeHeldNote (const MeasuredInstrument&, const MeasuredInstrument::Note&, double rate, const Noise&, std::uint32_t seed);
} // namespace phazite::devices::measured
