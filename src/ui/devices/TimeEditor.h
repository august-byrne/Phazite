// SPDX-License-Identifier: AGPL-3.0-or-later
// Time's editor (devices/time/Time.h): its three modes, Half Speed, Stutter and Tape Stop, as tabs along its top
// (DeviceEditorBase::setModes()), Engage beside them in its header, as wide as a large knob's cell, and each page an untitled
// picture of what the mode does to time, taking the width there is, and the mode's own controls only, untitled:
// - Half Speed: a loop from its start to its end across, and up, how far into its sound it has read: the sound as it comes
//   a faint diagonal, and the loop read at its Speed a line under it, Smooth's fade shaded at its start. A dot at the fade's
//   end, as high as the Speed: sideways for Smooth, up or down for the Speed. Then Loop, Speed and Smooth.
// - Stutter: one repeat across, the share of it the Gate sounds lit, with Smooth's fades at its ends; and over it the repeats
//   of a stretch as steps, up or down to the Pitch. A dot at the Gate's end, as high as the Pitch: sideways for the Gate, up
//   or down for the Pitch. Then Slice, Every, Gate, Pitch and Smooth.
// - Tape Stop: the tape's speed, falling along its Curve over the Stop to nothing, then, once Engage is off, rising past the
//   sound's speed and back over the Start. A dot half way through the stop: sideways for the Stop (its note value while
//   Sync is on), up or down for the Curve. Then the Stop, or its Note in the same cell while Sync is on, and Sync beside it;
//   under them Start and Curve.
// While it plays, a line marks where it is in the loop, the stretch or the tape's stop; it repaints only when what it draws
// moved. Each drag of a dot is one undo step.
#pragma once

#include "DeviceEditorBase.h"

#include <utility>

namespace phazite::ui
{
class TimeEditor : public DeviceEditorBase
{
public:
    explicit TimeEditor (const DeviceHandle&);
    ~TimeEditor() override;

    // The picture every mode shows (its drawing follows the mode), and where it draws its dot, in its own coordinates; the
    // Engage switch, in the header.
    juce::Component& getPicture() const noexcept;
    juce::Point<float> getDotPosition() const;
    juce::Button& getEngageButton() const noexcept;

    // Where its line marks the device in the loop, the stretch or the tape's stop now, from 0 to 1; none (below 0) while it
    // isn't engaged.
    float getShownProgress() const;

    // What the picture's corners say of the mode's values, by their names and as their controls show them ("Smooth 20%"):
    // the left corner's, then the right's.
    std::pair<juce::String, juce::String> getReadouts() const;

private:
    class Picture;
    Picture* picture = nullptr;

    void modeShown (int) override;
};
} // namespace phazite::ui
