// SPDX-License-Identifier: AGPL-3.0-or-later
// Automation that goes with the clips above it (docs/design.md, section 10; model/automation/internal/Automation.h:
// moveAutomation()): clips nudged, quantized, duplicated or deleted with their gap closed, and time ranges deleted or
// duplicated on tracks, take the automation of their tracks' parameters with them, in the same undo step; other tracks keep
// theirs. Time inserted, taken out, moved or copied across the song (model/arrangement/internal/Arrangement.h) takes every
// track's.
#include "SongCheck.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UndoCheck.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Arrangement.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/automation/internal/Automation.h"
#include "model/base/GridSettings.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/MixerModel.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace
{
using phazite::BeatDuration;
using phazite::BeatPosition;

BeatPosition beats (double beat)
{
    return BeatPosition::fromBeats (beat);
}

// Two tracks. On the first, a clip from beat 4 to beat 8, and its volume's automation: 0.5 all along but for a peak of
// 0.9 at beat 6, under the clip. On the second, its volume's automation at 0.3.
struct Song
{
    Song()
    {
        tracks = phazite::ensureTracks (*song, 2);
        phazite::setSong (context, song.get());
        clip = phazite::insertMidiClip (getSong(), tracks[0], { beats (4.0), beats (8.0) }, nullptr);
        volume = phazite::getVolume (context, tracks[0]).getRef();
        other = phazite::getVolume (context, tracks[1]).getRef();

        for (const auto& [beat, value] :
             { std::pair (0.0, 0.5f), std::pair (5.0, 0.5f), std::pair (6.0, 0.9f), std::pair (7.0, 0.5f), std::pair (16.0, 0.5f) })
            phazite::addAutomationPoint (context, volume, { beats (beat), value });

        phazite::addAutomationPoint (context, other, { beats (0.0), 0.3f });
        phazite::addAutomationPoint (context, other, { beats (16.0), 0.3f });
        song->getHistory().clear();
    }

    ~Song() { phazite::setSong (context, nullptr); }

    // The song, and where a clip starts in it, in beats.
    phazite::Song& getSong() const { return *song; }
    double getStart (phazite::ClipID c) const { return phazite::getClipRange (getSong(), c).getStart().inBeats(); }

    // Where a parameter's automation is at a beat: -1 for one without any.
    float valueAt (const phazite::ParameterRef& parameter, double beat) const
    {
        const auto positions = phazite::getAutomationPositions (context, parameter, { beats (beat), beats (beat) }, 1);
        return positions.empty() ? -1.0f : positions.front();
    }

    float valueAt (double beat) const { return valueAt (volume, beat); }

    // The beats a parameter's points are at.
    std::vector<double> beatsOf (const phazite::ParameterRef& parameter) const
    {
        std::vector<double> result;

        for (const auto& point : phazite::getAutomationPoints (context, parameter))
            result.push_back (point.beat.inBeats());

        return result;
    }

    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    phazite::Song::Ptr song = phazite::createSong(); // 120 BPM, 4/4
    std::vector<phazite::TrackID> tracks;
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ClipID clip;
    phazite::ParameterRef volume, other;
};
} // namespace

