// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CaptureStage.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::devices::amp
{
namespace
{
    int getLatencyOf (const Capture* capture, double sampleRate)
    {
        return capture != nullptr && sampleRate > 0.0 ? RateMatch::getLatency (capture->getDetails().sampleRate, sampleRate) : 0;
    }
} // namespace

// The thread that makes the live models, woken by releaseUnused().
class CaptureStage::Worker final : public juce::Thread
{
public:
    explicit Worker (CaptureStage& owner)
        : juce::Thread ("Amp capture"),
          stage (owner)
    {
    }

    void run() override
    {
        while (! threadShouldExit())
            if (wait (-1) && ! threadShouldExit())
                stage.buildWanted();
    }

private:
    CaptureStage& stage;
};

CaptureStage::CaptureStage() = default;

CaptureStage::~CaptureStage()
{
    // Woken and waited for, never ended by force: at most until the model it is making is made, some milliseconds (a second or
    // two for the largest network that plays: CaptureFile.cpp).
    if (worker != nullptr)
    {
        worker->signalThreadShouldExit();
        worker->notify();
        worker->stopThread (-1);
    }
}

void CaptureStage::setCapture (std::shared_ptr<const Capture> newCapture)
{
    if (shown == newCapture)
        return;

    shown = newCapture;
    const std::lock_guard guard (lock);
    capture = std::move (newCapture);
    ++number;
    currentNumber.store (number);
}

int CaptureStage::getWantedLatency() const
{
    return getLatencyOf (shown.get(), sampleRate); // the rate changes only as it is prepared, on this thread or before it plays
}

std::size_t CaptureStage::getModelsHeld() const
{
    const std::lock_guard guard (lock);
    return owned.size();
}

bool CaptureStage::isSettled() const
{
    const std::lock_guard guard (lock);
    return madeNumber == number && answeredAsks == asks.load() && pending.load() == nullptr;
}

void CaptureStage::freeDroppedLocked()
{
    const auto scope = dropFifo.read (dropFifo.getNumReady());
    scope.forEach (
        [this] (int index)
        {
            const auto* gone = dropped[(size_t) index];
            std::erase_if (owned, [gone] (const std::unique_ptr<Voice>& each) { return each.get() == gone; });
        });
}

std::unique_ptr<CaptureStage::Voice> CaptureStage::make (const Capture* of, std::uint32_t captureNumber, double rate)
{
    auto voice = std::make_unique<Voice>();
    voice->number = captureNumber;

    // A capture was made to play once as it was read (readCapture()), so it can be made again.
    if (of != nullptr)
        if (auto model = of->makeModel())
            voice->player = std::make_unique<RateMatch> (std::move (model), of->getDetails().sampleRate, rate);

    return voice;
}

void CaptureStage::prepare (double newSampleRate)
{
    const std::lock_guard guard (lock);
    ++generation;
    sampleRate = newSampleRate;
    latency = getLatencyOf (capture.get(), newSampleRate);

    // What it played is let go of.
    pending.store (nullptr);
    played = next = nullptr;
    owned.clear();
    dropFifo.reset();
    asks.store (0);
    answeredAsks = 0;
    madeNumber = 0;
    level = 1.0f;
    levelStep = (float) (1.0 / std::max (1.0, fadeSeconds * newSampleRate));
    hasAsked = isUnfresh = hasWaited = false;

    // Nothing to make where it holds no capture.
    if (capture == nullptr)
    {
        owned.push_back (make (nullptr, number, newSampleRate));
        played = owned.back().get();
        madeNumber = number;
    }
}

bool CaptureStage::isNeededLocked() const
{
    return sampleRate > 0.0 && (madeNumber != number || answeredAsks != asks.load()) && getLatencyOf (capture.get(), sampleRate) == latency;
}

void CaptureStage::releaseUnused()
{
    auto needed = false;

    {
        const std::lock_guard guard (lock);
        freeDroppedLocked();
        needed = isNeededLocked();

        if (needed && worker == nullptr)
        {
            worker = std::make_unique<Worker> (*this);
            worker->startThread();
        }
    }

    if (needed)
        worker->notify();
}

void CaptureStage::buildWanted()
{
    std::shared_ptr<const Capture> wanted;
    std::uint32_t wantedNumber = 0, wantedGeneration = 0, metAsks = 0;
    double rate = 0.0;

    {
        const std::lock_guard guard (lock);

        if (! isNeededLocked())
            return;

        wanted = capture;
        wantedNumber = number;
        wantedGeneration = generation;
        metAsks = asks.load();
        rate = sampleRate;
    }

    // Made without the lock: the message thread doesn't wait for it.
    auto voice = make (wanted.get(), wantedNumber, rate);
    const std::lock_guard guard (lock);

    if (wantedGeneration != generation || wantedNumber != number)
        return; // prepared again, or another capture: made when it is next woken

    madeNumber = wantedNumber;
    answeredAsks = metAsks;
    ++modelsMade;
    auto* given = voice.get();
    owned.push_back (std::move (voice));

    // One made before and never taken is freed now: the audio thread didn't take it, as it was still there to take back.
    if (auto* old = pending.exchange (given); old != nullptr)
        std::erase_if (owned, [old] (const std::unique_ptr<Voice>& each) { return each.get() == old; });
}

void CaptureStage::makeNow()
{
    const std::lock_guard guard (lock);
    freeDroppedLocked();

    if (getLatencyOf (capture.get(), sampleRate) != latency)
        return;

    auto voice = make (capture.get(), number, sampleRate);
    ++modelsMade;
    madeNumber = number;
    drop (played);
    drop (next);
    next = nullptr;
    played = voice.get();
    owned.push_back (std::move (voice));
}

void CaptureStage::drop (const Voice* gone) noexcept
{
    if (gone == nullptr)
        return;

    // Never full: a model is taken only while four places are free (take()), and each taken lets go of one at most. Were it
    // full, the model would be freed with the stage.
    const auto scope = dropFifo.write (1);

    if (scope.blockSize1 > 0)
        dropped[(size_t) scope.startIndex1] = gone;
}

void CaptureStage::take() noexcept
{
    if (dropFifo.getFreeSpace() < 4)
        return;

    if (auto* made = pending.exchange (nullptr); made != nullptr)
    {
        drop (next);
        next = made;
        hasAsked = false;
    }
}

void CaptureStage::swap() noexcept
{
    drop (played);
    played = next;
    next = nullptr;
}

void CaptureStage::reset() noexcept
{
    take();
    level = 1.0f;

    if (next != nullptr && (played == nullptr || played->hasHeard || next->number != played->number))
        swap();

    isUnfresh = played != nullptr && played->player != nullptr && played->hasHeard;
}

void CaptureStage::play (float* const* channels, int numChannels, int from, int length) noexcept
{
    auto* left = channels[0] + from;
    auto* right = numChannels > 1 ? channels[1] + from : nullptr;

    if (played == nullptr)
    {
        hasWaited = true;
        std::fill (left, left + length, 0.0f);

        if (right != nullptr)
            std::fill (right, right + length, 0.0f);

        return;
    }

    if (played->player != nullptr)
    {
        auto heard = false;

        for (int i = 0; i < length; ++i)
        {
            const auto sample = right != nullptr ? 0.5 * ((double) left[i] + (double) right[i]) : (double) left[i];
            monoIn[(size_t) i] = sample;
            heard = heard || std::abs (sample) > 0.0;
        }

        played->hasHeard = played->hasHeard || heard;
        played->player->process (monoIn.data(), monoOut.data(), length);

        for (int i = 0; i < length; ++i)
        {
            const auto sample = (float) monoOut[(size_t) i];
            left[i] = std::isfinite (sample) ? sample : 0.0f;

            if (right != nullptr)
                right[i] = left[i];
        }
    }

    // Out of a capture that another waits to follow, and into one that has just come.
    const auto isLeaving = next != nullptr && next->number != played->number;

    if (! isLeaving && level >= 1.0f)
        return;

    for (int i = 0; i < length; ++i)
    {
        level = std::clamp (level + (isLeaving ? -levelStep : levelStep), 0.0f, 1.0f);
        left[i] *= level;

        if (right != nullptr)
            right[i] *= level;
    }
}

void CaptureStage::process (float* const* channels, int numChannels, int numSamples, bool rendering) noexcept
{
    take();

    if (rendering && (played == nullptr || isUnfresh || played->number != currentNumber.load()))
        makeNow();

    isUnfresh = false;

    // The first model: from its first sample on, or faded in where silence played before it was ready.
    if (played == nullptr && next != nullptr)
    {
        level = hasWaited ? 0.0f : 1.0f;
        swap();
    }

    for (int done = 0; done < numSamples; done += maxModelFrames)
    {
        // What it changes from has faded out.
        if (next != nullptr && next->number != played->number && level <= 0.0f)
            swap();

        play (channels, numChannels, done, std::min (maxModelFrames, numSamples - done));
    }

    // Heard, with nothing ready for a reset: ask for it, once.
    if (! rendering && next == nullptr && ! hasAsked && played != nullptr && played->player != nullptr && played->hasHeard)
    {
        hasAsked = true;
        asks.fetch_add (1);
    }
}
} // namespace phazite::devices::amp
