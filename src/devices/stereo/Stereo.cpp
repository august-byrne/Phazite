// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Stereo.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"
#include "devices/dsp/Random.h"

#include <PhaziteText/devices-stereo.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::stereo;

    // The IDs are saved in projects.
    constexpr auto parameters = makeParameterTable<Stereo::numParameters> ({
        { Stereo::width,
          { .id = "width", .name = words::parameters::width, .maximum = 2.0f, .defaultValue = 1.0f, .unit = Unit::percent } },
        { Stereo::spread, { .id = "spread", .name = words::parameters::spread, .defaultValue = 0.0f, .unit = Unit::percent } },
        { Stereo::balance,
          { .id = "balance",
            .name = words::parameters::balance,
            .minimum = -1.0f,
            .maximum = 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::pan } },
        { Stereo::mono, { .id = "mono", .name = words::parameters::mono, .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::toggle } },
        { Stereo::swap, { .id = "swap", .name = words::parameters::swap, .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::toggle } },
        { Stereo::bassMono,
          { .id = "bassMono", .name = words::parameters::bassMono, .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::toggle } },
        { Stereo::bassMonoFrequency,
          { .id = "bassMonoFrequency",
            .name = words::parameters::bassMonoFrequency,
            .minimum = 40.0f,
            .maximum = 500.0f,
            .defaultValue = 120.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Stereo::invertLeft,
          { .id = "invertLeft", .name = words::parameters::invertLeft, .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::toggle } },
        { Stereo::invertRight,
          { .id = "invertRight", .name = words::parameters::invertRight, .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::toggle } },
        { Stereo::dcFilter,
          { .id = "dcFilter", .name = words::parameters::dcFilter, .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::toggle } },
        { Stereo::gain,
          { .id = "gain",
            .name = words::parameters::gain,
            .minimum = -36.0f,
            .maximum = 36.0f,
            .defaultValue = 0.0f,
            .unit = Unit::decibels } },
    });

    constexpr double smoothingSeconds = 0.02;  // how long a change takes, about
    constexpr double averageSeconds = 0.5;     // the correlation's averaging, as hardware meters take about 600 ms
    constexpr float quietest = 1.0e-6f;        // -60 dB, squared: below it, no correlation is shown
    constexpr std::uint32_t velvetSeed = 2017; // the velvet noise's pulses, the same every time
    constexpr double landing = 1.0e-6;         // how near a glide comes before it lands on what it goes to
    constexpr float quarterTurn = 1.57079633f; // of the balance's cosine, at its end

    // What the balance leaves of the side it is turned away from: the side turned toward stays as it is (1, exactly, at the
    // centre), so that nothing is ever louder.
    float getTurnedAwayGain (float turnedAway) noexcept
    {
        return turnedAway > 0.0f ? std::max (0.0f, std::cos (quarterTurn * std::min (1.0f, turnedAway))) : 1.0f;
    }
} // namespace

const DeviceInfo Stereo::info { .typeID = typeID,
                                .presetFolder = "Stereo",
                                .name = words::name,
                                .kind = DeviceKind::effect,
                                .family = DeviceFamily::stereo,
                                .parameters = parameters };

float Stereo::getBalanceGain (float turned, int side) noexcept
{
    // Turned right (above 0), the left fades; turned left, the right.
    return getTurnedAwayGain (side == 0 ? turned : -turned);
}

float Stereo::Correlation::get() const noexcept
{
    if (0.5 * (left + right) < quietest)
        return noReading;

    const auto energy = std::sqrt (left * right);
    return energy > 0.0 ? (float) std::clamp (product / energy, -1.0, 1.0) : 0.0f;
}

void Stereo::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate;
    smoothing = (float) (1.0 - std::exp (-1.0 / (smoothingSeconds * sampleRate)));
    averageWeight = 1.0 - std::exp (-1.0 / (averageSeconds * sampleRate));

    // The velvet noise: a pulse in each stretch of the 20 ms, at a place and of a sign chosen at random, each quieter than
    // the one before, all together as loud as the middle itself.
    const auto length = std::max (numTaps, (int) std::lround (decorrelatorSeconds * sampleRate));
    middleLine.prepare (length + 1);
    dsp::Random random (velvetSeed);
    auto energy = 0.0;

    for (int k = 0; k < numTaps; ++k)
    {
        const auto stretch = (double) length / numTaps;
        tapDelays[(size_t) k] = std::min (length, (int) (k * stretch + random.nextUnipolar() * stretch));
        tapGains[(size_t) k] = (random.nextUnipolar() < 0.5f ? -1.0f : 1.0f) * std::exp (-3.0f * (float) k / (float) numTaps);
        energy += (double) tapGains[(size_t) k] * tapGains[(size_t) k];
    }

    for (auto& tapGain : tapGains)
        tapGain = (float) (tapGain / std::sqrt (energy));

    for (auto& blocker : dcBlockers)
        blocker.prepare (sampleRate);

    shownFrequency = 0.0f;
    reset();
}

void Stereo::reset()
{
    sideSplit.reset();
    middlePhase.reset();
    for (auto& filter : spreadHighPass)
        filter.reset();

    middleLine.reset();
    for (auto& blocker : dcBlockers)
        blocker.reset();

    inputAverage = outputAverage = {};

    for (auto* glide : { &leftGain, &rightGain, &levelGain, &sideGain, &spreadGain, &bassAmount })
        glide->reset();

    for (auto* glide : { &swapAmount, &monoAmount, &leftBalance, &rightBalance })
        glide->reset();
}

void Stereo::setFrequency (float hertz) noexcept
{
    shownFrequency = hertz;
    sideSplit.setFrequency (hertz, sampleRate);
    middlePhase.setFrequency (hertz, sampleRate);
    highPass = dsp::makeFilter (dsp::FilterShape::highPass, hertz, sampleRate, 0.70710678);
}

