// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Reverb.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"
#include "devices/dsp/Oscillators.h"
#include "devices/dsp/Random.h"

#include <PhaziteText/devices-reverb.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <tuple>
#include <utility>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::reverb;

    constexpr std::string_view modes[] = { words::modes::room, words::modes::plate, words::modes::hall, words::modes::impulse };
    constexpr std::string_view modeIDs[] = { "Room", "Plate", "Hall", "Impulse" }; // the names saved in projects
    constexpr std::string_view sources[] = { words::sources::sound, words::sources::reverse,
                                             words::sources::gate };                   // impulse::Source's order
    constexpr std::string_view sourceIDs[] = { "Sound", "Reverse", "Gate" };           // the names saved in projects
    constexpr std::string_view slopes[] = { words::slopes::db6, words::slopes::db12 }; // an octave
    constexpr std::string_view slopeIDs[] = { "6 dB", "12 dB" };                       // the names saved in projects

    // The IDs are saved in projects.
    constexpr auto parameters = makeParameterTable<Reverb::numParameters> ({
        { Reverb::mode,
          { .id = "mode",
            .name = words::parameters::mode,
            .maximum = 3.0f,
            .defaultValue = 0.0f,
            .unit = Unit::choice,
            .choices = modes,
            .choiceIDs = modeIDs } },
        { Reverb::size, { .id = "size", .name = words::parameters::size, .defaultValue = 0.5f, .unit = Unit::percent } },
        { Reverb::decay,
          { .id = "decay",
            .name = words::parameters::decay,
            .minimum = 0.2f,
            .maximum = 20.0f,
            .defaultValue = 2.0f,
            .unit = Unit::seconds,
            .midpoint = 2.0f } },
        { Reverb::predelay,
          { .id = "predelay",
            .name = words::parameters::predelay,
            .minimum = 0.0f,
            .maximum = 250.0f,
            .defaultValue = 10.0f,
            .unit = Unit::milliseconds,
            .midpoint = 40.0f } },
        { Reverb::diffusion, { .id = "diffusion", .name = words::parameters::diffusion, .defaultValue = 0.5f, .unit = Unit::percent } },
        { Reverb::damping,
          { .id = "damping",
            .name = words::parameters::damping,
            .minimum = 1000.0f,
            .maximum = 20000.0f,
            .defaultValue = 6000.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Reverb::lowCut,
          { .id = "lowCut",
            .name = words::parameters::lowCut,
            .minimum = 20.0f,
            .maximum = 1000.0f,
            .defaultValue = 100.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Reverb::highCut,
          { .id = "highCut",
            .name = words::parameters::highCut,
            .minimum = 1000.0f,
            .maximum = 20000.0f,
            .defaultValue = 20000.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Reverb::highCutSlope,
          { .id = "highCutSlope",
            .name = words::parameters::highCutSlope,
            .maximum = 1.0f,
            .defaultValue = 1.0f,
            .unit = Unit::choice,
            .choices = slopes,
            .choiceIDs = slopeIDs,
            .choicesAreAScale = true } },
        { Reverb::width, { .id = "width", .name = words::parameters::width, .defaultValue = 1.0f, .unit = Unit::percent } },
        { Reverb::mix, { .id = mixParameterID, .name = words::parameters::mix, .defaultValue = 0.25f, .unit = Unit::percent } },
        { Reverb::source,
          { .id = "source",
            .name = words::parameters::source,
            .maximum = 2.0f,
            .defaultValue = 0.0f,
            .unit = Unit::choice,
            .choices = sources,
            .choiceIDs = sourceIDs } },
    });

    // The room's lines' lengths at the largest size, in milliseconds: spread apart, and sharing no common period.
    constexpr double lineMilliseconds[Reverb::numLines] = { 44.3, 49.8, 57.1, 63.4, 69.7, 74.3, 82.9, 89.5 };
    constexpr double smallest = 0.25; // of the largest lengths, at size 0: the room's lines', and the plate's

    // How far each line's length moves, and how fast: slowly, each at a rate of its own.
    constexpr double modulationMilliseconds = 0.12;
    constexpr double modulationHertz[Reverb::numLines] = { 0.31, 0.47, 0.53, 0.67, 0.79, 0.89, 1.01, 1.13 };
    constexpr std::uint32_t modulationSeed = 0x5eed1234u;

    constexpr float highCutOff = 19999.0f; // the high cut at its top: off

    // The allpass filters before the room's network, from Dattorro's plate (1997): their lengths in milliseconds.
    constexpr double diffuserMilliseconds[] = { 4.77, 3.59, 12.73, 9.30 };
    constexpr double rightSpread = 1.07; // the right channel's are a little longer, so the sides differ

    // The allpass filters' gains at the Diffusion's middle, the paper's (its table 1): the two pairs that smear what comes in,
    // which the room has before its lines too, and the two pairs in the plate's tank. Below the middle they all fall to
    // none. Above it, those the paper keeps lower rise to the most it uses, three quarters: the tail then comes denser, and
    // lengthens more as it fades.
    constexpr float inputGains[] = { 0.75f, 0.75f, 0.625f, 0.625f };
    constexpr float tankGain1 = 0.70f, tankGain2 = 0.50f;
    constexpr float fullGain = 0.75f;

    float getAllpassGain (float atMiddle, float diffusion)
    {
        return diffusion <= 0.5f ? atMiddle * (2.0f * diffusion) : atMiddle + (fullGain - atMiddle) * (2.0f * diffusion - 1.0f);
    }

    // Which lines each side hears, and how: the two patterns are orthogonal, so the sides are uncorrelated.
    constexpr float leftSigns[Reverb::numLines] = { 1, -1, 1, -1, 1, -1, 1, -1 };
    constexpr float rightSigns[Reverb::numLines] = { 1, 1, -1, -1, 1, 1, -1, -1 };
    constexpr float lineScale = 0.35355339f;  // 1 / sqrt (numLines): how much of each side goes into each of its lines
    constexpr float outputGain = 0.70710678f; // so that a 2 s tail of steady noise sits about 6 dB under the noise

    constexpr double smoothingSeconds = 0.1;  // how long the size and pre-delay take to follow their knobs, about
    constexpr double modeFadeSeconds = 0.03;  // a mode fading out, then the other in
    constexpr double slopeFadeSeconds = 0.01; // the high cut going from one slope to the other

    double getLineSamples (int line, float size, double sampleRate)
    {
        return lineMilliseconds[line] * 0.001 * sampleRate * (smallest + (1.0 - smallest) * size);
    }

    // How long a pass through a room's line of a length takes, in samples, for the lows: the length; on average, its wobble's
    // depth, which lengthens it by none to twice that; and its damping one-pole's delay at low frequencies, (1 - c) / c for its
    // coefficient c (6.5 samples at 1 kHz at 44.1 kHz). Each pass's loss is worked out for it, so that the lows fade over the
    // decay time: counted for the length alone, the smallest room's lows rang a percent or two longer than set.
    double getPassSamples (double lineSamples, double dampingCoefficient, double sampleRate,
                           double swayDepthMilliseconds = modulationMilliseconds)
    {
        return lineSamples + swayDepthMilliseconds * 0.001 * sampleRate + (1.0 - dampingCoefficient) / dampingCoefficient;
    }

    // The low-pass on each pass, y += c (x - y): its coefficient for a frequency, and how much it keeps of a frequency.
    double getDampingCoefficient (double frequency, double sampleRate)
    {
        return 1.0 - std::exp (-juce::MathConstants<double>::twoPi * frequency / sampleRate);
    }

    double getDampingMagnitude (double c, double frequency, double sampleRate)
    {
        const auto omega = juce::MathConstants<double>::twoPi * std::min (frequency, 0.5 * sampleRate) / sampleRate;
        return c / std::sqrt (1.0 - 2.0 * (1.0 - c) * std::cos (omega) + (1.0 - c) * (1.0 - c));
    }

    // A room's line's damping coefficient, for the damping knob's c and the line's length as a share of the lines' mean: as
    // much treble lost on a pass as its length is of the mean, as its loss is (Jot and Chaigne, 1991), matched at the Nyquist
    // frequency, where a one-pole low-pass of coefficient c keeps c / (2 - c).
    double getLineDamping (double c, double shareOfMean)
    {
        const auto kept = std::pow (c / (2.0 - c), shareOfMean);
        return 2.0 * kept / (1.0 + kept);
    }

    //==============================================================================
    // The hall's sixteen lines: their lengths at the largest size, in samples at 48 kHz, each a prime, so that no two share a
    // period, spread evenly on a logarithmic scale from 66 to 264 ms. They add up to 2.31 s: about 2.3 modes a hertz, where a
    // tail of ten seconds needs 1.5 not to ring (Schroeder: about 0.15 a hertz for each second of decay), and the room's add
    // up to 0.53 s. At size 0, 35 % of these.
    // clang-format off
    constexpr double hallLineSamples[Reverb::numHallLines] = {
        3169.0, 3469.0, 3803.0, 4177.0, 4583.0, 5023.0, 5519.0, 6053.0,
        6637.0, 7283.0, 7993.0, 8753.0, 9601.0, 10531.0, 11551.0, 12671.0,
    };
    // clang-format on
    constexpr double hallLengthRate = 48000.0; // the rate the lengths are in
    constexpr double hallSmallest = 0.35;      // of the largest lengths, at size 0

    // How far each line's length sways, and how fast: slowly, each at a rate of its own, not in the order of their lengths;
    // from 0.3 to 0.9 Hz, so that each goes round at least once in a few seconds, which breaks up the modes of a long tail.
    constexpr double hallSwayMilliseconds = 0.25;
    constexpr double hallSwayHertz[Reverb::numHallLines] = { 0.37, 0.89, 0.41, 0.73, 0.83, 0.47, 0.61, 0.79,
                                                             0.53, 0.67, 0.31, 0.71, 0.59, 0.86, 0.43, 0.77 };
    constexpr std::uint32_t hallSwaySeed = 0x4a11c0deu;
    constexpr double turn = 4294967296.0; // a sway's turn, in its phase's steps

    // The allpass filters before the hall's lines, the right side's a little longer, as the room's: the room's four, and two
    // shorter ones, so that each line's first round comes out dense sooner. Their gains at the Diffusion's middle, as the
    // room's are set by it.
    constexpr double hallDiffuserMilliseconds[] = { 4.77, 3.59, 12.73, 9.30, 2.37, 6.13 };
    constexpr float hallInputGains[] = { 0.75f, 0.75f, 0.625f, 0.625f, 0.625f, 0.625f };

    // What goes into the lines: each side into every other line, with signs that alternate. What comes out: two orthogonal
    // patterns, so that the sides are uncorrelated.
    constexpr float hallInSigns[Reverb::numHallLines] = { 1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1 };
    constexpr float hallLeftSigns[Reverb::numHallLines] = { 1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1 };
    constexpr float hallRightSigns[Reverb::numHallLines] = { 1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1 };
    constexpr float hallLineScale = 0.25f; // 1 / sqrt (numHallLines)

    // So that its tail is as loud as the room's at the same settings: its lines are longer, and each pass gives out less of
    // what they hold a second.
    constexpr float hallOutputGain = 1.33f;

    double getHallLineSamples (int line, float size, double sampleRate)
    {
        return hallLineSamples[line] * sampleRate / hallLengthRate * (hallSmallest + (1.0 - hallSmallest) * size);
    }

    // The allpass filter in each line's loop, after what the sides hear of the line, which smears every pass after the first,
    // so that the tail thickens as it goes round and its modes lie closer: its length in samples at 48 kHz, a prime a fifth of its line's at the largest size (a third at half
    // of it). It keeps its length as the Size moves, so that a Size turned glides without a click. Its gain is 0.5 at the
    // Diffusion's middle, none at 0 % (a plain delay) and 0.75 at 100 %, as the allpass filters' that smear what comes in.
    // clang-format off
    constexpr double hallLoopSamples[Reverb::numHallLines] = {
        631.0, 691.0, 761.0, 839.0, 919.0, 1009.0, 1103.0, 1213.0,
        1327.0, 1459.0, 1601.0, 1753.0, 1913.0, 2111.0, 2311.0, 2531.0,
    };
    // clang-format on
    constexpr float hallLoopGain = 0.5f;

    int getHallLoopSamples (int line, double sampleRate)
    {
        return std::max (1, (int) std::lround (hallLoopSamples[line] * sampleRate / hallLengthRate));
    }

    // An allpass filter of a gain and a length (in seconds) holds what passes through it: a share g^2 comes straight out, and
    // the rest after one length or more, (1 - g^2)^2 g^(2 (k - 1)) of it after k. For energy that fades as exp (-s t), it gives
    // out as much as a plain delay of mean[exp (s D)] would keep, D being how long each share is held: g^2 + (1 - g^2)^2
    // exp (s M) / (1 - g^2 exp (s M)). Its mean is its length, as a plain delay's, but a share held longer weighs more, the more
    // the faster the energy fades, so a line's loss is worked out with it (its loss times it for a pass is exp (-s pass)).
    double getAllpassHolding (double gain, double seconds, double s)
    {
        const auto g2 = gain * gain, delayed = std::exp (s * seconds);
        return g2 + (1.0 - g2) * (1.0 - g2) * delayed / std::max (1.0e-9, 1.0 - g2 * delayed);
    }

    // The gain of a line's allpass filter: as the Diffusion says, but no more than keeps g^2 exp (s M) under 0.36, so that
    // the holding above stays near what its line's length says (a short decay smears less, as the plate's does).
    double getHallLoopGain (float diffusion, double allpassSeconds, double decaySeconds)
    {
        return std::min ((double) getAllpassGain (hallLoopGain, diffusion), 0.6 * std::pow (10.0, -3.0 * allpassSeconds / decaySeconds));
    }

    // A hall's line's damping coefficient, for the damping knob's c and the line's length as a share of the lines' mean: as
    // much treble lost a second as every other line below the damping frequency. A one-pole low-pass of coefficient c takes
    // 10 log10 (1 + b (1 - cos w)) dB of a frequency w, b = 2 (1 - c) / c^2, nearly b (1 - cos w) times 4.34 below its corner:
    // a line's b is the knob's times its share. The room's match at the Nyquist frequency (getLineDamping()) gave its sixteen
    // lines, four times as long as each other at the most, losses at 300 Hz under a damping of 1 kHz sixty times apart a
    // second: the short lines held the tail, which rang a quarter longer there than its lines' energies said.
    double getHallLineDamping (double c, double shareOfMean)
    {
        const auto b = 2.0 * (1.0 - c) / (c * c) * shareOfMean;
        return b > 1.0e-12 ? (std::sqrt (1.0 + 2.0 * b) - 1.0) / b : 1.0;
    }

    // The sways move along straight lines between points this many samples apart, each point on the line's sine: a sine
    // worked out every 32 samples rather than every sample (the pitch it bends holds for two thirds of a millisecond).
    constexpr int swayGrid = 32;

    // A sway at a phase (a turn being 2^32), in samples: from none to twice its depth.
    float getSway (std::uint32_t phase, float depth) noexcept
    {
        return depth * (1.0f + dsp::sineOfPhase ((float) phase * (float) (1.0 / turn)));
    }

    // The Hadamard matrix of order 16, scaled by a quarter so that it keeps the energy, as the fast Walsh-Hadamard transform:
    // 64 additions where the product would take 256 multiplications.
    void mixHadamard (std::array<float, Reverb::numHallLines>& x) noexcept
    {
        for (size_t half = 1; half < x.size(); half *= 2)
        {
            for (size_t start = 0; start < x.size(); start += 2 * half)
            {
                for (auto i = start; i < start + half; ++i)
                {
                    const auto a = x[i], b = x[i + half];
                    x[i] = a + b;
                    x[i + half] = a - b;
                }
            }
        }

        for (auto& each : x)
            each *= 0.25f;
    }

    //==============================================================================
    // The plate: Dattorro's lengths, in samples at the paper's sample rate (its figure 1). The four allpass filters that
    // smear what comes in; then each half of the tank: its swaying allpass filter, a delay, an allpass filter, a delay.
    constexpr double paperRate = 29761.0;
    constexpr double plateDiffuserSamples[] = { 142.0, 107.0, 379.0, 277.0 };
    constexpr double tankSamples[2][4] = { { 672.0, 4453.0, 1800.0, 3720.0 }, { 908.0, 4217.0, 2656.0, 3163.0 } };
    constexpr double loopSeconds = (672.0 + 4453.0 + 1800.0 + 3720.0 + 908.0 + 4217.0 + 2656.0 + 3163.0) / paperRate; // once round
    constexpr double longestAllpassSeconds = 2656.0 / paperRate;

    // What each side hears (the paper's table 2): which half's which part, how many samples back, and its sign. A tap of an
    // allpass filter reads inside its line.
    struct Tap
    {
        int half, part;
        double samples;
        float sign;
    };

    // clang-format off
    constexpr Tap taps[2][7] = {
        { { 1, 1, 266.0, 1.0f }, { 1, 1, 2974.0, 1.0f }, { 1, 2, 1913.0, -1.0f }, { 1, 3, 1996.0, 1.0f },
          { 0, 1, 1990.0, -1.0f }, { 0, 2, 187.0, -1.0f }, { 0, 3, 1066.0, -1.0f } },
        { { 0, 1, 353.0, 1.0f }, { 0, 1, 3627.0, 1.0f }, { 0, 2, 1228.0, -1.0f }, { 0, 3, 2673.0, 1.0f },
          { 1, 1, 2111.0, -1.0f }, { 1, 2, 335.0, -1.0f }, { 1, 3, 121.0, -1.0f } },
    };
    // clang-format on

    constexpr float tapGain = 0.6f; // the paper's

    // So that the plate's tail is about as loud as the room's at the same settings as heard (pink noise through the ear's
    // weighting, ITU-R BS.1770's K curve: within a dB at the settings both start with and at the presets' rooms, halls and
    // plates), and a mode changed keeps the level: 1.4 dB under the paper's own level.
    constexpr float plateOutputGain = 0.85f;

    // The plate at size 1, of the paper's lengths; at the size's middle it is the paper's (1.6 x (0.25 + 0.75 x 0.5) = 1).
    constexpr double largestPlate = 1.6;

    // The tank's two swaying allpass filters: how far their lengths move, and how fast, a quarter turn apart. The paper
    // asks for a rate "on the order of 1 Hz" and 8 samples of its 29.8 kHz either way (0.27 ms), 16 at most; this is about
    // a pitch that wavers by 2.5 cents on each pass, enough to break up the tank's ringing, too little to hear as vibrato.
    constexpr double swayMilliseconds = 0.385, swayHertz = 0.6;

    // The plate's two damping filters, each a low-pass at this much of the Damping: two octaves under it. The room's sound
    // passes its damping some 24 times a second at the size's middle, losing 3 dB at the Damping frequency each time and
    // 1 dB an octave under it, where its treble starts to fade sooner; the plate's passes its filters 2.8 times a second, so
    // each has to take about 8 dB an octave under the Damping for its tail to lose as much there, which a low-pass two
    // octaves under it does (7 dB). Above that the room's tail darkens the faster, as it passes its filter more often. So
    // the Damping means about the same in both modes, at any size (the room's lines and the plate grow alike), and a mode
    // changed keeps the tail's colour where it starts to fade. Dattorro's own damping coefficients (and CAPS's) are this
    // filter's: a corner of 4.3 kHz is a Damping of 17.1 kHz.
    constexpr double plateDampingShare = 0.25;

    // The shortest decay a plate of the paper's size fades in: what comes out of the tank's first delays alone is that long.
    // A shorter decay shrinks the plate.
    constexpr double shortestLoopDecay = 0.6;

    constexpr float settledLength = 0.001f; // of a sample: a gliding length this near its place is there

    int getLengthOfDiffuser (int stage)
    {
        return stage;
    }

    int getLengthOfTankPart (int half, int part)
    {
        return 4 + 4 * half + part;
    }

    int getLengthOfTap (int side, int tap)
    {
        return 12 + 7 * side + tap;
    }

    double getPaperSamples (int length)
    {
        if (length < 4)
            return plateDiffuserSamples[length];

        if (length < 12)
            return tankSamples[(length - 4) / 4][(length - 4) % 4];

        return taps[(length - 12) / 7][(length - 12) % 7].samples;
    }

    // The plate's decay, measured: how long its sound below 1.5 kHz takes to fade by 60 dB (twice the time its energy takes
    // from -5 to -35 dB, as a room's is measured), over what its loop alone would give (its length once round, and the four
    // gains on the way: 3 x loopSeconds / (-4 log10 (gain))). Each row a Diffusion, from none to full in eighths; each
    // column a loop time, from a quarter of a second, each the square root of 2 times the one before, to 64 s. The allpass
    // filters hold the sound longer than the loop says, the more the more they smear and the shorter the loop time is
    // against their own ringing. Measured at 44.1 kHz at the paper's size, with the sway on; the tests measure the device
    // against its Decay at other sizes and sample rates.
    constexpr int numLoopTimes = 17, numDiffusions = 9;
    constexpr double firstLoopTime = 0.25;

    // clang-format off
    constexpr float decayRatios[numDiffusions][numLoopTimes] = {
        { 0.117f, 0.780f, 0.793f, 0.929f, 0.985f, 1.007f, 1.006f, 0.989f, 1.013f, 0.996f, 1.009f, 1.004f, 1.001f, 0.998f, 1.001f, 0.999f, 1.000f },
        { 0.510f, 0.854f, 0.805f, 0.952f, 0.985f, 1.007f, 1.006f, 0.998f, 1.013f, 1.005f, 1.007f, 1.006f, 1.003f, 1.002f, 1.003f, 1.003f, 1.003f },
        { 0.834f, 1.018f, 0.939f, 1.005f, 0.994f, 1.018f, 1.018f, 1.020f, 1.024f, 1.016f, 1.016f, 1.012f, 1.010f, 1.012f, 1.012f, 1.012f, 1.012f },
        { 1.264f, 1.112f, 1.094f, 1.070f, 1.031f, 1.048f, 1.041f, 1.040f, 1.038f, 1.028f, 1.035f, 1.025f, 1.027f, 1.027f, 1.024f, 1.021f, 1.022f },
        { 2.199f, 1.603f, 1.353f, 1.236f, 1.148f, 1.093f, 1.076f, 1.066f, 1.058f, 1.062f, 1.061f, 1.054f, 1.047f, 1.046f, 1.042f, 1.039f, 1.039f },
        { 2.291f, 1.711f, 1.479f, 1.326f, 1.217f, 1.132f, 1.103f, 1.088f, 1.084f, 1.083f, 1.081f, 1.076f, 1.068f, 1.065f, 1.060f, 1.058f, 1.055f },
        { 2.449f, 1.820f, 1.624f, 1.499f, 1.344f, 1.201f, 1.157f, 1.129f, 1.124f, 1.115f, 1.108f, 1.095f, 1.087f, 1.083f, 1.080f, 1.078f, 1.074f },
        { 2.595f, 1.975f, 1.850f, 1.773f, 1.537f, 1.315f, 1.238f, 1.196f, 1.181f, 1.170f, 1.152f, 1.132f, 1.121f, 1.112f, 1.110f, 1.108f, 1.108f },
        { 2.782f, 2.178f, 2.291f, 2.202f, 1.882f, 1.535f, 1.381f, 1.310f, 1.275f, 1.255f, 1.233f, 1.206f, 1.188f, 1.177f, 1.169f, 1.165f, 1.163f },
    };
    // clang-format on

    double getDecayRatio (double loopTime, double diffusion)
    {
        const auto column = std::clamp (2.0 * std::log2 (loopTime / firstLoopTime), 0.0, numLoopTimes - 1.0);
        const auto row = std::clamp (diffusion * (numDiffusions - 1.0), 0.0, numDiffusions - 1.0);
        const auto c = std::min ((int) column, numLoopTimes - 2), r = std::min ((int) row, numDiffusions - 2);
        const auto along = column - c, down = row - r;
        const auto above = decayRatios[r][c] + (decayRatios[r][c + 1] - decayRatios[r][c]) * along;
        const auto below = decayRatios[r + 1][c] + (decayRatios[r + 1][c + 1] - decayRatios[r + 1][c]) * along;
        return above + (below - above) * down;
    }

    // The loop time whose measured decay is the one asked for: the longer the loop time, the longer the decay, so halving
    // the range finds it.
    double findLoopTime (double loopDecay, double diffusion)
    {
        auto low = std::log (0.02), high = std::log (400.0);

        for (int step = 0; step < 36; ++step)
        {
            const auto middle = 0.5 * (low + high);
            const auto time = std::exp (middle);
            (time * getDecayRatio (time, diffusion) < loopDecay ? low : high) = middle;
        }

        return std::exp (0.5 * (low + high));
    }

    double getTankGain (double loopTime)
    {
        return std::pow (10.0, -0.75 * loopSeconds / loopTime);
    }
} // namespace

const DeviceInfo Reverb::info { .typeID = typeID,
                                .presetFolder = "Reverb",
                                .name = words::name,
                                .kind = DeviceKind::effect,
                                .family = DeviceFamily::space,
                                .parameters = parameters };

Reverb::Mode Reverb::getMode (std::span<const float> values)
{
    return choice<Mode> (values, mode, (int) impulse + 1);
}

impulse::Source Reverb::getSource (std::span<const float> values)
{
    return choice<impulse::Source> (values, source, (int) impulse::Source::gate + 1);
}

void Reverb::takeValuesBeforePrepare (std::span<const float> values)
{
    impulseWanted = values.size() >= (size_t) numParameters && getMode (values) == impulse;
}

Reverb::PlateSetting Reverb::getPlateSetting (std::span<const float> values)
{
    const auto seconds = (double) values[decay];
    PlateSetting setting;

    // As large as the Size says, but no larger than its sound can fade in.
    setting.scale = std::min (largestPlate * (smallest + (1.0 - smallest) * (double) values[size]), seconds / shortestLoopDecay);
    const auto loopDecay = seconds / setting.scale; // the decay a plate of the paper's size would need, to sound the same

    // As smeared as the Diffusion says, but no allpass filter rings longer than the tail: the longest of them fades by 60 dB
    // in 3 x its length / -log10 (its gain).
    const auto mostGain = std::pow (10.0, -3.0 * longestAllpassSeconds / loopDecay);
    const auto mostDiffusion = mostGain <= (double) tankGain2
                                   ? 0.5 * mostGain / (double) tankGain2
                                   : 0.5 + 0.5 * (mostGain - (double) tankGain2) / (double) (fullGain - tankGain2);
    setting.diffusion = std::clamp (std::min ((double) values[diffusion], mostDiffusion), 0.0, 1.0);
    setting.gain = getTankGain (findLoopTime (loopDecay, setting.diffusion));
    return setting;
}

double Reverb::getPlateSize (double scale)
{
    return std::clamp ((scale / largestPlate - smallest) / (1.0 - smallest), 0.0, 1.0);
}

double Reverb::getDecayAt (std::span<const float> values, double frequency, double sampleRate)
{
    std::int64_t lineUpdates = 0;
    return getDecayAt (values, frequency, sampleRate, lineUpdates);
}

double Reverb::getDecayAt (std::span<const float> values, double frequency, double sampleRate, std::int64_t& lineUpdates)
{
    const auto kind = getMode (values);
    const auto isPlate = kind == plate;

    // The Impulse space doesn't damp: as long at every pitch as the response its Decay makes.
    if (kind == impulse)
        return std::min ((double) values[decay], impulse::longestSeconds);

    const auto c = getDampingCoefficient (values[damping] * (isPlate ? plateDampingShare : 1.0), sampleRate);
    const auto magnitude = getDampingMagnitude (c, frequency, sampleRate);

    if (isPlate)
    {
        // Once round the tank: four gains and two dampings. The loop time that would give alone, and what the table makes
        // of it.
        const auto setting = getPlateSetting (values);
        const auto loopTime = -0.75 * loopSeconds / std::log10 (std::min (0.9999, setting.gain * std::sqrt (magnitude)));
        return setting.scale * loopTime * getDecayRatio (loopTime, setting.diffusion);
    }

    // Each line's pass at this frequency: how much of its energy it keeps, its loss's (worked out for its pass at low
    // frequencies) and its own damping's at this frequency, and how long it takes, its damping's delay there included.
    const auto passAt = [&values, frequency, sampleRate] (double lineSamples, double lineDamping, double swayDepthMilliseconds)
    {
        const auto omega = juce::MathConstants<double>::twoPi * std::min (frequency, 0.5 * sampleRate) / sampleRate;
        const auto lowPass = getPassSamples (lineSamples, lineDamping, sampleRate, swayDepthMilliseconds);
        const auto loss = std::pow (10.0, -3.0 * lowPass / ((double) values[decay] * sampleRate));
        const auto magnitudeHere = getDampingMagnitude (lineDamping, frequency, sampleRate);

        // The one-pole's group delay at this frequency: (1 - c) / c at 0 Hz, for a = 1 - c.
        const auto a = 1.0 - lineDamping;
        const auto delay = (a * std::cos (omega) - a * a) / (1.0 - 2.0 * a * std::cos (omega) + a * a);
        return std::pair { loss * loss * magnitudeHere * magnitudeHere,
                           (lowPass - (1.0 - lineDamping) / lineDamping + delay) / sampleRate };
    };

    if (kind == hall)
    {
        // The hall as it plays, as energies: what a line takes in comes out a pass later and as its allpass filter holds it
        // (getAllpassHolding()), as much as its loss and its damping at this frequency keep, and the Hadamard matrix shares
        // that out to every line alike, a sixteenth to each. So the energy going into the lines, x (t) = mean over the lines of
        // what each keeps of x a pass and its allpass's holding before, fades as exp (-s t) for the s at which the mean of kept
        // holding (s) exp (s pass) is 1: found by halves, from no fading up to the fastest line's own rate (or, sooner, where an
        // allpass would hold its sound for ever). Where the lines fade as fast a second, as in the lows, it is their rate, and
        // the decay is as set.
        constexpr int n = numHallLines;
        const auto seconds = (double) values[decay];
        const auto fading = 6.0 * std::log (10.0) / seconds; // the energy's rate, as set
        std::array<double, n> lengths {}, kept {}, passSeconds {}, allpassSeconds {}, gains {};
        auto meanSamples = 0.0, high = 0.0;

        for (int line = 0; line < n; ++line)
        {
            lengths[(size_t) line] = getHallLineSamples (line, values[size], sampleRate);
            meanSamples += lengths[(size_t) line] / n;
        }

        const auto held = [&] (size_t line, double s) { return getAllpassHolding (gains[line], allpassSeconds[line], s); };
        auto endless = 1.0e9;

        for (size_t line = 0; line < (size_t) n; ++line)
        {
            allpassSeconds[line] = getHallLoopSamples ((int) line, sampleRate) / sampleRate;
            gains[line] = getHallLoopGain (values[diffusion], allpassSeconds[line], seconds);
            std::tie (kept[line], passSeconds[line]) =
                passAt (lengths[line], getHallLineDamping (c, lengths[line] / meanSamples), hallSwayMilliseconds);
            kept[line] /= held (line, fading);
            high = std::max (high, -std::log (std::max (kept[line], 1.0e-300)) / passSeconds[line]);

            if (gains[line] > 0.0)
                endless = std::min (endless, -2.0 * std::log (gains[line]) / allpassSeconds[line]);
        }

        const auto meanKept = [&] (double s)
        {
            auto sum = 0.0;

            for (size_t line = 0; line < (size_t) n; ++line)
                sum += kept[line] * held (line, s) * std::exp (s * passSeconds[line]);

            lineUpdates += n;
            return sum / n;
        };

        auto low = 0.0;
        high = std::min (high, endless * (1.0 - 1.0e-9));

        for (int step = 0; step < 48 && high - low > 1.0e-6 * high; ++step)
        {
            const auto middle = 0.5 * (low + high);
            (meanKept (middle) < 1.0 ? low : high) = middle;
        }

        const auto s = 0.5 * (low + high);
        return s > 0.0 ? 6.0 * std::log (10.0) / s : seconds;
    }

    // The room as it plays, as energies: each line passes on what it holds at its pass's rate, keeping what its loss and its
    // damping leave, and the Householder matrix shares that out, (1 - 2/N)^2 of it back into the same line and (2/N)^2 into
    // each other; what comes out is what the lines pass on. Its decay is the slope of the energy decay curve of what comes out
    // from 5 to 25 dB down, as a room's is measured (ISO 3382): the lines that damp less keep much of their energy to
    // themselves, so the room rings longer than the average of its lines would. With the damping knob's coefficient taken for
    // every line, as if each had it, the curve was 19 % long at 300 Hz at 1 kHz's damping in the smallest room (and 19 %
    // short at 1 kHz): a line's own is scaled by its length, and the long lines damp much more.
    std::array<double, numLines> lengths {}, passSeconds {}, kept {};
    auto meanSamples = 0.0;

    for (int line = 0; line < numLines; ++line)
    {
        lengths[(size_t) line] = getLineSamples (line, values[size], sampleRate);
        meanSamples += lengths[(size_t) line] / numLines;
    }

    auto shortestPass = 1.0e9;

    for (size_t line = 0; line < (size_t) numLines; ++line)
    {
        std::tie (kept[line], passSeconds[line]) =
            passAt (lengths[line], getLineDamping (c, lengths[line] / meanSamples), modulationMilliseconds);
        shortestPass = std::min (shortestPass, passSeconds[line]);
    }

    // The energy's flow over a step of a quarter of the shortest pass: each line keeps what its loss and damping leave of it
    // over the step, less what leaves it (its share of the step's pass), which the matrix shares out. As a matrix, by the line
    // it flows into and the line it flows from: what each keeps to itself on its diagonal, and toOther of what leaves each
    // in every line.
    constexpr int n = numLines;
    constexpr double toSelf = (1.0 - 2.0 / n) * (1.0 - 2.0 / n), toOther = (2.0 / n) * (2.0 / n);
    const auto step = 0.25 * shortestPass;
    double keeps[n] {}, out[n] {}; // of each line's energy at a step's start: what it keeps to itself, and what comes out

    for (int line = 0; line < n; ++line)
    {
        const auto share = step / passSeconds[(size_t) line];
        const auto fading = std::pow (kept[(size_t) line], share);
        out[line] = fading * std::min (1.0, share);
        keeps[line] = fading - out[line] + (toSelf - toOther) * out[line];
    }

    // What is yet to come out, all steps on, of each line's energy: what comes out over a step, and what is yet to come out of
    // what the step leaves, remaining = out + flow^T remaining. For a flow made so, remaining = z / (1 - toOther sum (z)), for
    // z = out / (1 - keeps): every line loses some of its energy on each step, so neither is ever 0.
    double remaining[n] {};
    auto shared = 0.0;

    for (int line = 0; line < n; ++line)
    {
        remaining[line] = out[line] / (1.0 - keeps[line]);
        shared += toOther * remaining[line];
    }

    for (auto& each : remaining)
        each /= 1.0 - shared;

    lineUpdates += 2 * n;
    const auto remainingIn = [&remaining] (const double (&held)[n])
    {
        auto sum = 0.0;

        for (int line = 0; line < n; ++line)
            sum += remaining[line] * held[line];

        return sum;
    };

    // The flow over 1, 2, 4... steps, until so many take the curve past 25 dB down: a room's takes at most a few thousand.
    constexpr int mostPowers = 20;
    constexpr double levels[] = { -5.0, -10.0, -15.0, -20.0, -25.0 }; // in decibels, where the curve is timed
    double powers[mostPowers][n][n] {};

    for (int to = 0; to < n; ++to)
        for (int from = 0; from < n; ++from)
            powers[0][to][from] = (to == from ? keeps[from] : 0.0) + toOther * out[from];

    const auto apply = [&lineUpdates] (const double (&by)[n][n], const double (&held)[n], double (&next)[n])
    {
        for (int to = 0; to < n; ++to)
        {
            auto sum = 0.0;

            for (int from = 0; from < n; ++from)
                sum += by[to][from] * held[from];

            next[to] = sum;
        }

        lineUpdates += n;
    };

    double start[n], held[n], next[n];
    std::fill (std::begin (start), std::end (start), 1.0);
    const auto total = remainingIn (start), lowest = total * std::pow (10.0, 0.1 * levels[std::size (levels) - 1]);
    int top = 0;

    for (;;)
    {
        apply (powers[top], start, next);

        if (remainingIn (next) < lowest)
            break;

        if (++top == mostPowers)
            return (double) values[decay];

        const auto& half = powers[top - 1];
        auto& power = powers[top];

        for (int to = 0; to < n; ++to)
            for (int through = 0; through < n; ++through)
                for (int from = 0; from < n; ++from)
                    power[to][from] += half[to][through] * half[through][from];

        lineUpdates += n * n;
    }

    // When the curve passes each level: the last step it is above it, found by halves, and where it crosses within the next,
    // its decibels taken as falling straight over it. The decay is the slope of the line that fits them best.
    std::copy (std::begin (start), std::end (start), std::begin (held));
    std::int64_t steps = 0;
    auto sumT = 0.0, sumD = 0.0, sumTT = 0.0, sumTD = 0.0;

    for (const auto level : levels)
    {
        const auto wanted = total * std::pow (10.0, 0.1 * level);

        for (auto power = top; power >= 0; --power)
        {
            apply (powers[power], held, next);

            if (remainingIn (next) >= wanted)
            {
                std::copy (std::begin (next), std::end (next), std::begin (held));
                steps += std::int64_t { 1 } << power;
            }
        }

        const auto before = remainingIn (held);
        apply (powers[0], held, next);
        const auto after = remainingIn (next);
        const auto within = after > 0.0 && before > after ? std::log (before / wanted) / std::log (before / after) : 0.0;
        const auto t = ((double) steps + std::clamp (within, 0.0, 1.0)) * step;
        sumT += t;
        sumD += level;
        sumTT += t * t;
        sumTD += t * level;
    }

    constexpr auto points = (double) std::size (levels);
    const auto spread = points * sumTT - sumT * sumT;
    const auto slope = spread > 0.0 ? (points * sumTD - sumT * sumD) / spread : 0.0;
    return slope < 0.0 ? -60.0 / slope : (double) values[decay];
}

void Reverb::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate;
    smoothing = (float) (1.0 - std::exp (-1.0 / (smoothingSeconds * sampleRate)));
    modeStep = (float) (1.0 / (modeFadeSeconds * sampleRate));
    gentleStep = (float) (1.0 / (slopeFadeSeconds * sampleRate));
    const auto modulationDepth = modulationMilliseconds * 0.001 * sampleRate;

    for (int line = 0; line < numLines; ++line)
    {
        lines[(size_t) line].prepare ((int) std::ceil (getLineSamples (line, 1.0f, sampleRate) + 2.0 * modulationDepth) + 2);
        phaseSteps[(size_t) line] = (float) (modulationHertz[line] / sampleRate);
    }

    for (auto& line : predelays)
        line.prepare ((int) std::ceil (0.001 * parameters[predelay].maximum * sampleRate) + 2);

    for (size_t side = 0; side < 2; ++side)
    {
        for (size_t stage = 0; stage < (size_t) numDiffusers; ++stage)
        {
            auto& allpass = diffusers[side][stage];
            allpass.length =
                std::max (1, (int) std::lround (diffuserMilliseconds[stage] * 0.001 * sampleRate * (side == 0 ? 1.0 : rightSpread)));
            allpass.gain = inputGains[stage];
            allpass.line.prepare (allpass.length);
        }
    }

    // The hall's, as the room's.
    const auto hallSway = hallSwayMilliseconds * 0.001 * sampleRate;

    for (int line = 0; line < numHallLines; ++line)
    {
        hallLines[(size_t) line].prepare ((int) std::ceil (getHallLineSamples (line, 1.0f, sampleRate) + 2.0 * hallSway) + 2);
        hallLoopLengths[(size_t) line] = getHallLoopSamples (line, sampleRate);
        hallLoops[(size_t) line].prepare (hallLoopLengths[(size_t) line]);
        hallPhaseSteps[(size_t) line] = (std::uint32_t) std::llround (hallSwayHertz[line] / sampleRate * turn);
    }

    for (size_t side = 0; side < 2; ++side)
    {
        for (size_t stage = 0; stage < (size_t) numHallDiffusers; ++stage)
        {
            auto& allpass = hallDiffusers[side][stage];
            allpass.length =
                std::max (1, (int) std::lround (hallDiffuserMilliseconds[stage] * 0.001 * sampleRate * (side == 0 ? 1.0 : rightSpread)));
            allpass.gain = hallInputGains[stage];
            allpass.line.prepare (allpass.length);
        }
    }

    // The plate's lines, each long enough for the largest plate, and the swaying ones for their sway.
    plateSway = (float) (swayMilliseconds * 0.001 * sampleRate);
    platePhaseStep = (float) (swayHertz / sampleRate);
    const auto longest = [this] (double paperSamples)
    { return (int) std::ceil (paperSamples * sampleRate / paperRate * largestPlate + (double) plateSway) + 4; };

    for (size_t stage = 0; stage < (size_t) numDiffusers; ++stage)
        plateDiffusers[stage].prepare (longest (plateDiffuserSamples[stage]));

    for (size_t half = 0; half < 2; ++half)
        for (size_t part = 0; part < (size_t) numTankParts; ++part)
            tank[half][part].prepare (longest (tankSamples[half][part]));

    impulseSpace.prepare (sampleRate, impulseWanted);
    reset();
}

void Reverb::reset()
{
    for (auto& line : predelays)
        line.reset();

    for (auto& filter : lowCuts)
        filter.reset();

    for (auto& filter : highCuts)
        filter.reset();

    gentleCuts.fill (0.0f);
    gentleShare = -1.0f;
    resetRoom();
    resetHall();
    resetPlate();
    resetImpulse();
    playing = -1;
    modeLevel = 1.0f;
}

void Reverb::resetImpulse()
{
    impulseSpace.reset();
    impulseStarted = false;
}

void Reverb::resetRoom()
{
    for (auto& line : lines)
        line.reset();

    for (auto& side : diffusers)
        for (auto& allpass : side)
            allpass.line.reset();

    damped.fill (0.0f);

    // The same starting points every time, so that a render comes out the same.
    dsp::Random random (modulationSeed);

    for (auto& phase : phases)
        phase = random.nextUnipolar();

    shownSize = -1.0f;
}

void Reverb::resetHall()
{
    for (auto& line : hallLines)
        line.reset();

    for (auto& line : hallLoops)
        line.reset();

    for (auto& side : hallDiffusers)
        for (auto& allpass : side)
            allpass.line.reset();

    hallDamped.fill (0.0f);
    hallStarted = false;

    // The same starting points every time, so that a render comes out the same: the first sample takes the first line of
    // each sway from its starting point.
    dsp::Random random (hallSwaySeed);
    const auto depth = (float) (hallSwayMilliseconds * 0.001 * sampleRate);

    for (size_t line = 0; line < (size_t) numHallLines; ++line)
    {
        hallPhases[line] = random.nextInt();
        hallSwayTo[line] = getSway (hallPhases[line], depth);
    }

    hallGridAt = 0;
    hallFollowsSong = false;
    shownSize = -1.0f;
}

void Reverb::resetPlate()
{
    for (auto& line : plateDiffusers)
        line.reset();

    for (auto& half : tank)
        for (auto& line : half)
            line.reset();

    tankDamped.fill (0.0f);
    platePhase = 0.0f; // the same sway every time
    plateStarted = false;
}

double Reverb::getTailSeconds() const
{
    return (double) tailSeconds.load (std::memory_order_relaxed);
}

Reverb::Output Reverb::makeOutput (std::span<const float> values) const
{
    Output output;
    output.lowCut = dsp::makeFilter (dsp::FilterShape::highPass, values[lowCut], sampleRate, 0.70710678);
    output.cutsHigh = values[highCut] < highCutOff;
    output.highCut = dsp::makeFilter (dsp::FilterShape::lowPass, values[highCut], sampleRate, 0.70710678);
    output.isGentle = choice<int> (values, highCutSlope) == 0;
    output.gentle = (float) getDampingCoefficient (values[highCut], sampleRate);
    output.spread = values[width];
    return output;
}

// The way out: as wide as the width, without rumble, and without the treble above the high cut.
inline void Reverb::putOut (float& left, float& right, const Output& output, float gain) noexcept
{
    const auto mid = 0.5f * (left + right), sideways = 0.5f * (left - right) * output.spread;
    left = lowCuts[0].process ((mid + sideways) * gain, output.lowCut);
    right = lowCuts[1].process ((mid - sideways) * gain, output.lowCut);

    // Both slopes' filters run while it cuts, and a slope changed glides from one's sound to the other's.
    if (output.cutsHigh)
    {
        const auto steepLeft = highCuts[0].process (left, output.highCut), steepRight = highCuts[1].process (right, output.highCut);
        const auto gentleLeft = gentleCuts[0] += (left - gentleCuts[0]) * output.gentle;
        const auto gentleRight = gentleCuts[1] += (right - gentleCuts[1]) * output.gentle;
        gentleShare = output.isGentle ? std::min (1.0f, gentleShare + gentleStep) : std::max (0.0f, gentleShare - gentleStep);

        if (gentleShare <= 0.0f)
        {
            left = steepLeft;
            right = steepRight;
        }
        else if (gentleShare >= 1.0f)
        {
            left = gentleLeft;
            right = gentleRight;
        }
        else
        {
            left = steepLeft + (gentleLeft - steepLeft) * gentleShare;
            right = steepRight + (gentleRight - steepRight) * gentleShare;
        }
    }
}

Played Reverb::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    silenceWhatIsNotSound (block);
    const auto& values = block.parameters;
    const auto numChannels = std::min (block.numChannels, 2);

    if (numChannels == 0)
        return { .tailSeconds = getTailSeconds() };

    tailSeconds.store (values[decay] + values[predelay] * 0.001f, std::memory_order_relaxed);

    if (gentleShare < 0.0f)
        gentleShare = choice<int> (values, highCutSlope) == 0 ? 1.0f : 0.0f; // the slope it starts with, at once

    // The mode that plays: the one asked for, once the one before it has faded out; it starts empty.
    const auto wanted = (int) getMode (values);

    if (playing < 0)
    {
        playing = wanted;
    }
    else if (playing != wanted && modeLevel <= 0.0f)
    {
        playing = wanted;

        if (playing == plate)
            resetPlate();
        else if (playing == hall)
            resetHall();
        else if (playing == impulse)
            resetImpulse();
        else
            resetRoom();
    }

    // Out with one mode, then in with the other, each along a curve that starts and ends level, so that neither clicks. What
    // a mode is fed follows the curve too: a sound cut in at full level would be a click of its own, which it would then
    // reverberate; and a mode asked for again as it fades out comes back from where it was.
    const auto curve = [] (float level) { return level * level * (3.0f - 2.0f * level); };
    const auto fades = playing != wanted || modeLevel < 1.0f;
    const auto step = playing != wanted ? -modeStep : modeStep;
    feedFrom = fades ? curve (modeLevel) : 1.0f;
    feedTo = fades ? curve (std::clamp (modeLevel + step * (float) block.numSamples, 0.0f, 1.0f)) : 1.0f;

    if (playing == plate)
        processPlate (block, numChannels);
    else if (playing == hall)
        processHall (block, numChannels);
    else if (playing == impulse)
        processImpulse (block, numChannels);
    else
        processRoom (block, numChannels);

    // The Impulse space's tail is its response's, which a render makes as it plays; another space wants none made.
    if (playing == impulse)
        tailSeconds.store ((float) impulseSpace.getSeconds() + values[predelay] * 0.001f, std::memory_order_relaxed);
    else
        impulseSpace.leave();

    if (fades)
    {
        for (int i = 0; i < block.numSamples; ++i)
        {
            modeLevel = std::clamp (modeLevel + step, 0.0f, 1.0f);
            const auto gain = curve (modeLevel);

            for (int channel = 0; channel < numChannels; ++channel)
                block.channels[channel][i] *= gain;
        }
    }

    return { .tailSeconds = getTailSeconds() };
}

