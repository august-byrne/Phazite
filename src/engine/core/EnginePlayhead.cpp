// SPDX-License-Identifier: AGPL-3.0-or-later
// The engine's playhead (Engine.h): where it is, as any thread asks, from the stamps the audio thread leaves of each part once
// it has played (PlayheadClock.h), or where a locate asked it to be until a part from there has.
#include "Engine.h"
#include "devices/core/Clock.h"

#include <algorithm>

namespace phazite::engine
{
namespace
{
    // Whether the last locate asked for shows in no stamp yet: the audio thread hasn't taken it, or still plays the part it took
    // it in, which it stamps once it has played. Until then the latest stamp is of where the playhead was before.
    bool isLocateUnderWay (const TransportRequests& requests, const PlayheadStamps& stamps) noexcept
    {
        if (requests.isLocateWaiting())
            return true;

        const auto latest = stamps.getLatest();
        return latest.has_value() && latest->run != requests.getLocatesTaken().load();
    }
} // namespace

double Engine::getPlayheadBeat() const noexcept
{
    // On its way: where it will be.
    if (isLocateUnderWay (requests, playheadStamps))
        return requests.getAskedBeat();

    // From where the latest block started, by the time since. A block that started later than now (one of several the device
    // took at once, or blocks played faster than real time) shows where it starts.
    if (const auto latest = playheadStamps.getLatest())
        return latest->beat
               + std::clamp (devices::Clock::getMilliseconds() - latest->milliseconds, 0.0, 1.5 * latest->length)
                     * latest->beatsPerMillisecond;

    return requests.getAskedBeat();
}

double Engine::getPlayheadBeatAt (double milliseconds) const noexcept
{
    if (isLocateUnderWay (requests, playheadStamps))
        return requests.getAskedBeat();

    return playheadStamps.getBeatAt (milliseconds).value_or (requests.getAskedBeat());
}

PlayheadStamps::Place Engine::getPlayheadPlaceBefore (double milliseconds) const noexcept
{
    if (isLocateUnderWay (requests, playheadStamps))
        return { requests.getAskedBeat(), playheadStamps.getLatestRound() };

    // A block that went round the loop in the middle is stamped from where it started (publishPlayhead()).
    const auto* plan = plans.get();
    const auto looped = plan != nullptr && plan->loop.has_value();
    return playheadStamps
        .getPlaceBefore (devices::Clock::getMilliseconds(), milliseconds, looped ? plan->loop->start : 0.0, looped ? plan->loop->end : 0.0)
        .value_or (PlayheadStamps::Place { requests.getAskedBeat(), playheadStamps.getLatestRound() });
}

void Engine::publishPlayhead (double beat, double beatsPerSecond, double startMilliseconds, double lengthMilliseconds, std::uint32_t round,
                              bool wentRound) noexcept
{
    playheadStamps.publish ({ beat, startMilliseconds, beatsPerSecond / 1000.0, lengthMilliseconds,
                              requests.getLocatesTaken().load (std::memory_order_relaxed), round, wentRound });
}
} // namespace phazite::engine
