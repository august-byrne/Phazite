// SPDX-License-Identifier: AGPL-3.0-or-later
// The engine's strips (Engine.h): a stretch of a block played through every strip of the plan, each a task on the audio
// thread and the workers, in the plan's order; a strip's notes and live notes, its modulators, its devices and containers,
// what it adds up and listens to, its fader and its taps. Everything here runs for every strip in every stretch, and
// stays in this one file so that what it calls is compiled with it.
#include "Engine.h"
#include "devices/core/AudioThreads.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <optional>
#include <utility>

namespace phazite::engine
{
namespace
{
    // Where a control rests, as a device takes it: the bend in its middle, the channel's pressure at none, and a controller
    // where MIDI's Reset All Controllers (RP-015) sets it, or none for one it leaves as it is: the mod wheel, breath and the
    // foot at none, expression at full, and the pedals (sustain, portamento, sostenuto, soft, legato, hold 2) up.
    std::optional<float> getRestValue (devices::NoteEvent::Type type, int number) noexcept
    {
        if (type != devices::NoteEvent::Type::controller)
            return 0.0f;

        switch (number)
        {
            case 1:
            case 2:
            case 4:
            case 64:
            case 65:
            case 66:
            case 67:
            case 68:
            case 69:
                return 0.0f;
            case 11:
                return 1.0f;
            default:
                return std::nullopt;
        }
    }

    // What puts a control back where it rests, by its place in NoteSequence::Controls.
    devices::NoteEvent makeRest (size_t place) noexcept
    {
        using Type = devices::NoteEvent::Type;
        const auto channel = (int) (place / NoteSequence::controlsPerChannel);
        const auto number = place % NoteSequence::controlsPerChannel;

        if (number == NoteSequence::bendPlace)
            return { Type::pitchBend, 0, 0, 0.0f, channel };

        if (number == NoteSequence::pressurePlace)
            return { Type::channelPressure, 0, 0, 0.0f, channel };

        return { Type::controller, 0, (int) number, getRestValue (Type::controller, (int) number).value_or (0.0f), channel };
    }

    // A note's key among a strip's notes sounding (StripState::sounding): its channel and pitch.
    size_t getNoteKey (int channel, int pitch) noexcept
    {
        return (size_t) (channel & 15) * 128 + (size_t) std::clamp (pitch, 0, 127);
    }

