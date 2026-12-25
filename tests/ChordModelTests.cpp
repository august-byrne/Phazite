// SPDX-License-Identifier: AGPL-3.0-or-later
// The chord lane as the UI reaches it (src/model/chords/ChordModel.h): its chords and keys, progressions laid over the
// song, each edit one undo step, chords that go with the song's time, Delete All Chords, where a progression goes, the
// lane saved and read back, and a progression written out for the previewer.
#include "SongCheck.h"
#include "TestClips.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSongTrees.h"
#include "UndoCheck.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Arrangement.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/chords/ChordModel.h"
#include "model/chords/Progressions.h"
#include "model/chords/internal/Chords.h"
#include "model/commands/internal/Undo.h"
#include "model/notes/internal/Notes.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"

#include <functional>

namespace
{
using phazite::ChordType;
using phazite::Key;
using phazite::Numeral;
using phazite::Scale;

phazite::BeatPosition beat (double beats)
{
    return phazite::BeatPosition::fromBeats (beats);
}

phazite::BeatRange beats (double start, double end)
{
    return { beat (start), beat (end) };
}

const phazite::Progression& getProgression (const char* id)
{
    const auto* progression = phazite::findProgression (id);
    INFO (id);
    REQUIRE (progression != nullptr);
    return *progression;
}

// An open project in 4/4 with one empty track.
struct Song
{
    Song() { setSong (context, song.get()); }
    ~Song() { setSong (context, nullptr); }

    juce::String names() const
    {
        juce::StringArray all;

        for (const auto& chord : phazite::getLaneChords (context))
            all.add (chord.name);

        return all.joinIntoString (" ");
    }

    // Each chord's start and end, in beats.
    juce::String places() const
    {
        juce::StringArray all;

        for (const auto& chord : phazite::getLaneChords (context))
            all.add (juce::String (juce::roundToInt (chord.range.getStart().inBeats())) + "-"
                     + juce::String (juce::roundToInt (chord.range.getEnd().inBeats())));

        return all.joinIntoString (" ");
    }

    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    void undo() { phazite::undo (*song); }

    phazite::Song& getSong() const { return *song; }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
};
} // namespace

TEST_CASE ("The chord lane: empty, in the new project's key, until chords go on it")
{
    Song song;
    CHECK (phazite::getLaneChords (song.context).empty());
    CHECK_FALSE (phazite::hasLaneChords (song.context));

    const auto keys = phazite::getLaneKeyChanges (song.context);
    REQUIRE (keys.size() == 1);
    CHECK (keys[0].start == beat (0.0));
    CHECK (keys[0].key == Key {});

    // A new project's key is the lane's until a key is chosen; nothing is written by reading.
    phazite::setLastKey (song.getSong(), { 7, Scale::major });
    CHECK (phazite::getLaneKeyAt (song.context, beat (10.0)) == Key { 7, Scale::major });
    CHECK_FALSE (phazite::hasChordLane (song.getSong()));
}

TEST_CASE ("The chord lane: a progression laid over a range, repeated or cut to fit it, as one undo step")
{
    Song song;
    phazite::applyProgression (song.context, getProgression ("popAnthem"), beats (0.0, 16.0));
    CHECK (song.names() == juce::String ("C G Am F"));
    CHECK (song.places() == juce::String ("0-4 4-8 8-12 12-16"));
    CHECK (song.describeUndo() == juce::String ("Undo Apply Chord Progression"));

    const auto chords = phazite::getLaneChords (song.context);
    CHECK (chords[2].numeral == Numeral { 6, 0, ChordType::minor, 0 });
    CHECK (chords[2].pitchClasses == std::vector<int> { 9, 0, 4 });

    song.undo();
    CHECK (song.names().isEmpty());

    // Twice over a longer range; cut over a shorter one; in place of what was there, and around a range inside a chord.
    phazite::applyProgression (song.context, getProgression ("popAnthem"), beats (0.0, 32.0));
    CHECK (song.names() == juce::String ("C G Am F C G Am F"));

    phazite::applyProgression (song.context, getProgression ("twoDarkChords"), beats (4.0, 14.0));
    CHECK (song.names() == juce::String ("C Am F F C G Am F"));
    CHECK (song.places() == juce::String ("0-4 4-12 12-14 14-16 16-20 20-24 24-28 28-32"));

    // A minor progression in a major key plays in its relative minor, and its chords are numerals in the lane's key.
    phazite::applyProgression (song.context, getProgression ("epicMinor"), beats (0.0, 16.0));
    CHECK (song.names().startsWith ("Am F C G"));
    CHECK (phazite::getLaneChords (song.context)[0].numeral == Numeral { 6, 0, ChordType::minor, 0 });
}

