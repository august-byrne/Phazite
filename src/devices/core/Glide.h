// SPDX-License-Identifier: AGPL-3.0-or-later
// How a device's values glide to where they are set, so that a change of a parameter never clicks: the rules the devices
// glide by, each a plain type with the same few calls. A glide jumps to a value (jump()), is aimed where a block or a stretch
// works out its target (aim(), glide()), moves there sample by sample (step(), or a line's at() and advance()), and says
// whether it has arrived (isAt(), isMoving()).
//
// A glide that hasn't been aimed since it was made or reset (reset()) takes the first target it is aimed at at once: a
// device's first block after a reset starts where its parameters are set, with nothing to glide from. That is decided where
// the target is set, once a block or a stretch, never in a step, so that the steps in a device's loops are what they were.
//
// The rules are not one formula, and each device's glides keep sounding as they were made to, sample for sample: what
// differs between them (float or double, where and how a glide lands on its target) is the type's parameter or its calls'.
#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>

namespace phazite::devices
{
// A straight line from where it is to a value, over a count of samples, as a synth's control step glides what it works out:
// its value k samples into the line is from + step * k, and `to` from its end on, so that a line from a value to itself adds
// nothing, bit for bit, and however blocks and events cut it into stretches, it goes the same way.
struct LineGlide
{
    float from = 0.0f, to = 0.0f, step = 0.0f;
    int done = 0, length = 0; // samples of the line played, of its length
    bool aimed = false;       // it has been given a value since it was made or reset

    // Its value `ahead` samples on from the last one played (1: the next sample's).
    float at (int ahead) const noexcept
    {
        const auto k = done + ahead;
        return k >= length ? to : from + step * (float) k;
    }

    float now() const noexcept { return at (0); }
    bool isMoving() const noexcept { return done < length; }
    void advance (int samples) noexcept { done = std::min (length, done + samples); }

    void reset() noexcept { aimed = false; }

    void jump (float value) noexcept
    {
        from = to = value;
        step = 0.0f;
        done = length = 0;
        aimed = true;
    }

    // A line from where it is now to the value, over the samples (1 or more); the first since it was made or reset, a jump.
    void glide (float value, int samples) noexcept
    {
        if (! aimed)
        {
            jump (value);
            return;
        }

        from = now();
        to = value;
        step = (value - from) / (float) samples;
        done = 0;
        length = samples;
    }
};

// A one-pole glide: each step goes the same share of the way left (its smoothing: 1 - e^(-1 / (seconds * rate)) for a glide
// of about so many seconds), so that it leaves at once and slows as it arrives. Value is float, or double where a float would
// stop short (a float that goes a step at a time from 0 to 1 rests some 3e-5 under it, where a step is less than half its last
// digit). It never quite arrives by its steps alone: what lands it there is the step's own (stepAndLand(), stepAndRest()).
template <typename Value>
struct OnePoleGlide
{
    Value value {};
    bool aimed = false; // it has been given a target since it was made or reset

    constexpr OnePoleGlide() noexcept = default;

    constexpr explicit OnePoleGlide (Value start) noexcept
        : value (start)
    {
    }

    void reset() noexcept { aimed = false; }
    bool isAimed() const noexcept { return aimed; }
    bool isAt (Value target) const noexcept { return juce::exactlyEqual (value, target); }

    void jump (Value to) noexcept
    {
        value = to;
        aimed = true;
    }

    // Where a block or a stretch sets its target: the first since it was made or reset is jumped to.
    void aim (Value target) noexcept
    {
        if (! aimed)
            jump (target);
    }

    // Where a step goes from here, without going.
    Value stepped (Value target, float smoothing) const noexcept { return value + (target - value) * smoothing; }

    // A step on.
    void step (Value target, float smoothing) noexcept { value = stepped (target, smoothing); }

    // A step on, landing on the target once nearer than `distance`, so that it gets there exactly.
    void stepAndLand (Value target, float smoothing, Value distance) noexcept
    {
        step (target, smoothing);

        if (std::abs (target - value) < distance)
            value = target;
    }

    // A step on, landing on the target once nearer than `share` of it (for a gain, which is above 0).
    void stepAndLandWithin (Value target, float smoothing, Value share) noexcept
    {
        step (target, smoothing);

        if (std::abs (value - target) < share * target)
            value = target;
    }

    // A step on, coming to rest at nothing once its target is nothing (or less) and it is under `quiet`: a depth or an amount
    // that goes off ends off exactly, so that what tests for nothing finds it.
    void stepAndRest (Value target, float smoothing, Value quiet) noexcept
    {
        step (target, smoothing);

        if (target <= Value {} && value < quiet)
            value = Value {};
    }
};

// A glide through two one-pole steps in a row (the first glides toward the target, the value toward the first), so that it
// leaves where it was and arrives smoothly, without a corner at either end. It lands on its target once both are nearer
// than the step's `distance`.
struct TwoPoleGlide
{
    float value = 0.0f, middle = 0.0f;
    bool aimed = false; // it has been given a target since it was made or reset

    void reset() noexcept { aimed = false; }
    bool isAimed() const noexcept { return aimed; }
    bool isAt (float target) const noexcept { return juce::exactlyEqual (value, target) && juce::exactlyEqual (middle, target); }

    void jump (float to) noexcept
    {
        value = middle = to;
        aimed = true;
    }

    // Where a block or a stretch sets its target: the first since it was made or reset is jumped to.
    void aim (float target) noexcept
    {
        if (! aimed)
            jump (target);
    }

    void step (float target, float smoothing, float distance) noexcept
    {
        middle += (target - middle) * smoothing;
        value += (middle - value) * smoothing;

        if (std::abs (target - value) < distance && std::abs (target - middle) < distance)
            value = middle = target;
    }
};
} // namespace phazite::devices
