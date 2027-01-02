// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite's own readers of sound files give past a sound's end (M4aFile.cpp, Mp3File.cpp).
#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>

namespace phazite
{
// Makes silent what of a read is past a sound's end, as juce::AudioFormatReader::readSamples() is asked for it, and returns how many
// samples from its start on aren't: none for one that begins there, however far. In place of JUCE's own
// clearSamplesBeyondAvailableLength(), which counts them in 32 bits, so that a read from between 2^31 and 2^32 samples past the
// end is left some, more than it has room for. JUCE workaround W117 (docs/juce-workarounds.md).
inline int silencePastEnd (int* const* destination, int numDestChannels, int startOffset, juce::int64 start, int numSamples,
                           juce::int64 length) noexcept
{
    const auto left = (int) juce::jlimit<juce::int64> (0, numSamples, length - start);

    for (int channel = 0; channel < numDestChannels; ++channel)
        if (destination[channel] != nullptr)
            std::fill_n (destination[channel] + startOffset + left, numSamples - left, 0);

    return left;
}
} // namespace phazite
