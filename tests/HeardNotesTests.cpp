// SPDX-License-Identifier: AGPL-3.0-or-later
// Notes heard in an audio clip put into the song (src/model/arrangement/HeardNotes.h): as a MIDI clip on a track of its own, and
// as chords in the chord lane, each one exact undo step. The notes are given here; AudioToMidiTests.cpp hears them.
#include "TestHelpers.h"
#include "TestSong.h"
#include "UndoCheck.h"
#include "model/arrangement/HeardNotes.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/SongSelection.h"
#include "model/chords/ChordModel.h"
#include "model/notes/NotesModel.h"
#include "model/transport/TempoModel.h"

#include <algorithm>
#include <vector>

namespace
{
using phazite::BeatPosition;
using phazite::ClipID;
using phazite::HeardNote;

// At 120 BPM (a beat is half a second), an audio clip from beat 2 to 10, four seconds, with a track under its own.
struct Song
{
    phazite::test::TestSong song;
    ClipID audio;
    phazite::TrackID under;

    Song()
    {
        song.setTempo (120.0);
        audio = song.addAudioClip (song.firstTrack, phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Tone.wav"), 4.0), 2.0);
        under = song.addTrack ("Under");
    }

    std::vector<phazite::NoteData> getNotes (ClipID clip) const
    {
        auto notes = phazite::getNotes (song.context, { clip });
        std::sort (notes.begin(), notes.end(),
                   [] (const auto& a, const auto& b) { return a.start < b.start || (a.start == b.start && a.pitch < b.pitch); });
        return notes;
    }
};
} // namespace

TEST_CASE ("Convert to MIDI puts the notes on a new track under the clip's, where the clip is, as one undo step")
{
    Song s;
    auto& context = s.song.context;
    phazite::test::UndoCheck undo (context);
    ClipID made;

    undo.check ("Convert to MIDI",
                [&]
                {
                    made = phazite::addHeardNotes (context, s.audio,
                                                   { { .start = 0.5, .end = 1.0, .pitch = 60, .loudness = 0.5f },
                                                     { .start = 1.0, .end = 2.0, .pitch = 64, .loudness = 1.0f },
                                                     { .start = 3.5, .end = 5.0, .pitch = 67 },    // rings past the clip's end
                                                     { .start = 4.5, .end = 5.0, .pitch = 70 } }); // starts after it
                });
    CHECK (undo.getNumSteps() == 1);

    // Between the clip's track and the one that was under it.
    const auto clip = phazite::getClip (context, made);
    REQUIRE (clip.has_value());
    const auto tracks = phazite::getAllPlaylistTracks (context);
    REQUIRE (tracks.size() == 3);
    CHECK (tracks[0] == s.song.firstTrack);
    CHECK (tracks[1] == clip->track);
    CHECK (tracks[2] == s.under);
    CHECK (phazite::getTrackRow (context, clip->track)->name == "Tone MIDI");
    CHECK (phazite::getTrackRow (context, clip->track)->hasInstrument); // heard beside the audio at once

    CHECK (clip->kind == phazite::ClipType::midi);
    CHECK (clip->name == "Tone");
    CHECK (clip->range.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (clip->range.getEnd().inBeats() == doctest::Approx (10.0));
    CHECK (context.getSongSelection().getClips() == std::vector<ClipID> { made });

    const auto notes = s.getNotes (made);
    REQUIRE (notes.size() == 3);
    CHECK (notes[0].pitch == 60);
    CHECK (notes[0].start.inBeats() == doctest::Approx (3.0));
    CHECK (notes[0].length.inBeats() == doctest::Approx (1.0));
    CHECK (notes[0].velocity == 64);
    CHECK (notes[1].start.inBeats() == doctest::Approx (4.0));
    CHECK (notes[1].length.inBeats() == doctest::Approx (2.0));
    CHECK (notes[1].velocity == 127);
    CHECK (notes[2].start.inBeats() == doctest::Approx (9.0));
    CHECK (notes[2].length.inBeats() == doctest::Approx (1.0));

    undo.walkBackAndForth();
}

TEST_CASE ("Where the tempo changes under the clip, each note lands on the beat it sounds at")
{
    // Half the tempo from beat 6 on, two seconds into the clip: a second is then a beat.
    Song s;
    auto& context = s.song.context;
    phazite::addTempoChange (context, BeatPosition::fromBeats (6.0), 60.0);
    REQUIRE (phazite::getTempoAt (context, BeatPosition::fromBeats (5.0)) == doctest::Approx (120.0));

    const auto notes = s.getNotes (phazite::addHeardNotes (
        context, s.audio, { { .start = 1.0, .end = 3.0, .pitch = 60 }, { .start = 3.0, .end = 3.5, .pitch = 64 } }));
    REQUIRE (notes.size() == 2);
    CHECK (notes[0].start.inBeats() == doctest::Approx (4.0));
    CHECK (notes[0].getEnd().inBeats() == doctest::Approx (7.0));
    CHECK (notes[1].start.inBeats() == doctest::Approx (7.0));
    CHECK (notes[1].getEnd().inBeats() == doctest::Approx (7.5));
}

TEST_CASE ("A bent note bends the clip's pitch, two semitones at most, and the next straight one starts in the middle")
{
    Song s;
    auto& context = s.song.context;
    phazite::test::UndoCheck undo (context);
    ClipID made;
    undo.check ("Convert to MIDI with bends",
                [&]
                {
                    made = phazite::addHeardNotes (context, s.audio,
                                                   { { .start = 0.5, .end = 1.5, .pitch = 60, .bend = { 0.0f, 1.0f, 3.0f } },
                                                     { .start = 2.0, .end = 2.5, .pitch = 62 } });
                });
    CHECK (undo.getNumSteps() == 1);

    // From beat 3 to 5: up a semitone half way, and as far as the wheel goes at its end; back at beat 6.
    const auto lane = phazite::makeControlLane (phazite::ControlKind::pitchWheel, 0, 1);
    const auto points = phazite::getControlValues (context, { made }, lane);
    REQUIRE (points.size() >= 3);
    const auto& up = points[points.size() - 3];
    const auto& top = points[points.size() - 2];
    const auto& back = points.back();
    CHECK (up.beat.inBeats() == doctest::Approx (4.0));
    CHECK (up.value == 8192 + 4096);
    CHECK (top.beat.inBeats() == doctest::Approx (5.0));
    CHECK (top.value == 16383);
    CHECK (back.beat.inBeats() == doctest::Approx (6.0));
    CHECK (back.value == 8192);
}

TEST_CASE ("Detect Chords writes the chords over the clip into the chord lane, in place of those there, as one undo step")
{
    Song s;
    auto& context = s.song.context;
    std::vector<HeardNote> heard;

    // The clip's two bars start and end half way: C from beat 2 to 4, F to 8, G to 10; in seconds from the clip's start.
    for (const auto pitch : { 48, 52, 55 })
        heard.push_back ({ .start = 0.0, .end = 1.0, .pitch = pitch });

    for (const auto pitch : { 53, 57, 60 })
        heard.push_back ({ .start = 1.0, .end = 3.0, .pitch = pitch });

    for (const auto pitch : { 55, 59, 62 })
        heard.push_back ({ .start = 3.0, .end = 4.0, .pitch = pitch });

    phazite::test::UndoCheck undo (context);
    auto count = 0;
    undo.check ("Detect Chords", [&] { count = phazite::putHeardChords (context, s.audio, heard); });
    CHECK (count == 3);
    CHECK (undo.getNumSteps() == 1);

    const auto check = [&context]
    {
        const auto chords = phazite::getLaneChords (context);
        REQUIRE (chords.size() == 3);
        CHECK (chords[0].name == "C");
        CHECK (chords[0].range.getStart().inBeats() == doctest::Approx (2.0));
        CHECK (chords[1].name == "F");
        CHECK (chords[1].range.getStart().inBeats() == doctest::Approx (4.0));
        CHECK (chords[1].range.getEnd().inBeats() == doctest::Approx (8.0));
        CHECK (chords[2].name == "G");
        CHECK (chords[2].range.getEnd().inBeats() == doctest::Approx (10.0));
    };
    check();

    // Again, over what is there now.
    undo.check ("Detect Chords again", [&] { phazite::putHeardChords (context, s.audio, heard); });
    check();
    undo.walkBackAndForth();
}

TEST_CASE ("Nothing heard, or a clip that isn't audio, changes nothing")
{
    Song s;
    auto& context = s.song.context;
    const auto midi = s.song.addMidiClip (s.under, 0.0, 4.0);
    const std::vector<HeardNote> one { { .start = 0.5, .end = 1.0, .pitch = 60 } };
    phazite::test::UndoCheck undo (context);

    undo.check ("nothing",
                [&]
                {
                    CHECK_FALSE (phazite::addHeardNotes (context, s.audio, {}).isValid());
                    CHECK_FALSE (phazite::addHeardNotes (context, midi, one).isValid());
                    CHECK_FALSE (phazite::addHeardNotes (context, {}, one).isValid());
                    CHECK (phazite::putHeardChords (context, s.audio, one) == 0); // one note is no chord
                    CHECK (phazite::putHeardChords (context, midi, one) == 0);
                });
    CHECK (undo.getNumSteps() == 0);
    CHECK (phazite::getAllPlaylistTracks (context).size() == 2);
}
