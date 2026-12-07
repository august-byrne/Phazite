// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's Tuner: shows the pitch of what comes in, one voice at a time (a string, a voice, a synth's note), as the note's
// name and octave, how far off it is in cents and its frequency, against a Reference for the A above middle C. The sound
// passes as it comes, to the bit, with no latency; with Mute on, nothing comes out, to tune in silence. Its editor finds the
// pitch on the message thread (PitchDetector.h) from what comes in, which the device's scope hands it as it hands every
// editor's displays (devices/core/DeviceScope.h), so that the audio thread does nothing for it. It has no mix.
#pragma once

#include "devices/core/DeviceInfo.h"
#include "devices/core/Processor.h"

namespace phazite::devices
{
class Tuner final : public Processor
{
public:
    static constexpr const char* typeID = "phaziteTuner";

    enum Parameter
    {
        reference,
        mute,
        numParameters
    };

    static const DeviceInfo info;

    // The note nearest a frequency, with the A above middle C at the reference: its number (69 for that A, 60 for middle C)
    // and how far the frequency is from it, in cents (-50 to +50).
    struct Note
    {
        int number = 69;
        double cents = 0.0;
    };

    static Note findNote (double frequency, double referenceHertz) noexcept;

    void prepare (double sampleRate, int maximumBlockSize) override;
    void reset() override;
    Played process (const ProcessContext&) override;

    static constexpr double muteSeconds = 0.005; // how long Mute takes to fade the sound out, or back in

private:
    int muteSamples = 1, muted = 0; // how far the fade has gone, from 0 (all of the sound) to muteSamples (none)
    bool started = false;           // a first block since a reset, which starts where Mute is
};

// Its enum of its parameters, which editors name them by (DeviceParameter.h).
template <>
inline constexpr bool namesParameters<Tuner::Parameter> = true;
} // namespace phazite::devices
