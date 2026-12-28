// SPDX-License-Identifier: AGPL-3.0-or-later
// Moves one voice at a time (a singer, a speaker, a lead, a bass), its pitch and its formants each on its own: the Pitch
// device's Voice and Bass modes. It follows the voice's pitch (VoiceTrack.h) and marks each of its periods, each where the sound is most
// like it was a period before. What comes out is made of grains of the sound, about two periods long around a mark, faded in
// and out, laid as far apart as the new pitch's periods are: a period is played twice or left out where there are more or
// fewer of them. A grain holds the voice's formants as they are, so that a voice moved an octave is the same singer still; read
// faster or slower, it moves them. (Pitch-synchronous overlap and add, on the sound itself, with no spectrum to smear.)
//
// Where the sound has no pitch (a consonant, a breath), a mark lies every 5 ms and each is played once, where it was: noise
// stays noise, and a consonant stays in its place. Where nothing is moved, the grains add up to the sound itself.
//
// Latency: 34 ms, two periods of the lowest voice it follows (60 Hz). A bass, which goes 2.5 times lower (24 Hz), takes as many
// times longer: 85 ms. A chord or a mix has no one period to cut it at: that is ChordShifter's.
#pragma once

#include "RecentSamples.h"
#include "Shifter.h"
#include "VoiceTrack.h"
#include "devices/dsp/PolyphaseReader.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace phazite::devices
{
class VoiceShifter final : public Shifter
{
public:
    // How deep the voice goes: a singer's or a speaker's, from 60 to 1,500 Hz, or one so many times lower, as a bass, from 24 to 600.
    static constexpr double singer = 1.0, bass = 2.5;

    explicit VoiceShifter (double howDeep)
        : depth (howDeep)
    {
    }

    static int getLatencyFor (double sampleRate, double depth) noexcept;

    void prepare (double sampleRate) override;
    void reset() noexcept override;
    int getLatencySamples() const noexcept override { return latency; }
    int getTailSamples() const noexcept override { return latency + longestGrain; }
    void process (float* const* sides, int numSamples, const Shifts&) noexcept override;
    std::span<const HeardTone> getTones() const noexcept override { return { &tone, tone.hertz > 0.0f ? (size_t) 1 : 0 }; }

private:
    // A place in the sound that a grain is cut around, in samples from the first that came in.
    struct Mark
    {
        double time = 0.0;
        double period = 0.0; // the voice's there; 0: no voice
        double lean = 0.0;   // from the mark to where the middle of its period's energy lies, which its grain is cut around

        bool isVoiced() const noexcept { return period > 0.0; }
        double getMiddle() const noexcept { return time + lean; }
    };

    // Where a side's grains have got to.
    struct Side
    {
        double next = 0.0, last = 0.0; // where the next goes, and where the last went
        std::int64_t lastMark = -1;    // the mark that one was cut around
        bool lastWasVoiced = false;
    };

    // How a grain is laid: around where, how long it fades in and out, and how loud.
    struct Grain
    {
        double at = 0.0;
        double fadeIn = 0.0, fadeOut = 0.0; // in samples of what comes out
        double gain = 1.0;
        bool fadesAsNoise = false; // by power rather than level, as sounds unlike each other add up
    };

    const double depth;
    double sampleRate = 48000.0;
    int step = 32, latency = 0, untilStep = 0;
    double noiseSpacing = 240.0;                         // between marks where there is no voice, in samples
    double shortestPeriod = 26.7, longestPeriod = 960.0; // of a voice, in samples
    int longestGrain = 12960;                            // how long the slowest grain goes on after its mark

    std::array<RecentSamples, numShiftedSides> sound;
    std::array<std::vector<float>, numShiftedSides> played;                           // a ring of what comes out, summed ahead
    std::int64_t playedMask = 0, playedTo = std::numeric_limits<std::int64_t>::min(); // and up to where there is something in it
    ShiftHistory shiftsSet;
    dsp::PolyphaseReader reader;
    std::vector<float> fade; // from 1 to 0, half a cosine

    VoiceTrack track;
    std::array<Mark, 256> marks;
    std::int64_t marksMade = 0;
    double leanX = 1.0, leanY = 0.0; // the lean of the voice's marks, smoothed, as a direction round the period
    std::array<Side, numShiftedSides> sides;
    HeardTone tone;

    const Mark& getMark (std::int64_t index) const noexcept { return marks[(size_t) (index % (std::int64_t) marks.size())]; }
    void addMark (const Mark& mark) noexcept { marks[(size_t) (marksMade++ % (std::int64_t) marks.size())] = mark; }

    void takeStep (const Shifts&) noexcept;
    void addMarks (double upTo) noexcept;
    bool addVoicedMark (const Mark& last, double upTo) noexcept;
    bool startVoice (double at, double period) noexcept;
    bool holdsPeriod (double from, double period) const noexcept;
    double findAlike (double from, double guess, double period, double& likeness) const noexcept;
    double getLean (double at, double period) const noexcept;
    void addGrains (int side, const Shift&, double upTo) noexcept;
    void addGrain (int side, const Mark&, const Grain&, double speed) noexcept;
    float getFade (double along) const noexcept;
};
} // namespace phazite::devices
