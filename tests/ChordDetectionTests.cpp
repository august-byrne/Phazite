// SPDX-License-Identifier: AGPL-3.0-or-later
// The chords some notes make (src/model/chords/ChordDetection.h), on notes given: what Detect Chords hears in a clip once the
// model has made notes of it (AudioToMidiTests.cpp).
#include "TestHelpers.h"
#include "model/chords/ChordDetection.h"

#include <initializer_list>
#include <vector>

namespace
{
using phazite::BeatDuration;
using phazite::BeatPosition;
using phazite::BeatRange;
using phazite::ChordType;
using phazite::FoundChord;
using phazite::NoteData;

BeatRange beats (double start, double end)
{
    return { BeatPosition::fromBeats (start), BeatPosition::fromBeats (end) };
}

struct Notes
{
    std::vector<NoteData> all;

    Notes& play (std::initializer_list<int> pitches, double start, double length, int velocity = 100)
    {
        for (const auto pitch : pitches)
        {
            NoteData note;
            note.pitch = pitch;
            note.start = BeatPosition::fromBeats (start);
            note.length = BeatDuration::fromBeats (length);
            note.velocity = velocity;
            all.push_back (note);
        }

        return *this;
    }

    std::vector<FoundChord> find (double start, double end, const phazite::Bars& bars = {}) const
    {
        return phazite::findChords (all, beats (start, end), bars);
    }
};

void checkChord (const FoundChord& chord, double start, double end, int root, ChordType type, int inversion = 0)
{
    CHECK (chord.range.getStart().inBeats() == doctest::Approx (start));
    CHECK (chord.range.getEnd().inBeats() == doctest::Approx (end));
    CHECK (chord.root == root);
    CHECK (chord.type == type);
    CHECK (chord.inversion == inversion);
}
} // namespace

TEST_CASE ("Every kind of chord on every root, its root lowest, is found as itself")
{
    for (const auto& shape : phazite::getChordShapes())
    {
        for (int root = 0; root < 12; ++root)
        {
            INFO (shape.name.toStdString() << " on " << root);
            Notes notes;

            for (const auto interval : phazite::getChordIntervals (shape.type))
                notes.play ({ 48 + root + interval }, 0.0, 4.0);

            const auto found = notes.find (0.0, 4.0);
            REQUIRE (found.size() == 1);
            checkChord (found[0], 0.0, 4.0, root, shape.type);
        }
    }
}

TEST_CASE ("The lowest note says which inversion a chord is, and which of two chords with the same notes")
{
    const auto one = [] (std::initializer_list<int> pitches)
    {
        const auto found = Notes().play (pitches, 0.0, 4.0).find (0.0, 4.0);
        REQUIRE (found.size() == 1);
        return found[0];
    };

    checkChord (one ({ 52, 55, 60 }), 0.0, 4.0, 0, ChordType::major, 1);         // C/E
    checkChord (one ({ 55, 60, 64 }), 0.0, 4.0, 0, ChordType::major, 2);         // C/G
    checkChord (one ({ 45, 52, 55, 60 }), 0.0, 4.0, 9, ChordType::minorSeventh); // Am7
    checkChord (one ({ 48, 52, 55, 57 }), 0.0, 4.0, 0, ChordType::majorSixth);   // C6, the same notes
    checkChord (one ({ 48, 52, 58 }), 0.0, 4.0, 0, ChordType::dominantSeventh);  // C7 without its fifth
}

TEST_CASE ("One chord a bar, held over bars that repeat it, and none where nothing or a single note sounds")
{
    Notes notes;
    notes.play ({ 48, 52, 55 }, 0.0, 4.0).play ({ 48, 52, 55 }, 4.0, 4.0); // C, C
    notes.play ({ 53, 57, 60 }, 8.0, 4.0);                                 // F
    notes.play ({ 67 }, 16.0, 4.0);                                        // a G alone
    const auto found = notes.find (0.0, 24.0);
    REQUIRE (found.size() == 2);
    checkChord (found[0], 0.0, 8.0, 0, ChordType::major);
    checkChord (found[1], 8.0, 12.0, 5, ChordType::major);

    CHECK (Notes().find (0.0, 16.0).empty());

    // Muted notes play nothing.
    for (auto& note : notes.all)
        note.muted = true;

    CHECK (notes.find (0.0, 24.0).empty());
}

