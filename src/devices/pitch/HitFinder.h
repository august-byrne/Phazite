// SPDX-License-Identifier: AGPL-3.0-or-later
// Hears where a sound begins anew (a drum's hit, a string struck or plucked, a consonant), for the Pitch device's Chords mode,
// whose windows are long and would sound a hit before it is due. It follows how loud the lows, the middle and the highs are, a
// millisecond at a time: a hit is where the few milliseconds after are louder, by 6 dB, than the loudest that went before, let
// fall by and by, and than the few just before. Known some 10 ms after it.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace phazite::devices
{
class HitFinder
{
public:
    static constexpr int numBands = 3;                                         // the lows, the middle and the highs
    static constexpr std::array<double, numBands - 1> edges { 500.0, 3500.0 }; // between them, in hertz

    struct Hit
    {
        std::int64_t time = 0; // in samples from the first that came in
        int bands = 0;         // those it is heard in, a bit each
        int sharpBands = 0;    // those it stands out in, so that what was before it is to end there
    };

    void prepare (double sampleRate) noexcept;
    void reset() noexcept;
    void listen (const float* left, const float* right, int numSamples) noexcept;

    // The hits heard lately, by their number since the reset: from the first still kept to one before the count.
    std::int64_t getCount() const noexcept { return count; }
    std::int64_t getFirstKept() const noexcept { return count > (std::int64_t) hits.size() ? count - (std::int64_t) hits.size() : 0; }
    const Hit& get (std::int64_t number) const noexcept { return hits[(size_t) (number % (std::int64_t) hits.size())]; }

private:
    static constexpr int numLevels = 64;

    // What a band is heard through on a side: two one-pole low-passes in a row at each edge.
    struct Side
    {
        std::array<std::array<float, 2>, numBands - 1> lowPasses {};
    };

    struct Band
    {
        std::array<float, numLevels> levels {};  // the power of each step, in a ring
        float power = 0.0f;                      // of the step coming in
        float loudest = 0.0f;                    // that went before, let fall by and by
        std::int64_t lastHit = 0, lastSharp = 0; // in steps
    };

    double sampleRate = 48000.0;
    int stepSamples = 48, inStep = 0;
    std::array<float, numBands - 1> smoothing {};
    std::array<Side, 2> sides;
    std::array<Band, numBands> bands;
    std::int64_t steps = 0;

    std::array<Hit, 32> hits;
    std::int64_t count = 0;

    void endStep() noexcept;
    float getLevel (const Band&, std::int64_t firstStep, int numSteps) const noexcept;
};
} // namespace phazite::devices
