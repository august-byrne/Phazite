// SPDX-License-Identifier: AGPL-3.0-or-later
// What must hold for any song the model can make, checked on songs made by random edits from seeds (RandomEdits.h): its
// text reads back as the same song, opens as the same song (makeSong() changes nothing in a song the model made), and
// passes the consistency check (SongCheck.h); its version's pieces join into the same song; and making one song like
// another leaves no difference between them; and a player that compiles a plan after each edit, from what the edit
// changed, plays as a fresh player's whole compile does. Each failure says its seed, which makes the same song again.
#include "ApplyFromTree.h"
#include "ChangesAlike.h"
#include "GoldenFiles.h"
#include "PlanCheck.h"
#include "RandomEdits.h"
#include "ReferenceDiff.h"
#include "SongCheck.h"
#include "SongIDs.h"
#include "TestHelpers.h"
#include "TestSongTrees.h"
#include "TestTracks.h"
#include "TreeForm.h"
#include "model/arrangement/internal/ClipRenders.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"
#include "model/commands/internal/Undo.h"
#include "model/project/internal/Project.h"
#include "model/versions/internal/ApplySong.h"
#include "model/versions/internal/SongDiff.h"
#include "model/versions/internal/SongPieces.h"
#include "player/playback/internal/SongPlayer.h"

#include <string>
#include <vector>

namespace
{
using namespace phazite::test;

// How many songs each property is checked on, and how many edits make each: PHAZITE_RANDOM_SONGS sets the songs (a nightly
// run: 1000).
int getSongCount()
{
    const auto text = juce::SystemStats::getEnvironmentVariable ("PHAZITE_RANDOM_SONGS", {});
    return text.isNotEmpty() ? juce::jmax (1, text.getIntValue()) : 100;
}

// Whether a song's seed is to run: all are, but where PHAZITE_RANDOM_SEED names one, to make a failure's song again alone (with
// PHAZITE_RANDOM_SONGS as the run that failed had it).
bool isToRun (int seed)
{
    const auto only = juce::SystemStats::getEnvironmentVariable ("PHAZITE_RANDOM_SEED", {});
    return only.isEmpty() || only.getIntValue() == seed;
}

constexpr int editsPerSong = 40;

juce::String toText (const juce::ValueTree& song)
{
    juce::MemoryOutputStream text;
    phazite::writeProjectText (text, song);
    return text.toString();
}

// The first line two texts differ at, for a failure to show.
std::string findDifference (const juce::String& a, const juce::String& b)
{
    const auto linesA = juce::StringArray::fromLines (a), linesB = juce::StringArray::fromLines (b);

    for (int i = 0; i < juce::jmax (linesA.size(), linesB.size()); ++i)
        if (linesA[i] != linesB[i])
            return "line " + std::to_string (i + 1) + ": \"" + linesA[i].toStdString() + "\" against \"" + linesB[i].toStdString() + "\"";

    return {};
}

// What opening a song leaves out of it as it was edited, which names what is gone (SongIDs.h): the lanes of devices taken
// away, view state, which stay ignored while they are gone. Nothing else names what is gone: a device's curves go with it.
void leaveOutWhatNamesNothing (phazite::Song& song)
{
    // The items (the tracks, the master, their faders and devices) of the song whole, never of its live tree alone, which
    // holds less as the song's areas move beside it.
    std::set<std::uint64_t> items;
    findIDProblems (phazite::test::copyWholeSong (song), &items);

    // The lanes, through automation's functions by each track's ID (the master's too), read from what the song holds of it.
    auto channels = phazite::getTrackIDs (song);
    channels.push_back (phazite::getMasterID (song));

    for (const auto channel : channels)
    {
        // Each channel among the items found, so that the lanes are never all left out unseen: an empty list would have every
        // lane name nothing, and the comparison after this compare no lanes.
        INFO ("channel " << channel.getRaw() << " isn't among the song's items");
        REQUIRE (items.count (channel.getRaw()) == 1);

        const auto lanes = phazite::test::copyTrack (song, channel).getChildWithName (phazite::schema::LANES);

        for (const auto& lane : lanes)
            if (lane.hasType (phazite::schema::LANE) && items.count (phazite::readID (lane[phazite::schema::laneDevice])) == 0)
                phazite::removeLane (song, channel,
                                     { phazite::DeviceID::fromRaw (phazite::readID (lane[phazite::schema::laneDevice])),
                                       lane[phazite::schema::laneParameter].toString() });
    }
}

// What differences name, for a failure to show: "Bass: volume, 2 clips added; Song: tempo".
std::string describe (const std::vector<phazite::SongChange>& changes)
{
    juce::StringArray texts;

    for (const auto& change : changes)
        texts.add (change.name + ": " + change.what.joinIntoString (", "));

    return texts.joinIntoString ("; ").toStdString();
}

phazite::Song::Ptr makeRandomSong (juce::int64 seed, const juce::File& sounds, int edits = editsPerSong)
{
    auto song = phazite::createSong();
    RandomEdits (*song, seed, sounds).edit (edits);
    return song;
}
} // namespace

