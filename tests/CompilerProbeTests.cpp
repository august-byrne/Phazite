// SPDX-License-Identifier: AGPL-3.0-or-later
// The least and the greatest of places and lengths in the song, and BeatRange's sums of them, as an optimized build works them
// out, each on its own: what MSVC 19.52 (CI's Windows builds, and so the installer's) got wrong now and then while they went
// through std::min and std::max, which they no longer can (src/model/base/Beats.h).
// And what the compiler makes of std::min, std::max and ?: of a class of their shape: said, not checked, as a compiler's fault
// isn't mended here. CI's Windows jobs show it in their logs (.github/workflows/ci.yml), so that they tell when it is mended.
#include "TestHelpers.h"
#include "model/base/Beats.h"

#include <algorithm>
#include <cmath>
#include <string>

#if JUCE_WINDOWS
 #include <excpt.h>
#endif

namespace
{
using phazite::BeatDuration;
using phazite::BeatPosition;
using phazite::BeatRange;

// The numbers every sum works with, read through volatiles so that none is worked out as it is compiled: a clip from 0 to 8,
// and a range from 2 to 6.
volatile double numbers[] = { 0.0, 8.0, 2.0, 6.0 };
volatile bool yes = true;

#if JUCE_WINDOWS
 #define PHAZITE_NOINLINE __declspec (noinline)
#else
 #define PHAZITE_NOINLINE __attribute__ ((noinline))
#endif

PHAZITE_NOINLINE BeatRange getClip()
{
    return { BeatPosition::fromBeats (numbers[0]), BeatPosition::fromBeats (numbers[1]) };
}

PHAZITE_NOINLINE BeatRange getRange()
{
    return { BeatPosition::fromBeats (numbers[2]), BeatPosition::fromBeats (numbers[3]) };
}

PHAZITE_NOINLINE double minOfNamed()
{
    const auto a = getClip().getEnd(), b = getRange().getEnd();
    return BeatPosition::min (a, b).inBeats();
}

PHAZITE_NOINLINE double minOfReturned()
{
    const auto clip = getClip(), range = getRange();
    return BeatPosition::min (clip.getEnd(), range.getEnd()).inBeats();
}

PHAZITE_NOINLINE double maxOfReturned()
{
    const auto clip = getClip(), range = getRange();
    return BeatPosition::max (clip.getStart(), range.getStart()).inBeats();
}

PHAZITE_NOINLINE double minKeptThenRead()
{
    const auto clip = getClip(), range = getRange();
    const auto least = BeatPosition::min (clip.getEnd(), range.getEnd());
    return least.inBeats();
}

PHAZITE_NOINLINE double endOfRangeOfMaxAndMin()
{
    const auto clip = getClip(), range = getRange();
    const BeatRange made (BeatPosition::max (clip.getStart(), range.getStart()), BeatPosition::min (clip.getEnd(), range.getEnd()));
    return made.getEnd().inBeats();
}

PHAZITE_NOINLINE double startOfRangeOfMaxAndMin()
{
    const auto clip = getClip(), range = getRange();
    const BeatRange made (BeatPosition::max (clip.getStart(), range.getStart()), BeatPosition::min (clip.getEnd(), range.getEnd()));
    return made.getStart().inBeats();
}

PHAZITE_NOINLINE double endOfRangeOfNamedMaxAndMin()
{
    const auto clip = getClip(), range = getRange();
    const auto start = BeatPosition::max (clip.getStart(), range.getStart());
    const auto end = BeatPosition::min (clip.getEnd(), range.getEnd());
    return BeatRange (start, end).getEnd().inBeats();
}

PHAZITE_NOINLINE double maxOfMaxAndMin()
{
    const auto clip = getClip(), range = getRange();
    const auto a = clip.getStart(), b = range.getStart(), c = clip.getEnd(), d = range.getEnd();
    return BeatPosition::max (BeatPosition::max (a, b), BeatPosition::min (c, d)).inBeats();
}

PHAZITE_NOINLINE double minOfLengths()
{
    const auto clip = getClip(), range = getRange();
    return BeatDuration::min (clip.getLength(), range.getLength()).inBeats();
}

PHAZITE_NOINLINE double maxOfLengths()
{
    const auto clip = getClip(), range = getRange();
    return BeatDuration::max (range.getLength(), clip.getLength()).inBeats();
}

PHAZITE_NOINLINE double endOfIntersection()
{
    return getClip().getIntersectionWith (getRange()).getEnd().inBeats();
}

PHAZITE_NOINLINE double startOfIntersection()
{
    return getClip().getIntersectionWith (getRange()).getStart().inBeats();
}

PHAZITE_NOINLINE double endOfUnion()
{
    return getRange().getUnionWith (getClip()).getEnd().inBeats();
}

PHAZITE_NOINLINE double startOfRangeBetween()
{
    return BeatRange::between (getClip().getEnd(), getRange().getStart()).getStart().inBeats();
}

// A class of BeatPosition's shape: a private double, constexpr, compared by value.
class Shaped
{
public:
    constexpr Shaped() noexcept = default;
    static constexpr Shaped from (double v) noexcept { return Shaped (v); }
    constexpr double get() const noexcept { return value; }
    constexpr bool operator< (Shaped other) const noexcept { return value < other.value; }

private:
    explicit constexpr Shaped (double v) noexcept
        : value (v)
    {
    }

