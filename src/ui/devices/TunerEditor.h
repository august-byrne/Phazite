// SPDX-License-Identifier: AGPL-3.0-or-later
// The Tuner's editor (devices/tuner/Tuner.h): a dial of the pitch of what comes in, the note's name large in its middle with
// its octave, under it a scale from 50 cents flat to 50 sharp whose marker glides to how far the note is off and takes the
// colour of what is on within 3 cents, a flat and a sharp arrow lit as the note is under or over, and the frequency and the
// cents as numbers; a dash where there is no pitch. The dial is the whole editor under its header, the note's name as large
// as its height allows, so that it reads from across the room; the header holds the Reference, as a field a frequency is
// typed in (440 Hz), and Mute. It finds the pitch from what comes in (devices/tuner/PitchDetector.h), which the device's
// scope hands it at each refresh, and repaints only when what it draws moved. A screen reader reads the note and the cents as
// the dial's value.
#pragma once

#include "DeviceEditorBase.h"

namespace phazite::ui
{
class TunerEditor : public DeviceEditorBase
{
public:
    explicit TunerEditor (const DeviceHandle&);
    ~TunerEditor() override;

    juce::Component& getDial() const noexcept;

    // What the dial shows now: whether there is a pitch, the note's number (69 for the A above middle C), where its marker is
    // on the scale in cents (gliding to what was measured), the cents and the frequency measured, and whether it is in tune.
    struct Shown
    {
        bool hasPitch = false;
        int note = 69;
        double markerCents = 0.0, cents = 0.0, frequency = 0.0;
        bool inTune = false;
    };

    Shown getShown() const;

    // The dial's value, as a screen reader reads it ("A4, 3 cents sharp"; "No pitch"), and its note as drawn ("A#", "4").
    juce::String getValueText() const;
    juce::String getNoteText() const;
    juce::String getOctaveText() const;

    // The sizes the note's name and its octave are drawn at now, as its area allows.
    float getNoteSize() const;
    float getOctaveSize() const;

    // The Reference's field, in the header.
    juce::Slider& getReferenceField() const noexcept;

    static constexpr double inTuneCents = 3.0; // as near as a note is in tune

private:
    class Dial;
    class ReferenceField;
    Dial* dial = nullptr;
    ReferenceField* referenceField = nullptr;
};
} // namespace phazite::ui