TEST_CASE ("The chord lane: chords added, changed, resized and deleted, each one undo step")
{
    Song song;
    phazite::addLaneChord (song.context, beats (0.0, 16.0), { 1, 0, ChordType::major, 0 });
    CHECK (song.describeUndo() == juce::String ("Undo Add Chord"));

    // A chord added inside another splits it.
    phazite::addLaneChord (song.context, beats (4.0, 8.0), { 4, 0, ChordType::major, 0 });
    CHECK (song.names() == juce::String ("C F C"));
    CHECK (song.places() == juce::String ("0-4 4-8 8-16"));

    phazite::changeLaneChord (song.context, beat (4.0), { 2, 0, ChordType::minorSeventh, 0 });
    CHECK (song.names() == juce::String ("C Dm7 C"));
    CHECK (song.describeUndo() == juce::String ("Undo Change Chord"));

    // Growing over the next chord cuts it; shrinking leaves a gap.
    phazite::setLaneChordEnd (song.context, beat (4.0), beat (10.0));
    CHECK (song.places() == juce::String ("0-4 4-10 10-16"));
    CHECK (song.describeUndo() == juce::String ("Undo Change Chord Length"));
    song.undo();
    CHECK (song.places() == juce::String ("0-4 4-8 8-16"));

    phazite::setLaneChordEnd (song.context, beat (0.0), beat (2.0));
    CHECK (song.places() == juce::String ("0-2 4-8 8-16"));

    phazite::deleteLaneChord (song.context, beat (4.0));
    CHECK (song.names() == juce::String ("C C"));
    CHECK (song.describeUndo() == juce::String ("Undo Delete Chord"));

    // Beats where no chord starts change nothing.
    phazite::deleteLaneChord (song.context, beat (5.0));
    phazite::changeLaneChord (song.context, beat (5.0), {});
    phazite::moveLaneChord (song.context, beat (5.0), beat (6.0));
    CHECK (song.describeUndo() == juce::String ("Undo Delete Chord"));

    // Moved, as long as it is, into the one after it, which is cut; copied, over its own end; and where it is already, or
    // before the song's start.
    phazite::moveLaneChord (song.context, beat (0.0), beat (7.0));
    CHECK (song.places() == juce::String ("7-9 9-16"));
    CHECK (song.describeUndo() == juce::String ("Undo Move Chord"));
    phazite::copyLaneChord (song.context, beat (9.0), beat (12.0));
    CHECK (song.places() == juce::String ("7-9 9-12 12-19"));
    CHECK (song.describeUndo() == juce::String ("Undo Copy Chord"));
    song.undo();
    song.undo();
    CHECK (song.places() == juce::String ("0-2 8-16"));
    phazite::moveLaneChord (song.context, beat (0.0), beat (0.0));
    phazite::moveLaneChord (song.context, beat (0.0), beat (-3.0));
    CHECK (song.places() == juce::String ("0-2 8-16"));
    CHECK (song.describeUndo() == juce::String ("Undo Delete Chord"));

    // The chords the key offers: its scale's seven, then borrowed ones and dominants, each once.
    const auto choices = phazite::getChordChoices (song.context, beat (0.0));
    REQUIRE (choices.size() == 15);
    CHECK (choices[6] == Numeral { 7, 0, ChordType::diminished, 0 });
    CHECK (choices[7] == Numeral { 4, 0, ChordType::minor, 0 });
    CHECK (choices[8] == Numeral { 7, -1, ChordType::major, 0 });
}

