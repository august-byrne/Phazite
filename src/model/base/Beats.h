// SPDX-License-Identifier: AGPL-3.0-or-later
// Places and lengths in the song in beats from its start, as the model's public functions and the UI pass them: a beat is
// a quarter note whatever the time signature, as MIDI, DAWproject and every major DAW count them, and a tempo counts them a
// minute. A time signature only sets how long its bars are and which note its own beats count (TempoValues.h:
// TimeSignature). They are numbers with names, which the tempo map turns into seconds (model/transport/internal/Tempo.h).
// Nothing here compares two doubles with ==, which GCC's -Wfloat-equal would refuse: equal means neither is less.
#pragma once

#include <algorithm>
#include <utility>
#include <vector>

namespace phazite
{
// A length in beats; negative for one that goes back.
class BeatDuration
{
public:
    constexpr BeatDuration() noexcept = default;
    static constexpr BeatDuration fromBeats (double beats) noexcept { return BeatDuration (beats); }
    constexpr double inBeats() const noexcept { return value; }

    constexpr BeatDuration operator-() const noexcept { return BeatDuration (-value); }
    constexpr BeatDuration operator+ (BeatDuration other) const noexcept { return BeatDuration (value + other.value); }
    constexpr BeatDuration operator- (BeatDuration other) const noexcept { return BeatDuration (value - other.value); }
    constexpr BeatDuration operator* (double factor) const noexcept { return BeatDuration (value * factor); }
    constexpr BeatDuration operator/ (double divisor) const noexcept { return BeatDuration (value / divisor); }
    constexpr double operator/ (BeatDuration other) const noexcept { return value / other.value; }
    constexpr BeatDuration& operator+= (BeatDuration other) noexcept { return *this = *this + other; }
    constexpr BeatDuration& operator-= (BeatDuration other) noexcept { return *this = *this - other; }

    constexpr bool operator< (BeatDuration other) const noexcept { return value < other.value; }
    constexpr bool operator> (BeatDuration other) const noexcept { return other < *this; }
    constexpr bool operator<= (BeatDuration other) const noexcept { return ! (other < *this); }
    constexpr bool operator>= (BeatDuration other) const noexcept { return ! (*this < other); }
    constexpr bool operator== (BeatDuration other) const noexcept { return *this <= other && other <= *this; }
    constexpr bool operator!= (BeatDuration other) const noexcept { return ! (*this == other); }

    // The lesser and the greater of two, taken as the numbers they are; never through std::min and std::max (below).
    static constexpr BeatDuration min (BeatDuration a, BeatDuration b) noexcept
    {
        return BeatDuration (b.value < a.value ? b.value : a.value);
    }
    static constexpr BeatDuration max (BeatDuration a, BeatDuration b) noexcept
    {
        return BeatDuration (a.value < b.value ? b.value : a.value);
    }

private:
    explicit constexpr BeatDuration (double beats) noexcept
        : value (beats)
    {
    }

    double value = 0.0;
};

// A place in the song, in beats from its start.
class BeatPosition
{
public:
    constexpr BeatPosition() noexcept = default;
    static constexpr BeatPosition fromBeats (double beats) noexcept { return BeatPosition (beats); }
    constexpr double inBeats() const noexcept { return value; }

    constexpr BeatPosition operator+ (BeatDuration d) const noexcept { return BeatPosition (value + d.inBeats()); }
    constexpr BeatPosition operator- (BeatDuration d) const noexcept { return BeatPosition (value - d.inBeats()); }
    constexpr BeatDuration operator- (BeatPosition other) const noexcept { return BeatDuration::fromBeats (value - other.value); }
    constexpr BeatPosition& operator+= (BeatDuration d) noexcept { return *this = *this + d; }
    constexpr BeatPosition& operator-= (BeatDuration d) noexcept { return *this = *this - d; }

    constexpr bool operator< (BeatPosition other) const noexcept { return value < other.value; }
    constexpr bool operator> (BeatPosition other) const noexcept { return other < *this; }
    constexpr bool operator<= (BeatPosition other) const noexcept { return ! (other < *this); }
    constexpr bool operator>= (BeatPosition other) const noexcept { return ! (*this < other); }
    constexpr bool operator== (BeatPosition other) const noexcept { return *this <= other && other <= *this; }
    constexpr bool operator!= (BeatPosition other) const noexcept { return ! (*this == other); }

    // The earlier and the later of two, as BeatDuration's.
    static constexpr BeatPosition min (BeatPosition a, BeatPosition b) noexcept
    {
        return BeatPosition (b.value < a.value ? b.value : a.value);
    }
    static constexpr BeatPosition max (BeatPosition a, BeatPosition b) noexcept
    {
        return BeatPosition (a.value < b.value ? b.value : a.value);
    }

private:
    explicit constexpr BeatPosition (double beats) noexcept
        : value (beats)
    {
    }