void Reverb::processRoom (const ProcessContext& block, int numChannels)
{
    const auto& values = block.parameters;
    const auto decaySeconds = values[decay];
    const auto targetPredelay = (float) (values[predelay] * 0.001 * sampleRate);
    const auto dampingCoefficient = (float) getDampingCoefficient (values[damping], sampleRate);
    const auto output = makeOutput (values);
    const auto modulationDepth = (float) (modulationMilliseconds * 0.001 * sampleRate);

    if (shownSize < 0.0f)
    {
        shownSize = values[size];
        shownPredelay.jump (targetPredelay);
        shownDiffusion = values[diffusion];
    }

    // Each line's loss on each pass, so that every line fades by 60 dB over the decay time; worked out for the size at
    // the block's start, and for how long a pass takes (getPassSamples()). And its damping: as much treble lost on a pass as its
    // length is of the lines' mean, as its loss is (Jot and Chaigne, 1991), so that a short line, which goes round more often,
    // loses its treble no faster than a long one and the tail keeps its colour as it fades. Matched at the Nyquist frequency,
    // where a one-pole low-pass of coefficient c keeps c / (2 - c); the mean line's is the damping knob's, which getDecayAt()
    // draws.
    std::array<float, numLines> lengths {}, losses {}, dampings {};
    auto meanLength = 0.0f;

    for (int line = 0; line < numLines; ++line)
    {
        lengths[(size_t) line] = (float) getLineSamples (line, shownSize, sampleRate);
        meanLength += lengths[(size_t) line] / (float) numLines;
    }

    for (int line = 0; line < numLines; ++line)
    {
        dampings[(size_t) line] = (float) getLineDamping ((double) dampingCoefficient, (double) (lengths[(size_t) line] / meanLength));
        const auto pass = getPassSamples (lengths[(size_t) line], dampings[(size_t) line], sampleRate);
        losses[(size_t) line] = (float) std::pow (10.0, -3.0 * pass / (decaySeconds * sampleRate));
    }

    const auto sizeStep = (values[size] - shownSize) * std::min (1.0f, smoothing * (float) block.numSamples);
    const auto lengthScale = [] (float shown) { return (float) (smallest + (1.0 - smallest) * shown); };
    const auto startScale = lengthScale (shownSize), endScale = lengthScale (shownSize + sizeStep);
    shownSize += sizeStep;

    // How far the allpass filters smear what comes in: the Diffusion, gliding to where it was turned over the block.
    const auto diffusionFrom = shownDiffusion, diffusionTo = values[diffusion];
    const auto diffusionMoves = ! juce::exactlyEqual (diffusionFrom, diffusionTo);
    shownDiffusion = diffusionTo;
    const auto setDiffusion = [this] (float amount)
    {
        for (auto& side : diffusers)
            for (size_t stage = 0; stage < (size_t) numDiffusers; ++stage)
                side[stage].gain = getAllpassGain (inputGains[stage], amount);
    };
    setDiffusion (diffusionFrom);

    for (int i = 0; i < block.numSamples; ++i)
    {
        const auto along = (float) (i + 1) / (float) block.numSamples;

        if (diffusionMoves)
            setDiffusion (diffusionFrom + (diffusionTo - diffusionFrom) * along);

        // In: delayed, then smeared, each side on its own.
        shownPredelay.step (targetPredelay, smoothing);
        const auto feed = feedFrom + (feedTo - feedFrom) * along;
        std::array<float, 2> in {};

        for (size_t side = 0; side < 2; ++side)
        {
            const auto sample = block.channels[std::min ((int) side, numChannels - 1)][i];
            auto& line = predelays[side];
            line.push (sample);
            auto diffused = line.read (shownPredelay.value) * feed;

            for (auto& allpass : diffusers[side])
                diffused = allpass.process (diffused);

            in[side] = diffused;
        }

        // The network: each line's output, modulated, damped and faded, mixed into every line's input.
        const auto scale = startScale + (endScale - startScale) * along;
        std::array<float, numLines> out {};
        auto sum = 0.0f;

        for (size_t line = 0; line < (size_t) numLines; ++line)
        {
            auto& phase = phases[line];
            phase += phaseSteps[line];
            phase -= std::floor (phase);

            // Read before this sample goes in: one less back from the last one in.
            const auto delay = lengths[line] / startScale * scale + modulationDepth * (1.0f + dsp::sineOfPhase (phase));
            auto& smooth = damped[line];
            smooth += (lines[line].read (delay - 1.0f) - smooth) * dampings[line];
            out[line] = smooth * losses[line];
            sum += out[line];
        }

        // A Householder matrix: each line gets its own output less a quarter of them all, which keeps the energy.
        const auto shared = sum * (2.0f / (float) numLines);
        auto left = 0.0f, right = 0.0f;

        for (size_t line = 0; line < (size_t) numLines; ++line)
        {
            lines[line].push (out[line] - shared + in[line % 2] * lineScale);
            left += leftSigns[line] * out[line];
            right += rightSigns[line] * out[line];
        }

        putOut (left, right, output, outputGain);
        block.channels[0][i] = left;

        if (numChannels > 1)
            block.channels[1][i] = right;
    }
}