TEST_CASE ("Random songs: written as text, a song reads back and opens as the same song, which holds together")
{
    TemporaryFolder sounds;

    for (int i = 0; i < getSongCount(); ++i)
    {
        const auto seed = 20261114 + i;

        if (! isToRun (seed))
            continue;

        INFO ("seed " << seed);
        const auto song = makeRandomSong (seed, sounds.folder);

        // The lanes of what is gone, which opening it leaves out, left out first.
        leaveOutWhatNamesNothing (*song);
        const auto written = toText (phazite::test::copyWholeSong (*song));
        const auto xml = juce::parseXML (written);
        REQUIRE (xml != nullptr);
        const auto read = juce::ValueTree::fromXml (*xml);
        const auto again = toText (read);
        INFO ("read back: " << findDifference (written, again));
        CHECK (written == again);

        // Opened, as a project opens its song: nothing the model made changes as it opens.
        const auto opened = phazite::makeSong (read);
        REQUIRE (opened != nullptr);
        const auto openedText = toText (phazite::test::copyWholeSong (*opened));

        if (written != openedText)
        {
            const auto folder = getActualFolder().getChildFile ("random-songs");
            folder.createDirectory();
            folder.getChildFile (juce::String (seed) + " written.xml").replaceWithText (written);
            folder.getChildFile (juce::String (seed) + " opened.xml").replaceWithText (openedText);
        }

        INFO ("opened: " << findDifference (written, openedText));
        CHECK (written == openedText);
        checkSong (*opened);
    }
}

TEST_CASE ("Random songs: a song cut into a version's pieces and joined again is the same song")
{
    TemporaryFolder sounds;

    for (int i = 0; i < getSongCount(); ++i)
    {
        const auto seed = 20261214 + i;

        if (! isToRun (seed))
            continue;

        INFO ("seed " << seed);
        const auto song = makeRandomSong (seed, sounds.folder);

        // What only an undo needs, which the loader's checks leave out of a song joined as they do of one opened (SongPieces.h:
        // joinSong()), left out first.
        leaveOutWhatNamesNothing (*song);
        const auto pieces = phazite::splitSong (phazite::test::copyWholeSong (*song));
        const auto joined =
            phazite::test::toTree (phazite::joinSong (pieces.song,
                                                      [&pieces] (const juce::String& name) -> std::optional<juce::MemoryBlock>
                                                      {
                                                          if (const auto found = pieces.pieces.find (name); found != pieces.pieces.end())
                                                              return found->second;

                                                          return std::nullopt;
                                                      }));
        REQUIRE (joined.isValid());
        const auto written = toText (phazite::test::copyWholeSong (*song)), again = toText (joined);
        INFO ("joined: " << findDifference (written, again));
        CHECK (written == again);
    }
}

