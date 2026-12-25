// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WavePicture.h"
#include "devices/dsp/Oscillators.h"
#include "devices/dsp/SyncedLfo.h"
#include "devices/modulation/Modulation.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>

namespace phazite::ui
{
namespace
{
    // The random waves' levels, from -1 to 1, one a cycle: a fixed pattern that wanders the whole height, never juce::Random,
    // so that the picture is the same every time.
    constexpr float randomLevels[] = { 0.35f, -0.65f, 0.85f, -0.15f, -0.9f, 0.55f };

    // A point of the box for a place across it (0 to 1) and a level (-1 at its bottom to 1 at its top).
    juce::Point<float> at (juce::Rectangle<float> box, float place, float level)
    {
        return { box.getX() + place * box.getWidth(), box.getCentreY() - level * box.getHeight() * 0.5f };
    }

    // One cycle of a periodic wave, from -1 to 1 at each point of its cycle, sampled across the box. Where it jumps between two
    // samples (a square's edge, a staircase's step), the line goes straight up or down there, at a sample, which falls on each
    // step of a staircase of four or eight and on a square's middle.
    juce::Path drawCycle (juce::Rectangle<float> box, const std::function<float (float phase)>& levelAt)
    {
        constexpr int samples = 48; // a whole number of every staircase's steps
        // A jump: more than the steepest smooth wave, a sine, moves between two samples (2 pi / 48 of its -1 to 1), less than the
        // least step of a staircase, the eight steps' (2 / 7).
        constexpr float jump = 0.25f;
        constexpr float sineMove = 2.0f * juce::MathConstants<float>::pi / (float) samples, leastStep = 2.0f / 7.0f;
        static_assert (sineMove < jump && jump < leastStep);
        juce::Path line;
        auto last = levelAt (0.0f);
        line.startNewSubPath (at (box, 0.0f, last));

        for (int i = 1; i <= samples; ++i)
        {
            const auto place = (float) i / (float) samples;
            const auto level = levelAt (std::min (place, 1.0f));

            if (std::abs (level - last) > jump)
                line.lineTo (at (box, place, last));

            line.lineTo (at (box, place, level));
            last = level;
        }

        return line;
    }

    // Levels held a step each across the box (a random wave held a cycle each): straight up or down from one to the next.
    juce::Path drawHeld (juce::Rectangle<float> box, int steps)
    {
        juce::Path line;
        line.startNewSubPath (at (box, 0.0f, randomLevels[0]));

        for (int step = 0; step < steps; ++step)
        {
            const auto end = (float) (step + 1) / (float) steps;
            line.lineTo (at (box, end, randomLevels[step]));

            if (step + 1 < steps)
                line.lineTo (at (box, end, randomLevels[step + 1]));
        }

        return line;
    }

    // Glides from one level to the next, a cycle each, as a modulator's noise plays them (devices::getNoiseValue()).
    juce::Path drawGlides (juce::Rectangle<float> box, int cycles)
    {
        constexpr int samplesPerCycle = 8;
        juce::Path line;
        line.startNewSubPath (at (box, 0.0f, randomLevels[0]));

        for (int cycle = 0; cycle < cycles; ++cycle)
            for (int i = 1; i <= samplesPerCycle; ++i)
            {
                const auto phase = (float) i / (float) samplesPerCycle;
                const auto level = devices::getNoiseValue (randomLevels[cycle], randomLevels[cycle + 1], phase);
                line.lineTo (at (box, ((float) cycle + phase) / (float) cycles, level));
            }

        return line;
    }

    // The oscillators' four, as the Synth's sub and the FM synth's operators show them.
    juce::Path drawOscillator (int option, juce::Rectangle<float> box)
    {
        constexpr int points = 24;
        juce::Path line;

        for (int i = 0; i <= points; ++i)
        {
            const auto place = (float) i / (float) points;
            const auto value = option == 0   ? std::sin (juce::MathConstants<float>::twoPi * place)
                               : option == 1 ? (place < 0.25f   ? 4.0f * place
                                                : place < 0.75f ? 2.0f - 4.0f * place
                                                                : 4.0f * place - 4.0f)
                               : option == 2 ? (i == points ? -1.0f : 1.0f - 2.0f * place)
                                             : (place < 0.5f ? 1.0f : -1.0f);

            if (i == 0)
                line.startNewSubPath (at (box, place, value));
            else
                line.lineTo (at (box, place, value));
        }

        return line;
    }
} // namespace

juce::Path makeWavePicture (WaveSet set, int option, juce::Rectangle<float> box)
{
    constexpr int heldSteps = 5, glides = 5;
    static_assert (std::size (randomLevels) > (size_t) glides && std::size (randomLevels) >= (size_t) heldSteps);

    switch (set)
    {
        case WaveSet::oscillator:
            return drawOscillator (option, box);
        case WaveSet::lfo:
        {
            using devices::dsp::LfoShape;
            const auto shape = (LfoShape) juce::jlimit (0, (int) LfoShape::random, option);

            if (shape == LfoShape::random)
                return drawHeld (box, heldSteps);

            return drawCycle (box, [shape] (float phase) { return devices::dsp::Lfo::getValue (shape, phase); });
        }
        case WaveSet::sweep:
        {
            using Shape = devices::dsp::SyncedLfo::Shape;
            const auto shape = option == 1 ? Shape::triangle : Shape::sine;
            return drawCycle (box, [shape] (float phase) { return devices::dsp::SyncedLfo::getValue (shape, phase); });
        }
        case WaveSet::modulator:
        {
            using devices::LfoWave;
            const auto wave = (LfoWave) juce::jlimit (0, (int) LfoWave::noise, option);

            if (wave == LfoWave::random)
                return drawHeld (box, heldSteps);

            if (wave == LfoWave::noise)
                return drawGlides (box, glides);

            // From 0 to 1, as its levels are, across the box's height.
            return drawCycle (box, [wave] (float phase) { return 2.0f * devices::getWaveValue (wave, phase) - 1.0f; });
        }
    }

    return {};
}

OptionPicture getWavePictures (WaveSet set)
{
    return [set] (int option, juce::Rectangle<float> box) { return makeWavePicture (set, option, box); };
}
} // namespace phazite::ui
