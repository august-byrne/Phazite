// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's notes as the piano roll reaches them, by IDs and plain values (src/model/notes/NotesModel.h), and the notes
// selected, by IDs (SongSelection).
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UndoCheck.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/MixerModel.h"
#include "model/notes/NotesModel.h"
#include "model/notes/internal/Notes.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"

#include <algorithm>

namespace
{
phazite::BeatPosition beat (double beats)
{
    return phazite::BeatPosition::fromBeats (beats);
}

phazite::BeatDuration beats (double length)
{
    return phazite::BeatDuration::fromBeats (length);
}

// An open project at 120 BPM with tracks A and B: A with a MIDI clip from beat 4 to 8 holding notes C and E (at its
// beats 0 and 2), B with a MIDI clip from beat 0 to 8 holding a G at beat 1.
struct Song
{
    Song()
    {
        const auto tracks = phazite::ensureTracks (getSong(), 2);
        a = tracks[0];
        b = tracks[1];
        phazite::setTrackName (getSong(), a, "A");
        phazite::setTrackName (getSong(), b, "B");
        setSong (context, songPtr.get());

        clip = phazite::insertMidiClip (getSong(), a, { beat (4.0), beat (8.0) }, nullptr);
        otherClip = phazite::insertMidiClip (getSong(), b, { beat (0.0), beat (8.0) }, nullptr);
        REQUIRE (clip.isValid());
        REQUIRE (otherClip.isValid());
        c = phazite::addNote (context, clip, 60, beat (4.0), beats (1.0), 100);
        e = phazite::addNote (context, clip, 64, beat (6.0), beats (1.0), 90);
        g = phazite::addNote (context, otherClip, 67, beat (1.0), beats (0.5), 80);
        getSong().getHistory().clear();
    }

    ~Song() { setSong (context, nullptr); }

    phazite::Song& getSong() const { return *songPtr; }

    phazite::DeviceType find (const char* type) const
    {
        for (const auto& each : phazite::getDeviceTypes (context))
            if (each.identity.identifier == juce::String (type))
                return each;

        FAIL ("no such device");
        return {};
    }

    phazite::Song::Ptr songPtr = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::TrackID a, b;
    phazite::ClipID clip, otherClip;
    phazite::NoteRef c, e, g;
};
} // namespace

