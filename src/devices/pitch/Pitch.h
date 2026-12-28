// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's pitch device: it moves a sound's pitch as it plays, by up to two octaves, and its formants on their own, by up to
// one: a voice an octave down that is still that singer, or the same notes from a larger or a smaller one; an octave under a
// bass; a double beside a vocal. Three modes: Voice follows one voice at a time, a singer, a speaker or a lead, and moves it
// period by period (VoiceShifter.h); Bass does the same for one that goes lower, later as its periods are longer; Chords moves
// any sound, partial by partial, as chords, drums and mixes ask for (ChordShifter.h).
//
// Pitch moves by semitones and Fine by cents. With Keep Formants on, the formants stay where they are however the pitch goes,
// and Formant moves them from there; off, they go with the pitch, as on a tape played faster or slower, and Formant is added.
// Glide draws the pitch to a new setting of Pitch over a time. Spread moves the left side up and the right side down by as many
// cents, and Delay plays what is moved later than the sound that came in: with both and the Mix between them, one voice sounds
// as two.
//
// Its latency is its mode's, so its mode is the one set by hand as it was prepared, as the EQ's phase is.
#pragma once

#include "Shifter.h"
#include "devices/core/DeviceInfo.h"
#include "devices/core/Glide.h"
#include "devices/core/LiveValue.h"
#include "devices/core/Processor.h"
#include "devices/dsp/DelayLine.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace phazite::devices
{
class Pitch final : public Processor
{
public:
    static constexpr const char* typeID = "phazitePitch";

    enum Parameter
    {
        mode,
        pitch,        // semitones
        fine,         // cents
        formant,      // semitones
        keepFormants, // a switch
        glide,        // milliseconds
        spread,       // cents
        delay,        // milliseconds
        mix,          // applied by its runner (DeviceInfo.h, mixParameterID)
        numParameters
    };

    enum class Mode
    {
        voice,
        bass,
        chords
    };

    static constexpr int numModes = 3;
    static const DeviceInfo info;

    // What it shows as it plays, once a block (LiveValue.h): the tones it hears in what comes out now, as they came in, the
    // lowest first and 0 Hz where there are no more; how far each side is moved now, in semitones; and how many blocks it has
    // played, by which what shows a note tells one held from a device that no longer plays (switched off).
    HeardTone getTone (int index) const noexcept
    {
        return { .hertz = tones[(size_t) index].hertz.get(), .level = tones[(size_t) index].level.get() };
    }
    float getShift (int side) const noexcept { return shownShifts[(size_t) side].get(); }
    std::uint32_t getNumBlocksPlayed() const noexcept { return blocksPlayed.load (std::memory_order_relaxed); }

    void prepare (double sampleRate, int maximumBlockSize) override;
    void reset() override;
    Played process (const ProcessContext&) override;
    int getLatencySamples() const override { return shifter != nullptr ? shifter->getLatencySamples() : 0; }
    int getLatencySamplesFor (std::span<const float> valuesSetByHand) const override;
    void takeValuesBeforePrepare (std::span<const float> valuesSetByHand) override;
    double getTailSeconds() const override { return tailSeconds.load (std::memory_order_relaxed); }

private:
    struct ShownTone
    {
        LiveValue hertz, level;
    };

    double sampleRate = 44100.0;
    Mode modeSetByHand = Mode::voice;
    std::unique_ptr<Shifter> shifter; // its mode's

    // The values are read once a step, counted from the last reset, so that blocks may cut the sound anywhere.
    int step = 32, untilStep = 0;
    LineGlide semitones; // Pitch, as Glide draws it
    Shifts shifts;
    std::vector<float> otherSide; // a step of the right side, for a sound of one channel

    // Delay's: from where in the line what is moved is read, and from where it is faded to, in samples.
    std::array<dsp::DelayLine, numShiftedSides> lines;
    int readAt = 0, fadesTo = 0, faded = 0, fadeSamples = 960;
    bool isDelaySet = false; // since the last reset

    std::atomic<double> tailSeconds { 0.0 };
    std::atomic<std::uint32_t> blocksPlayed { 0 };
    std::array<ShownTone, Shifter::mostTones> tones;
    std::array<LiveValue, numShiftedSides> shownShifts;

    static_assert (std::atomic<double>::is_always_lock_free && std::atomic<std::uint32_t>::is_always_lock_free);

    void takeValues (std::span<const float> values) noexcept;
    void delayWhatIsMoved (float* const* sides, int numSamples) noexcept;
};

// Its enum of its parameters, which editors name them by (DeviceParameter.h).
template <>
inline constexpr bool namesParameters<Pitch::Parameter> = true;
} // namespace phazite::devices
