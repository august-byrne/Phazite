// SPDX-License-Identifier: AGPL-3.0-or-later
// Stereo's editor (devices/stereo/Stereo.h), as iZotope's Imager shows a stereo image: a half disc of what it plays, each
// moment a dot, mono standing straight up and the two sides out of step lying flat, over the faint dots of what comes in,
// with the L and R lines that are safe to stay within, and a fan opened as wide as its width (a line straight up with Mono
// on), each half as long as the Balance leaves of its side, the L and R changing places with Swap Sides; under it, Phase: how
// alike the two sides are, from -1 to +1, red below 0, where the mono sum loses sound, with a mark for what comes in. Its
// switches in its header, each a button with its name, in one row: the two flips, Swap, Mono and the DC filter. Then its knobs,
// in the order the sound goes through them: Width and Spread, large, over Bass (Bass Mono, at its title, and its frequency),
// and the Balance over Output.
#pragma once

#include "DeviceEditorBase.h"

namespace phazite::ui
{
class StereoEditor : public DeviceEditorBase
{
public:
    explicit StereoEditor (const DeviceHandle&);
    ~StereoEditor() override;

    juce::Component& getImage() const noexcept;

    // What the image shows now: how alike the sides are going out and coming in (Stereo::noReading for none), and how many
    // of its dots are lit.
    float getShownCorrelation() const;
    float getShownInputCorrelation() const;
    int getNumDots() const;

    // Where the dots of what goes out lie across the disc on average, from -1 (along the L line) to 1 (along the R line).
    float getDotsAcross() const;

    // Where the half disc's centre is in the image, at its bottom: the fan opens from there, as wide as the pointer's angle
    // from straight up when it is dragged.
    juce::Point<float> getDiscCentre() const;

    // Where the bar of how alike the sides are lies in the image, beside its name, Phase.
    juce::Rectangle<int> getBarArea() const;

    // Whether the image says the width in its corner: only while the Width's knob doesn't show beside it.
    bool doesImageSayItsWidth() const;

    // The fan as drawn: how far each half opens from straight up (radians, 0 a line: Mono on), how long each half is as a
    // share of the disc's radius (what the Balance leaves of that side, devices::Stereo::getBalanceGain()), and whether the L
    // and R have changed places (Swap Sides).
    struct Fan
    {
        float opening = 0.0f, leftLength = 1.0f, rightLength = 1.0f;
        bool swapped = false;
    };

    Fan getShownFan() const;

private:
    class Image;
    Image* image = nullptr;
};
} // namespace phazite::ui
