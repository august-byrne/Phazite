// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SampleSource.h"

#include <algorithm>
#include <utility>

namespace phazite::devices
{
namespace
{
    juce::AudioBuffer<float> keepTwoChannels (juce::AudioBuffer<float> samples)
    {
        if (samples.getNumChannels() <= 2)
            return samples;

        juce::AudioBuffer<float> two (2, samples.getNumSamples());

        for (int channel = 0; channel < 2; ++channel)
            two.copyFrom (channel, 0, samples, channel, 0, samples.getNumSamples());

        return two;
    }
} // namespace

SamplesInMemory::SamplesInMemory (juce::AudioBuffer<float> samples, double sampleRate)
    : audio (keepTwoChannels (std::move (samples))),
      rate (sampleRate > 0.0 ? sampleRate : 44100.0)
{
}

const float* SamplesInMemory::getSamples (int channel, std::int64_t start, int& numSamples) noexcept
{
    const auto length = (std::int64_t) audio.getNumSamples();

    if (start < 0 || start >= length || numSamples < 1 || ! juce::isPositiveAndBelow (channel, audio.getNumChannels()))
        return nullptr;

    numSamples = (int) std::min ((std::int64_t) numSamples, length - start);
    return audio.getReadPointer (channel, (int) start);
}
} // namespace phazite::devices