    // How many times the programs sent to a strip's instruments were forgotten, all told (a count that only moves on, so
    // that any forgetting since the last look makes it another); none for a strip without an instrument.
    std::uint32_t countProgramsForgotten (const Plan::Strip& strip) noexcept
    {
        std::uint32_t count = 0;

        if (strip.instrument == 0)
            return count;

        for (const auto& device : strip.devices)
            if (device.node->getDeviceInfo().kind == devices::DeviceKind::instrument)
                count += device.node->countProgramsForgotten();

        return count;
    }
} // namespace

void Engine::playStrips (const Plan& plan, int offset, int numSamples) noexcept
{
    // Where the song is for the stretch of the block. Where automation is: moving with the song while it plays; at the
    // playhead while the song is stopped, or where it stopped while it holds that place (returnTo()), so that what rings on
    // after Stop rings on as it was. The control points it and modulation move on are the song's while it plays, time's
    // while it is stopped. (What the transport itself does, the audio clips' reading ahead and their fade after a stop,
    // follow the playhead.)
    Span span { this, &plan, offset, numSamples };
    span.songSample = getPlaceSample (plan);
    span.beat = plan.tempo.toBeats ((double) span.songSample);
    span.tempo = plan.tempo.getTempoAt (span.beat);
    span.timeSignature = plan.tempo.getTimeSignatureAt (span.beat);
    span.bars = plan.tempo.getBarsAt (span.beat);
    span.barStart = plan.tempo.getBarStart (span.beat);

    if (transport.playing && numSamples > 0)
    {
        const auto endBeat = plan.tempo.toBeats ((double) (transport.sample + numSamples));
        span.beatsPerSample = (endBeat - span.beat) / numSamples;
        span.barsPerSample = (plan.tempo.getBarsAt (endBeat) - span.bars) / numSamples;
    }

    span.clock = clock + partStart + offset;
    span.gridSample = transport.playing ? transport.sample : span.clock;
    span.pass = ++passes;
    span.flush = transport.flush;
    span.starts = transport.starts;
    span.playing = transport.playing;
    span.playhead = transport.sample;
    span.notesOff = transport.notesOff;
    span.chase = transport.chase;
    span.endsAtLoop = endsAtLoop;
    span.isRendering = rendering || playingAsRender;
    span.preparesPlaying = transport.playing && ! jump.pending;
    span.expectedPlaces = std::span (expectedPlaces.data(), numExpectedPlaces);
    span.live = liveInput.getEvents();
    span.inputs = partInputs.data();
    span.numInputs = numPartInputs;
    span.sampleRate = sampleRate;

    // Paths that leave fade out alone (PlanSwitch.h), each from the first stretch it is heard to leave in.
    span.leaving = planSwitch.getLeaving();

    // The audio clips: while the song plays, faded out before the loop's end, which cuts them (as much as half the loop);
    // after a stop, for as long as they fade out from where it stopped.
    if (transport.playing)
    {
        span.playsAudio = true;
        span.audioSample = transport.sample;

        if (plan.loop.has_value())
        {
            const auto loopStart = std::llround (plan.tempo.toSamples (plan.loop->start));
            const auto loopEnd = std::llround (plan.tempo.toSamples (plan.loop->end));
            span.cut = { loopEnd, (int) std::min<std::int64_t> (fadeLength, (loopEnd - loopStart) / 2) };
        }
    }
    else if (stopFade.sample < stopFade.end)
    {
        span.playsAudio = true;
        span.audioSample = stopFade.sample;
        span.cut = { stopFade.end, fadeLength, true };
    }
    span.points = std::span (controlPoints.data(), (size_t) findControlPoints (plan, span.gridSample, numSamples, transport.playing,
                                                                               getPlaceSample (plan), sampleRate, controlPoints));

    // Each strip a task, in the plan's order, on the audio thread and the workers; each waits for what it takes in, done
    // in tasks before it, and adds it up in its inputs' order (Plan::Strip::inputs), so that the sound is the same to the
    // last bit on one thread or many. Before them, a task for each instrument handed its blocks early (a plug-in in its
    // helper), which then plays beside the others while the strips before its own play. A track and the master alone
    // can't play side by side: the audio thread plays them without waking anyone.
    if (plan.strips.size() <= 2)
    {
        for (size_t i = 0; i < plan.strips.size(); ++i)
            playStrip (span, i);

        return;
    }

    span.startsEarly = true;
    workers.run ((int) (plan.earlyStrips.size() + plan.strips.size()),
                 [] (void* context, int index) noexcept
                 {
                     const auto& job = *static_cast<Span*> (context);
                     const auto& early = job.plan->earlyStrips;

                     if (index < (int) early.size())
                         job.engine->startStrip (job, (size_t) early[(size_t) index]);
                     else
                         job.engine->playStrip (job, (size_t) index - early.size());
                 },
                 &span);
}

void Engine::startStrip (const Span& span, size_t index) noexcept
{
    // Its notes, what is played live into it and its modulators, then its instrument handed the block (muted too: its
    // channel silences what comes out); its own task takes what it played (playStrip()).
    const auto& strip = span.plan->strips[index];
    auto& state = *strip.state;

    // A track whose sound may be made ahead is handed its block early only where its devices play from (its claim then
    // held until its own task has played it: playOwnSoundOrAhead()), and as the stretch is: not where its sound was made
    // ahead (seen without its claim, as only the audio thread moves what is made back), nor after a stop that its own
    // task plays otherwise.
    state.handedEarly = true;

    if (auto& ahead = state.ahead; ahead.isPrepared())
    {
        state.handedEarly = ahead.getMadeTo() <= span.clock;

        if (state.handedEarly)
        {
            ahead.claimForBlock();
            state.handedEarly = ahead.getMadeTo() <= span.clock && ! needsSpanOfItsOwn (span, strip);

            if (! state.handedEarly)
                ahead.release();
        }

        if (! state.handedEarly)
        {
            state.startedPass.store (span.pass, std::memory_order_release);
            return;
        }
    }

    if (span.flush)
        flushStrip (strip);

    takeEvents (span, strip);
    const auto& instrument = strip.devices.front();
    auto block = getDeviceBlock (span, strip, 0);
    block.events = std::span (state.events.data(), (size_t) state.numEvents);
    instrument.node->start (state.buffer, span.offset, span.numSamples, block, instrument.automation);
    state.startedPass.store (span.pass, std::memory_order_release);
}

void Engine::takeEvents (const Span& span, const Plan::Strip& strip) noexcept
{
    // What its instrument plays: its notes, and what is played live into it.
    auto& state = *strip.state;
    state.numEvents = 0;

    // The programs sent last are the instrument's: another in its place has been sent none, nor has one whose program
    // changed otherwise since they were sent (DeviceNode::forgetProgramsSent()), so that the chase sends the song's again.
    const auto forgotten = countProgramsForgotten (strip);

    if (state.programsSentTo != strip.instrument || state.programsForgotten != forgotten)
    {
        state.programsSent = StripState::makeNoPrograms();
        state.programsSentTo = strip.instrument;
        state.programsForgotten = forgotten;
    }

    addNotes (span, strip);

    // Which controls the song's notes, all there is so far, leave elsewhere than at rest (StripState::controlsAway).
    if (strip.hasInstrument)
        for (const auto& event : std::span (state.events.data(), (size_t) state.numEvents))
            if (const auto place = NoteSequence::findControl (event.type, event.number, event.channel))
                if (const auto rest = getRestValue (event.type, event.number))
                    state.controlsAway.set (*place, ! juce::exactlyEqual (event.value, *rest));

    // What was played live into it while its sound was made ahead, at the start of what its devices play next
    // (playOwnSoundOrAhead()).
    for (const auto& late : state.lateEvents)
        state.addEvent (late);

    state.lateEvents.clear();

    for (const auto& live : span.live)
    {
        if (live.track == strip.id && live.event.sample >= span.offset && live.event.sample < span.offset + span.numSamples)
        {
            auto event = live.event;
            event.sample -= span.offset;
            state.addEvent (event);
        }
    }

    state.sortEvents();

    // The program each channel's last program change sets, from the song or played live: what the chase compares with.
    for (int i = 0; i < state.numEvents; ++i)
        if (const auto& event = state.events[(size_t) i]; event.type == devices::NoteEvent::Type::programChange)
            state.programsSent[event.channel] = (std::int8_t) std::clamp (event.number, 0, 127);

    playModulators (span, strip);
}

void Engine::resetContainers (const Plan::Strip& strip) noexcept
{
    for (const auto& container : strip.containers)
    {
        container.state->reset();

        for (const auto& chain : container.chains)
        {
            chain.state->reset();

            if (chain.delay != nullptr)
                chain.delay->reset();
        }
    }
}

void Engine::flushStrip (const Plan::Strip& strip) noexcept
{
    // Nothing it heard before rings on: its devices start from silence (a plug-in as its helper is handed its next block),
    // and so do the delays that line up what it adds and listens to (and what a device holds back for its sidechain), and
    // its containers' dry sound.
    flushOwnSound (strip);

    for (const auto& input : strip.inputs)
        if (input.delay != nullptr)
            input.delay->reset();

    if (strip.ownSoundDelay != nullptr)
        strip.ownSoundDelay->reset();

    // What it writes into its taps, which the paths from it read: from silence too.
    for (const auto& tap : strip.taps)
        tap.ring->reset();
}

void Engine::flushOwnSound (const Plan::Strip& strip) noexcept
{
    for (const auto& device : strip.devices)
    {
        device.node->getRunner().reset();

        if (device.sidechainDelay != nullptr)
            device.sidechainDelay->reset();

        if (device.inputDelay != nullptr)
            device.inputDelay->reset();
    }

    resetContainers (strip);
}

DeviceRunner::Block Engine::getDeviceBlock (const Span& span, const Plan::Strip& strip, size_t index) noexcept
{
    const auto& device = strip.devices[index];
    DeviceRunner::Block block;
    block.tempo = span.tempo;
    block.beat = span.beat;
    block.bars = span.bars;
    block.songSample = span.songSample;
    block.timeSignatureNumerator = span.timeSignature.numerator;
    block.timeSignatureDenominator = span.timeSignature.denominator;
    block.barLength = span.timeSignature.getBarLength();
    block.barStart = span.barStart;
    block.isPlaying = span.playing;
    block.isRendering = span.isRendering;
    block.beatsPerSample = span.beatsPerSample;
    block.barsPerSample = span.barsPerSample;
    block.sample = span.gridSample;
    block.automationBeat = span.beat;

    // Where the song is for a device that sound comes into late (through devices before it, or, on a sum, through the strips
    // it adds up): the song's place less that latency, for its automation and for everything it counts from the song's
    // place itself (an LFO in time with the song, its grid of control steps, a noise that starts with the song), so that
    // each meets the sound that belongs there whatever stands before the device. Without it, a latency added before a
    // device moved what it played against its sound (until 2026-11-18 only its automation was moved).
    if (span.playing && device.latency > 0)
    {
        const auto& tempo = span.plan->tempo;
        const auto sample = span.playhead - device.latency;
        const auto beat = tempo.toBeats ((double) sample);
        const auto timeSignature = tempo.getTimeSignatureAt (beat);
        block.songSample = sample;
        block.beat = beat;
        block.automationBeat = beat;
        block.tempo = tempo.getTempoAt (beat);
        block.bars = tempo.getBarsAt (beat);
        block.barStart = tempo.getBarStart (beat);
        block.timeSignatureNumerator = timeSignature.numerator;
        block.timeSignatureDenominator = timeSignature.denominator;
        block.barLength = timeSignature.getBarLength();
    }

    // What modulates it: its strip's modulators, on the block's control points; an automated macro's curve read as late as
    // its own automation (ModulatorNode::getValuesLate()).
    if (auto* modulation = device.modulation.get())
    {
        const auto reading = span.playing ? ModulatorNode::Reading { block.automationBeat, block.beatsPerSample, span.gridSample }
                                          : ModulatorNode::Reading {};
        const auto* curves = strip.modulatorCurves.get();
        const auto* late = modulation->late.get();
        const auto room = late != nullptr && ! modulation->sources.empty() ? late->size() / modulation->sources.size() : 0;
        const auto points = span.points;

        for (size_t source = 0; source < modulation->sources.size() && source < strip.modulators.size(); ++source)
        {
            const auto* curve = curves != nullptr && source < curves->size() ? (*curves)[source].get() : nullptr;
            const auto into = room > 0 ? std::span (modulation->late->data() + source * room, room) : std::span<float>();
            modulation->sources[source].points = strip.modulators[source]->getValuesLate (curve, points, reading, into);
            modulation->sources[source].isOn = strip.modulators[source]->isOn();
        }

        block.modulation = modulation;
    }

    return block;
}

bool Engine::hasInstrumentContainer (const Plan::Strip& strip) noexcept
{
    return ! strip.containers.empty() && strip.containers.front().first == 0 && strip.containers.front().instrument;
}

void Engine::playDevice (const Span& span, const Plan::Strip& strip, size_t index, juce::AudioBuffer<float>& buffer,
                         std::span<devices::NoteEvent> events) noexcept
{
    const auto& plan = *span.plan;
    const auto& device = strip.devices[index];
    const auto offset = span.offset, numSamples = span.numSamples;
    auto block = getDeviceBlock (span, strip, index);
    block.events = events;

    block.partOutputs = device.parts;
    block.outputOffset = offset;

    // What comes into it, held back to meet a sidechain that comes later (Plan::Device::inputDelay): through the buffer's
    // third and fourth channels, which every buffer a device plays in has for its sidechain, and which the sidechain fills
    // after.
    if (device.inputDelay != nullptr)
    {
        float* sides[] = { buffer.getWritePointer (0, offset), buffer.getWritePointer (1, offset) };
        float* held[] = { buffer.getWritePointer (2, offset), buffer.getWritePointer (3, offset) };
        const float* came[] = { held[0], held[1] };

        for (int channel = 0; channel < 2; ++channel)
        {
            juce::FloatVectorOperations::copy (held[channel], sides[channel], numSamples);
            juce::FloatVectorOperations::clear (sides[channel], numSamples);
        }

        const auto [startGain, endGain] = span.getPathGains (device.inputDelay.get(), { 1.0f, 1.0f });
        device.inputDelay->addDelayed (came, sides, numSamples, startGain, endGain);
    }

    // What its sidechain listens to: another strip after its fader and before its mute, lined up with its sound.
    if (device.sidechain >= 0)
    {
        const auto& heard = plan.strips[(size_t) device.sidechain].state->beforeMute;
        const float* from[] = { heard.getReadPointer (0, offset), heard.getReadPointer (1, offset) };
        float* into[] = { buffer.getWritePointer (2, offset), buffer.getWritePointer (3, offset) };
        juce::FloatVectorOperations::clear (into[0], numSamples);
        juce::FloatVectorOperations::clear (into[1], numSamples);
        const auto [startGain, endGain] = span.getPathGains (device.sidechainDelay.get(), { 1.0f, 1.0f });
        (device.sidechainDelay != nullptr ? *device.sidechainDelay : noDelay).addDelayed (from, into, numSamples, startGain, endGain);
        block.hasSidechain = true;
    }

    device.node->process (buffer, offset, numSamples, block, device.automation);
}

void Engine::playContainer (const Span& span, const Plan::Strip& strip, const Plan::Container& container, float* const* channels) noexcept
{
    const auto offset = span.offset, numSamples = span.numSamples;
    auto& kept = *container.state;
    const auto count = std::min (container.chains.size(), (size_t) maximumChains);

    // What comes in, kept to mix with what the chains put out (an instrument container's chains start from silence).
    if (! container.instrument)
        kept.keepDry (channels, numSamples);

    // Each chain's part of it in its buffer; an instrument container's, its instrument's notes, those in its ranges.
    std::array<ChainPart, maximumChains> parts {};

    for (size_t c = 0; c < count; ++c)
    {
        const auto& chain = container.chains[c];
        auto& state = *chain.state;
        parts[c] = { &state, chain.crossover.get(), {} };

        // An automated macro's curve as played at the song's place here, not late: the crossover reads its own automation
        // there too (span.beat below), so the two stay together.
        if (container.split == Split::bands && ! chain.crossoverModulation.empty())
            parts[c].crossoverModulation = getFaderModulation (span, strip, chain.crossoverModulation, state.crossoverModulation, false);

        if (container.instrument)
        {
            juce::FloatVectorOperations::clear (state.buffer.getWritePointer (0, offset), numSamples);
            juce::FloatVectorOperations::clear (state.buffer.getWritePointer (1, offset), numSamples);
            state.numEvents = 0;

            for (int e = 0; e < strip.state->numEvents; ++e)
                if (const auto& event = strip.state->events[(size_t) e]; state.takes (event) && state.numEvents < (int) state.events.size())
                    state.events[(size_t) state.numEvents++] = event;
        }
    }

    if (! container.instrument)
        splitIntoParts (container.split, channels, offset, numSamples, std::span (parts.data(), count),
                        { span.beat, span.beatsPerSample, span.gridSample });

    // Each through its devices and its fader, lined up with the latest and added up. One muted (or soloed out) is silenced
    // by its fader, its devices playing on, as a track's are (known bug 78).
    juce::FloatVectorOperations::clear (channels[0], numSamples);
    juce::FloatVectorOperations::clear (channels[1], numSamples);

    for (size_t c = 0; c < count; ++c)
    {
        const auto& chain = container.chains[c];
        auto& state = *chain.state;
        auto& fader = state.getFader();

        for (int d = chain.first; d < chain.first + chain.count; ++d)
        {
            const auto events = container.instrument && d == chain.first ? std::span (state.events.data(), (size_t) state.numEvents)
                                                                         : std::span<devices::NoteEvent>();
            playDevice (span, strip, (size_t) d, state.buffer, events);
        }

        float* sides[] = { state.buffer.getWritePointer (0, offset), state.buffer.getWritePointer (1, offset) };
        Channel::Automation automation;
        automation.volume = chain.volume.get();
        automation.pan = chain.pan.get();
        automation.beatsPerSample = span.beatsPerSample;
        automation.sample = span.gridSample;
        automation.beat =
            chain.volume != nullptr || chain.pan != nullptr
                ? (span.playing && chain.latency > 0 ? span.plan->tempo.toBeats ((double) (span.playhead - chain.latency)) : span.beat)
                : span.beat;
        automation.volumeModulation = getFaderModulation (span, strip, chain.volumeModulation, state.volumeModulation, true, chain.latency);
        automation.panModulation = getFaderModulation (span, strip, chain.panModulation, state.panModulation, true, chain.latency);
        fader.process (sides, 2, numSamples, automation);
        const auto [startGain, endGain] = span.getPathGains (chain.delay.get(), { 1.0f, 1.0f });
        (chain.delay != nullptr ? *chain.delay : noDelay).addDelayed (sides, channels, numSamples, startGain, endGain);
    }

    if (! container.instrument)
        kept.mix (channels, numSamples);
}

void Engine::playStrip (const Span& span, size_t index) noexcept
{
    const auto& plan = *span.plan;
    const auto& strip = plan.strips[index];
    const auto offset = span.offset, numSamples = span.numSamples;

    // Its devices' parts' own outputs, silent until they play into them: a device that doesn't play in a block (asleep)
    // would leave what it played before for a part's track to add again.
    for (const auto& device : strip.devices)
        for (const auto& part : device.partOutputs)
            part->clear (offset, numSamples);

    const auto beat = span.beat, beatsPerSample = span.beatsPerSample;
    const auto gridSample = span.gridSample;
    const auto getAutomationBeat = [&span, &plan, beat] (int latency)
    { return span.playing && latency > 0 ? plan.tempo.toBeats ((double) (span.playhead - latency)) : beat; };

    // What it takes in, done first: what it adds up, and what its devices' sidechains listen to; and its instrument's
    // block handed over early, in a task before.
    const auto waitFor = [&span] (const std::atomic<std::uint64_t>& done)
    { devices::spinUntil ([&] { return done.load (std::memory_order_acquire) == span.pass; }); };

    for (const auto& input : strip.inputs)
        waitFor (plan.strips[(size_t) input.strip].state->donePass);

    for (const auto& device : strip.devices)
        if (device.sidechain >= 0)
            waitFor (plan.strips[(size_t) device.sidechain].state->donePass);

    const auto startedEarly = span.startsEarly && strip.startsEarly;
    auto& state = *strip.state;

    if (startedEarly)
        waitFor (state.startedPass);

    // Its own sound: made ahead, or played here (render-ahead: playOwnSoundOrAhead()); as it plays it otherwise, flushed as
    // its instrument was handed its block, if it was.
    if (state.ahead.isPrepared())
    {
        playOwnSoundOrAhead (span, strip, startedEarly && state.handedEarly);
    }
    else
    {
        if (! startedEarly && span.flush)
            flushStrip (strip);

        playOwnSound (span, strip, state.buffer, ! startedEarly);
    }

    float* channels[] = { state.buffer.getWritePointer (0, offset), state.buffer.getWritePointer (1, offset) };

    // What it sends before its fader, muted too (its sends' cuts say whether each sends: SendLevel).
    if (strip.feedsBeforeFader)
        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::copy (state.beforeFader.getWritePointer (channel, offset), channels[channel], numSamples);

    Channel::Automation faderAutomation;
    faderAutomation.volume = strip.volume.get();
    faderAutomation.pan = strip.pan.get();
    faderAutomation.beatsPerSample = beatsPerSample;
    faderAutomation.sample = gridSample;
    faderAutomation.beat = strip.volume != nullptr || strip.pan != nullptr ? getAutomationBeat (strip.latency) : beat;
    faderAutomation.volumeModulation =
        getFaderModulation (span, strip, strip.volumeModulation, state.volumeModulation, true, strip.latency);
    faderAutomation.panModulation = getFaderModulation (span, strip, strip.panModulation, state.panModulation, true, strip.latency);
    // Its sound before its mute, for a sidechain (which hears a muted track, as its design says) and for its sends after
    // the fader (whose cut says whether they send: SendLevel).
    float* beforeMute[] = { state.beforeMute.getWritePointer (0, offset), state.beforeMute.getWritePointer (1, offset) };
    const auto keepsBeforeMute = strip.feedsSidechain || strip.feedsBeforeMute;

    if (span.starts)
        state.getChannel().getMeter().forgetHighestPeak();

    state.getChannel().process (channels, 2, numSamples, faderAutomation, keepsBeforeMute ? beforeMute : nullptr);

    if (strip.listener != nullptr)
        strip.listener->hear (channels, numSamples);

    // What comes out of it at each tap, into the tap's ring, for the paths from there, which read it once this pass is
    // done (each waits for it): once, however many paths read it.
    for (const auto& tap : strip.taps)
    {
        using Point = Plan::Strip::TapPoint;
        const auto& from = tap.point == Point::beforeFader  ? state.beforeFader
                           : tap.point == Point::beforeMute ? state.beforeMute
                                                            : state.buffer;
        const float* sides[] = { tap.part != nullptr ? tap.part->getChannel (0) + offset : from.getReadPointer (0, offset),
                                 tap.part != nullptr ? tap.part->getChannel (1) + offset : from.getReadPointer (1, offset) };
        tap.ring->start();
        tap.ring->write (sides, numSamples);
    }

    // An envelope follower listens to its track after the fader, for the next block.
    for (const auto& modulator : strip.modulators)
        modulator->listen (channels, 2, numSamples);

    state.donePass.store (span.pass, std::memory_order_release);
}

void Engine::playOwnSound (const Span& span, const Plan::Strip& strip, juce::AudioBuffer<float>& buffer, bool takesEvents) noexcept
{
    auto& state = *strip.state;
    const auto offset = span.offset, numSamples = span.numSamples;
    float* channels[] = { buffer.getWritePointer (0, offset), buffer.getWritePointer (1, offset) };
    juce::FloatVectorOperations::clear (channels[0], numSamples);
    juce::FloatVectorOperations::clear (channels[1], numSamples);

    if (strip.inputsAt < 0)
        addInputs (span, strip, buffer);

    // Its events and modulators, unless they were taken as its instrument was handed its block.
    if (takesEvents)
        takeEvents (span, strip);

    // What it plays, muted (or soloed out) too: its channel silences what comes out, and its instrument and effects play
    // on, as in Ableton Live and most DAWs, so that a note held, a reverb's tail and a delay's echoes are heard at once as
    // it is heard again (known bug 78: it stopped playing, and the notes it held stayed silent until its next).
    // Its audio clips play into it before its effects, beside its instrument (after it, which plays into a cleared
    // buffer).
    const auto playAudio = [&]
    {
        if (span.playsAudio)
            for (const auto& region : strip.audio)
                region.play (channels, span.audioSample, numSamples, span.sampleRate, span.isRendering, state.scratch, span.cut);
    };

    auto audioPlayed = false;

    if (! strip.hasInstrument)
    {
        addInput (span, strip, channels);
        playAudio();
        audioPlayed = true;
    }

    // Its devices in their order, a container's chains side by side in buffers of their own; its instrument (or its
    // instrument container) first, given its notes, and its audio clips after it; what it adds up where it comes in.
    const auto instrumentContainer = hasInstrumentContainer (strip);
    auto container = strip.containers.begin();
    auto inputsAdded = strip.inputsAt < 0;

    for (size_t i = 0;;)
    {
        const auto atInstrumentContainer = container != strip.containers.end() && container->first == (int) i && container->instrument;

        if (! inputsAdded && (int) i >= strip.inputsAt && ! atInstrumentContainer) // which plays from silence
        {
            addInputs (span, strip, buffer);
            inputsAdded = true;
        }

        if (container != strip.containers.end() && container->first == (int) i)
        {
            playContainer (span, strip, *container, channels);
            i += (size_t) container->count;
            ++container;
        }
        else if (i < strip.devices.size())
        {
            const auto isInstrument = i == 0 && strip.hasInstrument && ! instrumentContainer;
            playDevice (span, strip, i, buffer,
                        isInstrument ? std::span (state.events.data(), (size_t) state.numEvents) : std::span<devices::NoteEvent>());
            ++i;
        }
        else
        {
            break;
        }

        if (! audioPlayed)
        {
            playAudio();
            audioPlayed = true;
        }
    }

    if (! audioPlayed)
        playAudio();

    if (! inputsAdded)
        addInputs (span, strip, buffer);

    // Those of files at another rate made ready, a little a block, for where they play from next without playing on to
    // there (known bug 85: the loop's wrap started every one's resampler from nothing, in one block); while a jump fades
    // out, for where it lands first, and where it lands, held there until they are (Landing).
    for (const auto& region : strip.audio)
        region.prepare (span.playhead + numSamples, span.preparesPlaying, span.expectedPlaces, span.sampleRate, numSamples);
}

void Engine::playOwnSoundOrAhead (const Span& span, const Plan::Strip& strip, bool handedEarly) noexcept
{
    auto& state = *strip.state;
    auto& ahead = state.ahead;
    const auto numSamples = span.numSamples;
    const auto moves = state.getMovesByHand();
    const auto livesByItself = playsLiveByItself (span, strip, moves);

    // The whole stretch made as it plays, and nothing played live into it: read, its claim not taken (in a plan in which
    // it may play ahead, where no worker plays it while it plays live by itself only as a worker reads it now).
    if (! handedEarly && readsMadeAlone (span, strip))
    {
        tellWorkers (state, livesByItself, moves);
        float* into[] = { state.buffer.getWritePointer (0, span.offset), state.buffer.getWritePointer (1, span.offset) };
        ahead.read (span.clock, into, numSamples);
        return;
    }

    // Else its claim, so that no worker plays its devices meanwhile (held already if its instrument was handed its block
    // early, which it was only where nothing was made ahead: startStrip()); a worker's piece waited for. Whether its
    // devices play here from now on is set under it, so that a worker that takes the claim after it sees it, one on the
    // plan before too, and lets go (playAheadOf()): from here on its modulators are played here and read by its fader,
    // outside the claim.
    if (! handedEarly)
        ahead.claimForBlock();

    tellWorkers (state, ! strip.mayPlayAhead || livesByItself, moves);

    const auto made = (int) std::clamp<std::int64_t> (ahead.getMadeTo() - span.clock, 0, numSamples);
    const auto startsAgain = ahead.takeStartAgain();
    auto keepsMade = false;

    if (made > 0
        && (ahead.getMadeUnder() != aheadNumber || span.flush || startsAgain || ! strip.playsAlone
            || (! strip.mayPlayAhead && hearsModulatorPlayedAhead (span, strip))))
    {
        // Made ahead where the song went otherwise than it plays (a start, a jump, the loop or the tempo changed over it),
        // with its own paths as a plan switch fades them out or lines them up anew, or in a plan before one that gives it
        // what it takes in (or reads a modulator played ahead whose values over the stretch weren't kept): its devices
        // start again here from silence, as at a jump, the notes sounding there starting, what was made fading out over
        // the start of what they play. Not
        // after a start or a jump, which flush every strip and fade what goes out, nor what was made before the engine was
        // last prepared (a device that started again, perhaps at another rate), which fade nothing.
        const auto fresh = span.flush || (std::int32_t) (ahead.getMadeUnder() - numberSincePrepared) < 0;
        const auto fade = fresh ? 0 : std::min (made, fadeLength);
        float* old[] = { state.aheadBuffer.getWritePointer (0), state.aheadBuffer.getWritePointer (1) };

        if (fade > 0)
            ahead.read (span.clock, old, fade);

        if (fresh)
            flushStrip (strip);
        else
            flushOwnSound (strip);

        state.lateEvents.clear(); // the notes it played end
        ahead.played = {};
        ahead.stopFade = {};
        auto again = span;
        again.notesOff = again.chase = true;
        playOwnSoundLive (again, strip, true);

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* sound = state.buffer.getWritePointer (channel, span.offset);

            for (int i = 0; i < fade; ++i)
            {
                const auto gain = (float) (i + 1) / (float) (fade + 1);
                sound[i] = sound[i] * gain + old[channel][i] * (1.0f - gain);
            }
        }
    }
    else if (made > 0)
    {
        // What was made, as far as it goes; what is played live into it meanwhile taken by its devices as they play next, at
        // their start (late by as much as its sound is made ahead); and the rest played here, from where its devices are.
        // In a plan in which it doesn't play ahead, the modulators its fader, its pan and its sends read played for the
        // stretch first, as they would be with its devices, and those played ahead read as they kept what they played there.
        if (! strip.mayPlayAhead)
            playHeardModulators (span, strip);

        float* into[] = { state.buffer.getWritePointer (0, span.offset), state.buffer.getWritePointer (1, span.offset) };
        ahead.read (span.clock, into, made);

        for (const auto& live : span.live)
        {
            if (live.track == strip.id && live.event.sample >= span.offset && live.event.sample < span.offset + made)
            {
                auto event = live.event;
                event.sample = 0;
                state.addLateEvent (event);
            }
        }

        keepsMade = made == numSamples;

        if (! keepsMade)
            playOwnSoundLive (skipInSpan (span, strip, made), strip, true);
    }
    else
    {
        if (span.flush && ! handedEarly)
            flushStrip (strip);

        playOwnSoundLive (span, strip, ! handedEarly);
    }