// The hall: the room's way, with its sixteen lines, its six allpass filters in, and the Hadamard matrix between the lines.
void Reverb::processHall (const ProcessContext& block, int numChannels)
{
    const auto& values = block.parameters;
    const auto decaySeconds = values[decay];
    const auto targetPredelay = (float) (values[predelay] * 0.001 * sampleRate);
    const auto dampingCoefficient = (float) getDampingCoefficient (values[damping], sampleRate);
    const auto output = makeOutput (values);
    const auto swayDepth = (float) (hallSwayMilliseconds * 0.001 * sampleRate);
    constexpr auto gridShare = 1.0f / (float) swayGrid;

    if (shownSize < 0.0f)
    {
        shownSize = values[size];
        shownPredelay.jump (targetPredelay);
        shownDiffusion = values[diffusion];
    }

    // The sways run on with the song: a block later than the last one ended, as the song plays (its runner let it sleep on
    // silence), moves them on as far as the samples it missed, so that live playback and a render, which never sleeps, sway
    // alike after a sleep: their phases are whole numbers, and the points they move between where the render's are. Its lines
    // are silent by then: it sleeps only after its tail. Stopped, or the song gone round a loop (a block earlier than the last
    // one ended), they run on as they are.
    if (block.isPlaying)
    {
        if (hallFollowsSong && block.songSample > hallNextSongSample)
        {
            const auto missed = block.songSample - hallNextSongSample;
            const auto points = (hallGridAt + missed + swayGrid - 1) / swayGrid - (hallGridAt + swayGrid - 1) / swayGrid;

            if (points > 0)
            {
                for (size_t line = 0; line < (size_t) numHallLines; ++line)
                {
                    const auto gridStep = (std::uint32_t) swayGrid * hallPhaseSteps[line];
                    hallPhases[line] += (std::uint32_t) ((std::uint64_t) points * gridStep);
                    hallSwayFrom[line] = getSway (hallPhases[line] - gridStep, swayDepth);
                    hallSwayTo[line] = getSway (hallPhases[line], swayDepth);
                }
            }

            hallGridAt = (int) ((hallGridAt + missed) % swayGrid);
        }

        hallFollowsSong = true;
        hallNextSongSample = block.songSample + block.numSamples;
    }
    else
    {
        hallFollowsSong = false;
    }

    // Each line's loss and damping, as the room's (processRoom()), but each line's damping takes as much a second as every
    // other's below the damping frequency (getHallLineDamping()), and its loss gives back what its allpass filter holds of
    // the sound (getAllpassHolding()).
    std::array<float, numHallLines> lengths {}, losses {}, dampings {}, loopGains {};
    auto meanLength = 0.0f;

    for (int line = 0; line < numHallLines; ++line)
    {
        lengths[(size_t) line] = (float) getHallLineSamples (line, shownSize, sampleRate);
        meanLength += lengths[(size_t) line] / (float) numHallLines;
    }

    const auto fading = 6.0 * std::log (10.0) / (double) decaySeconds;

    for (int line = 0; line < numHallLines; ++line)
    {
        const auto allpassSeconds = hallLoopLengths[(size_t) line] / sampleRate;
        loopGains[(size_t) line] = (float) getHallLoopGain (values[diffusion], allpassSeconds, decaySeconds);
        dampings[(size_t) line] = (float) getHallLineDamping ((double) dampingCoefficient, (double) (lengths[(size_t) line] / meanLength));
        const auto pass = getPassSamples (lengths[(size_t) line], dampings[(size_t) line], sampleRate, hallSwayMilliseconds);
        losses[(size_t) line] = (float) (std::pow (10.0, -3.0 * pass / (decaySeconds * sampleRate))
                                         / std::sqrt (getAllpassHolding (loopGains[(size_t) line], allpassSeconds, fading)));
    }

    // The losses, the dampings and the allpass filters' gains glide over the block from where the last one left them, so that
    // a decay, a size or a diffusion changed doesn't step the sound.
    if (! hallStarted)
    {
        hallLosses = losses;
        hallDampings = dampings;
        hallLoopGains = loopGains;
        hallStarted = true;
    }

    std::array<float, numHallLines> lossSteps {}, dampingSteps {}, loopGainSteps {};
    auto glides = false;

    for (size_t line = 0; line < (size_t) numHallLines; ++line)
    {
        lossSteps[line] = (losses[line] - hallLosses[line]) / (float) block.numSamples;
        dampingSteps[line] = (dampings[line] - hallDampings[line]) / (float) block.numSamples;
        loopGainSteps[line] = (loopGains[line] - hallLoopGains[line]) / (float) block.numSamples;
        glides = glides || ! juce::exactlyEqual (losses[line], hallLosses[line])
                 || ! juce::exactlyEqual (dampings[line], hallDampings[line])
                 || ! juce::exactlyEqual (loopGains[line], hallLoopGains[line]);
    }

    const auto sizeStep = (values[size] - shownSize) * std::min (1.0f, smoothing * (float) block.numSamples);
    const auto lengthScale = [] (float shown) { return (float) (hallSmallest + (1.0 - hallSmallest) * shown); };
    const auto startScale = lengthScale (shownSize), endScale = lengthScale (shownSize + sizeStep);
    shownSize += sizeStep;

    const auto diffusionFrom = shownDiffusion, diffusionTo = values[diffusion];
    const auto diffusionMoves = ! juce::exactlyEqual (diffusionFrom, diffusionTo);
    shownDiffusion = diffusionTo;
    const auto setDiffusion = [this] (float amount)
    {
        for (auto& side : hallDiffusers)
            for (size_t stage = 0; stage < (size_t) numHallDiffusers; ++stage)
                side[stage].gain = getAllpassGain (hallInputGains[stage], amount);
    };
    setDiffusion (diffusionFrom);

    for (int i = 0; i < block.numSamples; ++i)
    {
        const auto along = (float) (i + 1) / (float) block.numSamples;

        if (diffusionMoves)
            setDiffusion (diffusionFrom + (diffusionTo - diffusionFrom) * along);

        // In: delayed, then smeared, each side on its own.
        shownPredelay.step (targetPredelay, smoothing);
        const auto feed = feedFrom + (feedTo - feedFrom) * along;
        std::array<float, 2> in {};

        for (size_t side = 0; side < 2; ++side)
        {
            const auto sample = block.channels[std::min ((int) side, numChannels - 1)][i];
            auto& line = predelays[side];
            line.push (sample);
            auto diffused = line.read (shownPredelay.value) * feed;

            for (auto& allpass : hallDiffusers[side])
                diffused = allpass.process (diffused);

            in[side] = diffused * hallLineScale;
        }

        // The sways: on to the next point of each sine every swayGrid samples.
        if (hallGridAt == 0)
        {
            for (size_t line = 0; line < (size_t) numHallLines; ++line)
            {
                hallSwayFrom[line] = hallSwayTo[line];
                hallPhases[line] += (std::uint32_t) swayGrid * hallPhaseSteps[line];
                hallSwayTo[line] = getSway (hallPhases[line], swayDepth);
            }
        }

        const auto swayAlong = (float) hallGridAt * gridShare;
        hallGridAt = (hallGridAt + 1) % swayGrid;

        if (glides)
        {
            const auto last = i + 1 == block.numSamples;

            for (size_t line = 0; line < (size_t) numHallLines; ++line)
            {
                hallLosses[line] = last ? losses[line] : hallLosses[line] + lossSteps[line];
                hallDampings[line] = last ? dampings[line] : hallDampings[line] + dampingSteps[line];
                hallLoopGains[line] = last ? loopGains[line] : hallLoopGains[line] + loopGainSteps[line];
            }
        }

        // The network: each line's output, swayed, damped and faded, which each side hears through its pattern of signs;
        // then through the allpass filter in its loop, and shared out to every line by the Hadamard matrix. The sides hear
        // each line before its allpass filter, so that a hit comes out of each line as soon as it has gone through it once.
        const auto scale = startScale + (endScale - startScale) * along;
        std::array<float, numHallLines> out {};
        auto left = 0.0f, right = 0.0f;

        for (size_t line = 0; line < (size_t) numHallLines; ++line)
        {
            const auto sway = hallSwayFrom[line] + (hallSwayTo[line] - hallSwayFrom[line]) * swayAlong;
            const auto delay = lengths[line] / startScale * scale + sway;
            auto& smooth = hallDamped[line];
            smooth += (hallLines[line].read (delay - 1.0f) - smooth) * hallDampings[line];
            const auto heard = smooth * hallLosses[line];
            left += hallLeftSigns[line] * heard;
            right += hallRightSigns[line] * heard;

            auto& loop = hallLoops[line];
            const auto gain = hallLoopGains[line];
            const auto held = loop.read (hallLoopLengths[line] - 1);
            out[line] = held - gain * heard;
            loop.push (heard + gain * out[line]);
        }

        mixHadamard (out);

        for (size_t line = 0; line < (size_t) numHallLines; ++line)
            hallLines[line].push (out[line] + hallInSigns[line] * in[line % 2]);

        putOut (left, right, output, hallOutputGain);
        block.channels[0][i] = left;

        if (numChannels > 1)
            block.channels[1][i] = right;
    }
}

