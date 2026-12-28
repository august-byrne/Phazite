// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VoiceTrack.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace phazite::devices
{
namespace
{
    // Tuned on sung, spoken and synthetic voices against pitches known exactly, for the fewest wrong ones.
    constexpr double wantedSlowRate = 12000.0;
    constexpr double frameSeconds = 0.002;
    constexpr double rumbleHertz = 45.0;              // what lies under it is left out: a room's rumble is like itself at any short lag
    constexpr double comparedLags = 1.5;              // how much of the sound a lag is judged by, in lags,
    constexpr double shortestCompared = 0.008;        // and in seconds at least: over less, noise is like itself by chance
    constexpr double quietest = 1.0e-9;               // -90 dB: quieter than this there is no voice
    constexpr double quietShare = 0.02;               // of the stretch's energy, added to what is compared: silence is like nothing
    constexpr float leastLikeness = 0.3f;             // a lag worse than this is no candidate
    constexpr double judgedSeconds = 0.006;           // a short lag is judged by its multiples up to about here (getScore()),
    constexpr float multipleSpread = 0.03f;           // each at the best this near to it, as a voice moves meanwhile
    constexpr float octaveCost = 0.045f;              // of a lag twice as long: the shorter wins unless this much worse
    constexpr float voicedEnough = 0.55f;             // the score from which there is a pitch rather than none
    constexpr float startCost = 0.3f;                 // of a voice starting or stopping
    constexpr float moveCost = 2.0f, jumpCost = 0.9f; // of an octave's move, and of any move at the most
} // namespace

int VoiceTrack::getCompared (double lag) const noexcept
{
    return (int) std::max (comparedLags * lag, shortestCompared * slowRate);
}

void VoiceTrack::prepare (double sampleRate)
{
    slowness = std::max (1, (int) std::lround (sampleRate / wantedSlowRate));
    slowRate = sampleRate / slowness;
    shortestLag = (int) std::floor (slowRate / highestHertz);
    longestLag = (int) std::ceil (slowRate / lowestHertz);
    stretch = longestLag + getCompared (longestLag) + 4;
    frameStep = std::max (4, (int) std::lround (slowRate * frameSeconds));

    // What keeps what lies above the slow rate's Nyquist frequency out of it: a windowed sinc, half as wide.
    const auto half = 6 * slowness;
    const auto cutoff = 0.275 / slowness;
    lowPass.assign ((size_t) (2 * half + 1), 0.0f);
    auto sum = 0.0;

    for (int i = -half; i <= half; ++i)
    {
        const auto window = 0.5 + 0.5 * std::cos (std::numbers::pi * i / (half + 1));
        const auto sinc = i == 0 ? 2.0 * cutoff : std::sin (2.0 * std::numbers::pi * cutoff * i) / (std::numbers::pi * i);
        lowPass[(size_t) (i + half)] = (float) (window * sinc);
        sum += window * sinc;
    }

    for (auto& tap : lowPass)
        tap = (float) (tap / sum);

    highPass = dsp::makeFilter (dsp::FilterShape::highPass, rumbleHertz, slowRate, std::numbers::sqrt2 / 2.0);

    for (auto& side : slow)
        side.prepare (2 * stretch);

    energyUpTo.assign ((size_t) stretch + 1, 0.0);
    likenesses.assign ((size_t) longestLag + 1, 0.0f);
    reset();
}

void VoiceTrack::reset() noexcept
{
    for (auto& side : slow)
        side.reset (stretch); // so that a voice is heard from its first period, as one after a silence is

    for (auto& filter : highPasses)
        filter.reset();

    framesMade = 0;
    pitchesDecided = 0;
    nextFrameEnd = frameStep;
}

void VoiceTrack::follow (const RecentSamples& left, const RecentSamples& right) noexcept
{
    slowDown (left, right);

    for (; slow[0].getCount() >= nextFrameEnd; nextFrameEnd += frameStep)
    {
        auto& frame = frames[(size_t) (framesMade % (std::int64_t) frames.size())];
        const auto& before = frames[(size_t) ((framesMade + (std::int64_t) frames.size() - 1) % (std::int64_t) frames.size())];
        listen (frame);
        findWays (frame, before);

        if (++framesMade > framesAhead)
            decide();
    }
}

// Slow sample n is the sound around sample n * slowness.
void VoiceTrack::slowDown (const RecentSamples& left, const RecentSamples& right) noexcept
{
    const auto taps = (int) lowPass.size();

    for (;;)
    {
        const auto first = slow[0].getCount() * slowness - taps / 2;

        if (first + taps > left.getCount())
            return;

        for (size_t side = 0; side < slow.size(); ++side)
        {
            const auto& sound = side == 0 ? left : right;
            auto sum = 0.0f;

            if (sound.holds (first, taps))
                for (const auto* samples = sound.from (first); const auto& tap : lowPass)
                    sum += tap * *samples++;

            slow[side].add (highPasses[side].process (sum, highPass));
        }
    }
}

// The frame's candidates: the lags at which the sound's last stretch is most like the one before it, and none.
void VoiceTrack::listen (Frame& frame) noexcept
{
    frame.end = nextFrameEnd;
    frame.count = 0;
    const auto first = frame.end - stretch;
    auto energy = 0.0;
    const auto isHeld = slow[0].holds (first, stretch);
    const auto *left = isHeld ? slow[0].from (first) : nullptr, *right = isHeld ? slow[1].from (first) : nullptr;

    for (int i = 0; isHeld && i < stretch; ++i)
    {
        energy += (double) left[i] * left[i] + (double) right[i] * right[i];
        energyUpTo[(size_t) i + 1] = energy;
    }

    if (energy < quietest * 2.0 * stretch)
    {
        frame.candidates[(size_t) frame.count++] = {};
        return;
    }

    const auto getEnergy = [this] (int from, int length) { return energyUpTo[(size_t) (from + length)] - energyUpTo[(size_t) from]; };

    for (int lag = shortestLag - 1; lag <= longestLag; ++lag)
    {
        const auto length = getCompared (lag);
        const auto earlier = stretch - lag - length, later = stretch - length;
        constexpr int lanes = 8; // summed side by side, which the compiler vectorizes
        float sums[lanes] {};
        auto cross = 0.0f;
        int i = 0;

        for (; i + lanes <= length; i += lanes)
            for (int k = 0; k < lanes; ++k)
                sums[k] += left[earlier + i + k] * left[later + i + k] + right[earlier + i + k] * right[later + i + k];

        for (; i < length; ++i)
            cross += left[earlier + i] * left[later + i] + right[earlier + i] * right[later + i];

        for (const auto sum : sums)
            cross += sum;

        const auto quiet = quietShare * energy * length / stretch;
        likenesses[(size_t) lag] =
            (float) (cross / std::sqrt ((getEnergy (earlier, length) + quiet) * (getEnergy (later, length) + quiet)));
    }

    // The best of its peaks, in order.
    struct Peak
    {
        float score = 0.0f, lag = 0.0f;
    };

    std::array<Peak, mostCandidates - 1> best {};
    int found = 0;

    for (int lag = shortestLag; lag < longestLag; ++lag)
    {
        const auto below = likenesses[(size_t) lag - 1], here = likenesses[(size_t) lag], above = likenesses[(size_t) lag + 1];

        if (here < leastLikeness || here < below || here <= above)
            continue;

        // The peak of the parabola through the three.
        const auto bend = below - 2.0f * here + above;
        const auto shift = bend < 0.0f ? 0.5f * (below - above) / bend : 0.0f;
        const auto score = getScore ((float) lag + shift, here - 0.25f * (below - above) * shift);
        auto place = std::min (found, (int) best.size() - 1);

        if (place < found && best.back().score >= score)
            continue;

        for (; place > 0 && best[(size_t) place - 1].score < score; --place)
            best[(size_t) place] = best[(size_t) place - 1];

        found = std::min (found + 1, (int) best.size());
        best[(size_t) place] = { score, (float) lag + shift };
    }

    for (int i = 0; i < found; ++i)
        frame.candidates[(size_t) frame.count++] = { .period = best[(size_t) i].lag * (float) slowness,
                                                     .cost = 1.0f - best[(size_t) i].score };

    const auto top = found > 0 ? best[0].score : 0.0f;
    frame.candidates[(size_t) frame.count++] = { .period = 0.0f, .cost = 1.0f - voicedEnough + std::max (0.0f, top - voicedEnough) };
}

// How good a lag is as the voice's period, by how alike the sound is at it. Twice and three times a voice's period are periods
// of it too. So a short lag is judged by all of them up to a while: a formant that rings between two pulses of a low voice is
// like itself at its own period, but less and less at the multiples. And as the multiples of the true one fit nearly as well,
// the longer costs more.
float VoiceTrack::getScore (float lag, float likeness) const noexcept
{
    auto sum = likeness;
    auto count = 1;

    for (; ((float) count + 0.5f) * lag < (float) (judgedSeconds * slowRate); ++count)
    {
        const auto multiple = (float) (count + 1) * lag;
        const auto spread = 1 + (int) (multipleSpread * multiple);
        const auto middle = likenesses.begin() + std::lround (multiple);
        sum += *std::max_element (middle - spread, middle + spread + 1);
    }

    return sum / (float) count - octaveCost * std::log2 (lag / (float) shortestLag);
}

// The cheapest way to each of the frame's candidates from those of the frame before.
void VoiceTrack::findWays (Frame& frame, const Frame& before) const noexcept
{
    const auto isFirst = framesMade == 0;
    auto least = std::numeric_limits<float>::max();

    for (int i = 0; i < frame.count; ++i)
    {
        auto& candidate = frame.candidates[(size_t) i];
        candidate.total = isFirst ? 0.0f : std::numeric_limits<float>::max();
        candidate.from = 0;

        for (int j = 0; ! isFirst && j < before.count; ++j)
        {
            const auto& from = before.candidates[(size_t) j];
            const auto isVoiced = candidate.period > 0.0f, wasVoiced = from.period > 0.0f;
            auto move = isVoiced != wasVoiced ? startCost : 0.0f;

            if (isVoiced && wasVoiced)
                move = std::min (jumpCost, moveCost * std::abs (std::log2 (candidate.period / from.period)));

            if (const auto total = from.total + move; total < candidate.total)
            {
                candidate.total = total;
                candidate.from = j;
            }
        }

        candidate.total += candidate.cost;
        least = std::min (least, candidate.total);
    }

    for (int i = 0; i < frame.count; ++i) // so that they stay small
        frame.candidates[(size_t) i].total -= least;
}

// Decides the frame framesAhead before the newest, on the cheapest way to that one.
void VoiceTrack::decide() noexcept
{
    const auto getFrame = [this] (int back) -> const Frame&
    { return frames[(size_t) ((framesMade - 1 - back) % (std::int64_t) frames.size())]; };

    const auto& newest = getFrame (0);
    int place = 0;

    for (int i = 1; i < newest.count; ++i)
        if (newest.candidates[(size_t) i].total < newest.candidates[(size_t) place].total)
            place = i;

    for (int back = 0; back < framesAhead; ++back)
        place = getFrame (back).candidates[(size_t) place].from;

    const auto& frame = getFrame (framesAhead);
    const auto period = frame.candidates[(size_t) place].period;
    const auto lag = (double) period / slowness;
    pitches[(size_t) (pitchesDecided++ % (std::int64_t) pitches.size())] = {
        .time = slowness * ((double) frame.end - 0.5 * (lag + getCompared (lag))),
        .period = period
    };
}

const VoiceTrack::Pitch* VoiceTrack::getNewest() const noexcept
{
    return pitchesDecided > 0 ? &pitches[(size_t) ((pitchesDecided - 1) % (std::int64_t) pitches.size())] : nullptr;
}

const VoiceTrack::Pitch* VoiceTrack::getAt (double time) const noexcept
{
    const auto* nearest = getNewest();

    if (nearest == nullptr || nearest->time < time - 0.6 * frameStep * slowness)
        return nullptr;

    for (auto i = pitchesDecided - 2; i >= std::max<std::int64_t> (0, pitchesDecided - (std::int64_t) pitches.size()); --i)
    {
        const auto& pitch = pitches[(size_t) (i % (std::int64_t) pitches.size())];

        if (std::abs (pitch.time - time) < std::abs (nearest->time - time))
            nearest = &pitch;
        else if (pitch.time < time)
            break;
    }

    return nearest;
}
} // namespace phazite::devices
