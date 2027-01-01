// SPDX-License-Identifier: AGPL-3.0-or-later
#include "HeldNote.h"
#include "devices/dsp/Fft.h"
#include "devices/dsp/Random.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace phazite::devices::measured
{
namespace
{
    using Vector = juce::FloatVectorOperations;
    constexpr double twoPi = juce::MathConstants<double>::twoPi;

    constexpr int tableOrder = 12, tableSize = 1 << tableOrder; // one turn of a wave
    constexpr double cent = 0.0005776226505;                    // as a part of a pitch: ln 2 / 1200
    constexpr double stillFor = 0.08, movingFrom = 0.38;        // seconds: the vibrato comes in between them
    constexpr double latest = 0.015;                            // seconds after the first of a section that its last player begins

    // Which draw of the random numbers the notes are made with: of 48, the one whose strings and brass a sound classifier hears
    // most as their recordings. From one to another they go from half as surely to as surely.
    constexpr std::uint32_t take = 0xe1000be2u;

    // A note's head, until every player's levels hold and the vibrato is in, and the round after it, in samples: the noise's
    // loops go into a round twice (once at 16 kHz), which is 2.7 to 5.5 s.
    struct Lengths
    {
        int head = 0, round = 0;
    };

    Lengths getLengths (const MeasuredInstrument& instrument, double rate)
    {
        const auto seconds = std::max (instrument.times.back() + latest, movingFrom);
        return { (int) std::ceil (seconds * rate / blockSize) * blockSize, (rate > 20000.0 ? 2 : 1) << noiseOrder };
    }

    int countChannels (const MeasuredInstrument::Held& held)
    {
        return held.players > 1 && held.width > 0.0f ? 2 : 1;
    }

    // What the players do that no two do alike, drawn the same every time.
    class Chances
    {
    public:
        explicit Chances (std::uint32_t seed)
            : random (seed)
        {
        }

        double between (double low, double high) { return low + (high - low) * random.nextUnipolar(); }
        double turn() { return between (0.0, twoPi); }

        // About 0, two of three within 1 (Box and Muller's way).
        double around()
        {
            const auto distance = std::sqrt (-2.0 * std::log (1.0 - (double) random.nextUnipolar()));
            return distance * std::cos (turn());
        }

        std::uint32_t whole() { return random.nextInt(); }

    private:
        dsp::Random random;
    };

    // Slow waves together, each so many whole times a round: how a player's pitch wanders, or their level.
    struct Wandering
    {
        struct Wave
        {
            double times, size, phase;
        };

        std::array<Wave, 4> waves;

        Wandering (Chances& chances, std::array<double, 4> times, double size, bool lessWhenFaster)
        {
            for (size_t i = 0; i < waves.size(); ++i)
                waves[i] = { times[i], size * chances.around() / (lessWhenFaster ? times[i] : 1.0), chances.turn() };
        }

        // At a place in the round (its start 0, its end 1); and its integral up to there, in rounds, from wherever makes it
        // average nothing.
        double at (double place) const
        {
            auto sum = 0.0;

            for (const auto& wave : waves)
                sum += wave.size * std::sin (twoPi * wave.times * place + wave.phase);

            return sum;
        }

        double getIntegral (double place) const
        {
            auto sum = 0.0;

            for (const auto& wave : waves)
                sum -= wave.size / (twoPi * wave.times) * std::cos (twoPi * wave.times * place + wave.phase);

            return sum;
        }
    };

    // One of those who play a note.
    struct Player
    {
        double turns;                                // of the wave, in a round: whole
        double vibratos, vibratoDepth, vibratoPhase; // in a round (whole), cents and radians
        Wandering pitch, level;                      // cents, and a part of the level
        double start, late;                          // where in its turn the wave begins, and how many seconds late
        std::vector<double> phases;                  // each harmonic's, in turns
        std::vector<double> brighter;                // what each harmonic's level gains as the vibrato swings up, in decibels
    };

    Player makePlayer (const MeasuredInstrument::Held& held, const MeasuredInstrument::Note& note, double cents, double seconds,
                       Chances& chances)
    {
        const auto alone = held.players == 1;
        const auto isMoving = held.vibratoDepth > 0.0f;
        const auto turns = std::max (1.0, std::round (dsp::noteToFrequency (note.key + cents / 100.0) * seconds));
        const auto vibrato = held.vibratoRate * (alone ? 1.0 : chances.between (0.88, 1.12));
        const auto depth = held.vibratoDepth * (alone ? 1.0 : chances.between (0.6, 1.35));

        Player player { .turns = turns,
                        .vibratos = std::max (1.0, std::round (vibrato * seconds)),
                        .vibratoDepth = isMoving ? depth : 0.0,
                        .vibratoPhase = chances.turn(),
                        .pitch = Wandering (chances, { 1.0, 2.0, 3.0, 5.0 }, held.drift, true),
                        .level = Wandering (chances, { 1.0, 2.0, 3.0, 5.0 }, 0.5 * held.sway, false),
                        .start = alone ? 0.0 : chances.between (0.0, 1.0),
                        .late = alone ? 0.0 : chances.between (0.0, latest),
                        .phases = {},
                        .brighter = {} };

        for (const auto& partial : note.partials)
        {
            player.phases.push_back (alone ? partial.phase : chances.between (0.0, 1.0));
            // Never far more than the rest, or a note whose loudest partial drew it would throb.
            player.brighter.push_back (held.shimmer * std::clamp (chances.around(), -1.5, 1.5));
        }

        return player;
    }

    // How much louder a level that swings so many decibels up and down is than one that stays: on average, in decibels.
    double getSwell (double swing)
    {
        const auto up = std::pow (10.0, swing / 20.0), middle = 0.5 * (up + 1.0 / up), reach = 0.5 * (up - 1.0 / up);
        return 10.0 * std::log10 (middle * middle + 0.5 * reach * reach);
    }

    // One turn of a player's wave at one of the measured times, and its first sample again: the harmonics the rate holds, at
    // their levels as the vibrato swings up (1) or down (-1), each as loud over the swing as it was measured.
    std::vector<float> makeTable (const dsp::Fft& fft, const MeasuredInstrument::Note& note, const Player& player, size_t time,
                                  double swing, double highest)
    {
        std::vector<dsp::Fft::Complex> bins ((size_t) tableSize);

        for (size_t i = 0; i < note.partials.size(); ++i)
        {
            const auto& partial = note.partials[i];

            if (const auto harmonic = std::lround (partial.ratio); (double) harmonic <= highest && harmonic < tableSize / 2)
                bins[(size_t) harmonic] += std::polar (
                    (float) tableSize
                        * toGain (partial.levels[time] + swing * player.brighter[i] - std::abs (swing) * getSwell (player.brighter[i])),
                    (float) (twoPi * player.phases[i]));
        }

        fft.perform (bins.data(), bins.data(), true);
        std::vector<float> table ((size_t) tableSize + 1);
        std::transform (bins.begin(), bins.end(), table.begin(), [] (const auto& bin) { return bin.real(); });
        table.back() = table.front();
        return table;
    }

    // A block of a wave added: from one place to another, in turns, and from one gain to another.
    void addWave (std::span<float> block, const std::vector<float>& table, double from, double to, float gainFrom, float gainTo) noexcept
    {
        const auto step = (to - from) * tableSize / blockSize;
        const auto gainStep = (gainTo - gainFrom) / (float) blockSize;
        auto place = (from - std::floor (from)) * tableSize;

        for (auto& sample : block)
        {
            const auto whole = (int) place;
            const auto along = (float) (place - whole);
            const auto* near = table.data() + (whole & (tableSize - 1));
            sample += gainFrom * (near[0] + along * (near[1] - near[0]));
            place += step;
            gainFrom += gainStep;
        }
    }

    // How loud the wave of each measured time is at a moment: a line up from the time before it and down to the next one, and
    // the last one's for good.
    class Shares
    {
    public:
        explicit Shares (std::span<const float> t)
            : times (t)
        {
        }

        float get (size_t time, double seconds) const noexcept
        {
            if (seconds >= times[time])
                return time + 1 == times.size() ? 1.0f
                                                : (float) std::max (0.0, (times[time + 1] - seconds) / (times[time + 1] - times[time]));

            return time == 0 ? 1.0f : (float) std::max (0.0, (seconds - times[time - 1]) / (times[time] - times[time - 1]));
        }

    private:
        std::span<const float> times;
    };

    // How far a note slides as it starts, summed up to the start of each of its head's blocks: cents for so many seconds.
    std::vector<double> sumSlide (const MeasuredInstrument& instrument, const MeasuredInstrument::Note& note, int head, double rate)
    {
        std::vector<double> sums ((size_t) (head / blockSize) + 1, 0.0);

        if (note.slide.empty())
            return sums;

        const auto step = blockSize / rate;
        Level cents (instrument.times, note.slide, Level::After::holds);
        auto before = cents.at (0.0);

        for (size_t i = 1; i < sums.size(); ++i)
        {
            const auto now = cents.at ((double) i * step);
            sums[i] = sums[i - 1] + 0.5 * (before + now) * step;
            before = now;
        }

        return sums;
    }

    // Everything one player plays of a note, added to it on each of its channels at a gain.
    void addPlayer (juce::AudioBuffer<float>& audio, const MeasuredInstrument& instrument, const MeasuredInstrument::Note& note,
                    const Player& player, double rate, Lengths lengths, const dsp::Fft& fft, std::array<float, 2> gains)
    {
        const auto seconds = lengths.round / rate;
        const auto pitch = player.turns / seconds;
        const auto highest = shareHeld * rate / dsp::noteToFrequency (note.key);
        const auto isShimmering = instrument.held->shimmer > 0.0f && player.vibratoDepth > 0.0;
        const auto numTimes = instrument.times.size();
        std::vector<std::vector<float>> up, down;

        for (size_t time = 0; time < numTimes; ++time)
        {
            up.push_back (makeTable (fft, note, player, time, isShimmering ? 1.0 : 0.0, highest));

            if (isShimmering)
                down.push_back (makeTable (fft, note, player, time, -1.0, highest));
        }

        const auto slide = sumSlide (instrument, note, lengths.head, rate);
        const Shares shares (instrument.times);

        // What the player is at as a block starts: where the wave is, in turns; how far up the vibrato is, from 0 to 1; how
        // loud they are; and which measured time it is for them.
        struct Moment
        {
            double turns, swing, time;
            float gain;
        };

        const auto getMoment = [&] (int block) -> Moment
        {
            const auto now = block * blockSize / rate;
            const auto place = (block * blockSize - lengths.head) / (double) lengths.round;
            const auto moving = juce::jlimit (0.0, 1.0, (now - stillFor) / (movingFrom - stillFor));
            const auto angle = twoPi * player.vibratos * place + player.vibratoPhase;
            const auto vibrato = -player.vibratoDepth / (twoPi * player.vibratos) * std::cos (angle);
            const auto bent =
                moving * seconds * (vibrato + player.pitch.getIntegral (place)) + slide[std::min ((size_t) block, slide.size() - 1)];

            // The swing of the levels comes a little ahead of the pitch's.
            return { .turns = player.start + pitch * (now + cent * bent),
                     .swing = 0.5 + 0.5 * moving * std::sin (angle + 0.6),
                     .time = std::max (0.0, now - player.late),
                     .gain = (float) (1.0 + moving * player.level.at (place)) };
        };

        std::array<float, blockSize> block;
        auto now = getMoment (0);
        size_t first = 0; // of the measured times, the first still heard

        for (int start = 0; start < audio.getNumSamples(); start += blockSize)
        {
            const auto next = getMoment (start / blockSize + 1);
            block.fill (0.0f);

            while (first + 1 < numTimes && instrument.times[first + 1] <= now.time)
                ++first;

            for (auto time = first; time < numTimes && (time == first || instrument.times[time - 1] < next.time); ++time)
            {
                const auto from = now.gain * shares.get (time, now.time), to = next.gain * shares.get (time, next.time);

                if (! isShimmering)
                {
                    addWave (block, up[time], now.turns, next.turns, from, to);
                    continue;
                }

                addWave (block, up[time], now.turns, next.turns, from * (float) now.swing, to * (float) next.swing);
                addWave (block, down[time], now.turns, next.turns, from * (float) (1.0 - now.swing), to * (float) (1.0 - next.swing));
            }

            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                Vector::addWithMultiply (audio.getWritePointer (channel, start), block.data(), gains[(size_t) channel], blockSize);

            now = next;
        }
    }
} // namespace

std::int64_t countHeldSamples (const MeasuredInstrument& instrument, double rate)
{
    const auto lengths = getLengths (instrument, rate);
    return (std::int64_t) (lengths.head + lengths.round) * countChannels (*instrument.held);
}

HeldNote makeHeldNote (const MeasuredInstrument& instrument, const MeasuredInstrument::Note& note, double rate, const Noise& noise,
                       std::uint32_t seed)
{
    const auto& held = *instrument.held;
    const auto lengths = getLengths (instrument, rate);
    const auto seconds = lengths.round / rate;
    const auto pitch = dsp::noteToFrequency (note.key);
    HeldNote made { .audio = juce::AudioBuffer<float> (countChannels (held), lengths.head + lengths.round), .loopStart = lengths.head };
    made.audio.clear();
    Chances chances (seed * 0x9e3779b9u + take); // spread apart, as the first number drawn after 1, 2, 3... is about the same

    // How far each player is from the key, all of them together at it.
    std::vector<double> cents ((size_t) held.players, 0.0);

    if (held.players > 1)
    {
        auto sum = 0.0;

        for (auto& each : cents)
            sum += each = held.detune * chances.around();

        for (auto& each : cents)
            each -= sum / held.players;
    }

    const dsp::Fft fft (tableOrder);
    auto off = 0.0;

    for (int i = 0; i < held.players; ++i)
    {
        const auto player = makePlayer (held, note, cents[(size_t) i], seconds, chances);
        const auto pan = held.players > 1 ? held.width * (2.0f * (float) i / (float) (held.players - 1) - 1.0f) : 0.0f;
        const auto gain = 1.0f / std::sqrt ((float) held.players);
        off += 1200.0 * std::log2 (player.turns / seconds / pitch) / held.players;
        addPlayer (made.audio, instrument, note, player, rate, lengths, fft,
                   { gain * std::sqrt (1.0f - pan), gain * std::sqrt (1.0f + pan) });
    }

    // The noise, on each side one of its own.
    for (int channel = 0; channel < made.audio.getNumChannels(); ++channel)
    {
        const std::span whole (made.audio.getWritePointer (channel), (size_t) made.audio.getNumSamples());

        for (size_t band = 0; band < noise.size(); ++band)
            addNoise (whole, rate, noise[band], chances.whole() % (1u << noiseOrder),
                      Level (instrument.noiseTimes, note.noise[band], Level::After::holds));

        fadeIn (whole, rate);
    }

    made.audio.applyGain (toGain (headroom));
    made.tune = (float) -off;
    return made;
}
} // namespace phazite::devices::measured
