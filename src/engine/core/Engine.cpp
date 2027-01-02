// SPDX-License-Identifier: AGPL-3.0-or-later
// The engine (Engine.h): preparing, the plans given and dropped and the one each part plays, a block played in parts,
// the master's sound out with its fades around a jump and a plan realigned, the block's times, and a render.
#include "Engine.h"
#include "devices/core/Clock.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace phazite::engine
{
namespace
{
    constexpr int maximumChannels = 64; // the most output channels a block plays into; any more stay silent

    // The wall clock the playhead's stamps and the blocks' times are read by: devices::Clock, which a test can hold still.
    double getMilliseconds() noexcept
    {
        return devices::Clock::getMilliseconds();
    }

    // Whether every sample is sound, as the devices take it (devices::soundOf()): a number, and none beyond any level, as a
    // filter gone wrong plays on its way to infinity.
    bool isFinite (const float* samples, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
            if (! (std::abs (samples[i]) <= devices::loudestSound))
                return false;

        return true;
    }
} // namespace

Engine::Engine()
{
    prepare (sampleRate, maximumBlockSize);
    workers.setIdleWork (&Engine::playAheadWork, this);
}

Engine::~Engine()
{
    // The workers gone first, which may be playing ahead: what they read goes after them; then their idle work, which no
    // worker reads any more.
    workers.setNumThreads (1);
    workers.setIdleWork (nullptr, nullptr);
}

void Engine::prepare (double rate, int blockSize)
{
    jassert (rate > 0.0 && blockSize > 0);

    // Nothing made ahead is heard after this: a device that starts again starts its tracks from where their devices are.
    stopAheadWork();
    partFromPrediction();
    numberSincePrepared = aheadNumber;
    predictedPlan = nullptr;
    offerWaits = false;

    // Off, no ring is kept: what was made isn't heard, and no worker reads (stopAheadWork()).
    if (const auto* plan = plans.get(); plan != nullptr && ! renderAhead.load())
        for (const auto& strip : plan->strips)
            if (strip.state != nullptr && (strip.state->ahead.isPrepared() || strip.state->ahead.isRetired()))
                strip.state->dropAhead();

    sampleRate = rate;
    maximumBlockSize = std::max (1, blockSize);
    metronome.prepare (sampleRate);
    liveInput.prepare (sampleRate);
    transport.plan = nullptr;  // a plan for another rate: the playhead stays on its beat
    blockClock = BlockClock(); // the device's blocks timed afresh
    monoSides.setSize (2, maximumBlockSize);
    forgetHighestInputs(); // the device's before

    // The fades at this rate. A jump fading out is taken again as the next block starts (it is still asked for), and fades
    // out afresh.
    fadeLength = std::max (1, (int) std::lround (fadeSeconds * sampleRate));
    jump.pending = jump.thenStop = false;
    fadingIn = 0;
    planSwitch.prepare (fadeLength);
    stopFade = {};

    // A stop asked while no audio thread took it (no device played the engine) is taken at once: nothing fades out after
    // it, nothing having played.
    if (transport.playing && requests.takeStop())
    {
        transport.notesOff = true;
        transport.playing = false;
        transport.countIn.left = 0;
        brokeTake = true;
    }

    controlPoints.assign ((size_t) (maximumBlockSize / controlPointSpacing + 3), {});
    loudness.prepare (sampleRate, maximumBlockSize);
    lastBlockStart = 0; // a device that starts again: no gap
}

void Engine::forgetHighestInputs() noexcept
{
    for (auto& meter : inputMeters)
        meter.forgetHighestPeak();
}

void Engine::setPlan (std::unique_ptr<Plan> plan)
{
    if (plan != nullptr)
    {
        findEarlyStarts (*plan);
        findWhatPlaysAhead (*plan, maximumBlockSize, renderAhead.load());
    }

    plans.give (std::move (plan));

    // Idle, what it replaced goes now, counted as a drop, so that a block after the device starts again never looks at it
    // (choosePlan()). Read after the plan is given, both sequentially consistent: a device whose host said it starts before
    // that, whose block may have taken the plan replaced, is seen as not idle, and that plan waits for its blocks as usual.
    if (idle.load())
        dropReplacedPlans();
}

void Engine::findEarlyStarts (Plan& plan)
{
    // An instrument handed its blocks early (a plug-in in its helper), but one whose sidechain listens to another strip,
    // which it would wait for, an instrument container's, whose chains share out the notes, and one that plays parts into
    // outputs of their own, which its strip clears as it starts.
    plan.earlyStrips.clear();

    for (size_t i = 0; i < plan.strips.size(); ++i)
    {
        auto& strip = plan.strips[i];
        strip.startsEarly = strip.hasInstrument && ! strip.devices.empty() && strip.devices.front().sidechain < 0
                            && strip.devices.front().parts.empty() && (strip.containers.empty() || strip.containers.front().first > 0)
                            && strip.devices.front().node->getRunner().getDeviceInfo().traits.startsEarly;

        if (strip.startsEarly)
            plan.earlyStrips.push_back ((int) i);
    }
}

void Engine::findWhatPlaysAhead (Plan& plan, int maximumBlockSize, bool prepareRings)
{
    // The tracks whose own sound needs nothing played in the audio device's block (Plan::Strip::mayPlayAhead), each with
    // its ring if the switch is on, made once (StripState::prepareAhead()), as long as the most the audio device reads at
    // once. Not those whose modulators their fader, their pan or a send's level from them follows, which their channel and
    // the strips they send to read as played (Plan::modulatorsHeard), listed strip by strip;
    // nor one armed to record.
    std::vector<std::pair<size_t, int>> heard;

    for (size_t i = 0; i < plan.strips.size(); ++i)
    {
        for (const auto& route : plan.strips[i].volumeModulation)
            heard.emplace_back (i, route.source);

        for (const auto& route : plan.strips[i].panModulation)
            heard.emplace_back (i, route.source);
    }

    for (const auto& strip : plan.strips)
        for (const auto& input : strip.inputs)
            if (input.strip >= 0 && (size_t) input.strip < plan.strips.size())
                for (const auto& route : input.levelModulation)
                    heard.emplace_back ((size_t) input.strip, route.source);

    if (! heard.empty())
    {
        std::stable_sort (heard.begin(), heard.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
        auto list = std::make_shared<std::vector<int>>();
        list->reserve (heard.size());

        for (const auto& [index, source] : heard)
        {
            auto& strip = plan.strips[index];

            if (strip.heardCount == 0)
                strip.heardFrom = (int) list->size();

            ++strip.heardCount;
            list->push_back (source);
        }

        plan.modulatorsHeard = std::move (list);
    }

    const auto rate = plan.tempo.getSampleRate();
    const auto longest = plan.maximumBlockSize > 0 ? plan.maximumBlockSize : maximumBlockSize;

    for (auto& strip : plan.strips)
    {
        const auto takesSomethingIn = [&strip]
        {
            for (const auto& device : strip.devices)
                if (device.sidechain >= 0 || device.inputDelay != nullptr || ! device.parts.empty() || ! device.partOutputs.empty())
                    return true;

            return ! strip.inputs.empty() || strip.inputsAt >= 0 || strip.ownSoundDelay != nullptr || ! strip.inputChannels.empty();
        };
        const auto listens = [&strip]
        {
            for (const auto& modulator : strip.modulators)
                if (modulator->getKind() == devices::ModulatorKind::envelopeFollower)
                    return true;

            return false;
        };

        strip.playsAlone = strip.holdsClips && strip.state != nullptr && ! takesSomethingIn();
        strip.mayPlayAhead = strip.playsAlone && ! listens() && strip.heardCount == 0 && ! strip.armed;

        // A ring retired since render-ahead was turned off let go of (AheadSound::retire()), which no thread reads any more.
        if (strip.state != nullptr && strip.state->ahead.isRetired())
            strip.state->dropAhead();

        if (strip.mayPlayAhead && prepareRings)
            strip.state->prepareAhead (rate, longest);
    }
}

void Engine::setRenderAhead (bool shouldPlayAhead)
{
    // On: the tracks that may play ahead in the plan given last get their rings now, which the audio thread reads only once
    // each is whole (AheadSound::isPrepared()); those of the plans given after, as each is given. Off: each track plays out
    // what was made, and its ring is retired as it is (playOwnSoundOrAhead()) and let go of with the next plan given or as
    // the engine is prepared.
    renderAhead.store (shouldPlayAhead);

    if (auto* plan = plans.get(); plan != nullptr && shouldPlayAhead)
        for (const auto& strip : plan->strips)
            if (strip.mayPlayAhead)
                strip.state->prepareAhead (plan->tempo.getSampleRate(),
                                           plan->maximumBlockSize > 0 ? plan->maximumBlockSize : maximumBlockSize);
}

void Engine::startAgainWhereRealigned (const Plan& played, const Plan* given) noexcept
{
    // A track's own paths: its containers' chains, each lined up with the others by its delay, which a leave fades out (a
    // chain gone: its delay marked with a departure past the plan played's, PlanSwitch::Leaving) and a new plan lines up
    // anew (another delay in its place, of another length); and its devices' latencies, by which each device plays the
    // song's place late (getDeviceBlock()). Every chain of a live plan has a delay, delayed or not, which a plan that moves
    // none of them keeps: those of the tracks whose own paths stay as they are play on what was made. Those of a track in
    // the plan given are told apart from the plan played's by a sum of its devices' latencies kept in its state as the plan
    // played's are looked at (the audio thread's, which no worker reads), and by its chains' delays in the plan played.
    const auto getAlignment = [] (const Plan::Strip& strip)
    {
        std::uint64_t sum = 1;

        for (const auto& device : strip.devices)
            sum = sum * 1000003u + (std::uint64_t) device.latency;

        return sum;
    };
    const auto losesChain = [&played] (const Plan::Strip& strip)
    {
        for (const auto& container : strip.containers)
            for (const auto& chain : container.chains)
                if (chain.delay != nullptr && chain.delay->getDeparture() > played.departures)
                    return true;

        return false;
    };
    const auto movesChain = [] (const Plan::Strip& before, const Plan::Strip& after)
    {
        const auto lengthOf = [] (const Plan::Container::Chain& chain) { return chain.delay != nullptr ? chain.delay->getLength() : 0; };

        for (const auto& container : after.containers)
            for (const auto& chain : container.chains)
                for (const auto& wasContainer : before.containers)
                    for (const auto& was : wasContainer.chains)
                        if (was.id == chain.id && lengthOf (was) != lengthOf (chain))
                            return true;

        return false;
    };

    for (const auto& strip : played.strips)
    {
        if (strip.state == nullptr || ! strip.state->ahead.isPrepared())
            continue;

        strip.state->aheadAlignment = getAlignment (strip);

        if (losesChain (strip))
            strip.state->ahead.startAgain();
    }

    if (given == nullptr || given == &played)
        return;

    for (const auto& strip : given->strips)
    {
        if (strip.state == nullptr || ! strip.state->ahead.isPrepared())
            continue;

        auto moves = strip.state->aheadAlignment != getAlignment (strip);

        for (size_t i = 0; ! moves && ! strip.containers.empty() && i < played.strips.size(); ++i)
            moves = played.strips[i].id == strip.id && movesChain (played.strips[i], strip);

        if (moves)
            strip.state->ahead.startAgain();
    }
}

void Engine::dropPlans()
{
    plans.give (nullptr);
    dropReplacedPlans();
}

void Engine::dropReplacedPlans()
{
    // The plan it played goes too, which the audio thread may still point at (it is called while a device plays the
    // engine, once two blocks have played none): counted, so that the audio thread never looks at it again
    // (choosePlan()), writing nothing of the audio thread's here.
    stopAheadWork();
    plans.freeReplaced();
    drops.fetch_add (1, std::memory_order_release);
}

bool Engine::dropPassedPlans()
{
    return plans.freePassed();
}

void Engine::setRecording (std::unique_ptr<Recording> recording)
{
    recordings.give (std::move (recording));
}

const Plan* Engine::choosePlan (const Plan* given) noexcept
{
    // The plans dropped since the last part (dropPlans()): the one it played is gone, and nothing fades across it.
    if (const auto dropped = drops.load (std::memory_order_acquire); dropped != dropsSeen)
    {
        dropsSeen = dropped;
        transport.plan = nullptr;
        predictedPlan = nullptr;
        partFromPrediction();
        planSwitch.reset();
    }

    // None given (a render has the song's plug-ins): nothing to fade across.
    if (given == nullptr)
    {
        planSwitch.reset();
        return nullptr;
    }

    // A new plan while the song plays (not counting in, nor jumping, which starts from silence anyway), at the engine's
    // rate, as the plan played is (one for another is never played): nothing of that is read, but its alignment and its
    // departures, kept with it (PlanSwitch.h).
    const auto canFade = transport.plan != nullptr && given != transport.plan && transport.playing && transport.countIn.left == 0
                         && ! jump.pending && juce::exactlyEqual (given->tempo.getSampleRate(), sampleRate);

    return planSwitch.keepsPlayed (*given, canFade, fadingIn) ? transport.plan : given;
}

bool Engine::isFading() const noexcept
{
    return jump.pending || fadingIn > 0 || planSwitch.isDipping();
}

void Engine::fadeMaster (float* const* sides, int offset, int numSamples) noexcept
{
    // Down to silence over what is left of a jump's fade out, or of one across a plan realigned (from so far into the part,
    // where it was as the part started), the lower of the two; and up from silence after: each sample a step of
    // fadeLength + 1.
    const auto step = 1.0f / (float) (fadeLength + 1);
    const auto dipStep = planSwitch.getStep(); // the same, taken once rather than read again for each sample

    for (int i = 0; i < numSamples; ++i)
    {
        auto gain = 1.0f;

        if (jump.pending)
            gain = (float) std::max (0, jump.left - i) * step;

        // (Silent once faded out, while the plan played is kept.)
        if (planSwitch.isDipping())
        {
            gain = std::min (gain, planSwitch.getDipGain (offset + i, dipStep));
        }
        else if (fadingIn > 0 && ! jump.pending)
        {
            gain = (float) (fadeLength - fadingIn + 1) * step;
            --fadingIn;
        }

        sides[0][i] *= gain;
        sides[1][i] *= gain;
    }
}

Engine::BlockTimes Engine::takeBlockTimes() noexcept
{
    BlockTimes times;
    times.late = lateBlocks.exchange (0, std::memory_order_relaxed);
    times.longestGap = juce::Time::highResolutionTicksToSeconds (longestGapTicks.exchange (0, std::memory_order_relaxed));
    times.longestBlock = juce::Time::highResolutionTicksToSeconds (longestBlockTicks.exchange (0, std::memory_order_relaxed));
    times.blockLength = lastBlockLength.load (std::memory_order_relaxed) / sampleRate;
    return times;
}

int Engine::getOutputLatency (const Plan& plan) noexcept
{
    return plan.strips.empty() ? 0 : plan.strips.back().latency;
}

void Engine::process (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs, int numSamples) noexcept
{
    const juce::ScopedNoDenormals noDenormals;
    blockLength = std::max (1, numSamples);
    const auto startTicks = devices::Clock::getTicks();
    const auto startMilliseconds = blockClock.stamp (getMilliseconds(), numSamples, sampleRate); // smoothed (PlayheadClock.h)
    numOutputs = std::min (numOutputs, maximumChannels);
    numInputs = inputs != nullptr ? std::clamp (numInputs, 0, maximumInputs) : 0;

    for (int channel = 0; channel < numOutputs; ++channel)
        if (outputs[channel] != nullptr)
            juce::FloatVectorOperations::clear (outputs[channel], numSamples);

    // A block longer than prepared plays in parts, and so does one longer than its plan was made for: the device's blocks
    // grew (it started again with a larger buffer), and the plan made for them is still being built.
    std::array<float*, maximumChannels> part {};

    for (int done = 0; done < numSamples;)
    {
        // The plan given last, or the one played before while what goes out fades out across a plan realigned, or paths
        // that leave do (said before anything of it is used, so that it isn't freed meanwhile); a fade out ends where a
        // part does.
        const Handover<Plan>::Block held { plans };
        const auto* plan = choosePlan (held.get());

        // A new plan whose tempo map or loop changes where the song goes over what may have been made ahead (played again
        // below): worked out from the plan played before while it is still kept, as the part before kept it. Once this
        // part keeps another, the handover may free it (thread sanitizer, 2026-12-09).
        const auto changesMade = plan != nullptr && transport.plan != nullptr && transport.plan != plan && transport.playing
                                 && juce::exactlyEqual (plan->tempo.getSampleRate(), sampleRate)
                                 && changesWhatIsMade (*transport.plan, *plan);
        held.keep (plan);

        // A plan realigned, or paths that leave (the plan played kept while they fade out): what was made ahead under the
        // plan played of a track whose own paths fade or move is played again from here; the others play on, as nothing is
        // made ahead while the plan is kept (Prediction::playing).
        if (const auto keeping = planSwitch.isKeeping(); keeping != std::exchange (switchKept, keeping) && keeping && plan != nullptr)
            startAgainWhereRealigned (*plan, held.get());
        const auto longest =
            plan != nullptr && plan->maximumBlockSize > 0 ? std::min (maximumBlockSize, plan->maximumBlockSize) : maximumBlockSize;
        const auto length = planSwitch.limitPart (std::min (numSamples - done, longest));

        for (int channel = 0; channel < numOutputs; ++channel)
            part[(size_t) channel] = outputs[channel] != nullptr ? outputs[channel] + done : nullptr;

        numPartInputs = numInputs;

        for (int channel = 0; channel < numInputs; ++channel)
            partInputs[(size_t) channel] = inputs[channel] != nullptr ? inputs[channel] + done : nullptr;

        partStart = done;

        // A plan for another rate (the device's changed, and the new one is still being built) plays nothing.
        if (plan != nullptr && juce::exactlyEqual (plan->tempo.getSampleRate(), sampleRate))
        {
            // A new plan, perhaps of another tempo or rate: the playhead stays on its beat.
            if (transport.plan != plan)
            {
                // One whose tempo map or loop changes where the song goes over what may have been made ahead: played again.
                if (changesMade)
                    partFromPrediction();

                transport.sample = std::llround (plan->tempo.toSamples (transport.beat));
                transport.plan = plan;
                planSwitch.setPlayed (*plan);
            }

            takeTransport (*plan);

            // The take, looked for after the transport: one given just before the jump it waits for has what plays from where
            // that lands, also in a part that takes the jump at once.
            const Handover<Recording>::Block heldRecording { recordings };
            auto* recording = heldRecording.get();

            // Held where a jump landed (Landing), the live notes wait in their queue for where it lands (LiveInput::land()):
            // from here, as they came in now.
            if (landing.held)
                liveInput.waitForLanding ({ clock + done, transport.sample, true });
            else
                liveInput.take (*plan, length, { clock + done, transport.sample, transport.playing && transport.countIn.left == 0 });

            expectAudio (*plan);
            auto startBeat = transport.beat;
            auto startRound = loopRounds; // the times round the loop as it started (or after a jump taken in it)
            auto jumpedAt = 0;

            // A take ends as playback stops or jumps.
            if (recording != nullptr && brokeTake)
                recording->end();

            brokeTake = false;

            if (! transport.playing)
            {
                playSpan (*plan, part.data(), numOutputs, 0, length);
            }
            else
            {
                auto offset = 0;
                auto preparedLanding = false;

                while (offset < length && transport.playing)
                {
                    // The count-in, as the part starts, or from where the song is started again in it: its clicks, while the
                    // song waits to play; live notes and the inputs play meanwhile, as when it is stopped, and the notes
                    // sounding where it starts start after it.
                    if (transport.countIn.left > 0)
                    {
                        const auto counted = (int) std::min<std::int64_t> (length - offset, transport.countIn.left);
                        const auto chase = transport.chase;
                        transport.playing = false;
                        playSpan (*plan, part.data(), numOutputs, offset, counted);
                        transport.playing = true;
                        transport.chase = chase;
                        metronome.findCountInClicks (transport.countIn, counted, clock + partStart + offset, getOutputLatency (*plan));
                        transport.countIn.left -= counted;
                        offset += counted;
                        continue;
                    }

                    // Held where a jump landed (Landing): silent, in whole blocks, while the audio clips at another rate there
                    // make their resampling ready, a share of each block; then on from there, at the place in the block it
                    // landed in, as it would have played at once.
                    if (landing.held)
                    {
                        if (! std::exchange (preparedLanding, true))
                            prepareLanding (*plan, numSamples);

                        const auto maximumHeld = (int) (maximumHoldSeconds * sampleRate) / blockLength * blockLength;

                        if (landing.heldFor > 0 && landing.heldFor % blockLength == 0
                            && (landing.heldFor >= maximumHeld || ! needsPreparingAt (*plan, transport.sample)))
                        {
                            endHold();
                            jumpedAt = offset;
                            startBeat = transport.beat;
                            startRound = loopRounds;
                            liveInput.land (*plan, offset, length, clock + done, transport.sample);
                            continue;
                        }

                        const auto silent = std::min (length - offset, blockLength - landing.heldFor % blockLength);
                        landing.heldFor += silent;
                        offset += silent;
                        continue;
                    }

                    auto span = length - offset;
                    std::int64_t loopStart = 0, loopEnd = 0;

                    if (plan->loop.has_value())
                    {
                        loopStart = std::llround (plan->tempo.toSamples (plan->loop->start));
                        loopEnd = std::llround (plan->tempo.toSamples (plan->loop->end));

                        // Past the loop's end (it was moved before the playhead), playback starts again at its start, the
                        // notes sounding ending and those there starting, as a loop round does; it plays as far as its end
                        // at most.
                        if (loopEnd > loopStart)
                        {
                            if (transport.sample >= loopEnd)
                            {
                                partFromPrediction();
                                transport.sample = loopStart;
                                ++loopRounds;
                                transport.notesOff = true;
                                transport.chase = true;
                            }

                            span = (int) std::min<std::int64_t> (span, loopEnd - transport.sample);
                        }
                    }

                    // A jump fading out: as far as its fade's end, where it is taken.
                    if (jump.pending)
                        span = std::min (span, jump.left);

                    // At the loop's end, the notes sounding end on its last sample, and those at its start start again.
                    endsAtLoop = loopEnd > loopStart && transport.sample + span >= loopEnd;
                    playSpan (*plan, part.data(), numOutputs, offset, span);
                    endsAtLoop = false;

                    // What comes in meanwhile, into the take, which starts here if it hasn't yet: not while a jump fades
                    // out, which ends the take as it was asked for (a take given after it starts where it lands).
                    if (recording != nullptr && ! jump.pending)
                        recording->record (partInputs.data(), numPartInputs, offset, span, transport.sample, clock + done + offset);

                    transport.sample += span;
                    offset += span;

                    if (loopEnd > loopStart && transport.sample >= loopEnd)
                    {
                        transport.sample = loopStart;
                        transport.chase = true;
                        ++loopRounds;
                    }

                    // The jump, its fade out done; the take ends with it. The live notes taken in the next part, from
                    // this one's start, are where the song is from here.
                    if (jump.pending && (jump.left -= span) <= 0)
                    {
                        const auto stops = jump.thenStop;
                        takeJump (*plan, jump.to, jump.countsIn, clock + done + offset);

                        if (recording != nullptr)
                            recording->end();

                        brokeTake = false;
                        jumpedAt = offset;
                        startBeat = transport.beat;
                        startRound = loopRounds;
                        liveInput.setPartSample (transport.sample - offset, transport.countIn.left == 0);

                        // A stop that waited for the jump's fade: where it landed, with nothing left to fade out.
                        if (stops)
                            stopTransport (true);

                        // Held there: the live notes this part took for after here, where it lands.
                        if (landing.held)
                            liveInput.keepForLanding (offset);
                    }
                }

                transport.beat = plan->tempo.toBeats ((double) transport.sample);

                // The rest of the part after such a stop, stopped.
                if (offset < length)
                    playSpan (*plan, part.data(), numOutputs, offset, length - offset);
            }

            // Where this part started, and when: the block's start on its smoothed clock and the samples before the part;
            // or after a jump taken in it, where it landed and when.
            // (Held where a jump landed, it waits there.)
            const auto beatsPerSecond = transport.playing && transport.countIn.left == 0 && ! landing.held
                                            ? sampleRate / plan->tempo.getSamplesPerQuarterNote (startBeat)
                                            : 0.0;
            publishPlayhead (startBeat, beatsPerSecond, startMilliseconds + (done + jumpedAt) * 1000.0 / sampleRate,
                             (length - jumpedAt) * 1000.0 / sampleRate, startRound, loopRounds != startRound);

            // What the workers play ahead from the part's end.
            publishPrediction (plan, clock + done + length);
        }
        else
        {
            transport.plan = nullptr; // freed once replaced: never compared with the next

            // No plan (a render has the song's plug-ins, or a plan for the device's new rate is still being built): live
            // notes don't wait to sound as one burst when one comes, but what lets go does; and the transport is taken
            // as last asked when one comes.
            liveInput.dropWithoutPlan();
            publishPrediction (nullptr, clock + done + length);
        }

        // What came in, for the inputs' meters: after the song's start where it started in this part, whose highest it is of.
        for (int channel = 0; channel < numPartInputs; ++channel)
            if (const auto* in = partInputs[(size_t) channel]; in != nullptr)
                inputMeters[(size_t) channel].measure (&in, 1, length);

        // The clicks that start in it, or ring on into it.
        metronome.play (part.data(), numOutputs, clock + partStart, length);
        done += length;

        // The fades on the plan played (across a plan realigned, of paths that leave) move on; done, the new plan from the
        // next part.
        planSwitch.advance (length);
    }

    // Its share of the block's time, eased over about a second of blocks.
    const auto tookTicks = devices::Clock::getTicks() - startTicks;
    const auto seconds = juce::Time::highResolutionTicksToSeconds (tookTicks);
    const auto share = numSamples > 0 ? seconds * sampleRate / numSamples : 0.0;
    load.store (load.load (std::memory_order_relaxed) * 0.95 + share * 0.05, std::memory_order_relaxed);

    // How it came after the one before, and how long it took (takeBlockTimes(), which resets the longest: a reset it
    // misses by a block only reports that block again).
    if (lastBlockStart != 0)
    {
        const auto gapTicks = startTicks - lastBlockStart;

        if (gapTicks > longestGapTicks.load (std::memory_order_relaxed))
            longestGapTicks.store (gapTicks, std::memory_order_relaxed);

        if (juce::Time::highResolutionTicksToSeconds (gapTicks) * sampleRate > 2.0 * numSamples)
            lateBlocks.fetch_add (1, std::memory_order_relaxed);
    }

    if (tookTicks > longestBlockTicks.load (std::memory_order_relaxed))
        longestBlockTicks.store (tookTicks, std::memory_order_relaxed);

    lastBlockStart = startTicks;
    lastBlockLength.store (numSamples, std::memory_order_relaxed);
    clock += numSamples;
    publishedClock.store (clock, std::memory_order_release);

    // Nothing made ahead is read before here from now on; and the workers, woken, play ahead from here (render-ahead).
    aheadPlayhead.store (clock, std::memory_order_release);

    if (renderAhead.load (std::memory_order_relaxed))
        workers.wake();

    // A block played counts once every worker that read what was handed them for their ahead blocks before the block before
    // has left (AheadReaders), so that what is let go of by the count (an audio file's chunks, audio/AudioFile.cpp; the
    // plans the host keeps) no ahead block reads either; with none reading, every block. Sequentially consistent, as
    // audio/AudioFile.cpp lets go of chunks by it.
    if (aheadReaders.tryMoveOn())
        blocksPlayed.fetch_add (1, std::memory_order_seq_cst);
}

void Engine::playSpan (const Plan& plan, float* const* outputs, int numOutputs, int offset, int numSamples) noexcept
{
    if (! plan.strips.empty())
    {
        playStrips (plan, offset, numSamples);

        // The master's sound goes out (on the first two channels), or while a version is compared with the song, the one of
        // the two that is heard.
        auto& master = *plan.strips.back().state;

        // Around a jump while playing, and a plan realigned, what goes out fades out and in (the meters before it don't see
        // it).
        if (isFading())
        {
            float* sides[] = { master.buffer.getWritePointer (0, offset), master.buffer.getWritePointer (1, offset) };
            fadeMaster (sides, offset, numSamples);
        }

        // The last line of defence: a stretch with a sample that is no finite number (a device gone wrong, a plug-in's bad
        // output that nothing before caught) goes out as silence, rather than to the audio device, and to the loudness
        // meter, whose filters would keep it.
        if (! isFinite (master.buffer.getReadPointer (0, offset), numSamples)
            || ! isFinite (master.buffer.getReadPointer (1, offset), numSamples))
        {
            juce::FloatVectorOperations::clear (master.buffer.getWritePointer (0, offset), numSamples);
            juce::FloatVectorOperations::clear (master.buffer.getWritePointer (1, offset), numSamples);
        }

        const float* out[] = { master.buffer.getReadPointer (0, offset), master.buffer.getReadPointer (1, offset) };

        // One output alone (a mono device, or one channel chosen in the settings) plays both sides, each at half, rather
        // than the left alone.
        const auto mono = numOutputs == 1 && outputs[0] != nullptr;

        if (plan.comparison.has_value() && numOutputs > 0)
        {
            float* heard[] = { outputs[0] != nullptr ? outputs[0] + offset : nullptr,
                               numOutputs > 1 && outputs[1] != nullptr ? outputs[1] + offset : nullptr };

            if (mono)
            {
                monoSides.clear (0, numSamples);
                heard[0] = monoSides.getWritePointer (0);
                heard[1] = monoSides.getWritePointer (1);
            }

            const auto& comparison = *plan.comparison;
            comparison.state->process (comparison.bounce, plan.tempo, comparison.tempo, out, heard, mono ? 2 : std::min (numOutputs, 2),
                                       transport.sample, numSamples, transport.playing && transport.countIn.left == 0);

            // The version's bounce, a file's samples, the same.
            for (auto* side : heard)
                if (side != nullptr && ! isFinite (side, numSamples))
                    juce::FloatVectorOperations::clear (side, numSamples);

            if (mono)
                for (const auto* side : heard)
                    juce::FloatVectorOperations::addWithMultiply (outputs[0] + offset, side, 0.5f, numSamples);
        }
        else if (mono)
        {
            for (const auto* side : out)
                juce::FloatVectorOperations::addWithMultiply (outputs[0] + offset, side, 0.5f, numSamples);
        }
        else
        {
            for (int channel = 0; channel < std::min (numOutputs, 2); ++channel)
                if (outputs[channel] != nullptr)
                    juce::FloatVectorOperations::add (outputs[channel] + offset, out[channel], numSamples);
        }

        // How loud the song is.
        loudness.process (out, 2, numSamples);
    }

    transport.notesOff = false;
    transport.chase = false;
    transport.flush = transport.starts = false;

    // The audio clips' fade out after a stop moves on.
    if (! transport.playing && stopFade.sample < stopFade.end)
        stopFade.sample = std::min (stopFade.end, stopFade.sample + numSamples);

    if (plan.metronome && transport.playing)
        metronome.findClicks (plan.tempo, transport.sample, offset, numSamples, clock + partStart, getOutputLatency (plan));
}

juce::AudioBuffer<float> Engine::render (int numSamples)
{
    juce::AudioBuffer<float> audio (2, numSamples);
    beginRender();
    renderPart (audio.getArrayOfWritePointers(), numSamples);
    endRender();
    return audio;
}

void Engine::beginRender()
{
    // Ahead by as much as its sound comes out late (delay compensation), so that it starts on time.
    rendering = true;
    play();
    renderSkip = plans.get() != nullptr ? getOutputLatency (*plans.get()) : 0;
    renderBlock.setSize (2, maximumBlockSize);
    renderTaken = renderFilled = 0;
}

void Engine::renderPart (float* const* channels, int numSamples)
{
    for (int written = 0; written < numSamples;)
    {
        // The next block, once the last is all taken: its start skipped while the render is still ahead.
        if (renderTaken == renderFilled)
        {
            process (renderBlock.getArrayOfWritePointers(), 2, maximumBlockSize);
            renderFilled = maximumBlockSize;
            renderTaken = std::min (renderSkip, maximumBlockSize);
            renderSkip -= renderTaken;
            continue;
        }

        const auto taken = std::min (renderFilled - renderTaken, numSamples - written);

        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::copy (channels[channel] + written, renderBlock.getReadPointer (channel, renderTaken), taken);

        renderTaken += taken;
        written += taken;
    }
}

void Engine::endRender()
{
    rendering = false;
}
} // namespace phazite::engine
