// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ImpulseResponse.h"
#include "devices/dsp/Random.h"
#include "devices/dsp/SincReader.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace phazite::devices::impulse
{
namespace
{
    // Each side's noise, from a seed of its own.
    constexpr std::array<std::uint32_t, 2> shapeSeeds { 0x52657631u, 0x52657632u };

    // A raised cosine from 1 down to 0 as `along` goes from 0 to 1.
    double fadeOut (double along) noexcept
    {
        return along <= 0.0 ? 1.0 : along >= 1.0 ? 0.0 : 0.5 * (1.0 + std::cos (std::numbers::pi * along));
    }

    // The most samples the reader's kernel steps over and still takes away all that would fold back (dsp/SincReader.h).
    constexpr double mostStep = 8.0;

    bool goesOn (const KeepGoing& keepGoing)
    {
        return keepGoing == nullptr || keepGoing();
    }

    // One side's samples, `count` of them, read `step` apart from the first into `length` taps: an octave down first while
    // the step is over mostStep, each octave half the samples to step over. False if given up.
    bool readSide (const float* samples, int count, double step, int length, std::vector<float>& taps, const KeepGoing& keepGoing)
    {
        std::vector<float> halved;

        while (step > mostStep && count > 1)
        {
            std::vector<float> next ((size_t) ((count + 1) / 2));
            dsp::SincReader::halve (samples, count, next.data());
            halved = std::move (next);
            samples = halved.data();
            count = (int) halved.size();
            step *= 0.5;

            if (! goesOn (keepGoing))
                return false;
        }

        const dsp::SincReader reader;
        taps.resize ((size_t) std::max (0, length));

        for (int from = 0; from < length; from += partSamples)
        {
            for (int i = from; i < std::min (length, from + partSamples); ++i)
                taps[(size_t) i] = reader.read (samples, count, (double) i * step, step);

            if (! goesOn (keepGoing))
                return false;
        }

        return true;
    }

    // Each side read `step` of its samples apart, from its first, into so many. Nothing if given up.
    Taps readAt (const Taps& from, double step, int length, double sampleRate, const KeepGoing& keepGoing)
    {
        Taps read;
        read.numSides = from.numSides;
        read.sampleRate = sampleRate;

        for (int side = 0; side < from.numSides; ++side)
        {
            const auto& samples = from.sides[(size_t) side];

            if (! readSide (samples.data(), (int) samples.size(), step, length, read.sides[(size_t) side], keepGoing))
                return {};
        }

        return read;
    }

    void scale (Taps& taps, double gain) noexcept
    {
        for (int side = 0; side < taps.numSides; ++side)
            for (auto& tap : taps.sides[(size_t) side])
                tap = (float) (tap * gain);
    }
} // namespace

double getSizeSpeed (double size) noexcept
{
    return std::pow (2.0, 1.0 - 2.0 * std::clamp (size, 0.0, 1.0));
}

double getSoundEndSeconds (double soundSeconds, double size) noexcept
{
    return std::min (longestSeconds, std::min (soundSeconds, longestSeconds) / getSizeSpeed (size));
}

double getEnergy (const Taps& taps) noexcept
{
    auto energy = 0.0;

    for (int side = 0; side < taps.numSides; ++side)
        for (const auto tap : taps.sides[(size_t) side])
            energy += (double) tap * (double) tap;

    return taps.numSides > 0 ? energy / taps.numSides : 0.0;
}

double getDecayFade (double seconds, double decaySeconds) noexcept
{
    const auto fadeLength = decayFadeShare * decaySeconds;
    return fadeLength > 0.0 ? fadeOut ((seconds - (decaySeconds - fadeLength)) / fadeLength) : (seconds < decaySeconds ? 1.0 : 0.0);
}

Taps takeIn (const Sound& sound, double sampleRate, const KeepGoing& keepGoing)
{
    const auto numChannels = std::min (2, sound.audio.getNumChannels());
    const auto numSamples = sound.audio.getNumSamples();

    if (numChannels <= 0 || numSamples <= 0 || sound.sampleRate <= 0.0 || sampleRate <= 0.0)
        return {};

    // Its silence at the start trimmed: up to its first sample within trimDecibels of its loudest, on either side.
    auto loudest = 0.0f;

    for (int channel = 0; channel < numChannels; ++channel)
        loudest = std::max (loudest, sound.audio.getMagnitude (channel, 0, numSamples));

    if (loudest <= 0.0f || ! std::isfinite (loudest))
        return {};

    const auto threshold = loudest * (float) juce::Decibels::decibelsToGain (trimDecibels);
    auto first = numSamples;

    for (int channel = 0; channel < numChannels; ++channel)
    {
        const auto* samples = sound.audio.getReadPointer (channel);

        for (int i = 0; i < std::min (first, numSamples); ++i)
            if (std::abs (samples[i]) >= threshold)
            {
                first = i;
                break;
            }
    }

    // At the engine's rate, its first longestSeconds, read straight from the sound: copied as it is at the same rate, and
    // otherwise only as much of it read between its samples as those taps and the reader's kernel reach.
    const auto step = sound.sampleRate / sampleRate;
    const auto available = numSamples - first;
    const auto length = std::min ((int) std::ceil (available / step), (int) std::lround (longestSeconds * sampleRate));
    const auto reached =
        std::min (available, (int) std::ceil (length * step) + dsp::SincReader::zeroCrossings * (int) std::ceil (step) + 1);
    Taps taken;
    taken.numSides = numChannels;
    taken.sampleRate = sampleRate;

    for (int channel = 0; channel < numChannels; ++channel)
    {
        const auto* samples = sound.audio.getReadPointer (channel) + first;
        auto& taps = taken.sides[(size_t) channel];

        if (juce::exactlyEqual (step, 1.0))
            taps.assign (samples, samples + length);
        else if (! readSide (samples, reached, step, length, taps, keepGoing))
            return {};
    }

    if (! goesOn (keepGoing))
        return {};

    // A sound cut at longestSeconds fades out over its last cutFadeSeconds.
    if (available / step > longestSeconds * sampleRate)
    {
        const auto fadeSamples = cutFadeSeconds * sampleRate;

        for (int side = 0; side < taken.numSides; ++side)
            for (int i = 0; i < length; ++i)
                taken.sides[(size_t) side][(size_t) i] *= (float) fadeOut ((i - (length - fadeSamples)) / fadeSamples);
    }

    // Its level made even.
    if (const auto energy = getEnergy (taken); energy > 0.0)
        scale (taken, std::min (mostGain, std::sqrt (targetEnergy / energy)));

    return taken;
}

Taps shapeSound (const Taps& takenIn, double decaySeconds, double size, const KeepGoing& keepGoing)
{
    const auto rate = takenIn.sampleRate;

    if (takenIn.getLength() == 0 || rate <= 0.0)
        return {};

    // Read slower or faster, its energy kept, as long as it then is, no longer than longestSeconds, nor than the Decay.
    const auto speed = getSizeSpeed (size);
    const auto stretched = std::ceil (takenIn.getLength() / speed);
    const auto length = (int) std::min ({ stretched, std::ceil (decaySeconds * rate), longestSeconds * rate });
    Taps shaped;

    if (juce::exactlyEqual (speed, 1.0))
    {
        // As it is, up to where it ends: only that much copied.
        shaped.numSides = takenIn.numSides;
        shaped.sampleRate = rate;

        for (int side = 0; side < shaped.numSides; ++side)
        {
            const auto& from = takenIn.sides[(size_t) side];
            shaped.sides[(size_t) side].assign (from.begin(), from.begin() + std::max (0, length));
        }
    }
    else
    {
        shaped = readAt (takenIn, speed, length, rate, keepGoing);
    }

    if (shaped.numSides == 0 || ! goesOn (keepGoing))
        return {};

    // Its energy kept: what the part of the sound it read held, spread over its new length. Read faster, what lies above the
    // rate's half once it is read so leaves (half of white noise's energy at twice as fast), and is made up for, by four
    // times the energy at the most.
    if (! juce::exactlyEqual (speed, 1.0))
    {
        const auto read = (size_t) std::min ((double) takenIn.getLength(), std::ceil (length * speed));
        auto before = 0.0, after = 0.0;

        for (int side = 0; side < shaped.numSides; ++side)
        {
            const auto& from = takenIn.sides[(size_t) side];
            const auto& to = shaped.sides[(size_t) side];

            for (size_t i = 0; i < read; ++i)
                before += (double) from[i] * from[i];

            for (const auto sample : to)
                after += (double) sample * sample;
        }

        if (after > 0.0)
            scale (shaped, std::sqrt (std::min (4.0 * speed, before / after)));
    }

    // A response stretched past longestSeconds fades out as one cut there does; then the Decay's fade.
    const auto cutAt = stretched > longestSeconds * rate ? longestSeconds * rate : -1.0;

    for (int side = 0; side < shaped.numSides; ++side)
    {
        for (int i = 0; i < length; ++i)
        {
            auto gain = getDecayFade (i / rate, decaySeconds);

            if (cutAt > 0.0)
                gain *= fadeOut ((i - (cutAt - cutFadeSeconds * rate)) / (cutFadeSeconds * rate));

            shaped.sides[(size_t) side][(size_t) i] *= (float) gain;
        }
    }

    return shaped;
}

Taps makeShape (Source source, double decaySeconds, double sampleRate, const KeepGoing& keepGoing)
{
    if (source == Source::sound || sampleRate <= 0.0)
        return {};

    Taps shape;
    shape.numSides = 2;
    shape.sampleRate = sampleRate;
    const auto length = std::max (1, (int) std::lround (std::clamp (decaySeconds, 0.0, longestSeconds) * sampleRate));
    const auto fadeSamples = (source == Source::reverse ? reverseFadeSeconds : gateFadeSeconds) * sampleRate;

    for (int side = 0; side < 2; ++side)
    {
        dsp::Random random (shapeSeeds[(size_t) side]);
        auto& taps = shape.sides[(size_t) side];
        taps.resize ((size_t) length);

        for (int i = 0; i < length; ++i)
        {
            // Reverse rises by 60 dB to its end; Gate holds. Both end in a short fade.
            const auto rise = source == Source::reverse ? std::pow (10.0, 3.0 * ((i + 1.0) / length - 1.0)) : 1.0;
            const auto end = fadeOut ((i - (length - fadeSamples)) / fadeSamples);
            taps[(size_t) i] = (float) (random.nextBipolar() * rise * end);

            if ((i + 1) % partSamples == 0 && ! goesOn (keepGoing))
                return {};
        }
    }

    if (const auto energy = getEnergy (shape); energy > 0.0)
        scale (shape, std::sqrt (targetEnergy / energy));

    return shape;
}
} // namespace phazite::devices::impulse
