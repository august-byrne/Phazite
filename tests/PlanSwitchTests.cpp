// SPDX-License-Identifier: AGPL-3.0-or-later
// How the engine moves from the plan it plays to one given while the song plays (src/engine/core/PlanSwitch.h), alone,
// without an engine: no fade where the two line up, the dip across a plan whose delay compensation changed, the fades of
// paths that leave, the hold across a leave, plans that come during them, a stop or a jump meanwhile, and the plan played
// kept alive by the handover for as long. What the engine plays across them is tested in EnginePlaybackTests.cpp and
// SidechainTests.cpp.
#include "TestHelpers.h"
#include "engine/core/Handover.h"
#include "engine/core/PlanSwitch.h"

#include <algorithm>
#include <array>
#include <memory>

using phazite::engine::Delay;
using phazite::engine::Handover;
using phazite::engine::Plan;
using phazite::engine::PlanSwitch;

namespace
{
constexpr int fadeLength = 144; // 3 ms at 48 kHz

// A plan with these numbers for its delay compensation and its departures, and none of its own strips.
Plan makePlan (std::uint64_t alignment, std::uint64_t departures)
{
    Plan plan;
    plan.alignment = alignment;
    plan.departures = departures;
    return plan;
}

// The dip's gain after so many samples' steps down from full level: as the engine's master fades.
float getLevel (int steps)
{
    return (float) steps * (1.0f / (float) (fadeLength + 1));
}

bool isGain (std::pair<float, float> gains, float start, float end)
{
    return juce::exactlyEqual (gains.first, start) && juce::exactlyEqual (gains.second, end);
}

// A delay of so many samples in place of a shorter one that has played, reading what a leaving path went into: it reads
// that much further back than the one before (Delay::getGrowth()).
std::shared_ptr<Delay> makeGrownDelay (int before, int after)
{
    auto played = std::make_shared<Delay> (before);
    std::array<float, 64> in {}, out {};
    const float* inputs[] = { in.data(), in.data() };
    float* outputs[] = { out.data(), out.data() };
    played->addDelayed (inputs, outputs, (int) in.size());

    auto grown = std::make_shared<Delay> (after);
    grown->takePlaceOf (played);
    grown->markReadsLeaving();
    return grown;
}
} // namespace

TEST_CASE ("A plan that lines up and has the same paths as the one played plays at once, with no fade")
{
    PlanSwitch planSwitch;
    planSwitch.prepare (fadeLength);
    const auto played = makePlan (1, 1), given = makePlan (1, 1);
    planSwitch.setPlayed (played);
    auto fadingIn = 0;

    CHECK_FALSE (planSwitch.keepsPlayed (given, true, fadingIn));
    CHECK_FALSE (planSwitch.isKeeping());
    CHECK_FALSE (planSwitch.isDipping());
    CHECK_FALSE (planSwitch.getLeaving().active);
    CHECK (planSwitch.limitPart (512) == 512);
    CHECK (fadingIn == 0);
}

TEST_CASE ("A plan whose delay compensation changed dips what goes out on the plan played, then fades in on the new one")
{
    PlanSwitch planSwitch;
    planSwitch.prepare (fadeLength);
    const auto played = makePlan (1, 1), given = makePlan (2, 1);
    planSwitch.setPlayed (played);
    auto fadingIn = 0;

    // The plan played goes on, fading out over the fade's length in straight steps, as far as a part can go.
    REQUIRE (planSwitch.keepsPlayed (given, true, fadingIn));
    CHECK (planSwitch.isDipping());
    CHECK (planSwitch.limitPart (512) == fadeLength);

    for (int sample = 0; sample <= fadeLength + 10; ++sample)
        CHECK (juce::exactlyEqual (planSwitch.getDipGain (sample, planSwitch.getStep()), getLevel (std::max (0, fadeLength - sample))));

    // In parts: each part's gains go on from where the one before ended.
    planSwitch.advance (64);
    CHECK (planSwitch.keepsPlayed (given, true, fadingIn));
    CHECK (planSwitch.limitPart (512) == fadeLength - 64);
    CHECK (juce::exactlyEqual (planSwitch.getDipGain (0, planSwitch.getStep()), getLevel (fadeLength - 64)));

    // Faded out: silent while nothing keeps the plan played any more, and the given plan from the next part, fading in.
    planSwitch.advance (fadeLength - 64);
    CHECK_FALSE (planSwitch.isKeeping());
    CHECK (planSwitch.isDipping());
    CHECK (juce::exactlyEqual (planSwitch.getDipGain (0, planSwitch.getStep()), 0.0f));

    CHECK_FALSE (planSwitch.keepsPlayed (given, true, fadingIn));
    CHECK (fadingIn == fadeLength);
    CHECK_FALSE (planSwitch.isDipping());
    CHECK (planSwitch.limitPart (512) == 512);

    // Played from then on, the plan lines up with itself.
    planSwitch.setPlayed (given);
    CHECK_FALSE (planSwitch.keepsPlayed (given, false, fadingIn));
}

