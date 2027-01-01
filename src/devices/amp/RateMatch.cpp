// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RateMatch.h"

#include <juce_core/juce_core.h>

// r8brain-free-src's code is third-party, so its warnings are off, and Windows.h's macros with it, as in the engine's
// Resampler.cpp, which says why.
#if defined(_MSC_VER)
 #pragma warning(push, 0)
 #ifndef NOMINMAX
  #define NOMINMAX 1
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN 1
 #endif
#endif

#include <CDSPResampler.h>

#if defined(_MSC_VER)
 #pragma warning(pop)
#endif

#include <algorithm>
#include <cstddef>
#include <map>
#include <mutex>
#include <utility>

namespace phazite::devices::amp
{
namespace
{
    constexpr double transitionBand = 15.0; // percent of the lower rate's band
    constexpr double stopbandDecibels = 100.0;

    // How far the two may be behind, past what was measured: a sample each, should a rate's ratio fall otherwise later on.
    constexpr int margin = 2;
} // namespace

// There and back.
struct RateMatch::Resamplers
{
    Resamplers (double captureRate, double sampleRate)
        : toCapture (sampleRate, captureRate, maxModelFrames, transitionBand, stopbandDecibels),
          back (captureRate, sampleRate, maxModelFrames, transitionBand, stopbandDecibels)
    {
    }

    r8b::CDSPResampler toCapture, back;
};

RateMatch::RateMatch (std::unique_ptr<Model> played, double captureRate, double sampleRate)
    : model (std::move (played))
{
    if (juce::exactlyEqual (captureRate, sampleRate))
        return;

    resamplers = std::make_unique<Resamplers> (captureRate, sampleRate);
    modelOut.resize ((size_t) maxModelFrames);

    // Room for the zeros it starts with and the most a block can add: each part of what the first resampler gives, through
    // the second.
    const auto parts = resamplers->toCapture.getMaxOutLen (maxModelFrames) / maxModelFrames + 1;
    const auto most = parts * resamplers->back.getMaxOutLen (maxModelFrames);
    numWaiting = getLatency (captureRate, sampleRate);
    waiting.assign ((size_t) (numWaiting + most + maxModelFrames), 0.0);
}

RateMatch::~RateMatch() = default;

void RateMatch::push (const double* samples, int count) noexcept
{
    const auto size = (int) waiting.size();
    jassert (numWaiting + count <= size);
    count = std::min (count, size - numWaiting);

    for (int i = 0; i < count; ++i)
        waiting[(size_t) ((readAt + numWaiting + i) % size)] = samples[i];

    numWaiting += count;
}

void RateMatch::process (const double* in, double* out, int numSamples) noexcept
{
    jassert (numSamples <= maxModelFrames);

    if (resamplers == nullptr)
    {
        model->process (in, out, numSamples);
        return;
    }

    // r8brain reads its input without changing it, and keeps what it gives out in its own buffers.
    double* atCaptureRate = nullptr;
    const auto count = resamplers->toCapture.process (const_cast<double*> (in), numSamples, atCaptureRate);

    for (int done = 0; done < count; done += maxModelFrames)
    {
        const auto length = std::min (maxModelFrames, count - done);
        model->process (atCaptureRate + done, modelOut.data(), length);
        double* given = nullptr;
        const auto numGiven = resamplers->back.process (modelOut.data(), length, given);
        push (given, numGiven);
    }

    const auto size = (int) waiting.size();
    jassert (numWaiting >= numSamples);
    const auto ready = std::min (numSamples, numWaiting);

    for (int i = 0; i < ready; ++i)
        out[i] = waiting[(size_t) ((readAt + i) % size)];

    std::fill (out + ready, out + numSamples, 0.0);
    readAt = (readAt + ready) % size;
    numWaiting -= ready;
}

int RateMatch::getLatency (double captureRate, double sampleRate)
{
    if (juce::exactlyEqual (captureRate, sampleRate))
        return 0;

    static std::mutex lock;
    static std::map<std::pair<double, double>, int> known;
    const std::lock_guard guard (lock);
    const auto rates = std::make_pair (captureRate, sampleRate);

    if (const auto found = known.find (rates); found != known.end())
        return found->second;

    // The most samples the two have taken and not given back, over silence a sample at a time: how much they give depends on
    // how much they have taken alone, not on its parts, so that no block is further behind. Long enough for each of their own
    // blocks to have come and gone several times.
    constexpr int measured = 16384;
    Resamplers pair (captureRate, sampleRate);
    auto taken = 0, given = 0, behind = 0;

    for (int i = 0; i < measured; ++i)
    {
        double silence = 0.0;
        double* atCaptureRate = nullptr;
        const auto count = pair.toCapture.process (&silence, 1, atCaptureRate);
        ++taken;

        for (int done = 0; done < count; done += maxModelFrames)
        {
            double* returned = nullptr;
            given += pair.back.process (atCaptureRate + done, std::min (maxModelFrames, count - done), returned);
        }

        behind = std::max (behind, taken - given);
    }

    return known[rates] = behind + margin;
}
} // namespace phazite::devices::amp
