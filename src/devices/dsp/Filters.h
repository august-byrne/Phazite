// SPDX-License-Identifier: AGPL-3.0-or-later
// Filters for Phazite's devices: a state-variable filter integrated with the trapezoidal rule (the "topology-preserving
// transform"), which stays stable and smooth while its frequency moves fast, so it serves the synth's filter as well
// as the EQ's bands. One set of coefficients gives every shape; the filter is exactly the bilinear transform of an
// analog second-order section, so getMagnitude() gives its response exactly, for drawing an EQ's curve and for tests.
#pragma once

#include <array>
#include <cmath>
#include <complex>

namespace phazite::devices::dsp
{
enum class FilterShape
{
    lowPass,
    highPass,
    bandPass, // unity gain at the centre
    notch,
    bell,      // boosts or cuts around the frequency
    lowShelf,  // boosts or cuts below the frequency
    highShelf, // boosts or cuts above the frequency
    allPass
};

struct FilterCoefficients
{
    // The integrators' gain and the damping (1 / Q), then the mix of input, band and low outputs.
    float g = 0.0f, k = 1.4142135f;
    float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f;
    float m0 = 1.0f, m1 = 0.0f, m2 = 0.0f; // passes the input through until set
};

// The coefficients for a shape at a frequency (kept below the Nyquist frequency) and Q; gainDecibels counts for the
// bell and the shelves only.
FilterCoefficients makeFilter (FilterShape, double frequency, double sampleRate, double q, double gainDecibels = 0.0);

// makeFilter() in two parts, for sections that share a frequency: the tangent that sets their integrators' gain, and the
// coefficients from it. The same coefficients as makeFilter()'s.
double getFilterTangent (double frequency, double sampleRate) noexcept;
FilterCoefficients makeFilterAt (FilterShape, double tangent, double q, double gainDecibels = 0.0);

// The same analog section matched rather than bilinear (M. Vicanek, "Matched Second Order Digital Filters", 2016): its
// poles where the analog section's map to (z = e^(s T)), and its zeros chosen so that its gain is the analog section's at
// 0 Hz, at the Nyquist frequency and at its own frequency. The bilinear transform squeezes the whole analog response
// below the Nyquist frequency, so that a bell or a shelf set above about 10 kHz comes out narrower and lopsided; matched,
// it keeps the analog shape to the top. For the EQ's bands: low-pass, high-pass, bell, notch and the shelves (any other
// shape is makeFilter()'s). The filter that plays it is the same: any stable second-order section maps onto its
// coefficients, and getResponse() gives its response exactly.
FilterCoefficients makeMatchedFilter (FilterShape, double frequency, double sampleRate, double q, double gainDecibels = 0.0);

// The analog section that makeFilter() and makeMatchedFilter() approximate: its response at a frequency, for tests.
std::complex<double> getAnalogResponse (FilterShape, double frequency, double cutoff, double q, double gainDecibels = 0.0);

// The filter's gain (not in decibels) at a frequency; and its response there, its gain and phase, for filters whose
// sections are added together.
double getMagnitude (const FilterCoefficients&, double frequency, double sampleRate);
std::complex<double> getResponse (const FilterCoefficients&, double frequency, double sampleRate);

// The Q of each second-order section of a Butterworth filter of an even order (2, 4, 6 or 8), whose sections in a
// row give a maximally flat slope of 6 dB per octave per order, -3 dB at the cutoff. Section must be below order / 2.
double getButterworthQ (int order, int section);

// A fourth-order Butterworth's two sections' Qs, getButterworthQ (4, 0) and (4, 1) as MSVC's C library works them out
// (tests/DspTests.cpp checks them), as constants for what takes them at every control step: the 24 dB filters' sections,
// the same numbers in every build.
inline constexpr std::array<double, 2> fourthOrderButterworthQs { 0.54119610014619701, 1.3065629648763764 };

//==============================================================================
// One channel of the filter. Real-time safe; reset() it when the sound it holds should go.
class Filter
{
public:
    void reset() noexcept { ic1 = ic2 = 0.0f; }

    // Its two states (its integrators'), for another filter of the same form that takes over the sound it holds: the
    // Driven loop's (MultimodeFilter), whose states are these.
    float getState1() const noexcept { return ic1; }
    float getState2() const noexcept { return ic2; }

    void setStates (float state1, float state2) noexcept
    {
        ic1 = state1;
        ic2 = state2;
    }

    float process (float input, const FilterCoefficients& c) noexcept
    {
        const auto v3 = input - ic2;
        const auto v1 = c.a1 * ic1 + c.a2 * v3;
        const auto v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return c.m0 * input + c.m1 * v1 + c.m2 * v2;
    }

    // What the next sample's output will be, before process() takes its input: gain * input + offset. For filters inside
    // a feedback loop, so that the loop is solved at once rather than a sample late.
    struct Instant
    {
        float gain, offset;
    };

    Instant getInstant (const FilterCoefficients& c) const noexcept
    {
        return { c.m0 + c.m1 * c.a2 + c.m2 * c.a3, c.m1 * (c.a1 * ic1 - c.a2 * ic2) + c.m2 * (ic2 + c.a2 * ic1 - c.a3 * ic2) };
    }

    // The low-pass, band-pass and high-pass outputs at once, for a filter whose shape moves between them.
    struct Outputs
    {
        float low, band, high;
    };

    Outputs processAll (float input, const FilterCoefficients& c) noexcept
    {
        const auto v3 = input - ic2;
        const auto v1 = c.a1 * ic1 + c.a2 * v3;
        const auto v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return { v2, v1, input - c.k * v1 - v2 };
    }

private:
    float ic1 = 0.0f, ic2 = 0.0f;
};
} // namespace phazite::devices::dsp