    // Its devices played as far as the stretch's end, under the prediction the audio thread plays by now; or what was made
    // reaches past it.
    if (! keepsMade)
        ahead.setMadeTo (span.clock + numSamples, aheadNumber);

    // Render-ahead off, and nothing it made still to be heard (nor its audio clips' fade after a stop that what was made
    // played past): it plays as a track without a ring from the next stretch on, taking no claim.
    if (made == 0 && ! renderAhead.load (std::memory_order_relaxed) && ! (ahead.played.ahead && ahead.stopFade.sample < ahead.stopFade.end))
        ahead.retire();

    ahead.release();
}

void Engine::playOwnSoundLive (const Span& span, const Plan::Strip& strip, bool takesEvents) noexcept
{
    auto& state = *strip.state;
    auto& ahead = state.ahead;
    auto& played = ahead.played;

    if (! needsSpanOfItsOwn (span, strip))
    {
        playOwnSound (span, strip, state.buffer, takesEvents);
    }
    else
    {
        // Stopped since its devices last played as the song played: its notes end here, where its sound made then ends;
        // and where that was made ahead, its audio clips fade out from where they played to (the song's stop, before it,
        // they played past).
        auto own = span;

        if (played.playing)
        {
            own.notesOff = true;
            played.playing = false;
            ahead.stopFade = {};

            if (played.ahead)
                ahead.stopFade = { played.songSample, played.songSample + fadeLength };
        }

        if (played.ahead)
        {
            auto& fade = ahead.stopFade;
            own.playsAudio = fade.sample < fade.end;
            own.audioSample = fade.sample;
            own.cut = { fade.end, fadeLength, true };
            fade.sample = std::min (fade.end, fade.sample + span.numSamples);
        }

        playOwnSound (own, strip, state.buffer, takesEvents);
    }

    if (span.playing)
        played = { true, false, span.playhead + span.numSamples };
}

