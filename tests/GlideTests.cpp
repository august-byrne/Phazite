// SPDX-License-Identifier: AGPL-3.0-or-later
// The rules the devices' values glide by (src/devices/core/Glide.h), each against its arithmetic written out.
#include "TestHelpers.h"
#include "devices/core/Glide.h"

#include <juce_core/juce_core.h>

#include <cmath>

namespace
{
namespace devices = phazite::devices;
} // namespace

TEST_CASE ("A one-pole glide goes the same share of the way left each step, and lands as its step says")
{
    devices::OnePoleGlide<float> glide;
    glide.jump (0.0f);

    // A quarter of the way, then a quarter of what is left.
    CHECK (glide.stepped (1.0f, 0.25f) == 0.25f);
    CHECK (glide.value == 0.0f); // asked, not moved
    glide.step (1.0f, 0.25f);
    CHECK (glide.value == 0.25f);
    glide.step (1.0f, 0.25f);
    CHECK (glide.value == 0.4375f);
    CHECK_FALSE (glide.isAt (1.0f));

    SUBCASE ("Landing on the target once nearer than a distance")
    {
        glide.jump (0.9921875f);
        glide.stepAndLand (1.0f, 0.5f, 0.01f); // 0.99609375: nearer than 0.01
        CHECK (glide.isAt (1.0f));

        glide.jump (0.5f);
        glide.stepAndLand (1.0f, 0.5f, 0.01f); // 0.75: not yet
        CHECK (glide.value == 0.75f);
    }

    SUBCASE ("Landing on the target once nearer than a share of it")
    {
        glide.jump (1.875f);
        glide.stepAndLandWithin (2.0f, 0.5f, 0.05f); // 1.9375: 0.0625 away, under a twentieth of 2
        CHECK (glide.isAt (2.0f));

        glide.jump (1.0f);
        glide.stepAndLandWithin (2.0f, 0.5f, 0.05f); // 1.5
        CHECK (glide.value == 1.5f);
    }

    SUBCASE ("Coming to rest at nothing once its target is nothing and it is under a level")
    {
        glide.jump (1.0e-3f);
        glide.stepAndRest (0.0f, 0.5f, 1.0e-3f); // half of it, under the level
        CHECK (glide.value == 0.0f);

        glide.jump (1.0e-3f);
        glide.stepAndRest (0.5f, 0.0f, 1.0e-2f); // going somewhere: it stays
        CHECK (glide.value == 1.0e-3f);
    }

    SUBCASE ("A float a step at a time stops short of its target, where a double lands on it")
    {
        const auto smoothing = 1.0f / 882.0f; // about 20 ms at 44.1 kHz
        devices::OnePoleGlide<float> single;
        devices::OnePoleGlide<double> twice;
        single.jump (0.0f);
        twice.jump (0.0);

        for (int i = 0; i < 100000; ++i)
        {
            single.step (1.0f, smoothing);
            twice.stepAndLand (1.0f, smoothing, 1.0e-6);
        }

        CHECK (single.value < 1.0f);
        CHECK (single.value > 0.9999f);
        CHECK (twice.isAt (1.0));
    }
}

TEST_CASE ("Each glide's step is its arithmetic written out, in that order, to the bit, step after step")
{
    // A smoothing and values whose sums round, so that the same steps in another order come out other bits.
    constexpr auto smoothing = 1.0f / 882.0f;
    constexpr auto from = 0.1f, target = 0.7f;
    constexpr int steps = 400;
    auto differing = 0;

    SUBCASE ("One pole, in floats")
    {
        devices::OnePoleGlide<float> glide;
        glide.jump (from);
        auto written = from;

        for (int i = 0; i < steps; ++i)
        {
            glide.step (target, smoothing);
            written += (target - written) * smoothing;
            differing += juce::exactlyEqual (glide.value, written) ? 0 : 1;
        }
    }

    SUBCASE ("One pole in doubles, given a float target and a float smoothing, landing (Stereo's)")
    {
        devices::OnePoleGlide<double> glide;
        glide.jump (from);
        auto written = (double) from;

        for (int i = 0; i < steps; ++i)
        {
            glide.stepAndLand (target, smoothing, 1.0e-6);
            written += ((double) target - written) * smoothing;

            if (std::abs ((double) target - written) < 1.0e-6)
                written = target;

            differing += juce::exactlyEqual (glide.value, written) ? 0 : 1;
        }
    }

    SUBCASE ("Two poles")
    {
        devices::TwoPoleGlide glide;
        glide.jump (from);
        auto middle = from, written = from;

        for (int i = 0; i < steps; ++i)
        {
            glide.step (target, smoothing, 1.0e-6f);
            middle += (target - middle) * smoothing;
            written += (middle - written) * smoothing;

            if (std::abs (target - written) < 1.0e-6f && std::abs (target - middle) < 1.0e-6f)
                middle = written = target;

            differing += juce::exactlyEqual (glide.value, written) && juce::exactlyEqual (glide.middle, middle) ? 0 : 1;
        }
    }

    CHECK (differing == 0);
}

