// SPDX-License-Identifier: AGPL-3.0-or-later
// The pictures of the waves a choice of waves picks from, which its buttons show in place of their names (ChoiceButtons::Picture)
// and a list beside them (PictureList): one painter, and for each set of waves its order, its parameter's. Each is drawn from
// what its device plays (its shape function in src/devices/), so that its picture is its sound: a saw up rises, a square jumps
// where it does, a staircase has its count of steps. What a random wave plays has no one picture: its random levels are drawn as
// a fixed pattern, the same every time.
#pragma once

#include "ui/theme/LookAndFeel.h"

#include <juce_graphics/juce_graphics.h>

namespace phazite::ui
{
enum class WaveSet
{
    oscillator, // a sine, a triangle, a saw falling from the top and a square: the Synth's sub and the FM synth's operators
    lfo,        // the synths' LFOs (devices::dsp::LfoShape): sine, triangle, saw up, saw down, square, random (held a cycle each)
    sweep,      // Motion's sweep (devices::dsp::SyncedLfo::Shape): sine, triangle
    modulator   // a modulator's LFO (devices::LfoWave): sine, triangle, saw up and down, square, four and eight steps up and down,
                // random (held a cycle each) and noise (gliding from one random level to the next over each cycle)
};

// A wave of a set across the box, as a line, by its place in the set's order: one cycle of a periodic wave, from the left
// edge, its top the box's; the random waves over several cycles.
juce::Path makeWavePicture (WaveSet, int option, juce::Rectangle<float> box);

// The same as a choice's pictures (ChoiceButtons::Picture, PictureList).
OptionPicture getWavePictures (WaveSet);
} // namespace phazite::ui
