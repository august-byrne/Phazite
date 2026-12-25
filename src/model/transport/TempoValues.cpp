// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TempoValues.h"
#include "model/base/Numbers.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace phazite
{
namespace
{
    constexpr double tiny = 1.0e-9; // in beats or bars, for rounding errors
} // namespace

bool isValid (TimeSignature timeSignature)
{
    const auto denominator = timeSignature.denominator;
    return timeSignature.numerator >= 1 && timeSignature.numerator <= 32
           && (denominator == 2 || denominator == 4 || denominator == 8 || denominator == 16);
}

//==============================================================================
Bars::Bars()
    : Bars (std::vector<TimeSignatureChange> {})
{
}

Bars::Bars (const std::vector<TimeSignatureChange>& changes)
{
    signatures.reserve (std::max<size_t> (1, changes.size()));
    runs.reserve (signatures.capacity());

    for (const auto& change : changes)
    {
        const auto barLength = change.signature.getBarLength().inBeats();

        // The first is at the song's start, whatever beat it says.
        if (runs.empty())
        {
            signatures.push_back ({ BeatPosition(), change.signature });
            runs.push_back ({ 0.0, 0, barLength });
            continue;
        }

        const auto& last = runs.back();
        const auto beat = change.beat.inBeats();

        // Two at one beat: the later one counts.
        if (beat <= last.startBeat + tiny)
        {
            signatures.back().signature = change.signature;
            runs.back().barLength = barLength;
            continue;
        }

        // One part of the way through a bar ends that bar there.
        const auto barsBefore = (int) std::ceil ((beat - last.startBeat) / last.barLength - tiny);
        runs.push_back ({ beat, last.firstBar + barsBefore, barLength });
        signatures.push_back (change);
    }

    if (runs.empty())
    {
        signatures.push_back ({});
        runs.push_back ({});
    }
}

Bars Bars::startingAt (BeatPosition origin) const
{
    if (origin <= BeatPosition())
        return *this;

    const auto first = findRunAtBeat (origin.inBeats());
    std::vector<TimeSignatureChange> from { { BeatPosition(), signatures[first].signature } };

    for (auto i = first + 1; i < signatures.size(); ++i)
        from.push_back ({ BeatPosition() + (signatures[i].beat - origin), signatures[i].signature });

    return Bars (from);
}

size_t Bars::findRunAtBeat (double beat) const
{
    const auto after =
        std::upper_bound (std::next (runs.begin()), runs.end(), beat + tiny, [] (double b, const Run& run) { return b < run.startBeat; });
    return (size_t) std::distance (runs.begin(), after) - 1;
}

size_t Bars::findRunOfBar (int bar) const
{
    const auto after =
        std::upper_bound (std::next (runs.begin()), runs.end(), bar, [] (int b, const Run& run) { return b < run.firstBar; });
    return (size_t) std::distance (runs.begin(), after) - 1;
}

size_t Bars::findTimeSignatureAt (BeatPosition beat) const
{
    return findRunAtBeat (beat.inBeats());
}

TimeSignature Bars::getTimeSignatureAt (BeatPosition beat) const
{
    return signatures[findTimeSignatureAt (beat)].signature;
}

double Bars::getBarsAt (BeatPosition beat) const
{
    const auto& run = runs[findRunAtBeat (beat.inBeats())];
    return run.firstBar + (beat.inBeats() - run.startBeat) / run.barLength;
}

int Bars::getBarAt (BeatPosition beat) const
{
    // Within maxBars: a beat no song holds (from a MIDI file) is past an int's bars, and callers count on from the bar.
    return juce::jlimit (-maxBars, maxBars, toWhole<int> (std::floor (getBarsAt (beat) + tiny)));
}

BeatPosition Bars::getBarStart (int bar) const
{
    const auto& run = runs[findRunOfBar (bar)];
    return BeatPosition::fromBeats (run.startBeat + ((double) bar - (double) run.firstBar) * run.barLength);
}

BeatPosition Bars::getPlaceAfter (BeatPosition from, double bars) const
{
    const auto bar = getBarAt (from);
    const auto intoBar = from - getBarStart (bar);
    const auto placeIn = [this, bar, intoBar] (double barsOn)
    { return getBarStart (toWhole<int> (juce::jlimit (-(double) maxBars, (double) maxBars, bar + barsOn))) + intoBar; };

    const auto whole = std::floor (bars + tiny);
    const auto place = placeIn (whole);
    const auto part = bars - whole;

    if (part <= tiny)
        return place;

    const auto partOn = place + getBarLength (place) * part, next = placeIn (whole + 1.0);
    return BeatPosition::min (partOn, next);
}

int Bars::countBars (BeatPosition from, BeatPosition to) const
{
    auto count = std::max (0, getBarAt (to) - getBarAt (from));

    while (count > 0 && getPlaceAfter (from, count) > to + BeatDuration::fromBeats (tiny))
        --count;

    return count;
}

BeatDuration Bars::getBarLength (BeatPosition beat) const
{
    return BeatDuration::fromBeats (runs[findRunAtBeat (beat.inBeats())].barLength);
}

BeatDuration Bars::getBeatLength (BeatPosition beat) const
{
    return getTimeSignatureAt (beat).getBeatLength();
}
} // namespace phazite
