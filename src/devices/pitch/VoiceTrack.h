// SPDX-License-Identifier: AGPL-3.0-or-later
// Follows the pitch of one voice at a time, for the Pitch device's Voice and Bass modes: every 2 ms, how long the period of what
// came in is, or that it has none (a consonant, a breath, silence). It listens to both sides together at about 12 kHz. Each frame
// compares the last stretch of the sound with the one a lag before it, for every lag from the highest voice's period to the
// lowest's, and keeps the few lags at which the two are most alike. The pitch is the way through the frames that costs least,
// where a move costs by how far it goes and a voice's start and end cost a little; it is decided two frames late, so that one
// odd frame doesn't throw it an octave off and back. All it does it counts in samples: a bass, for one, it follows as well as a
// singer whose voice comes from a tape played that many times slower, told a sample rate that many times higher.
#pragma once

#include "RecentSamples.h"
#include "devices/dsp/Filters.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace phazite::devices
{
class VoiceTrack
{
public:
    static constexpr double lowestHertz = 60.0, highestHertz = 1500.0; // the pitches it follows, at the rate it is told

    struct Pitch
    {
        double time = 0.0;   // the middle of what it was heard in, in samples from the first that came in
        float period = 0.0f; // in samples; 0: none
    };

    void prepare (double sampleRate); // allocates
    void reset() noexcept;

    // Follows what came in on the two sides since the last call.
    void follow (const RecentSamples& left, const RecentSamples& right) noexcept;

    // The pitch nearest a time, of those decided lately; nullptr where it isn't decided yet. And the last one decided, if any.
    const Pitch* getAt (double time) const noexcept;
    const Pitch* getNewest() const noexcept;

    // The sound as this listens to it, its two sides, with nothing far under the lowest voice in it: a sample of it is that many
    // of the sound's, the first around the first.
    const std::array<RecentSamples, 2>& getSlowSound() const noexcept { return slow; }
    int getSlowness() const noexcept { return slowness; }

private:
    static constexpr int mostCandidates = 7; // the last of a frame's is "no pitch"
    static constexpr int framesAhead = 2;    // that come in before a frame is decided

    struct Candidate
    {
        float period = 0.0f; // in samples; 0: none
        float cost = 0.0f;   // of taking it, for its frame alone
        float total = 0.0f;  // of the cheapest way to it
        int from = 0;        // the candidate of the frame before that this way comes from
    };

    struct Frame
    {
        std::int64_t end = 0; // where what it listened to ends, in slow samples
        int count = 0;
        std::array<Candidate, mostCandidates> candidates {};
    };

    int slowness = 4;          // samples to a slow one
    double slowRate = 12000.0; // slow samples a second
    std::vector<float> lowPass;
    dsp::FilterCoefficients highPass;
    std::array<dsp::Filter, 2> highPasses;
    std::array<RecentSamples, 2> slow; // the sides at the slow rate

    int shortestLag = 10, longestLag = 200, stretch = 500, frameStep = 24; // in slow samples
    std::vector<double> energyUpTo;                                        // of both sides, from the stretch's start to each of its samples
    std::vector<float> likenesses;                                         // by lag

    std::array<Frame, framesAhead + 2> frames;
    std::int64_t framesMade = 0, nextFrameEnd = 0;
    std::array<Pitch, 64> pitches;
    std::int64_t pitchesDecided = 0;

    void slowDown (const RecentSamples& left, const RecentSamples& right) noexcept;
    void listen (Frame&) noexcept;
    float getScore (float lag, float likeness) const noexcept;
    void findWays (Frame&, const Frame& before) const noexcept;
    void decide() noexcept;
    int getCompared (double lag) const noexcept;
};
} // namespace phazite::devices
