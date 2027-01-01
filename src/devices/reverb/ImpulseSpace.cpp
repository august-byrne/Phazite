// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ImpulseSpace.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>

namespace phazite::devices
{
namespace
{
    constexpr double shortestDecay = 0.2; // the Decay's least, the first step's
    constexpr double decayStep = 1.01;    // each step of the Decay 1 % longer than the one before
    constexpr double sizeSteps = 200.0;   // the Size in half percents
    constexpr std::uint64_t stepMask = 0x1fff, sizeMask = 0xff;
} // namespace

// The thread that makes the live responses, woken by releaseUnused().
class ImpulseSpace::Worker final : public juce::Thread
{
public:
    explicit Worker (ImpulseSpace& owner)
        : juce::Thread ("Reverb impulse"),
          space (owner)
    {
    }

    void run() override
    {
        while (! threadShouldExit())
            if (wait (-1) && ! threadShouldExit())
                space.buildWanted();
    }

private:
    ImpulseSpace& space;
};

std::uint64_t ImpulseSpace::getKey (const Recipe& recipe) noexcept
{
    const auto decay = std::max ((double) recipe.decay, shortestDecay);
    const auto decayIndex =
        (std::uint64_t) std::clamp (std::lround (std::log (decay / shortestDecay) / std::log (decayStep)), 0L, (long) stepMask);
    const auto sizeIndex = recipe.source == impulse::Source::sound
                               ? (std::uint64_t) std::clamp (std::lround ((double) recipe.size * sizeSteps), 0L, (long) sizeSteps)
                               : 0u;
    return 1u | ((std::uint64_t) recipe.source << 1) | (decayIndex << 3) | (sizeIndex << 16);
}

ImpulseSpace::Recipe ImpulseSpace::fromKey (std::uint64_t key) noexcept
{
    Recipe recipe;
    recipe.source = (impulse::Source) std::min ((int) ((key >> 1) & 3u), (int) impulse::Source::gate);
    recipe.decay = (float) (shortestDecay * std::pow (decayStep, (double) ((key >> 3) & stepMask)));
    recipe.size = (float) ((double) ((key >> 16) & sizeMask) / sizeSteps);
    return recipe;
}

ImpulseSpace::ImpulseSpace (double longestResponseSeconds)
    : longestResponse (longestResponseSeconds)
{
}

ImpulseSpace::~ImpulseSpace()
{
    // Woken and waited for, never ended by force: a build under way gives up after the part of its work it is in (a few
    // thousand samples, or a partition transformed), so this waits a few milliseconds at most.
    if (worker != nullptr)
    {
        worker->signalThreadShouldExit();
        worker->notify();
        worker->stopThread (-1);
    }
}

void ImpulseSpace::setSound (std::shared_ptr<const impulse::Sound> newSound)
{
    soundShown = newSound;
    const std::lock_guard guard (lock);
    sound = std::move (newSound);
    ++soundNumber;
    currentSound.store (soundNumber);
}

std::shared_ptr<const impulse::Sound> ImpulseSpace::getSound() const
{
    return soundShown;
}

void ImpulseSpace::watchBuilds (BuildWatcher newWatcher)
{
    const std::lock_guard guard (lock);
    watcher = std::move (newWatcher);
}

std::uint32_t ImpulseSpace::getSoundFor (std::uint64_t key) const noexcept
{
    return fromKey (key).source == impulse::Source::sound ? currentSound.load() : 0u;
}

void ImpulseSpace::freeDroppedLocked()
{
    const auto scope = dropFifo.read (dropFifo.getNumReady());
    scope.forEach (
        [this] (int index)
        {
            const auto* gone = dropped[(size_t) index];
            std::erase_if (owned, [gone] (const std::unique_ptr<Built>& each) { return each.get() == gone; });
        });
}

std::shared_ptr<const impulse::Taps> ImpulseSpace::takeInLocked()
{
    if (sound == nullptr)
        return {};

    if (takenIn == nullptr || takenInSound != soundNumber || ! juce::exactlyEqual (takenInRate, sampleRate))
    {
        takenIn = std::make_shared<const impulse::Taps> (impulse::takeIn (*sound, sampleRate));
        takenInSound = soundNumber;
        takenInRate = sampleRate;
    }

    return takenIn;
}

std::unique_ptr<ImpulseSpace::Built> ImpulseSpace::make (std::uint64_t key, std::uint32_t soundWanted, const impulse::Taps* taken,
                                                         double rate, const dsp::StagedConvolution::Layout& forLayout,
                                                         const impulse::KeepGoing& keepGoing)
{
    auto built = std::make_unique<Built>();
    built->key = key;
    built->sound = soundWanted;
    const auto recipe = fromKey (key);
    const auto taps = recipe.source != impulse::Source::sound ? impulse::makeShape (recipe.source, recipe.decay, rate, keepGoing)
                      : taken != nullptr                      ? impulse::shapeSound (*taken, recipe.decay, recipe.size, keepGoing)
                                                              : impulse::Taps {};

    if (keepGoing != nullptr && ! keepGoing())
        return nullptr;

    if (taps.getLength() > 0)
    {
        const std::array<const float*, 2> sides { taps.sides[0].data(), taps.sides[1].data() };
        built->response =
            dsp::StagedConvolution::makeResponse (forLayout, std::span (sides.data(), (size_t) taps.numSides), taps.getLength(), keepGoing);

        if (built->response == nullptr)
            return nullptr;

        built->seconds = (float) (built->response->length / rate);
    }

    return built;
}

void ImpulseSpace::prepare (double newSampleRate, bool wanted)
{
    const std::lock_guard guard (lock);
    ++generation;
    generationNow.store (generation); // a build for the one before gives up
    sampleRate = newSampleRate;
    const auto newLayout = dsp::StagedConvolution::makeLayout ((int) std::ceil (longestResponse * newSampleRate) + 1);

    // What it played is let go of; its convolution kept for the same layout.
    pending.store (nullptr);
    engine = nullptr;
    played = next = nullptr;
    owned.clear();
    dropFifo.reset();
    madeKey = 0;
    madeSound = 0;
    madeGeneration = generation;
    glideSamples = std::max (1, (int) std::lround (glideSeconds * newSampleRate));

    if (ownedEngine != nullptr && ! (layout == newLayout))
        ownedEngine.reset();

    layout = newLayout;

    if (wanted && ownedEngine == nullptr)
    {
        ownedEngine = std::make_unique<dsp::StagedConvolution>();
        ownedEngine->prepare (layout);
    }

    if (ownedEngine != nullptr)
    {
        ownedEngine->reset();
        ownedEngine->setPlayed (nullptr);
    }

    engine = ownedEngine.get();
    givenEngine.store (engine);
    seconds.store (0.0f);
}

void ImpulseSpace::releaseUnused()
{
    auto needed = false;

    {
        const std::lock_guard guard (lock);
        freeDroppedLocked();
        const auto key = wantedKey.load();

        if (key != 0 && sampleRate > 0.0)
        {
            const auto isSound = fromKey (key).source == impulse::Source::sound;
            const auto soundWanted = isSound ? soundNumber : 0u;
            needed = key != madeKey || soundWanted != madeSound || generation != madeGeneration;

            // Silence, with no convolution yet: none is made for it.
            if (isSound && sound == nullptr && ownedEngine == nullptr)
                needed = false;
        }

        if (needed && worker == nullptr)
        {
            worker = std::make_unique<Worker> (*this);
            worker->startThread();
        }
    }

    if (needed)
        worker->notify();
}

void ImpulseSpace::buildWanted()
{
    std::uint64_t key = 0;
    std::uint32_t soundWanted = 0, forGeneration = 0;
    double rate = 0.0;
    dsp::StagedConvolution::Layout forLayout;
    auto needsEngine = false;
    std::shared_ptr<const impulse::Taps> taken;
    std::shared_ptr<const impulse::Sound> toTakeIn;
    BuildWatcher watching;

    {
        const std::lock_guard guard (lock);
        watching = watcher;
        key = wantedKey.load();

        if (key == 0 || sampleRate <= 0.0)
            return;

        const auto isSound = fromKey (key).source == impulse::Source::sound;
        soundWanted = isSound ? soundNumber : 0u;

        if (key == madeKey && soundWanted == madeSound && generation == madeGeneration)
            return;

        forGeneration = generation;
        rate = sampleRate;
        forLayout = layout;
        needsEngine = ownedEngine == nullptr;

        if (isSound && sound != nullptr)
        {
            if (takenIn != nullptr && takenInSound == soundNumber && juce::exactlyEqual (takenInRate, rate))
                taken = takenIn;
            else
                toTakeIn = sound;
        }
    }

    // Made without the lock: the message thread doesn't wait for it. Given up between two parts of the work once it isn't
    // wanted: the space going (its thread told to stop) or prepared again.
    auto parts = 0;
    auto stopped = false;
    const std::function<bool()> shouldStop = [this, forGeneration]
    { return worker->threadShouldExit() || generationNow.load() != forGeneration; };

    const impulse::KeepGoing keepGoing = [&]
    {
        if (stopped)
            return false;

        ++parts;

        if (watching != nullptr)
            watching (parts, shouldStop);

        stopped = shouldStop();
        return ! stopped;
    };

    const auto giveUp = [this] { buildsGivenUp.fetch_add (1); };

    if (toTakeIn != nullptr)
    {
        auto takenNow = impulse::takeIn (*toTakeIn, rate, keepGoing);

        if (! keepGoing())
            return giveUp();

        taken = std::make_shared<const impulse::Taps> (std::move (takenNow));
    }

    auto built = make (key, soundWanted, taken.get(), rate, forLayout, keepGoing);

    if (built == nullptr || ! keepGoing())
        return giveUp();

    std::unique_ptr<dsp::StagedConvolution> newEngine;

    if (needsEngine)
    {
        newEngine = std::make_unique<dsp::StagedConvolution>();
        newEngine->prepare (forLayout);

        if (! keepGoing())
            return giveUp();
    }

    const std::lock_guard guard (lock);

    if (forGeneration != generation)
        return giveUp(); // prepared again since its last part: for another rate, or what it wants is made already

    if (toTakeIn != nullptr && soundWanted == soundNumber)
    {
        takenIn = taken;
        takenInSound = soundWanted;
        takenInRate = rate;
    }

    if (newEngine != nullptr && ownedEngine == nullptr)
    {
        ownedEngine = std::move (newEngine);
        givenEngine.store (ownedEngine.get());
    }

    madeKey = key;
    madeSound = soundWanted;
    madeGeneration = forGeneration;
    ++responsesMade;
    auto* given = built.get();
    owned.push_back (std::move (built));

    // One made before and never taken is freed now: the audio thread didn't take it, as it was still there to take back.
    if (auto* old = pending.exchange (given); old != nullptr)
        std::erase_if (owned, [old] (const std::unique_ptr<Built>& each) { return each.get() == old; });
}

void ImpulseSpace::makeNow (std::uint64_t key, std::uint32_t soundWanted)
{
    // A render's own: it waits for what it plays, and frees what it let go of itself.
    const std::lock_guard guard (lock);
    freeDroppedLocked();

    if (ownedEngine == nullptr)
    {
        ownedEngine = std::make_unique<dsp::StagedConvolution>();
        ownedEngine->prepare (layout);
        givenEngine.store (ownedEngine.get());
    }

    engine = ownedEngine.get();
    const auto taken = soundWanted != 0 ? takeInLocked() : nullptr;
    auto built = make (key, soundWanted, taken.get(), sampleRate, layout);
    madeKey = key;
    madeSound = soundWanted;
    madeGeneration = generation;
    ++responsesMade;
    const auto* given = built.get();
    owned.push_back (std::move (built));
    give (given);
}

void ImpulseSpace::drop (const Built* gone) noexcept
{
    if (gone == nullptr)
        return;

    // Never full: a response is taken only while two places are free (process()), and each taken lets go of one at most.
    // Were it full, the response would be freed with the space.
    const auto scope = dropFifo.write (1);

    if (scope.blockSize1 > 0)
        dropped[(size_t) scope.startIndex1] = gone;
}

void ImpulseSpace::give (const Built* built) noexcept
{
    if (! engine->hasHeard())
    {
        drop (played);
        drop (next);
        played = built;
        next = nullptr;
        engine->setPlayed (built->response.get());
        return;
    }

    next = built;
    engine->glideTo (built->response.get(), glideSamples);
}

void ImpulseSpace::settle() noexcept
{
    if (next != nullptr && ! engine->isGliding())
    {
        drop (played);
        played = next;
        next = nullptr;
    }
}

void ImpulseSpace::reset() noexcept
{
    if (engine == nullptr)
        return;

    engine->reset();
    settle();
}

void ImpulseSpace::leave() noexcept
{
    wantedKey.store (0, std::memory_order_relaxed);
}

std::size_t ImpulseSpace::getResponsesHeld() const
{
    const std::lock_guard guard (lock);
    return owned.size();
}

bool ImpulseSpace::plays (const Recipe& recipe) const noexcept
{
    const auto* given = next != nullptr ? next : played;
    const auto key = getKey (recipe);
    return given != nullptr && given->key == key && given->sound == getSoundFor (key);
}

bool ImpulseSpace::hasMade (const Recipe& recipe) const
{
    const std::lock_guard guard (lock);
    const auto key = getKey (recipe);
    return madeKey == key && madeSound == getSoundFor (key) && madeGeneration == generation;
}

void ImpulseSpace::run (const float* const* in, float* const* out, int numChannels, int from, int length) noexcept
{
    const std::array<const float*, 2> ins { in[0] + from, numChannels > 1 ? in[1] + from : in[0] + from };
    const std::array<float*, 2> outs { out[0] + from, numChannels > 1 ? out[1] + from : out[0] + from };
    engine->process (ins.data(), outs.data(), numChannels, length);
    settle();
}

void ImpulseSpace::process (const float* const* in, float* const* out, int numChannels, int length, const Recipe& recipe,
                            bool rendering) noexcept
{
    numChannels = std::clamp (numChannels, 1, 2);
    const auto key = getKey (recipe);
    const auto soundWanted = getSoundFor (key);
    wantedKey.store (key, std::memory_order_relaxed);

    if (engine == nullptr)
        engine = givenEngine.load();

    const auto differs = [&]
    {
        const auto* given = next != nullptr ? next : played;
        return given == nullptr || given->key != key || given->sound != soundWanted;
    };

    // Live: what was made, as the block begins, unless it still glides to the one before.
    if (! rendering && engine != nullptr && ! engine->isGliding() && dropFifo.getFreeSpace() >= 2)
        if (const auto* made = pending.exchange (nullptr); made != nullptr)
            give (made);

    // A render makes its first now.
    if (rendering && (engine == nullptr || (! engine->hasHeard() && differs())))
        makeNow (key, soundWanted);

    if (engine == nullptr)
    {
        for (int channel = 0; channel < numChannels; ++channel)
            std::fill (out[channel], out[channel] + length, 0.0f);

        return;
    }

    for (int done = 0; done < length;)
    {
        auto count = length - done;

        // A render, at each line of the largest partitions: what it wants, if that has changed and nothing glides.
        if (rendering)
        {
            const auto largest = (std::int64_t) engine->getLayout().getLargest();
            const auto at = engine->getSamplesHeard() % largest;

            if (at == 0 && engine->hasHeard() && ! engine->isGliding() && differs())
                makeNow (key, soundWanted);

            count = (int) std::min ((std::int64_t) count, largest - at);
        }

        run (in, out, numChannels, done, count);
        done += count;
    }

    seconds.store (std::max (played != nullptr ? played->seconds : 0.0f, next != nullptr ? next->seconds : 0.0f),
                   std::memory_order_relaxed);
}
} // namespace phazite::devices