TEST_CASE ("The piano roll's clips and notes by ID, in song beats")
{
    Song song;
    auto& context = song.context;
    REQUIRE (song.c.isValid());
    REQUIRE (song.e.isValid());
    CHECK (song.c.clip == song.clip);

    const auto clips = phazite::getNoteClips (context, { song.clip, phazite::ClipID::fromRaw (999999), song.otherClip });
    REQUIRE (clips.size() == 2);
    CHECK (clips[0].id == song.clip);
    CHECK (clips[0].track == song.a);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (4.0));
    CHECK (clips[0].contentStart.inBeats() == doctest::Approx (4.0));
    CHECK (clips[0].colour == phazite::getTrackColour (song.getSong(), song.a, 0));
    CHECK (clips[1].id == song.otherClip);

    const auto notes = phazite::getNotes (context, { song.clip });
    REQUIRE (notes.size() == 2);
    CHECK (notes[0].getRef() == song.c);
    CHECK (notes[0].start.inBeats() == doctest::Approx (4.0));
    CHECK (notes[1].pitch == 64);
    CHECK (notes[1].velocity == 90);
    CHECK (phazite::getNote (context, song.g)->length.inBeats() == doctest::Approx (0.5));
    CHECK_FALSE (phazite::getNote (context, { song.clip, phazite::NoteID::fromRaw (999999) }).has_value());

    // Other tracks' notes in view are the ghosts: B's G, not A's own.
    const auto ghosts = phazite::getNotesOfOtherTracks (context, { song.a }, { beat (0.0), beat (4.0) });
    REQUIRE (ghosts.size() == 1);
    CHECK (ghosts[0].getRef() == song.g);
    CHECK (phazite::getNotesOfOtherTracks (context, { song.a }, { beat (10.0), beat (12.0) }).empty());

    // A track's clip at the playhead or nearest it; none on a track without MIDI clips.
    CHECK (phazite::getMidiClipNearest (context, song.a, beat (20.0)) == song.clip);
    CHECK (phazite::getMidiClipNearest (context, song.b, beat (2.0)) == song.otherClip);

    // Where one ends and the next starts, as at a bar the playhead snapped to, the one that plays from there.
    const auto next = phazite::insertMidiClip (song.getSong(), song.a, { beat (8.0), beat (12.0) }, nullptr);
    CHECK (phazite::getMidiClipNearest (context, song.a, beat (8.0)) == next);
    CHECK (phazite::getMidiClipNearest (context, song.a, beat (7.9)) == song.clip);
    CHECK (phazite::getMidiClipNearest (context, song.a, beat (12.0)) == next);

    // Also where the one before it ends a hair past there, as one recorded over a loop may: on a whole sample.
    const auto third = phazite::ensureTracks (song.getSong(), 3)[2];
    phazite::insertMidiClip (song.getSong(), third, { beat (0.0), beat (4.0 + 2.0e-5) }, nullptr);
    const auto fromFour = phazite::insertMidiClip (song.getSong(), third, { beat (4.0), beat (8.0) }, nullptr);
    CHECK (phazite::getMidiClipNearest (context, third, beat (4.0)) == fromFour);

    // And over a long one that plays on past its end: the long one from there.
    const auto longOne = phazite::insertMidiClip (song.getSong(), third, { beat (2.0), beat (16.0) }, nullptr);
    CHECK (phazite::getMidiClipNearest (context, third, beat (3.9)) == longOne);
    CHECK (phazite::getMidiClipNearest (context, third, beat (4.0)) == fromFour);
    CHECK (phazite::getMidiClipNearest (context, third, beat (7.9)) == fromFour);
    CHECK (phazite::getMidiClipNearest (context, third, beat (8.0)) == longOne);
    CHECK (phazite::getMidiClipNearest (context, third, beat (20.0)) == longOne);
    CHECK (phazite::canHoldNotes (context, song.a));
    CHECK_FALSE (phazite::hasAudioClips (context, song.a));

    // A track shown without clips starts one a bar long for the first note drawn there, without selecting it.
    const auto fourth = phazite::ensureTracks (song.getSong(), 4)[3];
    CHECK_FALSE (phazite::getMidiClipNearest (context, fourth, beat (0.0)).has_value());
    const auto started = phazite::addClipForNotes (context, fourth, beat (8.0));
    REQUIRE (started.isValid());
    CHECK (phazite::getNoteClip (context, started)->range.getEnd().inBeats() == doctest::Approx (12.0));
    CHECK_FALSE (context.getSongSelection().isSelected (started));
}

TEST_CASE ("The piano roll's edits of notes by ID join the step they are in")
{
    Song song;
    auto& context = song.context;
    auto& undo = song.getSong().getHistory();

    {
        const phazite::UndoStep step (song.getSong(), "Edit Notes");
        phazite::moveNote (context, song.c, beat (5.0), 62);
        phazite::setNoteLength (context, song.c, beats (2.0));
        phazite::toggleNotesMuted (context, { song.e });
        phazite::setNoteVelocities (context, { song.c, song.e }, 70);
        phazite::nudgeNotes (context, { song.c, song.e }, beats (-0.5));
    }

    CHECK (undo.getUndoName() == juce::String ("Edit Notes"));
    const auto c = phazite::getNote (context, song.c);
    REQUIRE (c.has_value());
    CHECK (c->pitch == 62);
    CHECK (c->start.inBeats() == doctest::Approx (4.5));
    CHECK (c->length.inBeats() == doctest::Approx (2.0));
    CHECK (c->velocity == 70);
    CHECK (phazite::getNote (context, song.e)->muted);

    // A step of its own for the velocity wheel.
    phazite::changeNoteVelocities (context, { song.c }, 5);
    CHECK (phazite::getNote (context, song.c)->velocity == 75);
    CHECK (undo.getUndoName() == juce::String ("Change Velocity"));

    // Replaced by a transform's result: the notes keep their IDs; then deleted.
    auto data = phazite::getNotes (context, { song.clip });
    for (auto& note : data)
        note.pitch += 12;

    const auto replaced = phazite::replaceNotes (context, { song.c, song.e }, data, "Transpose Notes");
    CHECK (undo.getUndoName() == juce::String ("Transpose Notes"));
    REQUIRE (replaced.size() == 2);
    CHECK (std::find (replaced.begin(), replaced.end(), song.c) != replaced.end());
    CHECK (phazite::getNote (context, song.c)->pitch == 74);

    phazite::deleteNotes (context, { song.c });
    CHECK_FALSE (phazite::getNote (context, song.c).has_value());

    // A note added by ID.
    const auto added = phazite::addNote (context, song.clip, 72, beat (7.0), beats (0.25), 100);
    REQUIRE (added.isValid());
    CHECK (phazite::getNote (context, added)->start.inBeats() == doctest::Approx (7.0));
}

