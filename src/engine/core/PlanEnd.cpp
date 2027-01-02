// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PlanEnd.h"
#include "Engine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace phazite::engine
{
namespace
{
    // The curves held from the beat on, each made once however many places share it.
    class HeldCurves
    {
    public:
        explicit HeldCurves (double b)
            : beat (b)
        {
        }

        void hold (std::shared_ptr<const Curve>& curve)
        {
            if (curve == nullptr)
                return;

            auto& held = made[curve];

            if (held == nullptr)
                held = std::make_shared<const Curve> (curve->heldFrom (beat));

            curve = held;
        }

    private:
        const double beat;
        std::map<std::shared_ptr<const Curve>, std::shared_ptr<const Curve>> made; // each by what it was
    };

    // A beat's place as the engine plays it: on the sample nearest to it; and the first beat that plays on that sample, a
    // little before it (not quite half a sample, so that it comes to the same sample whatever its sums round to).
    struct Place
    {
        std::int64_t sample = 0;
        double beat = 0.0;
    };

    Place findPlace (const TempoMap& tempo, double beat)
    {
        const auto sample = (std::int64_t) std::llround (tempo.toSamples (beat));
        return { sample, std::min (beat, tempo.toBeats ((double) sample - 0.49)) };
    }

    // Whether two samples are one place in the song: a clip's start and its end are rounded from seconds, a part's from beats.
    bool isNear (std::int64_t a, std::int64_t b)
    {
        return std::abs (a - b) <= 1;
    }

    // How far a region's file plays on in a sample of the engine's.
    double getStep (const AudioRegion& region, double engineRate)
    {
        return region.file->getSampleRate() / engineRate;
    }

    // Whether a region plays on in another, as the two halves of a clip that was split do: from the same place in the same file,
    // neither of them fading there.
    bool goesOnIn (const AudioRegion& region, const AudioRegion& other, double engineRate)
    {
        if (region.file == nullptr || region.file != other.file || region.fadeOut != 0 || other.fadeIn != 0
            || ! isNear (region.getEnd(), other.start))
            return false;

        const auto step = getStep (region, engineRate);
        const auto there = region.fileStart + (double) (other.start - region.start) * step;
        return std::abs (other.fileStart - there) <= 2.0 * std::max (1.0, step); // each rounded, as the samples they start on are
    }
} // namespace

void endPlanAt (Plan& plan, double beat)
{
    const auto end = findPlace (plan.tempo, beat);
    const auto fade = std::max (1, (int) std::lround (Engine::fadeSeconds * plan.tempo.getSampleRate()));
    HeldCurves curves (end.beat);

    for (auto& strip : plan.strips)
    {
        if (strip.notes != nullptr)
            strip.notes = std::make_shared<const NoteSequence> (strip.notes->endedAt (end.beat));

        std::erase_if (strip.audio, [&end] (const AudioRegion& region) { return region.start >= end.sample - 1; });

        for (auto& region : strip.audio)
        {
            // One that ends there on its own would play to its last sample: as long as one that goes on past it, which is cut.
            if (isNear (region.getEnd(), end.sample) && region.fadeOut == 0)
                region.length = end.sample + 2 - region.start;

            region.ownCut = { end.sample, fade };
        }

        curves.hold (strip.volume);
        curves.hold (strip.pan);

        for (auto& device : strip.devices)
            for (auto& parameter : device.automation)
                curves.hold (parameter.curve);

        for (auto& input : strip.inputs)
            curves.hold (input.levelCurve);

        for (auto& container : strip.containers)
            for (auto& chain : container.chains)
                for (auto* curve : { &chain.volume, &chain.pan, &chain.crossover })
                    curves.hold (*curve);

        if (strip.modulatorCurves != nullptr)
        {
            auto macros = *strip.modulatorCurves;

            for (auto& curve : macros)
                curves.hold (curve);

            strip.modulatorCurves = std::make_shared<const std::vector<std::shared_ptr<const Curve>>> (std::move (macros));
        }
    }

    plan.tempo = plan.tempo.heldFrom (end.beat); // last: the places above are the song's
}

void loopPlan (Plan& plan, double start, double end)
{
    const auto rate = plan.tempo.getSampleRate();
    const auto first = findPlace (plan.tempo, start).sample;
    const auto last = findPlace (plan.tempo, end);
    plan.loop = Plan::BeatRange { start, last.beat };

    for (auto& strip : plan.strips)
    {
        const auto regions = strip.audio; // as the song has them, while they are moved

        for (size_t i = 0; i < regions.size(); ++i)
        {
            const auto& was = regions[i];
            auto& region = strip.audio[i];

            if (was.file == nullptr)
                continue;

            // One that another goes on in there starts a sample before the loop, where that one had played: the engine, which
            // comes into the middle of it then, fades it in. Any other that begins with the loop plays from its first sample,
            // up to where it ended, so that it isn't heard at once with one that follows on it.
            if (isNear (was.start, first))
            {
                if (std::any_of (regions.begin(), regions.end(), [&] (const AudioRegion& other) { return goesOnIn (other, was, rate); }))
                {
                    const auto earlier = was.start - (first - 1);
                    region.start -= earlier;
                    region.length += earlier;
                    region.fileStart -= (double) earlier * getStep (was, rate);
                }
                else if (was.start < first)
                {
                    region.start = first;
                    region.length -= first - was.start;
                }
            }

            // One that goes on in another past the end plays on over it, where the engine fades out what it cuts. Any other that
            // ends with the loop plays to its end, and no further.
            if (isNear (was.getEnd(), last.sample))
            {
                if (std::any_of (regions.begin(), regions.end(), [&] (const AudioRegion& other) { return goesOnIn (was, other, rate); }))
                    region.length = last.sample + 2 - region.start;
                else
                    region.length = std::min (region.length, last.sample + 1 - region.start);
            }
        }

        // What the loop has no more than a sample of, by a rounding, is what comes before it or after it.
        std::erase_if (strip.audio,
                       [&] (const AudioRegion& region) { return region.start >= last.sample - 1 || region.getEnd() <= first + 1; });
    }
}
} // namespace phazite::engine