TEST_CASE ("A glide takes the first target it is aimed at since it was made or reset at once, and glides to the next")
{
    SUBCASE ("One pole")
    {
        devices::OnePoleGlide<float> glide { 1.0f };
        CHECK (glide.value == 1.0f);
        CHECK_FALSE (glide.isAimed());

        glide.aim (0.5f);
        CHECK (glide.isAimed());
        CHECK (glide.value == 0.5f);

        glide.aim (0.8f); // aimed already: it glides there by its steps
        CHECK (glide.value == 0.5f);

        glide.reset();
        CHECK_FALSE (glide.isAimed());
        CHECK (glide.value == 0.5f); // where it was, until it is aimed
        glide.aim (0.8f);
        CHECK (glide.value == 0.8f);
    }

    SUBCASE ("Two poles")
    {
        devices::TwoPoleGlide glide;
        glide.aim (2.0f);
        CHECK (glide.isAt (2.0f));

        glide.aim (3.0f);
        CHECK (glide.isAt (2.0f));

        glide.reset();
        glide.aim (3.0f);
        CHECK (glide.isAt (3.0f));
    }

    SUBCASE ("A line")
    {
        devices::LineGlide line;
        line.glide (2.0f, 8);
        CHECK_FALSE (line.isMoving());
        CHECK (line.now() == 2.0f);

        line.glide (4.0f, 8);
        CHECK (line.isMoving());

        line.reset();
        line.glide (6.0f, 8);
        CHECK_FALSE (line.isMoving());
        CHECK (line.now() == 6.0f);
    }
}

TEST_CASE ("A two-pole glide moves its middle a share of the way, then its value a share of the way to the middle")
{
    devices::TwoPoleGlide glide;
    glide.jump (0.0f);

    glide.step (1.0f, 0.5f, 1.0e-6f);
    CHECK (glide.middle == 0.5f);
    CHECK (glide.value == 0.25f);

    glide.step (1.0f, 0.5f, 1.0e-6f);
    CHECK (glide.middle == 0.75f);
    CHECK (glide.value == 0.5f);
    CHECK_FALSE (glide.isAt (1.0f));

    // It lands once both are near enough, and not while one is still away.
    glide.jump (0.0f);
    glide.middle = 0.999f;
    glide.value = 0.5f;
    glide.step (1.0f, 0.5f, 0.01f);
    CHECK_FALSE (glide.isAt (1.0f));

    glide.middle = glide.value = 0.999f;
    glide.step (1.0f, 0.5f, 0.01f);
    CHECK (glide.isAt (1.0f));
}

TEST_CASE ("A line goes from where it is to its value in even steps over its samples, and is its value from its end on")
{
    devices::LineGlide line;
    line.jump (1.0f);
    line.glide (3.0f, 4);

    CHECK (line.isMoving());
    CHECK (line.at (1) == 1.5f);
    CHECK (line.at (2) == 2.0f);
    CHECK (line.at (4) == 3.0f);
    CHECK (line.at (5) == 3.0f);

    // However its samples are cut into stretches, it goes the same way.
    line.advance (1);
    CHECK (line.now() == 1.5f);
    line.advance (2);
    CHECK (line.now() == 2.5f);
    CHECK (line.at (1) == 3.0f);
    line.advance (10);
    CHECK_FALSE (line.isMoving());
    CHECK (line.now() == 3.0f);

    // A new line starts where it is, part way along the last.
    line.jump (0.0f);
    line.glide (8.0f, 8);
    line.advance (2);
    line.glide (0.0f, 2);
    CHECK (line.from == 2.0f);
    CHECK (line.at (1) == 1.0f);
    CHECK (line.at (2) == 0.0f);

    // A line from a value to itself adds nothing, bit for bit.
    line.jump (0.1f);
    line.glide (0.1f, 3);

    for (int k = 0; k <= 4; ++k)
        CHECK (line.at (k) == 0.1f);
}