    double value = 0.0;
};

// From a start to an end, which is never before it.
class BeatRange
{
public:
    constexpr BeatRange() noexcept = default;
    constexpr BeatRange (BeatPosition s, BeatPosition e) noexcept
        : start (s),
          end (BeatPosition::max (s, e))
    {
    }
    constexpr BeatRange (BeatPosition s, BeatDuration length) noexcept
        : BeatRange (s, s + length)
    {
    }

    static constexpr BeatRange between (BeatPosition a, BeatPosition b) noexcept
    {
        return { BeatPosition::min (a, b), BeatPosition::max (a, b) };
    }

    constexpr BeatPosition getStart() const noexcept { return start; }
    constexpr BeatPosition getEnd() const noexcept { return end; }
    constexpr BeatDuration getLength() const noexcept { return end - start; }
    constexpr BeatPosition getCentre() const noexcept { return start + getLength() / 2.0; }
    constexpr bool isEmpty() const noexcept { return end <= start; }

    // Whether a position is in it: at its start or later, and before its end.
    constexpr bool contains (BeatPosition p) const noexcept { return start <= p && p < end; }
    constexpr bool overlaps (BeatRange other) const noexcept { return other.start < end && start < other.end; }

    constexpr BeatRange withStart (BeatPosition s) const noexcept { return { s, end }; }
    constexpr BeatRange withEnd (BeatPosition e) const noexcept { return { start, e }; }
    constexpr BeatRange movedBy (BeatDuration d) const noexcept { return { start + d, end + d }; }
    constexpr BeatRange getUnionWith (BeatRange other) const noexcept
    {
        return { BeatPosition::min (start, other.start), BeatPosition::max (end, other.end) };
    }
    constexpr BeatRange getIntersectionWith (BeatRange other) const noexcept
    {
        return { BeatPosition::max (start, other.start), BeatPosition::min (end, other.end) }; // empty where they don't meet
    }

    constexpr bool operator== (BeatRange other) const noexcept { return start == other.start && end == other.end; }
    constexpr bool operator!= (BeatRange other) const noexcept { return ! (*this == other); }

private:
    BeatPosition start, end;
};

// What is left of a range once others are taken out of it: its parts in time order, none of them empty.
inline std::vector<BeatRange> getRestOf (BeatRange range, const std::vector<BeatRange>& taken)
{
    std::vector<BeatRange> rest;

    if (! range.isEmpty())
        rest.push_back (range);

    for (const auto& each : taken)
    {
        std::vector<BeatRange> parts;

        for (const auto& part : rest)
        {
            if (! part.overlaps (each))
            {
                parts.push_back (part);
                continue;
            }

            if (part.getStart() < each.getStart())
                parts.push_back ({ part.getStart(), each.getStart() });

            if (each.getEnd() < part.getEnd())
                parts.push_back ({ each.getEnd(), part.getEnd() });
        }

        rest = std::move (parts);
    }

    return rest;
}
} // namespace phazite

// std::min, std::max and std::clamp of places and lengths don't compile. They hand back a reference to one of the values
// given, and MSVC 19.52, which CI builds the installer with, now and then reads 0 through it in an optimized build, by what is
// compiled around it (2026-11-19 to 2026-12-23: Consolidate lost a clip's notes, and the chord lane painted a chord's piece
// where there was none). BeatPosition's and BeatDuration's own min() and max() take their place.
#if defined(_MSC_VER)
 #define PHAZITE_AS_IN_STD noexcept // Microsoft's library declares its min and max so
#else
 #define PHAZITE_AS_IN_STD
#endif

namespace std
{
template <>
const phazite::BeatPosition& min (const phazite::BeatPosition&, const phazite::BeatPosition&) PHAZITE_AS_IN_STD = delete;
template <>
const phazite::BeatPosition& max (const phazite::BeatPosition&, const phazite::BeatPosition&) PHAZITE_AS_IN_STD = delete;
template <>
const phazite::BeatPosition& clamp (const phazite::BeatPosition&, const phazite::BeatPosition&, const phazite::BeatPosition&) = delete;
template <>
const phazite::BeatDuration& min (const phazite::BeatDuration&, const phazite::BeatDuration&) PHAZITE_AS_IN_STD = delete;
template <>
const phazite::BeatDuration& max (const phazite::BeatDuration&, const phazite::BeatDuration&) PHAZITE_AS_IN_STD = delete;
template <>
const phazite::BeatDuration& clamp (const phazite::BeatDuration&, const phazite::BeatDuration&, const phazite::BeatDuration&) = delete;
} // namespace std

#undef PHAZITE_AS_IN_STD
