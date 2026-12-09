// SPDX-License-Identifier: AGPL-3.0-or-later
// The engine's render-ahead (Engine.h): the song's future as the audio thread predicts it, published for the workers, and
// where a new plan changes it; and the workers' ahead blocks, each a track's devices played ahead of the audio device under
// that prediction into its ring (AheadSound.h). What the audio device's block does with what was made is in
// EngineStrips.cpp (playOwnSoundOrAhead()).
#include "Engine.h"
#include "devices/core/AudioThreads.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace phazite::engine
{
void Engine::stopAheadWork() noexcept
{
    // No worker reads the prediction from now on until the audio thread publishes another, and those that read it have
    // left (an ahead block at most).
    aheadAllowed.store (false);
    aheadReaders.drain();
}

void Engine::publishPrediction (const Plan* plan, std::int64_t at) noexcept
{
    // The plan the workers are offered: none while the switch is off. Another, after none while those that may have read
    // the one before leave, which stays kept for them meanwhile (two rounds of the readers on from where none was offered,
    // as each audio device's block moves them on: about two blocks without ahead work at each new plan), so that the
    // audio thread waits for no worker. Off, and none offered, nothing more is written.
    const auto* const offered = renderAhead.load (std::memory_order_relaxed) ? plan : nullptr;

    if (offered != predictedPlan)
    {
        predictedPlan = offered;
        offerWaits = true;
        Prediction none;
        none.number = aheadNumber;
        prediction.write (none);
        offerWaitsFrom = aheadReaders.getRound();
        return;
    }

    if (offerWaits)
    {
        if (aheadReaders.getRound() - offerWaitsFrom < 2)
            return;

        plans.keepForReaders (offered);
        offerWaits = false;
    }

    if (offered == nullptr)
        return;

    // From the part's end on, the song plays on as the transport is now, if nothing is asked meanwhile: not while it counts
    // in, a jump fades out or lands, or a plan switch keeps the plan played (PlanSwitch.h), in a render, or with a plan for
    // another rate.
    Prediction next;
    next.number = aheadNumber;
    next.plan = plan;
    next.isRendering = playingAsRender;
    next.sampleRate = sampleRate;
    next.clock = at;
    next.sample = transport.sample;

    // The loop, as process() goes round it and playStrips() cuts the audio clips at its end.
    if (plan->loop.has_value())
    {
        const auto loopStart = std::llround (plan->tempo.toSamples (plan->loop->start));
        const auto loopEnd = std::llround (plan->tempo.toSamples (plan->loop->end));
        next.cuts = true;
        next.cutEnd = loopEnd;
        next.cutLength = (int) std::min<std::int64_t> (fadeLength, (loopEnd - loopStart) / 2);

        if (loopEnd > loopStart)
        {
            next.loopStart = loopStart;
            next.loopEnd = loopEnd;
        }
    }

    next.leaving = planSwitch.getLeaving();
    next.playing = transport.playing && transport.countIn.left == 0 && ! jump.pending && ! landing.held && ! planSwitch.isKeeping()
                   && ! rendering && juce::exactlyEqual (plan->tempo.getSampleRate(), sampleRate)
                   && ! (next.loops() && next.sample >= next.loopEnd);

    prediction.write (next);
    aheadAllowed.store (true);
}

bool Engine::changesWhatIsMade (const Plan& played, const Plan& next) const noexcept
{
    // Another tempo map moves every beat; another loop, only where it goes round or cuts the audio clips within what may be
    // made ahead of the playhead.
    if (! next.tempo.isSameAs (played.tempo))
        return true;

    const auto sameLoop =
        played.loop.has_value() == next.loop.has_value()
        && (! played.loop.has_value()
            || (juce::exactlyEqual (played.loop->start, next.loop->start) && juce::exactlyEqual (played.loop->end, next.loop->end)));

    if (sameLoop)
        return false;

    const auto reach = transport.sample + AheadSound::getRoom (sampleRate, std::max (maximumBlockSize, next.maximumBlockSize));
    const auto changesWithin = [this, reach] (const Plan& plan)
    {
        if (! plan.loop.has_value())
            return false;

        const auto start = std::llround (plan.tempo.toSamples (plan.loop->start));
        const auto end = std::llround (plan.tempo.toSamples (plan.loop->end));
        return end - std::clamp<std::int64_t> ((end - start) / 2, 0, fadeLength) <= reach;
    };

    return changesWithin (played) || changesWithin (next);
}

bool Engine::playAheadWork (void* engine) noexcept
{
    return static_cast<Engine*> (engine)->playAhead();
}

bool Engine::playAhead() noexcept
{
    if (! renderAhead.load (std::memory_order_relaxed))
        return false;

    std::uint32_t ticket = 0;

    if (! aheadReaders.enter (ticket))
        return true; // the audio thread moved on meanwhile: looked at again

    auto worked = false;

    if (aheadAllowed.load())
    {
        // The track that may play ahead with the shortest lead under the target, made as far as the prediction's start
        // under it, and nobody playing it.
        const auto next = prediction.read();

        if (next.playing && next.plan != nullptr)
        {
            const auto target = aheadPlayhead.load (std::memory_order_acquire) + AheadSound::getLead (next.sampleRate);
            const Plan::Strip* chosen = nullptr;
            auto earliest = target;

            for (const auto& strip : next.plan->strips)
            {
                if (! strip.mayPlayAhead || ! strip.state->ahead.isPrepared())
                    continue;

                const auto& ahead = strip.state->ahead;
                const auto madeTo = ahead.getMadeTo();

                if (ahead.getClaim() == AheadSound::Claim::none && madeTo < earliest && madeTo >= next.clock
                    && ahead.getMadeUnder() == next.number && ! ahead.isWanted() && ! ahead.isToStartAgain()
                    && ! playsHereForWorkers (strip))
                {
                    chosen = &strip;
                    earliest = madeTo;
                }
            }

            if (chosen != nullptr)
            {
                worked = true;

                if (auto& ahead = chosen->state->ahead; ahead.tryClaim (AheadSound::Claim::worker))
                {
                    playAheadOf (next, *chosen, AheadSound::getBlockSize (next.sampleRate), true);
                    ahead.release();
                }
            }
        }
    }

    aheadReaders.leave (ticket);
    return worked;
}

int Engine::playAheadOf (const Prediction& next, const Plan::Strip& strip, int most, bool givesWayToJobs) noexcept
{
    // Looked at again now that it is held: made as far as the prediction's start under it, and played on from where it is
    // made to, as far as its ring has room past where the audio device reads; in pieces as long as its buffer, the longest
    // block the audio device plays (StripState::prepareAhead()), the next not played once the audio thread wants the claim
    // (AheadSound::claimForBlock()) or is to start it again, nor, between jobs, once a job is given or the workers woken
    // after a block (a block's tasks wait for a worker's piece at most, and the next ahead block is chosen anew). Not where
    // the block plays its devices, as it said under the claim this one took after it (StripState::playsHere), nor while it plays
    // live by itself.
    auto& state = *strip.state;
    auto& ahead = state.ahead;
    auto at = ahead.getMadeTo();

    if (! ahead.isPrepared() || playsHereForWorkers (strip) || ahead.getMadeUnder() != next.number || at < next.clock)
        return 0;

    const auto room = aheadPlayhead.load (std::memory_order_acquire) + ahead.getCapacity() - at;
    const auto wanted = (int) std::clamp<std::int64_t> (room, 0, most);
    auto made = 0;
    const auto jobs = workers.getGeneration();

    while (made < wanted && ! ahead.isWanted() && ! ahead.isToStartAgain() && (! givesWayToJobs || workers.getGeneration() == jobs))
    {
        const auto span = makeAheadSpan (next, strip, at, wanted - made);
        playOwnSound (span, strip, state.aheadBuffer, true);
        const float* sides[] = { state.aheadBuffer.getReadPointer (0), state.aheadBuffer.getReadPointer (1) };
        ahead.write (sides, span.numSamples);
        ahead.played = { true, true, span.songSample + span.numSamples };
        at += span.numSamples;
        made += span.numSamples;

        if (ahead.isWanted())
            ahead.countPieceWanted();
    }

    return made;
}

Engine::Span Engine::makeAheadSpan (const Prediction& next, const Plan::Strip& strip, std::int64_t at, int most) noexcept
{
    // A stretch of the predicted future, as playStrips() makes one while the song plays: as long as the strip's buffer
    // takes, to the loop's end at most, where its notes end and after which the song goes round, chased.
    const auto& plan = *next.plan;
    auto& state = *strip.state;
    auto wentRound = false;
    const auto sample = next.getSampleAt (at, wentRound);
    auto length = std::min (most, state.aheadBuffer.getNumSamples());

    if (next.loops())
        length = (int) std::min<std::int64_t> (length, next.loopEnd - sample);

    Span span { this, &plan, 0, length };
    span.clock = at;
    span.songSample = sample;
    span.beat = plan.tempo.toBeats ((double) sample);
    span.tempo = plan.tempo.getTempoAt (span.beat);
    span.timeSignature = plan.tempo.getTimeSignatureAt (span.beat);
    span.bars = plan.tempo.getBarsAt (span.beat);
    span.barStart = plan.tempo.getBarStart (span.beat);
    const auto endBeat = plan.tempo.toBeats ((double) (sample + length));
    span.beatsPerSample = (endBeat - span.beat) / length;
    span.barsPerSample = (plan.tempo.getBarsAt (endBeat) - span.bars) / length;
    span.gridSample = sample;
    span.playing = true;
    span.playhead = sample;
    span.chase = wentRound;
    span.endsAtLoop = next.loops() && sample + length >= next.loopEnd;
    span.isRendering = next.isRendering;
    span.preparesPlaying = true;
    span.expectedPlaces = std::span (&next.loopStart, next.loops() ? 1 : 0);
    span.sampleRate = next.sampleRate;
    span.leaving = next.leaving;
    span.playsAudio = true;
    span.audioSample = sample;

    if (next.cuts)
        span.cut = { next.cutEnd, next.cutLength };

    span.points = std::span (state.aheadPoints.data(),
                             (size_t) findControlPoints (plan, sample, length, true, sample, next.sampleRate, state.aheadPoints));
    return span;
}

int Engine::playAheadForTest (std::int64_t track, int numSamples) noexcept
{
    if (! renderAhead.load())
        return 0;

    std::uint32_t ticket = 0;

    while (! aheadReaders.enter (ticket))
        devices::pauseInSpin();

    auto made = 0;
    const auto next = prediction.read();

    if (aheadAllowed.load() && next.playing && next.plan != nullptr)
    {
        for (const auto& strip : next.plan->strips)
        {
            if (strip.id != track || ! strip.mayPlayAhead || ! strip.state->ahead.tryClaim (AheadSound::Claim::worker))
                continue;

            while (made < numSamples)
            {
                const auto piece = playAheadOf (next, strip, std::min (numSamples - made, AheadSound::getBlockSize (next.sampleRate)));

                if (piece <= 0)
                    break;

                made += piece;
            }

            strip.state->ahead.release();
            break;
        }
    }

    aheadReaders.leave (ticket);
    return made;
}
} // namespace phazite::engine