bool Engine::needsSpanOfItsOwn (const Span& span, const Plan::Strip& strip) noexcept
{
    // Stopped since its devices last played as the song played; or after a stop that its sound made ahead played past,
    // while its audio clips fade out from there, or the song's do from where it stopped.
    const auto& ahead = strip.state->ahead;
    return ! span.playing
           && (ahead.played.playing || (ahead.played.ahead && (span.playsAudio || ahead.stopFade.sample < ahead.stopFade.end)));
}

bool Engine::readsMadeAlone (const Span& span, const Plan::Strip& strip) const noexcept
{
    // Only the audio thread moves what is made back or numbers it (AheadSound::setMadeTo()), and a worker writes no nearer
    // than the ring's room past where the audio device reads: what is made of the stretch stays as it is read.
    const auto& ahead = strip.state->ahead;

    if (! strip.mayPlayAhead || span.flush || ahead.isToStartAgain() || ahead.getMadeUnder() != aheadNumber
        || ahead.getMadeTo() < span.clock + span.numSamples)
        return false;

    for (const auto& live : span.live)
        if (live.track == strip.id && live.event.sample >= span.offset && live.event.sample < span.offset + span.numSamples)
            return false;

    return true;
}

bool Engine::playsLiveByItself (const Span& span, const Plan::Strip& strip, std::uint32_t moves) noexcept
{
    // For a while after a value set by hand (its count moved; the first look finds nothing), or a note played live into
    // it, from this stretch on; while it holds notes played live into it (or their pedal), so that their ends are heard at
    // once, whichever track live MIDI went to meanwhile; and while live MIDI goes to it.
    auto& state = *strip.state;
    auto stamped = state.movesKnown && moves != state.movesSeen.load (std::memory_order_relaxed);
    state.movesKnown = true;

    for (const auto& played : span.live)
        if (played.track == strip.id && played.event.sample >= span.offset && played.event.sample < span.offset + span.numSamples)
            stamped = true;

    if (stamped)
        state.liveUntil = span.clock + (std::int64_t) std::ceil (liveSecondsAfterHand * span.sampleRate);

    return strip.id == liveTrack.load (std::memory_order_relaxed) || span.clock < state.liveUntil || liveInput.holdsLive (strip.id);
}