TEST_CASE ("Plans that change the delay compensation during a dip or while what follows it fades in make one dip")
{
    PlanSwitch planSwitch;
    planSwitch.prepare (fadeLength);
    const auto first = makePlan (1, 1), second = makePlan (2, 1), third = makePlan (3, 1), fourth = makePlan (4, 1);
    planSwitch.setPlayed (first);
    auto fadingIn = 0;

    // A plan during the fade out: the fade goes on as it was, not from the top again.
    REQUIRE (planSwitch.keepsPlayed (second, true, fadingIn));
    planSwitch.advance (50);
    CHECK (planSwitch.keepsPlayed (third, true, fadingIn));
    CHECK (planSwitch.limitPart (512) == fadeLength - 50);
    CHECK (juce::exactlyEqual (planSwitch.getDipGain (0, planSwitch.getStep()), getLevel (fadeLength - 50)));

    planSwitch.advance (fadeLength - 50);
    REQUIRE_FALSE (planSwitch.keepsPlayed (third, true, fadingIn));
    REQUIRE (fadingIn == fadeLength);
    planSwitch.setPlayed (third);

    // A plan while what follows fades in, 44 samples in (the engine's master counts its fade in down): the dip starts
    // from the level the fade in reached, and the fade in stops.
    fadingIn = fadeLength - 44;
    REQUIRE (planSwitch.keepsPlayed (fourth, true, fadingIn));
    CHECK (fadingIn == 0);
    CHECK (planSwitch.limitPart (512) == 45);
    CHECK (juce::exactlyEqual (planSwitch.getDipGain (0, planSwitch.getStep()), getLevel (45)));
}

TEST_CASE ("A stop in the middle of a dip lets it end on the plan played; plans dropped or none given end it at once")
{
    PlanSwitch planSwitch;
    planSwitch.prepare (fadeLength);
    const auto played = makePlan (1, 1), given = makePlan (2, 1);
    planSwitch.setPlayed (played);
    auto fadingIn = 0;

    // Stopped (nothing can start a fade), the dip under way goes on, and what follows it fades in as ever.
    REQUIRE (planSwitch.keepsPlayed (given, true, fadingIn));
    planSwitch.advance (100);
    CHECK (planSwitch.keepsPlayed (given, false, fadingIn));
    CHECK (planSwitch.limitPart (512) == fadeLength - 100);
    planSwitch.advance (fadeLength - 100);
    CHECK_FALSE (planSwitch.keepsPlayed (given, false, fadingIn));
    CHECK (fadingIn == fadeLength);

    // Dropped in the middle: nothing fades across what is gone.
    fadingIn = 0;
    planSwitch.setPlayed (played);
    REQUIRE (planSwitch.keepsPlayed (given, true, fadingIn));
    planSwitch.advance (100);
    planSwitch.reset();
    CHECK_FALSE (planSwitch.isKeeping());
    CHECK_FALSE (planSwitch.isDipping());
    CHECK_FALSE (planSwitch.keepsPlayed (given, false, fadingIn));
    CHECK (fadingIn == 0);
    CHECK (planSwitch.limitPart (512) == 512);
}

TEST_CASE ("Paths that leave fade out alone on the plan played, and those of a plan that comes meanwhile from then on")
{
    PlanSwitch planSwitch;
    planSwitch.prepare (fadeLength);
    const auto played = makePlan (1, 1), given = makePlan (1, 2), later = makePlan (1, 3);
    planSwitch.setPlayed (played);
    auto fadingIn = 0;

    REQUIRE (planSwitch.keepsPlayed (given, true, fadingIn));
    CHECK_FALSE (planSwitch.isDipping());
    CHECK (planSwitch.limitPart (512) == fadeLength);

    const auto leaving = planSwitch.getLeaving();
    CHECK (leaving.active);
    CHECK (leaving.after == 1);
    CHECK (leaving.upTo == 2);

    // A path marked with the departures taken fades out from full level; one that left before the plan played, one that
    // goes with a later plan and one that stays keep their gains.
    Delay leaves (0), leftBefore (0), leavesLater (0), stays (0);
    leaves.setDeparture (2);
    leftBefore.setDeparture (1);
    leavesLater.setDeparture (3);
    const auto faded = leaving.getGains (&leaves, 64, { 1.0f, 1.0f });
    CHECK (faded.first < 1.0f);
    CHECK (faded.second < faded.first);
    CHECK (isGain (leaving.getGains (&leftBefore, 64, { 1.0f, 0.5f }), 1.0f, 0.5f));
    CHECK (isGain (leaving.getGains (&leavesLater, 64, { 1.0f, 0.5f }), 1.0f, 0.5f));
    CHECK (isGain (leaving.getGains (&stays, 64, { 1.0f, 0.5f }), 1.0f, 0.5f));
    CHECK (isGain (leaving.getGains (nullptr, 64, { 1.0f, 0.5f }), 1.0f, 0.5f));

    // Another leaves meanwhile: the plan played is kept for its whole fade, those before it going on as they were.
    planSwitch.advance (50);
    CHECK (planSwitch.keepsPlayed (later, true, fadingIn));
    CHECK (planSwitch.getLeaving().after == 1);
    CHECK (planSwitch.getLeaving().upTo == 3);
    CHECK (planSwitch.limitPart (512) == fadeLength);

    // Done: the latest plan, with nothing to fade in (nothing dipped).
    planSwitch.advance (fadeLength);
    CHECK_FALSE (planSwitch.keepsPlayed (later, true, fadingIn));
    CHECK (fadingIn == 0);
    CHECK_FALSE (planSwitch.getLeaving().active);
}

