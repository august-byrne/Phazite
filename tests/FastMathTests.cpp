// SPDX-License-Identifier: AGPL-3.0-or-later
// The devices' fast decibel maths (src/devices/dsp/FastMath.h): within their stated errors over their whole range, with
// Math.h's edges, exact at whole powers of two, and never falling as their input rises: tried at every float where one piece
// of a function meets the next, and at every 7th to 61st float elsewhere.
#include "TestHelpers.h"
#include "devices/dsp/FastMath.h"
#include "devices/dsp/Math.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>

namespace
{
namespace dsp = phazite::devices::dsp;

// The floats in order by a count that rises with their value: positive ones by their bits, negative ones turned over.
std::uint32_t countOf (float x)
{
    const auto bits = std::bit_cast<std::uint32_t> (x);
    return (bits & 0x80000000u) != 0 ? 0x80000000u - (bits & 0x7fffffffu) : 0x80000000u + bits;
}

float floatAt (std::uint32_t count)
{
    return std::bit_cast<float> (count >= 0x80000000u ? count - 0x80000000u : (0x80000000u - count) | 0x80000000u);
}

// Every so many floats from one to another, each given to a function, in order.
void forEachFloat (float from, float to, std::uint32_t every, const std::function<void (float)>& each)
{
    for (auto count = countOf (from); count <= countOf (to); count += every)
        each (floatAt (count));
}

// Every float within a few thousand of a value, either side: where one piece of a function meets the next.
void forEachNear (float value, const std::function<void (float)>& each)
{
    constexpr std::uint32_t around = 4096;
    const auto middle = countOf (value);

    for (auto count = middle - around; count <= middle + around; ++count)
        each (floatAt (count));
}

// Whether what a function gives never falls as what it is given rises, over the values given it in order.
struct Rising
{
    float last = -std::numeric_limits<float>::infinity();
    int falls = 0;

    void operator() (float value)
    {
        falls += value < last ? 1 : 0;
        last = value;
    }
};
} // namespace

TEST_CASE ("fastLog2 is within 1.1e-6 of log2 (3.5e-7 relatively from 0.5 to 2), exact at powers of two, and rises")
{
    auto worst = 0.0, worstRelative = 0.0;
    Rising rising;
    forEachFloat (1.0e-7f, 1.0e4f, 61,
                  [&] (float x)
                  {
                      const auto got = dsp::fastLog2 (x);
                      worst = std::max (worst, std::abs (got - std::log2 ((double) x)));
                      rising (got);
                  });
    forEachFloat (0.5f, 2.0f, 7,
                  [&] (float x)
                  {
                      if (! juce::exactlyEqual (x, 1.0f))
                          worstRelative = std::max (worstRelative, std::abs (dsp::fastLog2 (x) / std::log2 ((double) x) - 1.0));
                  });
    CHECK (worst < 1.1e-6);
    CHECK (worstRelative < 3.5e-7);
    CHECK (rising.falls == 0);

    // Every float where its pieces meet: at each power of two, and over sqrt 2, where the rest is halved.
    for (int power = -23; power <= 13; ++power)
    {
        Rising atPower, overRoot;
        forEachNear (std::ldexp (1.0f, power), [&atPower] (float x) { atPower (dsp::fastLog2 (x)); });
        forEachNear (std::ldexp (1.41421356f, power), [&overRoot] (float x) { overRoot (dsp::fastLog2 (x)); });
        CHECK (atPower.falls == 0);
        CHECK (overRoot.falls == 0);
        CHECK (juce::exactlyEqual (dsp::fastLog2 (std::ldexp (1.0f, power)), (float) power));
    }
}