TEST_CASE ("The chord lane: the chords follow the key, and key changes along the song")
{
    Song song;
    phazite::applyProgression (song.context, getProgression ("popAnthem"), beats (0.0, 32.0));

    phazite::setLaneKey (song.context, beat (0.0), { 9, Scale::major });
    CHECK (song.names() == juce::String ("A E F#m D A E F#m D"));
    CHECK (song.describeUndo() == juce::String ("Undo Change Key"));

    // A key change from bar 5: the chords after it are in that key.
    phazite::setLaneKey (song.context, beat (16.0), { 5, Scale::major });
    CHECK (song.names() == juce::String ("A E F#m D F C Dm Bb"));

    const auto changes = phazite::getLaneKeyChanges (song.context);
    REQUIRE (changes.size() == 2);
    CHECK (changes[1].start == beat (16.0));
    CHECK (phazite::getLaneKeyAt (song.context, beat (15.0)) == Key { 9, Scale::major });
    CHECK (phazite::getLaneKeyAt (song.context, beat (16.0)) == Key { 5, Scale::major });

    phazite::removeLaneKeyChange (song.context, beat (16.0));
    CHECK (song.names() == juce::String ("A E F#m D A E F#m D"));
    CHECK (song.describeUndo() == juce::String ("Undo Delete Key Change"));

    // The key at the song's start stays.
    phazite::removeLaneKeyChange (song.context, beat (0.0));
    CHECK (phazite::getLaneKeyChanges (song.context).size() == 1);
    CHECK (song.describeUndo() == juce::String ("Undo Delete Key Change"));
}

TEST_CASE ("The chord lane: chords go with the song's time, as sections do")
{
    Song song;
    phazite::applyProgression (song.context, getProgression ("popAnthem"), beats (0.0, 16.0));
    phazite::setLaneKey (song.context, beat (8.0), { 2, Scale::major });

    // Inserted time moves what is after it and lengthens a chord it falls inside; the key change moves too.
    phazite::insertTime (song.getSong(), beat (6.0), phazite::BeatDuration::fromBeats (4.0));
    CHECK (song.places() == juce::String ("0-4 4-12 12-16 16-20"));
    CHECK (phazite::getLaneKeyChanges (song.context)[1].start == beat (12.0));

    // Removed time takes the chords inside it away and shortens those that reach into it.
    phazite::removeTime (song.getSong(), beats (6.0, 10.0));
    CHECK (song.places() == juce::String ("0-4 4-8 8-12 12-16"));
    CHECK (phazite::getLaneKeyChanges (song.context)[1].start == beat (8.0));

    // A moved range takes its chords along, cut at its edges, and those it passes move the other way; key changes stay.
    phazite::setLaneKey (song.context, beat (8.0), { 0, Scale::major });
    phazite::moveTime (song.getSong(), beats (0.0, 4.0), beat (12.0));
    CHECK (song.names() == juce::String ("G Am C F"));
    CHECK (song.places() == juce::String ("0-4 4-8 8-12 12-16"));

    // A copied range: its chords at the destination, after room is made for them.
    phazite::copyTime (song.getSong(), beats (0.0, 8.0), beat (16.0), false);
    CHECK (song.names() == juce::String ("G Am C F G Am"));
    CHECK (song.places() == juce::String ("0-4 4-8 8-12 12-16 16-20 20-24"));

    // The time line reaches the end of the last chord.
    CHECK (phazite::getTimelineEnd (song.context) >= beat (24.0));
}

