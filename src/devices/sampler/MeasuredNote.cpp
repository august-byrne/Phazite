// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MeasuredNote.h"
#include "devices/dsp/SpectralLoop.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>

namespace phazite::devices::measured
{
namespace
{
    using Vector = juce::FloatVectorOperations;

    constexpr double slowestFall = -4.0; // decibels a second, past the last level measured

    // A band's loop: every frequency between its edges, and 12 dB an octave less past them.
    std::vector<float> makeBand (double low, double high, double rate, std::uint32_t seed)
    {
        std::vector<float> power ((size_t) 1 << (noiseOrder - 1), 0.0f);
        const auto width = high - low, centre = low * high;

        for (size_t bin = 1; bin < power.size(); ++bin)
        {
            const auto frequency = (double) bin * rate / (double) (2 * power.size());
            const auto away = (frequency * frequency - centre) / (frequency * width);
            power[bin] = (float) (1.0 / (1.0 + away * away * away * away));
        }

        auto loop = dsp::makeLoopOfPower (power, seed);
        const auto length = loop.size();
        loop.resize (length + blockSize);
        std::copy_n (loop.begin(), blockSize, loop.begin() + (std::ptrdiff_t) length);
        return loop;
    }
} // namespace

Level::Level (std::span<const float> t, std::span<const float> l, After after)
    : times (t),
      levels (l),
      fall (after == After::holds ? 0.0
            : l.size() < 4        ? slowestFall
                                  : std::min (slowestFall, (double) (l.back() - l[l.size() - 4]) / (t.back() - t[t.size() - 4])))
{
}

double Level::at (double seconds) noexcept
{
    while (next < times.size() && times[next] <= seconds)
        ++next;

    if (next >= times.size())
        return levels.back() + fall * (seconds - times.back());

    const auto along = (seconds - times[next - 1]) / (times[next] - times[next - 1]);
    return levels[next - 1] + along * (levels[next] - levels[next - 1]);
}

double Level::getEnd (double under) const noexcept
{
    for (auto i = levels.size(); i-- > 0;)
        if (levels[i] > under)
            return i + 1 < levels.size() ? times[i + 1] : times[i] + (under - levels[i]) / fall;

    return 0.0;
}

Noise makeNoise (std::span<const float> edges, double rate)
{
    Noise loops;

    for (size_t band = 0; band + 1 < edges.size() && edges[band + 1] <= shareHeld * rate; ++band)
        loops.push_back (makeBand (edges[band], edges[band + 1], rate, (std::uint32_t) band + 1));

    return loops;
}

void addNoise (std::span<float> note, double rate, const std::vector<float>& loop, size_t from, Level level)
{
    std::array<float, blockSize> rising, gains;

    for (int i = 0; i < blockSize; ++i)
        rising[(size_t) i] = (float) i / (float) blockSize;

    auto gain = toGain (level.at (0.0));

    for (size_t start = 0; start < note.size(); start += blockSize)
    {
        const auto count = std::min ((size_t) blockSize, note.size() - start);
        const auto next = toGain (level.at ((double) (start + blockSize) / rate));
        Vector::fill (gains.data(), gain, blockSize);
        Vector::addWithMultiply (gains.data(), rising.data(), next - gain, blockSize);
        Vector::addWithMultiply (note.data() + start, loop.data() + (from + start) % (loop.size() - blockSize), gains.data(), count);
        gain = next;
    }
}

void fadeIn (std::span<float> note, double rate) noexcept
{
    const auto length = std::min (toSamples (rise, rate), (int) note.size());

    for (int i = 0; i < length; ++i)
        note[(size_t) i] *= 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * (float) i / (float) length);
}
} // namespace phazite::devices::measured