TEST_CASE ("Across a leave and a dip together the plan played is held as long as the given plan's paths read further back, "
           "worked out once for each plan; a jump's landing ends the hold")
{
    constexpr int growth = 500;
    auto given = makePlan (2, 2);
    given.strips.emplace_back();
    given.strips.back().inputs.push_back ({ 0, makeGrownDelay (100, 100 + growth) });
    REQUIRE (given.strips.back().inputs.back().delay->getGrowth() == growth);

    for (const auto jumps : { false, true })
    {
        CAPTURE (jumps);
        PlanSwitch planSwitch;
        planSwitch.prepare (fadeLength);
        const auto played = makePlan (1, 1);
        planSwitch.setPlayed (played);
        auto fadingIn = 0;

        REQUIRE (planSwitch.keepsPlayed (given, true, fadingIn));
        CHECK (planSwitch.getHold() == fadeLength + growth);
        CHECK (planSwitch.limitPart (1024) == fadeLength);

        // Faded out, held silent; the same plan again doesn't start the hold again.
        planSwitch.advance (fadeLength);
        CHECK (planSwitch.keepsPlayed (given, true, fadingIn));
        CHECK (planSwitch.getHold() == growth);
        CHECK (planSwitch.limitPart (1024) == growth);
        CHECK (juce::exactlyEqual (planSwitch.getDipGain (0, planSwitch.getStep()), 0.0f));

        if (jumps)
            planSwitch.endHold();
        else
            planSwitch.advance (growth);

        CHECK_FALSE (planSwitch.isKeeping());
        CHECK_FALSE (planSwitch.keepsPlayed (given, true, fadingIn));
        CHECK (fadingIn == fadeLength);
    }
}

TEST_CASE ("The plan played stays alive in the handover while a dip keeps it, and is let go of once the new plan plays")
{
    // As the engine does: each block says what it plays (Handover::Block::keep()) before it plays it, the plan played or
    // the given one, as the switch says; the message thread gives plans meanwhile, freeing what no block can hold.
    Handover<Plan> plans;
    PlanSwitch planSwitch;
    planSwitch.prepare (fadeLength);
    const Plan* played = nullptr;
    auto fadingIn = 0;

    const auto playBlock = [&]
    {
        const Handover<Plan>::Block block { plans };
        const auto* plan = block.get();

        if (played != nullptr && planSwitch.keepsPlayed (*plan, plan != played, fadingIn))
            plan = played;

        block.keep (plan);

        if (plan != played)
        {
            played = plan;
            planSwitch.setPlayed (*plan);
        }

        planSwitch.advance (64);
    };

    auto first = std::make_unique<Plan> (makePlan (1, 1));
    first->strips.emplace_back();
    first->strips.back().state = std::make_shared<phazite::engine::StripState>();
    const std::weak_ptr<phazite::engine::StripState> firstAlive = first->strips.back().state;
    plans.give (std::move (first));

    for (int block = 0; block < 4; ++block)
        playBlock();

    // A plan that realigns: the first plays on through the dip (three blocks of 64 for its 144 samples), however many
    // plans are given meanwhile.
    plans.give (std::make_unique<Plan> (makePlan (2, 1)));

    for (int block = 0; block < 3; ++block)
    {
        playBlock();
        plans.give (std::make_unique<Plan> (makePlan (2, 1)));
        CHECK_FALSE (firstAlive.expired());
    }

    // The dip done, the given plan plays: the first is let go of as plans come after.
    for (int block = 0; block < 4; ++block)
        playBlock();

    CHECK (played != nullptr);
    CHECK (played->alignment == 2);
    plans.give (std::make_unique<Plan> (makePlan (2, 1)));
    CHECK (firstAlive.expired());
}