TEST_CASE ("Removed time keeps one key change where it was, the last in it, as removed time keeps the tempo's last")
{
    // Every key change in the range went to its start and none was removed, so that two lay on one beat, and which held
    // depended on the order they were made in (known bug 49).
    Song song;
    phazite::setLaneKey (song.context, beat (4.0), { 2, Scale::major });  // D, before the range
    phazite::setLaneKey (song.context, beat (12.0), { 7, Scale::major }); // G, made first
    phazite::setLaneKey (song.context, beat (10.0), { 5, Scale::minor }); // F minor, made later, earlier in the range
    phazite::setLaneKey (song.context, beat (20.0), { 0, Scale::major }); // C, after the range
    REQUIRE (phazite::getLaneKeyChanges (song.context).size() == 5);
    song.getSong().getHistory().clear();
    phazite::test::UndoCheck undo (song.getSong());

    undo.check ("Remove Time",
                [&]
                {
                    const phazite::UndoStep step (song.getSong(), "Remove Time");
                    phazite::removeTime (song.getSong(), beats (8.0, 16.0));
                });

    // What played as the range ended (G) plays from its start; the others in it are gone; the one after it moved back.
    const auto keys = phazite::getLaneKeyChanges (song.context);
    REQUIRE (keys.size() == 4);
    CHECK (keys[1].start == beat (4.0));
    CHECK (keys[2].start == beat (8.0));
    CHECK (keys[2].key == Key { 7, Scale::major });
    CHECK (keys[3].start == beat (12.0));
    CHECK (keys[3].key == Key { 0, Scale::major });

    // From the song's start, one at its end takes the song's start: its key is the song's.
    undo.check ("Remove Time from the start",
                [&]
                {
                    const phazite::UndoStep step (song.getSong(), "Remove Time");
                    phazite::removeTime (song.getSong(), beats (0.0, 8.0));
                });
    const auto fromStart = phazite::getLaneKeyChanges (song.context);
    REQUIRE (fromStart.size() == 2);
    CHECK (fromStart[0].start == beat (0.0));
    CHECK (fromStart[0].key == Key { 7, Scale::major });
    CHECK (fromStart[1].start == beat (4.0));
    undo.walkBackAndForth();
}

TEST_CASE ("Delete All Chords takes every chord and the key changes after the song's start away, as one undo step")
{
    // The owner, 2026-11-07: the playlist shows the chord lane only while the song has chords, so they go all at once.
    Song song;
    CHECK_FALSE (phazite::hasLaneChords (song.context));
    phazite::deleteAllLaneChords (song.context); // nothing to delete: no undo step
    CHECK_FALSE (song.getSong().getHistory().canUndo());

    phazite::setLaneKey (song.context, beat (0.0), { 2, Scale::minor });
    phazite::applyProgression (song.context, getProgression ("popAnthem"), beats (0.0, 16.0));
    phazite::setLaneKey (song.context, beat (8.0), { 4, Scale::major });
    REQUIRE (phazite::hasLaneChords (song.context));
    REQUIRE (phazite::getLaneKeyChanges (song.context).size() == 2);
    const auto chordsBefore = song.names();

    phazite::deleteAllLaneChords (song.context);
    CHECK (song.describeUndo() == juce::String ("Undo Delete All Chords"));
    CHECK_FALSE (phazite::hasLaneChords (song.context));
    const auto keys = phazite::getLaneKeyChanges (song.context);
    REQUIRE (keys.size() == 1); // the song's key stays
    CHECK (keys.front().key == phazite::Key { 2, Scale::minor });

    song.undo();
    CHECK (song.names() == chordsBefore);
    CHECK (phazite::getLaneKeyChanges (song.context).size() == 2);
}

TEST_CASE ("A progression goes where the selection says: a time range, or sections")
{
    Song song;
    CHECK_FALSE (phazite::getSelectedSectionsRange (song.context).has_value());
    CHECK_FALSE (phazite::getSelectedTimeRange (song.context).has_value());

    const auto section = phazite::insertSection (song.getSong(), phazite::BeatPosition::fromBeats (8.0),
                                                 { .name = "Verse", .length = phazite::BeatDuration::fromBeats (8.0) });
    REQUIRE (section.isValid());
    phazite::getSelection (song.context).selectOnly (section);
    CHECK (phazite::getSelectedSectionsRange (song.context) == beats (8.0, 16.0));

    song.context.getSongRange().set (beats (12.0, 14.0), { phazite::getTrackIDs (song.getSong())[0] });
    CHECK (phazite::getSelectedTimeRange (song.context) == beats (12.0, 14.0));
}

