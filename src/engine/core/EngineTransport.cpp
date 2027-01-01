// SPDX-License-Identifier: AGPL-3.0-or-later
// The engine's transport (Engine.h): what the message thread asks of it (TransportRequests.h), taken by the audio thread as
// each part with a plan starts; a start (from a count-in), a stop and a jump, each with what it does to what plays (the
// notes, the fades, the take, the clicks to come); the hold where a jump lands among audio clips at another rate; and where
// the audio clips' files play next.
#include "Engine.h"

#include <algorithm>
#include <cmath>

namespace phazite::engine
{
void Engine::play (bool countIn)
{
    requests.play (countIn);
}

void Engine::stop()
{
    requests.stop();
}

void Engine::locate (double beat)
{
    askJump (beat, TransportRequests::Jump::locates);
}

void Engine::returnTo (double beat)
{
    askJump (beat, TransportRequests::Jump::returns);
}

void Engine::startAgain (double beat, bool countIn)
{
    // Stopped, it starts there at once: nothing plays that would end in a step.
    if (! requests.isPlaying())
    {
        locate (beat);
        play (countIn);
        return;
    }

    // Whether it counts in is asked for first, so that whoever takes the jump knows it.
    requests.play (countIn);
    askJump (beat, TransportRequests::Jump::startsAgain);
}

void Engine::askJump (double beat, TransportRequests::Jump kind)
{
    requests.askJump (beat, kind);

    // The audio files where it lands, read there first, ahead of everything else, at once (known bug 36: the reading thread
    // learnt of it only as the engine landed, and read it when it next looked): its audio clips', and a version's bounce
    // compared with the song, at the song's beat in the version's time. The plan given last, which this thread gave.
    // At the plan's own rate, which the audio thread doesn't change (prepare() sets the engine's on the device's thread).
    if (const auto* plan = plans.get())
    {
        const auto rate = plan->tempo.getSampleRate();
        const auto sample = std::llround (plan->tempo.toSamples (beat));

        for (const auto& strip : plan->strips)
            for (const auto& region : strip.audio)
                region.want (sample, rate);

        if (plan->comparison.has_value())
            plan->comparison->bounce.want (std::llround (plan->comparison->tempo.toSamples (beat)), rate);
    }
}

void Engine::takeTransport (const Plan& plan) noexcept
{
    const auto asked = requests.take();

    // A stop first, then the jump, then a start: whatever their order was, from where the playhead was asked to be. A stop
    // that comes while a jump fades out waits for the fade's end, where the jump is taken, and stops there (known bug 162:
    // the jump was taken at once, its fade cut short, in a step).
    if (transport.playing && asked.stops)
    {
        if (jump.pending)
            jump.thenStop = true;
        else
            stopTransport (false);
    }

    const auto& locate = asked.locate;

    if (locate.has_value() && locate->count != requests.getLocatesTaken().load (std::memory_order_relaxed)) // not taken by the stop
    {
        // While the song plays (not counting in), what sounds fades out first; the latest beat asked for is taken then. Held
        // at a landing, silent, it is taken at once (and not held there in turn: Landing).
        if (transport.playing && transport.countIn.left == 0 && ! landing.held)
        {
            // From where what follows a jump just before fades in, if it does, rather than from full level (a fade out
            // across a plan realigned, under way too, goes on: the lower of the two is heard).
            if (! jump.pending)
            {
                jump = { .pending = true, .left = fadingIn > 0 ? std::max (1, fadeLength - fadingIn + 1) : fadeLength };
                fadingIn = 0;
            }

            jump.to = *locate;
            jump.countsIn = asked.countIn;
        }
        else
        {
            takeJump (plan, *locate, asked.countIn, clock + partStart);
        }
    }

    if (asked.plays && ! transport.playing)
        startTransport (plan, asked.countIn);
}

void Engine::startTransport (const Plan& plan, bool countIn) noexcept
{
    // The notes sounding where it starts start too. A count-in: a bar there, on its time signature's beats, at the tempo
    // there.
    if (countIn)
    {
        auto& counting = transport.countIn;
        const auto signature = plan.tempo.getTimeSignatureAt (transport.beat);
        counting.barLength = signature.getBarLength();
        counting.beatLength = signature.getBeatLength();
        counting.samplesPerBeat = plan.tempo.getSamplesPerQuarterNote (transport.beat);
        counting.length = std::llround (counting.barLength * counting.samplesPerBeat);
        counting.left = counting.length;
        counting.firstBeat = transport.beat - counting.barLength;
        counting.barStart = plan.tempo.getBarStart (transport.beat);
        metronome.forget();
    }
    else
    {
        transport.countIn.left = 0; // one it was started again during
    }

    // From a stop, the song starts from silence: tails ringing on from before (a reverb's, a delay's) stop as it starts, as
    // Ableton Live and Bitwig reset plug-ins. Its loop's end doesn't cut them. The audio clips' fade out after the stop
    // before ends there: they start again (AudioRegion fades them in).
    transport.chase = true;
    transport.flush = transport.starts = true;
    transport.playing = true;
    partFromPrediction();         // what was made ahead before is not what plays now
    transport.holdsPlace = false; // what plays goes where the song plays from
    stopFade = {};
    forgetHighestInputs(); // as the channels' (Transport::starts)
}

void Engine::stopTransport (bool fadedOut) noexcept
{
    // The notes sounding end, and what they leave rings on; the audio clips that play, which would stop in a step, fade
    // out from where the song is, unless what goes out has faded out already (a jump's fade, which a stop waits for). The
    // clicks to come don't, but the one sounding rings on.
    if (transport.countIn.left == 0 && ! fadedOut && ! landing.held)
        stopFade = { transport.sample, transport.sample + fadeLength };

    transport.notesOff = true;
    transport.playing = false;
    transport.countIn.left = 0;
    brokeTake = true;
    metronome.forget();
    endHold();
}

void Engine::takeJump (const Plan& plan, TransportRequests::Locate to, bool countsIn, std::int64_t at) noexcept
{
    // A return asked after a stop (returnTo()), taken while stopped or where a stop that waited for its fade takes it: what
    // plays holds the place where the song stopped (the first such return's, if it holds one already). Any other jump, one
    // asked while the song plays on among them, takes what plays with the playhead.
    if (to.kind == TransportRequests::Jump::returns && (! transport.playing || jump.thenStop))
    {
        if (! transport.holdsPlace)
            transport.heldBeat = plan.tempo.toBeats ((double) transport.sample);

        transport.holdsPlace = true;
    }
    else
    {
        transport.holdsPlace = false;
    }

    // A jump while playing: the notes sounding stop, and those where it lands start, from silence, fading in if what
    // sounded faded out. The clicks to come were for where the song was, but the one sounding rings on.
    if (transport.playing)
    {
        transport.notesOff = true;
        transport.flush = true;
        partFromPrediction(); // what was made ahead of the playhead is not where it lands

        if (jump.pending)
            fadingIn = fadeLength;

        // What the paths held is gone with the flush: nothing is played again for a hold across a leave to keep out.
        planSwitch.endHold();
    }

    brokeTake = true;
    transport.chase = true;
    transport.beat = to.beat;
    transport.sample = std::llround (plan.tempo.toSamples (to.beat));
    metronome.forget();
    const auto startsAgain = to.kind == TransportRequests::Jump::startsAgain && transport.playing && ! jump.thenStop;
    jump.pending = jump.thenStop = false;
    requests.tookLocate (to.count);

    // The song starts again there, from its count-in, if it has one.
    if (startsAgain)
        startTransport (plan, countsIn);

    // Playing on from where it lands, held there while the audio clips at another rate there make their resampling ready
    // (Landing, Engine.h): not during a count-in, nor in a render, nor in a run of jumps.
    const auto heldBefore = landing.held;
    endHold();

    if (! transport.playing || transport.countIn.left > 0)
        return;

    const auto inRun = heldBefore || at - landing.lastJump < (std::int64_t) (runSeconds * sampleRate);
    landing.lastJump = at;

    if (holdsLandings && ! rendering && ! inRun && blockLength <= maximumHoldSeconds * sampleRate
        && needsPreparingAt (plan, transport.sample))
        landing.held = true;
}

bool Engine::needsPreparingAt (const Plan& plan, std::int64_t songSample) const noexcept
{
    // (A track whose sound may be made ahead, its claim held while it is looked at: a worker may be playing its clips.)
    for (const auto& strip : plan.strips)
    {
        auto& ahead = strip.state->ahead;
        const auto claims = ahead.isPrepared() && ! strip.audio.empty();

        if (claims)
            ahead.claimForBlock();

        const auto needs = std::any_of (strip.audio.begin(), strip.audio.end(), [this, songSample] (const AudioRegion& region)
                                        { return region.needsPreparing (songSample, sampleRate); });

        if (claims)
            ahead.release();

        if (needs)
            return true;
    }

    return false;
}

void Engine::prepareLanding (const Plan& plan, int numSamples) noexcept
{
    // A share of the block for each, as much of its file as it plays in one (AudioRegion::prepare()).
    const std::int64_t places[] = { transport.sample };

    for (const auto& strip : plan.strips)
    {
        auto& ahead = strip.state->ahead;
        const auto claims = ahead.isPrepared() && ! strip.audio.empty();

        if (claims)
            ahead.claimForBlock();

        for (const auto& region : strip.audio)
            region.prepare (transport.sample, false, places, sampleRate, numSamples);

        if (claims)
            ahead.release();
    }
}

void Engine::expectAudio (const Plan& plan) noexcept
{
    // Where the audio clips' files play next that what reads them ahead can't see coming (audio/AudioFile.h reads ahead of
    // where a file plays): while the song waits to play, where the playhead is, from where it will start; and the loop's
    // start, which follows the loop's end. Each is read ahead of as a place the file plays is.
    // (Kept for the strips' audio clips at another rate, which make their resampling ready for the first of them that each
    // plays at: AudioRegion::prepare().)
    auto& places = expectedPlaces;
    auto& numPlaces = numExpectedPlaces;
    numPlaces = 0;

    // A jump fading out: where it lands, first (its file read there first already: locate()).
    if (jump.pending)
        places[numPlaces++] = std::llround (plan.tempo.toSamples (jump.to.beat));

    if (! transport.playing || transport.countIn.left > 0)
        places[numPlaces++] = transport.sample;

    if (plan.loop.has_value() && plan.loop->end > plan.loop->start)
        places[numPlaces++] = std::llround (plan.tempo.toSamples (plan.loop->start));

    for (const auto& strip : plan.strips)
        for (const auto& region : strip.audio)
            for (size_t i = 0; i < numPlaces; ++i)
                region.expect (places[i], sampleRate);

    // A version's bounce compared with the song, the same, at the song's beats in the version's time (known bug 39).
    if (plan.comparison.has_value())
        for (size_t i = 0; i < numPlaces; ++i)
            plan.comparison->bounce.expect (std::llround (plan.comparison->tempo.toSamples (plan.tempo.toBeats ((double) places[i]))),
                                            sampleRate);
}
} // namespace phazite::engine