TEST_CASE ("Two chords in a bar are two, though their notes together make a third")
{
    // C then G: Cmaj9. C then Am: C6.
    const auto fifths = Notes().play ({ 48, 52, 55 }, 0.0, 2.0).play ({ 43, 47, 50 }, 2.0, 2.0).find (0.0, 4.0);
    REQUIRE (fifths.size() == 2);
    checkChord (fifths[0], 0.0, 2.0, 0, ChordType::major);
    checkChord (fifths[1], 2.0, 4.0, 7, ChordType::major);

    const auto relatives = Notes().play ({ 48, 52, 55 }, 0.0, 2.0).play ({ 45, 48, 52 }, 2.0, 2.0).find (0.0, 4.0);
    REQUIRE (relatives.size() == 2);
    checkChord (relatives[0], 0.0, 2.0, 0, ChordType::major);
    checkChord (relatives[1], 2.0, 4.0, 9, ChordType::minor);

    // One for each beat, too.
    const auto each = Notes()
                          .play ({ 48, 52, 55 }, 0.0, 1.0)
                          .play ({ 53, 57, 60 }, 1.0, 1.0)
                          .play ({ 55, 59, 62 }, 2.0, 1.0)
                          .play ({ 48, 52, 55 }, 3.0, 1.0)
                          .find (0.0, 4.0);
    REQUIRE (each.size() == 4);
    CHECK (each[1].root == 5);
    CHECK (each[2].root == 7);
}

TEST_CASE ("An arpeggio is one chord, and neither a passing melody nor a stray quiet note changes the chord under it")
{
    Notes arpeggio;
    const int pitches[] { 48, 52, 55, 59 }; // Cmaj7, a quarter note each

    for (int i = 0; i < 4; ++i)
        arpeggio.play ({ pitches[i] }, i, 1.0);

    const auto one = arpeggio.find (0.0, 4.0);
    REQUIRE (one.size() == 1);
    checkChord (one[0], 0.0, 4.0, 0, ChordType::majorSeventh);

    const auto melody = Notes()
                            .play ({ 48, 52, 55 }, 0.0, 4.0)
                            .play ({ 72 }, 0.0, 0.5)
                            .play ({ 74 }, 0.5, 0.5)
                            .play ({ 76 }, 1.0, 1.0)
                            .play ({ 37 }, 2.0, 0.25, 30) // stray, and the lowest
                            .find (0.0, 4.0);
    REQUIRE (melody.size() == 1);
    checkChord (melody[0], 0.0, 4.0, 0, ChordType::major);
}

TEST_CASE ("Chords keep to the range asked for and to the song's own bars")
{
    // From the middle of a bar to the middle of the next.
    const auto cut = Notes().play ({ 48, 52, 55 }, 0.0, 4.0).play ({ 53, 57, 60 }, 4.0, 4.0).find (2.0, 6.0);
    REQUIRE (cut.size() == 2);
    checkChord (cut[0], 2.0, 4.0, 0, ChordType::major);
    checkChord (cut[1], 4.0, 6.0, 5, ChordType::major);

    // In 3/4 a bar is three beats.
    const std::vector<phazite::TimeSignatureChange> threeFour { { BeatPosition(), { 3, 4 } } };
    const phazite::Bars waltz (threeFour);
    const auto two = Notes().play ({ 48, 52, 55 }, 0.0, 3.0).play ({ 53, 57, 60 }, 3.0, 3.0).find (0.0, 6.0, waltz);
    REQUIRE (two.size() == 2);
    checkChord (two[0], 0.0, 3.0, 0, ChordType::major);
    checkChord (two[1], 3.0, 6.0, 5, ChordType::major);
}

TEST_CASE ("The notes are heard whatever their order, and one held over several bars in each of them")
{
    // A C held for three bars, with an E and a G, then an F and an A, then a G and an E above it: C, F/C, C.
    const auto found = Notes()
                           .play ({ 64, 67 }, 8.0, 4.0)
                           .play ({ 65, 69 }, 4.0, 4.0)
                           .play ({ 60 }, 0.0, 12.0)
                           .play ({ 64, 67 }, 0.0, 4.0)
                           .find (0.0, 12.0);
    REQUIRE (found.size() == 3);
    checkChord (found[0], 0.0, 4.0, 0, ChordType::major);
    checkChord (found[1], 4.0, 8.0, 5, ChordType::major, 2);
    checkChord (found[2], 8.0, 12.0, 0, ChordType::major);
}
