// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LiveInput.h"
#include "devices/core/Clock.h"

#include <algorithm>
#include <cmath>

namespace phazite::engine
{
LiveInput::LiveInput()
    : played ((size_t) maximumPlayed)
{
}

void LiveInput::play (std::int64_t track, devices::NoteEvent event, bool recordable) noexcept
{
    queue.push ({ track, event, devices::Clock::getMilliseconds(), recordable });
}

void LiveInput::endHeld (std::int64_t track) noexcept
{
    queue.push ({ track, {}, devices::Clock::getMilliseconds(), true, true });
}

int LiveInput::takePlayed (std::span<PlayedEvent> into) noexcept
{
    const auto scope = playedFifo.read (std::min ((int) into.size(), playedFifo.getNumReady()));
    auto taken = 0;
    scope.forEach ([this, &into, &taken] (int index) { into[(size_t) taken++] = played[(size_t) index]; });
    return taken;
}

void LiveInput::dropWithoutPlan() noexcept
{
    // What lets go, each once (a note's end by its track, channel and pitch, a controller by its channel and number, what
    // endHeld() ends by its track), kept; the rest dropped.
    using Type = devices::NoteEvent::Type;

    for (Event live; queue.pop (live);)
    {
        const auto& event = live.event;

        if (! live.endsLive && (event.type == Type::noteOn || event.type == Type::portamentoOn || event.type == Type::slide))
            continue;

        const auto same = [&live] (const Event& waiting)
        {
            return waiting.track == live.track && waiting.endsLive == live.endsLive && waiting.event.type == live.event.type
                   && waiting.event.number == live.event.number && waiting.event.channel == live.event.channel;
        };

        if (const auto end = std::find_if (endsWaiting.begin(), endsWaiting.begin() + numEndsWaiting, same);
            end != endsWaiting.begin() + numEndsWaiting)
            *end = live; // the latest value
        else if (numEndsWaiting < (int) endsWaiting.size())
            endsWaiting[(size_t) numEndsWaiting++] = live;
    }

    lastBlockMilliseconds = 0.0; // the next part's live notes are timed from its own start
}

void LiveInput::follow (const Event& live) noexcept
{
    using Type = devices::NoteEvent::Type;
    constexpr int sustainPedal = 64;
    const auto& event = live.event;
    const auto starts = event.type == Type::noteOn || event.type == Type::portamentoOn
                        || (event.type == Type::controller && event.number == sustainPedal && event.value >= 0.5f);

    // Its track's hold; one that holds nothing any more is taken for a track that starts holding.
    Hold* hold = nullptr;

    for (int i = 0; i < numHolds && hold == nullptr; ++i)
        if (holds[(size_t) i].track == live.track)
            hold = &holds[(size_t) i];

    if (hold == nullptr && starts)
    {
        for (int i = 0; i < numHolds && hold == nullptr; ++i)
            if (holds[(size_t) i].numNotes == 0 && holds[(size_t) i].pedalsDown == 0)
                hold = &holds[(size_t) i];

        if (hold == nullptr && numHolds < (int) holds.size())
            hold = &holds[(size_t) numHolds++];

        if (hold != nullptr)
        {
            hold->track = live.track;
            hold->notes.fill (0);
            hold->numNotes = 0;
            hold->pedalsDown = 0;
        }
    }

    if (hold == nullptr)
        return;

    auto& times = hold->notes[(size_t) (event.channel & 15) * 128 + (size_t) std::clamp (event.number, 0, 127)];

    if ((event.type == Type::noteOn || event.type == Type::portamentoOn) && times < 255)
    {
        ++times;
        ++hold->numNotes;
    }
    else if (event.type == Type::noteOff && times > 0)
    {
        --times;
        --hold->numNotes;
    }
    else if (event.type == Type::allNotesOff)
    {
        hold->notes.fill (0);
        hold->numNotes = 0;
    }
    else if (event.type == Type::controller && event.number == sustainPedal)
    {
        const auto bit = (std::uint16_t) (1u << (event.channel & 15));
        hold->pedalsDown = (std::uint16_t) (event.value >= 0.5f ? (hold->pedalsDown | bit) : (hold->pedalsDown & ~bit));
    }
}

void LiveInput::add (Event live, std::int64_t loopStart, std::int64_t loopEnd) noexcept
{
    // endHeld(): each note its track holds live ends, on its channel, as often as it was started, and each channel's pedal it
    // holds down; as live events of their own, so that a take and Capture record the notes' ends where they came.
    if (live.endsLive)
    {
        using Type = devices::NoteEvent::Type;
        constexpr int sustainPedal = 64;
        const auto held =
            std::find_if (holds.begin(), holds.begin() + numHolds, [&live] (const Hold& hold) { return hold.track == live.track; });

        if (held == holds.begin() + numHolds)
            return;

        const auto hold = *held; // a copy: the ends below change it

        for (int key = 0; key < (int) hold.notes.size(); ++key)
            for (int times = 0; times < hold.notes[(size_t) key]; ++times)
                add ({ live.track, { Type::noteOff, live.event.sample, key % 128, 0.0f, key / 128 }, live.milliseconds, live.recordable },
                     loopStart, loopEnd);

        for (int channel = 0; channel < 16; ++channel)
            if ((hold.pedalsDown & (1u << channel)) != 0)
                add ({ live.track, { Type::controller, live.event.sample, sustainPedal, 0.0f, channel }, live.milliseconds, false },
                     loopStart, loopEnd);

        return;
    }

    if (numEvents >= (int) events.size())
        return;

    follow (live);
    events[(size_t) numEvents++] = live;

    if (! live.recordable)
        return;

    // Where the song was as it came in, in the last part: round the loop, as it plays.
    PlayedEvent event { live.track, live.event, lastPart.clock + live.event.sample, -1 };

    if (lastPart.playing)
    {
        event.songSample = lastPart.sample + live.event.sample;

        if (loopEnd > loopStart && lastPart.sample < loopEnd && event.songSample >= loopEnd)
            event.songSample = loopStart + (event.songSample - loopEnd);
    }

    if (const auto scope = playedFifo.write (1); scope.blockSize1 > 0)
        played[(size_t) scope.startIndex1] = event;
}

void LiveInput::take (const Plan& plan, int numSamples, Place place) noexcept
{
    // Each in the block as far as it came after the last block started: a block's delay, the same for every note.
    const auto now = devices::Clock::getMilliseconds();
    const auto since = lastBlockMilliseconds > 0.0 ? lastBlockMilliseconds : now;
    lastBlockMilliseconds = now;
    numEvents = 0;
    std::int64_t loopStart = 0, loopEnd = 0;

    if (plan.loop.has_value())
    {
        loopStart = std::llround (plan.tempo.toSamples (plan.loop->start));
        loopEnd = std::llround (plan.tempo.toSamples (plan.loop->end));
    }

    // What the part a hold started in took after where it started, first, at its start (where the hold landed); followed
    // and recorded as it was taken (keepForLanding()).
    for (int i = 0; i < numLanding && numEvents < (int) events.size(); ++i)
    {
        events[(size_t) numEvents] = landing[(size_t) i];
        events[(size_t) numEvents++].event.sample = 0;
    }

    numLanding = 0;

    // What let go while there was no plan, then, unrecorded (what started it wasn't).
    for (int i = 0; i < numEndsWaiting; ++i)
    {
        auto end = endsWaiting[(size_t) i];
        end.event.sample = 0;
        end.recordable = false;
        add (end, loopStart, loopEnd);
    }

    numEndsWaiting = 0;

    for (Event live; numEvents < (int) events.size() && queue.pop (live);)
    {
        live.event.sample = std::clamp ((int) std::lround ((live.milliseconds - since) * rate / 1000.0), 0, numSamples - 1);
        add (live, loopStart, loopEnd);
    }

    lastPart = place;
}

void LiveInput::waitForLanding (Place place) noexcept
{
    numEvents = 0;
    lastBlockMilliseconds = devices::Clock::getMilliseconds();
    lastPart = place;
}

void LiveInput::keepForLanding (int from) noexcept
{
    // Never full: it holds what one part took at most, and is emptied as the next part takes its own.
    for (int i = 0; i < numEvents; ++i)
        if (events[(size_t) i].event.sample >= from && numLanding < (int) landing.size())
            landing[(size_t) numLanding++] = events[(size_t) i];

    numEvents = 0;
}

void LiveInput::land (const Plan& plan, int offset, int numSamples, std::int64_t partClock, std::int64_t sample) noexcept
{
    // Those of the rest of the part, from where it lands, as a part of their own would take them; at their places in it.
    take (plan, numSamples - offset, { partClock + offset, sample, true });

    for (int i = 0; i < numEvents; ++i)
        events[(size_t) i].event.sample += offset;

    lastPart = { partClock, sample - offset, true };
}
} // namespace phazite::engine