Played Stereo::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    silenceWhatIsNotSound (block);
    const auto& values = block.parameters;
    const auto numChannels = std::min (block.numChannels, 2);

    if (numChannels <= 0)
        return { .tailSeconds = getTailSeconds() };

    // Each side's polarity, first, so that what follows works on the sound put right; then the swap, mid and side, Mono and
    // the balance; the DC filter; the gain, last.
    const auto targetLeft = isOn (values, invertLeft) ? -1.0f : 1.0f;
    const auto targetRight = isOn (values, invertRight) ? -1.0f : 1.0f;
    const auto targetLevel = dsp::decibelsToGain (values[gain]);
    const auto targetSide = values[width], targetSpread = values[spread];
    const auto targetBass = isOn (values, bassMono) ? 1.0f : 0.0f;
    const auto targetSwap = isOn (values, swap) ? 1.0f : 0.0f;
    const auto targetMono = isOn (values, mono) ? 1.0f : 0.0f;
    const auto targetLeftBalance = getBalanceGain (values[balance], 0);
    const auto targetRightBalance = getBalanceGain (values[balance], 1);

    leftGain.aim (targetLeft);
    rightGain.aim (targetRight);
    levelGain.aim (targetLevel);
    sideGain.aim (targetSide);
    spreadGain.aim (targetSpread);
    bassAmount.aim (targetBass);
    swapAmount.aim (targetSwap);
    monoAmount.aim (targetMono);
    leftBalance.aim (targetLeftBalance);
    rightBalance.aim (targetRightBalance);

    // The bass mono's frequency, which the spread's high-pass shares, glides in octaves.
    if (std::abs (values[bassMonoFrequency] - shownFrequency) > 0.01f)
        setFrequency (shownFrequency <= 0.0f ? values[bassMonoFrequency]
                                             : shownFrequency * std::pow (values[bassMonoFrequency] / shownFrequency, 0.25f));

    auto* left = block.channels[0];
    auto* right = numChannels > 1 ? block.channels[1] : nullptr;

    for (int i = 0; i < block.numSamples; ++i)
    {
        leftGain.step (targetLeft, smoothing);
        rightGain.step (targetRight, smoothing);
        sideGain.step (targetSide, smoothing);
        spreadGain.step (targetSpread, smoothing);
        bassAmount.step (targetBass, smoothing);
        swapAmount.stepAndLand (targetSwap, smoothing, landing);
        monoAmount.stepAndLand (targetMono, smoothing, landing);
        leftBalance.stepAndLand (targetLeftBalance, smoothing, landing);
        rightBalance.stepAndLand (targetRightBalance, smoothing, landing);

        // A mono channel: the left's polarity, then the DC filter and the gain, below.
        if (right == nullptr)
        {
            left[i] *= leftGain.value;
            continue;
        }

        auto l = left[i], r = right[i];
        inputAverage.add (l, r, averageWeight);
        l *= leftGain.value;
        r *= rightGain.value;

        // The sides swapped, crossfaded as the switch turns, so that it never clicks; exactly each other's once it is on.
        if (swapAmount.value > 0.0)
        {
            const auto swapped = (float) swapAmount.value, kept = (float) (1.0 - swapAmount.value);
            const auto swappedLeft = l * kept + r * swapped;
            r = r * kept + l * swapped;
            l = swappedLeft;
        }

        // Through mid and side.
        auto middle = 0.5f * (l + r), side = 0.5f * (l - r);

        // Spread: the middle above the bass (as steeply as Bass Mono cuts it), smeared by the velvet noise, added to the side.
        middleLine.push (spreadHighPass[1].process (spreadHighPass[0].process (middle, highPass), highPass));

        if (spreadGain.value > 1.0e-6f)
        {
            auto smeared = 0.0f;

            for (int k = 0; k < numTaps; ++k)
                smeared += tapGains[(size_t) k] * middleLine.read (tapDelays[(size_t) k]);

            side += spreadGain.value * smeared;
        }

        side *= sideGain.value;

        // Bass mono: the side's bass taken away, and the middle kept in phase with what is left of the side. Both run all
        // the time, so that switching it crossfades.
        const auto highSide = sideSplit.process (side).high;
        const auto phasedMiddle = middlePhase.processAllPass (middle);
        side += bassAmount.value * (highSide - side);
        middle += bassAmount.value * (phasedMiddle - middle);

        // Mono: what is left of the side turned down to nothing, both sides the middle.
        if (monoAmount.value > 0.0)
            side *= (float) (1.0 - monoAmount.value);

        // The balance: the side turned away from fades.
        left[i] = (middle + side) * (float) leftBalance.value;
        right[i] = (middle - side) * (float) rightBalance.value;
    }

    // The DC filter, a side each, only while it is on or fading out (dsp/DcBlocker.h): it turns the phase of the lows, so
    // that switched off, the sound passes as it was, bit for bit.
    const auto filtered = isOn (values, dcFilter);

    for (size_t side = 0; side < (right != nullptr ? 2u : 1u); ++side)
        dcBlockers[side].process (side == 0 ? left : right, block.numSamples, filtered, false);

    // The gain, and how alike the sides are going out.
    for (int i = 0; i < block.numSamples; ++i)
    {
        levelGain.step (targetLevel, smoothing);
        left[i] *= levelGain.value;

        if (right != nullptr)
        {
            right[i] *= levelGain.value;
            outputAverage.add (left[i], right[i], averageWeight);
        }
    }

    inputCorrelation.set (inputAverage.get());
    outputCorrelation.set (outputAverage.get());
    return { .tailSeconds = getTailSeconds() };
}
} // namespace phazite::devices