TEST_CASE ("Nudged clips take the automation under them, in the same undo step")
{
    Song song;
    REQUIRE (song.clip.isValid());
    REQUIRE (song.valueAt (6.0) == doctest::Approx (0.9f));

    {
        const phazite::UndoStep step (song.getSong(), "Nudge");
        phazite::nudgeClips (song.context, { song.clip }, BeatDuration::fromBeats (4.0));
    }

    CHECK (song.getStart (song.clip) == doctest::Approx (8.0));
    CHECK (song.valueAt (10.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (6.0) == doctest::Approx (0.5f)); // where it was, the line runs straight across
    CHECK (song.valueAt (2.0) == doctest::Approx (0.5f));
    CHECK (song.valueAt (14.0) == doctest::Approx (0.5f));
    CHECK (song.valueAt (song.other, 10.0) == doctest::Approx (0.3f));

    // One step takes the clip and its automation back.
    phazite::undo (song.getSong());
    CHECK (song.getStart (song.clip) == doctest::Approx (4.0));
    CHECK (song.valueAt (6.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (10.0) == doctest::Approx (0.5f));
}

TEST_CASE ("A clip nudged by less than its length leaves no point of its own making on its automation's lines")
{
    Song song;

    for (const auto distance : { 1.0, 0.25, -0.5 })
    {
        phazite::nudgeClips (song.context, { song.clip }, BeatDuration::fromBeats (distance));
        const auto start = song.getStart (song.clip);
        CHECK (song.beatsOf (song.volume) == std::vector { 0.0, start + 1.0, start + 2.0, start + 3.0, 16.0 });
        CHECK (song.valueAt (start + 2.0) == doctest::Approx (0.9f));
    }

    CHECK (song.getStart (song.clip) == doctest::Approx (4.75));
}

TEST_CASE ("Quantized clips take the automation under them, in the same undo step")
{
    // To bars, four at a time: from beat 4 to the song's start.
    Song song;

    {
        const phazite::UndoStep step (song.getSong(), "Quantize");
        phazite::quantizeClips (song.context, { song.clip }, phazite::GridLines ({ phazite::GridSettings::barLevel + 2 }));
    }

    CHECK (song.getStart (song.clip) == doctest::Approx (0.0));
    CHECK (song.valueAt (2.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (6.0) == doctest::Approx (0.5f)); // where it was, the line runs straight across
    CHECK (song.valueAt (10.0) == doctest::Approx (0.5f));
    CHECK (song.beatsOf (song.other) == std::vector { 0.0, 16.0 }); // another track's stays as it is

    // One step takes the clip and its automation back.
    phazite::undo (song.getSong());
    CHECK (song.getStart (song.clip) == doctest::Approx (4.0));
    CHECK (song.valueAt (6.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (2.0) == doctest::Approx (0.5f));
}

TEST_CASE ("Clips quantized together each take their automation as far as they go themselves")
{
    // On the first track, a clip a little late, one a little early, and one on its line; on the second, one of its own. A peak
    // two beats into each, on its track's volume.
    Song song;
    auto& model = song.getSong();
    phazite::deleteClips (model, { song.clip }, false);
    const auto addClip = [&song, &model] (int track, double start, const phazite::ParameterRef& volume, float around)
    {
        for (const auto& [beat, value] : { std::pair (1.5, around), std::pair (2.0, 0.9f), std::pair (2.5, around) })
            phazite::addAutomationPoint (song.context, volume, { beats (start + beat), value });

        return phazite::insertMidiClip (model, song.tracks[(size_t) track], { beats (start), beats (start + 4.0) }, nullptr);
    };

    phazite::replaceAutomationPoints (song.context, song.volume, { beats (0.0), beats (100.0) },
                                      { { beats (0.0), 0.5f }, { beats (100.0), 0.5f } });
    phazite::replaceAutomationPoints (song.context, song.other, { beats (0.0), beats (100.0) },
                                      { { beats (0.0), 0.3f }, { beats (100.0), 0.3f } });
    const auto late = addClip (0, 8.25, song.volume, 0.5f);
    const auto early = addClip (0, 15.625, song.volume, 0.5f);
    const auto onItsLine = addClip (0, 24.0, song.volume, 0.5f);
    const auto elsewhere = addClip (1, 8.375, song.other, 0.3f);
    phazite::test::UndoCheck undo (model);

    undo.check ("Quantize",
                [&]
                {
                    const phazite::UndoStep step (model, "Quantize");
                    phazite::quantizeClips (model, { late, early, onItsLine, elsewhere },
                                            phazite::GridLines ({ phazite::GridSettings::beatLevel }));
                });

    CHECK (song.getStart (late) == doctest::Approx (8.0));
    CHECK (song.getStart (early) == doctest::Approx (16.0));
    CHECK (song.getStart (onItsLine) == doctest::Approx (24.0));
    CHECK (song.getStart (elsewhere) == doctest::Approx (8.0));

    // Each peak still two beats into its clip, and no other points.
    CHECK (song.beatsOf (song.volume) == std::vector { 0.0, 9.5, 10.0, 10.5, 17.5, 18.0, 18.5, 25.5, 26.0, 26.5, 100.0 });
    CHECK (song.beatsOf (song.other) == std::vector { 0.0, 9.5, 10.0, 10.5, 100.0 });

    for (const auto top : { 10.0, 18.0, 26.0 })
        CHECK (song.valueAt (top) == doctest::Approx (0.9f));

    CHECK (song.valueAt (song.other, 10.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (song.other, 18.0) == doctest::Approx (0.3f));

    // On its lines already, nothing more moves.
    const auto steps = undo.getNumSteps();
    undo.check ("Quantize",
                [&]
                {
                    const phazite::UndoStep step (model, "Quantize");
                    phazite::quantizeClips (model, { late, early, onItsLine, elsewhere },
                                            phazite::GridLines ({ phazite::GridSettings::beatLevel }));
                });
    CHECK (undo.getNumSteps() == steps);
    undo.walkBackAndForth();
    phazite::test::checkSong (model);
}

TEST_CASE ("Of two clips quantized onto each other, the later one's automation plays where they meet")
{
    // One clip touches the next. To the beats, the first goes 0.375 later and the second 0.125 earlier, half a beat over the
    // first's end. The first's volume is 0.2, the second's 0.8, and around them it is 0.5.
    Song song;
    auto& model = song.getSong();
    phazite::deleteClips (model, { song.clip }, false);
    const auto first = phazite::insertMidiClip (model, song.tracks[0], { beats (4.625), beats (8.125) }, nullptr);
    const auto second = phazite::insertMidiClip (model, song.tracks[0], { beats (8.125), beats (12.125) }, nullptr);
    constexpr float held = 1.0f; // the line's bend: at the point's value up to the next
    phazite::replaceAutomationPoints (
        song.context, song.volume, { beats (0.0), beats (100.0) },
        { { beats (0.0), 0.5f, held }, { beats (4.625), 0.2f, held }, { beats (8.125), 0.8f, held }, { beats (12.125), 0.5f, held } });
    phazite::test::UndoCheck undo (model);

    // Whichever is named first.
    for (const auto& clips : { std::vector { first, second }, std::vector { second, first } })
    {
        undo.check ("Quantize",
                    [&]
                    {
                        const phazite::UndoStep quantize (model, "Quantize");
                        phazite::quantizeClips (model, clips, phazite::GridLines ({ phazite::GridSettings::beatLevel }));
                    });
        CHECK (song.getStart (first) == doctest::Approx (5.0));
        CHECK (song.getStart (second) == doctest::Approx (8.0));

        CHECK (song.valueAt (3.0) == doctest::Approx (0.5f));
        CHECK (song.valueAt (5.1) == doctest::Approx (0.2f));
        CHECK (song.valueAt (7.9) == doctest::Approx (0.2f));
        CHECK (song.valueAt (8.1) == doctest::Approx (0.8f));
        CHECK (song.valueAt (8.4) == doctest::Approx (0.8f)); // the first's end is here, under the second
        CHECK (song.valueAt (11.9) == doctest::Approx (0.8f));
        CHECK (song.valueAt (12.06) == doctest::Approx (0.8f)); // where the second was, which holds its last value up to there
        CHECK (song.valueAt (13.0) == doctest::Approx (0.5f));
        undo.stepBackOrForth ("Undo", [&] { phazite::undo (model); });
    }

    phazite::test::checkSong (model);
}

TEST_CASE ("A clip on its line already keeps its automation when an earlier clip is quantized onto it")
{
    // To bars, the first goes from beat 2.5 to beat 4 and ends a beat and a half over the second, which stays at beat 8. The
    // first's volume is 0.2, the second's 0.8, and around them it is 0.5.
    Song song;
    auto& model = song.getSong();
    phazite::deleteClips (model, { song.clip }, false);
    const auto first = phazite::insertMidiClip (model, song.tracks[0], { beats (2.5), beats (8.0) }, nullptr);
    const auto second = phazite::insertMidiClip (model, song.tracks[0], { beats (8.0), beats (12.0) }, nullptr);
    constexpr float held = 1.0f;
    phazite::replaceAutomationPoints (
        song.context, song.volume, { beats (0.0), beats (100.0) },
        { { beats (0.0), 0.5f, held }, { beats (2.5), 0.2f, held }, { beats (8.0), 0.8f, held }, { beats (12.0), 0.5f, held } });
    phazite::test::UndoCheck undo (model);

    // Whichever is named first.
    for (const auto& clips : { std::vector { first, second }, std::vector { second, first } })
    {
        undo.check ("Quantize",
                    [&]
                    {
                        const phazite::UndoStep quantize (model, "Quantize");
                        phazite::quantizeClips (model, clips, phazite::GridLines ({ phazite::GridSettings::barLevel }));
                    });
        CHECK (song.getStart (first) == doctest::Approx (4.0));
        CHECK (song.getStart (second) == doctest::Approx (8.0));

        CHECK (song.valueAt (3.0) == doctest::Approx (0.5f)); // where the first was
        CHECK (song.valueAt (4.1) == doctest::Approx (0.2f));
        CHECK (song.valueAt (7.9) == doctest::Approx (0.2f));
        CHECK (song.valueAt (8.1) == doctest::Approx (0.8f));
        CHECK (song.valueAt (9.4) == doctest::Approx (0.8f)); // the first ends here, under the second
        CHECK (song.valueAt (11.9) == doctest::Approx (0.8f));
        CHECK (song.valueAt (13.0) == doctest::Approx (0.5f));
        undo.stepBackOrForth ("Undo", [&] { phazite::undo (model); });
    }

    phazite::test::checkSong (model);
}

TEST_CASE ("A parameter's only point stays in its lane whatever becomes of the clips and the time around it")
{
    // One point holds the volume at 0.8 all along. Without it the volume would go back to its value set by hand.
    Song song;
    auto& model = song.getSong();
    phazite::test::UndoCheck undo (model);
    const auto holdAt = [&song] (double beat)
    { phazite::replaceAutomationPoints (song.context, song.volume, { beats (0.0), beats (100.0) }, { { beats (beat), 0.8f } }); };
    const auto isHeldAt = [&song] (double beat)
    {
        for (const auto each : { 0.0, 3.0, 5.0, 7.0, 9.0, 13.0, 50.0 })
            CHECK (song.valueAt (each) == doctest::Approx (0.8f));

        return song.beatsOf (song.volume) == std::vector { beat };
    };
    const auto quantize = [&]
    {
        const phazite::UndoStep step (model, "Quantize");
        phazite::quantizeClips (model, { song.clip }, phazite::GridLines ({ phazite::GridSettings::beatLevel }));
    };

    SUBCASE ("A clip nudged takes the point under it along, and leaves one it lands on or ends at")
    {
        const std::pair<double, double> nudged[] { { 4.0, 3.0 }, { 5.5, 4.5 }, { 3.5, 3.5 }, { 8.0, 8.0 }, { 2.0, 2.0 } };

        for (const auto& [before, after] : nudged)
        {
            CAPTURE (before);
            holdAt (before);
            undo.check ("Nudge",
                        [&]
                        {
                            const phazite::UndoStep step (model, "Nudge");
                            phazite::nudgeClips (model, { song.clip }, BeatDuration::fromBeats (-1.0));
                        });
            CHECK (isHeldAt (after));
            undo.stepBackOrForth ("Undo", [&] { phazite::undo (model); });
        }
    }

    SUBCASE ("A clip quantized")
    {
        phazite::nudgeClips (model, { song.clip }, BeatDuration::fromBeats (0.25));

        // At the line it goes to, at its own start, and at its end.
        const std::pair<double, double> quantized[] { { 4.0, 4.0 }, { 4.25, 4.0 }, { 8.25, 8.25 } };

        for (const auto& [before, after] : quantized)
        {
            CAPTURE (before);
            holdAt (before);
            undo.check ("Quantize", quantize);
            CHECK (isHeldAt (after));
            undo.stepBackOrForth ("Undo", [&] { phazite::undo (model); });
        }
    }

    SUBCASE ("A clip duplicated")
    {
        for (const auto beat : { 4.0, 6.0, 8.0, 12.0 })
        {
            CAPTURE (beat);
            holdAt (beat);
            undo.check ("Duplicate",
                        [&]
                        {
                            const phazite::UndoStep step (model, "Duplicate");
                            phazite::duplicateClips (model, { song.clip }, false, nullptr);
                        });
            CHECK (isHeldAt (beat));
            undo.stepBackOrForth ("Undo", [&] { phazite::undo (model); });
        }
    }

    SUBCASE ("Time deleted on its track")
    {
        // In the time deleted, it goes to where the time was; after it, back with what follows where the gap closes.
        for (const auto closeGap : { false, true })
        {
            CAPTURE (closeGap);
            const std::pair<double, double> deleted[] { { 4.0, closeGap ? 4.0 : 8.0 },
                                                        { 6.0, closeGap ? 4.0 : 8.0 },
                                                        { 8.0, closeGap ? 4.0 : 8.0 },
                                                        { 2.0, 2.0 } };

            for (const auto& [before, after] : deleted)
            {
                CAPTURE (before);
                holdAt (before);
                undo.check ("Delete Time",
                            [&, closing = closeGap]
                            {
                                const phazite::UndoStep step (model, "Delete Time");
                                phazite::deleteTimeRange (model, { beats (4.0), beats (8.0) }, { song.tracks[0] }, closing);
                            });
                CHECK (isHeldAt (after));
                undo.stepBackOrForth ("Undo", [&] { phazite::undo (model); });
            }
        }
    }

    SUBCASE ("Automation of the same value pasted onto it")
    {
        holdAt (8.0);
        const auto copied = phazite::copyAutomation (model, { { song.tracks[0], { beats (4.0), beats (8.0) } } });
        undo.check ("Paste",
                    [&]
                    {
                        const phazite::UndoStep step (model, "Paste");
                        phazite::pasteAutomation (model, copied, BeatDuration::fromBeats (4.0));
                    });
        CHECK (isHeldAt (12.0)); // the end of what was pasted
    }
}

TEST_CASE ("Several stretches deleted at once with their gaps closed leave no point of their making where the rest meets")
{
    Song song;
    auto& model = song.getSong();
    const auto track = song.tracks[0];

    {
        const phazite::UndoStep step (model, "Delete Time");
        phazite::deleteAutomation (model, { { track, { beats (2.0), beats (3.0) } }, { track, { beats (9.0), beats (11.0) } } }, true);
    }

    CHECK (song.beatsOf (song.volume) == std::vector { 0.0, 4.0, 5.0, 6.0, 13.0 });
    CHECK (song.valueAt (5.0) == doctest::Approx (0.9f));
}

TEST_CASE ("Automation moved in several stretches at once plays where each lands as it did, and as before everywhere else")
{
    // Random curves, on the first track, with the same on the second, which stays and tells what each place played before.
    // The stretches touch, overlap or leave gaps between them, some go nowhere, and the curve has points at their very ends
    // too. Every third time they all go equally far, moved or copied.
    using Moves = std::vector<phazite::AutomationMove>;
    Song song;
    auto& model = song.getSong();
    const auto numBefore = song.beatsOf (song.volume).size();
    REQUIRE (numBefore > 0);
    int numMoved = 0;

    for (int seed = 1; seed <= 400; ++seed)
    {
        CAPTURE (seed);
        juce::Random random (seed);
        const auto between = [&random] (double low, double high) { return low + random.nextDouble() * (high - low); };
        const auto isOneOf = [&random] (int outOf) { return random.nextInt (outOf) == 0; };
        const auto together = seed % 3 == 0;
        const auto copied = seed % 6 == 0;
        const auto distanceOfAll = between (0.1, 6.0) * (isOneOf (2) ? 1.0 : -1.0);

        // The stretches in time order, each with how far it goes, none before the song's start.
        Moves moves;
        std::vector<double> ends;
        auto at = between (0.0, 4.0);

        for (auto left = 1 + random.nextInt (5); --left >= 0;)
        {
            const auto start = at, end = at + between (0.5, 8.0);
            const auto line = isOneOf (2) ? 1.0 : 4.0;
            const auto wanted = together        ? distanceOfAll
                                : isOneOf (4)   ? 0.0
                                : ! isOneOf (3) ? std::round (start / line) * line - start
                                                : between (-3.0, 3.0);
            const auto distance = together ? wanted : std::max (-start, wanted);
            moves.push_back ({ { song.tracks[0], { beats (start), beats (end) } }, BeatDuration::fromBeats (distance) });

            for (const auto each : { start, end, start + distance, end + distance })
                ends.push_back (each);

            at = std::max (start + 0.1, end + (isOneOf (2) ? 0.0 : between (-1.5, 1.5)));
        }

        if (together && moves.front().from.range.getStart() + moves.front().distance < BeatPosition())
            continue;

        // Points of few values, so that parts of the curve are flat, some of them bent, held or at the stretches' ends.
        std::vector<phazite::AutomationPoint> points;
        std::vector<double> pointBeats;

        for (auto left = 1 + random.nextInt (8); --left >= 0;)
            pointBeats.push_back (isOneOf (3) ? std::max (0.0, ends[(size_t) random.nextInt ((int) ends.size())]) : between (0.0, 40.0));

        std::sort (pointBeats.begin(), pointBeats.end());

        for (const auto beat : pointBeats)
        {
            constexpr float bends[] { 0.0f, 0.0f, 0.0f, 1.0f, -1.0f, 0.3f, -0.8f };
            points.push_back ({ beats (beat), 0.2f * (float) (1 + random.nextInt (4)), bends[random.nextInt (7)] });
        }

        for (const auto& parameter : { song.volume, song.other })
            phazite::replaceAutomationPoints (song.context, parameter, { beats (0.0), beats (1000.0) }, points);

        // What a failure says of them: each stretch with how far it goes, then the points before and after.
        const auto describe = [&]
        {
            juce::StringArray texts;

            for (const auto& [from, distance] : moves)
                texts.add (juce::String (from.range.getStart().inBeats(), 4) + " to " + juce::String (from.range.getEnd().inBeats(), 4)
                           + (copied ? " copied by " : " moved by ") + juce::String (distance.inBeats(), 4));

            for (const auto& parameter : { song.other, song.volume })
            {
                texts.add (parameter == song.other ? "before:" : "after:");

                for (const auto& point : phazite::getAutomationPoints (song.context, parameter))
                    texts.add (juce::String (point.beat.inBeats(), 4) + ": " + juce::String (point.position, 2) + " bent "
                               + juce::String (point.curve, 1));
            }

            return texts.joinIntoString ("\n");
        };
        INFO (describe());

        // Whichever is named first.
        auto named = moves;

        for (auto i = named.size(); i > 1; --i)
            std::swap (named[i - 1], named[(size_t) random.nextInt ((int) i)]);

        {
            const phazite::UndoStep step (model, "Move");

            if (together)
            {
                std::vector<phazite::AutomationStretch> stretches;

                for (const auto& move : named)
                    stretches.push_back (move.from);

                phazite::moveAutomation (model, stretches, BeatDuration::fromBeats (distanceOfAll), copied);
            }
            else
            {
                phazite::moveAutomation (model, named);
            }
        }

        const auto now = phazite::getAutomationPoints (song.context, song.volume);
        REQUIRE_FALSE (now.empty());
        CHECK (std::is_sorted (now.begin(), now.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; }));
        ++numMoved;

        const auto isNear = [] (const std::vector<double>& places, double beat)
        { return std::any_of (places.begin(), places.end(), [beat] (double place) { return std::abs (place - beat) < 5.0e-4; }); };
        const auto findLandedAt = [&moves] (double beat)
        {
            // The later one's where two land.
            return std::find_if (moves.rbegin(), moves.rend(), [beat] (const phazite::AutomationMove& move)
                                 { return move.from.range.movedBy (move.distance).contains (beats (beat)); });
        };
        const auto isLeftAt = [&] (double beat)
        {
            const auto isUnder = [beat] (const phazite::AutomationMove& move) { return move.from.range.contains (beats (beat)); };
            return ! copied && findLandedAt (beat) == moves.rend() && std::any_of (moves.begin(), moves.end(), isUnder);
        };

        for (int i = 0; i < 40; ++i)
        {
            const auto beat = between (0.0, 50.0);
            const auto landed = findLandedAt (beat);
            const auto before = landed != moves.rend() ? beat - landed->distance.inBeats() : beat;

            // Not within a hair of an edge or a point, where a jump takes a hair's breadth to happen.
            if (isNear (ends, beat) || isNear (ends, before) || isNear (pointBeats, before) || isLeftAt (beat))
                continue;

            CAPTURE (beat);
            CHECK (song.valueAt (beat) == doctest::Approx (song.valueAt (song.other, before)).epsilon (0.005));
        }

        // Where a stretch was and nothing landed, the line runs straight across, from the value before it to the one after it
        // or to the foot of a jump there.
        std::sort (ends.begin(), ends.end());

        for (size_t i = 1; i < ends.size(); ++i)
        {
            if (ends[i] - ends[i - 1] < 0.01 || ! isLeftAt (0.5 * (ends[i - 1] + ends[i])))
                continue;

            auto first = i - 1, last = i;

            while (first > 0 && (ends[first] - ends[first - 1] < 0.01 || isLeftAt (0.5 * (ends[first - 1] + ends[first]))))
                --first;

            while (last + 1 < ends.size() && (ends[last + 1] - ends[last] < 0.01 || isLeftAt (0.5 * (ends[last] + ends[last + 1]))))
                ++last;

            auto lowest = std::min (song.valueAt (ends[first] - 3.0e-4), song.valueAt (ends[last] + 3.0e-4));
            auto highest = std::max (song.valueAt (ends[first] - 3.0e-4), song.valueAt (ends[last] + 3.0e-4));

            for (const auto& point : now)
                if (std::abs (point.beat.inBeats() - ends[first]) < 2.0e-4 || std::abs (point.beat.inBeats() - ends[last]) < 2.0e-4)
                {
                    lowest = std::min (lowest, point.position);
                    highest = std::max (highest, point.position);
                }

            for (int along = 1; along < 10; ++along)
            {
                const auto beat = ends[i - 1] + (ends[i] - ends[i - 1]) * along / 10.0;
                CAPTURE (beat);
                CHECK (song.valueAt (beat) >= lowest - 0.005f);
                CHECK (song.valueAt (beat) <= highest + 0.005f);
            }
        }

        // One step takes it back, where it changed anything.
        if (model.getHistory().getUndoNames()[0] == "Move")
            phazite::undo (model);

        CHECK (song.beatsOf (song.volume) == song.beatsOf (song.other));
    }

    CHECK (numMoved > 300);
    phazite::test::checkSong (model);
}

TEST_CASE ("Duplicated clips copy the automation under them, and the originals keep theirs")
{
    Song song;
    const auto copies = phazite::duplicateClips (song.getSong(), { song.clip }, false, nullptr);
    REQUIRE (copies.size() == 1);
    CHECK (song.getStart (copies.front()) == doctest::Approx (8.0));
    CHECK (song.valueAt (6.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (10.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (14.0) == doctest::Approx (0.5f));
}

TEST_CASE ("A clip deleted without closing its gap leaves its automation; closing the gap takes its time out")
{
    SUBCASE ("leaving the gap")
    {
        Song song;
        phazite::deleteClips (song.getSong(), { song.clip }, false);
        CHECK (song.valueAt (6.0) == doctest::Approx (0.9f));
    }

    SUBCASE ("closing it")
    {
        Song song;
        phazite::addAutomationPoint (song.context, song.volume, { beats (10.0), 0.1f });
        phazite::deleteClips (song.getSong(), { song.clip }, true);
        CHECK (song.valueAt (6.0) == doctest::Approx (0.1f)); // the dip at beat 10 came back four beats
        CHECK (song.valueAt (song.other, 6.0) == doctest::Approx (0.3f));
    }
}

TEST_CASE ("Deleting a time range on tracks deletes their automation there; closing the gap brings what follows back")
{
    const phazite::BeatRange range { beats (4.0), beats (8.0) };

    SUBCASE ("leaving the gap")
    {
        Song song;
        phazite::deleteTimeRange (song.getSong(), range, { song.tracks[0] }, false);
        CHECK (song.valueAt (6.0) == doctest::Approx (0.5f));
        CHECK (song.valueAt (2.0) == doctest::Approx (0.5f));
        CHECK (song.valueAt (12.0) == doctest::Approx (0.5f));
    }

    SUBCASE ("closing it")
    {
        Song song;
        phazite::addAutomationPoint (song.context, song.volume, { beats (10.0), 0.1f });
        phazite::deleteTimeRange (song.getSong(), range, { song.tracks[0] }, true);
        CHECK (song.valueAt (6.0) == doctest::Approx (0.1f));
        CHECK (song.valueAt (song.other, 6.0) == doctest::Approx (0.3f)); // a track outside the range keeps its own
    }
}

TEST_CASE ("Duplicating a time range on tracks copies their automation right after it, in place of what was there")
{
    Song song;
    phazite::addAutomationPoint (song.context, song.volume, { beats (10.0), 0.1f }); // replaced by the copy
    const auto copied = phazite::duplicateTimeRange (song.getSong(), { beats (4.0), beats (8.0) }, { song.tracks[0] });
    CHECK (copied.getStart().inBeats() == doctest::Approx (8.0));
    CHECK (song.valueAt (6.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (10.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (16.0) == doctest::Approx (0.5f)); // after the copy, the line goes on as it went
    CHECK (song.valueAt (song.other, 10.0) == doctest::Approx (0.3f));
}

TEST_CASE ("Time inserted, taken out, moved and copied across the song takes every track's automation with it, in beats")
{
    Song song;
    auto& document = song.getSong();

    // Four beats inserted at beat 4: the peak at beat 6 goes to beat 10, and an undo puts it back.
    {
        const phazite::UndoStep step (document, "Insert Time");
        phazite::insertTime (document, beats (4.0), BeatDuration::fromBeats (4.0));
    }

    CHECK (song.beatsOf (song.volume) == std::vector { 0.0, 9.0, 10.0, 11.0, 20.0 });
    CHECK (song.valueAt (10.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (6.0) == doctest::Approx (0.5f));
    CHECK (song.beatsOf (song.other) == std::vector { 0.0, 20.0 });

    phazite::undo (document);
    CHECK (song.beatsOf (song.volume) == std::vector { 0.0, 5.0, 6.0, 7.0, 16.0 });
    CHECK (song.valueAt (6.0) == doctest::Approx (0.9f));

    // Beats 4 to 8 taken out: the peak goes with them, and what follows comes back four beats.
    {
        const phazite::UndoStep step (document, "Remove Time");
        phazite::removeTime (document, { beats (4.0), beats (8.0) });
    }

    CHECK (song.beatsOf (song.volume) == std::vector { 0.0, 12.0 });
    CHECK (song.valueAt (6.0) == doctest::Approx (0.5f));
    phazite::undo (document);

    // Beats 4 to 8 moved to beat 12: the peak plays at beat 10, and what was between comes back to where they were.
    {
        const phazite::UndoStep step (document, "Move Time");
        phazite::moveTime (document, { beats (4.0), beats (8.0) }, beats (12.0));
    }

    CHECK (song.valueAt (10.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (6.0) == doctest::Approx (0.5f));
    CHECK (song.valueAt (song.other, 6.0) == doctest::Approx (0.3f));
    phazite::undo (document);

    // Copied to beat 12: the peak plays at beat 6 and at beat 14, and what was from beat 12 on goes four beats later.
    {
        const phazite::UndoStep step (document, "Copy Time");
        phazite::copyTime (document, { beats (4.0), beats (8.0) }, beats (12.0), false);
    }

    CHECK (song.valueAt (6.0) == doctest::Approx (0.9f));
    CHECK (song.valueAt (14.0) == doctest::Approx (0.9f));
    CHECK (song.beatsOf (song.volume).back() == doctest::Approx (20.0));
}
