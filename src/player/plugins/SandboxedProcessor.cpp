// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SandboxedProcessor.h"
#include "engine/nodes/DeviceRunner.h"

#include <PhaziteText/player-plugins.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::player::plugins;

namespace
{
    // A note event as a MIDI message on its channel; 0 bytes for one that has none. All notes off is every channel's, which
    // the caller writes on each channel it is to end notes on (onChannel).
    int toMidi (const devices::NoteEvent& event, std::uint8_t* bytes, int onChannel = 0) noexcept
    {
        using Type = devices::NoteEvent::Type;
        const auto byte = [] (int value) { return (std::uint8_t) juce::jlimit (0, 127, value); };
        const auto status = [&event] (int kind) { return (std::uint8_t) (kind | (event.channel & 15)); };

        switch (event.type)
        {
            case Type::noteOn:
            case Type::portamentoOn: // a plug-in plays it as a plain note, as FL Studio's portamento notes reach plug-ins
                bytes[0] = status (0x90);
                bytes[1] = byte (event.number);
                bytes[2] = byte (std::max (1, juce::roundToInt (event.value * 127.0f)));
                return 3;
            case Type::noteOff:
                bytes[0] = status (0x80);
                bytes[1] = byte (event.number);
                bytes[2] = byte (juce::roundToInt (event.value * 127.0f));
                return 3;
            case Type::pitchBend:
            {
                const auto bend = juce::jlimit (0, 16383, juce::roundToInt ((event.value + 1.0f) * 8192.0f));
                bytes[0] = status (0xe0);
                bytes[1] = (std::uint8_t) (bend & 0x7f);
                bytes[2] = (std::uint8_t) (bend >> 7);
                return 3;
            }
            case Type::controller:
                bytes[0] = status (0xb0);
                bytes[1] = byte (event.number);
                bytes[2] = byte (juce::roundToInt (event.value * 127.0f));
                return 3;
            case Type::allNotesOff: // which the helper ends the notes it gave the plug-in on that channel for (host/core/Instance.h)
                bytes[0] = (std::uint8_t) (0xb0 | (onChannel & 15));
                bytes[1] = 123;
                bytes[2] = 0;
                return 3;
            case Type::aftertouch: // polyphonic: the note's
                bytes[0] = status (0xa0);
                bytes[1] = byte (event.number);
                bytes[2] = byte (juce::roundToInt (event.value * 127.0f));
                return 3;
            case Type::channelPressure:
                bytes[0] = status (0xd0);
                bytes[1] = byte (juce::roundToInt (event.value * 127.0f));
                return 2;
            case Type::programChange:
                bytes[0] = status (0xc0);
                bytes[1] = byte (event.number);
                return 2;
            case Type::slide: // MIDI has no slide of one note to another
                return 0;
        }

        return 0;
    }

    constexpr size_t maximumWaiting = 1024; // the events kept for the next block at most

    // Whether every sample is a number: none an infinity or a NaN, whose exponents' bits are all set.
    bool areNumbers (const float* samples, int numSamples) noexcept
    {
        constexpr std::uint32_t exponent = 0x7f800000u;
        auto others = false;

        for (int i = 0; i < numSamples; ++i)
        {
            std::uint32_t bits;
            std::memcpy (&bits, samples + i, sizeof (bits));
            others |= (bits & exponent) == exponent;
        }

        return ! others;
    }

    bool isNoteOn (const devices::NoteEvent& event) noexcept
    {
        return event.type == devices::NoteEvent::Type::noteOn || event.type == devices::NoteEvent::Type::portamentoOn;
    }
} // namespace