TEST_CASE ("The chord lane is saved, and read back the same")
{
    Song song;
    phazite::setLaneKey (song.context, beat (0.0), { 2, Scale::minor });
    phazite::applyProgression (song.context, getProgression ("canon"), beats (0.0, 32.0));
    phazite::addLaneChord (song.context, beats (32.0, 36.0), { 4, -1, ChordType::majorSeventh, 2 });

    const auto namesBefore = song.names();
    const auto placesBefore = song.places();

    // As saved (the song whole, as its file holds it): the chords' numerals by name, and the key by name.
    const auto lane = phazite::test::copyWholeSong (song.getSong()).getChildWithName (phazite::schema::CHORDLANE);
    REQUIRE (lane.isValid());
    const auto key = lane.getChildWithName (phazite::schema::CHORDKEY);
    CHECK (key[phazite::schema::keyScale].toString() == juce::String ("minor"));
    CHECK ((int) key[phazite::schema::keyRoot] == 2);

    auto last = juce::ValueTree();

    for (auto child : lane)
        if (child.hasType (phazite::schema::CHORD) && (double) child[phazite::schema::chordStart] > 31.0)
            last = child;

    REQUIRE (last.isValid());
    CHECK (last[phazite::schema::chordType].toString() == juce::String ("majorSeventh"));
    CHECK ((int) last[phazite::schema::chordAccidental] == -1);
    CHECK ((int) last[phazite::schema::chordInversion] == 2);

    // A copy of the song, made from its state as a project opens one, reads the same chords.
    const phazite::test::TemporaryFolder temp;
    auto copy = phazite::makeSong (phazite::test::copyWholeSong (song.getSong()), temp.folder.getChildFile ("Copy.phazite"));
    REQUIRE (copy != nullptr);
    phazite::ProjectContext other { phazite::test::getEngineContext() };
    setSong (other, copy.get());

    juce::StringArray names, places;

    for (const auto& chord : phazite::getLaneChords (other))
    {
        names.add (chord.name);
        places.add (juce::String (juce::roundToInt (chord.range.getStart().inBeats())) + "-"
                    + juce::String (juce::roundToInt (chord.range.getEnd().inBeats())));
    }

    CHECK (names.joinIntoString (" ") == namesBefore);
    CHECK (places.joinIntoString (" ") == placesBefore);
    setSong (other, nullptr);
}

TEST_CASE ("A progression written out for the previewer: held chords with their roots, as long as the progression")
{
    Song song;
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Preview.mid");
    REQUIRE (phazite::writeProgressionPreview (song.context, getProgression ("popAnthem"), beat (0.0), file));

    juce::FileInputStream stream (file);
    juce::MidiFile midi;
    REQUIRE (midi.readFrom (stream));
    REQUIRE (midi.getNumTracks() == 1);

    const auto ticks = (double) midi.getTimeFormat();
    auto noteOns = 0;
    auto lastOff = 0.0;

    for (const auto* event : *midi.getTrack (0))
    {
        if (event->message.isNoteOn())
            ++noteOns;
        else if (event->message.isNoteOff())
            lastOff = std::max (lastOff, event->message.getTimeStamp() / ticks);
    }

    CHECK (noteOns == 16); // four chords of three notes, and four roots
    CHECK (lastOff == doctest::Approx (16.0));
    CHECK (phazite::getProgressionLength (song.context, getProgression ("popAnthem"), beat (0.0)).inBeats() == doctest::Approx (16.0));
    CHECK (phazite::getProgressionLength (song.context, getProgression ("twelveBarBlues"), beat (0.0)).inBeats() == doctest::Approx (48.0));
}