    double value = 0.0;
};

PHAZITE_NOINLINE Shaped getShaped (int index)
{
    return Shaped::from (numbers[index]);
}

PHAZITE_NOINLINE double stdMinOfReturned()
{
    return std::min (getShaped (1), getShaped (3)).get();
}

PHAZITE_NOINLINE double stdMinKeptThenRead()
{
    const auto least = std::min (getShaped (1), getShaped (3));
    return least.get();
}

PHAZITE_NOINLINE double stdMaxOfMaxAndMin()
{
    const auto a = getShaped (0), b = getShaped (2), c = getShaped (1), d = getShaped (3);
    return std::max (std::max (a, b), std::min (c, d)).get();
}

PHAZITE_NOINLINE double chosenByComparing()
{
    const auto a = getShaped (1), b = getShaped (3);
    const auto least = b < a ? b : a;
    return least.get();
}

PHAZITE_NOINLINE double chosenByCondition()
{
    const auto a = getShaped (1), b = getShaped (3), c = getShaped (2);
    const bool condition = yes;
    const auto first = condition ? b : a, second = condition ? a : c;
    return first.get() + second.get();
}

struct Sum
{
    const char* what;
    double (*run)();
    double expected;
};

// Runs a sum; false if it crashed (Windows: a structured exception, such as an access violation). No object with a destructor
// may live in a function that uses __try, hence one of its own.
bool runGuarded (double (*run)(), double& result)
{
#if JUCE_WINDOWS
    __try
    {
        result = run();
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
#else
    result = run();
    return true;
#endif
}

// Whether it came out right, and what to say of it.
bool isRight (const Sum& sum, std::string& said)
{
    auto result = -1.0;
    const auto ran = runGuarded (sum.run, result);
    const auto right = ran && std::abs (result - sum.expected) < 1.0e-9;
    said = std::string (right ? "right: " : "WRONG: ") + sum.what + (ran ? " = " + std::to_string (result) : std::string (" crashed"))
           + ", should be " + std::to_string (sum.expected);
    return right;
}
} // namespace

TEST_CASE ("The least and the greatest of places and lengths, and ranges made of them, come out right in an optimized build")
{
    std::string said;

    for (const auto& sum :
         { Sum { "the least of two named places", minOfNamed, 6.0 }, Sum { "of two that getters return", minOfReturned, 6.0 },
           Sum { "the greatest of two that getters return", maxOfReturned, 2.0 },
           Sum { "the least, kept in a local, then read", minKeptThenRead, 6.0 },
           Sum { "the end of a range of a greatest and a least", endOfRangeOfMaxAndMin, 6.0 },
           Sum { "its start", startOfRangeOfMaxAndMin, 2.0 },
           Sum { "the end of a range of a named greatest and a named least", endOfRangeOfNamedMaxAndMin, 6.0 },
           Sum { "the greatest of a greatest and a least of four named places", maxOfMaxAndMin, 6.0 },
           Sum { "the least of two lengths", minOfLengths, 4.0 }, Sum { "the greatest of two lengths", maxOfLengths, 8.0 },
           Sum { "the end of an intersection", endOfIntersection, 6.0 }, Sum { "its start", startOfIntersection, 2.0 },
           Sum { "the end of a union", endOfUnion, 8.0 }, Sum { "the start of a range between two", startOfRangeBetween, 2.0 } })
    {
        const auto right = isRight (sum, said);
        CHECK_MESSAGE (right, said);
    }

    // What the compiler makes of the same without them.
    for (const auto& sum : { Sum { "std::min of two that a function returns", stdMinOfReturned, 6.0 },
                             Sum { "std::min, kept in a local, then read", stdMinKeptThenRead, 6.0 },
                             Sum { "std::max of a std::max and a std::min of four named", stdMaxOfMaxAndMin, 6.0 },
                             Sum { "?: of two named, by comparing them", chosenByComparing, 6.0 },
                             Sum { "?: of two named, by a condition", chosenByCondition, 14.0 } })
    {
        isRight (sum, said);
        MESSAGE ("A class of one double, " << said);
    }
}