SandboxedProcessor::SandboxedProcessor (std::shared_ptr<HostedPlugin> sandboxed, bool rendering)
    : kept (std::move (sandboxed)),
      instance (*kept),
      forRender (rendering),
      typeID ("plugin"),
      name (instance.getDescription().name.toStdString())
{
    // An instrument as its description says, which the song files it by: not by its buses, as an instrument may take sound
    // in too (a vocoder's, or a sidechain as its main input).
    info.typeID = typeID;
    info.name = name;
    info.kind = instance.getDescription().isInstrument ? devices::DeviceKind::instrument : devices::DeviceKind::effect;
    info.family = devices::DeviceFamily::instrument; // of none of the kinds of Phazite's own: its editor is its own
    info.traits = { .takesWholeBlocks = true, .startsEarly = info.kind == devices::DeviceKind::instrument, .playsChannelsApart = true };

    // The plug-in's parameters, by their own IDs in their places, then an effect's mix with what came in, which the engine
    // applies (an instrument has none). The names and IDs are made first: the descriptions point into them.
    const auto& own = instance.getRemote().getInfo().parameters;

    for (size_t i = 0; i < own.size(); ++i)
    {
        ids.push_back (own[i].id.toStdString());
        names.push_back (own[i].name.toStdString());
    }

    for (size_t i = 0; i < own.size(); ++i)
        parameters.push_back ({ .id = ids[i], .name = names[i], .defaultValue = juce::jlimit (0.0f, 1.0f, own[i].defaultValue) });

    if (info.kind == devices::DeviceKind::effect)
        parameters.push_back ({ .id = devices::mixParameterID, .name = words::parameters::mix, .defaultValue = 1.0f });

    info.parameters = parameters;
    waiting.allocate (maximumWaiting);
    waitingBefore.allocate (maximumWaiting);
    handedEvents.allocate (maximumWaiting);
    // As many changes as a channel takes (PluginHost::open() makes each for so many): not read from the channel, which a
    // render's thread may be making anew meanwhile.
    handedChanges.allocate ((size_t) engine::DeviceRunner::maximumChanges);

    // One that loaded while the engine played silence in its place (LoadingPlugin) fades in as it first plays.
    startsSilent = instance.takeJoinLate();
}

SandboxedProcessor::~SandboxedProcessor()
{
    // A render's lets go of the plug-in, which plays live again once no render holds it.
    if (holdsRender)
        instance.letGoOfRender();
}

int SandboxedProcessor::findParameter (const juce::String& ownID) const
{
    return instance.findParameter (ownID);
}

void SandboxedProcessor::prepare (double sampleRate, int maximumBlockSize)
{
    rate = sampleRate;
    maximumBlock = std::max (1, maximumBlockSize);
    if (forRender)
        instance.prepareToRender (sampleRate, maximumBlockSize, ! std::exchange (holdsRender, true));
    else
        instance.prepareToPlay (sampleRate, maximumBlockSize);

    fadeStep = 1.0f / (float) std::max (1, juce::roundToInt (fadeSeconds * sampleRate));
    // Nothing to fade out of one that plays nothing from the start, nor of one that comes in after silence.
    heard = instance.hasCrashed() || std::exchange (startsSilent, false) ? 0.0f : 1.0f;

    // An effect's input, for as long as it delays its sound and a block more, to fade out from.
    if (info.kind == devices::DeviceKind::effect)
    {
        latency = std::max (0, getLatencySamples());
        history.setSize (2, latency + std::max (maximumBlock, 512) + 1);
        history.clear();
        historyAt = 0;
    }
}

void SandboxedProcessor::reset()
{
    // What waited for a block was of the sound before, which the plug-in, reset, plays no more of; nor fades out from.
    resetWanted = true;
    waiting.clear();
    history.clear();
    lateAnswerOn = nullptr; // nor what went with a block still to be answered
}

void SandboxedProcessor::start (const devices::ProcessContext& context)
{
    started = true;
    handed = handOver (context);
    handedAt = juce::Time::getHighResolutionTicks();
}

devices::Played SandboxedProcessor::process (const devices::ProcessContext& context)
{
    // Handed over as the block started (start()): only its answer to wait for, for what is left of its deadline.
    if (std::exchange (started, false))
    {
        if (handed)
            collect (context, handedAt);

        return devices::neverRests;
    }

    remember (context);

    if (handOver (context))
        collect (context, juce::Time::getHighResolutionTicks());

    return devices::neverRests;
}

void SandboxedProcessor::remember (const devices::ProcessContext& context) noexcept
{
    const auto size = history.getNumSamples();

    if (size == 0 || context.numChannels <= 0)
        return;

    const auto numSamples = std::min (context.numSamples, size);

    for (int channel = 0; channel < 2; ++channel)
    {
        const auto* input = context.channels[std::min (channel, context.numChannels - 1)];
        auto* remembered = history.getWritePointer (channel);

        for (int i = 0; i < numSamples; ++i)
            remembered[(historyAt + i) % size] = input[i];
    }

    historyAt = (historyAt + numSamples) % size;
}

