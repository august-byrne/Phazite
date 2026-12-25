// SPDX-License-Identifier: AGPL-3.0-or-later
// The model's fuzzer: songs of a project made by long runs of random edits (RandomEdits.h: every kind the model has, the
// edits of notes, controllers' values and clips of alias groups among them), each one undo step, a share of them in a
// gesture committed or rolled back, with undos and redos among them; checked as they go. After every operation the song
// holds together (SongCheck.h, with the alias rule), the operation made one undo step at most, the plan of a player
// that keeps from plan to plan what didn't change plays as a fresh player's whole compile does (PlanCheck.h), and the
// versions' changes it made are the same found as values and as trees (ChangesAlike.h); and every so
// many operations: what the views were told covers what changed (ProjectContext::Listener::songChanged(): a clip whose notes
// changed was in a group of changed clips), every step since the project opened undoes and redoes exactly (UndoCheck.h's
// walk), the song made like the one the last interval left (as a version applied, a merge), that undone and done again,
// made the same as it outside its history (a branch switched to) and put back as a state of it (a version open put back),
// the kept player's plan checked after each, and the project saved and opened again is the same song, whole and as an
// undo step keeps it, and goes on from there.
// Each case's songs are its rounds, round r from its first seed plus r, as the file readers' fuzzer has them (Fuzzer.h):
// PHAZITE_FUZZ_TIMES runs each case's own count of songs that many times over (a nightly run: 30), and PHAZITE_FUZZ_ROUND
// runs that round's song alone. Each failure says the song's seed, the setting that runs it alone and the operation's
// number, which make it again.
#include "ApplyFromTree.h"
#include "ChangesAlike.h"
#include "Fuzzer.h"
#include "PiecesAlike.h"
#include "PlanCheck.h"
#include "RandomEdits.h"
#include "SongCheck.h"
#include "TestClips.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "model/arrangement/internal/ClipRenders.h"
#include "model/arrangement/internal/Clips.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/commands/internal/Undo.h"
#include "model/project/internal/ProjectContext.h"
#include "model/versions/internal/ApplySong.h"
#include "player/playback/internal/SongPlayer.h"