template <bool glides>
void Reverb::playPlate (const ProcessContext& block, int numChannels, const PlateValues& from, const PlateValues& to,
                        const std::array<float, numPlateLengths>& lengthSteps)
{
    const auto& values = block.parameters;
    const auto targetPredelay = (float) (values[predelay] * 0.001 * sampleRate);
    const auto output = makeOutput (values);
    auto& lengths = plateLengths;
    std::array<int, numPlateLengths> whole {};

    for (size_t length = 0; length < (size_t) numPlateLengths; ++length)
        whole[length] = (int) lengths[length];

    // A line's sample from as far back as one of the lengths says, before this sample is pushed (so one less back); and a
    // tap's, after.
    const auto back = [&] (const dsp::DelayLine& line, int length)
    {
        if constexpr (glides)
            return line.read (lengths[(size_t) length] - 1.0f);
        else
            return line.read (whole[(size_t) length] - 1);
    };
    const auto tapped = [&] (const dsp::DelayLine& line, int length)
    {
        if constexpr (glides)
            return line.read (lengths[(size_t) length]);
        else
            return line.read (whole[(size_t) length]);
    };

    for (int i = 0; i < block.numSamples; ++i)
    {
        const auto along = (float) (i + 1) / (float) block.numSamples;
        const auto gain = from.gain + (to.gain - from.gain) * along;
        const auto dampingNow = from.damping + (to.damping - from.damping) * along;
        const std::array inputGain { from.input1 + (to.input1 - from.input1) * along, from.input2 + (to.input2 - from.input2) * along };
        const auto tank1 = from.tank1 + (to.tank1 - from.tank1) * along;
        const auto tank2 = from.tank2 + (to.tank2 - from.tank2) * along;

        if constexpr (glides)
            for (size_t length = 0; length < (size_t) numPlateLengths; ++length)
                lengths[length] += lengthSteps[length];

        // In: both sides as one, as a plate has one driver; delayed, then smeared by four allpass filters.
        shownPredelay.step (targetPredelay, smoothing);
        auto in = 0.0f;

        for (size_t side = 0; side < 2; ++side)
        {
            auto& line = predelays[side];
            line.push (block.channels[std::min ((int) side, numChannels - 1)][i]);
            in += line.read (shownPredelay.value);
        }

        in *= 0.5f * (feedFrom + (feedTo - feedFrom) * along);

        for (int stage = 0; stage < numDiffusers; ++stage)
        {
            auto& line = plateDiffusers[(size_t) stage];
            const auto k = inputGain[(size_t) stage / 2];
            const auto delayed = back (line, getLengthOfDiffuser (stage));
            const auto fed = in - k * delayed;
            line.push (fed);
            in = delayed + k * fed;
        }

        // The tank: each half takes what came in and what the other half ends with, faded.
        platePhase += platePhaseStep;
        platePhase -= std::floor (platePhase);
        const std::array ends { back (tank[0][3], getLengthOfTankPart (0, 3)), back (tank[1][3], getLengthOfTankPart (1, 3)) };

        for (int half = 0; half < 2; ++half)
        {
            auto& parts = tank[(size_t) half];

            // The allpass filter whose length sways, its gain's sign turned (the paper's "note sign"), a quarter turn from
            // the other half's.
            const auto sway = plateSway * dsp::sineOfPhase (platePhase + (half == 0 ? 0.0f : 0.25f));
            const auto swayed = parts[0].read (lengths[(size_t) getLengthOfTankPart (half, 0)] - 1.0f + sway);
            const auto fed = in + gain * ends[(size_t) (1 - half)] + tank1 * swayed;
            parts[0].push (fed);

            // A delay; then the damping and the decay's gain.
            const auto delayed = back (parts[1], getLengthOfTankPart (half, 1));
            parts[1].push (swayed - tank1 * fed);
            auto& smooth = tankDamped[(size_t) half];
            smooth += (delayed - smooth) * dampingNow;

            // An allpass filter, and a delay, whose end the other half takes.
            const auto held = back (parts[2], getLengthOfTankPart (half, 2));
            const auto into = smooth * gain - tank2 * held;
            parts[2].push (into);
            parts[3].push (held + tank2 * into);
        }

        // Out: each side its seven taps of the tank.
        std::array<float, 2> out {};

        for (int side = 0; side < 2; ++side)
        {
            for (int n = 0; n < numTaps; ++n)
            {
                const auto& tap = taps[side][n];
                out[(size_t) side] += tap.sign * tapped (tank[(size_t) tap.half][(size_t) tap.part], getLengthOfTap (side, n));
            }
        }

        auto left = out[0] * tapGain, right = out[1] * tapGain;
        putOut (left, right, output, plateOutputGain);
        block.channels[0][i] = left;

        if (numChannels > 1)
            block.channels[1][i] = right;
    }
}