void SandboxedProcessor::silence (const devices::ProcessContext& context) noexcept
{
    // An instrument plays nothing. An effect's input, as late as the plug-in would have played it (where its delay of it
    // would leave it), faded out from as much of the plug-in's sound as was heard, then nothing: never what came in, dry.
    const auto size = history.getNumSamples();
    const auto numSamples = std::min (context.numSamples, size);
    auto level = heard;

    for (int channel = 0; channel < context.numChannels; ++channel)
    {
        auto* samples = context.channels[channel];
        level = heard;

        if (info.kind == devices::DeviceKind::effect && size > 0 && level > 0.0f)
        {
            const auto* remembered = history.getReadPointer (std::min (channel, 1));
            const auto delayed = std::min (latency, size - numSamples);
            const auto first = historyAt - numSamples - delayed + 2 * size; // remember() has had this block

            for (int i = 0; i < numSamples; ++i)
            {
                level = std::max (0.0f, level - fadeStep);
                samples[i] = remembered[(first + i) % size] * level;
            }

            juce::FloatVectorOperations::clear (samples + numSamples, context.numSamples - numSamples);
        }
        else
        {
            level = 0.0f;
            juce::FloatVectorOperations::clear (samples, context.numSamples);
        }
    }

    heard = context.numChannels > 0 ? level : 0.0f;
}

void SandboxedProcessor::fadeIn (const devices::ProcessContext& context) noexcept
{
    if (heard >= 1.0f)
        return;

    auto level = heard;

    for (int channel = 0; channel < context.numChannels; ++channel)
    {
        auto* samples = context.channels[channel];
        level = heard;

        for (int i = 0; i < context.numSamples && level < 1.0f; ++i)
        {
            level = std::min (1.0f, level + fadeStep);
            samples[i] *= level;
        }
    }

    if (context.numChannels > 0)
        heard = level;
}

void SandboxedProcessor::skip (const devices::ProcessContext& context) noexcept
{
    keep (context.events);

    for (const auto& change : context.changes)
        instance.keepChange (change.parameter, change.value);

    silence (context);
}

void SandboxedProcessor::takeLateAnswer (sandbox::BlockChannel& channel) noexcept
{
    // The answer to a block that came after its deadline, once it has come: one the helper didn't play hands on what went
    // with it, as one answered so in time does (collect()). One whose answer can't be read any more (a render handed its
    // own blocks through the channel meanwhile, which answer over it, or the channel was made anew) is taken as unplayed
    // too: a note-on given twice is better than a note-off lost. Nothing of a helper gone.
    if (lateAnswerOn == nullptr)
        return;

    const auto readable = lateAnswerOn == &channel && instance.countHandOvers() == lateHandOver;

    if (readable && channel.isBusy() && ! instance.hasCrashed())
        return;

    if (! instance.hasCrashed() && (! readable || channel.getInfo().played == 0))
        keepHanded();

    lateAnswerOn = nullptr;
}

void SandboxedProcessor::keepHanded() noexcept
{
    // Before what waits now (what there was no room for in the block, and what came since): the block's own events, in
    // their order, as a skipped block's are kept; then, if there was no room to keep them all, all notes off, which ends
    // the notes among those kept whose ends weren't.
    ++unplayed;
    std::swap (waitingBefore, waiting);
    waiting.clear();
    keep (handedEvents);

    if (! handedAllEvents)
        keep (std::array { devices::NoteEvent { devices::NoteEvent::Type::allNotesOff, 0, 0, 0.0f } });

    keep (waitingBefore);
    waitingBefore.clear();

    // Its changes, the last of each parameter's for the next block, at its start; and its reset, which it didn't make.
    for (const auto& change : handedChanges)
        instance.keepChange (change.index, change.value);

    resetWanted = resetWanted || handedReset;
}

