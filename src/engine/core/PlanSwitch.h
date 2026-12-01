// SPDX-License-Identifier: AGPL-3.0-or-later
// How the engine moves from the plan it plays to one given while the song plays, where the two don't line up sample for
// sample: the dip across a plan whose delay compensation changed (Plan::alignment), the fades of the paths that leave
// (Plan::departures) and the hold across a leave. Meanwhile the engine keeps playing the plan it played, which the handover
// keeps alive (Handover::Block::keep()), and moves to the given one once the fades on it are done. The audio thread's,
// but for prepare(): the engine asks it which plan each part plays, how long the part may be, and moves it on as the part
// is played.
//
// A new plan whose delay compensation changed, given while the song plays: what goes out fades out over the samples left
// on the plan it played, which the engine keeps playing meanwhile; then the new plan plays, fading in. Its paths' delays
// play on from what came in before (nodes/Strip.h: DelayLine), each that doesn't hold enough of the past yet (one made
// longer, or new) silent until it does and fading in then. Known bug 167: the paths' delays changed in one step, a click or
// a skip. A plan that comes during the fade in fades out again from where it is, so that plans in a row make one dip.
//
// Across a leave too (below), the plan played is kept, silent, until the new plan's paths that read what a leaving path
// went into (Delay::markReadsLeaving()), where their delays grew, read nothing again from before the leaving paths' fades
// ended (Delay::getGrowth()): a stretch it plays again after the dip, which would hold what those paths still added to a
// sum (a return's sound) as they faded. Worked out once for each plan that changes the alignment or the departures, it
// counts down from there; a jump ends it.
//
// A new plan in which paths of the plan played have gone (a track deleted, a send taken away or switched before or after
// its fader, a track moved to another bus), given while the song plays: the engine keeps playing the plan it played, each
// leaving path (its delay marked with a departure later than the plan played's, up to the latest the engine has taken:
// Delay::getDeparture()) fading out over 3 ms from the first stretch it is heard to leave in, and silent after while that
// plan plays, everything else as it is; then it plays the new plan, sample for sample on where the two have the same (an
// everyday edit while the loop plays touches nothing else). Paths that go in a plan taken during a leave start their own
// fade then, which the leave lasts for. New paths fade in themselves (nodes/Strip.h: Delay).
#pragma once

#include "Plan.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace phazite::engine
{
class PlanSwitch
{
public:
    // Message thread, while no block plays (Engine::prepare()): at the engine's rate, the fades so many samples long
    // (Engine::fadeSeconds), nothing under way.
    void prepare (int fadeLength) noexcept;

    // Nothing under way, and nothing to fade across: the plan played is gone (the plans dropped), or none is given.
    void reset() noexcept;

    // A plan the engine plays from now on: its alignment and departures, kept with it, so that they are never read from a
    // plan let go of.
    void setPlayed (const Plan&) noexcept;

    // Whether a part plays on the plan played, kept alive while the fades on it go on, rather than on the given one: as each
    // part with a plan given starts. A fade starts only where it can (canFade: the song plays, not counting in nor jumping,
    // the given plan another than the one played and at the engine's rate); one under way goes on whatever comes. The
    // master's fade in (in samples left), which a jump shares: a dip that starts while it fades in fades out from where it
    // is, and what follows a dip fades in.
    bool keepsPlayed (const Plan& given, bool canFade, int& fadingIn) noexcept;

    // The longest a part may be, so long or shorter: a fade on the plan played ends where a part does.
    int limitPart (int length) const noexcept
    {
        return std::min ({ length, realign.left > 0 ? realign.left : length, leave.left > 0 ? leave.left : length,
                           realign.hold > 0 ? realign.hold : length });
    }

    // A part of so many samples played, with or without a plan: the fades move on, and once they are done, the given plan
    // plays from the next part.
    void advance (int numSamples) noexcept;

    // A jump's landing while the song plays: what the paths held is gone with the flush, and nothing is played again for a
    // hold across a leave to keep out.
    void endHold() noexcept { realign.hold = 0; }

    // Whether what goes out dips: fades out, then stays silent while the plan played is kept.
    bool isDipping() const noexcept { return realign.left > 0 || realign.dipped; }

    // The dip's gain on a sample of the part, counted from the part's start: down to silence over what was left of its fade
    // as the part started, each sample a step (getStep(): 1 / (fadeLength + 1), which a loop over samples takes once).
    float getStep() const noexcept { return step; }
    float getDipGain (int sample, float stepSize) const noexcept { return (float) std::max (0, realign.left - sample) * stepSize; }

    // The paths that leave, as the strips read them in a stretch (each path's delay tells them its departure): those
    // marked after the departures of the plan played and up to the latest taken.
    struct Leaving
    {
        bool active = false;
        std::uint64_t after = 0, upTo = 0;
        int fadeLength = 0;

        // The gains of a path for a stretch of so many samples, which a leaving one fades out over (its send's, if it is
        // one, given).
        std::pair<float, float> getGains (Delay* delay, int numSamples, std::pair<float, float> gains) const noexcept
        {
            if (! active || delay == nullptr)
                return gains;

            if (const auto departure = delay->getDeparture(); departure > after && departure <= upTo)
                return delay->leave (fadeLength, numSamples, gains);

            return gains;
        }
    };

    Leaving getLeaving() const noexcept { return { leave.active, leave.after, leave.upTo, fadeLength }; }

    // Whether the plan played is kept: a dip fading out, paths fading out as they leave, or the hold across a leave.
    bool isKeeping() const noexcept { return realign.left > 0 || leave.left > 0 || realign.hold > 0; }

    // For tests: the samples the plan played is held for, silent, across a leave.
    int getHold() const noexcept { return realign.hold; }

private:
    int fadeLength = 1;
    float step = 0.5f;

    struct Realign
    {
        int left = 0;        // of the fade out, on the plan played
        bool dipped = false; // what goes out faded out (and stays so while the plan played is kept): it fades in on the new plan
        int hold = 0;        // the samples the plan played is kept for, silent, across a leave

        // The given plan the hold was last worked out for, by its alignment and departures (holdAcrossLeave()).
        bool walked = false;
        std::uint64_t walkedAlignment = 0, walkedDepartures = 0;
    } realign;

    struct Leave
    {
        bool active = false;
        int left = 0;                      // the samples the plan played is kept for its leaving paths' fades
        std::uint64_t after = 0, upTo = 0; // the departures of the plan played, and the latest taken
    } leave;

    bool switching = false; // the fades on the plan played done: the new plan from the next part

    // The alignment and departures of the plan played (Plan::alignment, departures).
    std::uint64_t playedAlignment = 0, playedDepartures = 0;

    void startRealign (int& fadingIn) noexcept;
    void startLeave (std::uint64_t upTo) noexcept;
    void holdAcrossLeave (const Plan& given) noexcept; // Realign::hold, for the plan given
};
} // namespace phazite::engine