void Reverb::processPlate (const ProcessContext& block, int numChannels)
{
    const auto& values = block.parameters;

    if (! juce::exactlyEqual (values[size], plateSettingFor[0]) || ! juce::exactlyEqual (values[decay], plateSettingFor[1])
        || ! juce::exactlyEqual (values[diffusion], plateSettingFor[2]))
    {
        plateSetting = getPlateSetting (values);
        plateSettingFor = { values[size], values[decay], values[diffusion] };
    }

    // What the sound goes through, gliding there over the block from where the last one left it.
    const auto smear = (float) plateSetting.diffusion;
    PlateValues to;
    to.gain = (float) plateSetting.gain;
    to.damping = (float) getDampingCoefficient (values[damping] * plateDampingShare, sampleRate);
    to.input1 = getAllpassGain (inputGains[0], smear);
    to.input2 = getAllpassGain (inputGains[2], smear);
    to.tank1 = getAllpassGain (tankGain1, smear);
    to.tank2 = getAllpassGain (tankGain2, smear);

    // Its lengths: whole numbers of samples, so that only the swaying allpass filters read between samples and the others
    // keep their treble however long the tail. A length whose place moves (the Size turned) glides there, as the room's
    // lines do, and the plate reads between samples meanwhile; it glides after an aim that glides to the place itself, so
    // that it sets off and arrives gently, and what the tank holds bends in pitch without a corner.
    const auto samplesPerPaperSample = sampleRate / paperRate * plateSetting.scale;
    const auto leastSwaying = std::ceil ((double) plateSway) + 3.0; // a swaying allpass filter reads no nearer than a sample back
    const auto share = std::min (1.0f, smoothing * (float) block.numSamples);
    std::array<float, numPlateLengths> steps {};
    auto glides = false;

    for (int length = 0; length < numPlateLengths; ++length)
    {
        const auto swaying = length == getLengthOfTankPart (0, 0) || length == getLengthOfTankPart (1, 0);
        const auto place = (float) std::max (swaying ? leastSwaying : 2.0, std::round (getPaperSamples (length) * samplesPerPaperSample));
        auto& shown = plateLengths[(size_t) length];
        auto& aim = plateAims[(size_t) length];

        if (! plateStarted)
        {
            shown = aim = place;
            continue;
        }

        aim = std::abs (place - aim) < settledLength ? place : aim + (place - aim) * share;

        if (juce::exactlyEqual (aim, place) && std::abs (place - shown) < settledLength)
        {
            shown = place;
        }
        else
        {
            steps[(size_t) length] = (aim - shown) * share / (float) block.numSamples;
            glides = true;
        }
    }

    if (! plateStarted)
    {
        plateValues = to;
        shownPredelay.jump ((float) (values[predelay] * 0.001 * sampleRate));
        plateStarted = true;
    }

    const auto from = plateValues;
    plateValues = to;

    if (glides)
        playPlate<true> (block, numChannels, from, to, steps);
    else
        playPlate<false> (block, numChannels, from, to, steps);
}

