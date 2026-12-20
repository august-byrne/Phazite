// SPDX-License-Identifier: AGPL-3.0-or-later
// The plain waves' pictures that the synths' shape buttons show (ChoiceButtons::Picture): the Synth's sub and the FM synth's
// operators, whose waves come in the same four, in the same order.
#pragma once

#include <juce_graphics/juce_graphics.h>

namespace phazite::ui
{
// One cycle of a wave across the box, as a line: option 0 a sine, 1 a triangle, 2 a saw falling from the top, 3 a square.
juce::Path makeWavePicture (int option, juce::Rectangle<float> box);
} // namespace phazite::ui