#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace
{
using namespace phazite::test;

constexpr int operationsPerSong = 200;
constexpr int operationsBetweenChecks = 25; // between the views' check, the plan's, the walk, and a save and reopening

// The rounds a case runs, [first, end): its own (from 0), PHAZITE_FUZZ_TIMES times over, or the one PHAZITE_FUZZ_ROUND
// names alone. A song of hundreds of edits, each checked, costs as much as thousands of the readers' rounds of one damaged
// file (a song 6 to 9 s in a Debug build), so a case's own count is a song or three.
struct Rounds
{
    int first = 0, end = 0;
};

Rounds getSongRounds (int own)
{
    if (const auto only = juce::SystemStats::getEnvironmentVariable ("PHAZITE_FUZZ_ROUND", {}); only.isNotEmpty())
        return { only.getIntValue(), only.getIntValue() + 1 };

    return { 0, fuzz::getRounds (own) };
}

// What the views were told since it was last taken: every group of changes, joined.
struct Told final : phazite::ProjectContext::Listener
{
    explicit Told (phazite::ProjectContext& c)
        : context (c)
    {
        context.addListener (this);
    }

    ~Told() override { context.removeListener (this); }

    void projectChanged() override {}

    void songChanged (const phazite::SongChanges& changes) override
    {
        clips = clips || changes.clips;
        anyClip = anyClip || changes.changedClips.any;

        for (const auto clip : changes.changedClips.named)
            named.insert (clip);
    }

    bool mayInclude (phazite::ClipID clip) const { return clips && (anyClip || named.count (clip) > 0); }

    void forget()
    {
        clips = anyClip = false;
        named.clear();
    }

    phazite::ProjectContext& context;
    bool clips = false, anyClip = false;
    std::set<phazite::ClipID> named;
};

// Every MIDI clip's notes, described in full (TestClips.h), by the clip.
std::map<phazite::ClipID, juce::String> describeAllNotes (const phazite::Song& song)
{
    std::map<phazite::ClipID, juce::String> notes;

    for (const auto& clip : phazite::getClipPlacements (song))
        if (! clip.isAudio())
            notes[clip.id] = describeClipNotes (song, clip.id);

    return notes;
}

// The song as an edit left it holds together (SongCheck.h), but for what it keeps while open (copyAsOpened()); what it holds
// beside its tree (its clips' notes as values) is kept with its tree (checkValues()); and what finds its items by their IDs
// holds what it does.
void checkEditedSong (const phazite::Song& song)
{
    checkSong (*copyAsOpened (song));
    checkValues (song);
    CHECK (phazite::test::holdsExactTrackOrder (song));
}

// One song's run: its operations, each from the seed, checked as they go.
struct Run
{
    explicit Run (juce::int64 s, double far = 0.0, bool alone = false, bool routing = false)
        : seed (s),
          farOut (far),
          oneAreaAlone (alone),
          routes (routing),
          random (s)
    {
        startSegment();
    }

    phazite::Song& getSong() const { return *phazite::findSong (song.context); }

    // From the project as it opened (or began): the edits drawn from a seed of the segment's own, the undo check following
    // every step from here, the player that compiles from what changed, and what the views were told from now.
    void startSegment()
    {
        auto& now = getSong();
        edits = std::make_unique<RandomEdits> (now, seed * 1000 + segment, song.getSoundsFolder());
        edits->farOut = farOut;
        edits->editsOneAreaAlone = oneAreaAlone;
        edits->routes = routes;
        undoCheck = std::make_unique<UndoCheck> (now);
        player = std::make_unique<phazite::SongPlayer> (now);
        player->compile (44100.0, 512, std::nullopt);
        phazite::test::dispatchPendingMessages();
        told.forget();
        notes = describeAllNotes (now);
        earlier = phazite::test::copyWholeSong (now);
        ++segment;
    }

    // The plan of the player that keeps what didn't change from plan to plan, compiled after what was just done, against a
    // fresh player's whole compile of the song as it is now: the two play alike (PlanCheck.h).
    void checkPlan (const char* after)
    {
        const auto differences = describeKeptPlanDifferences (*player, getSong());
        CHECK_MESSAGE (differences.isEmpty(), "after " << after << ": " << differences.joinIntoString ("\n").toStdString());
    }

    int getDepth() const { return getSong().getHistory().getUndoNames().size(); }

    // One operation: an edit as a step of its own; a gesture of one to three edits, committed or rolled back; an undo; or a
    // redo. Then the song holds together, and the views are told as a turn of the message loop tells them.
    void operate (int number)
    {
        auto& now = getSong();
        const auto stateBefore = phazite::getSongState (now); // what the versions' changes are compared from (below)
        const auto which = random.nextInt (100);
        drawn.clear();
        INFO ("what the operation was (an edit by its kind in RandomEdits.cpp):" << drawn);
        const auto depthBefore = getDepth();

        if (which < 8)
        {
            drawn = " an undo";
            phazite::undo (now);
        }
        else if (which < 14)
        {
            drawn = " a redo";
            phazite::redo (now);
        }
        else if (which < 26)
        {
            const auto count = 1 + random.nextInt (3);
            const auto rolledBack = random.nextBool();
            const auto before = rolledBack ? writeSong (now, SongPart::undoableWithoutSwitches) : juce::String();
            phazite::Gesture gesture (now, "Random Drag");

            for (int i = 0; i < count; ++i)
            {
                edits->edit();
                drawn += " " + std::to_string (edits->lastKind);
                phazite::test::dispatchPendingMessages(); // the drag's steps come over several events
            }

            if (rolledBack)
            {
                gesture.rollBack();
                drawn += ", in a gesture rolled back";
                const auto after = writeSong (now, SongPart::undoableWithoutSwitches);
                CHECK_MESSAGE (after == before, "a gesture rolled back left the song changed: "
                                                    << describeSongDifferences (before, after).joinIntoString ("; ").toStdString());
                CHECK (getDepth() == depthBefore);
            }
            else
            {
                gesture.commit();
                drawn += ", in a gesture";
                CHECK (getDepth() - depthBefore <= 1);
            }
        }
        else
        {
            {
                const phazite::UndoStep step (now, "Random Edit");
                edits->edit();
                drawn = " " + std::to_string (edits->lastKind);
            }

            CHECK (getDepth() - depthBefore <= 1);
        }

        // The renders of the pitched clips made, as an export makes those that are missing, so that what plays of them is
        // the same for every plan compiled (RandomSongTests.cpp does so too).
        phazite::renderMissingClipAudio (now);
        phazite::test::dispatchPendingMessages();
        checkEditedSong (now);
        checkPlan ("the operation");

        // The changes the operation made, each way, as values (the two states share what it didn't touch) and as trees: the
        // same (ChangesAlike.h).
        const auto stateAfter = phazite::getSongState (now);
        checkChangesAlike (stateBefore, stateAfter);
        checkChangesAlike (stateAfter, stateBefore);

        // Its pieces as a version keeps them, cut from its state with what the split after the last operation kept, and cold:
        // those a second writer cuts of its tree (PiecesAlike.h).
        checkPiecesAlike (stateAfter, {}, &splitMemory);

        if ((number + 1) % operationsBetweenChecks == 0)
            checkAtInterval();
    }

    // What the views were told, a plan, the undo walk, and the project saved and opened again.
    void checkAtInterval()
    {
        auto& now = getSong();

        // A clip whose notes changed since the last time, or that came or went, was in a group of changed clips the views
        // were told of.
        const auto notesNow = describeAllNotes (now);
        std::set<phazite::ClipID> clips;

        for (const auto& entry : notes)
            clips.insert (entry.first);

        for (const auto& entry : notesNow)
            clips.insert (entry.first);

        for (const auto clip : clips)
        {
            const auto before = std::as_const (notes).find (clip);
            const auto after = notesNow.find (clip);

            if (before != notes.end() && after != notesNow.end() && before->second == after->second)
                continue;

            CHECK_MESSAGE (told.mayInclude (clip), "clip " << clip.getRaw() << " changed, and the views weren't told it did");
        }

        // Every step since the project opened, back and forth.
        undoCheck->walkBackAndForth();
        checkPlan ("the walk back and forth");

        // The whole song made like the one of the last interval, as a merge or a version applied makes it, in a step; that
        // step undone and the song put back whole as a state of it taken before (as a version open is put back); the step
        // done again; and the song made the same as that one outside its history, as a switch to another branch makes it:
        // the player that keeps parts follows each.
        const auto state = phazite::getSongState (now);
        const auto depth = getDepth();

        // The changes since the last interval, each way, of states that share nothing, as values and as trees: the same.
        checkChangesAlike (phazite::readSongTree (earlier), state);
        checkChangesAlike (state, phazite::readSongTree (earlier));
        checkPiecesAlike (state, phazite::test::makeParameterValues (state), nullptr, phazite::test::PiecesJoined::too);

        {
            const phazite::UndoStep step (now, "Apply Version");
            phazite::makeSongLike (now, earlier);
        }

        checkPlan ("a version applied");

        if (getDepth() > depth) // a step made: the song differed from the earlier one
        {
            phazite::undo (now);
            checkPlan ("a version applied, undone");
            phazite::makeSongAsCopied (now, state);
            checkPlan ("the song put back as it was");
            phazite::redo (now);
            checkPlan ("a version applied, done again");
        }
        phazite::makeSongTheSame (now, earlier);
        checkPlan ("another branch switched to");
        earlier = phazite::test::copyWholeSong (now);

        // Saved and opened again: the same song.
        const auto asOpened = copyAsOpened (now);
        const auto whole = writeSong (*asOpened, SongPart::whole);
        const auto undoable = writeSong (*asOpened, SongPart::undoable);
        undoCheck.reset();
        player.reset();
        edits.reset();
        song.reopen();
        auto& opened = getSong();
        const auto wholeOpened = writeSong (opened, SongPart::whole);
        CHECK_MESSAGE (wholeOpened == whole, "saved and opened again, the song differs: "
                                                 << describeSongDifferences (whole, wholeOpened).joinIntoString ("; ").toStdString());
        CHECK (writeSong (opened, SongPart::undoable) == undoable);
        checkSong (opened);
        startSegment();
    }

    const juce::int64 seed;
    const double farOut;     // where the edits draw their beats from (RandomEdits.h)
    const bool oneAreaAlone; // whether the edits that change one area of the song's values alone are drawn too
    const bool routes;       // whether those of where the sound goes are
    juce::Random random;
    TestSong song;
    Told told { song.context };
    std::unique_ptr<RandomEdits> edits;
    std::unique_ptr<UndoCheck> undoCheck;
    std::unique_ptr<phazite::SongPlayer> player;
    std::map<phazite::ClipID, juce::String> notes;
    std::string drawn;                // what the operation in progress was, for a failure to say
    juce::ValueTree earlier;          // the song whole as the last interval left it, which the next makes the song like
    phazite::SplitMemory splitMemory; // what the split of the song after the operation before kept
    int segment = 0;
};

// A case's songs, one for each of its rounds (getSongRounds()): each round's seed its first seed plus the round, its
// operations checked as they go, then every step walked back and forth. Each failure names the seed, the round's setting
// and the operation.
void runSongs (juce::int64 firstSeed, int ownRounds, const std::string& kind, double farOut = 0.0, bool oneAreaAlone = false,
               bool routes = false)
{
    const auto rounds = getSongRounds (ownRounds);

    for (int round = rounds.first; round < rounds.end; ++round)
    {
        const auto seed = firstSeed + round;
        Run run (seed, farOut, oneAreaAlone, routes);

        for (int number = 0; number < operationsPerSong; ++number)
        {
            INFO ("seed " << seed << kind << " (PHAZITE_FUZZ_ROUND=" << round << " runs it alone), operation " << number);
            run.operate (number);
        }

        INFO ("seed " << seed << kind << " (PHAZITE_FUZZ_ROUND=" << round << " runs it alone), at the end");
        run.undoCheck->walkBackAndForth();
    }
}
} // namespace