// The Impulse space: each side delayed by the pre-delay, as the mode's fade feeds it, through the convolution, and out the
// way every mode goes, a chunk at a time.
void Reverb::processImpulse (const ProcessContext& block, int numChannels)
{
    const auto& values = block.parameters;
    const auto targetPredelay = (float) (values[predelay] * 0.001 * sampleRate);
    const auto output = makeOutput (values);
    const ImpulseSpace::Recipe recipe { .source = getSource (values), .decay = values[decay], .size = values[size] };

    if (! impulseStarted)
    {
        shownPredelay.jump (targetPredelay);
        impulseStarted = true;
    }

    for (int done = 0; done < block.numSamples; done += impulseChunk)
    {
        const auto length = std::min (impulseChunk, block.numSamples - done);

        for (int i = 0; i < length; ++i)
        {
            shownPredelay.step (targetPredelay, smoothing);
            const auto feed = feedFrom + (feedTo - feedFrom) * (float) (done + i + 1) / (float) block.numSamples;

            for (size_t side = 0; side < (size_t) numChannels; ++side)
            {
                auto& line = predelays[side];
                line.push (block.channels[side][done + i]);
                impulseIn[side][(size_t) i] = line.read (shownPredelay.value) * feed;
            }
        }

        float* const chunk[] = { impulseIn[0].data(), impulseIn[1].data() };
        impulseSpace.process (chunk, chunk, numChannels, length, recipe, block.isRendering);

        for (int i = 0; i < length; ++i)
        {
            auto left = impulseIn[0][(size_t) i];
            auto right = numChannels > 1 ? impulseIn[1][(size_t) i] : left;
            putOut (left, right, output, 1.0f);
            block.channels[0][done + i] = left;

            if (numChannels > 1)
                block.channels[1][done + i] = right;
        }
    }
}
} // namespace phazite::devices