TEST_CASE ("Random songs: a song made like another, which went on from it, has no difference from it and its IDs each once")
{
    TemporaryFolder sounds;

    for (int i = 0; i < getSongCount(); ++i)
    {
        // B goes on from A with edits of its own; A is made like B, and the other way round, from B's own copy of A.
        const auto seed = 20261314 + i;

        if (! isToRun (seed))
            continue;

        INFO ("seed " << seed);
        const auto a = makeRandomSong (seed, sounds.folder);
        const auto b = phazite::makeSong (phazite::test::copyWholeSong (*a));
        RandomEdits (*b, seed + 1000000, sounds.folder).edit (editsPerSong / 2);
        const auto before = phazite::test::copyWholeSong (*a);

        // The changes between the two, each way, as values and as trees: the same (ChangesAlike.h).
        const auto stateOfA = phazite::getSongState (*a);
        phazite::test::checkChangesAlike (stateOfA, phazite::getSongState (*b));
        phazite::test::checkChangesAlike (phazite::getSongState (*b), stateOfA);

        phazite::makeSongLike (*a, phazite::test::copyWholeSong (*b));
        phazite::test::checkChangesAlike (stateOfA, phazite::getSongState (*a)); // A before and after, which share what didn't move
        const auto changes = phazite::findChanges (phazite::test::copyWholeSong (*b), phazite::test::copyWholeSong (*a));
        phazite::test::checkChangesAlike (phazite::getSongState (*b), phazite::getSongState (*a));

        // Worked out here, not as the failure is told: B is made like another song further down.
        const auto textsDiffer =
            changes.empty() ? std::string()
                            : findDifference (toText (phazite::test::copyWholeSong (*b)), toText (phazite::test::copyWholeSong (*a)));
        INFO ("A made like B: " << changes.size() << " differences left: " << describe (changes));
        INFO ("their texts differ first at " << textsDiffer);
        CHECK (changes.empty());
        checkIDs (*a);
        checkSong (*phazite::makeSong (phazite::test::copyWholeSong (*a)));

        phazite::makeSongLike (*b, before);
        const auto changesBack = phazite::findChanges (before, phazite::test::copyWholeSong (*b));
        phazite::test::checkChangesAlike (before, phazite::test::copyWholeSong (*b));
        INFO ("B made like A as it was: " << changesBack.size() << " differences left: " << describe (changesBack));
        CHECK (changesBack.empty());
        checkIDs (*b);
    }
}

TEST_CASE ("Random songs: each edit's plan, compiled from what the edit changed, plays as a whole compile of the song does")
{
    // Known bugs 124 and 145's review: a player keeps a track's notes and audio, a channel's devices' values and a curve from
    // plan to plan until the song says they changed (player/playback/internal/SongPlayer.h). A player that lives through
    // random edits, their undos and redos, and the whole song made like an earlier one (as a merge or a branch switch makes
    // it), compiled after each, against a fresh player's whole compile of the song then: the two plans play alike, and the
    // checks of what the first kept (on in the tests) find nothing stale. A tenth of the songs: each edit compiles twice.
    TemporaryFolder sounds, cache;

    for (int i = 0; i < juce::jmax (1, getSongCount() / 10); ++i)
    {
        const auto seed = 20261116 + i;

        if (! isToRun (seed))
            continue;

        INFO ("seed " << seed);
        auto song = phazite::createSong();
        song->setCacheFolder (cache.folder.getChildFile (juce::String (seed))); // for its frozen tracks' files and its renders
        RandomEdits edits (*song, seed, sounds.folder);
        edits.freezes = true;
        phazite::SongPlayer kept (*song);
        auto earlier = phazite::test::copyWholeSong (*song);

        for (int step = 0; step < editsPerSong; ++step)
        {
            INFO ("step " << step);
            const auto kind = edits.random.nextInt (10);

            if (kind == 0 && song->getHistory().canUndo())
            {
                phazite::undo (*song);
            }
            else if (kind == 1 && song->getHistory().canRedo())
            {
                phazite::redo (*song);
            }
            else if (kind == 2)
            {
                const auto now = phazite::test::copyWholeSong (*song);
                phazite::makeSongLike (*song, earlier);
                earlier = now;
            }
            else
            {
                const phazite::UndoStep change (*song, "Random Edit");
                edits.edit();
            }

            // The renders of the pitched clips made, as an export makes those that are missing, so that their audio plays and
            // is kept.
            phazite::renderMissingClipAudio (*song);

            const auto differences = describeKeptPlanDifferences (kept, *song);
            CHECK_MESSAGE (differences.isEmpty(), differences.joinIntoString ("\n").toStdString());
        }
    }
}