void Engine::tellWorkers (StripState& state, bool playsHere, std::uint32_t moves) noexcept
{
    state.playsHere.store (playsHere, std::memory_order_relaxed);
    state.movesSeen.store (moves, std::memory_order_release); // after playsHere: a worker that reads this reads that as new
}

bool Engine::playsHereForWorkers (const Plan::Strip& strip) const noexcept
{
    // The count the block saw first, then what it said with it (tellWorkers()).
    const auto& state = *strip.state;
    const auto seen = state.movesSeen.load (std::memory_order_acquire);
    return state.getMovesByHand() != seen || state.playsHere.load (std::memory_order_relaxed)
           || strip.id == liveTrack.load (std::memory_order_relaxed);
}

bool Engine::hearsModulatorPlayedAhead (const Span& span, const Plan::Strip& strip) noexcept
{
    // Played past the stretch's start, and what it played over the stretch not kept (ModulatorNode::holds()).
    for (const auto source : span.plan->getModulatorsHeard (strip))
        if (source >= 0 && (size_t) source < strip.modulators.size())
            if (const auto& modulator = *strip.modulators[(size_t) source];
                modulator.playedTo > span.clock && ! modulator.holds (span.points))
                return true;

    return false;
}

void Engine::playHeardModulators (const Span& span, const Plan::Strip& strip) noexcept
{
    // Those not played into the stretch (one played ahead is read as it kept them: hearsModulatorPlayedAhead()), each on
    // the stretch's points, held there for its devices if they play the rest of it (playModulators()). Given no notes:
    // a modulator new to the track hears its notes from where its devices play them.
    const auto end = span.clock + span.numSamples;
    const auto* curves = strip.modulatorCurves.get();

    for (size_t i = 0; i < strip.modulators.size(); ++i)
    {
        auto& modulator = *strip.modulators[i];

        if (modulator.playedTo > span.clock)
            continue;

        modulator.play (span.points, {}, controlPointSpacing / span.sampleRate,
                        curves != nullptr && i < curves->size() ? (*curves)[i].get() : nullptr);
        modulator.playedTo = modulator.heldTo = end;
        modulator.keepPlayed();
    }
}