TEST_CASE ("The model's fuzzer: random edits, gestures, undos and redos keep a project's song whole, its plans and undo steps exact, "
           "the views told, and its file the same song")
{
    const auto started = juce::Time::getMillisecondCounterHiRes();
    runSongs (20261121, 3, "");
    MESSAGE ("The model's fuzzer took " << juce::roundToInt ((juce::Time::getMillisecondCounterHiRes() - started) / 1000.0) << " s");
}

TEST_CASE ("The model's fuzzer far out: edits made around the last beat a song holds and past it leave values the song holds, "
           "which its file keeps (known bug 247)")
{
    // Each beat an edit draws afresh from 999,990 on, a few dozen beats past schema::maxBeats at most: every value an edit
    // leaves is one the song's state read back from its own file's form holds (checkSong()), and the project saved and opened
    // again is the same song (checkAtInterval()).
    runSongs (20261124, 1, " far out", phazite::schema::maxBeats - 10.0);
}

TEST_CASE ("The model's fuzzer one area at a time: a plan kept from what an edit of one area of the song's values alone changed plays "
           "as a whole compile does")
{
    // The edits that change one area alone among the others (RandomEdits::editsOneAreaAlone: a send's level, a macro, a
    // modulator's parameter, a device's value, a chain's mute, a track's mute, an automation point, a section, a tempo, a
    // chord, a note, a clip's mute, a track's name...): what a player keeps of the plan before is kept with the values it was
    // compiled from (player/playback/internal/SongPlayer.h), so that an edit of an area a part reads makes the part again
    // however little else it changes, which the plan after each operation shows.
    runSongs (20261201, 1, " one area at a time", 0.0, true);
}

TEST_CASE ("The model's fuzzer: where the sound goes edited at random, sends from any channel to any other, outputs, none, folders and "
           "solos, never leaves a loop, and what plays follows")
{
    // RandomEdits::editRouting(): each the model refuses, or lets go of what closes the loop (SoundLoops.h), which the check of
    // the song after each operation (SongCheck.cpp) and the plan compared with a fresh one show.
    runSongs (20261222, 1, " routing", 0.0, false, true);
}
