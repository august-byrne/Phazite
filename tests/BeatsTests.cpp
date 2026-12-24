// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's own beats and IDs (src/model/base/Beats.h and IDs.h), which the model's functions and the UI pass.
#include "TestHelpers.h"
#include "TestTracks.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/project/internal/Project.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace
{
using phazite::BeatDuration;
using phazite::BeatPosition;
using phazite::BeatRange;

// The standard library's min, max and clamp take a double, and neither a place nor a length (Beats.h says why).
template <typename Type>
concept TakenByStd = requires (const Type& a) { std::min (a, a); } || requires (const Type& a) { std::max (a, a); }
                     || requires (const Type& a) { std::clamp (a, a, a); };

static_assert (TakenByStd<double>);
static_assert (! TakenByStd<BeatPosition>);
static_assert (! TakenByStd<BeatDuration>);
} // namespace

TEST_CASE ("Beat positions and lengths add up as numbers of beats do")
{
    const auto two = BeatPosition::fromBeats (2.0);
    const auto half = BeatDuration::fromBeats (0.5);

    CHECK ((two + half).inBeats() == doctest::Approx (2.5));
    CHECK ((two - half).inBeats() == doctest::Approx (1.5));
    CHECK ((BeatPosition::fromBeats (5.0) - two).inBeats() == doctest::Approx (3.0));
    CHECK ((half * 4.0).inBeats() == doctest::Approx (2.0));
    CHECK ((half / 2.0).inBeats() == doctest::Approx (0.25));
    CHECK (BeatDuration::fromBeats (3.0) / half == doctest::Approx (6.0));
    CHECK ((-half).inBeats() == doctest::Approx (-0.5));

    auto moving = two;
    moving += half;
    moving -= BeatDuration::fromBeats (1.0);
    CHECK (moving.inBeats() == doctest::Approx (1.5));

    CHECK (two < two + half);
    CHECK (two + half > two);
    CHECK (two <= two);
    CHECK (two >= two);
    CHECK (two == BeatPosition::fromBeats (2.0));
    CHECK (two != two + half);
    CHECK (BeatPosition() == BeatPosition::fromBeats (0.0));
}

TEST_CASE ("The lesser and the greater of two places or lengths, the first of two alike or of one that is no number")
{
    const auto two = BeatPosition::fromBeats (2.0), three = BeatPosition::fromBeats (3.0);
    CHECK (BeatPosition::min (two, three) == two);
    CHECK (BeatPosition::min (three, two) == two);
    CHECK (BeatPosition::max (two, three) == three);
    CHECK (BeatPosition::max (three, two) == three);
    CHECK (BeatDuration::min (BeatDuration::fromBeats (-1.0), {}).inBeats() == doctest::Approx (-1.0));
    CHECK (BeatDuration::max (BeatDuration::fromBeats (-1.0), {}) == BeatDuration());

    // As std::min and std::max give them.
    const auto none = BeatPosition::fromBeats (std::numeric_limits<double>::quiet_NaN());
    CHECK (std::isnan (BeatPosition::min (none, two).inBeats()));
    CHECK (std::isnan (BeatPosition::max (none, two).inBeats()));
    CHECK (BeatPosition::min (two, none).inBeats() == doctest::Approx (2.0));
    CHECK (BeatPosition::max (two, none).inBeats() == doctest::Approx (2.0));
    CHECK (std::signbit (BeatDuration::min (BeatDuration::fromBeats (-0.0), {}).inBeats()));
    CHECK_FALSE (std::signbit (BeatDuration::min ({}, BeatDuration::fromBeats (-0.0)).inBeats()));
}

TEST_CASE ("A beat range runs from its start to its end, never backwards")
{
    const BeatRange bar { BeatPosition::fromBeats (4.0), BeatPosition::fromBeats (8.0) };
    CHECK (bar.getStart().inBeats() == doctest::Approx (4.0));
    CHECK (bar.getEnd().inBeats() == doctest::Approx (8.0));
    CHECK (bar.getLength().inBeats() == doctest::Approx (4.0));
    CHECK (bar.getCentre().inBeats() == doctest::Approx (6.0));
    CHECK_FALSE (bar.isEmpty());

    // Its start is in it, its end isn't.
    CHECK (bar.contains (BeatPosition::fromBeats (4.0)));
    CHECK (bar.contains (BeatPosition::fromBeats (7.99)));
    CHECK_FALSE (bar.contains (BeatPosition::fromBeats (8.0)));

    // An end before the start makes an empty range at the start; between() puts two positions in order.
    const BeatRange backwards { BeatPosition::fromBeats (8.0), BeatPosition::fromBeats (4.0) };
    CHECK (backwards.isEmpty());
    CHECK (backwards.getEnd().inBeats() == doctest::Approx (8.0));
    CHECK (BeatRange::between (BeatPosition::fromBeats (8.0), BeatPosition::fromBeats (4.0)) == bar);
    CHECK (BeatRange (BeatPosition::fromBeats (4.0), BeatDuration::fromBeats (4.0)) == bar);
    CHECK (BeatRange().isEmpty());

    CHECK (bar.withStart (BeatPosition::fromBeats (6.0)).getLength().inBeats() == doctest::Approx (2.0));
    CHECK (bar.withEnd (BeatPosition::fromBeats (12.0)).getLength().inBeats() == doctest::Approx (8.0));
    CHECK (bar.movedBy (BeatDuration::fromBeats (-4.0)).getStart().inBeats() == doctest::Approx (0.0));

    const BeatRange later { BeatPosition::fromBeats (6.0), BeatPosition::fromBeats (10.0) };
    CHECK (bar.overlaps (later));
    CHECK (bar.getIntersectionWith (later) == BeatRange (BeatPosition::fromBeats (6.0), BeatPosition::fromBeats (8.0)));
    CHECK_FALSE (bar.overlaps (BeatRange (BeatPosition::fromBeats (8.0), BeatPosition::fromBeats (9.0))));
    CHECK (bar.getIntersectionWith (BeatRange (BeatPosition::fromBeats (9.0), BeatPosition::fromBeats (10.0))).isEmpty());
}

TEST_CASE ("A song's items have IDs, each kind its own type, which order and hash as numbers")
{
    auto song = phazite::createSong();
    const auto tracks = phazite::getTrackIDs (*song);
    REQUIRE (tracks.size() == 1);
    const auto id = tracks.front();
    CHECK (id.isValid());
    CHECK (phazite::test::hasTrack (*song, id));
    CHECK_FALSE (phazite::TrackID().isValid());

    // Each kind of item has an ID type of its own; IDs order and hash as numbers.
    std::unordered_set<phazite::TrackID> ids { id, phazite::TrackID::fromRaw (id.getRaw()) };
    CHECK (ids.size() == 1);
    CHECK (phazite::ClipID::fromRaw (1) < phazite::ClipID::fromRaw (2));
}
