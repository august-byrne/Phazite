// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TransportRequests.h"

namespace phazite::engine
{
void TransportRequests::play (bool countIn) noexcept
{
    playing = true;
    asked.store ((stopsAsked << stopsShift) | playBit | (countIn ? countInBit : 0u));
}

void TransportRequests::stop() noexcept
{
    playing = false;
    asked.store (++stopsAsked << stopsShift);
}

bool TransportRequests::isStopAsked (std::uint32_t state) const noexcept
{
    return (state & playBit) == 0 || (state >> stopsShift) != stopsTaken;
}

void TransportRequests::askJump (double beat, Jump kind) noexcept
{
    // Sequentially consistent, all four: a beat and a kind read between two equal even counts were written before the first.
    locateCount.fetch_add (1);
    requestedBeat.store (beat);
    requestedKind.store (kind);
    locateCount.fetch_add (1);
}

TransportRequests::Asked TransportRequests::take() noexcept
{
    // The last locate asked for, if it isn't taken yet: read between two equal even counts; and what the transport was
    // asked, with no locate asked meanwhile (a locate() and a play() between the two would start from where the song was),
    // so that a start anew comes with its count-in, asked for before it. A few tries, else the next part's. What it is is
    // read with its beat, so that one is never taken with another's.
    std::optional<Locate> locate;
    auto state = asked.load();

    for (int attempt = 0; attempt < 4; ++attempt)
    {
        locate.reset();
        const auto before = locateCount.load();
        const auto beat = requestedBeat.load();
        const auto kind = requestedKind.load();
        state = asked.load();

        if (before % 2 != 0 || locateCount.load() != before)
            continue;

        if (before / 2 != locatesTaken.load (std::memory_order_relaxed))
            locate = Locate { beat, before / 2, kind };

        break;
    }

    Asked taken { isStopAsked (state), (state & playBit) != 0, (state & countInBit) != 0, locate };
    stopsTaken = state >> stopsShift;
    return taken;
}

bool TransportRequests::takeStop() noexcept
{
    const auto state = asked.load();

    if (! isStopAsked (state))
        return false;

    stopsTaken = state >> stopsShift;
    return true;
}
} // namespace phazite::engine