Engine::Span Engine::skipInSpan (const Span& span, const Plan::Strip& strip, int samples) noexcept
{
    // Where the song is so many samples on, as playStrips() places a stretch, on control points of the strip's own; the
    // notes sounding chased where the stretch started, not again.
    const auto& plan = *span.plan;
    auto rest = span;
    rest.offset += samples;
    rest.numSamples -= samples;
    rest.clock += samples;
    rest.gridSample += samples;
    rest.chase = false;

    if (rest.playsAudio)
        rest.audioSample += samples;

    if (span.playing)
    {
        rest.songSample += samples;
        rest.playhead += samples;
        rest.beat = plan.tempo.toBeats ((double) rest.songSample);
        rest.tempo = plan.tempo.getTempoAt (rest.beat);
        rest.timeSignature = plan.tempo.getTimeSignatureAt (rest.beat);
        rest.bars = plan.tempo.getBarsAt (rest.beat);
        rest.barStart = plan.tempo.getBarStart (rest.beat);
        const auto endBeat = plan.tempo.toBeats ((double) (rest.playhead + rest.numSamples));
        rest.beatsPerSample = (endBeat - rest.beat) / rest.numSamples;
        rest.barsPerSample = (plan.tempo.getBarsAt (endBeat) - rest.bars) / rest.numSamples;
    }

    auto& points = strip.state->aheadPoints;
    rest.points = std::span (points.data(), (size_t) findControlPoints (plan, rest.gridSample, rest.numSamples, rest.playing,
                                                                        rest.songSample, rest.sampleRate, points));
    return rest;
}

void Engine::addInputs (const Span& span, const Plan::Strip& strip, juce::AudioBuffer<float>& buffer) noexcept
{
    // What it adds up, each lined up with the others: strips after their faders, or before them (sends), at their sends'
    // levels, which follow their automation as late as what they send comes in, and their tracks' modulators. Before its
    // devices (a bus's), or, a track others play into or send to, after its own sound, which waits for them first
    // (Plan::Strip::inputsAt, ownSoundDelay): through the buffer's third and fourth channels, as a device's input waits for
    // its sidechain (playDevice()).
    const auto offset = span.offset, numSamples = span.numSamples;
    float* channels[] = { buffer.getWritePointer (0, offset), buffer.getWritePointer (1, offset) };

    // A track others play into, kept heard under a solo only as it carries theirs: its own sound cut (or heard again) here,
    // ahead of what comes in, fading as a mute does (Channel::cutOwnSound()). A drum pad's own track's is the part it is
    // handed, which comes in below: cut once that is in.
    const auto playsPart =
        std::any_of (strip.inputs.begin(), strip.inputs.end(), [] (const Plan::Input& input) { return input.part != nullptr; });

    if (strip.inputsAt >= 0 && ! playsPart)
        strip.state->getChannel().cutOwnSound (channels, 2, numSamples);

    if (strip.ownSoundDelay != nullptr)
    {
        float* held[] = { buffer.getWritePointer (2, offset), buffer.getWritePointer (3, offset) };
        const float* came[] = { held[0], held[1] };

        for (int channel = 0; channel < 2; ++channel)
        {
            juce::FloatVectorOperations::copy (held[channel], channels[channel], numSamples);
            juce::FloatVectorOperations::clear (channels[channel], numSamples);
        }

        const auto [startGain, endGain] = span.getPathGains (strip.ownSoundDelay.get(), { 1.0f, 1.0f });
        strip.ownSoundDelay->addDelayed (came, channels, numSamples, startGain, endGain);
    }

    if (playsPart)
    {
        for (const auto& input : strip.inputs)
            if (input.part != nullptr)
                addSum (span, strip, input, channels);

        if (strip.inputsAt >= 0)
            strip.state->getChannel().cutOwnSound (channels, 2, numSamples);
    }

    for (const auto& input : strip.inputs)
        if (! playsPart || input.part == nullptr)
            addSum (span, strip, input, channels);

    if (strip.inputListener != nullptr)
        strip.inputListener->hear (channels, numSamples);
}