TEST_CASE ("fastExp2 is within 3.2e-7 of 2 to the power relatively, exact at whole numbers, and rises")
{
    auto worst = 0.0;
    Rising rising;
    const auto each = [&] (float x)
    {
        const auto got = dsp::fastExp2 (x);
        worst = std::max (worst, std::abs (got / std::exp2 ((double) x) - 1.0));
        rising (got);
    };

    // From -20 to 12, but for the floats under 1e-6 from 0, so many that every one of them gives 1, or the float under it.
    forEachFloat (-20.0f, -1.0e-6f, 31, each);
    forEachFloat (1.0e-6f, 12.0f, 31, each);
    CHECK (worst < 3.2e-7);
    CHECK (rising.falls == 0);

    // Every float where its pieces meet, at each whole number; and every whole power of two, exactly.
    for (int power = -20; power <= 12; ++power)
    {
        Rising near;
        forEachNear ((float) power, [&near] (float x) { near (dsp::fastExp2 (x)); });
        CHECK (near.falls == 0);
    }

    for (int power = -126; power <= 127; ++power)
        CHECK (juce::exactlyEqual (dsp::fastExp2 ((float) power), std::ldexp (1.0f, power)));

    // Outside its range, the nearer end; not a number, the lower.
    CHECK (juce::exactlyEqual (dsp::fastExp2 (-1000.0f), std::ldexp (1.0f, -126)));
    CHECK (juce::exactlyEqual (dsp::fastExp2 (1000.0f), std::ldexp (1.0f, 127)));
    CHECK (juce::exactlyEqual (dsp::fastExp2 (std::numeric_limits<float>::quiet_NaN()), std::ldexp (1.0f, -126)));
}

TEST_CASE (
    "The fast decibels are within 1.2e-5 dB (gains to decibels) and 8.4e-6 dB (back) of the exact ones over their whole range, with Math.h's edges, and rise")
{
    // A gain to decibels, from Math.h's floor of 1e-6 (-120 dB) to 80 dB.
    auto worst = 0.0;
    Rising rising;
    forEachFloat (1.0e-6f, 1.0e4f, 31,
                  [&] (float gain)
                  {
                      const auto got = dsp::fastGainToDecibels (gain);
                      rising (got);

                      if (gain > 1.0e-6f)
                          worst = std::max (worst, std::abs (got - 20.0 * std::log10 ((double) gain)));
                  });
    CHECK (worst < 1.3e-5); // 1.2e-5 stated
    CHECK (rising.falls == 0);

    // Decibels to a gain, from under -120 dB to 80 dB, its error in decibels.
    auto worstGain = 0.0;
    Rising risingGain;
    const auto toGain = [&] (float decibels)
    {
        const auto got = dsp::fastDecibelsToGain (decibels);
        risingGain (got);

        if (decibels > -120.0f)
            worstGain = std::max (worstGain, std::abs (20.0 * std::log10 ((double) got) - decibels));
    };

    forEachFloat (-121.0f, -1.0e-6f, 31, toGain);
    forEachFloat (1.0e-6f, 80.0f, 31, toGain);
    CHECK (worstGain < 9.0e-6); // 8.4e-6 stated
    CHECK (risingGain.falls == 0);

    // Far under the 0.001 dB the devices allow (a hundredth of a percent of a gain).
    CHECK (std::max (worst, worstGain) < 0.001);

    // The edges, as Math.h's: -120 dB at or under a gain of 1e-6; never under it above; a gain of 1 exactly 0 dB, and 0 dB a
    // gain of exactly 1; no gain at or under -120 dB, some over it.
    for (const auto gain : { 1.0e-6f, 0.0f, -1.0f })
        CHECK (juce::exactlyEqual (dsp::fastGainToDecibels (gain), dsp::gainToDecibels (gain)));

    // What is no number: -120 dB and a gain of 2^-126, where Math.h's give it back.
    CHECK (juce::exactlyEqual (dsp::fastGainToDecibels (std::numeric_limits<float>::quiet_NaN()), -120.0f));
    CHECK (juce::exactlyEqual (dsp::fastDecibelsToGain (std::numeric_limits<float>::quiet_NaN()), std::ldexp (1.0f, -126)));

    CHECK (dsp::fastGainToDecibels (std::nextafter (1.0e-6f, 1.0f)) >= -120.0f);
    CHECK (juce::exactlyEqual (dsp::fastGainToDecibels (1.0f), 0.0f));
    CHECK (juce::exactlyEqual (dsp::fastDecibelsToGain (0.0f), 1.0f));

    for (const auto decibels : { -120.0f, -121.0f, -1000.0f })
        CHECK (juce::exactlyEqual (dsp::fastDecibelsToGain (decibels), dsp::decibelsToGain (decibels)));

    CHECK (dsp::fastDecibelsToGain (std::nextafter (-120.0f, 0.0f)) > 0.0f);
}
