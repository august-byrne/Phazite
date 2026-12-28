// SPDX-License-Identifier: AGPL-3.0-or-later
// What the Pitch device (Pitch.h) plays the sound through, by its mode (VoiceShifter.h for Voice and Bass, ChordShifter.h for
// Chords): how far each side is moved, the call that moves it, and the tones a shifter hears, for the device's editor.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace phazite::devices
{
// How far one side of the sound is moved, as ratios of frequencies (1: not at all): its pitch, and its formants, the
// resonances that make a voice whose it is, each on its own.
struct Shift
{
    double pitch = 1.0, formants = 1.0;
};

inline constexpr int numShiftedSides = 2;

struct Shifts
{
    std::array<Shift, numShiftedSides> sides {}; // left and right

    bool movesPitch() const noexcept
    {
        return sides[0].pitch < 1.0 || sides[0].pitch > 1.0 || sides[1].pitch < 1.0 || sides[1].pitch > 1.0;
    }
};

// How many samples a shift is worked out for at once: 32 at 44.1 and 48 kHz.
inline int getShiftStep (double sampleRate) noexcept
{
    return 32 * std::max (1, (int) std::lround (sampleRate / 48000.0));
}

// The shifts set lately, a step of a shifter's at a time: what it plays came in a while ago, and is moved as it was set then,
// so that a change lies on the sound it was made for.
class ShiftHistory
{
public:
    // For looking back so many steps. Allocates.
    void prepare (int mostStepsBack) { held.assign ((size_t) mostStepsBack + 1, Shifts {}); }

    void reset() noexcept { count = 0; }

    void add (const Shifts& shifts) noexcept { held[(size_t) (count++ % (std::int64_t) held.size())] = shifts; }

    // Those set so many steps before the last; the first there were, before that.
    const Shifts& getBack (int steps) const noexcept
    {
        const auto wanted = count - 1 - steps;
        return held[(size_t) ((wanted > 0 ? wanted : 0) % (std::int64_t) held.size())];
    }

private:
    std::vector<Shifts> held { Shifts {} };
    std::int64_t count = 0;
};

// A tone a shifter hears in what plays now: a voice's, or a partial's of a chord.
struct HeardTone
{
    float hertz = 0.0f; // 0: none
    float level = 0.0f; // against the loudest heard with it, from 0 to 1
};

class Shifter
{
public:
    static constexpr int mostTones = 12;

    virtual ~Shifter() = default;

    // Off the audio thread: it may allocate.
    virtual void prepare (double sampleRate) = 0;

    // Silences it and forgets what it heard. Real-time safe, as is all that follows.
    virtual void reset() noexcept = 0;

    // How late the sound comes out, in samples. Known once prepared.
    virtual int getLatencySamples() const noexcept = 0;

    // How long it sounds on after what came in ends, at the most, in samples, its latency among them. Known once prepared.
    virtual int getTailSamples() const noexcept = 0;

    // Moves both sides, in place, with the shifts set for them as they come in.
    virtual void process (float* const* sides, int numSamples, const Shifts&) noexcept = 0;

    // The tones in what came out last, the lowest first, as they came in: for an editor's picture.
    virtual std::span<const HeardTone> getTones() const noexcept = 0;
};
} // namespace phazite::devices