void SandboxedProcessor::keep (std::span<const devices::NoteEvent> events) noexcept
{
    using Type = devices::NoteEvent::Type;

    for (auto event : events)
    {
        if (event.type == Type::slide) // nothing to a plug-in
            continue;

        event.sample = 0;

        if (event.type == Type::noteOff)
        {
            // A note that began among them: neither its start nor its end is played.
            const auto last = std::find_if (std::make_reverse_iterator (waiting.end()), std::make_reverse_iterator (waiting.begin()),
                                            [&event] (const devices::NoteEvent& other)
                                            {
                                                return (isNoteOn (other) || other.type == Type::noteOff) && other.number == event.number
                                                       && other.channel == event.channel;
                                            });

            if (last != std::make_reverse_iterator (waiting.begin()) && isNoteOn (*last))
            {
                const auto* const found = std::next (last).base();
                waiting.erase (found, found + 1);
                continue;
            }
        }
        else if (event.type == Type::allNotesOff)
        {
            // Every note among them ends with it.
            waiting.eraseIf ([] (const devices::NoteEvent& other)
                             { return isNoteOn (other) || other.type == Type::noteOff || other.type == Type::allNotesOff; });
        }

        // No room for more: every note ends, rather than one that sounds on for the end it lost.
        if (waiting.full())
        {
            waiting.clear();
            event = { Type::allNotesOff, 0, 0, 0.0f };
        }

        waiting.push_back (event);
    }
}

bool SandboxedProcessor::waitInRender() noexcept
{
    // For as long as the plug-in takes, a little at a time (known bug 42): until its helper has gone, or the render is
    // cancelled; the render's window names it once it has waited as long as a hang takes live.
    renderWaitSince.store (sandbox::getNanoseconds(), std::memory_order_release);
    const auto answer = instance.waitForAnswer (renderCancelled);
    renderWaitSince.store (0, std::memory_order_release);

    switch (answer)
    {
        case HostedPlugin::Answer::played:
            return true;
        case HostedPlugin::Answer::cancelled:
            return false;
        case HostedPlugin::Answer::gone:
            break;
    }

    failedInRender.store (true, std::memory_order_release);
    return false;
}

void SandboxedProcessor::collect (const devices::ProcessContext& context, std::int64_t since) noexcept
{
    auto& channel = instance.getRemote().getChannel();
    auto played = false;

    if (context.isRendering)
    {
        played = waitInRender();
    }
    else
    {
        // As long as a block's own length in real time from when it was handed over (a millisecond at least).
        const auto waited =
            (std::int64_t) (juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - since) * 1.0e9);
        const auto deadline =
            std::max<std::int64_t> (0, HostedPlugin::getDeadlineNanoseconds (context.numSamples, maximumBlock, rate) - waited);
        played = channel.waitForAnswer (0, deadline) == sandbox::BlockChannel::Played::done;
        lateAnswerOn = played ? nullptr : &channel;
    }

    // What it played, as it was handed over: by the channels and samples Phazite handed it, never by what the helper's side
    // of the memory says now, which a helper gone wrong could have left anything in (a block that says otherwise is as one
    // it didn't play); unless some of it isn't a number, which every device after it would keep, which is as one it didn't
    // play too. One the helper answered without playing it (its plug-in being set on its message thread) is silent as a
    // late one is, and what went with it goes with the next.
    if (played)
    {
        const auto& block = channel.getInfo();

        if (block.played == 0)
            keepHanded();

        played = block.played != 0 && block.numChannels == handedChannels && block.numSamples == context.numSamples;

        for (int i = 0; i < handedChannels && played; ++i)
            played = areNumbers (channel.getChannel (i), context.numSamples);

        for (int i = 0; i < handedChannels && played; ++i)
            juce::FloatVectorOperations::copy (context.channels[i], channel.getChannel (i), context.numSamples);
    }

    instance.let();

    if (played)
        fadeIn (context);
    else
        silence (context);
}

