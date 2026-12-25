// SPDX-License-Identifier: AGPL-3.0-or-later
// The sounds the sound tool synthesizes (SoundKit.cpp) from a recipe's numbers: the drum sampler's own drums, by their
// names, and drum machines' voices, each number under the name its shape has in devices/drums/DrumSynthesis.h; and what
// moves a song from one part to the next: sweeps of noise, rising chords, drops and thuds.
#pragma once

#include "Sounds.h"

namespace phazite::soundkit
{
// Stops at a name a recipe's object may not have, so that a misspelt one can't go unnoticed.
void checkNames (const juce::var& object, std::initializer_list<const char*> names);

// A number the recipe must give, and one it may; one that is no less than so much; and a whole number from 1 up.
double getNumber (const juce::var& recipe, const char* name);
double getNumber (const juce::var& recipe, const char* name, double otherwise);
double getAtLeast (const juce::var& recipe, const char* name, double least, double otherwise);
int getCount (const juce::var& recipe, const char* name);

// A tempo a song can have, in beats a minute.
double getBpm (const juce::var& recipe);
double getBpm (const juce::var& recipe, double otherwise);

double barsToSeconds (double bars, double bpm);

// Makes a sound from a recipe's "synth": its "type", and the numbers that type takes.
Buffer synthesize (const juce::var& synth);

// One of the drum sampler's factory sounds, by its ID ("909 Kick"), at its hardest.
Buffer makeFactoryDrum (const juce::String& id);
} // namespace phazite::soundkit