void Engine::addSum (const Span& span, const Plan::Strip& strip, const Plan::Input& input, float* const* channels) noexcept
{
    // A strip it adds up, lined up with the others: after its fader, or before it (a send), at its send's level, which follows
    // its automation as late as what it sends comes in, and its track's modulators.
    const auto& plan = *span.plan;
    const auto offset = span.offset, numSamples = span.numSamples;
    auto& state = *strip.state;
    const auto& sender = plan.strips[(size_t) input.strip];
    const auto& from = *sender.state;
    const auto& sound = input.beforeFader ? from.beforeFader : (input.beforeMute ? from.beforeMute : from.buffer);
    const float* sides[] = { input.part != nullptr ? input.part->getChannel (0) + offset : sound.getReadPointer (0, offset),
                             input.part != nullptr ? input.part->getChannel (1) + offset : sound.getReadPointer (1, offset) };
    SendLevel::Gains level;

    if (input.level != nullptr)
    {
        // Its level on each sample, where its strip has room for them (it was prepared for blocks this long); else the level
        // set by hand, over the block.
        const auto fits = (size_t) numSamples <= state.sendGains.size();
        jassert (fits);
        SendLevel::Automation automation;

        if (fits)
        {
            automation.curve = input.levelCurve.get();
            automation.beatsPerSample = span.beatsPerSample;
            automation.sample = span.gridSample;
            automation.beat = input.levelCurve != nullptr && span.playing && input.latency > 0
                                  ? plan.tempo.toBeats ((double) (span.playhead - input.latency))
                                  : span.beat;
            automation.modulation = getFaderModulation (span, sender, input.levelModulation, state.sendModulation, true, input.latency);
            automation.easeSamples = (int) (SendLevel::easeSeconds * span.sampleRate);
        }

        level = input.level->moveOn (automation, fits ? std::span (state.sendGains.data(), (size_t) numSamples) : std::span<float>());
    }

    const auto [startGain, endGain] = span.getPathGains (input.delay.get(), { level.start, level.end });
    (input.delay != nullptr ? *input.delay : noDelay)
        .addDelayed (sides, channels, numSamples, startGain, endGain, level.followed ? state.sendGains.data() : nullptr);
}

void Engine::addInput (const Span& span, const Plan::Strip& strip, float* const* channels) noexcept
{
    // The inputs it hears: one on both sides, or a pair.
    for (size_t side = 0; side < 2 && ! strip.inputChannels.empty(); ++side)
    {
        const auto channel = strip.inputChannels[std::min (side, strip.inputChannels.size() - 1)];

        if (channel >= 0 && channel < span.numInputs && span.inputs[(size_t) channel] != nullptr)
            juce::FloatVectorOperations::add (channels[side], span.inputs[(size_t) channel] + span.offset, span.numSamples);
    }
}

int Engine::findControlPoints (const Plan& plan, std::int64_t gridSample, int numSamples, bool playing, std::int64_t placeSample,
                               double rate, std::span<ModulatorNode::Point> room) noexcept
{
    // From the one at or before the block's start to the one at or after its end, each where the song is: while it plays,
    // on the song's samples; stopped, on time's, all at the playhead, or where the song stopped while that place is held
    // (numbered apart from the song's, so that none is taken for one given before).
    constexpr std::int64_t stoppedPoints = std::int64_t (1) << 52;
    const auto stoppedAt = (double) placeSample;
    const auto since = (int) (((gridSample % controlPointSpacing) + controlPointSpacing) % controlPointSpacing);
    const auto first = (gridSample - since) / controlPointSpacing;
    const auto count = std::min ((int) room.size(), (since + numSamples + controlPointSpacing - 1) / controlPointSpacing + 1);

    for (int k = 0; k < count; ++k)
    {
        auto& point = room[(size_t) k];
        point.index = first + k + (playing ? 0 : stoppedPoints);
        point.sample = std::max (0, k * controlPointSpacing - since);
        const auto songSample = playing ? (double) (gridSample - since + k * controlPointSpacing) : stoppedAt;
        const auto beat = plan.tempo.toBeats (songSample);
        point.place = { songSample / rate, beat, plan.tempo.getTempoAt (beat), plan.tempo.getBarLength (beat),
                        plan.tempo.getBarsAt (beat) };
    }

    return count;
}

void Engine::playModulators (const Span& span, const Plan::Strip& strip) noexcept
{
    // Its modulators, on the block's control points, each after the notes its instrument starts before the point.
    if (strip.modulators.empty())
        return;

    auto& state = *strip.state;
    state.noteStarts.clear();

    for (int i = 0; i < state.numEvents; ++i)
        if (const auto& event = state.events[(size_t) i];
            event.type == devices::NoteEvent::Type::noteOn || event.type == devices::NoteEvent::Type::portamentoOn)
            state.noteStarts.push_back ({ event.sample, event.number, juce::roundToInt (event.value * 127.0f) });

    // A macro's automation too (Plan::Strip::modulatorCurves, one for each, or none). Not one played for the whole stretch
    // already, as the rest of a stretch whose start was made ahead plays (playHeardModulators()). A track whose sound may
    // be made ahead keeps, for each, the clock it played to and the values it played (ModulatorNode::keepPlayed()); one
    // without a ring, nothing.
    const auto* curves = strip.modulatorCurves.get();
    const auto end = span.clock + span.numSamples;
    const auto keeps = state.ahead.isPrepared();

    for (size_t i = 0; i < strip.modulators.size(); ++i)
    {
        auto& modulator = *strip.modulators[i];

        if (modulator.heldTo >= end)
            continue;

        modulator.play (span.points, state.noteStarts, controlPointSpacing / span.sampleRate,
                        curves != nullptr && i < curves->size() ? (*curves)[i].get() : nullptr);

        if (keeps)
        {
            modulator.playedTo = end;
            modulator.keepPlayed();
        }
    }
}

std::span<const float> Engine::getFaderModulation (const Span& span, const Plan::Strip& strip, const std::vector<Plan::Route>& routes,
                                                   std::vector<float>& offsets, bool late, int latency) noexcept
{
    // Each modulator's value by its amount, added up on each of the block's control points; an automated macro's curve read
    // where what it turns reads its own automation (playStrip()'s getAutomationBeat(), a chain's beat in playContainer()).
    if (routes.empty())
        return {};

    const auto count = std::min (span.points.size(), offsets.size());
    std::fill_n (offsets.begin(), count, 0.0f);
    const auto* curves = strip.modulatorCurves.get();
    ModulatorNode::Reading reading;

    if (curves != nullptr && late && span.playing)
        reading = { latency > 0 ? span.plan->tempo.toBeats ((double) (span.playhead - latency)) : span.beat, span.beatsPerSample,
                    span.gridSample };

    for (const auto& route : routes)
    {
        const auto& modulator = *strip.modulators[(size_t) route.source];

        if (! modulator.isOn())
            continue;

        const auto values = modulator.getValues (span.points);
        const auto* curve = curves != nullptr && (size_t) route.source < curves->size() ? (*curves)[(size_t) route.source].get() : nullptr;

        for (size_t k = 0; k < count && k < values.size(); ++k)
            offsets[k] += route.amount * (curve != nullptr ? modulator.getValueLate (curve, span.points, reading, k) : values[k]);
    }

    return { offsets.data(), count };
}