TEST_CASE ("Notes split by ID join the step they are in, those the beat falls inside alone")
{
    Song song;
    auto& context = song.context;
    phazite::test::UndoCheck check (song.getSong());
    std::vector<phazite::NoteRef> made;

    // C is from beat 4 to 5, and E from 6 to 7.
    check.check ("Split Note",
                 [&]
                 {
                     const phazite::UndoStep step (song.getSong(), "Split Note");
                     made = phazite::splitNotes (context, { song.c, song.e }, beat (6.25));
                 });
    REQUIRE (made.size() == 1);
    CHECK (check.getNumSteps() == 1);
    CHECK (phazite::getNote (context, song.c)->length.inBeats() == doctest::Approx (1.0));
    CHECK (phazite::getNote (context, song.e)->length.inBeats() == doctest::Approx (0.25));
    CHECK (phazite::getNote (context, made[0])->start.inBeats() == doctest::Approx (6.25));
    CHECK (phazite::getNote (context, made[0])->length.inBeats() == doctest::Approx (0.75));
    check.walkBackAndForth();
}

TEST_CASE ("A track's key and drum rows by ID")
{
    Song song;
    auto& context = song.context;
    auto& undo = song.getSong().getHistory();
    const auto a = song.a;

    CHECK_FALSE (phazite::getTrackKey (context, a).has_value());
    phazite::chooseTrackKey (context, a, phazite::Key { 9, phazite::Scale::minor });
    CHECK (phazite::getTrackKey (context, a) == phazite::Key { 9, phazite::Scale::minor });
    CHECK (undo.getUndoName() == juce::String ("Set Key"));

    phazite::useKeyOnEveryTrack (context, phazite::Key { 2, phazite::Scale::dorian });
    CHECK (phazite::getTrackKey (context, song.b) == phazite::Key { 2, phazite::Scale::dorian });
    CHECK (undo.getUndoName() == juce::String ("Use This Key on Every Track"));

    // Drum mode comes with the drum sampler; its rows' order and hidden rows are view state.
    CHECK_FALSE (phazite::isDrumTrack (context, a));
    phazite::chooseInstrument (context, a, song.find ("phaziteDrums"));
    CHECK (phazite::isDrumTrack (context, a));
    REQUIRE (phazite::getSamplerSounds (context, a).has_value());
    CHECK (phazite::getSamplerSounds (context, a)->size() == 16);
    CHECK (phazite::getNoteNumbersPlayed (context, { song.clip, song.otherClip }) == std::vector { 60, 64, 67 });

    undo.clear();
    phazite::setDrumRowOrder (context, a, { 38, 36 });
    phazite::hideDrumRow (context, a, 42);
    CHECK (phazite::getDrumRowOrder (context, a) == std::vector { 38, 36 });
    CHECK (phazite::getHiddenDrumRows (context, a) == std::vector { 42 });
    phazite::showAllDrumRows (context, a);
    CHECK (phazite::getHiddenDrumRows (context, a).empty());
    phazite::setDrumTrack (context, a, false);
    CHECK_FALSE (phazite::isDrumTrack (context, a));
    CHECK_FALSE (undo.canUndo());
}

