// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WavePicture.h"

#include <cmath>

namespace phazite::ui
{
juce::Path makeWavePicture (int option, juce::Rectangle<float> box)
{
    constexpr int points = 24;
    juce::Path line;

    for (int i = 0; i <= points; ++i)
    {
        const auto place = (float) i / (float) points;
        const auto value = option == 0   ? std::sin (juce::MathConstants<float>::twoPi * place)
                           : option == 1 ? (place < 0.25f   ? 4.0f * place
                                            : place < 0.75f ? 2.0f - 4.0f * place
                                                            : 4.0f * place - 4.0f)
                           : option == 2 ? (i == points ? -1.0f : 1.0f - 2.0f * place)
                                         : (place < 0.5f ? 1.0f : -1.0f);
        const juce::Point<float> at { box.getX() + place * box.getWidth(), box.getCentreY() - value * box.getHeight() * 0.5f };

        if (i == 0)
            line.startNewSubPath (at);
        else
            line.lineTo (at);
    }

    return line;
}
} // namespace phazite::ui