void Engine::addNotes (const Span& span, const Plan::Strip& strip) noexcept
{
    using Type = devices::NoteEvent::Type;
    auto& state = *strip.state;
    const auto& plan = *span.plan;
    const auto numSamples = span.numSamples;

    if (span.notesOff)
    {
        state.addEvent ({ Type::allNotesOff, 0, 0, 0.0f });
        state.sounding.reset();
    }

    const auto* notes = strip.notes.get();

    if (! span.playing)
        return;

    // Whether another song took the place of the one it played last, playing on (or the strip is new to the song: Plan::song).
    const auto isAnotherSong = std::exchange (state.song, plan.song) != plan.song;

    // A note sounding, by its key there (channel x 128 + pitch), ends at a sample.
    const auto endSounding = [&state] (size_t key, int sample)
    { state.addEvent ({ Type::noteOff, sample, (int) (key % 128), 0.0f, (int) (key / 128) }); };

    // What the notes before left elsewhere than at rest, but for the controls that those played now change.
    const auto putOthersToRest = [&state] (const NoteSequence::Controls& changed)
    {
        if (const auto others = state.controlsAway & ~changed; others.any())
            for (size_t place = 0; place < others.size(); ++place)
                if (others[place])
                    state.addEvent (makeRest (place));
    };

    // None now (the song changed as it played: the track's clips gone, or their notes): what the notes before sounded ends,
    // and what they left elsewhere goes back to rest (a pedal would hold those notes).
    if (notes == nullptr)
    {
        if (state.sequence != nullptr)
        {
            for (size_t key = 0; key < state.sounding.size(); ++key)
                if (state.sounding[key])
                    endSounding (key, 0);

            putOthersToRest ({});
            state.sounding.reset();
            state.sequence = nullptr;
        }

        return;
    }

    const auto from = (double) span.playhead;
    const auto fromBeat = plan.tempo.toBeats (from);

    // As far as the stretch goes, and where it ends at the loop's end, no further than the loop's end in beats: the loop's
    // last sample can end a little past that beat (a beat falls between two samples), and a note that starts on it is the
    // next bar's, which the loop never plays.
    auto toBeat = plan.tempo.toBeats (from + numSamples);

    if (span.endsAtLoop && plan.loop.has_value())
        toBeat = std::min (toBeat, plan.loop->end);

    // The notes sounding here: those that started before it and end after its first sample. A note that ends where the
    // span starts ends on that sample, however its beat rounds to it, so that a song played from where one note ends
    // and the next starts plays the next alone. Found by the sequence's index of them, not by a look through every note
    // before here (known bug 85).
    const auto firstSampleEnd = std::max (fromBeat, plan.tempo.toBeats (from + 0.5));
    const auto forEachSounding = [notes, fromBeat, firstSampleEnd] (auto&& action)
    { notes->forEachSounding (fromBeat, firstSampleEnd, action); };

    if (state.sequence != notes || isAnotherSong)
    {
        // Another sequence (the song changed as it played, or the first): what it doesn't play any more ends, and what it
        // plays and didn't starts, while the notes both play sound on. Another song's may be the same sequence: a note of it
        // whose end the stretch before left to this one ends here then, as its events are found anew, from this beat.
        std::bitset<16 * 128> nowSounding;
        forEachSounding ([&nowSounding] (const NoteSequence::Note& note) { nowSounding.set (getNoteKey (note.channel, note.pitch)); });

        for (size_t key = 0; key < state.sounding.size(); ++key)
        {
            if (state.sounding[key] && ! nowSounding[key])
            {
                endSounding (key, 0);
                state.sounding.reset (key);
            }
        }

        state.sequence = notes;
        state.mustChase = true;
    }

    if (span.chase || state.mustChase)
    {
        state.nextEvent = notes->findEvent (fromBeat);

        // Where playback starts, jumps or goes round the loop, the controllers, the bend and the channel's pressure as the
        // track's clips have them there, before the notes sounding start, as Cubase's and Ableton Live's chase does (a
        // plug-in with the mod wheel on its filter, a note started in the middle of a bend). Each the last value before here
        // where the clips hold one; where they hold none before here, the bend's middle, no pressure, and the controllers
        // that MIDI's Reset All Controllers resets (RP-015: the mod wheel, breath, the foot, expression at full and the
        // pedals) to that; any other controller the clips change only later (a volume, a pan) is left as it is, having no
        // value of its own to go back to. Those that the notes before left elsewhere and the clips never change go back so
        // too, first (another song's pedal, the bend of a lane deleted since). One that changes where playback starts (on its
        // first sample) isn't chased: its own change plays there, once. Each channel's are its own, chased and reset on that
        // channel. The program too, but only where it differs from the one sent last to the instrument on that channel
        // (StripState::programsSent): a plug-in that loads samples for a program mustn't load them again at every round of a
        // loop; and before a channel's first program change, nothing, so that the instrument keeps the program it has. Not
        // where the song changed as it played (a new sequence), as its controllers are as they were, but where another song
        // took its place. A search through its changes for each one the track changes, nothing allocated.
        const auto chasesControls = span.chase || isAnotherSong;

        if (chasesControls)
        {
            putOthersToRest (notes->getControlsChanged());
            notes->forEachControlAt (fromBeat, firstSampleEnd,
                                     [&state] (const NoteSequence::ControlAt& control)
                                     {
                                         if (control.type == Type::aftertouch)
                                             return;

                                         if (control.type == Type::programChange)
                                         {
                                             if (control.held && state.programsSent[control.channel] != control.number)
                                                 state.addEvent ({ control.type, 0, control.number, 0.0f, control.channel });

                                             return;
                                         }

                                         if (const auto value =
                                                 control.held ? std::optional (control.value) : getRestValue (control.type, control.number))
                                             state.addEvent ({ control.type, 0, control.number, *value, control.channel });
                                     });
        }

        // The notes sounding here start, each from where it started, by their channels and pitches (where each started,
        // kept from the first of them on: a track with nothing sounding here fills none).
        std::array<double, 16 * 128> startedAt;
        auto anyStarted = false;

        forEachSounding (
            [&state, &startedAt, &anyStarted] (const NoteSequence::Note& note)
            {
                if (const auto key = getNoteKey (note.channel, note.pitch); ! state.sounding[key])
                {
                    if (! std::exchange (anyStarted, true))
                        startedAt.fill (-1.0);

                    state.addEvent ({ Type::noteOn, 0, note.pitch, note.velocity, note.channel });
                    state.sounding.set (key);
                    startedAt[key] = note.start;
                }
            });

        // And a note's own pressure, where it changed since that note started, on its channel.
        if (chasesControls && anyStarted)
            notes->forEachControlAt (fromBeat, firstSampleEnd,
                                     [&state, &startedAt] (const NoteSequence::ControlAt& control)
                                     {
                                         const auto key = getNoteKey (control.channel, control.number);

                                         if (control.type == Type::aftertouch && control.held && startedAt[key] >= 0.0
                                             && control.beat >= startedAt[key])
                                             state.addEvent ({ control.type, 0, control.number, control.value, control.channel });
                                     });

        state.mustChase = false;
    }

    // Each event in this stretch, at its sample.
    const auto& events = notes->getEvents();

    for (; state.nextEvent < events.size() && events[state.nextEvent].beat < toBeat; ++state.nextEvent)
    {
        const auto& event = events[state.nextEvent];
        const auto at = std::llround (plan.tempo.toSamples (event.beat)) - span.playhead;

        // Its beat is in this stretch's last half sample, and its sample, the nearest, the next stretch's first: the next
        // plays it there, so that it is on the same sample wherever a block ends. At the loop's end there is no next.
        if (at >= numSamples && ! span.endsAtLoop)
            break;

        const auto sample = (int) std::clamp<std::int64_t> (at, 0, numSamples - 1);

        // A slide's length, in beats in the sequence, as the instrument takes it: in seconds at the song's tempo.
        const auto value =
            event.type == Type::slide
                ? (float) ((plan.tempo.toSamples (event.beat + (double) event.value) - plan.tempo.toSamples (event.beat)) / span.sampleRate)
                : event.value;
        state.addEvent ({ event.type, sample, event.number, value, event.channel });

        if (event.type == Type::noteOn || event.type == Type::portamentoOn)
            state.sounding.set (getNoteKey (event.channel, event.number));
        else if (event.type == Type::noteOff)
            state.sounding.reset (getNoteKey (event.channel, event.number));
    }

    // The loop's end: what sounds ends on its last sample (a track with nothing sounding has none to look for).
    if (span.endsAtLoop && state.sounding.any())
    {
        for (size_t key = 0; key < state.sounding.size(); ++key)
            if (state.sounding[key])
                endSounding (key, numSamples - 1);

        state.sounding.reset();
    }
}
} // namespace phazite::engine