TEST_CASE ("Notes are selected by ID, of the clips an editor shows, and nothing else is selected with them")
{
    Song song;
    auto& selection = song.context.getSongSelection();
    CHECK (selection.getNotes().empty());

    selection.setNoteClips ({ song.clip });
    selection.selectNotes ({ song.c });
    CHECK (selection.getNotes() == std::vector { song.c });
    CHECK (selection.isSelected (song.c));
    CHECK_FALSE (selection.isSelected (song.e));

    selection.selectNotes ({ song.e }, true);
    CHECK (selection.getNotes().size() == 2);
    selection.selectNotes ({ song.g }); // another clip's: not among those shown
    CHECK (selection.getNotes().empty());

    // The model's note commands act on them.
    selection.selectNotes ({ song.c, song.e });
    CHECK (phazite::getSelectedNotes (getSelection (song.context)).size() == 2);

    // Selecting a clip deselects them; a deleted note is no longer selected.
    selection.selectOnly (song.clip);
    CHECK (selection.getNotes().empty());
    selection.selectNotes ({ song.c, song.e });
    phazite::deleteNotes (song.context, { song.e });
    CHECK (selection.getNotes() == std::vector { song.c });

    // Other clips shown: the notes of those before can't be selected.
    selection.setNoteClips ({ song.otherClip });
    CHECK (selection.getNotes().empty());
    selection.selectNotes ({ song.g });
    CHECK (selection.getNotes() == std::vector { song.g });

    // A shown clip deleted takes its notes out of the selection.
    phazite::deleteClips (song.getSong(), { song.otherClip }, false);
    CHECK (selection.getNotes().empty());
}

TEST_CASE ("The inspector's start for several notes moves them together, as far as the one nearest its clip's start can go")
{
    // In a clip that starts at beat 32, notes at 33 and 34 moved back 3 beats both landed on 32: the amount was kept by the
    // song's start, then each note by its clip alone (known bug 46).
    Song song;
    const auto late = phazite::insertMidiClip (song.getSong(), song.a, { beat (32.0), beat (40.0) }, nullptr);
    REQUIRE (late.isValid());
    const auto first = phazite::addNote (song.context, late, 60, beat (33.0), beats (1.0), 100);
    const auto second = phazite::addNote (song.context, late, 62, beat (34.0), beats (1.0), 100);
    song.getSong().getHistory().clear();
    phazite::test::UndoCheck undo (song.getSong());
    const auto startOf = [&song] (phazite::NoteRef note) { return phazite::getNote (song.context, note).value().start.inBeats(); };

    undo.check ("moved back 3 beats", [&] { phazite::changeNotes (song.context, { first, second }, phazite::NoteProperty::start, -3.0); });
    CHECK (startOf (first) == doctest::Approx (32.0));
    CHECK (startOf (second) == doctest::Approx (33.0));

    undo.check ("moved on 2 beats", [&] { phazite::changeNotes (song.context, { first, second }, phazite::NoteProperty::start, 2.0); });
    CHECK (startOf (first) == doctest::Approx (34.0));
    CHECK (startOf (second) == doctest::Approx (35.0));

    undo.check ("the earliest typed as beat 30",
                [&] { phazite::setNotesTo (song.context, { first, second }, phazite::NoteProperty::start, 30.0); });
    CHECK (startOf (first) == doctest::Approx (32.0));
    CHECK (startOf (second) == doctest::Approx (33.0));

    undo.walkBackAndForth();
}

TEST_CASE ("A note's length typed in the inspector goes as short as a drag makes it")
{
    // Typed, a length stopped at a sixteenth of a beat; dragged, at a sixty-fourth (known bug 52).
    Song song;
    phazite::test::UndoCheck undo (song.getSong());
    undo.check ("a 64th of a beat typed",
                [&] { phazite::setNotesTo (song.context, { song.c }, phazite::NoteProperty::length, 1.0 / 64.0); });
    CHECK (phazite::getNote (song.context, song.c).value().length.inBeats() == doctest::Approx (1.0 / 64.0));

    undo.check ("less than that typed",
                [&] { phazite::setNotesTo (song.context, { song.c, song.e }, phazite::NoteProperty::length, 0.001); });
    CHECK (phazite::getNote (song.context, song.e).value().length.inBeats() == doctest::Approx (1.0 / 64.0));
    undo.walkBackAndForth();
}