bool SandboxedProcessor::handOver (const devices::ProcessContext& context) noexcept
{
    // Once its render is cancelled, no block that is left, nor anything of one kept for the plug-in's next: each would wait a
    // little for a block that the plug-in keeps (waitInRender()), and Phazite's window for the render to go.
    if (forRender && renderCancelled.load (std::memory_order_acquire))
    {
        silence (context);
        return false;
    }

    // A live block while a render has the plug-in (its channel is for the render's rate): skipped, as while it prepares. So is
    // one in real time once the render has given it back, until it is told that it plays live.
    if (! forRender && (instance.isRendered() || (instance.isLiveWanted() && ! context.isRendering)))
    {
        skip (context);
        return false;
    }

    // The channel: a render waits for it, the audio thread never does (it skips the block while a render has it).
    if (context.isRendering)
    {
        instance.hold();

        // A block of live playback the helper is still on (late) is waited for, as a render's own would be; then the
        // channel prepared for the rate the render plays at, where it waited for that block to be.
        if (instance.getRemote().getChannel().isBusy() && ! instance.hasCrashed() && ! waitInRender())
        {
            instance.let();
            skip (context);
            return false;
        }

        takeLateAnswer (instance.getRemote().getChannel()); // before the channel is prepared again

        // Waited for as a block is (known bug 166), so that the render names it; prepared, or the render fails (its helper
        // gone, or ended as it never came), or it is cancelled: never a block played as silence without a word.
        renderWaitSince.store (sandbox::getNanoseconds(), std::memory_order_release);
        const auto prepared = instance.finishPreparing (&renderCancelled);
        renderWaitSince.store (0, std::memory_order_release);

        if (! prepared && ! instance.getRemote().getChannel().isBusy())
        {
            if (! renderCancelled.load (std::memory_order_acquire))
                failedInRender.store (true, std::memory_order_release);

            instance.let();
            skip (context);
            return false;
        }
    }
    else if (! instance.tryHold())
    {
        skip (context);
        return false;
    }

    auto& channel = instance.getRemote().getChannel();
    const auto& limits = channel.getLimits();
    takeLateAnswer (channel);

    // Still on a block it was late with: one kept too long is a hang, which its helper is ended for (told without waiting).
    if (! instance.hasCrashed() && channel.isBusy())
    {
        const auto now = juce::Time::getHighResolutionTicks();

        if (busySince == 0)
            busySince = now;
        else if (juce::Time::highResolutionTicksToSeconds (now - busySince) * 1000.0
                 > instance.getRemote().getHelper().getAudioHangMilliseconds())
            instance.getRemote().getHelper().reportHung();
    }
    else
    {
        busySince = 0;
    }

    // Its helper gone: it plays nothing more, so nothing waits for it; a render it is in says so.
    if (instance.hasCrashed())
    {
        if (context.isRendering)
            failedInRender.store (true, std::memory_order_release);

        instance.let();
        waiting.clear();
        silence (context);
        return false;
    }

    // Still on a block, too long a block for its channel, or its channel waiting for the helper to give a block back before
    // it is prepared for another rate.
    if (channel.isBusy() || context.numSamples > limits.maxSamples || instance.isPreparing())
    {
        instance.let();
        skip (context);
        return false;
    }

    auto& block = channel.getInfo();
    handedChannels = std::min (context.numChannels, limits.maxChannels);
    block.numSamples = context.numSamples;
    block.numChannels = handedChannels;
    block.numSidechainChannels = 0;

    for (int i = 0; i < handedChannels; ++i)
        juce::FloatVectorOperations::copy (channel.getChannel (i), context.channels[i], context.numSamples);

    if (context.sidechain != nullptr && instance.getRemote().getInfo().hasSidechain)
    {
        block.numSidechainChannels = std::min (context.numSidechainChannels, limits.maxSidechainChannels);

        for (int i = 0; i < block.numSidechainChannels; ++i)
            juce::FloatVectorOperations::copy (channel.getSidechain (i), context.sidechain[i], context.numSamples);
    }

    // The events that waited for a block, at its start, then its own; those there is no room for wait for the next.
    block.numEvents = 0;
    std::uint32_t programs = 0;

    const auto send = [this, &block, &channel, &limits, &programs] (const devices::NoteEvent& event, int sample) noexcept
    {
        // All notes off on the first channel and on each the plug-in was ever given a note on: a CC 123 on each, at which the
        // helper ends the notes it gave it there (a clip's own CC 123 on a channel ends that channel's alone). Nothing
        // allocated: a bit for each channel.
        if (event.type == devices::NoteEvent::Type::allNotesOff)
        {
            const auto channels = (std::uint16_t) (channelsWithNotes | 1u);

            if (block.numEvents + juce::countNumberOfBits ((juce::uint32) channels) > limits.maxEvents)
                return false;

            for (int on = 0; on < 16; ++on)
            {
                if ((channels & (1u << on)) == 0)
                    continue;

                auto& midi = channel.getEvents()[block.numEvents++];
                midi.sample = sample;
                midi.size = (std::uint8_t) toMidi (event, midi.bytes, on);
            }

            return true;
        }

        if (block.numEvents >= limits.maxEvents)
            return false;

        auto& midi = channel.getEvents()[block.numEvents];
        midi.sample = sample;
        midi.size = (std::uint8_t) toMidi (event, midi.bytes);

        if (midi.size > 0)
            ++block.numEvents;

        if (isNoteOn (event))
            channelsWithNotes = (std::uint16_t) (channelsWithNotes | (1u << (event.channel & 15)));

        if (event.type == devices::NoteEvent::Type::programChange)
            ++programs;

        return true;
    };

    size_t sentWaiting = 0, sentNow = 0;

    while (sentWaiting < waiting.size() && send (waiting[sentWaiting], 0))
        ++sentWaiting;

    if (sentWaiting == waiting.size())
        while (sentNow < context.events.size() && send (context.events[sentNow], context.events[sentNow].sample))
            ++sentNow;

    // Values set while a block played (none, unless a render set them), then what the engine moves, at their samples; kept
    // as they went, for a block the helper doesn't play.
    block.numChanges = 0;
    instance.takeChanges (block, channel.getChanges(), limits.maxChanges);

    for (const auto& change : context.changes)
    {
        if (block.numChanges >= limits.maxChanges)
            break;

        if (change.parameter < (int) ids.size())
            channel.getChanges()[block.numChanges++] = { change.parameter, change.sample, change.value };
    }

    handedChanges.clear();

    for (int i = 0; i < block.numChanges; ++i)
        handedChanges.push_back (channel.getChanges()[i]); // as many as there is room for

    // Where the song is, as a plug-in's playhead has it: in quarter notes (its ppqPosition) and in samples, the time
    // signature there, and the bar it is in: where it starts and which it is.
    block.tempo = context.tempo;
    block.beat = context.beat;
    block.sample = context.songSample;
    block.timeSignatureNumerator = context.timeSignatureNumerator;
    block.timeSignatureDenominator = context.timeSignatureDenominator;
    block.barStart = context.barStart;
    block.barCount = (std::int64_t) std::floor (context.bars);
    block.barLength = context.barLength;
    block.isPlaying = context.isPlaying ? 1 : 0;
    block.isRendering = context.isRendering ? 1 : 0;
    block.reset = resetWanted ? 1 : 0;

    if (programs > 0)
        instance.noteProgramsSent (programs);

    if (channel.handOver())
    {
        // What went with it, kept until it is answered (keepHanded()), and which of the channel's hand-overs it was.
        instance.noteHandOver();
        lateHandOver = instance.countHandOvers();
        handedReset = std::exchange (resetWanted, false);
        handedEvents.clear();

        for (size_t i = 0; i < sentWaiting + sentNow; ++i)
            handedEvents.push_back (i < sentWaiting ? waiting[i] : context.events[i - sentWaiting]); // as many as there is room for

        handedAllEvents = handedEvents.size() == sentWaiting + sentNow;
        waiting.erase (waiting.begin(), waiting.begin() + sentWaiting);
        keep (context.events.subspan (sentNow));
        return true;
    }

    instance.let();
    skip (context);
    return false;
}

int SandboxedProcessor::getLatencySamples() const
{
    return instance.getRemote().getLatencySamples();
}

double SandboxedProcessor::getTailSeconds() const
{
    return instance.getRemote().getInfo().tailSeconds;
}

//==============================================================================
LoadingPlugin::LoadingPlugin (bool isInstrument)
{
    info.typeID = "pluginLoading";
    info.name = words::loadingDevice;
    info.kind = isInstrument ? devices::DeviceKind::instrument : devices::DeviceKind::effect;
    info.family = devices::DeviceFamily::instrument;
}

devices::Played LoadingPlugin::process (const devices::ProcessContext& context)
{
    for (int channel = 0; channel < context.numChannels; ++channel)
        juce::FloatVectorOperations::clear (context.channels[channel], context.numSamples);

    return devices::neverRests;
}
} // namespace phazite