TEST_CASE ("Every edit of the chord lane is one exact undo step, and the walk back through them all and forth gives each song again")
{
    // The lane's insides (model/chords/internal/Chords.h), each in a step as a command holds it, then the edits as the UI
    // reaches them (ChordModel.h), each a step of its own; on a song with a clip of notes, which none of them moves.
    Song song;
    auto& model = song.getSong();
    const auto track = phazite::getTrackIDs (model)[0];
    const auto clip = phazite::test::addMidiClip (model, track, beats (0.0, 8.0));
    phazite::test::addMidiNote (model, clip, 60, beat (0.0), phazite::BeatDuration::fromBeats (1.0));
    phazite::test::addMidiNote (model, clip, 64, beat (4.0), phazite::BeatDuration::fromBeats (1.0));
    model.getHistory().clear();
    phazite::test::UndoCheck undo (model);

    const auto inStep = [&undo, &model] (const char* name, const std::function<void()>& edit)
    {
        undo.check (name,
                    [&]
                    {
                        const phazite::UndoStep step (model, name);
                        edit();
                    });
    };

    inStep ("Put Progression", [&] { phazite::putProgression (model, getProgression ("popAnthem"), beats (0.0, 32.0)); });
    inStep ("Put Chord", [&] { phazite::putLaneChord (model, beats (4.0, 6.0), { 2, 0, ChordType::minor, 0 }); });
    inStep ("Set Numeral", [&] { phazite::setLaneChordNumeral (model, beat (4.0), { 5, 0, ChordType::dominantSeventh, 1 }); });
    inStep ("Set Chord End", [&] { phazite::setLaneChordEnd (model, beat (4.0), beat (10.0)); });
    inStep ("Remove Chord", [&] { phazite::removeLaneChord (model, beat (0.0)); });
    inStep ("Move Lane Chord", [&] { phazite::moveLaneChord (model, beat (4.0), beat (21.0)); });
    inStep ("Copy Lane Chord", [&] { phazite::moveLaneChord (model, beat (21.0), beat (3.0), true); });
    inStep ("Clear Range", [&] { phazite::clearLaneRange (model, beats (13.0, 15.0)); });
    inStep ("Set Key", [&] { phazite::setLaneKey (model, beat (16.0), { 5, Scale::major }); });
    inStep ("Set Song Key", [&] { phazite::setLaneKey (model, beat (0.0), { 2, Scale::minor }); });
    inStep ("Delete Key Change", [&] { phazite::removeLaneKeyChange (model, beat (16.0)); });
    inStep ("Set Key Again", [&] { phazite::setLaneKey (model, beat (8.0), { 9, Scale::minor }); });
    inStep ("Insert Lane Time", [&] { phazite::insertLaneTime (model, beat (6.0), phazite::BeatDuration::fromBeats (4.0)); });
    inStep ("Remove Lane Time", [&] { phazite::removeLaneTime (model, beats (2.0, 5.0)); });
    inStep ("Move Lane Time", [&] { phazite::moveLaneTime (model, beats (0.0, 8.0), beat (20.0)); });
    inStep ("Copy Lane Chords",
            [&]
            {
                const auto copy = phazite::copyLaneChords (model, beats (8.0, 16.0));
                phazite::pasteLaneChords (model, copy, beat (32.0));
            });

    undo.check ("Add Chord", [&] { phazite::addLaneChord (song.context, beats (40.0, 44.0), { 4, 0, ChordType::majorSeventh, 0 }); });
    undo.check ("Change Chord", [&] { phazite::changeLaneChord (song.context, beat (40.0), { 6, 0, ChordType::minorSeventh, 2 }); });
    undo.check ("Change Chord Length", [&] { phazite::setLaneChordEnd (song.context, beat (40.0), beat (42.0)); });
    undo.check ("Copy Chord", [&] { phazite::copyLaneChord (song.context, beat (40.0), beat (44.0)); });
    undo.check ("Move Chord", [&] { phazite::moveLaneChord (song.context, beat (44.0), beat (46.0)); });
    undo.check ("Change Key", [&] { phazite::setLaneKey (song.context, beat (24.0), { 7, Scale::major }); });
    undo.check ("Delete Key Change", [&] { phazite::removeLaneKeyChange (song.context, beat (24.0)); });
    undo.check ("Apply Chord Progression", [&] { phazite::applyProgression (song.context, getProgression ("canon"), beats (48.0, 64.0)); });
    undo.check ("Delete Chord", [&] { phazite::deleteLaneChord (song.context, beat (40.0)); });
    undo.check ("Delete All Chords", [&] { phazite::deleteAllLaneChords (song.context); });
    CHECK_FALSE (phazite::hasLaneChords (song.context));
    CHECK (undo.getNumSteps() == 26);

    undo.walkBackAndForth();
    phazite::test::checkSong (model);
}
