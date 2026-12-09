// SPDX-License-Identifier: AGPL-3.0-or-later
// Decibels and powers of two worked out from a float's bits and a short polynomial, for what runs every sample (a
// compressor's gain, a level heard), at a fraction of the C library's cost. Plain C++ on floats and integers alone, with
// no intrinsics, so that a build plays the same to the bit on every thread, at every block size, live and rendered. The
// same on every x86-64 build Phazite makes today, none of which enables fused multiply-adds; a build for a processor that
// has them (a compiler may fuse a multiply and an add there unasked) may round otherwise, within the same bounds.
// Real-time safe.
//
// Their worst errors, found by trying every float in the ranges named in a prototype (tests/FastMathTests.cpp tries every
// 7th to 61st of them, and every float where one piece of a function meets the next):
// - fastLog2(): within 1.1e-6 of log2 from 1e-7 to 1e4, most of that the rounding of its result to a float; within 3.5e-7
//   of it, relatively, from 0.5 to 2.
// - fastExp2(): within 3.2e-7 of 2 to the power, relatively, from -20 to 12; exact at every whole number.
// - fastGainToDecibels() and fastDecibelsToGain(): within 1.2e-5 dB and 8.4e-6 dB of the true values from -120 dB up
//   (gains within about a thousandth of a percent; Math.h's own float maths is off by as much, and they are within
//   1.6e-5 dB of it): a hundredth of the 0.001 dB they are allowed, and far under what anyone hears.
// Each rises wherever the exact one does, a larger input never giving a smaller result: the tests show it for every float
// where one piece meets the next, and for a sample of them elsewhere.
#pragma once

#include <cstdint>
#include <cstring>

namespace phazite::devices::dsp
{
// The base-2 logarithm of a positive, finite float that isn't a denormal (others give a finite number of no meaning). Its
// bits give the power of two; the rest, m in [sqrt 1/2, sqrt 2), is log2 m = t p (t^2), where t = (m - 1) / (m + 1) is
// within 0.172 of 0, with p fitted at Chebyshev nodes to the series 2 / ln 2 (1 + t^2 / 3 + t^4 / 5 + ...). Exact at
// every power of two.
inline float fastLog2 (float x) noexcept
{
    std::uint32_t bits = 0;
    std::memcpy (&bits, &x, sizeof (bits));
    auto exponent = (int) ((bits >> 23) & 0xffu) - 127;
    auto mantissa = (bits & 0x7fffffu) | 0x3f800000u; // m from 1 to 2

    if ((bits & 0x7fffffu) > 0x3504f3u) // over sqrt 2: halved, one power more
    {
        mantissa = (bits & 0x7fffffu) | 0x3f000000u;
        ++exponent;
    }

    float m = 0.0f;
    std::memcpy (&m, &mantissa, sizeof (m));
    const auto t = (m - 1.0f) / (m + 1.0f);
    const auto t2 = t * t;
    const auto p = 2.88539052f + t2 * (0.9615889f + t2 * 0.595761538f);
    return (float) exponent + t * p;
}

// 2 to the power of x, for x from -126 to 127 (outside, the nearer end). The whole part n of x makes a float's exponent;
// the rest, f in [0, 1), is 2^f = 1 + f r (f), with r fitted at Chebyshev nodes to (2^f - 1) / f: exactly 1 at f = 0,
// so that every whole power of two is exact (0 dB is a gain of exactly 1), and just under 2 as f nears 1.
inline float fastExp2 (float x) noexcept
{
    x = x > -126.0f ? (x < 127.0f ? x : 127.0f) : -126.0f; // not a number: -126

    auto whole = (int) x; // towards 0, then down: the floor

    if (x < (float) whole)
        --whole;

    const auto f = x - (float) whole;
    const auto r = 0.69314754f + f * (0.2402072f + f * (0.0556570552f + f * (0.009199387f + f * 0.0017883688f)));
    const auto power = (std::uint32_t) (whole + 127) << 23;
    float scale = 0.0f;
    std::memcpy (&scale, &power, sizeof (scale));
    return (1.0f + f * r) * scale;
}

// Math.h's gainToDecibels() and decibelsToGain() with the same edges: -120 dB at or below a gain of 1e-6, never under
// -120 dB above it; a gain of 0 at or below -120 dB. What is no number gives -120 dB and a gain of 2^-126 (where Math.h's
// give it back): safer than a NaN, and only a parameter that is no number could bring one here.
inline float fastGainToDecibels (float gain) noexcept
{
    if (! (gain > 1.0e-6f))
        return -120.0f;

    const auto decibels = 6.02059991f * fastLog2 (gain); // 20 log10 2 a power of two
    return decibels > -120.0f ? decibels : -120.0f;
}

inline float fastDecibelsToGain (float decibels) noexcept
{
    return decibels <= -120.0f ? 0.0f : fastExp2 (decibels * 0.166096404f); // log2 10 / 20 a decibel
}
} // namespace phazite::devices::dsp
