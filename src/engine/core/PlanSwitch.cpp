// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PlanSwitch.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace phazite::engine
{
void PlanSwitch::prepare (int length) noexcept
{
    fadeLength = std::max (1, length);
    step = 1.0f / (float) (fadeLength + 1);
    reset();
}

void PlanSwitch::reset() noexcept
{
    realign = {};
    leave = {};
    switching = false;
}

void PlanSwitch::setPlayed (const Plan& plan) noexcept
{
    playedAlignment = plan.alignment;
    playedDepartures = plan.departures;
}

bool PlanSwitch::keepsPlayed (const Plan& given, bool canFade, int& fadingIn) noexcept
{
    // Fading on the plan it played (alive: kept in the part before, Handover::Block::keep()); a change of the delay
    // compensation that comes meanwhile dips what goes out too, and paths that go in a plan that comes meanwhile start
    // their own fades, which the plan played is kept for.
    if (isKeeping())
    {
        if (! realign.dipped && canFade && given.alignment != playedAlignment)
            startRealign (fadingIn);

        if (canFade && given.departures != (leave.active ? leave.upTo : playedDepartures))
            startLeave (given.departures);

        // (Stopped, the hold counts down as it was: what the paths hold plays out after a stop, and would play again what
        // the hold keeps out. A jump's landing ends it: endHold().)
        if (canFade)
            holdAcrossLeave (given);

        return true;
    }

    // Faded: the new plan, fading in if what goes out dipped. (Whatever ended the keeping: a dip or a leave is never left
    // behind once nothing keeps the plan played, a hold ended by a stop or a jump at a part's start too.)
    if (std::exchange (switching, false) || realign.dipped || leave.active)
    {
        if (std::exchange (realign.dipped, false))
            fadingIn = fadeLength;

        realign.hold = 0;
        realign.walked = false;
        leave = {};
        return false;
    }

    if (! canFade)
        return false;

    // Its delay compensation changed (a path's delay that goes on playing): what goes out fades out first, from where it
    // is (fading in after another, which it joins). Paths gone: they alone fade out first.
    const auto realigns = given.alignment != playedAlignment;
    const auto departs = given.departures != playedDepartures;

    if (! realigns && ! departs)
        return false;

    if (realigns)
        startRealign (fadingIn);

    if (departs)
        startLeave (given.departures);

    holdAcrossLeave (given);
    return true;
}

void PlanSwitch::advance (int numSamples) noexcept
{
    const auto wasKeeping = isKeeping();
    realign.left = std::max (0, realign.left - numSamples);
    leave.left = std::max (0, leave.left - numSamples);
    realign.hold = std::max (0, realign.hold - numSamples);

    if (wasKeeping && ! isKeeping())
        switching = true;
}

void PlanSwitch::holdAcrossLeave (const Plan& given) noexcept
{
    // A dip across a leave: kept as long as its leaving paths' fades last, and then as long as the given plan's paths read
    // further back than those played did (none on most plans: the walk ends at each path's delay played). Once for each
    // plan that brings a change of either (its alignment or its departures: a plan that brings neither has the same paths'
    // lengths and leaves as the one walked), from where the fades are then; it counts down from there, so that it ends, at
    // most the fade and the largest growth after the last such plan (rather than start again in each part while the
    // given plan's delays, which play only after it, report the same growth). Ended sooner by a jump's landing
    // (endHold()), by the plans dropped and by none given (reset()); a stop lets it count down, as what the paths hold
    // plays out after it.
    if (! realign.dipped || ! leave.active)
        return;

    if (realign.walked && given.alignment == realign.walkedAlignment && given.departures == realign.walkedDepartures)
        return;

    realign.walked = true;
    realign.walkedAlignment = given.alignment;
    realign.walkedDepartures = given.departures;
    auto growth = 0;
    const auto take = [&growth] (const std::shared_ptr<Delay>& delay)
    {
        if (delay != nullptr)
            growth = std::max (growth, delay->getGrowth());
    };

    for (const auto& strip : given.strips)
    {
        for (const auto& input : strip.inputs)
            take (input.delay);

        take (strip.ownSoundDelay);

        for (const auto& device : strip.devices)
        {
            take (device.sidechainDelay);
            take (device.inputDelay);
        }

        for (const auto& container : strip.containers)
            for (const auto& chain : container.chains)
                take (chain.delay);
    }

    realign.hold = std::max (realign.hold, leave.left + growth);
}

void PlanSwitch::startRealign (int& fadingIn) noexcept
{
    realign.left = fadingIn > 0 ? std::max (1, fadeLength - fadingIn + 1) : fadeLength;
    realign.dipped = true;
    fadingIn = 0;
}

void PlanSwitch::startLeave (std::uint64_t upTo) noexcept
{
    // The paths that go up to these departures each fade out from the next stretch played, the plan played kept as long.
    if (! leave.active)
        leave = { true, 0, playedDepartures, 0 };

    leave.left = fadeLength;
    leave.upTo = upTo;
}
} // namespace phazite::engine
