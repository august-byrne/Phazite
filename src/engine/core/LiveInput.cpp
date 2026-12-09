// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LiveInput.h"
#include "devices/core/Clock.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::engine
{
LiveInput::LiveInput()
    : played ((size_t) maximumPlayed)
{
}

void LiveInput::play (std::int64_t track, devices::NoteEvent event, bool recordable, int source) noexcept
{
    queue.push ({ track, event, devices::Clock::getMilliseconds(), recordable, false, source });
}

void LiveInput::endHeld (std::int64_t track, int source) noexcept
{
    queue.push ({ track, {}, devices::Clock::getMilliseconds(), true, true, source });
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
    // What lets go, each once (a note's end by its track, source, channel and pitch; the sustain pedal by its source and
    // channel, as each source holds its own; any other controller, the bend and pressure by their channel and number, the
    // latest value whoever sent it; what endHeld() ends by its track and source), kept; the rest dropped.
    using Type = devices::NoteEvent::Type;
    constexpr int sustainPedal = 64;

    for (Event live; queue.pop (live);)
    {
        const auto& event = live.event;

        if (! live.endsLive && (event.type == Type::noteOn || event.type == Type::portamentoOn || event.type == Type::slide))
            continue;

        const auto bySource =
            live.endsLive || event.type == Type::noteOff || (event.type == Type::controller && event.number == sustainPedal);
        const auto same = [&live, bySource] (const Event& waiting)
        {
            return waiting.track == live.track && (! bySource || waiting.source == live.source) && waiting.endsLive == live.endsLive
                   && waiting.event.type == live.event.type && waiting.event.number == live.event.number
                   && waiting.event.channel == live.event.channel;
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

    // Its source's hold on its track; one that holds nothing any more is taken for a source that starts holding.
    Hold* hold = nullptr;

    for (int i = 0; i < numHolds && hold == nullptr; ++i)
        if (holds[(size_t) i].track == live.track && holds[(size_t) i].source == live.source)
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
            hold->source = live.source;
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

bool LiveInput::isHeld (std::int64_t track, int key) const noexcept
{
    for (int i = 0; i < numHolds; ++i)
        if (holds[(size_t) i].track == track && holds[(size_t) i].notes[(size_t) key] > 0)
            return true;

    return false;
}

bool LiveInput::holdsLive (std::int64_t track) const noexcept
{
    for (int i = 0; i < numHolds; ++i)
        if (const auto& hold = holds[(size_t) i]; hold.track == track && (hold.numNotes > 0 || hold.pedalsDown != 0))
            return true;

    return false;
}

void LiveInput::add (Event live, std::int64_t loopStart, std::int64_t loopEnd) noexcept
{
    using Type = devices::NoteEvent::Type;

    if (live.endsLive)
    {
        endHolds (live, loopStart, loopEnd);
        return;
    }

    if (! put (live))
        return;

    follow (live);
    record (live, loopStart, loopEnd);

    // An end that leaves no source holding a note another source let go of: that one's ends with it.
    if (numOwed > 0 && (live.event.type == Type::noteOff || live.event.type == Type::allNotesOff))
        payOwed (live);
}

void LiveInput::endHolds (const Event& end, std::int64_t loopStart, std::int64_t loopEnd) noexcept
{
    // endHeld(): each note the source holds live on the track ends (every source's, for everySource), on its channel, as
    // often as it was started, and each channel's pedal it holds down; as live events of their own, so that a take and
    // Capture record the notes' ends where they came. A note another source still holds there sounds on for it: its ends
    // are recorded now, and the instrument has them once no source holds it (Owed); a pedal another source holds down stays
    // down. Each is let go of as its end goes into the part: what the part has no room for is still held, so that a later
    // end reaches it.
    using Type = devices::NoteEvent::Type;
    constexpr int sustainPedal = 64;
    const auto ends = [&end] (const Hold& hold)
    { return hold.track == end.track && (end.source == everySource || hold.source == end.source); };

    for (int i = 0; i < numHolds; ++i)
    {
        auto& hold = holds[(size_t) i];

        if (! ends (hold))
            continue;

        for (int key = 0; key < (int) hold.notes.size() && hold.numNotes > 0; ++key)
        {
            auto& times = hold.notes[(size_t) key];

            if (times == 0)
                continue;

            const Event noteEnd {
                end.track,  { Type::noteOff, end.event.sample, key % 128, 0.0f, key / 128 }, end.milliseconds, end.recordable, false,
                hold.source
            };
            const auto heldElsewhere = [&]
            {
                for (int other = 0; other < numHolds; ++other)
                    if (other != i && holds[(size_t) other].track == end.track && holds[(size_t) other].notes[(size_t) key] > 0)
                        return true;

                return false;
            };

            if (end.source != everySource && heldElsewhere() && owe (end.track, key, times))
            {
                for (int n = 0; n < times; ++n)
                    record (noteEnd, loopStart, loopEnd);

                hold.numNotes -= times;
                times = 0;
                continue;
            }

            for (; times > 0 && put (noteEnd); --times, --hold.numNotes)
                record (noteEnd, loopStart, loopEnd);
        }
    }

    payOwed (end);

    // Each channel's pedal: up, unless a source this doesn't end holds it down there.
    for (int channel = 0; channel < 16; ++channel)
    {
        const auto bit = (std::uint16_t) (1u << channel);
        auto down = false, downElsewhere = false;

        for (int i = 0; i < numHolds; ++i)
            if (holds[(size_t) i].track == end.track && (holds[(size_t) i].pedalsDown & bit) != 0)
                (ends (holds[(size_t) i]) ? down : downElsewhere) = true;

        if (! down
            || (! downElsewhere
                && ! put ({ end.track,
                            { Type::controller, end.event.sample, sustainPedal, 0.0f, channel },
                            end.milliseconds,
                            false,
                            false,
                            end.source })))
            continue;

        for (int i = 0; i < numHolds; ++i)
            if (ends (holds[(size_t) i]))
                holds[(size_t) i].pedalsDown = (std::uint16_t) (holds[(size_t) i].pedalsDown & ~bit);
    }
}

bool LiveInput::owe (std::int64_t track, int key, int times) noexcept
{
    for (int i = 0; i < numOwed; ++i)
    {
        if (owed[(size_t) i].track == track && owed[(size_t) i].key == key)
        {
            owed[(size_t) i].times += times;
            return true;
        }
    }

    if (numOwed == (int) owed.size())
        return false;

    owed[(size_t) numOwed++] = { track, key, times };
    return true;
}

void LiveInput::payOwed (const Event& end) noexcept
{
    // Unrecorded: each was recorded as its source let go of it.
    using Type = devices::NoteEvent::Type;

    for (int i = 0; i < numOwed;)
    {
        auto& due = owed[(size_t) i];

        if (due.track != end.track || isHeld (due.track, due.key))
        {
            ++i;
            continue;
        }

        while (due.times > 0
               && put ({ due.track,
                         { Type::noteOff, end.event.sample, due.key % 128, 0.0f, due.key / 128 },
                         end.milliseconds,
                         false,
                         false,
                         end.source }))
            --due.times;

        if (due.times > 0) // the part is full: with the next end
            return;

        owed[(size_t) i] = owed[(size_t) --numOwed];
    }
}

bool LiveInput::put (const Event& live) noexcept
{
    if (numEvents >= (int) events.size())
        return false;

    events[(size_t) numEvents++] = live;
    return true;
}

void LiveInput::record (const Event& live, std::int64_t loopStart, std::int64_t loopEnd) noexcept
{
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
